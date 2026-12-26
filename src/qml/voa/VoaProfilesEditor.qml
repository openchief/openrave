import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import OpenRave

// Settings → VOA → quality profiles and custom formats (build feature "voa", VoaProfiles.h): edit them here or in
// <home>/voa-profiles.json. Every change is saved at once, checked as the file is.
ColumnLayout {
    id: editor
    spacing: 8
    property string message: ""

    function clone(v) { return JSON.parse(JSON.stringify(v)) }
    // Change a copy, save it; what's shown comes back from Indexers, checked.
    function change(fn) {
        const profiles = clone(Indexers.profiles), formats = clone(Indexers.formats)
        fn(profiles, formats)
        message = Indexers.saveProfiles(profiles, formats)
    }

    component Small: FlatButton { leftPadding: 10; rightPadding: 10; topPadding: 5; bottomPadding: 5; font.pixelSize: Theme.fontSmall }
    component Note: Label { Layout.fillWidth: true; color: Theme.textTertiary; font.pixelSize: Theme.fontSmall; wrapMode: Text.Wrap }

    Label { text: qsTr("Quality profiles"); color: Theme.textSecondary; font.weight: Font.DemiBold; Layout.topMargin: 16 }
    Note { text: qsTr("Which qualities a title is wanted in, and when it's good enough: once a file reaches the cutoff, VOA stops looking for better.") }
    Repeater {
        model: Indexers.profiles
        delegate: Rectangle {
            id: card
            required property var modelData
            required property int index
            Layout.fillWidth: true
            implicitHeight: body.implicitHeight + 24
            radius: Theme.radiusTile
            color: Theme.surface
            ColumnLayout {
                id: body
                anchors { left: parent.left; right: parent.right; top: parent.top; margins: 12 }
                spacing: 8
                RowLayout {
                    UnderlineField {
                        objectName: "profileName:" + card.index
                        Layout.fillWidth: true
                        text: card.modelData.name
                        onEditingFinished: if (text.trim() !== card.modelData.name) editor.change((ps) => { ps[card.index].name = text.trim() })
                    }
                    Small {
                        text: qsTr("Delete")
                        visible: Indexers.profiles.length > 1
                        onClicked: editor.change((ps) => ps.splice(card.index, 1))
                    }
                }
                Label { text: qsTr("Wanted, worst to best"); color: Theme.textTertiary; font.pixelSize: Theme.fontSmall }
                Flow {
                    Layout.fillWidth: true
                    spacing: 4
                    Repeater {
                        model: Indexers.qualities
                        delegate: Small {
                            required property string modelData
                            text: modelData
                            accent: card.modelData.allowed.includes(modelData)
                            onClicked: editor.change((ps) => {
                                const a = ps[card.index].allowed, i = a.indexOf(modelData)
                                if (i >= 0) a.splice(i, 1); else a.push(modelData)
                                ps[card.index].allowed = Indexers.qualities.filter((q) => a.includes(q)) // kept in order
                            })
                        }
                    }
                }
                Label { text: qsTr("Good enough at (the cutoff)"); color: Theme.textTertiary; font.pixelSize: Theme.fontSmall }
                Flow {
                    Layout.fillWidth: true
                    spacing: 4
                    Repeater {
                        model: card.modelData.allowed
                        delegate: Small {
                            required property string modelData
                            text: modelData
                            accent: card.modelData.cutoff === modelData
                            onClicked: editor.change((ps) => { ps[card.index].cutoff = modelData })
                        }
                    }
                }
                SettingSwitch {
                    Layout.fillWidth: true
                    text: qsTr("Upgrade to better releases until the cutoff")
                    checked: card.modelData.upgrades
                    onToggled: editor.change((ps) => { ps[card.index].upgrades = checked })
                }
                RowLayout {
                    spacing: 12
                    Label { text: qsTr("Custom formats: at least"); color: Theme.textPrimary }
                    UnderlineField {
                        Layout.preferredWidth: 64
                        text: String(card.modelData.minScore)
                        validator: IntValidator { bottom: -100000; top: 100000 }
                        onEditingFinished: editor.change((ps) => { ps[card.index].minScore = Number(text) || 0 })
                    }
                    Label { text: qsTr("upgrade until"); color: Theme.textPrimary }
                    UnderlineField {
                        Layout.preferredWidth: 64
                        text: String(card.modelData.cutoffScore)
                        validator: IntValidator { bottom: -100000; top: 100000 }
                        onEditingFinished: editor.change((ps) => { ps[card.index].cutoffScore = Number(text) || 0 })
                    }
                }
                Repeater { // each custom format's score in this profile
                    model: Indexers.formats
                    delegate: RowLayout {
                        required property var modelData
                        spacing: 12
                        Label { text: modelData.name; color: Theme.textSecondary; Layout.preferredWidth: 200; elide: Text.ElideRight; textFormat: Text.PlainText }
                        UnderlineField {
                            Layout.preferredWidth: 64
                            text: String(card.modelData.scores[modelData.name] ?? 0)
                            validator: IntValidator { bottom: -100000; top: 100000 }
                            onEditingFinished: editor.change((ps) => { ps[card.index].scores[modelData.name] = Number(text) || 0 })
                        }
                    }
                }
            }
        }
    }
    Small {
        objectName: "addProfile"
        text: qsTr("Add a profile")
        onClicked: editor.change((ps) => ps.push({ name: qsTr("New profile"), allowed: Indexers.qualities.slice(Indexers.qualities.indexOf("HDTV-720p"), Indexers.qualities.indexOf("Remux-1080p") + 1),
                                                   cutoff: "Bluray-1080p", upgrades: true, scores: {}, minScore: 0, cutoffScore: 0 }))
    }

    Label { text: qsTr("Custom formats"); color: Theme.textSecondary; font.weight: Font.DemiBold; Layout.topMargin: 16 }
    Note { text: qsTr("A name and a pattern a release's name must match (or, turned around, must not), scored in each profile above. Other conditions (group, resolution, source, codec, HDR, required) can be set in voa-profiles.json in OpenRave's data folder.") }
    Repeater {
        model: Indexers.formats
        delegate: RowLayout {
            id: fmt
            required property var modelData
            required property int index
            readonly property var spec: modelData.specs[0] ?? ({ type: "title", value: "", negate: false })
            Layout.fillWidth: true
            spacing: 8
            UnderlineField {
                Layout.preferredWidth: 140
                text: fmt.modelData.name
                onEditingFinished: if (text.trim() !== fmt.modelData.name) editor.change((ps, fs) => {
                    const old = fmt.modelData.name, now = text.trim()
                    fs[fmt.index].name = now
                    for (const p of ps) if (old in p.scores) { p.scores[now] = p.scores[old]; delete p.scores[old] } // scores follow
                })
            }
            UnderlineField {
                Layout.fillWidth: true
                enabled: fmt.modelData.specs.length <= 1 && fmt.spec.type === "title"
                text: fmt.modelData.specs.length <= 1 && fmt.spec.type === "title" ? fmt.spec.value : qsTr("(conditions in voa-profiles.json)")
                placeholderText: qsTr("Pattern, e.g. \\b(x265|HEVC)\\b")
                onEditingFinished: editor.change((ps, fs) => { fs[fmt.index].specs = [{ type: "title", value: text, negate: fmt.spec.negate, required: false }] })
            }
            Small {
                text: fmt.spec.negate ? qsTr("Must not match") : qsTr("Must match")
                enabled: fmt.modelData.specs.length <= 1
                onClicked: editor.change((ps, fs) => { fs[fmt.index].specs = [{ type: "title", value: fmt.spec.value, negate: !fmt.spec.negate, required: false }] })
            }
            Small {
                text: qsTr("Delete")
                onClicked: editor.change((ps, fs) => { for (const p of ps) delete p.scores[fmt.modelData.name]; fs.splice(fmt.index, 1) })
            }
        }
    }
    Small {
        objectName: "addFormat"
        text: qsTr("Add a custom format")
        onClicked: editor.change((ps, fs) => fs.push({ name: qsTr("New format %1").arg(fs.length + 1), specs: [{ type: "title", value: "", negate: false, required: false }] }))
    }
    Label { Layout.fillWidth: true; visible: editor.message !== ""; text: editor.message; color: Theme.danger; wrapMode: Text.Wrap }
}
