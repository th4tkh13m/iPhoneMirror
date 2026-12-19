// SPDX-License-Identifier: GPL-3.0-only
//
// Linux implementation of the Core C ABI. Written as a new file rather than by
// editing CoreApi.cpp, which is built entirely around Windows session,
// preview-HWND, virtual-camera and AirPlay plumbing.
//
// What is real here: initialization, logging, the environment report and device
// enumeration. That is the WP3 scope and it is what the Linux shell needs to
// show a device list and explain why capture is or is not possible.
//
// Everything else returns an explicit failure with a message naming the work
// package that implements it. The rule is that no export may report success
// without having done the thing: a caller that gets Ok from im_start_capture
// would wait forever for frames.

#include "iPhoneMirror/CoreApi.h"
#include "iPhoneMirror/LinuxDeviceApi.h"

#include "Capture/CaptureSession.h"
#include "Device/DeviceManager.h"
#include "LinuxCaptureBridge.h"
#include "Logging.h"
#include "Text/Utf.h"
#include "Transport/QtUsbTransport.h"

#include <libusb.h>

#include <algorithm>
#include <format>
#include <memory>
#include <mutex>
#include <string>

namespace {

std::mutex state_mutex;
bool initialized{};
std::mutex capture_mutex;
std::unique_ptr<iPhoneMirror::capture::CaptureSession> capture_session;
std::wstring last_error;
iPhoneMirror::device::DeviceManager device_manager;

std::int32_t fail(iPhoneMirror::Result result, std::wstring message) {
    last_error = std::move(message);
    return static_cast<std::int32_t>(result);
}

// Reports a Linux export that has no implementation yet. The message names the
// work package so a caller sees why rather than a bare error code.
std::int32_t not_implemented(std::wstring_view feature, std::wstring_view work_package) {
    last_error = std::wstring(feature) + L" is not implemented on Linux yet (" +
        std::wstring(work_package) + L")";
    return static_cast<std::int32_t>(
        iPhoneMirror::Result::CaptureBackendUnavailable);
}

template <std::size_t Capacity>
void copy_text(wchar_t (&destination)[Capacity], std::wstring_view source) {
    const auto length = std::min(source.size(), Capacity - 1);
    std::copy_n(source.begin(), length, destination);
    destination[length] = L'\0';
}

std::int32_t refresh_devices_locked(iPhoneMirror::DeviceInfo* devices,
    std::uint32_t* count, bool refresh_metadata) {
    if (!count) {
        return fail(iPhoneMirror::Result::InvalidArgument, L"count must not be null");
    }
    std::scoped_lock lock(state_mutex);
    if (!initialized) {
        return fail(iPhoneMirror::Result::NotInitialized, L"Core is not initialized");
    }
    try {
        const auto records = device_manager.refresh(refresh_metadata);
        const auto capacity = *count;
        *count = static_cast<std::uint32_t>(records.size());
        if (!devices) {
            last_error.clear();
            return static_cast<std::int32_t>(iPhoneMirror::Result::Ok);
        }
        if (capacity < records.size()) {
            return fail(iPhoneMirror::Result::BufferTooSmall,
                L"The DeviceInfo buffer is too small");
        }
        for (std::size_t index = 0; index < records.size(); ++index) {
            const auto& record = records[index];
            auto& info = devices[index];
            info.struct_size = sizeof(iPhoneMirror::DeviceInfo);
            info.api_version = iPhoneMirror::ApiVersion;
            info.device_id = record.device_id;
            info.mux_port = record.mux_port;
            info.state = record.state;
            info.usb_connected = record.usb_connected ? 1 : 0;
            info.pair_record_present = record.pair_record_present ? 1 : 0;
            info.lockdown_accessible = record.lockdown_accessible ? 1 : 0;
            copy_text(info.udid, record.udid);
            copy_text(info.name, record.name);
            copy_text(info.product_type, record.product_type);
            copy_text(info.os_version, record.os_version);
            copy_text(info.connection_type, record.connection_type);
            copy_text(info.status, record.status);
        }
        last_error.clear();
        return static_cast<std::int32_t>(iPhoneMirror::Result::Ok);
    } catch (const std::exception& error) {
        return fail(iPhoneMirror::Result::InternalError,
            L"Device enumeration failed: " + iPhoneMirror::text::utf8_to_wide(error.what()));
    } catch (...) {
        return fail(iPhoneMirror::Result::InternalError, L"An exception occurred while enumerating devices");
    }
}

} // namespace

