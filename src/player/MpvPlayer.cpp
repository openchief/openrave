#include "MpvPlayer.h"
#include "AppHome.h"
#include "BareRuntime.h"
#include "Features.h"
#ifdef OPENRAVE_EXTENSIONS
#include "Extensions.h"
#endif
#ifdef OPENRAVE_IPTV
#include "IptvClient.h"
#endif
#include "RecordingTrim.h"
#include "VideoLink.h"

#include <QDateTime>
#include <clocale>
#include <QFileInfo>
#include <QSaveFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QThreadPool>
#include <QTimer>
#include <QMutex>
#include <QOpenGLContext>
#include <QOpenGLFramebufferObject>
#include <QQuickOpenGLUtils>
#include <QQuickWindow>
#include <vector>

#include <mpv/client.h>
#include <mpv/render_gl.h>

// How mpv's threads (new events, new frames) reach the item: they lock this and post only while the item is alive.
// The item's destructor clears `item` under the same lock, so a callback can never post to a destroyed item, even
// while the renderer (and so mpv) lives on a little longer on the render thread.
struct MpvLink {
    QMutex lock;
    MpvPlayer *item;
    mpv_render_context *ctx = nullptr; // the renderer's, while it lives: frameSwapped reports to it (MpvPlayer ctor)
};

namespace {

enum Observed : uint64_t { Pause = 1, TimePos, Duration, PausedForCache, Volume, Mute, TrackList, Width, Height, Bars, CacheState };

constexpr uint64_t RecordingPicture = 1000; // reply id of a stopped recording's screenshot (never an Observed value)
constexpr double LiveRewindSecs = 60; // live TV keeps this much behind the playhead to go back into

QVariant fromNode(const mpv_node &n)
{
    switch (n.format) {
    case MPV_FORMAT_STRING: return QString::fromUtf8(n.u.string);
    case MPV_FORMAT_FLAG: return bool(n.u.flag);
    case MPV_FORMAT_INT64: return qint64(n.u.int64);
    case MPV_FORMAT_DOUBLE: return n.u.double_;
    case MPV_FORMAT_NODE_ARRAY: {
        QVariantList list;
        for (int i = 0; i < n.u.list->num; ++i)
            list.append(fromNode(n.u.list->values[i]));
        return list;
    }
    case MPV_FORMAT_NODE_MAP: {
        QVariantMap map;
        for (int i = 0; i < n.u.list->num; ++i)
            map.insert(QString::fromUtf8(n.u.list->keys[i]), fromNode(n.u.list->values[i]));
        return map;
    }
    default: return {};
    }
}

void *procAddress(void *, const char *name)
{
    QOpenGLContext *ctx = QOpenGLContext::currentContext();
    return ctx ? reinterpret_cast<void *>(ctx->getProcAddress(name)) : nullptr;
}

// Lives on the scene graph's render thread: owns mpv's render context and draws each frame into Qt's FBO.
class MpvRenderer : public QQuickFramebufferObject::Renderer
{
public:
    MpvRenderer(std::shared_ptr<MpvLink> link, std::shared_ptr<mpv_handle> mpv) : m_link(std::move(link)), m_mpv(std::move(mpv)) {}
    ~MpvRenderer() override
    {
        if (m_ctx) {
            {
                QMutexLocker guard(&m_link->lock);
                m_link->ctx = nullptr;
            }
            mpv_render_context_free(m_ctx); // before m_mpv lets go, as libmpv requires
        }
    }

    QOpenGLFramebufferObject *createFramebufferObject(const QSize &size) override
    {
        if (!m_ctx) {
            mpv_opengl_init_params gl{procAddress, nullptr};
            int advanced = 1;
            mpv_render_param params[] = {
                {MPV_RENDER_PARAM_API_TYPE, const_cast<char *>(MPV_RENDER_API_TYPE_OPENGL)},
                {MPV_RENDER_PARAM_OPENGL_INIT_PARAMS, &gl},
                {MPV_RENDER_PARAM_ADVANCED_CONTROL, &advanced},
                {MPV_RENDER_PARAM_INVALID, nullptr},
            };
            if (mpv_render_context_create(&m_ctx, m_mpv.get(), params) < 0) {
                qWarning("libmpv: could not create the OpenGL render context");
                m_ctx = nullptr;
            } else {
                // Called from any thread when mpv has a new frame: schedule a repaint on the GUI thread.
                mpv_render_context_set_update_callback(m_ctx, [](void *p) {
                    auto *link = static_cast<MpvLink *>(p);
                    QMutexLocker guard(&link->lock);
                    if (link->item)
                        QMetaObject::invokeMethod(link->item, &QQuickItem::update, Qt::QueuedConnection);
                }, m_link.get());
                QMutexLocker guard(&m_link->lock);
                m_link->ctx = m_ctx;
            }
        }
        // A resize makes a new FBO, often at the old one's address: forget the old one, so render() draws the current
        // frame into this one at once (else it stayed dark until mpv's next frame: a flash per resize, and for good
        // while paused).
        m_drawnInto = nullptr;
        return QQuickFramebufferObject::Renderer::createFramebufferObject(size);
    }

    void render() override
    {
        if (!m_ctx)
            return;
        // Required after every update callback with ADVANCED_CONTROL (render.h); this runs on each one's repaint.
        const uint64_t flags = mpv_render_context_update(m_ctx);
        QOpenGLFramebufferObject *fbo = framebufferObject();
        // Qt repaints for its own reasons too: with no new frame, the one already in this FBO still stands.
        if (!(flags & MPV_RENDER_UPDATE_FRAME) && fbo == m_drawnInto)
            return;
        m_drawnInto = fbo;
        mpv_opengl_fbo target{int(fbo->handle()), fbo->width(), fbo->height(), 0};
        int flip = 0; // Qt's FBO is already the right way up for the scene graph
        // Don't wait here for the frame's display time: this is Qt's render thread, and waiting (~45 ms a frame,
        // measured) held the whole UI to the video's frame rate, so scrolling stuttered. video-timing-offset=0 goes
        // with it, as render.h recommends.
        int block = 0;
        mpv_render_param params[] = {
            {MPV_RENDER_PARAM_OPENGL_FBO, &target},
            {MPV_RENDER_PARAM_FLIP_Y, &flip},
            {MPV_RENDER_PARAM_BLOCK_FOR_TARGET_TIME, &block},
            {MPV_RENDER_PARAM_INVALID, nullptr},
        };
        mpv_render_context_render(m_ctx, params);
        QQuickOpenGLUtils::resetOpenGLState(); // mpv leaves its own GL state behind
    }

private:
    std::shared_ptr<MpvLink> m_link; // before m_mpv: outlives it, since the callbacks point at it
    std::shared_ptr<mpv_handle> m_mpv;
    mpv_render_context *m_ctx = nullptr;
    QOpenGLFramebufferObject *m_drawnInto = nullptr; // the FBO the last frame went into (a resize makes a new one)
};

#ifdef OPENRAVE_WEB_VIDEO
// One resolver process for every player, kept running while web videos are in use (resolve.mjs --serve): starting a
// runtime and loading the site library was most of each lookup's second. It closes itself after a few idle minutes,
// and the next lookup starts a new one.
class LookupServer : public QObject
{
public:
    static LookupServer *instance()
    {
        static LookupServer *one = new LookupServer; // lives as long as the app
        return one;
    }

