// SPDX-License-Identifier: GPL-3.0-only
//
// The Bluetooth keyboard and mouse: report encoding and pointer arithmetic on
// their own, then the whole exchange with BlueZ against tests/fake_bluez.py on
// a private session bus (run under dbus-run-session).

#include "BluetoothControl.h"

#include <QDBusConnection>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>

namespace {

QList<QJsonObject> readRecord(const QString& path) {
    QList<QJsonObject> entries;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return entries;
    for (const auto& line : file.readAll().split('\n'))
        if (!line.isEmpty()) entries << QJsonDocument::fromJson(line).object();
    return entries;
}

QList<QByteArray> notified(const QList<QJsonObject>& entries, int report) {
    QList<QByteArray> values;
    for (const auto& entry : entries) {
        if (entry["call"] != "Notify" || entry["report"].toInt() != report) continue;
        QByteArray value;
        for (const auto& b : entry["value"].toArray()) value.append(char(b.toInt()));
        values << value;
    }
    return values;
}

bool hasCall(const QList<QJsonObject>& entries, const QString& call) {
    return std::any_of(entries.begin(), entries.end(),
        [&](const QJsonObject& e) { return e["call"] == call; });
}

// A Python that can run the stand-in BlueZ.
QString pythonWithDbus() {
    // The distribution's dbus-python is built for its own Python, which need
    // not be the first python3 on the path.
    QStringList candidates{QStringLiteral("/usr/bin/python3"), QStringLiteral("python3")};
    for (const auto& entry : QDir("/usr/bin").entryList({"python3.*"}, QDir::Files))
        if (!entry.endsWith("-config")) candidates << QDir("/usr/bin").filePath(entry);
    for (const auto& candidate : std::as_const(candidates)) {
        QProcess probe;
        probe.start(candidate, {"-c", "import dbus, gi.repository.GLib"});
        if (probe.waitForFinished(10000) && probe.exitStatus() == QProcess::NormalExit &&
            probe.exitCode() == 0)
            return candidate;
    }
    return {};
}

} // namespace

class BluetoothTests final : public QObject {
    Q_OBJECT

private slots:
    void reportsAreEncoded() {
        QCOMPARE(bluetooth::mouseReport(1, -1, 1, 0),
            QByteArray::fromHex("010100ffff00"));
        QCOMPARE(bluetooth::mouseReport(40000, -40000, 0, -300),
            QByteArray::fromHex("00ff7f018081"));
        QCOMPARE(bluetooth::keyboardReport(0x02, {4, 5}),
            QByteArray::fromHex("0200040500000000"));
        QCOMPARE(bluetooth::usageReport(0x029D), QByteArray::fromHex("9d02"));
        // Report IDs 1 to 6 are all declared.
        const auto& map = bluetooth::reportMap();
        for (int id = 1; id <= 6; ++id)
            QVERIFY(map.contains(QByteArray::fromHex("85") + char(id)));
    }

    void pointerFollowsThePicture() {
        bluetooth::PointerMapping mapping;
        mapping.speed = 1.0;
        // Portrait iPhone: a third of a picture pixel per unit.
        const QSizeF phone(1179, 2556);
        const auto moved = mapping.map({0.5, 0.25}, phone);
        QVERIFY(qAbs(moved.x() - 1179 * 0.5 / 3) < 1e-9);
        QVERIFY(qAbs(moved.y() - 2556 * 0.25 / 3) < 1e-9);
        QCOMPARE(mapping.origin(phone), QPointF(0, 0));
        // Landscape turns the axes; the corner moves with them.
        const QSizeF landscape(2556, 1179);
        const auto turned = mapping.map({0.1, 0}, landscape);
        QVERIFY(qAbs(turned.x()) < 1e-9);
        QVERIFY(turned.y() > 0);
        QCOMPARE(mapping.origin(landscape), QPointF(0, 1));
        mapping.landscapeTurnedLeft = true;
        QCOMPARE(mapping.origin(landscape), QPointF(1, 0));
        // iPads move by half a pixel.
        const auto pad = mapping.map({1, 0}, QSizeF(1640, 2360));
        QVERIFY(qAbs(pad.x() - 820) < 1e-9);
    }

    void charactersBecomeKeystrokes() {
        QCOMPARE(bluetooth::keystroke('a').usage, 4);
        QVERIFY(!bluetooth::keystroke('a').shift);
        QCOMPARE(bluetooth::keystroke('Z').usage, 29);
        QVERIFY(bluetooth::keystroke('Z').shift);
        QCOMPARE(bluetooth::keystroke('0').usage, 39);
        QCOMPARE(bluetooth::keystroke('?').usage, 56);
        QVERIFY(bluetooth::keystroke('?').shift);
        QCOMPARE(bluetooth::keystroke(QChar(0x00E9)).usage, 0);
    }

