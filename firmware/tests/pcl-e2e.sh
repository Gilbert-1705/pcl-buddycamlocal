#!/bin/sh
# ok() only echoes and cannot fail, so "test && ok || bad" is an if/else here.
# shellcheck disable=SC2015
# End-to-end test of camd's Connect Local client against a real Connect
# Local with the extension installed, on one machine. No camera needed:
# build/pcl_main (make pcl-host) is the client with a stub camera.
#
#   tests/pcl-e2e.sh URL PIN JAR [CA]
#
# URL    https://host:port of a test Connect Local (never a production one)
# PIN    SHA-256 of its certificate (64 hex)
# JAR    a curl cookie jar with a logged-in session of the same server
# CA     the server's CA certificate for curl, if the system does not trust it
#
# Walks: pairing (wrong and right code), status, settings with a password,
# restart with remote.conf, logs, restart of the camera, unpairing with a
# new key, a wrong pin, and that the device routes need no token. Leaves its card folder in a
# temporary directory and prints where.
set -eu

url=${1:?url}; pin=${2:?pin}; jar=${3:?cookie jar}; ca=${4:-}
here=$(cd "$(dirname "$0")/.." && pwd)
bin=$here/build/pcl_main
[ -x "$bin" ] || { echo "run make pcl-host first" >&2; exit 2; }
ns=com.github.aux.gilbert-1705.pcl-buddycamlocal
api=$url/api/v1/modules/$ns
work=$(mktemp -d)
card=$work/buddycam
mkdir -p "$card/logs"
echo "boot log line" > "$card/logs/boot.log"
printf 'camd log line\nwith "quotes" and \\ a backslash\n' > "$card/logs/camd.log"
umask 077
cat > "$work/camera.conf" <<CONF
still_password="card password 12"
pcl_url="$url"
pcl_pin="$pin"
CONF

fails=0
ok() { echo "ok   $1"; }
bad() { echo "FAIL $1"; fails=$((fails + 1)); }
page() { curl -s ${ca:+--cacert "$ca"} -b "$jar" -c "$jar" "$@"; }
camera_json() { page "$api/cameras" | python3 -c "import json,sys
cams=[c for c in json.load(sys.stdin)['cameras'] if c['id']=='$1']
print(json.dumps(cams[0]) if cams else '{}')"; }
field() { python3 -c "import json,sys;d=json.loads(sys.argv[1])
for k in sys.argv[2].split('.'): d=(d or {}).get(k)
print(d)" "$1" "$2"; }

echo "card folder: $work"

# 1 pairing
"$bin" "$work/camera.conf" "$card" 40 > "$work/run1.log" 2>&1 &
p=$!; sleep 4
cam=$(grep -o 'cam_[0-9a-f]\{12\}' "$work/run1.log" | head -1)
code=$(sed -n 's/^overlay: \([0-9]\{6\}\)$/\1/p' "$work/run1.log" | tail -1)
[ -n "$cam" ] && [ -n "$code" ] && ok "camera $cam asks to be paired" || bad "no pairing request"
[ "$(page -o /dev/null -w '%{http_code}' -H 'Content-Type: application/json' -d '{"code":"000000"}' "$api/cameras/$cam/pair")" = 400 ] &&
	ok "wrong code refused" || bad "wrong code"
[ "$(page -o /dev/null -w '%{http_code}' -H 'Content-Type: application/json' -d "{\"code\":\"$code\"}" "$api/cameras/$cam/pair")" = 200 ] &&
	ok "paired" || bad "pairing"
sleep 22
c=$(camera_json "$cam")
[ "$(field "$c" live.online)" = True ] && [ "$(field "$c" live.pictures)" = 42 ] && ok "status reported" || bad "status: $c"

# 2 settings
page -o /dev/null -X PUT -H 'Content-Type: application/json' \
	-d '{"still_quality":85,"flip":2,"rtsp":1,"rtsp_fps":10,"rtsp_kbps":1500,"still_password":"page password 34"}' "$api/cameras/$cam/settings"
wait "$p" || true
grep -q '^exit: 3$' "$work/run1.log" && ok "settings make camd restart" || bad "no restart for settings"
grep -q '^still_quality=85$' "$card/remote.conf" && grep -q '^settings_rev=1$' "$card/remote.conf" &&
	ok "remote.conf written" || bad "remote.conf"
[ "$(grep -c -e '^rtsp=1$' -e '^rtsp_fps=10$' -e '^rtsp_kbps=1500$' "$card/remote.conf")" = 3 ] &&
	ok "video settings arrived" || bad "video settings"

# 3 restarted with remote.conf, logs, restart of the camera
"$bin" "$work/camera.conf" "$card" 60 > "$work/run2.log" 2>&1 &
p=$!; sleep 13
grep -q '^still_quality=85 ' "$work/run2.log" && ok "remote.conf in use after restart" || bad "remote.conf not used"
c=$(camera_json "$cam")
[ "$(field "$c" password_pending)" = False ] && [ "$(field "$c" password_set_at)" != None ] &&
	ok "module forgot the password once applied" || bad "password still pending"
page -o /dev/null -X POST "$api/cameras/$cam/log"; sleep 12
c=$(camera_json "$cam")
field "$c" log.camd | grep -q 'quotes' && ok "logs fetched" || bad "logs"
page -o /dev/null -H 'Content-Type: application/json' -d '{"what":"camera"}' "$api/cameras/$cam/restart"
wait "$p" || true
grep -q '^exit: 4$' "$work/run2.log" && ok "restart of the camera" || bad "restart of the camera"

# 4 unpairing: a new key and a new code
key1=$(grep '^key=' "$card/pcl-id")
page -o /dev/null -X DELETE "$api/cameras/$cam/pair"
"$bin" "$work/camera.conf" "$card" 14 > "$work/run3.log" 2>&1 || true
[ "$key1" != "$(grep '^key=' "$card/pcl-id")" ] && grep -q '^overlay: [0-9]\{6\}$' "$work/run3.log" &&
	ok "unpaired camera makes a new key and shows a code" || bad "unpairing"

# 5 refusals
sed "s/^pcl_pin=.*/pcl_pin=\"$(printf 'ab%.0s' $(seq 32))\"/" "$work/camera.conf" > "$work/wrong-pin.conf"
"$bin" "$work/wrong-pin.conf" "$card" 4 > "$work/run4.log" 2>&1 || true
grep -q "does not match pcl_pin; it has $pin" "$work/run4.log" && ok "wrong pin refused, fingerprint logged" || bad "wrong pin"
grep -q 'pcl_token' "$work"/run*.log && bad "token mentioned" || ok "no token used"
page -o /dev/null -X DELETE "$api/cameras/$cam" || true
echo "$fails failed"
[ "$fails" -eq 0 ]
