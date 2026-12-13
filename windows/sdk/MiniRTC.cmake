include_guard(GLOBAL)
if(NOT MSVC OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8 OR CMAKE_CXX_COMPILER_ARCHITECTURE_ID MATCHES "ARM")
  message(FATAL_ERROR "Sailframe MiniRTC requires the Windows x64 MSVC toolchain.")
endif()

set(SAILFRAME_RTC_SDK "${CMAKE_CURRENT_LIST_DIR}/build/install" CACHE PATH
    "MiniRTC x64 Release SDK exported by sdk/build.py")
if(NOT EXISTS "${SAILFRAME_RTC_SDK}/links.txt")
  message(FATAL_ERROR "Build the Windows MiniRTC SDK first: see sdk/README.md.")
endif()

# Package archives have explicit relative paths. System libraries use bare names.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${SAILFRAME_RTC_SDK}/links.txt")
file(STRINGS "${SAILFRAME_RTC_SDK}/links.txt" _rtc_libs)
list(TRANSFORM _rtc_libs PREPEND "${SAILFRAME_RTC_SDK}/" REGEX "^lib/")
add_library(sailframe_rtc STATIC IMPORTED GLOBAL)
set_target_properties(sailframe_rtc PROPERTIES
  IMPORTED_LOCATION "${SAILFRAME_RTC_SDK}/lib/minirtc.lib"
  INTERFACE_COMPILE_FEATURES cxx_std_17
  INTERFACE_INCLUDE_DIRECTORIES "${SAILFRAME_RTC_SDK}/include"
  INTERFACE_LINK_LIBRARIES "${_rtc_libs}")
unset(_rtc_libs)
