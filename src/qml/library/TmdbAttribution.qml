import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import OpenRave

// TMDB's terms: their logo and this notice wherever their data is shown; the logo smaller than ours.
RowLayout {
    spacing: 12
    Image {
        source: "../../assets/images/tmdb-logo.svg"
        sourceSize.height: 12
        Accessible.name: "TMDB"
    }
    Label {
        Layout.fillWidth: true
        text: qsTr("This product uses the TMDB API but is not endorsed or certified by TMDB.")
        color: Theme.textTertiary
        font.pixelSize: Theme.fontSmall
        wrapMode: Text.Wrap
    }
}
