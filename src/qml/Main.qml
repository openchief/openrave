import QtCore
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import OpenRave

ApplicationWindow {
    id: window
    // Size used when the user un-maximizes on desktop.
    width: 1024
    height: 640
    // Desktop: maximized. Android/iOS: fills the screen with status bar kept, like other apps.
    // True FullScreen (hides system bars) is for video playback only.
    visibility: Window.Maximized
    title: "OpenRave"

    readonly property real margin: 24
    readonly property real headerHeight: 72
    // Full screen is for the video: the room closes, and leaving puts the window back as it was.
    property bool fullscreen: false
    property int windowedVisibility: Window.Maximized
    onFullscreenChanged: {
        if (fullscreen) {
            windowedVisibility = visibility
            roomOpen = false
            showSettings = false
            showFullScreen()
        } else {
            visibility = windowedVisibility
        }
    }
    property bool showSettings: false
    property bool roomOpen: false
    // Phones, and desktop windows too narrow for a side dock: the room takes the full width.
    readonly property bool mobile: Qt.platform.os === "android" || Qt.platform.os === "ios" || width < 700

    Shortcut {
        id: roomShortcut
        sequence: "Ctrl+B" // Cmd+B on macOS: Qt maps Ctrl to Command there
        enabled: !approveDialog.visible // nothing moves behind a pending join request
        onActivated: window.roomOpen = !window.roomOpen
    }
    Shortcut {
        sequence: "Esc"
        enabled: !approveDialog.visible
        onActivated: window.back()
    }

    // Esc / Android Back: leave full screen, close the full-width room, then Settings; only then may Back leave the app.
    function back() {
        if (window.fullscreen) { window.fullscreen = false; return true }
        if (window.mobile && window.roomOpen) { window.roomOpen = false; return true }
        if (window.showSettings) { window.showSettings = false; return true }
        if (window.roomOpen) { window.roomOpen = false; return true }
        return false
    }
    onClosing: (close) => { if (Qt.platform.os === "android" && window.back()) close.accepted = false }

    // Keyboard users land in the room when it opens, and back on its button when it closes.
    onRoomOpenChanged: roomOpen ? Qt.callLater(roomPanel.focusInput) : roomButton.forceActiveFocus()

    required property url configFile // <OpenRave home>/config.ini, set by main.cpp

    Settings {
        id: settings
        location: window.configFile
        property string username: ""
        property string tmdbKey: "" // only read by the TMDB client; Settings never shows it
    }

    color: Theme.page
    font.family: Theme.fontFamily
    font.pixelSize: Theme.fontBody
    palette {
        window: Theme.surface
        windowText: Theme.textPrimary
        text: Theme.textPrimary
        base: Theme.control
        button: Theme.control
        buttonText: Theme.textSecondary
        mid: Theme.divider
        highlight: Theme.accent
        highlightedText: Theme.onAccent
        placeholderText: Theme.textTertiary
        toolTipBase: Theme.control
        toolTipText: Theme.textPrimary
    }

    P2PBridge {
        id: p2p
        username: settings.username
        onJoinRequest: (id, label) => approveDialog.enqueue(id, label)
        // kind: "me" (right bubble), "peer" (left bubble) or "system" (dim centered notice)
        onChatReceived: (from, text) => chatModel.append({ kind: "peer", who: from, body: text })
        onPeerJoined: (label) => chatModel.append({ kind: "system", who: "", body: qsTr("%1 connected").arg(label) })
        onPeerLeft: (label) => chatModel.append({ kind: "system", who: "", body: qsTr("%1 disconnected").arg(label) })
        onErrorOccurred: (message) => {
            roomPanel.error = message
            // Errors show in the room panel; on mobile with Settings open, a toast instead of hiding Settings.
            if (window.mobile && window.showSettings) toast.show(message)
            else window.roomOpen = true
        }
        onStateChanged: {
            if (state !== "idle") return
            chatModel.clear() // left the room
            approveDialog.clearAll() // requests for a room we're no longer in
        }
        onJoinRequestClosed: (id) => approveDialog.drop(id)
    }

    ListModel {
        id: chatModel
        readonly property int limit: 500 // oldest lines go, so a long or flooded room can't grow without end
        onCountChanged: if (count > limit) Qt.callLater(() => { if (count > limit) remove(0, count - limit) })
    }

    // The video fills the left edge to edge; the room docks on the right (drag the line to resize). The header sits
    // above the room while it's open, otherwise over the top of the video, fading out with the player's controls.
    Rectangle {
        id: appSurface
        color: Theme.surface
        anchors.fill: parent

        SplitView {
            id: split
            anchors.fill: parent
            orientation: Qt.Horizontal

            handle: Rectangle {
                implicitWidth: 1
                color: SplitHandle.pressed || SplitHandle.hovered ? Theme.focusRing : Theme.divider
                containmentMask: Item { x: -6; width: 13; height: split.height } // easier to grab than 1px
            }

            Item {
                id: stage
                visible: !(window.mobile && window.roomOpen)
                SplitView.fillWidth: visible
                SplitView.minimumWidth: 240

                // Kept alive under Settings (hidden, not destroyed), so playback and sync carry on.
                PlayerView {
                    id: playerView
                    anchors.fill: parent
                    visible: !window.showSettings
                    bridge: p2p
                    fullscreen: window.fullscreen
                    roomOpen: window.roomOpen
                    onToggleFullscreen: window.fullscreen = !window.fullscreen
                    onToggleRoom: window.roomOpen = !window.roomOpen
                }

                SettingsPage {
                    visible: window.showSettings
                    active: window.showSettings
                    anchors { fill: parent; topMargin: overlaySlot.height + 24; leftMargin: window.margin; rightMargin: window.margin }
                    username: settings.username
                    hasTmdbKey: settings.tmdbKey !== ""
                    onSaved: (name, key) => {
                        settings.username = name
                        if (key !== "") settings.tmdbKey = key
                        window.showSettings = false
                    }
                    onTmdbKeyRemoved: settings.tmdbKey = ""
                    onClosed: window.showSettings = false
                }

                // The header's place while the room is closed, with a fade so it reads over the picture.
                Item {
                    id: overlaySlot
                    anchors { left: parent.left; right: parent.right; top: parent.top }
                    height: window.headerHeight
                    // Not in full screen: there it's just the film and its controls (the bar has a room button).
                    opacity: window.showSettings || (playerView.chromeVisible && !window.fullscreen) ? 1 : 0
                    visible: opacity > 0
                    Behavior on opacity { NumberAnimation { duration: Theme.duration } }
                    Rectangle {
                        anchors.fill: parent
                        visible: !window.showSettings && !window.roomOpen // only while the header is over the video
                        gradient: Gradient {
                            GradientStop { position: 0; color: Qt.rgba(0, 0, 0, 0.7) }
                            GradientStop { position: 1; color: "transparent" }
                        }
                    }
                }
            }

            ColumnLayout {
                id: dock
                visible: window.roomOpen
                spacing: 0
                SplitView.fillWidth: window.mobile
                SplitView.preferredWidth: 380
                SplitView.minimumWidth: window.mobile ? 0 : 280
                SplitView.maximumWidth: window.mobile ? Number.POSITIVE_INFINITY : split.width * 0.6

                Item { id: dockSlot; Layout.fillWidth: true; Layout.preferredHeight: window.headerHeight }
                Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; Layout.leftMargin: window.margin; Layout.rightMargin: window.margin; color: Theme.divider }
                RoomPanel {
                    id: roomPanel
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Layout.rightMargin: window.margin
                    Layout.bottomMargin: window.margin
                    bridge: p2p
                    messages: chatModel
                    sidePadding: window.margin
                }
            }
        }

        // One header, moved between the two places above.
        RowLayout {
            id: header
            parent: window.roomOpen ? dockSlot : overlaySlot
            anchors { fill: parent; leftMargin: window.margin; rightMargin: window.margin }
            spacing: 16

            RowLayout {
                spacing: 10
                Image {
                    source: "logo.svg" // our mark: a circle running on into an alpha
                    sourceSize: Qt.size(28, 28)
                    Accessible.ignored: true // the name next to it says it
                }
                Label { text: "OpenRave"; color: Theme.textPrimary; font.weight: Font.DemiBold; font.pixelSize: 16 }
            }

            Item { Layout.fillWidth: true }

            Label {
                visible: p2p.state === "inRoom"
                text: qsTr("%n peer(s) connected", "", p2p.peerCount)
                color: Theme.gray300
            }

            IconButton {
                large: true
                icon.source: "icons/gear.svg" // Phosphor "gear" (regular)
                Accessible.name: qsTr("Settings")
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Settings")
                onClicked: {
                    if (window.mobile && window.roomOpen) { // settings live under the full-width room
                        window.roomOpen = false
                        window.showSettings = true
                    } else {
                        window.showSettings = !window.showSettings
                    }
                }
            }

            IconButton {
                id: roomButton
                large: true
                icon.source: "icons/door.svg" // Phosphor "door" (regular)
                Accessible.name: qsTr("Room")
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Room (%1)").arg(roomShortcut.nativeText)
                checkable: true
                checked: window.roomOpen
                onClicked: window.roomOpen = !window.roomOpen
            }
        }
    }

    // Join requests wait in a queue: the dialog never changes under the user's click, and the
    // buttons answer the request that was shown.
    ThemedDialog {
        id: approveDialog
        property var queue: [] // [{ id, label }], waiting to be shown
        property var current: null // the request on screen: fixed while the dialog is up, even as it fades out
        width: Math.min(400, window.width - 32)
        closePolicy: Popup.NoAutoClose // an answer is required; the sidecar times out unanswered requests
        title: qsTr("Someone wants to join")

        function enqueue(id, label) {
            if (enqueueCheck(id)) return
            queue = queue.concat([{ id: id, label: label }])
            if (!visible) open()
        }
        // Answered elsewhere or withdrawn: forget it, and if it's on screen, move on.
        function drop(id) {
            queue = queue.filter((r) => r.id !== id)
            if (current !== null && current.id === id) close()
        }
        // Only while fully open, so a fast second click can't land on the next request.
        function answer(allow) {
            if (!opened || current === null) return
            p2p.approve(current.id, allow)
            close()
        }
        function clearAll() {
            queue = []
            close()
        }
        function enqueueCheck(id) { return queue.some((r) => r.id === id) || (current !== null && current.id === id) }
        onAboutToShow: {
            current = queue[0]
            queue = queue.slice(1)
        }
        onOpened: declineButton.forceActiveFocus() // the safe default for Enter/Space
        onClosed: {
            current = null
            if (queue.length > 0) open() // show the next one once this one has faded out
        }

        ColumnLayout {
            anchors.fill: parent
            spacing: 24

            Label {
                Layout.fillWidth: true
                text: approveDialog.current === null ? ""
                      : (p2p.inviteAll
                         ? qsTr("Someone calling themselves %1 wants to join. The name is their own claim: check the key with them if unsure. Everyone in the room gets this request; whoever allows it first lets them in.")
                         : qsTr("Someone calling themselves %1 wants to join. The name is their own claim: check the key with them if unsure. Only you, the host, get this request.")).arg(approveDialog.current.label)
                color: Theme.textSecondary
                wrapMode: Text.Wrap
                textFormat: Text.PlainText
            }
            Label {
                Layout.fillWidth: true
                // A longer fingerprint than the 6 characters in the label, to tell lookalike names apart.
                text: approveDialog.current === null ? "" : qsTr("Key %1").arg(approveDialog.current.id.slice(0, 12))
                color: Theme.textTertiary
                font.pixelSize: Theme.fontSmall
                textFormat: Text.PlainText
            }
            Label {
                visible: approveDialog.queue.length > 0
                text: qsTr("%n more waiting", "", approveDialog.queue.length)
                color: Theme.textTertiary
                font.pixelSize: Theme.fontSmall
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 12
                FlatButton {
                    id: declineButton
                    Layout.fillWidth: true
                    enabled: approveDialog.opened
                    text: qsTr("Decline")
                    onClicked: approveDialog.answer(false)
                }
                FlatButton {
                    Layout.fillWidth: true
                    accent: true
                    enabled: approveDialog.opened
                    text: qsTr("Allow")
                    onClicked: approveDialog.answer(true)
                }
            }
        }
    }

    // Short-lived message at the bottom, for errors when the room panel can't be shown.
    Rectangle {
        id: toast
        function show(message) {
            toastText.text = message
            opacity = 1
            toastTimer.restart()
        }
        anchors { horizontalCenter: parent.horizontalCenter; bottom: parent.bottom; bottomMargin: 24 }
        width: Math.min(toastText.implicitWidth + 32, window.width - 32)
        height: toastText.implicitHeight + 20
        radius: Theme.radiusButton
        color: Theme.control
        border.width: 1
        border.color: Theme.divider
        opacity: 0
        visible: opacity > 0
        Behavior on opacity { NumberAnimation { duration: Theme.duration } }
        Accessible.role: Accessible.AlertMessage
        Accessible.name: toastText.text
        Label {
            id: toastText
            anchors.centerIn: parent
            width: parent.width - 32
            color: Theme.danger
            wrapMode: Text.Wrap
            textFormat: Text.PlainText
        }
        Timer { id: toastTimer; interval: 5000; onTriggered: toast.opacity = 0 }
    }
}
