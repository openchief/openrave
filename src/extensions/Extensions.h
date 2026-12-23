#pragma once

#include "ExtensionManifest.h"

#include <QObject>
#include <QUrl>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

class QJSEngine;
class QQmlEngine;

// The extensions in <OpenRave home>/extensions (ExtensionManifest.h), and which ones the user turned on in Settings
// (config.ini, [extensions]; new ones start off). Build feature "extensions": without it the list is always empty.
class Extensions : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    // [{ id, name, description, version, kinds, hosts, controlsPlayback, enabled, error, folder, dataDir,
    //    ui: { button, icon, tip, settings, section, sectionTitle } (file URLs; "" if not given) }], by name
    Q_PROPERTY(QVariantList list READ list NOTIFY changed)
    Q_PROPERTY(bool hasSources READ hasSources NOTIFY changed) // a turned-on extension plays links: the link field shows
    Q_PROPERTY(QUrl folder READ folder CONSTANT)
    // The main player (PlayerView sets it), for UI extensions: Extensions.player.paused, .seek(s)...
    Q_PROPERTY(QObject *player MEMBER m_player NOTIFY playerChanged)

public:
    static Extensions *instance();
    static Extensions *create(QQmlEngine *, QJSEngine *); // QML gets the same one C++ uses

    QVariantList list() const;
    QUrl folder() const;
    Q_INVOKABLE void rescan();
    Q_INVOKABLE void setEnabled(const QString &id, bool on);

    // Scripts of the turned-on extensions; withPlayback false leaves out those that control playback.
    QStringList mpvScripts(bool withPlayback) const;

    // The turned-on extension whose source plays this link (ExtensionManifest::takes); script empty if none.
    struct Source { QString id, script, folder, stateDir; };
    Source sourceFor(const QUrl &link) const;
    bool hasSources() const;

signals:
    void changed();
    void playerChanged();

private:
    explicit Extensions(QObject *parent = nullptr);
    QList<ExtensionManifest> m_found;
    QObject *m_player = nullptr;
};
