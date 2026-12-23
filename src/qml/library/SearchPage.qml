import QtQuick
import QtQuick.Controls.Basic
import OpenRave

// Movies and series matching the search, as a grid of cards.
GridView {
    id: page
    required property string query
    property real sidePadding: 48
    property real topInset: 72 // below the header
    property var results: []
    property bool loading: true
    property string error: ""
    readonly property bool hasHero: false
    signal open(string mediaType, int tmdbId)

    readonly property int columns: Math.max(1, Math.floor((width - 2 * sidePadding + 16) / 296))
    cellWidth: (width - 2 * sidePadding) / columns
    cellHeight: (cellWidth - 16) * 9 / 16 + 16
    leftMargin: sidePadding
    rightMargin: sidePadding
    topMargin: topInset
    bottomMargin: 24
    boundsBehavior: Flickable.StopAtBounds
    ScrollBar.vertical: ScrollBar {}
    model: results

    // Movies or Series search just their kind ("movie" or "tv"); "" searches both. genre: a TMDB genre id to keep, 0 for
    // any (TMDB's search can't filter by genre, so its results are narrowed here).
    property string mediaType: ""
    property int genre: 0
    Component.onCompleted: TmdbClient.get(mediaType ? "search/" + mediaType : "search/multi", { query: query, include_adult: "false" }, 24, (data, error) => {
        page.loading = false
        if (!data) { page.error = error; return }
        page.results = (data.results ?? [])
            .map((r) => page.mediaType ? Object.assign({ media_type: page.mediaType }, r) : r) // typed searches leave it out
            .filter((r) => (r.media_type === "movie" || r.media_type === "tv") && (!page.genre || (r.genre_ids ?? []).includes(page.genre)))
    })

    header: Item {
        width: page.width - 2 * page.sidePadding
        height: 72
        Label {
            anchors.verticalCenter: parent.verticalCenter
            text: qsTr("Results for “%1”").arg(page.query)
            color: Theme.textPrimary
            font.pixelSize: Theme.fontTitle
            font.weight: Font.DemiBold
            textFormat: Text.PlainText
        }
    }

    footer: TmdbAttribution {
        width: page.width - 2 * page.sidePadding
        height: 56
    }

    delegate: Item {
        required property var modelData
        width: page.cellWidth
        height: page.cellHeight
        MediaCard {
            anchors { fill: parent; rightMargin: 16; bottomMargin: 16 }
            item: modelData
            mediaType: modelData.media_type
            onClicked: page.open(mediaType, modelData.id)
        }
    }

    EmptyState {
        parent: page // over the view, not inside its scrolling content
        anchors.fill: parent
        visible: !page.loading && page.results.length === 0
        title: page.error !== "" ? qsTr("Couldn't search TMDB") : qsTr("Nothing found")
        text: page.error !== "" ? page.error : qsTr("Try another title, or check the spelling.")
    }
}
