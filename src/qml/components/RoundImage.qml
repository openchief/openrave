import QtQuick
import QtQuick.Window
import OpenRave

// Artwork cropped to fill, with rounded corners, fading in once loaded. The artwork provider crops and rounds it as it
// decodes (image://art/round<r>/...), at the size shown: one plain texture, no mask or offscreen pass per picture.
Item {
    id: root
    property string source: "" // image://art/<kind>/<size>/<file>, or "" for none
    property real radius: Theme.radiusTile
    readonly property alias status: image.status
    // Decoded at the size shown, in steps of 32 device pixels so resizing the window doesn't decode at every pixel.
    readonly property int pixelWidth: Math.ceil(width * Screen.devicePixelRatio / 32) * 32
    readonly property int pixelHeight: width > 0 ? Math.round(pixelWidth * height / width) : 0

    Image {
        id: image
        anchors.fill: parent
        source: root.source.startsWith("image://art/") && root.pixelWidth > 0 && root.pixelHeight > 0
                ? "image://art/round" + Math.round(root.radius * root.pixelWidth / root.width) + "/" + root.source.slice(12) : ""
        sourceSize: Qt.size(root.pixelWidth, root.pixelHeight)
        asynchronous: true
        opacity: status === Image.Ready ? 1 : 0
        Behavior on opacity { NumberAnimation { duration: Theme.duration } }
    }
}
