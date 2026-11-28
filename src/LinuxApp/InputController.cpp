// SPDX-License-Identifier: GPL-3.0-only

#include "InputController.h"

#include <QClipboard>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcessEnvironment>
#include <QStandardPaths>
#include <QUuid>
#include <QtEndian>

#include <algorithm>
#include <utility>

namespace {

constexpr int MoveIntervalMs = 8;
constexpr int ScrollIdleMs = 140;
constexpr int StopTimeoutMs = 6000;
constexpr int MaximumRetries = 3;
constexpr int RetryDelayMs = 3000;
constexpr int MaximumRetryDelayMs = 15000;
constexpr int MirrorRetryMs = 3000;
constexpr qsizetype MaximumEventBytes = 8 * 1024 * 1024;
constexpr qsizetype MaximumPasteCharacters = 100000;

// HID Consumer page buttons, as the bridge's button service names them.
constexpr int ConsumerPage = 0x0C;
constexpr int HomeButton = 0x40;
constexpr int LockButton = 0x30;
constexpr int VolumeUpButton = 0xE9;
constexpr int VolumeDownButton = 0xEA;

constexpr int LeftCommandUsage = 227;
constexpr int SpaceUsage = 44;
constexpr int ChordHoldMs = 60;

[[nodiscard]] qreal unit(qreal value) { return std::clamp(value, 0.0, 1.0); }

} // namespace

InputController::InputController(QString program, QStringList arguments,
    QString logPath, QObject* parent)
    : QObject(parent), program_(std::move(program)),
      arguments_(std::move(arguments)), log_path_(std::move(logPath)) {
    retry_.setSingleShot(true);
    connect(&retry_, &QTimer::timeout, this, &InputController::update);
    move_.setSingleShot(true);
    move_.setTimerType(Qt::PreciseTimer);
    connect(&move_, &QTimer::timeout, this, &InputController::flushMove);
    scroll_end_.setSingleShot(true);
    connect(&scroll_end_, &QTimer::timeout, this, &InputController::endScroll);
    mirror_retry_.setSingleShot(true);
    connect(&mirror_retry_, &QTimer::timeout, this,
        &InputController::requestMirror);
}

InputController::~InputController() { shutdown(); }

void InputController::setEnabled(bool enabled) {
    if (enabled_ == enabled) return;
    // Nothing may stay held on the device once control is off.
    if (!enabled) releaseAll();
    enabled_ = enabled;
    // Over Wi-Fi the helper keeps running for the picture.
    if (!wireless_) {
        blocked_ = false;
        failures_ = 0;
        update();
    }
    emit changed();
}

void InputController::setWirelessCommand(QStringList arguments,
    QProcessEnvironment extra) {
    wireless_arguments_ = std::move(arguments);
    wireless_environment_ = std::move(extra);
}

void InputController::setWireless(bool wireless) {
    if (wireless_ == wireless) return;
    stop();
    wireless_ = wireless;
    blocked_ = false;
    failures_ = 0;
    update();
    emit changed();
}

void InputController::setDevice(const QString& serial) {
    if (serial_ == serial) return;
    stop();
    serial_ = serial;
    blocked_ = false;
    failures_ = 0;
    update();
}

void InputController::retry() {
    blocked_ = false;
    failures_ = 0;
    stop();
    update();
}

void InputController::update() {
    if (!enabled_ && !wireless_) {
        stop();
        setState(State::Off, {});
    } else if (serial_.isEmpty() && !wireless_) {
        setState(State::Waiting, tr("Control starts when the picture is live."));
    } else if (!blocked_ && !process_ && !retry_.isActive()) {
        start();
    }
}

