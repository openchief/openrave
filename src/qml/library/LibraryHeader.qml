import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Controls.impl // IconImage
import QtQuick.Layouts
import OpenRave

// The window header's part for the library (build feature "library"): its sections' tabs, the category, search,
// Favourites, the other sections' icons, and the player button. Main.qml loads it only in builds with the library.
RowLayout {
    id: header
    required property var app // the window (Main.qml): section, search, playerMode, openSection()...
    readonly property var library: app.library // LibraryView, once loaded
    spacing: 16

    // The library's sections, those in this build (not while the player is full size: just its own buttons).
    Row {
        visible: !app.headerInDock && app.playerMode !== "full"
        Layout.leftMargin: 12
        spacing: 4
        Repeater {
            model: [["discover", qsTr("Discover"), Features.movies], ["movies", qsTr("Movies"), Features.movies],
                    ["series", qsTr("Series"), Features.movies], ["iptv", qsTr("IPTV"), Features.iptv]]
                   .filter(s => s[2]) // each a build feature
                   .concat(Features.extensions ? Extensions.list.filter((e) => e.enabled && e.error === "" && e.ui.section !== "")
                                                         .map((e) => ["ext:" + e.id, e.ui.sectionTitle]) : []) // UI extensions' tabs
            delegate: AbstractButton {
                id: tab
                required property var modelData
                // Still this section while searching IPTV: there the search narrows the list in place.
                readonly property bool current: app.section === modelData[0] && app.playerMode !== "full"
                                                && !app.showSettings && (app.search.trim() === "" || modelData[0] === "iptv")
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
                    color: tab.current ? Theme.control : tab.hovered ? Qt.rgba(1, 1, 1, 0.08) : "transparent"
                    Behavior on color { ColorAnimation { duration: Theme.duration } }
                }
                contentItem: Label {
                    text: tab.text
                    color: tab.current || tab.hovered ? Theme.textPrimary : Theme.gray300
                    font.weight: Font.DemiBold
                }
                onClicked: app.openSection(modelData[0])
            }
        }
    }

    Item { Layout.fillWidth: true }

    // The category, on sections that have them (LibraryView.categoryChoices): genres on Movies and Series, iptv-org's
    // categories on IPTV. A pill showing the choice; the menu lists them all.
    AbstractButton {
        id: categoryButton
        readonly property var choices: header.library?.categoryChoices ?? []
        readonly property string current: app.categories[app.section] ?? ""
        visible: !app.headerInDock && app.playerMode !== "full" && choices.length > 0
        hoverEnabled: true
        leftPadding: 14
        rightPadding: 10
        topPadding: 8
        bottomPadding: 8
        text: choices.find((c) => c.id === current)?.name ?? qsTr("All categories")
        Accessible.name: qsTr("Category: %1").arg(text)
        background: Rectangle {
            radius: height / 2
            // Mostly see-through (78%) even when a category is picked: the header stays light over the hero.
            color: categoryButton.current !== "" ? Qt.rgba(Theme.control.r, Theme.control.g, Theme.control.b, 0.22)
                 : categoryButton.hovered || categoryMenu.visible ? Qt.rgba(1, 1, 1, 0.08) : "transparent"
            border.width: 1
            border.color: Theme.divider
        }
        contentItem: RowLayout {
            spacing: 6
            Label {
                text: categoryButton.text
                textFormat: Text.PlainText
                color: categoryButton.current !== "" || categoryButton.hovered ? Theme.textPrimary : Theme.gray300
                font.weight: Font.DemiBold
                elide: Text.ElideRight
                Layout.maximumWidth: 180
            }
            IconImage {
                source: "../../assets/icons/caret-right.svg"
                sourceSize: Qt.size(14, 14)
                rotation: 90
                color: Theme.gray300
            }
        }
        onClicked: categoryMenu.visible ? categoryMenu.close() : categoryMenu.open()

        Popup {
            id: categoryMenu
            y: parent.height + 8
            x: parent.width - width
            width: 240
            height: Math.min(list.contentHeight + 12, app.height * 0.6)
            padding: 6
            background: Rectangle { color: Theme.surface; radius: Theme.radiusTile; border.width: 1; border.color: Theme.divider }
            contentItem: ListView {
                id: list
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ScrollBar {}
                model: [{ id: "", name: qsTr("All categories") }].concat(categoryButton.choices)
                delegate: ItemDelegate {
                    id: choice
                    required property var modelData
                    width: ListView.view.width
                    leftPadding: 12
                    rightPadding: 12
                    contentItem: RowLayout {
                        spacing: 10
                        IconImage {
                            source: "../../assets/icons/check.svg"
                            sourceSize: Qt.size(16, 16)
                            color: Theme.accent
                            opacity: choice.modelData.id === categoryButton.current ? 1 : 0
                        }
                        Label {
                            Layout.fillWidth: true
                            text: choice.modelData.name
                            textFormat: Text.PlainText
                            color: Theme.textPrimary
                            elide: Text.ElideRight
                        }
                    }
                    background: Rectangle { radius: Theme.radiusButton; color: choice.hovered ? Theme.controlHover : "transparent" }
                    onClicked: {
                        app.setCategory(choice.modelData.id)
                        app.showPlayer = false
                        app.showSettings = false
                        categoryMenu.close()
                    }
                }
            }
        }
    }

    UnderlineField {
        id: searchField
        objectName: "searchField" // DevHooks: OPENRAVE_STEPS click=searchField, type=...
        visible: !app.headerInDock && app.playerMode !== "full"
        // Typing stays here; ↓ or Enter goes down to the page (e.g. the IPTV results, to move with the arrows).
        Keys.onDownPressed: header.library?.focusPage()
        Keys.onReturnPressed: header.library?.focusPage()
        Keys.onEnterPressed: header.library?.focusPage()
        // Grows with the window (240 to 420 px); the layout still squeezes it toward the minimum when space runs out.
        Layout.preferredWidth: Math.max(240, Math.min(420, app.headerWidth * 0.3))
        Layout.minimumWidth: 120
        Layout.fillWidth: false
        leftPadding: 28
        placeholderText: app.section === "movies" ? qsTr("Search movies")
                       : app.section === "series" ? qsTr("Search series")
                       : app.section === "iptv" ? qsTr("Search channels or countries")
                       : qsTr("Search movies and series")
        Accessible.name: qsTr("Search")
        text: app.search
        onTextChanged: app.search = text // hooks set it too (search=), not only typing
        onTextEdited: { app.showPlayer = false; app.showSettings = false }
        IconImage {
            anchors.verticalCenter: parent.verticalCenter
            source: "../../assets/icons/magnifying-glass.svg" // Phosphor "magnifying-glass"
            sourceSize: Qt.size(18, 18)
            color: Theme.gray300
        }
    }

    IconButton { // Favourites: what's been starred (FavoritesPage)
        objectName: "favoritesButton" // DevHooks: OPENRAVE_STEPS click=favoritesButton
        large: true
        icon.source: checked ? "../../assets/icons/star-fill.svg" : "../../assets/icons/star.svg" // Phosphor "star"
        Accessible.name: qsTr("Favourites")
        ToolTip.visible: hovered
        ToolTip.text: qsTr("Favourites")
        checkable: true
        checked: app.section === "favorites" && app.playerMode !== "full" && !app.showSettings
        onClicked: app.openSection("favorites")
    }

    // Available, Requests and the download client: icons beside Favourites, each a build feature.
    Repeater {
        model: [["available", qsTr("Available"), "warehouse"], ["requests", qsTr("Requests"), "list-plus"],
                ["downloads", qsTr("Download client"), "arrows-down-up"]].filter((s) => Features[s[0]])
        delegate: IconButton {
            required property var modelData
            objectName: modelData[0] + "Button" // DevHooks: click=availableButton, requestsButton, downloadsButton
            large: true
            icon.source: "../../assets/icons/" + modelData[2] + ".svg" // Phosphor
            Accessible.name: modelData[1]
            ToolTip.visible: hovered
            ToolTip.text: modelData[1]
            checkable: true
            checked: app.section === modelData[0] && app.playerMode !== "full" && !app.showSettings
            onClicked: app.openSection(modelData[0])
        }
    }

    IconButton {
        large: true
        icon.source: "../../assets/icons/monitor-play.svg" // Phosphor "monitor-play": the theatre
        Accessible.name: qsTr("Player")
        ToolTip.visible: hovered
        ToolTip.text: app.playerMode === "full" ? qsTr("Back to the library") : qsTr("Player")
        checkable: true
        checked: app.playerMode === "full"
        onClicked: {
            app.showSettings = false
            app.miniClosed = false
            app.showPlayer = app.playerMode !== "full"
        }
    }
}