std::int32_t IM_CALL im_initialize() {
    std::scoped_lock lock(state_mutex);
    iPhoneMirror::logging::initialize();
    initialized = true;
    last_error.clear();
    iPhoneMirror::logging::write("core initialize platform=linux");
    return static_cast<std::int32_t>(iPhoneMirror::Result::Ok);
}

void IM_CALL im_shutdown() {
    std::scoped_lock lock(state_mutex);
    if (!initialized) return;
    initialized = false;
    iPhoneMirror::logging::write("core shutdown platform=linux");
    iPhoneMirror::logging::shutdown();
}

std::uint32_t IM_CALL im_api_version() { return iPhoneMirror::ApiVersion; }

std::int32_t IM_CALL im_log_message(const wchar_t* message) {
    if (!message || !*message) {
        return fail(iPhoneMirror::Result::InvalidArgument, L"The log message must not be empty");
    }
    constexpr std::size_t MaxLogMessage = 4096;
    std::wstring_view text(message);
    if (text.size() > MaxLogMessage) {
        return fail(iPhoneMirror::Result::InvalidArgument, L"The log message is too long");
    }
    iPhoneMirror::logging::write(iPhoneMirror::text::wide_to_utf8(text));
    last_error.clear();
    return static_cast<std::int32_t>(iPhoneMirror::Result::Ok);
}

std::int32_t IM_CALL im_get_environment(iPhoneMirror::EnvironmentInfo* environment) {
    if (!environment ||
        environment->struct_size != sizeof(iPhoneMirror::EnvironmentInfo)) {
        return fail(iPhoneMirror::Result::InvalidArgument,
            L"EnvironmentInfo structure version mismatch");
    }
    std::scoped_lock lock(state_mutex);
    if (!initialized) {
        return fail(iPhoneMirror::Result::NotInitialized, L"Core is not initialized");
    }
    try {
        const auto info = device_manager.environment();
        environment->api_version = iPhoneMirror::ApiVersion;
        environment->apple_mobile_device_service_installed = info.service_installed;
        environment->apple_mobile_device_service_running = info.service_running;
        environment->standard_usbmux_available = info.standard_mux;
        environment->capture_usbmux_available = info.capture_mux;
        environment->physical_apple_usb_devices = info.physical_device_count;
        copy_text(environment->diagnostic, info.diagnostic);
        environment->libusb_runtime_available = info.libusb_runtime;
        environment->usbdk_backend_available = info.usbdk_backend;
        environment->libusb_apple_devices = info.libusb_apple_devices;
        copy_text(environment->libusb_version, info.libusb_version);
        environment->usbdk_backend_known = info.usbdk_backend_known;
        environment->libusb_apple_devices_known = info.libusb_apple_devices_known;
        last_error.clear();
        return static_cast<std::int32_t>(iPhoneMirror::Result::Ok);
    } catch (...) {
        return fail(iPhoneMirror::Result::InternalError, L"An exception occurred while reading the driver environment");
    }
}

std::int32_t IM_CALL im_refresh_devices(iPhoneMirror::DeviceInfo* devices,
    std::uint32_t* count) {
    return refresh_devices_locked(devices, count, false);
}

std::int32_t IM_CALL im_refresh_devices_ex(iPhoneMirror::DeviceInfo* devices,
    std::uint32_t* count, std::int32_t refresh_metadata) {
    return refresh_devices_locked(devices, count, refresh_metadata != 0);
}

const wchar_t* IM_CALL im_last_error() { return last_error.c_str(); }

