import QtQuick
import QtQuick.Controls.Basic

// Flat button (.flat-button): gray, 6px corners. `accent` makes it the mint primary action.
Button {
    id: control
    property bool accent: false

    topPadding: 8
    bottomPadding: 8
    leftPadding: 24
    rightPadding: 24
    hoverEnabled: true
    font.family: Theme.fontFamily
    font.pixelSize: Theme.fontBody
    font.weight: accent ? Font.DemiBold : Font.Normal
    opacity: enabled ? 1 : 0.4

    contentItem: Text {
        text: control.text
        font: control.font
        color: control.accent ? Theme.onAccent : Theme.textSecondary
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
    }

    background: Rectangle {
        implicitHeight: 38
        radius: Theme.radiusButton
        color: control.accent
               ? (control.down ? Qt.darker(Theme.accent, 1.2) : control.hovered ? Qt.lighter(Theme.accent, 1.1) : Theme.accent)
               : (control.hovered || control.down ? Theme.controlHover : Theme.control)
        Behavior on color { ColorAnimation { duration: Theme.duration; easing.type: Theme.easing } }

        // Focus: 0 0 0 2px surface, 0 0 0 4px gray-300
        Rectangle {
            anchors.fill: parent
            anchors.margins: -4
            radius: Theme.radiusButton + 4
            color: "transparent"
            border.width: 2
            border.color: Theme.focusRing
            visible: control.visualFocus
        }
    }
}