    // done(answer) once, on the main thread, unless forget(ticket) comes first.
    int ask(const QString &id, bool fresh, std::function<void(const QJsonObject &)> done)
    {
        const int n = m_next++;
        m_waiting.insert(n, std::move(done));
        const QByteArray line = QJsonDocument(QJsonObject{{"n", n}, {"id", id}, {"fresh", fresh}}).toJson(QJsonDocument::Compact) + '\n';
        if (m_proc.state() == QProcess::Running) {
            m_proc.write(line);
        } else {
            m_outbox += line;
            if (m_proc.state() == QProcess::NotRunning)
                start();
        }
        return n;
    }
    void forget(int ticket) { m_waiting.remove(ticket); } // its answer, if it comes, is dropped

private:
    LookupServer()
    {
        connect(&m_proc, &QProcess::started, this, [this] { m_proc.write(std::exchange(m_outbox, {})); });
        connect(&m_proc, &QProcess::readyReadStandardOutput, this, [this] {
            while (m_proc.canReadLine()) {
                const QJsonObject answer = QJsonDocument::fromJson(m_proc.readLine()).object();
                if (auto done = m_waiting.take(answer.value(QLatin1String("n")).toInt()))
                    done(answer);
            }
        });
        connect(&m_proc, &QProcess::readyReadStandardError, this, [this] {
            qWarning().noquote() << "resolve:" << m_proc.readAllStandardError().trimmed();
        });
        connect(&m_proc, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
            if (error == QProcess::FailedToStart)
                failAll(tr("Couldn't start the video lookup (run npm ci --prefix resolver)."));
        });
        connect(&m_proc, &QProcess::finished, this, [this] { failAll(tr("the video lookup stopped")); });
    }
    void start()
    {
        const QString dir = BareRuntime::scriptsDir(QStringLiteral("resolver"));
        // Where it keeps its session and recent results: private, like the rest of the app's home.
        const QString state = AppHome::path() + QStringLiteral("/video");
        if (!AppHome::ensure() || !QDir().mkpath(state))
            qWarning("resolve: can't create %s; nothing will be kept", qPrintable(state));
        m_proc.setWorkingDirectory(dir);
        m_proc.start(BareRuntime::binary(dir), {dir + QStringLiteral("/resolve.mjs"), QStringLiteral("--serve"), state});
    }
    void failAll(const QString &why)
    {
        m_outbox.clear();
        for (const auto &done : std::exchange(m_waiting, {}))
            done(QJsonObject{{"error", why}});
    }

    QProcess m_proc;
    QByteArray m_outbox; // asked while it was starting
    QHash<int, std::function<void(const QJsonObject &)>> m_waiting;
    int m_next = 1;
};
#endif

} // namespace

// libmpv refuses to start unless numbers are read the C way. main.cpp sets that at launch, but something else in the
// process (a plugin, a dialog) can change it later, when a trailer's or a title page's player is made: set it again.
static mpv_handle *createMpv()
{
    std::setlocale(LC_NUMERIC, "C");
    return mpv_create();
}

MpvPlayer::MpvPlayer(QQuickItem *parent)
    : QQuickFramebufferObject(parent)
    , m_link(std::make_shared<MpvLink>())
    , m_mpv(createMpv(), [](mpv_handle *mpv) {
        // mpv_terminate_destroy waits for the core to stop (a slow stream can take a while): never on the GUI or
        // render thread, whichever lets go last. The render context was already freed on the render thread.
        if (mpv)
            QThreadPool::globalInstance()->start([mpv] { mpv_terminate_destroy(mpv); });
    })
{
    if (!m_mpv)
        qFatal("libmpv: mpv_create failed");
    m_link->item = this;
    mpv_handle *mpv = m_mpv.get();
    mpv_set_option_string(mpv, "vo", "libmpv");
    mpv_set_option_string(mpv, "hwdec", "auto-safe");
    mpv_set_option_string(mpv, "keep-open", "yes"); // stay on the last frame at the end, so the room can seek back
    mpv_set_option_string(mpv, "pause", "yes");
    mpv_set_option_string(mpv, "osc", "no");
    mpv_set_option_string(mpv, "input-default-bindings", "no"); // our UI drives playback, not mpv's keys
    mpv_set_option_string(mpv, "config", "no"); // the user's mpv.conf could change how sync behaves
    mpv_set_option_string(mpv, "ytdl", "no"); // never hand a path to mpv's external downloader hook
    mpv_set_option_string(mpv, "video-timing-offset", "0"); // with BLOCK_FOR_TARGET_TIME off (MpvRenderer::render)
    mpv_set_option_string(mpv, "sub-auto", "fuzzy"); // subtitles next to the video load by themselves
    // Check HTTPS certificates: libmpv before 0.42 doesn't by default, so a network attacker could swap any stream.
    mpv_set_option_string(mpv, "tls-verify", "yes");
    // None of mpv's own Lua scripts (stats, console, menus, profiles...): our QML is the interface. This keeps LuaJIT
    // from running at all, which the hardened runtime of a signed release would kill (its JIT isn't MAP_JIT).
    for (const char *script : {"load-scripts", "load-stats-overlay", "load-console", "load-commands", "load-context-menu",
                               "load-positioning", "load-select", "load-auto-profiles"})
        mpv_set_option_string(mpv, script, "no");
    if (mpv_initialize(mpv) < 0)
        qFatal("libmpv: mpv_initialize failed");
    mpv_request_log_messages(mpv, "warn"); // mpv's own warnings go to our log

    mpv_observe_property(mpv, Pause, "pause", MPV_FORMAT_FLAG);
    mpv_observe_property(mpv, TimePos, "time-pos", MPV_FORMAT_DOUBLE);
    mpv_observe_property(mpv, Duration, "duration", MPV_FORMAT_DOUBLE);
    mpv_observe_property(mpv, PausedForCache, "paused-for-cache", MPV_FORMAT_FLAG);
    mpv_observe_property(mpv, Volume, "volume", MPV_FORMAT_DOUBLE);
    mpv_observe_property(mpv, Mute, "mute", MPV_FORMAT_FLAG);
    mpv_observe_property(mpv, TrackList, "track-list", MPV_FORMAT_NODE);
    mpv_observe_property(mpv, Width, "width", MPV_FORMAT_INT64);
    mpv_observe_property(mpv, Height, "height", MPV_FORMAT_INT64);
    mpv_observe_property(mpv, Bars, "vf-metadata/bars", MPV_FORMAT_NODE); // what cropdetect finds while we fill
    mpv_observe_property(mpv, CacheState, "demuxer-cache-state", MPV_FORMAT_NODE); // live TV's rewind and cushion
    // Called from mpv's thread: drain the event queue on ours.
    mpv_set_wakeup_callback(mpv, [](void *p) {
        auto *link = static_cast<MpvLink *>(p);
        QMutexLocker guard(&link->lock);
        if (link->item)
            QMetaObject::invokeMethod(link->item, &MpvPlayer::onEvents, Qt::QueuedConnection);
    }, m_link.get());

#ifdef OPENRAVE_WEB_VIDEO
    m_lookupTimeout.setSingleShot(true);
    m_lookupTimeout.setInterval(20000);
    connect(&m_lookupTimeout, &QTimer::timeout, this, [this] {
        if (!m_lookupTicket)
            return;
        LookupServer::instance()->forget(std::exchange(m_lookupTicket, 0));
        openLookup(QJsonObject{{"error", tr("the lookup took too long")}}, true);
    });
#endif

    // Tell mpv when a frame actually reached the screen, so its frame timing is real rather than guessed.
    // frameSwapped comes on the render thread, where the render context lives.
    connect(this, &QQuickItem::windowChanged, this, [this](QQuickWindow *window) {
        QObject::disconnect(m_swapped);
        if (window)
            m_swapped = connect(window, &QQuickWindow::frameSwapped, window, [link = m_link] {
                QMutexLocker guard(&link->lock);
                if (link->ctx)
                    mpv_render_context_report_swap(link->ctx);
            }, Qt::DirectConnection);
    });
}

