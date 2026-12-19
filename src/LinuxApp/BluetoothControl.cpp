// SPDX-License-Identifier: GPL-3.0-only

#include "BluetoothControl.h"

#include "InputController.h"

#include <QClipboard>
#include <QDBusArgument>
#include <QDBusMetaType>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusServiceWatcher>
#include <QDBusVariant>
#include <QDebug>
#include <QGuiApplication>

#include <algorithm>
#include <cmath>

using InterfaceMap = QMap<QString, QVariantMap>;
using ManagedObjects = QMap<QDBusObjectPath, InterfaceMap>;
Q_DECLARE_METATYPE(InterfaceMap)
Q_DECLARE_METATYPE(ManagedObjects)

namespace {

const QString Bluez = QStringLiteral("org.bluez");
const QString Root = QStringLiteral("/org/iphonemirror/bluetooth");
const QString App = Root + QStringLiteral("/app");
const QString Advertisement = Root + QStringLiteral("/advertisement");
const QString Agent = Root + QStringLiteral("/agent");
const QString Properties = QStringLiteral("org.freedesktop.DBus.Properties");
const QString ObjectManager = QStringLiteral("org.freedesktop.DBus.ObjectManager");
const QString GattService = QStringLiteral("org.bluez.GattService1");
const QString GattCharacteristic = QStringLiteral("org.bluez.GattCharacteristic1");
const QString GattDescriptor = QStringLiteral("org.bluez.GattDescriptor1");
const QString AdvertisementInterface = QStringLiteral("org.bluez.LEAdvertisement1");
const QString AgentInterface = QStringLiteral("org.bluez.Agent1");

constexpr int GlobeUsage = 0x029D;
constexpr int NavigationMenu = 0x0002;
constexpr int PumpIntervalMs = 8;
// The corner push: four of the largest steps reach the corner of any screen.
constexpr int AlignSteps = 4;

QString uuid16(quint16 value) {
    return QStringLiteral("%1-0000-1000-8000-00805f9b34fb")
        .arg(value, 8, 16, QLatin1Char('0'));
}

QByteArray bytes(std::initializer_list<int> values) {
    QByteArray result;
    for (const int value : values) result.append(static_cast<char>(value));
    return result;
}

QString deviceLabel() {
    return QStringLiteral("iPhone Mirror");
}

// The QDBusVirtualObject that hands every call under Root to the controller.
class Exported final : public QDBusVirtualObject {
public:
    explicit Exported(BluetoothControl& owner) : owner_(owner) {}
    QString introspect(const QString& path) const override {
        return owner_.introspect(path);
    }
    bool handleMessage(const QDBusMessage& message,
        const QDBusConnection&) override {
        return owner_.handle(message);
    }

private:
    BluetoothControl& owner_;
};

} // namespace

