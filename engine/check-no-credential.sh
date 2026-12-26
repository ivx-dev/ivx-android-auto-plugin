#!/bin/sh
# Fails when a private key or a certificate in PEM is in the engine's sources, or in a binary given (IVX-PRJ-001 §0, PRJ-T09).
#   engine/check-no-credential.sh SOURCE_DIR [BINARY...]
# Exit 0: none. 1: found, with where. Upstream's own binary at engine/PIN has two (its control).
set -eu
dir=$1; shift
marker='-----BEGIN [A-Z ]*(PRIVATE KEY|CERTIFICATE)-----'
found=0
if grep -rlE -- "$marker" "$dir/src" "$dir/include" 2>/dev/null; then found=1; fi
for binary in "$@"; do
    n=$(strings "$binary" | grep -cE -- "$marker" || true)
    if [ "$n" != 0 ]; then echo "$binary: $n PEM marker(s)"; found=1; fi
done
[ $found = 0 ] && echo "no credential in the engine's sources${1:+ or binaries}"
exit $found
