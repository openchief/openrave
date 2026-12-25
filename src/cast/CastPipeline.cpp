#include "CastPipeline.h"

#include <QMetaObject>
#include <QRegularExpression>
#include <cstring>
#include <optional>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavcodec/bsf.h>
#include <libavformat/avformat.h>
#include <libavutil/audio_fifo.h>
#include <libavutil/channel_layout.h>
#include <libavutil/hwcontext.h>
#include <libavutil/opt.h>
#include <libavutil/pixdesc.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>
}

namespace {

constexpr qint64 BufferMax = 8 * 1024 * 1024; // what the worker may get ahead of the TV
constexpr int AudioRate = 48000, AudioBitrate = 192000;

// H.264 encoders to try for converted video, in order: hardware first (macOS; NVIDIA; Intel Quick Sync; VA-API, Intel
// and AMD on Linux; AMD; Windows' Media Foundation), then software. The first that opens is used.
const char *const VideoEncoders[] = {"h264_videotoolbox", "h264_nvenc", "h264_qsv", "h264_vaapi", "h264_amf", "h264_mf",
                                     "libx264", "libopenh264"};

QString err(int code)
{
    char text[AV_ERROR_MAX_STRING_SIZE] = {};
    av_strerror(code, text, sizeof text);
    return QString::fromUtf8(text);
}

struct Input {
    AVFormatContext *ctx = nullptr;
    int64_t last = INT64_MIN; // the newest timestamp read (AV_TIME_BASE), to read two inputs side by side
    bool done = false;
    ~Input() { avformat_close_input(&ctx); }
    bool open(const QString &path, const CastPipeline::Source &source = {}, std::atomic<bool> *stop = nullptr)
    {
        ctx = avformat_alloc_context();
        if (stop) {
            ctx->interrupt_callback.callback = [](void *o) { return static_cast<std::atomic<bool> *>(o)->load() ? 1 : 0; };
            ctx->interrupt_callback.opaque = stop;
        }
        AVDictionary *opts = nullptr;
        if (path.startsWith(QLatin1String("http://")) || path.startsWith(QLatin1String("https://"))) {
            if (!source.referrer.isEmpty())
                av_dict_set(&opts, "referer", source.referrer.constData(), 0);
            if (!source.userAgent.isEmpty())
                av_dict_set(&opts, "user_agent", source.userAgent.constData(), 0);
            av_dict_set(&opts, "reconnect", "1", 0); // a dropped connection mid-film picks up again
            av_dict_set(&opts, "reconnect_streamed", "1", 0);
            av_dict_set(&opts, "rw_timeout", "15000000", 0); // 15 s without data: give up rather than hang
        }
        const int r = avformat_open_input(&ctx, path.toUtf8().constData(), nullptr, &opts);
        av_dict_free(&opts);
        if (r < 0)
            return false; // ctx is freed on failure
        return avformat_find_stream_info(ctx, nullptr) >= 0;
    }
};

QString tag(AVStream *s, const char *key)
{
    const AVDictionaryEntry *e = av_dict_get(s->metadata, key, nullptr, 0);
    return e ? QString::fromUtf8(e->value).left(100) : QString();
}

} // namespace

std::optional<CastFormats::Probe> CastPipeline::probe(const Source &source)
{
    Input in;
    if (!in.open(source.video, source))
        return std::nullopt;
    CastFormats::Probe p;
    p.container = QString::fromUtf8(in.ctx->iformat->name);
    p.duration = in.ctx->duration > 0 ? in.ctx->duration / double(AV_TIME_BASE) : 0;
    for (unsigned i = 0; i < in.ctx->nb_streams; ++i) {
        AVStream *st = in.ctx->streams[i];
        const AVCodecParameters *c = st->codecpar;
        CastFormats::Stream s;
        s.index = int(i);
        s.codec = QString::fromUtf8(avcodec_get_name(c->codec_id));
        s.language = tag(st, "language");
        s.title = tag(st, "title");
        s.isDefault = st->disposition & AV_DISPOSITION_DEFAULT;
        if (c->codec_type == AVMEDIA_TYPE_VIDEO && !(st->disposition & AV_DISPOSITION_ATTACHED_PIC) && !p.video) {
            s.width = c->width;
            s.height = c->height;
            if (const char *pf = av_get_pix_fmt_name(AVPixelFormat(c->format)))
                s.pixelFormat = QString::fromUtf8(pf);
            p.video = s;
        } else if (c->codec_type == AVMEDIA_TYPE_AUDIO) {
            s.channels = c->ch_layout.nb_channels;
            p.audio << s;
        } else if (c->codec_type == AVMEDIA_TYPE_SUBTITLE) {
            p.subtitles << s;
        }
    }
    // A web video's sound comes from its own link: its audio streams instead (indexes in that input).
    if (!source.audio.isEmpty()) {
        Input sound;
        if (!sound.open(source.audio, source))
            return std::nullopt;
        p.audio.clear();
        for (unsigned i = 0; i < sound.ctx->nb_streams; ++i) {
            const AVCodecParameters *c = sound.ctx->streams[i]->codecpar;
            if (c->codec_type != AVMEDIA_TYPE_AUDIO)
                continue;
            CastFormats::Stream s;
            s.index = int(i);
            s.codec = QString::fromUtf8(avcodec_get_name(c->codec_id));
            s.channels = c->ch_layout.nb_channels;
            s.isDefault = p.audio.isEmpty();
            p.audio << s;
        }
    }
    if (source.live)
        p.duration = 0;
    return p;
}

