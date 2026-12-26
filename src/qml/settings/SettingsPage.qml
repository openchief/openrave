import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import OpenRave

// Settings, in tabs (each only when the build has something for it): Profile (the username peers see as
// "name (a1b2c3)"), Library (the TMDB key, write-only: never shown back), Playback (web videos, background trailers,
// the live TV cushion, the pause screen: switches apply at once), Downloads (the download client), Interface (the header's drawer), Extensions, Advanced (hooks). Back and Save stay below every tab.
ColumnLayout {
    id: page
    property string username
    property bool hasTmdbKey: false
    signal saved(string username, string tmdbKey) // tmdbKey "" keeps the saved key
    signal tmdbKeyRemoved()
    property bool backgroundTrailers: true
    signal backgroundTrailersToggled(bool on)
    property bool webVideo: false
    signal webVideoToggled(bool on)
    property bool liveCushion: false
    signal liveCushionToggled(bool on)
    property bool hooksAllowed: true
    signal hooksAllowedToggled(bool on)
    property bool keepHeaderOpen: false
    signal keepHeaderOpenToggled(bool on)
    property bool pauseScreen: true
    signal pauseScreenToggled(bool on)
    property int pauseScreenDelay: 7
    signal pauseScreenDelayPicked(int seconds)
    signal closed()

    spacing: 24
    property bool active: false // true while Settings is the open page (it can be hidden under the room on mobile)
    onActiveChanged: if (active) { nameField.text = username; keyField.text = "" } // a fresh open drops unsaved edits; hiding doesn't
    Component.onCompleted: nameField.text = username // also when Settings is open from the start

    // The tabs this build has: [key, title]. Playback is always there (live TV and links play in any build).
    readonly property var tabs: [["profile", qsTr("Profile"), Features.rooms], ["library", qsTr("Library"), Features.movies],
                                 ["playback", qsTr("Playback"), true], ["downloads", qsTr("Downloads"), Features.downloads],
                                 ["voa", qsTr("VOA"), Features.voa],
                                 ["interface", qsTr("Interface"), Features.library],
                                 ["extensions", qsTr("Extensions"), Features.extensions],
                                 ["advanced", qsTr("Advanced"), Features.hooks]].filter((t) => t[2])
    property string tab: tabs[0][0]

    Label { text: qsTr("Settings"); color: Theme.textPrimary; font.pixelSize: Theme.fontTitle; font.weight: Font.DemiBold }

    // Pills, as the header's sections are.
    Row {
        spacing: 4
        Repeater {
            model: page.tabs
            delegate: AbstractButton {
                id: tabButton
                required property var modelData
                readonly property bool current: page.tab === modelData[0]
                objectName: modelData[0] + "Tab"
                text: modelData[1]
                hoverEnabled: true
                topPadding: 8
                bottomPadding: 8
                leftPadding: 14
                rightPadding: 14
                Accessible.role: Accessible.PageTab
                Accessible.selected: current
                background: Rectangle {
                    radius: Theme.radiusButton
                    color: tabButton.current ? Theme.control : tabButton.hovered ? Qt.rgba(1, 1, 1, 0.08) : "transparent"
                    Behavior on color { ColorAnimation { duration: Theme.duration } }
                }
                contentItem: Label {
                    text: tabButton.text
                    color: tabButton.current || tabButton.hovered ? Theme.textPrimary : Theme.gray300
                    font.weight: Font.DemiBold
                }
                onClicked: page.tab = modelData[0]
            }
        }
    }

    ScrollView {
        Layout.fillWidth: true
        Layout.fillHeight: true
        contentWidth: availableWidth
        clip: true

        ColumnLayout {
            width: Math.min(480, parent.width)
            spacing: 8

            // Profile
            ColumnLayout {
                visible: page.tab === "profile"
                Layout.fillWidth: true
                spacing: 8

                Label { text: qsTr("Username"); color: Theme.textSecondary }
                UnderlineField {
                    id: nameField
                    Layout.fillWidth: true
                    maximumLength: 24 // PeerName::MaxLength, which peers enforce too
                    placeholderText: qsTr("Anonymous")
                    onAccepted: if (saveButton.enabled) saveButton.clicked()
                }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 16
                    Label {
                        Layout.fillWidth: true
                        text: nameField.text.trim() !== ""
                              ? qsTr("Others see you as “%1 (a1b2c3)”, where a1b2c3 is your device ID.").arg(nameField.text.trim())
                              : qsTr("Without a name, others see only your device ID.")
                        color: Theme.textTertiary
                        font.pixelSize: Theme.fontSmall
                        wrapMode: Text.Wrap
                        textFormat: Text.PlainText
                    }
                    Label { text: nameField.length + "/" + nameField.maximumLength; color: Theme.textTertiary; font.pixelSize: Theme.fontSmall }
                }
            }

            // Library
            ColumnLayout {
                visible: page.tab === "library"
                Layout.fillWidth: true
                spacing: 8

                Label { text: qsTr("TMDB API key"); color: Theme.textSecondary }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 12
                    UnderlineField {
                        id: keyField
                        Layout.fillWidth: true
                        echoMode: TextInput.Password
                        inputMethodHints: Qt.ImhSensitiveData | Qt.ImhNoPredictiveText
                        placeholderText: page.hasTmdbKey ? "••••••••••••••••" : qsTr("Paste your key or read access token")
                        onAccepted: if (saveButton.enabled) saveButton.clicked()
                    }
                    FlatButton {
                        visible: page.hasTmdbKey
                        text: qsTr("Remove")
                        onClicked: page.tmdbKeyRemoved()
                    }
                }
                Label {
                    Layout.fillWidth: true
                    text: page.hasTmdbKey ? qsTr("A key is saved. Type a new one to replace it.")
                                          : qsTr("Used for movie and series info. Get one at themoviedb.org → Settings → API.")
                    color: Theme.textTertiary
                    font.pixelSize: Theme.fontSmall
                    wrapMode: Text.Wrap
                }
                Loader { // TmdbAttribution.qml, with movies (the only builds with this tab)
                    Layout.fillWidth: true
                    Layout.topMargin: 8
                    Component.onCompleted: if (Features.movies) setSource("../library/TmdbAttribution.qml")
                }
            }

            // Playback
            ColumnLayout {
                visible: page.tab === "playback"
                Layout.fillWidth: true
                spacing: 8

                SettingSwitch {
                    objectName: "liveCushionSwitch"
                    Layout.fillWidth: true
                    text: qsTr("Live TV cushion")
                    checked: page.liveCushion
                    onToggled: page.liveCushionToggled(checked)
                }
                Label {
                    Layout.fillWidth: true
                    text: qsTr("Play live TV 10 seconds behind the broadcast, with those seconds already downloaded, so a slow stream doesn't freeze the picture. Channels take a little longer to start. Applies to the next channel you open.")
                    color: Theme.textTertiary
                    font.pixelSize: Theme.fontSmall
                    wrapMode: Text.Wrap
                }

                ColumnLayout { // the pause screen comes with the library (PauseScreen.qml)
                    visible: Features.library
                    Layout.fillWidth: true
                    Layout.topMargin: 16
                    spacing: 8

                    SettingSwitch {
                        objectName: "pauseScreenSwitch"
                        Layout.fillWidth: true
                        text: qsTr("Pause screen")
                        checked: page.pauseScreen
                        onToggled: page.pauseScreenToggled(checked)
                    }
                    Label {
                        Layout.fillWidth: true
                        text: qsTr("When the full player stays paused and you don't touch anything, it shows what's playing: its title, details and description. Any move or key hides it.")
                        color: Theme.textTertiary
                        font.pixelSize: Theme.fontSmall
                        wrapMode: Text.Wrap
                    }
                    RowLayout {
                        opacity: page.pauseScreen ? 1 : 0.4
                        enabled: page.pauseScreen
                        spacing: 4
                        Label { text: qsTr("Show after"); color: Theme.textSecondary; Layout.rightMargin: 8 }
                        Repeater {
                            model: [5, 7, 10, 20]
                            delegate: AbstractButton {
                                id: delayChoice
                                required property int modelData
                                readonly property bool current: page.pauseScreenDelay === modelData
                                text: qsTr("%1 s").arg(modelData)
                                hoverEnabled: true
                                topPadding: 6
                                bottomPadding: 6
                                leftPadding: 12
                                rightPadding: 12
                                Accessible.role: Accessible.RadioButton
                                Accessible.checked: current
                                background: Rectangle {
                                    radius: Theme.radiusButton
                                    color: delayChoice.current ? Theme.control : delayChoice.hovered ? Qt.rgba(1, 1, 1, 0.08) : "transparent"
                                }
                                contentItem: Label {
                                    text: delayChoice.text
                                    color: delayChoice.current || delayChoice.hovered ? Theme.textPrimary : Theme.gray300
                                    font.weight: Font.DemiBold
                                }
                                onClicked: page.pauseScreenDelayPicked(modelData)
                            }
                        }
                    }
                }

                ColumnLayout {
                    visible: Features.webVideo // not in this build: nothing to switch on
                    Layout.fillWidth: true
                    Layout.topMargin: 16
                    spacing: 8

                    SettingSwitch {
                        Layout.fillWidth: true
                        text: qsTr("Web videos")
                        checked: page.webVideo
                        onToggled: page.webVideoToggled(checked)
                    }
                    Label {
                        Layout.fillWidth: true
                        text: qsTr("Play video links and trailers. They are looked up and streamed from a third-party video site that OpenRave is not affiliated with; turn this on only if you choose to use it. Off, the app never contacts that site.")
                        color: Theme.textTertiary
                        font.pixelSize: Theme.fontSmall
                        wrapMode: Text.Wrap
                    }
                    SettingSwitch {
                        visible: Features.movies // title pages come with movies
                        Layout.fillWidth: true
                        Layout.topMargin: 8
                        enabled: page.webVideo
                        text: qsTr("Play trailers behind title pages")
                        checked: page.backgroundTrailers
                        onToggled: page.backgroundTrailersToggled(checked)
                    }
                    Label {
                        visible: Features.movies
                        Layout.fillWidth: true
                        opacity: page.webVideo ? 1 : 0.4
                        text: qsTr("After a few seconds on a movie or series, its trailer plays muted in place of the backdrop.")
                        color: Theme.textTertiary
                        font.pixelSize: Theme.fontSmall
                        wrapMode: Text.Wrap
                    }
                }
            }

            // Interface: how the app's own controls behave (the header's drawer comes with the library)
            ColumnLayout {
                visible: page.tab === "interface"
                Layout.fillWidth: true
                spacing: 8

                SettingSwitch {
                    objectName: "keepHeaderOpenSwitch"
                    Layout.fillWidth: true
                    text: qsTr("Keep header buttons open")
                    checked: page.keepHeaderOpen
                    onToggled: page.keepHeaderOpenToggled(checked)
                }
                Label {
                    Layout.fillWidth: true
                    text: qsTr("After you pick Favourites, Available or another button behind the < arrow, the buttons stay out until you press >. Off, they fold away.")
                    color: Theme.textTertiary
                    font.pixelSize: Theme.fontSmall
                    wrapMode: Text.Wrap
                }
            }

            // Downloads (build feature): DownloadsSettings.qml, only in builds that have it.
            Loader {
                visible: page.tab === "downloads"
                active: Features.downloads && page.tab === "downloads"
                Layout.fillWidth: true
                source: active ? "../downloads/DownloadsSettings.qml" : ""
            }

            // VOA (build feature): VoaSettings.qml, only in builds that have it.
            Loader {
                visible: page.tab === "voa"
                active: Features.voa && page.tab === "voa"
                Layout.fillWidth: true
                source: active ? "../voa/VoaSettings.qml" : ""
            }

            // Extensions (build feature): what's in the folder, each with its own switch; new ones start off.
            ColumnLayout {
                visible: page.tab === "extensions"
                Layout.fillWidth: true
                spacing: 8

                RowLayout {
                    Layout.fillWidth: true
                    Label { Layout.fillWidth: true; text: qsTr("Extensions"); color: Theme.textSecondary }
                    FlatButton { text: qsTr("Open folder"); onClicked: Qt.openUrlExternally(Extensions.folder) }
                    FlatButton { text: qsTr("Reload"); onClicked: Extensions.rescan() }
                }
                Label {
                    Layout.fillWidth: true
                    text: Features.extensions && Extensions.list.length === 0
                          ? qsTr("None yet. Each extension is a folder with an extension.json and its mpv scripts (.lua or .js).")
                          : qsTr("Extensions run code inside the player: turn on only those you trust. They load as the next video opens; one turned off stays until you restart.")
                    color: Theme.textTertiary
                    font.pixelSize: Theme.fontSmall
                    wrapMode: Text.Wrap
                }
                Repeater {
                    model: Features.extensions ? Extensions.list : []
                    delegate: ColumnLayout {
                        id: ext
                        required property var modelData
                        Layout.fillWidth: true
                        Layout.topMargin: 8
                        spacing: 2
                        SettingSwitch {
                            Layout.fillWidth: true
                            enabled: ext.modelData.error === ""
                            text: ext.modelData.name + (ext.modelData.version ? "  " + ext.modelData.version : "")
                            checked: ext.modelData.enabled && ext.modelData.error === ""
                            onToggled: Extensions.setEnabled(ext.modelData.id, checked)
                        }
                        Label {
                            Layout.fillWidth: true
                            visible: text !== ""
                            text: ext.modelData.error !== "" ? qsTr("Can't load: %1").arg(ext.modelData.error)
                                  : [ext.modelData.description,
                                     ext.modelData.hosts.length ? qsTr("Plays links from %1, just for you.").arg(ext.modelData.hosts.join(", ")) : "",
                                     ext.modelData.controlsPlayback && Features.rooms
                                       ? qsTr("Controls playback: not loaded for videos opened as a room member without control.") : ""]
                                    .filter(s => s !== "").join(" ")
                            color: ext.modelData.error !== "" ? Theme.danger : Theme.textTertiary
                            font.pixelSize: Theme.fontSmall
                            wrapMode: Text.Wrap
                            textFormat: Text.PlainText // from the extension's own manifest
                        }
                        Loader { // ExtensionLoader.qml: its own settings panel (UI extensions), while it's on
                            Layout.fillWidth: true
                            Layout.topMargin: 4
                            Component.onCompleted: setSource("../extensions/ExtensionLoader.qml", { ext: ext.modelData, file: ext.modelData.ui.settings })
                        }
                    }
                }
            }

            // Advanced: only in builds made with the hooks feature (testing and automation)
            ColumnLayout {
                visible: page.tab === "advanced"
                Layout.fillWidth: true
                spacing: 8

                SettingSwitch {
                    Layout.fillWidth: true
                    text: qsTr("Allow hooks")
                    checked: page.hooksAllowed
                    onToggled: page.hooksAllowedToggled(checked)
                }
                Label {
                    Layout.fillWidth: true
                    text: qsTr("Experimental. Lets tests and agents on this computer control OpenRave through a local socket (the openrave:hooks skill). Off, nothing can, until you turn it back on. Hooks can't change Settings.")
                    color: Theme.textTertiary
                    font.pixelSize: Theme.fontSmall
                    wrapMode: Text.Wrap
                }
            }
        }
    }

    RowLayout {
        spacing: 12
        FlatButton { text: qsTr("Back"); onClicked: page.closed() }
        FlatButton {
            id: saveButton
            visible: Features.rooms || Features.movies // nothing to save otherwise
            accent: true
            text: qsTr("Save")
            enabled: nameField.text.trim() !== page.username || keyField.text.trim() !== ""
            onClicked: page.saved(nameField.text.trim(), keyField.text.trim())
        }
    }
}
