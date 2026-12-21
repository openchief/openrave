import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts
import OpenRave

// The video, its controls and the file picker. In a room, SyncController keeps it in step with the host.
Item {
    id: view
    required property P2PBridge bridge

    function time(s) {
        s = Math.max(0, Math.floor(s))
        const h = Math.floor(s / 3600), m = Math.floor(s / 60) % 60, sec = s % 60
        const two = (n) => (n < 10 ? "0" : "") + n
        return (h > 0 ? h + ":" + two(m) : m) + ":" + two(sec)
    }
    function size(bytes) { return (bytes / 1073741824).toFixed(2) + " GB" }

    SyncController { id: sync; bridge: view.bridge; player: player }

    FileDialog {
        id: fileDialog
        title: qsTr("Open a video")
        nameFilters: [qsTr("Videos (*.mkv *.mp4 *.m4v *.mov *.avi *.webm *.ts)"), qsTr("All files (*)")]
        onAccepted: player.load(selectedFile)
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 12

        Rectangle {
            Layout.fillWidth: true
            Layout.fillHeight: true
            color: Theme.page
            radius: Theme.radiusTile
            clip: true

            MpvPlayer {
                id: player
                objectName: "player" // found by the OPENRAVE_OPEN dev hook in main.cpp
                anchors.fill: parent // always visible: mpv needs our renderer to exist before a file opens
            }

            // No file yet: say what to do, and what the host is playing if we're in a room.
            ColumnLayout {
                visible: !player.loaded
                anchors.centerIn: parent
                width: Math.min(parent.width - 48, 440)
                spacing: 12
                Label {
                    Layout.fillWidth: true
                    text: qsTr("Watch together")
                    color: Theme.textPrimary
                    font.pixelSize: Theme.fontDisplay
                    font.weight: Font.DemiBold
                    horizontalAlignment: Text.AlignHCenter
                }
                Label {
                    Layout.fillWidth: true
                    text: sync.hostFile !== ""
                          ? qsTr("The host is playing %1 (%2). Open your copy to watch along.").arg(sync.hostFile).arg(view.size(sync.hostFileSize))
                          : qsTr("Open a video from this computer. In a room, everyone opens their own copy and playback stays in step.")
                    color: Theme.textTertiary
                    wrapMode: Text.Wrap
                    textFormat: Text.PlainText // the file name comes from the host
                    horizontalAlignment: Text.AlignHCenter
                }
                FlatButton {
                    Layout.alignment: Qt.AlignHCenter
                    Layout.topMargin: 8
                    accent: true
                    text: qsTr("Open video")
                    onClicked: fileDialog.open()
                }
                Label {
                    Layout.fillWidth: true
                    visible: player.error !== ""
                    text: player.error
                    color: Theme.danger
                    wrapMode: Text.Wrap
                    textFormat: Text.PlainText
                    horizontalAlignment: Text.AlignHCenter
                }
            }
        }

        // Why the room isn't playing, or why our copy may not match.
        Label {
            Layout.fillWidth: true
            visible: text !== ""
            text: sync.waitingFor.length > 0 ? qsTr("Waiting for %1").arg(sync.waitingFor.join(", "))
                  : player.loaded && sync.hostFile !== "" && sync.hostFileSize !== player.fileSize
                    ? qsTr("Your file isn't the same size as the host's (%1, %2): it may be a different version.").arg(sync.hostFile).arg(view.size(sync.hostFileSize))
                  : player.loaded && !sync.canControl ? qsTr("The host controls playback in this room.")
                  : ""
            color: Theme.textTertiary
            font.pixelSize: Theme.fontSmall
            wrapMode: Text.Wrap
            textFormat: Text.PlainText
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 12

            IconButton {
                enabled: player.loaded && sync.canControl
                opacity: enabled ? 1 : 0.4
                icon.source: sync.playing ? "icons/pause.svg" : "icons/play.svg" // Phosphor "play" / "pause"
                Accessible.name: sync.playing ? qsTr("Pause") : qsTr("Play")
                ToolTip.visible: hovered
                ToolTip.text: Accessible.name
                onClicked: sync.playing ? sync.pause() : sync.play()
            }
            Label {
                text: view.time(seekBar.pressed ? seekBar.value : player.position)
                color: Theme.textSecondary
                font.pixelSize: Theme.fontSmall
                font.features: { "tnum": 1 } // digits don't jiggle as they change
            }
            Slider {
                id: seekBar
                Layout.fillWidth: true
                enabled: player.loaded && sync.canControl && player.duration > 0
                from: 0
                to: Math.max(player.duration, 1)
                // Follows the player, except while being dragged; the seek happens on release.
                Binding on value { value: player.position; when: !seekBar.pressed }
                onPressedChanged: if (!pressed) sync.seek(value)
                Accessible.name: qsTr("Position")
                background: Rectangle {
                    x: seekBar.leftPadding
                    y: seekBar.topPadding + seekBar.availableHeight / 2 - height / 2
                    width: seekBar.availableWidth
                    height: 4
                    radius: 2
                    color: Theme.control
                    Rectangle { width: seekBar.visualPosition * parent.width; height: parent.height; radius: 2; color: Theme.textTertiary }
                }
                handle: Rectangle {
                    x: seekBar.leftPadding + seekBar.visualPosition * (seekBar.availableWidth - width)
                    y: seekBar.topPadding + seekBar.availableHeight / 2 - height / 2
                    implicitWidth: 14
                    implicitHeight: 14
                    radius: 7
                    color: seekBar.enabled ? Theme.accent : Theme.textTertiary
                    border.width: seekBar.visualFocus ? 2 : 0
                    border.color: Theme.focusRing
                }
            }
            Label {
                text: view.time(player.duration)
                color: Theme.textTertiary
                font.pixelSize: Theme.fontSmall
                font.features: { "tnum": 1 }
            }
            IconButton {
                icon.source: "icons/folder-open.svg" // Phosphor "folder-open"
                Accessible.name: qsTr("Open video")
                ToolTip.visible: hovered
                ToolTip.text: Accessible.name
                onClicked: fileDialog.open()
            }
        }
    }
}
