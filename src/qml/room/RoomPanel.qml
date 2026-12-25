import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Controls.impl // IconImage
import QtQuick.Layouts
import OpenRave

// The room: join or create when outside one; invite code, Disconnect and chat inside one.
// Main.qml docks it on the right (resizable) on desktop and gives it the full width on mobile.
Item {
    id: panel
    required property var bridge // P2PBridge
    required property ListModel messages // kind: "me" | "peer" | "system", who, body
    property string error: ""
    property real sidePadding: 24 // gap after the drag handle; 0 when full width

    readonly property bool inRoom: bridge.state === "inRoom"
    readonly property bool busy: bridge.state === "joining" || bridge.state === "creating"
    // The host's name, or "away" while the room waits for someone to take over
    readonly property string hostLabel: {
        const host = bridge.peers.find((p) => p.host)
        return host ? host.label : qsTr("away")
    }

    // Where keyboard focus goes when the panel opens.
    function focusInput() {
        if (inRoom) chatField.forceActiveFocus()
        else if (bridge.state === "idle") codeField.forceActiveFocus()
    }

    Connections {
        target: panel.bridge
        function onStateChanged() {
            if (panel.bridge.state === "inRoom" || panel.bridge.state === "idle")
                panel.error = "" // a new room, or back to the start: old errors no longer apply
            if (panel.bridge.state === "idle")
                chatField.clear() // don't carry a draft into the next room
            if (panel.bridge.state !== "inRoom") {
                roomMenu.close()
                confirmDialog.close() // nothing left to remove or end
            }
            chatView.following = true // each room starts at its newest message
        }
    }

    ColumnLayout {
        anchors { fill: parent; leftMargin: panel.sidePadding; topMargin: 24 }
        spacing: 16

        RowLayout {
            Layout.fillWidth: true
            Label {
                Layout.fillWidth: true
                text: panel.inRoom ? qsTr("Room") : qsTr("Join a room")
                color: Theme.textPrimary
                font.pixelSize: Theme.fontTitle
                font.weight: Font.DemiBold
                elide: Label.ElideRight
            }
            // Round icon buttons like the header's; the title above fills the space before them.
            IconButton {
                id: roomMenuButton
                objectName: "roomMenuButton" // for hooks
                visible: panel.inRoom
                large: true
                icon.source: "../../assets/icons/dots-three-vertical.svg" // Phosphor "dots-three-vertical": room actions, not app settings
                Accessible.name: qsTr("Room settings")
                ToolTip.visible: hovered && !roomMenu.visible
                ToolTip.text: qsTr("Room settings")
                checked: roomMenu.visible
                onClicked: roomMenu.visible ? roomMenu.close() : roomMenu.open()

                // Who's here (everyone sees it) and what you can do; member actions for the host only.
                Popup {
                    id: roomMenu
                    x: roomMenuButton.width - width
                    y: roomMenuButton.height + 8
                    width: 340
                    padding: 16
                    focus: true // Esc closes it
                    background: Rectangle {
                        color: Theme.surface
                        radius: Theme.radiusTile
                        border.width: 1
                        border.color: Theme.divider
                    }

                    contentItem: ColumnLayout {
                        spacing: 12

                        // The code to share on an olive tile, with a copy button
                        RowLayout {
                            visible: panel.bridge.code !== ""
                            Layout.fillWidth: true
                            spacing: 12

                            Rectangle {
                                Layout.fillWidth: true
                                implicitHeight: codeText.implicitHeight + 32
                                radius: Theme.radiusTile
                                color: Theme.olive500
                                border.width: codeText.activeFocus ? 2 : 0 // focus ring for keyboard users
                                border.color: Theme.gray100
                                TextEdit {
                                    id: codeText
                                    anchors { fill: parent; margins: 16 }
                                    text: panel.bridge.code
                                    readOnly: true
                                    selectByMouse: true
                                    activeFocusOnTab: true
                                    Accessible.name: qsTr("Invite code: %1").arg(text)
                                    wrapMode: TextEdit.Wrap
                                    color: Theme.gray900
                                    selectionColor: Theme.gray300
                                    font.family: Theme.fontFamily
                                    font.pixelSize: 16 // a whole UUID fits on two lines
                                    font.weight: Font.DemiBold
                                    verticalAlignment: TextEdit.AlignVCenter
                                }
                            }
                            IconButton {
                                id: copyButton
                                property bool copied: false
                                large: true
                                icon.source: copied ? "../../assets/icons/check.svg" : "../../assets/icons/copy.svg" // Phosphor "copy" / "check" (regular)
                                Accessible.name: copied ? qsTr("Invite code copied") : qsTr("Copy invite code")
                                ToolTip.visible: hovered
                                ToolTip.text: copied ? qsTr("Copied") : qsTr("Copy")
                                onClicked: {
                                    codeText.selectAll()
                                    codeText.copy()
                                    codeText.deselect()
                                    copied = true
                                    copiedTimer.restart()
                                }
                                Timer { id: copiedTimer; interval: 1500; onTriggered: copyButton.copied = false }
                            }
                        }
                        Label {
                            visible: panel.bridge.code === ""
                            Layout.fillWidth: true
                            text: panel.bridge.invitesOpen ? qsTr("Getting the invite code…")
                                  : panel.bridge.isHost ? qsTr("Invitations are closed. Make a new invite code to let people ask to join.")
                                  : qsTr("Invitations are closed. Nobody new can ask to join until the host makes a new invite code.")
                            color: Theme.textSecondary
                            wrapMode: Text.Wrap
                        }
                        Label {
                            Layout.fillWidth: true
                            text: (panel.bridge.code !== "" ? qsTr("Share this invite code · %n peer(s) connected", "", panel.bridge.peerCount)
                                                           : qsTr("%n peer(s) connected", "", panel.bridge.peerCount))
                                  + " · " + (panel.bridge.isHost ? qsTr("you're the host") : qsTr("host: %1").arg(panel.hostLabel))
                                  + (panel.bridge.inviteAll ? "" : " · " + qsTr("only the host lets people in"))
                                  + (panel.bridge.freePlay ? " · " + qsTr("free play") : "")
                            color: Theme.textTertiary
                            font.pixelSize: Theme.fontSmall
                            wrapMode: Text.Wrap
                            textFormat: Text.PlainText
                        }

                        Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: Theme.divider }

                        Label {
                            text: qsTr("People here")
                            color: Theme.textPrimary
                            font.weight: Font.DemiBold
                        }
                        Label {
                            Layout.fillWidth: true
                            text: panel.bridge.isHost ? qsTr("You · host") : qsTr("You")
                            color: Theme.textSecondary
                        }
                        Repeater {
                            // Always built: a row's click handler closes the menu, and a row destroyed by that
                            // would lose its context mid-handler (the Remove action never ran).
                            model: panel.bridge.peers
                            delegate: RowLayout {
                                id: member
                                required property var modelData
                                Layout.fillWidth: true
                                spacing: 8
                                Label {
                                    Layout.fillWidth: true
                                    text: member.modelData.host ? qsTr("%1 · host").arg(member.modelData.label) : member.modelData.label
                                    color: Theme.textSecondary
                                    elide: Text.ElideRight
                                    textFormat: Text.PlainText
                                }
                                IconImage { // watching on a TV (build feature "cast"): a flag the host passes on, never which TV
                                    objectName: "castingMark"
                                    visible: Features.cast && panel.bridge.castingIds.includes(member.modelData.id)
                                    source: visible ? "../../assets/icons/television-simple.svg" : "" // Phosphor "television-simple"
                                    sourceSize: Qt.size(16, 16)
                                    color: Theme.textTertiary
                                    Accessible.name: qsTr("%1 is watching on a TV").arg(member.modelData.label)
                                    ToolTip.visible: castHover.hovered
                                    ToolTip.text: qsTr("Watching on a TV")
                                    HoverHandler { id: castHover }
                                }
                                IconButton { // ours alone: they aren't told, and still see our messages
                                    readonly property bool muted: panel.bridge.muted.includes(member.modelData.id)
                                    icon.source: muted ? "../../assets/icons/speaker-x.svg" : "../../assets/icons/chat-circle-text.svg"
                                    Accessible.name: muted ? qsTr("Show messages from %1").arg(member.modelData.label)
                                                           : qsTr("Hide messages from %1").arg(member.modelData.label)
                                    ToolTip.visible: hovered
                                    ToolTip.text: muted ? qsTr("Show their messages") : qsTr("Hide their messages")
                                    onClicked: panel.bridge.setMuted(member.modelData.id, !muted)
                                }
                                IconButton {
                                    visible: panel.bridge.isHost
                                    icon.source: "../../assets/icons/user-switch.svg"
                                    Accessible.name: qsTr("Make %1 the host").arg(member.modelData.label)
                                    ToolTip.visible: hovered
                                    ToolTip.text: qsTr("Make host")
                                    onClicked: panel.bridge.makeHost(member.modelData.id)
                                }
                                IconButton {
                                    visible: panel.bridge.isHost
                                    icon.source: "../../assets/icons/user-circle-minus.svg"
                                    icon.color: Theme.danger
                                    Accessible.name: qsTr("Remove %1 from the room").arg(member.modelData.label)
                                    ToolTip.visible: hovered
                                    ToolTip.text: qsTr("Remove from the room")
                                    onClicked: {
                                        const id = member.modelData.id // the row can change before Remove is confirmed
                                        const label = member.modelData.label
                                        confirmDialog.ask(qsTr("Remove from the room?"),
                                                          (panel.bridge.inviteAll ? qsTr("%1 and anyone they let in will be disconnected and can't come back with this identity.")
                                                                                  : qsTr("%1 will be disconnected and can't come back with this identity.")).arg(label),
                                                          qsTr("Remove"), () => panel.bridge.kick(id))
                                        roomMenu.close() // last: nothing in this handler runs after it
                                    }
                                }
                            }
                        }
                        Label {
                            visible: panel.bridge.peerCount === 0
                            text: qsTr("Nobody else yet")
                            color: Theme.textTertiary
                            font.pixelSize: Theme.fontSmall
                        }

                        Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: Theme.divider }

                        FlatButton {
                            Layout.fillWidth: true
                            text: qsTr("Exit room")
                            onClicked: {
                                roomMenu.close()
                                panel.bridge.leave()
                            }
                        }
                        FlatButton {
                            visible: panel.bridge.isHost
                            Layout.fillWidth: true
                            text: panel.bridge.invitesOpen ? qsTr("New invite code") : qsTr("Open invitations with a new code")
                            onClicked: {
                                roomMenu.close()
                                confirmDialog.ask(qsTr("Make a new invite code?"),
                                                  qsTr("The current code stops working. People who leave and come back will need to be let in again."),
                                                  qsTr("New code"), () => panel.bridge.newCode())
                            }
                        }
                        FlatButton {
                            visible: panel.bridge.isHost && panel.bridge.invitesOpen
                            Layout.fillWidth: true
                            text: qsTr("Close invitations")
                            onClicked: {
                                roomMenu.close()
                                panel.bridge.closeInvites()
                            }
                        }
                        FlatButton {
                            visible: panel.bridge.isHost
                            Layout.fillWidth: true
                            text: qsTr("End room for everyone")
                            onClicked: {
                                roomMenu.close()
                                confirmDialog.ask(qsTr("End the room?"),
                                                  qsTr("Everyone is disconnected, and the room can't be opened again."),
                                                  qsTr("End room"), () => panel.bridge.endRoom())
                            }
                        }
                    }
                }
            }
            FlatButton {
                visible: panel.busy // a wrong code would otherwise leave the form locked for a minute
                text: qsTr("Cancel")
                onClicked: panel.bridge.leave()
            }
        }

        // Not in a room: invite code + Join, then "or", then Create
        ColumnLayout {
            visible: !panel.inRoom
            enabled: panel.bridge.state === "idle"
            Layout.fillWidth: true
            spacing: 16

            UnderlineField {
                id: codeField
                Layout.fillWidth: true
                placeholderText: qsTr("Paste an invite code")
                Accessible.name: qsTr("Invite code")
                inputMethodHints: Qt.ImhNoAutoUppercase | Qt.ImhNoPredictiveText
                onAccepted: if (joinButton.enabled) joinButton.clicked()
            }
            FlatButton {
                id: joinButton
                Layout.fillWidth: true
                accent: true
                text: panel.bridge.state === "joining" ? qsTr("Waiting for someone in the room…") : qsTr("Join")
                enabled: codeField.text.trim().length > 0
                onClicked: {
                    panel.error = ""
                    panel.bridge.join(codeField.text)
                }
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 12
                Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: Theme.divider }
                Label { text: qsTr("or"); color: Theme.textTertiary }
                Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: Theme.divider }
            }
            // Host control: fixed once the room exists (idea.md §6.6)
            CheckBox {
                id: inviteAllBox
                Layout.fillWidth: true
                checked: true
                text: qsTr("Anyone in the room can let people in")
            }
            CheckBox {
                id: mediaAllBox
                Layout.fillWidth: true
                enabled: !freePlayBox.checked
                text: qsTr("Anyone in the room can control playback")
            }
            CheckBox {
                id: freePlayBox
                Layout.fillWidth: true
                text: qsTr("Free play: everyone watches at their own pace")
            }
            FlatButton {
                Layout.fillWidth: true
                text: panel.bridge.state === "creating" ? qsTr("Creating…") : qsTr("Create a room")
                onClicked: {
                    panel.error = ""
                    panel.bridge.create(inviteAllBox.checked, freePlayBox.checked ? "free" : mediaAllBox.checked ? "all" : "host")
                }
            }
        }

        // Join requests: answered here, never in a dialog that takes over the window. Oldest first; the P2P core lets
        // the oldest unanswered go when too many wait.
        ColumnLayout {
            visible: panel.inRoom && panel.bridge.requests.length > 0
            Layout.fillWidth: true
            spacing: 8
            Label {
                Layout.fillWidth: true
                text: panel.bridge.isHost && !panel.bridge.inviteAll ? qsTr("Waiting to join. Names are their own claim: check the key with them if unsure.")
                      : qsTr("Waiting to join. Names are their own claim: check the key with them if unsure. Whoever in the room answers first decides.")
                color: Theme.textSecondary
                font.pixelSize: Theme.fontSmall
                wrapMode: Text.Wrap
            }
            Repeater {
                model: panel.bridge.requests
                delegate: RowLayout {
                    id: request
                    required property var modelData
                    required property int index
                    Layout.fillWidth: true
                    spacing: 8
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 0
                        Label {
                            Layout.fillWidth: true
                            text: request.modelData.label
                            color: Theme.textPrimary
                            elide: Text.ElideRight
                            textFormat: Text.PlainText
                        }
                        Label {
                            // A longer fingerprint than the 6 characters in the label, to tell lookalike names apart.
                            text: qsTr("Key %1").arg(request.modelData.id.slice(0, 12))
                            color: Theme.textTertiary
                            font.pixelSize: Theme.fontSmall
                            textFormat: Text.PlainText
                        }
                    }
                    FlatButton {
                        objectName: "declineButton" // DevHooks: click=declineButton (the oldest request's)
                        enabled: !request.modelData.answering
                        text: qsTr("Decline")
                        Accessible.name: qsTr("Decline %1").arg(request.modelData.label)
                        onClicked: panel.bridge.approve(request.modelData.id, false)
                    }
                    FlatButton {
                        objectName: "allowButton" // DevHooks: click=allowButton (the oldest request's)
                        accent: true
                        enabled: !request.modelData.answering
                        text: qsTr("Allow")
                        Accessible.name: qsTr("Allow %1").arg(request.modelData.label)
                        onClicked: panel.bridge.approve(request.modelData.id, true)
                    }
                }
            }
        }

        Label {
            visible: panel.error !== ""
            Layout.fillWidth: true
            text: panel.error
            color: Theme.danger
            wrapMode: Text.Wrap
            textFormat: Text.PlainText
        }

        Rectangle { visible: panel.inRoom; Layout.fillWidth: true; Layout.preferredHeight: 1; color: Theme.divider }

        ListView {
            id: chatView
            property bool following: true // stick to the newest message unless the user scrolled up to read
            visible: panel.inRoom
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            spacing: 12
            model: panel.messages
            delegate: Item {
                id: row
                required property string kind
                required property string who
                required property string body
                readonly property bool mine: kind === "me"
                readonly property real maxBubble: width * 0.8

                width: ListView.view.width
                height: kind === "system" ? notice.implicitHeight : bubbleColumn.implicitHeight
                Accessible.role: Accessible.StaticText
                Accessible.name: kind === "system" ? body : (mine ? qsTr("You: %1").arg(body) : who + ": " + body)

                // Connect / disconnect: dim, centered
                Label {
                    id: notice
                    visible: row.kind === "system"
                    width: parent.width
                    horizontalAlignment: Text.AlignHCenter
                    text: row.body
                    color: Theme.textTertiary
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
            onMovementEnded: following = atYEnd
            onHeightChanged: if (following) Qt.callLater(positionViewAtEnd) // resizing the panel keeps the newest in view
            onCountChanged: if (following) Qt.callLater(positionViewAtEnd) // after the new delegate has its height
        }

        RowLayout {
            visible: panel.inRoom
            Layout.fillWidth: true
            spacing: 12
            UnderlineField {
                id: chatField
                Layout.fillWidth: true
                placeholderText: qsTr("Message")
                Accessible.name: qsTr("Message")
                maximumLength: 4000 // what peers show; see P2PBridge::MaxChatLength
                onAccepted: if (sendButton.enabled) sendButton.clicked()
            }
            FlatButton {
                id: sendButton
                accent: true
                text: qsTr("Send")
                enabled: chatField.text.trim().length > 0 && panel.bridge.peerCount > 0
                onClicked: {
                    panel.bridge.sendChat(chatField.text)
                    chatView.following = true // your own message always scrolls into view
                    panel.messages.append({ kind: "me", who: "", body: chatField.text })
                    chatField.clear()
                }
            }
        }

        Item { visible: !panel.inRoom; Layout.fillHeight: true } // keeps the join form at the top
    }

    // Asks before the actions that can't be undone. The title is fixed text: peer names go only in the plain-text body.
    ThemedDialog {
        id: confirmDialog
        property var action: null
        property string actionText: ""
        function ask(title, message, confirmText, fn) {
            confirmDialog.title = title
            confirmBody.text = message
            actionText = confirmText
            action = fn
            open()
        }
        width: 400
        closePolicy: Popup.CloseOnEscape
        onOpened: cancelButton.forceActiveFocus() // the safe default for Enter/Space

        ColumnLayout {
            anchors.fill: parent
            spacing: 24
            Label {
                id: confirmBody
                Layout.fillWidth: true
                color: Theme.textSecondary
                wrapMode: Text.Wrap
                textFormat: Text.PlainText
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 12
                FlatButton {
                    id: cancelButton
                    Layout.fillWidth: true
                    text: qsTr("Cancel")
                    onClicked: confirmDialog.close()
                }
                FlatButton {
                    Layout.fillWidth: true
                    accent: true
                    text: confirmDialog.actionText
                    onClicked: {
                        const fn = confirmDialog.action
                        confirmDialog.close()
                        if (fn)
                            fn()
                    }
                }
            }
        }
    }
}
