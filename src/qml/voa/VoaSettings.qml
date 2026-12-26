import QtQuick
import QtQuick.Controls.Basic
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
