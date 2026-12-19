#!/bin/sh
# Builds the extension as a release folder and archive, the way
# `prusa-connect module add -from <folder>` expects it:
#
#   release/buddycamlocal/module.yaml
#   release/buddycamlocal/ui/index.js (+ ui/locales)
#   release/buddycamlocal/checksums.txt
#
# No process: the module is a page only (kind asset).
set -eu

ROOT=$(cd "$(dirname "$0")/.." && pwd)
[ -d "$ROOT/.core/sdk" ] || { echo "MISSING .core: run 'make core' first"; exit 1; }

NAME=$(sed -n 's/^name:[[:space:]]*//p' "$ROOT/module.yaml" | head -1)
VERSION=$(sed -n 's/^version:[[:space:]]*//p' "$ROOT/module.yaml" | head -1)
OUT=$ROOT/release/$NAME

echo "==> $NAME $VERSION"
mkdir -p "$ROOT/release"
(cd "$ROOT" && make -s test) > "$ROOT/release/.test.log" 2>&1 || { cat "$ROOT/release/.test.log"; exit 1; }
(cd "$ROOT/ui" && pnpm install --frozen-lockfile && pnpm run check && pnpm run build) > "$ROOT/release/.ui.log" 2>&1 ||
	{ cat "$ROOT/release/.ui.log"; exit 1; }

rm -rf "$OUT"
mkdir -p "$OUT"
cp -R "$ROOT/ui/dist/." "$OUT/"
(
	cd "$OUT"
	find . -type f ! -name checksums.txt | sed 's|^\./||' | LC_ALL=C sort | while IFS= read -r f; do
		sha256sum "$f"
	done > ../checksums.tmp
	mv ../checksums.tmp checksums.txt
)
(cd "$OUT" && tar -czf "$ROOT/release/$NAME-$VERSION.tar.gz" -- *)
echo "    done: release/$NAME/ and release/$NAME-$VERSION.tar.gz"
