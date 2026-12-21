#include "MpvPlayer.h"

#include <QFileInfo>
#include <QOpenGLContext>
#include <QOpenGLFramebufferObject>
#include <QQuickOpenGLUtils>
#include <vector>

#include <mpv/client.h>
#include <mpv/render_gl.h>

namespace {

enum Observed : uint64_t { Pause = 1, TimePos, Duration, PausedForCache, Volume, Mute, TrackList };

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
    MpvRenderer(std::shared_ptr<mpv_handle> mpv, MpvPlayer *item) : m_mpv(std::move(mpv)), m_item(item) {}
    ~MpvRenderer() override
    {
        if (m_ctx)
            mpv_render_context_free(m_ctx); // before m_mpv lets go, as libmpv requires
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
                mpv_render_context_set_update_callback(m_ctx, [](void *item) {
                    QMetaObject::invokeMethod(static_cast<MpvPlayer *>(item), &QQuickItem::update, Qt::QueuedConnection);
                }, m_item);
            }
        }
        return QQuickFramebufferObject::Renderer::createFramebufferObject(size);
    }

    void render() override
    {
        if (!m_ctx)
            return;
        QOpenGLFramebufferObject *fbo = framebufferObject();
        mpv_opengl_fbo target{int(fbo->handle()), fbo->width(), fbo->height(), 0};
        int flip = 0; // Qt's FBO is already the right way up for the scene graph
        mpv_render_param params[] = {
            {MPV_RENDER_PARAM_OPENGL_FBO, &target},
            {MPV_RENDER_PARAM_FLIP_Y, &flip},
            {MPV_RENDER_PARAM_INVALID, nullptr},
        };
        mpv_render_context_render(m_ctx, params);
        QQuickOpenGLUtils::resetOpenGLState(); // mpv leaves its own GL state behind
    }

private:
    std::shared_ptr<mpv_handle> m_mpv;
    // shortcut: assumes the item lives as long as its window (true in Main.qml); a player made and destroyed at runtime
    // would need the update callback cleared from the render thread first
    MpvPlayer *m_item;
    mpv_render_context *m_ctx = nullptr;
};

} // namespace

MpvPlayer::MpvPlayer(QQuickItem *parent)
    : QQuickFramebufferObject(parent)
    , m_mpv(mpv_create(), mpv_terminate_destroy)
{
    if (!m_mpv)
        qFatal("libmpv: mpv_create failed");
    mpv_handle *mpv = m_mpv.get();
    mpv_set_option_string(mpv, "vo", "libmpv");
    mpv_set_option_string(mpv, "hwdec", "auto-safe");
    mpv_set_option_string(mpv, "keep-open", "yes"); // stay on the last frame at the end, so the room can seek back
    mpv_set_option_string(mpv, "pause", "yes");
    mpv_set_option_string(mpv, "osc", "no");
    mpv_set_option_string(mpv, "input-default-bindings", "no"); // our UI drives playback, not mpv's keys
    mpv_set_option_string(mpv, "config", "no"); // the user's mpv.conf could change how sync behaves
    mpv_set_option_string(mpv, "ytdl", "no"); // local files only: never run youtube-dl on a path
    mpv_set_option_string(mpv, "sub-auto", "fuzzy"); // subtitles next to the video load by themselves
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
    // Called from mpv's thread: drain the event queue on ours.
    mpv_set_wakeup_callback(mpv, [](void *self) {
        QMetaObject::invokeMethod(static_cast<MpvPlayer *>(self), &MpvPlayer::onEvents, Qt::QueuedConnection);
    }, this);
}

MpvPlayer::~MpvPlayer()
{
    mpv_set_wakeup_callback(m_mpv.get(), nullptr, nullptr); // no queued calls into a destroyed item
}

QQuickFramebufferObject::Renderer *MpvPlayer::createRenderer() const
{
    return new MpvRenderer(m_mpv, const_cast<MpvPlayer *>(this));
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
    const QString path = file.toLocalFile();
    const QFileInfo info(path);
    m_pendingName = info.fileName();
    m_pendingSize = info.size();
    setPaused(true);
    const QByteArray p = path.toUtf8();
    command({"loadfile", p.constData(), "replace"});
}

void MpvPlayer::setPaused(bool paused)
{
    int flag = paused;
    mpv_set_property_async(m_mpv.get(), 0, "pause", MPV_FORMAT_FLAG, &flag);
}

void MpvPlayer::seek(double seconds)
{
    seconds = qMax(0.0, seconds);
    const QByteArray t = QByteArray::number(seconds, 'f', 3);
    command({"seek", t.constData(), "absolute+exact"});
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
    mpv_set_property_async(m_mpv.get(), 0, "volume", MPV_FORMAT_DOUBLE, &volume);
}

