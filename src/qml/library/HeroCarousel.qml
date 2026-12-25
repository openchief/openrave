import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Controls.impl // IconImage
import QtQuick.Layouts
import QtQuick.Window
import OpenRave

// The big picture at the top of a page: a few titles taking turns, each with its title logo, rank, facts and a way
// in. Changes every 8 seconds unless the mouse is on it; the dots pick one. Favourites adds IPTV channels:
// { media_type: "channel", id, name, countryName, flag, backdrop_path (a TMDB series of the same name, or "") }.
Item {
    id: hero
    property var items: [] // TMDB results, each with media_type and backdrop_path (or channels, above)
    property string rankLabel: "" // "#3 in trending this week": the rank is the position in the list
    property real sidePadding: 48
    property int current: 0
    property var logos: ({}) // "movie-603" → TMDB logo path
    signal open(string mediaType, int tmdbId)
    signal play(string channelId) // a channel's Watch
    // Available adds recordings: { media_type: "recording", id (its file), name, picture (a file URL), url, meta }.
    signal playFile(url file) // a recording's Play

    // English or language-free title logos; PNG first (the SVG ones don't all draw well).
    // A new list: stay on the slide showing, if it's still there (Favourites' list changes as you star things).
    property string currentKey: ""
    onCurrentChanged: currentKey = items[current] ? items[current].media_type + "-" + items[current].id : ""
    onItemsChanged: {
        const kept = items.findIndex((it) => it.media_type + "-" + it.id === currentKey)
        current = kept >= 0 ? kept : 0
        currentKey = items[current] ? items[current].media_type + "-" + items[current].id : "" // also when current stayed but the list changed
        for (const it of items) {
            if (!Features.movies || it.media_type === "channel" || it.media_type === "recording") continue // no TMDB logo for these
            const key = it.media_type + "-" + it.id
            if (key in logos) continue // asked already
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
            readonly property bool channel: modelData.media_type === "channel"
            readonly property bool recording: modelData.media_type === "recording"
            readonly property string logo: hero.logos[modelData.media_type + "-" + modelData.id] ?? ""
            readonly property string logoColor: channel && IptvClient.revision >= 0 ? IptvClient.logoColor(modelData.id) : ""
            readonly property color tint: logoColor !== "" ? logoColor : Theme.page
            // Pictures load only for this slide and the ones either side (the next to fade in): every slide's at once
            // held six full-screen pictures for as long as the page lived.
            readonly property int count: hero.items.length
            readonly property bool near: index === hero.current || index === (hero.current + 1) % count
                                         || index === (hero.current - 1 + count) % count
            anchors.fill: parent
            opacity: hero.current === index ? 1 : 0
            visible: opacity > 0
            Behavior on opacity { NumberAnimation { duration: 700; easing.type: Easing.InOutQuad } }

            // A channel with no picture of its own: its logo's colour fading into the page, as on the IPTV screen,
            // and the logo itself, large, on the right.
            Rectangle {
                anchors.fill: parent
                visible: slide.channel && !slide.modelData.backdrop_path
                gradient: Gradient {
                    GradientStop { position: 0; color: Qt.rgba(slide.tint.r, slide.tint.g, slide.tint.b, 0.7) }
                    GradientStop { position: 0.6; color: Qt.rgba(slide.tint.r, slide.tint.g, slide.tint.b, 0.25) }
                    GradientStop { position: 1; color: Theme.page }
                }
                Image {
                    anchors { right: parent.right; rightMargin: hero.width * 0.1; verticalCenter: parent.verticalCenter }
                    width: hero.width * 0.32
                    height: hero.height * 0.4
                    source: slide.channel && slide.near ? "image://art/iptv/" + slide.modelData.id : ""
                    sourceSize: Qt.size(800, 450)
                    fillMode: Image.PreserveAspectFit
                    asynchronous: true
                    Accessible.ignored: true
                }
            }
            Image {
                anchors.fill: parent
                // TMDB's 1280 px file even on a wider screen: it sits under two dark gradients and text, and the
                // original is several times bigger to fetch, decode and hold.
                source: !slide.near ? "" : slide.recording ? slide.modelData.picture
                        : slide.modelData.backdrop_path ? "image://art/title/w1280" + slide.modelData.backdrop_path : ""
                sourceSize.width: Math.min(1280, Math.ceil(hero.width * Screen.devicePixelRatio))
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

                Image { // a channel's logo, over its picture
                    id: channelLogo
                    visible: slide.channel && !!slide.modelData.backdrop_path && status === Image.Ready
                    Layout.maximumWidth: parent.width * 0.6
                    Layout.maximumHeight: Math.min(120, hero.height * 0.16)
                    Layout.preferredWidth: implicitWidth
                    Layout.preferredHeight: implicitHeight
                    source: slide.channel && slide.modelData.backdrop_path ? "image://art/iptv/" + slide.modelData.id : ""
                    sourceSize: Qt.size(600, 240)
                    fillMode: Image.PreserveAspectFit
                    horizontalAlignment: Image.AlignLeft
                    asynchronous: true
                    Accessible.name: slide.name
                }
                Image {
                    visible: slide.logo !== ""
                    Layout.maximumWidth: parent.width * 0.85
                    Layout.maximumHeight: Math.min(150, hero.height * 0.2)
                    Layout.preferredWidth: implicitWidth
                    Layout.preferredHeight: implicitHeight
                    source: slide.near && slide.logo !== "" ? "image://art/title/w500" + slide.logo : ""
                    sourceSize.width: 500
                    fillMode: Image.PreserveAspectFit
                    horizontalAlignment: Image.AlignLeft
                    asynchronous: true
                    Accessible.name: slide.name
                }
                Label {
                    visible: slide.logo === "" && !channelLogo.visible // a channel's name until its logo is in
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
                        text: slide.recording ? slide.modelData.meta
                            : slide.channel ? [qsTr("Live TV"), [slide.modelData.flag ?? "", slide.modelData.countryName ?? ""].join(" ").trim()]
                                              .filter((s) => s !== "").join("  ·  ")
                            : [(slide.modelData.release_date ?? slide.modelData.first_air_date ?? "").slice(0, 4),
                               slide.modelData.media_type === "tv" ? qsTr("Series") : qsTr("Movie")].filter((s) => s !== "").join("  ·  ")
                        textFormat: Text.PlainText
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
                    icon.source: slide.channel || slide.recording ? "../../assets/icons/play.svg" : "../../assets/icons/info.svg" // Phosphor "play-fill", "info"
                    text: slide.recording ? qsTr("Play") : slide.channel ? qsTr("Watch") : qsTr("More info")
                    onClicked: slide.recording ? hero.playFile(slide.modelData.url)
                               : slide.channel ? hero.play(slide.modelData.id) : hero.open(slide.modelData.media_type, slide.modelData.id)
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
