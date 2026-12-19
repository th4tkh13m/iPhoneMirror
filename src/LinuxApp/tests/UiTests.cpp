// SPDX-License-Identifier: GPL-3.0-only
//
// Drives Main.qml with stand-ins for the session and the picture, so the
// controls and notices are checked without a device or a GPU.

#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSignalSpy>
#include <QTest>

class FakeController final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool live MEMBER live NOTIFY changed)
    Q_PROPERTY(QString title MEMBER title NOTIFY changed)
    Q_PROPERTY(QString detail MEMBER detail NOTIFY changed)
    Q_PROPERTY(bool protectedContent MEMBER protectedContent NOTIFY changed)
    Q_PROPERTY(bool stalled MEMBER stalled NOTIFY changed)
    Q_PROPERTY(bool muted MEMBER muted NOTIFY changed)
    Q_PROPERTY(bool wireless MEMBER wireless NOTIFY changed)

public:
    bool wireless{};
    Q_INVOKABLE void reconnect() { ++reconnects; }
    bool live{};
    bool protectedContent{};
    bool stalled{};
    bool muted{};
    int reconnects{};
    QString title{QStringLiteral("Connect your iPhone")};
    QString detail;

signals:
    void changed();
};

class FakeApp final : public QObject {
    Q_OBJECT

public:
    Q_INVOKABLE void screenshot() { ++screenshots; }
    int screenshots{};

signals:
    void notice(const QString& text);
};

class FakeInput final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool enabled MEMBER enabled NOTIFY changed)
    Q_PROPERTY(bool ready MEMBER ready NOTIFY changed)
    Q_PROPERTY(bool needsAction MEMBER needsAction NOTIFY changed)
    Q_PROPERTY(QString message MEMBER message NOTIFY changed)

public:
    bool enabled{};
    bool ready{};
    bool needsAction{};
    QString message;
    QStringList calls;
    QList<QPointF> points;

    Q_INVOKABLE void touchDown(qreal x, qreal y) { note("down"); points << QPointF(x, y); }
    Q_INVOKABLE void touchMove(qreal x, qreal y) { note("move"); points << QPointF(x, y); }
    Q_INVOKABLE void touchUp(qreal x, qreal y) { note("up"); points << QPointF(x, y); }
    Q_INVOKABLE void scroll(qreal, qreal, qreal, qreal) { note("scroll"); }
    Q_INVOKABLE bool key(quint32, bool pressed) { note(pressed ? "press" : "release"); return true; }
    Q_INVOKABLE void releaseAll() { note("releaseAll"); }
    Q_INVOKABLE void home() { note("home"); }
    Q_INVOKABLE void appSwitcher() { note("appSwitcher"); }
    Q_INVOKABLE void search() { note("search"); }
    Q_INVOKABLE void lockButton() { note("lock"); }
    Q_INVOKABLE void volumeUp() { note("volumeUp"); }
    Q_INVOKABLE void volumeDown() { note("volumeDown"); }
    Q_INVOKABLE void paste() { note("paste"); }
    Q_INVOKABLE void retry() { note("retry"); }

signals:
    void changed();

private:
    void note(const QString& call) { calls << call; }
};

class FakeBluetooth final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool enabled MEMBER enabled NOTIFY changed)
    Q_PROPERTY(bool connected MEMBER connected NOTIFY changed)
    Q_PROPERTY(QString message MEMBER message NOTIFY changed)
    Q_PROPERTY(QString deviceName MEMBER deviceName NOTIFY changed)
    Q_PROPERTY(double pointerSpeed MEMBER pointerSpeed NOTIFY changed)
    Q_PROPERTY(bool landscapeTurnedLeft MEMBER landscapeTurnedLeft NOTIFY changed)

