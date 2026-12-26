import QtQuick
import QtQuick.Controls.Basic
import OpenRave

// The library (idea.md §7b, build feature "library"): its sections' pages, search results, and title pages on top.
// Each section is a build feature of its own; one that's off has no file here to load (MoviesPages.qml, IptvPages.qml,
// AvailablePage.qml). Main.qml loads this only in builds with the library.
// Pages scroll under the window's header; it stays see-through while a page's hero is at the top.
Item {
    id: library
    objectName: "library" // DevHooks: OPENRAVE_TITLE
    required property var app // the window (Main.qml)
    property string section: app.section // discover | movies | series | iptv | available | requests | favorites
    property string searchText: app.search // the header's search: what it searches follows the section (reset)
    property string category: app.categories[app.section] ?? "" // a TMDB genre id, or an iptv-org category
    // The categories the header offers here: [{ id, name }] (ids as text); none on sections without them.
    readonly property var categoryChoices: section === "movies" ? movies?.movieGenres ?? [] : section === "series" ? movies?.tvGenres ?? []
                                         : section === "iptv" ? iptv?.categories ?? [] : []
    property bool hasKey: app.hasTmdbKey
    property real sidePadding: 2 * app.margin
    property real topInset: app.headerHeight
    signal openSettings()
    signal playTrailer(string videoId, string title, var player)
    signal playChannel(string channelId, int stream) // an IPTV channel (IptvScreen, Favourites)
    signal playFile(url file) // a file on this computer (Available's recordings)
    onOpenSettings: app.showSettings = true
    onPlayTrailer: (videoId, title, player) => app.playTrailer(videoId, title, player)
    onPlayChannel: (channelId, stream) => app.playChannel(channelId, stream)
    onPlayFile: (file) => app.playFile(file)
    property bool backgroundTrailers: app.backgroundTrailers // Settings: trailers behind title pages' backdrops
    property bool mainBusy: app.mainBusy // see TitlePage.mainBusy
    property bool webVideo: app.webVideo // Settings: video links and trailers at all

    // The sections' own pages, made once: null in a build without that section.
    readonly property QtObject movies: Features.movies ? Qt.createComponent("MoviesPages.qml").createObject(library, { library: library }) : null
    readonly property QtObject iptv: Features.iptv ? Qt.createComponent("../iptv/IptvPages.qml").createObject(library, { library: library }) : null

    readonly property bool overHero: stack.currentItem !== null && stack.currentItem.hasHero === true
                                     && stack.currentItem.contentY - stack.currentItem.originY < 40
    readonly property bool canGoBack: stack.depth > 1

    function openTitle(mediaType, tmdbId) {
        if (movies) stack.push(movies.titlePage, { mediaType: mediaType, tmdbId: tmdbId })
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
            if (iptv && !(stack.currentItem && stack.currentItem.channelList === true)) { stack.clear(); stack.push(iptv.page) }
            return
        }
        const page = sections[section]
        if (!page) { stack.clear(); return } // not in this build
        if (!hasKey && page.needsKey) { stack.clear(); stack.push(movies.noKeyPage); return }
        const mediaType = section === "movies" ? "movie" : section === "series" ? "tv" : ""
        const text = searchText.trim()
        if (text !== "" && movies) { // Movies and Series search just their own kind, in the category; elsewhere both
            stack.clear()
            stack.push(movies.searchPage, { query: text, mediaType: mediaType, genre: mediaType !== "" ? Number(category) || 0 : 0 })
            return
        }
        stack.clear()
        if (mediaType !== "" && category !== "") {
            const genre = movies.genrePage(mediaType, category)
            stack.push(genre.component, genre.props)
        } else if (movies && page.component === movies.browsePage) {
            // Discover, Movies and Series stay made once seen: coming back is instant, at the same scroll, instead of
            // rebuilding every row and asking TMDB again. Pushed as an instance, so the stack doesn't destroy it.
            if (!keptPages[section])
                keptPages[section] = movies.browsePage.createObject(library, page.props)
            stack.push(keptPages[section])
        } else {
            const shown = stack.push(page.component, page.props)
            if (section === "available") { // a file from Available plays here; a linked title opens its page
                shown.playFile.connect(library.playFile)
                shown.open.connect(library.openTitle)
            }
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
        target: Features.extensions ? Extensions : null
        function onChanged() { if (library.section.startsWith("ext:")) library.reset() }
    }
    onHasKeyChanged: { dropKeptPages(); Qt.callLater(reset) } // made with the old key's answers
    onCategoryChanged: Qt.callLater(reset)
    onSearchTextChanged: searchDelay.restart()
    Component.onCompleted: reset()
    // Search once typing pauses, and only if the search itself changed (not a tab's clearing, nor a trailing space).
    property string appliedSearch: ""
    Timer { id: searchDelay; interval: 400; onTriggered: if (library.searchText.trim() !== library.appliedSearch) library.reset() }

    // Each section in this build: its page, and whether it needs a TMDB key. Movies brings Discover, Movies and Series.
    readonly property var sections: Object.assign({
        favorites: { component: favoritesPage, props: {} }, // the header's star: saved, so no key needed
        requests: { component: messagePage, needsKey: Features.movies, props: {
            title: qsTr("No requests yet"),
            text: qsTr("Your watchlist and what people in your room ask to watch show up here.") } },
    }, Features.downloads ? { downloads: { component: Qt.createComponent("../downloads/DownloadsPage.qml"),
                                           props: { sidePadding: sidePadding, topInset: topInset } } } : {},
       Features.voa ? { voa: { component: Qt.createComponent("../voa/VoaPage.qml"),
                               props: { sidePadding: sidePadding, topInset: topInset } } } : {},
       Features.available ? { available: { component: Qt.createComponent("AvailablePage.qml"), props: { sidePadding: sidePadding } } } : {},
       movies ? movies.sections : {})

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
        id: favoritesPage
        FavoritesPage {
            sidePadding: library.sidePadding
            onOpen: (type, id) => library.openTitle(type, id)
            onPlayChannel: (channelId) => library.playChannel(channelId, IptvClient.bestStream(channelId)) // only with IPTV
        }
    }
    Component {
        id: extensionPage
        Item {
            readonly property bool hasHero: false
            required property var ext
            Loader { // ExtensionLoader.qml: only builds with extensions have it, and only they have these tabs
                anchors { fill: parent; topMargin: library.topInset; leftMargin: library.sidePadding; rightMargin: library.sidePadding }
                Component.onCompleted: setSource("../extensions/ExtensionLoader.qml", { ext: parent.ext, file: parent.ext.ui.section })
            }
        }
    }
    Component {
        id: messagePage
        EmptyState { readonly property bool hasHero: false }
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
