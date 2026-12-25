#pragma once

#include <QPointer>
#include <QProcess>
#include <QQuickFramebufferObject>
#include <QSet>
#include <QUrl>
#include <QJsonObject>
#include <QHash>
#include <QThreadPool>
#include <QTimer>
#include <QtQml/qqmlregistration.h>
#include <memory>

struct mpv_handle;
struct MpvLink;

// A video player inside QML: libmpv draws into this item through its OpenGL render API, so the video sits in the
// window like any other item. Needs the OpenGL scene graph backend (main.cpp picks it).
class MpvPlayer : public QQuickFramebufferObject
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(bool loaded READ loaded NOTIFY loadedChanged) // a file is open and playable
    Q_PROPERTY(QString fileName READ fileName NOTIFY loadedChanged)
    Q_PROPERTY(QString filePath READ filePath NOTIFY loadedChanged) // a file on this computer; "" for a stream
    Q_PROPERTY(qint64 fileSize READ fileSize NOTIFY loadedChanged)
    Q_PROPERTY(QString videoId READ videoId NOTIFY loadedChanged) // the web video open (loadVideo); empty for a file
    Q_PROPERTY(bool opening READ opening NOTIFY openingChanged) // loadVideo: from the lookup until it plays or fails
    // A web video's resolutions (heights, highest first) and the one playing: each viewer's own, never the room's.
    Q_PROPERTY(QVariantList qualities READ qualities NOTIFY qualitiesChanged)
    Q_PROPERTY(int quality READ quality NOTIFY qualitiesChanged)
    Q_PROPERTY(bool paused READ paused NOTIFY pausedChanged)
    Q_PROPERTY(double position READ position NOTIFY positionChanged) // seconds
    Q_PROPERTY(double duration READ duration NOTIFY durationChanged)
    Q_PROPERTY(bool buffering READ buffering NOTIFY bufferingChanged) // waiting for data (network files, slow disks)
    Q_PROPERTY(QString error READ error NOTIFY errorChanged) // why the last file didn't open; empty otherwise
    // With a web video's error: its page on the site, to open there instead (e.g. the site asked for a bot check).
    Q_PROPERTY(QUrl errorPage READ errorPage NOTIFY errorChanged)
    // The error is a stream whose HTTPS certificate failed its check: openAnyway() can open it without the check.
    Q_PROPERTY(bool certificateError READ certificateError NOTIFY errorChanged)
    // Local to each viewer, not synced: volume, and which audio and subtitle track plays.
    Q_PROPERTY(double volume READ volume WRITE setVolume NOTIFY volumeChanged) // 0-100
    Q_PROPERTY(bool muted READ muted WRITE setMuted NOTIFY volumeChanged)
    // [{ id, type: "audio" | "sub", label, selected, codec, index (FFmpeg's stream index), file (a loaded subtitle file) }]
    Q_PROPERTY(QVariantList tracks READ tracks NOTIFY tracksChanged)
    // Shape to show the picture in, like VLC's Aspect ratio menu: "" for the file's own, or e.g. "16:9", "2.35:1".
    Q_PROPERTY(QString aspect READ aspect WRITE setAspect NOTIFY aspectChanged)
    // Cut the picture to a shape, keeping its middle, like VLC's Crop menu: "" for none, or e.g. "16:9", "2.35:1".
    Q_PROPERTY(QString crop READ crop WRITE setCrop NOTIFY cropChanged)
    // Fill the item, cutting off what overflows (like an Image's PreserveAspectCrop), instead of showing it all.
    Q_PROPERTY(bool fill READ fill WRITE setFill NOTIFY fillChanged)
    // Settings: web videos at all. Off (the default), loadVideo refuses, so nothing reaches the video site whatever
    // asked for it (a pasted link, a room, a trailer).
    Q_PROPERTY(bool webVideo MEMBER m_webVideo)
    // Settings: live TV plays 10 s behind the edge, with that much read ahead, so a slow stream doesn't freeze the
    // picture (at the cost of starting a little later). Off: right at the edge, as streams usually are. Next open.
    Q_PROPERTY(bool liveCushion MEMBER m_liveCushion)
    // Run the turned-on extensions' mpv scripts (Extensions.h), loaded as each video opens: the main player only.
    Q_PROPERTY(bool extensions MEMBER m_extensions)
    // Include those that control playback. Off while we're a room member without control (PlayerView); mpv can't
    // unload a running script, so one loaded before stays until restart.
    Q_PROPERTY(bool playbackExtensions MEMBER m_playbackExtensions)
    // Keep the whole video once it's read, on disk in a temp folder (gone when the player is): a title page's background
    // trailer, so Watch trailer can play the same one from it instead of downloading it again. Set before opening.
    Q_PROPERTY(bool cacheWhole READ cacheWhole WRITE setCacheWhole)
    // A muted backdrop trailer: opened at 720p at most and read only 30 s ahead. False (Watch trailer borrowed it)
    // reads the rest; set before opening for the quality to count.
    Q_PROPERTY(bool background READ background WRITE setBackground)
    // Opened as live TV (loadChannelStream): a live stream's length is only its rewind window, so it says nothing.
    Q_PROPERTY(bool live READ live NOTIFY liveChanged)
    // Live TV's cache around the playhead, in seconds: how far back it can go (at most a minute) and how much is read
    // ahead (the cushion, about 10 s at the edge; more after a pause). Whole seconds; 0 when nothing is cached.
    Q_PROPERTY(double liveBack READ liveBack NOTIFY liveCacheChanged)
    Q_PROPERTY(double liveAhead READ liveAhead NOTIFY liveCacheChanged)
    // Recording what plays, with no re-encoding (the same quality), to an .mkv in <home>/recordings: a file as mpv reads
    // it (stream-record), a stream out of mpv's cache (dump-cache), so it's downloaded once.
    Q_PROPERTY(bool canRecord READ canRecord NOTIFY loadedChanged)
    Q_PROPERTY(bool recording READ recording NOTIFY recordingChanged)
    Q_PROPERTY(double recordingSince READ recordingSince NOTIFY recordingChanged) // ms since the epoch; 0 when not
    // The IPTV channel open (loadChannel) and which of its streams: the player's Stream menu switches between them.
    Q_PROPERTY(QString channelId READ channelId NOTIFY loadedChanged)
    Q_PROPERTY(int channelStream READ channelStream NOTIFY loadedChanged)

