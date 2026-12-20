#!/bin/sh
# End-to-end test of camera updates against a test Connect Local with the
# extension (0.3.0 or later), on one machine. No camera needed: the client is
# built for the host twice, as the running and as the new version, and the
# boot script's update functions do the swapping.
#
#   tests/update-e2e.sh URL PIN JAR KEY.pem [CA]
#
# URL, PIN, JAR, CA  as for tests/pcl-e2e.sh
# KEY.pem            a test signing key (make-update.sh keygen); the
#                    extension's update_public_key must be its public half
#
# Walks: pair, upload, fetch and check, stage, swap, trial confirmed; a key
# on the card that does not match (refused, reported); a new version that
# does not reach the server (exit 6, rollback, reported by the old one).
# ok() only echoes and cannot fail, so "test && ok || bad" is an if/else here.
# shellcheck disable=SC2015
set -eu

url=${1:?url}; pin=${2:?pin}; jar=${3:?cookie jar}; keyfile=${4:?signing key}; ca=${5:-}
abs() { printf '%s/%s' "$(cd "$(dirname "$1")" && pwd)" "$(basename "$1")"; }
jar=$(abs "$jar"); keyfile=$(abs "$keyfile"); [ -z "$ca" ] || ca=$(abs "$ca")
here=$(cd "$(dirname "$0")/.." && pwd)
ns=com.github.aux.gilbert-1705.pcl-buddycamlocal
api=$url/api/v1/modules/$ns
work=$(mktemp -d)
card=$work/card
fails=0
ok() { echo "ok   $1"; }
bad() { echo "FAIL $1"; fails=$((fails + 1)); }
page() { curl -s ${ca:+--cacert "$ca"} -b "$jar" -c "$jar" "$@"; }
result() { page "$api/cameras" | python3 -c "import json,sys
for c in json.load(sys.stdin)['cameras']:
    if c['id'] == '$1': print(json.dumps((c.get('update') or {}).get('result') or {}))"; }

echo "work folder: $work"
make -s -C "$here" pcl-host >/dev/null
cd "$here"
build() { # version trial-seconds out
    ${CC:-cc} -O1 -g -std=gnu11 -DBCL_VERSION="\"$1\"" -DUPDATE_TRIAL_S="$2" \
        -I.deps/mbedtls/include -Isrc/third_party -I.deps/jsmn '-DMBEDTLS_CONFIG_FILE="bcl_mbedtls_config.h"' \
        -Isrc -o "$3" tests/pcl_main.c src/pcl.c src/tls.c src/json.c src/config.c src/log.c src/update.c src/clock.c \
        src/update_parse.c build/host/libmbedtls.a -lpthread
}
build 0.2.2 180 "$work/old"
build 0.3.0 8 "$work/new"
[ -x build/camd ] || { echo "make camd first (the package needs the ARM camd)"; exit 2; }

mkdir -p "$card/buddycam/bin" "$card/buddycam/logs"
echo old-camd > "$card/buddycam/bin/camd"
echo 0.2.2 > "$card/buddycam/VERSION"
printf '#!/bin/sh\necho old\n' > "$card/lp_app.sh"
openssl pkey -in "$keyfile" -pubout -out "$card/buddycam/update.pub"
printf 'still_password="card password 12"\npcl_url="%s"\npcl_pin="%s"\n' "$url" "$pin" > "$card/camera.conf"
BCL_UPDATE_KEY=$(cat "$keyfile") scripts/make-update.sh pack 0.3.0 build/camd sdcard/lp_app.sh "$work/pkg.bclup" >/dev/null
sed -n '/# update-begin/,/# update-end/p' sdcard/lp_app.sh > "$work/update.sh"
# shellcheck disable=SC2034,SC1091 # used by the sourced functions
swap() { (CARD=$card HOME_DIR=$card/buddycam; . "$work/update.sh"; "$@"); }

# pair
"$work/old" "$card/camera.conf" "$card/buddycam" 40 > "$work/run1.log" 2>&1 &
p=$!; sleep 4
cam=$(grep -o 'cam_[0-9a-f]\{12\}' "$work/run1.log" | head -1)
code=$(sed -n 's/^overlay: \([0-9]\{6\}\)$/\1/p' "$work/run1.log" | tail -1)
page -o /dev/null -H 'Content-Type: application/json' -d "{\"code\":\"$code\"}" "$api/cameras/$cam/pair"
sleep 12

# a key on the card that does not match: refused, reported
mv "$card/buddycam/update.pub" "$work/update.pub"
openssl genpkey -algorithm EC -pkeyopt ec_paramgen_curve:P-384 2>/dev/null | openssl pkey -pubout -out "$card/buddycam/update.pub"
page -o /dev/null -X PUT -H 'Content-Type: application/octet-stream' --data-binary @"$work/pkg.bclup" "$api/cameras/$cam/update"
wait "$p" || true
grep -q 'signature does not match' "$work/run1.log" && ok "foreign key refused on the camera" || bad "foreign key"
result "$cam" | grep -q '"ok": false' && ok "refusal reported" || bad "refusal not reported"
mv "$work/update.pub" "$card/buddycam/update.pub"

# the real thing
"$work/old" "$card/camera.conf" "$card/buddycam" 40 > "$work/run2.log" 2>&1 &
p=$!; sleep 3
page -o /dev/null -X PUT -H 'Content-Type: application/octet-stream' --data-binary @"$work/pkg.bclup" "$api/cameras/$cam/update"
wait "$p" || true
grep -q '^exit: 5$' "$work/run2.log" && [ -f "$card/buddycam/update/READY" ] && ok "fetched, checked, staged" || bad "staging"
rc=0; swap apply_update || rc=$?
[ $rc = 2 ] && [ "$(cat "$card/buddycam/VERSION")" = 0.3.0 ] && ok "swapped in (with lp_app.sh: restart)" || bad "swap ($rc)"
swap trial_start
"$work/new" "$card/camera.conf" "$card/buddycam" 15 > "$work/run3.log" 2>&1 || true
grep -q 'update to 0.3.0 confirmed' "$work/run3.log" && [ ! -e "$card/buddycam/update/TRIAL" ] && ok "trial confirmed" || bad "trial"
result "$cam" | grep -q '"ok": true' && ok "success reported" || bad "success not reported"

# a new version that does not reach the server: exit 6, rollback, reported
printf '0.3.0 1 0\n' > "$card/buddycam/update/TRIAL"
cp "$card/buddycam/bin/camd" "$card/buddycam/bin/camd.prev.keep"
echo old-camd > "$card/buddycam/bin/camd.prev"; echo 0.2.2 > "$card/buddycam/VERSION.prev"
sed 's#^pcl_url=.*#pcl_url="https://192.0.2.1:9"#' "$card/camera.conf" > "$work/unreachable.conf"
"$work/new" "$work/unreachable.conf" "$card/buddycam" 30 > "$work/run4.log" 2>&1 || true
grep -q '^exit: 6$' "$work/run4.log" && ok "trial ran out" || bad "trial did not run out"
swap rollback "camd did not reach Connect Local in time" || true
[ "$(cat "$card/buddycam/bin/camd")" = old-camd ] && ok "rolled back" || bad "rollback"
"$work/old" "$card/camera.conf" "$card/buddycam" 15 > "$work/run5.log" 2>&1 || true
result "$cam" | grep -q 'did not reach Connect Local' && [ ! -e "$card/buddycam/update/FAILED" ] && ok "rollback reported" || bad "rollback not reported"

page -o /dev/null -X DELETE "$api/cameras/$cam/pair"; page -o /dev/null -X DELETE "$api/cameras/$cam"
echo "$fails failed"
[ "$fails" -eq 0 ]
