import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import OpenRave

// Discover, Movies and Series: a hero of the list's top titles, then rows of cards, scrolling under the header.
// A list, so a row (its TMDB request and its cards' pictures) is made only as it comes near the screen.
ListView {
    id: page
    required property var hero // { path, query, mediaType, rankLabel }: mediaType "" when results carry their own
    required property var rows // [{ title, path, query, mediaType }]
    property real sidePadding: 48
    property string error: ""
    // A row has shown up. Until then the footer would sit right under the hero.
    property bool rowShown: false
    property var heroItems: [] // the hero's titles (the header's ids can't be reached from here: it's a Component)
    readonly property bool hasHero: true // the header stays see-through over it
    signal open(string mediaType, int tmdbId)

    boundsBehavior: Flickable.StopAtBounds
    ScrollBar.vertical: ScrollBar {}
    spacing: 36
    cacheBuffer: height // the next screen's rows are ready before they scroll in
    model: rows

    // Six cards across a wide window, fewer and bigger on a narrow one.
    readonly property real cardWidth: Math.max(220, (width - 2 * sidePadding - 5 * 16) / 6)

    Component.onCompleted: TmdbClient.get(hero.path, hero.query ?? {}, 24, (data, error) => {
        if (!data || !data.results) { page.error = error; return }
        page.heroItems = data.results
            .map((r) => Object.assign({ media_type: page.hero.mediaType }, r))
            .filter((r) => r.backdrop_path && (r.media_type === "movie" || r.media_type === "tv"))
            .slice(0, 6)
    })

    // The hero arrives after the list is laid out, and a ListView keeps its first row in place when the header grows:
    // until someone scrolls, stay at the very top instead.
    property bool scrolled: false
    onMovementStarted: scrolled = true
    header: ColumnLayout {
        width: page.width
        spacing: 0
        onHeightChanged: if (!page.scrolled) page.positionViewAtBeginning()
        HeroCarousel {
            id: heroView
            items: page.heroItems
            Layout.fillWidth: true
            Layout.preferredHeight: Math.max(460, Math.min(page.height * 0.82, page.width * 0.56))
            Layout.bottomMargin: page.spacing
            visible: items.length > 0
            sidePadding: page.sidePadding
            rankLabel: page.hero.rankLabel ?? ""
            onOpen: (type, id) => page.open(type, id)
        }
        EmptyState {
            visible: page.error !== "" && heroView.items.length === 0
            Layout.fillWidth: true
            Layout.preferredHeight: page.height
            title: qsTr("Couldn't reach TMDB")
            text: page.error
        }
    }

    delegate: MediaRow {
        required property var modelData
        width: ListView.view.width
        // Its full height from the start, so the list can lay rows out before their lists arrive; none if its list
        // came back empty or failed.
        height: loaded && results.length === 0 ? 0 : fullHeight
        title: modelData.title
        path: modelData.path
        query: modelData.query ?? {}
        mediaType: modelData.mediaType ?? ""
        cardWidth: page.cardWidth
        sidePadding: page.sidePadding
        onOpen: (type, id) => page.open(type, id)
        onVisibleChanged: if (visible) page.rowShown = true
    }

    footer: TmdbAttribution {
        visible: page.rowShown
        x: page.sidePadding
        width: page.width - 2 * page.sidePadding
        height: visible ? implicitHeight + 32 : 0 // the bottom margin
    }
}
