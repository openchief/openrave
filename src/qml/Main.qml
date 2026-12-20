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

    readonly property real vw: width / 100
    property bool showSettings: false
    property bool roomOpen: false
    // Phones, and desktop windows too narrow for a side dock: the room takes the full width.
    readonly property bool mobile: Qt.platform.os === "android" || Qt.platform.os === "ios" || width < 700

    Shortcut {
        id: roomShortcut
        sequence: "Ctrl+B" // Cmd+B on macOS: Qt maps Ctrl to Command there
        onActivated: window.roomOpen = !window.roomOpen
    }

    Settings {
        id: settings
        property string username: ""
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
        onJoinRequest: (id, label) => {
            approveDialog.peerId = id
            approveDialog.peerLabel = label
            approveDialog.open()
        }
        // kind: "me" (right bubble), "peer" (left bubble) or "system" (dim centered notice)
        onChatReceived: (from, text) => chatModel.append({ kind: "peer", who: from, body: text })
        onPeerJoined: (label) => chatModel.append({ kind: "system", who: "", body: qsTr("%1 connected").arg(label) })
        onPeerLeft: (label) => chatModel.append({ kind: "system", who: "", body: qsTr("%1 disconnected").arg(label) })
        onErrorOccurred: (message) => {
            roomPanel.error = message
            window.roomOpen = true // errors are shown in the room panel
        }
        onStateChanged: if (state === "idle") chatModel.clear() // left the room
        onJoinRequestClosed: (id) => { if (approveDialog.peerId === id) approveDialog.close() }
    }

    ListModel { id: chatModel }

    // .app surface fills the whole window
    Rectangle {
        id: appSurface
        color: Theme.surface
        anchors.fill: parent

        ColumnLayout {
            anchors {
                fill: parent
                leftMargin: Math.max(16, 4 * window.vw)
                rightMargin: Math.max(16, 4 * window.vw)
                topMargin: Math.max(12, 2 * window.vw)
                bottomMargin: Math.max(16, 4 * window.vw)
            }
            spacing: 0

            // .app-header: logo on the left, actions on the right, divider below
            RowLayout {
                Layout.fillWidth: true
                Layout.bottomMargin: 16
                spacing: 16

                ColumnLayout {
                    spacing: 0
                    Label { text: "OpenRave"; color: Theme.textPrimary; font.weight: Font.DemiBold; font.pixelSize: 16 }
                    Label {
                        text: qsTr("Built with <a href=\"https://pears.com\">Pears</a>") // our own static text, so styled text is safe
                        textFormat: Text.StyledText
                        color: Theme.textTertiary
                        linkColor: Theme.textSecondary
                        onLinkActivated: (link) => Qt.openUrlExternally(link)
                        HoverHandler { cursorShape: parent.hoveredLink !== "" ? Qt.PointingHandCursor : Qt.ArrowCursor }
                    }
                }

                Item { Layout.fillWidth: true }

                Label {
                    visible: p2p.state === "inRoom"
                    text: qsTr("%n peer(s) connected", "", p2p.peerCount)
                    color: Theme.textTertiary
                }

                IconButton {
                    large: true
                    icon.source: "icons/gear.svg" // Phosphor "gear" (regular)
                    Accessible.name: qsTr("Settings")
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Settings")
                    onClicked: {
                        window.showSettings = !window.showSettings
                        if (window.mobile) window.roomOpen = false // settings live under the full-width room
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

            Rectangle { Layout.fillWidth: true; height: 1; color: Theme.divider }

            // Main area on the left; the room docks on the right (drag the line to resize).
            SplitView {
                id: split
                Layout.fillWidth: true
                Layout.fillHeight: true
                orientation: Qt.Horizontal

                handle: Rectangle {
                    implicitWidth: 1
                    color: SplitHandle.pressed || SplitHandle.hovered ? Theme.focusRing : Theme.divider
                    containmentMask: Item { x: -6; width: 13; height: split.height } // easier to grab than 1px
                }

                Item {
                    visible: !(window.mobile && window.roomOpen)
                    SplitView.fillWidth: visible
                    SplitView.minimumWidth: 240

                    SettingsPage {
                        visible: window.showSettings
                        anchors { fill: parent; topMargin: 40; rightMargin: 24 }
                        username: settings.username
                        onSaved: (name) => {
                            settings.username = name
                            window.showSettings = false
                        }
                        onClosed: window.showSettings = false
                    }

                    ColumnLayout {
                        visible: !window.showSettings
                        anchors { fill: parent; topMargin: 40; rightMargin: 24 }
                        spacing: 8
                        Label { text: qsTr("Watch together"); color: Theme.textPrimary; font.pixelSize: Theme.fontDisplay; font.weight: Font.DemiBold }
                        Label {
                            Layout.fillWidth: true
                            text: qsTr("Open the room with the room button (%1) to create a room or join one with an invite code.").arg(roomShortcut.nativeText)
                            color: Theme.textTertiary
                            wrapMode: Text.Wrap
                        }
                        Item { Layout.fillHeight: true }
                    }
                }

                RoomPanel {
                    id: roomPanel
                    visible: window.roomOpen
                    bridge: p2p
                    messages: chatModel
                    sidePadding: window.mobile ? 0 : 24
                    SplitView.fillWidth: window.mobile
                    SplitView.preferredWidth: 380
                    SplitView.minimumWidth: window.mobile ? 0 : 280
                    SplitView.maximumWidth: window.mobile ? Number.POSITIVE_INFINITY : split.width * 0.6
                }
            }
        }
    }

    ThemedDialog {
        id: approveDialog
        property string peerId: ""
        property string peerLabel: ""
        width: Math.min(380, window.width - 32)
        closePolicy: Popup.NoAutoClose // an answer is required; the sidecar times out unanswered requests
        title: qsTr("Someone wants to join")

        ColumnLayout {
            anchors.fill: parent
            spacing: 24

            Label {
                Layout.fillWidth: true
                text: qsTr("Allow %1 into the room? Everyone in the room gets this request and the first answer counts. Only allow people you know.").arg(approveDialog.peerLabel)
                color: Theme.textSecondary
                wrapMode: Text.Wrap
                textFormat: Text.PlainText
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 12
                FlatButton {
                    Layout.fillWidth: true
                    text: qsTr("Decline")
                    onClicked: {
                        p2p.approve(approveDialog.peerId, false)
                        approveDialog.close()
                    }
                }
                FlatButton {
                    Layout.fillWidth: true
                    accent: true
                    text: qsTr("Allow")
                    onClicked: {
                        p2p.approve(approveDialog.peerId, true)
                        approveDialog.close()
                    }
                }
            }
        }
    }
}
