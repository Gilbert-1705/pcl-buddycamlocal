#!/bin/sh
# Download the parts of the Luckfox Pico SDK this firmware needs: the RV1103
# uClibc toolchain and the headers/link libraries of Rockit and rkaiq.
#
# Only a sparse, shallow checkout of one pinned commit is fetched (~370 MB);
# nothing of it goes into this repository. The headers are Apache-2.0 (rkaiq)
# or "GPL-2.0 WITH Linux-syscall-note OR Apache 2.0" (Rockit). At run time the
# camera's own libraries are used.
#
# usage: fetch-sdk.sh <target-dir> <commit>
set -eu

target=${1:?usage: fetch-sdk.sh <target-dir> <commit>}
commit=${2:?usage: fetch-sdk.sh <target-dir> <commit>}
url=https://github.com/LuckfoxTECH/luckfox-pico.git

case $commit in
    *[!0-9a-f]*|'') echo "commit must be a full hex SHA" >&2; exit 2 ;;
esac
[ ${#commit} -eq 40 ] || { echo "commit must be a full 40-character SHA" >&2; exit 2; }

if [ -f "$target/.commit" ] && [ "$(cat "$target/.commit")" = "$commit" ]; then
    exit 0
fi

work="$target.tmp"
rm -rf "$work"
git init -q "$work"
git -C "$work" remote add origin "$url"
git -C "$work" config remote.origin.promisor true
git -C "$work" config remote.origin.partialclonefilter blob:none
git -C "$work" sparse-checkout set --no-cone \
    /tools/linux/toolchain/arm-rockchip830-linux-uclibcgnueabihf/ \
    /media/rockit/rockit/mpi/sdk/include/ \
    /media/rockit/rockit/lib/lib32/ \
    /media/isp/release_camera_engine_rkaiq_rv1106_arm-rockchip830-linux-uclibcgnueabihf/include/ \
    /media/isp/release_camera_engine_rkaiq_rv1106_arm-rockchip830-linux-uclibcgnueabihf/lib/
git -C "$work" fetch -q --depth 1 --filter=blob:none origin "$commit"
git -C "$work" checkout -q FETCH_HEAD
[ "$(git -C "$work" rev-parse HEAD)" = "$commit" ] || { echo "fetched commit does not match" >&2; exit 1; }
rm -rf "$work/.git"
echo "$commit" > "$work/.commit"
rm -rf "$target"
mv "$work" "$target"
echo "SDK $commit in $target"
