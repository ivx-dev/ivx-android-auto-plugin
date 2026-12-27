// Which USB devices are phones (engine patch 0014), by what real devices offer. engine/tests/run.sh
#include <DeviceManager/Wired/PhoneByInterfaces.hpp>

#include <cstdio>

int main() {
    const struct {
        const char* what;
        bool phone;
        uint8_t cls;
        std::vector<ivx::UsbInterface> has;
    } devices[] = {
        {"a phone with files, by the photographs' way", true, 0x00, {{6, 1, 1}}},
        {"a phone with files in Android's own way", true, 0x00, {{0xFF, 0xFF, 0}}},
        {"a phone with files and adb", true, 0x00, {{0xFF, 0xFF, 0}, {0xFF, 0x42, 1}}},
        {"a phone that shares its network, with adb", true, 0xEF, {{0xE0, 1, 3}, {0x0A, 0, 0}, {0xFF, 0x42, 1}}},
        {"a phone with a modem's ports and files", true, 0x00, {{6, 1, 1}, {2, 2, 1}, {0x0A, 0, 0}}},
        {"a webcam", false, 0xEF, {{0x0E, 1, 0}, {0x0E, 2, 0}}},
        {"a webcam with its microphone and firmware loader", false, 0xEF, {{0x0E, 1, 0}, {0x0E, 2, 0}, {1, 1, 0}, {1, 2, 0}, {0xFE, 1, 1}}},
        {"a microphone", false, 0x00, {{1, 1, 0}, {1, 2, 0}}},
        {"a microphone of sound class 2 with a firmware loader", false, 0xEF, {{1, 1, 0x20}, {1, 2, 0x20}, {0xFE, 1, 1}}},
        {"a headset with keys and a maker's own interface", false, 0x00, {{1, 1, 0}, {1, 2, 0}, {3, 0, 0}, {0xFF, 0xFF, 0}}},
        {"a keyboard", false, 0x00, {{3, 1, 1}, {3, 0, 0}}},
        {"a Bluetooth adapter", false, 0xE0, {{0xE0, 1, 1}}},
        {"a Bluetooth adapter of a composite class", false, 0xEF, {{0xE0, 1, 1}, {0xE0, 1, 1}}},
        {"a disk", false, 0x00, {{8, 6, 0x50}}},
        {"a hub", false, 0x09, {{9, 0, 0}}},
        {"a serial adapter", false, 0x02, {{2, 2, 1}, {0x0A, 0, 0}}},
        {"nothing at all", false, 0xEF, {}},
    };
    int wrong = 0;
    for (const auto& d : devices) {
        const bool is = ivx::phoneByInterfaces(d.cls, d.has);
        std::printf("%s %s: %s\n", is == d.phone ? "PASS" : "FAIL", d.what, is ? "a phone" : "not a phone");
        wrong += is != d.phone;
    }
    return wrong != 0;
}
