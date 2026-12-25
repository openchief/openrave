import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Controls.impl // IconImage
import QtQuick.Layouts
import OpenRave

// What the player shows while the video is on a TV (build feature "cast"): the title, where it plays and how, and a
// note when it's being converted. The control bar stays up over it as the TV's remote. PlayerView loads this by name.
Rectangle {
    id: card
    required property Item view // the PlayerView
    color: "black"
    visible: CastSession.casting

    ColumnLayout {
        anchors.centerIn: parent
        width: Math.min(560, parent.width - 64)
        spacing: 14

        IconImage {
            Layout.alignment: Qt.AlignHCenter
            source: "../../assets/icons/television-simple.svg" // Phosphor "television-simple"
            sourceSize: Qt.size(72, 72)
            color: Theme.accent
        }
        Label {
            Layout.fillWidth: true
            text: card.view.film.fileName
            textFormat: Text.PlainText // a file name
            color: Theme.textPrimary
            font.pixelSize: 26
            font.weight: Font.DemiBold
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            maximumLineCount: 2
            elide: Text.ElideRight
        }
        Label {
            objectName: "castStatus"
            Layout.fillWidth: true
            text: {
                const name = CastSession.deviceName
                switch (CastSession.state) {
                case "connecting": case "ready": case "loading": return qsTr("Starting on %1…").arg(name)
                case "buffering": return qsTr("Loading on %1…").arg(name)
                case "paused": return qsTr("Paused on %1").arg(name)
                case "ended": return qsTr("Finished on %1").arg(name)
                default: return qsTr("Playing on %1").arg(name)
                }
            }
            textFormat: Text.PlainText // TV names come from the network
            color: Theme.textSecondary
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
        }
        Label {
            visible: text !== ""
            Layout.fillWidth: true
            text: CastSession.note
            textFormat: Text.PlainText
            color: Theme.textTertiary
            font.pixelSize: Theme.fontSmall
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
        }
    }
}
