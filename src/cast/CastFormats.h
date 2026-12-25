#pragma once

#include <QList>
#include <QString>
#include <QStringList>
#include <algorithm>
#include <optional>

// What a TV plays and what to do with a file it doesn't (idea.md §7d): send it as it is, repackage its streams into
// MP4 as they are, or convert the ones the TV can't decode. Pure, so it's tested without FFmpeg (tests/cast_test.cpp);
// CastPipeline fills in a Probe and carries out the Plan.
namespace CastFormats {

// What a receiver takes. Cast's Default Media Receiver, by default: MP4 or WebM with H.264 (8-bit 4:2:0) / VP8 / VP9
// and AAC / MP3 / Opus / Vorbis / FLAC, at most 1080p for converted video.
struct Receiver {
    QStringList containers{"mov", "mp4", "m4a", "3gp", "3g2", "mj2", "webm"}; // FFmpeg's format names
    QStringList video{"h264", "vp8", "vp9"};
    QStringList audio{"aac", "mp3", "opus", "vorbis", "flac"};
    QStringList pixelFormats{"yuv420p", "yuvj420p"}; // H.264 beyond 8-bit 4:2:0 (10-bit, 4:4:4) doesn't decode
    int maxHeight = 1080; // converted video
};

struct Stream {
    int index = -1;
    QString codec; // FFmpeg's codec name: "h264", "hevc", "aac", "dts", "subrip"...
    QString pixelFormat; // video
    int width = 0, height = 0; // video
    int channels = 0; // audio
    QString language, title;
    bool isDefault = false;
};

struct Probe {
    QString container; // FFmpeg's format name, e.g. "matroska,webm" or "mov,mp4,m4a,3gp,3g2,mj2"
    double duration = 0; // seconds, 0 if unknown (live)
    std::optional<Stream> video;
    QList<Stream> audio, subtitles;
};

struct Plan {
    enum Mode { Direct, Repackage, Convert } mode = Direct;
    bool convertVideo = false, convertAudio = false;
    int audio = -1; // the audio stream index sent (-1: none)
    QString why; // for the note on screen: what's converted
};

inline bool containerOk(const Probe &p, const Receiver &r)
{
    // FFmpeg names MKV and WebM alike ("matroska,webm"). WebM is Matroska with only VP8/VP9 and Opus/Vorbis in it.
    if (p.container.split(QLatin1Char(',')).contains(QLatin1String("matroska"))) {
        static const QStringList webmVideo{"vp8", "vp9"}, webmAudio{"opus", "vorbis"};
        const bool webm = (!p.video || webmVideo.contains(p.video->codec))
                          && std::all_of(p.audio.begin(), p.audio.end(), [](const Stream &a) { return webmAudio.contains(a.codec); });
        return r.containers.contains(webm ? QStringLiteral("webm") : QStringLiteral("matroska"));
    }
    for (const QString &name : p.container.split(QLatin1Char(',')))
        if (r.containers.contains(name))
            return true;
    return false;
}

inline bool videoOk(const Stream &v, const Receiver &r)
{
    if (!r.video.contains(v.codec))
        return false;
    return v.codec != QLatin1String("h264") || v.pixelFormat.isEmpty() || r.pixelFormats.contains(v.pixelFormat);
}

// The audio stream to send: the one asked for if the file has it, else the default one, else the first.
inline int pickAudio(const Probe &p, int wanted)
{
    for (const Stream &a : p.audio)
        if (a.index == wanted)
            return a.index;
    for (const Stream &a : p.audio)
        if (a.isDefault)
            return a.index;
    return p.audio.isEmpty() ? -1 : p.audio.first().index;
}

// What to do with a file for this receiver. wantedAudio: the stream index picked in the player, or -1.
inline Plan plan(const Probe &p, int wantedAudio, const Receiver &r = {})
{
    Plan out;
    out.audio = pickAudio(p, wantedAudio);
    out.convertVideo = p.video && !videoOk(*p.video, r);
    const auto audio = std::find_if(p.audio.begin(), p.audio.end(), [&out](const Stream &a) { return a.index == out.audio; });
    out.convertAudio = audio != p.audio.end() && !r.audio.contains(audio->codec);
    // A TV plays a file's first audio track: any other choice, or several tracks, means sending just the one.
    const bool otherTrack = p.audio.size() > 1;
    if (out.convertVideo || out.convertAudio) {
        out.mode = Plan::Convert;
        QStringList what;
        if (out.convertVideo)
            what << QStringLiteral("video");
        if (out.convertAudio)
            what << QStringLiteral("sound");
        out.why = what.join(QStringLiteral(" and "));
    } else if (!containerOk(p, r) || otherTrack) {
        out.mode = Plan::Repackage;
    }
    return out;
}

// The size converted video is sent at: the source's, at most maxHeight tall, even sides (H.264 needs them).
inline std::pair<int, int> convertedSize(int width, int height, int maxHeight)
{
    if (width <= 0 || height <= 0)
        return {0, 0};
    if (height > maxHeight) {
        width = int(qint64(width) * maxHeight / height);
        height = maxHeight;
    }
    return {width & ~1, height & ~1};
}

// Bits per second for converted video: about 0.13 bit per pixel at 30 fps (8 Mbit/s at 1080p), within reason.
inline int videoBitrate(int width, int height)
{
    return qBound(1500000, int(qint64(width) * height * 30 / 8), 12000000);
}

} // namespace CastFormats
