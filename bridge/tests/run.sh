#!/bin/sh
# Copyright 2026 the IVX authors. GPL-3.0-or-later.
# tests/run.sh BRIDGE STANDIN TEST A-SCRIPT CLIP...: bridge_test.py with its paths from Bazel's runfiles
set -eu
bridge=$1 standin=$2 test=$3 script=$4
shift 4
exec python3 -I "$test" --bridge "$bridge" --standin "$standin" --scripts "$(dirname "$script")" --clips "$(dirname "$1")"
