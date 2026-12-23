#pragma once

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QStringList>
#include <QUrl>

// One extension: a folder in <OpenRave home>/extensions with an extension.json (the build feature "extensions"):
//   { "name": "Skip intro", "description": "...", "version": "1.0",
//     "mpv": ["skip-intro.lua"],          // mpv scripts (.lua or .js), relative to the folder
//     "controlsPlayback": true,          // its scripts seek/pause/change speed: kept out of rooms we don't control
//     "source": { "script": "source.mjs", "hosts": ["example.com"] },  // plays links from those hosts (and their
//                                        // subdomains): run by Bare as `source.mjs <link> <state dir>`, it prints one
//                                        // JSON line like resolver/resolve.mjs: { title, video, audio?, height?,
//                                        // qualities? } or { error }. Only for our own player, never shared in a room.
//     "ui": { "button": { "qml": "Panel.qml", "icon": "icon.svg", "tip": "My tool" },  // control bar: opens a popup
//             "settings": "Settings.qml",                                          // under its switch in Settings
//             "section": { "title": "Radio", "qml": "Page.qml" } } }              // a library tab
// The folder is the user's own, but its contents are still checked here: every file must stay inside the folder.
// Keys this version doesn't know are ignored.
struct ExtensionManifest
{
    QString id; // the folder name
    QString name;
    QString description;
    QString version;
    QStringList mpvScripts; // absolute paths, checked
    QString sourceScript; // absolute path, checked; empty: no source
    QStringList sourceHosts; // lowercase host names
    // UI (QML), absolute paths, checked; empty: not given
    QString buttonQml, buttonIcon, buttonTip, settingsQml, sectionTitle, sectionQml;
    bool controlsPlayback = false;
    QString error; // why it can't load; empty when it can

    static constexpr qint64 MaxManifest = 64 * 1024;

    static ExtensionManifest read(const QString &folder)
    {
        ExtensionManifest m;
        const QFileInfo dir(folder);
        m.id = dir.fileName();
        m.name = m.id;
        static const QRegularExpression validId(QStringLiteral("^[a-z0-9][a-z0-9_-]{0,63}$"));
        if (!validId.match(m.id).hasMatch())
            return m.fail(QStringLiteral("folder name must be lowercase letters, digits, - or _"));

        QFile file(dir.filePath() + QStringLiteral("/extension.json"));
        if (!file.exists())
            return m.fail(QStringLiteral("no extension.json"));
        if (file.size() > MaxManifest || !file.open(QIODevice::ReadOnly))
            return m.fail(QStringLiteral("extension.json can't be read"));
        QJsonParseError parse;
        const QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &parse);
        if (!doc.isObject())
            return m.fail(QStringLiteral("extension.json isn't a JSON object: ") + parse.errorString());
        const QJsonObject o = doc.object();

        m.name = o.value(QStringLiteral("name")).toString(m.id).left(64);
        m.description = o.value(QStringLiteral("description")).toString().left(300);
        m.version = o.value(QStringLiteral("version")).toString().left(32);
        m.controlsPlayback = o.value(QStringLiteral("controlsPlayback")).toBool(false);

        // A file the manifest names: inside the folder (canonical: symlinks and .. resolved, so nothing outside gets
        // in), with one of these suffixes. Empty, with why in `why`, if not.
        const QString root = dir.canonicalFilePath() + QLatin1Char('/');
        QString why;
        const auto inside = [&](const QString &rel, const QStringList &suffixes, const QString &what) -> QString {
            const QFileInfo f(QDir(dir.filePath()).filePath(rel));
            if (rel.isEmpty() || QDir::isAbsolutePath(rel) || !f.isFile() || !f.canonicalFilePath().startsWith(root))
                why = what + QStringLiteral(" not found in the folder: ") + rel;
            else if (!suffixes.contains(f.suffix()))
                why = what + QStringLiteral(" must be .") + suffixes.join(QStringLiteral(", .")) + QStringLiteral(": ") + rel;
            else
                return f.canonicalFilePath();
            return {};
        };

