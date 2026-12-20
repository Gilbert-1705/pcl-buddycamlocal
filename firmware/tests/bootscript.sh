#!/bin/sh
# Tests the setting reader and the value checks of sdcard/lp_app.sh.
set -u
here=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
sed -n '/# helpers-begin/,/# helpers-end/p' "$here/../sdcard/lp_app.sh" > "$tmp/helpers.sh"
CONF=$tmp/camera.conf
# shellcheck disable=SC1091
. "$tmp/helpers.sh"
fails=0
check() { # description command...
    what=$1; shift
    if "$@"; then echo "ok   $what"; else echo "FAIL $what"; fails=$((fails + 1)); fi
}
not() { ! "$@"; }

printf '%s\r\n' 'hostname=first' '  hostname = "cam-2"' "wifi_ssid='My Net \$(reboot)'" \
    'wifi_psk="pass word;rm -rf /"' 'timezone=CET-1CEST,M3.5.0,M10.5.0/3' > "$CONF"
check "last value wins, quotes and CR removed" [ "$(setting hostname)" = cam-2 ]
# shellcheck disable=SC2016
check "value is text, not executed" [ "$(setting wifi_ssid)" = 'My Net $(reboot)' ]
check "passphrase kept as is" [ "$(setting wifi_psk)" = 'pass word;rm -rf /' ]
check "missing key is empty" [ -z "$(setting ntp_server)" ]

check "hostname ok" is_hostname cam-2
check "hostname with space" not is_hostname 'Camera One'
check "hostname upper case" not is_hostname Cam
check "hostname leading dash" not is_hostname -cam
check "ipv4 ok" is_ipv4 192.0.2.10
check "ipv4 too big" not is_ipv4 192.0.2.300
check "ipv4 three parts" not is_ipv4 192.0.2
check "ipv4 glob" not is_ipv4 '1.*.2.3'
check "server name ok" is_server_name ntp.example.org
check "server name injection" not is_server_name 'x;reboot'
check "timezone ok" is_timezone "$(setting timezone)"
check "timezone injection" not is_timezone 'UTC0;reboot'

# A file from the Connect Local page (CI passes one): the boot script must
# read the same values the page wrote.
if [ $# -ge 1 ]; then
    CONF=$1
    check "generated: host name" is_hostname "$(setting hostname)"
    check "generated: time zone" is_timezone "$(setting timezone)"
    check "generated: Wi-Fi name read back" [ -n "$(setting wifi_ssid)" ]
    psk=$(setting wifi_psk)
    check "generated: passphrase length" [ ${#psk} -ge 8 ]
fi

# ------------------------------------------------------------------ updates
CARD=$tmp/card
rolled=
HOME_DIR=$CARD/buddycam
mkdir -p "$HOME_DIR/bin"
sed -n '/# update-begin/,/# update-end/p' "$here/../sdcard/lp_app.sh" > "$tmp/update.sh"
# shellcheck disable=SC1091
. "$tmp/update.sh"
fresh() {
    rm -rf "$HOME_DIR" && mkdir -p "$HOME_DIR/bin" "$UPD"
    echo old-camd > "$HOME_DIR/bin/camd"; echo 0.2.2 > "$HOME_DIR/VERSION"
    printf '#!/bin/sh\necho old\n' > "$CARD/lp_app.sh"
}
stage() { # with-script
    echo new-camd > "$UPD/camd"; echo 0.3.0 > "$UPD/VERSION"; echo 0.3.0 > "$UPD/READY"
    [ "$1" = yes ] && printf '#!/bin/sh\necho new\n' > "$UPD/lp_app.sh"
    return 0
}

fresh; stage no; apply_update; rc=$?
[ $rc = 0 ] && [ "$(cat "$HOME_DIR/bin/camd")" = new-camd ]; r=$?; check "update: camd swapped" [ $r = 0 ]
check "update: old camd kept" [ "$(cat "$HOME_DIR/bin/camd.prev")" = old-camd ]
check "update: VERSION swapped" [ "$(cat "$HOME_DIR/VERSION")" = 0.3.0 ]
check "update: on trial" [ "$(cat "$UPD/TRIAL")" = "0.3.0 0 0" ]
check "update: READY gone" [ ! -e "$UPD/READY" ]
check "update: lp_app.sh untouched" grep -q old "$CARD/lp_app.sh"

check "trial: first starts" trial_start
check "trial: second" trial_start
check "trial: third" trial_start
trial_start; rc=$?
[ $rc = 1 ] && [ "$rolled" = 0 ]; r=$?; check "trial: fourth start rolls back" [ $r = 0 ]
check "rollback: old camd" [ "$(cat "$HOME_DIR/bin/camd")" = old-camd ]
check "rollback: old VERSION" [ "$(cat "$HOME_DIR/VERSION")" = 0.2.2 ]
check "rollback: FAILED for camd to report" grep -q '^0.3.0 camd 0.3.0 did not keep running' "$UPD/FAILED"
check "rollback: TRIAL gone" [ ! -e "$UPD/TRIAL" ]

fresh; stage yes; apply_update; rc=$?
[ $rc = 2 ] && grep -q new "$CARD/lp_app.sh"; r=$?; check "update with script: restart the camera" [ $r = 0 ]
check "update with script: old script kept" grep -q old "$HOME_DIR/lp_app.sh.prev"
rollback "camd did not reach Connect Local in time"; rc=$?
[ $rc = 2 ] && grep -q old "$CARD/lp_app.sh"; r=$?; check "rollback with script: old script back, restart" [ $r = 0 ]

fresh; stage yes; printf '#!/bin/sh\nif then fi (\n' > "$UPD/lp_app.sh"; apply_update; rc=$?
[ $rc = 1 ] && [ "$(cat "$HOME_DIR/bin/camd")" = old-camd ] && grep -q old "$CARD/lp_app.sh"; r=$?; check "broken script: nothing applied" [ $r = 0 ]
check "broken script: reported" grep -q 'does not parse' "$UPD/FAILED"
[ ! -e "$UPD/camd" ] && [ ! -e "$UPD/READY" ]; r=$?; check "broken script: staged files gone" [ $r = 0 ]

fresh; echo 0.3.0 > "$UPD/READY"; apply_update; rc=$?
[ $rc = 1 ] && [ ! -e "$UPD/READY" ] && [ "$(cat "$HOME_DIR/bin/camd")" = old-camd ]; r=$?; check "READY without camd: nothing" [ $r = 0 ]
fresh; stage no; echo '0.3.0;reboot' > "$UPD/READY"; apply_update
check "odd version text is not kept" grep -q '^unknown 0 0$' "$UPD/TRIAL"
fresh; check "no trial: nothing to count" trial_start

echo "$fails failed"
[ $fails -eq 0 ]