// Wired USB capture. The shared capture state machine, the libusb-1.0 transport,
// the FFmpeg decoder and the PipeWire renderer all exist on Linux now, so this
// runs the real thing. use_usbdk is false unconditionally: UsbDk is a Windows
// backend and CaptureSession only ever selects LibUsb1 here.
//
// A capable usbmuxd is a precondition rather than something this code arranges.
// With one, the device is already in the capture configuration and claiming the
// AV interface takes no contention; with usbmuxd 1.1.1 the daemon clamps its
// configuration choice to 4, abandons the device, and iOS never opens a session.
// See docs/LINUX_PORT.md.
std::int32_t IM_CALL start_capture_locked(const wchar_t* serial, bool play_audio) {
    if (serial == nullptr || *serial == L'\0')
        return fail(iPhoneMirror::Result::InvalidArgument, L"serial must not be null");
    std::scoped_lock lock(capture_mutex);
    if (capture_session) {
        return fail(iPhoneMirror::Result::SessionAlreadyExists,
            L"A capture session is already running");
    }
    try {
        auto session = std::make_unique<iPhoneMirror::capture::CaptureSession>(
            iPhoneMirror::text::wide_to_utf8(serial), play_audio);
        session->start(false);
        capture_session = std::move(session);
        last_error.clear();
        return static_cast<std::int32_t>(iPhoneMirror::Result::Ok);
    } catch (const std::exception& error) {
        capture_session.reset();
        last_error = iPhoneMirror::text::utf8_to_wide(error.what());
        return static_cast<std::int32_t>(
            iPhoneMirror::Result::CaptureBackendUnavailable);
    }
}

std::int32_t IM_CALL im_start_capture(const wchar_t* serial) {
    return start_capture_locked(serial, true);
}

std::int32_t IM_CALL im_start_capture_ex(const wchar_t* serial,
    std::int32_t play_audio) {
    return start_capture_locked(serial, play_audio != 0);
}

// Only the options are unimplemented, not capture: mapping CaptureOptions field
// by field is separate work, and starting while silently dropping half of them
// would be exactly the kind of false success this file refuses to report.
std::int32_t IM_CALL im_start_capture_with_options(const wchar_t*,
    const iPhoneMirror::CaptureOptions*) {
    return not_implemented(L"Starting capture with options", L"P5b");
}

std::int32_t IM_CALL im_stop_capture() {
    std::scoped_lock lock(capture_mutex);
    if (!capture_session) {
        last_error.clear();
        return static_cast<std::int32_t>(iPhoneMirror::Result::Ok);
    }
    capture_session->stop();
    capture_session.reset();
    last_error.clear();
    return static_cast<std::int32_t>(iPhoneMirror::Result::Ok);
}

std::int32_t IM_CALL im_get_capture_status(iPhoneMirror::CaptureStatus* status) {
    if (!status || status->struct_size != sizeof(iPhoneMirror::CaptureStatus)) {
        return fail(iPhoneMirror::Result::InvalidArgument,
            L"CaptureStatus structure version mismatch");
    }
    status->api_version = iPhoneMirror::ApiVersion;
    std::scoped_lock lock(capture_mutex);
    if (!capture_session) {
        // A well-formed idle status, not a failure: no session is running.
        status->state = iPhoneMirror::CaptureState::Idle;
        status->width = 0;
        status->height = 0;
        status->fps = 0.0;
        status->latency_ms = 0.0;
        status->video_frames = 0;
        status->audio_packets = 0;
        status->audio_sample_rate = 0;
        status->audio_channels = 0;
        status->failure_kind = iPhoneMirror::CaptureFailureKind::None;
        status->failure_stage = iPhoneMirror::CaptureFailureStage::None;
        status->error_code = 0;
        copy_text(status->message, L"Idle");
        last_error.clear();
        return static_cast<std::int32_t>(iPhoneMirror::Result::Ok);
    }
    // Snapshot maps onto CaptureStatus one field at a time, so the shared state
    // machine's own reporting is what the caller sees.
    const auto snapshot = capture_session->snapshot();
    status->state = static_cast<iPhoneMirror::CaptureState>(snapshot.state);
    status->width = snapshot.width;
    status->height = snapshot.height;
    status->fps = snapshot.fps;
    status->latency_ms = snapshot.latency_ms;
    status->video_frames = snapshot.video_frames;
    status->audio_packets = snapshot.audio_packets;
    status->audio_sample_rate = snapshot.audio_sample_rate;
    status->audio_channels = snapshot.audio_channels;
    status->failure_kind =
        static_cast<iPhoneMirror::CaptureFailureKind>(snapshot.failure_kind);
    status->failure_stage =
        static_cast<iPhoneMirror::CaptureFailureStage>(snapshot.failure_stage);
    status->error_code = snapshot.error_code;
    copy_text(status->message, snapshot.message);
    last_error.clear();
    return static_cast<std::int32_t>(iPhoneMirror::Result::Ok);
}