MpvPlayer::~MpvPlayer()
{
    m_trimming.waitForDone(); // a recording being trimmed is replaced whole, not left half-written
    QObject::disconnect(m_swapped);
    // From here on mpv's threads can't post to us. Calls already queued go with this object (Qt drops them).
    QMutexLocker guard(&m_link->lock);
    m_link->item = nullptr;
}

QQuickFramebufferObject::Renderer *MpvPlayer::createRenderer() const
{
    return new MpvRenderer(m_link, m_mpv);
}

void MpvPlayer::setString(const char *name, const QByteArray &value)
{
    const char *data = value.constData(); // mpv copies it before this returns
    mpv_set_property_async(m_mpv.get(), 0, name, MPV_FORMAT_STRING, &data);
}

void MpvPlayer::command(std::initializer_list<const char *> args)
{
    std::vector<const char *> argv(args);
    argv.push_back(nullptr);
    mpv_command_async(m_mpv.get(), 0, argv.data());
}

void MpvPlayer::load(const QUrl &file)
{
    if (!file.isLocalFile())
        return; // shortcut: local files only until torrents (Phase 2)
    stopResolving(); // a web video still being looked up must not replace this file when it arrives
    m_openKind = QStringLiteral("file");
    const QString path = file.toLocalFile();
    const QFileInfo info(path);
    m_pendingName = info.fileName();
    m_pendingSize = info.size();
    m_pendingPath = path;
    m_pendingVideoId.clear();
    setLive(false);
    setOpening(true); // until its first frame
    m_pendingChannel.clear();
    if (!m_streams.isEmpty()) {
        m_streams.clear();
        m_quality = 0;
        emit qualitiesChanged();
    }
    // Not the last film's position: the host sends this to the room as soon as the new file is open.
    m_position = 0;
    emit positionChanged();
    setPaused(true);
    const QByteArray p = path.toUtf8();
    loadExtensions();
    command({"loadfile", p.constData(), "replace"});
}

void MpvPlayer::setCacheWhole(bool on)
{
    if (!on || m_cacheWhole)
        return;
    m_cacheWhole = true;
    // mpv's demuxer cache, on disk, big enough for any trailer and kept behind the playhead too, read all the way
    // ahead even while paused: one download, then seeking anywhere (back to the start) never touches the network.
    // Its files are unlinked as soon as they're made, so nothing is left in the folder after a crash either.
    // Under our own home (owner-only), not a shared temp folder another user could make first.
    const QString dir = AppHome::path() + QStringLiteral("/cache/trailers");
    if (!AppHome::ensure() || !QDir().mkpath(dir))
        qWarning("libmpv: can't create %s", qPrintable(dir));
    const QByteArray d = dir.toUtf8();
    mpv_handle *mpv = m_mpv.get();
    for (const auto &[name, value] : {std::pair<const char *, const char *>{"cache", "yes"},
                                      {"cache-on-disk", "yes"},
                                      {"demuxer-cache-dir", d.constData()},
                                      {"demuxer-seekable-cache", "yes"},
                                      {"demuxer-max-bytes", "1GiB"},
                                      {"demuxer-max-back-bytes", "1GiB"},
                                      {"demuxer-readahead-secs", m_background ? "30" : "36000"}}) {
        if (mpv_set_property_string(mpv, name, value) < 0)
            qWarning("libmpv: couldn't set %s", name);
    }
}

void MpvPlayer::setBackground(bool on)
{
    if (on == m_background)
        return;
    m_background = on;
    if (m_cacheWhole) // as setCacheWhole: a backdrop needn't download it all; Watch trailer does
        mpv_set_property_string(m_mpv.get(), "demuxer-readahead-secs", on ? "30" : "36000");
}

void MpvPlayer::stop()
{
    stopResolving();
    setOpening(false);
    setError({});
    m_pendingVideoId.clear();
    m_pendingChannel.clear();
    m_videoId.clear();
    m_channelId.clear();
    setLive(false);
    if (!m_streams.isEmpty()) {
        m_streams.clear();
        m_quality = 0;
        emit qualitiesChanged();
    }
    command({"stop"}); // the stream is closed; loaded goes false when mpv says so (MPV_EVENT_END_FILE)
}

void MpvPlayer::stopCurrent()
{
    if (m_loaded) // the new one may take seconds to find (a lookup, a slow stream): nothing old plays meanwhile
        command({"stop"});
}

void MpvPlayer::loadExtensions()
{
#ifdef OPENRAVE_EXTENSIONS
    if (!m_extensions)
        return;
    for (const QString &script : Extensions::instance()->mpvScripts(m_playbackExtensions)) {
        if (m_loadedScripts.contains(script))
            continue;
        m_loadedScripts.insert(script); // once only, even if it fails: mpv logs why
        const QByteArray s = script.toUtf8();
        command({"load-script", s.constData()});
    }
#endif
}

void MpvPlayer::loadVideo(const QString &linkOrId)
{
#ifndef OPENRAVE_WEB_VIDEO
    Q_UNUSED(linkOrId)
    setError(tr("This build has no web videos (build it with FEATURES=web-video)."));
#else
    const QString id = VideoLink::id(linkOrId);
    if (id.isEmpty()) {
        setError(tr("That isn't a video link."));
        return;
    }
    if (!m_webVideo) {
        setError(tr("Web videos are off. Turn them on in Settings to play this."));
        return;
    }
    stopResolving();
    stopCurrent();
    setError({});
    m_pendingVideoId = id;
    setLive(false);
    m_pendingChannel.clear();
    setOpening(true);
    resolve(id, false);
#endif
}

// Web stream URLs: https only. Dev builds also take the local test server (tests/watch_party.sh).
static bool streamUrl(const QUrl &url)
{
#ifdef OPENRAVE_HOOKS
    if (url.scheme() == QLatin1String("http") && url.host() == QLatin1String("127.0.0.1"))
        return true;
#endif
    return url.scheme() == QLatin1String("https");
}

