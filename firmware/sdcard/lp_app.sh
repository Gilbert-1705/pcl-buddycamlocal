#!/bin/sh
# pcl-buddycamlocal boot script for the Buddy3D camera.
#
# The camera's start script runs /mnt/sdcard/lp_app.sh (from a copy in /tmp)
# in place of the stock camera app when the file is on the SD card. This
# script joins Wi-Fi, sets the clock and keeps camd running. It changes
# nothing in the camera's flash: without the card the camera starts as it
# came from the factory.
#
# Settings come from camera.conf on the card. The file is read line by line
# and every value is checked; it is never executed as shell code.

CARD=/mnt/sdcard
HOME_DIR=$CARD/buddycam
CONF=$CARD/camera.conf
RUN=/tmp/buddycam
LOGS=$HOME_DIR/logs
BOOT_LOG=$LOGS/boot.log
CAMD_LOG=$LOGS/camd.log

mkdir -p "$RUN" "$LOGS"
for n in 2 1; do [ -f "$BOOT_LOG.$((n - 1))" ] && mv -f "$BOOT_LOG.$((n - 1))" "$BOOT_LOG.$n"; done
[ -f "$BOOT_LOG" ] && mv -f "$BOOT_LOG" "$BOOT_LOG.0"
exec >"$BOOT_LOG" 2>&1

say() { echo "$(date '+%Y-%m-%d %H:%M:%S') $*"; }

# ---------------------------------------------------------------- settings ---
# helpers-begin (tests/bootscript.sh runs these)

# value of KEY in camera.conf (last one wins), surrounding quotes removed
setting() {
    [ -f "$CONF" ] || return 0
    tr -d '\r' < "$CONF" | sed -n "s/^[[:space:]]*$1[[:space:]]*=[[:space:]]*//p" | tail -n 1 |
        sed 's/[[:space:]]*$//; s/^"\(.*\)"$/\1/; s/^'"'"'\(.*\)'"'"'$/\1/'
}

