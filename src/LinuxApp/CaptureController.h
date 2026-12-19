// SPDX-License-Identifier: GPL-3.0-only
//
// Finds the iPhone, starts capture, watches it, and starts again after an
// unplug or failure. Core calls that can block run on a worker thread.

#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QThreadPool>
#include <QTimer>

class CaptureController final : public QObject {
    Q_OBJECT
    // True while frames may be flowing and the preview may touch the session.
    Q_PROPERTY(bool live READ live NOTIFY changed)
    Q_PROPERTY(QString title READ title NOTIFY changed)
    // The identifier of the device being mirrored; empty when not live.
    Q_PROPERTY(QString device READ device NOTIFY changed)
    Q_PROPERTY(QString detail READ detail NOTIFY changed)
    Q_PROPERTY(bool protectedContent READ protectedContent NOTIFY changed)
    // The picture has stopped arriving although the session is still open.
    Q_PROPERTY(bool stalled READ stalled NOTIFY changed)
    Q_PROPERTY(bool muted READ muted WRITE setMuted NOTIFY mutedChanged)
    // Mirror over Wi-Fi; the cable session is then left alone.
    Q_PROPERTY(bool wireless READ wireless WRITE setWireless
        NOTIFY wirelessChanged)

public:
    explicit CaptureController(QString requestedSerial, QObject* parent = nullptr);
    ~CaptureController() override;

    [[nodiscard]] bool live() const noexcept {
        return state_ == State::Running ||
            (state_ == State::Wireless && wireless_picture_);
    }
    [[nodiscard]] QString title() const { return title_; }
    // Over Wi-Fi this is the device asked for, which may be any paired one.
    [[nodiscard]] QString device() const {
        if (wireless_) return requested_serial_;
        return state_ == State::Running ? serial_ : QString();
    }
    [[nodiscard]] QString detail() const { return detail_; }
    [[nodiscard]] bool protectedContent() const noexcept { return protected_; }
    [[nodiscard]] bool stalled() const noexcept { return stalled_; }
    [[nodiscard]] bool muted() const noexcept { return muted_; }
    void setMuted(bool muted);
    [[nodiscard]] bool wireless() const noexcept { return wireless_; }
    void setWireless(bool wireless);
    // Reports how Wi-Fi mirroring is getting on: whether a picture has arrived,
    // and what to say while there is none.
    void setWirelessStatus(bool picture, const QString& detail);

    // Begins looking for a device.
    Q_INVOKABLE void start();
    // Ends the session and waits, so the iPhone is left in a clean state.
    void shutdown();
    // Restarts the current session on request.
    Q_INVOKABLE void reconnect();

signals:
    void changed();
    void mutedChanged();
    void wirelessChanged();
    void wirelessReconnectRequested();

private:
    enum class State {
        Idle, Scanning, Starting, Running, Stopping, Wireless, Closed };

    void tick();
    void scan();
    void begin(const QString& serial);
    void watch();
    void stop(int retryDelayMs, bool resetDevice = false);
    void show(const QString& title, const QString& detail);

    QString requested_serial_;
    QString serial_;
    State state_{State::Idle};
    QThreadPool worker_;
    QTimer timer_;
    QElapsedTimer since_;
    QElapsedTimer progress_;
    QString title_;
    QString detail_;
    quint64 last_frames_{};
    quint64 last_audio_{};
    int wait_ms_{};
    int last_state_{-1};
    int failures_{};
    // Sessions in a row that ended because the device left the capture
    // configuration: the mark of a usbmuxd (1.1.1) that cannot serve it.
    int mux_failures_{};
    bool protected_{};
    bool stalled_{};
    bool muted_{};
    bool started_{};
    bool wireless_{};
    bool wireless_picture_{};
    QString wireless_detail_;
};
