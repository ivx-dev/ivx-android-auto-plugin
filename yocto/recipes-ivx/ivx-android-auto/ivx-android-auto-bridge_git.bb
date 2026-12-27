SUMMARY = "Android Auto's bridge: the engine's picture for the screen, its sound for the car's audio service"
LICENSE = "GPL-3.0-or-later"
LIC_FILES_CHKSUM = "file://LICENSE;md5=1ebbd3e34237af26da5dc08a4e440464"
require ivx-android-auto.inc
PV = "0.1+git"
PROGRAM = "ivx-prj-bridge"
SRC_URI += "file://ivx-android-auto-bridge.service file://android-auto.yaml"
SRCREV_FORMAT = "own_transport"
OECMAKE_SOURCEPATH = "${S}/bridge"
DEPENDS += "gstreamer1.0 gstreamer1.0-plugins-base"

# The board's decoder of H.264, and what makes of its frames what the screen takes (bridge/FRAMES.md). A car's own word: /etc/ivx/android-auto.env.
IVX_AA_DECODER ?= "avdec_h264"
IVX_AA_CONVERT ?= "videoconvert ! video/x-raw,format=NV12"
do_install:append() {
    install -D -m 0644 -t ${D}${systemd_system_unitdir} ${UNPACKDIR}/ivx-android-auto-bridge.service
    sed -i -e 's|@DECODER@|${IVX_AA_DECODER}|' -e 's|@CONVERT@|${IVX_AA_CONVERT}|' ${D}${systemd_system_unitdir}/ivx-android-auto-bridge.service
    install -D -m 0644 -t ${D}${sysconfdir}/ivx/services.d ${UNPACKDIR}/android-auto.yaml
}
PACKAGE_ARCH = "${MACHINE_ARCH}"
SYSTEMD_SERVICE:${PN} = "ivx-android-auto-bridge.service"
FILES:${PN} += "${sysconfdir}/ivx/services.d/android-auto.yaml"
# What it asks GStreamer for by name; the decoder is the board's.
RDEPENDS:${PN} = "ivx-service-users ivx-android-auto-engine gstreamer1.0-plugins-base-app gstreamer1.0-plugins-base-videoconvertscale \
                  gstreamer1.0-plugins-base-audioconvert gstreamer1.0-plugins-base-audioresample gstreamer1.0-plugins-bad-videoparsersbad gstreamer1.0-pipewire"