void MpvPlayer::resolve(const QString &id, bool fresh)
{
#ifndef OPENRAVE_WEB_VIDEO
    Q_UNUSED(id) Q_UNUSED(fresh)
#else
#ifdef OPENRAVE_HOOKS
    if (const QString env = qEnvironmentVariable("OPENRAVE_RESOLVER"); !env.isEmpty()) { // a stand-in that never asks
        const QString dir = BareRuntime::scriptsDir(QStringLiteral("resolver")); // the site (tests/fake_resolve.mjs)
        QStringList args{env, id, AppHome::path() + QStringLiteral("/video")};
        if (fresh)
            args.append(QStringLiteral("--fresh"));
        return runLookup(BareRuntime::binary(dir), dir, args, true);
    }
#endif
    const int ticket = LookupServer::instance()->ask(id, fresh, [this, guard = QPointer<MpvPlayer>(this)](const QJsonObject &answer) {
        if (!guard)
            return;
        m_lookupTicket = 0;
        m_lookupTimeout.stop();
        openLookup(answer, true);
    });
    m_lookupTicket = ticket;
    // A lookup takes about a second; one that hangs (no network) gives up here, as the one-shot process did.
    m_lookupTimeout.start();
#endif
}

void MpvPlayer::loadChannelStream(const QString &url, const QString &referrer, const QString &userAgent, const QString &title, bool live)
{
    const QUrl u(url);
    if (!(u.scheme() == QLatin1String("https") || u.scheme() == QLatin1String("http")) || u.host().isEmpty()) {
        setError(live ? tr("That channel's stream address can't be played.") : tr("That isn't a video link."));
        return;
    }
    stopResolving(); // a web video still being looked up must not replace this channel when it arrives
    stopCurrent();
    setError({});
    m_pendingVideoId.clear(); // not a web video: nothing for the room to open by ID
    setLive(live);
    m_openKind = live ? QStringLiteral("live") : QStringLiteral("stream");
    m_pendingChannel.clear();
    m_pendingName = title;
    m_pendingSize = 0;
    m_pendingPath.clear();
    if (!m_streams.isEmpty()) {
        m_streams.clear();
        m_quality = 0;
        emit qualitiesChanged();
    }
    m_position = 0;
    emit positionChanged();
    setPaused(true);
    setOpening(true);
    // Header values from iptv-org's data: no line breaks, so they can't add headers of their own.
    const auto clean = [](const QString &s) { QString t = s; t.remove(QLatin1Char('\r')).remove(QLatin1Char('\n')); return t.left(500).toUtf8(); };
    openStream(u.toEncoded(), {}, -1, clean(referrer), clean(userAgent));
}

void MpvPlayer::loadChannel(const QString &channelId, int stream)
{
#ifndef OPENRAVE_IPTV
    Q_UNUSED(channelId) Q_UNUSED(stream)
    setError(tr("This build has no IPTV."));
#else
    QObject::disconnect(m_waitForChannels);
    IptvClient *iptv = IptvClient::instance();
    if (iptv->status() != QLatin1String("ready")) { // e.g. a room's channel before we ever opened the IPTV tab
        if (iptv->status() == QLatin1String("error")) {
            setError(tr("The IPTV channel list couldn't be loaded."));
            return;
        }
        stopResolving(); // a web video still being looked up must not open while we wait
        stopCurrent(); // the list may take a while: nothing old plays meanwhile
        m_waitForChannels = connect(iptv, &IptvClient::statusChanged, this, [this, channelId, stream] {
            const QString status = IptvClient::instance()->status();
            if (status == QLatin1String("ready") || status == QLatin1String("error"))
                loadChannel(channelId, stream);
        });
        setOpening(true);
        iptv->load();
        return;
    }
    // Looked up before anything stops: a channel that can't be played leaves what's playing alone (loadChannelStream
    // stops it once there's something to open).
    IptvStream s;
    QString name;
    if (!iptv->stream(channelId, stream, &s, &name)) {
        setOpening(false);
        setError(tr("That channel isn't in this IPTV list, or has no stream."));
        return;
    }
    loadChannelStream(s.url, s.referrer, s.userAgent, name);
    m_pendingChannel = channelId; // after: loadChannelStream starts a fresh open
    m_pendingStream = stream;
#endif
}

bool MpvPlayer::loadFromExtension(const QString &link)
{
#ifndef OPENRAVE_EXTENSIONS
    Q_UNUSED(link)
    return false;
#else
    const Extensions::Source source = Extensions::instance()->sourceFor(QUrl(link.trimmed()));
    if (source.script.isEmpty())
        return false;
    stopResolving();
    stopCurrent();
    setError({});
    m_pendingVideoId.clear(); // never a room's video: nothing to share
    setLive(false);
    m_openKind = QStringLiteral("stream");
    m_pendingChannel.clear();
    setOpening(true);
    if (!AppHome::ensure() || !QDir().mkpath(source.stateDir))
        qWarning("extension %s: can't create %s", qPrintable(source.id), qPrintable(source.stateDir));
    runLookup(BareRuntime::binary(source.folder), source.folder, {source.script, link.trimmed(), source.stateDir}, false);
    return true;
#endif
}

// A lookup's answer (the resolver's, or an extension source's): open its stream, or say why not.
void MpvPlayer::openLookup(const QJsonObject &out, bool builtIn)
{
    const QUrl video(out.value(QLatin1String("video")).toString());
    const QUrl audio(out.value(QLatin1String("audio")).toString()); // empty: the video has its own sound
    if (!streamUrl(video) || (!audio.isEmpty() && !streamUrl(audio))) {
        const QUrl page(out.value(QLatin1String("page")).toString());
        const QString why = builtIn && out.value(QLatin1String("blocked")).toBool()
            ? tr("The video site wants to check you're not a bot, so it won't play here for now. It usually passes in a few hours.")
            : tr("Couldn't play this video: %1").arg(out.value(QLatin1String("error")).toString(tr("the lookup failed")));
        setError(why, builtIn && page.scheme() == QLatin1String("https") ? page : QUrl());
        return;
    }
    m_fromCache = builtIn && out.value(QLatin1String("cached")).toBool(); // the retry below asks the resolver again
    m_pendingName = out.value(QLatin1String("title")).toString();
    m_pendingSize = 0;
    m_pendingPath.clear();
    m_position = 0;
    emit positionChanged();
    setPaused(true);
    m_streams.clear();
    for (const QJsonValue &q : out.value(QLatin1String("qualities")).toArray()) {
        const QJsonObject o = q.toObject();
        const QUrl qv(o.value(QLatin1String("video")).toString()), qa(o.value(QLatin1String("audio")).toString());
        const int height = o.value(QLatin1String("height")).toInt();
        if (height > 0 && streamUrl(qv) && (qa.isEmpty() || streamUrl(qa)))
            m_streams.append({height, qv.toEncoded(), qa.toEncoded()});
    }
    m_quality = out.value(QLatin1String("height")).toInt();
    QByteArray v = video.toEncoded(), a = audio.toEncoded();
    if (m_background && m_quality > 720) { // a backdrop under gradients and text: 720p shows no difference
        for (const Stream &s : std::as_const(m_streams)) {
            if (s.height <= 720) {
                std::tie(m_quality, v, a) = std::tuple(s.height, s.video, s.audio);
                break;
            }
        }
    }
    emit qualitiesChanged();
    m_switching = false;
    openStream(v, a, -1);
}

