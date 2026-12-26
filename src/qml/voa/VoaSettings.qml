import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts
import OpenRave

// Settings → VOA (build feature "voa", Indexers.h): your Prowlarr's address and API key, and the indexers it has.
// SettingsPage loads this by name.
ColumnLayout {
    id: panel
    spacing: 8
    property string message: ""

    Label { text: qsTr("Prowlarr address"); color: Theme.textSecondary }
    UnderlineField { id: urlField; Layout.fillWidth: true; text: Indexers.prowlarrUrl; placeholderText: "http://localhost:9696" }
    Label { text: qsTr("API key"); color: Theme.textSecondary }
    UnderlineField {
        id: keyField
        Layout.fillWidth: true
        echoMode: TextInput.Password
        inputMethodHints: Qt.ImhSensitiveData | Qt.ImhNoPredictiveText
        placeholderText: Indexers.configured ? "••••••••••••••••" : qsTr("From Prowlarr's Settings → General")
        onAccepted: connectButton.clicked()
    }
    RowLayout {
        spacing: 12
        FlatButton {
            id: connectButton
            text: qsTr("Connect")
            accent: true
            onClicked: {
                panel.message = Indexers.setup(urlField.text, keyField.text)
                keyField.text = ""
            }
        }
        Label {
            Layout.fillWidth: true
            text: panel.message !== "" ? panel.message : !Indexers.configured ? qsTr("OpenRave comes with no indexers: it searches the ones in your Prowlarr.")
                : Indexers.problem !== "" ? Indexers.problem : qsTr("Connected: %n indexer(s).", "", Indexers.list.length)
            color: panel.message !== "" || (Indexers.configured && Indexers.problem !== "") ? Theme.danger : Theme.textTertiary
            font.pixelSize: Theme.fontSmall
            wrapMode: Text.Wrap
            textFormat: Text.PlainText
        }
    }
    Label { text: qsTr("Library folders"); color: Theme.textSecondary; Layout.topMargin: 16 }
    Repeater {
        model: [["movie", qsTr("Movies")], ["tv", qsTr("Series")]]
        delegate: RowLayout {
            required property var modelData
            Layout.fillWidth: true
            spacing: 12
            Label { text: modelData[1]; color: Theme.textPrimary; Layout.preferredWidth: 70 }
            Label {
                Layout.fillWidth: true
                readonly property string folder: modelData[0] === "movie" ? Indexers.moviesFolder : Indexers.seriesFolder
                text: folder !== "" ? folder : qsTr("Not set: downloads stay where they are")
                textFormat: Text.PlainText
                elide: Text.ElideMiddle
                color: folder !== "" ? Theme.textPrimary : Theme.textTertiary
            }
            FlatButton {
                objectName: "voaFolder:" + modelData[0]
                text: qsTr("Choose…")
                onClicked: { folderDialog.kind = modelData[0]; folderDialog.open() }
            }
        }
    }
    Label {
        Layout.fillWidth: true
        text: qsTr("Finished downloads go here, named like Movies/Title (Year)/Title (Year) WEBDL-1080p.mkv, and linked to their title so Play works. A hardlink where the disk allows, so seeding goes on with no extra space; a copy where it doesn't.")
        color: Theme.textTertiary
        font.pixelSize: Theme.fontSmall
        wrapMode: Text.Wrap
    }
    FolderDialog {
        id: folderDialog
        property string kind: "movie"
        title: kind === "movie" ? qsTr("Choose your Movies folder") : qsTr("Choose your Series folder")
        onAccepted: Indexers.setFolder(kind, selectedFolder)
    }

    VoaProfilesEditor { Layout.fillWidth: true }

    Label { text: qsTr("Indexers"); color: Theme.textSecondary; Layout.topMargin: 16; visible: Indexers.list.length > 0 }
    Repeater {
        model: Indexers.list
        delegate: Label {
            required property var modelData
            Layout.fillWidth: true
            text: modelData.name + "  ·  " + (modelData.protocol === "usenet" ? "Usenet" : qsTr("Torrents"))
            textFormat: Text.PlainText
            elide: Text.ElideRight
            color: Theme.textSecondary
            font.pixelSize: Theme.fontSmall
        }
    }
}
