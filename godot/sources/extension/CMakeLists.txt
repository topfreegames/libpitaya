# libpitaya with its libuv and zlib, as static libraries. build.sh calls this. The CMakeLists.txt of the repository is for the libraries of Unity: it knows fewer
# processors, and it links them itself.
cmake_minimum_required(VERSION 3.16)
project(pitaya_godot LANGUAGES C)

get_filename_component(ROOT ../../.. ABSOLUTE)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_C_VISIBILITY_PRESET hidden)

set(BUILD_TESTING OFF CACHE BOOL "")
add_subdirectory(${ROOT}/deps/libuv-1.44.2 libuv EXCLUDE_FROM_ALL)

file(GLOB sources ${ROOT}/src/*.c ${ROOT}/src/tr/uv/*.c ${ROOT}/src/tr/dummy/*.c ${ROOT}/deps/zlib/*.c)
# The functions for C# and for .gz files.
list(FILTER sources EXCLUDE REGEX "pc_unity\\.c$|/zlib/gz[a-z]*\\.c$")
configure_file(${ROOT}/deps/zlib/zconf.h.included zconf.h COPYONLY)

add_library(pitaya STATIC ${sources})
target_include_directories(pitaya PRIVATE ${PITAYA_INCLUDE} ${ROOT}/src ${ROOT}/deps/zlib ${CMAKE_CURRENT_BINARY_DIR} ${OPENSSL_INCLUDE})
if(WIN32)
  # As in libuv: without it, the headers of an old MinGW are the ones for Windows XP.
  target_compile_definitions(pitaya PRIVATE _WIN32_WINNT=0x0602)
else()
  # Without it, zutil.h takes an Apple system for one with no fdopen().
  target_compile_definitions(pitaya PRIVATE HAVE_UNISTD_H)
endif()
target_link_libraries(pitaya PRIVATE uv_a)
