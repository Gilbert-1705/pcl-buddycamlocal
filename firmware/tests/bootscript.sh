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

echo "$fails failed"
[ $fails -eq 0 ]
