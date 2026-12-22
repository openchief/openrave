import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Controls.impl // IconImage: a tinted SVG icon
import QtQuick.Layouts
import OpenRave

// A titled row of backdrop cards from one TMDB list, scrolled sideways (trackpad, or the arrows on hover).
// Hidden until it has something to show, and when the list fails.
ColumnLayout {
    id: row
    required property string title
    required property string path // e.g. "movie/popular"
    property var query: ({})
    property string mediaType: "" // "" when each result says its own (trending, search)
    property real cardWidth: 300
    property real sidePadding: 48
    property var results: []
    signal open(string mediaType, int tmdbId)

    visible: results.length > 0
    spacing: 12

    Component.onCompleted: TmdbClient.get(path, query, 24, (data) => {
        if (!data || !data.results) return
        results = data.results.filter((r) => row.mediaType !== "" || r.media_type === "movie" || r.media_type === "tv")
    })

    Label {
        Layout.leftMargin: row.sidePadding
        text: row.title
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
            model: row.results
            delegate: MediaCard {
                required property var modelData
                y: 12
                width: row.cardWidth
                item: modelData
                mediaType: row.mediaType !== "" ? row.mediaType : modelData.media_type
                onClicked: row.open(mediaType, modelData.id)
            }

            // One screen of cards at a time.
            function page(direction) {
                const step = width - 2 * row.sidePadding
                const min = originX - leftMargin, max = originX + contentWidth + rightMargin - width
                slide.to = Math.max(min, Math.min(max, contentX + direction * step))
                slide.restart()
            }
            NumberAnimation { id: slide; target: list; property: "contentX"; duration: 450; easing.type: Easing.OutCubic }
        }

        component Arrow: AbstractButton {
            id: arrow
            property bool shown: false
            width: 44
            height: 44
            anchors.verticalCenter: parent.verticalCenter
            hoverEnabled: true
            opacity: shown && enabled ? 1 : 0
            visible: opacity > 0
            Behavior on opacity { NumberAnimation { duration: Theme.duration } }
            z: 2
            background: Rectangle {
                radius: width / 2
                color: arrow.hovered ? Theme.control : Qt.rgba(0, 0, 0, 0.7)
                border.width: 1
                border.color: Theme.gray500
            }
            contentItem: IconImage { source: arrow.icon.source; sourceSize: Qt.size(20, 20); color: Theme.textPrimary }
        }
        Arrow {
            x: 8
            shown: rowHover.hovered
            enabled: !list.atXBeginning
            icon.source: "icons/caret-left.svg" // Phosphor "caret-left"
            Accessible.name: qsTr("Previous")
            onClicked: list.page(-1)
        }
        Arrow {
            x: parent.width - width - 8
            shown: rowHover.hovered
            enabled: !list.atXEnd
            icon.source: "icons/caret-right.svg" // Phosphor "caret-right"
            Accessible.name: qsTr("Next")
            onClicked: list.page(1)
        }
    }
}