void MpvPlayer::runLookup(const QString &bare, const QString &workDir, const QStringList &args, bool builtIn)
{
    auto *proc = new QProcess(this);
    m_resolver = proc;
    connect(proc, &QProcess::errorOccurred, this, [this, proc, builtIn](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart || m_resolver != proc)
            return; // other errors also end in finished()
        stopResolving();
        setError(builtIn ? tr("Couldn't start the video lookup (run npm ci --prefix resolver).")
                         : tr("Couldn't start the extension: the Bare runtime is missing from this build."));
    });
    connect(proc, &QProcess::finished, this, [this, proc, builtIn] {
        if (m_resolver != proc)
            return; // replaced or cancelled
        m_resolver = nullptr;
        proc->deleteLater();
        // One JSON line: { title, duration, video, audio, height, qualities, cached } or { error, blocked, page }
        // (resolver/resolve.mjs).
        const QList<QByteArray> lines = proc->readAllStandardOutput().trimmed().split('\n');
        if (const QByteArray err = proc->readAllStandardError().trimmed(); !err.isEmpty())
            qWarning().noquote() << "resolve:" << err;
        openLookup(QJsonDocument::fromJson(lines.last()).object(), builtIn);
    });
    // A lookup takes about a second; one that hangs (no network) ends in finished() with no output.
    QTimer::singleShot(20000, proc, [proc] { proc->kill(); });
    proc->setWorkingDirectory(workDir);
    proc->start(bare, args);
}

QVariantList MpvPlayer::qualities() const
{
    QVariantList out;
    for (const Stream &s : m_streams)
        out.append(s.height);
    return out;
}

void MpvPlayer::setQuality(int height)
{
    if (height == m_quality || !m_loaded || m_streams.isEmpty()) // a stream with qualities: the resolver's or a source's
        return;
    for (const Stream &s : std::as_const(m_streams)) {
        if (s.height != height)
            continue;
        stopRecording(); // a dump belongs to the stream it's cut from: saved as it is before the other quality opens
        m_quality = height;
        emit qualitiesChanged();
        m_switching = true;
        openStream(s.video, s.audio, m_position); // pause is mpv's own setting: it carries over as it is
        return;
    }
}

QVariantMap MpvPlayer::streamSource() const
{
    if (!m_loaded || m_openKind == QLatin1String("file") || m_lastStream.video.isEmpty())
        return {};
    return {{"video", QString::fromUtf8(m_lastStream.video)}, {"audio", QString::fromUtf8(m_lastStream.audio)},
            {"referrer", QString::fromUtf8(m_lastStream.referrer)}, {"userAgent", QString::fromUtf8(m_lastStream.userAgent)},
            {"live", m_live}};
}

// loadfile with named arguments, so the audio URL (commas and all) goes in as one option value, unparsed.
void MpvPlayer::openStream(const QByteArray &video, const QByteArray &audio, double start, const QByteArray &referrer,
                           const QByteArray &userAgent, bool unverified)
{
    loadExtensions();
    m_lastStream = {video, audio, referrer, userAgent, start};
    m_certificateFailed = false;
    QByteArray v = video, a = audio, at = QByteArray::number(start, 'f', 3), ref = referrer, ua = userAgent, no = "no";
    char name[] = "name", urlKey[] = "url", flags[] = "flags", options[] = "options";
    char startKey[] = "start", loadfile[] = "loadfile", replace[] = "replace", referrerKey[] = "referrer", uaKey[] = "user-agent";
    char tlsKey[] = "tls-verify";
    mpv_node optionValues[11]{};
    char *optionKeys[11]{};
    int count = 0;
    // Live TV: a minute to go back into, and with the cushion setting on, 10 s ahead. What has played stays in a
    // seekable cache for a minute's rewind (192 MiB covers it up to about 25 Mbit/s); force-seekable: a plain TS stream
    // says it can't seek, but within the cache it can. The cushion: play starts, and restarts after a stall, only with
    // 10 s read ahead, so it runs 10 s behind the edge and rides out a slow host.
    static char liveOptions[][2][24] = {{"cache", "yes"}, {"demuxer-seekable-cache", "yes"}, {"force-seekable", "yes"},
                                         {"demuxer-max-back-bytes", "192MiB"}, {"cache-pause-initial", "yes"},
                                         {"cache-pause-wait", "10"}};
    if (m_live) {
        for (auto &[key, value] : liveOptions) {
            if (!m_liveCushion && QByteArray(key).startsWith("cache-pause"))
                continue;
            optionKeys[count] = key;
            optionValues[count].format = MPV_FORMAT_STRING;
            optionValues[count++].u.string = value;
        }
    }
    // Just for this file (loadfile options): the next one goes back to mpv's own.
    if (unverified) {
        optionKeys[count] = tlsKey;
        optionValues[count].format = MPV_FORMAT_STRING;
        optionValues[count++].u.string = no.data();
    }
    for (auto [key, value] : {std::pair<char *, QByteArray *>{referrerKey, &ref}, {uaKey, &ua}}) {
        if (value->isEmpty())
            continue;
        optionKeys[count] = key;
        optionValues[count].format = MPV_FORMAT_STRING;
        optionValues[count++].u.string = value->data();
    }
    // Picture and sound in two files (a web video): one EDL input with a stream from each, so mpv's cache, and so a
    // recording (dump-cache), holds both as it would one file. Each address goes in with its length: nothing in it is
    // read as EDL.
    if (!a.isEmpty()) {
        const auto stream = [](const QByteArray &url) { return "!new_stream;!no_clip;%" + QByteArray::number(url.size()) + '%' + url; };
        v = "edl://" + stream(video) + ';' + stream(audio);
    }
    // mpv starts such an EDL with its sound seconds behind the picture (a seek before it plays aligns the sound to the
    // picture's keyframe, a segment early) and plays slowly until they meet; a seek once it plays lands both exactly.
    m_resync = !a.isEmpty() && start > 0;
    if (start >= 0) {
        optionKeys[count] = startKey;
        optionValues[count].format = MPV_FORMAT_STRING;
        optionValues[count++].u.string = at.data();
    }
    mpv_node_list optionList{count, optionValues, optionKeys};
    mpv_node args[4]{};
    char *argKeys[] = {name, urlKey, flags, options};
    for (mpv_node &arg : args)
        arg.format = MPV_FORMAT_STRING;
    args[0].u.string = loadfile;
    args[1].u.string = v.data();
    args[2].u.string = replace;
    args[3].format = MPV_FORMAT_NODE_MAP;
    args[3].u.list = &optionList;
    mpv_node_list argList{4, args, argKeys};
    mpv_node cmd{};
    cmd.format = MPV_FORMAT_NODE_MAP;
    cmd.u.list = &argList;
    mpv_command_node_async(m_mpv.get(), 0, &cmd); // copies everything before returning
}

QString MpvPlayer::certificateMessage() const
{
    return tr("Couldn't play %1: its HTTPS certificate isn't valid, so it may not be the real stream.").arg(m_pendingName);
}

void MpvPlayer::openAnyway()
{
    if (!m_certificateError || m_lastStream.video.isEmpty())
        return;
    const LastStream s = m_lastStream;
    stopResolving();
    setError({});
    setOpening(true);
    openStream(s.video, s.audio, s.start, s.referrer, s.userAgent, true);
}

