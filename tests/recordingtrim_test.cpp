// Checks RecordingTrim: a recording that starts mid-way between keyframes is cut to its first keyframe with every
// track from zero; one that starts at a keyframe, or has no video, is left alone; one with no keyframe has no picture.
#include "RecordingTrim.h"

#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
}

static void expect(bool ok, const char *what)
{
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", what);
        std::exit(1);
    }
}

// An .mkv with 25 fps video (packets made up: the muxer doesn't decode them), its first keyframe after `leading`
// frames and then every 10th, and with `audio` a 40 ms sound packet beside each frame. `frames` 0 writes no video.
static void make(const QString &path, int frames, int leading, bool keys, bool audio)
{
    AVFormatContext *out = nullptr;
    expect(avformat_alloc_output_context2(&out, nullptr, "matroska", QFile::encodeName(path).constData()) >= 0, "muxer");
    AVStream *v = nullptr, *a = nullptr;
    if (frames) {
        v = avformat_new_stream(out, nullptr);
        v->codecpar->codec_type = AVMEDIA_TYPE_VIDEO;
        v->codecpar->codec_id = AV_CODEC_ID_MPEG4;
        v->codecpar->width = 320;
        v->codecpar->height = 240;
        v->time_base = {1, 25};
    }
    if (audio) {
        a = avformat_new_stream(out, nullptr);
        a->codecpar->codec_type = AVMEDIA_TYPE_AUDIO;
        a->codecpar->codec_id = AV_CODEC_ID_PCM_S16LE;
        a->codecpar->sample_rate = 8000;
        av_channel_layout_default(&a->codecpar->ch_layout, 1);
        a->time_base = {1, 25};
    }
    expect(avio_open(&out->pb, QFile::encodeName(path).constData(), AVIO_FLAG_WRITE) >= 0, "test file opened");
    expect(avformat_write_header(out, nullptr) >= 0, "header");
    AVPacket *p = av_packet_alloc();
    const int count = frames ? frames : 50;
    for (int i = 0; i < count; ++i) {
        for (AVStream *s : {v, a}) {
            if (!s)
                continue;
            const int size = s == a ? 640 : 2000;
            expect(av_new_packet(p, size) >= 0, "packet");
            std::fill(p->data, p->data + size, uint8_t(i));
            p->stream_index = s->index;
            p->pts = p->dts = i;
            p->duration = 1;
            if (s == a || (keys && i >= leading && (i - leading) % 10 == 0))
                p->flags |= AV_PKT_FLAG_KEY;
            av_packet_rescale_ts(p, {1, 25}, s->time_base);
            expect(av_interleaved_write_frame(out, p) >= 0, "packet written");
        }
    }
    av_packet_free(&p);
    expect(av_write_trailer(out) >= 0, "trailer");
    avio_closep(&out->pb);
    avformat_free_context(out);
}

struct Packet { int stream; double time; bool key; };

