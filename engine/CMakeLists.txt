# The engine for a build with the target's own SDK (yocto/). Bazel builds the same from its own BUILD.bazel; the sources are taken by
# folder in both, so a file of upstream's that comes or goes needs no word here.
#   ENGINE: OpenAutoCore as engine/prepare.sh leaves it: the credential cut, the patches applied. TRANSPORT: transport.cmake.
cmake_minimum_required(VERSION 3.22)
project(openautocore LANGUAGES C CXX)
include(GNUInstallDirs)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(ENGINE "" CACHE PATH "OpenAutoCore's source, prepared")
if(NOT EXISTS ${ENGINE}/src/main.cpp)
    message(FATAL_ERROR "ENGINE names no source of OpenAutoCore")
endif()
include(transport.cmake)
find_package(Protobuf CONFIG REQUIRED)
find_program(PROTOC protoc REQUIRED)  # the build machine's
find_package(OpenSSL REQUIRED)
find_package(Boost REQUIRED COMPONENTS log log_setup filesystem)
find_package(nlohmann_json REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(USB REQUIRED IMPORTED_TARGET libusb-1.0)
pkg_check_modules(ELL REQUIRED IMPORTED_TARGET ell)

file(GLOB_RECURSE protos CONFIGURE_DEPENDS ${ENGINE}/protobuf/aap_protobuf/*.proto)
add_library(aap_protobuf STATIC ${protos})
protobuf_generate(TARGET aap_protobuf LANGUAGE cpp IMPORT_DIRS ${ENGINE}/protobuf PROTOC_OUT_DIR ${CMAKE_CURRENT_BINARY_DIR}/pb PROTOC_EXE ${PROTOC})
target_include_directories(aap_protobuf PUBLIC ${CMAKE_CURRENT_BINARY_DIR}/pb)
target_link_libraries(aap_protobuf PUBLIC protobuf::libprotobuf)

file(GLOB_RECURSE sources CONFIGURE_DEPENDS ${ENGINE}/src/*.cpp)
list(FILTER sources EXCLUDE REGEX "\\.ut\\.cpp$|/src/autoapp(/autoapp)?\\.cpp$")
add_executable(openautocore ${sources})
target_include_directories(openautocore PRIVATE ${ENGINE}/include ${ENGINE}/include/Common)
target_compile_definitions(openautocore PRIVATE BOOST_LOG_DYN_LINK)
target_link_libraries(openautocore PRIVATE aap_protobuf open_auto_transport Boost::log Boost::log_setup Boost::filesystem nlohmann_json::nlohmann_json
                      OpenSSL::SSL OpenSSL::Crypto PkgConfig::USB PkgConfig::ELL)
install(TARGETS openautocore RUNTIME DESTINATION ${CMAKE_INSTALL_LIBEXECDIR}/ivx-android-auto)
