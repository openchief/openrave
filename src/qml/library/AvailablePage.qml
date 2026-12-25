import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Controls.impl // IconImage
import QtQuick.Layouts
import OpenRave

// Available (build feature "available"): what's on this computer, ready to play. Movies and series linked to files
// (MediaLinks, from their title pages) and the player's recordings (Recordings), laid out as Favourites is: a hero of
// the latest, then rows.
Flickable {
    id: page
    property real sidePadding: 48
    // Linked titles, in builds that have title pages to open (one linked by a fuller build stays, just not shown).
    readonly property var linked: Features.movies ? MediaLinks.titles : []
    readonly property var heroItems: linked.filter((t) => !t.missing && !!t.backdrop_path).slice(0, 6)
        .concat(Recordings.items.slice(0, 6).map((r) => ({
            media_type: "recording", id: r.file, name: r.title, picture: r.picture, url: r.url, meta: page.facts(r) })))
        .slice(0, 8)
    readonly property bool hasHero: heroItems.length > 0 // the header stays see-through over it
    readonly property real cardWidth: Math.max(220, (width - 2 * sidePadding - 5 * 16) / 6)
    signal playFile(url file)
    signal open(string mediaType, int tmdbId)

    contentHeight: column.implicitHeight
    boundsBehavior: Flickable.StopAtBounds
    ScrollBar.vertical: ScrollBar {}
    Component.onCompleted: Recordings.reload() // anything recorded or deleted elsewhere since

    function length(seconds) {
        const s = Math.round(seconds), h = Math.floor(s / 3600), m = Math.floor(s % 3600 / 60)
        return (h > 0 ? h + ":" + String(m).padStart(2, "0") : m) + ":" + String(s % 60).padStart(2, "0")
    }
    function size(bytes) { return bytes >= 1e9 ? (bytes / 1e9).toFixed(1) + " GB" : Math.max(1, Math.round(bytes / 1e6)) + " MB" }
    function sourceName(source) { return source === "live" ? qsTr("Live TV") : source === "stream" ? qsTr("Stream link") : qsTr("File") }
    function facts(r) {
        return [sourceName(r.source), Qt.formatDateTime(new Date(r.date), "d MMM yyyy, HH:mm"),
                r.duration > 0 ? length(r.duration) : ""].filter((s) => s !== "").join("  ·  ")
    }

    ColumnLayout {
        id: column
        width: page.width
        spacing: 36

        HeroCarousel {
            visible: items.length > 0
            Layout.fillWidth: true
            Layout.preferredHeight: Math.max(460, Math.min(page.height * 0.82, page.width * 0.56))
            sidePadding: page.sidePadding
            items: page.heroItems
            onPlayFile: (file) => page.playFile(file)
            onOpen: (type, id) => page.open(type, id)
        }

        EmptyState {
            visible: Recordings.items.length === 0 && page.linked.length === 0
            Layout.fillWidth: true
            Layout.preferredHeight: page.height
            title: qsTr("Nothing available yet")
            text: Features.movies ? qsTr("Link a movie or series to its file with the link button on its page, or record what plays with the ⏺ button in the player (or R).")
                                  : qsTr("Record what plays with the ⏺ button in the player (or R): recordings show up here, ready to play.")
        }

        MediaRow {
            Layout.fillWidth: true
            title: qsTr("Movies")
            mediaType: "movie"
            results: page.linked.filter((t) => t.media_type === "movie")
            cardWidth: page.cardWidth
            sidePadding: page.sidePadding
            onOpen: (type, id) => page.open(type, id)
        }
        MediaRow {
            Layout.fillWidth: true
            title: qsTr("Series")
            mediaType: "tv"
            results: page.linked.filter((t) => t.media_type === "tv")
            cardWidth: page.cardWidth
            sidePadding: page.sidePadding
            onOpen: (type, id) => page.open(type, id)
        }

        // One row per source, newest first.
        Repeater {
            model: [["live", qsTr("Live TV")], ["stream", qsTr("Stream links")], ["file", qsTr("Files")]]
            delegate: ColumnLayout {
                id: row
                required property var modelData
                readonly property var items: Recordings.items.filter((r) => r.source === modelData[0])
                visible: items.length > 0
                Layout.fillWidth: true
                spacing: 12

                Label {
                    Layout.leftMargin: page.sidePadding
                    text: row.modelData[1]
                    color: Theme.textPrimary
                    font.pixelSize: 20
                    font.weight: Font.DemiBold
                }
                ListView {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 300 * 9 / 16 + 64
                    orientation: ListView.Horizontal
                    spacing: 16
                    leftMargin: page.sidePadding
                    rightMargin: page.sidePadding
                    boundsBehavior: Flickable.StopAtBounds
                    model: row.items
                    delegate: AbstractButton {
                        id: card
                        required property var modelData
                        objectName: "recordingCard" // DevHooks: click=recordingCard (the first one: plays it)
                        width: 300
                        height: ListView.view.height
                        hoverEnabled: true
                        Accessible.name: qsTr("Play %1").arg(modelData.title)
                        onClicked: page.playFile(modelData.url)

                        Rectangle {
                            id: tile
                            width: parent.width
                            height: width * 9 / 16
                            radius: Theme.radiusTile
                            color: Theme.surface
                            clip: true // a recording's picture is square-cornered: keep it inside
                            Image {
                                anchors.fill: parent
                                source: card.modelData.picture
                                sourceSize.width: 600
                                fillMode: Image.PreserveAspectCrop
                                asynchronous: true
                            }
                            IconImage { // no picture: a record mark
                                visible: card.modelData.picture === ""
                                anchors.centerIn: parent
                                source: "../../assets/icons/record.svg"
                                sourceSize: Qt.size(40, 40)
                                color: Theme.gray500
                            }
                            Rectangle { // hover ring
                                anchors.fill: parent
                                radius: Theme.radiusTile
                                color: "transparent"
                                border.width: 2
                                border.color: Theme.focusRing
                                opacity: card.hovered || card.visualFocus ? 1 : 0
                            }
                            Row { // on hover: show in folder, delete (asks first)
                                anchors { top: parent.top; right: parent.right; margins: 8 }
                                spacing: 6
                                visible: card.hovered
                                BarButton {
                                    icon.source: "../../assets/icons/folder-open.svg"
                                    tip: qsTr("Show in folder")
                                    onClicked: Qt.openUrlExternally(Recordings.folder)
                                }
                                BarButton {
                                    objectName: "deleteRecording"
                                    icon.source: "../../assets/icons/trash.svg"
                                    icon.color: Theme.danger
                                    tip: qsTr("Delete")
                                    onClicked: confirm.ask(card.modelData)
                                }
                            }
                        }
                        ColumnLayout {
                            anchors { left: parent.left; right: parent.right; top: tile.bottom; topMargin: 8 }
                            spacing: 2
                            Label {
                                Layout.fillWidth: true
                                text: card.modelData.title
                                color: Theme.textPrimary
                                font.weight: Font.DemiBold
                                elide: Text.ElideRight
                                textFormat: Text.PlainText
                            }
                            Label {
                                Layout.fillWidth: true
                                text: [Qt.formatDateTime(new Date(card.modelData.date), "d MMM, HH:mm"),
                                       card.modelData.duration > 0 ? page.length(card.modelData.duration) : "",
                                       page.size(card.modelData.size)].filter((s) => s !== "").join(" · ")
                                color: Theme.gray300
                                font.pixelSize: Theme.fontSmall
                                elide: Text.ElideRight
                            }
                        }
                    }
                }
            }
        }

        Item { Layout.preferredHeight: 32 }
    }

    // Deleting can't be undone: asked first, naming what goes (the title only in the plain-text body).
    ThemedDialog {
        id: confirm
        property var recording: null
        function ask(r) { recording = r; open() }
        width: 400
        title: qsTr("Delete this recording?")
        closePolicy: Popup.CloseOnEscape
        onOpened: cancelDelete.forceActiveFocus() // the safe default for Enter/Space
        ColumnLayout {
            anchors.fill: parent
            spacing: 24
            Label {
                Layout.fillWidth: true
                text: confirm.recording ? qsTr("“%1” is deleted from this computer.").arg(confirm.recording.title) : ""
                color: Theme.textSecondary
                wrapMode: Text.Wrap
                textFormat: Text.PlainText
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 12
                FlatButton { id: cancelDelete; Layout.fillWidth: true; text: qsTr("Cancel"); onClicked: confirm.close() }
                FlatButton {
                    objectName: "confirmDelete"
                    Layout.fillWidth: true
                    accent: true
                    text: qsTr("Delete")
                    onClicked: { Recordings.remove(confirm.recording.file); confirm.close() }
                }
            }
        }
    }
}
