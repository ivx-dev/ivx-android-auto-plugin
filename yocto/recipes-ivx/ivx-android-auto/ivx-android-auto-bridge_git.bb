SUMMARY = "Android Auto's bridge: the engine's picture for the screen, its sound for the car's audio service"
LICENSE = "GPL-3.0-or-later"
LIC_FILES_CHKSUM = "file://LICENSE;md5=1ebbd3e34237af26da5dc08a4e440464"
require ivx-android-auto.inc
PV = "0.1+git"
PROGRAM = "ivx-prj-bridge"
SRCREV_FORMAT = "own_transport"
OECMAKE_SOURCEPATH = "${S}/bridge"
DEPENDS += "gstreamer1.0 gstreamer1.0-plugins-base"
