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
# Upstream keeps Bazel's convenience links of its author's machine in the tree.
rm -f "$dir"/bazel-bin "$dir"/bazel-out "$dir"/bazel-testlogs "$dir"/bazel-OpenAutoCore "$dir"/bazel-working_aa
python3 -I "$here/strip-credential.py" "$dir"
# The transport module's own patches, which MODULE.bazel (after 0002) names under third_party/.
mkdir -p "$dir/third_party/transport_patches"
cp "$here"/patches/transport/*.patch "$dir/third_party/transport_patches/"
for patch in "$here"/patches/*.patch; do
    git -C "$dir" apply --recount --whitespace=nowarn "$patch"
    echo "applied $(basename "$patch")"
done
"$here/check-no-credential.sh" "$dir"
