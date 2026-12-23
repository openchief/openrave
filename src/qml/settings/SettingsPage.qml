import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import OpenRave

// Settings: the username peers see as "name (a1b2c3)", the TMDB key (write-only: never shown back), and whether
// web videos (off by default) and title pages' background trailers (both apply at once, like Remove).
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
    property bool hooksAllowed: true
    signal hooksAllowedToggled(bool on)
    signal closed()

    spacing: 24
    property bool active: false // true while Settings is the open page (it can be hidden under the room on mobile)
    onActiveChanged: if (active) { nameField.text = username; keyField.text = "" } // a fresh open drops unsaved edits; hiding doesn't
    Component.onCompleted: nameField.text = username // also when Settings is open from the start

    Label { text: qsTr("Settings"); color: Theme.textPrimary; font.pixelSize: Theme.fontTitle; font.weight: Font.DemiBold }

    ColumnLayout {
        visible: Features.rooms // only peers see it
        Layout.fillWidth: true
        Layout.maximumWidth: 480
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

    ColumnLayout {
        visible: Features.library
        Layout.fillWidth: true
        Layout.maximumWidth: 480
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
        TmdbAttribution { Layout.fillWidth: true; Layout.topMargin: 8 }
    }

    ColumnLayout {
        visible: Features.hooks // only in builds made with the hooks feature (testing and automation)
        Layout.fillWidth: true
        Layout.maximumWidth: 480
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

    ColumnLayout {
        visible: Features.webVideo // not in this build: nothing to switch on
        Layout.fillWidth: true
        Layout.maximumWidth: 480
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
            Layout.fillWidth: true
            Layout.topMargin: 8
            enabled: page.webVideo
            text: qsTr("Play trailers behind title pages")
            checked: page.backgroundTrailers
            onToggled: page.backgroundTrailersToggled(checked)
        }
        Label {
            Layout.fillWidth: true
            opacity: page.webVideo ? 1 : 0.4
            text: qsTr("After a few seconds on a movie or series, its trailer plays muted in place of the backdrop.")
            color: Theme.textTertiary
            font.pixelSize: Theme.fontSmall
            wrapMode: Text.Wrap
        }
    }

    // Extensions (build feature): what's in the folder, each with its own switch; new ones start off.
    ColumnLayout {
        visible: Features.extensions
        Layout.fillWidth: true
        Layout.maximumWidth: 480
        spacing: 8

        RowLayout {
            Layout.fillWidth: true
            Label { Layout.fillWidth: true; text: qsTr("Extensions"); color: Theme.textSecondary }
            FlatButton { text: qsTr("Open folder"); onClicked: Qt.openUrlExternally(Extensions.folder) }
            FlatButton { text: qsTr("Reload"); onClicked: Extensions.rescan() }
        }
        Label {
            Layout.fillWidth: true
            text: Extensions.list.length === 0
                  ? qsTr("None yet. Each extension is a folder with an extension.json and its mpv scripts (.lua or .js).")
                  : qsTr("Extensions run code inside the player: turn on only those you trust. They load as the next video opens; one turned off stays until you restart.")
            color: Theme.textTertiary
            font.pixelSize: Theme.fontSmall
            wrapMode: Text.Wrap
        }
        Repeater {
            model: Extensions.list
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
                ExtensionLoader { // its own settings panel (UI extensions), while it's on
                    Layout.fillWidth: true
                    Layout.topMargin: 4
                    ext: parent.modelData // not ext.modelData: inside here `ext` is this loader's own property
                    file: parent.modelData.ui.settings
                }
            }
        }
    }

    RowLayout {
        spacing: 12
        FlatButton { text: qsTr("Back"); onClicked: page.closed() }
        FlatButton {
            id: saveButton
            visible: Features.rooms || Features.library // nothing to save otherwise
            accent: true
            text: qsTr("Save")
            enabled: nameField.text.trim() !== page.username || keyField.text.trim() !== ""
            onClicked: page.saved(nameField.text.trim(), keyField.text.trim())
        }
    }

    Item { Layout.fillHeight: true }
}