public:
    bool enabled{};
    bool connected{};
    QString message;
    QString deviceName;
    double pointerSpeed{5.0};
    bool landscapeTurnedLeft{};
    QStringList calls;
    QList<QPointF> points;

    Q_INVOKABLE void pointer(qreal x, qreal y, qreal, qreal) {
        calls << "pointer";
        points << QPointF(x, y);
    }
    Q_INVOKABLE void button(int, bool pressed) { calls << (pressed ? "down" : "up"); }
    Q_INVOKABLE void wheel(qreal) { calls << "wheel"; }
    Q_INVOKABLE bool key(quint32, bool pressed) { calls << (pressed ? "press" : "release"); return true; }
    Q_INVOKABLE void releaseAll() { calls << "releaseAll"; }
    Q_INVOKABLE void realign() { calls << "realign"; }
    Q_INVOKABLE void home() { calls << "home"; }
    Q_INVOKABLE void appSwitcher() { calls << "appSwitcher"; }
    Q_INVOKABLE void controlCenter() { calls << "controlCenter"; }
    Q_INVOKABLE void notificationCenter() { calls << "notificationCenter"; }
    Q_INVOKABLE void search() { calls << "search"; }
    Q_INVOKABLE void lockButton() { calls << "lock"; }
    Q_INVOKABLE void volumeUp() { calls << "volumeUp"; }
    Q_INVOKABLE void volumeDown() { calls << "volumeDown"; }
    Q_INVOKABLE void paste() { calls << "paste"; }

signals:
    void changed();
};

class FakeMirror : public QQuickItem {
    Q_OBJECT
    Q_PROPERTY(bool active MEMBER active NOTIFY changed)
    Q_PROPERTY(qreal cornerRadius MEMBER cornerRadius NOTIFY changed)
    Q_PROPERTY(QSize sourceSize MEMBER sourceSize NOTIFY sourceSizeChanged)
    Q_PROPERTY(bool hasPicture MEMBER hasPicture NOTIFY changed)
    Q_PROPERTY(QString error MEMBER error NOTIFY changed)

public:
    // The picture fills the middle half of the width.
    Q_INVOKABLE QRectF pictureRect() const {
        return {width() / 4, 0, width() / 2, height()};
    }
    bool active{};
    qreal cornerRadius{};
    QSize sourceSize;
    bool hasPicture{};
    QString error;

signals:
    void changed();
    void sourceSizeChanged();
};

