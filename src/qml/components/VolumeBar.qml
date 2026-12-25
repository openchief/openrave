import QtQuick
import QtQuick.Controls.Basic
import OpenRave

// A volume slider: shows 0 while muted, and moving it up unmutes. Its target has volume (0-100) and muted: the player,
// or (casting) the TV's.
Slider {
    id: volumeBar
    required property QtObject target

    from: 0
    to: 100
    Binding on value { value: volumeBar.target.muted ? 0 : volumeBar.target.volume; when: !volumeBar.pressed }
    onMoved: { target.volume = value; if (target.muted && value > 0) target.muted = false }
    Accessible.name: qsTr("Volume")
    background: Rectangle {
        x: volumeBar.leftPadding
        y: volumeBar.topPadding + volumeBar.availableHeight / 2 - height / 2
        width: volumeBar.availableWidth
        height: 4
        radius: 2
        color: Qt.rgba(1, 1, 1, 0.25)
        Rectangle { width: volumeBar.visualPosition * parent.width; height: parent.height; radius: 2; color: "white" }
    }
    handle: Rectangle {
        x: volumeBar.leftPadding + volumeBar.visualPosition * (volumeBar.availableWidth - width)
        y: volumeBar.topPadding + volumeBar.availableHeight / 2 - height / 2
        implicitWidth: 12
        implicitHeight: 12
        radius: 6
        color: "white"
    }
}