std::int32_t IM_CALL im_get_latest_video_timestamp(std::int64_t* timestamp_100ns) {
    if (!timestamp_100ns) {
        return fail(iPhoneMirror::Result::InvalidArgument, L"timestamp must not be null");
    }
    std::scoped_lock lock(capture_mutex);
    *timestamp_100ns = capture_session
        ? capture_session->latest_frame_timestamp() : 0;
    last_error.clear();
    return static_cast<std::int32_t>(iPhoneMirror::Result::Ok);
}

std::int32_t IM_CALL im_copy_latest_video_frame(iPhoneMirror::VideoFrameInfo*,
    std::uint8_t*, std::uint32_t*) {
    return not_implemented(L"Video frame copy", L"WP5");
}

std::int32_t IM_CALL im_copy_latest_video_frame_scaled(
    iPhoneMirror::VideoFrameInfo*, std::uint8_t*, std::uint32_t*,
    std::uint32_t, std::uint32_t) {
    return not_implemented(L"Video frame copy", L"WP5");
}

// Preview hosting. Linux uses the exported-target model from decision D1
// (libplacebo renders into an exportable image that Avalonia imports), so the
// HWND-shaped entry points never gain a Linux implementation.
std::int32_t IM_CALL im_attach_preview_window(void*) {
    return not_implemented(L"HWND preview host", L"Linux uses the exported-surface model instead; see D1");
}

void IM_CALL im_detach_preview_window() {}

std::int32_t IM_CALL im_force_preview_refresh() {
    return not_implemented(L"Preview refresh", L"WP5");
}

std::int32_t IM_CALL im_set_preview_corner_profile(float, float) {
    return not_implemented(L"Preview corner clipping", L"WP6");
}

std::int32_t IM_CALL im_set_video_preferences(std::uint32_t, std::uint32_t,
    std::uint32_t) {
    return not_implemented(L"Video rendering preference", L"WP5");
}

std::int32_t IM_CALL im_set_image_adjustments(float, float, float, float) {
    return not_implemented(L"Image adjustment", L"WP5");
}

std::int32_t IM_CALL im_set_audio_enabled(std::int32_t enabled) {
    std::scoped_lock lock(capture_mutex);
    if (!capture_session)
        return fail(iPhoneMirror::Result::DeviceNotFound, L"No capture session is running");
    capture_session->set_audio_enabled(enabled != 0);
    last_error.clear();
    return static_cast<std::int32_t>(iPhoneMirror::Result::Ok);
}

std::int32_t IM_CALL im_set_audio_volume(float volume) {
    if (!(volume >= 0.0F && volume <= 1.0F))
        return fail(iPhoneMirror::Result::InvalidArgument, L"The volume must be between 0 and 1");
    std::scoped_lock lock(capture_mutex);
    if (!capture_session)
        return fail(iPhoneMirror::Result::DeviceNotFound, L"No capture session is running");
    capture_session->set_audio_volume(volume);
    last_error.clear();
    return static_cast<std::int32_t>(iPhoneMirror::Result::Ok);
}

std::int32_t IM_CALL im_is_libusb0_device_available(const wchar_t*,
    std::int32_t* available) {
    if (!available) {
        return fail(iPhoneMirror::Result::InvalidArgument, L"available must not be null");
    }
    // libusb0 is the Windows libusb-win32 filter backend. It does not exist on
    // Linux, so the answer is a definite "no", not a failure.
    *available = 0;
    last_error.clear();
    return static_cast<std::int32_t>(iPhoneMirror::Result::Ok);
}

// Multi-device sessions. The shared capture state machine is ready; these wait
// on the same decoder/renderer work as im_start_capture.
std::int32_t IM_CALL im_session_create(const wchar_t*,
    const iPhoneMirror::CaptureOptions*, iPhoneMirror::SessionHandle* handle) {
    if (handle) *handle = 0;
    return not_implemented(L"Wired capture session", L"WP4/WP5");
}

std::int32_t IM_CALL im_session_stop(iPhoneMirror::SessionHandle) {
    return not_implemented(L"Wired capture session", L"WP4/WP5");
}

void IM_CALL im_session_destroy(iPhoneMirror::SessionHandle) {}

std::int32_t IM_CALL im_session_get_status(iPhoneMirror::SessionHandle,
    iPhoneMirror::CaptureStatus*) {
    return not_implemented(L"Session status query", L"WP4/WP5");
}

