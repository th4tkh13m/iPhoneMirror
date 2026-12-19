// SPDX-License-Identifier: GPL-3.0-only
//
// iPhone Mirror for Linux: a window showing the screen of a USB-connected iPhone.

#include "BluetoothControl.h"
#include "CaptureController.h"
#include "InputController.h"
#include "MirrorItem.h"
#include "WirelessMedia.h"

#include "iPhoneMirror/CoreApi.h"
#include "iPhoneMirror/LinuxExternalMedia.h"
#include "iPhoneMirror/LinuxPreviewApi.h"

#include <QCommandLineParser>
#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QLockFile>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickGraphicsConfiguration>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QSettings>
#include <QSocketNotifier>
#include <QStandardPaths>
#include <QTimer>
#include <QVulkanInstance>

#include <sys/socket.h>
#include <unistd.h>

#include <csignal>
#include <cstdio>

namespace {

int signal_pipe[2]{-1, -1};

void forward_signal(int) {
    const char byte = 1;
    // Only async-signal-safe work here; the event loop does the rest.
    [[maybe_unused]] const auto written = ::write(signal_pipe[0], &byte, 1);
}

// Actions the QML needs that belong to neither the picture nor the session.
class AppActions final : public QObject {
    Q_OBJECT
public:
    QQuickWindow* window{};
    MirrorItem* mirror{};

