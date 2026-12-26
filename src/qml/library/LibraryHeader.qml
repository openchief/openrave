import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Controls.impl // IconImage
import QtQuick.Layouts
import OpenRave

// The window header's part for the library (build feature "library"): its sections' tabs, the category, search, and
// behind the < arrow a drawer of Favourites, the other sections' icons, the player button and the room (Main.qml keeps
// Settings beside it, and the room's door while in one). Main.qml loads it only in builds with the library. It gives
// way as the header narrows (the room open, a small screen) rather than running under the room: see `level`.
RowLayout {
    id: header
    required property var app // the window (Main.qml): section, search, playerMode, openSection()...
    readonly property var library: app.library // LibraryView, once loaded
    spacing: 16

    // The library's sections, those in this build: [key, title].
    readonly property var tabs: [["discover", qsTr("Discover"), Features.movies], ["movies", qsTr("Movies"), Features.movies],
                                 ["series", qsTr("Series"), Features.movies], ["iptv", qsTr("IPTV"), Features.iptv]]
                                .filter(s => s[2]) // each a build feature
                                .concat(Features.extensions ? Extensions.list.filter((e) => e.enabled && e.error === "" && e.ui.section !== "")
                                                                      .map((e) => ["ext:" + e.id, e.ui.sectionTitle]) : []) // UI extensions' tabs
    // The other sections, as icons beside Favourites: [key, title, icon].
    readonly property var others: [["available", qsTr("Available"), "warehouse"], ["requests", qsTr("Requests"), "list-plus"],
                                   ["downloads", qsTr("Download client"), "arrows-down-up"], ["voa", qsTr("VOA: find and download"), "film-strip"]]
                                   .filter((s) => Features[s[0]])
    readonly property bool browsing: !app.headerInDock && app.playerMode !== "full" // tabs, category and search show

    // The drawer behind the arrow: open, its icons slide out to the left and search and the category step aside.
    // Picking one of its icons folds it again, unless Settings keeps it open. Closed on every start.
    property bool open: false
    function picked() { if (!app.keepHeaderOpen) open = false }
    readonly property bool roomInDrawer: Features.rooms && app.p2p?.state !== "inRoom" && !app.roomOpen // else Main.qml shows the door
    readonly property int drawerIcons: 2 + others.length + (roomInDrawer ? 1 : 0) // Favourites, the others, the player, the room

    // How far it gives way to fit. Closed: 0 everything; 1 the tabs become one menu; 2 the category goes into that
    // menu; 3 search becomes a button. Open: 0 the tabs; 1 the tabs' menu; 2 no tabs, just the drawer. Worked out from
    // the parts' text (FontMetrics), not their items: a hidden item measures nothing, and the level would then swing
    // back and forth. Some slack on top, so an estimate a little short never puts the last icon under Settings.
    FontMetrics { id: label; font.family: Theme.fontFamily; font.pixelSize: Theme.fontBody; font.weight: Font.DemiBold }
    function pill(text, max) { return Math.min(label.advanceWidth(text), max ?? 1e6) + 14 + 10 + 6 + 14 + 2 } // + padding, caret
    function tabsWidth(menu) {
        return 12 + (menu ? pill(tabMenu.text) : tabs.reduce((w, t) => w + label.advanceWidth(t[1]) + 28 + 4, 0))
    }
    function total(parts) { return parts.reduce((a, b) => a + b, 0) + spacing * parts.length + 24 } // a gap each (the spacer's too), slack
    function needs(level) {
        const parts = [Theme.iconButtonLarge] // the arrow
        if (browsing) parts.push(tabsWidth(level >= 1))
        if (browsing && categoryButton.choices.length > 0 && level < 2) parts.push(pill(categoryButton.text, 180))
        if (browsing) parts.push(level >= 3 ? Theme.iconButtonLarge : 200) // the field, before it squeezes toward its minimum
        return total(parts)
    }
    function needsOpen(level) {
        const parts = [Theme.iconButtonLarge, drawerIcons * Theme.iconButtonLarge + (drawerIcons - 1) * drawerRow.spacing + drawerRow.leftPadding]
        if (browsing && level < 2) parts.push(tabsWidth(level === 1))
        return total(parts)
    }
    readonly property int level: width >= needs(0) ? 0 : width >= needs(1) ? 1 : width >= needs(2) ? 2 : 3
    readonly property int openLevel: width >= needsOpen(0) ? 0 : width >= needsOpen(1) ? 1 : 2
    readonly property bool drawerOut: open || drawer.visible // still folding counts: the tabs come back after it
    readonly property bool tabsAsMenu: drawerOut ? openLevel === 1 : level >= 1
    readonly property bool tabsShown: browsing && !(drawerOut && openLevel === 2)
    function togglePlayer() {
        app.showSettings = false
        app.miniClosed = false
        app.showPlayer = app.playerMode !== "full"
    }

    // A short list under its button (the tabs' menu): [{ key, text, icon, checked }].
    component MenuList: Popup {
        id: menu
        property var items: []
        signal picked(string key)
        y: parent.height + 8
        x: parent.width - width
        width: 240
        padding: 6
        background: Rectangle { color: Theme.surface; radius: Theme.radiusTile; border.width: 1; border.color: Theme.divider }
        contentItem: Column {
            Repeater {
                model: menu.items
                delegate: ItemDelegate {
                    id: entry
                    required property var modelData
                    width: menu.availableWidth
                    leftPadding: 12
                    rightPadding: 12
                    contentItem: RowLayout {
                        spacing: 10
                        IconImage {
                            source: "../../assets/icons/" + (entry.modelData.checked ? "check" : entry.modelData.icon || "check") + ".svg"
                            sourceSize: Qt.size(16, 16)
                            color: entry.modelData.checked ? Theme.accent : Theme.gray300
                            opacity: entry.modelData.checked || entry.modelData.icon ? 1 : 0
                        }
                        Label {
                            Layout.fillWidth: true
                            text: entry.modelData.text
                            textFormat: Text.PlainText
                            color: Theme.textPrimary
                            elide: Text.ElideRight
                        }
                    }
                    background: Rectangle { radius: Theme.radiusButton; color: entry.hovered ? Theme.controlHover : "transparent" }
                    onClicked: { menu.close(); menu.picked(entry.modelData.key) }
                }
            }
        }
    }

    // The library's sections as tabs (not while the player is full size: just its own buttons).
    Row {
        id: tabRow
        visible: header.tabsShown && !header.tabsAsMenu
        Layout.leftMargin: 12
        spacing: 4
        Repeater {
            model: header.tabs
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
    // The same as one menu, once they don't fit: the current section's name.
    AbstractButton {
        id: tabMenu
        objectName: "tabMenu" // DevHooks: click=tabMenu
        visible: header.tabsShown && header.tabsAsMenu
        Layout.leftMargin: 12
        hoverEnabled: true
        leftPadding: 14
        rightPadding: 10
        topPadding: 8
        bottomPadding: 8
        text: header.tabs.find((t) => t[0] === app.section)?.[1] ?? qsTr("Sections")
        Accessible.name: qsTr("Section: %1").arg(text)
        background: Rectangle {
            radius: Theme.radiusButton
            color: tabMenu.hovered || tabList.visible ? Qt.rgba(1, 1, 1, 0.08) : Theme.control
        }
        contentItem: RowLayout {
            spacing: 6
            Label { text: tabMenu.text; textFormat: Text.PlainText; color: Theme.textPrimary; font.weight: Font.DemiBold }
            IconImage { source: "../../assets/icons/caret-right.svg"; sourceSize: Qt.size(14, 14); rotation: 90; color: Theme.gray300 }
        }
        onClicked: tabList.visible ? tabList.close() : tabList.open()
        MenuList {
            id: tabList
            x: 0
            // The category too, once its pill doesn't fit.
            items: header.tabs.map((t) => ({ key: t[0], text: t[1], checked: t[0] === app.section }))
                .concat(!header.open && header.level >= 2 && categoryButton.choices.length > 0
                        ? [{ key: "category", text: qsTr("Category: %1").arg(categoryButton.text), icon: "caret-right" }] : [])
            onPicked: (key) => key === "category" ? categoryMenu.open() : app.openSection(key)
        }
    }

    Item { Layout.fillWidth: true }

    // The category, on sections that have them (LibraryView.categoryChoices): genres on Movies and Series, iptv-org's
    // categories on IPTV. A pill showing the choice; the menu lists them all.
    AbstractButton {
        id: categoryButton
        readonly property var choices: header.library?.categoryChoices ?? []
        readonly property string current: app.categories[app.section] ?? ""
        visible: header.browsing && choices.length > 0 && header.level < 2 && !header.open && !drawer.visible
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
            parent: header.level >= 2 ? tabMenu : categoryButton // from the tabs' menu, once the pill doesn't fit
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
        visible: header.browsing && header.level < 3 && !header.open && !drawer.visible // back once the drawer has folded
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

    // Search as a button, once even the squeezed field doesn't fit: the same search, in a field under it.
    IconButton {
        id: searchButton
        visible: header.browsing && header.level >= 3 && !header.open && !drawer.visible
        large: true
        icon.source: "../../assets/icons/magnifying-glass.svg"
        Accessible.name: qsTr("Search")
        ToolTip.visible: hovered && !searchPopup.visible
        ToolTip.text: qsTr("Search")
        checked: searchPopup.visible || app.search !== ""
        onClicked: searchPopup.visible ? searchPopup.close() : searchPopup.open()
        Popup {
            id: searchPopup
            y: parent.height + 8
            x: Math.min(0, header.width - parent.x - width) // under the button, inside the header
            width: 280
            padding: 12
            onOpened: popupField.forceActiveFocus()
            background: Rectangle { color: Theme.surface; radius: Theme.radiusTile; border.width: 1; border.color: Theme.divider }
            contentItem: UnderlineField {
                id: popupField
                placeholderText: searchField.placeholderText
                Accessible.name: qsTr("Search")
                text: app.search
                onTextChanged: app.search = text
                onTextEdited: { app.showPlayer = false; app.showSettings = false }
                Keys.onReturnPressed: { searchPopup.close(); header.library?.focusPage() }
                Keys.onEnterPressed: { searchPopup.close(); header.library?.focusPage() }
                Keys.onDownPressed: { searchPopup.close(); header.library?.focusPage() }
            }
        }
    }

    // The drawer: its icons slide out from the arrow to the left, and back.
    Item {
        id: drawer
        Layout.preferredWidth: header.open ? drawerRow.implicitWidth : 0
        Layout.preferredHeight: drawerRow.implicitHeight + 12 // room for the buttons' hover rings
        visible: Layout.preferredWidth > 0
        clip: true
        Behavior on Layout.preferredWidth { NumberAnimation { duration: 260; easing.type: Easing.OutCubic } }

        Row {
            id: drawerRow
            anchors { right: parent.right; verticalCenter: parent.verticalCenter }
            spacing: 16
            leftPadding: 6

            IconButton { // Favourites: what's been starred (FavoritesPage)
                objectName: "favoritesButton" // DevHooks: click=headerArrow first, then click=favoritesButton
                large: true
                icon.source: checked ? "../../assets/icons/star-fill.svg" : "../../assets/icons/star.svg" // Phosphor "star"
                Accessible.name: qsTr("Favourites")
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Favourites")
                checkable: true
                checked: app.section === "favorites" && app.playerMode !== "full" && !app.showSettings
                onClicked: { app.openSection("favorites"); header.picked() }
            }

            // Available, Requests and the download client, each a build feature.
            Repeater {
                model: header.others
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
                    onClicked: { app.openSection(modelData[0]); header.picked() }
                }
            }

            IconButton {
                objectName: "playerButton" // DevHooks: click=playerButton
                large: true
                icon.source: "../../assets/icons/monitor-play.svg" // Phosphor "monitor-play": the theatre
                Accessible.name: qsTr("Player")
                ToolTip.visible: hovered
                ToolTip.text: app.playerMode === "full" ? qsTr("Back to the library") : qsTr("Player")
                checkable: true
                checked: app.playerMode === "full"
                onClicked: { header.togglePlayer(); header.picked() }
            }

            IconButton { // the room, until you're in one (then Main.qml shows its door beside Settings)
                objectName: "drawerRoomButton" // DevHooks: click=drawerRoomButton
                visible: header.roomInDrawer
                large: true
                icon.source: "../../assets/icons/door.svg" // Phosphor "door"
                Accessible.name: qsTr("Room")
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Room")
                onClicked: { app.roomOpen = true; header.picked() }
            }
        }
    }

    IconButton { // < opens the drawer, > folds it
        objectName: "headerArrow" // DevHooks: click=headerArrow
        large: true
        icon.source: header.open ? "../../assets/icons/caret-right.svg" : "../../assets/icons/caret-left.svg" // Phosphor
        Accessible.name: header.open ? qsTr("Hide buttons") : qsTr("Show buttons")
        checked: header.open
        onClicked: header.open = !header.open
    }
}
