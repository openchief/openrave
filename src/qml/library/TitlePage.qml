import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Controls.impl // IconImage
import QtQuick.Layouts
import QtQuick.Window
import OpenRave

// One movie or series: backdrop, title logo, facts, overview, cast, seasons, and more like it.
Flickable {
    id: page
    required property string mediaType // "movie" or "tv"
    required property int tmdbId
    property real sidePadding: 48
    property var details: null
    property string logo: ""
    property var collection: null // a movie's collection: { name, parts: [movies by release date] }
    // Series: the season whose episodes are listed (its season_number; -1 before details), and those episodes.
    property int season: -1
    property var episodes: []
    property bool episodesLoading: false
    readonly property var seasons: (details?.seasons ?? []).filter((s) => s.season_number > 0 || s.episode_count > 0)
    onSeasonChanged: {
        episodes = []
        if (season < 0) return
        episodesLoading = true
        const asked = season
        TmdbClient.get("tv/" + tmdbId + "/season/" + season, {}, 24, (data) => {
            if (page.season !== asked) return // another season was picked meanwhile
            page.episodesLoading = false
            page.episodes = data?.episodes ?? []
        })
    }
    property string error: ""
    property bool backgroundMuted: true // the background trailer's sound, off until asked for
    property bool backgroundTrailers: true // Settings: play trailers behind the backdrop at all
    property bool mainBusy: false // a room, or anything playing in the main player: no background trailer meanwhile
    property bool webVideo: false // Settings: web videos at all; off, no trailer is offered or played
    property bool trailerOpened: false // Watch trailer was pressed: no background trailer until the page shows anew
    property bool scrolledAway: false // scrolled down the page: the same, the trailer fading back to the backdrop
    // Shown anew: start over, unless it comes back scrolled down (e.g. from a "More like this" title).
    onVisibleChanged: if (visible) { trailerOpened = false; scrolledAway = contentY - originY > 40 }
    onContentYChanged: if (contentY - originY > 40) scrolledAway = true
    readonly property bool hasHero: true
    signal open(string mediaType, int tmdbId)
    signal playTrailer(string videoId, string title, var player) // player: the background one to reuse, or null
    signal playFile(url file) // a linked file on this computer
    // Files linked to this title (Available): LinkMenu.qml, loaded by name so builds without it don't hold it; else null.
    readonly property var links: linkLoader.item
    readonly property int linkedHere: links?.present.length ?? 0 // linked files still on disk
    Loader {
        id: linkLoader
        Component.onCompleted: if (Features.available) setSource("LinkMenu.qml", { page: page })
    }
    function watchTrailer() { // the Watch trailer button (and DevHooks: OPENRAVE_WATCH_TRAILER)
        if (trailer === "") return
        trailerOpened = true // the background one stops: no two trailers at once
        // Reuse the background player and the trailer it has cached, if it got that far.
        const cached = video.item && video.item.error === "" ? video.item : null
        playTrailer(trailer, name, cached)
    }

    contentHeight: column.implicitHeight
    boundsBehavior: Flickable.StopAtBounds
    ScrollBar.vertical: ScrollBar {}

    readonly property string name: details ? (details.title ?? details.name ?? "") : ""
    readonly property string year: details ? (details.release_date ?? details.first_air_date ?? "").slice(0, 4) : ""
    // The US rating (PG-13, TV-MA): TMDB has one per country, and the US one is nearly always there.
    readonly property string certification: {
        if (!details) return ""
        if (mediaType === "movie") {
            const us = (details.release_dates?.results ?? []).find((r) => r.iso_3166_1 === "US")
            return us ? (us.release_dates.find((d) => d.certification !== "")?.certification ?? "") : ""
        }
        return (details.content_ratings?.results ?? []).find((r) => r.iso_3166_1 === "US")?.rating ?? ""
    }
    readonly property string length: {
        if (!details) return ""
        if (mediaType === "movie")
            return details.runtime > 0 ? (details.runtime >= 60 ? Math.floor(details.runtime / 60) + "h " : "") + details.runtime % 60 + "m" : ""
        const n = details.number_of_seasons ?? 0
        return n === 1 ? qsTr("1 season") : qsTr("%1 seasons").arg(n)
    }
    // The video ID of the best trailer TMDB lists: an official English trailer first, then any trailer, then a
    // teaser. Only IDs in the 11-character form the resolver takes (resolver/resolve.mjs); other hosts use other forms.
    readonly property string trailer: {
        if (!webVideo) return ""
        const videos = (details?.videos?.results ?? []).filter((v) => /^[A-Za-z0-9_-]{11}$/.test(v.key ?? ""))
        const rank = (v) => (v.type === "Trailer" ? 0 : v.type === "Teaser" ? 4 : 8) + (v.official ? 0 : 2) + (v.iso_639_1 === "en" ? 0 : 1)
        const best = videos.filter((v) => v.type === "Trailer" || v.type === "Teaser").sort((a, b) => rank(a) - rank(b))[0]
        return best?.key ?? ""
    }
    readonly property string people: {
        if (!details) return ""
        if (mediaType === "tv")
            return (details.created_by ?? []).map((p) => p.name).join(", ")
        return (details.credits?.crew ?? []).filter((c) => c.job === "Director").map((c) => c.name).join(", ")
    }

    Component.onCompleted: TmdbClient.get(mediaType + "/" + tmdbId, {
        append_to_response: mediaType === "movie" ? "credits,images,release_dates,videos" : "credits,images,content_ratings,videos",
        include_image_language: "en,null"
    }, 168, (data, error) => {
        if (!data) { page.error = error; return }
        const logos = data.images?.logos ?? []
        page.logo = (logos.find((l) => l.file_path.endsWith(".png")) ?? logos[0])?.file_path ?? ""
        // Kept for the page's life (and pages stack up): just what it shows, not every image, crew member and
        // country's rating TMDB sends along.
        const us = (r) => r.iso_3166_1 === "US"
        const kept = Object.assign({}, data, {
            images: undefined,
            credits: { cast: (data.credits?.cast ?? []).slice(0, 24), crew: (data.credits?.crew ?? []).filter((c) => c.job === "Director") },
            release_dates: { results: (data.release_dates?.results ?? []).filter(us) },
            content_ratings: { results: (data.content_ratings?.results ?? []).filter(us) }
        })
        page.details = kept
        // Series: open on the first regular season (season 0 is "Specials"), or whatever there is.
        if (page.mediaType === "tv" && page.seasons.length > 0)
            page.season = (page.seasons.find((s) => s.season_number > 0) ?? page.seasons[0]).season_number
        // Part of a series of films: all of them, in release order (unreleased, undated ones last).
        const set = data.belongs_to_collection
        if (page.mediaType === "movie" && set?.id)
            TmdbClient.get("collection/" + set.id, {}, 168, (c) => {
                const parts = (c?.parts ?? []).slice().sort((a, b) =>
                    (a.release_date || "9999").localeCompare(b.release_date || "9999"))
                if (parts.length > 1) page.collection = { name: c.name ?? set.name ?? "", parts: parts }
            })
    })

    ColumnLayout {
        id: column
        width: page.width
        spacing: 36

        // Backdrop with everything about the title over its left side.
        Item {
            Layout.fillWidth: true
            Layout.preferredHeight: Math.max(520, Math.min(page.height * 0.85, page.width * 0.56))

            Image {
                anchors.fill: parent
                source: page.details?.backdrop_path
                        ? "image://art/title/" + (parent.width * Screen.devicePixelRatio > 1280 ? "original" : "w1280") + page.details.backdrop_path
                        : ""
                sourceSize.width: Math.ceil(parent.width * Screen.devicePixelRatio)
                fillMode: Image.PreserveAspectCrop
                verticalAlignment: Image.AlignTop
                asynchronous: true
                opacity: status === Image.Ready ? 1 : 0
                Behavior on opacity { NumberAnimation { duration: Theme.duration } }
            }

            // The trailer, muted, in place of the backdrop: after the backdrop has shown for 5 s, and only once its
            // frames are moving. The backdrop stays underneath, so a trailer that's missing, fails, stalls or ends
            // just leaves (or fades back to) the backdrop. Its own player, never the room's. Once made, it stays for
            // the page's life with the whole trailer cached (MpvPlayer::cacheWhole): each time the page shows again it
            // starts over from the cache, and Watch trailer borrows it (TrailerPlayer.qml) instead of downloading the
            // trailer a second time.
            Item {
                id: backdropTrailer // not "background": that would name MpvPlayer's own property inside the player below
                anchors.fill: parent
                // Not while a room or anything plays in the main player: a stream would lose bandwidth (a member who
                // buffers pauses the whole room), and a film would have a second video competing with it.
                readonly property bool wanted: page.visible && page.backgroundTrailers && !page.trailerOpened && page.trailer !== ""
                                               && !page.mainBusy
                property bool due: false // the backdrop has had its 5 s
                property bool done: false // failed or ended: the backdrop until the page shows anew
                property bool made: false // the player exists, and stays while the trailer and the setting do
                // Lent to Watch trailer (TrailerPlayer.qml): kept alive though the page hides. A flag of its own, not
                // read off the player, since the Loader that makes the player can't depend on it (a binding loop).
                property bool lent: false
                readonly property bool rolling: video.item !== null && video.item.rolling
                onWantedChanged: {
                    due = false
                    done = false
                    if (wanted) delay.restart(); else delay.stop()
                    if (!wanted && video.item && !video.item.host) video.item.setPaused(true) // hidden: not playing
                }
                onDoneChanged: if (done && video.item && !video.item.host) video.item.setPaused(true)
                Timer {
                    id: delay
                    interval: 5000
                    onTriggered: {
                        backdropTrailer.due = true
                        backdropTrailer.made = true
                        if (video.item && video.item.loaded) { video.item.seek(0); video.item.setPaused(false) } // again, from the cache
                    }
                }
                // Scrolled away: one that hasn't shown yet just doesn't start; one that's playing fades out first.
                readonly property bool dismissed: page.scrolledAway
                onDismissedChanged: if (dismissed && !rolling) done = true

                Loader {
                    id: video
                    anchors.fill: parent
                    // Only for the page on top and showing: pages under it in the stack each kept a whole mpv.
                    active: backdropTrailer.made && page.backgroundTrailers && page.trailer !== "" && (page.visible || backdropTrailer.lent)
                    sourceComponent: MpvPlayer {
                        id: player
                        // Watch trailer's view while it shows this player full size (TrailerPlayer.qml); null here.
                        property Item host: null
                        parent: host ?? video
                        anchors.fill: parent
                        cacheWhole: true
                        background: !host
                        webVideo: page.webVideo
                        // Playing, not just open: the first frames are on screen.
                        readonly property bool rolling: loaded && !paused && position > 0.3
                        // Fade back to the backdrop a second before the end, then pause there (kept, cached).
                        readonly property bool ending: duration > 0 && position >= duration - 1
                        readonly property bool shown: backdropTrailer.wanted && backdropTrailer.due && !backdropTrailer.done
                        muted: host ? false : page.backgroundMuted
                        fill: !host // here: cover the area like the backdrop, not sit in black bars
                        opacity: host || (shown && rolling && !ending && !backdropTrailer.dismissed) ? 1 : 0
                        Behavior on opacity { enabled: !player.host; NumberAnimation { duration: 700; easing.type: Easing.InOutQuad } }
                        onOpacityChanged: if (!host && (ending || backdropTrailer.dismissed) && opacity === 0) backdropTrailer.done = true
                        onLoadedChanged: if (loaded) setPaused(!(host || shown)) // opened paused, like any file
                        onErrorChanged: if (error !== "") backdropTrailer.done = true
                        onHostChanged: {
                            backdropTrailer.lent = !!host
                            // Watch trailer's M key or volume bar sets muted outright, which ends the binding: bind again.
                            muted = Qt.binding(() => host ? false : page.backgroundMuted)
                            if (!host) { setPaused(true); backdropTrailer.done = true } // back from Watch trailer
                        }
                        Component.onCompleted: loadVideo(page.trailer)
                        // A stream that opens but never gets going: keep the backdrop.
                        Timer { interval: 30000; running: player.shown && !player.rolling && !player.host; onTriggered: backdropTrailer.done = true }
                    }
                }
                // Video is brighter than most backdrops: a longer fade into the page, so it has no bottom edge.
                Rectangle {
                    anchors.fill: parent
                    opacity: video.item !== null ? video.item.opacity : 0 // comes and goes with the video
                    gradient: Gradient {
                        GradientStop { position: 0.55; color: "transparent" }
                        GradientStop { position: 0.8; color: Qt.rgba(Theme.page.r, Theme.page.g, Theme.page.b, 0.6) }
                        GradientStop { position: 0.95; color: Theme.page }
                    }
                }
            }
            Rectangle {
                anchors.fill: parent
                gradient: Gradient {
                    orientation: Gradient.Horizontal
                    GradientStop { position: 0; color: Qt.rgba(0, 0, 0, 0.95) }
                    GradientStop { position: 0.45; color: Qt.rgba(0, 0, 0, 0.7) }
                    GradientStop { position: 0.8; color: "transparent" }
                }
            }
            Rectangle {
                anchors.fill: parent
                gradient: Gradient {
                    GradientStop { position: 0; color: Qt.rgba(0, 0, 0, 0.5) }
                    GradientStop { position: 0.2; color: "transparent" }
                    GradientStop { position: 0.75; color: "transparent" }
                    GradientStop { position: 1; color: Theme.page }
                }
            }

            ColumnLayout {
                anchors { left: parent.left; leftMargin: page.sidePadding; bottom: parent.bottom; bottomMargin: 40 }
                width: Math.min(640, page.width * 0.5)
                spacing: 14

                Image {
                    visible: page.logo !== ""
                    Layout.maximumWidth: parent.width * 0.8
                    Layout.maximumHeight: 150
                    Layout.preferredWidth: implicitWidth
                    Layout.preferredHeight: implicitHeight
                    source: page.logo !== "" ? "image://art/title/w500" + page.logo : ""
                    sourceSize.width: 500
                    fillMode: Image.PreserveAspectFit
                    horizontalAlignment: Image.AlignLeft
                    asynchronous: true
                    Accessible.name: page.name
                }
                Label {
                    visible: page.logo === ""
                    Layout.fillWidth: true
                    text: page.name
                    color: Theme.textPrimary
                    font.pixelSize: 44
                    font.weight: Font.DemiBold
                    wrapMode: Text.Wrap
                    textFormat: Text.PlainText
                }
                Label {
                    visible: !!page.details?.tagline
                    Layout.fillWidth: true
                    text: page.details?.tagline ?? ""
                    color: Theme.gray300
                    font.italic: true
                    wrapMode: Text.Wrap
                    textFormat: Text.PlainText
                }
                RowLayout {
                    spacing: 10
                    Label {
                        text: [page.year, page.length].filter((s) => s !== "").join("  ·  ")
                        color: Theme.gray300
                    }
                    Rectangle {
                        visible: page.certification !== ""
                        implicitWidth: certText.implicitWidth + 10
                        implicitHeight: certText.implicitHeight + 4
                        radius: 4
                        color: "transparent"
                        border.width: 1
                        border.color: Theme.gray500
                        Label { textFormat: Text.PlainText; id: certText; anchors.centerIn: parent; text: page.certification; color: Theme.gray300; font.pixelSize: Theme.fontSmall }
                    }
                    IconImage {
                        visible: (page.details?.vote_average ?? 0) > 0
                        source: "../../assets/icons/star-fill.svg" // Phosphor "star-fill"
                        sourceSize: Qt.size(14, 14)
                        color: Theme.olive500
                    }
                    Label {
                        visible: (page.details?.vote_average ?? 0) > 0
                        text: Number(page.details?.vote_average ?? 0).toFixed(1)
                        color: Theme.gray300
                    }
                }
                Label {
                    Layout.fillWidth: true
                    visible: text !== ""
                    text: (page.details?.genres ?? []).map((g) => g.name).join(", ")
                    textFormat: Text.PlainText
                    color: Theme.accent
                    wrapMode: Text.Wrap
                }
                Label {
                    Layout.fillWidth: true
                    text: page.details?.overview ?? ""
                    color: Theme.textSecondary
                    wrapMode: Text.Wrap
                    textFormat: Text.PlainText
                    lineHeight: 1.15
                }
                // Round icons over one wide button. The button plays the linked file, else the trailer, else links one.
                RowLayout {
                    Layout.topMargin: 4
                    spacing: 14
                    IconButton { // the trailer, once Play means the film
                        visible: page.trailer !== "" && page.linkedHere > 0
                        icon.source: visible ? "../../assets/icons/film-strip.svg" : "" // Phosphor "film-strip"
                        Accessible.name: qsTr("Watch trailer")
                        ToolTip.visible: hovered
                        ToolTip.text: Accessible.name
                        ToolTip.delay: 500
                        onClicked: page.watchTrailer()
                    }
                    IconButton { // star it: kept with what this page shows, for the Favourites page
                        id: favoriteButton
                        objectName: "favoriteButton" // DevHooks: OPENRAVE_STEPS click=favoriteButton
                        readonly property bool starred: Favorites.items.length >= 0 && Favorites.has(page.mediaType, String(page.tmdbId))
                        visible: page.details !== null
                        icon.source: starred ? "../../assets/icons/star-fill.svg" : "../../assets/icons/star.svg" // Phosphor "star"
                        icon.color: starred ? Theme.accent : Theme.textPrimary
                        Accessible.name: starred ? qsTr("Remove from favourites") : qsTr("Add to favourites")
                        ToolTip.visible: hovered
                        ToolTip.text: Accessible.name
                        ToolTip.delay: 500
                        onClicked: Favorites.toggle(page.mediaType, String(page.tmdbId), page.details)
                    }
                    IconButton { // files on this computer for it (Available)
                        id: linkButton
                        objectName: "linkButton" // DevHooks: click=linkButton
                        visible: page.links !== null && page.details !== null
                        checked: (page.links?.files.length ?? 0) > 0
                        icon.source: visible ? "../../assets/icons/link-simple.svg" : "" // Phosphor "link-simple"
                        icon.color: checked ? Theme.accent : Theme.textPrimary
                        Accessible.name: checked ? qsTr("Linked media") : qsTr("Link media")
                        ToolTip.visible: hovered
                        ToolTip.text: Accessible.name
                        ToolTip.delay: 500
                        onClicked: page.links.openMenu(linkButton)
                    }
                }
                FlatButton {
                    id: playButton
                    objectName: "playButton" // DevHooks: click=playButton
                    readonly property bool lost: page.linkedHere === 0 && (page.links?.files.length ?? 0) > 0 // every file moved or gone
                    Layout.fillWidth: true
                    Layout.maximumWidth: 420
                    accent: true
                    visible: page.linkedHere > 0 || lost || page.trailer !== "" || (page.links !== null && page.details !== null)
                    text: page.linkedHere > 0 ? (page.mediaType === "tv" && page.links.next ? qsTr("Play %1").arg(page.links.episodeName(page.links.next)) : qsTr("Play"))
                        : lost ? qsTr("Find file")
                        : page.trailer !== "" ? qsTr("Watch trailer")
                        : qsTr("Link media")
                    icon.source: page.linkedHere > 0 || (!lost && page.trailer !== "") ? "../../assets/icons/play.svg" // Phosphor "play-fill"
                               : lost ? "../../assets/icons/folder-open.svg" : "../../assets/icons/link-simple.svg"
                    onClicked: {
                        if (page.linkedHere > 0) page.links.play(playButton)
                        else if (lost) page.links.find()
                        else if (page.trailer !== "") page.watchTrailer()
                        else if (page.mediaType === "tv") page.links.openMenu(playButton) // a folder or one episode
                        else page.links.pickFile(-1, -1)
                    }
                }
                Label { // what the last link did, when it needs saying
                    Layout.fillWidth: true
                    visible: text !== ""
                    text: page.links?.message ?? ""
                    color: Theme.textSecondary
                    font.pixelSize: Theme.fontSmall
                    wrapMode: Text.Wrap
                    textFormat: Text.PlainText // file names
                }
                Label {
                    Layout.fillWidth: true
                    visible: page.people !== ""
                    text: (page.mediaType === "tv" ? qsTr("Created by %1") : qsTr("Directed by %1")).arg(page.people)
                    color: Theme.textTertiary
                    wrapMode: Text.Wrap
                    textFormat: Text.PlainText
                }
            }

            // Sound for the background trailer, while it plays.
            IconButton {
                anchors { top: parent.top; topMargin: 88; right: parent.right; rightMargin: page.sidePadding }
                opacity: backdropTrailer.rolling && !backdropTrailer.dismissed ? 1 : 0
                visible: opacity > 0
                Behavior on opacity { NumberAnimation { duration: Theme.duration } }
                icon.source: page.backgroundMuted ? "../../assets/icons/speaker-x.svg" : "../../assets/icons/speaker-high.svg" // Phosphor "speaker-x" / "speaker-high"
                Accessible.name: page.backgroundMuted ? qsTr("Unmute trailer") : qsTr("Mute trailer")
                ToolTip.visible: hovered
                ToolTip.text: Accessible.name
                ToolTip.delay: 500
                onClicked: page.backgroundMuted = !page.backgroundMuted
            }

            EmptyState {
                anchors.fill: parent
                visible: page.error !== ""
                title: qsTr("Couldn't load this title")
                text: page.error
            }
        }

        // Cast: round photos, each person's picture stored once for every title they're in.
        ColumnLayout {
            visible: castList.count > 0
            Layout.fillWidth: true
            spacing: 12
            Label {
                Layout.leftMargin: page.sidePadding
                text: qsTr("Cast")
                color: Theme.textPrimary
                font.pixelSize: 20
                font.weight: Font.DemiBold
            }
            ListView {
                id: castList
                Layout.fillWidth: true
                Layout.preferredHeight: 190
                orientation: ListView.Horizontal
                spacing: 20
                leftMargin: page.sidePadding
                rightMargin: page.sidePadding
                boundsBehavior: Flickable.StopAtBounds
                model: (page.details?.credits?.cast ?? []).slice(0, 24)
                delegate: ColumnLayout {
                    required property var modelData
                    width: 112
                    spacing: 6
                    Rectangle {
                        Layout.alignment: Qt.AlignHCenter
                        Layout.preferredWidth: 104
                        Layout.preferredHeight: 104
                        radius: 52
                        color: Theme.surface
                        Label {
                            anchors.centerIn: parent
                            visible: !modelData.profile_path
                            text: (modelData.name ?? "?").slice(0, 1)
                            textFormat: Text.PlainText
                            color: Theme.textTertiary
                            font.pixelSize: 32
                        }
                        RoundImage {
                            anchors.fill: parent
                            radius: 52
                            source: modelData.profile_path ? "image://art/person/w185" + modelData.profile_path : ""
                        }
                    }
                    Label {
                        Layout.fillWidth: true
                        text: modelData.name ?? ""
                        color: Theme.textPrimary
                        font.pixelSize: Theme.fontSmall
                        font.weight: Font.DemiBold
                        horizontalAlignment: Text.AlignHCenter
                        elide: Text.ElideRight
                        textFormat: Text.PlainText
                    }
                    Label {
                        Layout.fillWidth: true
                        text: modelData.character ?? ""
                        color: Theme.textTertiary
                        font.pixelSize: Theme.fontSmall
                        horizontalAlignment: Text.AlignHCenter
                        elide: Text.ElideRight
                        textFormat: Text.PlainText
                    }
                }
            }
        }

        // Movie: the other films in its collection, in release order; this one outlined, the others open.
        ColumnLayout {
            visible: page.collection !== null
            Layout.fillWidth: true
            spacing: 12
            Label {
                Layout.leftMargin: page.sidePadding
                text: page.collection?.name ?? ""
                color: Theme.textPrimary
                font.pixelSize: 20
                font.weight: Font.DemiBold
                textFormat: Text.PlainText
            }
            ListView {
                Layout.fillWidth: true
                Layout.preferredHeight: 290
                orientation: ListView.Horizontal
                spacing: 16
                leftMargin: page.sidePadding
                rightMargin: page.sidePadding
                boundsBehavior: Flickable.StopAtBounds
                model: page.collection?.parts ?? []
                delegate: ColumnLayout {
                    id: part
                    required property var modelData
                    readonly property bool here: modelData.id === page.tmdbId
                    width: 160
                    spacing: 6
                    Rectangle {
                        Layout.preferredWidth: 160
                        Layout.preferredHeight: 240
                        radius: Theme.radiusTile
                        color: Theme.surface
                        Label {
                            anchors.centerIn: parent
                            width: parent.width - 16
                            visible: !part.modelData.poster_path
                            text: part.modelData.title ?? ""
                            color: Theme.textTertiary
                            wrapMode: Text.Wrap
                            horizontalAlignment: Text.AlignHCenter
                            textFormat: Text.PlainText
                        }
                        RoundImage {
                            anchors.fill: parent
                            source: part.modelData.poster_path ? "image://art/title/w342" + part.modelData.poster_path : ""
                        }
                        Rectangle { // this film, or the one under the mouse
                            anchors.fill: parent
                            radius: parent.radius
                            color: "transparent"
                            border.width: 2
                            border.color: part.here ? Theme.accent : Theme.textTertiary
                            visible: part.here || partHover.hovered
                        }
                        HoverHandler { id: partHover; enabled: !part.here; cursorShape: Qt.PointingHandCursor }
                        TapHandler { enabled: !part.here; onTapped: page.open("movie", part.modelData.id) }
                    }
                    Label {
                        Layout.fillWidth: true
                        text: part.modelData.title ?? ""
                        color: part.here ? Theme.accent : Theme.textPrimary
                        font.pixelSize: Theme.fontSmall
                        font.weight: Font.DemiBold
                        elide: Text.ElideRight
                        textFormat: Text.PlainText
                    }
                    Label {
                        text: (part.modelData.release_date ?? "").slice(0, 4) || qsTr("Coming")
                        color: Theme.textTertiary
                        font.pixelSize: Theme.fontSmall
                    }
                }
            }
        }

        // Series: one poster per season; the picked one's episodes below (episodes come with linking files).
        ColumnLayout {
            visible: page.mediaType === "tv" && seasonList.count > 0
            Layout.fillWidth: true
            spacing: 12
            Label {
                Layout.leftMargin: page.sidePadding
                text: qsTr("Seasons")
                color: Theme.textPrimary
                font.pixelSize: 20
                font.weight: Font.DemiBold
            }
            ListView {
                id: seasonList
                Layout.fillWidth: true
                Layout.preferredHeight: 290
                orientation: ListView.Horizontal
                spacing: 16
                leftMargin: page.sidePadding
                rightMargin: page.sidePadding
                boundsBehavior: Flickable.StopAtBounds
                model: page.seasons
                delegate: ColumnLayout {
                    id: seasonCard
                    required property var modelData
                    readonly property bool picked: modelData.season_number === page.season
                    width: 160
                    spacing: 6
                    Rectangle {
                        Layout.preferredWidth: 160
                        Layout.preferredHeight: 240
                        radius: Theme.radiusTile
                        color: Theme.surface
                        RoundImage {
                            anchors.fill: parent
                            source: seasonCard.modelData.poster_path ? "image://art/title/w342" + seasonCard.modelData.poster_path : ""
                        }
                        Rectangle { // the season listed below, or the one under the mouse
                            anchors.fill: parent
                            radius: parent.radius
                            color: "transparent"
                            border.width: 2
                            border.color: seasonCard.picked ? Theme.accent : Theme.textTertiary
                            visible: seasonCard.picked || seasonHover.hovered
                        }
                        HoverHandler { id: seasonHover; enabled: !seasonCard.picked; cursorShape: Qt.PointingHandCursor }
                        TapHandler { enabled: !seasonCard.picked; onTapped: page.season = seasonCard.modelData.season_number }
                    }
                    Label {
                        Layout.fillWidth: true
                        text: modelData.name ?? ""
                        color: seasonCard.picked ? Theme.accent : Theme.textPrimary
                        font.pixelSize: Theme.fontSmall
                        font.weight: Font.DemiBold
                        elide: Text.ElideRight
                        textFormat: Text.PlainText
                    }
                    Label {
                        text: modelData.episode_count === 1 ? qsTr("1 episode") : qsTr("%1 episodes").arg(modelData.episode_count ?? 0)
                        color: Theme.textTertiary
                        font.pixelSize: Theme.fontSmall
                    }
                }
            }

            // The picked season's episodes: still, number and name, overview, runtime and air date.
            Label {
                Layout.leftMargin: page.sidePadding
                Layout.topMargin: 12
                text: {
                    const s = page.seasons.find((x) => x.season_number === page.season)
                    const name = s?.name ?? ""
                    return page.episodesLoading ? name
                         : page.episodes.length === 1 ? qsTr("%1 · 1 episode").arg(name)
                         : qsTr("%1 · %2 episodes").arg(name).arg(page.episodes.length)
                }
                color: Theme.textPrimary
                font.pixelSize: 20
                font.weight: Font.DemiBold
                textFormat: Text.PlainText
            }
            // One sideways row, like the other rows: about four stills at a time, the next one peeking in.
            Item {
                id: episodeRow
                Layout.fillWidth: true
                readonly property real cardWidth: Math.max(260, (page.width - 2 * page.sidePadding - 3 * 16) / 4.3)
                Layout.preferredHeight: cardWidth * 9 / 16 + 24 // the stills, and room for one growing on hover
                visible: page.episodes.length > 0
                HoverHandler { id: episodeHover }

                ListView {
                    id: episodeList
                    anchors.fill: parent
                    orientation: ListView.Horizontal
                    spacing: 16
                    leftMargin: page.sidePadding
                    rightMargin: page.sidePadding
                    boundsBehavior: Flickable.StopAtBounds
                    model: page.episodes
                    // A new season starts at its first episode. Not positionViewAtBeginning(): that puts the first
                    // card at the very edge, scrolled past the left margin. Later, once the new cards are laid out.
                    onModelChanged: Qt.callLater(() => { episodeSlide.stop(); contentX = originX - leftMargin })
                    // Just the still; on hover it grows like the other cards and shows the episode over a shade.
                    delegate: Item {
                        id: episode
                        required property var modelData
                        y: 12 // room to grow on hover
                        width: episodeRow.cardWidth
                        height: width * 9 / 16
                        scale: episodeCardHover.hovered ? 1.05 : 1
                        z: episodeCardHover.hovered ? 1 : 0 // over its neighbours
                        Behavior on scale { NumberAnimation { duration: Theme.duration; easing.type: Theme.easing } }
                        HoverHandler { id: episodeCardHover; cursorShape: episode.playable ? Qt.PointingHandCursor : Qt.ArrowCursor }
                        // Its linked file (Available), or null; a linked one plays on a click.
                        readonly property var file: page.links && page.links.files.length >= 0
                                                    ? page.links.episodeFile(page.season, modelData.episode_number) : null
                        readonly property bool playable: !!file && !file.missing
                        TapHandler { enabled: episode.playable; onTapped: page.links.playFile(episode.file) }
                        Accessible.role: Accessible.StaticText
                        Accessible.name: (episode.modelData.episode_number ?? "") + ". " + (episode.modelData.name ?? "")

                        Rectangle {
                            anchors.fill: parent
                            radius: Theme.radiusTile
                            color: Theme.surface
                            RoundImage {
                                anchors.fill: parent
                                // TMDB's stills come at 300 px or the original: 300 up to 1.5 times that (not visible under the
                                // hover shade), so the full frame is only fetched for a card that really needs it.
                                readonly property bool big: width * Screen.devicePixelRatio > 450
                                source: episode.modelData.still_path ? "image://art/still/" + (big ? "original" : "w300") + episode.modelData.still_path : ""
                            }
                            Item {
                                anchors.fill: parent
                                opacity: episodeCardHover.hovered ? 1 : 0
                                visible: opacity > 0
                                Behavior on opacity { NumberAnimation { duration: Theme.duration } }
                                Rectangle {
                                    anchors.fill: parent
                                    radius: Theme.radiusTile
                                    gradient: Gradient {
                                        GradientStop { position: 0; color: Qt.rgba(0, 0, 0, 0.15) }
                                        GradientStop { position: 0.45; color: Qt.rgba(0, 0, 0, 0.55) }
                                        GradientStop { position: 1; color: Qt.rgba(0, 0, 0, 0.92) }
                                    }
                                }
                                ColumnLayout {
                                    anchors { left: parent.left; right: parent.right; bottom: parent.bottom; margins: 14 }
                                    spacing: 6
                                    Label {
                                        Layout.fillWidth: true
                                        text: (episode.modelData.episode_number ?? "") + ". " + (episode.modelData.name ?? "")
                                        color: Theme.textPrimary
                                        font.weight: Font.DemiBold
                                        elide: Text.ElideRight
                                        textFormat: Text.PlainText
                                    }
                                    Label {
                                        Layout.fillWidth: true
                                        visible: text !== ""
                                        text: episode.modelData.overview ?? ""
                                        color: Theme.textSecondary
                                        font.pixelSize: Theme.fontSmall
                                        wrapMode: Text.Wrap
                                        maximumLineCount: 3
                                        elide: Text.ElideRight
                                        textFormat: Text.PlainText
                                    }
                                    Label {
                                        visible: text !== ""
                                        text: {
                                            const parts = []
                                            if (episode.modelData.runtime > 0) parts.push(qsTr("%1 min").arg(episode.modelData.runtime))
                                            const d = episode.modelData.air_date ? new Date(episode.modelData.air_date + "T00:00:00") : null
                                            if (d && !isNaN(d)) parts.push(d.toLocaleDateString(Qt.locale(), "MMM d, yyyy"))
                                            return parts.join("  ·  ")
                                        }
                                        color: Theme.gray300
                                        font.pixelSize: Theme.fontSmall
                                    }
                                }
                            }
                            Rectangle { // linked: on this computer, or missing from it
                                visible: !!episode.file
                                anchors { left: parent.left; top: parent.top; margins: 10 }
                                width: linkedLabel.implicitWidth + 14
                                height: linkedLabel.implicitHeight + 6
                                radius: height / 2
                                color: episode.playable ? Theme.accent : Theme.control
                                Label {
                                    id: linkedLabel
                                    anchors.centerIn: parent
                                    text: episode.playable ? qsTr("Linked") : qsTr("Missing")
                                    color: episode.playable ? Theme.onAccent : Theme.textSecondary
                                    font.pixelSize: Theme.fontSmall
                                    font.weight: Font.DemiBold
                                }
                            }
                            IconButton { // link a file to this episode, or change or unlink it
                                id: episodeLink
                                visible: page.links !== null && (episodeCardHover.hovered || visualFocus)
                                anchors { right: parent.right; top: parent.top; margins: 10 }
                                icon.source: visible ? "../../assets/icons/link-simple.svg" : "" // Phosphor "link-simple"
                                Accessible.name: episode.file ? qsTr("Linked file") : qsTr("Link a file to this episode")
                                ToolTip.visible: hovered
                                ToolTip.text: Accessible.name
                                ToolTip.delay: 500
                                onClicked: page.links.openEpisodeMenu(episodeLink, page.season, episode.modelData.episode_number)
                            }
                        }
                    }

                    // One screen of episodes at a time.
                    function page(direction) {
                        const step = width - 2 * leftMargin
                        const min = originX - leftMargin, max = originX + contentWidth + rightMargin - width
                        episodeSlide.to = Math.max(min, Math.min(max, contentX + direction * step))
                        episodeSlide.restart()
                    }
                    NumberAnimation { id: episodeSlide; target: episodeList; property: "contentX"; duration: 450; easing.type: Easing.OutCubic }
                }

                NavArrow {
                    x: 8
                    anchors.verticalCenter: parent.verticalCenter
                    shown: episodeHover.hovered
                    enabled: !episodeList.atXBeginning
                    icon.source: "../../assets/icons/caret-left.svg" // Phosphor "caret-left"
                    Accessible.name: qsTr("Previous episodes")
                    onClicked: episodeList.page(-1)
                }
                NavArrow {
                    x: parent.width - width - 8
                    anchors.verticalCenter: parent.verticalCenter
                    shown: episodeHover.hovered
                    enabled: !episodeList.atXEnd
                    icon.source: "../../assets/icons/caret-right.svg" // Phosphor "caret-right"
                    Accessible.name: qsTr("Next episodes")
                    onClicked: episodeList.page(1)
                }
            }
        }

        MediaRow {
            Layout.fillWidth: true
            title: qsTr("More like this")
            path: page.mediaType + "/" + page.tmdbId + "/recommendations"
            mediaType: page.mediaType
            cardWidth: Math.max(220, (page.width - 2 * page.sidePadding - 5 * 16) / 6)
            sidePadding: page.sidePadding
            onOpen: (type, id) => page.open(type, id)
        }

        TmdbAttribution {
            Layout.fillWidth: true
            Layout.leftMargin: page.sidePadding
            Layout.rightMargin: page.sidePadding
            Layout.bottomMargin: 32
        }
    }
}