    Q_INVOKABLE void screenshot() {
        if (!window || !mirror || !mirror->hasPicture()) return;
        const auto grabbed = window->grabWindow();
        const auto scale = grabbed.devicePixelRatio();
        const auto local = mirror->pictureRect();
        const auto area = QRectF(mirror->mapRectToScene(local).topLeft() * scale,
            local.size() * scale).toAlignedRect().intersected(grabbed.rect());
        const auto folder = QDir(QStandardPaths::writableLocation(
            QStandardPaths::PicturesLocation)).filePath("iPhoneMirror");
        const auto path = QDir(folder).filePath(QDateTime::currentDateTime()
            .toString("'iPhone-'yyyyMMdd-HHmmss-zzz'.png'"));
        const bool saved = !area.isEmpty() && QDir().mkpath(folder) &&
            grabbed.copy(area).save(path);
        emit notice(saved ? tr("Saved to %1").arg(path)
                          : tr("Could not save the screenshot"));
        qInfo().noquote() << "screenshot" << (saved ? path : QString("failed"));
    }

signals:
    void notice(const QString& text);
};

// The per-user state folder, $XDG_STATE_HOME/iPhoneMirror. Qt names it from 6.7
// on; older Qt follows the same XDG rule here.
[[nodiscard]] QString state_folder() {
#if QT_VERSION >= QT_VERSION_CHECK(6, 7, 0)
    const auto base = QStandardPaths::writableLocation(
        QStandardPaths::GenericStateLocation);
#else
    auto base = qEnvironmentVariable("XDG_STATE_HOME");
    if (base.isEmpty() || QDir::isRelativePath(base))
        base = QDir::home().filePath(".local/state");
#endif
    return QDir(base).filePath("iPhoneMirror");
}

// Core logs next to other per-user state instead of in the shared /tmp.
void keep_log_private() {
    if (qEnvironmentVariableIsSet("IPHONE_MIRROR_LOG_FILE")) return;
    const auto folder = state_folder();
    if (!QDir().mkpath(folder)) return;
    QFile::setPermissions(folder, QFileDevice::ReadOwner |
        QFileDevice::WriteOwner | QFileDevice::ExeOwner);
    qputenv("IPHONE_MIRROR_LOG_FILE",
        QFile::encodeName(QDir(folder).filePath("core.log")));
}

// Test support: shows each "WIDTHxHEIGHT:path" image in turn, as a rotating
// device would.
bool show_test_images(MirrorItem& mirror, const QStringList& images) {
    for (int index = 0; index < images.size(); ++index) {
        const auto separator = images[index].indexOf(':');
        const auto parts = images[index].left(separator).split('x');
        if (separator < 0 || parts.size() != 2) return false;
        const QSize size(parts[0].toInt(), parts[1].toInt());
        const auto path = images[index].mid(separator + 1);
        if (index == 0) {
            if (!mirror.setTestImage(path, size)) return false;
        } else {
            QTimer::singleShot(index * 3000, &mirror, [&mirror, path, size] {
                (void)mirror.setTestImage(path, size);
            });
        }
    }
    return true;
}

// Test support: walks through the window states, saving what each looks like.
void exercise_window(QQuickWindow& window, MirrorItem& mirror,
    const QString& folder) {
    const auto at = [&](int ms, const char* name, auto change) {
        QTimer::singleShot(ms, &window, [&window, change] { change(window); });
        QTimer::singleShot(ms + 1200, &window,
            [&window, &mirror, folder, label = QString(name)] {
                const auto grabbed = window.grabWindow();
                grabbed.save(QDir(folder).filePath(label + ".png"));
                std::printf("window %s size=%dx%d picture=%d render=%dx%d\n",
                    qPrintable(label), window.width(), window.height(),
                    mirror.hasPicture() ? 1 : 0, mirror.renderSize().width(),
                    mirror.renderSize().height());
                std::fflush(stdout);
            });
    };
    at(500, "1-initial", [](QQuickWindow&) {});
    at(3600, "2-second", [](QQuickWindow&) {});
    at(6600, "3-third", [](QQuickWindow&) {});
    at(8600, "4-borderless",
        [](QQuickWindow& w) { w.setProperty("borderless", true); });
    at(10600, "5-resized", [](QQuickWindow& w) { w.resize(300, 650); });
    at(12600, "6-fullscreen", [](QQuickWindow& w) { w.showFullScreen(); });
    at(14600, "7-restored", [](QQuickWindow& w) {
        w.showNormal();
        w.setProperty("borderless", false);
    });
}

// The control bridge: its interpreter and script. Either can be overridden for
// development.
[[nodiscard]] QString bridge_python() {
    const auto chosen = qEnvironmentVariable("IPHONEMIRROR_BRIDGE_PYTHON");
    if (!chosen.isEmpty()) return chosen;
    return QDir(QStandardPaths::writableLocation(
        QStandardPaths::GenericDataLocation))
        .filePath("iphonemirror/venv/bin/python");
}

[[nodiscard]] QString bridge_script() {
    const auto chosen = qEnvironmentVariable("IPHONEMIRROR_BRIDGE");
    if (!chosen.isEmpty()) return chosen;
    const auto installed = QDir(QCoreApplication::applicationDirPath())
        .filePath("../share/iphonemirror/bridge/usb_touch_bridge.py");
    if (QFile::exists(installed)) return QDir::cleanPath(installed);
    return QStringLiteral(IPHONEMIRROR_BRIDGE_SOURCE);
}

[[nodiscard]] QString wireless_script() {
    const auto chosen = qEnvironmentVariable("IPHONEMIRROR_WIRELESS_BRIDGE");
    if (!chosen.isEmpty()) return chosen;
    const auto installed = QDir(QCoreApplication::applicationDirPath())
        .filePath("../share/iphonemirror/linux_wireless/wireless_bridge.py");
    if (QFile::exists(installed)) return QDir::cleanPath(installed);
    return QStringLiteral(IPHONEMIRROR_WIRELESS_SOURCE);
}

[[nodiscard]] QString wireless_decoder() {
    const auto chosen = qEnvironmentVariable("IPHONEMIRROR_DECODER");
    if (!chosen.isEmpty()) return chosen;
    // One built by scripts/linux/setup-wireless.sh wins over the one a
    // packaged build ships next to the app.
    const auto built = QDir(QStandardPaths::writableLocation(
        QStandardPaths::GenericDataLocation))
        .filePath("iphonemirror/decoder/iphonemirror-wireless-decoder");
    if (QFile::exists(built)) return built;
    const auto bundled = QDir(QCoreApplication::applicationDirPath())
        .filePath("../libexec/iphonemirror/iphonemirror-wireless-decoder");
    if (QFile::exists(bundled)) return QDir::cleanPath(bundled);
    return built;
}

[[nodiscard]] QString bridge_log() {
    const auto folder = state_folder();
    return QDir().mkpath(folder) ? QDir(folder).filePath("bridge.log")
                                 : QString();
}

} // namespace

