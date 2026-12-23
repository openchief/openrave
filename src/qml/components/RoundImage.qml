import QtQuick
import QtQuick.Effects
import OpenRave

// An image cropped to fill, with rounded corners (Image itself can't round them). Fades in once loaded.
Item {
    id: root
    property alias source: image.source
    property alias sourceSize: image.sourceSize
    property alias status: image.status
    property real radius: Theme.radiusTile

    Image {
        id: image
        anchors.fill: parent
        fillMode: Image.PreserveAspectCrop
        asynchronous: true
        visible: false
    }
    MultiEffect {
        anchors.fill: parent
        source: image
        maskEnabled: true
        maskSource: mask
        maskThresholdMin: 0.5
        maskSpreadAtMin: 1
        opacity: image.status === Image.Ready ? 1 : 0
        Behavior on opacity { NumberAnimation { duration: Theme.duration } }
    }
    Item {
        id: mask
        anchors.fill: parent
        layer.enabled: true
        visible: false
        Rectangle { anchors.fill: parent; radius: root.radius; color: "black" }
    }
}
