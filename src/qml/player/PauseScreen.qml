import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import QtQuick.Window
import OpenRave

// The pause screen (build feature "library"): once the full player has been paused a while with nobody touching
// anything (PlayerView.pauseShown), the picture fades dark on the left and what's playing shows there, laid out like
// the hero card. As much as is known: a linked movie or series its logo, facts and description (an episode its own),
// a channel its logo and country, anything else its title. The first mouse move, click or key only dismisses it.
Item {
    id: screen
    required property Item view // the PlayerView
    required property var player // its MpvPlayer

    opacity: view.pauseShown ? 1 : 0
    visible: opacity > 0
    Behavior on opacity { NumberAnimation { duration: 600; easing.type: Easing.InOutQuad } }

    // What's playing, worked out once per file: { logo, title, episode, facts, description }.
    property var card: ({})
    readonly property string key: player.loaded ? player.filePath + "|" + player.videoId + "|" + player.channelId + "|" + player.fileName : ""
    onKeyChanged: describe()
    Component.onCompleted: describe()

    function year(d) { return (d ?? "").slice(0, 4) }
    function score(v) { return v > 0 ? "★ " + Number(v).toFixed(1) : "" }
    function join(parts) { return parts.filter((p) => p !== "" && p !== undefined).join("  ·  ") }

    function describe() {
        const asked = key
        if (asked === "") { card = {}; return }
        // A channel: from our copy of iptv-org's list (logo, name, country).
        if (player.channelId !== "") {
            const c = Features.iptv ? IptvClient.channel(player.channelId) : {}
            card = { logo: Features.iptv ? "image://art/iptv/" + player.channelId : "", title: c.name ?? player.fileName,
                     facts: join([c.countryName ?? "", qsTr("Live TV")]) }
            return
        }
        // A linked movie or series: what was saved when it was linked, then TMDB's details on top (cached).
        const link = Features.available && player.filePath !== "" ? MediaLinks.linkedTitle(player.filePath) : {}
        if (link.kind === undefined) {
            card = { title: player.fileName, facts: player.videoId !== "" ? qsTr("Web video") : "" }
            return
        }
        const info = link.info ?? {}
        const episode = link.kind === "tv" && link.season >= 0 ? qsTr("S%1 E%2").arg(link.season).arg(link.episode) : ""
        card = { title: info.title ?? info.name ?? player.fileName, episode: episode, description: info.overview ?? "",
                 facts: join([year(info.release_date ?? info.first_air_date), score(info.vote_average)]) }
        if (!Features.movies) return
        // The same request as the title page, so it's usually cached already.
        TmdbClient.get(link.kind + "/" + link.id, {
            append_to_response: link.kind === "movie" ? "credits,images,release_dates,videos" : "credits,images,content_ratings,videos",
            include_image_language: "en,null"
        }, 168, (d) => {
            if (!d || screen.key !== asked) return
            const logos = d.images?.logos ?? []
            const logo = (logos.find((l) => l.file_path.endsWith(".png")) ?? logos[0])?.file_path ?? ""
            const us = (r) => r.iso_3166_1 === "US"
            const rating = link.kind === "movie"
                ? ((d.release_dates?.results ?? []).find(us)?.release_dates ?? []).find((r) => r.certification !== "")?.certification ?? ""
                : (d.content_ratings?.results ?? []).find(us)?.rating ?? ""
            const runtime = (m) => m > 0 ? (m >= 60 ? Math.floor(m / 60) + "h " : "") + m % 60 + "m" : ""
            screen.card = Object.assign({}, screen.card, {
                logo: logo !== "" ? "image://art/title/w500" + logo : "",
                title: d.title ?? d.name ?? screen.card.title,
                facts: join([year(d.release_date ?? d.first_air_date), rating, runtime(d.runtime ?? 0), score(d.vote_average)]),
                description: d.overview || screen.card.description
            })
            if (link.kind !== "tv" || link.season < 0) return
            // An episode: its own name, length and description (the title page asks for seasons the same way).
            TmdbClient.get("tv/" + link.id + "/season/" + link.season, {}, 24, (s) => {
                if (!s || screen.key !== asked) return
                const e = (s.episodes ?? []).find((x) => x.episode_number === link.episode)
                if (!e) return
                screen.card = Object.assign({}, screen.card, {
                    episode: join([qsTr("S%1 E%2").arg(link.season).arg(link.episode), e.name ?? ""]),
                    facts: join([year(e.air_date), rating, runtime(e.runtime ?? 0), score(e.vote_average)]),
                    description: e.overview || screen.card.description
                })
            })
        })
    }

    // Dark where the text is, fading to the picture on the right; and a little from the bottom.
    Rectangle {
        anchors.fill: parent
        gradient: Gradient {
            orientation: Gradient.Horizontal
            GradientStop { position: 0; color: Qt.rgba(0, 0, 0, 0.92) }
            GradientStop { position: 0.45; color: Qt.rgba(0, 0, 0, 0.65) }
            GradientStop { position: 0.8; color: Qt.rgba(0, 0, 0, 0.15) }
        }
    }
    Rectangle {
        anchors.fill: parent
        gradient: Gradient {
            GradientStop { position: 0.6; color: "transparent" }
            GradientStop { position: 1; color: Qt.rgba(0, 0, 0, 0.6) }
        }
    }

    ColumnLayout {
        anchors { left: parent.left; leftMargin: Math.max(48, parent.width * 0.06); verticalCenter: parent.verticalCenter }
        width: Math.min(620, parent.width * 0.45)
        spacing: 14

        Image {
            id: logo
            visible: status === Image.Ready
            Layout.maximumWidth: parent.width * 0.85
            Layout.maximumHeight: 150
            Layout.preferredWidth: implicitWidth
            Layout.preferredHeight: implicitHeight
            source: screen.card.logo ?? ""
            sourceSize.width: 500
            fillMode: Image.PreserveAspectFit
            horizontalAlignment: Image.AlignLeft
            asynchronous: true
        }
        Label {
            visible: !logo.visible
            Layout.fillWidth: true
            text: screen.card.title ?? ""
            textFormat: Text.PlainText // file and stream names come from outside
            color: Theme.textPrimary
            font.pixelSize: 44
            font.weight: Font.DemiBold
            wrapMode: Text.Wrap
            maximumLineCount: 3
            elide: Text.ElideRight
        }
        Label {
            visible: text !== ""
            Layout.fillWidth: true
            text: screen.card.episode ?? ""
            textFormat: Text.PlainText
            color: Theme.textPrimary
            font.pixelSize: 20
            font.weight: Font.DemiBold
            elide: Text.ElideRight
        }
        Label {
            visible: text !== ""
            text: screen.card.facts ?? ""
            textFormat: Text.PlainText
            color: Theme.gray300
        }
        Label {
            visible: text !== ""
            Layout.fillWidth: true
            text: screen.card.description ?? ""
            textFormat: Text.PlainText
            color: Theme.textSecondary
            wrapMode: Text.Wrap
            maximumLineCount: 4
            elide: Text.ElideRight
            lineHeight: 1.15
        }
    }

    // While it shows, the first move or click only dismisses it (nothing under it is pressed).
    MouseArea {
        anchors.fill: parent
        enabled: screen.view.pauseShown
        hoverEnabled: true
        acceptedButtons: Qt.AllButtons
        onPositionChanged: screen.view.wake()
        onPressed: screen.view.wake()
        onWheel: screen.view.wake()
    }
}