namespace bluetooth {

const QByteArray& reportMap() {
    static const QByteArray map = bytes({
        // Report 1: keyboard.
        0x05, 0x01, 0x09, 0x06, 0xA1, 0x01, 0x85, 0x01,
        0x05, 0x07, 0x19, 0xE0, 0x29, 0xE7, 0x15, 0x00, 0x25, 0x01,
        0x75, 0x01, 0x95, 0x08, 0x81, 0x02, 0x75, 0x08, 0x95, 0x01,
        0x81, 0x01, 0x75, 0x08, 0x95, 0x06, 0x15, 0x00, 0x25, 0x65,
        0x05, 0x07, 0x19, 0x00, 0x29, 0x65, 0x81, 0x00, 0xC0,
        // Report 2: mouse with 16-bit movement and a wheel; report 3 is its
        // resolution multiplier feature.
        0x05, 0x01, 0x09, 0x02, 0xA1, 0x01, 0x85, 0x02, 0x09, 0x01,
        0xA1, 0x00, 0x05, 0x09, 0x19, 0x01, 0x29, 0x05, 0x15, 0x00,
        0x25, 0x01, 0x75, 0x01, 0x95, 0x05, 0x81, 0x02, 0x75, 0x03,
        0x95, 0x01, 0x81, 0x01, 0x05, 0x01, 0x09, 0x30, 0x09, 0x31,
        0x16, 0x01, 0x80, 0x26, 0xFF, 0x7F, 0x75, 0x10, 0x95, 0x02,
        0x81, 0x06, 0x09, 0x38, 0x15, 0x81, 0x25, 0x7F, 0x75, 0x08,
        0x95, 0x01, 0x81, 0x06,
        0x85, 0x03,
        0x09, 0x48, 0x15, 0x00, 0x25, 0x0A, 0x75, 0x08, 0x95, 0x01,
        0xB1, 0x02, 0xC0, 0xC0,
        // Report 4: the Globe (keyboard layout) key, for system shortcuts.
        0x05, 0x0C, 0x09, 0x01, 0xA1, 0x01, 0x85, 0x04,
        0x15, 0x00, 0x26, 0xFF, 0x03, 0x75, 0x10, 0x95, 0x01,
        0x0A, 0x9D, 0x02, 0x81, 0x02, 0xC0,
        // Report 5: navigation controls (Back, Menu, Home, ...).
        0x05, 0x0C, 0x09, 0x01, 0xA1, 0x01, 0x85, 0x05,
        0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x0D,
        0x0A, 0x24, 0x02, 0x09, 0x40, 0x0A, 0x23, 0x02,
        0x0A, 0xAE, 0x01, 0x0A, 0x21, 0x02, 0x81, 0x02,
        0x95, 0x03, 0x75, 0x01, 0x81, 0x03, 0xC0,
        // Report 6: any one consumer control (volume, play, power).
        0x05, 0x0C, 0x09, 0x01, 0xA1, 0x01, 0x85, 0x06,
        0x15, 0x00, 0x26, 0xFF, 0x03, 0x19, 0x00, 0x2A, 0xFF, 0x03,
        0x75, 0x10, 0x95, 0x01, 0x81, 0x00, 0xC0});
    return map;
}

QByteArray mouseReport(int dx, int dy, int buttons, int wheel) {
    const auto x = static_cast<qint16>(std::clamp(dx, -32767, 32767));
    const auto y = static_cast<qint16>(std::clamp(dy, -32767, 32767));
    const auto w = static_cast<qint8>(std::clamp(wheel, -127, 127));
    return bytes({buttons & 0x1F, x & 0xFF, (x >> 8) & 0xFF, y & 0xFF,
        (y >> 8) & 0xFF, w & 0xFF});
}

QByteArray keyboardReport(int modifiers, const QList<int>& usages) {
    QByteArray report(8, '\0');
    report[0] = static_cast<char>(modifiers);
    for (qsizetype index = 0; index < usages.size() && index < 6; ++index)
        report[2 + index] = static_cast<char>(usages[index]);
    return report;
}

QByteArray usageReport(int usage) {
    return bytes({usage & 0xFF, (usage >> 8) & 0xFF});
}

QPointF PointerMapping::map(QPointF delta, QSizeF sourceSize) const {
    const double width = sourceSize.width();
    const double height = sourceSize.height();
    if (width <= 0 || height <= 0) return {};
    // HID movement is in the device's logical points: a third of a pixel on
    // iPhones, a half on the larger iPad screens.
    const double base = std::min(width, height) >= 1400 ? 0.5 : 1.0 / 3.0;
    const double x = delta.x() * width * base * speed;
    const double y = delta.y() * height * base * speed;
    if (width <= height) return {x, y};
    return landscapeTurnedLeft ? QPointF(y, -x) : QPointF(-y, x);
}

QPointF PointerMapping::origin(QSizeF sourceSize) const {
    for (const QPointF corner : {QPointF(0, 0), QPointF(1, 0), QPointF(0, 1),
             QPointF(1, 1)}) {
        const auto toward = map(corner - QPointF(0.5, 0.5), sourceSize);
        if (toward.x() < 0 && toward.y() < 0) return corner;
    }
    return {0, 0};
}

Keystroke keystroke(QChar character) {
    const char16_t c = character.unicode();
    if (c >= u'a' && c <= u'z') return {4 + (c - u'a'), false};
    if (c >= u'A' && c <= u'Z') return {4 + (c - u'A'), true};
    if (c >= u'1' && c <= u'9') return {30 + (c - u'1'), false};
    switch (c) {
    case u'0': return {39, false};
    case u'\n': return {40, false};
    case u'\t': return {43, false};
    case u' ': return {44, false};
    case u'-': return {45, false};
    case u'_': return {45, true};
    case u'=': return {46, false};
    case u'+': return {46, true};
    case u'[': return {47, false};
    case u'{': return {47, true};
    case u']': return {48, false};
    case u'}': return {48, true};
    case u'\\': return {49, false};
    case u'|': return {49, true};
    case u';': return {51, false};
    case u':': return {51, true};
    case u'\'': return {52, false};
    case u'"': return {52, true};
    case u'`': return {53, false};
    case u'~': return {53, true};
    case u',': return {54, false};
    case u'<': return {54, true};
    case u'.': return {55, false};
    case u'>': return {55, true};
    case u'/': return {56, false};
    case u'?': return {56, true};
    case u'!': return {30, true};
    case u'@': return {31, true};
    case u'#': return {32, true};
    case u'$': return {33, true};
    case u'%': return {34, true};
    case u'^': return {35, true};
    case u'&': return {36, true};
    case u'*': return {37, true};
    case u'(': return {38, true};
    case u')': return {39, true};
    default: return {};
    }
}

} // namespace bluetooth

