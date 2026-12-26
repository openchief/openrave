import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import OpenRave

// VOA's section (build feature "voa", Indexers.h): your movies and series, added from TMDB, each searched on your
// Prowlarr's indexers: a movie, a series' episode, or a whole season as packs. LibraryView loads this by name.
Item {
    id: page
    objectName: "voaPage"
    readonly property bool hasHero: false
    property real sidePadding: 48
    property real topInset: 0
    property string kind: "movie" // the tab: "movie" or "tv"
    property var selected: null // the title chosen on the left
    property var details: null // its TMDB details (seasons, external IDs)
    property int season: 1
    property var found: [] // TMDB's answers to the add field

    function year(t) { return (t.release_date || t.first_air_date || "").slice(0, 4) }
    function nameOf(t) { return t.title || t.name || "" }
    function select(t) {
        selected = t
        details = null
        TmdbClient.get((t.kind === "movie" ? "movie/" : "tv/") + t.id, { append_to_response: "external_ids,alternative_titles" }, 24, (data) => {
            if (page.selected?.id === t.id && page.selected?.kind === t.kind) { // a var holding a map is a copy: by ID
                page.details = data
                const seasons = (data?.seasons ?? []).filter((s) => s.season_number > 0)
                page.season = seasons.length > 0 ? seasons[0].season_number : 1
            }
        })
    }
    // Other names it goes by, which count as a match: TMDB's original title and alternative titles.
    function aliases() {
        const alt = details?.alternative_titles
        return [details?.original_title, details?.original_name].concat((alt?.titles ?? alt?.results ?? []).map((a) => a.title))
                   .filter((t) => !!t)
    }
    function searchMovie() {
        Indexers.searchMovie(Number(selected.id), details?.imdb_id ?? details?.external_ids?.imdb_id ?? "", nameOf(selected),
                             Number(year(selected)) || 0, aliases())
    }
    function searchEpisode(episode) {
        Indexers.searchEpisode(Number(selected.id), details?.external_ids?.tvdb_id ?? 0, nameOf(selected), season, episode, aliases())
    }
    Timer { // TMDB, once typing pauses
        id: findDelay
        interval: 400
        onTriggered: {
            const text = addField.text.trim()
            if (text === "") { page.found = []; return }
            TmdbClient.get(page.kind === "movie" ? "search/movie" : "search/tv", { query: text }, 24, (data) => {
                if (addField.text.trim() === text) page.found = (data?.results ?? []).slice(0, 8)
            })
        }
    }

    ColumnLayout {
        anchors { fill: parent; topMargin: page.topInset + 24; leftMargin: page.sidePadding; rightMargin: page.sidePadding; bottomMargin: 24 }
        spacing: 16

        RowLayout {
            spacing: 16
            Label { text: qsTr("VOA"); color: Theme.textPrimary; font.pixelSize: Theme.fontTitle; font.weight: Font.DemiBold }
            Repeater {
                model: [["movie", qsTr("Movies")], ["tv", qsTr("Series")]]
                delegate: FlatButton {
                    required property var modelData
                    objectName: "voaTab:" + modelData[0]
                    text: modelData[1]
                    accent: page.kind === modelData[0]
                    onClicked: { page.kind = modelData[0]; page.selected = null; page.found = []; addField.text = "" }
                }
            }
        }

        Label {
            Layout.fillWidth: true
            visible: text !== ""
            text: !Indexers.configured ? qsTr("Connect your Prowlarr in Settings → VOA to search its indexers.") : Indexers.problem
            color: Theme.danger
            wrapMode: Text.Wrap
            textFormat: Text.PlainText
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 24

            // Your titles, and adding one
            ColumnLayout {
                Layout.preferredWidth: 320
                Layout.maximumWidth: 320
                Layout.fillHeight: true
                spacing: 8
                UnderlineField {
                    id: addField
                    objectName: "voaAddField"
                    Layout.fillWidth: true
                    placeholderText: page.kind === "movie" ? qsTr("Add a movie") : qsTr("Add a series")
                    onTextChanged: findDelay.restart()
                }
                Repeater { // what TMDB found for the add field
                    model: page.found
                    delegate: ItemDelegate {
                        required property var modelData
                        Layout.fillWidth: true
                        objectName: "voaFound:" + modelData.id
                        contentItem: Label {
                            text: page.nameOf(modelData) + (page.year(modelData) ? " (" + page.year(modelData) + ")" : "")
                            textFormat: Text.PlainText
                            elide: Text.ElideRight
                            color: Theme.textPrimary
                        }
                        background: Rectangle { color: parent.hovered ? Theme.controlHover : Theme.surface; radius: Theme.radiusButton }
                        onClicked: {
                            Indexers.add(page.kind, String(modelData.id), modelData)
                            addField.text = ""
                            page.found = []
                        }
                    }
                }
                ListView {
                    id: titles
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    clip: true
                    spacing: 4
                    model: Indexers.titles.filter((t) => t.kind === page.kind)
                    ScrollBar.vertical: ScrollBar {}
                    delegate: ItemDelegate {
                        id: titleRow
                        required property var modelData
                        width: titles.width
                        objectName: "voaTitle:" + modelData.id
                        readonly property bool current: page.selected !== null && page.selected.id === modelData.id
                        contentItem: RowLayout {
                            Label {
                                Layout.fillWidth: true
                                text: page.nameOf(titleRow.modelData) + (page.year(titleRow.modelData) ? " (" + page.year(titleRow.modelData) + ")" : "")
                                textFormat: Text.PlainText
                                elide: Text.ElideRight
                                color: Theme.textPrimary
                                font.weight: titleRow.current ? Font.DemiBold : Font.Normal
                            }
                            IconButton {
                                objectName: "voaRemove:" + titleRow.modelData.id
                                icon.source: "../../assets/icons/x.svg"
                                Accessible.name: qsTr("Remove from VOA")
                                ToolTip.visible: hovered
                                ToolTip.text: Accessible.name
                                onClicked: {
                                    if (titleRow.current) page.selected = null
                                    Indexers.remove(titleRow.modelData.kind, titleRow.modelData.id)
                                }
                            }
                        }
                        background: Rectangle { color: titleRow.current ? Theme.control : titleRow.hovered ? Theme.surface : "transparent"; radius: Theme.radiusButton }
                        onClicked: page.select(modelData)
                    }
                }
                Label {
                    Layout.fillWidth: true
                    visible: titles.count === 0 && page.found.length === 0
                    text: page.kind === "movie" ? qsTr("No movies yet. Add one above.") : qsTr("No series yet. Add one above.")
                    color: Theme.textTertiary
                    wrapMode: Text.Wrap
                }
            }

            // The chosen title: what to search, and the releases
            ColumnLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: 12
                visible: page.selected !== null

                Label {
                    Layout.fillWidth: true
                    text: page.selected ? page.nameOf(page.selected) + (page.year(page.selected) ? " (" + page.year(page.selected) + ")" : "") : ""
                    textFormat: Text.PlainText
                    elide: Text.ElideRight
                    color: Theme.textPrimary
                    font.pixelSize: Theme.fontTitle
                    font.weight: Font.DemiBold
                }
                FlatButton {
                    visible: page.kind === "movie"
                    objectName: "voaSearchMovie"
                    text: qsTr("Search indexers")
                    accent: true
                    enabled: Indexers.configured && page.details !== null
                    onClicked: page.searchMovie()
                }
                // A series: a season, then its pack or one of its episodes
                Flow {
                    visible: page.kind === "tv"
                    Layout.fillWidth: true
                    spacing: 6
                    Repeater {
                        model: (page.details?.seasons ?? []).filter((s) => s.season_number > 0)
                        delegate: FlatButton {
                            required property var modelData
                            objectName: "voaSeason:" + modelData.season_number
                            text: qsTr("Season %1").arg(modelData.season_number)
                            accent: page.season === modelData.season_number
                            onClicked: page.season = modelData.season_number
                        }
                    }
                }
                Flow {
                    visible: page.kind === "tv" && page.details !== null
                    Layout.fillWidth: true
                    spacing: 6
                    FlatButton {
                        objectName: "voaSearchSeason"
                        text: qsTr("Whole season")
                        accent: true
                        enabled: Indexers.configured
                        onClicked: page.searchEpisode(-1)
                    }
                    Repeater {
                        model: (page.details?.seasons ?? []).find((s) => s.season_number === page.season)?.episode_count ?? 0
                        delegate: FlatButton {
                            required property int index
                            objectName: "voaSearchEpisode:" + (index + 1)
                            text: qsTr("E%1").arg(index + 1)
                            leftPadding: 12
                            rightPadding: 12
                            enabled: Indexers.configured
                            onClicked: page.searchEpisode(index + 1)
                        }
                    }
                }
                ReleaseList {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                }
            }
            Item { visible: page.selected === null; Layout.fillWidth: true }
        }
    }
}
