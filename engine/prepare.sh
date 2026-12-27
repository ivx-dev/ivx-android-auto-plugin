#!/bin/sh
# The engine's source as we build it: upstream at engine/PIN, the credential cut (strip-credential.py), our patches in order.
#   engine/prepare.sh DIR     DIR is made; it must not exist
set -eu
here=$(cd "$(dirname "$0")" && pwd -P)
dir=$1
[ ! -e "$dir" ] || { echo "prepare: $dir exists" >&2; exit 2; }
repository=$(sed -n 's/^repository //p' "$here/PIN")
commit=$(sed -n 's/^commit //p' "$here/PIN")
git init -q "$dir"
git -C "$dir" fetch -q --depth 1 "$repository" "$commit"
git -C "$dir" checkout -q FETCH_HEAD
"$here/apply.sh" "$dir"