BluetoothControl::BluetoothControl(QObject* parent)
    : QObject(parent),
      bus_(qEnvironmentVariable("IPHONEMIRROR_BLUETOOTH_BUS") == "session"
          ? QDBusConnection::sessionBus() : QDBusConnection::systemBus()) {
    qDBusRegisterMetaType<InterfaceMap>();
    qDBusRegisterMetaType<ManagedObjects>();
    buildApplication();
    pump_.setInterval(PumpIntervalMs);
    connect(&pump_, &QTimer::timeout, this, &BluetoothControl::sendNext);
    auto* watcher = new QDBusServiceWatcher(Bluez, bus_,
        QDBusServiceWatcher::WatchForOwnerChange, this);
    connect(watcher, &QDBusServiceWatcher::serviceUnregistered, this, [this] {
        if (!enabled_) return;
        registered_ = advertising_ = agent_ = false;
        setState(State::Failed, tr("The Bluetooth service stopped. It is used "
            "again as soon as it is back."));
    });
    connect(watcher, &QDBusServiceWatcher::serviceRegistered, this, [this] {
        if (enabled_) QTimer::singleShot(1000, this, [this] {
            if (enabled_ && state_ == State::Failed) start();
        });
    });
}

BluetoothControl::~BluetoothControl() { shutdown(); }

void BluetoothControl::shutdown() {
    if (!enabled_) return;
    releaseAll();
    sendNext();
    stop();
}

void BluetoothControl::setEnabled(bool enabled) {
    if (enabled == enabled_) return;
    enabled_ = enabled;
    if (enabled) {
        start();
    } else {
        releaseAll();
        stop();
        setState(State::Off);
    }
    emit changed();
}

void BluetoothControl::setPointerSpeed(double speed) {
    speed = std::clamp(speed, 0.5, 20.0);
    if (std::abs(speed - mapping_.speed) < 1e-6) return;
    mapping_.speed = speed;
    emit changed();
}

void BluetoothControl::setLandscapeTurnedLeft(bool turned) {
    if (turned == mapping_.landscapeTurnedLeft) return;
    mapping_.landscapeTurnedLeft = turned;
    aligned_ = false;
    emit changed();
}

void BluetoothControl::setState(State state, const QString& text) {
    if (state == state_ && text == message_) return;
    state_ = state;
    message_ = text;
    if (state != State::Connected) {
        aligned_ = false;
        queue_.clear();
        pending_dx_ = pending_dy_ = 0;
    }
    qInfo().noquote() << "bluetooth:" << static_cast<int>(state) << text;
    emit changed();
}

void BluetoothControl::fail(const QString& text) {
    qWarning().noquote() << "bluetooth:" << text;
    setState(State::Failed, text);
}

// ---------------------------------------------------------------------------
// The GATT application: HID, Device Information and Battery services.

void BluetoothControl::buildApplication() {
    const QString hid = App + QStringLiteral("/service0");
    const QString info = App + QStringLiteral("/service1");
    const QString battery = App + QStringLiteral("/service2");
    services_ = {{hid, uuid16(0x1812)}, {info, uuid16(0x180A)},
        {battery, uuid16(0x180F)}};

    addCharacteristic(hid, uuid16(0x2A4A), {"read"}, bytes({0x11, 0x01, 0x00, 0x03}));
    addCharacteristic(hid, uuid16(0x2A4B), {"read", "encrypt-read"},
        bluetooth::reportMap());
    addCharacteristic(hid, uuid16(0x2A4C), {"write-without-response"}, bytes({0}));
    addCharacteristic(hid, uuid16(0x2A4E), {"read", "write-without-response"},
        bytes({0x01}));
    const auto report = [&](int id, int type, QStringList flags, int size) {
        auto& added = addCharacteristic(hid, uuid16(0x2A4D), std::move(flags),
            QByteArray(size, '\0'));
        added.descriptors.push_back({added.path + QStringLiteral("/desc0"),
            uuid16(0x2908), {"read"}, bytes({id, type})});
    };
    const QStringList input{"read", "notify", "encrypt-read"};
    report(bluetooth::KeyboardReport, 1, input, 8);
    report(bluetooth::MouseReport, 1, input, 6);
    report(bluetooth::FeatureReport, 3,
        {"read", "write", "encrypt-read", "encrypt-write"}, 1);
    report(bluetooth::GlobeReport, 1, input, 2);
    report(bluetooth::NavigationReport, 1, input, 2);
    report(bluetooth::MediaReport, 1, input, 2);
    addCharacteristic(hid, uuid16(0x2A22), {"read", "notify"}, QByteArray(8, '\0'));
    addCharacteristic(hid, uuid16(0x2A33), {"read", "notify"}, QByteArray(3, '\0'));

    addCharacteristic(info, uuid16(0x2A29), {"read"}, deviceLabel().toUtf8());
    // PnP ID: USB vendor space, Linux Foundation, a fixed product.
    addCharacteristic(info, uuid16(0x2A50), {"read"},
        bytes({0x02, 0x6B, 0x1D, 0x46, 0x02, 0x01, 0x00}));
    addCharacteristic(battery, uuid16(0x2A19), {"read", "notify"}, bytes({100}));
}

