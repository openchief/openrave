#!/bin/sh
# Two real app instances watch together over the public DHT, driven by the dev hooks (src/DevHooks.h): the host
# plays, pauses, seeks and changes speed, and the guest (no control in this room) pauses on its own for a while, then
# catches up; afterwards the guest's position is compared with the host's.
# Needs a dev build (cmake -B build-dev -DOPENRAVE_DEV_OVERRIDES=ON) and ffmpeg. About 2 minutes. Windows will open.
#   tests/watch_party.sh [build-dev]
set -eu
BUILD=${1:-build-dev}
APP=$BUILD/openrave.app/Contents/MacOS/openrave
[ -x "$APP" ] || APP=$BUILD/openrave
DIR=$(mktemp -d)
GP=
trap 'kill $GP 2>/dev/null || true; [ -n "${KEEP:-}" ] && echo "logs in $DIR" || rm -rf "$DIR"' EXIT

ffmpeg -loglevel error -f lavfi -i testsrc2=size=640x360:rate=30 -f lavfi -i sine=frequency=440 -t 240 \
    -c:v libx264 -preset ultrafast -pix_fmt yuv420p -c:a aac "$DIR/film.mp4"

OPENRAVE_HOME=$DIR/h OPENRAVE_CREATE=$DIR/code OPENRAVE_OPEN=$DIR/film.mp4 OPENRAVE_TRACE=1 \
    OPENRAVE_SCRIPT="3:play,20:pause,25:seek=120,30:play,45:rate=1.5,65:rate=1,80:quit" "$APP" 2> "$DIR/host.log" &
HP=$!
# The guest's clock starts at its first peer too, about 3 s before the host's "play": these land at about 50 s and 54 s.
OPENRAVE_HOME=$DIR/g OPENRAVE_JOIN=$DIR/code OPENRAVE_OPEN=$DIR/film.mp4 OPENRAVE_TRACE=1 \
    OPENRAVE_SCRIPT="53:pause,57:play" "$APP" 2> "$DIR/guest.log" &
GP=$!
wait $HP

python3 - "$DIR" <<'EOF'
import bisect, statistics, sys
d = sys.argv[1]
def load(f):
    trace, steps = [], []
    for line in open(f):
        p = line.split()
        if p and p[0] == 'trace': trace.append((int(p[1]), float(p[2])))
        elif p and p[0] == 'step': steps.append(int(p[1]))
    return trace, steps
host, steps = load(d + '/host.log')
guest, gsteps = load(d + '/guest.log')
assert len(gsteps) == 2, "the guest's own pause and play did not run"
assert len(steps) == 7, 'the host script did not run: did the guest ever join?'
times = [t for t, _ in host]
def host_at(t):
    i = bisect.bisect_left(times, t)
    if i == 0 or i >= len(host): return None
    (a, pa), (b, pb) = host[i - 1], host[i]
    return pa + (pb - pa) * (t - a) / (b - a)
t0 = steps[0]
gp, gr = ((t - t0) / 1000 for t in gsteps) # when the guest paused and resumed, on the host's timeline
gaps = [((t - t0) / 1000, abs(h - p) * 1000) for t, p in guest if (h := host_at(t)) is not None]
ok = True
# Each phase, from 3 s after its step (time to settle) to the next step. Limits: idea.md §8 aims for 150 ms.
for name, a, b, limit in [('playing', 3, 16.5, 150), ('paused', 19.5, 21.5, 50), ('paused after seek', 24.5, 26.5, 50),
                          ('playing after seek', 29.5, 41.5, 150), ('1.5x', 44.5, 49.5, 150),
                          ('guest paused alone', gp + 1, gr, -500), ('guest caught up', gr + 6, 61.5, 150),
                          ('back to 1x', 64.5, 76.5, 150)]:
    v = [g for s, g in gaps if a <= s < b]
    worst = max(v) if v else float('inf')
    # After its own pause the guest jumps back to the room ~350 ms late (decoding from a keyframe) and plays that away at
# 5% faster, so it gets 6 s. A negative limit means the gap must be at least that big: the guest really stopped while the room played on.
    ok &= worst <= limit if limit > 0 else bool(v) and min(v) >= -limit
    print('%-20s median %4.0f ms  worst %4.0f ms  (limit %d)' % (name, statistics.median(v) if v else -1, worst, limit))
print('PASS' if ok else 'FAIL')
sys.exit(0 if ok else 1)
EOF