    void pairsAndControlsThroughBluez() {
        if (!QDBusConnection::sessionBus().isConnected())
            QSKIP("no session bus; run under dbus-run-session");
        const auto python = pythonWithDbus();
        if (python.isEmpty()) QSKIP("python3 with dbus-python and GObject is missing");

        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto recordPath = dir.filePath("record.jsonl");
        QProcess bluez;
        bluez.setProcessChannelMode(QProcess::ForwardedChannels);
        bluez.start(python, {IPHONEMIRROR_FAKE_BLUEZ, recordPath});
        QTRY_VERIFY_WITH_TIMEOUT(hasCall(readRecord(recordPath), "Ready"), 10000);

        BluetoothControl control;
        QSignalSpy spy(&control, &BluetoothControl::changed);
        control.setPointerSpeed(1.0);
        control.setEnabled(true);
        QTRY_VERIFY_WITH_TIMEOUT(control.connected(), 10000);
        QTRY_COMPARE_WITH_TIMEOUT(control.deviceName(), QStringLiteral("Test iPhone"), 5000);

        auto entries = readRecord(recordPath);
        QVERIFY(hasCall(entries, "RegisterAgent"));
        QVERIFY(hasCall(entries, "RequestDefaultAgent"));
        for (const auto& e : entries) {
            if (e["call"] == "RegisterApplication") {
                const auto services = e["services"].toArray();
                QCOMPARE(services.size(), 3);
                QVERIFY(services.contains("00001812-0000-1000-8000-00805f9b34fb"));
            }
            if (e["call"] == "RegisterAdvertisement") {
                const auto props = e["properties"].toObject();
                QCOMPARE(props["Type"].toString(), QStringLiteral("peripheral"));
                QCOMPARE(props["Appearance"].toInt(), 0x03C0);
            }
            if (e["call"] == "ReadReportMap")
                QCOMPARE(e["size"].toInt(), int(bluetooth::reportMap().size()));
        }

        // Alignment pushes the pointer into the corner first.
        QTRY_VERIFY_WITH_TIMEOUT(notified(readRecord(recordPath), 2).size() >= 4, 5000);
        QCOMPARE(notified(readRecord(recordPath), 2).first(),
            bluetooth::mouseReport(-32767, -32767, 0, 0));

        // From the corner to the middle of a 1179x2556 picture, then a click.
        control.pointer(0.5, 0.5, 1179, 2556);
        control.button(1, true);
        control.button(1, false);
        const auto clicked = [&] {
            const auto m = notified(readRecord(recordPath), 2);
            return m.size() >= 2 && quint8(m.last()[0]) == 0 && quint8(m[m.size() - 2][0]) == 1;
        };
        QTRY_VERIFY_WITH_TIMEOUT(clicked(), 5000);
        int dx = 0;
        int dy = 0;
        const auto mouse = notified(readRecord(recordPath), 2);
        const auto corner = bluetooth::mouseReport(-32767, -32767, 0, 0);
        for (qsizetype i = 4; i < mouse.size(); ++i) {
            if (mouse[i] == corner) continue;  // the picture size re-aligns
            dx += qint16(quint8(mouse[i][1]) | (quint8(mouse[i][2]) << 8));
            dy += qint16(quint8(mouse[i][3]) | (quint8(mouse[i][4]) << 8));
        }
        QCOMPARE(dx, 196);  // 1179 / 2 / 3
        QCOMPARE(dy, 426);  // 2556 / 2 / 3
        QCOMPARE(quint8(mouse[mouse.size() - 2][0]), quint8(1));
        QCOMPARE(quint8(mouse.last()[0]), quint8(0));

        // Home is Globe+H; the app switcher is a double Menu press.
        control.home();
        control.appSwitcher();
        control.volumeUp();
        QTRY_VERIFY_WITH_TIMEOUT(notified(readRecord(recordPath), 5).size() >= 4, 5000);
        entries = readRecord(recordPath);
        QCOMPARE(notified(entries, 4).first(), bluetooth::usageReport(0x029D));
        QCOMPARE(notified(entries, 1).first(), bluetooth::keyboardReport(0, {0x0B}));
        QCOMPARE(notified(entries, 5).first(), bluetooth::usageReport(0x0002));
        QCOMPARE(notified(entries, 6).first(), bluetooth::usageReport(0xE9));

        // Typed text: H needs Shift.
        control.type("Hi");
        QTRY_VERIFY_WITH_TIMEOUT(notified(readRecord(recordPath), 1).size() >= 6, 5000);
        const auto keys = notified(readRecord(recordPath), 1);
        QVERIFY(keys.contains(bluetooth::keyboardReport(0x02, {0x0B})));
        QVERIFY(keys.contains(bluetooth::keyboardReport(0, {0x0C})));

        control.setEnabled(false);
        QVERIFY(!control.connected());
        entries = readRecord(recordPath);
        QVERIFY(hasCall(entries, "UnregisterAdvertisement"));
        QVERIFY(hasCall(entries, "UnregisterApplication"));
        QVERIFY(hasCall(entries, "UnregisterAgent"));
        bluez.kill();
        bluez.waitForFinished();
    }
};

QTEST_MAIN(BluetoothTests)
#include "BluetoothTests.moc"
