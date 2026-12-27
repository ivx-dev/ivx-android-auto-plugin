SUMMARY = "Android Auto's engine: OpenAutoCore with IVX's patches, and its way to a phone on the cable"
LICENSE = "GPL-3.0-only"
LIC_FILES_CHKSUM = "file://${UNPACKDIR}/engine/LICENSE;md5=1ebbd3e34237af26da5dc08a4e440464"
require ivx-android-auto.inc
PV = "0.1+git"
PROGRAM = "openautocore"
SRC_URI += "git://github.com/buzzcola3/OpenAutoCore.git;protocol=https;nobranch=1;name=engine;destsuffix=engine"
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

DEBUG_PREFIX_MAP:append = " -ffile-prefix-map=${UNPACKDIR}/engine=${TARGET_DBGSRC_DIR}/engine"