// <home>/recordings/<title> <date time>.mkv. The title comes from the stream or file, so only characters safe in a file
// name on every system are kept, and never a path.
QString MpvPlayer::startRecording()
{
    if (!canRecord())
        return tr("Nothing is playing.");
    if (recording())
        return {};
    const QString dir = AppHome::path() + QStringLiteral("/recordings");
    if (!AppHome::ensure() || !QDir().mkpath(dir))
        return tr("Couldn't create the recordings folder.");
    QString name;
    for (const QChar c : m_fileName)
        name += c.isLetterOrNumber() || c == QLatin1Char(' ') || c == QLatin1Char('-') || c == QLatin1Char('_') || c == QLatin1Char('.') ? c : QLatin1Char(' ');
    name = name.simplified().left(80);
    while (name.startsWith(QLatin1Char('.')))
        name.remove(0, 1);
    if (name.isEmpty())
        name = tr("Recording");
    const QString stamp = QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH.mm.ss"));
    QString file = dir + QLatin1Char('/') + name + QLatin1Char(' ') + stamp + QStringLiteral(".mkv");
    for (int n = 2; QFileInfo::exists(file); ++n) // two in the same second
        file = dir + QLatin1Char('/') + name + QLatin1Char(' ') + stamp + QStringLiteral(" (%1).mkv").arg(n);
    m_recordingFile = file;
    m_recordingSince = double(QDateTime::currentMSecsSinceEpoch());
    // mpv records every track that's on, and an .mkv can't hold closed captions carried in the picture (EIA-608):
    // with them on, it can't even start the file. They go off while recording and come back after (stopRecording).
    for (const QVariant &v : std::as_const(m_tracks)) {
        const QVariantMap t = v.toMap();
        if (t.value("type") == QLatin1String("sub") && t.value("selected").toBool() && t.value("codec").toString().startsWith("eia_")) {
            m_captionsOffForRecording = t.value("id").toInt();
            setString("sid", "no");
        }
    }
    if (m_openKind == QLatin1String("file")) {
        // A file is read only a little ahead of what plays (no cache), so what mpv reads from now on is what plays.
        m_dumpFrom = -1;
        setString("stream-record", file.toUtf8());
    } else {
        // A stream is read ahead into mpv's cache, as far as the network allows: written from what plays, out of that
        // cache and on as more arrives, so nothing is downloaded twice. The end is cut where it stops (stopRecording).
        m_dumpFrom = m_position;
        const QByteArray from = QByteArray::number(m_position, 'f', 3), path = file.toUtf8();
        const char *dump[] = {"dump-cache", from.constData(), "no", path.constData(), nullptr};
        mpv_command_async(m_mpv.get(), 0, dump);
    }
    emit recordingChanged();
    return {};
}

void MpvPlayer::stopRecording()
{
    if (!recording())
        return;
    const QString file = std::exchange(m_recordingFile, {});
    const double since = std::exchange(m_recordingSince, 0);
    // mpv finishes and closes the file on its demuxer thread a moment later: the trim below waits for that. A dump runs
    // to the end of the cache: it's stopped first, then where the cache ends is read, so the two agree (a segment
    // arriving in between would make the cut miss by its length).
    const double from = std::exchange(m_dumpFrom, -1), to = m_position;
    double cacheEnd = -1;
    if (from >= 0) {
        const char *stop[] = {"dump-cache", "0", "no", "", nullptr};
        mpv_command(m_mpv.get(), stop);
        if (mpv_get_property(m_mpv.get(), "demuxer-cache-time", MPV_FORMAT_DOUBLE, &cacheEnd) < 0)
            cacheEnd = -1;
    } else {
        mpv_set_property_string(m_mpv.get(), "stream-record", "");
    }
    if (const int captions = std::exchange(m_captionsOffForRecording, 0); captions > 0 && m_loaded)
        setString("sid", QByteArray::number(captions)); // as they were before recording (startRecording)
    emit recordingChanged();
    // Beside it, for Available (Recordings): the picture as it stops, and a note of what it was. The picture is taken
    // asynchronously: a blocking screenshot waits on the render thread, which can be waiting on this one. Meanwhile
    // the recording is cut to start at its first keyframe (RecordingTrim). It counts as saved once both are done
    // (savedPart), so it's listed whole, with its picture.
    Saving &saving = m_saving[file];
    saving.waiting = 2;
    saving.note = {{"title", m_fileName}, {"source", m_openKind.isEmpty() ? QStringLiteral("file") : m_openKind},
                   {"started", since}, {"duration", (double(QDateTime::currentMSecsSinceEpoch()) - since) / 1000}};
    m_savedRecording = file;
    const QByteArray picture = (file + QStringLiteral(".jpg")).toUtf8();
    const char *shot[] = {"screenshot-to-file", picture.constData(), "video", nullptr};
    if (mpv_command_async(m_mpv.get(), RecordingPicture, shot) < 0)
        savedPart(std::exchange(m_savedRecording, {})); // no picture, but saved all the same
    m_trimming.start([this, file, from, to, cacheEnd] {
        RecordingTrim::waitUntilWritten(file);
        // Under 4 KB is a file with no picture or sound in it (an empty .mkv is about 400 bytes): nothing was recorded.
        const double length = QFileInfo(file).size() < 4096 ? RecordingTrim::NoPicture
                              : cacheEnd >= 0 ? RecordingTrim::toFirstKeyframe(file, from, to, cacheEnd)
                                              : RecordingTrim::toFirstKeyframe(file);
        QMetaObject::invokeMethod(this, [this, file, length] {
            m_saving[file].length = length;
            savedPart(file);
        }, Qt::QueuedConnection);
    });
}

void MpvPlayer::savedPart(const QString &file)
{
    const auto it = m_saving.find(file);
    if (it == m_saving.end() || --it->waiting > 0)
        return;
    const Saving saving = *it;
    m_saving.erase(it);
    if (saving.length == RecordingTrim::NoPicture) { // empty, or not one keyframe: nothing in it could be shown
        QFile::remove(file);
        QFile::remove(file + QStringLiteral(".jpg"));
        return emit recordingSaved(QString());
    }
    QJsonObject o = saving.note;
    if (saving.length > 0) // what's in the file; else the time it was recording stands
        o["duration"] = std::round(saving.length * 1000) / 1000;
    QSaveFile note(file + QStringLiteral(".json"));
    if (note.open(QIODevice::WriteOnly) && note.write(QJsonDocument(o).toJson(QJsonDocument::Compact)) > 0)
        note.commit();
    emit recordingSaved(file);
}

void MpvPlayer::stopResolving()
{
    stopRecording(); // every open starts here: a recording never runs on into the next video
#ifdef OPENRAVE_WEB_VIDEO
    if (m_lookupTicket) { // the warm resolver's answer to the last open, still on its way: dropped when it comes
        LookupServer::instance()->forget(std::exchange(m_lookupTicket, 0));
        m_lookupTimeout.stop();
    }
#endif
    if (QProcess *proc = m_resolver) {
        m_resolver = nullptr; // first: its finished() now sees it was cancelled
        proc->kill();
        proc->deleteLater();
    }
    // The last open's loose ends, so none of them acts on this one: a channel waiting for the channel list (it would
    // replace whatever opens now), a cached stream's one retry, a quality switch in flight.
    QObject::disconnect(m_waitForChannels);
    m_certificateFailed = false;
    m_retried = false;
    m_fromCache = false;
    m_switching = false;
}