        const QJsonValue mpv = o.value(QStringLiteral("mpv"));
        if (!mpv.isUndefined() && !mpv.isArray())
            return m.fail(QStringLiteral("\"mpv\" must be a list of files"));
        for (const QJsonValue &v : mpv.toArray()) {
            const QString script = inside(v.toString(), {QStringLiteral("lua"), QStringLiteral("js")}, QStringLiteral("mpv script"));
            if (script.isEmpty())
                return m.fail(why);
            m.mpvScripts << script;
        }

        const QJsonValue source = o.value(QStringLiteral("source"));
        if (!source.isUndefined()) {
            const QJsonObject s = source.toObject();
            const QString script = inside(s.value(QStringLiteral("script")).toString(),
                                          {QStringLiteral("js"), QStringLiteral("mjs"), QStringLiteral("cjs")},
                                          QStringLiteral("the source script"));
            if (script.isEmpty())
                return m.fail(why);
            static const QRegularExpression validHost(QStringLiteral("^[a-z0-9]([a-z0-9-]*[a-z0-9])?(\\.[a-z0-9]([a-z0-9-]*[a-z0-9])?)+$"));
            const QJsonArray hosts = s.value(QStringLiteral("hosts")).toArray();
            for (const QJsonValue &h : hosts) {
                const QString host = h.toString().toLower();
                if (!validHost.match(host).hasMatch())
                    return m.fail(QStringLiteral("not a host name: ") + h.toString());
                m.sourceHosts << host;
            }
            if (m.sourceHosts.isEmpty() || m.sourceHosts.size() > 32)
                return m.fail(QStringLiteral("the source needs \"hosts\": 1 to 32 host names"));
            m.sourceScript = script;
        }

        const QJsonValue ui = o.value(QStringLiteral("ui"));
        if (!ui.isUndefined()) {
            const QStringList qml{QStringLiteral("qml")};
            const QJsonObject u = ui.toObject();
            if (u.contains(QStringLiteral("button"))) {
                const QJsonObject b = u.value(QStringLiteral("button")).toObject();
                m.buttonQml = inside(b.value(QStringLiteral("qml")).toString(), qml, QStringLiteral("the button's qml"));
                if (m.buttonQml.isEmpty())
                    return m.fail(why);
                m.buttonIcon = inside(b.value(QStringLiteral("icon")).toString(), {QStringLiteral("svg"), QStringLiteral("png")},
                                      QStringLiteral("the button's icon"));
                if (m.buttonIcon.isEmpty())
                    return m.fail(why);
                m.buttonTip = b.value(QStringLiteral("tip")).toString(m.name).left(64);
            }
            if (u.contains(QStringLiteral("settings"))) {
                m.settingsQml = inside(u.value(QStringLiteral("settings")).toString(), qml, QStringLiteral("the settings qml"));
                if (m.settingsQml.isEmpty())
                    return m.fail(why);
            }
            if (u.contains(QStringLiteral("section"))) {
                const QJsonObject sec = u.value(QStringLiteral("section")).toObject();
                m.sectionQml = inside(sec.value(QStringLiteral("qml")).toString(), qml, QStringLiteral("the section's qml"));
                if (m.sectionQml.isEmpty())
                    return m.fail(why);
                m.sectionTitle = sec.value(QStringLiteral("title")).toString(m.name).left(24);
            }
        }

        if (m.mpvScripts.isEmpty() && m.sourceScript.isEmpty() && m.buttonQml.isEmpty() && m.settingsQml.isEmpty()
            && m.sectionQml.isEmpty())
            return m.fail(QStringLiteral("nothing this version can load (no \"mpv\", \"source\" or \"ui\")"));
        return m;
    }

    // The link is for this extension's source: https, and its host is one of ours or a subdomain of one.
    bool takes(const QUrl &link) const
    {
        if (sourceScript.isEmpty() || link.scheme() != QLatin1String("https"))
            return false;
        const QString host = link.host().toLower();
        for (const QString &h : sourceHosts) {
            if (host == h || host.endsWith(QLatin1Char('.') + h))
                return true;
        }
        return false;
    }

private:
    ExtensionManifest fail(const QString &why)
    {
        error = why;
        mpvScripts.clear();
        sourceScript.clear();
        sourceHosts.clear();
        buttonQml.clear();
        buttonIcon.clear();
        settingsQml.clear();
        sectionQml.clear();
        return *this;
    }
};