is_hostname() {
    case $1 in ''|-*|*-|*[!a-z0-9-]*) return 1 ;; esac
    [ ${#1} -le 63 ]
}
is_ipv4() {
    case $1 in *[!0-9.]*|.*|*.|*..*) return 1 ;; esac
    rest=$1; parts=0
    while [ -n "$rest" ]; do
        part=${rest%%.*}
        if [ "$part" = "$rest" ]; then rest=; else rest=${rest#*.}; fi
        [ ${#part} -le 3 ] && [ "$part" -le 255 ] || return 1
        parts=$((parts + 1))
    done
    [ $parts -eq 4 ]
}
is_server_name() {
    case $1 in ''|-*|*[!A-Za-z0-9.-]*) return 1 ;; esac
    [ ${#1} -le 253 ]
}
is_timezone() {
    case $1 in ''|*[!A-Za-z0-9,.:+/\<\>-]*) return 1 ;; esac
    [ ${#1} -le 64 ]
}

# helpers-end

[ -f "$CONF" ] || say "ERROR: $CONF missing; copy camera.conf.example and fill it in"

hostname=$(setting hostname)
is_hostname "$hostname" || { [ -n "$hostname" ] && say "hostname: '$hostname' not allowed (a-z, 0-9, -)"; hostname=buddycam; }
timezone=$(setting timezone)
is_timezone "$timezone" || timezone=UTC0
ntp_server=$(setting ntp_server)
ip_mode=$(setting ip_mode)
lan_only=$(setting lan_only)

export TZ="$timezone"
say "pcl-buddycamlocal $(cat "$HOME_DIR/VERSION" 2>/dev/null) starting"

# FAT has no execute bits: run the binaries from RAM
mkdir -p "$RUN/bin"
if ! cp "$HOME_DIR/bin/camd" "$RUN/bin/camd"; then say "ERROR: camd missing on the card"; fi
chmod 755 "$RUN/bin/camd" 2>/dev/null

hostname "$hostname"

# ----------------------------------------------------------------- network ---

# The stock start script also launches its own network helper and DHCP
# client a moment after us; stop them for the first half minute.
killall wpa_supplicant ntpd 2>/dev/null
(
    i=0
    while [ $i -lt 30 ]; do
        # this busybox has no pgrep
        # shellcheck disable=SC2009
        for p in $(ps | grep '[e]th_monitor' | awk '{print $1}'); do kill "$p" 2>/dev/null; done
        if [ -f /var/run/wlan0.pid ]; then kill "$(cat /var/run/wlan0.pid)" 2>/dev/null; rm -f /var/run/wlan0.pid; fi
        sleep 1; i=$((i + 1))
    done
) &

i=0
while [ ! -e /sys/class/net/wlan0 ] && [ $i -lt 30 ]; do sleep 1; i=$((i + 1)); done
ifconfig wlan0 up 2>/dev/null || say "ERROR: no wlan0"

ssid=$(setting wifi_ssid)
psk=$(setting wifi_psk)
wifi_ok=1
if [ -z "$ssid" ] || [ ${#ssid} -gt 32 ]; then
    say "ERROR: wifi_ssid missing or longer than 32 characters"; wifi_ok=0
fi
# 64 hex digits = raw key; otherwise a passphrase of 8..63 characters
if [ ${#psk} -eq 64 ] && ! printf '%s' "$psk" | grep -q '[^0-9a-fA-F]'; then
    psk_line="psk=$psk"
else
    if [ ${#psk} -lt 8 ] || [ ${#psk} -gt 63 ]; then say "ERROR: wifi_psk must have 8 to 63 characters"; wifi_ok=0; fi
    case $psk in *\"*|*\\*) say "ERROR: wifi_psk must not contain \" or \\"; wifi_ok=0 ;; esac
    psk_line="psk=\"$psk\""
fi
# The network name goes in as hex when od is there, so any character in it is
# harmless; otherwise quoted, without quote or backslash.
if command -v od >/dev/null 2>&1; then
    ssid_line="ssid=$(printf '%s' "$ssid" | od -An -tx1 -v | tr -d ' \n')"
else
    case $ssid in *\"*|*\\*) say "ERROR: wifi_ssid must not contain \" or \\"; wifi_ok=0 ;; esac
    ssid_line="ssid=\"$ssid\""
fi

if [ $wifi_ok = 1 ]; then
    mkdir -p /var/run/wpa_supplicant
    umask 077
    cat > "$RUN/wpa_supplicant.conf" <<EOF
ctrl_interface=/var/run/wpa_supplicant
network={
	scan_ssid=1
	$ssid_line
	$psk_line
	key_mgmt=WPA-PSK
}
EOF
    umask 022
    say "wifi: joining the configured network"
    wpa_supplicant -B -Dnl80211 -iwlan0 -c"$RUN/wpa_supplicant.conf"
fi
unset psk psk_line

# ------------------------------------------------------------------ updates ---
# camd stages a checked update in $HOME_DIR/update/ and exits with 5; these
# swap it in and, if the new camd does not prove itself, put the old files
# back (docs/updates.md). Kept between markers for tests/bootscript.sh.
# update-begin
UPD=$HOME_DIR/update

# apply_update: 0 = camd swapped, 2 = also lp_app.sh (restart the camera),
# 1 = nothing applied.
apply_update() {
    if [ ! -f "$UPD/READY" ] || [ ! -f "$UPD/camd" ]; then
        rm -f "$UPD/READY"
        return 1
    fi
    read -r ver < "$UPD/READY"
    case $ver in ''|*[!0-9.]*) ver=unknown ;; esac
    script=0
    if [ -f "$UPD/lp_app.sh" ]; then
        if ! sh -n "$UPD/lp_app.sh" 2>/dev/null; then
            printf '%s %s\n' "$ver" "the new lp_app.sh does not parse" > "$UPD/FAILED"
            rm -f "$UPD/READY" "$UPD/camd" "$UPD/lp_app.sh" "$UPD/VERSION"
            return 1
        fi
        script=1
    fi
    cp -f "$HOME_DIR/bin/camd" "$HOME_DIR/bin/camd.prev" || return 1
    cp -f "$HOME_DIR/VERSION" "$HOME_DIR/VERSION.prev" 2>/dev/null
    if [ $script = 1 ]; then cp -f "$CARD/lp_app.sh" "$HOME_DIR/lp_app.sh.prev" || return 1; fi
    sync
    mv -f "$UPD/camd" "$HOME_DIR/bin/camd" || return 1
    [ -f "$UPD/VERSION" ] && mv -f "$UPD/VERSION" "$HOME_DIR/VERSION"
    [ $script = 1 ] && mv -f "$UPD/lp_app.sh" "$CARD/lp_app.sh"
    printf '%s 0 %s\n' "$ver" "$script" > "$UPD/TRIAL"
    rm -f "$UPD/READY"
    sync
    [ $script = 1 ] && return 2
    return 0
}

# rollback REASON: the files from before the update; 0 or 2 as apply_update.
rollback() {
    read -r ver starts script < "$UPD/TRIAL" 2>/dev/null
    [ -f "$HOME_DIR/bin/camd.prev" ] && cp -f "$HOME_DIR/bin/camd.prev" "$HOME_DIR/bin/camd"
    [ -f "$HOME_DIR/VERSION.prev" ] && cp -f "$HOME_DIR/VERSION.prev" "$HOME_DIR/VERSION"
    if [ "$script" = 1 ] && [ -f "$HOME_DIR/lp_app.sh.prev" ]; then
        cp -f "$HOME_DIR/lp_app.sh.prev" "$CARD/lp_app.sh"
    fi
    printf '%s %s\n' "$ver" "$1" > "$UPD/FAILED"
    rm -f "$UPD/TRIAL"
    sync
    [ "$script" = 1 ] && return 2
    return 0
}

# trial_start: before each start of camd on trial; 1 if it failed too often
# and was rolled back (then 0 or 2 is in $rolled).
trial_start() {
    [ -f "$UPD/TRIAL" ] || return 0
    read -r ver starts script < "$UPD/TRIAL"
    starts=$((starts + 1))
    if [ "$starts" -gt 3 ]; then
        rollback "camd $ver did not keep running"; rolled=$?
        return 1
    fi
    printf '%s %s %s\n' "$ver" "$starts" "$script" > "$UPD/TRIAL"
    return 0
}
# update-end

# --------------------------------------------------------------------- camd ---
# Started before the network is up; it does not need it to start. Its log is
# capped at 1 MB (one old copy kept).
led_off() { [ -e /sys/class/gpio/gpio56/value ] && echo 0 > /sys/class/gpio/gpio56/value; }
(
    pause=2
    while true; do
        [ -f "$CAMD_LOG" ] && [ "$(wc -c < "$CAMD_LOG")" -gt 1048576 ] && mv -f "$CAMD_LOG" "$CAMD_LOG.1"
        if ! trial_start; then
            say "update: camd did not keep running; back to the previous version" >> "$CAMD_LOG"
            [ "$rolled" = 2 ] && { sync; reboot; sleep 30; }
        fi
        # the card's camd, also after an update
        cp "$HOME_DIR/bin/camd" "$RUN/bin/camd" && chmod 755 "$RUN/bin/camd"
        began=$(cut -d. -f1 /proc/uptime)
        "$RUN/bin/camd" -c "$CONF" -d "$HOME_DIR" >> "$CAMD_LOG" 2>&1 < /dev/null
        rc=$?
        ran=$(( $(cut -d. -f1 /proc/uptime) - began ))
        say "camd ended (code $rc) after ${ran}s" >> "$CAMD_LOG"
        led_off
        # 3: new settings or a restart from Connect Local; 4: restart the camera
        if [ $rc -eq 4 ]; then
            say "restarting the camera, asked for in Connect Local" >> "$CAMD_LOG"
            sync; sleep 1; reboot
            sleep 30
        fi
        # 5: an update is on the card; 6: the update did not reach Connect Local
        if [ $rc -eq 5 ]; then
            apply_update; applied=$?
            case $applied in
                0) say "update: camd $(cat "$HOME_DIR/VERSION") swapped in, on trial" >> "$CAMD_LOG" ;;
                2) say "update: camd and lp_app.sh swapped in; restarting the camera" >> "$CAMD_LOG"
                   sync; sleep 1; reboot; sleep 30 ;;
                *) say "update: not applied" >> "$CAMD_LOG" ;;
            esac
        elif [ $rc -eq 6 ]; then
            rollback "camd did not reach Connect Local in time"; rolled=$?
            say "update: back to the previous version" >> "$CAMD_LOG"
            [ "$rolled" = 2 ] && { sync; sleep 1; reboot; sleep 30; }
        fi
        # ran for a while or asked to: restart soon; crashed quickly: wait longer, up to a minute
        if [ $rc -eq 3 ] || [ $rc -eq 5 ] || [ $rc -eq 6 ]; then pause=1
        elif [ $ran -gt 60 ]; then pause=2
        else pause=$((pause * 2)); [ $pause -gt 60 ] && pause=60; fi
        sleep $pause
    done
) &
say "camd: started"

own_ip() { ifconfig wlan0 2>/dev/null | sed -n 's/.*inet addr:\([0-9.]*\).*/\1/p'; }

if [ "$ip_mode" = static ]; then
    ip=$(setting static_ip); mask=$(setting static_netmask); gw=$(setting static_gateway); dns=$(setting static_dns)
    [ -n "$mask" ] || mask=255.255.255.0
    if is_ipv4 "$ip" && is_ipv4 "$mask"; then
        i=0
        while [ "$(cat /sys/class/net/wlan0/carrier 2>/dev/null)" != 1 ] && [ $i -lt 60 ]; do sleep 1; i=$((i + 1)); done
        ifconfig wlan0 "$ip" netmask "$mask" up
        is_ipv4 "$gw" && route add default gw "$gw" wlan0
        is_ipv4 "$dns" && echo "nameserver $dns" > /etc/resolv.conf
    else
        say "ERROR: static_ip/static_netmask not valid; falling back to DHCP"; ip_mode=dhcp
    fi
fi
[ "$ip_mode" = static ] || udhcpc -i wlan0 -b -x "hostname:$hostname" -p /var/run/udhcpc.wlan0.pid

i=0
while [ -z "$(own_ip)" ] && [ $i -lt 60 ]; do sleep 1; i=$((i + 1)); done
if [ -n "$(own_ip)" ]; then say "network: up"; else say "ERROR: no address after 60 s (Wi-Fi name, password, 2.4 GHz?)"; fi

if [ "$lan_only" = 1 ]; then
    say "network: lan_only, no default route"
    ( while true; do route del default 2>/dev/null; sleep 30; done ) &
fi

# -------------------------------------------------------------------- clock ---
if is_server_name "$ntp_server"; then
    printf 'server %s iburst\n' "$ntp_server" > "$RUN/ntp.conf"
    ntpd -g -c "$RUN/ntp.conf" -p /var/run/ntpd.pid
    say "clock: NTP on"
else
    [ -n "$ntp_server" ] && say "ntp_server not valid; NTP off"
fi

# Write logs to the card now and then, so they survive a power cut.
( while true; do sleep 60; sync; done ) &

say "boot done"
sync
exit 0
