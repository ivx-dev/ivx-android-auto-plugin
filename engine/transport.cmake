# OpenAutoTransport (GPL-3.0) for a build with the target's own SDK: what its BUILD.bazel makes. TRANSPORT names its source, with
# engine/patches/transport applied. Both ends of a car's transport are of one build: Cap'n Proto is the image's, not Bazel's pin.
set(TRANSPORT "" CACHE PATH "OpenAutoTransport's source, patched")
if(NOT EXISTS ${TRANSPORT}/wire.capnp)
    message(FATAL_ERROR "TRANSPORT names no source of OpenAutoTransport")
endif()
find_package(CapnProto REQUIRED)
find_package(Threads REQUIRED)
# The build machine's own tools: the target's package names none.
find_program(CAPNP capnp REQUIRED)
find_program(CAPNPC_CXX capnpc-c++ REQUIRED)
find_path(BOOST_INTERPROCESS_INCLUDE boost/interprocess/managed_shared_memory.hpp REQUIRED)

# Its headers name one another both ways: <open_auto_transport/...> from outside, "wire.capnp.h" beside them.
set(transport ${CMAKE_CURRENT_BINARY_DIR}/transport/open_auto_transport)
file(COPY ${TRANSPORT}/ DESTINATION ${transport} FILES_MATCHING PATTERN "*.hpp" PATTERN "*.cpp" PATTERN "*.capnp" PATTERN ".git" EXCLUDE)
add_custom_command(OUTPUT ${transport}/wire.capnp.c++ ${transport}/wire.capnp.h DEPENDS ${transport}/wire.capnp WORKING_DIRECTORY ${transport} VERBATIM
    COMMAND ${CAPNP} compile -o${CAPNPC_CXX} --src-prefix=${transport} ${transport}/wire.capnp)
add_library(open_auto_transport STATIC ${transport}/transport.cpp ${transport}/shared_memory/duplex_shm_transport.cpp ${transport}/wire.capnp.c++)
target_include_directories(open_auto_transport PUBLIC ${CMAKE_CURRENT_BINARY_DIR}/transport ${transport} PRIVATE ${BOOST_INTERPROCESS_INCLUDE})
target_link_libraries(open_auto_transport PUBLIC CapnProto::capnp CapnProto::kj Threads::Threads)
