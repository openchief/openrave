import QtQml
import QtQuick
import OpenRave

// Movies and series from TMDB (build feature "movies"): Discover, Movies and Series, their genres, title pages and
// search, for LibraryView, which makes this only in builds with movies.
QtObject {
    id: pages
    required property Item library // LibraryView

    property var movieGenres: []
    property var tvGenres: []
    function loadGenres() { // TMDB's own lists, kept a week like other TMDB answers
        if (!library.hasKey) return
        const keep = (data) => (data?.genres ?? []).map((g) => ({ id: String(g.id), name: g.name }))
        TmdbClient.get("genre/movie/list", {}, 168, (data) => pages.movieGenres = keep(data))
        TmdbClient.get("genre/tv/list", {}, 168, (data) => pages.tvGenres = keep(data))
    }
    // A genre picked before TMDB's genre names came in: build its rows again, now with the name in them.
    onMovieGenresChanged: if (library.section === "movies" && library.category !== "" && library.searchText.trim() === "") library.reset()
    onTvGenresChanged: if (library.section === "series" && library.category !== "" && library.searchText.trim() === "") library.reset()
    Component.onCompleted: loadGenres()
    readonly property Connections keyChanges: Connections {
        target: pages.library
        function onHasKeyChanged() { pages.loadGenres() }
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

    // The three sections (LibraryView.sections). TMDB genre ids are fixed; the names are ours, so they can be translated.
    readonly property var sections: ({
        discover: { component: browsePage, needsKey: true, props: {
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
        movies: { component: browsePage, needsKey: true, props: {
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
        series: { component: browsePage, needsKey: true, props: {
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
    })

    readonly property Component browsePage: Component {
        BrowsePage { sidePadding: pages.library.sidePadding; onOpen: (type, id) => pages.library.openTitle(type, id) }
    }
    readonly property Component titlePage: Component {
        TitlePage {
            objectName: "titlePage" // DevHooks: OPENRAVE_SCROLL
            sidePadding: pages.library.sidePadding
            onOpen: (type, id) => pages.library.openTitle(type, id)
            onPlayTrailer: (videoId, title, player) => pages.library.playTrailer(videoId, title, player)
            onPlayFile: (file) => pages.library.playFile(file)
            backgroundTrailers: pages.library.backgroundTrailers
            mainBusy: pages.library.mainBusy
            webVideo: pages.library.webVideo
        }
    }
    readonly property Component searchPage: Component {
        SearchPage { sidePadding: pages.library.sidePadding; topInset: pages.library.topInset; onOpen: (type, id) => pages.library.openTitle(type, id) }
    }
    readonly property Component noKeyPage: Component {
        EmptyState {
            readonly property bool hasHero: false
            title: qsTr("Connect to TMDB")
            text: qsTr("Movie and series information comes from TMDB. Add your API key or read access token in Settings to start browsing.")
            action: qsTr("Open Settings")
            onTriggered: pages.library.openSettings()
        }
    }
}
