// SPDX-License-Identifier: GPL-3.0-only
//
// Checks the messages InputController sends, using a stand-in bridge process.
// When the real bridge's environment is installed, its own decoders then
// validate every recorded message.

#include "InputController.h"

#include <QClipboard>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>

class InputTests final : public QObject {
    Q_OBJECT

private slots:
    void init() {
        QVERIFY(folder_.isValid());
        record_ = folder_.filePath(QString::number(++run_) + ".jsonl");
    }

    void touchKeysAndButtons() {
        auto input = make("normal");
        input->setEnabled(true);
        QVERIFY(!input->ready());
        input->setDevice("TEST-DEVICE");
        QTRY_VERIFY_WITH_TIMEOUT(input->ready(), 10000);

        input->touchDown(0.25, 0.5);
        input->touchMove(0.3, 0.6);
        input->touchMove(1.7, -1.0);
        input->touchUp(1.7, -1.0);
        QVERIFY(input->key(38, true));  // A
        QVERIFY(input->key(50, true));  // left Shift
        QVERIFY(input->key(38, false));
        QVERIFY(input->key(50, false));
        QVERIFY(!input->key(3000, true));
        input->home();
        input->appSwitcher();
        QGuiApplication::clipboard()->setText("hello");
        input->paste();
        QTest::qWait(200);
        input->shutdown();

        const auto lines = recorded();
        QVERIFY(lines.size() > 8);
        QCOMPARE(lines.first().value("argv").toArray(),
            (QJsonArray{"--usb", "--udid", "TEST-DEVICE"}));
        QVERIFY(lines.last().value("closed").toBool());

        QStringList touches;
        QList<QJsonArray> keys;
        QStringList buttons;
        qint64 previous = -1;
        QString pasted;
        for (const auto& line : lines) {
            const auto kind = line.value("kind").toString();
            if (kind.isEmpty()) continue;
            QCOMPARE(line.value("schema").toString(), "iphoneMirror.touch.v2");
            QVERIFY(line.value("seq").toInteger() > previous);
            previous = line.value("seq").toInteger();
            if (kind == "touch_batch") {
                const auto point = line.value("points").toArray()[0].toObject();
                const auto x = point.value("normalizedX").toDouble();
                const auto y = point.value("normalizedY").toDouble();
                QVERIFY(x >= 0 && x <= 1 && y >= 0 && y <= 1);
                touches << point.value("action").toString();
            } else if (kind == "keyboard_batch") {
                keys << line.value("usages").toArray();
            } else if (kind == "button_event") {
                buttons << line.value("state").toString();
            } else if (kind == "paste_text") {
                pasted = line.value("text").toString();
            }
        }
        QCOMPARE(touches.first(), "down");
        QCOMPARE(touches.last(), "up");
        QVERIFY(touches.count("move") >= 1);
        QCOMPARE(keys, (QList<QJsonArray>{{4}, {4, 225}, {225}, {}}));
        QCOMPARE(buttons, (QStringList{"down", "double_press", "up"}));
        QCOMPARE(pasted, "hello");
        validateWithBridge();
    }

    void heldInputIsReleasedOnShutdown() {
        auto input = make("normal");
        input->setEnabled(true);
        input->setDevice("TEST-DEVICE");
        QTRY_VERIFY_WITH_TIMEOUT(input->ready(), 10000);
        input->touchDown(0.5, 0.5);
        input->key(38, true);
        input->shutdown();
        const auto lines = recorded();
        QVERIFY(lines.size() >= 6);
        const auto release = lines[lines.size() - 3];
        QCOMPARE(release.value("points").toArray()[0].toObject()
            .value("action").toString(), "up");
        QCOMPARE(lines[lines.size() - 2].value("usages").toArray(), QJsonArray());
    }

    void scrollingIsADragThatEnds() {
        auto input = make("normal");
        input->setEnabled(true);
        input->setDevice("TEST-DEVICE");
        QTRY_VERIFY_WITH_TIMEOUT(input->ready(), 10000);
        for (int step = 0; step < 20; ++step) {
            input->scroll(0.5, 0.5, 0, -0.08);
            QTest::qWait(10);
        }
        QTest::qWait(400);
        input->shutdown();
        int downs = 0;
        int ups = 0;
        for (const auto& line : recorded()) {
            if (line.value("kind").toString() != "touch_batch") continue;
            const auto action = line.value("points").toArray()[0].toObject()
                .value("action").toString();
            downs += action == "down";
            ups += action == "up";
        }
        // Long travel is split into drags, each one lifted.
        QVERIFY(downs > 1);
        QCOMPARE(ups, downs);
    }

    void searchIsCommandSpace() {
        auto input = make("normal");
        input->setEnabled(true);
        input->setDevice("TEST-DEVICE");
        QTRY_VERIFY_WITH_TIMEOUT(input->ready(), 10000);
        // Control is already held, as it is when the shortcut is pressed.
        QVERIFY(input->key(37, true));
        input->search();
        QTest::qWait(300);
        QVERIFY(input->key(37, false));
        input->shutdown();
        QList<QJsonArray> keys;
        for (const auto& line : recorded()) {
            if (line.value("kind").toString() == "keyboard_batch")
                keys << line.value("usages").toArray();
        }
        QCOMPARE(keys, (QList<QJsonArray>{{227}, {}, {227}, {227, 44}, {}}));
    }

    void developerModeWaitsForTheUser() {
        auto input = make("developer_mode");
        input->setEnabled(true);
        input->setDevice("TEST-DEVICE");
        QTRY_VERIFY_WITH_TIMEOUT(input->needsAction(), 10000);
        QVERIFY(input->message().contains("Developer Mode"));
        QTest::qWait(300);
        QVERIFY(input->needsAction());
        input->setEnabled(false);
        QVERIFY(!input->needsAction());
    }

