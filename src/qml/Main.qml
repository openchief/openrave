import QtCore
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Controls.impl // IconImage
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
    // The library is the main view. The player is full size while showPlayer; otherwise, once a video is open, it
    // keeps playing in a small window over the library (until closed; the theatre button brings it back).
    property string section: Features.movies ? "discover" : Features.iptv ? "iptv" : Features.available ? "available" : "favorites"
    property string search: "" // the header's search (LibraryHeader.qml), for the section's page
    // The header's category, per section ({ movies: "28", iptv: "news" }): a section keeps its own for this run.
    property var categories: ({})
    function setCategory(id) { const c = Object.assign({}, categories); c[section] = id; categories = c }
    property bool showPlayer: false
    property bool miniClosed: false
    property point miniPos: Qt.point(-1, -1) // where the small player was dragged; (-1, -1) is the bottom right
    // Without the library (Features) the player is the main view.
    readonly property string playerMode: (showPlayer || !Features.library) && !showSettings ? "full" : playerView.loaded && !miniClosed ? "mini" : "hidden"
    readonly property bool headerInDock: mobile && roomOpen // the stage is hidden then
    readonly property real headerWidth: header.width
    // Each optional part's objects, null in a build without it: the library (LibraryView.qml), the room's bridge
    // (RoomDock.qml), the trailer player (TrailerPlayer.qml, with movies).
    readonly property var library: libraryLoader.item
    readonly property var p2p: roomDock.item?.bridge ?? null
    property var trailer: null // made once, at start (below)
    Component.onCompleted: if (Features.movies)
        trailer = Qt.createComponent("player/TrailerPlayer.qml").createObject(window, { objectName: "trailer", parent: window.contentItem })
    readonly property bool hasTmdbKey: window.tmdbKey !== ""
    // A film plays that the library's background trailers shouldn't compete with (TitlePage.mainBusy).
    // A local file counts too: a linked film playing in the small player shouldn't have its trailer rolling over it.
    readonly property bool mainBusy: p2p?.state === "inRoom" || (playerView.film.loaded && !playerView.film.paused)
    function playChannel(channelId, stream) { // an IPTV channel, from the library
        playerView.playChannel(channelId, stream)
        showSettings = false
        showPlayer = true
    }
    function playFile(file) { // a file on this computer, from the library (Available's recordings)
        playerView.playFile(file)
        showSettings = false
        showPlayer = true
    }
    function playTrailer(videoId, title, player) { trailer?.play(videoId, title, player) }

    function openSection(key) {
        showPlayer = false
        showSettings = false
        search = ""
        if (section === key) library?.reset() // back to the section's own page, e.g. from a title page
        else section = key
    }
    // Phones, and desktop windows too narrow for a side dock: the room takes the full width. 780: the stage's minimum
    // (480, so its header fits) and the dock's (280) side by side, plus room to drag.
    readonly property bool mobile: Qt.platform.os === "android" || Qt.platform.os === "ios" || width < 780

    Shortcut {
        id: roomShortcut
        sequence: "Ctrl+B" // Cmd+B on macOS: Qt maps Ctrl to Command there
        enabled: Features.rooms
        onActivated: window.roomOpen = !window.roomOpen
    }
    Shortcut {
        sequence: "Esc"
        enabled: !(window.trailer?.visible ?? false) // the trailer closes itself on Esc
        onActivated: window.back()
    }

    // Esc / Android Back: close the trailer, leave full screen, close the full-width room, Settings, the full player, a
    // title page; only then may Back leave the app.
    function back() {
        if (window.trailer?.visible) { window.trailer.close(); return true } // before the page it borrowed a player from
        if (window.fullscreen) { window.fullscreen = false; return true }
        if (libraryHeader.item?.open) { libraryHeader.item.open = false; return true } // the header's drawer
        if (window.mobile && window.roomOpen) { window.roomOpen = false; return true }
        if (window.showSettings) { window.showSettings = false; return true }
        if (window.showPlayer) { window.showPlayer = false; return true }
        if (library?.back()) return true
        if (window.roomOpen) { window.roomOpen = false; return true }
        return false
    }
    onClosing: (close) => {
        if (Qt.platform.os === "android" && window.back()) { close.accepted = false; return }
        // A TV fetching from us stops when we quit: asked first (once; the dialog's Quit closes for real).
        if (Features.cast && CastSession.casting && !quitWhileCasting.confirmed) { close.accepted = false; quitWhileCasting.open() }
    }
    Timer { id: quitAfterStop; interval: 600; onTriggered: window.close() }
    ThemedDialog {
        id: quitWhileCasting
        property bool confirmed: false
        width: Math.min(420, window.width - 32)
        title: qsTr("Stop playing on the TV?")
        ColumnLayout {
            anchors.fill: parent
            spacing: 20
            Label {
                Layout.fillWidth: true
                text: Features.cast ? qsTr("%1 is playing from OpenRave. Quitting stops it.").arg(CastSession.deviceName) : ""
                textFormat: Text.PlainText // a TV's name, from the network
                color: Theme.textSecondary
                wrapMode: Text.Wrap
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 12
                FlatButton { Layout.fillWidth: true; text: qsTr("Cancel"); onClicked: quitWhileCasting.close() }
                FlatButton {
                    objectName: "quitAndStop" // DevHooks: click=quitAndStop
                    Layout.fillWidth: true
                    accent: true
                    text: qsTr("Quit")
                    // The TV stopped first, and a moment for that to reach it before the app is gone.
                    onClicked: { quitWhileCasting.confirmed = true; quitWhileCasting.close(); CastSession.stop(); quitAfterStop.start() }
                }
            }
        }
    }

    // Keyboard users land in the room when it opens, and back on its button when it closes.
    // (Over the full player, its keys come back to it instead: Space, arrows.)
    onRoomOpenChanged: roomOpen ? Qt.callLater(() => roomDock.item?.focusInput())
                                : playerMode === "full" || !roomButton.visible ? playerView.forceActiveFocus() : roomButton.forceActiveFocus()
    // Keys go where the eyes are: the full player takes them when it opens (Space, arrows), and the library's page
    // (e.g. the IPTV screen's tiles) gets them back when it closes.
    // Only on leaving the full player: the small one coming or going leaves focus where it is (e.g. the search field).
    property string lastPlayerMode: "hidden"
    Timer { // the library's pages hold their pictures while hidden: after a while of watching, let them go
        interval: 120000
        running: window.playerMode === "full" && Features.library
        onTriggered: library?.unload()
    }
    onPlayerModeChanged: {
        if (playerMode !== "full") library?.reload()
        if (playerMode === "full") playerView.forceActiveFocus()
        else if (lastPlayerMode === "full" && !showSettings && !roomOpen && library) Qt.callLater(library.focusPage)
        lastPlayerMode = playerMode
    }

    required property url configFile // <OpenRave home>/config.ini, set by main.cpp

    Settings {
        id: settings
        location: window.configFile
        // Here, not in the properties' own bindings: those run before Settings knows its file (location).
        Component.onCompleted: {
            window.username = settings.value("username", "").toString()
            window.tmdbKey = settings.value("tmdbKey", "").toString()
            window.backgroundTrailers = window.setting("backgroundTrailers", true)
            window.webVideo = Features.webVideo && window.setting("webVideo", false) // the saved choice stays for a build with it
            window.hooksAllowed = window.setting("hooks", true)
            window.liveCushion = window.setting("liveCushion", false)
            window.keepHeaderOpen = window.setting("keepHeaderOpen", false)
            window.pauseScreen = window.setting("pauseScreen", true)
            const delay = Number(settings.value("pauseScreenDelay", 7)) // the ini file holds it as text
            window.pauseScreenDelay = [5, 7, 10, 20].includes(delay) ? delay : 7
        }
    }
    // On/off settings, kept outside Settings' own properties: its ini file holds them as the text "true"/"false",
    // which Settings doesn't turn back into a bool, so a bool property there snapped back to its default on every
    // start. Read as text or bool once Settings is ready (below), written back on each change.
    function setting(key, fallback) {
        const v = settings.value(key, fallback)
        return v === true || v === "true" ? true : v === false || v === "false" ? false : fallback
    }
    // Text settings, kept outside Settings' own properties too: loading them, a key missing from the file (no username
    // yet) made Settings save every property as it stood, and the ones declared after it (the TMDB key) hadn't been
    // read yet, so their defaults replaced what was saved.
    property string username: ""
    property string tmdbKey: "" // only read by the TMDB client; Settings never shows it
    onUsernameChanged: settings.setValue("username", username)
    onTmdbKeyChanged: settings.setValue("tmdbKey", tmdbKey)
    property bool backgroundTrailers: true // title pages play the trailer behind the backdrop
    // Video links and trailers, looked up on a third-party site: off until the user turns them on.
    property bool webVideo: false
    onBackgroundTrailersChanged: settings.setValue("backgroundTrailers", backgroundTrailers)
    onWebVideoChanged: settings.setValue("webVideo", webVideo)
    // Hooks builds only (Features.hooks): tests and agents may control the app. Off, the hooks socket closes (DevHooks.h).
    // Only Settings changes it; no hook can.
    property bool hooksAllowed: true
    onHooksAllowedChanged: settings.setValue("hooks", hooksAllowed)
    property bool liveCushion: false // live TV 10 s behind the edge, for streams that stall; off until turned on
    onLiveCushionChanged: settings.setValue("liveCushion", liveCushion)
    property bool keepHeaderOpen: false // the header's drawer stays open after picking one of its icons (LibraryHeader)
    onKeepHeaderOpenChanged: settings.setValue("keepHeaderOpen", keepHeaderOpen)
    property bool pauseScreen: true // the full player shows what's playing once paused and left alone (PauseScreen.qml)
    onPauseScreenChanged: settings.setValue("pauseScreen", pauseScreen)
    property int pauseScreenDelay: 7 // seconds paused and idle before it shows: 5, 7, 10 or 20
    onPauseScreenDelayChanged: settings.setValue("pauseScreenDelay", pauseScreenDelay)
    Binding { target: Features.movies ? TmdbClient : null; property: "token"; value: window.tmdbKey }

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

    // The stage (library, Settings, player) on the left; the room docks on the right (drag the line to resize). The
    // header sits over the top of the stage, fading out with the full player's controls.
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

            Rectangle {
                id: stage
                visible: !window.headerInDock
                color: Theme.page
                clip: true // horizontal rows (cast, media rows) would otherwise draw over the room dock
                SplitView.fillWidth: visible
                SplitView.minimumWidth: 480 // the header's narrowest (LibraryHeader's level 4): the dock gives way first

                // The library (LibraryView.qml), in builds with it.
                Loader {
                    id: libraryLoader
                    anchors.fill: parent
                    visible: Features.library && window.playerMode !== "full" && !window.showSettings
                    Component.onCompleted: if (Features.library) setSource("library/LibraryView.qml", { app: window })
                }

                SettingsPage {
                    objectName: "settingsPage" // DevHooks: OPENRAVE_SETTINGS_TAB
                    visible: window.showSettings
                    active: window.showSettings
                    anchors { fill: parent; topMargin: overlaySlot.height + 24; leftMargin: 2 * window.margin; rightMargin: 2 * window.margin }
                    username: window.username
                    hasTmdbKey: window.hasTmdbKey
                    onSaved: (name, key) => {
                        window.username = name
                        if (key !== "") window.tmdbKey = key
                        window.showSettings = false
                    }
                    onTmdbKeyRemoved: window.tmdbKey = ""
                    backgroundTrailers: window.backgroundTrailers
                    onBackgroundTrailersToggled: (on) => window.backgroundTrailers = on
                    hooksAllowed: window.hooksAllowed
                    onHooksAllowedToggled: (on) => window.hooksAllowed = on
                    webVideo: window.webVideo
                    onWebVideoToggled: (on) => window.webVideo = on
                    keepHeaderOpen: window.keepHeaderOpen
                    onKeepHeaderOpenToggled: (on) => window.keepHeaderOpen = on
                    pauseScreen: window.pauseScreen
                    onPauseScreenToggled: (on) => window.pauseScreen = on
                    pauseScreenDelay: window.pauseScreenDelay
                    onPauseScreenDelayPicked: (seconds) => window.pauseScreenDelay = seconds
                    liveCushion: window.liveCushion
                    onLiveCushionToggled: (on) => window.liveCushion = on
                    onClosed: window.showSettings = false
                }

                // One player, full size or small. Never visible: false: mpv's video output needs it drawn once, so a
                // hidden player is only see-through (and takes no clicks).
                Item {
                    id: playerFrame
                    objectName: "playerFrame" // DevHooks: where the small player is
                    readonly property bool full: window.playerMode === "full"
                    readonly property real miniWidth: Math.max(240, Math.min(400, stage.width * 0.3))
                    z: 1
                    width: full ? stage.width : miniWidth
                    height: full ? stage.height : miniWidth * 9 / 16
                    x: full ? 0 : window.miniPos.x < 0 ? stage.width - width - window.margin
                                                       : Math.max(0, Math.min(window.miniPos.x, stage.width - width))
                    y: full ? 0 : window.miniPos.y < 0 ? stage.height - height - window.margin
                                                       : Math.max(window.headerHeight, Math.min(window.miniPos.y, stage.height - height))
                    opacity: window.playerMode === "hidden" ? 0 : 1
                    enabled: window.playerMode !== "hidden"

                    PlayerView {
                        id: playerView
                        objectName: "playerView" // DevHooks: OPENRAVE_PLAY_CHANNEL
                        anchors.fill: parent
                        mini: !playerFrame.full
                        shown: window.playerMode !== "hidden"
                        bridge: window.p2p
                        webVideo: window.webVideo
                        liveCushion: window.liveCushion
                        pauseScreen: window.pauseScreen
                        pauseScreenDelay: window.pauseScreenDelay
                        fullscreen: window.fullscreen
                        roomOpen: window.roomOpen
                        onToggleFullscreen: window.fullscreen = !window.fullscreen
                        onToggleRoom: window.roomOpen = !window.roomOpen
                        onLeave: window.showPlayer = false
                        onNotice: (message, folder) => toast.show(message, false, folder)
                        onLoadedChanged: if (loaded) window.miniClosed = false // a new video shows again
                    }

                    // Small player: drag to move, click for the full player, × to close (playback carries on).
                    Item {
                        anchors.fill: parent
                        visible: window.playerMode === "mini"
                        HoverHandler { id: miniHover; cursorShape: Qt.PointingHandCursor }
                        // One mouse area for both: past the drag distance it moves the player, otherwise it's a tap that
                        // opens the full player. (A drag handler took every press for itself, so neither taps nor × worked.)
                        // × sits on top of it and keeps its own clicks.
                        MouseArea {
                            anchors.fill: parent
                            property point start // the player's position at the press
                            property point grab // the press, in the stage (this area moves with the player)
                            property bool dragged: false
                            onPressed: (mouse) => {
                                start = Qt.point(playerFrame.x, playerFrame.y)
                                grab = mapToItem(stage, mouse.x, mouse.y)
                                dragged = false
                            }
                            onPositionChanged: (mouse) => {
                                const p = mapToItem(stage, mouse.x, mouse.y)
                                if (!dragged && Math.hypot(p.x - grab.x, p.y - grab.y) < Qt.styleHints.startDragDistance)
                                    return
                                dragged = true
                                window.miniPos = Qt.point(start.x + p.x - grab.x, start.y + p.y - grab.y)
                            }
                            onClicked: if (!dragged) window.showPlayer = true
                        }
                        Rectangle {
                            anchors.fill: parent
                            color: "transparent"
                            border.width: 1
                            border.color: miniHover.hovered ? Theme.focusRing : Theme.divider
                        }
                    }
                    IconButton {
                        id: miniClose
                        objectName: "miniClose" // DevHooks: OPENRAVE_STEPS click=miniClose
                        // Also while the pointer is on the button itself: the button takes the hover, and the player's
                        // own hover then reads "left", which would hide the button under the pointer (and flicker).
                        visible: window.playerMode === "mini" && (miniHover.hovered || hovered)
                        anchors { top: parent.top; right: parent.right; margins: 8 }
                        icon.source: "../assets/icons/x.svg" // Phosphor "x"
                        Accessible.name: qsTr("Close player")
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Close: stops playing")
                        onClicked: playerView.film.stop() // nothing open: the small player goes, and mpv lets the stream go
                    }
                }

                // The header's place: see-through over a page's hero or the video, solid over everything else.
                Item {
                    id: overlaySlot
                    z: 2
                    anchors { left: parent.left; right: parent.right; top: parent.top }
                    height: window.headerHeight
                    // Over the full player it comes and goes with the controls; never in full screen.
                    opacity: window.playerMode !== "full" || (playerView.chromeVisible && !window.fullscreen) ? 1 : 0
                    visible: opacity > 0
                    Behavior on opacity { NumberAnimation { duration: Theme.duration } }
                    Rectangle {
                        anchors.fill: parent
                        visible: window.playerMode === "full"
                        gradient: Gradient {
                            GradientStop { position: 0; color: Qt.rgba(0, 0, 0, 0.7) }
                            GradientStop { position: 1; color: "transparent" }
                        }
                    }
                    Rectangle {
                        anchors.fill: parent
                        color: Theme.page
                        opacity: window.playerMode !== "full" && (window.showSettings || !(library?.overHero ?? false)) ? 0.96 : 0
                        Behavior on opacity { NumberAnimation { duration: Theme.duration } }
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

                Item { id: dockSlot; Layout.fillWidth: true; Layout.preferredHeight: window.headerInDock ? window.headerHeight : window.margin }
                Rectangle { visible: window.headerInDock; Layout.fillWidth: true; Layout.preferredHeight: 1; Layout.leftMargin: window.margin; Layout.rightMargin: window.margin; color: Theme.divider }
                // The room (RoomDock.qml), in builds with rooms.
                Loader {
                    id: roomDock
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Layout.rightMargin: window.margin
                    Layout.bottomMargin: window.margin
                    Component.onCompleted: if (Features.rooms) setSource("room/RoomDock.qml", { sidePadding: window.margin })
                    Binding { target: roomDock.item; property: "username"; value: window.username; when: roomDock.item !== null }
                    Binding { target: roomDock.item; property: "open"; value: window.roomOpen; when: roomDock.item !== null }
                    Connections {
                        target: roomDock.item
                        function onNotice(message, isError) { toast.show(message, isError) }
                    }
                }
            }
        }

        // One header, over the stage, or above the room when the room fills the window.
        RowLayout {
            id: header
            parent: window.headerInDock ? dockSlot : overlaySlot
            anchors { fill: parent; leftMargin: window.headerInDock ? window.margin : 2 * window.margin; rightMargin: window.margin }
            spacing: 16

            RowLayout {
                spacing: 10
                Image {
                    source: "../assets/images/logo.svg" // our mark: a circle running on into an alpha
                    sourceSize: Qt.size(28, 28)
                    Accessible.ignored: true // the name next to it says it
                }
                Label {
                    visible: header.width > 900
                    text: "OpenRave"
                    color: Theme.textPrimary
                    font.weight: Font.DemiBold
                    font.pixelSize: 16
                }
            }

            // The library's tabs, search and buttons (LibraryHeader.qml), in builds with the library.
            Loader {
                id: libraryHeader
                active: Features.library
                Layout.fillWidth: true
                Layout.preferredWidth: 0 // just what's left: the header inside chooses what fits there (its level)
                Layout.minimumWidth: 0
                Layout.fillHeight: true
                Component.onCompleted: if (active) setSource("library/LibraryHeader.qml", { app: window })
            }
            Item { visible: !Features.library; Layout.fillWidth: true }

            Label {
                visible: window.p2p?.state === "inRoom" && header.width >= 1200 // the room panel lists them too
                text: qsTr("%n peer(s) connected", "", window.p2p?.peerCount ?? 0)
                color: Theme.gray300
            }

            IconButton {
                large: true
                icon.source: "../assets/icons/gear.svg" // Phosphor "gear" (regular)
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
                objectName: "roomButton" // DevHooks: OPENRAVE_STEPS click=roomButton
                // With the library, the door is in the header's drawer until you're in a room (or its panel is open).
                visible: Features.rooms && (!Features.library || window.p2p?.state === "inRoom" || window.roomOpen)
                large: true
                icon.source: "../assets/icons/door.svg" // Phosphor "door" (regular)
                readonly property int waiting: window.p2p?.requests.length ?? 0
                Accessible.name: waiting > 0 ? qsTr("Room, %n waiting to join", "", waiting) : qsTr("Room")
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Room (%1)").arg(roomShortcut.nativeText)
                checkable: true
                checked: window.roomOpen
                onClicked: window.roomOpen = !window.roomOpen
                Rectangle { // join requests waiting for an answer
                    visible: roomButton.waiting > 0
                    anchors { top: parent.top; right: parent.right }
                    width: Math.max(18, requestCount.implicitWidth + 8)
                    height: 18
                    radius: 9
                    color: Theme.accent
                    Accessible.ignored: true // the button's name says it
                    Label {
                        id: requestCount
                        anchors.centerIn: parent
                        text: roomButton.waiting
                        color: Theme.onAccent
                        font.pixelSize: Theme.fontSmall
                        font.weight: Font.DemiBold
                    }
                }
            }
        }
    }

    // A trailer plays in its own player (window.trailer), outside the room. The film keeps going (in a room it's the
    // room's clock), muted for us alone while the trailer is up.
    Binding { target: window.trailer; property: "webVideo"; value: window.webVideo; when: window.trailer !== null }
    property bool filmWasMuted: false
    Connections {
        target: window.trailer
        function onAboutToShow() { window.filmWasMuted = playerView.film.muted; playerView.film.muted = true }
        function onClosed() { playerView.film.muted = window.filmWasMuted }
    }

    // Short-lived message at the bottom, for errors when the room panel can't be shown.
    Rectangle {
        id: toast
        objectName: "toast" // DevHooks: click=toast (opens its link, if it has one)
        property url link: "" // opened when the note is clicked (a recording's folder); "" for none
        function show(message, isError = true, link = "") {
            toastText.text = message
            toastText.color = isError ? Theme.danger : Theme.textPrimary
            toast.link = link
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
            wrapMode: Text.Wrap
            textFormat: Text.PlainText
        }
        Connections { target: window; function onRoomOpenChanged() { if (window.roomOpen) toast.opacity = 0 } } // it's said there now
        MouseArea {
            anchors.fill: parent
            enabled: toast.link.toString() !== ""
            cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
            onClicked: { Qt.openUrlExternally(toast.link); toast.opacity = 0 }
        }
        Timer { id: toastTimer; interval: 5000; onTriggered: toast.opacity = 0 }
    }
}