void InputController::start() {
    process_ = std::make_unique<QProcess>();
    buffer_.clear();
    sequence_ = 0;
    auto environment = QProcessEnvironment::systemEnvironment();
    // The bridge caches developer images under this name; without it they would
    // land in the shared temporary directory.
    const auto cache = QDir(QStandardPaths::writableLocation(
        QStandardPaths::GenericCacheLocation)).filePath("iphonemirror");
    if (QDir().mkpath(cache)) environment.insert("LOCALAPPDATA", cache);
    environment.insert("PYTHONDONTWRITEBYTECODE", "1");
    environment.insert("PYTHONUNBUFFERED", "1");
    if (wireless_) environment.insert(wireless_environment_);
    process_->setProcessEnvironment(environment);
    if (log_path_.isEmpty()) {
        process_->setStandardErrorFile(QProcess::nullDevice());
    } else {
        // Created first so that it is private from the first byte.
        QFile log(log_path_);
        if (log.open(QIODevice::WriteOnly | QIODevice::Truncate))
            log.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
        process_->setStandardErrorFile(log_path_, QIODevice::Append);
    }
    connect(process_.get(), &QProcess::readyReadStandardOutput, this,
        &InputController::readEvents);
    connect(process_.get(), &QProcess::finished, this,
        &InputController::finished);
    connect(process_.get(), &QProcess::errorOccurred, this,
        [this](QProcess::ProcessError error) {
            if (error != QProcess::FailedToStart) return;
            process_.release()->deleteLater();
            blocked_ = true;
            setState(State::Blocked, tr("The control helper is not installed. "
                "Run scripts/linux/setup-control.sh."));
        });
    setState(State::Starting, wireless_
        ? tr("Looking for your iPhone. Keep it awake and on this network.")
        : tr("Starting control…"));
    QStringList arguments = wireless_ ? wireless_arguments_ : arguments_;
    if (!wireless_) arguments << "--usb";
    // Without a device named, the Wi-Fi helper uses the saved pairing.
    if (!serial_.isEmpty()) arguments << "--udid" << serial_;
    process_->start(program_, arguments);
}

// Closing its input is how the bridge is asked to release everything and exit.
void InputController::stop() {
    retry_.stop();
    move_.stop();
    scroll_end_.stop();
    mirror_retry_.stop();
    mirror_request_.clear();
    mirror_problem_.clear();
    if (process_) {
        releaseAll();
        auto* process = process_.release();
        process->disconnect(this);
        process->closeWriteChannel();
        connect(process, &QProcess::finished, process, &QObject::deleteLater);
        QTimer::singleShot(StopTimeoutMs, process, &QProcess::kill);
        if (process->state() == QProcess::NotRunning) process->deleteLater();
        state_ = State::Off;
        emit sessionEnded();
    }
    touching_ = false;
    scrolling_ = false;
    move_pending_ = false;
    keys_.clear();
}

void InputController::shutdown() {
    retry_.stop();
    mirror_retry_.stop();
    if (process_) {
        releaseAll();
        enabled_ = false;
        process_->disconnect(this);
        process_->closeWriteChannel();
        if (!process_->waitForFinished(StopTimeoutMs)) {
            process_->kill();
            (void)process_->waitForFinished(1000);
        }
        process_.reset();
    }
    enabled_ = false;
    state_ = State::Off;
}

void InputController::setState(State state, const QString& message) {
    if (state == state_ && message == message_) return;
    if (message != message_ && !message.isEmpty())
        qInfo().noquote() << "control:" << message;
    state_ = state;
    message_ = message;
    emit changed();
}

void InputController::readEvents() {
    if (!process_) return;
    buffer_ += process_->readAllStandardOutput();
    for (auto end = buffer_.indexOf('\n'); end >= 0;
        end = buffer_.indexOf('\n')) {
        const auto line = buffer_.left(end);
        buffer_.remove(0, end + 1);
        handleEvent(line);
        if (!process_) return;
    }
    if (buffer_.size() > MaximumEventBytes) buffer_.clear();
}

