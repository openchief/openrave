import QtQuick
import QtQuick.Controls.Basic
import OpenRave

// A player's position bar. Follows `playhead` except while dragged; `seek` fires on release.
Slider {
    id: seekBar
    property real playhead: 0
    property real duration: 0
    signal seek(real seconds)

    from: 0
    to: Math.max(duration, 1)
    Binding on value { value: seekBar.playhead; when: !seekBar.pressed }
    onPressedChanged: if (!pressed) seek(value)
    Accessible.name: qsTr("Position")
    background: Rectangle {
        x: seekBar.leftPadding
        y: seekBar.topPadding + seekBar.availableHeight / 2 - height / 2
        width: seekBar.availableWidth
        height: seekBar.hovered || seekBar.pressed ? 6 : 4
        radius: height / 2
        color: Qt.rgba(1, 1, 1, 0.25)
        Rectangle { width: seekBar.visualPosition * parent.width; height: parent.height; radius: parent.radius; color: Theme.accent }
    }
    handle: Rectangle {
        x: seekBar.leftPadding + seekBar.visualPosition * (seekBar.availableWidth - width)
        y: seekBar.topPadding + seekBar.availableHeight / 2 - height / 2
        implicitWidth: 14
        implicitHeight: 14
        radius: 7
        color: "white"
        visible: seekBar.enabled && (seekBar.hovered || seekBar.pressed || seekBar.visualFocus)
    }
}
