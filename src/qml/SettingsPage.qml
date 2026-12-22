import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// Settings: the username peers see as "name (a1b2c3)", and the TMDB key (write-only: never shown back).
ColumnLayout {
    id: page
    property string username
    property bool hasTmdbKey: false
    signal saved(string username, string tmdbKey) // tmdbKey "" keeps the saved key
    signal tmdbKeyRemoved()
    signal closed()

    spacing: 24
    property bool active: false // true while Settings is the open page (it can be hidden under the room on mobile)
    onActiveChanged: if (active) { nameField.text = username; keyField.text = "" } // a fresh open drops unsaved edits; hiding doesn't
    Component.onCompleted: nameField.text = username // also when Settings is open from the start

    Label { text: qsTr("Settings"); color: Theme.textPrimary; font.pixelSize: Theme.fontTitle; font.weight: Font.DemiBold }

    ColumnLayout {
        Layout.fillWidth: true
        Layout.maximumWidth: 480
        spacing: 8

        Label { text: qsTr("Username"); color: Theme.textSecondary }
        UnderlineField {
            id: nameField
            Layout.fillWidth: true
            maximumLength: 24 // PeerName::MaxLength, which peers enforce too
            placeholderText: qsTr("Anonymous")
            onAccepted: if (saveButton.enabled) saveButton.clicked()
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: 16
            Label {
                Layout.fillWidth: true
                text: nameField.text.trim() !== ""
                      ? qsTr("Others see you as “%1 (a1b2c3)”, where a1b2c3 is your device ID.").arg(nameField.text.trim())
                      : qsTr("Without a name, others see only your device ID.")
                color: Theme.textTertiary
                font.pixelSize: Theme.fontSmall
                wrapMode: Text.Wrap
                textFormat: Text.PlainText
            }
            Label { text: nameField.length + "/" + nameField.maximumLength; color: Theme.textTertiary; font.pixelSize: Theme.fontSmall }
        }
    }

    ColumnLayout {
        Layout.fillWidth: true
        Layout.maximumWidth: 480
        spacing: 8

        Label { text: qsTr("TMDB API key"); color: Theme.textSecondary }
        RowLayout {
            Layout.fillWidth: true
            spacing: 12
            UnderlineField {
                id: keyField
                Layout.fillWidth: true
                echoMode: TextInput.Password
                inputMethodHints: Qt.ImhSensitiveData | Qt.ImhNoPredictiveText
                placeholderText: page.hasTmdbKey ? "••••••••••••••••" : qsTr("Paste your key or read access token")
                onAccepted: if (saveButton.enabled) saveButton.clicked()
            }
            FlatButton {
                visible: page.hasTmdbKey
                text: qsTr("Remove")
                onClicked: page.tmdbKeyRemoved()
            }
        }
        Label {
            Layout.fillWidth: true
            text: page.hasTmdbKey ? qsTr("A key is saved. Type a new one to replace it.")
                                  : qsTr("Used for movie and series info. Get one at themoviedb.org → Settings → API.")
            color: Theme.textTertiary
            font.pixelSize: Theme.fontSmall
            wrapMode: Text.Wrap
        }
        // TMDB's terms: their logo and this notice wherever their data is used; logo smaller than ours.
        RowLayout {
            Layout.fillWidth: true
            Layout.topMargin: 8
            spacing: 12
            Image {
                source: "tmdb-logo.svg"
                sourceSize.height: 12
                Accessible.name: "TMDB"
            }
            Label {
                Layout.fillWidth: true
                text: qsTr("This product uses the TMDB API but is not endorsed or certified by TMDB.")
                color: Theme.textTertiary
                font.pixelSize: Theme.fontSmall
                wrapMode: Text.Wrap
            }
        }
    }

    RowLayout {
        spacing: 12
        FlatButton { text: qsTr("Back"); onClicked: page.closed() }
        FlatButton {
            id: saveButton
            accent: true
            text: qsTr("Save")
            enabled: nameField.text.trim() !== page.username || keyField.text.trim() !== ""
            onClicked: page.saved(nameField.text.trim(), keyField.text.trim())
        }
    }

    Item { Layout.fillHeight: true }
}
