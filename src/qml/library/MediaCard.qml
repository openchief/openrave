import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import OpenRave

// A title as a wide backdrop card: the picture, its name on a fade, and a corner badge for new or upcoming titles
// (or, in Available, ones whose files are missing).
AbstractButton {
    id: card
    required property var item // a TMDB result
    property string mediaType: item.media_type ?? "movie"
    readonly property string name: item.title ?? item.name ?? ""
    readonly property string date: item.release_date ?? item.first_air_date ?? ""
    readonly property string badge: {
        if (item.missing) return qsTr("MISSING") // Available: its linked files were moved or deleted
        if (date === "") return ""
        const days = (new Date(date) - new Date()) / 86400000
        return days > 0 ? qsTr("COMING SOON") : days > -30 ? qsTr("NEW") : ""
    }

    implicitWidth: 300
    implicitHeight: width * 9 / 16
    hoverEnabled: true
    Accessible.name: name
    scale: hovered || visualFocus ? 1.05 : 1
    z: hovered || visualFocus ? 1 : 0 // grows over its neighbours
    Behavior on scale { NumberAnimation { duration: Theme.duration; easing.type: Theme.easing } }

    background: Rectangle { radius: Theme.radiusTile; color: Theme.surface }

    contentItem: Item {
        RoundImage {
            anchors.fill: parent
            // TMDB's 300 px file when the card needs no more, else 780 (decoded at the card's own size either way).
            source: card.item.backdrop_path ? "image://art/title/" + (width * Screen.devicePixelRatio <= 300 ? "w300" : "w780") + card.item.backdrop_path : ""
        }
        // Fade under the name, so it reads on any picture.
        Rectangle {
            anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
            height: parent.height * 0.6
            radius: Theme.radiusTile
            gradient: Gradient {
                GradientStop { position: 0; color: "transparent" }
                GradientStop { position: 1; color: Qt.rgba(0, 0, 0, 0.85) }
            }
        }
        ColumnLayout {
            anchors { left: parent.left; right: parent.right; bottom: parent.bottom; margins: 12 }
            spacing: 2
            Label {
                Layout.fillWidth: true
                text: card.name
                color: Theme.textPrimary
                font.weight: Font.DemiBold
                elide: Text.ElideRight
                textFormat: Text.PlainText
            }
            Label {
                text: [card.date.slice(0, 4), card.mediaType === "tv" ? qsTr("Series") : qsTr("Movie")].filter((s) => s !== "").join(" · ")
                color: Theme.gray300
                font.pixelSize: Theme.fontSmall
            }
        }
        Rectangle {
            visible: card.badge !== ""
            anchors { top: parent.top; right: parent.right; margins: 8 }
            width: badgeText.implicitWidth + 12
            height: badgeText.implicitHeight + 4
            radius: 4
            color: Theme.accent
            Label {
                id: badgeText
                anchors.centerIn: parent
                text: card.badge
                color: Theme.onAccent
                font.pixelSize: 10
                font.weight: Font.DemiBold
            }
        }
        // Hover and keyboard focus ring.
        Rectangle {
            anchors.fill: parent
            radius: Theme.radiusTile
            color: "transparent"
            border.width: 2
            border.color: Theme.focusRing
            opacity: card.hovered || card.visualFocus ? 1 : 0
            Behavior on opacity { NumberAnimation { duration: Theme.duration } }
        }
    }
}
