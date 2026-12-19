// SPDX-License-Identifier: GPL-3.0-only

#include "CaptureController.h"

#include "iPhoneMirror/CoreApi.h"
#include "iPhoneMirror/LinuxDeviceApi.h"
#include "iPhoneMirror/LinuxExternalMedia.h"

#include <QDebug>
#include <QMetaObject>
#include <QThread>

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

namespace {

constexpr int TickMs = 250;
constexpr int ScanIntervalMs = 1500;
// A session that has not produced a first frame by now is not going to.
constexpr int FirstFrameTimeoutMs = 45000;
// Media arriving without any picture is the mark of a session left over from an
// earlier run; ending it properly lets the next one start clean.
constexpr int NoPictureTimeoutMs = 8000;
// Neither picture nor sound arriving is pointed out first, then the session is
// restarted. A picture that merely holds still is normal while sound arrives.
constexpr int StallNoticeMs = 4000;
constexpr int StallRestartMs = 20000;
// Time for the device and usbmuxd to come back after a USB reset.
constexpr int ResetSettleMs = 2500;
constexpr int MaximumRetryDelayMs = 15000;

struct Scan {
    bool ok{};
    QString serial;
    // A device is visible on USB but usbmuxd has not taken it.
    bool unclaimed{};
};

[[nodiscard]] Scan scan_devices(const QString& requested) {
    Scan result;
    std::uint32_t count{};
    if (im_refresh_devices(nullptr, &count) != 0) return result;
    std::vector<iPhoneMirror::DeviceInfo> devices(count + 4);
    count = static_cast<std::uint32_t>(devices.size());
    if (im_refresh_devices(devices.data(), &count) != 0) return result;
    result.ok = true;
    for (std::uint32_t index = 0; index < count; ++index) {
        const auto& device = devices[index];
        const auto serial = QString::fromWCharArray(device.udid);
        if (!requested.isEmpty() &&
            serial.compare(requested, Qt::CaseInsensitive) != 0) continue;
        if (device.state == iPhoneMirror::ConnectionState::UsbPresentNoMux) {
            result.unclaimed = true;
        } else if (device.usb_connected != 0) {
            result.serial = serial;
            break;
        }
    }
    return result;
}

} // namespace

CaptureController::CaptureController(QString requestedSerial, QObject* parent)
    : QObject(parent), requested_serial_(std::move(requestedSerial)) {
    // One thread, so Core's blocking calls never overlap.
    worker_.setMaxThreadCount(1);
    worker_.setExpiryTimeout(-1);
    title_ = tr("Starting…");
    connect(&timer_, &QTimer::timeout, this, &CaptureController::tick);
}

CaptureController::~CaptureController() { shutdown(); }

void CaptureController::start() {
    if (started_ || state_ == State::Closed) return;
    started_ = true;
    wait_ms_ = 0;
    since_.start();
    timer_.start(TickMs);
    if (!wireless_)
        show(tr("Connect your iPhone"), tr("Plug it in with a USB cable."));
}

void CaptureController::shutdown() {
    if (state_ == State::Closed) return;
    timer_.stop();
    state_ = State::Closed;
    emit changed();
    worker_.waitForDone();
    (void)im_stop_capture();
}

void CaptureController::reconnect() {
    if (wireless_) emit wirelessReconnectRequested();
    else if (state_ == State::Running) stop(500);
    else wait_ms_ = 0;
}

void CaptureController::setMuted(bool muted) {
    if (muted_ == muted) return;
    muted_ = muted;
    if (state_ == State::Running) (void)im_set_audio_enabled(muted ? 0 : 1);
    im_linux_external_audio_enabled(muted ? 0 : 1);
    emit mutedChanged();
}

void CaptureController::setWireless(bool wireless) {
    if (wireless_ == wireless || state_ == State::Closed) return;
    wireless_ = wireless;
    wireless_picture_ = false;
    im_linux_external_audio_enabled(muted_ ? 0 : 1);
    emit wirelessChanged();
    if (wireless_) {
        // A running cable session is ended first; other states reach the
        // switch on their next tick.
        if (state_ == State::Running) stop(1);
        else show(tr("Connecting over Wi-Fi…"), wireless_detail_);
    } else if (state_ == State::Wireless) {
        state_ = State::Idle;
        wait_ms_ = 0;
        show(tr("Connect your iPhone"), tr("Plug it in with a USB cable."));
    } else {
        emit changed();
    }
}

void CaptureController::setWirelessStatus(bool picture, const QString& detail) {
    const bool differs = picture != wireless_picture_;
    wireless_picture_ = picture;
    wireless_detail_ = detail;
    if (state_ == State::Wireless)
        show(tr("Connecting over Wi-Fi…"), wireless_detail_);
    else if (differs) emit changed();
}

void CaptureController::show(const QString& title, const QString& detail) {
    if (title != title_ || detail != detail_) {
        qInfo().noquote() << "status:" << title << "-" << detail;
        title_ = title;
        detail_ = detail;
    }
    emit changed();
}

void CaptureController::tick() {
    if (state_ == State::Idle && wireless_) {
        state_ = State::Wireless;
        show(tr("Connecting over Wi-Fi…"), wireless_detail_);
    } else if (state_ == State::Idle && since_.elapsed() >= wait_ms_) scan();
    else if (state_ == State::Running) watch();
}

