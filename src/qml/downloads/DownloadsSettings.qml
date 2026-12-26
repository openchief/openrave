import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts
import OpenRave

// Settings → Downloads (build feature "downloads", Downloads.h): which client, where files go, speed, seeding, the
// queue, the network, and the debug log. SettingsPage loads this by name. Changes apply at once; config.ini's
// [downloads] holds the same, to edit by hand.
ColumnLayout {
    id: panel
    spacing: 8
    property bool qbt: Downloads.client === "qbittorrent"
    property string message: ""
    readonly property var o: Downloads.options

    // A number option in a short field: empty is 0, which is "none" where noted.
    component NumberOption: RowLayout {
        id: opt
        property string key
        property string label
        property string unit
        property string none: ""
        property int maximum: 100000
        spacing: 12
        Label { text: opt.label; color: Theme.textPrimary; Layout.preferredWidth: 220; wrapMode: Text.Wrap }
        UnderlineField {
            objectName: "option:" + opt.key
            Layout.preferredWidth: 90
            text: panel.o[opt.key] > 0 || opt.none === "" ? String(panel.o[opt.key]) : ""
            placeholderText: opt.none
            validator: IntValidator { bottom: 0; top: opt.maximum }
            onEditingFinished: Downloads.setOption(opt.key, Number(text) || 0)
        }
        Label { text: opt.unit; color: Theme.textTertiary }
    }
    component Heading: Label { color: Theme.textSecondary; font.weight: Font.DemiBold; Layout.topMargin: 16 }
    component Note: Label { Layout.fillWidth: true; color: Theme.textTertiary; font.pixelSize: Theme.fontSmall; wrapMode: Text.Wrap }

    Label { text: qsTr("Download client"); color: Theme.textSecondary }
    RowLayout {
        spacing: 8
        FlatButton {
            objectName: "builtinClientButton"
            text: qsTr("Built in")
            accent: !panel.qbt
            onClicked: { panel.qbt = false; panel.message = ""; Downloads.useBuiltin() }
        }
        FlatButton {
            objectName: "qbittorrentClientButton"
            text: qsTr("qBittorrent")
            accent: panel.qbt
            onClicked: panel.qbt = true // used once Connect is pressed
        }
    }

    // Built in
    ColumnLayout {
        visible: !panel.qbt
        Layout.fillWidth: true
        Layout.topMargin: 8
        spacing: 8
        Label { text: qsTr("Download folder"); color: Theme.textSecondary }
        RowLayout {
            Layout.fillWidth: true
            spacing: 12
            Label {
                Layout.fillWidth: true
                text: Downloads.folder
                textFormat: Text.PlainText
                elide: Text.ElideMiddle
                color: Theme.textPrimary
            }
            FlatButton { text: qsTr("Change…"); onClicked: folderDialog.open() }
        }
    }

    // qBittorrent
    ColumnLayout {
        visible: panel.qbt
        Layout.fillWidth: true
        Layout.topMargin: 8
        spacing: 8
        Label { text: qsTr("qBittorrent Web UI address"); color: Theme.textSecondary }
        UnderlineField { id: urlField; Layout.fillWidth: true; text: Downloads.qbtUrl; placeholderText: "http://localhost:8080" }
        Label { text: qsTr("Username"); color: Theme.textSecondary }
        UnderlineField { id: userField; Layout.fillWidth: true; text: Downloads.qbtUser }
        Label { text: qsTr("Password"); color: Theme.textSecondary }
        UnderlineField {
            id: passwordField
            Layout.fillWidth: true
            echoMode: TextInput.Password
            inputMethodHints: Qt.ImhSensitiveData | Qt.ImhNoPredictiveText
            placeholderText: Downloads.client === "qbittorrent" ? "••••••••" : ""
            onAccepted: connectButton.clicked()
        }
        RowLayout {
            spacing: 12
            FlatButton {
                id: connectButton
                text: qsTr("Connect")
                accent: true
                onClicked: {
                    panel.message = Downloads.useQbittorrent(urlField.text, userField.text, passwordField.text)
                    passwordField.text = ""
                }
            }
            Label {
                Layout.fillWidth: true
                text: panel.message !== "" ? panel.message
                    : Downloads.client !== "qbittorrent" ? qsTr("Turn on the Web UI in qBittorrent's settings first.")
                    : Downloads.problem !== "" ? Downloads.problem : qsTr("Connected. Torrents go to its “openrave” category.")
                color: panel.message !== "" || (Downloads.client === "qbittorrent" && Downloads.problem !== "") ? Theme.danger : Theme.textTertiary
                font.pixelSize: Theme.fontSmall
                wrapMode: Text.Wrap
                textFormat: Text.PlainText
            }
        }
        Note { text: qsTr("With qBittorrent, speed, seeding and download order below apply to OpenRave's torrents only; its other settings stay in qBittorrent.") }
    }

    Heading { text: qsTr("Speed") }
    NumberOption { key: "downloadLimit"; label: qsTr("Download at most"); unit: qsTr("KB/s"); none: qsTr("No limit"); maximum: 10000000 }
    NumberOption { key: "uploadLimit"; label: qsTr("Upload at most"); unit: qsTr("KB/s"); none: qsTr("No limit"); maximum: 10000000 }
    SettingSwitch {
        visible: !panel.qbt
        objectName: "option:limitLocal"
        Layout.fillWidth: true
        text: qsTr("Limit peers on your local network too")
        checked: panel.o.limitLocal
        onToggled: Downloads.setOption("limitLocal", checked)
    }

    Heading { text: qsTr("Seeding") }
    SettingSwitch {
        objectName: "option:seeding"
        Layout.fillWidth: true
        text: qsTr("Seed after downloading")
        checked: panel.o.seeding
        onToggled: Downloads.setOption("seeding", checked)
    }
    RowLayout {
        enabled: panel.o.seeding
        opacity: enabled ? 1 : 0.4
        spacing: 12
        Label { text: qsTr("Stop at ratio"); color: Theme.textPrimary }
        UnderlineField {
            objectName: "option:ratioLimit"
            Layout.preferredWidth: 64
            text: panel.o.ratioLimit > 0 ? String(panel.o.ratioLimit) : ""
            placeholderText: qsTr("none")
            validator: DoubleValidator { bottom: 0; top: 100; decimals: 2; notation: DoubleValidator.StandardNotation }
            onEditingFinished: Downloads.setOption("ratioLimit", Number(text) || 0)
        }
        Label { text: qsTr("or after"); color: Theme.textPrimary }
        UnderlineField {
            objectName: "option:seedDays"
            Layout.preferredWidth: 48
            text: panel.o.seedDays > 0 ? String(panel.o.seedDays) : ""
            placeholderText: qsTr("none")
            validator: IntValidator { bottom: 0; top: 3650 }
            onEditingFinished: Downloads.setOption("seedDays", Number(text) || 0)
        }
        Label { text: qsTr("days"); color: Theme.textPrimary }
    }
    Note {
        text: panel.o.seeding ? qsTr("Whichever comes first. Leave both empty to seed until you remove the torrent.")
                              : qsTr("Off: a torrent stops as soon as it's downloaded, and shows as Done.")
    }

    // The built-in client's own: qBittorrent has these in its own settings
    ColumnLayout {
        visible: !panel.qbt
        Layout.fillWidth: true
        spacing: 8

        Heading { text: qsTr("Queue") }
        NumberOption { key: "maxActiveDownloads"; label: qsTr("Download at once"); unit: qsTr("torrents"); maximum: 100 }
        NumberOption { key: "maxActiveSeeds"; label: qsTr("Seed at once"); unit: qsTr("torrents"); maximum: 100 }
        NumberOption { key: "maxConnections"; label: qsTr("Connections at most"); unit: qsTr("peers"); maximum: 5000 }
        Note { text: qsTr("The rest wait, queued, and start as others finish.") }

        Heading { text: qsTr("Network") }
        NumberOption { key: "listenPort"; label: qsTr("Listening port"); none: qsTr("Any"); maximum: 65535 }
        SettingSwitch {
            objectName: "option:portForwarding"
            Layout.fillWidth: true
            text: qsTr("Open the port on the router (UPnP, NAT-PMP)")
            checked: panel.o.portForwarding
            onToggled: Downloads.setOption("portForwarding", checked)
        }
        SettingSwitch {
            objectName: "option:dht"
            Layout.fillWidth: true
            text: qsTr("Find peers through the DHT (needed for magnet links without trackers)")
            checked: panel.o.dht
            onToggled: Downloads.setOption("dht", checked)
        }
        SettingSwitch {
            objectName: "option:localPeers"
            Layout.fillWidth: true
            text: qsTr("Find peers on your local network")
            checked: panel.o.localPeers
            onToggled: Downloads.setOption("localPeers", checked)
        }
        RowLayout {
            spacing: 8
            Label { text: qsTr("Encryption"); color: Theme.textPrimary; Layout.preferredWidth: 220 }
            Repeater {
                model: [["prefer", qsTr("Prefer")], ["require", qsTr("Require")], ["off", qsTr("Off")]]
                delegate: FlatButton {
                    required property var modelData
                    objectName: "option:encryption:" + modelData[0]
                    text: modelData[1]
                    accent: panel.o.encryption === modelData[0]
                    leftPadding: 14
                    rightPadding: 14
                    onClicked: Downloads.setOption("encryption", modelData[0])
                }
            }
        }
        Note { text: qsTr("Require connects only to peers that encrypt, which can mean fewer peers. Torrenting shows your IP address to the other peers either way.") }
    }

    Heading { text: qsTr("Playing") }
    SettingSwitch {
        objectName: "option:sequential"
        Layout.fillWidth: true
        text: qsTr("Download in order, to play a file while it downloads")
        checked: panel.o.sequential
        onToggled: Downloads.setOption("sequential", checked)
    }
    Note { text: qsTr("Can be slower overall, and is a little less kind to the swarm.") }

    Heading { text: qsTr("Debug") }
    SettingSwitch {
        objectName: "option:debugLog"
        Layout.fillWidth: true
        text: qsTr("Write a log of the download client")
        checked: panel.o.debugLog
        onToggled: Downloads.setOption("debugLog", checked)
    }
    RowLayout {
        spacing: 12
        Note { text: qsTr("To client.log in the downloads folder of OpenRave's data, for finding out what went wrong.") }
        FlatButton { text: qsTr("Open folder"); onClicked: Qt.openUrlExternally(Downloads.logFolder) }
    }

    FolderDialog {
        id: folderDialog
        title: qsTr("Choose where downloads go")
        onAccepted: Downloads.setFolder(selectedFolder)
    }
}
