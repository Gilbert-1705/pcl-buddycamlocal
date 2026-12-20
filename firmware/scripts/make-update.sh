#!/bin/sh
# Make and sign a camera update package (.bclup) for BuddyCam Local, with
# openssl only.
#
#   make-update.sh keygen PRIVATE.pem PUBLIC.pem
#   make-update.sh pubkey [--der64]                  (key in $BCL_UPDATE_KEY)
#   make-update.sh pack VERSION CAMD [LP_APP_SH] OUT (key in $BCL_UPDATE_KEY)
#
# keygen makes the ECDSA P-384 release key once, on your own computer. The
# private key goes into the secret BCL_UPDATE_KEY of the GitHub environment release and your password
# manager, never into the repository; PUBLIC.pem is public.
#
# The key is read from the environment variable BCL_UPDATE_KEY (PEM), so it
# never appears on a command line, and is written only to a private
# temporary file that is removed on exit.
#
# A package is
#
#   BCLUP1\n
#   {"version":...,"size":...,"sha256":...,"signature":...}\n
#   <payload: "camd <n>\n<bytes>" ["lp_app.sh <n>\n<bytes>"] "VERSION <n>\n<bytes>">
#
# The signature (ECDSA P-384, SHA-384, DER, base64) covers
#   "pcl-buddycamlocal update v1\nversion=V\nsize=N\nsha256=H\n"
# (UpdateMessage in extension/internal/cam/update.go, update_message in
# firmware/src/update_parse.c).
set -eu
umask 077

tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT INT TERM

die() { echo "make-update: $*" >&2; exit 1; }

with_key() {
    [ -n "${BCL_UPDATE_KEY:-}" ] || die "BCL_UPDATE_KEY is empty"
    printf '%s\n' "$BCL_UPDATE_KEY" > "$tmp/key.pem"
    openssl pkey -in "$tmp/key.pem" -noout -text 2>/dev/null | grep -q 'NIST CURVE: P-384' ||
        die "BCL_UPDATE_KEY is not an ECDSA P-384 private key"
}

size_of() { wc -c < "$1" | tr -d ' '; }

case ${1:-} in
keygen)
    [ $# -eq 3 ] || die "usage: keygen PRIVATE.pem PUBLIC.pem"
    for f in "$2" "$3"; do [ ! -e "$f" ] || die "$f exists; not overwriting it"; done
    openssl genpkey -algorithm EC -pkeyopt ec_paramgen_curve:secp384r1 -out "$2"
    openssl pkey -in "$2" -pubout -out "$3"
    echo "private key: $2 -> secret BCL_UPDATE_KEY of the GitHub environment release and your password manager, then delete this file"
    echo "public key:  $3"
    ;;
pubkey)
    with_key
    if [ "${2:-}" = --der64 ]; then
        openssl pkey -in "$tmp/key.pem" -pubout -outform DER | openssl base64 -A
        echo
    else
        openssl pkey -in "$tmp/key.pem" -pubout
    fi
    ;;
pack)
    [ $# -eq 4 ] || [ $# -eq 5 ] || die "usage: pack VERSION CAMD [LP_APP_SH] OUT"
    version=$2 camd=$3
    if [ $# -eq 5 ]; then script=$4 out=$5; else script='' out=$4; fi
    printf '%s' "$version" | grep -Eq '^[0-9]{1,4}\.[0-9]{1,4}\.[0-9]{1,4}$' ||
        die "version must be three numbers, such as 0.3.0"
    [ "$(head -c 6 "$camd" | od -An -tx1 | tr -d ' \n')" = 7f454c460101 ] ||
        die "$camd is not a 32-bit little-endian ELF"
    if [ -n "$script" ]; then
        [ "$(head -n 1 "$script")" = '#!/bin/sh' ] || die "$script does not start with #!/bin/sh"
    fi
    with_key

    payload=$tmp/payload
    printf 'camd %s\n' "$(size_of "$camd")" > "$payload"
    cat "$camd" >> "$payload"
    if [ -n "$script" ]; then
        printf 'lp_app.sh %s\n' "$(size_of "$script")" >> "$payload"
        cat "$script" >> "$payload"
    fi
    printf '%s\n' "$version" > "$tmp/VERSION"
    printf 'VERSION %s\n' "$(size_of "$tmp/VERSION")" >> "$payload"
    cat "$tmp/VERSION" >> "$payload"

    size=$(size_of "$payload")
    [ "$size" -le 2097152 ] || die "the payload has $size bytes; at most 2 MiB"
    sum=$(openssl dgst -sha256 -r "$payload" | cut -d' ' -f1)
    printf 'pcl-buddycamlocal update v1\nversion=%s\nsize=%s\nsha256=%s\n' "$version" "$size" "$sum" > "$tmp/message"
    sig=$(openssl dgst -sha384 -sign "$tmp/key.pem" "$tmp/message" | openssl base64 -A)

    {
        printf 'BCLUP1\n{"version":"%s","size":%s,"sha256":"%s","signature":"%s"}\n' "$version" "$size" "$sum" "$sig"
        cat "$payload"
    } > "$out"
    echo "$out: $version, $size bytes, sha256 $sum"
    ;;
*)
    die "usage: make-update.sh keygen|pubkey|pack ..."
    ;;
esac
