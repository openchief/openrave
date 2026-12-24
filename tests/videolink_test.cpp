// Checks VideoLink::id, which turns pasted text into the only thing the room and the resolver ever see. Run with ctest.
#include "VideoLink.h"

#include <cstdio>

static int failures = 0;

static void expect(const QString &got, const QString &want, const char *what)
{
    if (got == want)
        return;
    ++failures;
    std::printf("FAIL %s: got \"%s\", want \"%s\"\n", what, qPrintable(got), qPrintable(want));
}

int main()
{
    const QString id = QStringLiteral("d9MyW72ELq0");
    expect(VideoLink::id(id), id, "bare id");
    expect(VideoLink::id("  " + id + "\n"), id, "spaces around");
    expect(VideoLink::id("https://www.example.com/watch?v=" + id + "&t=42s"), id, "?v= with more query");
    expect(VideoLink::id("https://m.example.com/watch?feature=share&v=" + id), id, "?v= not first");
    expect(VideoLink::id("https://ex.be/" + id + "?si=abc"), id, "short link");
    expect(VideoLink::id("https://www.example.com/shorts/" + id), id, "shorts");
    expect(VideoLink::id("https://www.example.com/embed/" + id + "?start=3"), id, "embed");
    expect(VideoLink::id("https://www.example.com/live/" + id), id, "live");
    expect(VideoLink::id("www.example.com/watch?v=" + id), id, "no scheme");

    expect(VideoLink::id(""), "", "empty");
    expect(VideoLink::id("d9MyW72ELq"), "", "10 characters");
    expect(VideoLink::id("d9MyW72ELq0x"), "", "12 characters");
    expect(VideoLink::id("d9My;72ELq0"), "", "bad character");
    expect(VideoLink::id("https://www.example.com/watch?v=d9My;72ELq0"), "", "bad character in ?v=");
    expect(VideoLink::id("https://www.example.com/channel/" + id + "/videos"), "", "id deeper in a path");
    expect(VideoLink::id("https://www.example.com/playlist/" + id), "", "unknown path prefix");
    expect(VideoLink::id("file:///tmp/" + id), "", "file link");
    expect(VideoLink::id("javascript:alert(1)//?v=" + id), "", "other scheme");
    // A stream or media file is played as one, whatever its query says (the host isn't checked).
    expect(VideoLink::id("https://tv.example.net/live/index.m3u8?v=" + id), "", "stream playlist with ?v=");
    expect(VideoLink::id("https://cdn.example.net/files/movie.MP4?v=" + id), "", "media file with ?v=");

    if (failures == 0)
        std::printf("videolink: all passed\n");
    return failures == 0 ? 0 : 1;
}
