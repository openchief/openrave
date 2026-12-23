#pragma once

#include <functional>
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
// OPENRAVE_PLAY_CHANNEL=<id>    play that IPTV channel's default stream (in a room: for the room, like the IPTV page),
//                               OPENRAVE_PLAY_CHANNEL_MS after start (default 1000)
// OPENRAVE_WATCH_TRAILER=<s>    press the open title page's Watch trailer that many seconds after start
// OPENRAVE_STEPS=<steps>       e.g. "8:key=Right,9:key=Enter,20:key=Escape,21:shot=/tmp/a.png": seconds after start, a key
//                               pressed on the window (Left Right Up Down Enter I Space; Escape runs back(), as the Esc shortcut
//                               does), "player" (open the full player) or a screenshot; prints "step ..." lines, and one each time the player opens something
// OPENRAVE_TRACE=1              mute, and print "trace <epoch ms> <position> <paused>" every 250 ms to stderr

#include "IptvClient.h"
#include "MpvPlayer.h"
#include "P2PBridge.h"
#include "SyncController.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QFile>
#include <QKeyEvent>
#include <QMouseEvent>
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
        // Once the channel list is in (and OPENRAVE_PLAY_CHANNEL_MS has passed): its default stream, as Enter would.
        const int after = env("OPENRAVE_PLAY_CHANNEL_MS").isEmpty() ? 1000 : env("OPENRAVE_PLAY_CHANNEL_MS").toInt();
        QTimer::singleShot(after, root, [root, channel] {
            IptvClient::instance()->load();
            auto *poll = new QTimer(root);
            QObject::connect(poll, &QTimer::timeout, root, [root, channel, poll] {
                if (IptvClient::instance()->status() != QLatin1String("ready"))
                    return;
                poll->deleteLater();
                if (QObject *view = root->findChild<QObject *>(QStringLiteral("playerView")))
                    QMetaObject::invokeMethod(view, "playChannel", QVariant(channel), QVariant(IptvClient::instance()->bestStream(channel)));
                root->setProperty("showPlayer", true);
            });
            poll->start(200);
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
                    else if (name == QLatin1String("channel")) sync->openChannel(text.section('#', 0, 0), text.section('#', 1).toInt()); // id#stream
                    else if (name == QLatin1String("quality")) sync->player()->setQuality(text.toInt());
                    else if (name == QLatin1String("aspect")) sync->player()->setAspect(text);
                    else if (name == QLatin1String("crop")) sync->player()->setCrop(text);
                });
            }
        };
        QObject::connect(sync->player(), &MpvPlayer::loadedChanged, sync, [sync] { // what opened: the room tests check it
            if (sync->player()->loaded())
                std::fprintf(stderr, "media %lld %s %d\n", QDateTime::currentMSecsSinceEpoch(),
                             qPrintable(sync->player()->channelId()), sync->player()->channelStream());
        });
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

    if (const QString steps = env("OPENRAVE_STEPS"); !steps.isEmpty()) {
        auto *window = qobject_cast<QQuickWindow *>(root);
        for (const QString &step : steps.split(QLatin1Char(','))) {
            const int at = int(step.section(QLatin1Char(':'), 0, 0).toDouble() * 1000);
            const QString what = step.section(QLatin1Char(':'), 1);
            QTimer::singleShot(at, root, [root, window, what] {
                const QString arg = what.section(QLatin1Char('='), 1);
                if (what.startsWith(QLatin1String("drag="))) { // press in an item's middle, move 200 px left, release
                    auto *item = root->findChild<QQuickItem *>(arg);
                    auto *frame = root->findChild<QQuickItem *>(QStringLiteral("playerFrame"));
                    if (!item || !window || !frame)
                        return;
                    const QPointF at = item->mapToScene(QPointF(item->width() / 2, item->height() / 2));
                    const qreal before = frame->x();
                    const auto send = [window](QEvent::Type type, QPointF p, Qt::MouseButton b, Qt::MouseButtons bs) {
                        QMouseEvent e(type, p, p, window->mapToGlobal(p), b, bs, Qt::NoModifier);
                        QCoreApplication::sendEvent(window, &e);
                    };
                    send(QEvent::MouseMove, at, Qt::NoButton, Qt::NoButton);
                    send(QEvent::MouseButtonPress, at, Qt::LeftButton, Qt::LeftButton);
                    for (int i = 1; i <= 10; ++i)
                        send(QEvent::MouseMove, at - QPointF(20 * i, 0), Qt::NoButton, Qt::LeftButton);
                    send(QEvent::MouseButtonRelease, at - QPointF(200, 0), Qt::LeftButton, Qt::NoButton);
                    std::printf("step drag %s: player moved from x=%.0f to x=%.0f, player: %s\n", qPrintable(arg), before, frame->x(),
                                qPrintable(root->property("playerMode").toString()));
                } else if (what.startsWith(QLatin1String("click="))) { // the mouse over an item (hover first), then a click
                    auto *item = root->findChild<QQuickItem *>(arg);
                    // List delegates (e.g. IPTV tiles) hang off the visual tree only: the first visible one there.
                    std::function<QQuickItem *(QQuickItem *)> visual = [&](QQuickItem *at) -> QQuickItem * {
                        for (QQuickItem *c : at->childItems()) {
                            if (c->objectName() == arg && c->isVisible())
                                return c;
                            if (QQuickItem *found = visual(c))
                                return found;
                        }
                        return nullptr;
                    };
                    if ((!item || !item->isVisible()) && window)
                        if (QQuickItem *found = visual(window->contentItem()))
                            item = found;
                    if (!item || !window) {
                        std::printf("step click %s: no such item\n", qPrintable(arg));
                        std::fflush(stdout);
                        return;
                    }
                    const QPointF at = item->mapToScene(QPointF(item->width() / 2, item->height() / 2));
                    // Like a real pointer: first over what's around it (so hover-only items appear), then onto it.
                    for (const QPointF &p : {at - QPointF(item->width(), -item->height()), at}) {
                        QMouseEvent move(QEvent::MouseMove, p, p, window->mapToGlobal(p), Qt::NoButton, Qt::NoButton, Qt::NoModifier);
                        QCoreApplication::sendEvent(window, &move);
                        QCoreApplication::processEvents();
                    }
                    const bool hovered = item->property("hovered").toBool();
                    // At a hand's pace: press a moment after arriving, release a moment later.
                    QTimer::singleShot(300, window, [root, window, item, at, hovered, arg] {
                        QMouseEvent press(QEvent::MouseButtonPress, at, at, window->mapToGlobal(at), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
                        QCoreApplication::sendEvent(window, &press);
                        const bool pressed = item->property("pressed").toBool();
                        QObject *grabber = press.exclusiveGrabber(press.points().first());
                        QString chain;
                        for (auto *p = qobject_cast<QQuickItem *>(grabber); p; p = p->parentItem())
                            chain += QString::fromLatin1(p->metaObject()->className()).section(QLatin1Char('_'), 0, 0)
                                     + (p->objectName().isEmpty() ? QString() : QLatin1Char('#') + p->objectName()) + QStringLiteral(" < ");
                        std::printf("step press grabbed by: %s %s\n", grabber ? grabber->metaObject()->className() : "nothing", qPrintable(chain));
                        QTimer::singleShot(120, window, [root, window, item, at, hovered, pressed, arg] {
                            QMouseEvent release(QEvent::MouseButtonRelease, at, at, window->mapToGlobal(at), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
                            QCoreApplication::sendEvent(window, &release);
                            auto *player = root->findChild<MpvPlayer *>();
                            std::printf("step click %s (visible %d, hovered %d, pressed %d) -> player: %s, room: %d\n", qPrintable(arg), item->isVisible(),
                                        hovered, pressed, qPrintable(root->property("playerMode").toString()), root->property("roomOpen").toBool());
                            QTimer::singleShot(1500, root, [root, player] { // once mpv has answered
                                std::printf("step after: player %s, loaded %d, opening %d\n", qPrintable(root->property("playerMode").toString()),
                                            player && player->loaded(), player && player->opening());
                                std::fflush(stdout);
                            });
                            std::fflush(stdout);
                        });
                    });
                } else if (what.startsWith(QLatin1String("type="))) { // letters typed one by one, where the focus is
                    for (const QChar c : arg) {
                        QKeyEvent press(QEvent::KeyPress, 0, Qt::NoModifier, QString(c)), release(QEvent::KeyRelease, 0, Qt::NoModifier, QString(c));
                        QCoreApplication::sendEvent(window, &press);
                        QCoreApplication::sendEvent(window, &release);
                    }
                    QQuickItem *focus = window ? window->activeFocusItem() : nullptr;
                    std::printf("step type %s (focus now: %s %s)\n", qPrintable(arg), focus ? focus->metaObject()->className() : "none",
                                focus ? qPrintable(focus->objectName()) : "");
                } else if (what.startsWith(QLatin1String("open="))) { // as if pasted in the link field
                    if (auto *sync = root->findChild<SyncController *>())
                        sync->openVideo(arg);
                    std::printf("step open %s\n", qPrintable(arg));
                } else if (what.startsWith(QLatin1String("stream="))) { // switch the open channel's stream, as its menu does
                    auto *player = root->findChild<MpvPlayer *>();
                    if (QObject *view = root->findChild<QObject *>(QStringLiteral("playerView")); view && player)
                        QMetaObject::invokeMethod(view, "playChannel", QVariant(player->channelId()), QVariant(arg.toInt()));
                    std::printf("step stream %s\n", qPrintable(arg));
                } else if (what == QLatin1String("live") || what == QLatin1String("golive")) { // the LIVE mark's state; or click it
                    auto *player = root->findChild<MpvPlayer *>();
                    QObject *view = root->findChild<QObject *>(QStringLiteral("playerView"));
                    if (!view || !player)
                        return;
                    if (what == QLatin1String("golive"))
                        QMetaObject::invokeMethod(view, "goLive");
                    std::printf("step %s: pos %.1f dur %.1f paused %d | stopped %.0f behind %.1f atLive %d\n", qPrintable(what), player->position(),
                                player->duration(), player->paused(), view->property("stoppedSince").toDouble() > 0 ? 1.0 : 0.0,
                                view->property("behindLive").toDouble(), view->property("atLive").toBool());
                } else if (what == QLatin1String("player")) { // the full player, as picking something to watch opens it
                    root->setProperty("showPlayer", true);
                    std::printf("step player\n");
                } else if (what.startsWith(QLatin1String("shot="))) {
                    std::printf("step shot %s %s\n", qPrintable(arg), window && window->grabWindow().save(arg) ? "saved" : "failed");
                } else if (arg == QLatin1String("Escape")) {
                    QMetaObject::invokeMethod(root, "back");
                    std::printf("step back\n");
                } else {
                    static const QHash<QString, int> keys{{"Left", Qt::Key_Left}, {"Right", Qt::Key_Right}, {"Up", Qt::Key_Up},
                                                          {"Down", Qt::Key_Down}, {"Enter", Qt::Key_Return}, {"I", Qt::Key_I},
                                                          {"Space", Qt::Key_Space}, {"F", Qt::Key_F}};
                    const int key = keys.value(arg);
                    if (window) { // a user types into the front window; a test's may have opened behind another app
                        window->raise();
                        window->requestActivate();
                    }
                    QKeyEvent press(QEvent::KeyPress, key, Qt::NoModifier), release(QEvent::KeyRelease, key, Qt::NoModifier);
                    QCoreApplication::sendEvent(window, &press);
                    QCoreApplication::sendEvent(window, &release);
                    QQuickItem *focus = window ? window->activeFocusItem() : nullptr;
                    std::printf("step key %s (focus: %s, player: %s)\n", qPrintable(arg), focus ? focus->metaObject()->className() : "none",
                                qPrintable(root->property("playerMode").toString()));
                }
                std::fflush(stdout);
            });
        }
        QObject::connect(player, &MpvPlayer::loadedChanged, root, [player] {
            if (player->loaded())
                std::printf("step playing \"%s\" live=%d channel=%s\n", qPrintable(player->fileName()), player->live(), qPrintable(player->channelId()));
            std::fflush(stdout);
        });
        QObject::connect(player, &MpvPlayer::errorChanged, root, [player] {
            if (!player->error().isEmpty())
                std::printf("step error %s\n", qPrintable(player->error()));
            std::fflush(stdout);
        });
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