void InputController::handleEvent(const QByteArray& line) {
    const auto event = QJsonDocument::fromJson(line).object();
    const auto type = event.value("event").toString();
    const auto code = event.value("code").toString();
    // Events can carry device clipboard text, so only codes are ever printed.
    if (type == "ready") {
        if (!event.value("gateOpen").toBool()) return;
        failures_ = 0;
        setState(State::Ready, tr("Control is on."));
        if (wireless_) {
            generation_ = event.value("generation").toInteger();
            mirror_request_.clear();
            requestMirror();
        }
    } else if (type == "hub_result") {
        mirrorAnswered(event);
    } else if (wireless_ && code == "wireless_mirror_ended") {
        emit sessionEnded();
        mirror_retry_.start(MirrorRetryMs);
    } else if (type == "user_action_required") {
        blocked_ = true;
        setState(State::Blocked, code == "developer_mode_revealed"
            ? tr("On the iPhone, open Settings → Privacy & Security → "
                 "Developer Mode, turn it on, restart and confirm. Then retry.")
            : code == "wireless_pairing_required"
            ? tr("Connect the iPhone with the cable once and turn control on, "
                 "then retry.")
            : tr("Your iPhone needs attention (%1). Then retry.").arg(code));
    } else if (type == "error") {
        qWarning().noquote() << "control error:" << code;
        if (code == "developer_mode_required") {
            blocked_ = true;
            setState(State::Blocked, tr("Turn on Developer Mode on the iPhone, "
                "then retry."));
        } else if (code == "apple_device_not_trusted" ||
            code == "apple_device_locked" || code == "device_locked") {
            blocked_ = true;
            setState(State::Blocked,
                tr("Unlock the iPhone and trust this computer, then retry."));
        } else {
            message_ = tr("Control failed (%1).").arg(code);
            emit changed();
        }
    } else if (type == "status" && state_ != State::Blocked) {
        if (code == "checking_developer_environment") {
            setState(State::Starting, tr("Checking developer mode…"));
        } else if (code.contains("developer_image") || code.contains("cryptex") ||
            code.contains("personaliz")) {
            setState(State::Starting,
                tr("Preparing the developer image. This can take a minute…"));
        } else if (code.contains("recover") || code.contains("reconnect") ||
            code == "terminated") {
            setState(State::Starting, tr("Reconnecting control…"));
        } else if (state_ != State::Ready) {
            setState(State::Starting, wireless_
                ? tr("Connecting to your iPhone…") : tr("Starting control…"));
        }
    }
}

void InputController::finished() {
    if (!process_) return;
    readEvents();
    if (!process_) return;
    process_.release()->deleteLater();
    touching_ = false;
    scrolling_ = false;
    keys_.clear();
    mirror_retry_.stop();
    mirror_request_.clear();
    if (state_ == State::Ready) state_ = State::Starting;
    emit sessionEnded();
    if (blocked_) {
        emit changed();
        return;
    }
    // Over Wi-Fi the device may simply be out of reach for a while.
    if (++failures_ > MaximumRetries && !wireless_) {
        blocked_ = true;
        const auto reason = message_.isEmpty() ? tr("Control stopped.") : message_;
        setState(State::Blocked, tr("%1 Retry to try again.").arg(reason));
        return;
    }
    setState(State::Starting, wireless_
        ? tr("Cannot reach the iPhone. Wake it and keep it on this network.")
        : tr("Restarting control…"));
    retry_.start(std::min(MaximumRetryDelayMs, RetryDelayMs * failures_));
}

void InputController::send(const QString& kind, QJsonObject message) {
    if (ready()) write(kind, std::move(message));
}

void InputController::write(const QString& kind, QJsonObject message) {
    if (!process_) return;
    message.insert("schema", "iphoneMirror.touch.v2");
    message.insert("kind", kind);
    message.insert("seq", static_cast<qint64>(sequence_++));
    const auto body = QJsonDocument(message).toJson(QJsonDocument::Compact);
    QByteArray frame(4, '\0');
    qToLittleEndian(static_cast<quint32>(body.size()), frame.data());
    process_->write(frame + body);
}

// Asks the helper for the screen and sound of the current connection.
void InputController::requestMirror() {
    if (!wireless_ || state_ != State::Ready || !mirror_request_.isEmpty())
        return;
    const auto unique = [] {
        return QUuid::createUuid().toString(QUuid::Id128);
    };
    mirror_request_ = unique();
    write("hub_request", {{"requestId", mirror_request_},
        {"generation", generation_}, {"action", "mirror_start"},
        {"arguments", QJsonObject{
            {"pipe", "iPhoneMirror.CoreDevice." + unique()}}}});
}

