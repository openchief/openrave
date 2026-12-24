import QtQuick
import QtQuick.Controls.Basic
import OpenRave

// The media library (idea.md §7b): Discover, Movies, Series, IPTV (coming next), Available and Requests, search, and
// title pages on top.
// Pages scroll under the window's header; it stays see-through while a page's hero is at the top.
Item {
    id: library
    required property string section // discover | movies | series | iptv | available | requests | favorites
    property string searchText: "" // the header's search: what it searches follows the section (reset)
    property string category: "" // the header's category for this section: a TMDB genre id, or an iptv-org category
    // The categories the header offers here: [{ id, name }] (ids as text); none on sections without them.
    readonly property var categoryChoices: section === "movies" ? movieGenres : section === "series" ? tvGenres
                                         : section === "iptv" ? IptvClient.categories : []
    property var movieGenres: []
    property var tvGenres: []
    function loadGenres() { // TMDB's own lists, kept a week like other TMDB answers
        if (!hasKey) return
        const keep = (data) => (data?.genres ?? []).map((g) => ({ id: String(g.id), name: g.name }))
        TmdbClient.get("genre/movie/list", {}, 168, (data) => library.movieGenres = keep(data))
        TmdbClient.get("genre/tv/list", {}, 168, (data) => library.tvGenres = keep(data))
    }
    // A genre's rows on Movies or Series (the header's category): the tab's usual rows, all in that genre.
    function genrePage(mediaType, id) {
        const name = (mediaType === "movie" ? movieGenres : tvGenres).find((g) => g.id === id)?.name ?? ""
        const lower = name.toLowerCase()
        const today = Qt.formatDate(new Date(), "yyyy-MM-dd")
        const later = Qt.formatDate(new Date(Date.now() + 7 * 86400000), "yyyy-MM-dd")
        const path = "discover/" + mediaType
        const q = (more) => Object.assign({ with_genres: id }, more)
        const rows = mediaType === "movie" ? [
            { title: qsTr("Popular %1").arg(lower), path: path, mediaType: mediaType, query: q({ sort_by: "popularity.desc" }) },
            { title: qsTr("Top rated %1").arg(lower), path: path, mediaType: mediaType, query: q({ sort_by: "vote_average.desc", "vote_count.gte": 300 }) },
            { title: qsTr("New %1").arg(lower), path: path, mediaType: mediaType, query: q({ sort_by: "primary_release_date.desc", "primary_release_date.lte": today, "vote_count.gte": 20 }) },
            { title: qsTr("Coming soon: %1").arg(lower), path: path, mediaType: mediaType, query: q({ sort_by: "popularity.desc", "primary_release_date.gte": today }) },
        ] : [
            { title: qsTr("Popular %1").arg(lower), path: path, mediaType: mediaType, query: q({ sort_by: "popularity.desc" }) },
            { title: qsTr("Top rated %1").arg(lower), path: path, mediaType: mediaType, query: q({ sort_by: "vote_average.desc", "vote_count.gte": 200 }) },
            { title: qsTr("New %1").arg(lower), path: path, mediaType: mediaType, query: q({ sort_by: "first_air_date.desc", "first_air_date.lte": today, "vote_count.gte": 10 }) },
            { title: qsTr("On the air: %1").arg(lower), path: path, mediaType: mediaType, query: q({ sort_by: "popularity.desc", "air_date.gte": today, "air_date.lte": later }) },
        ]
        return { component: browsePage, props: {
            hero: { path: path, mediaType: mediaType, query: q({ sort_by: "popularity.desc" }),
                    rankLabel: mediaType === "movie" ? qsTr("in popular %1 movies").arg(lower) : qsTr("in popular %1 series").arg(lower) },
            rows: rows } }
    }
    property bool hasKey: false
    property real sidePadding: 48
    property real topInset: 72 // the header's height
    signal openSettings()
    signal playTrailer(string videoId, string title, var player)
    signal playChannel(string channelId, int stream) // an IPTV channel (IptvPage)
    signal playFile(url file) // a file on this computer (Available's recordings)
    property bool backgroundTrailers: true // Settings: trailers behind title pages' backdrops
    property bool mainBusy: false // see TitlePage.mainBusy
    property bool webVideo: false // Settings: video links and trailers at all

    readonly property bool overHero: stack.currentItem !== null && stack.currentItem.hasHero === true
                                     && stack.currentItem.contentY - stack.currentItem.originY < 40
    readonly property bool canGoBack: stack.depth > 1

    function openTitle(mediaType, tmdbId) {
        stack.push(titlePage, { mediaType: mediaType, tmdbId: tmdbId })
    }
    function focusPage() { // the window, as the player closes; the header search's ↓ or Enter
        const page = stack.currentItem
        if (!page) return
        if (page.focusResults) page.focusResults() // IPTV: its search results while searching
        else page.forceActiveFocus()
    }
    function back() {
        if (stack.depth <= 1) return false
        stack.pop()
        return true
    }
    // The section's page, or search results while there's a search.
    function reset() {
        appliedSearch = searchText.trim()
        if (section.startsWith("ext:")) { // a UI extension's tab: its own page, no TMDB key needed
            const ext = Extensions.list.find((e) => "ext:" + e.id === section)
            stack.clear()
            if (ext && ext.enabled && ext.error === "" && ext.ui.section !== "")
                stack.push(extensionPage, { ext: ext })
            else
                stack.push(messagePage, { title: qsTr("This extension is off"), text: qsTr("Turn it on in Settings to see its page.") })
            return
        }
        if (section === "iptv") { // the TV screen takes the header's search and category itself (IptvScreen)
            if (!(stack.currentItem && stack.currentItem.channelList === true)) { stack.clear(); stack.push(iptvPage) }
            return
        }
        if (!hasKey && !sections[section].noKey) { stack.clear(); stack.push(noKeyPage); return }
        const mediaType = section === "movies" ? "movie" : section === "series" ? "tv" : ""
        const text = searchText.trim()
        if (text !== "") { // Movies and Series search just their own kind, in the category; elsewhere both
            stack.clear()
            stack.push(searchPage, { query: text, mediaType: mediaType, genre: mediaType !== "" ? Number(category) || 0 : 0 })
            return
        }
        stack.clear()
        if (mediaType !== "" && category !== "") {
            const page = genrePage(mediaType, category)
            stack.push(page.component, page.props)
        } else if (sections[section].component === browsePage) {
            // Discover, Movies and Series stay made once seen: coming back is instant, at the same scroll, instead of
            // rebuilding every row and asking TMDB again. Pushed as an instance, so the stack doesn't destroy it.
            if (!keptPages[section])
                keptPages[section] = browsePage.createObject(library, sections[section].props)
            stack.push(keptPages[section])
        } else {
            stack.push(sections[section].component, sections[section].props)
        }
    }
    property var keptPages: ({}) // section -> its browse page, kept between visits (reset)
    // Under a long stretch of the full player (Main.qml): let every page and its pictures go; come back to the
    // section's page, rebuilt. A title page you had open isn't kept through a whole film.
    property bool unloaded: false
    function unload() {
        dropKeptPages()
        unloaded = true
    }
    function reload() {
        if (!unloaded) return
        unloaded = false
        reset()
    }
    function dropKeptPages() {
        stack.clear() // off the stack first: an instance pushed there is the stack's to show, not to destroy
        for (const key in keptPages)
            keptPages[key].destroy()
        keptPages = {}
    }
    // Section, category and search can change together (a tab clears the search): one reset for all of them.
    onSectionChanged: Qt.callLater(reset)
    Connections { // an extension's tab that's open when it's turned off or changes
        target: Extensions
        function onChanged() { if (library.section.startsWith("ext:")) library.reset() }
    }
    onHasKeyChanged: { dropKeptPages(); Qt.callLater(reset); loadGenres() } // made with the old key's answers
    onCategoryChanged: Qt.callLater(reset)
    // A genre picked before TMDB's genre names came in: build its rows again, now with the name in them.
    onMovieGenresChanged: if (section === "movies" && category !== "" && searchText.trim() === "") reset()
    onTvGenresChanged: if (section === "series" && category !== "" && searchText.trim() === "") reset()
    onSearchTextChanged: searchDelay.restart()
    Component.onCompleted: { reset(); loadGenres() }
    // Search once typing pauses, and only if the search itself changed (not a tab's clearing, nor a trailing space).
    property string appliedSearch: ""
    Timer { id: searchDelay; interval: 400; onTriggered: if (library.searchText.trim() !== library.appliedSearch) library.reset() }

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
        favorites: { component: favoritesPage, noKey: true, props: {} }, // the header's star: saved, so no key needed
        available: { component: availablePage, noKey: true, props: {} }, // what's on this computer: no TMDB needed
        downloads: { component: messagePage, noKey: true, props: { // not TMDB: shown with or without a key
            title: qsTr("No downloads yet"),
            text: qsTr("Torrents you add will show here with their progress. The download client is coming.") } },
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
        id: availablePage
        AvailablePage { sidePadding: library.sidePadding; onPlayFile: (file) => library.playFile(file) }
    }
    Component {
        id: favoritesPage
        FavoritesPage {
            sidePadding: library.sidePadding
            onOpen: (type, id) => library.openTitle(type, id)
            onPlayChannel: (channelId) => library.playChannel(channelId, IptvClient.bestStream(channelId))
        }
    }
    Component {
        id: titlePage
        TitlePage {
            objectName: "titlePage" // DevHooks: OPENRAVE_SCROLL
            sidePadding: library.sidePadding
            onOpen: (type, id) => library.openTitle(type, id)
            onPlayTrailer: (videoId, title, player) => library.playTrailer(videoId, title, player)
            backgroundTrailers: library.backgroundTrailers
            mainBusy: library.mainBusy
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
        IptvScreen {
            sidePadding: library.sidePadding
            topInset: library.topInset
            search: library.searchText
            category: library.category
            onPlayChannel: (channelId, stream) => library.playChannel(channelId, stream)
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
