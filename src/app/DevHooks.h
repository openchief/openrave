#pragma once
// Dev aids, compiled only with -DOPENRAVE_DEV_OVERRIDES=ON (never in normal builds). They let the app be checked and
// driven without anyone clicking: screenshots, and two instances watching together (tests/watch_party.sh).
//
// OPENRAVE_GRAB=<file.png>      save the window after 3 s (or OPENRAVE_GRAB_MS), then quit
// OPENRAVE_OPEN=<video>         open it once the first frame is drawn (and play it, outside a room with no script)
// OPENRAVE_CREATE=<codefile>    create a room (OPENRAVE_MEDIA=host|all|free, default host), write its code to
//                               the file, and allow every join request
// OPENRAVE_JOIN=<codefile>      wait for the file, then join the room in it
// OPENRAVE_SCRIPT=<steps>       e.g. "2:play,15:pause,20:seek=100,30:rate=1.5,32:aspect=4:3,45:quit": seconds after the first peer
//                               connects (or after start, outside a room); steps go through SyncController like clicks
// OPENRAVE_OPEN_VIDEO=<link>    open a web video link in the room's player (MpvPlayer::loadVideo), like OPENRAVE_OPEN
// OPENRAVE_OPEN_LINK=<link>     open a link the way the link field does (SyncController::openVideo): extensions' sources
// OPENRAVE_SECTION=<name>       start on that nav section (discover, movies, series, iptv, available, requests)
// OPENRAVE_CATEGORY=<id>        and pick that category there (a TMDB genre id, or an iptv-org category like news)
// OPENRAVE_TITLE=movie/<id>     open that title page in the library (tv/<id> for a series)
// OPENRAVE_SCROLL=<s>[:<px>]    then scroll that title page down (400 px by default), that long after start
// OPENRAVE_TRAILER=<video id>  open the trailer player on it (TrailerPlayer.qml), once the first frame is drawn
// OPENRAVE_PLAY_CHANNEL=<id>    play that IPTV channel's first stream (in a room: for the room, like the IPTV page),
//                               OPENRAVE_PLAY_CHANNEL_MS after start (default 1000)
// OPENRAVE_WATCH_TRAILER=<s>    press the open title page's Watch trailer that many seconds after start
// OPENRAVE_TRACE=1              mute, and print "trace <epoch ms> <position> <paused>" every 250 ms to stderr

#include "IptvClient.h"
#include "MpvPlayer.h"
#include "P2PBridge.h"
#include "SyncController.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QFile>
#include <QQmlApplicationEngine>
#include <QQuickWindow>
#include <QTimer>
#include <cstdio>

