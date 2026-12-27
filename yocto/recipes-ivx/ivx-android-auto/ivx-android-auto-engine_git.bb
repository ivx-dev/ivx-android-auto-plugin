SUMMARY = "Android Auto's engine: OpenAutoCore with IVX's patches, and its way to a phone on the cable"
LICENSE = "GPL-3.0-only"
LIC_FILES_CHKSUM = "file://${UNPACKDIR}/engine/LICENSE;md5=1ebbd3e34237af26da5dc08a4e440464"
require ivx-android-auto.inc
PV = "0.1+git"
PROGRAM = "openautocore"
SRC_URI += "git://github.com/buzzcola3/OpenAutoCore.git;protocol=https;nobranch=1;name=engine;destsuffix=engine \
            file://ivx-android-auto-engine.service file://70-ivx-android-auto.rules.in file://ivx-android-auto.conf"
SRCREV_FORMAT = "own_engine_transport"
# engine/PIN's, and the build fails when that names another.
SRCREV_engine = "50e89c4085f6628c01fd6ef80aedcc28f3101d09"
OECMAKE_SOURCEPATH = "${S}/engine"
EXTRA_OECMAKE += "-DENGINE=${UNPACKDIR}/engine"
DEPENDS += "protobuf protobuf-native openssl libusb1 ell nlohmann-json"

prepare_engine() {
    grep -qx "commit ${SRCREV_engine}" ${S}/engine/PIN || bbfatal "engine/PIN names another commit than SRCREV_engine"
    ${S}/engine/apply.sh ${UNPACKDIR}/engine
}
do_patch[postfuncs] += "prepare_engine"
LOOKED_AT = "${UNPACKDIR}/engine"

# A phone that offers neither photographs nor adb has only an interface that any device may have: such a one is taken from these makers
# alone (idVendor: Google, Samsung). Every phone that has switched to Android Auto has Google's.
IVX_AA_PHONE_MAKERS ?= "18d1|04e8"
do_install:append() {
    install -D -m 0644 -t ${D}${systemd_system_unitdir} ${UNPACKDIR}/ivx-android-auto-engine.service
    install -D -m 0644 ${UNPACKDIR}/ivx-android-auto.conf ${D}${nonarch_libdir}/tmpfiles.d/ivx-android-auto.conf
    install -d ${D}${nonarch_base_libdir}/udev/rules.d
    sed 's/@MAKERS@/${IVX_AA_PHONE_MAKERS}/' ${UNPACKDIR}/70-ivx-android-auto.rules.in > ${D}${nonarch_base_libdir}/udev/rules.d/70-ivx-android-auto.rules
    chmod 0644 ${D}${nonarch_base_libdir}/udev/rules.d/70-ivx-android-auto.rules
}
PACKAGE_ARCH = "${MACHINE_ARCH}"
SYSTEMD_SERVICE:${PN} = "ivx-android-auto-engine.service"
FILES:${PN} += "${nonarch_libdir}/tmpfiles.d/ivx-android-auto.conf ${nonarch_base_libdir}/udev/rules.d"
RDEPENDS:${PN} = "ivx-service-users"
DEBUG_PREFIX_MAP:append = " -ffile-prefix-map=${UNPACKDIR}/engine=${TARGET_DBGSRC_DIR}/engine"
