pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import OpenRave

// A trailer over the whole window. It has no SyncController and never touches the room: what plays here is never
// sent to anyone, and the room's player keeps its film. Its player is either borrowed, a title page's background
// trailer that already has this trailer cached (no second download; it goes back, paused, on close), or its own,
// which exists only while this is open, so closing stops the stream.
Popup {
    id: popup
    property string videoId
    property bool webVideo: false // Settings: web videos at all (MpvPlayer refuses without)
    property string title
    property var borrowed: null // the title page's background player (TitlePage.qml), while it shows here

    function play(id, name, player) {
        videoId = id
        title = name
        borrowed = player ?? null
        open()
    }
    onClosed: {
        if (borrowed) borrowed.host = null // back to its page, paused
        borrowed = null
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

                // The player the controls below drive: the borrowed one, or our own.
                readonly property var player: popup.borrowed ?? ownPlayer

                Item { // the borrowed player sits here, under the controls
                    id: slot
                    anchors.fill: parent
                    Component.onCompleted: {
                        const p = popup.borrowed
                        if (!p) return
                        p.host = slot
                        p.seek(0) // from the start, out of its cache
                        p.setPaused(false)
                    }
                }
                MpvPlayer { // ours: left idle (nothing opened, no connection) while one is borrowed
                    id: ownPlayer
                    anchors.fill: parent
                    visible: !popup.borrowed
                    webVideo: popup.webVideo
                    // Opened paused like any file (MpvPlayer::load); a trailer starts by itself.
                    onLoadedChanged: if (loaded) setPaused(false)
                    Component.onCompleted: if (!popup.borrowed) loadVideo(popup.videoId)
                }

                ColumnLayout {
                    anchors.centerIn: parent
                    width: Math.min(Math.max(statusLabel.implicitWidth, 96), parent.width - 64)
                    spacing: 16
                    LoadingLogo {
                        Layout.alignment: Qt.AlignHCenter
                        size: 96
                        visible: view.player.error === "" && !view.player.loaded
                    }
                    Label {
                        id: statusLabel
                        Layout.fillWidth: true
                        visible: text !== ""
                        text: view.player.error !== "" ? view.player.error
                              : !view.player.loaded ? "" // the loading mark instead (below)
                              : view.player.buffering ? qsTr("Buffering…") : ""
                        color: view.player.error !== "" ? Theme.textPrimary : Theme.gray300
                        wrapMode: Text.Wrap
                        horizontalAlignment: Text.AlignHCenter
                        textFormat: Text.PlainText
                    }
                    FlatButton { // couldn't play it here: watch it on the site instead
                        Layout.alignment: Qt.AlignHCenter
                        visible: view.player.errorPage.toString() !== ""
                        text: qsTr("Open on the site")
                        onClicked: { Qt.openUrlExternally(view.player.errorPage); popup.close() }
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
                            enabled: view.player.loaded
                            icon.source: view.player.paused ? "../../assets/icons/play.svg" : "../../assets/icons/pause.svg" // Phosphor "play-fill" / "pause-fill"
                            tip: view.player.paused ? qsTr("Play (Space)") : qsTr("Pause (Space)")
                            onClicked: view.player.setPaused(!view.player.paused)
                        }
                        Label {
                            Layout.leftMargin: 8
                            text: view.time(seekBar.pressed ? seekBar.value : view.player.position)
                            color: "white"
                            font.features: { "tnum": 1 }
                        }
                        SeekBar {
                            id: seekBar
                            Layout.fillWidth: true
                            Layout.leftMargin: 8
                            Layout.rightMargin: 8
                            enabled: view.player.duration > 0
                            playhead: view.player.position
                            duration: view.player.duration
                            onSeek: (seconds) => view.player.seek(seconds)
                        }
                        Label {
                            Layout.rightMargin: 4
                            text: "-" + view.time(view.player.duration - (seekBar.pressed ? seekBar.value : view.player.position))
                            color: Theme.gray300
                            font.features: { "tnum": 1 }
                        }
                        BarButton {
                            icon.source: view.player.muted || view.player.volume === 0 ? "../../assets/icons/speaker-x.svg" : "../../assets/icons/speaker-high.svg" // Phosphor "speaker-x" / "speaker-high"
                            tip: view.player.muted ? qsTr("Unmute (M)") : qsTr("Mute (M)")
                            onClicked: view.player.muted = !view.player.muted
                        }
                        VolumeBar {
                            Layout.preferredWidth: 90
                            Layout.rightMargin: 8
                            target: view.player
                        }
                    }
                }
            }
        }
    }
}
