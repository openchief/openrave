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
        onErrorOccurred: (message) => roomDialog.error = message
        onStateChanged: {
            if (state === "inRoom" && roomDialog.joining) roomDialog.close() // guests land in the chat
            if (state !== "joining") roomDialog.joining = false
            if (state === "idle") chatModel.clear() // left the room
        }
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
                    onClicked: window.showSettings = !window.showSettings
                }

                IconButton {
                    id: roomButton
                    large: true
                    icon.source: "icons/door.svg" // Phosphor "door" (regular)
                    Accessible.name: qsTr("Room")
                    ToolTip.visible: hovered
                    ToolTip.text: p2p.state === "inRoom" ? qsTr("Your room") : qsTr("Join or create a room")
                    onClicked: roomDialog.open()
                }
            }

            Rectangle { Layout.fillWidth: true; height: 1; color: Theme.divider }

            SettingsPage {
                visible: window.showSettings
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.topMargin: 40
                username: settings.username
                onSaved: (name) => {
                    settings.username = name
                    window.showSettings = false
                }
                onClosed: window.showSettings = false
            }

            // Not in a room yet
            ColumnLayout {
                visible: !window.showSettings && p2p.state !== "inRoom"
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.topMargin: 40
                spacing: 8

                Label { text: qsTr("Watch together"); color: Theme.textPrimary; font.pixelSize: Theme.fontDisplay; font.weight: Font.DemiBold }
                Label { text: qsTr("Create a room or join one with an invite code from the room button."); color: Theme.textTertiary }
                Item { Layout.fillHeight: true }
            }

            // In a room: chat
            ColumnLayout {
                visible: !window.showSettings && p2p.state === "inRoom"
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.topMargin: 40
                spacing: 16

                Label { text: qsTr("Chat"); color: Theme.textPrimary; font.pixelSize: Theme.fontTitle; font.weight: Font.DemiBold }

                ListView {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    clip: true
                    spacing: 12
                    model: chatModel
                    delegate: Item {
                        id: row
                        required property string kind
                        required property string who
                        required property string body
                        readonly property bool mine: kind === "me"
                        readonly property real maxBubble: width * 0.7

                        width: ListView.view.width
                        height: kind === "system" ? notice.implicitHeight : bubbleColumn.implicitHeight

                        // Connect / disconnect: dim, centered
                        Label {
                            id: notice
                            visible: row.kind === "system"
                            width: parent.width
                            horizontalAlignment: Text.AlignHCenter
                            text: row.body
                            color: Theme.textTertiary
                            opacity: 0.7
                            font.pixelSize: Theme.fontSmall
                            wrapMode: Text.Wrap
                            textFormat: Text.PlainText
                        }

                        // Messages: mine on the right (mint), others on the left (gray) with their name above
                        Column {
                            id: bubbleColumn
                            visible: row.kind !== "system"
                            anchors.right: row.mine ? parent.right : undefined
                            anchors.left: row.mine ? undefined : parent.left
                            spacing: 4

                            Label {
                                visible: !row.mine
                                width: Math.min(implicitWidth, row.maxBubble)
                                text: row.who
                                color: Theme.textTertiary
                                font.pixelSize: Theme.fontSmall
                                wrapMode: Text.Wrap // long names wrap instead of running off the edge
                                textFormat: Text.PlainText
                            }
                            Rectangle {
                                anchors.right: row.mine ? parent.right : undefined
                                width: message.width + 24
                                height: message.implicitHeight + 16
                                radius: Theme.radiusTile
                                color: row.mine ? Theme.accent : Theme.control
                                Label {
                                    id: message
                                    x: 12
                                    y: 8
                                    width: Math.min(implicitWidth, row.maxBubble - 24)
                                    text: row.body
                                    color: row.mine ? Theme.onAccent : Theme.textPrimary
                                    wrapMode: Text.Wrap
                                    textFormat: Text.PlainText // peer text: never render it as HTML
                                }
                            }
                        }
                    }
                    onCountChanged: positionViewAtEnd()
                }

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 16
                    UnderlineField {
                        id: chatField
                        Layout.fillWidth: true
                        placeholderText: qsTr("Message")
                        onAccepted: if (sendButton.enabled) sendButton.clicked()
                    }
                    FlatButton {
                        id: sendButton
                        accent: true
                        text: qsTr("Send")
                        enabled: chatField.text.trim().length > 0 && p2p.peerCount > 0
                        onClicked: {
                            p2p.sendChat(chatField.text)
                            chatModel.append({ kind: "me", who: "", body: chatField.text })
                            chatField.clear()
                        }
                    }
                }
            }
        }
    }

    ThemedDialog {
        id: roomDialog
        property string error: ""
        property bool joining: false // closes the dialog once the join succeeds
        width: Math.min(380, window.width - 32)
        title: p2p.state === "inRoom" ? qsTr("Your room") : qsTr("Join a room")
        onOpened: error = ""

        ColumnLayout {
            anchors.fill: parent
            spacing: 16

            // In a room (host or guest): the code to share, on an olive tile, and Disconnect
            ColumnLayout {
                visible: p2p.state === "inRoom"
                Layout.fillWidth: true
                spacing: 12

                Label {
                    text: qsTr("Share this invite code")
                    color: Theme.textTertiary
                }
                Rectangle {
                    visible: p2p.code !== ""
                    Layout.fillWidth: true
                    implicitHeight: codeText.implicitHeight + 32
                    radius: Theme.radiusTile
                    color: Theme.olive500
                    TextEdit {
                        id: codeText
                        anchors { fill: parent; margins: 16 }
                        text: p2p.code
                        readOnly: true
                        selectByMouse: true
                        color: Theme.gray900
                        selectionColor: Theme.gray300
                        font.family: Theme.fontFamily
                        font.pixelSize: 20
                        font.weight: Font.DemiBold
                        verticalAlignment: TextEdit.AlignVCenter
                    }
                }
                Label {
                    text: qsTr("%n peer(s) connected", "", p2p.peerCount)
                    color: Theme.textTertiary
                }
                FlatButton {
                    Layout.fillWidth: true
                    Layout.topMargin: 8
                    text: qsTr("Disconnect")
                    onClicked: {
                        p2p.leave()
                        roomDialog.close()
                    }
                }
            }

            // Not in a room: invite code + Join, then "or", then Create
            ColumnLayout {
                visible: p2p.state !== "inRoom"
                enabled: p2p.state === "idle"
                Layout.fillWidth: true
                spacing: 16

                UnderlineField {
                    id: codeField
                    Layout.fillWidth: true
                    placeholderText: "purple-falcon-river"
                    inputMethodHints: Qt.ImhNoAutoUppercase | Qt.ImhNoPredictiveText
                    onAccepted: if (joinButton.enabled) joinButton.clicked()
                }
                FlatButton {
                    id: joinButton
                    Layout.fillWidth: true
                    accent: true
                    text: p2p.state === "joining" ? qsTr("Waiting for the host…") : qsTr("Join")
                    enabled: codeField.text.trim().length > 0
                    onClicked: {
                        roomDialog.error = ""
                        roomDialog.joining = true
                        p2p.join(codeField.text)
                    }
                }

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 12
                    Rectangle { Layout.fillWidth: true; height: 1; color: Theme.divider }
                    Label { text: qsTr("or"); color: Theme.textTertiary }
                    Rectangle { Layout.fillWidth: true; height: 1; color: Theme.divider }
                }

                FlatButton {
                    Layout.fillWidth: true
                    text: p2p.state === "creating" ? qsTr("Creating…") : qsTr("Create a room")
                    onClicked: {
                        roomDialog.error = ""
                        p2p.create()
                    }
                }
            }

            Label {
                visible: roomDialog.error !== ""
                Layout.fillWidth: true
                text: roomDialog.error
                color: Theme.danger
                wrapMode: Text.Wrap
                textFormat: Text.PlainText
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
