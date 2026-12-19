// SPDX-License-Identifier: GPL-3.0-only
//
// Control over Bluetooth: this computer offers itself to the iPhone as a
// Bluetooth LE mouse and keyboard (HID over GATT) through BlueZ. iOS moves its
// AssistiveTouch pointer with the mouse and types with the keyboard, so this
// works without Developer Mode, a cable or the control helper.
//
// The pointer is relative. It is first pushed into a corner, after which the
// position under the cursor is known and followed. Every time the cursor leaves
// the picture the pointer goes back to that corner, so drift never builds up.
//
// The report layout matches the Windows app's (src/App/Services/
// BluetoothHidMouseService.cs), which is what iOS was verified with, plus one
// report for volume and media keys.

#pragma once

#include <QByteArray>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QDBusVirtualObject>
#include <QList>
#include <QObject>
#include <QPointF>
#include <QSizeF>
#include <QString>
#include <QTimer>
#include <QVariantMap>

#include <deque>
#include <memory>
#include <vector>

// The parts with no D-Bus in them, kept apart for the tests.
namespace bluetooth {

inline constexpr int KeyboardReport = 1;
inline constexpr int MouseReport = 2;
inline constexpr int FeatureReport = 3;
inline constexpr int GlobeReport = 4;
inline constexpr int NavigationReport = 5;
inline constexpr int MediaReport = 6;

[[nodiscard]] const QByteArray& reportMap();
[[nodiscard]] QByteArray mouseReport(int dx, int dy, int buttons, int wheel);
[[nodiscard]] QByteArray keyboardReport(int modifiers, const QList<int>& usages);
[[nodiscard]] QByteArray usageReport(int usage);

// How a pointer movement over the picture becomes movement of the device's
// pointer, in its own units.
struct PointerMapping {
    // Multiplies the base scale (a third of a picture pixel, a half on the
    // larger screens of iPads); Windows uses 5 by default.
    double speed{5.0};
    // In landscape the device's pointer axes are turned against the picture.
    // This picks which way.
    bool landscapeTurnedLeft{false};

    // A movement in picture fractions for a picture of sourceSize pixels.
    [[nodiscard]] QPointF map(QPointF delta, QSizeF sourceSize) const;
    // The picture corner the pointer ends up in when pushed to the device's
    // top left.
    [[nodiscard]] QPointF origin(QSizeF sourceSize) const;
};

// Keyboard usage and whether Shift is needed for one character on a US
// layout; usage 0 for a character that cannot be typed.
struct Keystroke {
    int usage{};
    bool shift{};
};
[[nodiscard]] Keystroke keystroke(QChar character);

} // namespace bluetooth

class BluetoothControl final : public QObject {
    Q_OBJECT
    // The user's choice to offer the keyboard and mouse.
    Q_PROPERTY(bool enabled READ enabled WRITE setEnabled NOTIFY changed)
    // An iPhone is connected and listening.
    Q_PROPERTY(bool connected READ connected NOTIFY changed)
    // What to tell the user while not connected; empty otherwise.
    Q_PROPERTY(QString message READ message NOTIFY changed)
    Q_PROPERTY(QString deviceName READ deviceName NOTIFY changed)
    Q_PROPERTY(double pointerSpeed READ pointerSpeed WRITE setPointerSpeed NOTIFY changed)
    Q_PROPERTY(bool landscapeTurnedLeft READ landscapeTurnedLeft
        WRITE setLandscapeTurnedLeft NOTIFY changed)

public:
    // The system bus, unless IPHONEMIRROR_BLUETOOTH_BUS says "session" (tests).
    explicit BluetoothControl(QObject* parent = nullptr);
    ~BluetoothControl() override;

    [[nodiscard]] bool enabled() const noexcept { return enabled_; }
    void setEnabled(bool enabled);
    [[nodiscard]] bool connected() const noexcept {
        return state_ == State::Connected;
    }
    [[nodiscard]] QString message() const { return message_; }
    [[nodiscard]] QString deviceName() const { return device_name_; }
    [[nodiscard]] double pointerSpeed() const noexcept { return mapping_.speed; }
    void setPointerSpeed(double speed);
    [[nodiscard]] bool landscapeTurnedLeft() const noexcept {
        return mapping_.landscapeTurnedLeft;
    }
    void setLandscapeTurnedLeft(bool turned);

