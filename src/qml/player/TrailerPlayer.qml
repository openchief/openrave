pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import OpenRave

// A trailer over the whole window, in a player of its own. It has no SyncController and never touches the room:
// what plays here is never sent to anyone, and the room's player keeps its film. The player exists only while
// this is open, so closing stops the stream.
Popup {
    id: popup
    property string videoId
    property string title

    function play(id, name) {
        videoId = id
        title = name
        open()
    }

    parent: Overlay.overlay
    anchors.centerIn: parent
    width: parent ? parent.width : 0
    height: parent ? parent.height : 0
    padding: 0
    modal: true
    focus: true
    closePolicy: Popup.CloseOnEscape
    background: Rectangle { color: "black" }

    contentItem: Item {
        Loader {
            id: loader
            anchors.fill: parent
            active: popup.visible
            focus: true
            sourceComponent: FocusScope {
                id: view
                focus: true
                Keys.onPressed: (event) => {
                    switch (event.key) {
                    case Qt.Key_Space: player.setPaused(!player.paused); break
                    case Qt.Key_Up: player.volume = player.volume + 5; break
                    case Qt.Key_Down: player.volume = player.volume - 5; break
                    case Qt.Key_M: player.muted = !player.muted; break
                    default: return
                    }
                    event.accepted = true
                }

                function time(s) {
                    s = Math.max(0, Math.floor(s))
                    return Math.floor(s / 60) + ":" + (s % 60 < 10 ? "0" : "") + s % 60
                }

                MpvPlayer {
                    id: player
                    anchors.fill: parent
                    // Opened paused like any file (MpvPlayer::load); a trailer starts by itself.
                    onLoadedChanged: if (loaded) setPaused(false)
                    Component.onCompleted: player.loadVideo(popup.videoId)
                }

                ColumnLayout {
                    anchors.centerIn: parent
                    width: Math.min(statusLabel.implicitWidth, parent.width - 64)
                    spacing: 16
                    Label {
                        id: statusLabel
                        Layout.fillWidth: true
                        visible: text !== ""
                        text: player.error !== "" ? player.error
                              : !player.loaded ? qsTr("Loading the trailer…")
                              : player.buffering ? qsTr("Buffering…") : ""
                        color: player.error !== "" ? Theme.textPrimary : Theme.gray300
                        wrapMode: Text.Wrap
                        horizontalAlignment: Text.AlignHCenter
                        textFormat: Text.PlainText
                    }
                    FlatButton { // couldn't play it here: watch it on the site instead
                        Layout.alignment: Qt.AlignHCenter
                        visible: player.errorPage.toString() !== ""
                        text: qsTr("Open on the site")
                        onClicked: { Qt.openUrlExternally(player.errorPage); popup.close() }
                    }
                }

                Rectangle {
                    anchors { left: parent.left; right: parent.right; top: parent.top }
                    height: 96
                    gradient: Gradient {
                        GradientStop { position: 0; color: Qt.rgba(0, 0, 0, 0.7) }
                        GradientStop { position: 1; color: "transparent" }
                    }
                    Label {
                        anchors { left: parent.left; leftMargin: 24; right: closeButton.left; rightMargin: 16; verticalCenter: closeButton.verticalCenter }
                        text: popup.title
                        color: "white"
                        font.pixelSize: 18
                        font.weight: Font.DemiBold
                        elide: Text.ElideRight
                        textFormat: Text.PlainText
                    }
                    BarButton {
                        id: closeButton
                        anchors { right: parent.right; rightMargin: 16; top: parent.top; topMargin: 16 }
                        icon.source: "../../assets/icons/x.svg" // Phosphor "x"
                        tip: qsTr("Close (Esc)")
                        onClicked: popup.close()
                    }
                }

                Rectangle {
                    anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
                    height: 88
                    gradient: Gradient {
                        GradientStop { position: 0; color: "transparent" }
                        GradientStop { position: 1; color: Qt.rgba(0, 0, 0, 0.7) }
                    }
                    RowLayout {
                        anchors { left: parent.left; right: parent.right; bottom: parent.bottom; margins: 16 }
                        spacing: 4
                        BarButton {
                            enabled: player.loaded
                            icon.source: player.paused ? "../../assets/icons/play.svg" : "../../assets/icons/pause.svg" // Phosphor "play-fill" / "pause-fill"
                            tip: player.paused ? qsTr("Play (Space)") : qsTr("Pause (Space)")
                            onClicked: player.setPaused(!player.paused)
                        }
                        Label {
                            Layout.leftMargin: 8
                            text: view.time(seekBar.pressed ? seekBar.value : player.position)
                            color: "white"
                            font.features: { "tnum": 1 }
                        }
                        SeekBar {
                            id: seekBar
                            Layout.fillWidth: true
                            Layout.leftMargin: 8
                            Layout.rightMargin: 8
                            enabled: player.duration > 0
                            playhead: player.position
                            duration: player.duration
                            onSeek: (seconds) => player.seek(seconds)
                        }
                        Label {
                            Layout.rightMargin: 4
                            text: "-" + view.time(player.duration - (seekBar.pressed ? seekBar.value : player.position))
                            color: Theme.gray300
                            font.features: { "tnum": 1 }
                        }
                        BarButton {
                            icon.source: player.muted || player.volume === 0 ? "../../assets/icons/speaker-x.svg" : "../../assets/icons/speaker-high.svg" // Phosphor "speaker-x" / "speaker-high"
                            tip: player.muted ? qsTr("Unmute (M)") : qsTr("Mute (M)")
                            onClicked: player.muted = !player.muted
                        }
                        VolumeBar {
                            Layout.preferredWidth: 90
                            Layout.rightMargin: 8
                            target: player
                        }
                    }
                }
            }
        }
    }
}
