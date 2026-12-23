import QtQuick
import QtQuick.Controls.Basic
import OpenRave

// A round icon button for a player's control bar, white on the video.
ToolButton {
    id: b
    property string tip
    implicitWidth: 40
    implicitHeight: 40
    padding: 0
    display: AbstractButton.IconOnly
    icon.width: 22
    icon.height: 22
    icon.color: !enabled ? Theme.textTertiary : checked ? Theme.accent : "white"
    hoverEnabled: true
    Accessible.name: tip
    ToolTip.visible: hovered && tip !== ""
    ToolTip.text: tip
    ToolTip.delay: 500
    background: Rectangle {
        radius: width / 2
        color: b.down ? Qt.rgba(1, 1, 1, 0.25) : b.hovered || b.visualFocus ? Qt.rgba(1, 1, 1, 0.12) : "transparent"
    }
}
