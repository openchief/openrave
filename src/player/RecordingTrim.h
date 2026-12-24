#pragma once
// mpv writes a recording from wherever its demuxer is (stream-record) or from the keyframe before where it was asked
// (dump-cache), and dump-cache goes on to whatever it has read ahead. The picture until the next keyframe can't be
// decoded (with no keyframe at all, none of it can). This cuts a finished recording to start at a keyframe and end
// where asked, every track's timestamps from zero, copying the packets as they are (no re-encoding). The file is
// replaced whole (QSaveFile) or left as it was.
#include <QString>

namespace RecordingTrim {
constexpr double NoPicture = -1; // has video but no keyframe (where asked): nothing in it can be shown
// Waits (up to 10 s) until whoever writes the file has finished it: its header has the length, or it hasn't grown for
// a second. mpv closes a recording on its demuxer thread a moment after stream-record is turned off.
void waitUntilWritten(const QString &file);
// Keeps from the first keyframe at or after `from` to `to`, in seconds from the file's start (left whole when that is
// all of it). With `endsAt`, from and to are on a timeline where the file ends at endsAt (dump-cache writes up to the
// end of mpv's cache, and starts at a keyframe it doesn't say). The length in seconds once cut, 0 if it couldn't be read or rewritten, or NoPicture. Slow for a long
// recording (reads and writes it whole): call it off the UI thread.
double toFirstKeyframe(const QString &file, double from = 0, double to = 1e18, double endsAt = -1);
}
