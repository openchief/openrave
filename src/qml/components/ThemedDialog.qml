import QtQuick
import QtQuick.Controls.Basic
import OpenRave

// Modal dialog on the app surface with a 1px divider border and a large title.
Dialog {
    id: control

    anchors.centerIn: Overlay.overlay
    modal: true
    padding: 24
    topPadding: 8
    font.family: Theme.fontFamily

    background: Rectangle {
        color: Theme.surface
        radius: Theme.radiusTile
        border.width: 1
        border.color: Theme.divider
    }

    header: Label {
        text: control.title
        textFormat: Text.PlainText
        visible: text !== ""
        padding: 24
        bottomPadding: 8
        color: Theme.textPrimary
        font.family: Theme.fontFamily
        font.pixelSize: Theme.fontTitle
        font.weight: Font.DemiBold
        elide: Label.ElideRight
    }

    Overlay.modal: Rectangle { color: "#b3000000" }

    enter: Transition { NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Theme.duration; easing.type: Theme.easing } }
    exit: Transition { NumberAnimation { property: "opacity"; from: 1; to: 0; duration: Theme.duration; easing.type: Theme.easing } }
}
