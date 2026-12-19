#!/bin/sh
# Download the two libraries camd links in statically, each at a pinned
# commit (checked after the fetch):
#
#   mbedtls  Mbed TLS 3.6 LTS: TLS client to Connect Local.
#            Apache-2.0 OR GPL-2.0-or-later; used under Apache-2.0.
#   jsmn     JSON tokenizer, one header. MIT.
#
# Nothing of them goes into this repository.
#
# usage: fetch-deps.sh <target-dir>
set -eu

target=${1:?usage: fetch-deps.sh <target-dir>}

MBEDTLS_URL=https://github.com/Mbed-TLS/mbedtls.git
MBEDTLS_COMMIT=82e69999f91126589a28b70dd75b69fbcabe2711 # v3.6.8
JSMN_URL=https://github.com/zserge/jsmn.git
JSMN_COMMIT=25647e692c7906b96ffd2b05ca54c097948e879c

fetch() { # name url commit
	dir=$target/$1
	if [ -f "$dir/.commit" ] && [ "$(cat "$dir/.commit")" = "$3" ]; then
		return 0
	fi
	rm -rf "$dir.tmp"
	git init -q "$dir.tmp"
	git -C "$dir.tmp" remote add origin "$2"
	git -C "$dir.tmp" fetch -q --depth 1 origin "$3"
	git -C "$dir.tmp" checkout -q FETCH_HEAD
	[ "$(git -C "$dir.tmp" rev-parse HEAD)" = "$3" ] || { echo "$1: fetched commit does not match" >&2; exit 1; }
	rm -rf "$dir.tmp/.git"
	echo "$3" > "$dir.tmp/.commit"
	rm -rf "$dir"
	mv "$dir.tmp" "$dir"
	echo "$1 $3 in $dir"
}

mkdir -p "$target"
fetch mbedtls "$MBEDTLS_URL" "$MBEDTLS_COMMIT"
fetch jsmn "$JSMN_URL" "$JSMN_COMMIT"
