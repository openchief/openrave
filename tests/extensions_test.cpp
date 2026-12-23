// Checks ExtensionManifest::read: a good extension loads with its scripts, and anything that would load a file from
// outside its own folder, or isn't an mpv script, is refused with a reason. Run with ctest.
#include "ExtensionManifest.h"

#include <QTemporaryDir>

#include <cstdio>

static int failures = 0;

static void expect(bool ok, const char *what)
{
    if (ok)
        return;
    ++failures;
    std::printf("FAIL %s\n", what);
}

static void write(const QString &path, const QByteArray &data)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    if (f.open(QIODevice::WriteOnly))
        f.write(data);
}

// An extension folder with this manifest and these (empty) files; returns its path.
static QString make(const QTemporaryDir &home, const QString &id, const QByteArray &manifest, const QStringList &files = {})
{
    const QString dir = home.filePath(id);
    QDir().mkpath(dir);
    if (!manifest.isNull())
        write(dir + "/extension.json", manifest);
    for (const QString &f : files)
        write(dir + "/" + f, "-- script");
    return dir;
}

int main()
{
    QTemporaryDir home;
    write(home.filePath("outside.lua"), "-- not ours");

    const auto good = ExtensionManifest::read(make(home, "skip-intro",
        R"({"name": "Skip intro", "version": "1.0", "mpv": ["main.lua", "lib/more.js"], "controlsPlayback": true})",
        {"main.lua", "lib/more.js"}));
    expect(good.error.isEmpty(), "a good extension loads");
    expect(good.name == "Skip intro" && good.version == "1.0" && good.controlsPlayback, "manifest fields are read");
    expect(good.mpvScripts.size() == 2 && good.mpvScripts[0].endsWith("/skip-intro/main.lua"), "scripts in order, absolute");

    const auto plain = ExtensionManifest::read(make(home, "night", R"({"mpv": ["n.js"]})", {"n.js"}));
    expect(plain.error.isEmpty() && plain.name == "night" && !plain.controlsPlayback, "name defaults to the folder");

    expect(!ExtensionManifest::read(make(home, "Bad Name", R"({"mpv": ["a.lua"]})", {"a.lua"})).error.isEmpty(),
           "folder names are checked");
    expect(!ExtensionManifest::read(make(home, "no-manifest", QByteArray(), {"a.lua"})).error.isEmpty(),
           "a folder without extension.json is refused");
    expect(!ExtensionManifest::read(make(home, "broken", "{not json", {"a.lua"})).error.isEmpty(),
           "broken JSON is refused");
    expect(!ExtensionManifest::read(make(home, "escape", R"({"mpv": ["../outside.lua"]})")).error.isEmpty(),
           ".. can't reach outside the folder");
    const QString abs = home.filePath("outside.lua");
    expect(!ExtensionManifest::read(make(home, "absolute", "{\"mpv\": [\"" + abs.toUtf8() + "\"]}")).error.isEmpty(),
           "absolute paths are refused");
    expect(!ExtensionManifest::read(make(home, "shell", R"({"mpv": ["run.sh"]})", {"run.sh"})).error.isEmpty(),
           "only .lua and .js");
    expect(!ExtensionManifest::read(make(home, "missing", R"({"mpv": ["gone.lua"]})")).error.isEmpty(),
           "a missing script is refused");
    expect(!ExtensionManifest::read(make(home, "empty", R"({"name": "Nothing"})")).error.isEmpty(),
           "an extension with nothing to load is refused");
    expect(!ExtensionManifest::read(make(home, "not-list", R"({"mpv": "a.lua"})", {"a.lua"})).error.isEmpty(),
           "mpv must be a list");
    // Video sources: a script in the folder and the hosts it plays; links must be https on one of those hosts.
    const auto source = ExtensionManifest::read(make(home, "my-source",
        R"({"name": "My source", "source": {"script": "src.mjs", "hosts": ["example.com", "Video.Test.org"]}})",
        {"src.mjs"}));
    expect(source.error.isEmpty() && source.sourceScript.endsWith("/my-source/src.mjs"), "a source loads on its own");
    expect(source.sourceHosts == QStringList({"example.com", "video.test.org"}), "hosts are lowercased");
    expect(source.takes(QUrl("https://example.com/v/1")), "its host");
    expect(source.takes(QUrl("https://www.example.com/v/1")), "a subdomain");
    expect(!source.takes(QUrl("https://notexample.com/v/1")), "not a lookalike host");
    expect(!source.takes(QUrl("https://example.com.evil.net/v/1")), "not a host with ours in front");
    expect(!source.takes(QUrl("http://example.com/v/1")), "https only");
    expect(!ExtensionManifest::read(make(home, "src-escape", R"({"source": {"script": "../outside.lua", "hosts": ["a.com"]}})")).error.isEmpty(),
           "a source script can't be outside the folder");
    expect(!ExtensionManifest::read(make(home, "src-type", R"({"source": {"script": "s.lua", "hosts": ["a.com"]}})", {"s.lua"})).error.isEmpty(),
           "a source script is JavaScript");
    expect(!ExtensionManifest::read(make(home, "src-nohosts", R"({"source": {"script": "s.mjs"}})", {"s.mjs"})).error.isEmpty(),
           "a source needs hosts");
    expect(!ExtensionManifest::read(make(home, "src-badhost", R"({"source": {"script": "s.mjs", "hosts": ["*"]}})", {"s.mjs"})).error.isEmpty(),
           "hosts must be host names");
    expect(!ExtensionManifest::read(make(home, "src-bare", R"({"source": {"script": "s.mjs", "hosts": ["localhost"]}})", {"s.mjs"})).error.isEmpty(),
           "a host needs a dot");

    // UI: QML files and an icon, all inside the folder.
    const auto ui = ExtensionManifest::read(make(home, "radio",
        R"({"name": "Radio", "ui": {"button": {"qml": "Panel.qml", "icon": "icon.svg"}, "settings": "Settings.qml",
            "section": {"title": "Radio", "qml": "Page.qml"}}})",
        {"Panel.qml", "icon.svg", "Settings.qml", "Page.qml"}));
    expect(ui.error.isEmpty() && ui.buttonQml.endsWith("/Panel.qml") && ui.settingsQml.endsWith("/Settings.qml")
           && ui.sectionQml.endsWith("/Page.qml") && ui.sectionTitle == "Radio", "a UI extension loads on its own");
    expect(ui.buttonTip == "Radio", "the button's tip defaults to the name");
    expect(!ExtensionManifest::read(make(home, "ui-escape", R"({"ui": {"settings": "../outside.lua"}})")).error.isEmpty(),
           "UI files can't be outside the folder");
    expect(!ExtensionManifest::read(make(home, "ui-type", R"({"ui": {"settings": "s.js"}})", {"s.js"})).error.isEmpty(),
           "UI files are .qml");
    expect(!ExtensionManifest::read(make(home, "ui-noicon", R"({"ui": {"button": {"qml": "p.qml"}}})", {"p.qml"})).error.isEmpty(),
           "a button needs an icon");
    expect(!ExtensionManifest::read(make(home, "ui-badicon", R"({"ui": {"button": {"qml": "p.qml", "icon": "i.exe"}}})",
                                         {"p.qml", "i.exe"})).error.isEmpty(),
           "an icon is .svg or .png");

#ifndef Q_OS_WIN
    const QString linked = make(home, "linked", R"({"mpv": ["link.lua"]})");
    QFile::link(abs, linked + "/link.lua");
    const auto viaLink = ExtensionManifest::read(linked);
    expect(!viaLink.error.isEmpty() && viaLink.mpvScripts.isEmpty(), "a symlink can't point outside the folder");
#endif

    if (failures == 0)
        std::printf("extensions: ok\n");
    return failures == 0 ? 0 : 1;
}