void MpvPlayer::setAspect(const QString &aspect)
{
    if (aspect == m_aspect)
        return;
    m_aspect = aspect;
    const QByteArray value = aspect.isEmpty() ? QByteArrayLiteral("no") : aspect.toUtf8(); // no: mpv's usual choice
    mpv_set_property_string(m_mpv.get(), "video-aspect-override", value.constData());
    emit aspectChanged();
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
// file's own). Recomputed for each video, since it depends on the size (VIDEO_RECONFIG).
// shortcut: treats pixels as square, so on an anamorphic file the result is off by its pixel aspect
void MpvPlayer::applyCrop()
{
    QByteArray rect;
    const QStringList parts = m_crop.split(':');
    const double shape = parts.size() == 2 && parts[1].toDouble() > 0 ? parts[0].toDouble() / parts[1].toDouble() : 0;
    int64_t w = 0, h = 0;
    if (shape > 0 && mpv_get_property(m_mpv.get(), "width", MPV_FORMAT_INT64, &w) >= 0
        && mpv_get_property(m_mpv.get(), "height", MPV_FORMAT_INT64, &h) >= 0 && w > 0 && h > 0) {
        const int64_t cw = shape > double(w) / h ? w : qRound64(h * shape); // wider shape: trim top and bottom
        const int64_t ch = shape > double(w) / h ? qRound64(w / shape) : h; // narrower: trim the sides
        rect = QByteArray::number(cw) + 'x' + QByteArray::number(ch) + '+' + QByteArray::number((w - cw) / 2) + '+'
               + QByteArray::number((h - ch) / 2);
    }
    mpv_set_property_string(m_mpv.get(), "video-crop", rect.constData());
}

void MpvPlayer::setMuted(bool muted)
{
    int flag = muted;
    mpv_set_property_async(m_mpv.get(), 0, "mute", MPV_FORMAT_FLAG, &flag);
}

void MpvPlayer::setTrack(const QString &type, int id)
{
    const QByteArray value = id > 0 ? QByteArray::number(id) : QByteArrayLiteral("no");
    mpv_set_property_string(m_mpv.get(), type == QLatin1String("audio") ? "aid" : "sid", value.constData());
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
            if (e->reply_userdata == Pause && has) {
                m_paused = *static_cast<int *>(p->data);
                emit pausedChanged();
            } else if (e->reply_userdata == TimePos && has) {
                m_position = *static_cast<double *>(p->data);
                emit positionChanged();
            } else if (e->reply_userdata == Duration) {
                m_duration = has ? *static_cast<double *>(p->data) : 0;
                emit durationChanged();
            } else if (e->reply_userdata == PausedForCache) {
                m_buffering = has && *static_cast<int *>(p->data);
                emit bufferingChanged();
            } else if (e->reply_userdata == Volume && has) {
                m_volume = *static_cast<double *>(p->data);
                emit volumeChanged();
            } else if (e->reply_userdata == Mute && has) {
                m_muted = *static_cast<int *>(p->data);
                emit volumeChanged();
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
                                                {"label", parts.isEmpty() ? tr("Track %1").arg(id) : parts.join(QStringLiteral(" · "))}});
                }
                emit tracksChanged();
            }
            break;
        }
        case MPV_EVENT_FILE_LOADED:
            m_loaded = true;
            m_fileName = m_pendingName;
            m_fileSize = m_pendingSize;
            if (!m_error.isEmpty()) {
                m_error.clear();
                emit errorChanged();
            }
            emit loadedChanged();
            break;
        case MPV_EVENT_END_FILE: {
            auto *end = static_cast<mpv_event_end_file *>(e->data);
            if (end->reason == MPV_END_FILE_REASON_ERROR) {
                m_error = tr("Couldn't play %1: %2").arg(m_pendingName, QString::fromUtf8(mpv_error_string(end->error)));
                emit errorChanged();
            }
            if (end->reason != MPV_END_FILE_REASON_REDIRECT && m_loaded) { // replaced or failed: nothing is open now
                m_loaded = false;
                emit loadedChanged();
            }
            break;
        }
        case MPV_EVENT_VIDEO_RECONFIG: // a new video, or its size changed: the crop rectangle depends on it
            if (!m_crop.isEmpty())
                applyCrop();
            break;
        case MPV_EVENT_LOG_MESSAGE: {
            auto *m = static_cast<mpv_event_log_message *>(e->data);
            qWarning("mpv %s: %s", m->prefix, QByteArray(m->text).trimmed().constData());
            break;
        }
        default:
            break;
        }
    }
}
