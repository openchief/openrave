import QtQuick
import QtQuick.Controls.Basic
import OpenRave

// Text field with only a bottom line (.search-field input): no box, transparent background.
TextField {
    id: control

    leftPadding: 0
    rightPadding: 0
    topPadding: 8
    bottomPadding: 8
    color: Theme.textPrimary
    placeholderTextColor: Theme.textTertiary
    selectionColor: Theme.controlHover
    selectedTextColor: Theme.textPrimary
    font.family: Theme.fontFamily
    font.pixelSize: Theme.fontBody

    background: Item {
        implicitWidth: 200
        implicitHeight: 38
        Rectangle {
            anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
            height: control.activeFocus ? 2 : 1
            color: control.activeFocus ? Theme.focusRing : Theme.divider
            Behavior on color { ColorAnimation { duration: Theme.duration; easing.type: Theme.easing } }
        }
    }
}
