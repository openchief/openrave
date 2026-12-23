import QtQuick
import QtQuick.Controls.Basic
import OpenRave

// The media library (idea.md §7b): Discover, Movies, Series, IPTV (coming next), Available and Requests, search, and
// title pages on top.
// Pages scroll under the window's header; it stays see-through while a page's hero is at the top.
Item {
    id: library
    required property string section // discover | movies | series | iptv | available | requests
    property string searchText: ""
    property bool hasKey: false
    property real sidePadding: 48
    property real topInset: 72 // the header's height
    signal openSettings()
    signal playTrailer(string videoId, string title, var player)
    signal playStream(string url, string referrer, string userAgent, string title) // an IPTV channel (IptvPage)
    property bool backgroundTrailers: true // Settings: trailers behind title pages' backdrops
    property bool webVideo: false // Settings: video links and trailers at all

    readonly property bool overHero: stack.currentItem !== null && stack.currentItem.hasHero === true
                                     && stack.currentItem.contentY - stack.currentItem.originY < 40
    readonly property bool canGoBack: stack.depth > 1

    function openTitle(mediaType, tmdbId) {
        stack.push(titlePage, { mediaType: mediaType, tmdbId: tmdbId })
    }
    function back() {
        if (stack.depth <= 1) return false
        stack.pop()
        return true
    }
    // The section's page, or search results while there's a search.
    function reset() {
        if (section.startsWith("ext:")) { // a UI extension's tab: its own page, no TMDB key needed
            const ext = Extensions.list.find((e) => "ext:" + e.id === section)
            stack.clear()
            if (ext && ext.enabled && ext.error === "" && ext.ui.section !== "")
                stack.push(extensionPage, { ext: ext })
            else
                stack.push(messagePage, { title: qsTr("This extension is off"), text: qsTr("Turn it on in Settings to see its page.") })
            return
        }
        if (!hasKey && !sections[section].noKey) { stack.clear(); stack.push(noKeyPage); return }
        const text = searchText.trim()
        if (text !== "") { stack.clear(); stack.push(searchPage, { query: text }); return }
        const page = sections[section]
        stack.clear()
        stack.push(page.component, page.props)
    }
    onSectionChanged: reset()
    Connections { // an extension's tab that's open when it's turned off or changes
        target: Extensions
        function onChanged() { if (library.section.startsWith("ext:")) library.reset() }
    }
    onHasKeyChanged: reset()
    onSearchTextChanged: searchDelay.restart()
    Component.onCompleted: reset()
    Timer { id: searchDelay; interval: 400; onTriggered: library.reset() } // search once typing pauses

    // TMDB genre ids are fixed; the names are ours, so they can be translated.
    readonly property var sections: ({
        discover: { component: browsePage, props: {
            hero: { path: "trending/all/week", mediaType: "", rankLabel: qsTr("in trending this week") },
            rows: [
                { title: qsTr("Trending today"), path: "trending/all/day" },
                { title: qsTr("Popular movies"), path: "movie/popular", mediaType: "movie" },
                { title: qsTr("Popular series"), path: "tv/popular", mediaType: "tv" },
                { title: qsTr("Coming soon"), path: "movie/upcoming", mediaType: "movie" },
                { title: qsTr("Top rated movies"), path: "movie/top_rated", mediaType: "movie" },
                { title: qsTr("Top rated series"), path: "tv/top_rated", mediaType: "tv" },
                { title: qsTr("On the air this week"), path: "tv/on_the_air", mediaType: "tv" },
            ] } },
        movies: { component: browsePage, props: {
            hero: { path: "movie/popular", mediaType: "movie", rankLabel: qsTr("in popular movies") },
            rows: [
                { title: qsTr("In cinemas"), path: "movie/now_playing", mediaType: "movie" },
                { title: qsTr("Coming soon"), path: "movie/upcoming", mediaType: "movie" },
                { title: qsTr("Top rated"), path: "movie/top_rated", mediaType: "movie" },
            ].concat([[28, qsTr("Action")], [35, qsTr("Comedy")], [18, qsTr("Drama")], [878, qsTr("Science fiction")],
                      [53, qsTr("Thriller")], [27, qsTr("Horror")], [10749, qsTr("Romance")], [16, qsTr("Animation")],
                      [99, qsTr("Documentary")]].map(([id, title]) => ({
                title: title, path: "discover/movie", mediaType: "movie",
                query: { with_genres: id, sort_by: "popularity.desc" } }))) } },
        series: { component: browsePage, props: {
            hero: { path: "tv/popular", mediaType: "tv", rankLabel: qsTr("in popular series") },
            rows: [
                { title: qsTr("On the air this week"), path: "tv/on_the_air", mediaType: "tv" },
                { title: qsTr("Top rated"), path: "tv/top_rated", mediaType: "tv" },
                { title: qsTr("Anime"), path: "discover/tv", mediaType: "tv",
                  query: { with_genres: 16, with_original_language: "ja", sort_by: "popularity.desc" } },
            ].concat([[18, qsTr("Drama")], [35, qsTr("Comedy")], [80, qsTr("Crime")], [10765, qsTr("Sci-fi and fantasy")],
                      [10759, qsTr("Action and adventure")], [9648, qsTr("Mystery")], [99, qsTr("Documentary")]].map(([id, title]) => ({
                title: title, path: "discover/tv", mediaType: "tv",
                query: { with_genres: id, sort_by: "popularity.desc" } }))) } },
        iptv: { component: iptvPage, noKey: true, props: {} }, // not TMDB: shown with or without a key
        available: { component: messagePage, props: {
            title: qsTr("Nothing available yet"),
            text: qsTr("Movies and episodes you link to files on this computer show up here, ready to play or watch together.") } },
        requests: { component: messagePage, props: {
            title: qsTr("No requests yet"),
            text: qsTr("Your watchlist and what people in your room ask to watch show up here.") } },
    })

    StackView {
        id: stack
        anchors.fill: parent
        // Cross-fades: pages here aren't a path you walk sideways.
        pushEnter: Transition { NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Theme.duration } }
        pushExit: Transition { NumberAnimation { property: "opacity"; from: 1; to: 0; duration: Theme.duration } }
        popEnter: Transition { NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Theme.duration } }
        popExit: Transition { NumberAnimation { property: "opacity"; from: 1; to: 0; duration: Theme.duration } }
    }

    Component {
        id: browsePage
        BrowsePage { sidePadding: library.sidePadding; onOpen: (type, id) => library.openTitle(type, id) }
    }
    Component {
        id: titlePage
        TitlePage {
            objectName: "titlePage" // DevHooks: OPENRAVE_SCROLL
            sidePadding: library.sidePadding
            onOpen: (type, id) => library.openTitle(type, id)
            onPlayTrailer: (videoId, title, player) => library.playTrailer(videoId, title, player)
            backgroundTrailers: library.backgroundTrailers
            webVideo: library.webVideo
        }
    }
    Component {
        id: searchPage
        SearchPage { sidePadding: library.sidePadding; topInset: library.topInset; onOpen: (type, id) => library.openTitle(type, id) }
    }
    Component {
        id: extensionPage
        Item {
            readonly property bool hasHero: false
            required property var ext
            ExtensionLoader {
                anchors { fill: parent; topMargin: library.topInset; leftMargin: library.sidePadding; rightMargin: library.sidePadding }
                ext: parent.ext
                file: parent.ext.ui.section
            }
        }
    }
    Component {
        id: iptvPage
        IptvPage {
            sidePadding: library.sidePadding
            topInset: library.topInset
            onPlayStream: (stream, title) => library.playStream(stream.url, stream.referrer, stream.userAgent, title)
        }
    }
    Component {
        id: messagePage
        EmptyState { readonly property bool hasHero: false }
    }
    Component {
        id: noKeyPage
        EmptyState {
            readonly property bool hasHero: false
            title: qsTr("Connect to TMDB")
            text: qsTr("Movie and series information comes from TMDB. Add your API key or read access token in Settings to start browsing.")
            action: qsTr("Open Settings")
            onTriggered: library.openSettings()
        }
    }

    // Back from a title page (Esc does the same, at any scroll).
    IconButton {
        // Only near the top of the page: further down it would sit on the content under the header.
        opacity: library.canGoBack && library.overHero ? 1 : 0
        visible: opacity > 0
        Behavior on opacity { NumberAnimation { duration: Theme.duration } }
        x: library.sidePadding
        y: library.topInset + 8
        large: true
        icon.source: "../../assets/icons/arrow-left.svg" // Phosphor "arrow-left"
        Accessible.name: qsTr("Back")
        ToolTip.visible: hovered
        ToolTip.text: qsTr("Back (Esc)")
        onClicked: library.back()
    }
}
