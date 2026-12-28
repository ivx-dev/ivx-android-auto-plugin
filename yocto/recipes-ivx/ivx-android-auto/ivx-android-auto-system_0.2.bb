SUMMARY = "What the car has for the Android Auto plugin: its three units, the USB rule, the credential's rights"
DESCRIPTION = "Only a bundle brings it. The programs that the units start are the plugin's, in its own folder: an update of the plugin alone, from \
the marketplace, brings new ones."
HOMEPAGE = "https://github.com/ivx-dev/ivx-android-auto-plugin"
LICENSE = "Apache-2.0"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/Apache-2.0;md5=89aea4e17d99a7cacdbeed46a0096b10"
SRC_URI = "file://ivx-android-auto.service file://ivx-android-auto-bridge.service file://ivx-android-auto-engine.service \
           file://android-auto.yaml file://70-ivx-android-auto.rules.in file://ivx-android-auto.conf"
S = "${UNPACKDIR}"
inherit systemd
do_configure[noexec] = "1"
do_compile[noexec] = "1"

# The board's decoder of H.264, and what makes of its frames what the screen takes (bridge/FRAMES.md). A car's own word: yocto/README.md.
IVX_AA_DECODER ?= "avdec_h264"
IVX_AA_CONVERT ?= "videoconvert ! video/x-raw,format=NV12"
# A phone that offers neither photographs nor adb has only an interface that any device may have: such a one is taken from these makers
# alone (idVendor: Google, Samsung). Every phone that has switched to Android Auto has Google's.
IVX_AA_PHONE_MAKERS ?= "18d1|04e8"
IVX_LOG_FILES ??= ""
IVX_LOG_LIMIT ??= ""
do_install() {
    install -D -m 0644 -t ${D}${systemd_system_unitdir} ${S}/ivx-android-auto.service ${S}/ivx-android-auto-bridge.service ${S}/ivx-android-auto-engine.service
    sed -i -e 's|@DECODER@|${IVX_AA_DECODER}|' -e 's|@CONVERT@|${IVX_AA_CONVERT}|' ${D}${systemd_system_unitdir}/ivx-android-auto-bridge.service
    install -D -m 0644 -t ${D}${sysconfdir}/ivx/services.d ${S}/android-auto.yaml
    install -D -m 0644 ${S}/ivx-android-auto.conf ${D}${nonarch_libdir}/tmpfiles.d/ivx-android-auto.conf
    install -d ${D}${nonarch_base_libdir}/udev/rules.d
    sed 's/@MAKERS@/${IVX_AA_PHONE_MAKERS}/' ${S}/70-ivx-android-auto.rules.in > ${D}${nonarch_base_libdir}/udev/rules.d/70-ivx-android-auto.rules
    chmod 0644 ${D}${nonarch_base_libdir}/udev/rules.d/70-ivx-android-auto.rules
    # The process's log, in a build with log files (meta-ivx, ivx-plugin-interface.bbclass): the lines of ivx-hmi's plugins/tree.cmake, ivx_plugin_unit_log.
    if [ "${IVX_LOG_FILES}" = 1 ]; then
        install -d ${D}${systemd_system_unitdir}/ivx-android-auto.service.d
        printf '[Service]\nLogsDirectory=ivx-android-auto\nLogsDirectoryMode=0750\nEnvironment="THEIA_LOGGER=file:/var/log/ivx-android-auto/ivx-android-auto.log%s"\n' '${IVX_LOG_LIMIT}' \
            > ${D}${systemd_system_unitdir}/ivx-android-auto.service.d/ivx-log.conf
        chmod 0644 ${D}${systemd_system_unitdir}/ivx-android-auto.service.d/ivx-log.conf
    fi
}
PACKAGE_ARCH = "${MACHINE_ARCH}"
SYSTEMD_SERVICE:${PN} = "ivx-android-auto.service ivx-android-auto-bridge.service ivx-android-auto-engine.service"
FILES:${PN} += "${systemd_system_unitdir}/ivx-android-auto.service.d ${sysconfdir}/ivx/services.d/android-auto.yaml ${nonarch_libdir}/tmpfiles.d/ivx-android-auto.conf ${nonarch_base_libdir}/udev/rules.d"
# What the bridge asks GStreamer for by name; the decoder is the board's.
RDEPENDS:${PN} = "ivx-service-users gstreamer1.0-plugins-base-app gstreamer1.0-plugins-base-videoconvertscale \
                  gstreamer1.0-plugins-base-audioconvert gstreamer1.0-plugins-base-audioresample gstreamer1.0-plugins-bad-videoparsersbad gstreamer1.0-pipewire"