void InputController::mirrorAnswered(const QJsonObject& event) {
    if (mirror_request_.isEmpty() ||
        event.value("requestId").toString() != mirror_request_) return;
    mirror_request_.clear();
    const auto code = event.value("code").toString();
    QString problem;
    bool again = true;
    if (event.value("success").toBool() || code == "COREDEVICE_MIRROR_BUSY") {
        again = false;
    } else if (code == "COREDEVICE_MIRROR_UNSUPPORTED") {
        problem = tr("Mirroring over Wi-Fi needs iOS 27 or later.");
        again = false;
    } else if (code == "DECODER_MISSING") {
        problem = tr("The wireless decoder is not installed. Run "
            "scripts/linux/setup-wireless.sh, then reconnect.");
        again = false;
    } else if (code == "COREDEVICE_MIRROR_NO_FRAME") {
        problem = tr("No picture yet. Unlock your iPhone.");
    } else {
        problem = tr("The picture could not start (%1). Trying again…").arg(code);
    }
    if (!problem.isEmpty()) qWarning().noquote() << "mirroring:" << code;
    if (problem != mirror_problem_) {
        mirror_problem_ = problem;
        emit changed();
    }
    if (again) mirror_retry_.start(MirrorRetryMs);
}

void InputController::sendTouch(const char* action, const QPointF& position) {
    send("touch_batch", {{"points", QJsonArray{QJsonObject{
        {"pointerId", 0}, {"action", action},
        {"normalizedX", position.x()}, {"normalizedY", position.y()}}}}});
}

void InputController::touchDown(qreal x, qreal y) {
    if (!ready()) return;
    endScroll();
    if (touching_) touchUp(contact_.x(), contact_.y());
    contact_ = {unit(x), unit(y)};
    touching_ = true;
    sendTouch("down", contact_);
}

void InputController::touchMove(qreal x, qreal y) {
    if (!touching_) return;
    contact_ = {unit(x), unit(y)};
    pending_move_ = contact_;
    move_pending_ = true;
    if (!move_.isActive()) flushMove();
}

void InputController::flushMove() {
    if (!move_pending_ || !touching_) return;
    move_pending_ = false;
    sendTouch("move", pending_move_);
    move_.start(MoveIntervalMs);
}

void InputController::touchUp(qreal x, qreal y) {
    if (!touching_) return;
    flushMove();
    move_.stop();
    move_pending_ = false;
    touching_ = false;
    contact_ = {unit(x), unit(y)};
    sendTouch("up", contact_);
}

void InputController::scroll(qreal x, qreal y, qreal dx, qreal dy) {
    if (!ready() || (touching_ && !scrolling_)) return;
    const QPointF travel(dx, dy);
    // A drag that would leave the screen is ended, and a new one starts at the
    // pointer.
    if (scrolling_) {
        const auto next = contact_ + travel;
        if (next.x() < 0.02 || next.x() > 0.98 || next.y() < 0.08 ||
            next.y() > 0.92) endScroll();
    }
    if (!scrolling_) {
        // Starting away from the edges keeps system edge gestures out of it.
        contact_ = {std::clamp(x, 0.1, 0.9), std::clamp(y, 0.2, 0.8)};
        touching_ = true;
        scrolling_ = true;
        sendTouch("down", contact_);
    }
    touchMove(contact_.x() + travel.x(), contact_.y() + travel.y());
    scroll_end_.start(ScrollIdleMs);
}

void InputController::endScroll() {
    scroll_end_.stop();
    if (!scrolling_) return;
    scrolling_ = false;
    touchUp(contact_.x(), contact_.y());
}

void InputController::sendKeys() {
    QJsonArray usages;
    for (const int usage : std::as_const(keys_)) usages.append(usage);
    send("keyboard_batch", {{"usages", usages}});
}

