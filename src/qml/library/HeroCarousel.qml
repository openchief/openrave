import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Controls.impl // IconImage
import QtQuick.Layouts
import QtQuick.Window
import OpenRave

// The big picture at the top of a page: a few titles taking turns, each with its title logo, rank, facts and a way
// in. Changes every 8 seconds unless the mouse is on it; the dots pick one.
Item {
    id: hero
    property var items: [] // TMDB results, each with media_type and backdrop_path
    property string rankLabel: "" // "#3 in trending this week": the rank is the position in the list
    property real sidePadding: 48
    property int current: 0
    property var logos: ({}) // "movie-603" → TMDB logo path
    signal open(string mediaType, int tmdbId)

    // English or language-free title logos; PNG first (the SVG ones don't all draw well).
    onItemsChanged: {
        current = 0
        for (const it of items) {
            const key = it.media_type + "-" + it.id
            TmdbClient.get(it.media_type + "/" + it.id + "/images", { include_image_language: "en,null" }, 168, (data) => {
                if (!data || !data.logos || data.logos.length === 0) return
                const pick = data.logos.find((l) => l.file_path.endsWith(".png")) ?? data.logos[0]
                const next = Object.assign({}, hero.logos)
                next[key] = pick.file_path
                hero.logos = next
            })
        }
    }

    HoverHandler { id: hover }
    Timer {
        interval: 8000
        repeat: true
        running: hero.visible && hero.items.length > 1 && !hover.hovered
        onTriggered: hero.current = (hero.current + 1) % hero.items.length
    }

    Repeater {
        model: hero.items
        delegate: Item {
            id: slide
            required property var modelData
            required property int index
            readonly property string name: modelData.title ?? modelData.name ?? ""
            readonly property string logo: hero.logos[modelData.media_type + "-" + modelData.id] ?? ""
            anchors.fill: parent
            opacity: hero.current === index ? 1 : 0
            visible: opacity > 0
            Behavior on opacity { NumberAnimation { duration: 700; easing.type: Easing.InOutQuad } }

            Image {
                anchors.fill: parent
                // The full-size original only when the screen needs more than 1280 px.
                source: slide.modelData.backdrop_path
                        ? "image://art/title/" + (hero.width * Screen.devicePixelRatio > 1280 ? "original" : "w1280") + slide.modelData.backdrop_path
                        : ""
                sourceSize.width: Math.ceil(hero.width * Screen.devicePixelRatio)
                fillMode: Image.PreserveAspectCrop
                verticalAlignment: Image.AlignTop
                asynchronous: true
                opacity: status === Image.Ready ? 1 : 0
                Behavior on opacity { NumberAnimation { duration: Theme.duration } }
            }
            // Dark on the left for the text, and into the page at the bottom.
            Rectangle {
                anchors.fill: parent
                gradient: Gradient {
                    orientation: Gradient.Horizontal
                    GradientStop { position: 0; color: Qt.rgba(0, 0, 0, 0.92) }
                    GradientStop { position: 0.35; color: Qt.rgba(0, 0, 0, 0.6) }
                    GradientStop { position: 0.7; color: "transparent" }
                }
            }
            Rectangle {
                anchors.fill: parent
                gradient: Gradient {
                    GradientStop { position: 0; color: Qt.rgba(0, 0, 0, 0.5) } // under the header
                    GradientStop { position: 0.2; color: "transparent" }
                    GradientStop { position: 0.7; color: "transparent" }
                    GradientStop { position: 1; color: Theme.page }
                }
            }

            ColumnLayout {
                anchors { left: parent.left; leftMargin: hero.sidePadding; bottom: parent.bottom; bottomMargin: hero.height * 0.14 }
                width: Math.min(560, hero.width * 0.42)
                spacing: 14

                Image {
                    visible: slide.logo !== ""
                    Layout.maximumWidth: parent.width * 0.85
                    Layout.maximumHeight: Math.min(150, hero.height * 0.2)
                    Layout.preferredWidth: implicitWidth
                    Layout.preferredHeight: implicitHeight
                    source: slide.logo !== "" ? "image://art/title/w500" + slide.logo : ""
                    sourceSize.width: 500
                    fillMode: Image.PreserveAspectFit
                    horizontalAlignment: Image.AlignLeft
                    asynchronous: true
                    Accessible.name: slide.name
                }
                Label {
                    visible: slide.logo === ""
                    Layout.fillWidth: true
                    text: slide.name
                    color: Theme.textPrimary
                    font.pixelSize: 44
                    font.weight: Font.DemiBold
                    wrapMode: Text.Wrap
                    maximumLineCount: 2
                    elide: Text.ElideRight
                    textFormat: Text.PlainText
                }
                RowLayout {
                    visible: hero.rankLabel !== ""
                    spacing: 8
                    IconImage { source: "../../assets/icons/trend-up.svg"; sourceSize: Qt.size(20, 20); color: Theme.accent } // Phosphor "trend-up"
                    Label {
                        text: "#" + (slide.index + 1) + " " + hero.rankLabel
                        color: Theme.accent
                        font.weight: Font.DemiBold
                    }
                }
                RowLayout {
                    spacing: 10
                    Label {
                        text: [(slide.modelData.release_date ?? slide.modelData.first_air_date ?? "").slice(0, 4),
                               slide.modelData.media_type === "tv" ? qsTr("Series") : qsTr("Movie")].filter((s) => s !== "").join("  ·  ")
                        color: Theme.gray300
                    }
                    IconImage {
                        visible: slide.modelData.vote_average > 0
                        source: "../../assets/icons/star-fill.svg" // Phosphor "star-fill"
                        sourceSize: Qt.size(14, 14)
                        color: Theme.olive500
                    }
                    Label {
                        visible: slide.modelData.vote_average > 0
                        text: Number(slide.modelData.vote_average).toFixed(1)
                        color: Theme.gray300
                    }
                }
                Label {
                    Layout.fillWidth: true
                    text: slide.modelData.overview ?? ""
                    color: Theme.textSecondary
                    wrapMode: Text.Wrap
                    maximumLineCount: 3
                    elide: Text.ElideRight
                    textFormat: Text.PlainText
                    lineHeight: 1.15
                }
                FlatButton {
                    Layout.topMargin: 6
                    accent: true
                    icon.source: "../../assets/icons/info.svg" // Phosphor "info"
                    text: qsTr("More info")
                    onClicked: hero.open(slide.modelData.media_type, slide.modelData.id)
                }
            }
        }
    }

    // Previous / next on hover, wrapping around (hovering also holds the timer, so a click isn't overtaken).
    NavArrow {
        anchors { left: parent.left; leftMargin: 16; verticalCenter: parent.verticalCenter }
        shown: hover.hovered && hero.items.length > 1
        icon.source: "../../assets/icons/caret-left.svg" // Phosphor "caret-left"
        Accessible.name: qsTr("Previous")
        onClicked: hero.current = (hero.current - 1 + hero.items.length) % hero.items.length
    }
    NavArrow {
        anchors { right: parent.right; rightMargin: 16; verticalCenter: parent.verticalCenter }
        shown: hover.hovered && hero.items.length > 1
        icon.source: "../../assets/icons/caret-right.svg" // Phosphor "caret-right"
        Accessible.name: qsTr("Next")
        onClicked: hero.current = (hero.current + 1) % hero.items.length
    }

    // Which one is showing; click to jump.
    Row {
        anchors { horizontalCenter: parent.horizontalCenter; bottom: parent.bottom; bottomMargin: hero.height * 0.06 }
        spacing: 8
        visible: hero.items.length > 1
        Repeater {
            model: hero.items.length
            delegate: Rectangle {
                required property int index
                width: hero.current === index ? 22 : 7
                height: 7
                radius: 3.5
                color: hero.current === index ? Theme.textPrimary : Theme.gray500
                Behavior on width { NumberAnimation { duration: Theme.duration } }
                TapHandler { onTapped: hero.current = parent.index }
                HoverHandler { cursorShape: Qt.PointingHandCursor }
            }
        }
    }
}