QString CastPipeline::videoEncoder()
{
    for (const char *name : VideoEncoders)
        if (avcodec_find_encoder_by_name(name))
            return QString::fromLatin1(name);
    return {};
}

// ---- WebVTT ----

namespace {

QString vttTime(double s)
{
    const qint64 ms = qint64(qMax(0.0, s) * 1000 + 0.5);
    return QStringLiteral("%1:%2:%3.%4").arg(ms / 3600000, 2, 10, QLatin1Char('0')).arg(ms / 60000 % 60, 2, 10, QLatin1Char('0'))
        .arg(ms / 1000 % 60, 2, 10, QLatin1Char('0')).arg(ms % 1000, 3, 10, QLatin1Char('0'));
}

// The text of an ASS event line ("ReadOrder,Layer,Style,Name,MarginL,MarginR,MarginV,Effect,Text"), as plain text for
// a TV: no styling tags, ASS line breaks as real ones, and nothing a TV would take as markup.
QString assText(const QString &line)
{
    int commas = 0, at = 0;
    for (; at < line.size() && commas < 8; ++at)
        if (line[at] == QLatin1Char(','))
            ++commas;
    static const QRegularExpression tags(QStringLiteral("\\{[^}]*\\}"));
    QString t = line.mid(at).remove(tags);
    t.replace(QLatin1String("\\N"), QLatin1String("\n")).replace(QLatin1String("\\n"), QLatin1String("\n")).replace(QLatin1String("\\h"), QLatin1String(" "));
    t.replace(QLatin1Char('&'), QLatin1String("&amp;")).replace(QLatin1Char('<'), QLatin1String("&lt;")).replace(QLatin1Char('>'), QLatin1String("&gt;"));
    return t.trimmed();
}

} // namespace

QByteArray CastPipeline::webvtt(const QString &input, int stream, double offset)
{
    Input in;
    if (!in.open(input))
        return {};
    if (stream < 0)
        stream = av_find_best_stream(in.ctx, AVMEDIA_TYPE_SUBTITLE, -1, -1, nullptr, 0);
    if (stream < 0 || stream >= int(in.ctx->nb_streams) || in.ctx->streams[stream]->codecpar->codec_type != AVMEDIA_TYPE_SUBTITLE)
        return {};
    AVStream *st = in.ctx->streams[stream];
    const AVCodec *codec = avcodec_find_decoder(st->codecpar->codec_id);
    if (!codec)
        return {};
    AVCodecContext *dec = avcodec_alloc_context3(codec);
    avcodec_parameters_to_context(dec, st->codecpar);
    dec->pkt_timebase = st->time_base;
    if (avcodec_open2(dec, codec, nullptr) < 0) {
        avcodec_free_context(&dec);
        return {};
    }
    QString out = QStringLiteral("WEBVTT\n\n");
    int cues = 0;
    AVPacket *pkt = av_packet_alloc();
    while (av_read_frame(in.ctx, pkt) >= 0 && cues < 20000) {
        if (pkt->stream_index == stream) {
            AVSubtitle sub{};
            int got = 0;
            if (avcodec_decode_subtitle2(dec, &sub, &got, pkt) >= 0 && got) {
                const double t = (pkt->pts != AV_NOPTS_VALUE ? pkt->pts : pkt->dts) * av_q2d(st->time_base);
                const double from = t + sub.start_display_time / 1000.0 - offset;
                double to = t + (sub.end_display_time ? sub.end_display_time / 1000.0 : pkt->duration * av_q2d(st->time_base)) - offset;
                if (to <= from)
                    to = from + 3;
                QStringList lines;
                for (unsigned r = 0; r < sub.num_rects; ++r)
                    if (sub.rects[r]->type == SUBTITLE_ASS && sub.rects[r]->ass)
                        lines << assText(QString::fromUtf8(sub.rects[r]->ass));
                    else if (sub.rects[r]->type == SUBTITLE_TEXT && sub.rects[r]->text)
                        lines << QString::fromUtf8(sub.rects[r]->text).toHtmlEscaped();
                lines.removeAll(QString());
                if (to > 0 && !lines.isEmpty()) { // picture subtitles (PGS, DVD) have no text: they're skipped
                    out += vttTime(from) + QStringLiteral(" --> ") + vttTime(to) + QLatin1Char('\n') + lines.join(QLatin1Char('\n')) + QStringLiteral("\n\n");
                    ++cues;
                }
                avsubtitle_free(&sub);
            }
        }
        av_packet_unref(pkt);
    }
    av_packet_free(&pkt);
    avcodec_free_context(&dec);
    return cues > 0 ? out.toUtf8() : QByteArray();
}