BluetoothControl::Characteristic& BluetoothControl::addCharacteristic(
    const QString& service, const QString& uuid, QStringList flags,
    QByteArray value) {
    auto added = std::make_unique<Characteristic>();
    const auto siblings = std::count_if(characteristics_.begin(),
        characteristics_.end(), [&](const auto& c) { return c->service == service; });
    added->path = service + QStringLiteral("/char%1").arg(siblings);
    added->service = service;
    added->uuid = uuid;
    added->flags = std::move(flags);
    added->value = std::move(value);
    characteristics_.push_back(std::move(added));
    return *characteristics_.back();
}

BluetoothControl::Characteristic* BluetoothControl::characteristic(
    const QString& path) {
    for (auto& c : characteristics_)
        if (c->path == path) return c.get();
    return nullptr;
}

BluetoothControl::Characteristic* BluetoothControl::reportCharacteristic(
    int report) {
    for (auto& c : characteristics_) {
        for (const auto& d : c->descriptors) {
            if (d.uuid == uuid16(0x2908) && !d.value.isEmpty() &&
                static_cast<unsigned char>(d.value[0]) == report)
                return c.get();
        }
    }
    return nullptr;
}

QVariantMap BluetoothControl::properties(const QString& path,
    const QString& interface) const {
    if (interface == AdvertisementInterface && path == Advertisement) {
        return {{"Type", QStringLiteral("peripheral")},
            {"ServiceUUIDs", QStringList{uuid16(0x1812)}},
            // Generic HID.
            {"Appearance", QVariant::fromValue<quint16>(0x03C0)},
            {"LocalName", deviceLabel()},
            {"Discoverable", true}};
    }
    for (const auto& s : services_) {
        if (s.path == path && interface == GattService)
            return {{"UUID", s.uuid}, {"Primary", true}};
    }
    for (const auto& c : characteristics_) {
        if (c->path == path && interface == GattCharacteristic) {
            return {{"UUID", c->uuid},
                {"Service", QVariant::fromValue(QDBusObjectPath(c->service))},
                {"Flags", c->flags}, {"Value", c->value},
                {"Notifying", c->notifying}};
        }
        for (const auto& d : c->descriptors) {
            if (d.path == path && interface == GattDescriptor) {
                return {{"UUID", d.uuid},
                    {"Characteristic", QVariant::fromValue(QDBusObjectPath(c->path))},
                    {"Flags", d.flags}, {"Value", d.value}};
            }
        }
    }
    return {};
}

QString BluetoothControl::introspect(const QString& path) const {
    const auto with = [](const QString& name) {
        return QStringLiteral("<interface name=\"%1\"/>").arg(name);
    };
    if (path == App) return with(ObjectManager);
    if (path == Advertisement) return with(AdvertisementInterface) + with(Properties);
    if (path == Agent) return with(AgentInterface);
    for (const auto& s : services_)
        if (s.path == path) return with(GattService) + with(Properties);
    for (const auto& c : characteristics_) {
        if (c->path == path) return with(GattCharacteristic) + with(Properties);
        for (const auto& d : c->descriptors)
            if (d.path == path) return with(GattDescriptor) + with(Properties);
    }
    return {};
}

