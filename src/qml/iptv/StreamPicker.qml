import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import OpenRave

// A channel's streams (right-click or I on a tile): working ones first, each with what its check found; pick one.
ThemedDialog {
    id: picker
    property string channelId
    property string channel
    property var streams: []
    signal pick(string channelId, int stream) // stream: its index in iptv-org's list

    function show(id, name) {
        channelId = id
        channel = name
        streams = IptvClient.streams(id)
        open()
    }
    function stateText(s) {
        return s === "online" ? qsTr("Working") : s === "offline" ? qsTr("Not answering") : qsTr("Checking…")
    }
    title: channel

    ColumnLayout {
        anchors.fill: parent
        spacing: 8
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
