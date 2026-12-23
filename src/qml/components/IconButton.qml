import QtQuick
import QtQuick.Controls.Basic
import OpenRave

// Round outline icon button (.icon-button in the reference): fills and gains a ring on hover or focus.
Button {
    id: control
    property bool large: false

    implicitWidth: large ? Theme.iconButtonLarge : Theme.iconButton
    implicitHeight: implicitWidth
    padding: 0
    display: AbstractButton.IconOnly
    icon.width: large ? 22 : 18
    icon.height: large ? 22 : 18
    icon.color: Theme.textPrimary
    hoverEnabled: true

    background: Rectangle {
        radius: width / 2
        color: control.hovered || control.visualFocus || control.down || control.checked ? Theme.controlHover : "transparent"
        border.width: 1
        border.color: Theme.gray500
        Behavior on color { ColorAnimation { duration: Theme.duration; easing.type: Theme.easing } }

        // box-shadow: 0 0 0 4px surface, 0 0 0 5px tertiary
        Rectangle {
            anchors.fill: parent
            anchors.margins: -5
            radius: width / 2
            color: "transparent"
            border.width: 1
            border.color: Theme.textTertiary
            opacity: control.hovered || control.visualFocus ? 1 : 0
            Behavior on opacity { NumberAnimation { duration: Theme.duration; easing.type: Theme.easing } }
        }
    }
}
