import QtQuick
import QtQuick.Controls

ApplicationWindow {
    // Size used when the user un-maximizes on desktop.
    width: 1024
    height: 640
    // Desktop: maximized. Android/iOS: fills the screen with status bar kept, like other apps.
    // True FullScreen (hides system bars) is for video playback only.
    visibility: Window.Maximized
    title: "OpenRave"

    Label {
        anchors.centerIn: parent
        text: "OpenRave"
        font.pixelSize: 32
    }
}
