import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import OpenRave

// Discover, Movies and Series: a hero of the list's top titles, then rows of cards, scrolling under the header.
Flickable {
    id: page
    required property var hero // { path, query, mediaType, rankLabel }: mediaType "" when results carry their own
    required property var rows // [{ title, path, query, mediaType }]
    property real sidePadding: 48
    property string error: ""
    // A row has shown up. Until then the rows take no height, so the footer would sit right under the hero.
    property bool rowShown: false
    readonly property bool hasHero: true // the header stays see-through over it
    signal open(string mediaType, int tmdbId)

    contentHeight: column.implicitHeight
    boundsBehavior: Flickable.StopAtBounds
    ScrollBar.vertical: ScrollBar {}

    // Six cards across a wide window, fewer and bigger on a narrow one.
    readonly property real cardWidth: Math.max(220, (width - 2 * sidePadding - 5 * 16) / 6)

    Component.onCompleted: TmdbClient.get(hero.path, hero.query ?? {}, 24, (data, error) => {
        if (!data || !data.results) { page.error = error; return }
        heroView.items = data.results
            .map((r) => Object.assign({ media_type: page.hero.mediaType }, r))
            .filter((r) => r.backdrop_path && (r.media_type === "movie" || r.media_type === "tv"))
            .slice(0, 6)
    })

    ColumnLayout {
        id: column
        width: page.width
        spacing: 36

        HeroCarousel {
            id: heroView
            Layout.fillWidth: true
            Layout.preferredHeight: Math.max(460, Math.min(page.height * 0.82, page.width * 0.56))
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

        Repeater {
            model: page.rows
            delegate: MediaRow {
                required property var modelData
                Layout.fillWidth: true
                title: modelData.title
                path: modelData.path
                query: modelData.query ?? {}
                mediaType: modelData.mediaType ?? ""
                cardWidth: page.cardWidth
                sidePadding: page.sidePadding
                onOpen: (type, id) => page.open(type, id)
                onVisibleChanged: if (visible) page.rowShown = true
            }
        }

        TmdbAttribution {
            visible: page.rowShown
            Layout.fillWidth: true
            Layout.leftMargin: page.sidePadding
            Layout.rightMargin: page.sidePadding
            Layout.bottomMargin: 32
        }
    }
}