public:
    explicit MpvPlayer(QQuickItem *parent = nullptr);
    ~MpvPlayer() override;

    Renderer *createRenderer() const override;

    bool loaded() const { return m_loaded; }
    QString fileName() const { return m_fileName; }
    QString filePath() const { return m_filePath; } // a file on this computer; "" for a stream
    qint64 fileSize() const { return m_fileSize; }
    QString videoId() const { return m_videoId; }
    qint64 videoWidth() const { return m_videoWidth; } // the picture's size in pixels; 0 before one is out
    qint64 videoHeight() const { return m_videoHeight; }
    bool opening() const { return m_opening; }
    QVariantList qualities() const;
    int quality() const { return m_quality; }
    // Reopen the web video at another height, where it was and as it was (playing or paused). The room never sees
    // it: the video stays loaded throughout, so nothing is sent and nobody else changes.
    Q_INVOKABLE void setQuality(int height);
    QString pendingVideoId() const { return m_pendingVideoId; } // being looked up or opened, or the last that failed
    bool paused() const { return m_paused; }
    double position() const { return m_position; }
    double duration() const { return m_duration; }
    bool buffering() const { return m_buffering; }
    QString error() const { return m_error; }
    QUrl errorPage() const { return m_errorPage; }
    bool certificateError() const { return m_certificateError; }
    // The stream that just failed its certificate check, opened again without it: the user's choice, this once.
    Q_INVOKABLE void openAnyway();
    double volume() const { return m_volume; }
    bool muted() const { return m_muted; }
    QVariantList tracks() const { return m_tracks; }
    QString aspect() const { return m_aspect; }
    void setAspect(const QString &aspect);
    QString crop() const { return m_crop; }
    void setCrop(const QString &crop);
    bool fill() const { return m_fill; }
    void setFill(bool fill);
    bool cacheWhole() const { return m_cacheWhole; }
    bool background() const { return m_background; }
    void setBackground(bool on);
    bool live() const { return m_live; }
    double liveBack() const { return m_liveBack; }
    bool canRecord() const { return m_loaded; }
    bool recording() const { return !m_recordingFile.isEmpty(); }
    double recordingSince() const { return m_recordingSince; }
    // Starts recording what plays; "" on success, else why not (shown to the user).
    Q_INVOKABLE QString startRecording();
    Q_INVOKABLE void stopRecording(); // and recordingSaved(file) once mpv has let go of it
    double liveAhead() const { return m_liveAhead; }
    void setCacheWhole(bool on);
    void setVolume(double volume);
    void setMuted(bool muted);
    Q_INVOKABLE void setTrack(const QString &type, int id); // type "audio" or "sub"; id 0 turns it off
    Q_INVOKABLE void addSubtitle(const QUrl &file);

    // Opens paused at the start, so nothing plays until the room says so.
    Q_INVOKABLE void load(const QUrl &file);
    // What a stream that's open is fetched from, for casting: { video, audio (a web video's sound, or ""), referrer,
    // userAgent, live }. {} for a file (filePath has it) or when nothing is open.
    Q_INVOKABLE QVariantMap streamSource() const;
    // A web video by its 11-character ID, or a pasted link with one in it (VideoLink.h): resolver/resolve.mjs finds its
    // stream in a separate process, then it opens like load(). Only the ID goes on, so nothing outside the app chooses
    // what mpv fetches. Errors land in `error`.
    Q_INVOKABLE void loadVideo(const QString &linkOrId);
    // A link a turned-on extension's source plays (Extensions.h): just here, never shared with a room. False if none.
    bool loadFromExtension(const QString &link);
    // An IPTV channel's stream: http or https, with the referrer and user agent some hosts want. live false: a pasted
    // link that plays as an ordinary video (seek bar and all).
    Q_INVOKABLE void loadChannelStream(const QString &url, const QString &referrer, const QString &userAgent, const QString &title,
                                       bool live = true);
    // An IPTV channel by its iptv-org ID and stream index (IptvClient), loading the channel list first if need be. This
    // is what rooms share (SyncController): never the stream's address, which each member looks up for themselves.
    Q_INVOKABLE void loadChannel(const QString &channelId, int stream);
    QString channelId() const { return m_channelId; } // the IPTV channel open; empty otherwise
    int channelStream() const { return m_channelStream; }
    QString pendingChannel() const { return m_pendingChannel; } // being opened, or the last that failed
    int pendingStream() const { return m_pendingStream; } // and which of its streams
    Q_INVOKABLE void setPaused(bool paused);
    // Close: stop what plays (or is still being looked up or opened) and let it go; mpv is left with nothing open.
    Q_INVOKABLE void stop();
    // exact: to that very frame (decodes from the keyframe before); else to the nearest keyframe, much quicker on a stream
    Q_INVOKABLE void seek(double seconds, bool exact = true);
    void setSpeed(double speed);

