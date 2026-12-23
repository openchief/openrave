#!/bin/sh
# Two real app instances watch together over the public DHT, driven by the dev hooks (src/app/DevHooks.h); afterwards the
# guest's position is compared with the host's, phase by phase. Needs a dev build
# with rooms, and web videos for video/request (cmake -B build-dev -DOPENRAVE_DEV_OVERRIDES=ON -DOPENRAVE_ROOMS=ON
# -DOPENRAVE_WEB_VIDEO=ON) and ffmpeg. Windows will open. KEEP=1 keeps the logs.
#   tests/watch_party.sh [host|free] [build-dev]
#   host (default, ~2 min): the host plays, pauses, seeks and changes speed; the guest (no control) pauses on its own
#                          for a while, then catches up
#   free (~1 min):          free play: the guest plays and seeks on its own, syncs to the host once, then plays on
#                          while the host pauses
#   video (~1 min):         the host opens a web video link; the guest opens nothing and must follow it: play, pause,
#                          seek, play; then the host drops to 360p, which must not disturb the room
#   (video and request stream the test film as HLS from a local server through tests/fake_resolve.mjs, so they never
#   ask the video site, which turns away bursts of requests; LIVE=1 VIDEO=<link or id> asks it for real)
#   request (~1 min):       media 'all': the guest asks for the video (VIDEO) and the host, who opened nothing, plays it
#                          for both
set -eu
MODE=${1:-host}
BUILD=${2:-build-dev}
APP=$BUILD/openrave.app/Contents/MacOS/openrave
[ -x "$APP" ] || APP=$BUILD/openrave
DIR=$(mktemp -d)
GP=
SP=
trap 'kill $GP $SP 2>/dev/null || true; [ -n "${KEEP:-}" ] && echo "logs in $DIR" || rm -rf "$DIR"' EXIT

# Steps are seconds after each side's first peer; the guest's clock starts ~3 s before the host's "play".
case $MODE in
host) MEDIA=host; HOST="3:play,20:pause,25:seek=120,30:play,45:rate=1.5,65:rate=1,80:quit"; GUEST="51:pause,55:play" ;;
free) MEDIA=free; HOST="3:play,35:pause,55:quit"; GUEST="8:play,12:seek=100,20:sync" ;;
video) MEDIA=host; HOST="3:play,25:pause,30:seek=100,35:play,45:quality=360,60:quit"; GUEST="" ;;
request) MEDIA=all; HOST="8:play,25:pause,30:seek=100,35:play,50:quit"; GUEST="1:video=${VIDEO:-d9MyW72ELq0}" ;;
*) echo "usage: $0 [host|free|video|request] [build-dir]"; exit 2 ;;
esac

ffmpeg -loglevel error -f lavfi -i testsrc2=size=1280x720:rate=30 -f lavfi -i sine=frequency=440 -t 240 \
    -c:v libx264 -preset ultrafast -pix_fmt yuv420p -c:a aac "$DIR/film.mp4"
FAKE=OPENRAVE_UNUSED=
if [ "$MODE" = video ] || [ "$MODE" = request ]; then
    if [ -z "${LIVE:-}" ]; then # the film as a web video: two HLS qualities on a local server
        mkdir "$DIR/hls"
        for h in 720 360; do
            ffmpeg -loglevel error -i "$DIR/film.mp4" -vf scale=-2:$h -c:v libx264 -preset ultrafast -g 60 -c:a aac \
                -f hls -hls_time 4 -hls_playlist_type vod "$DIR/hls/$h.m3u8"
        done
        PORT=$((20000 + $$ % 10000))
        python3 -m http.server "$PORT" --bind 127.0.0.1 --directory "$DIR/hls" >/dev/null 2>&1 &
        SP=$!
        export FAKE_STREAMS="http://127.0.0.1:$PORT"
        FAKE="OPENRAVE_RESOLVER=$(cd "$(dirname "$0")" && pwd)/fake_resolve.mjs"
    fi
    [ "$MODE" = video ] && HOST_OPEN="OPENRAVE_OPEN_VIDEO=${VIDEO:-d9MyW72ELq0}" || HOST_OPEN="OPENRAVE_UNUSED="
    GUEST_OPEN="OPENRAVE_UNUSED=" # the guest opens nothing (in request mode it asks for the video)
else
    HOST_OPEN="OPENRAVE_OPEN=$DIR/film.mp4"; GUEST_OPEN=$HOST_OPEN
fi

# Web videos are off until turned on in Settings: on for both, as a user who wants them would have it.
mkdir -p "$DIR/h" "$DIR/g"
printf '[General]\nwebVideo=true\n' | tee "$DIR/h/config.ini" > "$DIR/g/config.ini"

