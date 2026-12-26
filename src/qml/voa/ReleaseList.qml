import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import OpenRave

// The last search's releases (Indexers.results), best first: quality, size, seeds and where from, and Grab, which
// sends one to the download client. Those that don't match what was asked for are hidden unless "Show all" is on.
ColumnLayout {
    id: list
    spacing: 8
    property bool showAll: false
    property string message: ""
    property var context: ({}) // what a file name needs from the page (Indexers.grab)
    readonly property var shown: Indexers.results.filter((r) => list.showAll || r.matches)
    readonly property int hidden: Indexers.results.length - Indexers.results.filter((r) => r.matches).length

    function size(bytes) { return bytes >= 1e9 ? (bytes / 1e9).toFixed(1) + " GB" : Math.max(1, Math.round(bytes / 1e6)) + " MB" }
    function facts(r) {
        return [r.quality, size(r.size), r.protocol === "usenet" ? "NZB" : qsTr("%1 seeds, %2 peers").arg(Math.max(0, r.seeders)).arg(Math.max(0, r.peers)),
                r.indexer, r.age >= 0 ? (r.age === 0 ? qsTr("today") : qsTr("%1 d").arg(r.age)) : "", r.group,
                r.proper > 0 ? "PROPER" : "", r.codec,
                r.formats.length > 0 || r.score !== 0 ? qsTr("score %1").arg(r.score) + (r.formats.length > 0 ? " (" + r.formats.join(", ") + ")" : "") : ""]
               .filter((s) => s !== "").join("  ·  ")
    }

    Connections {
        target: Indexers
        function onGrabbed(title, error) { list.message = error === "" ? qsTr("Sent to Downloads: %1").arg(title) : error }
    }

    RowLayout {
        Layout.fillWidth: true
        spacing: 12
        Label {
            Layout.fillWidth: true
            text: Indexers.pending > 0 ? qsTr("Searching… %1 indexers still to answer").arg(Indexers.pending)
                : Indexers.results.length === 0 ? "" : qsTr("%1 releases").arg(list.shown.length)
            color: Theme.textTertiary
            textFormat: Text.PlainText
        }
        SettingSwitch {
            visible: list.hidden > 0
            objectName: "showAllReleases"
            text: qsTr("Show %1 that don't match").arg(list.hidden)
            checked: list.showAll
            onToggled: list.showAll = checked
        }
    }
    Label {
        Layout.fillWidth: true
        visible: text !== ""
        text: list.message
        color: list.message.startsWith(qsTr("Sent to Downloads")) ? Theme.accent : Theme.danger
        wrapMode: Text.Wrap
        textFormat: Text.PlainText
    }
    Label {
        Layout.fillWidth: true
        visible: Indexers.failures.length > 0 && Indexers.pending === 0
        text: qsTr("Didn't answer: %1").arg(Indexers.failures.join("; "))
        color: Theme.textTertiary
        font.pixelSize: Theme.fontSmall
        wrapMode: Text.Wrap
        textFormat: Text.PlainText
    }

    ListView {
        id: view
        Layout.fillWidth: true
        Layout.fillHeight: true
        clip: true
        spacing: 6
        model: list.shown
        ScrollBar.vertical: ScrollBar {}
        delegate: Rectangle {
            id: row
            required property var modelData
            width: view.width
            height: content.implicitHeight + 20
            radius: Theme.radiusTile
            color: Theme.surface
            opacity: modelData.matches ? 1 : 0.6

            RowLayout {
                id: content
                anchors { left: parent.left; right: parent.right; verticalCenter: parent.verticalCenter; leftMargin: 14; rightMargin: 10 }
                spacing: 12
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 4
                    Label {
                        Layout.fillWidth: true
                        text: row.modelData.title
                        textFormat: Text.PlainText
                        elide: Text.ElideMiddle
                        color: Theme.textPrimary
                        font.weight: Font.DemiBold
                    }
                    Label {
                        Layout.fillWidth: true
                        text: list.facts(row.modelData)
                        textFormat: Text.PlainText
                        elide: Text.ElideRight
                        color: Theme.textTertiary
                        font.pixelSize: Theme.fontSmall
                    }
                    Label {
                        Layout.fillWidth: true
                        visible: !row.modelData.matches
                        text: row.modelData.why
                        textFormat: Text.PlainText
                        elide: Text.ElideRight
                        color: Theme.danger
                        font.pixelSize: Theme.fontSmall
                    }
                }
                FlatButton {
                    objectName: "grab:" + row.modelData.key
                    text: qsTr("Grab")
                    enabled: row.modelData.protocol !== "usenet"
                    ToolTip.visible: hovered && !enabled
                    ToolTip.text: qsTr("Usenet downloads come later")
                    onClicked: { // its "Sent to Downloads" comes through grabbed, possibly before this returns
                        const error = Indexers.grab(row.modelData.key, list.context)
                        if (error !== "") list.message = error
                    }
                }
            }
        }
    }
}