void MpvPlayer::setError(const QString &error, const QUrl &page)
{
    if (!error.isEmpty())
        setOpening(false);
    const bool certificate = !error.isEmpty() && m_certificateFailed;
    if (error == m_error && page == m_errorPage && certificate == m_certificateError)
        return;
    m_error = error;
    m_errorPage = page;
    m_certificateError = certificate;
    emit errorChanged();
}

void MpvPlayer::setOpening(bool opening)
{
    if (opening == m_opening)
        return;
    m_opening = opening;
    emit openingChanged();
}

void MpvPlayer::setPaused(bool paused)
{
    int flag = paused;
    mpv_set_property_async(m_mpv.get(), 0, "pause", MPV_FORMAT_FLAG, &flag);
}

void MpvPlayer::seek(double seconds, bool exact)
{
    seconds = qMax(0.0, seconds);
    const QByteArray t = QByteArray::number(seconds, 'f', 3);
    command({"seek", t.constData(), exact ? "absolute+exact" : "absolute+keyframes"});
    m_position = seconds; // so a check right after this doesn't seek again from the old position
    emit positionChanged();
}

void MpvPlayer::setSpeed(double speed)
{
    if (qFuzzyCompare(speed, m_speed))
        return;
    m_speed = speed;
    mpv_set_property_async(m_mpv.get(), 0, "speed", MPV_FORMAT_DOUBLE, &speed);
}

void MpvPlayer::setVolume(double volume)
{
    volume = qBound(0.0, volume, 100.0);
    if (volume != m_volume) { // ours from now: whoever reads it next sees it, before mpv reports it back
        m_volume = volume;
        emit volumeChanged();
    }
    mpv_set_property_async(m_mpv.get(), 0, "volume", MPV_FORMAT_DOUBLE, &volume);
}

void MpvPlayer::setAspect(const QString &aspect)
{
    if (aspect == m_aspect)
        return;
    m_aspect = aspect;
    const QByteArray value = aspect.isEmpty() ? QByteArrayLiteral("no") : aspect.toUtf8(); // no: mpv's usual choice
    setString("video-aspect-override", value);
    emit aspectChanged();
}

void MpvPlayer::setFill(bool fill)
{
    if (fill == m_fill)
        return;
    m_fill = fill;
    setString("panscan", fill ? QByteArrayLiteral("1.0") : QByteArrayLiteral("0.0"));
    // Panscan fills by the frame's shape, but many trailers carry the film's black bars inside a 16:9 frame: find
    // them (cropdetect only measures; Bars below decides) so the picture, not the bars, fills the item.
    // A software filter can't read frames left on the GPU, so filling decodes in copy mode (still in hardware).
    setString("hwdec", fill ? QByteArrayLiteral("auto-copy-safe") : QByteArrayLiteral("auto-safe"));
    if (fill)
        command({"vf", "add", "@bars:cropdetect=limit=24:round=2:reset=0"});
    else
        command({"vf", "remove", "@bars"});
    m_bars.clear();
    applyCrop();
    emit fillChanged();
}

void MpvPlayer::setCrop(const QString &crop)
{
    if (crop == m_crop)
        return;
    m_crop = crop;
    applyCrop();
    emit cropChanged();
}

// The largest middle part of the picture in m_crop's shape, as a pixel rectangle ("" goes back to no crop, or the
// file's own). Recomputed whenever the video's size changes, since it depends on it (Width/Height).
// shortcut: treats pixels as square, so on an anamorphic file the result is off by its pixel aspect
void MpvPlayer::applyCrop()
{
    QByteArray rect;
    const QStringList parts = m_crop.split(':');
    const double shape = parts.size() == 2 && parts[1].toDouble() > 0 ? parts[0].toDouble() / parts[1].toDouble() : 0;
    const qint64 w = m_videoWidth, h = m_videoHeight; // observed, so nothing here waits on mpv
    if (shape > 0 && w > 0 && h > 0) {
        const qint64 cw = shape > double(w) / h ? w : qRound64(h * shape); // wider shape: trim top and bottom
        const qint64 ch = shape > double(w) / h ? qRound64(w / shape) : h; // narrower: trim the sides
        rect = QByteArray::number(cw) + 'x' + QByteArray::number(ch) + '+' + QByteArray::number((w - cw) / 2) + '+'
               + QByteArray::number((h - ch) / 2);
    } else if (m_fill) {
        rect = m_bars; // no crop asked for: just the bars filling found, if any
    }
    setString("video-crop", rect);
}

void MpvPlayer::setMuted(bool muted)
{
    if (muted != m_muted) { // as setVolume: read back at once, confirmed when mpv reports it
        m_muted = muted;
        emit volumeChanged();
    }
    int flag = muted;
    mpv_set_property_async(m_mpv.get(), 0, "mute", MPV_FORMAT_FLAG, &flag);
}

void MpvPlayer::setTrack(const QString &type, int id)
{
    const QByteArray value = id > 0 ? QByteArray::number(id) : QByteArrayLiteral("no");
    setString(type == QLatin1String("audio") ? "aid" : "sid", value);
}

void MpvPlayer::addSubtitle(const QUrl &file)
{
    if (!file.isLocalFile())
        return;
    const QByteArray p = file.toLocalFile().toUtf8();
    command({"sub-add", p.constData(), "select"});
}

