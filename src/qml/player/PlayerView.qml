import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts
import OpenRave

// A full player: the video edge to edge with its controls over it, hidden while it plays and the mouse rests.
// Play, pause, seek and speed go through sync: a PlayerControl, or in builds with rooms a SyncController, which keeps
// them in step with the room's host. Volume and tracks are each viewer's own.
FocusScope {
    id: view
    property var bridge: null // the room's P2PBridge (Main.qml); null in a build without rooms
    property bool webVideo: false // Settings: video links (and the host's web videos) at all
    property bool liveCushion: false // Settings: live TV 10 s behind the edge (MpvPlayer.liveCushion)
    property bool fullscreen: false
    property bool roomOpen: false
    property bool shown: true // false while the window hides the player (it stays loaded, at opacity 0)
    property bool mini: false // a small window over the library: just the picture, the window handles the clicks
    // Settings: the pause screen (PauseScreen.qml, library builds) and how long paused-and-idle before it shows.
    property bool pauseScreen: true
    property int pauseScreenDelay: 7
    readonly property alias loaded: player.loaded
    readonly property alias film: player // for the window: muting the film under a trailer
    signal toggleFullscreen()
    signal toggleRoom()
    signal leave() // back to the library (a channel picked there that wouldn't play)
    signal notice(string message, url folder) // a short note for the window to show (folder: opened when clicked)
    function toggleRecording() {
        if (player.recording) { player.stopRecording(); return }
        const why = player.startRecording()
        if (why !== "") view.notice(why, "")
    }
    Connections {
        target: player
        function onRecordingSaved(file) {
            if (Features.available) Recordings.reload() // Available shows it now
            view.notice(file !== "" ? qsTr("Recording saved. Click to open the folder.") : qsTr("Nothing could be recorded from this stream."),
                        file !== "" ? Qt.resolvedUrl("file://" + file.substring(0, file.lastIndexOf("/"))) : "")
        }
    }
    // The window's header shows over the video only while the controls do.
    readonly property bool chromeVisible: controlsShown || !player.loaded
    property bool controlsShown: true
    property int popupsOpen: 0 // a track or speed list is open: keep the controls up
    // The second row of controls (the caret at the right): down again when the controls hide or recording starts,
    // where the REC badge then shows.
    property bool moreOpen: false
    onControlsShownChanged: if (!controlsShown) moreOpen = false
    Connections {
        target: player
        function onRecordingChanged() { if (player.recording) view.moreOpen = false }
    }

    function time(s) {
        s = Math.max(0, Math.floor(s))
        const h = Math.floor(s / 3600), m = Math.floor(s / 60) % 60, sec = s % 60
        const two = (n) => (n < 10 ? "0" : "") + n
        return (h > 0 ? h + ":" + two(m) : m) + ":" + two(sec)
    }
    function size(bytes) { return (bytes / 1073741824).toFixed(2) + " GB" }
    function wake() {
        pauseShown = false
        controlsShown = true
        hideTimer.restart()
        if (pauseEligible) pauseTimer.restart() // counts again from now
    }
    // The pause screen: full size, paused, nothing open over the video, and nobody touching anything for the delay.
    readonly property bool pauseEligible: Features.library && pauseScreen && !mini && shown && !casting && player.loaded && player.paused
                                          && !player.opening && popupsOpen === 0 && !openDialog.visible && !errorDialog.visible
    property bool pauseShown: false
    // Started and stopped here, not bound: wake() restarts it, and that would undo a binding on running.
    onPauseEligibleChanged: { pauseShown = false; pauseEligible ? pauseTimer.restart() : pauseTimer.stop() }
    onPauseShownChanged: if (pauseShown) controlsShown = false // a clean picture: just the card
    Timer {
        id: pauseTimer
        interval: Math.max(1, view.pauseScreenDelay) * 1000
        onTriggered: if (view.pauseEligible) view.pauseShown = true
    }
    function togglePlay() { sync.playing ? sync.pause() : sync.play() }
    // An IPTV channel (IptvScreen): for the room when we may (SyncController.openChannel), then played the way the play
    // button would. If it won't play, closing the error goes back to the channels.
    property bool playWhenOpen: false
    property bool channelPicked: false
    function playFile(file) { // a file on this computer, just here (as the folder button opens one), and play it
        playWhenOpen = true
        player.load(file)
    }
    function playChannel(channelId, stream) {
        playWhenOpen = true
        channelPicked = true
        sync.openChannel(channelId, stream)
    }
    Connections {
        target: player
        function onLoadedChanged() {
            if (player.loaded) view.channelPicked = false
            if (player.loaded && view.playWhenOpen) { view.playWhenOpen = false; sync.play() }
        }
        function onErrorChanged() { if (player.error !== "") view.playWhenOpen = false }
    }
    // Live TV (IPTV) and other streams with no length: a LIVE mark, and a minute of rewind in place of the seek bar
    // (MpvPlayer keeps that much of what has played, and a 10 s cushion ahead).
    readonly property bool live: player.loaded && (player.live || !(player.duration > 0))
    // How far behind live we are: the time spent paused plus what was rewound (a clock, not the stream's own reports,
    // which move in whole segments of up to 10 s or more, or not at all on a plain TS stream). Play goes on from where it stopped; jumping to live catches up, just for this player
    // (a room shares only play and pause of live TV).
    property real behindLive: 0
    readonly property bool atLive: behindLive < 3
    property real stoppedSince: 0 // when this pause or stall began (ms); 0 while playing
    // Paused only: buffering is what the 10 s cushion absorbs, and a seek within the cache shows as buffering too.
    readonly property bool stopped: live && player.paused
    // The buffering before a live stream first plays builds the cushion on purpose: that isn't falling behind.
    property bool liveStarted: false
    onStoppedChanged: {
        if (!stopped && !liveStarted) { liveStarted = true; behindLive = 0; stoppedSince = 0; return }
        if (stopped) stoppedSince = Date.now()
        else if (stoppedSince > 0) { behindLive += (Date.now() - stoppedSince) / 1000; stoppedSince = 0 }
    }
    Timer { // while stopped, the mark counts up too
        interval: 1000
        repeat: true
        running: view.stopped
        onTriggered: if (view.stoppedSince > 0) { view.behindLive += (Date.now() - view.stoppedSince) / 1000; view.stoppedSince = Date.now() }
    }
    Connections {
        target: player
        function onLoadedChanged() { // a new stream starts live
            view.behindLive = 0
            view.liveStarted = false
            view.stoppedSince = view.stopped ? Date.now() : 0
        }
    }
    function goLive() {
        if (atLive) return
        // What was missed is already read ahead (the cache keeps reading while paused), or the stream has a window to
        // move in (HLS): forward by the time missed, as near the edge as a fresh start would be.
        if (behindLive <= player.liveAhead + 1 || player.duration > 0)
            player.seek(player.position + behindLive)
        else if (player.channelId !== "") // a plain stream: open it again, at the edge
            player.loadChannel(player.channelId, player.channelStream)
        behindLive = 0
    }
    function skip(seconds) {
        if (live) { // within the cached minute behind, or back up to live; this player only (a room shares live play/pause)
            // Back: no further than what's cached, nor more than a minute behind live in all; forward: up to live.
            const step = seconds < 0 ? -Math.min(-seconds, player.liveBack, Math.max(0, 60 - behindLive)) : Math.min(seconds, behindLive)
            if (Math.abs(step) < 0.5) return
            player.seek(player.position + step)
            behindLive = Math.max(0, behindLive - step)
            return
        }
        sync.seek(Math.min(Math.max(0, view.position + seconds), view.duration))
    }
    function tracksOf(type) { return player.tracks.filter((t) => t.type === type) }

    // Made once: the binding reads nothing that changes (the bridge comes later, below, so it can't make a second one).
    readonly property PlayerControl sync: Qt.createComponent("OpenRave", Features.rooms ? "SyncController" : "PlayerControl")
                                              .createObject(view, { player: player })
    onBridgeChanged: if (Features.rooms && sync) sync.bridge = bridge // the room comes after the player (Main.qml)
    Binding { target: view.sync; property: "webVideo"; value: view.webVideo }
    // Playing on a TV (build feature "cast"): while something's on it, the bar is its remote (CastMenu.qml, CastCard.qml).
    Binding { target: view.sync; property: "cast"; value: Features.cast ? CastSession : null }
    readonly property bool casting: sync.casting
    readonly property real position: casting && Features.cast ? CastSession.position : player.position
    readonly property real duration: casting && Features.cast ? CastSession.duration : player.duration
    readonly property QtObject volumeTarget: casting && Features.cast ? CastSession : player // volume and mute
    property bool wasPlaying: false
    Connections {
        target: view.sync
        // The notify signal also fires on every state from the host (every 2 s): wake only on a real change.
        function onChanged() { if (view.sync.playing !== view.wasPlaying) { view.wasPlaying = view.sync.playing; view.wake() } }
    }

    Timer {
        id: hideTimer
        interval: 2500
        onTriggered: if (sync.playing && !view.casting && !barHover.hovered && view.popupsOpen === 0) view.controlsShown = false
    }

    FileDialog {
        id: fileDialog
        title: qsTr("Open a video")
        nameFilters: [qsTr("Videos (*.mkv *.mp4 *.m4v *.mov *.avi *.webm *.ts)"), qsTr("All files (*)")]
        onAccepted: player.load(selectedFile)
    }
    // The folder button: a file from this computer, or a web video link. With a say over the room, a link changes the
    // video for everyone (PlayerControl::openVideo); a file only ever opens here, since everyone needs their own copy.
    ThemedDialog {
        id: openDialog
        readonly property bool inRoom: view.bridge?.state === "inRoom"
        width: Math.min(440, view.width - 32)
        title: qsTr("Open a video")
        onOpened: { form.clear(); form.focusLink() }

        ColumnLayout {
            anchors.fill: parent
            spacing: 20
            Label {
                Layout.fillWidth: true
                // What the host plays, if we're in a room and haven't opened it; else what opening here does.
                text: sync.hostChannel !== "" && !player.loaded && !Features.iptv ? qsTr("The host is watching %1, an IPTV channel. This build doesn't have IPTV.").arg(sync.hostFile)
                      : sync.hostChannel !== "" && !player.loaded ? qsTr("The host is watching %1.").arg(sync.hostFile)
                      : sync.hostVideo !== "" && !player.loaded && !view.webVideo ? qsTr("The host is playing %1, a web video. Turn on Web videos in Settings to watch along.").arg(sync.hostFile)
                      : sync.hostVideo !== "" && !player.loaded ? qsTr("The host is playing %1.").arg(sync.hostFile)
                      : sync.hostLinked && !player.loaded ? qsTr("The host is playing %1 (%2). You don't have this file linked: open your copy to watch along.").arg(sync.hostFile).arg(view.size(sync.hostFileSize))
                      : sync.hostFile !== "" && !player.loaded ? qsTr("The host is playing %1 (%2). Open your copy to watch along.").arg(sync.hostFile).arg(view.size(sync.hostFileSize))
                      : !openDialog.inRoom ? qsTr("A video from this computer, or a link to a video or stream.")
                      : !view.webVideo ? qsTr("A file or stream link opens just for you: everyone in the room needs their own copy.")
                      : view.bridge?.freePlay && !view.bridge.isHost ? qsTr("Everyone plays at their own pace here, so this opens just for you.")
                      : sync.canControl ? qsTr("A web video link changes the video for everyone in the room. A file or stream link opens just for you.")
                      : qsTr("The host chooses what the room watches, so this opens just for you.")
                color: Theme.textSecondary
                wrapMode: Text.Wrap
                textFormat: Text.PlainText // the file name comes from the host
            }
            OpenVideoForm {
                id: form
                Layout.fillWidth: true
                busy: player.opening
                onChooseFile: { openDialog.close(); fileDialog.open() }
                onOpenLink: (text) => { openDialog.close(); sync.openVideo(text) }
            }
        }
    }
    FileDialog {
        id: subtitleDialog
        title: qsTr("Load subtitles")
        nameFilters: [qsTr("Subtitles (*.srt *.ass *.ssa *.vtt *.sub)"), qsTr("All files (*)")]
        onAccepted: player.addSubtitle(selectedFile)
    }

    Rectangle { anchors.fill: parent; color: "black" }

    MpvPlayer {
        id: player
        anchors.fill: parent // always visible: mpv needs our renderer to exist before a file opens
        extensions: Features.extensions
        webVideo: view.webVideo
        liveCushion: view.liveCushion
        // Extensions that seek or pause would fight the room's clock: not for a member without control.
        playbackExtensions: view.bridge?.state !== "inRoom" || sync.canControl || view.bridge.freePlay
        Component.onCompleted: if (Features.extensions) Extensions.player = player // for UI extensions
    }

    MouseArea {
        anchors.fill: parent
        enabled: !view.mini
        hoverEnabled: true
        cursorShape: view.controlsShown ? Qt.ArrowCursor : Qt.BlankCursor
        onPositionChanged: view.wake()
        onClicked: { view.forceActiveFocus(); view.wake() }
        onDoubleClicked: if (player.loaded) view.toggleFullscreen()
    }

    Keys.onPressed: (event) => {
        if (view.pauseShown) { view.wake(); event.accepted = true; return } // the first key only dismisses the pause screen
        if (!player.loaded) return
        switch (event.key) {
        case Qt.Key_Space: case Qt.Key_K: view.togglePlay(); break
        case Qt.Key_Left: if (sync.canControl || view.live) view.skip(-10); break // live TV: within its minute, just here
        case Qt.Key_Right: if (sync.canControl || view.live) view.skip(10); break
        case Qt.Key_Up: view.volumeTarget.volume = Math.min(100, view.volumeTarget.volume + 5); break
        case Qt.Key_Down: view.volumeTarget.volume = Math.max(0, view.volumeTarget.volume - 5); break
        case Qt.Key_M: view.volumeTarget.muted = !view.volumeTarget.muted; break
        case Qt.Key_F: view.toggleFullscreen(); break
        case Qt.Key_R: if (player.loaded) view.toggleRecording(); break
        default: return
        }
        event.accepted = true
        view.wake()
    }

    // Something is opening: the OpenRave mark, with light running through it, until its first frame.
    LoadingLogo {
        anchors.centerIn: parent
        size: view.mini ? 48 : 96
        visible: player.opening
    }

    // No file yet: the Open a video dialog opens by itself; dismissed, this brings it back.
    FlatButton {
        anchors.centerIn: parent
        visible: !player.loaded && !view.mini && !player.opening && !openDialog.visible && !errorDialog.visible
        accent: true
        text: qsTr("Open a video")
        onClicked: openDialog.open()
    }
    readonly property bool empty: shown && !mini && !player.loaded && !player.opening && player.error === ""
    onEmptyChanged: if (empty && !errorDialog.visible) openDialog.open()
    onMiniChanged: if (mini) openDialog.close() // left the full player: the dialog goes with it
    onShownChanged: {
        if (!shown) { openDialog.close(); errorDialog.close() }
        else if (player.error !== "") errorDialog.open() // it failed while hidden (e.g. the room's video): say so now
    }
    Component.onCompleted: {
        if (Features.rooms && bridge) sync.bridge = bridge // a bridge there before sync was made
        if (empty) Qt.callLater(openDialog.open)
    }

    // Something couldn't be opened: say so in a dialog, not over the picture (the last video may still be playing).
    ThemedDialog {
        id: errorDialog
        width: Math.min(540, view.width - 32) // three buttons fit in a row
        title: qsTr("Couldn't play this")
        // Closed for good (not on to another video): a channel picked on the IPTV screen goes back there.
        // Not when it closed because something new is opening (the error went with it): that isn't the user leaving.
        onClosed: if (view.channelPicked && !openDialog.visible && player.error !== "") { view.channelPicked = false; view.leave() }
        ColumnLayout {
            anchors.fill: parent
            spacing: 20
            Label {
                Layout.fillWidth: true
                text: player.error
                color: Theme.textSecondary
                wrapMode: Text.Wrap
                textFormat: Text.PlainText
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                spacing: 12
                FlatButton { // a web video we couldn't play: watch it on the site instead
                    visible: player.errorPage.toString() !== ""
                    text: qsTr("Open on the site")
                    onClicked: { errorDialog.close(); Qt.openUrlExternally(player.errorPage) }
                }
                FlatButton { // the user's call, for this stream only: the error goes, which closes this dialog
                    objectName: "openAnyway" // DevHooks: click=openAnyway
                    visible: player.certificateError
                    text: qsTr("Open anyway")
                    onClicked: player.openAnyway()
                }
                FlatButton {
                    text: qsTr("Open another video")
                    onClicked: { errorDialog.close(); openDialog.open() }
                }
                FlatButton {
                    objectName: "errorClose" // DevHooks: OPENRAVE_STEPS click=errorClose
                    accent: true
                    text: qsTr("Close")
                    onClicked: errorDialog.close()
                }
            }
        }
    }
    Connections {
        target: player
        function onErrorChanged() {
            if (player.error === "") { errorDialog.close(); return }
            if (!view.shown) return
            openDialog.close()
            errorDialog.open()
        }
    }

    // A plain white icon over the video (no outline ring, unlike IconButton).
    // A short list that opens above its button: speed, audio and subtitle tracks.
    component PickList: Popup {
        id: pick
        property var choices: [] // [{ text, checked, run }]
        x: parent.width - width
        y: -height - 8
        padding: 6
        onOpened: view.popupsOpen++
        onClosed: { view.popupsOpen--; view.wake() }
        background: Rectangle { color: Theme.surface; radius: Theme.radiusTile; border.width: 1; border.color: Theme.divider }
        contentItem: Column {
            Repeater {
                model: pick.visible ? pick.choices : [] // rows only while open: seven of these lists sit in the bar
                delegate: ItemDelegate {
                    id: choice
                    required property var modelData
                    width: Math.max(200, implicitWidth)
                    leftPadding: 12
                    rightPadding: 16
                    contentItem: RowLayout {
                        spacing: 10
                        Image {
                            source: "../../assets/icons/check.svg"
                            sourceSize: Qt.size(16, 16)
                            opacity: choice.modelData.checked ? 1 : 0
                            Accessible.ignored: true
                        }
                        Label {
                            Layout.fillWidth: true
                            text: choice.modelData.text
                            color: Theme.textPrimary
                            textFormat: Text.PlainText // track names come from the file
                            elide: Text.ElideRight
                        }
                    }
                    background: Rectangle { radius: Theme.radiusButton; color: choice.hovered ? Theme.controlHover : "transparent" }
                    // Close first: run() may change the choices (quality), which destroys this delegate mid-handler.
                    onClicked: { const run = choice.modelData.run; pick.close(); run() }
                }
            }
        }
    }

    // On a TV: the card over the picture (CastCard.qml), in builds with cast.
    Loader {
        anchors.fill: parent
        Component.onCompleted: if (Features.cast) setSource("../cast/CastCard.qml", { view: view })
    }

    // The pause screen (PauseScreen.qml), in builds with the library.
    Loader {
        anchors.fill: parent
        Component.onCompleted: if (Features.library) setSource("PauseScreen.qml", { view: view, player: player })
    }

    // Controls over the bottom of the video, on a fade so they read on any picture.
    Item {
        id: bar
        anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
        height: barColumn.implicitHeight + 48
        visible: player.loaded && opacity > 0 && !view.mini
        opacity: view.controlsShown ? 1 : 0
        Behavior on opacity { NumberAnimation { duration: Theme.duration } }
        HoverHandler { id: barHover }

        Rectangle {
            anchors.fill: parent
            gradient: Gradient {
                GradientStop { position: 0; color: "transparent" }
                GradientStop { position: 1; color: Qt.rgba(0, 0, 0, 0.85) }
            }
        }

        ColumnLayout {
            id: barColumn
            anchors { left: parent.left; right: parent.right; bottom: parent.bottom; margins: 16 }
            spacing: 4

            // Why the room isn't playing, or why our copy may not match.
            Label {
                Layout.fillWidth: true
                Layout.leftMargin: 8
                visible: text !== ""
                text: player.opening ? qsTr("Opening the video…")
                      : sync.waitingFor.length > 0 ? qsTr("Waiting for %1").arg(sync.waitingFor.join(", "))
                      : sync.hostFile !== "" && sync.hostFileSize !== player.fileSize
                        ? qsTr("Your file isn't the same size as the host's (%1, %2): it may be a different version.").arg(sync.hostFile).arg(view.size(sync.hostFileSize))
                      : sync.localPause ? qsTr("Paused just for you. Press play to catch up with the room.")
                      : !sync.canControl ? qsTr("The host controls playback in this room. You can still pause for yourself.")
                      : ""
                color: Theme.gray300
                font.pixelSize: Theme.fontSmall
                wrapMode: Text.Wrap
                textFormat: Text.PlainText
            }

            // The second row (moreOpen): what's used now and then, kept out of the way until the caret opens it.
            Item {
                Layout.fillWidth: true
                Layout.preferredHeight: view.moreOpen ? moreRow.implicitHeight : 0
                Behavior on Layout.preferredHeight { NumberAnimation { duration: Theme.duration; easing.type: Theme.easing } }
                visible: Layout.preferredHeight > 0
                clip: true
                RowLayout {
                    id: moreRow
                    anchors { right: parent.right; bottom: parent.bottom }
                    spacing: 4
                // Record what plays (MpvPlayer.startRecording): red while it does, with the REC badge for the time.
                BarButton {
                    objectName: "recordButton" // DevHooks: click=recordButton (in the second row: click=moreButton first)
                    visible: player.loaded
                    icon.source: player.recording ? "../../assets/icons/record-fill.svg" : "../../assets/icons/record.svg" // Phosphor "record"
                    icon.color: player.recording ? "#ff4d4d" : "white"
                    tip: player.recording ? qsTr("Stop recording (R)") : qsTr("Record (R)")
                    onClicked: view.toggleRecording()
                }
                BarButton {
                    objectName: "aspectButton"
                    icon.source: "../../assets/icons/frame-corners.svg" // Phosphor "frame-corners"
                    tip: qsTr("Aspect ratio")
                    onClicked: aspectList.open()
                    PickList {
                        id: aspectList
                        // VLC's list. Each viewer's own: it only changes how this screen shows the picture.
                        choices: ["", "16:9", "4:3", "1:1", "16:10", "2.21:1", "2.35:1", "2.39:1", "5:4"].map((a) => ({
                            text: a === "" ? qsTr("Default") : a,
                            checked: player.aspect === a,
                            run: () => player.aspect = a
                        }))
                    }
                }
                BarButton {
                    icon.source: "../../assets/icons/crop.svg" // Phosphor "crop"
                    tip: qsTr("Crop")
                    onClicked: cropList.open()
                    PickList {
                        id: cropList
                        // VLC's list; each viewer's own, like the aspect ratio.
                        choices: ["", "16:10", "16:9", "4:3", "1.85:1", "2.21:1", "2.35:1", "2.39:1", "5:3", "5:4", "1:1"].map((c) => ({
                            text: c === "" ? qsTr("Default") : c,
                            checked: player.crop === c,
                            run: () => player.crop = c
                        }))
                    }
                }
                BarButton {
                    icon.source: "../../assets/icons/folder-open.svg"
                    tip: qsTr("Open video")
                    onClicked: openDialog.open()
                }
                // UI extensions' buttons (ExtensionLoader.qml): each opens its own QML in a popup above it.
                Repeater {
                    model: Features.extensions ? Extensions.list.filter((e) => e.enabled && e.error === "" && e.ui.button !== "") : []
                    delegate: BarButton {
                        id: extButton
                        required property var modelData
                        icon.source: modelData.ui.icon
                        tip: modelData.ui.tip
                        checked: extPopup.visible
                        onClicked: extPopup.visible ? extPopup.close() : extPopup.open()
                        Popup {
                            id: extPopup
                            x: parent.width - width
                            y: -height - 8
                            padding: 12
                            onOpened: view.popupsOpen++
                            onClosed: { view.popupsOpen--; view.wake() }
                            background: Rectangle { color: Theme.surface; radius: Theme.radiusTile; border.width: 1; border.color: Theme.divider }
                            contentItem: Loader { // ExtensionLoader.qml, in builds with extensions (the only ones with these buttons)
                                Component.onCompleted: setSource("../extensions/ExtensionLoader.qml", { ext: extButton.modelData, file: extButton.modelData.ui.button })
                            }
                        }
                    }
                }
                }
            }

            RowLayout {
                id: mainRow
                Layout.fillWidth: true
                spacing: 4

                BarButton {
                    // Always usable: without control of the room, it pauses just this player (SyncController.localPause).
                    icon.source: sync.playing ? "../../assets/icons/pause.svg" : "../../assets/icons/play.svg" // Phosphor "play-fill" / "pause-fill"
                    tip: sync.playing ? qsTr("Pause (Space)") : qsTr("Play (Space)")
                    onClicked: view.togglePlay()
                }
                BarButton {
                    enabled: view.live ? player.liveBack >= 1 : sync.canControl
                    icon.source: "../../assets/icons/rewind.svg" // Phosphor "rewind"
                    tip: qsTr("Back 10 seconds (←)")
                    onClicked: view.skip(-10)
                }
                BarButton {
                    enabled: view.live ? !view.atLive : sync.canControl
                    icon.source: "../../assets/icons/fast-forward.svg" // Phosphor "fast-forward"
                    tip: qsTr("Forward 10 seconds (→)")
                    onClicked: view.skip(10)
                }
                BarButton {
                    visible: sync.canSyncToHost
                    icon.source: "../../assets/icons/arrow-counter-clockwise.svg" // Phosphor "arrow-counter-clockwise"
                    tip: qsTr("Sync to host: jump to where the host is")
                    onClicked: sync.syncToHost()
                }

                RowLayout { // in place of the seek bar
                    visible: view.live
                    Layout.fillWidth: true
                    Layout.leftMargin: 8
                    spacing: 6
                    // Red at the live edge; grey with how far behind after a pause, and then a click jumps to live.
                    AbstractButton {
                        id: liveButton
                        objectName: "liveButton" // DevHooks: OPENRAVE_STEPS click=liveButton
                        enabled: !view.atLive
                        hoverEnabled: true
                        padding: 6
                        Accessible.name: view.atLive ? qsTr("Live") : qsTr("Jump to live")
                        ToolTip.visible: hovered && enabled
                        ToolTip.text: qsTr("Jump to live")
                        background: Rectangle {
                            radius: Theme.radiusButton
                            color: liveButton.hovered && liveButton.enabled ? Qt.rgba(1, 1, 1, 0.12) : "transparent"
                        }
                        contentItem: RowLayout {
                            spacing: 6
                            Rectangle { implicitWidth: 8; implicitHeight: 8; radius: 4; color: view.atLive ? "#ff4d4d" : Theme.gray300 }
                            Label {
                                text: view.atLive ? qsTr("LIVE") : qsTr("LIVE  −%1").arg(view.time(view.behindLive))
                                color: view.atLive ? "white" : Theme.gray300
                                font.weight: Font.DemiBold
                                font.pixelSize: Theme.fontSmall
                                font.features: { "tnum": 1 }
                            }
                        }
                        onClicked: view.goLive()
                    }
                    // The last minute, live at the right end. Only what's cached can be reached: further back stops there.
                    SeekBar {
                        objectName: "liveSeekBar"
                        Layout.fillWidth: true
                        duration: 60
                        playhead: 60 - Math.min(60, view.behindLive)
                        Accessible.name: qsTr("Rewind, up to a minute")
                        onSeek: (value) => view.skip(view.behindLive - Math.min(60 - value, view.behindLive + player.liveBack))
                    }
                }
                Label {
                    visible: !view.live
                    Layout.leftMargin: 8
                    text: view.time(seekBar.pressed ? seekBar.value : view.position)
                    color: "white"
                    font.features: { "tnum": 1 } // digits don't jiggle as they change
                }
                SeekBar {
                    id: seekBar
                    visible: !view.live
                    Layout.fillWidth: true
                    Layout.leftMargin: 8
                    Layout.rightMargin: 8
                    enabled: sync.canControl && view.duration > 0
                    playhead: view.position
                    duration: view.duration
                    onSeek: (seconds) => sync.seek(seconds)
                }
                Label {
                    visible: !view.live
                    Layout.rightMargin: 4
                    text: "-" + view.time(view.duration - (seekBar.pressed ? seekBar.value : view.position))
                    color: Theme.gray300
                    font.features: { "tnum": 1 }
                }

                // Speed is the room's; the others are this viewer's own.
                ToolButton {
                    focusPolicy: Qt.TabFocus // as BarButton: Space stays play/pause
                    id: speedButton
                    visible: !view.live // live TV runs at its own pace
                    enabled: sync.canControl
                    implicitHeight: 40
                    text: sync.rate + "×"
                    hoverEnabled: true
                    Accessible.name: qsTr("Playback speed")
                    ToolTip.visible: hovered
                    ToolTip.text: Accessible.name
                    ToolTip.delay: 500
                    contentItem: Label {
                        text: speedButton.text
                        color: speedButton.enabled ? "white" : Theme.textTertiary
                        font.weight: Font.DemiBold
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                    }
                    background: Rectangle {
                        radius: Theme.radiusButton
                        color: speedButton.hovered || speedList.visible ? Qt.rgba(1, 1, 1, 0.12) : "transparent"
                    }
                    onClicked: speedList.open()
                    PickList {
                        id: speedList
                        choices: [0.5, 0.75, 1, 1.25, 1.5, 2].map((r) => ({
                            text: r === 1 ? qsTr("Normal") : r + "×",
                            checked: sync.rate === r,
                            run: () => sync.setRate(r)
                        }))
                    }
                }
                // A web video's quality: this viewer's own, never sent to the room (MpvPlayer::setQuality).
                ToolButton {
                    focusPolicy: Qt.TabFocus // as BarButton: Space stays play/pause
                    id: qualityButton
                    visible: player.qualities.length > 1
                    implicitHeight: 40
                    text: player.quality + "p"
                    hoverEnabled: true
                    Accessible.name: qsTr("Video quality")
                    ToolTip.visible: hovered
                    ToolTip.text: Accessible.name
                    ToolTip.delay: 500
                    contentItem: Label {
                        text: qualityButton.text
                        textFormat: Text.PlainText
                        color: "white"
                        font.weight: Font.DemiBold
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                    }
                    background: Rectangle {
                        radius: Theme.radiusButton
                        color: qualityButton.hovered || qualityList.visible ? Qt.rgba(1, 1, 1, 0.12) : "transparent"
                    }
                    onClicked: qualityList.open()
                    PickList {
                        id: qualityList
                        choices: player.qualities.map((h) => ({
                            text: h >= 2160 ? qsTr("%1p (4K)").arg(h) : h >= 1440 ? qsTr("%1p (2K)").arg(h) : h + "p",
                            checked: player.quality === h,
                            run: () => player.setQuality(h)
                        }))
                    }
                }
                // An IPTV channel with more than one stream: switch between them (the default is the best working one).
                ToolButton {
                    focusPolicy: Qt.TabFocus // as BarButton: Space stays play/pause
                    id: streamButton
                    objectName: "streamButton" // DevHooks: OPENRAVE_STEPS click=streamButton
                    // Check results move it (revision) only while the list is open: closed, the button needs just the
                    // count and the current stream's name, and rebuilding on every check anywhere would be waste.
                    readonly property var choices: Features.iptv && player.channelId !== "" && IptvClient.status === "ready"
                                                   && (!streamList.visible || IptvClient.revision >= 0)
                                                   ? IptvClient.streams(player.channelId) : []
                    function name(c) { return c.quality || qsTr("Stream %1").arg(c.index + 1) }
                    // Where a stream comes from (its host's last two parts, e.g. akamaized.net): tells same-quality ones apart.
                    function host(c) { return (c.url.split("/")[2] ?? "").split(":")[0].split(".").slice(-2).join(".") }
                    visible: choices.length > 1
                    implicitHeight: 40
                    text: name(choices.find((c) => c.index === player.channelStream) ?? { index: player.channelStream })
                    hoverEnabled: true
                    Accessible.name: qsTr("Stream")
                    ToolTip.visible: hovered && !streamList.visible
                    ToolTip.text: qsTr("Stream: this channel has %1").arg(choices.length)
                    ToolTip.delay: 500
                    contentItem: Label {
                        text: streamButton.text
                        color: "white"
                        font.weight: Font.DemiBold
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                    }
                    background: Rectangle {
                        radius: Theme.radiusButton
                        color: streamButton.hovered || streamList.visible ? Qt.rgba(1, 1, 1, 0.12) : "transparent"
                    }
                    onClicked: streamList.open()
                    PickList {
                        id: streamList
                        choices: streamButton.choices.map((c) => ({
                            text: [streamButton.name(c), c.state === "online" ? qsTr("Working") : c.state === "offline" ? qsTr("Not answering") : "",
                                   streamButton.host(c)].concat(c.labels).filter((t) => t).join(" · "),
                            checked: c.index === player.channelStream,
                            run: () => view.playChannel(player.channelId, c.index) // for the room too, as picking the channel
                        }))
                    }
                }
                // Star the channel playing, for Favourites (as on its tile on the IPTV screen).
                BarButton {
                    objectName: "playerStar" // DevHooks: OPENRAVE_STEPS click=playerStar
                    readonly property bool starred: Features.iptv && Favorites.items.length >= 0 && Favorites.has("channel", player.channelId)
                    visible: Features.iptv && player.channelId !== ""
                    icon.source: starred ? "../../assets/icons/star-fill.svg" : "../../assets/icons/star.svg" // Phosphor "star"
                    tip: starred ? qsTr("Remove from favourites") : qsTr("Add to favourites")
                    onClicked: Favorites.toggle("channel", player.channelId, IptvClient.channel(player.channelId))
                }
                BarButton {
                    visible: view.tracksOf("audio").length > 1
                    icon.source: "../../assets/icons/translate.svg"
                    tip: qsTr("Audio track")
                    onClicked: audioList.open()
                    PickList {
                        id: audioList
                        choices: view.tracksOf("audio").map((t) => ({
                            text: t.label, checked: t.selected, run: () => player.setTrack("audio", t.id)
                        }))
                    }
                }
                BarButton {
                    icon.source: "../../assets/icons/subtitles.svg"
                    tip: qsTr("Subtitles")
                    onClicked: subList.open()
                    PickList {
                        id: subList
                        choices: {
                            const subs = view.tracksOf("sub")
                            return [{ text: qsTr("Off"), checked: !subs.some((t) => t.selected), run: () => player.setTrack("sub", 0) }]
                                .concat(subs.map((t) => ({ text: t.label, checked: t.selected, run: () => player.setTrack("sub", t.id) })))
                                .concat([{ text: qsTr("Load from file…"), checked: false, run: () => subtitleDialog.open() }])
                        }
                    }
                }
                BarButton {
                    icon.source: view.volumeTarget.muted || view.volumeTarget.volume === 0 ? "../../assets/icons/speaker-x.svg" : "../../assets/icons/speaker-high.svg"
                    tip: view.volumeTarget.muted ? qsTr("Unmute (M)") : qsTr("Mute (M)")
                    onClicked: view.volumeTarget.muted = !view.volumeTarget.muted
                }
                VolumeBar {
                    visible: view.width > 700
                    Layout.preferredWidth: 90
                    target: view.volumeTarget
                }
                Loader { // the cast button and its list (CastMenu.qml), in builds with cast
                    Layout.preferredWidth: item ? item.implicitWidth : 0
                    Layout.preferredHeight: item ? item.implicitHeight : 0
                    Component.onCompleted: if (Features.cast) setSource("../cast/CastMenu.qml", { view: view })
                }
                BarButton {
                    visible: Features.rooms
                    icon.source: "../../assets/icons/chat-circle-text.svg" // Phosphor "chat-circle-text"
                    checked: view.roomOpen // shown, not toggled by the click: the window owns roomOpen
                    tip: view.roomOpen ? qsTr("Hide room and chat") : qsTr("Show room and chat")
                    onClicked: view.toggleRoom()
                }
                BarButton {
                    icon.source: view.fullscreen ? "../../assets/icons/corners-in.svg" : "../../assets/icons/corners-out.svg"
                    tip: view.fullscreen ? qsTr("Exit full screen (F)") : qsTr("Full screen (F)")
                    onClicked: view.toggleFullscreen()
                }
                BarButton {
                    objectName: "moreButton" // DevHooks: click=moreButton (opens and closes the second row)
                    icon.source: "../../assets/icons/caret-up.svg" // Phosphor "caret-up"
                    rotation: view.moreOpen ? 180 : 0
                    Behavior on rotation { NumberAnimation { duration: Theme.duration } }
                    checked: view.moreOpen
                    tip: view.moreOpen ? qsTr("Fewer controls") : qsTr("More controls")
                    onClicked: view.moreOpen = !view.moreOpen
                }
            }
        }
    }

    // While recording, with the second row down: the time so far, just above the controls, and in the corner when
    // they hide. A click stops it, as R does.
    AbstractButton {
        id: recordingBadge
        objectName: "recordingBadge" // DevHooks: click=recordingBadge (stops recording)
        visible: player.recording && !view.moreOpen && !view.mini
        anchors { right: parent.right; bottom: parent.bottom; rightMargin: 24 }
        anchors.bottomMargin: bar.visible ? 16 + mainRow.height + 8 : 16 // the bar's row sits 16 above the bottom
        Behavior on anchors.bottomMargin { NumberAnimation { duration: Theme.duration; easing.type: Theme.easing } }
        property real now: Date.now()
        Timer { interval: 1000; repeat: true; running: recordingBadge.visible; triggeredOnStart: true; onTriggered: recordingBadge.now = Date.now() }
        hoverEnabled: true
        Accessible.name: qsTr("Stop recording")
        ToolTip.visible: hovered
        ToolTip.text: qsTr("Stop recording (R)")
        ToolTip.delay: 500
        padding: 8
        leftPadding: 12
        rightPadding: 12
        contentItem: RowLayout {
            spacing: 8
            Rectangle { width: 10; height: 10; radius: 5; color: "#ff4d4d" }
            Label {
                text: qsTr("REC %1").arg(view.time(Math.max(0, (recordingBadge.now - player.recordingSince) / 1000)))
                color: "white"
                font.weight: Font.DemiBold
                font.pixelSize: Theme.fontSmall
                font.features: { "tnum": 1 }
            }
        }
        background: Rectangle {
            radius: height / 2
            color: recordingBadge.hovered ? Qt.rgba(0, 0, 0, 0.8) : Qt.rgba(0, 0, 0, 0.6)
            border.width: 1
            border.color: Qt.rgba(1, 0.3, 0.3, 0.6)
        }
        onClicked: view.toggleRecording()
    }
}
