SUMMARY = "The phone's Android Auto on the car's screen: process and view"
HOMEPAGE = "https://github.com/ivx-dev/ivx-android-auto-plugin"
# The manager and its view are Apache-2.0 and link nothing of the engine's (README.md); the engine and the bridge are GPL-3.0.
LICENSE = "Apache-2.0 & GPL-3.0-only & GPL-3.0-or-later"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/Apache-2.0;md5=89aea4e17d99a7cacdbeed46a0096b10 file://LICENSE;md5=1ebbd3e34237af26da5dc08a4e440464"
PV = "0.1+git"

IVX_ANDROID_AUTO_GIT ??= "github.com/ivx-dev/ivx-android-auto-plugin.git"
IVX_ANDROID_AUTO_PROTOCOL ??= "https"
IVX_ANDROID_AUTO_BRANCH ??= "main"
# SRCREV_own and SRCREV_hmi are the image's. That of hmi is the image's own commit of ivx-hmi: IVI Core refuses a view of another interface.
SRC_URI = "git://${IVX_ANDROID_AUTO_GIT};protocol=${IVX_ANDROID_AUTO_PROTOCOL};branch=${IVX_ANDROID_AUTO_BRANCH};name=own;destsuffix=own \
           git://github.com/ivx-dev/ivx-hmi.git;protocol=https;branch=main;name=hmi;destsuffix=hmi"
SRCREV_FORMAT = "own_hmi"
S = "${UNPACKDIR}/own"

inherit qt6-cmake pkgconfig python3native ivx-plugin
DEPENDS = "qtbase qtbase-native qtdeclarative qtdeclarative-native theia-node artheia-native nanopb-generator-native protobuf-native nanopb-runtime"
EXTRA_OECMAKE += "-DIVX_HMI=${UNPACKDIR}/hmi"

# The engine and the bridge, each made by its own recipe, are of this package: so an update of the plugin, also one from the marketplace, brings
# all its programs, and no two of different builds meet. Their libraries are named here too, for the package's needs are read from them.
DEPENDS += "ivx-android-auto-engine ivx-android-auto-bridge capnproto boost protobuf openssl libusb1 ell gstreamer1.0 gstreamer1.0-plugins-base"
ITS = "${datadir}/ivx/plugins/android-auto"
do_install:append() {
    # CMake lays the unit too: with it the plugin is none of the supervisor's children. The file itself is ivx-android-auto-system's.
    # So is its log's drop-in, which CMake lays beside it in a build with log files.
    rm ${D}${systemd_system_unitdir}/ivx-android-auto.service
    rm -rf ${D}${systemd_system_unitdir}/ivx-android-auto.service.d
    rmdir -p --ignore-fail-on-non-empty ${D}${systemd_system_unitdir}
    install -m 0755 -t ${D}${libexecdir}/ivx/android-auto ${STAGING_DIR_HOST}${libexecdir}/ivx-android-auto/openautocore ${STAGING_DIR_HOST}${libexecdir}/ivx-android-auto/ivx-prj-bridge
    # GPL-3.0 section 6: the licence, and where the source of these very programs is.
    install -m 0644 ${S}/LICENSE ${D}${ITS}/LICENSE
    sed -e 's/@COMMIT@/${SRCREV_own}/' -e "s/@ENGINE@/$(sed -n 's/^commit //p' ${S}/engine/PIN)/" \
        -e "s/@TRANSPORT@/$(sed -n 's/^SRCREV_transport = "\(.*\)"/\1/p' ${S}/yocto/recipes-ivx/ivx-android-auto/ivx-android-auto.inc)/" ${S}/yocto/SOURCE.in > ${D}${ITS}/SOURCE
    ! grep -qE '@|commit *$' ${D}${ITS}/SOURCE || bbfatal "SOURCE does not say every commit"
    chmod 0644 ${D}${ITS}/SOURCE
}
# Files in the plugin's own places alone. What starts it is ivx-android-auto-system: a bundle brings that.
LICENSE:${PN} = "Apache-2.0 & GPL-3.0-only & GPL-3.0-or-later"
PACKAGES = "${PN}-dbg ${PN}"
FILES:${PN} = "${ITS} ${libexecdir}/ivx/android-auto"
# pipewire-tools: the bridge plays and hears by a process for each stream, pw-play and pw-record.
RDEPENDS:${PN} = "ivx-system-ui ivx-android-auto-system pipewire-tools"
# The view is in the plugin's folder, not below libdir (ivx-hmi ivi-core/README.md).
INSANE_SKIP:${PN} += "libdir"
INSANE_SKIP:${PN}-dbg += "libdir"
DEBUG_PREFIX_MAP:append = " -ffile-prefix-map=${UNPACKDIR}/hmi=${TARGET_DBGSRC_DIR}/hmi"