env OPENRAVE_HOME=$DIR/h OPENRAVE_CREATE=$DIR/code OPENRAVE_MEDIA=$MEDIA "$HOST_OPEN" "$FAKE" OPENRAVE_TRACE=1 \
    OPENRAVE_SCRIPT="$HOST" "$APP" 2> "$DIR/host.log" &
HP=$!
env OPENRAVE_HOME=$DIR/g OPENRAVE_JOIN=$DIR/code "$GUEST_OPEN" "$FAKE" OPENRAVE_TRACE=1 \
    OPENRAVE_SCRIPT="$GUEST" "$APP" 2> "$DIR/guest.log" &
GP=$!
wait $HP

python3 - "$DIR" "$MODE" "$HOST" "$GUEST" <<'EOF'
import bisect, statistics, sys
d, mode, host_script, guest_script = sys.argv[1:]
def load(f):
    trace, steps = [], []
    for line in open(f):
        p = line.split()
        if p and p[0] == 'trace': trace.append((int(p[1]), float(p[2])))
        elif p and p[0] == 'step': steps.append(int(p[1]))
    return trace, steps
host, hsteps = load(d + '/host.log')
guest, gsteps = load(d + '/guest.log')
assert len(hsteps) == len(host_script.split(',')), 'the host script did not run: did the guest ever join?'
assert len(gsteps) == len(guest_script.split(',') if guest_script else []), 'the guest script did not run'
t0 = hsteps[0] # the host's first "play"; everything below is seconds from it
H = [(t - t0) / 1000 for t in hsteps]
G = [(t - t0) / 1000 for t in gsteps]
times = [t for t, _ in host]
def host_at(t):
    i = bisect.bisect_left(times, t)
    if i == 0 or i >= len(host): return None
    (a, pa), (b, pb) = host[i - 1], host[i]
    return pa + (pb - pa) * (t - a) / (b - a)
gaps = [((t - t0) / 1000, abs(h - p) * 1000) for t, p in guest if (h := host_at(t)) is not None]

# (name, from, to, limit ms). Each phase starts a few seconds after its step, to settle; idea.md §8 aims for 150 ms.
# After a jump while playing, the guest lands ~350 ms late (decoding from a keyframe) and plays that away at 5% faster,
# so those phases start 6 s on. A negative limit means the gap must be at least that big (the two really differ).
phases = {
    'host': lambda: [('playing', 3, H[1], 150), ('paused', H[1] + 3, H[2], 50), ('paused after seek', H[2] + 3, H[3], 50),
             ('playing after seek', H[3] + 3, H[4], 150), ('1.5x', H[4] + 3, G[0], 150),
             ('guest paused alone', G[0] + 1, G[1], -500), ('guest caught up', G[1] + 6, H[5], 150),
             ('back to 1x', H[5] + 3, H[6], 150)],
    # The guest looks the video up and opens it once the host's state arrives (~3 s); the room holds play meanwhile.
    # Paused phases end 0.5 s early: the host's position is interpolated between samples, which straddle its next jump.
    'video': lambda: [('playing', 8, H[1], 150), ('paused', H[1] + 3, H[2] - 0.5, 50), ('paused after seek', H[2] + 3, H[3] - 0.5, 50),
             ('playing after seek', H[3] + 6, H[4], 150), ('after the host changed quality', H[4] + 4, H[5], 150)],
    # Same phases; the guest's request at 1 s goes to the host and comes back as the room's video before "play" at 8 s.
    # A paused stream resumes ~0.6 s late on the guest, played away at 5% faster: measured from 13 s on.
    'request': lambda: [('playing', 13, H[1], 150), ('paused', H[1] + 3, H[2] - 0.5, 50), ('paused after seek', H[2] + 3, H[3] - 0.5, 50),
             ('playing after seek', H[3] + 6, H[4], 150)],
    'free': lambda: [('guest on its own', G[1] + 2, G[2], -5000), ('synced to host', G[2] + 6, H[1], 150),
             ('host paused, guest plays on', H[1] + 3, H[2] - 1, -2000)],
}[mode]()
ok = True
for name, a, b, limit in phases:
    v = [g for s, g in gaps if a <= s < b]
    passed = bool(v) and (max(v) <= limit if limit > 0 else min(v) >= -limit)
    ok &= passed
    print('%-28s median %6.0f ms  min %6.0f  max %6.0f  (%s %d)  %s' % (
        name, statistics.median(v) if v else -1, min(v, default=-1), max(v, default=-1),
        'max' if limit > 0 else 'min', abs(limit), 'ok' if passed else 'FAIL'))
print('PASS' if ok else 'FAIL')
sys.exit(0 if ok else 1)
EOF
