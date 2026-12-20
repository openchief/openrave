import QtQuick
import QtQuick.Controls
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

    P2PBridge {
        id: p2p
        onJoinRequest: (id) => {
            approveDialog.peerId = id
            approveDialog.open()
        }
        onChatReceived: (from, text) => chatModel.append({ who: from, body: text })
        onErrorOccurred: (message) => roomDialog.error = message
        onStateChanged: if (state === "inRoom" && code === "") roomDialog.close()
    }

    ListModel { id: chatModel }

    RoundButton {
        id: roomButton
        anchors { top: parent.top; right: parent.right; margins: 12 }
        icon.source: "icons/room.svg"
        icon.color: palette.buttonText
        Accessible.name: qsTr("Room")
        ToolTip.visible: hovered
        ToolTip.text: p2p.state === "inRoom" ? qsTr("Room (%1 connected)").arg(p2p.peerCount) : qsTr("Join or create a room")
        onClicked: roomDialog.open()
    }

    Label {
        anchors.centerIn: parent
        visible: p2p.state !== "inRoom"
        text: "OpenRave"
        font.pixelSize: 32
    }

    // Chat, shown once we're in a room.
    ColumnLayout {
        visible: p2p.state === "inRoom"
        anchors { fill: parent; margins: 16; topMargin: roomButton.height + 24 }

        Label {
            text: qsTr("%n peer(s) connected", "", p2p.peerCount)
            opacity: 0.7
        }

        ListView {
            id: chatView
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            model: chatModel
            delegate: Label {
                required property string who
                required property string body
                width: ListView.view.width
                wrapMode: Text.Wrap
                textFormat: Text.PlainText // peer text: never render it as HTML
                text: who + ": " + body
            }
            onCountChanged: positionViewAtEnd()
        }

        RowLayout {
            TextField {
                id: chatField
                Layout.fillWidth: true
                placeholderText: qsTr("Message")
                onAccepted: sendButton.clicked()
            }
            Button {
                id: sendButton
                text: qsTr("Send")
                enabled: chatField.text.trim().length > 0 && p2p.peerCount > 0
                onClicked: {
                    p2p.sendChat(chatField.text)
                    chatModel.append({ who: qsTr("you"), body: chatField.text })
                    chatField.clear()
                }
            }
        }
    }

    Dialog {
        id: roomDialog
        property string error: ""
        anchors.centerIn: Overlay.overlay
        width: Math.min(360, window.width - 32)
        modal: true
        title: p2p.state === "inRoom" ? qsTr("Your room") : qsTr("Join a room")
        onOpened: error = ""

        ColumnLayout {
            anchors.fill: parent
            spacing: 12

            // Hosting: show the code to share.
            ColumnLayout {
                visible: p2p.state === "inRoom"
                Layout.fillWidth: true
                Label {
                    text: p2p.code !== "" ? qsTr("Share this invite code:") : qsTr("You're in the room.")
                }
                TextField {
                    visible: p2p.code !== ""
                    Layout.fillWidth: true
                    text: p2p.code
                    readOnly: true
                    selectByMouse: true
                    font.pixelSize: 18
                }
                Label {
                    text: qsTr("%n peer(s) connected", "", p2p.peerCount)
                    opacity: 0.7
                }
            }

            // Not in a room: invite code + Join, then "or", then Create.
            ColumnLayout {
                visible: p2p.state !== "inRoom"
                enabled: p2p.state === "idle"
                Layout.fillWidth: true
                spacing: 12

                TextField {
                    id: codeField
                    Layout.fillWidth: true
                    placeholderText: "purple-falcon-river"
                    inputMethodHints: Qt.ImhNoAutoUppercase | Qt.ImhNoPredictiveText
                    onAccepted: joinButton.clicked()
                }
                Button {
                    id: joinButton
                    Layout.fillWidth: true
                    text: p2p.state === "joining" ? qsTr("Waiting for the host…") : qsTr("Join")
                    enabled: codeField.text.trim().length > 0
                    highlighted: true
                    onClicked: {
                        roomDialog.error = ""
                        p2p.join(codeField.text)
                    }
                }

                RowLayout {
                    Layout.fillWidth: true
                    Rectangle { Layout.fillWidth: true; height: 1; color: palette.mid }
                    Label { text: qsTr("or"); opacity: 0.7 }
                    Rectangle { Layout.fillWidth: true; height: 1; color: palette.mid }
                }

                Button {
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
                color: "#c62828"
                wrapMode: Text.Wrap
                textFormat: Text.PlainText
            }
        }
    }

    Dialog {
        id: approveDialog
        property string peerId: ""
        anchors.centerIn: Overlay.overlay
        modal: true
        closePolicy: Popup.NoAutoClose // an answer is required; the sidecar times out unanswered requests
        title: qsTr("Someone wants to join")
        standardButtons: Dialog.Yes | Dialog.No
        Label {
            text: qsTr("Allow peer %1… into your room?").arg(approveDialog.peerId.slice(0, 8))
        }
        onAccepted: p2p.approve(peerId, true)
        onRejected: p2p.approve(peerId, false)
    }
}
