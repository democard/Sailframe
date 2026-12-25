cmake_minimum_required(VERSION 3.20)
project(sailframe_capture LANGUAGES CXX)
if(NOT WIN32)
  message(FATAL_ERROR "The capture pump requires Windows 10 1803 or later.")
endif()

option(SAILFRAME_HOST "Build the foreground Windows host" OFF)
if(SAILFRAME_HOST)
  enable_language(RC)
  set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded")
  add_compile_options($<$<COMPILE_LANGUAGE:CXX>:/utf-8>)
  add_compile_definitions(UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00)
endif()

add_library(sailframe_capture STATIC frame_pump.cpp desktop.cpp)
target_compile_features(sailframe_capture PUBLIC cxx_std_17)
target_include_directories(sailframe_capture PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(sailframe_capture PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00)
target_link_libraries(sailframe_capture PUBLIC d3d11 dxgi)

include(CTest)
if(BUILD_TESTING)
  add_executable(rate_test tests/rate_test.cpp tests/desktop_test.cpp)
  target_compile_definitions(rate_test PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00)
  target_link_libraries(rate_test PRIVATE sailframe_capture)
  add_test(NAME synthetic_rate COMMAND rate_test)
  set_tests_properties(synthetic_rate PROPERTIES TIMEOUT 30)
endif()

if(NOT SAILFRAME_HOST)
  return()
endif()
include(sdk/MiniRTC.cmake)
include(host/server.cmake)

file(GLOB json_paths
  "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/minirtc-sdk/apps/android/.native/packages/n/nlohmann_json/v3.11.3/*/include"
  "$ENV{XMAKE_GLOBALDIR}/.xmake/packages/n/nlohmann_json/v3.11.3/*/include")
find_path(SAILFRAME_JSON_INCLUDE nlohmann/json.hpp HINTS ${json_paths} REQUIRED)
add_library(sailframe_json INTERFACE)
target_include_directories(sailframe_json INTERFACE "${SAILFRAME_JSON_INCLUDE}")
add_subdirectory(input)
add_subdirectory(media)
add_subdirectory(cursor)
add_subdirectory(ui)

add_library(sailframe_host STATIC host/identity.cpp host/network_guard.cpp host/power_control.cpp
                                 host/privacy_screen.cpp host/room.cpp host/protocol.cpp
                                 host/trust.cpp host/diagnostics.cpp host/file_transfer.cpp)
target_include_directories(sailframe_host PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/generated")
target_link_libraries(sailframe_host PUBLIC sailframe_json sailframe_rtc crypt32 bcrypt shell32 ole32 user32 gdi32 iphlpapi advapi32)
add_executable(Sailframe WIN32 host/main.cpp host/session.cpp)
target_link_libraries(Sailframe PRIVATE sailframe_host sailframe_ui sailframe_media sailframe_input sailframe_cursor)
if(MSVC)
  add_compile_options($<$<AND:$<COMPILE_LANGUAGE:CXX>,$<CONFIG:Release>>:/Gy>)
  target_link_options(Sailframe PRIVATE
    "/MANIFESTUAC:level='requireAdministrator' uiAccess='false'"
    $<$<CONFIG:Release>:/OPT:REF>
    $<$<CONFIG:Release>:/OPT:ICF>)
endif()

if(BUILD_TESTING)
  add_executable(diagnostics_test tests/diagnostics_test.cpp host/diagnostics.cpp)
  target_include_directories(diagnostics_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
  target_link_libraries(diagnostics_test PRIVATE sailframe_media shell32)
  add_test(NAME diagnostic_log_contract COMMAND diagnostics_test)

  add_executable(host_test tests/host_test.cpp)
  target_link_libraries(host_test PRIVATE sailframe_host)
  add_test(NAME host_contract COMMAND host_test)
  add_test(NAME device_trust_contract COMMAND host_test device_trust)

  add_executable(file_transfer_test tests/file_transfer_test.cpp)
  target_link_libraries(file_transfer_test PRIVATE sailframe_host)
  add_test(NAME file_transfer_contract COMMAND file_transfer_test)

  add_executable(server_profile_test tests/server_profile_test.cpp)
  target_compile_features(server_profile_test PRIVATE cxx_std_17)
  target_include_directories(server_profile_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/host"
                                                        "${CMAKE_CURRENT_BINARY_DIR}/generated")
  target_link_libraries(server_profile_test PRIVATE sailframe_json)
  add_test(NAME server_profile_contract COMMAND server_profile_test)
  add_test(NAME server_pin_configuration_contract
           COMMAND ${CMAKE_COMMAND} -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/server_pin_configuration_test.cmake)

  add_executable(autostart_test tests/autostart_test.cpp ui/autostart.cpp)
  target_compile_features(autostart_test PRIVATE cxx_std_17)
  target_include_directories(autostart_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
  target_link_libraries(autostart_test PRIVATE shell32 advapi32 ole32 oleaut32 taskschd)
  add_test(NAME autostart_contract COMMAND autostart_test)

  add_executable(local_pair EXCLUDE_FROM_ALL tests/local_pair.cpp)
  target_include_directories(local_pair PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
  target_link_libraries(local_pair PRIVATE sailframe_rtc sailframe_json iphlpapi ws2_32)
endif()