bool BluetoothControl::handle(const QDBusMessage& message) {
    const auto path = message.path();
    const auto interface = message.interface();
    const auto member = message.member();
    const auto arguments = message.arguments();
    const auto reply = [&](const QList<QVariant>& values = {}) {
        bus_.send(message.createReply(values));
        return true;
    };
    const auto refuse = [&](const QString& name, const QString& text) {
        bus_.send(message.createErrorReply(name, text));
        return true;
    };

    if (path == App && interface == ObjectManager && member == "GetManagedObjects") {
        ManagedObjects objects;
        for (const auto& s : services_)
            objects[QDBusObjectPath(s.path)][GattService] = properties(s.path, GattService);
        for (const auto& c : characteristics_) {
            objects[QDBusObjectPath(c->path)][GattCharacteristic] =
                properties(c->path, GattCharacteristic);
            for (const auto& d : c->descriptors)
                objects[QDBusObjectPath(d.path)][GattDescriptor] =
                    properties(d.path, GattDescriptor);
        }
        return reply({QVariant::fromValue(objects)});
    }

    if (interface == Properties) {
        const auto asked = arguments.value(0).toString();
        const auto values = properties(path, asked);
        if (member == "GetAll") return reply({values});
        if (member == "Get") {
            const auto name = arguments.value(1).toString();
            if (!values.contains(name))
                return refuse("org.freedesktop.DBus.Error.InvalidArgs", name);
            return reply({QVariant::fromValue(QDBusVariant(values.value(name)))});
        }
        return refuse("org.freedesktop.DBus.Error.NotSupported", member);
    }

    if (path == Advertisement && interface == AdvertisementInterface) {
        // BlueZ dropped it (for example the adapter went away).
        advertising_ = false;
        if (enabled_ && state_ != State::Failed)
            fail(tr("Bluetooth stopped advertising this computer."));
        return reply();
    }

    if (path == Agent && interface == AgentInterface) {
        // Pairing is accepted without a code while the user has Bluetooth
        // control on: the iPhone asks its own user to confirm.
        if (member == "RequestPinCode") return reply({QStringLiteral("0000")});
        if (member == "RequestPasskey") return reply({QVariant::fromValue<quint32>(0)});
        if (member == "Release") { agent_ = false; return reply(); }
        return reply();
    }

    if (interface == GattDescriptor && member == "ReadValue") {
        for (const auto& c : characteristics_)
            for (const auto& d : c->descriptors)
                if (d.path == path) return reply({d.value});
        return refuse("org.bluez.Error.Failed", path);
    }

    if (interface == GattCharacteristic) {
        auto* c = characteristic(path);
        if (!c) return refuse("org.bluez.Error.Failed", path);
        // BlueZ passes a{sv}; anything else is left alone, since decoding a
        // map of another type as a{sv} crashes inside libdbus.
        QVariantMap options;
        if (const auto raw = arguments.value(member == "WriteValue" ? 1 : 0);
            raw.canConvert<QDBusArgument>()) {
            const auto argument = raw.value<QDBusArgument>();
            if (argument.currentSignature() == QLatin1String("a{sv}"))
                argument >> options;
        }
        if (const auto device = options.value("device"); device.isValid()) {
            const auto devicePath = qdbus_cast<QDBusObjectPath>(device).path();
            if (!devicePath.isEmpty()) device_ = devicePath;
        }
        if (member == "ReadValue") {
            const int offset = options.value("offset").toInt();
            return reply({c->value.mid(std::clamp<int>(offset, 0, c->value.size()))});
        }
        if (member == "WriteValue") {
            const auto value = qdbus_cast<QByteArray>(arguments.value(0));
            const int offset = options.value("offset").toInt();
            if (offset == 0) c->value = value;
            return reply();
        }
        if (member == "StartNotify" || member == "StopNotify") {
            c->notifying = member == "StartNotify";
            bus_.send(message.createReply());
            if (c == reportCharacteristic(bluetooth::MouseReport)) {
                if (c->notifying && state_ != State::Connected) {
                    device_name_.clear();
                    setState(State::Connected);
                    if (!device_.isEmpty()) fetchDeviceName();
                    // Let iOS finish subscribing before the first movement.
                    QTimer::singleShot(400, this, [this] {
                        if (connected()) realign();
                    });
                } else if (!c->notifying && state_ == State::Connected) {
                    setState(State::Waiting, tr("The iPhone disconnected."));
                }
            }
            return true;
        }
        return refuse("org.bluez.Error.NotSupported", member);
    }
    return false;
}

// ---------------------------------------------------------------------------
// Talking to BlueZ.

void BluetoothControl::fetchDeviceName() {
    // Asynchronous: BlueZ may be busy with the very request being handled.
    auto message = QDBusMessage::createMethodCall(Bluez, device_, Properties, "Get");
    message.setArguments({QStringLiteral("org.bluez.Device1"), QStringLiteral("Alias")});
    auto* watcher = new QDBusPendingCallWatcher(bus_.asyncCall(message, 5000), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this,
        [this](QDBusPendingCallWatcher* w) {
            w->deleteLater();
            const auto answer = w->reply();
            if (answer.type() != QDBusMessage::ReplyMessage || !connected()) return;
            const auto name = qdbus_cast<QDBusVariant>(answer.arguments().value(0))
                .variant().toString();
            if (name.isEmpty() || name == device_name_) return;
            device_name_ = name;
            emit changed();
        });
}

QDBusMessage BluetoothControl::call(const QString& path, const QString& interface,
    const QString& method, const QList<QVariant>& arguments) {
    auto message = QDBusMessage::createMethodCall(Bluez, path, interface, method);
    message.setArguments(arguments);
    return bus_.call(message, QDBus::Block, 5000);
}

