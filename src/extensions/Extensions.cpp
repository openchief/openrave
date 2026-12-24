#include "Extensions.h"
#include "AppHome.h"
#include "Features.h"

#include <QDir>
#include <QQmlEngine>
#include <QSettings>

#include <algorithm>

namespace {

QString extensionsDir() { return AppHome::path() + QStringLiteral("/extensions"); }

QSettings config() { return QSettings(AppHome::configFile(), QSettings::IniFormat); } // the file QML's Settings uses

QString enabledKey(const QString &id) { return QStringLiteral("extensions/") + id; }

// Each extension's own place for state (a source's sessions, a UI extension's files): made when first used.
QString dataDir(const QString &id) { return AppHome::path() + QStringLiteral("/extension-data/") + id; }

} // namespace

Extensions::Extensions(QObject *parent)
    : QObject(parent)
{
    rescan();
}

Extensions *Extensions::instance()
{
    static Extensions *one = new Extensions; // lives as long as the app; QML is told not to delete it (create)
    return one;
}

Extensions *Extensions::create(QQmlEngine *, QJSEngine *)
{
    QQmlEngine::setObjectOwnership(instance(), QQmlEngine::CppOwnership);
    return instance();
}

void Extensions::rescan()
{
    m_found.clear();
    m_enabled.clear();
    if (BuildFeatures::Extensions) {
        QDir().mkpath(extensionsDir()); // so Settings' "Open folder" always has somewhere to go
        const QSettings settings = config();
        for (const QFileInfo &dir : QDir(extensionsDir()).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot)) {
            m_found << ExtensionManifest::read(dir.filePath());
            if (settings.value(enabledKey(m_found.last().id), false).toBool())
                m_enabled.insert(m_found.last().id);
            if (m_found.last().error.isEmpty() && m_enabled.contains(m_found.last().id))
                QDir().mkpath(dataDir(m_found.last().id)); // there before its code first runs
        }
        std::sort(m_found.begin(), m_found.end(), [](const auto &a, const auto &b) {
            return a.name.localeAwareCompare(b.name) < 0;
        });
    }
    emit changed();
}

QVariantList Extensions::list() const
{
    QVariantList out;
    for (const ExtensionManifest &m : m_found) {
        QStringList kinds;
        if (!m.mpvScripts.isEmpty())
            kinds << QStringLiteral("mpv");
        if (!m.sourceScript.isEmpty())
            kinds << QStringLiteral("source");
        if (!m.buttonQml.isEmpty() || !m.settingsQml.isEmpty() || !m.sectionQml.isEmpty())
            kinds << QStringLiteral("ui");
        const auto url = [](const QString &path) { return path.isEmpty() ? QString() : QUrl::fromLocalFile(path).toString(); };
        out << QVariantMap{{"id", m.id}, {"name", m.name}, {"description", m.description}, {"version", m.version},
                           {"kinds", kinds}, {"hosts", m.sourceHosts}, {"controlsPlayback", m.controlsPlayback},
                           {"enabled", m_enabled.contains(m.id)}, {"error", m.error},
                           {"folder", url(extensionsDir() + QLatin1Char('/') + m.id)}, {"dataDir", dataDir(m.id)},
                           {"ui", QVariantMap{{"button", url(m.buttonQml)}, {"icon", url(m.buttonIcon)}, {"tip", m.buttonTip},
                                              {"settings", url(m.settingsQml)}, {"section", url(m.sectionQml)},
                                              {"sectionTitle", m.sectionTitle}}}};
    }
    return out;
}

QUrl Extensions::folder() const
{
    return QUrl::fromLocalFile(extensionsDir());
}

void Extensions::setEnabled(const QString &id, bool on)
{
    config().setValue(enabledKey(id), on);
    if (on)
        m_enabled.insert(id);
    else
        m_enabled.remove(id);
    if (on)
        QDir().mkpath(dataDir(id));
    emit changed();
}

Extensions::Source Extensions::sourceFor(const QUrl &link) const
{
    for (const ExtensionManifest &m : m_found) {
        if (m.error.isEmpty() && m_enabled.contains(m.id) && m.takes(link))
            return {m.id, m.sourceScript, extensionsDir() + QLatin1Char('/') + m.id, dataDir(m.id)};
    }
    return {};
}

QStringList Extensions::mpvScripts(bool withPlayback) const
{
    QStringList out;
    for (const ExtensionManifest &m : m_found) {
        if (m.error.isEmpty() && m_enabled.contains(m.id) && (withPlayback || !m.controlsPlayback))
            out << m.mpvScripts;
    }
    return out;
}
