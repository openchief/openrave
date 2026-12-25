import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import OpenRave

// Favourites (the header's star): a hero of everything starred, newest first, then rows of Movies, Series and
// Channels. Built from what was saved with each (Favorites), so it opens offline and without a TMDB key. A channel
// in the hero gets the backdrop of a TMDB series with exactly its name, if there is one; otherwise its logo's colour.
// (Only here: the IPTV screen itself never asks TMDB.)
Flickable {
    id: page
    property real sidePadding: 48
    readonly property bool hasHero: heroView.visible // the header stays see-through over it
    signal open(string mediaType, int tmdbId)
    signal playChannel(string channelId)

    contentHeight: column.implicitHeight
    boundsBehavior: Flickable.StopAtBounds
    ScrollBar.vertical: ScrollBar {}

    readonly property real cardWidth: Math.max(220, (width - 2 * sidePadding - 5 * 16) / 6)

    function asTitle(f) { return Object.assign({}, f, { id: Number(f.id), media_type: f.kind }) }
    // Each kind only in a build that has it (movies, IPTV): one saved by a fuller build stays saved, just not shown.
    readonly property var movies: Features.movies ? Favorites.items.filter((f) => f.kind === "movie").map(asTitle) : []
    readonly property var series: Features.movies ? Favorites.items.filter((f) => f.kind === "tv").map(asTitle) : []
    readonly property var channels: Features.iptv ? Favorites.items.filter((f) => f.kind === "channel") : []

    // Channel id → the TMDB series named exactly like it. Searched once per channel (kept a week by TMDB's cache);
    // set only for a match, so the hero list changes only when there's a picture to show.
    property var matches: ({})
    property var asked: ({}) // channels searched already; not bound to anything
    function plain(s) { return (s ?? "").toLowerCase().replace(/[^a-z0-9À-￿]+/g, "") }
    function matchChannels() {
        if (!Features.movies) return // the pictures come from TMDB
        for (const c of channels) {
            if (asked[c.id]) continue
            asked[c.id] = true
            const id = c.id, name = c.name ?? ""
            const set = (value) => { const m = Object.assign({}, page.matches); m[id] = value; page.matches = m }
            if (plain(name) === "") continue
            TmdbClient.get("search/tv", { query: name }, 168, (data) => {
                const top = data?.results?.[0]
                const same = top && top.backdrop_path && (plain(top.name) === plain(name) || plain(top.original_name) === plain(name))
                if (same) set(top)
            })
        }
    }
    onChannelsChanged: matchChannels()
    // The IPTV catalogue isn't loaded for this: starred channels' logos and colours come from disk (ArtworkProvider
    // loads it only for a logo never fetched), and playing one loads it then (MpvPlayer::loadChannel).
    Component.onCompleted: matchChannels()

    // Newest first, mixed: titles with a backdrop, and every channel (the carousel reads each channel's colour itself).
    readonly property var heroItems: Favorites.items
        .filter((f) => f.kind === "channel" ? Features.iptv : Features.movies && !!f.backdrop_path)
        .slice(0, 8)
        .map((f) => f.kind !== "channel" ? asTitle(f) : {
            media_type: "channel", id: f.id, name: f.name ?? f.id, countryName: f.countryName ?? "", flag: f.flag ?? "",
            backdrop_path: page.matches[f.id]?.backdrop_path ?? "" })

    ColumnLayout {
        id: column
        width: page.width
        spacing: 36

        HeroCarousel {
            id: heroView
            Layout.fillWidth: true
            Layout.preferredHeight: Math.max(460, Math.min(page.height * 0.82, page.width * 0.56))
            visible: items.length > 0
            items: page.heroItems
            sidePadding: page.sidePadding
            onOpen: (type, id) => page.open(type, id)
            onPlay: (channelId) => page.playChannel(channelId)
        }

        EmptyState {
            visible: page.heroItems.length + page.movies.length + page.series.length + page.channels.length === 0
            Layout.fillWidth: true
            Layout.preferredHeight: page.height
            title: qsTr("No favourites yet")
            text: Features.iptv && Features.movies ? qsTr("Star a movie or series on its page, or a channel on the IPTV screen (F, or in its list of streams).")
                  : Features.iptv ? qsTr("Star a channel on the IPTV screen (F, or in its list of streams) to keep it here.")
                  : Features.movies ? qsTr("Star a movie or series on its page to keep it here.")
                  : qsTr("Nothing in this build can be starred yet.")
        }

        MediaRow {
            Layout.fillWidth: true
            title: qsTr("Movies")
            mediaType: "movie"
            results: page.movies
            cardWidth: page.cardWidth
            sidePadding: page.sidePadding
            onOpen: (type, id) => page.open(type, id)
        }
        MediaRow {
            Layout.fillWidth: true
            title: qsTr("Series")
            mediaType: "tv"
            results: page.series
            cardWidth: page.cardWidth
            sidePadding: page.sidePadding
            onOpen: (type, id) => page.open(type, id)
        }
        MediaRow {
            Layout.fillWidth: true
            Layout.bottomMargin: 32
            title: qsTr("Channels")
            results: page.channels
            cardWidth: page.cardWidth
            sidePadding: page.sidePadding
            // A channel: its logo on its colour, as on the IPTV screen. Click to watch.
            card: Component {
                AbstractButton {
                    id: channelCard
                    objectName: "favoriteChannel" // DevHooks: click=favoriteChannel (the first one: watches it)
                    required property var modelData
                    readonly property string tint: IptvClient.revision >= 0 ? IptvClient.logoColor(modelData.id) : ""
                    y: 12
                    width: page.cardWidth
                    height: width * 9 / 16
                    hoverEnabled: true
                    Accessible.name: modelData.name ?? modelData.id
                    scale: hovered || visualFocus ? 1.05 : 1
                    z: hovered || visualFocus ? 1 : 0
                    Behavior on scale { NumberAnimation { duration: Theme.duration; easing.type: Theme.easing } }
                    onClicked: page.playChannel(modelData.id)
                    background: Rectangle {
                        radius: Theme.radiusTile
                        color: channelCard.tint !== "" ? channelCard.tint : Theme.surface
                        border.width: 2
                        border.color: channelCard.hovered || channelCard.visualFocus ? Theme.focusRing : "transparent"
                    }
                    contentItem: Item {
                        Image {
                            anchors { fill: parent; margins: 22; bottomMargin: 34 }
                            source: "image://art/iptv/" + channelCard.modelData.id
                            sourceSize: Qt.size(400, 225)
                            fillMode: Image.PreserveAspectFit
                            asynchronous: true
                        }
                        Label {
                            anchors { left: parent.left; right: parent.right; bottom: parent.bottom; margins: 12 }
                            text: [channelCard.modelData.name ?? "", channelCard.modelData.flag ?? ""].join(" ").trim()
                            color: Theme.textPrimary
                            font.weight: Font.DemiBold
                            elide: Text.ElideRight
                            textFormat: Text.PlainText
                            style: Text.Outline // readable on any logo colour
                            styleColor: Qt.rgba(0, 0, 0, 0.35)
                        }
                    }
                }
            }
        }
    }
}