std::int32_t IM_CALL im_session_get_video_output_status(
    iPhoneMirror::SessionHandle, void*, iPhoneMirror::VideoOutputStatus*) {
    return not_implemented(L"Video output diagnostics", L"WP5");
}

std::int32_t IM_CALL im_session_attach_preview(iPhoneMirror::SessionHandle, void*) {
    return not_implemented(L"HWND preview host", L"Linux uses the exported-surface model instead; see D1");
}

void IM_CALL im_session_detach_preview(iPhoneMirror::SessionHandle, void*) {}

std::int32_t IM_CALL im_session_set_video_preferences(iPhoneMirror::SessionHandle,
    std::uint32_t, std::uint32_t, std::uint32_t) {
    return not_implemented(L"Video rendering preference", L"WP5");
}

std::int32_t IM_CALL im_session_set_image_adjustments(iPhoneMirror::SessionHandle,
    float, float, float, float) {
    return not_implemented(L"Image adjustment", L"WP5");
}

std::int32_t IM_CALL im_session_set_pipeline_preferences(
    iPhoneMirror::SessionHandle, std::uint32_t, std::uint32_t) {
    return not_implemented(L"Decode/colour policy", L"WP5");
}

std::int32_t IM_CALL im_session_set_audio_enabled(iPhoneMirror::SessionHandle,
    std::int32_t) {
    return not_implemented(L"Audio toggle", L"WP5");
}

std::int32_t IM_CALL im_session_set_audio_volume(iPhoneMirror::SessionHandle, float) {
    return not_implemented(L"Volume setting", L"WP5");
}

std::int32_t IM_CALL im_session_set_corner_profile(iPhoneMirror::SessionHandle,
    float, float) {
    return not_implemented(L"Preview corner clipping", L"WP6");
}

std::int32_t IM_CALL im_session_get_latest_video_timestamp(
    iPhoneMirror::SessionHandle, std::int64_t*) {
    return not_implemented(L"Session video timestamp", L"WP5");
}

std::int32_t IM_CALL im_session_copy_latest_video_frame(iPhoneMirror::SessionHandle,
    iPhoneMirror::VideoFrameInfo*, std::uint8_t*, std::uint32_t*,
    std::uint32_t, std::uint32_t) {
    return not_implemented(L"Video frame copy", L"WP5");
}

std::int32_t IM_CALL im_session_copy_latest_video_frame_nv12(
    iPhoneMirror::SessionHandle, iPhoneMirror::VideoFrameInfo*, std::uint8_t*,
    std::uint32_t*, std::uint32_t, std::uint32_t) {
    return not_implemented(L"NV12 frame copy", L"WP5");
}

std::int32_t IM_CALL im_session_copy_next_audio_packet(iPhoneMirror::SessionHandle,
    std::uint64_t, iPhoneMirror::AudioPacketInfo*, std::uint8_t*, std::uint32_t*) {
    return not_implemented(L"PCM packet copy", L"WP5");
}

std::int32_t IM_CALL im_session_force_preview_refresh(iPhoneMirror::SessionHandle) {
    return not_implemented(L"Preview refresh", L"WP5");
}

std::int32_t IM_CALL im_session_set_window_corner_profile(
    iPhoneMirror::SessionHandle, void*, float, float) {
    return not_implemented(L"Preview corner clipping", L"WP6");
}

std::int32_t IM_CALL im_session_set_window_rotation(iPhoneMirror::SessionHandle,
    void*, std::int32_t) {
    return not_implemented(L"Preview rotation", L"WP6");
}

// AirPlay receiver. The Linux receiver is built from UxPlay sources rather than
// the vendored AirPlayServer runtime, which is a separate work package.
std::int32_t IM_CALL im_wireless_receiver_start(const wchar_t*, const wchar_t*) {
    return not_implemented(L"AirPlay receiver", L"P6, after WP6");
}

std::int32_t IM_CALL im_wireless_receiver_start_ex(const wchar_t*, const wchar_t*,
    std::uint32_t, std::uint32_t, std::uint32_t) {
    return not_implemented(L"AirPlay receiver", L"P6, after WP6");
}

void IM_CALL im_wireless_receiver_stop() {}

std::int32_t IM_CALL im_wireless_receiver_get_status(std::int32_t* running,
    std::int32_t* ready) {
    if (running) *running = 0;
    if (ready) *ready = 0;
    last_error.clear();
    return static_cast<std::int32_t>(iPhoneMirror::Result::Ok);
}