// ---- CastStream ----

CastStream::CastStream(const CastPipeline::Source &source, const CastFormats::Plan &plan, double start, int maxHeight, QObject *parent)
    : QIODevice(parent), m_state(std::make_shared<State>())
{
    m_state->source = source;
    m_state->plan = plan;
    m_state->start = source.live ? 0 : start;
    m_state->maxHeight = maxHeight;
    m_state->owner = this;
    open(QIODevice::ReadOnly);
    std::thread([state = m_state] { run(state); }).detach();
}

CastStream::~CastStream()
{
    QMutexLocker lock(&m_state->mutex); // no more notes to us; the worker stops at its next write
    m_state->owner = nullptr;
    m_state->stop = true;
    m_state->space.wakeAll();
}

qint64 CastStream::bytesAvailable() const
{
    QMutexLocker lock(&m_state->mutex);
    return m_state->buffer.size() + QIODevice::bytesAvailable();
}

bool CastStream::atEnd() const
{
    QMutexLocker lock(&m_state->mutex);
    return m_state->done && m_state->buffer.isEmpty() && QIODevice::bytesAvailable() == 0;
}

QString CastStream::error() const
{
    QMutexLocker lock(&m_state->mutex);
    return m_state->error;
}

qint64 CastStream::readData(char *data, qint64 max)
{
    QMutexLocker lock(&m_state->mutex);
    const qint64 n = qMin<qint64>(max, m_state->buffer.size());
    if (n == 0)
        return m_state->done ? -1 : 0;
    memcpy(data, m_state->buffer.constData(), size_t(n));
    m_state->buffer.remove(0, int(n));
    m_state->space.wakeAll();
    return n;
}

void CastStream::State::notify()
{
    QMutexLocker lock(&mutex);
    if (owner)
        QMetaObject::invokeMethod(owner, &QIODevice::readyRead, Qt::QueuedConnection);
}

bool CastStream::State::push(const uint8_t *data, int size)
{
    {
        QMutexLocker lock(&mutex);
        while (buffer.size() >= BufferMax && !stop)
            space.wait(&mutex, 200);
        if (stop)
            return false;
        buffer.append(reinterpret_cast<const char *>(data), size);
    }
    notify();
    return true;
}

int CastStream::write(void *opaque, const uint8_t *data, int size)
{
    return static_cast<State *>(opaque)->push(data, size) ? size : AVERROR_EXIT;
}

namespace {

// A converting step for one stream: decoder, encoder, and what goes between (scaler or resampler + FIFO).
struct Transcoder {
    AVCodecContext *dec = nullptr, *enc = nullptr;
    SwsContext *sws = nullptr;
    SwrContext *swr = nullptr;
    AVAudioFifo *fifo = nullptr;
    AVFrame *frame = nullptr, *out = nullptr;
    AVBufferRef *hwFrames = nullptr; // VA-API: the GPU frames the encoder takes
    AVFrame *hw = nullptr; // VA-API: out, uploaded
    int64_t samples = 0; // audio: what's been encoded, for timestamps
    int64_t firstPts = AV_NOPTS_VALUE;
    ~Transcoder()
    {
        avcodec_free_context(&dec);
        avcodec_free_context(&enc);
        sws_freeContext(sws);
        swr_free(&swr);
        if (fifo)
            av_audio_fifo_free(fifo);
        av_frame_free(&frame);
        av_frame_free(&out);
        av_frame_free(&hw);
        av_buffer_unref(&hwFrames);
    }
};

} // namespace

