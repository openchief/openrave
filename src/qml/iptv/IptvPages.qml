import QtQml
import QtQuick
import OpenRave

// IPTV (build feature "iptv"): the TV screen and its categories, for LibraryView, which makes this only in builds
// with IPTV.
QtObject {
    id: pages
    required property Item library // LibraryView
    readonly property var categories: IptvClient.categories // the header's category menu on this section

    readonly property Component page: Component {
        IptvScreen {
            sidePadding: pages.library.sidePadding
            topInset: pages.library.topInset
            search: pages.library.searchText
            category: pages.library.category
            onPlayChannel: (channelId, stream) => pages.library.playChannel(channelId, stream)
        }
    }
}
