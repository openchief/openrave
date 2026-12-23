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
    property string section: "discover"
    // The header's category, per section ({ movies: "28", iptv: "news" }): a section keeps its own for this run.
    property var categories: ({})
    function setCategory(id) { const c = Object.assign({}, categories); c[section] = id; categories = c }
    property bool showPlayer: false
    property bool miniClosed: false
    property point miniPos: Qt.point(-1, -1) // where the small player was dragged; (-1, -1) is the bottom right
    // Without the library (Features) the player is the main view.
    readonly property string playerMode: (showPlayer || !Features.library) && !showSettings ? "full" : playerView.loaded && !miniClosed ? "mini" : "hidden"
    readonly property bool headerInDock: mobile && roomOpen // the stage is hidden then

    function openSection(key) {
        showPlayer = false
        showSettings = false
        searchField.clear()
        if (section === key) library.reset() // back to the section's own page, e.g. from a title page
        else section = key
    }
    // Phones, and desktop windows too narrow for a side dock: the room takes the full width.
    readonly property bool mobile: Qt.platform.os === "android" || Qt.platform.os === "ios" || width < 700

    Shortcut {
        id: roomShortcut
        sequence: "Ctrl+B" // Cmd+B on macOS: Qt maps Ctrl to Command there
        enabled: Features.rooms && !approveDialog.visible // nothing moves behind a pending join request
        onActivated: window.roomOpen = !window.roomOpen
    }
    Shortcut {
        sequence: "Esc"
        enabled: !approveDialog.visible && !trailer.visible // the trailer closes itself on Esc
        onActivated: window.back()
    }

    // Esc / Android Back: leave full screen, close the full-width room, Settings, the full player, a title page; only
    // then may Back leave the app.
    function back() {
        if (window.fullscreen) { window.fullscreen = false; return true }
        if (window.mobile && window.roomOpen) { window.roomOpen = false; return true }
        if (window.showSettings) { window.showSettings = false; return true }
        if (window.showPlayer) { window.showPlayer = false; return true }
        if (library.back()) return true
        if (window.roomOpen) { window.roomOpen = false; return true }
        return false
    }
    onClosing: (close) => { if (Qt.platform.os === "android" && window.back()) close.accepted = false }

    // Keyboard users land in the room when it opens, and back on its button when it closes.
    // (Over the full player, its keys come back to it instead: Space, arrows.)
    onRoomOpenChanged: roomOpen ? Qt.callLater(roomPanel.focusInput)
                                : playerMode === "full" ? playerView.forceActiveFocus() : roomButton.forceActiveFocus()
    // Keys go where the eyes are: the full player takes them when it opens (Space, arrows), and the library's page
    // (e.g. the IPTV screen's tiles) gets them back when it closes.
    // Only on leaving the full player: the small one coming or going leaves focus where it is (e.g. the search field).
    property string lastPlayerMode: "hidden"
    onPlayerModeChanged: {
        if (playerMode === "full") playerView.forceActiveFocus()
        else if (lastPlayerMode === "full" && !showSettings && !roomOpen) Qt.callLater(library.focusPage)
        lastPlayerMode = playerMode
    }

    required property url configFile // <OpenRave home>/config.ini, set by main.cpp

    Settings {
        id: settings
        location: window.configFile
        property string username: ""
        property string tmdbKey: "" // only read by the TMDB client; Settings never shows it
        // Here, not in the properties' own bindings: those run before Settings knows its file (location).
        Component.onCompleted: {
            window.backgroundTrailers = window.setting("backgroundTrailers", true)
            window.webVideo = Features.webVideo && window.setting("webVideo", false) // the saved choice stays for a build with it
            window.hooksAllowed = window.setting("hooks", true)
        }
    }
    // On/off settings, kept outside Settings' own properties: its ini file holds them as the text "true"/"false",
    // which Settings doesn't turn back into a bool, so a bool property there snapped back to its default on every
    // start. Read as text or bool once Settings is ready (below), written back on each change.
    function setting(key, fallback) {
        const v = settings.value(key, fallback)
        return v === true || v === "true" ? true : v === false || v === "false" ? false : fallback
    }
    property bool backgroundTrailers: true // title pages play the trailer behind the backdrop
    // Video links and trailers, looked up on a third-party site: off until the user turns them on.
    property bool webVideo: false
    onBackgroundTrailersChanged: settings.setValue("backgroundTrailers", backgroundTrailers)
    onWebVideoChanged: settings.setValue("webVideo", webVideo)
    // Hooks builds only (Features.hooks): tests and agents may control the app. Off, the hooks socket closes (DevHooks.h).
    // Only Settings changes it; no hook can.
    property bool hooksAllowed: true
    onHooksAllowedChanged: settings.setValue("hooks", hooksAllowed)
    Binding { target: TmdbClient; property: "token"; value: settings.tmdbKey }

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
        onJoinRequest: (id, label) => approveDialog.enqueue(id, label)
        // kind: "me" (right bubble), "peer" (left bubble) or "system" (dim centered notice)
        onChatReceived: (from, text) => chatModel.append({ kind: "peer", who: from, body: text })
        onPeerJoined: (label) => chatModel.append({ kind: "system", who: "", body: qsTr("%1 connected").arg(label) })
        onPeerLeft: (label) => chatModel.append({ kind: "system", who: "", body: qsTr("%1 disconnected").arg(label) })
        onErrorOccurred: (message) => {
            roomPanel.error = message
            // Errors show in the room panel; on mobile with Settings open, a toast instead of hiding Settings.
            if (window.mobile && window.showSettings) toast.show(message)
            else window.roomOpen = true
        }
        onStateChanged: {
            if (state !== "idle") return
            chatModel.clear() // left the room
            approveDialog.clearAll() // requests for a room we're no longer in
        }
        onJoinRequestClosed: (id) => approveDialog.drop(id)
    }

    ListModel {
        id: chatModel
        readonly property int limit: 500 // oldest lines go, so a long or flooded room can't grow without end
        onCountChanged: if (count > limit) Qt.callLater(() => { if (count > limit) remove(0, count - limit) })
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
                SplitView.minimumWidth: 240

                LibraryView {
                    id: library
                    objectName: "library" // DevHooks: OPENRAVE_TITLE
                    anchors.fill: parent
                    visible: Features.library && window.playerMode !== "full" && !window.showSettings
                    section: window.section
                    searchText: searchField.text
                    category: window.categories[window.section] ?? ""
                    hasKey: Features.library && settings.tmdbKey !== ""
                    sidePadding: 2 * window.margin
                    topInset: window.headerHeight
                    onOpenSettings: window.showSettings = true
                    onPlayTrailer: (videoId, title, player) => trailer.play(videoId, title, player)
                    onPlayChannel: (channelId, stream) => {
                        playerView.playChannel(channelId, stream)
                        window.showSettings = false
                        window.showPlayer = true
                    }
                    backgroundTrailers: window.backgroundTrailers
                    webVideo: window.webVideo
                }

                SettingsPage {
                    visible: window.showSettings
                    active: window.showSettings
                    anchors { fill: parent; topMargin: overlaySlot.height + 24; leftMargin: 2 * window.margin; rightMargin: 2 * window.margin }
                    username: settings.username
                    hasTmdbKey: settings.tmdbKey !== ""
                    onSaved: (name, key) => {
                        settings.username = name
                        if (key !== "") settings.tmdbKey = key
                        window.showSettings = false
                    }
                    onTmdbKeyRemoved: settings.tmdbKey = ""
                    backgroundTrailers: window.backgroundTrailers
                    onBackgroundTrailersToggled: (on) => window.backgroundTrailers = on
                    hooksAllowed: window.hooksAllowed
                    onHooksAllowedToggled: (on) => window.hooksAllowed = on
                    webVideo: window.webVideo
                    onWebVideoToggled: (on) => window.webVideo = on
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
                        bridge: p2p
                        webVideo: window.webVideo
                        fullscreen: window.fullscreen
                        roomOpen: window.roomOpen
                        onToggleFullscreen: window.fullscreen = !window.fullscreen
                        onToggleRoom: window.roomOpen = !window.roomOpen
                        onLeave: window.showPlayer = false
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
                        opacity: window.playerMode !== "full" && (window.showSettings || !library.overHero) ? 0.96 : 0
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
                RoomPanel {
                    id: roomPanel
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Layout.rightMargin: window.margin
                    Layout.bottomMargin: window.margin
                    bridge: p2p
                    messages: chatModel
                    sidePadding: window.margin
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

            // The library's sections, those in this build (not while the player is full size: just its own buttons).
            Row {
                visible: Features.library && !window.headerInDock && window.playerMode !== "full"
                Layout.leftMargin: 12
                spacing: 4
                Repeater {
                    model: [["discover", qsTr("Discover")], ["movies", qsTr("Movies")], ["series", qsTr("Series")],
                            ["iptv", qsTr("IPTV")], ["available", qsTr("Available")], ["requests", qsTr("Requests")]]
                           .filter(s => Features[s[0]] ?? true) // iptv/available/requests are build features
                           .concat(Extensions.list.filter((e) => e.enabled && e.error === "" && e.ui.section !== "")
                                                  .map((e) => ["ext:" + e.id, e.ui.sectionTitle])) // UI extensions' tabs
                    delegate: AbstractButton {
                        id: tab
                        required property var modelData
                        // Still this section while searching IPTV: there the search narrows the list in place.
                        readonly property bool current: window.section === modelData[0] && window.playerMode !== "full"
                                                        && !window.showSettings && (searchField.text.trim() === "" || modelData[0] === "iptv")
                        text: modelData[1]
                        hoverEnabled: true
                        topPadding: 8
                        bottomPadding: 8
                        leftPadding: 14
                        rightPadding: 14
                        Accessible.role: Accessible.PageTab
                        Accessible.selected: current
                        background: Rectangle {
                            radius: Theme.radiusButton
                            color: tab.current ? Theme.control : tab.hovered ? Qt.rgba(1, 1, 1, 0.08) : "transparent"
                            Behavior on color { ColorAnimation { duration: Theme.duration } }
                        }
                        contentItem: Label {
                            text: tab.text
                            color: tab.current || tab.hovered ? Theme.textPrimary : Theme.gray300
                            font.weight: Font.DemiBold
                        }
                        onClicked: window.openSection(modelData[0])
                    }
                }
            }

            Item { Layout.fillWidth: true }

            Label {
                visible: p2p.state === "inRoom"
                text: qsTr("%n peer(s) connected", "", p2p.peerCount)
                color: Theme.gray300
            }

            // The category, on sections that have them (LibraryView.categoryChoices): genres on Movies and Series, iptv-org's
            // categories on IPTV. A pill showing the choice; the menu lists them all.
            AbstractButton {
                id: categoryButton
                readonly property var choices: library.categoryChoices
                readonly property string current: window.categories[window.section] ?? ""
                visible: Features.library && !window.headerInDock && window.playerMode !== "full" && choices.length > 0
                hoverEnabled: true
                leftPadding: 14
                rightPadding: 10
                topPadding: 8
                bottomPadding: 8
                text: choices.find((c) => c.id === current)?.name ?? qsTr("All categories")
                Accessible.name: qsTr("Category: %1").arg(text)
                background: Rectangle {
                    radius: height / 2
                    // Mostly see-through (78%) even when a category is picked: the header stays light over the hero.
                    color: categoryButton.current !== "" ? Qt.rgba(Theme.control.r, Theme.control.g, Theme.control.b, 0.22)
                         : categoryButton.hovered || categoryMenu.visible ? Qt.rgba(1, 1, 1, 0.08) : "transparent"
                    border.width: 1
                    border.color: Theme.divider
                }
                contentItem: RowLayout {
                    spacing: 6
                    Label {
                        text: categoryButton.text
                        color: categoryButton.current !== "" || categoryButton.hovered ? Theme.textPrimary : Theme.gray300
                        font.weight: Font.DemiBold
                        elide: Text.ElideRight
                        Layout.maximumWidth: 180
                    }
                    IconImage {
                        source: "../assets/icons/caret-right.svg"
                        sourceSize: Qt.size(14, 14)
                        rotation: 90
                        color: Theme.gray300
                    }
                }
                onClicked: categoryMenu.visible ? categoryMenu.close() : categoryMenu.open()

                Popup {
                    id: categoryMenu
                    y: parent.height + 8
                    x: parent.width - width
                    width: 240
                    height: Math.min(list.contentHeight + 12, window.height * 0.6)
                    padding: 6
                    background: Rectangle { color: Theme.surface; radius: Theme.radiusTile; border.width: 1; border.color: Theme.divider }
                    contentItem: ListView {
                        id: list
                        clip: true
                        boundsBehavior: Flickable.StopAtBounds
                        ScrollBar.vertical: ScrollBar {}
                        model: [{ id: "", name: qsTr("All categories") }].concat(categoryButton.choices)
                        delegate: ItemDelegate {
                            id: choice
                            required property var modelData
                            width: ListView.view.width
                            leftPadding: 12
                            rightPadding: 12
                            contentItem: RowLayout {
                                spacing: 10
                                IconImage {
                                    source: "../assets/icons/check.svg"
                                    sourceSize: Qt.size(16, 16)
                                    color: Theme.accent
                                    opacity: choice.modelData.id === categoryButton.current ? 1 : 0
                                }
                                Label {
                                    Layout.fillWidth: true
                                    text: choice.modelData.name
                                    color: Theme.textPrimary
                                    elide: Text.ElideRight
                                }
                            }
                            background: Rectangle { radius: Theme.radiusButton; color: choice.hovered ? Theme.controlHover : "transparent" }
                            onClicked: {
                                window.setCategory(choice.modelData.id)
                                window.showPlayer = false
                                window.showSettings = false
                                categoryMenu.close()
                            }
                        }
                    }
                }
            }

            UnderlineField {
                id: searchField
                objectName: "searchField" // DevHooks: OPENRAVE_STEPS click=searchField, type=...
                visible: Features.library && !window.headerInDock && window.playerMode !== "full"
                // Typing stays here; ↓ or Enter goes down to the page (e.g. the IPTV results, to move with the arrows).
                Keys.onDownPressed: library.focusPage()
                Keys.onReturnPressed: library.focusPage()
                Keys.onEnterPressed: library.focusPage()
                Layout.preferredWidth: 240
                Layout.minimumWidth: 120
                Layout.fillWidth: false
                leftPadding: 28
                placeholderText: window.section === "movies" ? qsTr("Search movies")
                               : window.section === "series" ? qsTr("Search series")
                               : window.section === "iptv" ? qsTr("Search channels or countries")
                               : qsTr("Search movies and series")
                Accessible.name: qsTr("Search")
                onTextEdited: { window.showPlayer = false; window.showSettings = false }
                IconImage {
                    anchors.verticalCenter: parent.verticalCenter
                    source: "../assets/icons/magnifying-glass.svg" // Phosphor "magnifying-glass"
                    sourceSize: Qt.size(18, 18)
                    color: Theme.gray300
                }
            }

            IconButton { // Favourites: what's been starred (FavoritesPage)
                objectName: "favoritesButton" // DevHooks: OPENRAVE_STEPS click=favoritesButton
                visible: Features.library
                large: true
                icon.source: checked ? "../assets/icons/star-fill.svg" : "../assets/icons/star.svg" // Phosphor "star"
                Accessible.name: qsTr("Favourites")
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Favourites")
                checkable: true
                checked: window.section === "favorites" && window.playerMode !== "full" && !window.showSettings
                onClicked: window.openSection("favorites")
            }

            IconButton {
                visible: Features.library // without it the player is always the main view
                large: true
                icon.source: "../assets/icons/monitor-play.svg" // Phosphor "monitor-play": the theatre
                Accessible.name: qsTr("Player")
                ToolTip.visible: hovered
                ToolTip.text: window.playerMode === "full" ? qsTr("Back to the library") : qsTr("Player")
                checkable: true
                checked: window.playerMode === "full"
                onClicked: {
                    window.showSettings = false
                    window.miniClosed = false
                    window.showPlayer = window.playerMode !== "full"
                }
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
                visible: Features.rooms
                large: true
                icon.source: "../assets/icons/door.svg" // Phosphor "door" (regular)
                Accessible.name: qsTr("Room")
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Room (%1)").arg(roomShortcut.nativeText)
                checkable: true
                checked: window.roomOpen
                onClicked: window.roomOpen = !window.roomOpen
            }
        }
    }

    // A trailer plays in its own player, outside the room. The film keeps going (in a room it's the room's clock),
    // muted for us alone while the trailer is up.
    TrailerPlayer {
        id: trailer
        objectName: "trailer" // DevHooks: OPENRAVE_TRAILER
        property bool filmWasMuted: false
        onAboutToShow: { filmWasMuted = playerView.film.muted; playerView.film.muted = true }
        onClosed: playerView.film.muted = filmWasMuted
    }

    // Join requests wait in a queue: the dialog never changes under the user's click, and the
    // buttons answer the request that was shown.
    ThemedDialog {
        id: approveDialog
        objectName: "approveDialog" // DevHooks: the hooks' state
        property var queue: [] // [{ id, label }], waiting to be shown
        property var current: null // the request on screen: fixed while the dialog is up, even as it fades out
        width: Math.min(400, window.width - 32)
        closePolicy: Popup.NoAutoClose // an answer is required; the sidecar times out unanswered requests
        title: qsTr("Someone wants to join")

        function enqueue(id, label) {
            if (enqueueCheck(id)) return
            queue = queue.concat([{ id: id, label: label }])
            if (!visible) open()
        }
        // Answered elsewhere or withdrawn: forget it, and if it's on screen, move on.
        function drop(id) {
            queue = queue.filter((r) => r.id !== id)
            if (current !== null && current.id === id) close()
        }
        // Only while fully open, so a fast second click can't land on the next request.
        function answer(allow) {
            if (!opened || current === null) return
            p2p.approve(current.id, allow)
            close()
        }
        function clearAll() {
            queue = []
            close()
        }
        function enqueueCheck(id) { return queue.some((r) => r.id === id) || (current !== null && current.id === id) }
        onAboutToShow: {
            current = queue[0]
            queue = queue.slice(1)
        }
        onOpened: declineButton.forceActiveFocus() // the safe default for Enter/Space
        onClosed: {
            current = null
            if (queue.length > 0) open() // show the next one once this one has faded out
        }

        ColumnLayout {
            anchors.fill: parent
            spacing: 24

            Label {
                Layout.fillWidth: true
                text: approveDialog.current === null ? ""
                      : (p2p.inviteAll
                         ? qsTr("Someone calling themselves %1 wants to join. The name is their own claim: check the key with them if unsure. Everyone in the room gets this request; whoever allows it first lets them in.")
                         : qsTr("Someone calling themselves %1 wants to join. The name is their own claim: check the key with them if unsure. Only you, the host, get this request.")).arg(approveDialog.current.label)
                color: Theme.textSecondary
                wrapMode: Text.Wrap
                textFormat: Text.PlainText
            }
            Label {
                Layout.fillWidth: true
                // A longer fingerprint than the 6 characters in the label, to tell lookalike names apart.
                text: approveDialog.current === null ? "" : qsTr("Key %1").arg(approveDialog.current.id.slice(0, 12))
                color: Theme.textTertiary
                font.pixelSize: Theme.fontSmall
                textFormat: Text.PlainText
            }
            Label {
                visible: approveDialog.queue.length > 0
                text: qsTr("%n more waiting", "", approveDialog.queue.length)
                color: Theme.textTertiary
                font.pixelSize: Theme.fontSmall
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 12
                FlatButton {
                    id: declineButton
                    objectName: "declineButton" // DevHooks: click=declineButton
                    Layout.fillWidth: true
                    enabled: approveDialog.opened
                    text: qsTr("Decline")
                    onClicked: approveDialog.answer(false)
                }
                FlatButton {
                    objectName: "allowButton" // DevHooks: click=allowButton
                    Layout.fillWidth: true
                    accent: true
                    enabled: approveDialog.opened
                    text: qsTr("Allow")
                    onClicked: approveDialog.answer(true)
                }
            }
        }
    }

    // Short-lived message at the bottom, for errors when the room panel can't be shown.
    Rectangle {
        id: toast
        function show(message) {
            toastText.text = message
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
            color: Theme.danger
            wrapMode: Text.Wrap
            textFormat: Text.PlainText
        }
        Timer { id: toastTimer; interval: 5000; onTriggered: toast.opacity = 0 }
    }
}
