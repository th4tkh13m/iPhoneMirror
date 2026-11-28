// SPDX-License-Identifier: GPL-3.0-only

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import iPhoneMirror

Window {
    id: window

    // main() configures Vulkan on the window before showing it.
    visible: false
    width: 390
    height: 844
    minimumWidth: 160
    minimumHeight: 160
    title: qsTr("iPhone Mirror")
    color: "transparent"
    flags: borderless ? Qt.Window | Qt.FramelessWindowHint : Qt.Window

    property bool borderless: false
    readonly property bool fullScreen: visibility === Window.FullScreen
    // A phone's corners are about an eighth of its short side.
    readonly property real corner: borderless && !fullScreen
        ? Math.min(width, height) * 0.12 : 0

    // While the device takes input, plain keys and clicks belong to it.
    readonly property bool controlling: input.ready

    // A pointer position as fractions of the picture.
    function onPicture(x, y) {
        const rect = mirror.pictureRect()
        if (rect.width <= 0 || rect.height <= 0)
            return null
        return Qt.point((x - rect.x) / rect.width, (y - rect.y) / rect.height)
    }

    onActiveChanged: if (!active) input.releaseAll()
    // Typing reaches the device as soon as control is ready, wherever the focus
    // was before.
    onControllingChanged: if (controlling) keyboard.forceActiveFocus()

    function toggleFullScreen() {
        visibility = fullScreen ? Window.Windowed : Window.FullScreen
    }

    // Matches the window to the picture's shape, keeping its long side, so a
    // rotation turns the window rather than adding black bars.
    function fitToSource() {
        const source = mirror.sourceSize
        if (fullScreen || visibility === Window.Maximized
                || source.width <= 0 || source.height <= 0)
            return
        const limit = Math.min(Screen.desktopAvailableHeight,
            Screen.height) * 0.88
        const longSide = Math.min(limit, Math.max(width, height))
        const scale = longSide / Math.max(source.width, source.height)
        width = Math.round(source.width * scale)
        height = Math.round(source.height * scale)
    }

    Rectangle {
        anchors.fill: parent
        color: "black"
        radius: window.corner
    }

    MirrorView {
        id: mirror
        objectName: "mirror"
        anchors.fill: parent
        active: controller.live
        cornerRadius: window.corner
        onSourceSizeChanged: window.fitToSource()
    }

    ColumnLayout {
        anchors.centerIn: parent
        width: parent.width - 48
        spacing: 12
        visible: !mirror.hasPicture

        BusyIndicator {
            Layout.alignment: Qt.AlignHCenter
            running: parent.visible && mirror.error === ""
        }
        Label {
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.WordWrap
            color: "white"
            font.pointSize: 14
            font.bold: true
            text: mirror.error === "" ? controller.title : qsTr("Display problem")
        }
        Label {
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.WordWrap
            color: "#c0c0c0"
            text: mirror.error === "" ? controller.detail : mirror.error
        }
    }

    Label {
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 24
        visible: controller.protectedContent
            || (controller.stalled && mirror.hasPicture)
        padding: 8
        color: "white"
        text: controller.protectedContent
            ? qsTr("This content is protected and cannot be mirrored")
            : qsTr("Nothing is arriving from your iPhone")
        wrapMode: Text.WordWrap
        width: Math.min(implicitWidth, parent.width - 32)
        background: Rectangle { color: "#c0202020"; radius: 8 }
    }

    // Keys not claimed by a shortcut go to the device.
    Item {
        id: keyboard
        objectName: "keyboard"
        anchors.fill: parent
        focus: true
        Keys.onPressed: event => {
            if (window.controlling)
                event.accepted = event.isAutoRepeat
                    || input.key(event.nativeScanCode, true)
        }
        Keys.onReleased: event => {
            if (window.controlling)
                event.accepted = event.isAutoRepeat
                    || input.key(event.nativeScanCode, false)
        }
    }

    MouseArea {
        anchors.fill: parent
        enabled: window.controlling
        acceptedButtons: Qt.LeftButton
        preventStealing: true
        onPressed: mouse => {
            keyboard.forceActiveFocus()
            const at = window.onPicture(mouse.x, mouse.y)
            if (at && at.x >= 0 && at.x <= 1 && at.y >= 0 && at.y <= 1)
                input.touchDown(at.x, at.y)
        }
        onPositionChanged: mouse => {
            const at = window.onPicture(mouse.x, mouse.y)
            if (at) input.touchMove(at.x, at.y)
        }
        onReleased: mouse => {
            const at = window.onPicture(mouse.x, mouse.y)
            if (at) input.touchUp(at.x, at.y)
        }
        onCanceled: input.releaseAll()
        onWheel: wheel => {
            const at = window.onPicture(wheel.x, wheel.y)
            if (!at) return
            // One wheel notch moves the finger a twelfth of the picture.
            input.scroll(at.x, at.y, wheel.angleDelta.x / 1440,
                wheel.angleDelta.y / 1440)
        }
    }

    TapHandler {
        acceptedButtons: Qt.LeftButton
        enabled: !window.controlling
        onDoubleTapped: window.toggleFullScreen()
    }
    TapHandler {
        acceptedButtons: Qt.RightButton
        onTapped: menu.popup()
    }
    // Without a title bar the picture itself is the handle.
    DragHandler {
        target: null
        enabled: window.borderless && !window.fullScreen && !window.controlling
        onActiveChanged: if (active) window.startSystemMove()
    }

    Menu {
        id: menu
        objectName: "menu"
        onClosed: keyboard.forceActiveFocus()
        popupType: Popup.Window
        MenuItem {
            text: qsTr("Connect over Wi-Fi\tCtrl+W")
            checkable: true
            checked: controller.wireless
            onTriggered: controller.wireless = checked
        }
        MenuItem {
            text: qsTr("Control iPhone\tCtrl+K")
            checkable: true
            checked: input.enabled
            onTriggered: input.enabled = checked
        }
        MenuItem {
            text: qsTr("Home\tCtrl+H")
            enabled: window.controlling
            onTriggered: input.home()
        }
        MenuItem {
            text: qsTr("App switcher\tCtrl+Shift+H")
            enabled: window.controlling
            onTriggered: input.appSwitcher()
        }
        MenuItem {
            text: qsTr("Search\tCtrl+Space")
            enabled: window.controlling
            onTriggered: input.search()
        }
        MenuItem {
            text: qsTr("Lock button\tCtrl+L")
            enabled: window.controlling
            onTriggered: input.lockButton()
        }
        MenuItem {
            text: qsTr("Volume up\tCtrl+Up")
            enabled: window.controlling
            onTriggered: input.volumeUp()
        }
        MenuItem {
            text: qsTr("Volume down\tCtrl+Down")
            enabled: window.controlling
            onTriggered: input.volumeDown()
        }
        MenuItem {
            text: qsTr("Paste\tCtrl+V")
            enabled: window.controlling
            onTriggered: input.paste()
        }
        MenuSeparator {}
        MenuItem {
            text: qsTr("Mute\tM")
            checkable: true
            checked: controller.muted
            onTriggered: controller.muted = checked
        }
        MenuItem {
            text: qsTr("Take screenshot\tS")
            enabled: mirror.hasPicture
            onTriggered: app.screenshot()
        }
        MenuSeparator {}
        MenuItem {
            text: qsTr("Borderless\tB")
            checkable: true
            checked: window.borderless
            onTriggered: window.borderless = checked
        }
        MenuItem {
            text: window.fullScreen ? qsTr("Leave full screen\tF11")
                                    : qsTr("Full screen\tF11")
            onTriggered: window.toggleFullScreen()
        }
        MenuItem {
            text: qsTr("Reconnect")
            onTriggered: controller.reconnect()
        }
        MenuSeparator {}
        MenuItem {
            text: qsTr("Quit\tCtrl+Q")
            onTriggered: window.close()
        }
    }

    // Plain letters act on the window only while the device is not typing; with
    // Control they always do.
    Shortcut {
        sequences: window.controlling ? ["Ctrl+M"] : ["M", "Ctrl+M"]
        onActivated: controller.muted = !controller.muted
    }
    Shortcut {
        sequences: window.controlling ? ["Ctrl+S"] : ["S", "Ctrl+S"]
        enabled: mirror.hasPicture
        onActivated: app.screenshot()
    }
    Shortcut {
        sequences: window.controlling ? ["Ctrl+B"] : ["B", "Ctrl+B"]
        onActivated: window.borderless = !window.borderless
    }
    Shortcut { sequence: "F11"; onActivated: window.toggleFullScreen() }
    Shortcut {
        sequence: "Escape"
        enabled: window.fullScreen && !window.controlling
        onActivated: window.toggleFullScreen()
    }
    Shortcut {
        sequence: "Ctrl+W"
        onActivated: controller.wireless = !controller.wireless
    }
    Shortcut { sequence: "Ctrl+K"; onActivated: input.enabled = !input.enabled }
    Shortcut { sequence: "Ctrl+H"; enabled: window.controlling; onActivated: input.home() }
    Shortcut { sequence: "Ctrl+Shift+H"; enabled: window.controlling; onActivated: input.appSwitcher() }
    Shortcut { sequence: "Ctrl+Space"; enabled: window.controlling; onActivated: input.search() }
    Shortcut { sequence: "Ctrl+L"; enabled: window.controlling; onActivated: input.lockButton() }
    Shortcut { sequence: "Ctrl+Up"; enabled: window.controlling; onActivated: input.volumeUp() }
    Shortcut { sequence: "Ctrl+Down"; enabled: window.controlling; onActivated: input.volumeDown() }
    Shortcut { sequence: "Ctrl+V"; enabled: window.controlling; onActivated: input.paste() }
    // Named outright: StandardKey.Quit has no binding on every platform theme.
    Shortcut { sequence: "Ctrl+Q"; onActivated: window.close() }

    // How control is getting on, until it works.
    Rectangle {
        objectName: "controlPanel"
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.margins: 12
        // Over Wi-Fi the window's own notice reports the connection until a
        // picture is up.
        visible: input.enabled && !input.ready
            && (!controller.wireless || mirror.hasPicture || input.needsAction)
        height: controlColumn.implicitHeight + 20
        radius: 10
        color: "#e0202020"

        // Clicks on the panel stay on it.
        MouseArea { anchors.fill: parent }

        ColumnLayout {
            id: controlColumn
            anchors.fill: parent
            anchors.margins: 10
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: "white"
                text: input.message
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                Button {
                    text: qsTr("Turn off")
                    focusPolicy: Qt.NoFocus
                    onClicked: input.enabled = false
                }
                Button {
                    text: qsTr("Retry")
                    visible: input.needsAction
                    focusPolicy: Qt.NoFocus
                    onClicked: input.retry()
                }
            }
        }
    }

    Label {
        id: toast
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.top: parent.top
        anchors.topMargin: 48
        visible: toastTimer.running
        padding: 8
        color: "white"
        width: Math.min(implicitWidth, parent.width - 32)
        wrapMode: Text.Wrap
        background: Rectangle { color: "#c0202020"; radius: 8 }
    }
    Timer { id: toastTimer; interval: 2500 }
    Connections {
        target: app
        function onNotice(text) {
            toast.text = text
            toastTimer.restart()
        }
    }
}
