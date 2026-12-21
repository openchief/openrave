#pragma once

#include <QtGlobal>
#include <cmath>

// How a member follows the host's playback (idea.md §8). Pure functions, unit-tested in tests/drift_test.cpp.
namespace Drift {

// Where the host is now: its position at `at` (ms, our clock), moved on by the time since if it's playing.
inline double target(bool playing, double position, qint64 at, qint64 now, double rate)
{
    return playing ? position + double(now - at) / 1000.0 * rate : position;
}

struct Step {
    bool seek; // jump straight to the target
    double speed; // otherwise play at this multiple of the room's rate until caught up
};

// drift = target - our position, in seconds. Big gaps jump; small ones are played away so nobody sees a skip.
// nudging: we're already playing faster or slower. It starts at 100 ms and stops at 30 ms, so it doesn't flicker on
// and off around one line (a jump lands ~150 ms late while the decoder catches up; this closes that too).
inline Step decide(double drift, bool playing, bool nudging = false)
{
    const double gap = std::abs(drift);
    if (gap > (playing ? 1.0 : 0.04)) // paused, speeding up does nothing: jump to the host's frame (within a frame)
        return {true, 1.0};
    if (playing && gap > (nudging ? 0.03 : 0.1))
        return {false, drift > 0 ? 1.05 : 0.95};
    return {false, 1.0};
}

} // namespace Drift
