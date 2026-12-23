import QtQuick
import QtQuick.Controls.Basic
import OpenRave

// An on/off setting: its label on the left, a mint switch on the right. Applies at once (no Save).
Switch {
    id: control
    leftPadding: 0
    opacity: enabled ? 1 : 0.4
    contentItem: Label {
        text: control.text
        color: Theme.textSecondary
        verticalAlignment: Text.AlignVCenter
        rightPadding: control.indicator.width + 12
        wrapMode: Text.Wrap
    }
    indicator: Rectangle {
        x: control.width - width
        anchors.verticalCenter: parent.verticalCenter
        implicitWidth: 40
        implicitHeight: 22
        radius: height / 2
        color: control.checked ? Theme.accent : Theme.control
        border.width: control.visualFocus ? 2 : 0
        border.color: Theme.focusRing
        Behavior on color { ColorAnimation { duration: Theme.duration } }
        Rectangle {
            x: control.checked ? parent.width - width - 3 : 3
            anchors.verticalCenter: parent.verticalCenter
            width: 16
            height: 16
            radius: 8
            color: control.checked ? Theme.page : Theme.textPrimary
            Behavior on x { NumberAnimation { duration: Theme.duration; easing.type: Theme.easing } }
        }
    }
}
