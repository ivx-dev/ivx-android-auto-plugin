# What the engine's and the bridge's recipes share: this repository, and the transport between the two, which both link.
# Each makes one program and no more: the plugin's package has both (ivx-plugin-android-auto), so that an update of the plugin brings them.
# What starts them is of the car: ivx-android-auto-system.
HOMEPAGE = "https://github.com/ivx-dev/ivx-android-auto-plugin"
IVX_ANDROID_AUTO_GIT ??= "github.com/ivx-dev/ivx-android-auto-plugin.git"
IVX_ANDROID_AUTO_PROTOCOL ??= "https"
IVX_ANDROID_AUTO_BRANCH ??= "main"
# SRCREV_own is the image's. The transport's commit is that of its v0.0.28, which upstream's MODULE.bazel names.
SRC_URI = "git://${IVX_ANDROID_AUTO_GIT};protocol=${IVX_ANDROID_AUTO_PROTOCOL};branch=${IVX_ANDROID_AUTO_BRANCH};name=own;destsuffix=own \
           git://github.com/buzzcola3/OpenAutoTransport.git;protocol=https;nobranch=1;name=transport;destsuffix=transport"
SRCREV_transport = "fc30ae9f44e22500d48fa61b7049ad99d97df59e"
S = "${UNPACKDIR}/own"

inherit cmake pkgconfig
DEPENDS = "capnproto capnproto-native boost"
EXTRA_OECMAKE += "-DTRANSPORT=${UNPACKDIR}/transport"

prepare_transport() {
    for patch in ${S}/engine/patches/transport/*.patch; do
        git -C ${UNPACKDIR}/transport apply --whitespace=nowarn $patch
    done
}
do_patch[postfuncs] += "prepare_transport"

# Of upstream's engine a private key is public (engine/strip-credential.py): not in what we build, in no binary (IVX-PRJ-001 §0).
LOOKED_AT = "${S}/engine"
no_credential() {
    ${S}/engine/check-no-credential.sh ${LOOKED_AT} ${B}/${PROGRAM}
}
do_compile[postfuncs] += "no_credential"

DEBUG_PREFIX_MAP:append = " -ffile-prefix-map=${UNPACKDIR}/transport=${TARGET_DBGSRC_DIR}/transport"
FILES:${PN} += "${libexecdir}/ivx-android-auto"
# For the plugin's recipe, which strips it
SYSROOT_DIRS += "${libexecdir}/ivx-android-auto"
INHIBIT_SYSROOT_STRIP = "1"
