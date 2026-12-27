SUMMARY = "The phone's Android Auto on the car's screen: process and view"
HOMEPAGE = "https://github.com/ivx-dev/ivx-android-auto-plugin"
# This process and its view are Apache-2.0 and link nothing of the engine's (README.md); the repository as a whole is GPL-3.0.
LICENSE = "Apache-2.0"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/Apache-2.0;md5=89aea4e17d99a7cacdbeed46a0096b10"
PV = "0.1+git"

IVX_ANDROID_AUTO_GIT ??= "github.com/ivx-dev/ivx-android-auto-plugin.git"
IVX_ANDROID_AUTO_PROTOCOL ??= "https"
IVX_ANDROID_AUTO_BRANCH ??= "main"
# SRCREV_own and SRCREV_hmi are the image's. That of hmi is the image's own commit of ivx-hmi: IVI Core refuses a view of another interface.
SRC_URI = "git://${IVX_ANDROID_AUTO_GIT};protocol=${IVX_ANDROID_AUTO_PROTOCOL};branch=${IVX_ANDROID_AUTO_BRANCH};name=own;destsuffix=own \
           git://github.com/ivx-dev/ivx-hmi.git;protocol=https;branch=main;name=hmi;destsuffix=hmi"
SRCREV_FORMAT = "own_hmi"
S = "${UNPACKDIR}/own"

inherit qt6-cmake pkgconfig python3native systemd ivx-plugin
DEPENDS = "qtbase qtbase-native qtdeclarative qtdeclarative-native theia-node artheia-native nanopb-generator-native protobuf-native nanopb-runtime"
EXTRA_OECMAKE += "-DIVX_HMI=${UNPACKDIR}/hmi"

# The plugin's package has files in the plugin's own places alone. What starts it is of ivx-android-auto-system: a bundle brings that.
SYSTEM = "ivx-android-auto-system"
PACKAGES = "${PN}-dbg ${SYSTEM} ${PN}"
SUMMARY:${SYSTEM} = "What starts the Android Auto plugin, with its engine and its bridge"
FILES:${SYSTEM} = "${systemd_system_unitdir}/ivx-android-auto.service"
SYSTEMD_PACKAGES = "${SYSTEM}"
SYSTEMD_SERVICE:${SYSTEM} = "ivx-android-auto.service"
RDEPENDS:${SYSTEM} = "ivx-service-users ivx-android-auto-engine ivx-android-auto-bridge"
FILES:${PN} = "${datadir}/ivx/plugins/android-auto ${libexecdir}/ivx/android-auto"
RDEPENDS:${PN} = "ivx-system-ui ${SYSTEM}"
# The view is in the plugin's folder, not below libdir (ivx-hmi ivi-core/README.md).
INSANE_SKIP:${PN} += "libdir"
INSANE_SKIP:${PN}-dbg += "libdir"
DEBUG_PREFIX_MAP:append = " -ffile-prefix-map=${UNPACKDIR}/hmi=${TARGET_DBGSRC_DIR}/hmi"