void CaptureController::scan() {
    state_ = State::Scanning;
    worker_.start([this, requested = requested_serial_] {
        const auto result = scan_devices(requested);
        QMetaObject::invokeMethod(this, [this, result] {
            if (state_ != State::Scanning) return;
            if (wireless_) {
                state_ = State::Idle;
                return;
            }
            if (!result.serial.isEmpty()) {
                begin(result.serial);
                return;
            }
            state_ = State::Idle;
            wait_ms_ = ScanIntervalMs;
            since_.restart();
            if (!result.ok) {
                show(tr("Cannot list devices"),
                    tr("Check that usbmuxd is installed."));
            } else if (result.unclaimed) {
                show(tr("iPhone found, but not ready"),
                    tr("usbmuxd has not taken it. Reconnect the cable."));
            } else {
                failures_ = 0;
                show(tr("Connect your iPhone"), tr("Plug it in with a USB cable."));
            }
        }, Qt::QueuedConnection);
    });
}

void CaptureController::begin(const QString& serial) {
    state_ = State::Starting;
    serial_ = serial;
    show(tr("Connecting…"),
        tr("Unlock your iPhone. Tap Trust if it asks."));
    worker_.start([this, serial = serial.toStdWString()] {
        const auto status = im_start_capture_ex(serial.c_str(), 1);
        const auto error = status == 0 ? QString()
            : QString::fromWCharArray(im_last_error());
        QMetaObject::invokeMethod(this, [this, status, error] {
            if (state_ != State::Starting) return;
            if (wireless_) {
                stop(1);
                return;
            }
            if (status != 0) {
                qWarning().noquote() << "start failed:" << status << error;
                stop(0);
                return;
            }
            state_ = State::Running;
            if (muted_) (void)im_set_audio_enabled(0);
            last_frames_ = 0;
            last_audio_ = 0;
            last_state_ = -1;
            progress_.start();
            emit changed();
        }, Qt::QueuedConnection);
    });
}

void CaptureController::watch() {
    iPhoneMirror::CaptureStatus status{};
    status.struct_size = sizeof status;
    if (im_get_capture_status(&status) != 0) return;
    using iPhoneMirror::CaptureState;
    if (status.video_frames != last_frames_) {
        last_frames_ = status.video_frames;
        progress_.restart();
        failures_ = 0;
        mux_failures_ = 0;
    } else if (last_frames_ != 0 && status.audio_packets != last_audio_) {
        progress_.restart();
    }
    last_audio_ = status.audio_packets;
    if (static_cast<int>(status.state) != last_state_) {
        last_state_ = static_cast<int>(status.state);
        if (last_frames_ == 0) progress_.restart();
    }
    const auto message = QString::fromWCharArray(status.message);
    const bool blocked = message.startsWith(QStringLiteral("DRM_VIDEO_PROTECTED"));
    if (blocked != protected_) {
        protected_ = blocked;
        emit changed();
    }
    if (status.state == CaptureState::Error ||
        status.state == CaptureState::Stopped) {
        qWarning().noquote() << "session ended:" << message << "code"
            << status.error_code;
        const bool lostConfiguration = message.contains(
            QStringLiteral("stable QuickTime USB interface"));
        mux_failures_ = lostConfiguration ? mux_failures_ + 1 : 0;
        stop(0);
        if (mux_failures_ >= 2) {
            show(tr("usbmuxd cannot start screen capture"),
                tr("Your system's usbmuxd (1.1.1) takes the iPhone out of capture "
                   "mode. Run \"sudo ./setup-usbmuxd.sh\" in the iPhone Mirror "
                   "folder, then reconnect the cable."));
        }
    } else if (last_frames_ == 0) {
        const int limit = status.state == CaptureState::Streaming
            ? NoPictureTimeoutMs : FirstFrameTimeoutMs;
        if (progress_.elapsed() > limit) {
            qWarning() << "no video frame within" << limit << "ms";
            // Media without a picture means a leftover session; only a reset
            // clears that one.
            stop(0, status.state == CaptureState::Streaming);
        }
    } else if (progress_.elapsed() > StallRestartMs) {
        qWarning() << "video stalled; restarting the session";
        stop(0, true);
        return;
    }
    const bool stalled = state_ == State::Running && last_frames_ != 0 &&
        progress_.elapsed() > StallNoticeMs;
    if (stalled != stalled_) {
        stalled_ = stalled;
        emit changed();
    }
}

// Stops the session, then waits before scanning again. A zero delay means the
// session failed, and the wait grows while failures repeat.
void CaptureController::stop(int retryDelayMs, bool resetDevice) {
    state_ = State::Stopping;
    protected_ = false;
    stalled_ = false;
    if (retryDelayMs == 0) {
        ++failures_;
        retryDelayMs = std::min(MaximumRetryDelayMs, 2000 * failures_);
        show(tr("Connection lost"), failures_ >= 3
            ? tr("Reconnect the cable. If that does not help, restart the iPhone.")
            : tr("Trying again…"));
    } else {
        show(tr("Reconnecting…"), QString());
    }
    // live() is already false, so the preview leaves the session alone while
    // this holds Core's capture lock.
    worker_.start([this, retryDelayMs, resetDevice,
        serial = serial_.toStdWString()] {
        (void)im_stop_capture();
        if (resetDevice && im_linux_reset_device(serial.c_str()) == 0)
            QThread::msleep(ResetSettleMs);
        QMetaObject::invokeMethod(this, [this, retryDelayMs] {
            if (state_ != State::Stopping) return;
            state_ = State::Idle;
            wait_ms_ = retryDelayMs;
            since_.restart();
        }, Qt::QueuedConnection);
    });
}
