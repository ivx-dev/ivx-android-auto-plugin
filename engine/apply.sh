#!/bin/sh
# Upstream's source at engine/PIN made ours, in place: the credential cut (strip-credential.py), our patches in order, and a look that
# none is left. For prepare.sh, and for an image's build, which fetches the source itself (yocto/).
#   engine/apply.sh DIR     DIR: a git checkout, as fetched
set -eu
here=$(cd "$(dirname "$0")" && pwd -P)
dir=$1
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
