// Checks Drift::target/decide, the rule members follow the host's playback with. Run with ctest.
#include "Drift.h"

#include <cstdio>

static int failures = 0;

static void expect(bool ok, const char *what)
{
    if (ok)
        return;
    ++failures;
    std::printf("FAIL %s\n", what);
}

static bool near(double a, double b) { return std::abs(a - b) < 1e-9; }

int main()
{
    expect(near(Drift::target(true, 10, 1000, 3000, 1), 12), "playing: moves on with time");
    expect(near(Drift::target(true, 10, 1000, 3000, 2), 14), "playing: at the room's rate");
    expect(near(Drift::target(false, 10, 1000, 3000, 1), 10), "paused: stays put");

    const auto jumpAhead = Drift::decide(1.5, true);
    expect(jumpAhead.seek, "1.5 s behind while playing: seek");
    const auto catchUp = Drift::decide(0.5, true);
    expect(!catchUp.seek && near(catchUp.speed, 1.05), "0.5 s behind: speed up");
    const auto slowDown = Drift::decide(-0.5, true);
    expect(!slowDown.seek && near(slowDown.speed, 0.95), "0.5 s ahead: slow down");
    const auto inSync = Drift::decide(0.08, true);
    expect(!inSync.seek && near(inSync.speed, 1), "80 ms: leave it");
    expect(near(Drift::decide(0.08, true, true).speed, 1.05), "80 ms while already catching up: keep going");
    expect(near(Drift::decide(0.02, true, true).speed, 1), "20 ms: caught up, stop");
    expect(Drift::decide(0.5, false).seek, "paused and 0.5 s off: seek, speed can't fix it");
    expect(Drift::decide(0.07, false).seek, "paused and 70 ms off: seek to the host's frame");
    expect(!Drift::decide(0.02, false).seek, "paused and 20 ms off (under a frame): leave it");

    if (failures == 0)
        std::printf("PASS\n");
    return failures == 0 ? 0 : 1;
}
