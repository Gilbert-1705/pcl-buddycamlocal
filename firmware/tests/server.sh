#!/bin/sh
# End-to-end test of the HTTP server on the host: authentication, methods,
# paths, a stalled client, the connection limit. Needs curl and nc.
set -u
bin=${1:?usage: server.sh <server_main binary>}
port=18080
url=http://127.0.0.1:$port
fails=0

"$bin" $port &
pid=$!
trap 'kill $pid 2>/dev/null' EXIT
sleep 0.5

expect() { # expected-code description curl-args...
    want=$1; what=$2; shift 2
    got=$(curl -s -o /dev/null -w '%{http_code}' --max-time 10 "$@")
    if [ "$got" = "$want" ]; then echo "ok   $what ($got)"; else echo "FAIL $what: got $got, want $want"; fails=$((fails + 1)); fi
}

expect 401 "no credentials" "$url/still"
expect 401 "wrong password" -u camera:wrong-password-1 "$url/still"
expect 401 "wrong user" -u other:test-password-123 "$url/still"
expect 200 "right credentials" -u camera:test-password-123 "$url/still"
expect 200 "HEAD" -I -u camera:test-password-123 "$url/still"
expect 404 "other path" -u camera:test-password-123 "$url/"
expect 404 "path traversal" -u camera:test-password-123 --path-as-is "$url/../etc/passwd"
expect 405 "POST" -X POST -u camera:test-password-123 "$url/still"

body=$(curl -s --max-time 5 -u camera:test-password-123 "$url/still")
if [ "$body" = "JPEG" ]; then echo "ok   body"; else echo "FAIL body: '$body'"; fails=$((fails + 1)); fi

# a client that connects and sends nothing must not block the others
(sleep 8 | nc 127.0.0.1 $port >/dev/null) &
slow=$!
sleep 0.2
start=$(date +%s%N)
expect 200 "while a client stalls" -u camera:test-password-123 "$url/still"
ms=$(( ($(date +%s%N) - start) / 1000000 ))
if [ $ms -lt 1500 ]; then echo "ok   not blocked (${ms} ms)"; else echo "FAIL blocked for ${ms} ms"; fails=$((fails + 1)); fi
kill $slow 2>/dev/null

# more stalled clients than allowed: the extra connection gets 503
sleep 6
for _ in 1 2 3 4; do (sleep 8 | nc 127.0.0.1 $port >/dev/null) & done
sleep 0.5
expect 503 "connection limit" -u camera:test-password-123 "$url/still"
sleep 6
expect 200 "after the stalled clients timed out" -u camera:test-password-123 "$url/still"

echo "$fails failed"
[ $fails -eq 0 ]
