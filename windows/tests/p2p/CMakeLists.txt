cmake_minimum_required(VERSION 3.20)
project(sailframe_p2p_audit LANGUAGES CXX)
if(NOT WIN32 OR NOT MSVC)
  message(FATAL_ERROR "These offline tests use the Windows x64 MiniRTC SDK.")
endif()

set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded")
add_compile_options(/utf-8)
add_compile_definitions(UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00)
enable_testing()
get_filename_component(SAILFRAME_WINDOWS "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
include("${SAILFRAME_WINDOWS}/sdk/MiniRTC.cmake")

# No peer creation, login, screen capture, or device access. Exercise the real
# Room callbacks with synthetic reports instead of contacting signaling/TURN.
add_executable(p2p_room_contract room_contract.cpp
  "${SAILFRAME_WINDOWS}/host/room.cpp"
  "${SAILFRAME_WINDOWS}/host/identity.cpp")
target_include_directories(p2p_room_contract PRIVATE "${SAILFRAME_WINDOWS}")
target_link_libraries(p2p_room_contract PRIVATE sailframe_rtc crypt32 shell32 ole32)
add_test(NAME p2p_room_contract COMMAND p2p_room_contract)

# Inspect the GObject type, not an ICE agent instance: no sockets or candidate
# gathering. Headers must correspond to the nice.lib exported by this SDK.
set(_default_xmake_pkg_root "$ENV{XMAKE_GLOBALDIR}/.xmake/packages")
if(NOT EXISTS "${_default_xmake_pkg_root}")
  set(_default_xmake_pkg_root "$ENV{USERPROFILE}/.xmake/packages")
endif()
set(SAILFRAME_PACKAGE_ROOT "${_default_xmake_pkg_root}" CACHE PATH
    "Installed dependency headers matching the exported Windows SDK")
file(GLOB glib_headers "${SAILFRAME_PACKAGE_ROOT}/g/glib/*/*/include/glib-2.0")
file(GLOB glib_config "${SAILFRAME_PACKAGE_ROOT}/g/glib/*/*/lib/glib-2.0/include")
file(GLOB nice_headers "${SAILFRAME_PACKAGE_ROOT}/l/libnice/*/*/include")
find_path(SAILFRAME_GLIB_INCLUDE glib.h HINTS ${glib_headers} REQUIRED)
find_path(SAILFRAME_GLIB_CONFIG_INCLUDE glibconfig.h HINTS ${glib_config} REQUIRED)
find_path(SAILFRAME_NICE_INCLUDE nice/agent.h HINTS ${nice_headers} REQUIRED)
add_executable(p2p_ice_capabilities ice_capabilities.cpp)
target_include_directories(p2p_ice_capabilities PRIVATE
  "${SAILFRAME_GLIB_INCLUDE}" "${SAILFRAME_GLIB_CONFIG_INCLUDE}" "${SAILFRAME_NICE_INCLUDE}")
target_link_libraries(p2p_ice_capabilities PRIVATE sailframe_rtc)
add_test(NAME p2p_ice_capabilities COMMAND p2p_ice_capabilities)
set_tests_properties(p2p_room_contract p2p_ice_capabilities PROPERTIES TIMEOUT 10)
