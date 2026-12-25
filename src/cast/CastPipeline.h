#pragma once

#include "CastFormats.h"

#include <QByteArray>
#include <QIODevice>
#include <QMutex>
#include <QWaitCondition>
#include <atomic>
#include <thread>

// FFmpeg's side of casting (idea.md §7d): what's in a file (probe), its subtitles as WebVTT, and CastStream, the
// repackaged or converted stream a TV fetches (CastFormats::Plan says which streams are copied and which converted).
namespace CastPipeline {

// What's in a file (or, later, a link): its container and streams. nullopt if FFmpeg can't open it.
std::optional<CastFormats::Probe> probe(const QString &input);

// A subtitle stream as WebVTT, its times moved back by offset seconds (a stream that starts later in the film).
// stream -1: the first subtitle stream (an .srt or .ass file has just the one). Empty if there's none.
QByteArray webvtt(const QString &input, int stream, double offset = 0);

// The H.264 encoder converted video uses: the system's hardware one where there is one, else a software one.
QString videoEncoder();

} // namespace CastPipeline

// A stream for a TV, made as it's read: the input from start seconds, as fragmented MP4, with each stream copied or
// converted as the plan says. A worker thread fills a small buffer and waits while it's full, so it runs only as fast
// as the TV takes it. Read it like a pipe (sequential); readyRead when there's more, atEnd once it's all read.
class CastStream : public QIODevice
{
    Q_OBJECT

public:
    CastStream(const QString &input, const CastFormats::Plan &plan, double start, int maxHeight = 1080, QObject *parent = nullptr);
    ~CastStream() override;

    bool isSequential() const override { return true; }
    qint64 bytesAvailable() const override;
    bool atEnd() const override;
    QString error() const;

protected:
    qint64 readData(char *data, qint64 max) override;
    qint64 writeData(const char *, qint64) override { return -1; }

private:
    void run();
    bool push(const uint8_t *data, int size); // from the worker: waits while the buffer is full; false once stopped
    static int write(void *opaque, const uint8_t *data, int size);

    const QString m_input;
    const CastFormats::Plan m_plan;
    const double m_start;
    const int m_maxHeight;
    mutable QMutex m_mutex;
    QWaitCondition m_space;
    QByteArray m_buffer;
    bool m_done = false; // the worker has finished (or failed)
    QString m_error;
    std::atomic<bool> m_stop{false};
    std::thread m_worker;
};