    // The pointer over the picture, in picture fractions, and the picture's
    // size in pixels. A position outside 0..1 means the cursor left it.
    Q_INVOKABLE void pointer(qreal x, qreal y, qreal sourceWidth, qreal sourceHeight);
    // Button 1 is the primary, 2 the secondary.
    Q_INVOKABLE void button(int button, bool pressed);
    // Wheel movement in eighths of a degree, as Qt reports it.
    Q_INVOKABLE void wheel(qreal angleDelta);
    Q_INVOKABLE bool key(quint32 scanCode, bool pressed);
    Q_INVOKABLE void releaseAll();
    // Pushes the pointer into its corner again.
    Q_INVOKABLE void realign();

    Q_INVOKABLE void home();
    Q_INVOKABLE void appSwitcher();
    Q_INVOKABLE void controlCenter();
    Q_INVOKABLE void notificationCenter();
    Q_INVOKABLE void search();
    Q_INVOKABLE void lockButton();
    Q_INVOKABLE void volumeUp();
    Q_INVOKABLE void volumeDown();
    // Types the clipboard's text.
    Q_INVOKABLE void paste();
    Q_INVOKABLE void type(const QString& text);

    void shutdown();

    // Exposes the GATT application, advertisement and pairing agent. Public
    // only so the exported object can reach it.
    bool handle(const QDBusMessage& message);
    void fetchDeviceName();
    [[nodiscard]] QString introspect(const QString& path) const;

signals:
    void changed();

private slots:
    void onBluezChanged(const QDBusMessage& message);

private:
    enum class State { Off, Starting, Waiting, Connected, Failed };
    struct Descriptor {
        QString path;
        QString uuid;
        QStringList flags;
        QByteArray value;
    };
    struct Characteristic {
        QString path;
        QString service;
        QString uuid;
        QStringList flags;
        QByteArray value;
        bool notifying{};
        std::vector<Descriptor> descriptors;
    };
    struct Service {
        QString path;
        QString uuid;
    };
    struct Pending {
        int report{};
        QByteArray value;
    };

    void buildApplication();
    Characteristic& addCharacteristic(const QString& service, const QString& uuid,
        QStringList flags, QByteArray value);
    Characteristic* characteristic(const QString& path);
    Characteristic* reportCharacteristic(int report);
    [[nodiscard]] QVariantMap properties(const QString& path,
        const QString& interface) const;
    QDBusMessage call(const QString& path, const QString& interface,
        const QString& method, const QList<QVariant>& arguments = {});

    void start();
    void stop();
    void fail(const QString& text);
    void setState(State state, const QString& text = {});
    void subscribeChanged();

    void queue(int report, QByteArray value);
    void sendNext();
    void notify(Characteristic& characteristic, const QByteArray& value);
    void flushMotion();
    void systemShortcut(int usage);
    void tap(int report, int usage);

    QDBusConnection bus_;
    std::unique_ptr<QDBusVirtualObject> exported_;
    bool exported_registered_{};
    bool enabled_{};
    State state_{State::Off};
    QString message_;
    QString device_name_;
    QString adapter_;
    QString device_;
    std::vector<Service> services_;
    std::vector<std::unique_ptr<Characteristic>> characteristics_;
    bool registered_{};
    bool advertising_{};
    bool agent_{};

    bluetooth::PointerMapping mapping_;
    // Where the device's pointer is, in picture fractions; unknown until it
    // has been pushed into its corner.
    bool aligned_{};
    QPointF position_;
    QSizeF source_size_;
    double remainder_x_{};
    double remainder_y_{};
    int pending_dx_{};
    int pending_dy_{};
    int buttons_{};
    double wheel_remainder_{};
    int modifiers_{};
    QList<int> keys_;
    std::deque<Pending> queue_;
    QTimer pump_;
};
