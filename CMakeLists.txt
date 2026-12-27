# For an image: a build with the target's own SDK, against a checkout of ivx-hmi (-DIVX_HMI). The engine and the bridge have their own.
cmake_minimum_required(VERSION 3.25)
project(ivx_plugin_android_auto LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_SKIP_RPATH ON)
find_package(TheiaNode CONFIG REQUIRED)
find_package(Qt6 6.12 REQUIRED COMPONENTS Core)
include(GNUInstallDirs)
add_subdirectory(${IVX_HMI}/plugins/common ${CMAKE_BINARY_DIR}/plugins_common)
include(${IVX_HMI}/plugins/plugin.cmake)
ivx_plugin(android-auto PACKAGE android_auto NODE AndroidAuto QML AndroidAuto.View IMPORTS ivx_plugin
           UNITS yocto/recipes-ivx/ivx-android-auto/files/ivx-android-auto.service)
