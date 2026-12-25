#!/bin/sh
# End-to-end test of the RTSP server on the host with real players' code
# (ffmpeg) and with raw requests. Needs ffmpeg with libx264 and python3.
set -u
bin=${1:?usage: rtsp.sh <rtsp_main binary>}
port=18554
host=127.0.0.1:$port
url=rtsp://camera:test-password-123@$host/video
fails=0
tmp=$(mktemp -d)

ok() { echo "ok   $1"; }
bad() { echo "FAIL $1"; fails=$((fails + 1)); }

if ! command -v ffmpeg >/dev/null || ! ffmpeg -hide_banner -encoders 2>/dev/null | grep -q libx264; then
    if [ -n "${CI:-}" ]; then echo "FAIL ffmpeg with libx264 is missing"; exit 1; fi
    echo "skip rtsp.sh: no ffmpeg with libx264"
    exit 0
fi
ffmpeg -v error -f lavfi -i testsrc2=size=1280x720:rate=30 -t 10 -c:v libx264 -preset ultrafast -profile:v baseline \
    -b:v 3M -g 60 -x264-params aud=1:repeat-headers=1 -pix_fmt yuv420p -f h264 "$tmp/video.h264" || exit 1

"$bin" $port "$tmp/video.h264" >"$tmp/out" 2>&1 &
pid=$!
trap 'kill $pid 2>/dev/null; rm -rf "$tmp"' EXIT
sleep 0.5

# play <transport> <frames> <url>: decode, any stream error counts
play() {
    timeout 30 ffmpeg -v warning -xerror -err_detect explode -rtsp_transport "$1" -i "$3" -frames:v "$2" -an -f null - \
        >"$tmp/play" 2>&1
}

if grep -q "encoder on" "$tmp/out"; then bad "encoder runs without a viewer"; else ok "encoder off without a viewer"; fi
if play tcp 150 "$url"; then ok "150 frames over TCP"; else bad "TCP: $(head -3 "$tmp/play")"; fi
if [ -s "$tmp/play" ]; then bad "ffmpeg complained: $(head -3 "$tmp/play")"; else ok "no warnings"; fi
size=$(timeout 20 ffprobe -v error -rtsp_transport tcp -show_entries stream=codec_name,width,height -of csv=p=0 "$url")
if [ "$size" = "h264,1280,720" ]; then ok "ffprobe: $size"; else bad "ffprobe: $size"; fi
if timeout 30 ffmpeg -v error -i "$url" -frames:v 30 -f null - 2>/dev/null; then ok "a player that asks for UDP first"; else
    bad "a player that asks for UDP first"; fi
if play tcp 5 "rtsp://camera:wrong-password-1@$host/video"; then bad "wrong password plays"; else ok "wrong password"; fi
if play tcp 5 "rtsp://$host/video"; then bad "plays without a password"; else ok "no password"; fi
if play tcp 5 "rtsp://camera:test-password-123@$host/other"; then bad "other path plays"; else ok "other path"; fi

python3 -I "$(dirname "$0")/rtsp_raw.py" $port || fails=$((fails + 1))
if grep -q "a viewer left after [0-9]* s (ended by the player)" "$tmp/out" &&
    grep -q "(connection closed by the player)" "$tmp/out"; then ok "the log says why a viewer left"; else
    bad "no reason in the log: $(grep "viewer left" "$tmp/out" | head -2)"; fi

sleep 6
if tail -1 "$tmp/out" | grep -q "encoder off"; then ok "encoder off again after the last viewer"; else
    bad "encoder still on: $(tail -1 "$tmp/out")"; fi
kill -TERM $pid
wait $pid
rc=$?
if [ $rc -eq 0 ]; then ok "clean exit"; else bad "exit $rc"; fi
if grep -E "ERROR: |runtime error" "$tmp/out"; then bad "sanitizer"; else ok "sanitizers quiet"; fi
trap 'rm -rf "$tmp"' EXIT

echo "$fails failed"
[ $fails -eq 0 ]
