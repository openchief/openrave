import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import OpenRave

// Pick a file from this computer, or paste a web video link: the player's empty screen and its Open dialog.
ColumnLayout {
    id: form
    property bool busy: false // a video is being opened: one at a time
    property bool linkEnabled: true // Settings: web videos; off, it's just the file button
    signal chooseFile()
    signal openLink(string text)

    function focusLink() { linkField.forceActiveFocus() }
    function clear() { linkField.clear() }

    spacing: 0
    // Without the link row nothing in here fills the width, so the form shrinks to the button: keep it centred.
    Layout.alignment: Qt.AlignHCenter

    FlatButton {
        Layout.alignment: Qt.AlignHCenter
        accent: true
        text: qsTr("Open video")
        onClicked: form.chooseFile()
    }
    Label {
        visible: form.linkEnabled
        Layout.alignment: Qt.AlignHCenter
        Layout.topMargin: 12
        Layout.bottomMargin: 12
        text: qsTr("or")
        color: Theme.textTertiary
        font.pixelSize: Theme.fontSmall
    }
    RowLayout {
        visible: form.linkEnabled
        Layout.fillWidth: true
        spacing: 12
        UnderlineField {
            id: linkField
            Layout.fillWidth: true
            placeholderText: qsTr("Paste a video or stream link")
            Accessible.name: qsTr("Video link")
            inputMethodHints: Qt.ImhUrlCharactersOnly | Qt.ImhNoPredictiveText
            onAccepted: if (linkButton.enabled) linkButton.clicked()
        }
        FlatButton {
            id: linkButton
            enabled: linkField.text.trim() !== "" && !form.busy
            text: qsTr("Play")
            onClicked: form.openLink(linkField.text)
        }
    }
}
