import QtQuick

// The OpenRave mark as a loading indicator (the players, while something opens): the logo dimmed, with a band of light
// sweeping through it, again and again. Runs only while visible.
Item {
    id: loader
    property real size: 88
    implicitWidth: size
    implicitHeight: size

    Image { // the mark, at rest
        anchors.fill: parent
        source: "../../assets/images/logo.svg"
        sourceSize: Qt.size(loader.size * 2, loader.size * 2)
        fillMode: Image.PreserveAspectFit
        opacity: 0.25
    }
    // The light: a soft wide band and a bright narrow one, each showing the full-strength mark through it.
    Repeater {
        model: [{ width: 0.55, strength: 0.45 }, { width: 0.22, strength: 1 }]
        delegate: Item {
            id: band
            required property var modelData
            width: loader.width * modelData.width
            height: loader.height
            clip: true
            opacity: modelData.strength
            Image {
                x: -band.x
                width: loader.width
                height: loader.height
                source: "../../assets/images/logo.svg"
                sourceSize: Qt.size(loader.size * 2, loader.size * 2)
                fillMode: Image.PreserveAspectFit
            }
            NumberAnimation on x {
                from: -band.width
                to: loader.width
                duration: 1400
                loops: Animation.Infinite
                easing.type: Easing.InOutSine
                running: loader.visible
            }
        }
    }
}
