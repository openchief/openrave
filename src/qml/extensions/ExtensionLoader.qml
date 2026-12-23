import QtQuick
import OpenRave

// Loads one QML file of a UI extension (Extensions.list entry's ui: button, settings or section). The extension's
// root item gets `extension` ({ id, name, folder, dataDir }) if it declares that property; through `import OpenRave`
// it also has Extensions.player, the main player. Its code runs with the app's own rights: only turned-on extensions
// are loaded, and their files were checked to be inside their folder (ExtensionManifest.h).
Loader {
    id: loader
    required property var ext // the Extensions.list entry
    property string file // its ui file URL, e.g. ext.ui.settings
    active: ext.enabled && ext.error === "" && file !== ""
    source: active ? file : ""
    onLoaded: if ("extension" in item) item.extension = { id: ext.id, name: ext.name, folder: ext.folder, dataDir: ext.dataDir }
    onStatusChanged: if (status === Loader.Error) console.warn("extension", ext.id + ": couldn't load", file)
}