bool InputController::key(quint32 scanCode, bool pressed) {
    if (!ready()) return false;
    const int usage = hidUsage(scanCode);
    if (usage == 0) return false;
    // The message always lists every key that is down.
    if (pressed) {
        if (keys_.contains(usage) || keys_.size() >= 30) return true;
        keys_.append(usage);
    } else if (!keys_.removeOne(usage)) {
        return true;
    }
    sendKeys();
    return true;
}

void InputController::releaseAll() {
    endScroll();
    if (touching_) touchUp(contact_.x(), contact_.y());
    if (!keys_.isEmpty()) {
        keys_.clear();
        sendKeys();
    }
}

void InputController::pressButton(int usage, int holdMs) {
    if (!ready()) return;
    const auto event = [this, usage](const char* state) {
        send("button_event", {{"usagePage", ConsumerPage}, {"usageCode", usage},
            {"state", state}});
    };
    event("down");
    QTimer::singleShot(holdMs, this, [event] { event("up"); });
}

void InputController::home() { pressButton(HomeButton, 60); }
// The device ignores a very short side button press.
void InputController::lockButton() { pressButton(LockButton, 500); }
void InputController::volumeUp() { pressButton(VolumeUpButton, 60); }
void InputController::volumeDown() { pressButton(VolumeDownButton, 60); }

void InputController::appSwitcher() {
    send("button_event", {{"usagePage", ConsumerPage}, {"usageCode", HomeButton},
        {"state", "double_press"}});
}

// Command+Space, as an attached keyboard would send it.
void InputController::search() {
    if (!ready()) return;
    // The shortcut's own keys may already be down on the device.
    releaseAll();
    keys_ = {LeftCommandUsage};
    sendKeys();
    keys_.append(SpaceUsage);
    sendKeys();
    QTimer::singleShot(ChordHoldMs, this, [this] {
        keys_.removeOne(SpaceUsage);
        keys_.removeOne(LeftCommandUsage);
        sendKeys();
    });
}

void InputController::paste() {
    if (!ready()) return;
    const auto text = QGuiApplication::clipboard()->text();
    if (text.isEmpty() || text.size() > MaximumPasteCharacters) return;
    // Let go of the shortcut's own keys first.
    releaseAll();
    send("paste_text", {{"text", text}});
}

// XKB scan codes are Linux input codes plus 8. Control maps to Command so that
// the usual desktop shortcuts (Ctrl+C, Ctrl+A, Ctrl+Z) work on the device.
int InputController::hidUsage(quint32 scanCode) noexcept {
    if (scanCode < 8) return 0;
    const quint32 code = scanCode - 8;
    // Indexed by Linux input code, 1 (Escape) to 88 (F12).
    static constexpr int Main[] = {
        0, 41, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 45, 46, 42, 43,
        20, 26, 8, 21, 23, 28, 24, 12, 18, 19, 47, 48, 40, LeftCommandUsage,
        4, 22, 7, 9, 10, 11, 13, 14, 15, 51, 52, 53, 225, 49,
        29, 27, 6, 25, 5, 17, 16, 54, 55, 56, 229, 85, 226, 44, 57,
        58, 59, 60, 61, 62, 63, 64, 65, 66, 67, 83, 71,
        95, 96, 97, 86, 92, 93, 94, 87, 89, 90, 91, 98, 99,
        0, 0, 100, 68, 69};
    if (code < std::size(Main)) return Main[code];
    switch (code) {
    case 96: return 88;   // keypad Enter
    case 97: return 228;  // right Control
    case 98: return 84;   // keypad divide
    case 100: return 230; // right Alt
    case 102: return 74;  // Home
    case 103: return 82;  // Up
    case 104: return 75;  // Page Up
    case 105: return 80;  // Left
    case 106: return 79;  // Right
    case 107: return 77;  // End
    case 108: return 81;  // Down
    case 109: return 78;  // Page Down
    case 110: return 73;  // Insert
    case 111: return 76;  // Delete
    case 125: return LeftCommandUsage; // left Meta
    case 126: return 231; // right Meta
    default: return 0;
    }
}
