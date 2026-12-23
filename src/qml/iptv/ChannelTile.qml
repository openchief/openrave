import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Controls.impl // IconImage
import OpenRave

// One channel on the TV screen: its logo on a tile in the logo's own colour (IptvClient.logoColor: chosen so the logo
// stays clearly visible). The focused tile grows a little, with a white outline and glow, and shows its name below.
// A channel known to be dead is dimmed. Asks for its streams to be checked as it appears.
Item {
    id: tile
    required property string channelId
    required property string name
    property bool focused: false
    property var info: ({ id: channelId, name: name }) // kept with a favourite (IptvScreen gives the whole channel)
    readonly property bool starred: Favorites.items.length >= 0 && Favorites.has("channel", channelId)
    signal activated() // click or Enter: play
    signal menu() // right-click: its streams
    signal hovered()

    // Read through revision, so they update as checks come back and logos are decoded (a plain function call has no
    // dependency of its own; a comma expression's first part can be compiled away).
    readonly property string state_: IptvClient.revision >= 0 ? IptvClient.stateOf(channelId) : ""
    readonly property string color_: IptvClient.revision >= 0 ? IptvClient.logoColor(channelId) : ""
    readonly property bool dead: state_ === "offline" || state_ === "none"

    implicitWidth: 240
    implicitHeight: 135 + 30 // the tile, and room for the name under the focused one
    Component.onCompleted: IptvClient.check(channelId)
    onChannelIdChanged: IptvClient.check(channelId) // reused for another channel

    Item {
        id: card
        width: 240
        height: 135
        scale: tile.focused ? 1.06 : 1
        z: tile.focused ? 1 : 0
        Behavior on scale { NumberAnimation { duration: 160; easing.type: Easing.OutCubic } }
        opacity: tile.dead ? 0.45 : 1

        Rectangle { // the glow
            anchors.fill: parent
            anchors.margins: -7
            radius: 22
            color: "transparent"
            border.width: 6
            border.color: Qt.rgba(1, 1, 1, 0.18)
            visible: tile.focused
        }
        Rectangle {
            anchors.fill: parent
            radius: 16
            color: tile.color_ !== "" ? tile.color_ : Theme.control
            Behavior on color { ColorAnimation { duration: 300 } }
            border.width: tile.focused ? 3 : 0
            border.color: "white"
            clip: true
            Image {
                id: logo
                anchors.fill: parent
                anchors.margins: 18
                source: "image://art/iptv/" + tile.channelId
                sourceSize: Qt.size(400, 225)
                fillMode: Image.PreserveAspectFit
                asynchronous: true
            }
            Label { // no logo, or one that's gone: the name, large
                anchors.fill: parent
                anchors.margins: 12
                visible: logo.status !== Image.Ready || logo.implicitWidth <= 0
                text: tile.name
                color: Theme.textPrimary
                font.pixelSize: 22
                font.weight: Font.DemiBold
                wrapMode: Text.Wrap
                horizontalAlignment: Text.AlignHCenter
                verticalAlignment: Text.AlignVCenter
                elide: Text.ElideRight
                textFormat: Text.PlainText
            }
        }
    }
    Label {
        anchors { top: card.bottom; topMargin: 12; left: card.left; right: card.right }
        visible: tile.focused
        text: tile.name
        color: Theme.textPrimary
        elide: Text.ElideRight
        textFormat: Text.PlainText
    }

    MouseArea {
        id: area
        anchors.fill: card
        hoverEnabled: true
        acceptedButtons: Qt.LeftButton | Qt.RightButton
        cursorShape: Qt.PointingHandCursor
        onEntered: tile.hovered()
        onClicked: (mouse) => mouse.button === Qt.RightButton ? tile.menu() : tile.activated()
    }

    // Favourites: a star in the corner, while the tile is hovered or focused (F does the same); always there once starred.
    AbstractButton {
        id: star
        objectName: "tileStar" // DevHooks: OPENRAVE_STEPS click=tileStar
        anchors { top: card.top; right: card.right; margins: 8 }
        z: 2 // over the focused card, which rises (z 1) to grow over its neighbours
        width: 32
        height: 32
        visible: tile.starred || tile.focused || hovered || area.containsMouse
        hoverEnabled: true
        Accessible.name: tile.starred ? qsTr("Remove %1 from favourites").arg(tile.name) : qsTr("Add %1 to favourites").arg(tile.name)
        ToolTip.visible: hovered
        ToolTip.text: tile.starred ? qsTr("Remove from favourites (F)") : qsTr("Add to favourites (F)")
        ToolTip.delay: 500
        onClicked: Favorites.toggle("channel", tile.channelId, tile.info)
        background: Rectangle { radius: 16; color: Qt.rgba(0, 0, 0, star.hovered ? 0.6 : 0.4) }
        contentItem: IconImage {
            source: tile.starred ? "../../assets/icons/star-fill.svg" : "../../assets/icons/star.svg" // Phosphor "star"
            sourceSize: Qt.size(18, 18)
            color: "white"
        }
    }
}
