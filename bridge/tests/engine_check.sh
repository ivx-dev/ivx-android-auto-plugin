#!/bin/sh
# Copyright 2026 the IVX authors. GPL-3.0-or-later.
# By hand: the real engine (engine/prepare.sh, built) with the bridge and a stub manager, no credential files given.
# The manager must hear ended(no_credential) (engine patch 0009); the engine is then killed, and the bridge must end
# with 3 after its heartbeat stops (0010), and the engine must say it offers the three status services (0011). USB is hidden from the engine (bwrap), so it touches no device of the machine;
# without IVX_AA_WIFI_FILE and IVX_AA_BT_HANDOFF it opens no wireless (0006).
#
#   tests/engine_check.sh ENGINE BRIDGE
set -eu
engine=$(realpath "$1") bridge=$(realpath "$2")
d=$(mktemp -d /tmp/ivx-prj-e.XXXXXX)
name=ivx_prj_engine_check_$$
trap 'rm -rf "$d"; rm -f /dev/shm/$name*' EXIT
mkdir "$d/state"
cat > "$d/manager.py" <<'PY'
import json, socket, sys, time
end = time.monotonic() + 10
while True:
    try:
        s = socket.socket(socket.AF_UNIX, socket.SOCK_SEQPACKET); s.connect(sys.argv[1]); break
    except OSError:
        s.close(); time.sleep(0.1)
        if time.monotonic() > end: sys.exit("no bridge")
s.send(json.dumps({"command": "hello", "version": 1}).encode())
s.settimeout(12)
heard = []
while True:
    try:
        d = s.recv(65536)
    except socket.timeout:
        break
    if not d:
        heard.append("closed"); break
    heard.append(json.loads(d).get("why") or json.loads(d).get("event"))
print(" ".join(heard))
sys.exit(0 if heard[:3] == ["hello", "no_credential", "closed"] else 1)
PY
export IVX_AA_TRANSPORT_NAME=$name
unset IVX_AA_CERT_FILE IVX_AA_KEY_FILE
timeout 30 "$bridge" --control "$d/c.sock" --frames "$d/f.sock" --frames-group "$(id -gn)" --view-user "$(id -un)" --audio-sink fakesink --audio-source audiotestsrc 2> "$d/bridge.log" &
b=$!
timeout 25 python3 -I "$d/manager.py" "$d/c.sock" > "$d/manager.log" &
m=$!
sleep 0.5
IVX_AA_STATE_DIR="$d/state" bwrap --die-with-parent --dev-bind / / --tmpfs /dev/bus/usb --tmpfs /sys/bus/usb --chdir "$d/state" "$engine" > "$d/engine.log" 2>&1 &
e=$!
sleep 4
kill -9 $e || { echo "the engine had ended:"; tail -n 5 "$d/engine.log"; echo "engine_check: FAIL"; exit 1; }
mcode=0; wait $m || mcode=$?
bcode=0; wait $b || bcode=$?
echo "manager heard: $(cat "$d/manager.log")"
echo "bridge ended with $bcode"
grep -c "Received config from frontend" "$d/engine.log" | sed 's/^/engine took the configuration: /'
# engine patch 0011: the phone is offered its three status services (kinds and channels only in that line)
offers=$(sed -n 's/.*\[AutoApp\] Offers: //p' "$d/engine.log" | head -1)
echo "engine offers: $offers"
ocode=0
for kind in navigation_status@12 media_playback@13 phone_status@14; do
    case " $offers " in *" $kind "*) ;; *) echo "not offered: $kind"; ocode=1 ;; esac
done
[ $mcode = 0 ] && [ $bcode = 3 ] && [ $ocode = 0 ] && echo "engine_check: PASS" || { echo "engine_check: FAIL"; exit 1; }