class UiTests final : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        qmlRegisterType<FakeMirror>("iPhoneMirror", 1, 0, "MirrorView");
        engine_.rootContext()->setContextProperty("controller", &controller_);
        engine_.rootContext()->setContextProperty("app", &app_);
        engine_.rootContext()->setContextProperty("input", &input_);
        engine_.rootContext()->setContextProperty("bluetooth", &bluetooth_);
        engine_.load(QUrl("qrc:/ui/Main.qml"));
        QVERIFY(!engine_.rootObjects().isEmpty());
        window_ = qobject_cast<QQuickWindow*>(engine_.rootObjects().constFirst());
        QVERIFY(window_);
        mirror_ = window_->findChild<FakeMirror*>("mirror");
        QVERIFY(mirror_);
        window_->show();
        window_->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window_));
    }

    void muteKeyToggles() {
        QTest::keyClick(window_, Qt::Key_M);
        QTRY_VERIFY(controller_.muted);
        QTest::keyClick(window_, Qt::Key_M);
        QTRY_VERIFY(!controller_.muted);
    }

    void screenshotNeedsAPicture() {
        QTest::keyClick(window_, Qt::Key_S);
        QTest::qWait(50);
        QCOMPARE(app_.screenshots, 0);
        setPicture(true);
        QTest::keyClick(window_, Qt::Key_S);
        QTRY_COMPARE(app_.screenshots, 1);
    }

    void borderlessRoundsTheCorners() {
        QTest::keyClick(window_, Qt::Key_B);
        QTRY_VERIFY(window_->flags().testFlag(Qt::FramelessWindowHint));
        QTRY_VERIFY(mirror_->cornerRadius > 0);
        QTest::keyClick(window_, Qt::Key_B);
        QTRY_VERIFY(!window_->flags().testFlag(Qt::FramelessWindowHint));
        QTRY_COMPARE(mirror_->cornerRadius, 0.0);
    }

    void fullScreenKeys() {
        QTest::keyClick(window_, Qt::Key_F11);
        QTRY_COMPARE(window_->visibility(), QWindow::FullScreen);
        QTest::keyClick(window_, Qt::Key_Escape);
        QTRY_COMPARE(window_->visibility(), QWindow::Windowed);
    }

    void doubleClickTogglesFullScreen() {
        QTest::mouseDClick(window_, Qt::LeftButton, {},
            {window_->width() / 2, window_->height() / 2});
        QTRY_COMPARE(window_->visibility(), QWindow::FullScreen);
        QTest::keyClick(window_, Qt::Key_Escape);
        QTRY_COMPARE(window_->visibility(), QWindow::Windowed);
    }

    void rotationTurnsTheWindow() {
        window_->resize(390, 844);
        mirror_->sourceSize = {2000, 1000};
        emit mirror_->sourceSizeChanged();
        QTRY_VERIFY(window_->width() > window_->height());
        mirror_->sourceSize = {1000, 2000};
        emit mirror_->sourceSizeChanged();
        QTRY_VERIFY(window_->height() > window_->width());
    }

    void noticesFollowTheSession() {
        setPicture(true);
        QVERIFY(!visibleText("Nothing is arriving"));
        controller_.stalled = true;
        emit controller_.changed();
        QTRY_VERIFY(visibleText("Nothing is arriving"));
        controller_.stalled = false;
        controller_.protectedContent = true;
        emit controller_.changed();
        QTRY_VERIFY(visibleText("protected"));
        controller_.protectedContent = false;
        emit controller_.changed();
        QTRY_VERIFY(!visibleText("protected"));
    }

    void statusShowsWithoutAPicture() {
        setPicture(false);
        QTRY_VERIFY(visibleText("Connect your iPhone"));
        setPicture(true);
        QTRY_VERIFY(!visibleText("Connect your iPhone"));
    }

    void gearOpensTheSettings() {
        setPicture(false);
        auto* settings = window_->findChild<QObject*>("settings");
        auto* gear = window_->findChild<QQuickItem*>("settingsButton");
        QVERIFY(settings);
        QVERIFY(gear);
        // Before a picture arrives the gear is always there.
        QTRY_VERIFY(gear->isVisible());
        QVERIFY(!window_->findChild<QQuickItem*>("homeButton")->isVisible());
        // A right click no longer opens anything.
        QTest::mouseClick(window_, Qt::RightButton, {}, {10, 10});
        QTest::qWait(100);
        QVERIFY(!settings->property("visible").toBool());

        click(gear);
        QTRY_VERIFY(settings->property("visible").toBool());
        // A switch in it acts at once and leaves it open.
        auto* mute = window_->findChild<QQuickItem*>("muteSwitch");
        QVERIFY(mute);
        QTRY_VERIFY(mute->isVisible());
        const bool muted = controller_.muted;
        click(mute);
        QTRY_COMPARE(controller_.muted, !muted);
        QVERIFY(settings->property("visible").toBool());
        // The gear again closes it.
        click(gear);
        QTRY_VERIFY(!settings->property("visible").toBool());
        controller_.muted = muted;
        emit controller_.changed();

        // So does a click outside, which goes no further.
        click(gear);
        QTRY_VERIFY(settings->property("visible").toBool());
        QTest::mouseClick(window_, Qt::LeftButton, {}, {5, 5});
        QTRY_VERIFY(!settings->property("visible").toBool());
        window_->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window_));
        setPicture(true);
    }

    void controlKeyTogglesControl() {
        QTest::keyClick(window_, Qt::Key_K, Qt::ControlModifier);
        QTRY_VERIFY(input_.enabled);
        QTest::keyClick(window_, Qt::Key_K, Qt::ControlModifier);
        QTRY_VERIFY(!input_.enabled);
    }

    void wifiKeyTogglesTheConnection() {
        QTest::keyClick(window_, Qt::Key_W, Qt::ControlModifier);
        QTRY_VERIFY(controller_.wireless);
        QTest::keyClick(window_, Qt::Key_W, Qt::ControlModifier);
        QTRY_VERIFY(!controller_.wireless);
    }

    void controlPanelShowsUntilReady() {
        input_.enabled = true;
        input_.message = "Developer Mode is off";
        emit input_.changed();
        QTRY_VERIFY(visibleText("Developer Mode is off"));
        input_.ready = true;
        emit input_.changed();
        QTRY_VERIFY(!visibleText("Developer Mode is off"));
    }

    void pointerAndKeysGoToTheDevice() {
        setPicture(true);
        input_.enabled = input_.ready = true;
        emit input_.changed();
        input_.calls.clear();
        input_.points.clear();
        const bool muted = controller_.muted;
        const int shots = app_.screenshots;
        const QPoint centre(window_->width() / 2, window_->height() / 2);
        QTest::mousePress(window_, Qt::LeftButton, {}, centre);
        QTest::mouseMove(window_, centre + QPoint(20, 30));
        QTest::mouseRelease(window_, Qt::LeftButton, {}, centre + QPoint(20, 30));
        QTRY_VERIFY(input_.calls.contains("up"));
        QVERIFY(input_.calls.contains("down"));
        QVERIFY(input_.calls.contains("move"));
        QVERIFY(qAbs(input_.points.first().x() - 0.5) < 0.02);
        QVERIFY(qAbs(input_.points.first().y() - 0.5) < 0.02);

        // A click beside the picture is not a touch.
        input_.calls.clear();
        QTest::mouseClick(window_, Qt::LeftButton, {}, {5, centre.y()});
        QVERIFY(!input_.calls.contains("down"));

        // A double click is two touches, not full screen.
        QTest::mouseDClick(window_, Qt::LeftButton, {}, centre);
        QTest::qWait(50);
        QCOMPARE(window_->visibility(), QWindow::Windowed);

        input_.calls.clear();
        QTest::keyClick(window_, Qt::Key_M);
        QTest::keyClick(window_, Qt::Key_S);
        QTRY_COMPARE(input_.calls.count("press"), 2);
        QCOMPARE(controller_.muted, muted);
        QCOMPARE(app_.screenshots, shots);
    }

    void controlShortcuts() {
        input_.calls.clear();
        QTest::keyClick(window_, Qt::Key_H, Qt::ControlModifier);
        QTest::keyClick(window_, Qt::Key_H, Qt::ControlModifier | Qt::ShiftModifier);
        QTest::keyClick(window_, Qt::Key_Space, Qt::ControlModifier);
        QTRY_VERIFY(input_.calls.contains("search"));
        QTest::keyClick(window_, Qt::Key_L, Qt::ControlModifier);
        QTest::keyClick(window_, Qt::Key_Up, Qt::ControlModifier);
        QTest::keyClick(window_, Qt::Key_Down, Qt::ControlModifier);
        QTest::keyClick(window_, Qt::Key_V, Qt::ControlModifier);
        for (const auto* call : {"home", "appSwitcher", "lock", "volumeUp",
                 "volumeDown", "paste"})
            QTRY_VERIFY(input_.calls.contains(call));
        const bool muted = controller_.muted;
        QTest::keyClick(window_, Qt::Key_M, Qt::ControlModifier);
        QTRY_COMPARE(controller_.muted, !muted);
        input_.enabled = input_.ready = false;
        emit input_.changed();
    }

    void deviceButtonsShowWhileThePointerMoves() {
        setPicture(true);
        input_.enabled = input_.ready = true;
        emit input_.changed();
        auto* bar = window_->findChild<QQuickItem*>("deviceButtons");
        auto* apps = window_->findChild<QQuickItem*>("appSwitcherButton");
        QVERIFY(bar);
        QVERIFY(apps);
        // Hidden once the pointer rests.
        QTRY_VERIFY_WITH_TIMEOUT(!bar->isVisible(), 5000);
        const QPoint centre(window_->width() / 2, window_->height() / 2);
        QTest::mouseMove(window_, centre);
        QTest::mouseMove(window_, centre + QPoint(5, 5));
        QTRY_VERIFY(bar->isVisible());

        // A click on a button presses it and is not a touch on the picture.
        input_.calls.clear();
        const auto at = apps->mapToScene(
            QPointF(apps->width() / 2, apps->height() / 2)).toPoint();
        QTest::mouseMove(window_, at);
        QTest::mouseClick(window_, Qt::LeftButton, {}, at);
        QTRY_VERIFY(input_.calls.contains("appSwitcher"));
        QVERIFY(!input_.calls.contains("down"));

        input_.enabled = input_.ready = false;
        emit input_.changed();
        QTRY_VERIFY(!apps->isVisible());
    }

    void bluetoothDrivesThePointerAndKeys() {
        setPicture(true);
        mirror_->sourceSize = QSize(1179, 2556);
        emit mirror_->sourceSizeChanged();
        // While waiting for the iPhone, the panel says what to do.
        bluetooth_.enabled = true;
        bluetooth_.message = QStringLiteral("Pair with iPhone Mirror");
        emit bluetooth_.changed();
        QTRY_VERIFY(visibleText("Pair with iPhone Mirror"));

        bluetooth_.connected = true;
        emit bluetooth_.changed();
        QTRY_VERIFY(!visibleText("Pair with iPhone Mirror"));
        bluetooth_.calls.clear();
        input_.calls.clear();

        // Hovering moves the iPhone's pointer; a click presses its button.
        const QPoint centre(window_->width() / 2, window_->height() / 2);
        QTest::mouseMove(window_, centre - QPoint(10, 10));
        QTest::mouseMove(window_, centre);
        QTRY_VERIFY(bluetooth_.calls.contains("pointer"));
        QVERIFY(qAbs(bluetooth_.points.last().x() - 0.5) < 0.02);
        QVERIFY(qAbs(bluetooth_.points.last().y() - 0.5) < 0.02);
        QTest::mouseClick(window_, Qt::LeftButton, {}, centre);
        QTRY_VERIFY(bluetooth_.calls.contains("up"));
        QVERIFY(bluetooth_.calls.contains("down"));
        QTest::keyClick(window_, Qt::Key_A);
        QTRY_VERIFY(bluetooth_.calls.contains("press"));
        QTest::keyClick(window_, Qt::Key_H, Qt::ControlModifier);
        QTRY_VERIFY(bluetooth_.calls.contains("home"));
        QTest::keyClick(window_, Qt::Key_C, Qt::ControlModifier | Qt::ShiftModifier);
        QTRY_VERIFY(bluetooth_.calls.contains("controlCenter"));
        QVERIFY(input_.calls.isEmpty());

        // Touch through the developer services takes over once it is ready.
        input_.enabled = input_.ready = true;
        emit input_.changed();
        bluetooth_.calls.clear();
        QTest::keyClick(window_, Qt::Key_H, Qt::ControlModifier);
        QTRY_VERIFY(input_.calls.contains("home"));
        QVERIFY(!bluetooth_.calls.contains("home"));

        input_.enabled = input_.ready = false;
        emit input_.changed();
        bluetooth_.enabled = bluetooth_.connected = false;
        emit bluetooth_.changed();
        setPicture(false);
    }

    void quitKeyClosesTheWindow() {
        QTest::keyClick(window_, Qt::Key_Q, Qt::ControlModifier);
        QTRY_VERIFY(!window_->isVisible());
    }

private:
    // Clicks an item in the middle.
    void click(QQuickItem* item) {
        const auto at = item->mapToScene(
            QPointF(item->width() / 2, item->height() / 2)).toPoint();
        QTest::mouseMove(window_, at);
        QTest::mouseClick(window_, Qt::LeftButton, {}, at);
    }

    void setPicture(bool present) {
        mirror_->hasPicture = present;
        emit mirror_->changed();
    }

    // True when some visible item shows text containing `part`.
    bool visibleText(const QString& part) const {
        const auto search = [&](const auto& self, QQuickItem* item) -> bool {
            if (!item->isVisible()) return false;
            if (item->property("text").toString().contains(part)) return true;
            for (auto* child : item->childItems()) {
                if (self(self, child)) return true;
            }
            return false;
        };
        return search(search, window_->contentItem());
    }

    FakeController controller_;
    FakeApp app_;
    FakeInput input_;
    FakeBluetooth bluetooth_;
    QQmlApplicationEngine engine_;
    QQuickWindow* window_{};
    FakeMirror* mirror_{};
};

QTEST_MAIN(UiTests)
#include "UiTests.moc"
