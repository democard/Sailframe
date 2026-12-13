add_library(sailframe_input STATIC desktop_input.cpp device.cpp)
target_compile_features(sailframe_input PUBLIC cxx_std_17)
target_include_directories(sailframe_input PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_link_libraries(sailframe_input PUBLIC sailframe_json PRIVATE user32)

if(BUILD_TESTING)
  # No real input backend in this executable, even if a test fails.
  add_executable(input_test desktop_input.cpp input_test.cpp)
  target_compile_features(input_test PRIVATE cxx_std_17)
  target_link_libraries(input_test PRIVATE sailframe_json user32)
  add_test(NAME desktop_input COMMAND input_test)
endif()
