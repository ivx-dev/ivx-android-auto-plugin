#!/bin/sh
# Copyright 2026 the IVX authors. GPL-3.0-or-later.
# Every script in standin/scripts reads; and, the control, a broken one is refused.
set -eu
bin="$1"; shift
for s in "$@"; do "$bin" --check "$s"; done
bad="${TEST_TMPDIR:-/tmp}/broken.yaml"
printf '%s\n' '- {at: 0, do: video}' > "$bad"
if "$bin" --check "$bad" 2>/dev/null; then echo "a broken script was taken"; exit 1; fi
echo "all scripts read; the broken one was refused"