signals:
    void liveChanged();
    void liveCacheChanged();
    void recordingChanged();
    void recordingSaved(const QString &file); // a recording just ended; file is its path (empty if nothing was written)
    void loadedChanged();
    void pausedChanged();
    void positionChanged();
    void durationChanged();
    void bufferingChanged();
    void errorChanged();
    void openingChanged();
    void qualitiesChanged();
    void volumeChanged();
    void tracksChanged();
    void aspectChanged();
    void cropChanged();
    void fillChanged();

private:
    void onEvents();
    void applyCrop();
    void stopResolving(); // every open (and stop) starts here: drops what the last one left pending
    void setError(const QString &error, const QUrl &page = {});
    QString certificateMessage() const;
    void resolve(const QString &id, bool fresh); // run resolver/resolve.mjs; fresh: not from its kept results
    // Run a Bare lookup (the resolver, or an extension's source) and open the stream it prints. builtIn: the resolver,
    // whose answers can come from its cache and may say the site is blocking us.
    void runLookup(const QString &bare, const QString &workDir, const QStringList &args, bool builtIn);
    void openLookup(const QJsonObject &answer, bool builtIn); // a lookup's answer: open its stream or say why not
    void setOpening(bool opening);
    void openStream(const QByteArray &video, const QByteArray &audio, double start, const QByteArray &referrer = {},
                    const QByteArray &userAgent = {}, bool unverified = false); // start < 0: from the beginning
    void command(std::initializer_list<const char *> args);
    void loadExtensions(); // before each open: scripts newly allowed or turned on since the last one
    void stopCurrent(); // a new choice: let go of what plays now, so the loading mark shows while the new one opens
    void setString(const char *name, const QByteArray &value); // set an mpv property without waiting for it

    // Declared before m_mpv, so it outlives it: mpv's threads reach this item only through the link (MpvPlayer.cpp).
    std::shared_ptr<MpvLink> m_link;
    std::shared_ptr<mpv_handle> m_mpv; // shared with the renderer, which can outlive this item on the render thread
    bool m_loaded = false;
    QString m_fileName;
    qint64 m_fileSize = 0;
    QString m_pendingName; // the file being opened, until mpv says it loaded
    QString m_filePath, m_pendingPath; // the same, for a local file
    qint64 m_pendingSize = 0;
    QString m_videoId;
    QString m_pendingVideoId;
    bool m_opening = false;
    struct Stream { int height; QByteArray video, audio; };
    QList<Stream> m_streams; // loadVideo's resolutions, highest first; empty for a file
    int m_quality = 0;
    bool m_switching = false; // setQuality reopening: the old stream's end isn't the video closing
    bool m_resync = false; // picture and sound opened partway: seek again once it plays (openStream says why)
    bool m_fromCache = false; // this video's streams came from the resolver's kept results
    bool m_extensions = false;
    bool m_webVideo = false;
    bool m_liveCushion = false;
    bool m_playbackExtensions = true;
    QSet<QString> m_loadedScripts; // mpv keeps every script it loaded for the player's life
    bool m_cacheWhole = false;
    bool m_background = false;
    bool m_live = false;
    double m_liveBack = 0, m_liveAhead = 0;
    QString m_openKind; // what's open, for a recording's note: "file", "live" (TV) or "stream" (a link)
    QString m_recordingFile; // being written, while recording
    double m_recordingSince = 0;
    double m_dumpFrom = -1; // recording with dump-cache: the position it started at; -1 with stream-record
    int m_captionsOffForRecording = 0; // the caption track turned off while recording, to turn back on after; 0 if none
    QString m_savedRecording; // stopped, its picture being taken (mpv answers with RecordingPicture)
    struct Saving { int waiting = 0; double length = 0; QJsonObject note; };
    QHash<QString, Saving> m_saving; // stopped recordings waiting on their picture and trim: recordingSaved after both
    QThreadPool m_trimming; // trims stopped recordings (RecordingTrim) off the UI thread; waited for when the player goes
    void savedPart(const QString &file);
    QString m_channelId, m_pendingChannel;
    int m_channelStream = 0, m_pendingStream = 0;
    QMetaObject::Connection m_waitForChannels; // loadChannel before the channel list is in
    void setLive(bool live) { if (live != m_live) { m_live = live; emit liveChanged(); } }
    bool m_retried = false; // and they failed once already, so it was asked again (fresh)
    QUrl m_errorPage;
    struct LastStream { QByteArray video, audio, referrer, userAgent; double start = -1; };
    LastStream m_lastStream; // openStream's arguments, for openAnyway
    bool m_certificateFailed = false; // mpv logged a certificate failure while this stream opened
    bool m_certificateError = false;
    qint64 m_streamFailedAt = 0; // when the last stream failed to open (ms since the epoch)
    bool m_paused = true;
    double m_position = 0;
    static constexpr int PositionSteps = 10; // positionChanged at most this often a second of video
    qint64 m_positionStep = -1;
    double m_duration = 0;
    bool m_buffering = false;
    QString m_error;
    double m_speed = 1;
    double m_volume = 100;
    bool m_muted = false;
    QVariantList m_tracks;
    QString m_aspect;
    QString m_crop;
    bool m_fill = false;
    QByteArray m_bars; // while filling: the crop that removes black bars inside the picture, "" if none found
    qint64 m_videoWidth = 0; // the video's size in pixels, for the crop rectangle
    qint64 m_videoHeight = 0;
    QPointer<QProcess> m_resolver; // a one-shot lookup (an extension's source, the test stand-in) while it runs
    int m_lookupTicket = 0; // the warm resolver's lookup for the last open (LookupServer in MpvPlayer.cpp)
    QTimer m_lookupTimeout;
    QMetaObject::Connection m_swapped; // our window's frameSwapped -> mpv_render_context_report_swap
};
