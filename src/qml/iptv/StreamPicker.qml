import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import OpenRave

// A channel's streams (right-click or I on a tile): working ones first, each with what its check found; pick one.
// Also stars the channel for Favourites.
ThemedDialog {
    id: picker
    property string channelId
    property string channel
    property var info: ({}) // the tile's channel: { id, name, countryName, flag }, kept with a favourite
    // Live, as checks come back (while open, so a closed picker isn't rebuilt on every check).
    readonly property var streams: visible && channelId !== "" && IptvClient.revision >= 0 ? IptvClient.streams(channelId) : []
    signal pick(string channelId, int stream) // stream: its index in iptv-org's list

    function show(c) {
        info = c
        channelId = c.id
        channel = c.name
        open()
    }
    function stateText(s) {
        return s === "online" ? qsTr("Working") : s === "offline" ? qsTr("Not answering") : qsTr("Checking…")
    }
    title: channel

    ColumnLayout {
        anchors.fill: parent
        spacing: 8
        FlatButton {
            objectName: "channelFavorite" // DevHooks: OPENRAVE_STEPS click=channelFavorite
            readonly property bool starred: Favorites.items.length >= 0 && Favorites.has("channel", picker.channelId)
            Layout.bottomMargin: 8
            text: starred ? qsTr("In favourites") : qsTr("Favourite")
            icon.source: starred ? "../../assets/icons/star-fill.svg" : "../../assets/icons/star.svg" // Phosphor "star"
            Accessible.name: starred ? qsTr("Remove from favourites") : qsTr("Add to favourites")
            onClicked: Favorites.toggle("channel", picker.channelId, picker.info)
        }
        Repeater {
            model: picker.streams
            delegate: RowLayout {
                id: streamRow
                required property var modelData
                Layout.fillWidth: true
                spacing: 12
                Rectangle {
                    implicitWidth: 8
                    implicitHeight: 8
                    radius: 4
                    color: streamRow.modelData.state === "online" ? Theme.accent : streamRow.modelData.state === "offline" ? Theme.danger : Theme.textTertiary
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 2
                    Label {
                        Layout.fillWidth: true
                        text: streamRow.modelData.title || picker.channel
                        color: Theme.textPrimary
                        elide: Text.ElideRight
                        textFormat: Text.PlainText
                    }
                    Label {
                        Layout.fillWidth: true
                        text: [picker.stateText(streamRow.modelData.state), streamRow.modelData.quality].concat(streamRow.modelData.labels).filter((s) => s).join(" · ")
                        color: Theme.textTertiary
                        font.pixelSize: Theme.fontSmall
                        textFormat: Text.PlainText
                    }
                }
                FlatButton {
                    accent: true
                    text: qsTr("Play")
                    onClicked: {
                        picker.close()
                        picker.pick(picker.channelId, streamRow.modelData.index)
                    }
                }
            }
        }
    }
}