void BluetoothControl::start() {
    setState(State::Starting, tr("Starting Bluetooth…"));
    if (!bus_.isConnected()) {
        fail(tr("Cannot reach the system bus, so Bluetooth is unavailable."));
        return;
    }
    const auto managed = call("/", ObjectManager, "GetManagedObjects");
    if (managed.type() == QDBusMessage::ErrorMessage) {
        fail(tr("The Bluetooth service (bluetoothd) is not running. "
                "Install and start BlueZ."));
        return;
    }
    const auto objects = qdbus_cast<ManagedObjects>(managed.arguments().value(0));
    adapter_.clear();
    bool powered = false;
    for (auto it = objects.cbegin(); it != objects.cend(); ++it) {
        const auto& interfaces = it.value();
        if (!interfaces.contains("org.bluez.GattManager1")) continue;
        if (!interfaces.contains("org.bluez.LEAdvertisingManager1")) continue;
        adapter_ = it.key().path();
        powered = interfaces.value("org.bluez.Adapter1").value("Powered").toBool();
        break;
    }
    if (adapter_.isEmpty()) {
        fail(tr("No Bluetooth adapter that supports Bluetooth LE was found."));
        return;
    }
    if (!powered) {
        (void)call(adapter_, Properties, "Set", {QStringLiteral("org.bluez.Adapter1"),
            QStringLiteral("Powered"), QVariant::fromValue(QDBusVariant(true))});
        const auto check = call(adapter_, Properties, "Get",
            {QStringLiteral("org.bluez.Adapter1"), QStringLiteral("Powered")});
        if (!qdbus_cast<QDBusVariant>(check.arguments().value(0)).variant().toBool()) {
            fail(tr("Bluetooth is off. Turn it on in this computer's settings."));
            return;
        }
    }

    if (!exported_registered_) {
        exported_ = std::make_unique<Exported>(*this);
        exported_registered_ = bus_.registerVirtualObject(Root, exported_.get(),
            QDBusConnection::SubPath);
        if (!exported_registered_) {
            fail(tr("Cannot offer the Bluetooth keyboard and mouse: %1")
                .arg(bus_.lastError().message()));
            return;
        }
        subscribeChanged();
    }

    if (!agent_) {
        const auto agent = call("/org/bluez", "org.bluez.AgentManager1",
            "RegisterAgent", {QVariant::fromValue(QDBusObjectPath(Agent)),
                QStringLiteral("NoInputNoOutput")});
        agent_ = agent.type() != QDBusMessage::ErrorMessage;
        // While Bluetooth control is on, pairing goes through this agent;
        // BlueZ hands it back to the desktop's agent when this one leaves.
        if (agent_) (void)call("/org/bluez", "org.bluez.AgentManager1",
            "RequestDefaultAgent", {QVariant::fromValue(QDBusObjectPath(Agent))});
    }

    // BlueZ reads the application back while it registers it, so these calls
    // must not block the event loop.
    auto message = QDBusMessage::createMethodCall(Bluez, adapter_,
        "org.bluez.GattManager1", "RegisterApplication");
    message.setArguments({QVariant::fromValue(QDBusObjectPath(App)), QVariantMap{}});
    auto* watcher = new QDBusPendingCallWatcher(bus_.asyncCall(message), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this,
        [this](QDBusPendingCallWatcher* finished) {
            finished->deleteLater();
            const QDBusPendingReply<> result = *finished;
            if (!enabled_) return;
            if (result.isError() &&
                result.error().name() != "org.bluez.Error.AlreadyExists") {
                fail(tr("Bluetooth refused the keyboard and mouse: %1")
                    .arg(result.error().message()));
                return;
            }
            registered_ = true;
            auto advertise = QDBusMessage::createMethodCall(Bluez, adapter_,
                "org.bluez.LEAdvertisingManager1", "RegisterAdvertisement");
            advertise.setArguments({QVariant::fromValue(QDBusObjectPath(Advertisement)),
                QVariantMap{}});
            auto* next = new QDBusPendingCallWatcher(bus_.asyncCall(advertise), this);
            connect(next, &QDBusPendingCallWatcher::finished, this,
                [this](QDBusPendingCallWatcher* done) {
                    done->deleteLater();
                    const QDBusPendingReply<> advertised = *done;
                    if (!enabled_) return;
                    if (advertised.isError() &&
                        advertised.error().name() != "org.bluez.Error.AlreadyExists") {
                        fail(tr("Bluetooth cannot advertise this computer: %1")
                            .arg(advertised.error().message()));
                        return;
                    }
                    advertising_ = true;
                    if (state_ != State::Connected) {
                        setState(State::Waiting, tr("On your iPhone, open Settings › "
                            "Bluetooth and connect to “%1”. Then turn on Settings › "
                            "Accessibility › Touch › AssistiveTouch to see the "
                            "pointer.").arg(deviceLabel()));
                    }
                });
        });
}

void BluetoothControl::stop() {
    if (advertising_) {
        (void)call(adapter_, "org.bluez.LEAdvertisingManager1",
            "UnregisterAdvertisement", {QVariant::fromValue(QDBusObjectPath(Advertisement))});
        advertising_ = false;
    }
    if (registered_) {
        (void)call(adapter_, "org.bluez.GattManager1", "UnregisterApplication",
            {QVariant::fromValue(QDBusObjectPath(App))});
        registered_ = false;
    }
    if (agent_) {
        (void)call("/org/bluez", "org.bluez.AgentManager1", "UnregisterAgent",
            {QVariant::fromValue(QDBusObjectPath(Agent))});
        agent_ = false;
    }
    for (auto& c : characteristics_) c->notifying = false;
    device_.clear();
    device_name_.clear();
    pump_.stop();
}

