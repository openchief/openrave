import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Controls.impl // IconImage
import OpenRave

// A round previous/next arrow over pictures: fades in while `shown` (on hover), out when disabled.
AbstractButton {
    id: arrow
    property bool shown: false
    width: 44
    height: 44
    hoverEnabled: true
    opacity: shown && enabled ? 1 : 0
    visible: opacity > 0
    Behavior on opacity { NumberAnimation { duration: Theme.duration } }
    z: 2
    background: Rectangle {
        radius: width / 2
        color: arrow.hovered ? Theme.control : Qt.rgba(0, 0, 0, 0.7)
        border.width: 1
        border.color: Theme.gray500
    }
    contentItem: IconImage { source: arrow.icon.source; sourceSize: Qt.size(20, 20); color: Theme.textPrimary }
}
