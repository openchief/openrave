#pragma once
// mpv's stream-record writes packets from wherever its demuxer is when recording starts, usually mid-way between two
// keyframes: the picture until the next keyframe can't be decoded (and with no keyframe at all, none of it can). This
// cuts a finished recording so it starts at its first video keyframe, every track's timestamps from zero, copying the
// packets as they are (no re-encoding). The file is replaced whole (QSaveFile) or left as it was.
#include <QString>

namespace RecordingTrim {
constexpr double NoPicture = -1; // has video but not one keyframe: nothing in it can be shown
// Waits (up to 10 s) until whoever writes the file has finished it: its header has the length, or it hasn't grown for
// a second. mpv closes a recording on its demuxer thread a moment after stream-record is turned off.
void waitUntilWritten(const QString &file);
// The recording's length in seconds once cut (left whole when it already starts at a keyframe or has no video), 0 if
// it couldn't be read or rewritten, or NoPicture. Slow for a long recording (reads and writes it whole): call it off
// the UI thread.
double toFirstKeyframe(const QString &file);
}
