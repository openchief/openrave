import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Controls.impl // IconImage
import QtQuick.Layouts
import OpenRave

// The cast button in the player's bar and its "Play on" list (build feature "cast", idea.md §7d), and the session it
// runs: once a TV is picked, what the player opens goes to it, until This computer is picked again. PlayerView loads
// this by name, so builds without cast don't hold it.
BarButton {
    id: button
    objectName: "castButton" // DevHooks: click=castButton
    required property Item view // the PlayerView
    readonly property var player: view.film
    property string lastUsed: "" // listed first

    icon.source: "../../assets/icons/screencast.svg" // Phosphor "screencast"
    checked: CastSession.active
    tip: CastSession.active ? qsTr("Playing on %1").arg(CastSession.deviceName) : qsTr("Play on a TV")
    onClicked: list.visible ? list.close() : list.open()

    // ---- The session ----
    property bool sendWhenReady: false // a TV was just picked: send what's open once its player is up
    property string sent: "" // what went to the TV, so a track change sends it again
    function selection() {
        const tracks = player.tracks
        const audio = tracks.find((t) => t.type === "audio" && t.selected)
        const sub = tracks.find((t) => t.type === "sub" && t.selected)
        return { audio: audio ? audio.index : -1, subFile: sub && sub.file ? sub.file : "", subIndex: sub && !sub.file ? sub.index : -1 }
    }
    // What the TV has: a file with its picked tracks, or a stream by its link (its tracks fill in as it opens, and
    // aren't sent).
    function key() {
        if (player.filePath === "") return player.streamSource().video ?? ""
        const s = selection()
        return [player.filePath, s.audio, s.subFile, s.subIndex].join("|")
    }
    function send() {
        if (!CastSession.active || !player.loaded) return
        const s = selection()
        // From where it is, unless that's its last moments: the TV would just show the end.
        const at = player.duration > 0 && player.position > player.duration - 2 ? 0 : player.position
        // A file on this computer, or a stream (a channel, a link, a web video) by its own links.
        const why = player.filePath !== "" ? CastSession.playFile(player.filePath, player.fileName, at, s.audio, s.subFile, s.subIndex)
                  : player.streamSource().video ? CastSession.playStream(player.streamSource(), player.fileName, at)
                  : qsTr("This can't be played on a TV.")
        if (why !== "") { view.notice(why, ""); return }
        sent = key()
    }
    function castTo(id) {
        lastUsed = id
        sent = ""
        sendWhenReady = player.loaded
        CastSession.start(id)
    }
    // Back to this computer: on from where the TV was, playing if it played.
    function castHere() {
        const at = CastSession.resumeAt(), playing = CastSession.playing, casting = CastSession.casting
        CastSession.stop()
        sent = ""
        if (!casting) return
        player.seek(at)
        playing ? view.sync.play() : view.sync.pause()
    }
    Connections {
        target: CastSession
        function onStateChanged() {
            if (button.sendWhenReady && CastSession.state === "ready") { button.sendWhenReady = false; button.send() }
        }
        // The TV went away or refused it: on here, paused, where it was. Later, not inside the connection's own signal.
        function onLost(why) {
            const name = CastSession.deviceName, at = CastSession.resumeAt(), refused = CastSession.state === "failed"
            Qt.callLater(() => {
                CastSession.stop()
                button.sent = ""
                button.player.seek(at)
                button.view.sync.pause()
                button.view.notice(refused ? qsTr("%1 couldn't play this. Continuing here.").arg(name)
                                           : qsTr("%1 stopped. Continuing here.").arg(name), "")
            })
        }
    }
    // Something new opened, or another audio or subtitle track picked: to the TV, from where it is. Checked once the
    // player has settled (a new file changes its tracks before it names itself), and only if it differs from what's there.
    function check() {
        if (CastSession.active && player.loaded && CastSession.state !== "connecting" && !sendWhenReady && key() !== sent)
            send()
    }
    Connections {
        target: button.player
        function onLoadedChanged() { Qt.callLater(button.check) }
        function onTracksChanged() { Qt.callLater(button.check) }
    }

    // ---- The list ----
    Popup {
        id: list
        objectName: "castList"
        x: parent.width - width
        y: -height - 8
        width: 300
        padding: 8
        onOpened: { button.view.popupsOpen++; CastSession.searching = true }
        onClosed: { button.view.popupsOpen--; CastSession.searching = false; button.view.wake() }
        background: Rectangle { color: Theme.surface; radius: Theme.radiusTile; border.width: 1; border.color: Theme.divider }
        readonly property var devices: CastSession.devices.slice().sort((a, b) => (b.id === button.lastUsed) - (a.id === button.lastUsed))

        component Row: ItemDelegate {
            id: row
            property string label
            property string detail
            property bool current: false
            width: list.availableWidth
            leftPadding: 10
            rightPadding: 12
            contentItem: RowLayout {
                spacing: 10
                IconImage {
                    source: "../../assets/icons/check.svg"
                    sourceSize: Qt.size(16, 16)
                    color: Theme.accent
                    opacity: row.current ? 1 : 0
                }
                Label {
                    Layout.fillWidth: true
                    text: row.label
                    textFormat: Text.PlainText // TV names come from the network
                    color: Theme.textPrimary
                    elide: Text.ElideRight
                }
                Label {
                    visible: row.detail !== ""
                    text: row.detail
                    color: Theme.textTertiary
                    font.pixelSize: Theme.fontSmall
                }
            }
            background: Rectangle { radius: Theme.radiusButton; color: row.hovered ? Theme.controlHover : "transparent" }
        }

        contentItem: Column {
            spacing: 2
            Label {
                leftPadding: 10
                bottomPadding: 6
                text: qsTr("Play on")
                color: Theme.textTertiary
                font.pixelSize: Theme.fontSmall
            }
            Row {
                objectName: "castHere"
                label: qsTr("This computer")
                current: !CastSession.active
                onClicked: { list.close(); button.castHere() }
            }
            Repeater {
                model: list.devices
                delegate: Row {
                    required property var modelData
                    objectName: "castTo:" + modelData.name // DevHooks: click=castTo:<TV name>
                    label: modelData.name
                    detail: modelData.kind === "dlna" ? qsTr("DLNA") : qsTr("Cast")
                    current: CastSession.deviceId === modelData.id
                    onClicked: { list.close(); if (!current) button.castTo(modelData.id) }
                }
            }
            Label {
                visible: list.devices.length === 0
                width: list.availableWidth
                leftPadding: 10
                rightPadding: 10
                topPadding: 6
                bottomPadding: 6
                text: qsTr("No TVs found. Make sure your TV and this computer are on the same Wi-Fi.")
                color: Theme.textSecondary
                font.pixelSize: Theme.fontSmall
                wrapMode: Text.Wrap
            }
            Row {
                visible: CastSession.active
                objectName: "castStop"
                label: qsTr("Stop casting")
                onClicked: { list.close(); button.castHere() }
            }
        }
    }
}