void BluetoothControl::subscribeChanged() {
    bus_.connect(Bluez, QString(), Properties, "PropertiesChanged", this,
        SLOT(onBluezChanged(QDBusMessage)));
}

void BluetoothControl::onBluezChanged(const QDBusMessage& message) {
    if (message.arguments().value(0).toString() != "org.bluez.Device1") return;
    if (message.path() != device_) return;
    const auto changed = qdbus_cast<QVariantMap>(message.arguments().value(1));
    if (changed.contains("Connected") && !changed.value("Connected").toBool()) {
        for (auto& c : characteristics_) c->notifying = false;
        if (state_ == State::Connected)
            setState(State::Waiting, tr("The iPhone disconnected. It reconnects "
                "when its Bluetooth is on and it is nearby."));
    }
}

// ---------------------------------------------------------------------------
// Reports.

void BluetoothControl::queue(int report, QByteArray value) {
    if (!connected()) return;
    // A button, wheel or key change must follow the movement before it.
    if (pending_dx_ != 0 || pending_dy_ != 0) {
        const int dx = pending_dx_;
        const int dy = pending_dy_;
        pending_dx_ = pending_dy_ = 0;
        queue_.push_back({bluetooth::MouseReport,
            bluetooth::mouseReport(dx, dy, buttons_, 0)});
    }
    queue_.push_back({report, std::move(value)});
    if (!pump_.isActive()) {
        sendNext();
        pump_.start();
    }
}

void BluetoothControl::sendNext() {
    if (!queue_.empty()) {
        auto next = std::move(queue_.front());
        queue_.pop_front();
        if (auto* c = reportCharacteristic(next.report)) notify(*c, next.value);
        return;
    }
    if (pending_dx_ != 0 || pending_dy_ != 0) {
        flushMotion();
        return;
    }
    pump_.stop();
}

void BluetoothControl::flushMotion() {
    // One report carries at most the 16-bit range; the rest waits a turn.
    const int dx = std::clamp(pending_dx_, -32767, 32767);
    const int dy = std::clamp(pending_dy_, -32767, 32767);
    pending_dx_ -= dx;
    pending_dy_ -= dy;
    if (auto* c = reportCharacteristic(bluetooth::MouseReport))
        notify(*c, bluetooth::mouseReport(dx, dy, buttons_, 0));
}

void BluetoothControl::notify(Characteristic& characteristic,
    const QByteArray& value) {
    characteristic.value = value;
    if (!characteristic.notifying) return;
    auto signal = QDBusMessage::createSignal(characteristic.path, Properties,
        "PropertiesChanged");
    signal << GattCharacteristic << QVariantMap{{"Value", value}} << QStringList{};
    bus_.send(signal);
}

void BluetoothControl::realign() {
    if (!connected()) return;
    pending_dx_ = pending_dy_ = 0;
    remainder_x_ = remainder_y_ = 0;
    for (int step = 0; step < AlignSteps; ++step)
        queue(bluetooth::MouseReport, bluetooth::mouseReport(-32767, -32767, 0, 0));
    position_ = mapping_.origin(source_size_);
    aligned_ = true;
}

void BluetoothControl::pointer(qreal x, qreal y, qreal sourceWidth,
    qreal sourceHeight) {
    if (!connected() || sourceWidth <= 0 || sourceHeight <= 0) return;
    const QSizeF size(sourceWidth, sourceHeight);
    if (size != source_size_) {
        // A rotation turns the axes; start again from the corner.
        source_size_ = size;
        aligned_ = false;
    }
    const bool inside = x >= 0 && x <= 1 && y >= 0 && y <= 1;
    if (!inside) {
        if (buttons_ == 0) {
            // Leaving the picture re-aligns, so drift never builds up.
            if (aligned_ && position_ != mapping_.origin(size)) realign();
            return;
        }
        x = std::clamp<qreal>(x, 0, 1);
        y = std::clamp<qreal>(y, 0, 1);
    }
    if (!aligned_) realign();
    const auto moved = mapping_.map(QPointF(x, y) - position_, size);
    position_ = QPointF(x, y);
    const double totalX = moved.x() + remainder_x_;
    const double totalY = moved.y() + remainder_y_;
    const int stepX = static_cast<int>(std::trunc(totalX));
    const int stepY = static_cast<int>(std::trunc(totalY));
    remainder_x_ = totalX - stepX;
    remainder_y_ = totalY - stepY;
    if (stepX == 0 && stepY == 0) return;
    pending_dx_ += stepX;
    pending_dy_ += stepY;
    if (!pump_.isActive()) {
        sendNext();
        pump_.start();
    }
}

void BluetoothControl::button(int button, bool pressed) {
    if (!connected() || button < 1 || button > 5) return;
    const int bit = 1 << (button - 1);
    const int next = pressed ? (buttons_ | bit) : (buttons_ & ~bit);
    if (next == buttons_) return;
    buttons_ = next;
    queue(bluetooth::MouseReport, bluetooth::mouseReport(0, 0, buttons_, 0));
}

