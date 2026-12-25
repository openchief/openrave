#pragma once

#include "CastFormats.h"

#include <QHostAddress>
#include <QObject>
#include <QVariantMap>

// A TV to play on, whatever it speaks (idea.md §7d): Cast (CastV2Client) or DLNA (DlnaClient). CastSession drives this,
// so files, streams, conversion, the session's rules and rooms work the same on both.
class CastTarget : public QObject
{
    Q_OBJECT

public:
    // idle → connecting → launching → ready (it can take something) → loading → playing / paused / buffering → ended;
    // lost: the TV went away or something else took it over; failed: it refused what it was given.
    enum class State { Idle, Connecting, Launching, Ready, Loading, Buffering, Playing, Paused, Ended, Lost, Failed };
    Q_ENUM(State)

    struct Media {
        QString url, contentType, title, image, subtitles; // subtitles: a WebVTT link, or ""
        bool live = false;
        double start = 0;
        double duration = 0; // known here when the TV can't tell (a stream made as it goes); 0: let the TV find out
    };

    using QObject::QObject;

    virtual void connectTo(const QVariantMap &device) = 0; // as CastDevices lists it
    virtual void close() = 0; // stops what plays and lets go of the TV
    virtual void load(const Media &media) = 0;
    virtual void play() = 0;
    virtual void pause() = 0;
    virtual void seek(double seconds) = 0;
    virtual void setVolume(double level) = 0; // 0..1
    virtual void setMuted(bool muted) = 0;

    virtual State state() const = 0;
    virtual double position() const = 0; // seconds, moving on between reports while it plays
    virtual double duration() const = 0;
    virtual double volume() const = 0; // 0..1
    virtual bool muted() const = 0;
    virtual QHostAddress localAddress() const = 0; // ours, as the TV sees it: for the file server's links
    virtual QString error() const = 0;
    // What it plays, for deciding what to convert (CastFormats::plan); and whether it fetches stream links itself.
    virtual CastFormats::Receiver receiver() const { return {}; }
    virtual bool fetchesLinks() const { return true; }

signals:
    void stateChanged();
    void statusChanged(); // position, duration, volume
};
