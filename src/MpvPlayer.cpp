#include "MpvPlayer.h"

#include <QFileInfo>
#include <QOpenGLContext>
#include <QOpenGLFramebufferObject>
#include <QQuickOpenGLUtils>
#include <vector>

#include <mpv/client.h>
#include <mpv/render_gl.h>

namespace {

enum Observed : uint64_t { Pause = 1, TimePos, Duration, PausedForCache };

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
    if (mpv_initialize(mpv) < 0)
        qFatal("libmpv: mpv_initialize failed");
    mpv_request_log_messages(mpv, "warn"); // mpv's own warnings go to our log

    mpv_observe_property(mpv, Pause, "pause", MPV_FORMAT_FLAG);
    mpv_observe_property(mpv, TimePos, "time-pos", MPV_FORMAT_DOUBLE);
    mpv_observe_property(mpv, Duration, "duration", MPV_FORMAT_DOUBLE);
    mpv_observe_property(mpv, PausedForCache, "paused-for-cache", MPV_FORMAT_FLAG);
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
