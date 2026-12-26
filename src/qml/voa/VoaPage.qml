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
    property string profile: "" // the chosen title's quality profile
    property bool monitored: false // and whether VOA grabs and upgrades it by itself
    property bool anime: false // a series numbered straight through (guessed from TMDB, or set)
    Connections { // a series' TMDB data came in (its anime guess), or something was set
        target: Indexers
        function onMonitorChanged() { if (page.selected && page.selected.kind === "tv") page.anime = Indexers.isAnime(page.selected.id) }
    }
    property var found: [] // TMDB's answers to the add field
    property var episodeNames: ({}) // the chosen season's, by number, for file names
    property var scanned: [] // a library folder scan, matched to TMDB: [{ entry, match, sure }]
    property bool scanning: false
    onSeasonChanged: loadSeason()
    function loadSeason() {
        episodeNames = ({})
        if (kind !== "tv" || !selected) return
        const t = selected, s = season
        TmdbClient.get("tv/" + t.id + "/season/" + s, {}, 24, (data) => {
            if (page.selected?.id !== t.id || page.season !== s) return
            const names = {}
            for (const e of data?.episodes ?? []) names[String(e.episode_number)] = e.name
            page.episodeNames = names
        })
    }
    // An existing library: each folder matched to TMDB's first answer; sure when the title and year agree.
    function scan() {
        scanning = true
        const k = kind, entries = Indexers.scan(k), rows = []
        if (entries.length === 0) { scanned = []; return }
        let left = entries.length
        entries.forEach((entry, i) => {
            const query = k === "movie" ? { query: entry.title, year: entry.year || undefined } : { query: entry.title, first_air_date_year: entry.year || undefined }
            TmdbClient.get(k === "movie" ? "search/movie" : "search/tv", query, 24, (data) => {
                const match = data?.results?.[0] ?? null
                const year = match ? Number(page.year(match)) : 0
                rows[i] = { entry: entry, match: match, added: false,
                            sure: !!match && Indexers.sameTitle(page.nameOf(match), entry.title) && (!entry.year || Math.abs(year - entry.year) <= 1) }
                if (--left === 0 && page.kind === k) page.scanned = rows
            })
        })
    }
    function addScanned(i) {
        const r = scanned[i]
        Indexers.linkExisting(kind, String(r.match.id), r.match, r.entry.files)
        const copy = scanned.slice()
        copy[i] = Object.assign({}, r, { added: true })
        scanned = copy
    }

    function year(t) { return (t.release_date || t.first_air_date || "").slice(0, 4) }
    function nameOf(t) { return t.title || t.name || "" }
    function select(t) {
        selected = t
        details = null
        profile = Indexers.profileOf(t.kind, t.id)
        monitored = Indexers.monitored(t.kind, t.id)
        namesField.text = Indexers.otherNames(t.kind, t.id).split("\n").join(", ")
        anime = t.kind === "tv" && Indexers.isAnime(t.id)
        if (t.kind === "tv") Indexers.prepareSeries(t.id)
        TmdbClient.get((t.kind === "movie" ? "movie/" : "tv/") + t.id, { append_to_response: "external_ids,alternative_titles" }, 24, (data) => {
            if (page.selected?.id === t.id && page.selected?.kind === t.kind) { // a var holding a map is a copy: by ID
                page.details = data
                const seasons = (data?.seasons ?? []).filter((s) => s.season_number > 0)
                page.season = seasons.length > 0 ? seasons[0].season_number : 1
                page.loadSeason()
            }
        })
    }
    // Other names it goes by, which count as a match: TMDB's original title and alternative titles.
    function aliases() {
        const alt = details?.alternative_titles
        return [details?.original_title, details?.original_name].concat((alt?.titles ?? alt?.results ?? []).map((a) => a.title))
                   .filter((t) => !!t)
    }
    function allAliases() { // TMDB's, and the user's other names
        return Indexers.otherNames(selected.kind, selected.id).split("\n").filter((n) => n !== "").concat(aliases()) // the user's first
    }
    function searchMovie() {
        Indexers.searchMovie(Number(selected.id), details?.imdb_id ?? details?.external_ids?.imdb_id ?? "", nameOf(selected),
                             Number(year(selected)) || 0, allAliases())
    }
    function searchEpisode(episode) {
        Indexers.searchEpisode(Number(selected.id), details?.external_ids?.tvdb_id ?? 0, nameOf(selected), season, episode, allAliases())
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
                    onClicked: { page.kind = modelData[0]; page.selected = null; page.found = []; addField.text = ""; page.scanning = false }
                }
            }
            Item { Layout.fillWidth: true }
            FlatButton {
                objectName: "voaScan"
                readonly property string folder: page.kind === "movie" ? Indexers.moviesFolder : Indexers.seriesFolder
                visible: folder !== ""
                text: page.kind === "movie" ? qsTr("Find movies in my folder") : qsTr("Find series in my folder")
                onClicked: { page.selected = null; page.scan() }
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
                Label { // what was grabbed, and its import
                    visible: Indexers.imports.length > 0
                    text: qsTr("Activity")
                    color: Theme.textSecondary
                    font.weight: Font.DemiBold
                    Layout.topMargin: 8
                }
                Repeater {
                    model: Indexers.imports.slice(0, 6)
                    delegate: Label {
                        required property var modelData
                        Layout.fillWidth: true
                        objectName: "voaImport:" + modelData.state
                        text: modelData.release + "\n" + ({ downloading: qsTr("Downloading"), importing: qsTr("Importing…"),
                                                            imported: qsTr("In your library"), failed: qsTr("Not imported") })[modelData.state]
                              + (modelData.message ? ": " + modelData.message : "")
                        textFormat: Text.PlainText
                        elide: Text.ElideRight
                        maximumLineCount: 2
                        color: modelData.state === "failed" ? Theme.danger : modelData.state === "imported" ? Theme.accent : Theme.textTertiary
                        font.pixelSize: Theme.fontSmall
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
                RowLayout { // monitored: grabbed and upgraded by itself
                    Layout.fillWidth: true
                    spacing: 12
                    SettingSwitch {
                        objectName: "voaMonitored"
                        text: qsTr("Monitored")
                        checked: page.monitored
                        onToggled: { Indexers.setMonitored(page.selected.kind, page.selected.id, checked); page.monitored = checked }
                    }
                    SettingSwitch {
                        visible: page.kind === "tv"
                        objectName: "voaAnime"
                        text: qsTr("Anime")
                        checked: page.anime
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Numbered straight through (episode 12, not S01E12): searched that way too")
                        onToggled: { Indexers.setAnime(page.selected.id, checked); page.anime = checked }
                    }
                    FlatButton {
                        objectName: "voaSearchMissing"
                        text: qsTr("Search now")
                        enabled: Indexers.configured
                        onClicked: Indexers.searchMissing(page.selected.kind, page.selected.id)
                    }
                    Label {
                        Layout.fillWidth: true
                        text: Indexers.automation
                        color: Theme.textTertiary
                        font.pixelSize: Theme.fontSmall
                        elide: Text.ElideRight
                        textFormat: Text.PlainText
                    }
                }
                UnderlineField { // names releases use that TMDB doesn't know
                    id: namesField
                    objectName: "voaOtherNames"
                    Layout.fillWidth: true
                    placeholderText: qsTr("Other names releases use, comma-separated (e.g. a fansub group's romanized title)")
                    onEditingFinished: Indexers.setOtherNames(page.selected.kind, page.selected.id, text.split(",").map((n) => n.trim()).join("\n"))
                }
                Flow { // its quality profile (Settings → VOA has them)
                    Layout.fillWidth: true
                    spacing: 6
                    Label { text: qsTr("Profile"); color: Theme.textTertiary; height: 32; verticalAlignment: Text.AlignVCenter; rightPadding: 6 }
                    Repeater {
                        model: Indexers.profiles
                        delegate: FlatButton {
                            required property var modelData
                            objectName: "voaProfile:" + modelData.name
                            text: modelData.name
                            accent: page.profile === modelData.name
                            leftPadding: 12
                            rightPadding: 12
                            onClicked: { Indexers.setProfile(page.selected.kind, page.selected.id, modelData.name); page.profile = modelData.name }
                        }
                    }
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
                    context: ({ episodeNames: page.episodeNames, year: page.selected ? Number(page.year(page.selected)) || 0 : 0 })
                }
            }
            // A scan of the library folder: what was found, matched to TMDB; sure matches can be added together
            ColumnLayout {
                visible: page.selected === null && page.scanning
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: 8
                RowLayout {
                    Layout.fillWidth: true
                    Label {
                        Layout.fillWidth: true
                        text: page.scanned.length === 0 ? qsTr("Looking…") : qsTr("Found %1 in your folder").arg(page.scanned.length)
                        color: Theme.textPrimary
                        font.pixelSize: Theme.fontTitle
                        font.weight: Font.DemiBold
                    }
                    FlatButton {
                        objectName: "voaAddSure"
                        text: qsTr("Add the %1 sure matches").arg(page.scanned.filter((r) => r.sure && !r.added).length)
                        accent: true
                        visible: page.scanned.some((r) => r.sure && !r.added)
                        onClicked: page.scanned.forEach((r, i) => { if (r.sure && !r.added) page.addScanned(i) })
                    }
                    FlatButton { text: qsTr("Close"); onClicked: page.scanning = false }
                }
                Label {
                    Layout.fillWidth: true
                    text: qsTr("Matched by name and year on TMDB. Check the ones marked “not sure” before adding them; files stay where they are.")
                    color: Theme.textTertiary
                    font.pixelSize: Theme.fontSmall
                    wrapMode: Text.Wrap
                }
                ListView {
                    id: scanList
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    clip: true
                    spacing: 6
                    model: page.scanned.length
                    ScrollBar.vertical: ScrollBar {}
                    delegate: Rectangle {
                        id: scanRow
                        required property int index
                        readonly property var r: page.scanned[index] ?? ({ entry: {}, match: null })
                        width: scanList.width
                        height: 56
                        radius: Theme.radiusTile
                        color: Theme.surface
                        RowLayout {
                            anchors { fill: parent; leftMargin: 14; rightMargin: 10 }
                            spacing: 12
                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 2
                                Label {
                                    Layout.fillWidth: true
                                    text: scanRow.r.entry.path ? scanRow.r.entry.path.split("/").pop() : ""
                                    textFormat: Text.PlainText
                                    elide: Text.ElideMiddle
                                    color: Theme.textPrimary
                                }
                                Label {
                                    Layout.fillWidth: true
                                    text: !scanRow.r.match ? qsTr("No match on TMDB")
                                        : "→ " + page.nameOf(scanRow.r.match) + (page.year(scanRow.r.match) ? " (" + page.year(scanRow.r.match) + ")" : "")
                                          + (scanRow.r.sure ? "" : "  ·  " + qsTr("not sure"))
                                          + "  ·  " + qsTr("%n file(s)", "", scanRow.r.entry.files?.length ?? 0)
                                    textFormat: Text.PlainText
                                    elide: Text.ElideRight
                                    color: scanRow.r.sure ? Theme.textTertiary : Theme.danger
                                    font.pixelSize: Theme.fontSmall
                                }
                            }
                            FlatButton {
                                objectName: "voaAddScanned:" + scanRow.index
                                text: scanRow.r.added ? qsTr("Added") : qsTr("Add")
                                enabled: !!scanRow.r.match && !scanRow.r.added
                                onClicked: page.addScanned(scanRow.index)
                            }
                        }
                    }
                }
            }
            Item { visible: page.selected === null && !page.scanning; Layout.fillWidth: true }
        }
    }
}
