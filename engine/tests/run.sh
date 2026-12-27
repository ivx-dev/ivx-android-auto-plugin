#!/bin/sh
# The engine's own rules, without a phone and without the engine:   engine/tests/run.sh ENGINE_DIR   (from engine/prepare.sh)
# Then its controls: each rule taken back in a copy, and the test must fail.
set -eu
here=$(cd "$(dirname "$0")" && pwd -P)
rule=$1/include/DeviceManager/Wired/PhoneByInterfaces.hpp
t=$(mktemp -d)
trap 'rm -r "$t"' EXIT
mkdir -p "$t/DeviceManager/Wired"
try() { ${CXX:-c++} -std=c++20 -Wall -Wextra -Werror -I"$t" "$here/phone_test.cpp" -o "$t/phone" && "$t/phone"; }
cp "$rule" "$t/DeviceManager/Wired/"
try
control() {
    sed "$2" "$rule" > "$t/DeviceManager/Wired/PhoneByInterfaces.hpp"
    ! cmp -s "$rule" "$t/DeviceManager/Wired/PhoneByInterfaces.hpp" || { echo "control changes nothing: $1"; exit 1; }
    if try > "$t/said"; then echo "DOES NOT FAIL: $1"; exit 1; fi
    echo "control holds: $1: $(grep -m1 FAIL "$t/said")"
}
control "every device of class 0xEF is a phone, as upstream had it" 's/bool phone = false;/bool phone = deviceClass == 0xEF;/'
control "class 0xEF is never a phone" 's/ && deviceClass != 0xEF//'
control "any interface of a maker's own" 's/i.subclass == 0xFF && i.protocol == 0x00/true/; s/if (i.cls == 0x03.*//'
control "photographs do not count" 's/i.cls == 0x06/false/'
control "adb does not count" 's/i.subclass == 0x42/false/'
echo "all hold"
