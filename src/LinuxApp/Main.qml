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
    // Control through the developer services (touch) wins; otherwise the
    // computer acts as a Bluetooth keyboard and mouse.
    readonly property bool viaBluetooth: !input.ready && bluetooth.connected
    readonly property bool controlling: input.ready || viaBluetooth
    // Whichever of the two is driving the iPhone.
    readonly property var device: viaBluetooth ? bluetooth : input

    // A pointer position as fractions of the picture.
    function onPicture(x, y) {
        const rect = mirror.pictureRect()
        if (rect.width <= 0 || rect.height <= 0)
            return null
        return Qt.point((x - rect.x) / rect.width, (y - rect.y) / rect.height)
    }

    onActiveChanged: if (!active) { input.releaseAll(); bluetooth.releaseAll() }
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
                    || window.device.key(event.nativeScanCode, true)
        }
        Keys.onReleased: event => {
            if (window.controlling)
                event.accepted = event.isAutoRepeat
                    || window.device.key(event.nativeScanCode, false)
        }
    }

    // Touch through the developer services.
    MouseArea {
        anchors.fill: parent
        enabled: input.ready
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

    // A Bluetooth mouse: the iPhone's pointer follows this one over the
    // picture, and leaving the picture lines it up again.
    MouseArea {
        id: bluetoothMouse
        objectName: "bluetoothMouse"
        anchors.fill: parent
        enabled: window.viaBluetooth
        hoverEnabled: true
        acceptedButtons: Qt.LeftButton
        preventStealing: true
        function follow(x, y) {
            const at = window.onPicture(x, y)
            const source = mirror.sourceSize
            if (at) bluetooth.pointer(at.x, at.y, source.width, source.height)
        }
        onPositionChanged: mouse => follow(mouse.x, mouse.y)
        onPressed: mouse => {
            keyboard.forceActiveFocus()
            follow(mouse.x, mouse.y)
            bluetooth.button(1, true)
        }
        onReleased: mouse => bluetooth.button(1, false)
        onExited: {
            const source = mirror.sourceSize
            bluetooth.pointer(-1, -1, source.width, source.height)
        }
        onCanceled: bluetooth.releaseAll()
        onWheel: wheel => bluetooth.wheel(wheel.angleDelta.y)
    }

    TapHandler {
        acceptedButtons: Qt.LeftButton
        enabled: !window.controlling
        onDoubleTapped: window.toggleFullScreen()
    }
    // Without a title bar the picture itself is the handle.
    DragHandler {
        target: null
        enabled: window.borderless && !window.fullScreen && !window.controlling
        onActiveChanged: if (active) window.startSystemMove()
    }

    // Settings, opened from the gear at the bottom of the window.
    Popup {
        id: settings
        objectName: "settings"
        // Modal, so a click anywhere outside closes it and goes no further.
        modal: true
        dim: false
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
        padding: 12
        width: Math.min(340, window.width - 16)
        height: Math.min(settingsColumn.implicitHeight + topPadding + bottomPadding,
            window.height - deviceButtons.height - 40)
        x: (window.width - width) / 2
        y: Math.max(8, window.height - deviceButtons.height - 24 - height)
        onClosed: keyboard.forceActiveFocus()
        palette.window: "#262626"
        palette.windowText: "white"
        palette.text: "white"
        palette.base: "#333333"
        palette.button: "#3a3a3a"
        palette.buttonText: "white"
        palette.highlight: "#3d7eff"
        palette.light: "#4a4a4a"
        palette.midlight: "#404040"
        palette.mid: "#303030"
        palette.dark: "#1a1a1a"
        palette.shadow: "#000000"
        background: Rectangle {
            color: "#1e1e1e"
            radius: 12
            border.color: "#40ffffff"
        }

        // Runs an action once the panel is out of the way.
        function act(action) {
            close()
            pending = action
            settingsLater.restart()
        }
        property var pending: null
        Timer {
            id: settingsLater
            interval: 150
            onTriggered: {
                const action = settings.pending
                settings.pending = null
                if (action) action()
            }
        }

        component Section: Label {
            Layout.fillWidth: true
            Layout.topMargin: 8
            color: "#9a9a9a"
            font.pixelSize: 11
            font.bold: true
            font.capitalization: Font.AllUppercase
        }
        component Toggle: Switch {
            Layout.fillWidth: true
            focusPolicy: Qt.NoFocus
        }
        component Action: Button {
            Layout.fillWidth: true
            focusPolicy: Qt.NoFocus
        }

        contentItem: Flickable {
            clip: true
            contentHeight: settingsColumn.implicitHeight
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar {}

            ColumnLayout {
                id: settingsColumn
                width: parent.width
                spacing: 2

                Section { text: qsTr("Connection"); Layout.topMargin: 0 }
                Toggle {
                    objectName: "wirelessSwitch"
                    text: qsTr("Connect over Wi-Fi  (Ctrl+W)")
                    checked: controller.wireless
                    onToggled: controller.wireless = checked
                }
                Toggle {
                    objectName: "controlSwitch"
                    text: qsTr("Control iPhone  (Ctrl+K)")
                    checked: input.enabled
                    onToggled: input.enabled = checked
                }
                Action {
                    text: qsTr("Reconnect")
                    onClicked: settings.act(() => controller.reconnect())
                }

                Section { text: qsTr("Bluetooth") }
                Toggle {
                    objectName: "bluetoothSwitch"
                    text: qsTr("Bluetooth keyboard and mouse")
                    checked: bluetooth.enabled
                    onToggled: bluetooth.enabled = checked
                }
                Label {
                    Layout.fillWidth: true
                    visible: bluetooth.enabled
                    wrapMode: Text.Wrap
                    color: "#c0c0c0"
                    font.pixelSize: 12
                    text: bluetooth.connected
                        ? (bluetooth.deviceName !== ""
                            ? qsTr("Connected to %1").arg(bluetooth.deviceName)
                            : qsTr("Connected"))
                        : bluetooth.message
                }
                RowLayout {
                    Layout.fillWidth: true
                    Label { text: qsTr("Pointer speed") }
                    Slider {
                        objectName: "pointerSpeed"
                        Layout.fillWidth: true
                        focusPolicy: Qt.NoFocus
                        from: 0.5
                        to: 20
                        stepSize: 0.5
                        value: bluetooth.pointerSpeed
                        onMoved: bluetooth.pointerSpeed = value
                    }
                    Label {
                        text: bluetooth.pointerSpeed.toFixed(1)
                        Layout.preferredWidth: 32
                    }
                }
                Toggle {
                    text: qsTr("Landscape turned left")
                    checked: bluetooth.landscapeTurnedLeft
                    onToggled: bluetooth.landscapeTurnedLeft = checked
                }
                Action {
                    text: qsTr("Line up the pointer  (Ctrl+Shift+A)")
                    enabled: window.viaBluetooth
                    onClicked: settings.act(() => bluetooth.realign())
                }

                Section { text: qsTr("iPhone") }
                GridLayout {
                    Layout.fillWidth: true
                    columns: 2
                    columnSpacing: 4
                    rowSpacing: 4
                    Action {
                        text: qsTr("Control Center")
                        enabled: window.viaBluetooth
                        onClicked: settings.act(() => bluetooth.controlCenter())
                    }
                    Action {
                        text: qsTr("Notifications")
                        enabled: window.viaBluetooth
                        onClicked: settings.act(() => bluetooth.notificationCenter())
                    }
                    Action {
                        text: qsTr("Search")
                        enabled: window.controlling
                        onClicked: settings.act(() => window.device.search())
                    }
                    Action {
                        text: qsTr("Paste")
                        enabled: window.controlling
                        onClicked: settings.act(() => window.device.paste())
                    }
                }

                Section { text: qsTr("Window") }
                Toggle {
                    objectName: "muteSwitch"
                    text: qsTr("Mute  (M)")
                    checked: controller.muted
                    onToggled: controller.muted = checked
                }
                Toggle {
                    text: qsTr("Borderless  (B)")
                    checked: window.borderless
                    onToggled: window.borderless = checked
                }
                GridLayout {
                    Layout.fillWidth: true
                    columns: 2
                    columnSpacing: 4
                    rowSpacing: 4
                    Action {
                        text: window.fullScreen ? qsTr("Leave full screen") : qsTr("Full screen")
                        onClicked: settings.act(() => window.toggleFullScreen())
                    }
                    Action {
                        text: qsTr("Screenshot")
                        enabled: mirror.hasPicture
                        onClicked: settings.act(() => app.screenshot())
                    }
                }
                Action {
                    objectName: "quitButton"
                    text: qsTr("Quit  (Ctrl+Q)")
                    onClicked: window.close()
                }
            }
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
    Shortcut { sequence: "Ctrl+H"; enabled: window.controlling; onActivated: window.device.home() }
    Shortcut { sequence: "Ctrl+Shift+H"; enabled: window.controlling; onActivated: window.device.appSwitcher() }
    Shortcut { sequence: "Ctrl+Space"; enabled: window.controlling; onActivated: window.device.search() }
    Shortcut { sequence: "Ctrl+L"; enabled: window.controlling; onActivated: window.device.lockButton() }
    Shortcut { sequence: "Ctrl+Up"; enabled: window.controlling; onActivated: window.device.volumeUp() }
    Shortcut { sequence: "Ctrl+Down"; enabled: window.controlling; onActivated: window.device.volumeDown() }
    Shortcut { sequence: "Ctrl+V"; enabled: window.controlling; onActivated: window.device.paste() }
    Shortcut { sequence: "Ctrl+Shift+C"; enabled: window.viaBluetooth; onActivated: bluetooth.controlCenter() }
    Shortcut { sequence: "Ctrl+Shift+N"; enabled: window.viaBluetooth; onActivated: bluetooth.notificationCenter() }
    Shortcut { sequence: "Ctrl+Shift+A"; enabled: window.viaBluetooth; onActivated: bluetooth.realign() }
    // Named outright: StandardKey.Quit has no binding on every platform theme.
    Shortcut { sequence: "Ctrl+Q"; onActivated: window.close() }

    // How control is getting on, until it works.
    Rectangle {
        id: controlPanel
        objectName: "controlPanel"
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.margins: 12
        anchors.bottomMargin: deviceButtons.visible ? deviceButtons.height + 28 : 12
        // Over Wi-Fi the window's own notice reports the connection until a
        // picture is up.
        visible: input.enabled && !input.ready && !window.viaBluetooth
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

    // How Bluetooth control is getting on, until the iPhone connects.
    Rectangle {
        objectName: "bluetoothPanel"
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: controlPanel.visible ? controlPanel.top : parent.bottom
        anchors.margins: 12
        anchors.bottomMargin: controlPanel.visible || !deviceButtons.visible
            ? 12 : deviceButtons.height + 28
        visible: bluetooth.enabled && !bluetooth.connected
        height: bluetoothColumn.implicitHeight + 20
        radius: 10
        color: "#e0202020"

        MouseArea { anchors.fill: parent }

        ColumnLayout {
            id: bluetoothColumn
            anchors.fill: parent
            anchors.margins: 10
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: "white"
                text: bluetooth.message
            }
            Button {
                Layout.alignment: Qt.AlignRight
                text: qsTr("Turn off Bluetooth")
                focusPolicy: Qt.NoFocus
                onClicked: bluetooth.enabled = false
            }
        }
    }
    Connections {
        target: bluetooth
        property bool was: false
        function onChanged() {
            if (bluetooth.connected === was) return
            was = bluetooth.connected
            toast.text = was
                ? (bluetooth.deviceName !== ""
                    ? qsTr("Bluetooth: %1 connected").arg(bluetooth.deviceName)
                    : qsTr("Bluetooth: iPhone connected"))
                : qsTr("Bluetooth: iPhone disconnected")
            toastTimer.restart()
            if (was) keyboard.forceActiveFocus()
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

    // The bar at the bottom: settings, and the iPhone's own buttons while
    // controlling. It shows while the pointer moves over the window and hides
    // again when it rests; before a picture arrives it stays.
    HoverHandler {
        id: pointer
        // Qt repeats hover events while the picture redraws, so only a real
        // move counts.
        property point last: Qt.point(-1, -1)
        onPointChanged: {
            const at = point.position
            if (Math.abs(at.x - last.x) + Math.abs(at.y - last.y) < 2) return
            last = at
            buttonsTimer.restart()
        }
    }
    Timer { id: buttonsTimer; interval: 2500 }
    Rectangle {
        id: deviceButtons
        objectName: "deviceButtons"
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 16
        width: buttonRow.implicitWidth + 12
        height: buttonRow.implicitHeight + 12
        radius: height / 2
        color: "#d0202020"
        visible: settings.visible || !mirror.hasPicture
            || buttonsTimer.running || buttonsHover.hovered
        // Clicks on the bar stay on it.
        MouseArea { anchors.fill: parent; acceptedButtons: Qt.AllButtons }
        HoverHandler { id: buttonsHover }

        component DeviceButton: ToolButton {
            focusPolicy: Qt.NoFocus
            palette.buttonText: "white"
            font.pixelSize: 13
            ToolTip.visible: hovered
            ToolTip.delay: 600
            onReleased: keyboard.forceActiveFocus()
        }
        Row {
            id: buttonRow
            anchors.centerIn: parent
            spacing: 2
            DeviceButton {
                id: gearButton
                objectName: "settingsButton"
                ToolTip.text: qsTr("Settings")
                checked: settings.visible
                contentItem: Item {
                    implicitWidth: 22
                    implicitHeight: 22
                    Canvas {
                        id: gear
                        anchors.centerIn: parent
                        width: 18
                        height: 18
                        onPaint: {
                            const ctx = getContext("2d")
                            ctx.reset()
                            const cx = width / 2, cy = height / 2
                            const outer = width / 2, inner = outer * 0.72
                            const teeth = 8
                            ctx.fillStyle = "white"
                            ctx.beginPath()
                            for (let i = 0; i < teeth; ++i) {
                                const a = i * 2 * Math.PI / teeth
                                const points = [[inner, a - 0.39], [outer, a - 0.22],
                                                [outer, a + 0.22], [inner, a + 0.39]]
                                for (let j = 0; j < points.length; ++j) {
                                    const px = cx + points[j][0] * Math.cos(points[j][1])
                                    const py = cy + points[j][0] * Math.sin(points[j][1])
                                    if (i === 0 && j === 0) ctx.moveTo(px, py)
                                    else ctx.lineTo(px, py)
                                }
                            }
                            ctx.closePath()
                            ctx.fill()
                            ctx.globalCompositeOperation = "destination-out"
                            ctx.beginPath()
                            ctx.arc(cx, cy, outer * 0.32, 0, 2 * Math.PI)
                            ctx.fill()
                        }
                    }
                }
                onClicked: settings.visible ? settings.close() : settings.open()
            }
            Rectangle {
                visible: homeButton.visible
                width: 1
                height: gearButton.height - 12
                anchors.verticalCenter: parent.verticalCenter
                color: "#50ffffff"
            }
            DeviceButton {
                id: homeButton
                visible: window.controlling && mirror.hasPicture
                objectName: "homeButton"
                text: qsTr("Home")
                ToolTip.text: qsTr("Home (Ctrl+H)")
                onClicked: window.device.home()
            }
            DeviceButton {
                visible: homeButton.visible
                objectName: "appSwitcherButton"
                text: qsTr("Apps")
                ToolTip.text: qsTr("App switcher (Ctrl+Shift+H)")
                onClicked: window.device.appSwitcher()
            }
            DeviceButton {
                visible: homeButton.visible
                objectName: "lockButton"
                text: qsTr("Lock")
                ToolTip.text: qsTr("Lock button (Ctrl+L)")
                onClicked: window.device.lockButton()
            }
            DeviceButton {
                visible: homeButton.visible
                text: "\u2212"
                ToolTip.text: qsTr("Volume down (Ctrl+Down)")
                onClicked: window.device.volumeDown()
            }
            DeviceButton {
                visible: homeButton.visible
                text: "+"
                ToolTip.text: qsTr("Volume up (Ctrl+Up)")
                onClicked: window.device.volumeUp()
            }
        }
    }
    Connections {
        target: app
        function onNotice(text) {
            toast.text = text
            toastTimer.restart()
        }
    }
}
