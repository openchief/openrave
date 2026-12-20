import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// Settings. For now: the username peers see as "name (a1b2c3)".
ColumnLayout {
    id: page
    property string username
    signal saved(string username)
    signal closed()

    spacing: 24
    property bool active: false // true while Settings is the open page (it can be hidden under the room on mobile)
    onActiveChanged: if (active) nameField.text = username // a fresh open drops unsaved edits; hiding doesn't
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

    RowLayout {
        spacing: 12
        FlatButton { text: qsTr("Back"); onClicked: page.closed() }
        FlatButton {
            id: saveButton
            accent: true
            text: qsTr("Save")
            enabled: nameField.text.trim() !== page.username
            onClicked: page.saved(nameField.text.trim())
        }
    }

    Item { Layout.fillHeight: true }
}