std::int32_t IM_CALL im_refresh_wireless_devices(iPhoneMirror::DeviceInfo*,
    std::uint32_t* count) {
    // No receiver can be running, so an empty list is the correct answer.
    if (!count) {
        return fail(iPhoneMirror::Result::InvalidArgument, L"count must not be null");
    }
    *count = 0;
    last_error.clear();
    return static_cast<std::int32_t>(iPhoneMirror::Result::Ok);
}

std::int32_t IM_CALL im_wireless_session_create(const wchar_t*,
    const iPhoneMirror::CaptureOptions*, iPhoneMirror::SessionHandle* handle) {
    if (handle) *handle = 0;
    return not_implemented(L"AirPlay capture session", L"P6, after WP6");
}

std::int32_t IM_CALL im_media_cast_receiver_start(const wchar_t*, const wchar_t*) {
    return not_implemented(L"URL video receiver", L"P6, after WP6");
}

void IM_CALL im_media_cast_receiver_stop() {}

std::int32_t IM_CALL im_media_cast_receiver_get_status(std::int32_t* running,
    std::int32_t* ready) {
    if (running) *running = 0;
    if (ready) *ready = 0;
    last_error.clear();
    return static_cast<std::int32_t>(iPhoneMirror::Result::Ok);
}

std::int32_t IM_CALL im_media_cast_get_request(iPhoneMirror::MediaCastRequest*) {
    return not_implemented(L"URL video request", L"P6, after WP6");
}

std::int32_t IM_CALL im_media_cast_set_playback_state(std::uint64_t, double,
    double, double) {
    return not_implemented(L"URL video playback state", L"P6, after WP6");
}

std::int32_t IM_CALL im_media_cast_request_stop() {
    return not_implemented(L"URL video stop", L"P6, after WP6");
}

std::int32_t IM_CALL im_linux_reset_device(const wchar_t* serial) {
    if (serial == nullptr || *serial == L'\0')
        return fail(iPhoneMirror::Result::InvalidArgument, L"serial must not be null");
    std::scoped_lock lock(capture_mutex);
    if (capture_session) {
        return fail(iPhoneMirror::Result::SessionAlreadyExists,
            L"A capture session is already running");
    }
    try {
        iPhoneMirror::transport::AppleUsbIdentity identity;
        identity.serial = iPhoneMirror::text::wide_to_utf8(serial);
        iPhoneMirror::transport::QtUsbContext context(false);
        const auto target = context.find_apple_device(identity, false);
        if (!target)
            return fail(iPhoneMirror::Result::DeviceNotFound, L"Device not found");

        libusb_device** devices{};
        const auto count = libusb_get_device_list(context.native(), &devices);
        int result = LIBUSB_ERROR_NO_DEVICE;
        for (ssize_t index = 0; index < count; ++index) {
            if (libusb_get_bus_number(devices[index]) != target->bus ||
                libusb_get_device_address(devices[index]) != target->address)
                continue;
            libusb_device_handle* handle{};
            result = libusb_open(devices[index], &handle);
            if (result == LIBUSB_SUCCESS) {
                result = libusb_reset_device(handle);
                libusb_close(handle);
            }
            break;
        }
        if (count >= 0) libusb_free_device_list(devices, 1);
        iPhoneMirror::logging::write(std::format("usb_device_reset result={}",
            libusb_error_name(result)));
        // NOT_FOUND means the device re-enumerated, which is the point.
        if (result != LIBUSB_SUCCESS && result != LIBUSB_ERROR_NOT_FOUND) {
            return fail(iPhoneMirror::Result::TransportUnavailable,
                L"USB device reset failed");
        }
        last_error.clear();
        return static_cast<std::int32_t>(iPhoneMirror::Result::Ok);
    } catch (const std::exception& error) {
        return fail(iPhoneMirror::Result::InternalError,
            iPhoneMirror::text::utf8_to_wide(error.what()));
    }
}

namespace iPhoneMirror::linux_bridge {

std::shared_ptr<const media::DecodedFrame> latest_render_frame() {
    std::scoped_lock lock(capture_mutex);
    return capture_session ? capture_session->next_render_frame() : nullptr;
}

} // namespace iPhoneMirror::linux_bridge
