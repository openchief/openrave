import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import OpenRave

// IPTV: iptv-org's channels by country (IptvClient), with search and a category. A channel with streams opens a list
// of them to pick from; the pick plays in the main player. Each row on screen has its streams checked (IptvClient.check):
// the dot is green when one works, amber when none does but they're marked geo-blocked or not 24/7, red when they're
// all dead or there are none, and grey until checked.
Item {
    id: page
    readonly property bool hasHero: false
    property real sidePadding: 48
    property real topInset: 72
    signal playChannel(string channelId, int stream) // stream: its index in iptv-org's list

    function stateColor(s) {
        return s === "online" ? Theme.accent : s === "limited" ? "#ffb74d" : s === "offline" || s === "none" ? Theme.danger : Theme.textTertiary
    }
    function stateText(s) {
        return s === "online" ? qsTr("Working") : s === "limited" ? qsTr("Not answering, but marked geo-blocked or not 24/7")
             : s === "offline" ? qsTr("Not answering") : s === "none" ? qsTr("No stream listed") : qsTr("Checking…")
    }

    Component.onCompleted: IptvClient.load()

    ColumnLayout {
        anchors { fill: parent; topMargin: page.topInset + 16; leftMargin: page.sidePadding; rightMargin: page.sidePadding }
        spacing: 12
        visible: IptvClient.status === "ready"

        RowLayout {
            Layout.fillWidth: true
            Layout.maximumWidth: 960
            Layout.alignment: Qt.AlignHCenter
            spacing: 16
            UnderlineField {
                id: search
                Layout.fillWidth: true
                placeholderText: qsTr("Search channels or countries")
                Accessible.name: qsTr("Search channels")
                onTextChanged: searchDelay.restart()
                Timer { id: searchDelay; interval: 250; onTriggered: IptvClient.search = search.text }
            }
            ComboBox {
                id: categoryBox
                Layout.preferredWidth: 220
                model: [{ id: "", name: qsTr("All categories") }].concat(IptvClient.categories)
                textRole: "name"
                valueRole: "id"
                Accessible.name: qsTr("Category")
                onActivated: IptvClient.category = currentValue
            }
        }
        Label {
            Layout.fillWidth: true
            Layout.maximumWidth: 960
            Layout.alignment: Qt.AlignHCenter
            text: qsTr("%n channel(s)", "", IptvClient.matches)
            color: Theme.textTertiary
            font.pixelSize: Theme.fontSmall
        }

        ListView {
            id: list
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.maximumWidth: 960
            Layout.alignment: Qt.AlignHCenter
            clip: true
            model: IptvClient
            reuseItems: true
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar {}
            delegate: ItemDelegate {
                id: row
                required property string kind
                required property string channelId
                required property string name
                required property string altName
                required property string country
                required property string countryName
                required property string flag
                required property int feeds
                required property bool hasStreams
                required property bool collapsed
                required property int count
                required property string streamState
                readonly property bool header: kind === "country"
                function ask() { if (!header && hasStreams) IptvClient.check(channelId) } // on screen: check its streams
                Component.onCompleted: ask()
                onChannelIdChanged: ask() // reused for another channel
                width: ListView.view.width
                height: header ? 52 : 68
                hoverEnabled: true
                padding: 0
                Accessible.name: header ? countryName : name
                background: Rectangle {
                    color: row.header ? Theme.surface : row.hovered && row.hasStreams ? Theme.controlHover : "transparent"
                    radius: row.header ? Theme.radiusTile : 0
                }
                onClicked: {
                    if (header) IptvClient.toggleCountry(country)
                    else if (hasStreams) streamsDialog.show(channelId, name)
                }
                contentItem: Item {
                    // A country: flag, name, how many channels, and whether it's folded.
                    RowLayout {
                        visible: row.header
                        anchors { fill: parent; leftMargin: 16; rightMargin: 16 }
                        spacing: 10
                        Label { text: row.flag; font.pixelSize: 18 }
                        Label { text: row.countryName; color: Theme.textPrimary; font.weight: Font.DemiBold; Layout.fillWidth: true; elide: Text.ElideRight }
                        Label { text: row.count; color: Theme.textTertiary; font.pixelSize: Theme.fontSmall }
                        Image {
                            source: "../../assets/icons/caret-right.svg"
                            sourceSize: Qt.size(16, 16)
                            rotation: row.collapsed ? 0 : 90
                            Behavior on rotation { NumberAnimation { duration: Theme.duration } }
                        }
                    }
                    // A channel: logo, names, its iptv-org id, feeds, and whether there's a stream for it.
                    RowLayout {
                        visible: !row.header
                        anchors { fill: parent; leftMargin: 16; rightMargin: 16 }
                        spacing: 16
                        Item {
                            Layout.preferredWidth: 80
                            Layout.preferredHeight: 48
                            Image {
                                id: logo
                                anchors.fill: parent
                                source: row.header ? "" : "image://art/iptv/" + row.channelId
                                sourceSize: Qt.size(160, 96)
                                fillMode: Image.PreserveAspectFit
                                asynchronous: true
                            }
                            Label { // no logo, or one that's gone (an empty picture): its first letter
                                anchors.centerIn: parent
                                visible: logo.status !== Image.Ready || logo.implicitWidth <= 0
                                text: row.name.slice(0, 1)
                                color: Theme.textTertiary
                                font.pixelSize: 22
                            }
                        }
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2
                            Label { Layout.fillWidth: true; text: row.name; color: Theme.textPrimary; elide: Text.ElideRight; textFormat: Text.PlainText }
                            Label {
                                Layout.fillWidth: true
                                visible: row.altName !== ""
                                horizontalAlignment: Text.AlignLeft // under the name, even in right-to-left scripts
                                text: row.altName
                                color: Theme.textTertiary
                                font.pixelSize: Theme.fontSmall
                                elide: Text.ElideRight
                                textFormat: Text.PlainText
                            }
                        }
                        Label {
                            Layout.preferredWidth: 200
                            text: row.channelId
                            color: Theme.textSecondary
                            font.family: "Menlo"
                            font.pixelSize: Theme.fontSmall
                            elide: Text.ElideRight
                            textFormat: Text.PlainText
                        }
                        Label {
                            Layout.preferredWidth: 64
                            text: row.feeds > 0 ? qsTr("%n feed(s)", "", row.feeds) : "" // feeds with a stream
                            color: Theme.textTertiary
                            font.pixelSize: Theme.fontSmall
                            horizontalAlignment: Text.AlignRight
                        }
                        Rectangle {
                            implicitWidth: 10
                            implicitHeight: 10
                            radius: 5
                            color: page.stateColor(row.streamState)
                            Behavior on color { ColorAnimation { duration: Theme.duration } }
                            ToolTip.visible: dotHover.hovered
                            ToolTip.text: page.stateText(row.streamState)
                            HoverHandler { id: dotHover }
                        }
                    }
                }
            }
        }
    }

    EmptyState {
        anchors.centerIn: parent
        visible: IptvClient.status !== "ready"
        title: IptvClient.status === "error" ? qsTr("Couldn't load the channels") : qsTr("Loading channels…")
        text: IptvClient.status === "error" ? IptvClient.error
              : qsTr("The channel list comes from iptv-org and is kept for a day.")
        action: IptvClient.status === "error" ? qsTr("Try again") : ""
        onTriggered: IptvClient.load()
    }

    // A channel's streams: pick one to play.
    ThemedDialog {
        id: streamsDialog
        property string channel
        property string channelId
        property var streams: []
        function show(id, name) {
            channel = name
            channelId = id
            streams = IptvClient.streams(id)
            open()
        }
        width: Math.min(520, page.width - 32)
        title: channel

        ColumnLayout {
            anchors.fill: parent
            spacing: 8
            Repeater {
                model: streamsDialog.streams
                delegate: RowLayout {
                    id: streamRow
                    required property var modelData
                    Layout.fillWidth: true
                    spacing: 12
                    Rectangle {
                        implicitWidth: 8
                        implicitHeight: 8
                        radius: 4
                        color: page.stateColor(streamRow.modelData.state)
                    }
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 2
                        Label {
                            Layout.fillWidth: true
                            text: streamRow.modelData.title || streamsDialog.channel
                            color: Theme.textPrimary
                            elide: Text.ElideRight
                            textFormat: Text.PlainText
                        }
                        Label {
                            Layout.fillWidth: true
                            visible: text !== ""
                            text: [page.stateText(streamRow.modelData.state), streamRow.modelData.quality].concat(streamRow.modelData.labels).filter((s) => s).join(" · ")
                            color: Theme.textTertiary
                            font.pixelSize: Theme.fontSmall
                            textFormat: Text.PlainText
                        }
                    }
                    FlatButton {
                        accent: true
                        text: qsTr("Play")
                        onClicked: {
                            streamsDialog.close()
                            page.playChannel(streamsDialog.channelId, streamRow.modelData.index)
                        }
                    }
                }
            }
        }
    }
}