void MpvPlayer::onEvents()
{
    while (true) {
        mpv_event *e = mpv_wait_event(m_mpv.get(), 0);
        if (e->event_id == MPV_EVENT_NONE)
            return;
        switch (e->event_id) {
        case MPV_EVENT_PROPERTY_CHANGE: {
            auto *p = static_cast<mpv_event_property *>(e->data);
            const bool has = p->format != MPV_FORMAT_NONE;
            // Each signal only on a real change: every binding on it runs again, and mpv repeats values.
            if (e->reply_userdata == Pause && has) {
                if (std::exchange(m_paused, *static_cast<int *>(p->data)) != m_paused)
                    emit pausedChanged();
            } else if (e->reply_userdata == TimePos && has) {
                // mpv reports every frame; the seek bar and time labels need far less. position() stays exact.
                m_position = *static_cast<double *>(p->data);
                if (const qint64 step = qint64(m_position * PositionSteps); step != m_positionStep) {
                    m_positionStep = step;
                    emit positionChanged();
                }
            } else if (e->reply_userdata == Duration) {
                if (std::exchange(m_duration, has ? *static_cast<double *>(p->data) : 0) != m_duration)
                    emit durationChanged();
            } else if (e->reply_userdata == PausedForCache) {
                if (std::exchange(m_buffering, has && *static_cast<int *>(p->data)) != m_buffering)
                    emit bufferingChanged();
            } else if (e->reply_userdata == Volume && has) {
                if (std::exchange(m_volume, *static_cast<double *>(p->data)) != m_volume)
                    emit volumeChanged();
            } else if (e->reply_userdata == Mute && has) {
                if (std::exchange(m_muted, bool(*static_cast<int *>(p->data))) != m_muted)
                    emit volumeChanged();
            } else if (e->reply_userdata == Width || e->reply_userdata == Height) {
                (e->reply_userdata == Width ? m_videoWidth : m_videoHeight) = has ? *static_cast<int64_t *>(p->data) : 0;
                if (!m_crop.isEmpty())
                    applyCrop(); // a new video, or its size changed
            } else if (e->reply_userdata == Bars) {
                // cropdetect's box so far (reset=0: it only grows). Taken only as bars across the whole width at top
                // and bottom, so a dark opening frame (a tiny box) or a picture with no bars never zooms in.
                const QVariantMap m = has ? fromNode(*static_cast<mpv_node *>(p->data)).toMap() : QVariantMap();
                const qint64 bw = m.value("lavfi.cropdetect.w").toLongLong(), bh = m.value("lavfi.cropdetect.h").toLongLong();
                const qint64 by = m.value("lavfi.cropdetect.y").toLongLong();
                const qint64 w = m_videoWidth, h = m_videoHeight;
                QByteArray bars;
                if (m_fill && w > 0 && h > 0 && bw * 10 >= w * 9 && bh * 2 >= h && bh <= h - 8)
                    bars = QByteArray::number(w) + 'x' + QByteArray::number(bh) + "+0+" + QByteArray::number(by);
                if (bars != m_bars) {
                    m_bars = bars;
                    applyCrop();
                }
            } else if (e->reply_userdata == CacheState) {
                // The cached span around the playhead: how far back live TV can go (up to a minute) and how much is
                // read ahead. Told on whole-second changes only: mpv reports this many times a second.
                const QVariantMap m = has ? fromNode(*static_cast<mpv_node *>(p->data)).toMap() : QVariantMap();
                double back = 0, ahead = 0;
                for (const QVariant &r : m.value("seekable-ranges").toList()) {
                    const double start = r.toMap().value("start").toDouble(), end = r.toMap().value("end").toDouble();
                    if (start <= m_position + 0.5 && m_position - 0.5 <= end) {
                        back = qBound(0.0, m_position - start, LiveRewindSecs);
                        ahead = qMax(0.0, end - m_position);
                    }
                }
                if (m.contains("cache-duration")) // mpv's own measure of what's read ahead, as its buffering uses
                    ahead = m.value("cache-duration").toDouble();
                if (qRound(back) != qRound(m_liveBack) || qRound(ahead) != qRound(m_liveAhead)) {
                    m_liveBack = back;
                    m_liveAhead = ahead;
                    emit liveCacheChanged();
                }
            } else if (e->reply_userdata == TrackList) {
                m_tracks.clear();
                const QVariantList all = has ? fromNode(*static_cast<mpv_node *>(p->data)).toList() : QVariantList();
                for (const QVariant &v : all) {
                    const QVariantMap t = v.toMap();
                    const QString type = t.value("type").toString();
                    if (type != QLatin1String("audio") && type != QLatin1String("sub"))
                        continue;
                    // "English · Director's commentary", or "Track 2" when the file names nothing
                    QStringList parts;
                    for (const char *key : {"lang", "title"})
                        if (const QString s = t.value(key).toString(); !s.isEmpty())
                            parts.append(s);
                    const int id = t.value("id").toInt();
                    m_tracks.append(QVariantMap{{"id", id}, {"type", type}, {"selected", t.value("selected").toBool()},
                                                {"codec", t.value("codec").toString()},
                                                // For casting: FFmpeg's stream index in the file, or the subtitle file it came from
                                                {"index", t.contains("ff-index") ? t.value("ff-index").toInt() : -1},
                                                {"file", t.value("external").toBool() ? t.value("external-filename").toString() : QString()},
                                                {"label", parts.isEmpty() ? tr("Track %1").arg(id) : parts.join(QStringLiteral(" · "))}});
                }
                emit tracksChanged();
            }
            break;
        }
        case MPV_EVENT_FILE_LOADED:
            if (m_switching) { // the same video at another quality: nothing changed for anyone but us
                m_switching = false;
                break;
            }
            m_loaded = true;
            m_fileName = m_pendingName;
            m_fileSize = m_pendingSize;
            m_filePath = m_pendingPath;
            m_videoId = m_pendingVideoId;
            m_channelId = m_pendingChannel;
            m_channelStream = m_pendingStream;
            setOpening(false);
            if (!m_error.isEmpty()) {
                m_error.clear();
                emit errorChanged();
            }
            emit loadedChanged();
            break;
        case MPV_EVENT_END_FILE: {
            auto *end = static_cast<mpv_event_end_file *>(e->data);
            // Kept streams that won't open (their URLs are tied to the IP that asked: the network changed): ask again,
            // fresh, once, instead of failing. Still opening, so to anyone watching it's one slow open.
            if (end->reason == MPV_END_FILE_REASON_ERROR && m_opening && m_fromCache && !m_retried && !m_switching) {
                m_retried = true;
                resolve(m_pendingVideoId, true);
                break;
            }
            if (end->reason == MPV_END_FILE_REASON_ERROR) {
                m_switching = false; // a quality that won't open: the video is gone, as with any failure
                m_streamFailedAt = QDateTime::currentMSecsSinceEpoch();
                setError(m_certificateFailed ? certificateMessage()
                                             : tr("Couldn't play %1: %2").arg(m_pendingName, QString::fromUtf8(mpv_error_string(end->error))));
            }
            if (m_switching && end->reason == MPV_END_FILE_REASON_STOP)
                break; // setQuality replacing the stream: still loaded, as far as anyone can tell
            if (end->reason != MPV_END_FILE_REASON_REDIRECT && m_loaded) // the recording ends with what it recorded
                stopRecording();
            if (end->reason != MPV_END_FILE_REASON_REDIRECT && m_loaded) { // replaced or failed: nothing is open now
                m_loaded = false;
                // Nor its name or IDs (they'd say a channel is open that isn't: SyncController compares them); the
                // next file sets its own when it loads, which mpv always reports after this.
                m_fileName.clear();
                m_filePath.clear();
                m_videoId.clear();
                m_channelId.clear();
                emit loadedChanged();
            }
            break;
        }
        case MPV_EVENT_PLAYBACK_RESTART:
            if (std::exchange(m_resync, false))
                command({"seek", "0", "relative+exact"});
            break;
        case MPV_EVENT_COMMAND_REPLY:
            if (e->reply_userdata == RecordingPicture && !m_savedRecording.isEmpty()) // taken or not: that part is done
                savedPart(std::exchange(m_savedRecording, {}));
            break;
        case MPV_EVENT_LOG_MESSAGE: {
            auto *m = static_cast<mpv_event_log_message *>(e->data);
            qWarning("mpv %s: %s", m->prefix, QByteArray(m->text).trimmed().constData());
            // How a failed certificate check shows (curl's or ffmpeg's TLS): it tells that failure from the rest. Log
            // lines reach us apart from events, so this can come just after the stream's failure: then it updates it.
            if (QByteArray(m->text).toLower().contains("certificate")) {
                const bool justFailed = !m_error.isEmpty() && QDateTime::currentMSecsSinceEpoch() - m_streamFailedAt < 3000;
                if (m_opening || justFailed)
                    m_certificateFailed = true;
                if (justFailed && !m_certificateError)
                    setError(certificateMessage());
            }
            break;
        }
        default:
            break;
        }
    }
}
