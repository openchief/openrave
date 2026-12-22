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
    property string error: ""
    readonly property bool hasHero: true
    signal open(string mediaType, int tmdbId)
    signal back()
    signal playTrailer(string videoId, string title)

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
    // teaser. Only IDs in the 11-character form the resolver takes (p2p/resolve.mjs); other hosts use other forms.
    readonly property string trailer: {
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
        page.details = data
        const logos = data.images?.logos ?? []
        page.logo = (logos.find((l) => l.file_path.endsWith(".png")) ?? logos[0])?.file_path ?? ""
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
                        Label { id: certText; anchors.centerIn: parent; text: page.certification; color: Theme.gray300; font.pixelSize: Theme.fontSmall }
                    }
                    IconImage {
                        visible: (page.details?.vote_average ?? 0) > 0
                        source: "icons/star-fill.svg" // Phosphor "star-fill"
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
                FlatButton {
                    visible: page.trailer !== ""
                    Layout.topMargin: 4
                    accent: true
                    text: qsTr("Watch trailer")
                    icon.source: "icons/play.svg" // Phosphor "play-fill"
                    onClicked: page.playTrailer(page.trailer, page.name)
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
                            color: Theme.textTertiary
                            font.pixelSize: 32
                        }
                        RoundImage {
                            anchors.fill: parent
                            radius: 52
                            source: modelData.profile_path ? "image://art/person/w185" + modelData.profile_path : ""
                            sourceSize.width: 185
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

        // Series: one poster per season (episodes come with linking files).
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
                model: (page.details?.seasons ?? []).filter((s) => s.season_number > 0 || s.episode_count > 0)
                delegate: ColumnLayout {
                    required property var modelData
                    width: 160
                    spacing: 6
                    Rectangle {
                        Layout.preferredWidth: 160
                        Layout.preferredHeight: 240
                        radius: Theme.radiusTile
                        color: Theme.surface
                        RoundImage {
                            anchors.fill: parent
                            source: modelData.poster_path ? "image://art/title/w342" + modelData.poster_path : ""
                            sourceSize.width: 342
                        }
                    }
                    Label {
                        Layout.fillWidth: true
                        text: modelData.name ?? ""
                        color: Theme.textPrimary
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
