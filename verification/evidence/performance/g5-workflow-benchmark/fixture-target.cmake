# Load with -DCMAKE_PROJECT_TOP_LEVEL_INCLUDES=/absolute/path/to/fixture-target.cmake
function(add_g5_mixed_fixture)
  add_executable(axiom_g5_mixed_fixture EXCLUDE_FROM_ALL "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/fixture.cpp")
  target_compile_features(axiom_g5_mixed_fixture PRIVATE cxx_std_20)
  target_link_libraries(axiom_g5_mixed_fixture PRIVATE canvas_runtime_semantic canvas_runtime_ink)
  target_include_directories(axiom_g5_mixed_fixture PRIVATE "${CMAKE_SOURCE_DIR}/.deps/nlohmann-json/single_include")
endfunction()
cmake_language(DEFER CALL add_g5_mixed_fixture)