void CastStream::run(const std::shared_ptr<State> &s)
{
    QString why;
    Input in, sound; // sound: a web video's second input
    Input *ain = &in; // where the audio stream is
    AVFormatContext *oc = nullptr;
    AVIOContext *io = nullptr;
    AVPacket *pkt = av_packet_alloc();
    Transcoder vt, at;
    AVBSFContext *adts = nullptr; // copied AAC from a TS or HLS stream: ADTS frames, which MP4 can't hold as they are
    int vIn = -1, aIn = -1, vOut = -1, aOut = -1;
    int64_t base = AV_NOPTS_VALUE; // the first timestamp sent, in AV_TIME_BASE: everything starts from 0 after it
    // Copied video whose first packets come without a decode time (MKV with B-frames: FFmpeg works it out only a few
    // packets in): held until one has it, then given the frames' times counted back from that one.
    QList<AVPacket *> heldVideo;
    bool videoDts = false;

    const auto fail = [&why](const QString &text) { if (why.isEmpty()) why = text; return false; };
    const auto setup = [&]() -> bool {
        if (!in.open(s->source.video, s->source, nullptr))
            return fail(s->source.video.contains(QLatin1String("://")) ? CastStream::tr("Couldn't open the stream.") : CastStream::tr("Couldn't open the file."));
        if (!s->source.audio.isEmpty()) {
            if (!sound.open(s->source.audio, s->source, nullptr))
                return fail(CastStream::tr("Couldn't open the stream's sound."));
            ain = &sound;
        }
        vIn = av_find_best_stream(in.ctx, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
        if (vIn >= 0 && (in.ctx->streams[vIn]->disposition & AV_DISPOSITION_ATTACHED_PIC))
            vIn = -1; // cover art isn't video
        aIn = s->plan.audio;
        if (s->start > 0) {
            avformat_seek_file(in.ctx, -1, INT64_MIN, int64_t(s->start * AV_TIME_BASE), int64_t(s->start * AV_TIME_BASE), 0);
            if (ain != &in)
                avformat_seek_file(ain->ctx, -1, INT64_MIN, int64_t(s->start * AV_TIME_BASE), int64_t(s->start * AV_TIME_BASE), 0);
        }
        if (avformat_alloc_output_context2(&oc, nullptr, "mp4", nullptr) < 0)
            return fail(CastStream::tr("Couldn't make the stream."));
        auto *buffer = static_cast<unsigned char *>(av_malloc(65536));
        io = avio_alloc_context(buffer, 65536, 1, s.get(), nullptr, &CastStream::write, nullptr);
        io->seekable = 0;
        oc->pb = io;
        oc->flags |= AVFMT_FLAG_CUSTOM_IO;
        oc->avoid_negative_ts = AVFMT_AVOID_NEG_TS_MAKE_NON_NEGATIVE;

        // Video: copied, or decoded, scaled to at most maxHeight and encoded as H.264.
        if (vIn >= 0) {
            AVStream *is = in.ctx->streams[vIn];
            AVStream *os = avformat_new_stream(oc, nullptr);
            vOut = os->index;
            if (!s->plan.convertVideo) {
                avcodec_parameters_copy(os->codecpar, is->codecpar);
                os->codecpar->codec_tag = 0;
                os->time_base = is->time_base;
            } else {
                const AVCodec *dc = avcodec_find_decoder(is->codecpar->codec_id);
                if (!dc)
                    return fail(CastStream::tr("This video can't be converted."));
                vt.dec = avcodec_alloc_context3(dc);
                avcodec_parameters_to_context(vt.dec, is->codecpar);
                vt.dec->pkt_timebase = is->time_base;
                vt.dec->thread_count = 0;
                if (avcodec_open2(vt.dec, dc, nullptr) < 0)
                    return fail(CastStream::tr("This video can't be converted."));
                const auto [w, h] = CastFormats::convertedSize(vt.dec->width, vt.dec->height, s->maxHeight);
                const AVRational fps = is->avg_frame_rate.num > 0 ? is->avg_frame_rate : AVRational{30, 1};
                for (const char *name : VideoEncoders) {
                    const AVCodec *ec = avcodec_find_encoder_by_name(name);
                    if (!ec)
                        continue;
                    // VA-API encodes from GPU memory: a device and a pool of NV12 frames there, or (no such device) skipped.
                    AVBufferRef *frames = nullptr;
                    if (qstrcmp(name, "h264_vaapi") == 0) {
                        AVBufferRef *device = nullptr;
                        if (av_hwdevice_ctx_create(&device, AV_HWDEVICE_TYPE_VAAPI, nullptr, nullptr, 0) < 0)
                            continue;
                        frames = av_hwframe_ctx_alloc(device);
                        av_buffer_unref(&device);
                        auto *fc = reinterpret_cast<AVHWFramesContext *>(frames->data);
                        fc->format = AV_PIX_FMT_VAAPI;
                        fc->sw_format = AV_PIX_FMT_NV12;
                        fc->width = w;
                        fc->height = h;
                        fc->initial_pool_size = 20;
                        if (av_hwframe_ctx_init(frames) < 0) {
                            av_buffer_unref(&frames);
                            continue;
                        }
                    }
                    AVCodecContext *e = avcodec_alloc_context3(ec);
                    e->width = w;
                    e->height = h;
                    e->pix_fmt = frames ? AV_PIX_FMT_VAAPI : AV_PIX_FMT_YUV420P;
                    if (frames)
                        e->hw_frames_ctx = av_buffer_ref(frames);
                    e->time_base = is->time_base;
                    e->framerate = fps;
                    e->bit_rate = CastFormats::videoBitrate(w, h);
                    e->gop_size = int(2 * av_q2d(fps)); // a keyframe every 2 s: each one starts a fragment
                    e->max_b_frames = 0;
                    e->sample_aspect_ratio = vt.dec->sample_aspect_ratio;
                    if (oc->oformat->flags & AVFMT_GLOBALHEADER)
                        e->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
                    av_opt_set(e->priv_data, "preset", "veryfast", 0); // libx264
                    av_opt_set_int(e->priv_data, "realtime", 1, 0); // VideoToolbox
                    av_opt_set(e->priv_data, "profile", "high", 0);
                    if (avcodec_open2(e, ec, nullptr) == 0) {
                        vt.enc = e;
                        vt.hwFrames = frames;
                        break;
                    }
                    avcodec_free_context(&e);
                    av_buffer_unref(&frames);
                }
                if (!vt.enc)
                    return fail(CastStream::tr("There's no H.264 encoder to convert the video with."));
                // Scaled on the CPU into what the encoder takes: NV12 to upload for VA-API, 4:2:0 planes for the rest.
                const AVPixelFormat scaled = vt.hwFrames ? AV_PIX_FMT_NV12 : AV_PIX_FMT_YUV420P;
                vt.sws = sws_getContext(vt.dec->width, vt.dec->height, vt.dec->pix_fmt, w, h, scaled, SWS_BILINEAR, nullptr, nullptr, nullptr);
                vt.frame = av_frame_alloc();
                vt.out = av_frame_alloc();
                if (vt.hwFrames)
                    vt.hw = av_frame_alloc();
                vt.out->format = scaled;
                vt.out->width = w;
                vt.out->height = h;
                av_frame_get_buffer(vt.out, 0);
                avcodec_parameters_from_context(os->codecpar, vt.enc);
                os->time_base = vt.enc->time_base;
            }
        }
        // Audio: the chosen track, copied, or decoded, resampled to stereo 48 kHz and encoded as AAC.
        if (aIn >= 0 && aIn < int(ain->ctx->nb_streams)) {
            AVStream *is = ain->ctx->streams[aIn];
            AVStream *os = avformat_new_stream(oc, nullptr);
            aOut = os->index;
            if (!s->plan.convertAudio) {
                avcodec_parameters_copy(os->codecpar, is->codecpar);
                const QString container = QString::fromUtf8(ain->ctx->iformat->name);
                if (is->codecpar->codec_id == AV_CODEC_ID_AAC && (container.contains(QLatin1String("mpegts")) || container.contains(QLatin1String("hls")))) {
                    const AVBitStreamFilter *f = av_bsf_get_by_name("aac_adtstoasc");
                    if (f && av_bsf_alloc(f, &adts) == 0) {
                        avcodec_parameters_copy(adts->par_in, is->codecpar);
                        adts->time_base_in = is->time_base;
                        if (av_bsf_init(adts) < 0)
                            av_bsf_free(&adts);
                    }
                }
                os->codecpar->codec_tag = 0;
                os->time_base = is->time_base;
            } else {
                const AVCodec *dc = avcodec_find_decoder(is->codecpar->codec_id);
                const AVCodec *ec = avcodec_find_encoder(AV_CODEC_ID_AAC);
                if (!dc || !ec)
                    return fail(CastStream::tr("This sound can't be converted."));
                at.dec = avcodec_alloc_context3(dc);
                avcodec_parameters_to_context(at.dec, is->codecpar);
                at.dec->pkt_timebase = is->time_base;
                if (avcodec_open2(at.dec, dc, nullptr) < 0)
                    return fail(CastStream::tr("This sound can't be converted."));
                at.enc = avcodec_alloc_context3(ec);
                av_channel_layout_default(&at.enc->ch_layout, 2);
                at.enc->sample_rate = AudioRate;
                at.enc->sample_fmt = AV_SAMPLE_FMT_FLTP;
                at.enc->bit_rate = AudioBitrate;
                at.enc->time_base = {1, AudioRate};
                if (oc->oformat->flags & AVFMT_GLOBALHEADER)
                    at.enc->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
                if (avcodec_open2(at.enc, ec, nullptr) < 0)
                    return fail(CastStream::tr("This sound can't be converted."));
                AVChannelLayout inLayout;
                if (at.dec->ch_layout.order == AV_CHANNEL_ORDER_UNSPEC)
                    av_channel_layout_default(&inLayout, at.dec->ch_layout.nb_channels);
                else
                    av_channel_layout_copy(&inLayout, &at.dec->ch_layout);
                swr_alloc_set_opts2(&at.swr, &at.enc->ch_layout, AV_SAMPLE_FMT_FLTP, AudioRate, &inLayout, at.dec->sample_fmt,
                                    at.dec->sample_rate, 0, nullptr);
                av_channel_layout_uninit(&inLayout);
                if (!at.swr || swr_init(at.swr) < 0)
                    return fail(CastStream::tr("This sound can't be converted."));
                at.fifo = av_audio_fifo_alloc(AV_SAMPLE_FMT_FLTP, 2, at.enc->frame_size * 4);
                at.frame = av_frame_alloc();
                avcodec_parameters_from_context(os->codecpar, at.enc);
                os->time_base = at.enc->time_base;
            }
        }
        if (vOut < 0 && aOut < 0)
            return fail(CastStream::tr("There's nothing to play in this file."));
        AVDictionary *opts = nullptr;
        // Fragments a TV can play as they arrive, from a stream that can't seek back to write an index. delay_moov: the
        // header waits for the first fragment, which has what a copied stream only says in its first packets (AAC's
        // configuration from a TS) and where it really starts.
        av_dict_set(&opts, "movflags", "frag_keyframe+empty_moov+default_base_moof+delay_moov", 0);
        const int r = avformat_write_header(oc, &opts);
        av_dict_free(&opts);
        return r >= 0 || fail(CastStream::tr("Couldn't start the stream: %1").arg(err(r)));
    };

    // A timestamp in stream time base, moved so the stream starts at 0 (base is in AV_TIME_BASE).
    const auto shift = [&base](int64_t ts, AVRational tb) {
        return ts == AV_NOPTS_VALUE ? ts : ts - av_rescale_q(base, AV_TIME_BASE_Q, tb);
    };
    const auto writeEncoded = [&](AVCodecContext *enc, int out) -> bool {
        AVPacket *ep = av_packet_alloc();
        bool ok = true;
        while (avcodec_receive_packet(enc, ep) == 0) {
            av_packet_rescale_ts(ep, enc->time_base, oc->streams[out]->time_base);
            ep->stream_index = out;
            if (av_interleaved_write_frame(oc, ep) < 0)
                ok = false;
        }
        av_packet_free(&ep);
        return ok;
    };
    const auto video = [&](AVPacket *p) -> bool {
        if (avcodec_send_packet(vt.dec, p) < 0 && p)
            return true; // a broken packet: skip it
        while (avcodec_receive_frame(vt.dec, vt.frame) == 0) {
            const int64_t ts = vt.frame->best_effort_timestamp;
            if (ts != AV_NOPTS_VALUE && av_rescale_q(ts, in.ctx->streams[vIn]->time_base, AV_TIME_BASE_Q) < base) {
                av_frame_unref(vt.frame); // before the spot asked for (decoded from the keyframe before it)
                continue;
            }
            av_frame_make_writable(vt.out);
            sws_scale(vt.sws, vt.frame->data, vt.frame->linesize, 0, vt.frame->height, vt.out->data, vt.out->linesize);
            vt.out->pts = shift(ts, in.ctx->streams[vIn]->time_base);
            av_frame_unref(vt.frame);
            AVFrame *send = vt.out;
            if (vt.hwFrames) { // VA-API: up to the GPU first
                av_frame_unref(vt.hw);
                if (av_hwframe_get_buffer(vt.hwFrames, vt.hw, 0) < 0 || av_hwframe_transfer_data(vt.hw, vt.out, 0) < 0)
                    return false;
                vt.hw->pts = vt.out->pts;
                send = vt.hw;
            }
            if (avcodec_send_frame(vt.enc, send) < 0 || !writeEncoded(vt.enc, vOut))
                return false;
        }
        if (!p) { // the end: flush the encoder
            avcodec_send_frame(vt.enc, nullptr);
            return writeEncoded(vt.enc, vOut);
        }
        return true;
    };
    const auto audioOut = [&](bool flush) -> bool {
        const int n = at.enc->frame_size;
        while (av_audio_fifo_size(at.fifo) >= n || (flush && av_audio_fifo_size(at.fifo) > 0)) {
            AVFrame *f = av_frame_alloc();
            f->nb_samples = qMin(n, av_audio_fifo_size(at.fifo));
            f->format = AV_SAMPLE_FMT_FLTP;
            f->sample_rate = AudioRate;
            av_channel_layout_copy(&f->ch_layout, &at.enc->ch_layout);
            av_frame_get_buffer(f, 0);
            av_audio_fifo_read(at.fifo, reinterpret_cast<void **>(f->data), f->nb_samples);
            f->pts = at.samples;
            at.samples += f->nb_samples;
            const bool ok = avcodec_send_frame(at.enc, f) >= 0 && writeEncoded(at.enc, aOut);
            av_frame_free(&f);
            if (!ok)
                return false;
        }
        if (flush) {
            avcodec_send_frame(at.enc, nullptr);
            return writeEncoded(at.enc, aOut);
        }
        return true;
    };
    const auto audio = [&](AVPacket *p) -> bool {
        if (avcodec_send_packet(at.dec, p) < 0 && p)
            return true;
        while (avcodec_receive_frame(at.dec, at.frame) == 0) {
            const int64_t ts = at.frame->best_effort_timestamp;
            const AVRational tb = ain->ctx->streams[aIn]->time_base;
            if (ts != AV_NOPTS_VALUE && av_rescale_q(ts, tb, AV_TIME_BASE_Q) < base) {
                av_frame_unref(at.frame);
                continue;
            }
            if (at.samples == 0 && ts != AV_NOPTS_VALUE) // the sound starts where its first frame falls after base
                at.samples = qMax<int64_t>(0, av_rescale_q(shift(ts, tb), tb, {1, AudioRate}));
            uint8_t **converted = nullptr;
            const int max = swr_get_out_samples(at.swr, at.frame->nb_samples);
            av_samples_alloc_array_and_samples(&converted, nullptr, 2, max, AV_SAMPLE_FMT_FLTP, 0);
            const int got = swr_convert(at.swr, converted, max, const_cast<const uint8_t **>(at.frame->extended_data), at.frame->nb_samples);
            if (got > 0)
                av_audio_fifo_write(at.fifo, reinterpret_cast<void **>(converted), got);
            av_freep(&converted[0]);
            av_freep(&converted);
            av_frame_unref(at.frame);
            if (!audioOut(false))
                return false;
        }
        return p || audioOut(true);
    };

    // One copied packet onto the new timeline. Audio from before where the stream starts (two inputs never begin at
    // quite the same time) is left out; copied AAC from a TS goes through aac_adtstoasc.
    const auto writeCopy = [&](AVPacket *p, AVStream *is, int out, bool audio) -> bool {
        if (p->pts == AV_NOPTS_VALUE)
            p->pts = p->dts;
        if (p->dts == AV_NOPTS_VALUE)
            p->dts = p->pts;
        if (p->dts == AV_NOPTS_VALUE)
            return true;
        if (audio && av_rescale_q(p->pts, is->time_base, AV_TIME_BASE_Q) < base)
            return true;
        p->pts = shift(p->pts, is->time_base);
        p->dts = shift(p->dts, is->time_base);
        av_packet_rescale_ts(p, is->time_base, oc->streams[out]->time_base);
        p->stream_index = out;
        p->pos = -1;
        if (!audio || !adts)
            return av_interleaved_write_frame(oc, p) >= 0;
        const AVRational tb = oc->streams[out]->time_base;
        av_packet_rescale_ts(p, tb, adts->time_base_in);
        bool fine = av_bsf_send_packet(adts, p) >= 0;
        while (fine && av_bsf_receive_packet(adts, p) == 0) {
            av_packet_rescale_ts(p, adts->time_base_out, tb);
            p->stream_index = out;
            fine = av_interleaved_write_frame(oc, p) >= 0;
        }
        return fine;
    };

    bool ok = setup();
    while (ok && !s->stop) {
        // One input, or two side by side: the one that's behind in time reads next.
        Input *from = &in;
        if (ain != &in && (in.done || (!ain->done && ain->last < in.last)))
            from = ain;
        if (from->done)
            break;
        const int r = av_read_frame(from->ctx, pkt);
        if (r < 0) {
            if (r != AVERROR_EOF && !s->stop)
                why = CastStream::tr("Reading failed: %1").arg(err(r));
            from->done = true;
            if (r != AVERROR_EOF || ain == &in || (in.done && ain->done))
                break;
            continue;
        }
        if (const int64_t t = pkt->dts != AV_NOPTS_VALUE ? pkt->dts : pkt->pts; t != AV_NOPTS_VALUE)
            from->last = av_rescale_q(t, from->ctx->streams[pkt->stream_index]->time_base, AV_TIME_BASE_Q);
        const bool v = from == &in && pkt->stream_index == vIn, a = from == ain && pkt->stream_index == aIn;
        if (!v && !a) {
            av_packet_unref(pkt);
            continue;
        }
        if (base == AV_NOPTS_VALUE) { // everything sent starts where the first packet after the seek is shown
            const int64_t ts = pkt->pts != AV_NOPTS_VALUE ? pkt->pts : pkt->dts;
            if (ts != AV_NOPTS_VALUE)
                base = av_rescale_q(ts, from->ctx->streams[pkt->stream_index]->time_base, AV_TIME_BASE_Q);
        }
        if (base == AV_NOPTS_VALUE) {
            av_packet_unref(pkt);
            continue;
        }
        if (v && vt.enc) {
            ok = video(pkt);
        } else if (a && at.enc) {
            ok = audio(pkt);
        } else if (v) { // copied video
            AVStream *is = from->ctx->streams[pkt->stream_index];
            if (!videoDts && pkt->dts == AV_NOPTS_VALUE && heldVideo.size() < 64) {
                heldVideo << av_packet_clone(pkt);
                av_packet_unref(pkt);
                continue;
            }
            if (!videoDts) { // the first with a decode time: the held ones go first, a frame apart, counted back from it
                videoDts = true;
                const int64_t step = pkt->duration > 0 ? pkt->duration
                                     : av_rescale_q(1, av_inv_q(is->avg_frame_rate.num > 0 ? is->avg_frame_rate : AVRational{25, 1}), is->time_base);
                const int64_t first = pkt->dts != AV_NOPTS_VALUE ? pkt->dts : pkt->pts;
                for (int i = 0; i < heldVideo.size() && ok; ++i) {
                    heldVideo[i]->dts = first - (heldVideo.size() - i) * step;
                    ok = writeCopy(heldVideo[i], is, vOut, false);
                }
                for (AVPacket *held : heldVideo)
                    av_packet_free(&held);
                heldVideo.clear();
            }
            if (ok)
                ok = writeCopy(pkt, is, vOut, false);
        } else { // copied audio
            ok = writeCopy(pkt, from->ctx->streams[pkt->stream_index], aOut, true);
        }
        av_packet_unref(pkt);
    }
    if (ok && !s->stop && !heldVideo.isEmpty()) // it never said its decode times: shown order it is
        for (AVPacket *held : heldVideo)
            if (ok)
                ok = writeCopy(held, in.ctx->streams[vIn], vOut, false);
    for (AVPacket *held : heldVideo)
        av_packet_free(&held);
    if (ok && !s->stop) {
        if (vt.enc)
            ok = video(nullptr);
        if (ok && at.enc)
            ok = audio(nullptr);
        if (ok)
            av_write_trailer(oc);
    }
    if (oc && io)
        avio_flush(io);
    av_packet_free(&pkt);
    av_bsf_free(&adts);
    if (io) {
        av_freep(&io->buffer);
        avio_context_free(&io);
    }
    avformat_free_context(oc);
    {
        QMutexLocker lock(&s->mutex);
        s->done = true;
        if (!s->stop && !ok && why.isEmpty())
            why = CastStream::tr("The stream stopped.");
        s->error = s->stop ? QString() : why;
    }
    s->notify(); // the end: readers see atEnd
}
