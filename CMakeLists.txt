# For an image: a build with the target's own SDK (plugins/plugin.cmake).
include(${CMAKE_SOURCE_DIR}/plugins/plugin.cmake)
ivx_plugin(android-auto PACKAGE android_auto NODE AndroidAuto QML AndroidAuto.View IMPORTS ivx_plugin
           UNITS yocto/recipes-ivx/ivx-android-auto/files/ivx-android-auto.service)
