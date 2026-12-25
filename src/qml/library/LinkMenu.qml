import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import QtQuick.Dialogs
import OpenRave

// Files on this computer linked to a title (build feature "available", MediaLinks.h). The title page loads this by
// name for its Play button, its link icon and its episodes, so builds without Available don't hold it.
Item {
    id: links
    required property Item page // the TitlePage
    readonly property var files: MediaLinks.revision >= 0 ? MediaLinks.files(page.mediaType, page.tmdbId) : []
    readonly property var present: files.filter((f) => !f.missing)
    // What Play opens: a series' episode last played, if it's still here, else its first linked one; a movie's only
    // copy. null when a movie has several (Play asks which) or nothing is here.
    readonly property var next: {
        if (page.mediaType !== "tv") return present.length === 1 ? present[0] : null
        const last = MediaLinks.revision >= 0 ? MediaLinks.lastPlayed(page.tmdbId) : {}
        return present.find((f) => f.season === last.season && f.episode === last.episode) ?? present[0] ?? null
    }
    property string message: "" // what the last link did, shown under the buttons

    function episodeName(f) { return qsTr("S%1 E%2").arg(f.season).arg(f.episode) }
    function episodeFile(season, episode) { return files.find((f) => f.season === season && f.episode === episode) ?? null }
    function info() { return page.details } // kept with the link, as a favourite keeps it (FavoritesData::entry)

    function playFile(f) {
        if (page.mediaType === "tv") MediaLinks.played(page.tmdbId, f.season, f.episode)
        page.playFile(f.url)
    }
    // The big button: the next file, or (a movie with several copies) a choice of them.
    function play(anchor) {
        if (next) playFile(next)
        else if (present.length > 1) choose(anchor, present.map((f) => ({ text: f.name, run: () => playFile(f) })))
    }
    // Every file gone (moved or deleted): link it again.
    function find() { page.mediaType === "tv" ? folderDialog.open() : pickFile(-1, -1, files[0]?.id ?? -1) }

    // A file for this title; for a series, this episode (-1: read from the file name). replace: a link it takes over.
    function pickFile(season, episode, replace) {
        fileDialog.season = season
        fileDialog.episode = episode
        fileDialog.replace = replace ?? -1
        fileDialog.open()
    }
    function reveal(f) { Qt.openUrlExternally(f.url.toString().replace(/\/[^\/]*$/, "")) } // its folder

    // The link icon: what's linked, and what can be done with it.
    function openMenu(anchor) {
        const list = []
        if (page.mediaType === "tv") {
            if (files.length > 0) list.push({ text: files.length === 1 ? qsTr("1 episode linked") : qsTr("%1 episodes linked").arg(files.length), header: true })
            list.push({ text: qsTr("Link a folder…"), run: () => folderDialog.open() })
            list.push({ text: qsTr("Link an episode file…"), run: () => pickFile(-1, -1) })
            if (present.length > 0) list.push({ text: qsTr("Show in folder"), run: () => reveal(present[0]) })
            if (files.length > 0) list.push({ text: qsTr("Unlink all"), run: () => files.forEach((f) => MediaLinks.unlink(f.id)) })
        } else {
            for (const f of files) list.push({ text: f.missing ? qsTr("%1 (missing)").arg(f.name) : f.name, header: true })
            if (files.length === 1) list.push({ text: qsTr("Change file…"), run: () => pickFile(-1, -1, files[0].id) })
            list.push({ text: files.length > 0 ? qsTr("Add another file…") : qsTr("Link a file…"), run: () => pickFile(-1, -1) })
            if (present.length > 0) list.push({ text: qsTr("Show in folder"), run: () => reveal(present[0]) })
            for (const f of files) list.push({ text: files.length === 1 ? qsTr("Unlink") : qsTr("Unlink %1").arg(f.name), run: () => MediaLinks.unlink(f.id) })
        }
        choose(anchor, list)
    }
    // An episode's link button.
    function openEpisodeMenu(anchor, season, episode) {
        const f = episodeFile(season, episode)
        if (!f) { pickFile(season, episode); return }
        choose(anchor, [
            { text: f.missing ? qsTr("%1 (missing)").arg(f.name) : f.name, header: true },
            ...(f.missing ? [] : [{ text: qsTr("Play"), run: () => playFile(f) }]),
            { text: qsTr("Change file…"), run: () => pickFile(season, episode, f.id) },
            ...(f.missing ? [] : [{ text: qsTr("Show in folder"), run: () => reveal(f) }]),
            { text: qsTr("Unlink"), run: () => MediaLinks.unlink(f.id) }
        ])
    }

    function choose(anchor, list) {
        menu.parent = anchor
        menu.choices = list
        menu.open()
    }

    FileDialog {
        id: fileDialog
        property int season: -1
        property int episode: -1
        property int replace: -1
        title: links.page.mediaType === "tv" && season >= 0 ? qsTr("Choose the file for S%1 E%2").arg(season).arg(episode)
                                                            : qsTr("Choose a file for %1").arg(links.page.name)
        nameFilters: [qsTr("Videos (*.mkv *.mp4 *.m4v *.mov *.avi *.webm *.ts)"), qsTr("All files (*)")]
        onAccepted: {
            const error = MediaLinks.link(links.page.mediaType, links.page.tmdbId, selectedFile, links.info(), season, episode)
            if (error === "" && replace >= 0) MediaLinks.unlink(replace) // the same file again got a new row: a no-op then
            links.message = error
        }
    }
    FolderDialog {
        id: folderDialog
        title: qsTr("Choose the folder with %1").arg(links.page.name)
        onAccepted: {
            const r = MediaLinks.linkFolder(links.page.tmdbId, selectedFolder, links.info())
            links.message = r.linked === 0 ? qsTr("No episodes found. Name files like S01E02, or link each from its episode.")
                          : r.unmatched === 0 ? (r.linked === 1 ? qsTr("Linked 1 episode.") : qsTr("Linked %1 episodes.").arg(r.linked))
                          : qsTr("Linked %1, %2 not matched. Link those from their episodes.").arg(r.linked).arg(r.unmatched)
        }
    }

    Popup {
        id: menu
        property var choices: [] // [{ text, run } or { text, header: true }]
        y: parent ? parent.height + 6 : 0
        padding: 6
        background: Rectangle { color: Theme.surface; radius: Theme.radiusTile; border.width: 1; border.color: Theme.divider }
        contentItem: Column {
            Repeater {
                model: menu.visible ? menu.choices : []
                delegate: ItemDelegate {
                    id: choice
                    required property var modelData
                    width: Math.min(420, Math.max(220, implicitWidth))
                    enabled: !modelData.header
                    leftPadding: 12
                    rightPadding: 16
                    contentItem: Label {
                        text: choice.modelData.text
                        color: choice.modelData.header ? Theme.textTertiary : Theme.textPrimary
                        font.pixelSize: choice.modelData.header ? Theme.fontSmall : Theme.fontBody
                        textFormat: Text.PlainText // file names
                        elide: Text.ElideMiddle
                    }
                    background: Rectangle { radius: Theme.radiusButton; color: choice.hovered ? Theme.controlHover : "transparent" }
                    // Close first: run() changes the files, which rebuilds this list mid-handler.
                    onClicked: { const run = choice.modelData.run; menu.close(); run() }
                }
            }
        }
    }
}