int main(int argc, char** argv) {
    // The picture is shared between Vulkan devices, so the window must use Vulkan.
    QQuickWindow::setGraphicsApi(QSGRendererInterface::Vulkan);
    QQuickWindow::setDefaultAlphaBuffer(true);

    QGuiApplication application(argc, argv);
    // Names the settings file, ~/.config/iPhoneMirror/iPhoneMirror.conf.
    application.setOrganizationName("iPhoneMirror");
    application.setApplicationName("iPhoneMirror");
    application.setApplicationDisplayName("iPhone Mirror");
    application.setDesktopFileName("iphonemirror");

    QCommandLineParser parser;
    parser.setApplicationDescription(
        "Shows the screen of an iPhone or iPad, over USB or Wi-Fi.");
    parser.addHelpOption();
    const QCommandLineOption device("device",
        "Mirror only the device with this identifier.", "udid");
    const QCommandLineOption stats("stats",
        "Print frame statistics every two seconds.");
    const QCommandLineOption quitAfter("quit-after",
        "Quit after this many seconds (for testing).", "seconds");
    const QCommandLineOption testImage("test-image",
        "Show a raw NV12 file instead of a device (for testing). Repeat to "
        "switch images every few seconds.", "WIDTHxHEIGHT:path");
    const QCommandLineOption testWindow("test-window",
        "Cycle the window states and save a picture of each into this folder "
        "(for testing).", "folder");
    const QCommandLineOption control("control",
        "Turn on control of the device.");
    const QCommandLineOption wireless("wireless",
        "Mirror over Wi-Fi a device that was paired with the cable.");
    parser.addOptions({device, control, wireless, stats, quitAfter, testImage,
        testWindow});
    parser.process(application);

    // Two copies would fight over the same USB interface.
    QLockFile lock(QDir(QStandardPaths::writableLocation(
        QStandardPaths::RuntimeLocation)).filePath("iphonemirror.lock"));
    lock.setStaleLockTime(0);
    if (!lock.tryLock()) {
        std::fprintf(stderr, "iPhone Mirror is already running.\n");
        return 1;
    }

    keep_log_private();
    if (im_initialize() != 0) {
        std::fprintf(stderr, "Core could not be initialized.\n");
        return 1;
    }

    QVulkanInstance vulkan;
    vulkan.setApiVersion(QVersionNumber(1, 2));
    vulkan.setExtensions(QQuickGraphicsConfiguration::preferredInstanceExtensions());
    if (!vulkan.create()) {
        std::fprintf(stderr, "Vulkan is unavailable (error %d).\n",
            static_cast<int>(vulkan.errorCode()));
        im_shutdown();
        return 1;
    }

    int exit_code = 1;
    {
        if (qEnvironmentVariableIsEmpty("QT_QUICK_CONTROLS_STYLE"))
            QQuickStyle::setStyle("Fusion");
        qmlRegisterType<MirrorItem>("iPhoneMirror", 1, 0, "MirrorView");
        CaptureController controller(parser.value(device));
        WirelessMedia media(QStandardPaths::writableLocation(
            QStandardPaths::RuntimeLocation), {
            [](const std::uint8_t* data, std::uint32_t size,
                std::uint32_t width, std::uint32_t height, bool fullRange) {
                (void)im_linux_external_video(data, size, width, height,
                    fullRange ? 1 : 0);
            },
            [](const std::uint8_t* data, std::uint32_t size) {
                (void)im_linux_external_audio(data, size);
            }});
        InputController input(bridge_python(), {bridge_script()}, bridge_log());
        QProcessEnvironment wirelessEnvironment;
        wirelessEnvironment.insert("IPHONEMIRROR_MEDIA_DIR", media.directory());
        wirelessEnvironment.insert("IPHONEMIRROR_DECODER", wireless_decoder());
        input.setWirelessCommand({wireless_script()}, wirelessEnvironment);
        // The device changes first, so a switch starts the right helper once.
        QObject::connect(&controller, &CaptureController::changed, &input, [&] {
            input.setDevice(controller.device());
            input.setWireless(controller.wireless());
        });
        QObject::connect(&controller,
            &CaptureController::wirelessReconnectRequested, &input,
            &InputController::retry);
        // A finished connection takes its picture with it.
        quint64 earlierFrames = 0;
        QObject::connect(&input, &InputController::sessionEnded, &controller, [&] {
            earlierFrames = media.videoFrames();
            media.setOpen(false);
            im_linux_external_close();
            media.setOpen(controller.wireless());
        });
        QTimer wirelessWatch;
        QObject::connect(&wirelessWatch, &QTimer::timeout, &controller, [&] {
            if (!controller.wireless()) return;
            media.setOpen(true);
            const auto problem = !input.mirrorProblem().isEmpty()
                ? input.mirrorProblem() : !input.connected() ? input.message()
                : QStringLiteral("Waiting for the picture…");
            controller.setWirelessStatus(input.connected() &&
                media.videoFrames() > earlierFrames, media.listening() ? problem
                    : QStringLiteral("Cannot open the media sockets."));
        });
        wirelessWatch.start(250);
        QObject::connect(&controller, &CaptureController::wirelessChanged,
            &controller, [&] {
                if (controller.wireless()) return;
                media.setOpen(false);
                im_linux_external_close();
            });
        BluetoothControl bluetooth;
        AppActions actions;
        QQmlApplicationEngine engine;
        engine.rootContext()->setContextProperty("controller", &controller);
        engine.rootContext()->setContextProperty("app", &actions);
        engine.rootContext()->setContextProperty("input", &input);
        engine.rootContext()->setContextProperty("bluetooth", &bluetooth);
        engine.load(QUrl("qrc:/ui/Main.qml"));
        auto* window = engine.rootObjects().isEmpty() ? nullptr
            : qobject_cast<QQuickWindow*>(engine.rootObjects().constFirst());
        auto* mirror = window ? window->findChild<MirrorItem*>("mirror") : nullptr;
        if (!mirror) {
            std::fprintf(stderr, "The interface could not be loaded.\n");
        } else {
            actions.window = window;
            actions.mirror = mirror;

            window->setVulkanInstance(&vulkan);
            QQuickGraphicsConfiguration graphics;
            graphics.setDeviceExtensions({"VK_KHR_external_memory_fd",
                "VK_KHR_external_semaphore_fd"});
            window->setGraphicsConfiguration(graphics);

            QSettings settings;
            controller.setMuted(settings.value("muted", false).toBool());
            const bool overWifi = parser.isSet(wireless) ||
                settings.value("wireless", false).toBool();
            // Off until asked for: it needs Developer Mode on the device.
            input.setEnabled(parser.isSet(control) ||
                settings.value("control", false).toBool());
            window->setProperty("borderless",
                settings.value("borderless", false).toBool());
            bluetooth.setPointerSpeed(
                settings.value("bluetoothPointerSpeed", 5.0).toDouble());
            bluetooth.setLandscapeTurnedLeft(
                settings.value("bluetoothLandscapeLeft", false).toBool());
            // Advertising starts only once the window is up.
            const bool bluetoothOn = settings.value("bluetooth", false).toBool();
            const int height = settings.value("height", 844).toInt();
            window->setHeight(qBound(320, height, 2160));
            window->setWidth(window->height() * 390 / 844);

            // The helper starts once the window is ready for its picture.
            if (!parser.isSet(testImage)) {
                QObject::connect(mirror, &MirrorItem::graphicsReady, &controller,
                    [&controller, overWifi] {
                        if (overWifi) controller.setWireless(true);
                    }, Qt::SingleShotConnection);
                // Capture starts only once Core renders on the window's GPU.
                QObject::connect(mirror, &MirrorItem::graphicsReady, &controller,
                    &CaptureController::start);
            } else if (!show_test_images(*mirror, parser.values(testImage))) {
                std::fprintf(stderr, "Cannot read a test image.\n");
                return 1;
            }
            if (bluetoothOn)
                QTimer::singleShot(0, &bluetooth, [&bluetooth] {
                    bluetooth.setEnabled(true);
                });
            if (parser.isSet(testWindow))
                exercise_window(*window, *mirror, parser.value(testWindow));

            // Stop the session while the window and its device still exist.
            QObject::connect(&application, &QGuiApplication::aboutToQuit,
                &application, [&] {
                    settings.setValue("muted", controller.muted());
                    settings.setValue("control", input.enabled());
                    settings.setValue("bluetooth", bluetooth.enabled());
                    settings.setValue("bluetoothPointerSpeed", bluetooth.pointerSpeed());
                    settings.setValue("bluetoothLandscapeLeft",
                        bluetooth.landscapeTurnedLeft());
                    settings.setValue("wireless", controller.wireless());
                    settings.setValue("borderless",
                        window->property("borderless").toBool());
                    settings.setValue("height",
                        qMax(window->width(), window->height()));
                    // Disappear at once; ending the session takes a moment.
                    window->hide();
                    // No more frames are published while the rest winds down.
                    wirelessWatch.stop();
                    media.setOpen(false);
                    bluetooth.shutdown();
                    input.shutdown();
                    controller.shutdown();
                    im_linux_external_close();
                });

            if (::socketpair(AF_UNIX, SOCK_STREAM, 0, signal_pipe) == 0) {
                auto* notifier = new QSocketNotifier(signal_pipe[1],
                    QSocketNotifier::Read, &application);
                QObject::connect(notifier, &QSocketNotifier::activated,
                    &application, [] { QCoreApplication::quit(); });
                std::signal(SIGINT, forward_signal);
                std::signal(SIGTERM, forward_signal);
                std::signal(SIGHUP, forward_signal);
            }

            QTimer report;
            if (parser.isSet(stats)) {
                QObject::connect(&report, &QTimer::timeout, mirror, [mirror] {
                    iPhoneMirror::CaptureStatus status{};
                    status.struct_size = sizeof status;
                    // Idle between sessions; the counters below still apply.
                    (void)im_get_capture_status(&status);
                    std::printf("stats state=%d source=%dx%d render=%dx%d "
                        "decoded=%llu presented=%llu zero_copy=%llu fps=%.1f "
                        "audio_packets=%llu\n",
                        static_cast<int>(status.state),
                        mirror->sourceSize().width(), mirror->sourceSize().height(),
                        mirror->renderSize().width(), mirror->renderSize().height(),
                        static_cast<unsigned long long>(status.video_frames),
                        static_cast<unsigned long long>(mirror->presentedFrames()),
                        static_cast<unsigned long long>(mirror->zeroCopyFrames()),
                        status.fps,
                        static_cast<unsigned long long>(status.audio_packets));
                    std::fflush(stdout);
                });
                report.start(2000);
            }
            if (parser.isSet(quitAfter)) {
                QTimer::singleShot(parser.value(quitAfter).toInt() * 1000,
                    &application, &QCoreApplication::quit);
            }

            window->show();
            exit_code = application.exec();
        }
        // The engine destroys the window here, releasing the preview first.
    }
    im_linux_preview_close();
    im_shutdown();
    return exit_code;
}

#include "main.moc"