void BluetoothControl::wheel(qreal angleDelta) {
    if (!connected() || angleDelta == 0) return;
    // The device's resolution multiplier, which iOS may write, as Windows does.
    int multiplier = 1;
    if (auto* feature = reportCharacteristic(bluetooth::FeatureReport);
        feature && !feature->value.isEmpty())
        multiplier = std::clamp<int>(static_cast<unsigned char>(feature->value[0]), 1, 10);
    // Ten wheel units per notch, with the sign Windows found right for iOS.
    const double total = wheel_remainder_ + angleDelta / 120.0 * 10.0 * multiplier;
    const int units = static_cast<int>(std::trunc(total));
    wheel_remainder_ = total - units;
    if (units == 0) return;
    queue(bluetooth::MouseReport, bluetooth::mouseReport(0, 0, buttons_, -units));
}

bool BluetoothControl::key(quint32 scanCode, bool pressed) {
    if (!connected()) return false;
    const int usage = InputController::hidUsage(scanCode);
    if (usage == 0) return false;
    if (usage >= 0xE0 && usage <= 0xE7) {
        const int bit = 1 << (usage - 0xE0);
        modifiers_ = pressed ? (modifiers_ | bit) : (modifiers_ & ~bit);
    } else if (pressed) {
        if (keys_.contains(usage)) return true;
        if (keys_.size() >= 6) keys_.removeFirst();
        keys_.append(usage);
    } else {
        keys_.removeAll(usage);
    }
    queue(bluetooth::KeyboardReport, bluetooth::keyboardReport(modifiers_, keys_));
    return true;
}

void BluetoothControl::releaseAll() {
    queue_.clear();
    pending_dx_ = pending_dy_ = 0;
    const bool anything = buttons_ != 0 || modifiers_ != 0 || !keys_.isEmpty();
    buttons_ = 0;
    modifiers_ = 0;
    keys_.clear();
    wheel_remainder_ = 0;
    if (!connected() || !anything) return;
    queue(bluetooth::MouseReport, bluetooth::mouseReport(0, 0, 0, 0));
    queue(bluetooth::KeyboardReport, bluetooth::keyboardReport(0, {}));
}

void BluetoothControl::tap(int report, int usage) {
    queue(report, bluetooth::usageReport(usage));
    queue(report, bluetooth::usageReport(0));
}

// iOS takes Globe (keyboard layout) plus a letter as a system shortcut; the two
// presses must overlap.
void BluetoothControl::systemShortcut(int usage) {
    queue(bluetooth::GlobeReport, bluetooth::usageReport(GlobeUsage));
    queue(bluetooth::KeyboardReport, bluetooth::keyboardReport(modifiers_, {usage}));
    queue(bluetooth::KeyboardReport, bluetooth::keyboardReport(modifiers_, keys_));
    queue(bluetooth::GlobeReport, bluetooth::usageReport(0));
}

void BluetoothControl::home() { systemShortcut(0x0B); }              // Globe+H
void BluetoothControl::controlCenter() { systemShortcut(0x06); }     // Globe+C
void BluetoothControl::notificationCenter() { systemShortcut(0x11); } // Globe+N

// A double press of Menu opens the app switcher.
void BluetoothControl::appSwitcher() {
    tap(bluetooth::NavigationReport, NavigationMenu);
    QTimer::singleShot(100, this, [this] {
        tap(bluetooth::NavigationReport, NavigationMenu);
    });
}

// Command+Space opens Search.
void BluetoothControl::search() {
    constexpr int Command = 1 << 3;
    queue(bluetooth::KeyboardReport, bluetooth::keyboardReport(Command, {0x2C}));
    queue(bluetooth::KeyboardReport, bluetooth::keyboardReport(modifiers_, keys_));
}

void BluetoothControl::lockButton() { tap(bluetooth::MediaReport, 0x30); }
void BluetoothControl::volumeUp() { tap(bluetooth::MediaReport, 0xE9); }
void BluetoothControl::volumeDown() { tap(bluetooth::MediaReport, 0xEA); }

void BluetoothControl::paste() {
    if (const auto* clipboard = QGuiApplication::clipboard())
        type(clipboard->text());
}

void BluetoothControl::type(const QString& text) {
    constexpr int Shift = 1 << 1;
    // Long pastes would keep the keyboard busy for minutes.
    for (const QChar character : text.left(4000)) {
        const auto stroke = bluetooth::keystroke(character == '\r' ? QChar('\n')
            : character);
        if (stroke.usage == 0) continue;
        queue(bluetooth::KeyboardReport,
            bluetooth::keyboardReport(stroke.shift ? Shift : 0, {stroke.usage}));
        queue(bluetooth::KeyboardReport, bluetooth::keyboardReport(0, {}));
    }
}