static std::vector<Packet> read(const QString &path, int *videoIndex)
{
    AVFormatContext *in = nullptr;
    expect(avformat_open_input(&in, QFile::encodeName(path).constData(), nullptr, nullptr) >= 0, "trimmed file opens");
    *videoIndex = av_find_best_stream(in, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
    std::vector<Packet> out;
    AVPacket *p = av_packet_alloc();
    while (av_read_frame(in, p) >= 0) {
        out.push_back({p->stream_index, p->pts * av_q2d(in->streams[p->stream_index]->time_base), bool(p->flags & AV_PKT_FLAG_KEY)});
        av_packet_unref(p);
    }
    av_packet_free(&p);
    avformat_close_input(&in);
    return out;
}

int main()
{
    av_log_set_level(AV_LOG_QUIET); // the junk file's parse error is expected
    QTemporaryDir dir;
    expect(dir.isValid(), "temp dir");

    // Started 4 frames before a keyframe: those 4 (0.16 s of 1.6) go, from the picture and the sound.
    const QString mid = dir.filePath("mid.mkv");
    make(mid, 40, 4, true, true);
    expect(std::abs(RecordingTrim::toFirstKeyframe(mid) - 1.44) < 0.01, "1.44 s left");
    int video = -1;
    const std::vector<Packet> packets = read(mid, &video);
    expect(video >= 0, "still has video");
    int videoCount = 0, audioCount = 0;
    bool firstVideo = true;
    for (const Packet &p : packets) {
        expect(p.time > -0.001, "nothing before zero");
        if (p.stream == video) {
            if (firstVideo)
                expect(p.key && std::abs(p.time) < 0.001, "starts with the keyframe, at zero");
            firstVideo = false;
            ++videoCount;
        } else {
            ++audioCount;
        }
    }
    expect(videoCount == 36 && audioCount == 36, "36 frames and 36 sound packets kept");

    // A stretch, as mpv's dump-cache needs: from the first keyframe at or after 0.5 s (frame 14, 0.56 s) to 1.2 s.
    const QString part = dir.filePath("part.mkv");
    make(part, 40, 4, true, true);
    expect(std::abs(RecordingTrim::toFirstKeyframe(part, 0.5, 1.2) - 0.64) < 0.01, "0.64 s left of the stretch");
    int partVideo = -1, partFrames = 0, partSound = 0;
    for (const Packet &p : read(part, &partVideo)) {
        expect(p.time > -0.001 && p.time < 0.65, "only the stretch, from zero");
        (p.stream == partVideo ? partFrames : partSound)++;
    }
    expect(partFrames == 17 && partSound == 17, "frames 14 to 30, picture and sound");

    // A stretch with no keyframe in it (a short recording of a channel whose keyframes are far apart): the next one is
    // past where it stopped, so nothing in it can be shown.
    const QString gap = dir.filePath("gap.mkv");
    make(gap, 40, 4, true, true);
    expect(RecordingTrim::toFirstKeyframe(gap, 0.6, 0.9) == RecordingTrim::NoPicture, "no keyframe in the stretch, no picture");

    // Already starting at a keyframe: left as it was, byte for byte.
    const QString clean = dir.filePath("clean.mkv");
    make(clean, 40, 0, true, true);
    QFile f(clean);
    expect(f.open(QIODevice::ReadOnly), "clean opens");
    const QByteArray before = f.readAll();
    f.close();
    expect(std::abs(RecordingTrim::toFirstKeyframe(clean) - 1.6) < 0.01, "nothing cut at a keyframe");
    expect(f.open(QIODevice::ReadOnly) && f.readAll() == before, "file untouched");
    f.close();

    // Sound only: nothing to cut.
    const QString sound = dir.filePath("sound.mkv");
    make(sound, 0, 0, false, true);
    expect(std::abs(RecordingTrim::toFirstKeyframe(sound) - 2.0) < 0.01, "sound only left alone");

    // Not one keyframe: no picture can be shown.
    const QString none = dir.filePath("none.mkv");
    make(none, 20, 0, false, true);
    expect(RecordingTrim::toFirstKeyframe(none) == RecordingTrim::NoPicture, "no keyframe, no picture");

    // Not a recording at all: left alone.
    const QString junk = dir.filePath("junk.mkv");
    QFile j(junk);
    expect(j.open(QIODevice::WriteOnly) && j.write("not a video") > 0, "junk written");
    j.close();
    expect(RecordingTrim::toFirstKeyframe(junk) == 0 && QFileInfo(junk).size() == 11, "junk untouched");

    // Waiting for the writer: a finished .mkv has its length at once; a file that never gets one, once it stops growing.
    QElapsedTimer timer;
    timer.start();
    RecordingTrim::waitUntilWritten(clean);
    expect(timer.elapsed() < 500, "a finished recording isn't waited on");
    timer.restart();
    RecordingTrim::waitUntilWritten(junk);
    expect(timer.elapsed() >= 900 && timer.elapsed() < 3000, "a file that stopped growing is waited on about a second");

    std::puts("recordingtrim: ok");
    return 0;
}