    void wirelessMirrorsWithoutControl() {
        InputController input("python3", {"/nonexistent"});
        input.setWirelessCommand(
            {IPHONEMIRROR_FAKE_BRIDGE, "normal", record_}, {});
        input.setWireless(true);
        QTRY_VERIFY_WITH_TIMEOUT(input.connected(), 10000);
        QVERIFY(!input.ready());
        // Nothing reaches the device while control is off.
        input.touchDown(0.5, 0.5);
        input.home();
        input.setEnabled(true);
        QVERIFY(input.ready());
        QVERIFY(input.key(38, true));
        // Turning control off lifts the key and keeps the connection.
        input.setEnabled(false);
        QVERIFY(input.connected());
        QVERIFY(!input.key(38, true));
        QTest::qWait(200);
        input.shutdown();

        const auto lines = recorded();
        QCOMPARE(lines.size(), 5);
        // No device was named, so the helper picks the paired one.
        QCOMPARE(lines[0].value("argv").toArray(), QJsonArray());
        QCOMPARE(lines[1].value("kind").toString(), "hub_request");
        QCOMPARE(lines[1].value("action").toString(), "mirror_start");
        QCOMPARE(lines[1].value("generation").toInteger(), 1);
        QCOMPARE(lines[2].value("usages").toArray(), (QJsonArray{4}));
        QCOMPARE(lines[3].value("usages").toArray(), QJsonArray());
        QVERIFY(lines[4].value("closed").toBool());
    }

    void unsupportedMirroringIsExplained() {
        InputController input("python3", {"/nonexistent"});
        input.setWirelessCommand(
            {IPHONEMIRROR_FAKE_BRIDGE, "old_ios", record_}, {});
        input.setWireless(true);
        QTRY_VERIFY_WITH_TIMEOUT(input.mirrorProblem().contains("iOS 27"),
            10000);
        input.setWireless(false);
        QVERIFY(input.mirrorProblem().isEmpty());
        QVERIFY(!input.connected());
    }

    void missingHelperIsReported() {
        InputController input("/nonexistent/python", {});
        input.setEnabled(true);
        input.setDevice("TEST-DEVICE");
        QTRY_VERIFY_WITH_TIMEOUT(input.needsAction(), 5000);
        QVERIFY(input.message().contains("setup-control"));
    }

    void scanCodes() {
        QCOMPARE(InputController::hidUsage(9), 41);    // Escape
        QCOMPARE(InputController::hidUsage(10), 30);   // 1
        QCOMPARE(InputController::hidUsage(19), 39);   // 0
        QCOMPARE(InputController::hidUsage(24), 20);   // Q
        QCOMPARE(InputController::hidUsage(36), 40);   // Enter
        QCOMPARE(InputController::hidUsage(37), 227);  // Control as Command
        QCOMPARE(InputController::hidUsage(52), 29);   // Z
        QCOMPARE(InputController::hidUsage(58), 16);   // M
        QCOMPARE(InputController::hidUsage(65), 44);   // Space
        QCOMPARE(InputController::hidUsage(67), 58);   // F1
        QCOMPARE(InputController::hidUsage(96), 69);   // F12
        QCOMPARE(InputController::hidUsage(111), 82);  // Up
        QCOMPARE(InputController::hidUsage(119), 76);  // Delete
        QCOMPARE(InputController::hidUsage(0), 0);
    }

private:
    std::unique_ptr<InputController> make(const QString& scenario) {
        return std::make_unique<InputController>("python3",
            QStringList{IPHONEMIRROR_FAKE_BRIDGE, scenario, record_});
    }

    QList<QJsonObject> recorded() const {
        QList<QJsonObject> lines;
        QFile file(record_);
        if (file.open(QIODevice::ReadOnly)) {
            while (!file.atEnd())
                lines << QJsonDocument::fromJson(file.readLine()).object();
        }
        return lines;
    }

    // Runs the real bridge's message decoders over the recording.
    void validateWithBridge() const {
        const auto python = QDir::home().filePath(
            ".local/share/iphonemirror/venv/bin/python");
        if (!QFile::exists(python)) {
            qInfo("bridge environment absent; its decoders were not run");
            return;
        }
        QProcess check;
        auto environment = QProcessEnvironment::systemEnvironment();
        environment.insert("PYTHONDONTWRITEBYTECODE", "1");
        check.setProcessEnvironment(environment);
        check.start(python, {"-c", R"(
import json, sys
sys.path.insert(0, sys.argv[1])
import usb_touch_bridge as b
count = 0
for line in open(sys.argv[2], encoding='utf-8'):
    m = json.loads(line)
    kind = m.get('kind')
    if kind == 'touch_batch': b.decode_touch_batch(m)
    elif kind == 'keyboard_batch': b.decode_keyboard_batch(m)
    elif kind == 'button_event': b.decode_button_event(m)
    elif kind == 'paste_text': assert isinstance(m['text'], str)
    else: continue
    count += 1
print(count)
)", IPHONEMIRROR_BRIDGE_DIR, record_});
        QVERIFY(check.waitForFinished(60000));
        QVERIFY2(check.exitCode() == 0, check.readAllStandardError().constData());
        QVERIFY(check.readAllStandardOutput().trimmed().toInt() > 8);
    }

    QTemporaryDir folder_;
    QString record_;
    int run_{};
};

QTEST_MAIN(InputTests)
#include "InputTests.moc"
