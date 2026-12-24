import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import OpenRave

// A titled row of backdrop cards from one TMDB list, scrolled sideways (trackpad, or the arrows on hover).
// Hidden until it has something to show, and when the list fails. With no path it shows the results it's given, as
// card (Favourites: its channels have cards of their own).
ColumnLayout {
    id: row
    required property string title
    property string path: "" // e.g. "movie/popular"; "" for results given
    property var query: ({})
    property string mediaType: "" // "" when each result says its own (trending, search)
    property real cardWidth: 300
    property real sidePadding: 48
    property var results: []
    property bool loaded: path === "" // its list came back (or failed); results given are there from the start
    // Title, gap and cards: what the row takes once it shows (BrowsePage lays rows out at this before they load).
    readonly property real fullHeight: titleLabel.implicitHeight + spacing + cardWidth * 9 / 16 + 24
    signal open(string mediaType, int tmdbId)

    visible: results.length > 0
    spacing: 12

    property Component card: Component {
        MediaCard {
            required property var modelData
            y: 12
            width: row.cardWidth
            item: modelData
            mediaType: row.mediaType !== "" ? row.mediaType : modelData.media_type
            onClicked: row.open(mediaType, modelData.id)
        }
    }

    Component.onCompleted: if (path !== "") TmdbClient.get(path, query, 24, (data) => {
        row.loaded = true
        if (!data || !data.results) return
        results = data.results.filter((r) => row.mediaType !== "" || r.media_type === "movie" || r.media_type === "tv")
    })

    Label {
        id: titleLabel
        Layout.leftMargin: row.sidePadding
        text: row.title
        textFormat: Text.PlainText
        color: Theme.textPrimary
        font.pixelSize: 20
        font.weight: Font.DemiBold
    }

    Item {
        Layout.fillWidth: true
        Layout.preferredHeight: row.cardWidth * 9 / 16 + 24 // room for a card growing on hover
        HoverHandler { id: rowHover }

        ListView {
            id: list
            anchors.fill: parent
            orientation: ListView.Horizontal
            spacing: 16
            leftMargin: row.sidePadding
            rightMargin: row.sidePadding
            boundsBehavior: Flickable.StopAtBounds
            reuseItems: true // cards scrolled off are reused for those scrolling in, not destroyed and made again
            model: row.results
            delegate: row.card

            // One screen of cards at a time.
            function page(direction) {
                const step = width - 2 * row.sidePadding
                const min = originX - leftMargin, max = originX + contentWidth + rightMargin - width
                slide.to = Math.max(min, Math.min(max, contentX + direction * step))
                slide.restart()
            }
            NumberAnimation { id: slide; target: list; property: "contentX"; duration: 450; easing.type: Easing.OutCubic }
        }

        NavArrow {
            x: 8
            anchors.verticalCenter: parent.verticalCenter
            shown: rowHover.hovered
            enabled: !list.atXBeginning
            icon.source: "../../assets/icons/caret-left.svg" // Phosphor "caret-left"
            Accessible.name: qsTr("Previous")
            onClicked: list.page(-1)
        }
        NavArrow {
            x: parent.width - width - 8
            anchors.verticalCenter: parent.verticalCenter
            shown: rowHover.hovered
            enabled: !list.atXEnd
            icon.source: "../../assets/icons/caret-right.svg" // Phosphor "caret-right"
            Accessible.name: qsTr("Next")
            onClicked: list.page(1)
        }
    }
}
