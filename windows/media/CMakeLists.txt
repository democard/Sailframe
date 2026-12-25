add_library(sailframe_media STATIC screen.cpp nv12.cpp audio_capture.cpp wgc_capture.cpp)
target_link_libraries(sailframe_media PUBLIC sailframe_capture sailframe_rtc PRIVATE user32 ole32)

if(BUILD_TESTING)
  add_executable(media_test media_test.cpp)
  target_link_libraries(media_test PRIVATE sailframe_media)
  add_test(NAME synthetic_video COMMAND media_test)
  set_tests_properties(synthetic_video PROPERTIES TIMEOUT 15)
endif()