namespace DevHooks {

inline void run(QQmlApplicationEngine &engine)
{
    const auto roots = engine.rootObjects();
    if (roots.isEmpty())
        return;
    QObject *root = roots.first();
    auto *player = root->findChild<MpvPlayer *>();
    auto *sync = root->findChild<SyncController *>();
    auto *p2p = root->findChild<P2PBridge *>();
    if (!player || !sync || !p2p)
        return;
    const auto env = [](const char *name) { return qEnvironmentVariable(name); };

    if (const QString grab = env("OPENRAVE_GRAB"); !grab.isEmpty()) {
        const int after = env("OPENRAVE_GRAB_MS").toInt();
        QTimer::singleShot(after > 0 ? after : 3000, root, [root, grab] {
            auto *window = qobject_cast<QQuickWindow *>(root);
            QCoreApplication::exit(window && window->grabWindow().save(grab) ? 0 : 1);
        });
    }

    const QString createFile = env("OPENRAVE_CREATE"), joinFile = env("OPENRAVE_JOIN"), script = env("OPENRAVE_SCRIPT");
    const bool inRoom = !createFile.isEmpty() || !joinFile.isEmpty();

    if (const QString section = env("OPENRAVE_SECTION"); !section.isEmpty())
        root->setProperty("section", section);
    if (const QString category = env("OPENRAVE_CATEGORY"); !category.isEmpty()) // for the section above
        root->setProperty("categories", QVariantMap{{root->property("section").toString(), category}});

    if (const QString title = env("OPENRAVE_TITLE"); !title.isEmpty()) {
        QObject *library = root->findChild<QObject *>(QStringLiteral("library"));
        if (library)
            QTimer::singleShot(500, library, [library, title] {
                QMetaObject::invokeMethod(library, "openTitle", QVariant(title.section('/', 0, 0)), QVariant(title.section('/', 1).toInt()));
            });
        const QString scroll = env("OPENRAVE_SCROLL");
        const double px = scroll.section(':', 1, 1).toDouble();
        if (const double at = scroll.section(':', 0, 0).toDouble(); at > 0 && library)
            QTimer::singleShot(int(at * 1000), library, [library, px] {
                if (QObject *page = library->findChild<QObject *>(QStringLiteral("titlePage")))
                    page->setProperty("contentY", page->property("contentY").toDouble() + (px > 0 ? px : 400));
            });
    }

    if (const QString channel = env("OPENRAVE_PLAY_CHANNEL"); !channel.isEmpty()) {
        // After OPENRAVE_SCRIPT's room has a peer, if there is one; otherwise once the window is up.
        const int after = env("OPENRAVE_PLAY_CHANNEL_MS").isEmpty() ? 1000 : env("OPENRAVE_PLAY_CHANNEL_MS").toInt();
        QTimer::singleShot(after, root, [root, channel] {
            if (QObject *view = root->findChild<QObject *>(QStringLiteral("playerView")))
                QMetaObject::invokeMethod(view, "playChannel", QVariant(channel), QVariant(0));
            root->setProperty("showPlayer", true);
        });
    }

    if (const QString after = env("OPENRAVE_WATCH_TRAILER"); !after.isEmpty()) {
        QTimer::singleShot(after.toInt() * 1000, root, [root] {
            if (QObject *page = root->findChild<QObject *>(QStringLiteral("titlePage")))
                QMetaObject::invokeMethod(page, "watchTrailer");
        });
    }

    if (const QString id = env("OPENRAVE_TRAILER"); !id.isEmpty()) {
        if (QObject *trailer = root->findChild<QObject *>(QStringLiteral("trailer")))
            QTimer::singleShot(500, trailer, [trailer, id] {
                QMetaObject::invokeMethod(trailer, "play", QVariant(id), QVariant(QStringLiteral("Trailer")), QVariant());
            });
    }

    if (const QString link = env("OPENRAVE_OPEN_VIDEO"); !link.isEmpty())
        QTimer::singleShot(500, player, [player, link] { player->loadVideo(link); });

    if (const QString link = env("OPENRAVE_OPEN_LINK"); !link.isEmpty())
        QTimer::singleShot(500, sync, [sync, link] { sync->openVideo(link); });

    if (const QString open = env("OPENRAVE_OPEN"); !open.isEmpty()) {
        // After the first frame: mpv's video output needs the player's renderer, made when it is first drawn.
        QTimer::singleShot(500, player, [player, open] { player->load(QUrl::fromLocalFile(open)); });
        if (!inRoom && script.isEmpty())
            QTimer::singleShot(1500, sync, [sync] { sync->play(); });
    }

    if (!createFile.isEmpty()) {
        const QString media = env("OPENRAVE_MEDIA");
        QTimer::singleShot(500, p2p, [p2p, media] { p2p->create(true, media.isEmpty() ? QStringLiteral("host") : media); });
        QObject::connect(p2p, &P2PBridge::joinRequest, p2p, [p2p](const QString &id) { p2p->approve(id, true); });
        QObject::connect(p2p, &P2PBridge::stateChanged, p2p, [p2p, createFile] {
            QFile f(createFile);
            if (!p2p->code().isEmpty() && !f.exists() && f.open(QIODevice::WriteOnly))
                f.write(p2p->code().toUtf8());
        });
    }

    if (!joinFile.isEmpty()) {
        auto *poll = new QTimer(p2p);
        QObject::connect(poll, &QTimer::timeout, p2p, [p2p, joinFile, poll] {
            QFile f(joinFile);
            if (!f.open(QIODevice::ReadOnly))
                return;
            poll->stop();
            p2p->join(QString::fromUtf8(f.readAll()).trimmed());
        });
        poll->start(200);
    }

    if (!script.isEmpty()) {
        auto start = [script, sync] {
            for (const QString &step : script.split(',')) {
                const double when = step.section(':', 0, 0).toDouble();
                const QString what = step.section(':', 1, -1); // the rest, which may hold a ':' itself (aspect=4:3)
                QTimer::singleShot(int(when * 1000), sync, [sync, what] {
                    std::fprintf(stderr, "step %lld %s\n", QDateTime::currentMSecsSinceEpoch(), qPrintable(what));
                    const QString name = what.section('=', 0, 0);
                    const QString text = what.section('=', 1);
                    const double arg = text.toDouble();
                    if (name == QLatin1String("quit")) QCoreApplication::quit();
                    else if (name == QLatin1String("play")) sync->play();
                    else if (name == QLatin1String("pause")) sync->pause();
                    else if (name == QLatin1String("seek")) sync->seek(arg);
                    else if (name == QLatin1String("rate")) sync->setRate(arg);
                    else if (name == QLatin1String("sync")) sync->syncToHost();
                    else if (name == QLatin1String("video")) sync->openVideo(text);
                    else if (name == QLatin1String("quality")) sync->player()->setQuality(text.toInt());
                    else if (name == QLatin1String("aspect")) sync->player()->setAspect(text);
                    else if (name == QLatin1String("crop")) sync->player()->setCrop(text);
                });
            }
        };
        if (inRoom) { // from the first peer on, so the steps happen with someone watching
            auto *started = new QObject(p2p);
            QObject::connect(p2p, &P2PBridge::peersChanged, started, [p2p, started, start] {
                if (p2p->peerCount() == 0)
                    return;
                start();
                delete started; // disconnects this
            });
        } else {
            start();
        }
    }

    if (env("OPENRAVE_TRACE") == QLatin1String("1")) {
        player->setMuted(true);
        auto *trace = new QTimer(player);
        QObject::connect(trace, &QTimer::timeout, player, [player] {
            std::fprintf(stderr, "trace %lld %.3f %d\n", QDateTime::currentMSecsSinceEpoch(), player->position(), int(player->paused()));
        });
        trace->start(250);
    }
}

} // namespace DevHooks
