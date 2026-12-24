import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import OpenRave

// A centred message for a page with nothing to show, with an optional button.
Item {
    id: root
    property string title
    property string text
    property string action: "" // button label; none when empty
    signal triggered()

    implicitHeight: 320

    ColumnLayout {
        anchors.centerIn: parent
        width: Math.min(parent.width - 48, 460)
        spacing: 12
        Label {
            Layout.fillWidth: true
            text: root.title
            textFormat: Text.PlainText
            color: Theme.textPrimary
            font.pixelSize: Theme.fontTitle
            font.weight: Font.DemiBold
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
        }
        Label {
            Layout.fillWidth: true
            visible: text !== ""
            text: root.text
            color: Theme.textTertiary
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            textFormat: Text.PlainText
        }
        FlatButton {
            visible: root.action !== ""
            Layout.alignment: Qt.AlignHCenter
            Layout.topMargin: 8
            accent: true
            text: root.action
            onClicked: root.triggered()
        }
    }
}
