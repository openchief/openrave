import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import OpenRave

// IPTV as a TV screen (build feature "iptv"): one country's channels (IptvClient.country) in rows by category, as
// tiles. The focused tile tints the background and names its row and itself at the top; arrow keys move the focus,
// Enter (or a click) plays the channel's best stream, I (or a right-click) lists its streams. The header's search shows
// matching channels from every country as a grid; its category jumps to that row. Only channels with a stream that
// isn't known to be dead show, unless "Show all channels" is on.
FocusScope {
    id: screen
    // The header stays see-through over the screen's coloured background, as over a hero (LibraryView.overHero): the
    // rows scroll in their own view below it, so nothing ever runs under the header.
    readonly property bool hasHero: true
    readonly property real contentY: 0
    readonly property real originY: 0
    readonly property bool channelList: true // LibraryView: the header's search and category don't rebuild this page
    property real sidePadding: 48
    property real topInset: 72
    property string search: ""
    property string category: ""
    signal playChannel(string channelId, int stream)

    objectName: "iptvScreen" // DevHooks: showall=, the hooks' state
    property bool showAll: false
    property var rows: [] // IptvClient.rows
    property var results: [] // IptvClient.find, while searching
    readonly property bool searching: search.trim() !== ""
    property int rowIndex: 0
    property int colIndex: 0
    readonly property var focusedChannel: searching ? results[grid.currentIndex] ?? null
                                                    : rows[rowIndex]?.channels[colIndex] ?? null
    readonly property string tint: focusedChannel && IptvClient.revision >= 0 ? IptvClient.logoColor(focusedChannel.id) : ""
    property color glow: tint !== "" ? tint : Theme.page
    Behavior on glow { ColorAnimation { duration: 400 } }

    function reload() {
        if (IptvClient.status !== "ready") return
        rows = IptvClient.rows(IptvClient.country, showAll)
        rowIndex = 0
        colIndex = 0
        jumpToCategory()
    }
    function find() { results = searching && IptvClient.status === "ready" ? IptvClient.find(search, showAll) : [] }
    function jumpToCategory() {
        const i = category !== "" ? rows.findIndex((r) => r.id === category) : -1
        if (i < 0) return
        moveTo(i, 0)
    }
    function moveTo(row, col) {
        if (rows.length === 0) return
        rowIndex = Math.max(0, Math.min(row, rows.length - 1))
        colIndex = Math.max(0, Math.min(col, rows[rowIndex].channels.length - 1))
        rowsView.positionViewAtIndex(rowIndex, ListView.Contain)
        const item = rowsView.itemAtIndex(rowIndex)
        if (item) item.tiles.positionViewAtIndex(colIndex, ListView.Contain)
    }
    function play(channel) { if (channel) playChannel(channel.id, IptvClient.bestStream(channel.id)) }

    Component.onCompleted: { IptvClient.load(); reload(); find(); forceActiveFocus() }
    Connections {
        target: IptvClient
        function onStatusChanged() { screen.reload(); screen.find() }
        function onCountryChanged() { screen.reload() }
    }
    onShowAllChanged: { reload(); find() }
    onSearchChanged: find() // focus stays in the search field while typing (↓ or Enter there comes to the results)
    function focusResults() { if (searching) grid.forceActiveFocus(); else screen.forceActiveFocus() }
    onCategoryChanged: jumpToCategory()

    Keys.onPressed: (event) => {
        if (searching) { // the grid moves itself; Enter and I land here
            if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) play(focusedChannel)
            else if (event.key === Qt.Key_I && focusedChannel) picker.show(focusedChannel)
            else if (event.key === Qt.Key_F && focusedChannel) Favorites.toggle("channel", focusedChannel.id, focusedChannel)
            else return
            event.accepted = true
            return
        }
        switch (event.key) {
        case Qt.Key_Left: moveTo(rowIndex, colIndex - 1); break
        case Qt.Key_Right: moveTo(rowIndex, colIndex + 1); break
        case Qt.Key_Up: moveTo(rowIndex - 1, colIndex); break
        case Qt.Key_Down: moveTo(rowIndex + 1, colIndex); break
        case Qt.Key_Return:
        case Qt.Key_Enter: play(focusedChannel); break
        case Qt.Key_I: if (focusedChannel) picker.show(focusedChannel); break
        case Qt.Key_F: if (focusedChannel) Favorites.toggle("channel", focusedChannel.id, focusedChannel); break // star it
        default: return
        }
        event.accepted = true
    }

    // The ambient background: the focused tile's colour, fading into the page.
    Rectangle { anchors.fill: parent; color: Theme.page }
    Rectangle {
        anchors.fill: parent
        gradient: Gradient {
            GradientStop { position: 0; color: Qt.rgba(screen.glow.r, screen.glow.g, screen.glow.b, 0.42) }
            GradientStop { position: 0.55; color: Qt.rgba(screen.glow.r, screen.glow.g, screen.glow.b, 0.12) }
            GradientStop { position: 1; color: "transparent" }
        }
    }
    MouseArea { anchors.fill: parent; onPressed: (mouse) => { screen.forceActiveFocus(); mouse.accepted = false } }

    ColumnLayout {
        anchors { fill: parent; topMargin: screen.topInset + 12 }
        spacing: 0
        visible: IptvClient.status === "ready"

        // On the right: whether dead channels show, and the country.
        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: screen.sidePadding
            Layout.rightMargin: screen.sidePadding
            spacing: 16
            Item { Layout.fillWidth: true }
            Label { text: qsTr("Show all channels"); color: Theme.gray300 }
            Switch {
                checked: screen.showAll
                onToggled: { screen.showAll = checked; screen.forceActiveFocus() }
                Accessible.name: qsTr("Show all channels, also those without a working stream")
            }
            AbstractButton {
                id: countryButton
                readonly property var current: countryMenu.countries.find((c) => c.code === IptvClient.country)
                hoverEnabled: true
                leftPadding: 14
                rightPadding: 10
                topPadding: 8
                bottomPadding: 8
                Accessible.name: qsTr("Country: %1").arg(current?.name ?? IptvClient.country)
                background: Rectangle {
                    radius: height / 2
                    color: countryButton.hovered || countryMenu.visible ? Qt.rgba(1, 1, 1, 0.12) : Qt.rgba(1, 1, 1, 0.06)
                    border.width: 1
                    border.color: Theme.divider
                }
                contentItem: RowLayout {
                    spacing: 8
                    Label { text: countryButton.current?.flag ?? ""; font.pixelSize: 16 }
                    Label { textFormat: Text.PlainText; text: countryButton.current?.name ?? qsTr("Pick a country"); color: Theme.textPrimary; font.weight: Font.DemiBold }
                    Image { source: "../../assets/icons/caret-right.svg"; sourceSize: Qt.size(14, 14); rotation: 90 }
                }
                onClicked: countryMenu.visible ? countryMenu.close() : countryMenu.open()
                Popup {
                    id: countryMenu
                    property var countries: IptvClient.status === "ready" ? IptvClient.countries() : []
                    y: parent.height + 8
                    x: parent.width - width
                    width: 280
                    height: Math.min(countryList.contentHeight + 12, screen.height * 0.6)
                    padding: 6
                    onOpened: countryList.positionViewAtIndex(Math.max(0, countries.findIndex((c) => c.code === IptvClient.country)), ListView.Center)
                    background: Rectangle { color: Theme.surface; radius: Theme.radiusTile; border.width: 1; border.color: Theme.divider }
                    contentItem: ListView {
                        id: countryList
                        clip: true
                        boundsBehavior: Flickable.StopAtBounds
                        ScrollBar.vertical: ScrollBar {}
                        model: countryMenu.countries
                        delegate: ItemDelegate {
                            id: countryRow
                            required property var modelData
                            width: ListView.view.width
                            contentItem: RowLayout {
                                spacing: 10
                                Label { text: countryRow.modelData.flag; font.pixelSize: 16 }
                                Label { textFormat: Text.PlainText; Layout.fillWidth: true; text: countryRow.modelData.name; color: Theme.textPrimary; elide: Text.ElideRight }
                                Label { text: countryRow.modelData.count; color: Theme.textTertiary; font.pixelSize: Theme.fontSmall }
                            }
                            background: Rectangle {
                                radius: Theme.radiusButton
                                color: countryRow.modelData.code === IptvClient.country ? Theme.control : countryRow.hovered ? Theme.controlHover : "transparent"
                            }
                            onClicked: { IptvClient.country = countryRow.modelData.code; countryMenu.close(); screen.forceActiveFocus() }
                        }
                    }
                }
            }
        }

        // What's in focus: its row (or the search), and the channel.
        Label {
            Layout.topMargin: 28
            Layout.leftMargin: screen.sidePadding
            Layout.rightMargin: screen.sidePadding
            Layout.fillWidth: true
            text: screen.searching ? qsTr("Results for “%1”").arg(screen.search.trim()) : screen.rows[screen.rowIndex]?.name ?? ""
            color: Theme.textPrimary
            font.pixelSize: 44
            elide: Text.ElideRight
            textFormat: Text.PlainText
        }
        Label {
            Layout.topMargin: 6
            Layout.leftMargin: screen.sidePadding
            Layout.rightMargin: screen.sidePadding
            Layout.fillWidth: true
            text: !screen.focusedChannel ? " " : [screen.focusedChannel.name, screen.focusedChannel.altName,
                   screen.searching ? screen.focusedChannel.flag + " " + screen.focusedChannel.countryName : ""].filter((s) => s).join("  ·  ")
            color: Theme.gray300
            font.pixelSize: 16
            elide: Text.ElideRight
            textFormat: Text.PlainText
        }

        // The rows.
        ListView {
            id: rowsView
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.topMargin: 24
            visible: !screen.searching
            clip: true
            spacing: 8
            cacheBuffer: 400
            boundsBehavior: Flickable.StopAtBounds
            model: screen.rows
            delegate: Column {
                id: rowItem
                required property var modelData
                required property int index
                property alias tiles: tiles
                width: ListView.view.width
                spacing: 10
                Label {
                    leftPadding: screen.sidePadding
                    text: rowItem.modelData.name
                    textFormat: Text.PlainText
                    color: rowItem.index === screen.rowIndex ? Theme.textPrimary : Theme.textSecondary
                    font.pixelSize: 18
                    font.weight: Font.DemiBold
                }
                ListView {
                    id: tiles
                    width: parent.width
                    height: 135 + 44
                    orientation: ListView.Horizontal
                    spacing: 20
                    leftMargin: screen.sidePadding
                    rightMargin: screen.sidePadding
                    topMargin: 8 // room for the focused tile's glow
                    cacheBuffer: 600
                    boundsBehavior: Flickable.StopAtBounds
                    reuseItems: true // ChannelTile takes another channel in place (onChannelIdChanged)
                    model: rowItem.modelData.channels
                    delegate: ChannelTile {
                        required property var modelData
                        required property int index
                        channelId: modelData.id
                        name: modelData.name
                        info: modelData
                        focused: rowItem.index === screen.rowIndex && index === screen.colIndex
                        onHovered: { screen.rowIndex = rowItem.index; screen.colIndex = index }
                        onActivated: screen.play(modelData)
                        onMenu: picker.show(modelData)
                    }
                }
            }
        }

        // Search: matching channels from every country.
        GridView {
            id: grid
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.topMargin: 24
            Layout.leftMargin: screen.sidePadding
            visible: screen.searching
            clip: true
            cellWidth: 260
            cellHeight: 135 + 52
            boundsBehavior: Flickable.StopAtBounds
            reuseItems: true
            model: screen.results
            delegate: ChannelTile {
                required property var modelData
                required property int index
                channelId: modelData.id
                name: modelData.name
                info: modelData
                focused: index === grid.currentIndex
                onHovered: grid.currentIndex = index
                onActivated: screen.play(modelData)
                onMenu: picker.show(modelData)
            }
        }
    }

    EmptyState {
        anchors.centerIn: parent
        width: parent.width // its text wraps to this (centred alone it had no width, and the lines piled up)
        visible: IptvClient.status !== "ready" || (screen.searching ? screen.results.length === 0 : screen.rows.length === 0)
        title: IptvClient.status === "error" ? qsTr("Couldn't load the channels")
             : IptvClient.status !== "ready" ? qsTr("Loading channels…")
             : screen.searching ? qsTr("No channels match") : qsTr("No working channels here")
        text: IptvClient.status === "error" ? IptvClient.error
            : IptvClient.status !== "ready" ? qsTr("The channel list comes from iptv-org and is kept for a day.")
            : screen.searching ? qsTr("Try another name, or show all channels.")
            : qsTr("iptv-org lists no working stream for this country. Pick another country, or show all channels.")
        action: IptvClient.status === "error" ? qsTr("Try again") : ""
        onTriggered: IptvClient.load()
    }

    StreamPicker {
        id: picker
        width: Math.min(520, screen.width - 32)
        onPick: (channelId, stream) => screen.playChannel(channelId, stream)
    }
}
