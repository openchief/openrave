import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts
import OpenRave

// The download client's page (build feature "downloads", Downloads.h): add a magnet link or a .torrent file, and the
// queue with each torrent's progress, speed and seeding. LibraryView loads this by name.
Item {
    id: page
    objectName: "downloadsPage"
    readonly property bool hasHero: false
    property real sidePadding: 48
    property real topInset: 0
    property string message: "" // what the last add said, if it didn't work

    function size(bytes) {
        return bytes >= 1e9 ? (bytes / 1e9).toFixed(1) + " GB" : bytes >= 1e6 ? Math.round(bytes / 1e6) + " MB"
             : Math.round(bytes / 1e3) + " KB"
    }
    function speed(bytes) { return size(bytes) + "/s" }
    function eta(seconds) {
        return seconds >= 86400 ? qsTr("%1 d left").arg(Math.round(seconds / 86400))
             : seconds >= 3600 ? qsTr("%1 h left").arg(Math.round(seconds / 3600))
             : seconds >= 60 ? qsTr("%1 min left").arg(Math.round(seconds / 60)) : qsTr("%1 s left").arg(seconds)
    }
    function stateText(t) {
        switch (t.state) {
        case "metadata": return qsTr("Finding the torrent's files")
        case "checking": return qsTr("Checking files")
        case "queued": return qsTr("Queued")
        case "paused": return qsTr("Paused")
        case "seeding": return qsTr("Seeding")
        case "done": return qsTr("Done")
        case "error": return qsTr("Error: %1").arg(t.error || qsTr("see the client"))
        default: return qsTr("Downloading")
        }
    }
    function facts(t) {
        const parts = [stateText(t)]
        if (t.size > 0) parts.push(t.progress < 1 ? qsTr("%1% of %2").arg(Math.floor(t.progress * 100)).arg(size(t.size)) : size(t.size))
        if (t.state === "downloading") {
            parts.push("↓ " + speed(t.down) + "  ↑ " + speed(t.up))
            if (t.eta >= 0) parts.push(eta(t.eta))
        } else if (t.state === "seeding") {
            parts.push("↑ " + speed(t.up))
        }
        if (t.state === "downloading" || t.state === "seeding" || t.state === "metadata")
            parts.push(qsTr("%1 seeds, %2 peers").arg(t.seeds).arg(t.peers))
        if (t.progress >= 1) parts.push(qsTr("ratio %1").arg(t.ratio.toFixed(2)))
        return parts.join("  ·  ")
    }
    function add(text) {
        message = Downloads.add(text)
        if (message === "") linkField.text = ""
    }

    Connections {
        target: Downloads
        function onFailed(text) { page.message = text }
    }

    ColumnLayout {
        anchors { fill: parent; topMargin: page.topInset + 24; leftMargin: page.sidePadding; rightMargin: page.sidePadding }
        spacing: 16

        Label {
            text: qsTr("Downloads")
            color: Theme.textPrimary
            font.pixelSize: Theme.fontTitle
            font.weight: Font.DemiBold
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.maximumWidth: 900
            spacing: 12
            UnderlineField {
                id: linkField
                objectName: "torrentLinkField"
                Layout.fillWidth: true
                placeholderText: qsTr("Paste a magnet link")
                inputMethodHints: Qt.ImhNoPredictiveText | Qt.ImhUrlCharactersOnly
                onAccepted: page.add(text)
            }
            FlatButton { text: qsTr("Add"); accent: true; enabled: linkField.text.trim() !== ""; onClicked: page.add(linkField.text) }
            FlatButton { text: qsTr("Torrent file…"); onClicked: torrentDialog.open() }
        }

        Label {
            Layout.fillWidth: true
            visible: text !== ""
            text: Downloads.problem !== "" ? Downloads.problem + "  " + qsTr("Check Settings → Downloads.") : page.message
            color: Theme.danger
            wrapMode: Text.Wrap
            textFormat: Text.PlainText
        }

        EmptyState {
            visible: Downloads.items.length === 0
            Layout.fillWidth: true
            Layout.fillHeight: true
            title: qsTr("No downloads yet")
            text: Downloads.client === "qbittorrent"
                  ? qsTr("Torrents you add go to your qBittorrent, and show here with their progress.")
                  : qsTr("Torrents you add show here with their progress. Files go to %1.").arg(Downloads.folder)
        }

        ListView {
            id: list
            visible: Downloads.items.length > 0
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            spacing: 8
            // By count, not the list: the list changes every second, and rows (with an open Remove menu) must stay.
            model: Downloads.items.length
            ScrollBar.vertical: ScrollBar {}
            delegate: Rectangle {
                id: row
                required property int index
                readonly property var modelData: Downloads.items[index] ?? ({ id: "", name: "", state: "", progress: 0, path: "" })
                width: list.width
                height: content.implicitHeight + 24
                radius: Theme.radiusTile
                color: Theme.surface

                RowLayout {
                    id: content
                    anchors { left: parent.left; right: parent.right; verticalCenter: parent.verticalCenter; leftMargin: 16; rightMargin: 12 }
                    spacing: 12
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 6
                        Label {
                            Layout.fillWidth: true
                            text: row.modelData.name
                            textFormat: Text.PlainText
                            elide: Text.ElideMiddle
                            color: Theme.textPrimary
                            font.weight: Font.DemiBold
                        }
                        Rectangle { // progress
                            Layout.fillWidth: true
                            implicitHeight: 4
                            radius: 2
                            color: Theme.control
                            Rectangle {
                                width: parent.width * Math.max(0, Math.min(1, row.modelData.progress))
                                height: parent.height
                                radius: 2
                                color: row.modelData.state === "error" ? Theme.danger : Theme.accent
                            }
                        }
                        Label {
                            Layout.fillWidth: true
                            text: page.facts(row.modelData)
                            textFormat: Text.PlainText
                            elide: Text.ElideRight
                            color: Theme.textTertiary
                            font.pixelSize: Theme.fontSmall
                        }
                    }
                    IconButton {
                        readonly property bool stopped: ["paused", "done", "queued"].includes(row.modelData.state)
                        objectName: "torrentPause:" + row.modelData.id
                        icon.source: stopped ? "../../assets/icons/play.svg" : "../../assets/icons/pause.svg"
                        Accessible.name: stopped ? qsTr("Resume") : qsTr("Pause")
                        ToolTip.visible: hovered
                        ToolTip.text: Accessible.name
                        onClicked: stopped ? Downloads.resume(row.modelData.id) : Downloads.pause(row.modelData.id)
                    }
                    IconButton {
                        visible: row.modelData.path !== "" && Downloads.client === "builtin" // qBittorrent's may be another computer
                        icon.source: "../../assets/icons/folder-open.svg"
                        Accessible.name: qsTr("Show in folder")
                        ToolTip.visible: hovered
                        ToolTip.text: Accessible.name
                        // Its folder as a file:/// URL, from a Unix path or a Windows one (C:\...)
                        onClicked: Qt.openUrlExternally("file:///" + row.modelData.path.replace(/\\/g, "/").replace(/\/[^\/]*$/, "").replace(/^\/+/, ""))
                    }
                    IconButton {
                        id: removeButton
                        objectName: "torrentRemove:" + row.modelData.id
                        icon.source: "../../assets/icons/trash.svg"
                        Accessible.name: qsTr("Remove")
                        ToolTip.visible: hovered && !removeMenu.visible
                        ToolTip.text: Accessible.name
                        onClicked: removeMenu.open()
                        Popup {
                            id: removeMenu
                            y: parent.height + 6
                            x: parent.width - width
                            padding: 6
                            background: Rectangle { color: Theme.surface; radius: Theme.radiusTile; border.width: 1; border.color: Theme.divider }
                            contentItem: Column {
                                FlatButton { width: 220; text: qsTr("Remove, keep the files"); onClicked: { removeMenu.close(); Downloads.remove(row.modelData.id, false) } }
                                FlatButton { width: 220; text: qsTr("Remove and delete the files"); onClicked: { removeMenu.close(); Downloads.remove(row.modelData.id, true) } }
                            }
                        }
                    }
                }
            }
        }
    }

    FileDialog {
        id: torrentDialog
        title: qsTr("Choose a torrent file")
        nameFilters: [qsTr("Torrent files (*.torrent)")]
        onAccepted: page.add(selectedFile.toString())
    }
}
