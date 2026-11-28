// SPDX-License-Identifier: GPL-3.0-only
//
// Control of the device. Runs the touch bridge (tools/bridge) as a child
// process, follows its state, and turns window input into its messages. Over
// Wi-Fi the same process also delivers the picture, so it then runs whether or
// not control is on.
//
// Wire format: to the bridge, a 4-byte little-endian length and UTF-8 JSON;
// from the bridge, one JSON object per line.

#pragma once

#include <QByteArray>
#include <QObject>
#include <QPointF>
#include <QProcess>
#include <QProcessEnvironment>
#include <QStringList>
#include <QTimer>

#include <memory>

class InputController final : public QObject {
    Q_OBJECT
    // The user's choice to control the device.
    Q_PROPERTY(bool enabled READ enabled WRITE setEnabled NOTIFY changed)
    // Input is being delivered right now.
    Q_PROPERTY(bool ready READ ready NOTIFY changed)
    // Nothing more happens until the user acts and asks for a retry.
    Q_PROPERTY(bool needsAction READ needsAction NOTIFY changed)
    Q_PROPERTY(QString message READ message NOTIFY changed)

public:
    // How to start the bridge: a program and its leading arguments.
    explicit InputController(QString program, QStringList arguments,
        QString logPath = {}, QObject* parent = nullptr);
    ~InputController() override;

    [[nodiscard]] bool enabled() const noexcept { return enabled_; }
    void setEnabled(bool enabled);
    [[nodiscard]] bool ready() const noexcept {
        return enabled_ && state_ == State::Ready;
    }
    [[nodiscard]] bool needsAction() const noexcept {
        return state_ == State::Blocked;
    }
    [[nodiscard]] QString message() const { return message_; }
    // The helper itself is connected, whether or not control is on.
    [[nodiscard]] bool connected() const noexcept {
        return state_ == State::Ready;
    }
    // Why the picture is not arriving over Wi-Fi; empty when nothing is wrong.
    [[nodiscard]] QString mirrorProblem() const { return mirror_problem_; }

    // How to start the helper for Wi-Fi: its leading arguments and what to add
    // to its environment.
    void setWirelessCommand(QStringList arguments, QProcessEnvironment extra);
    // Switches between the cable and Wi-Fi.
    void setWireless(bool wireless);

    // The device that is being mirrored; empty while there is none.
    void setDevice(const QString& serial);

    // Positions are fractions of the picture, from its top left corner.
    Q_INVOKABLE void touchDown(qreal x, qreal y);
    Q_INVOKABLE void touchMove(qreal x, qreal y);
    Q_INVOKABLE void touchUp(qreal x, qreal y);
    // Wheel travel, as fractions of the picture, performed as a finger drag.
    Q_INVOKABLE void scroll(qreal x, qreal y, qreal dx, qreal dy);

    // `scanCode` is the native (XKB) scan code of the key.
    Q_INVOKABLE bool key(quint32 scanCode, bool pressed);
    Q_INVOKABLE void releaseAll();

    Q_INVOKABLE void home();
    Q_INVOKABLE void appSwitcher();
    // Opens the device's search (Spotlight).
    Q_INVOKABLE void search();
    Q_INVOKABLE void lockButton();
    Q_INVOKABLE void volumeUp();
    Q_INVOKABLE void volumeDown();
    // Types the host clipboard's text on the device.
    Q_INVOKABLE void paste();
    Q_INVOKABLE void retry();

    // Ends the bridge and waits for it, so no contact or key stays held.
    void shutdown();

    // The HID keyboard usage for a scan code, or 0 when there is none.
    [[nodiscard]] static int hidUsage(quint32 scanCode) noexcept;

signals:
    void changed();
    // The helper was stopped or replaced; its picture no longer applies.
    void sessionEnded();

private:
    enum class State { Off, Waiting, Starting, Ready, Blocked };

    void update();
    void start();
    void stop();
    void setState(State state, const QString& message);
    void readEvents();
    void handleEvent(const QByteArray& line);
    void finished();
    void send(const QString& kind, QJsonObject message);
    void write(const QString& kind, QJsonObject message);
    void requestMirror();
    void mirrorAnswered(const QJsonObject& event);
    void sendTouch(const char* action, const QPointF& position);
    void sendKeys();
    void pressButton(int usage, int holdMs);
    void flushMove();
    void endScroll();

    QString program_;
    QStringList arguments_;
    QString log_path_;
    QString serial_;
    std::unique_ptr<QProcess> process_;
    QByteArray buffer_;
    State state_{State::Off};
    QString message_;
    bool enabled_{};
    bool blocked_{};
    int failures_{};
    quint64 sequence_{};
    QTimer retry_;
    // Motion is limited to one report per interval; the latest position wins.
    QTimer move_;
    QPointF pending_move_;
    bool move_pending_{};
    QPointF contact_;
    bool touching_{};
    QTimer scroll_end_;
    bool scrolling_{};
    QList<int> keys_;
    QStringList wireless_arguments_;
    QProcessEnvironment wireless_environment_;
    bool wireless_{};
    // The connection the helper reported; each new one needs its own picture.
    qint64 generation_{};
    QString mirror_request_;
    QString mirror_problem_;
    QTimer mirror_retry_;
};
