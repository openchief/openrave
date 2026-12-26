import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts
import OpenRave

// Settings → Downloads (build feature "downloads", Downloads.h): which client, where files go, and when seeding stops.
// SettingsPage loads this by name. Changes apply at once.
ColumnLayout {
    id: panel
    spacing: 8
    property bool qbt: Downloads.client === "qbittorrent"
    property string message: ""

    Label { text: qsTr("Download client"); color: Theme.textSecondary }
    RowLayout {
        spacing: 8
        FlatButton {
            objectName: "builtinClientButton"
            text: qsTr("Built in")
            accent: !panel.qbt
            onClicked: { panel.qbt = false; panel.message = ""; Downloads.useBuiltin() }
        }
        FlatButton {
            objectName: "qbittorrentClientButton"
            text: qsTr("qBittorrent")
            accent: panel.qbt
            onClicked: panel.qbt = true // used once Connect is pressed
        }
    }

    // Built in
    ColumnLayout {
        visible: !panel.qbt
        Layout.fillWidth: true
        Layout.topMargin: 8
        spacing: 8
        Label { text: qsTr("Download folder"); color: Theme.textSecondary }
        RowLayout {
            Layout.fillWidth: true
            spacing: 12
            Label {
                Layout.fillWidth: true
                text: Downloads.folder
                textFormat: Text.PlainText
                elide: Text.ElideMiddle
                color: Theme.textPrimary
            }
            FlatButton { text: qsTr("Change…"); onClicked: folderDialog.open() }
        }
    }

    // qBittorrent
    ColumnLayout {
        visible: panel.qbt
        Layout.fillWidth: true
        Layout.topMargin: 8
        spacing: 8
        Label { text: qsTr("qBittorrent Web UI address"); color: Theme.textSecondary }
        UnderlineField { id: urlField; Layout.fillWidth: true; text: Downloads.qbtUrl; placeholderText: "http://localhost:8080" }
        Label { text: qsTr("Username"); color: Theme.textSecondary }
        UnderlineField { id: userField; Layout.fillWidth: true; text: Downloads.qbtUser }
        Label { text: qsTr("Password"); color: Theme.textSecondary }
        UnderlineField {
            id: passwordField
            Layout.fillWidth: true
            echoMode: TextInput.Password
            inputMethodHints: Qt.ImhSensitiveData | Qt.ImhNoPredictiveText
            placeholderText: Downloads.client === "qbittorrent" ? "••••••••" : ""
            onAccepted: connectButton.clicked()
        }
        RowLayout {
            spacing: 12
            FlatButton {
                id: connectButton
                text: qsTr("Connect")
                accent: true
                onClicked: {
                    panel.message = Downloads.useQbittorrent(urlField.text, userField.text, passwordField.text)
                    passwordField.text = ""
                }
            }
            Label {
                Layout.fillWidth: true
                text: panel.message !== "" ? panel.message
                    : Downloads.client !== "qbittorrent" ? qsTr("Turn on the Web UI in qBittorrent's settings first.")
                    : Downloads.problem !== "" ? Downloads.problem : qsTr("Connected. Torrents go to its “openrave” category.")
                color: panel.message !== "" || (Downloads.client === "qbittorrent" && Downloads.problem !== "") ? Theme.danger : Theme.textTertiary
                font.pixelSize: Theme.fontSmall
                wrapMode: Text.Wrap
                textFormat: Text.PlainText
            }
        }
    }

    Label { text: qsTr("Stop seeding"); color: Theme.textSecondary; Layout.topMargin: 16 }
    RowLayout {
        spacing: 12
        Label { text: qsTr("at ratio"); color: Theme.textPrimary }
        UnderlineField {
            id: ratioField
            Layout.preferredWidth: 64
            text: Downloads.ratioLimit > 0 ? String(Downloads.ratioLimit) : ""
            placeholderText: qsTr("none")
            validator: DoubleValidator { bottom: 0; top: 100; decimals: 2; notation: DoubleValidator.StandardNotation }
            onEditingFinished: Downloads.setLimits(Number(text) || 0, Number(daysField.text) || 0)
        }
        Label { text: qsTr("or after"); color: Theme.textPrimary }
        UnderlineField {
            id: daysField
            Layout.preferredWidth: 48
            text: Downloads.seedDays > 0 ? String(Downloads.seedDays) : ""
            placeholderText: qsTr("none")
            validator: IntValidator { bottom: 0; top: 3650 }
            onEditingFinished: Downloads.setLimits(Number(ratioField.text) || 0, Number(text) || 0)
        }
        Label { text: qsTr("days"); color: Theme.textPrimary }
    }
    Label {
        Layout.fillWidth: true
        text: qsTr("Whichever comes first. Leave both empty to seed until you remove the torrent.")
        color: Theme.textTertiary
        font.pixelSize: Theme.fontSmall
        wrapMode: Text.Wrap
    }

    FolderDialog {
        id: folderDialog
        title: qsTr("Choose where downloads go")
        onAccepted: Downloads.setFolder(selectedFolder)
    }
}
