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
inline Step decide(double drift, bool playing)
{
    const double gap = std::abs(drift);
    if (gap > (playing ? 1.0 : 0.04)) // paused, speeding up does nothing: jump to the host's frame (within a frame)
        return {true, 1.0};
    if (playing && gap > 0.15)
        return {false, drift > 0 ? 1.05 : 0.95};
    return {false, 1.0};
}

} // namespace Drift
