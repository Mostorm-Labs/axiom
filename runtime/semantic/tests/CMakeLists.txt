find_package(Python3 REQUIRED COMPONENTS Interpreter)

add_executable(canvas_semantic_types_test semantic_types_test.cpp)

if(CANVAS_SEMANTIC_ENABLE_PROTOBUF)
  configure_file(fc08_preflight.cmake.in fc08_preflight.cmake @ONLY)
  set_property(DIRECTORY APPEND PROPERTY TEST_INCLUDE_FILES
    "${CMAKE_CURRENT_BINARY_DIR}/fc08_preflight.cmake")
  add_custom_target(axiom_fc08_check_inputs
    COMMAND "${Python3_EXECUTABLE}" -B "${PROJECT_SOURCE_DIR}/tools/fc08/check_runtime_inputs.py"
    VERBATIM)
  set(fc08_history_fixture_dir "${CMAKE_CURRENT_BINARY_DIR}/fc08-section-history")
  add_custom_command(
    OUTPUT "${fc08_history_fixture_dir}/prepared"
    BYPRODUCTS
      "${fc08_history_fixture_dir}/frozen-budgets/root-children-65534.seed.pb"
      "${fc08_history_fixture_dir}/frozen-budgets/root-children-65535.seed.pb"
      "${fc08_history_fixture_dir}/frozen-budgets/operation-33554431.pb"
      "${fc08_history_fixture_dir}/frozen-budgets/operation-33554432.pb"
      "${fc08_history_fixture_dir}/frozen-budgets/operation-33554433.pb"
      "${fc08_history_fixture_dir}/h03-input-overlay-v0.1/root-children-65534.pb"
      "${fc08_history_fixture_dir}/h03-input-overlay-v0.1/root-children-65535.pb"
      "${fc08_history_fixture_dir}/h03-input-overlay-v0.1/root-children-65534.seed.pb"
      "${fc08_history_fixture_dir}/h03-input-overlay-v0.1/root-children-65535.seed.pb"
      "${fc08_history_fixture_dir}/h03-input-overlay-v0.1/root-children-65534.reference-u.pb"
      "${fc08_history_fixture_dir}/h03-input-overlay-v0.1/root-children-65535.reference-u.pb"
    COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/fc08/materialize_section_history_inputs.py"
            --output "${fc08_history_fixture_dir}"
    COMMAND "${CMAKE_COMMAND}" -E touch "${fc08_history_fixture_dir}/prepared"
    DEPENDS
      "${PROJECT_SOURCE_DIR}/tools/fc08/materialize_section_history_inputs.py"
      "${PROJECT_SOURCE_DIR}/tools/fc08/section_c_h03_inputs.py"
      "${PROJECT_SOURCE_DIR}/tests/fc08/reference/fixtures.py"
      "${PROJECT_SOURCE_DIR}/tests/fc08/reference/oracles.py"
      "${PROJECT_SOURCE_DIR}/tests/fc08/reference/wire.py"
      "${PROJECT_SOURCE_DIR}/tests/fc08/fixtures/field-table.json"
      "${PROJECT_SOURCE_DIR}/tests/fc08/fixtures/corpus-manifest.json"
      "${PROJECT_SOURCE_DIR}/tests/fc08/fixtures/input-overlay.json"
    VERBATIM)
  add_custom_target(axiom_fc08_section_history_inputs DEPENDS "${fc08_history_fixture_dir}/prepared")
  add_dependencies(axiom_fc08_section_history_inputs axiom_fc08_check_inputs)

  add_executable(axiom_fc08_section_history_tests fc08_section_history_test.cpp
    ../../interaction/src/editor_history.cpp ../../interaction/src/undoable_command.cpp)
  target_link_libraries(axiom_fc08_section_history_tests PRIVATE canvas_runtime_semantic GTest::gtest_main protobuf::libprotobuf)
  target_include_directories(axiom_fc08_section_history_tests PRIVATE
    "${PROJECT_SOURCE_DIR}/.deps/nlohmann-json/single_include"
    "${PROJECT_SOURCE_DIR}/runtime/interaction/include" "${PROJECT_SOURCE_DIR}/runtime/interaction/src"
    ${CMAKE_CURRENT_BINARY_DIR}/../generated ${CMAKE_CURRENT_SOURCE_DIR}/../src)
  add_dependencies(axiom_fc08_section_history_tests axiom_fc08_section_history_inputs)
  target_compile_definitions(axiom_fc08_section_history_tests PRIVATE
    AXIOM_SOURCE_ROOT="${PROJECT_SOURCE_DIR}"
    AXIOM_FC08_HISTORY_FIXTURE_DIR="${fc08_history_fixture_dir}")
  if(MSVC)
    target_compile_options(axiom_fc08_section_history_tests PRIVATE /W4 /permissive- /WX /EHsc)
  else()
    target_compile_options(axiom_fc08_section_history_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
  endif()
  include(GoogleTest)
  gtest_discover_tests(axiom_fc08_section_history_tests TEST_PREFIX "fc08.section_c." NO_PRETTY_VALUES)
  add_executable(axiom_fc08_section_history_allocation_tests fc08_section_history_allocation_test.cpp
    ../../interaction/src/editor_history.cpp ../../interaction/src/undoable_command.cpp)
  add_dependencies(axiom_fc08_section_history_allocation_tests axiom_fc08_check_inputs)
  target_link_libraries(axiom_fc08_section_history_allocation_tests PRIVATE canvas_runtime_semantic GTest::gtest_main protobuf::libprotobuf)
  target_include_directories(axiom_fc08_section_history_allocation_tests PRIVATE
    "${PROJECT_SOURCE_DIR}/.deps/nlohmann-json/single_include"
    "${PROJECT_SOURCE_DIR}/runtime/interaction/include" "${PROJECT_SOURCE_DIR}/runtime/interaction/src"
    ${CMAKE_CURRENT_BINARY_DIR}/../generated ${CMAKE_CURRENT_SOURCE_DIR}/../src)
  target_compile_definitions(axiom_fc08_section_history_allocation_tests PRIVATE AXIOM_SOURCE_ROOT="${PROJECT_SOURCE_DIR}")
  if(MSVC)
    target_compile_options(axiom_fc08_section_history_allocation_tests PRIVATE /W4 /permissive- /WX /EHsc)
  else()
    target_compile_options(axiom_fc08_section_history_allocation_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
  endif()
  include(GoogleTest)
  gtest_discover_tests(axiom_fc08_section_history_allocation_tests TEST_PREFIX "fc08.section_c_allocation." NO_PRETTY_VALUES)
  add_executable(axiom_fc08_section_operation_tests fc08_section_operation_test.cpp fc08_section_safety_test.cpp)
  add_dependencies(axiom_fc08_section_operation_tests axiom_fc08_check_inputs)
  target_link_libraries(axiom_fc08_section_operation_tests PRIVATE canvas_runtime_semantic GTest::gtest_main protobuf::libprotobuf)
  target_include_directories(axiom_fc08_section_operation_tests PRIVATE
    "${PROJECT_SOURCE_DIR}/.deps/nlohmann-json/single_include"
    ${CMAKE_CURRENT_BINARY_DIR}/../generated ${CMAKE_CURRENT_SOURCE_DIR}/../src)
  target_compile_definitions(axiom_fc08_section_operation_tests PRIVATE AXIOM_SOURCE_ROOT="${PROJECT_SOURCE_DIR}")
  if(MSVC)
    target_compile_options(axiom_fc08_section_operation_tests PRIVATE /W4 /permissive- /WX /EHsc)
  else()
    target_compile_options(axiom_fc08_section_operation_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
  endif()
  include(GoogleTest)
  gtest_discover_tests(axiom_fc08_section_operation_tests TEST_PREFIX "fc08.section_b." NO_PRETTY_VALUES)
  add_executable(axiom_fc08_section_allocation_tests fc08_section_allocation_test.cpp)
  add_dependencies(axiom_fc08_section_allocation_tests axiom_fc08_check_inputs)
  target_link_libraries(axiom_fc08_section_allocation_tests PRIVATE canvas_runtime_semantic GTest::gtest_main)
  target_include_directories(axiom_fc08_section_allocation_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src)
  if(MSVC)
    target_compile_options(axiom_fc08_section_allocation_tests PRIVATE /W4 /permissive- /WX /EHsc)
  else()
    target_compile_options(axiom_fc08_section_allocation_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
  endif()
  gtest_discover_tests(axiom_fc08_section_allocation_tests TEST_PREFIX "fc08.section_b." PROPERTIES TIMEOUT 30)
  add_executable(axiom_fc08_section_codec_tests fc08_section_codec_test.cpp)
  add_dependencies(axiom_fc08_section_codec_tests axiom_fc08_check_inputs)
  target_link_libraries(axiom_fc08_section_codec_tests PRIVATE canvas_runtime_semantic GTest::gtest_main protobuf::libprotobuf)
  target_include_directories(axiom_fc08_section_codec_tests PRIVATE
    "${PROJECT_SOURCE_DIR}/.deps/nlohmann-json/single_include"
    ${CMAKE_CURRENT_BINARY_DIR}/../generated)
  target_compile_definitions(axiom_fc08_section_codec_tests PRIVATE AXIOM_SOURCE_ROOT="${PROJECT_SOURCE_DIR}")
  if(MSVC)
    target_compile_options(axiom_fc08_section_codec_tests PRIVATE /W4 /permissive- /WX /EHsc)
  else()
    target_compile_options(axiom_fc08_section_codec_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
  endif()
  include(GoogleTest)
  gtest_discover_tests(axiom_fc08_section_codec_tests TEST_PREFIX "fc08.section_a." NO_PRETTY_VALUES)
endif()
target_link_libraries(canvas_semantic_types_test PRIVATE canvas_runtime_semantic GTest::gtest_main)

if(MSVC)
  target_compile_options(canvas_semantic_types_test PRIVATE /W4 /permissive- /WX /EHsc)
else()
  target_compile_options(canvas_semantic_types_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()

include(GoogleTest)
gtest_discover_tests(canvas_semantic_types_test)

add_executable(canvas_semantic_codec_test codec_test.cpp codec_negative_test.cpp)
target_link_libraries(canvas_semantic_codec_test PRIVATE canvas_runtime_semantic GTest::gtest_main)

if(MSVC)
  target_compile_options(canvas_semantic_codec_test PRIVATE /W4 /permissive- /WX /EHsc)
else()
  target_compile_options(canvas_semantic_codec_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()

gtest_discover_tests(canvas_semantic_codec_test)

add_executable(canvas_semantic_brush_engine_codec_test brush_engine_codec_test.cpp)
target_link_libraries(canvas_semantic_brush_engine_codec_test PRIVATE canvas_runtime_semantic GTest::gtest_main)
if(MSVC)
  target_compile_options(canvas_semantic_brush_engine_codec_test PRIVATE /W4 /permissive- /WX /EHsc)
else()
  target_compile_options(canvas_semantic_brush_engine_codec_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
gtest_discover_tests(canvas_semantic_brush_engine_codec_test TEST_PREFIX "brush_engine_codec.")

add_executable(canvas_semantic_brush_snapshot_v2_test brush_snapshot_v2_test.cpp)
target_link_libraries(canvas_semantic_brush_snapshot_v2_test PRIVATE canvas_runtime_semantic GTest::gtest_main)
if(CANVAS_SEMANTIC_ENABLE_PROTOBUF)
  target_link_libraries(canvas_semantic_brush_snapshot_v2_test PRIVATE protobuf::libprotobuf)
endif()
if(MSVC)
  target_compile_options(canvas_semantic_brush_snapshot_v2_test PRIVATE /W4 /permissive- /WX /EHsc)
else()
  target_compile_options(canvas_semantic_brush_snapshot_v2_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
gtest_discover_tests(canvas_semantic_brush_snapshot_v2_test TEST_PREFIX "brush_snapshot_v2.")

add_executable(canvas_semantic_codec_operation_ingress_test codec_operation_ingress_test.cpp)
target_link_libraries(canvas_semantic_codec_operation_ingress_test
  PRIVATE canvas_runtime_semantic GTest::gtest_main)
if(CANVAS_SEMANTIC_ENABLE_PROTOBUF)
  target_link_libraries(canvas_semantic_codec_operation_ingress_test PRIVATE protobuf::libprotobuf)
  target_include_directories(canvas_semantic_codec_operation_ingress_test PRIVATE
    ${CMAKE_CURRENT_BINARY_DIR}/../generated)
endif()
if(MSVC)
  target_compile_options(canvas_semantic_codec_operation_ingress_test PRIVATE /W4 /permissive- /WX /EHsc)
else()
  target_compile_options(canvas_semantic_codec_operation_ingress_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
gtest_discover_tests(canvas_semantic_codec_operation_ingress_test TEST_PREFIX "codec_operation_ingress.")

add_executable(canvas_semantic_g1_06_snapshot_test
  g1_06_snapshot_test.cpp
  ../tools/g1_06_projection.cpp)
target_link_libraries(canvas_semantic_g1_06_snapshot_test PRIVATE canvas_runtime_semantic GTest::gtest_main)
target_include_directories(canvas_semantic_g1_06_snapshot_test PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}/../src
  ${CMAKE_CURRENT_SOURCE_DIR}/../tools
  ${PROJECT_SOURCE_DIR}/.deps/nlohmann-json/single_include)
if(MSVC)
  target_compile_options(canvas_semantic_g1_06_snapshot_test PRIVATE /W4 /permissive- /WX /EHsc)
else()
  target_compile_options(canvas_semantic_g1_06_snapshot_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
gtest_discover_tests(canvas_semantic_g1_06_snapshot_test)

add_executable(canvas_semantic_g1_06_snapshot_bootstrap_test
  g1_06_snapshot_bootstrap_test.cpp
  ../tools/g1_06_projection.cpp)
target_link_libraries(canvas_semantic_g1_06_snapshot_bootstrap_test PRIVATE canvas_runtime_semantic GTest::gtest_main)
target_include_directories(canvas_semantic_g1_06_snapshot_bootstrap_test PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}/../src
  ${CMAKE_CURRENT_SOURCE_DIR}/../tools
  ${PROJECT_SOURCE_DIR}/.deps/nlohmann-json/single_include)
if(MSVC)
  target_compile_options(canvas_semantic_g1_06_snapshot_bootstrap_test PRIVATE /W4 /permissive- /WX /EHsc)
else()
  target_compile_options(canvas_semantic_g1_06_snapshot_bootstrap_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
gtest_discover_tests(canvas_semantic_g1_06_snapshot_bootstrap_test TEST_PREFIX "g1_06_snapshot_bootstrap.")

add_executable(canvas_semantic_g1_07_replay_inspector_test
  g1_07_replay_inspector_test.cpp
  ../tools/g1_07_replay_inspector.cpp
  ../tools/g1_07_replay_corpus.cpp
  ../tools/g1_06_projection.cpp
  ../tools/g1_06_digest.cpp)
target_link_libraries(canvas_semantic_g1_07_replay_inspector_test
  PRIVATE canvas_runtime_semantic GTest::gtest_main)
if(CANVAS_SEMANTIC_ENABLE_PROTOBUF)
  target_link_libraries(canvas_semantic_g1_07_replay_inspector_test PRIVATE protobuf::libprotobuf)
endif()
target_include_directories(canvas_semantic_g1_07_replay_inspector_test PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}/../src
  ${CMAKE_CURRENT_SOURCE_DIR}/../tools
  ${PROJECT_SOURCE_DIR}/.deps/nlohmann-json/single_include)
if(CANVAS_SEMANTIC_ENABLE_PROTOBUF)
  target_include_directories(canvas_semantic_g1_07_replay_inspector_test PRIVATE
    ${CMAKE_CURRENT_BINARY_DIR}/../generated)
endif()
if(MSVC)
  target_compile_options(canvas_semantic_g1_07_replay_inspector_test PRIVATE /W4 /permissive- /WX /EHsc)
else()
  target_compile_options(canvas_semantic_g1_07_replay_inspector_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
gtest_discover_tests(canvas_semantic_g1_07_replay_inspector_test TEST_PREFIX "g1_07_replay_inspector.")

if(NOT TARGET canvas_semantic_g1_07_replay_inspector)
  add_executable(canvas_semantic_g1_07_replay_inspector
    ../tools/g1_07_replay_inspector_main.cpp
    ../tools/g1_07_replay_inspector.cpp
    ../tools/g1_07_replay_corpus.cpp
    ../tools/g1_06_projection.cpp
    ../tools/g1_06_digest.cpp)
  target_link_libraries(canvas_semantic_g1_07_replay_inspector
    PRIVATE canvas_runtime_semantic)
  target_include_directories(canvas_semantic_g1_07_replay_inspector PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../tools
    ${CMAKE_CURRENT_SOURCE_DIR}/../src
    ${PROJECT_SOURCE_DIR}/.deps/nlohmann-json/single_include)
  if(MSVC)
    target_compile_options(canvas_semantic_g1_07_replay_inspector PRIVATE /W4 /permissive- /WX /EHsc)
  else()
    target_compile_options(canvas_semantic_g1_07_replay_inspector PRIVATE -Wall -Wextra -Wpedantic -Werror)
  endif()
endif()

add_executable(canvas_semantic_g1_07_replay_inspector_cli_test
  g1_07_replay_inspector_cli_test.cpp
  ../tools/g1_07_replay_inspector.cpp
  ../tools/g1_07_replay_corpus.cpp
  ../tools/g1_06_projection.cpp
  ../tools/g1_06_digest.cpp)
target_link_libraries(canvas_semantic_g1_07_replay_inspector_cli_test
  PRIVATE canvas_runtime_semantic GTest::gtest_main)
target_include_directories(canvas_semantic_g1_07_replay_inspector_cli_test PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}/../src
  ${CMAKE_CURRENT_SOURCE_DIR}/../tools
  ${PROJECT_SOURCE_DIR}/.deps/nlohmann-json/single_include)
target_compile_definitions(canvas_semantic_g1_07_replay_inspector_cli_test PRIVATE
  G1_07_REPLAY_INSPECTOR_BINARY_PATH="$<TARGET_FILE:canvas_semantic_g1_07_replay_inspector>")
add_dependencies(canvas_semantic_g1_07_replay_inspector_cli_test
  canvas_semantic_g1_07_replay_inspector)
if(MSVC)
  target_compile_options(canvas_semantic_g1_07_replay_inspector_cli_test PRIVATE /W4 /permissive- /WX /EHsc)
else()
  target_compile_options(canvas_semantic_g1_07_replay_inspector_cli_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
gtest_discover_tests(canvas_semantic_g1_07_replay_inspector_cli_test TEST_PREFIX "g1_07_replay_inspector_cli.")

add_executable(canvas_semantic_g1_08_reference_differential_test
  g1_08_reference_differential_test.cpp
  ../tools/g1_07_replay_inspector.cpp
  ../tools/g1_07_replay_corpus.cpp
  ../tools/g1_06_projection.cpp
  ../tools/g1_06_digest.cpp)
target_link_libraries(canvas_semantic_g1_08_reference_differential_test
  PRIVATE canvas_runtime_semantic GTest::gtest_main)
target_include_directories(canvas_semantic_g1_08_reference_differential_test PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}/../src
  ${CMAKE_CURRENT_SOURCE_DIR}/../tools
  ${PROJECT_SOURCE_DIR}/.deps/nlohmann-json/single_include)
if(MSVC)
  target_compile_options(canvas_semantic_g1_08_reference_differential_test PRIVATE /W4 /permissive- /WX /EHsc)
else()
  target_compile_options(canvas_semantic_g1_08_reference_differential_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
gtest_discover_tests(canvas_semantic_g1_08_reference_differential_test TEST_PREFIX "g1_08_correctness.")

add_executable(canvas_semantic_g1_08_locality_test
  g1_08_locality_test.cpp
  ../tools/g1_08_locality_workload.cpp)
target_link_libraries(canvas_semantic_g1_08_locality_test PRIVATE canvas_runtime_semantic GTest::gtest_main)
target_include_directories(canvas_semantic_g1_08_locality_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src)
if(MSVC)
  target_compile_options(canvas_semantic_g1_08_locality_test PRIVATE /W4 /permissive- /WX /EHsc)
else()
  target_compile_options(canvas_semantic_g1_08_locality_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
gtest_discover_tests(canvas_semantic_g1_08_locality_test TEST_PREFIX "g1_08_locality.")

add_executable(canvas_semantic_normalization_test normalization_test.cpp)
target_link_libraries(canvas_semantic_normalization_test PRIVATE canvas_runtime_semantic GTest::gtest_main)

if(MSVC)
  target_compile_options(canvas_semantic_normalization_test PRIVATE /W4 /permissive- /WX /EHsc)
else()
  target_compile_options(canvas_semantic_normalization_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()

gtest_discover_tests(canvas_semantic_normalization_test)

add_executable(canvas_semantic_envelope_validation_test envelope_validation_test.cpp)
target_link_libraries(canvas_semantic_envelope_validation_test PRIVATE canvas_runtime_semantic GTest::gtest_main)

if(MSVC)
  target_compile_options(canvas_semantic_envelope_validation_test PRIVATE /W4 /permissive- /WX /EHsc)
else()
  target_compile_options(canvas_semantic_envelope_validation_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()

gtest_discover_tests(canvas_semantic_envelope_validation_test)

set(standalone_validation_sources
  ../src/container_operation_validation.cpp
  ../src/managed_fonts.cpp
  ../src/resource_manifest.cpp
  ../src/sha256_internal.cpp
  ../src/table_cell_text.cpp)

# Compile the stateless validator directly for this contract test. This target
# intentionally does not link canvas_runtime_semantic, reference/indexed object
# stores, or mutation helpers.
add_executable(canvas_semantic_payload_structure_test
  payload_structure_test.cpp
  ../src/validator.cpp
  ${standalone_validation_sources})
target_include_directories(canvas_semantic_payload_structure_test
  PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../include ${CMAKE_CURRENT_BINARY_DIR}/..)
target_link_libraries(canvas_semantic_payload_structure_test
  PRIVATE canvas_runtime_foundation GTest::gtest_main)

if(MSVC)
  target_compile_options(canvas_semantic_payload_structure_test PRIVATE /W4 /permissive- /WX /EHsc)
else()
  target_compile_options(canvas_semantic_payload_structure_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()

gtest_discover_tests(canvas_semantic_payload_structure_test)

add_executable(canvas_semantic_g1_04_c_geometry_overflow_source_test
  g1_04_c_geometry_overflow_source_test.cpp
  ${standalone_validation_sources})
target_include_directories(canvas_semantic_g1_04_c_geometry_overflow_source_test
  PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../include ${CMAKE_CURRENT_BINARY_DIR}/..)
target_link_libraries(canvas_semantic_g1_04_c_geometry_overflow_source_test
  PRIVATE canvas_runtime_foundation GTest::gtest_main)

if(MSVC)
  target_compile_options(canvas_semantic_g1_04_c_geometry_overflow_source_test PRIVATE /W4 /permissive- /WX /EHsc)
else()
  target_compile_options(canvas_semantic_g1_04_c_geometry_overflow_source_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()

gtest_discover_tests(canvas_semantic_g1_04_c_geometry_overflow_source_test)

add_executable(canvas_semantic_leaf_structure_validation_test
  leaf_structure_validation_test.cpp
  ../src/validator.cpp
  ${standalone_validation_sources})
target_include_directories(canvas_semantic_leaf_structure_validation_test
  PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../include ${CMAKE_CURRENT_BINARY_DIR}/..)
target_link_libraries(canvas_semantic_leaf_structure_validation_test
  PRIVATE canvas_runtime_foundation GTest::gtest_main)

if(MSVC)
  target_compile_options(canvas_semantic_leaf_structure_validation_test PRIVATE /W4 /permissive- /WX /EHsc)
else()
  target_compile_options(canvas_semantic_leaf_structure_validation_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()

gtest_discover_tests(canvas_semantic_leaf_structure_validation_test)

add_executable(canvas_semantic_fc01_shape2_validation_test
  fc01_shape2_validation_test.cpp)
target_include_directories(canvas_semantic_fc01_shape2_validation_test
  PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../include)
target_link_libraries(canvas_semantic_fc01_shape2_validation_test
  PRIVATE canvas_runtime_semantic GTest::gtest_main)
if(MSVC)
  target_compile_options(canvas_semantic_fc01_shape2_validation_test PRIVATE /W4 /permissive- /WX /EHsc)
else()
  target_compile_options(canvas_semantic_fc01_shape2_validation_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
gtest_discover_tests(canvas_semantic_fc01_shape2_validation_test)

add_executable(canvas_semantic_fc01_shape2_apply_test
  fc01_shape2_apply_test.cpp)
target_link_libraries(canvas_semantic_fc01_shape2_apply_test
  PRIVATE canvas_runtime_semantic GTest::gtest_main)
if(MSVC)
  target_compile_options(canvas_semantic_fc01_shape2_apply_test PRIVATE /W4 /permissive- /WX /EHsc)
else()
  target_compile_options(canvas_semantic_fc01_shape2_apply_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
gtest_discover_tests(canvas_semantic_fc01_shape2_apply_test)

add_executable(canvas_semantic_fc05_connector_sticky_test
  fc05_connector_sticky_test.cpp)
target_link_libraries(canvas_semantic_fc05_connector_sticky_test
  PRIVATE canvas_runtime_semantic GTest::gtest_main)
target_include_directories(canvas_semantic_fc05_connector_sticky_test
  PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src)
if(MSVC)
  target_compile_options(canvas_semantic_fc05_connector_sticky_test PRIVATE /W4 /permissive- /WX /EHsc)
else()
  target_compile_options(canvas_semantic_fc05_connector_sticky_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
gtest_discover_tests(canvas_semantic_fc05_connector_sticky_test)

add_executable(canvas_semantic_a_lane_no_mutation_test
  a_lane_no_mutation_test.cpp)
target_link_libraries(canvas_semantic_a_lane_no_mutation_test
  PRIVATE canvas_runtime_semantic GTest::gtest_main)
target_include_directories(canvas_semantic_a_lane_no_mutation_test
  PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src)

if(MSVC)
  target_compile_options(canvas_semantic_a_lane_no_mutation_test PRIVATE /W4 /permissive- /WX /EHsc)
else()
  target_compile_options(canvas_semantic_a_lane_no_mutation_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()

gtest_discover_tests(canvas_semantic_a_lane_no_mutation_test)

add_executable(canvas_semantic_reference_object_store_test reference_object_store_test.cpp)
target_link_libraries(canvas_semantic_reference_object_store_test
  PRIVATE canvas_runtime_semantic GTest::gtest_main)
target_include_directories(canvas_semantic_reference_object_store_test
  PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src)

if(MSVC)
  target_compile_options(canvas_semantic_reference_object_store_test PRIVATE /W4 /permissive- /WX /EHsc)
else()
  target_compile_options(canvas_semantic_reference_object_store_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()

gtest_discover_tests(canvas_semantic_reference_object_store_test)

add_executable(canvas_semantic_indexed_object_store_test indexed_object_store_test.cpp)
target_link_libraries(canvas_semantic_indexed_object_store_test
  PRIVATE canvas_runtime_semantic GTest::gtest_main)
target_include_directories(canvas_semantic_indexed_object_store_test
  PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src)

if(MSVC)
  target_compile_options(canvas_semantic_indexed_object_store_test PRIVATE /W4 /permissive- /WX /EHsc)
else()
  target_compile_options(canvas_semantic_indexed_object_store_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()

gtest_discover_tests(canvas_semantic_indexed_object_store_test)

add_executable(canvas_semantic_object_store_differential_test object_store_differential_test.cpp)
target_link_libraries(canvas_semantic_object_store_differential_test
  PRIVATE canvas_runtime_semantic GTest::gtest_main)
target_include_directories(canvas_semantic_object_store_differential_test
  PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src)

if(MSVC)
  target_compile_options(canvas_semantic_object_store_differential_test PRIVATE /W4 /permissive- /WX /EHsc)
else()
  target_compile_options(canvas_semantic_object_store_differential_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()

gtest_discover_tests(canvas_semantic_object_store_differential_test)

add_executable(canvas_semantic_stateful_context_test stateful_context_test.cpp)
target_link_libraries(canvas_semantic_stateful_context_test
  PRIVATE canvas_runtime_semantic GTest::gtest_main)
target_include_directories(canvas_semantic_stateful_context_test
  PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src)

if(MSVC)
  target_compile_options(canvas_semantic_stateful_context_test PRIVATE /W4 /permissive- /WX /EHsc)
else()
  target_compile_options(canvas_semantic_stateful_context_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()

gtest_discover_tests(canvas_semantic_stateful_context_test)

add_executable(canvas_semantic_stateful_kind_applicability_test
  stateful_kind_applicability_test.cpp)
target_link_libraries(canvas_semantic_stateful_kind_applicability_test
  PRIVATE canvas_runtime_semantic GTest::gtest_main)
target_include_directories(canvas_semantic_stateful_kind_applicability_test
  PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src)

if(MSVC)
  target_compile_options(canvas_semantic_stateful_kind_applicability_test PRIVATE /W4 /permissive- /WX /EHsc)
else()
  target_compile_options(canvas_semantic_stateful_kind_applicability_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()

gtest_discover_tests(canvas_semantic_stateful_kind_applicability_test)

add_executable(canvas_semantic_staged_object_view_test staged_object_view_test.cpp)
target_link_libraries(canvas_semantic_staged_object_view_test
  PRIVATE canvas_runtime_semantic GTest::gtest_main)
target_include_directories(canvas_semantic_staged_object_view_test
  PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src)

if(MSVC)
  target_compile_options(canvas_semantic_staged_object_view_test PRIVATE /W4 /permissive- /WX /EHsc)
else()
  target_compile_options(canvas_semantic_staged_object_view_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()

gtest_discover_tests(canvas_semantic_staged_object_view_test)

add_executable(canvas_semantic_connector_stateful_validation_test
  connector_stateful_validation_test.cpp)
target_link_libraries(canvas_semantic_connector_stateful_validation_test
  PRIVATE canvas_runtime_semantic GTest::gtest_main)
target_include_directories(canvas_semantic_connector_stateful_validation_test
  PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src)

if(MSVC)
  target_compile_options(canvas_semantic_connector_stateful_validation_test PRIVATE /W4 /permissive- /WX /EHsc)
else()
  target_compile_options(canvas_semantic_connector_stateful_validation_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()

gtest_discover_tests(canvas_semantic_connector_stateful_validation_test)

add_executable(canvas_semantic_idempotency_test idempotency_test.cpp)
target_link_libraries(canvas_semantic_idempotency_test
  PRIVATE canvas_runtime_semantic GTest::gtest_main)
target_include_directories(canvas_semantic_idempotency_test
  PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src)

if(MSVC)
  target_compile_options(canvas_semantic_idempotency_test PRIVATE /W4 /permissive- /WX /EHsc)
else()
  target_compile_options(canvas_semantic_idempotency_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()

gtest_discover_tests(canvas_semantic_idempotency_test)

add_executable(canvas_semantic_hierarchy_stateful_validation_test hierarchy_stateful_validation_test.cpp)
target_link_libraries(canvas_semantic_hierarchy_stateful_validation_test
  PRIVATE canvas_runtime_semantic GTest::gtest_main)
target_include_directories(canvas_semantic_hierarchy_stateful_validation_test
  PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src)
if(MSVC)
  target_compile_options(canvas_semantic_hierarchy_stateful_validation_test PRIVATE /W4 /permissive- /WX /EHsc)
else()
  target_compile_options(canvas_semantic_hierarchy_stateful_validation_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
gtest_discover_tests(canvas_semantic_hierarchy_stateful_validation_test)

add_executable(canvas_semantic_hierarchy_capability_validation_test
  hierarchy_capability_validation_test.cpp)
target_link_libraries(canvas_semantic_hierarchy_capability_validation_test
  PRIVATE canvas_runtime_semantic GTest::gtest_main)
target_include_directories(canvas_semantic_hierarchy_capability_validation_test
  PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src)
if(MSVC)
  target_compile_options(canvas_semantic_hierarchy_capability_validation_test PRIVATE /W4 /permissive- /WX /EHsc)
else()
  target_compile_options(canvas_semantic_hierarchy_capability_validation_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
gtest_discover_tests(canvas_semantic_hierarchy_capability_validation_test)

add_executable(canvas_semantic_delete_closure_test delete_closure_test.cpp)
target_link_libraries(canvas_semantic_delete_closure_test
  PRIVATE canvas_runtime_semantic GTest::gtest_main)
target_include_directories(canvas_semantic_delete_closure_test
  PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src)
if(MSVC)
  target_compile_options(canvas_semantic_delete_closure_test PRIVATE /W4 /permissive- /WX /EHsc)
else()
  target_compile_options(canvas_semantic_delete_closure_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
gtest_discover_tests(canvas_semantic_delete_closure_test)

add_executable(canvas_semantic_restore_stateful_validation_test
  restore_stateful_validation_test.cpp)
target_link_libraries(canvas_semantic_restore_stateful_validation_test
  PRIVATE canvas_runtime_semantic GTest::gtest_main)
target_include_directories(canvas_semantic_restore_stateful_validation_test
  PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src)
if(MSVC)
  target_compile_options(canvas_semantic_restore_stateful_validation_test PRIVATE /W4 /permissive- /WX /EHsc)
else()
  target_compile_options(canvas_semantic_restore_stateful_validation_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
gtest_discover_tests(canvas_semantic_restore_stateful_validation_test)

add_executable(canvas_semantic_operation_specific_stateful_validation_test
  operation_specific_stateful_validation_test.cpp)
target_link_libraries(canvas_semantic_operation_specific_stateful_validation_test
  PRIVATE canvas_runtime_semantic GTest::gtest_main)
target_include_directories(canvas_semantic_operation_specific_stateful_validation_test
  PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src)
if(MSVC)
  target_compile_options(canvas_semantic_operation_specific_stateful_validation_test PRIVATE /W4 /permissive- /WX /EHsc)
else()
  target_compile_options(canvas_semantic_operation_specific_stateful_validation_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
gtest_discover_tests(canvas_semantic_operation_specific_stateful_validation_test)

add_executable(canvas_semantic_rich_text_state_plan_test
  rich_text_state_plan_test.cpp)
target_link_libraries(canvas_semantic_rich_text_state_plan_test
  PRIVATE canvas_runtime_semantic GTest::gtest_main)
target_include_directories(canvas_semantic_rich_text_state_plan_test
  PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src)
if(MSVC)
  target_compile_options(canvas_semantic_rich_text_state_plan_test PRIVATE /W4 /permissive- /WX /EHsc)
else()
  target_compile_options(canvas_semantic_rich_text_state_plan_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
gtest_discover_tests(canvas_semantic_rich_text_state_plan_test)

add_executable(canvas_semantic_apply_plan_test apply_plan_test.cpp)
target_link_libraries(canvas_semantic_apply_plan_test PRIVATE canvas_runtime_semantic GTest::gtest_main)
target_include_directories(canvas_semantic_apply_plan_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src)
if(MSVC)
  target_compile_options(canvas_semantic_apply_plan_test PRIVATE /W4 /permissive- /WX /EHsc)
else()
  target_compile_options(canvas_semantic_apply_plan_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
gtest_discover_tests(canvas_semantic_apply_plan_test)

add_executable(canvas_semantic_atomic_apply_test atomic_apply_test.cpp)
target_link_libraries(canvas_semantic_atomic_apply_test PRIVATE canvas_runtime_semantic GTest::gtest_main)
target_include_directories(canvas_semantic_atomic_apply_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src)
if(MSVC)
  target_compile_options(canvas_semantic_atomic_apply_test PRIVATE /W4 /permissive- /WX /EHsc)
else()
  target_compile_options(canvas_semantic_atomic_apply_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
gtest_discover_tests(canvas_semantic_atomic_apply_test)

add_executable(canvas_semantic_atomic_apply_differential_test atomic_apply_differential_test.cpp)
target_link_libraries(canvas_semantic_atomic_apply_differential_test PRIVATE canvas_runtime_semantic GTest::gtest_main)
target_include_directories(canvas_semantic_atomic_apply_differential_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src)
target_compile_definitions(canvas_semantic_atomic_apply_differential_test
  PRIVATE ATOMIC_APPLY_SOURCE_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../src/atomic_apply.cpp")
if(MSVC)
  target_compile_options(canvas_semantic_atomic_apply_differential_test PRIVATE /W4 /permissive- /WX /EHsc)
else()
  target_compile_options(canvas_semantic_atomic_apply_differential_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
gtest_discover_tests(canvas_semantic_atomic_apply_differential_test)

add_executable(canvas_semantic_operation_engine_boundary_test operation_engine_boundary_test.cpp)
target_link_libraries(canvas_semantic_operation_engine_boundary_test PRIVATE canvas_runtime_semantic GTest::gtest_main)
target_include_directories(canvas_semantic_operation_engine_boundary_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src)
if(MSVC)
  target_compile_options(canvas_semantic_operation_engine_boundary_test PRIVATE /W4 /permissive- /WX /EHsc)
else()
  target_compile_options(canvas_semantic_operation_engine_boundary_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
gtest_discover_tests(canvas_semantic_operation_engine_boundary_test)

add_executable(canvas_semantic_operation_engine_apply_test operation_engine_apply_test.cpp)
target_link_libraries(canvas_semantic_operation_engine_apply_test PRIVATE canvas_runtime_semantic GTest::gtest_main)
target_include_directories(canvas_semantic_operation_engine_apply_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src)
if(MSVC)
  target_compile_options(canvas_semantic_operation_engine_apply_test PRIVATE /W4 /permissive- /WX /EHsc)
else()
  target_compile_options(canvas_semantic_operation_engine_apply_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
gtest_discover_tests(canvas_semantic_operation_engine_apply_test)

add_executable(
  canvas_semantic_operation_engine_apply_differential_test
  operation_engine_apply_differential_test.cpp)
target_link_libraries(
  canvas_semantic_operation_engine_apply_differential_test
  PRIVATE canvas_runtime_semantic GTest::gtest_main)
target_include_directories(
  canvas_semantic_operation_engine_apply_differential_test
  PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src)
target_compile_definitions(
  canvas_semantic_operation_engine_apply_differential_test
  PRIVATE OPERATION_ENGINE_SOURCE_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../src/operation_engine.cpp")
if(MSVC)
  target_compile_options(
    canvas_semantic_operation_engine_apply_differential_test
    PRIVATE /W4 /permissive- /WX /EHsc)
else()
  target_compile_options(
    canvas_semantic_operation_engine_apply_differential_test
    PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
gtest_discover_tests(canvas_semantic_operation_engine_apply_differential_test)

add_executable(canvas_semantic_operation_engine_generation_change_set_test
  operation_engine_generation_change_set_test.cpp)
target_link_libraries(canvas_semantic_operation_engine_generation_change_set_test
  PRIVATE canvas_runtime_semantic GTest::gtest_main)
target_include_directories(canvas_semantic_operation_engine_generation_change_set_test
  PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src)
if(MSVC)
  target_compile_options(canvas_semantic_operation_engine_generation_change_set_test PRIVATE /W4 /permissive- /WX /EHsc)
else()
  target_compile_options(canvas_semantic_operation_engine_generation_change_set_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
gtest_discover_tests(canvas_semantic_operation_engine_generation_change_set_test)

add_executable(canvas_semantic_operation_engine_generation_change_set_differential_test
  operation_engine_generation_change_set_differential_test.cpp)
target_link_libraries(canvas_semantic_operation_engine_generation_change_set_differential_test
  PRIVATE canvas_runtime_semantic GTest::gtest_main)
target_include_directories(canvas_semantic_operation_engine_generation_change_set_differential_test
  PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src)
target_compile_definitions(canvas_semantic_operation_engine_generation_change_set_differential_test
  PRIVATE OPERATION_ENGINE_SOURCE_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../src/operation_engine.cpp"
          CHANGE_SET_BUILDER_SOURCE_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../src/change_set_builder.cpp")
if(MSVC)
  target_compile_options(canvas_semantic_operation_engine_generation_change_set_differential_test PRIVATE /W4 /permissive- /WX /EHsc)
else()
  target_compile_options(canvas_semantic_operation_engine_generation_change_set_differential_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
gtest_discover_tests(canvas_semantic_operation_engine_generation_change_set_differential_test)

add_executable(canvas_semantic_canonical_commit_clock_test canonical_commit_clock_test.cpp)
target_link_libraries(canvas_semantic_canonical_commit_clock_test PRIVATE canvas_runtime_semantic GTest::gtest_main)
target_include_directories(canvas_semantic_canonical_commit_clock_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src)
if(MSVC)
  target_compile_options(canvas_semantic_canonical_commit_clock_test PRIVATE /W4 /permissive- /WX /EHsc)
else()
  target_compile_options(canvas_semantic_canonical_commit_clock_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
gtest_discover_tests(canvas_semantic_canonical_commit_clock_test)

add_executable(canvas_semantic_operation_engine_canonical_commit_test
  operation_engine_canonical_commit_test.cpp)
target_link_libraries(canvas_semantic_operation_engine_canonical_commit_test
  PRIVATE canvas_runtime_semantic GTest::gtest_main)
target_include_directories(canvas_semantic_operation_engine_canonical_commit_test
  PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src)
if(MSVC)
  target_compile_options(canvas_semantic_operation_engine_canonical_commit_test PRIVATE /W4 /permissive- /WX /EHsc)
else()
  target_compile_options(canvas_semantic_operation_engine_canonical_commit_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
gtest_discover_tests(canvas_semantic_operation_engine_canonical_commit_test)

add_executable(canvas_semantic_operation_engine_canonical_commit_differential_test
  operation_engine_canonical_commit_differential_test.cpp)
target_link_libraries(canvas_semantic_operation_engine_canonical_commit_differential_test
  PRIVATE canvas_runtime_semantic GTest::gtest_main)
target_include_directories(canvas_semantic_operation_engine_canonical_commit_differential_test
  PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src)
target_compile_definitions(canvas_semantic_operation_engine_canonical_commit_differential_test
  PRIVATE OPERATION_ENGINE_SOURCE_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../src/operation_engine.cpp")
if(MSVC)
  target_compile_options(canvas_semantic_operation_engine_canonical_commit_differential_test PRIVATE /W4 /permissive- /WX /EHsc)
else()
  target_compile_options(canvas_semantic_operation_engine_canonical_commit_differential_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
gtest_discover_tests(canvas_semantic_operation_engine_canonical_commit_differential_test)

add_executable(canvas_semantic_operation_engine_publication_projection_test
  operation_engine_publication_projection_test.cpp)
target_link_libraries(canvas_semantic_operation_engine_publication_projection_test
  PRIVATE canvas_runtime_semantic GTest::gtest_main)
target_include_directories(canvas_semantic_operation_engine_publication_projection_test
  PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src)
if(MSVC)
  target_compile_options(canvas_semantic_operation_engine_publication_projection_test PRIVATE /W4 /permissive- /WX /EHsc)
else()
  target_compile_options(canvas_semantic_operation_engine_publication_projection_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
gtest_discover_tests(canvas_semantic_operation_engine_publication_projection_test)
if(CANVAS_BUILD_RENDER OR CANVAS_BUILD_RF01)
add_executable(canvas_semantic_operation_engine_axis_publication_truth_test
  operation_engine_axis_publication_truth_test.cpp)
target_compile_options(canvas_semantic_operation_engine_axis_publication_truth_test PRIVATE -UNDEBUG)
target_link_libraries(canvas_semantic_operation_engine_axis_publication_truth_test
  PRIVATE canvas_runtime_semantic canvas_runtime_render GTest::gtest_main)
target_include_directories(canvas_semantic_operation_engine_axis_publication_truth_test
  PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src)
target_compile_features(canvas_semantic_operation_engine_axis_publication_truth_test PRIVATE cxx_std_20)
if(MSVC)
  target_compile_options(canvas_semantic_operation_engine_axis_publication_truth_test PRIVATE /W4 /permissive- /WX /EHsc)
else()
  target_compile_options(canvas_semantic_operation_engine_axis_publication_truth_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
add_test(NAME FC01AxisPublicationTruth COMMAND canvas_semantic_operation_engine_axis_publication_truth_test)
endif()

add_executable(canvas_semantic_stateful_validation_differential_test stateful_validation_differential_test.cpp)
target_link_libraries(canvas_semantic_stateful_validation_differential_test PRIVATE canvas_runtime_semantic GTest::gtest_main)
target_include_directories(canvas_semantic_stateful_validation_differential_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src)
if(MSVC)
  target_compile_options(canvas_semantic_stateful_validation_differential_test PRIVATE /W4 /permissive- /WX /EHsc)
else()
  target_compile_options(canvas_semantic_stateful_validation_differential_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
gtest_discover_tests(canvas_semantic_stateful_validation_differential_test)

add_executable(canvas_semantic_g1_04_b_operation_matrix_test g1_04_b_operation_matrix_test.cpp)
target_link_libraries(canvas_semantic_g1_04_b_operation_matrix_test PRIVATE canvas_runtime_semantic GTest::gtest_main)
target_include_directories(canvas_semantic_g1_04_b_operation_matrix_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src)
if(MSVC)
  target_compile_options(canvas_semantic_g1_04_b_operation_matrix_test PRIVATE /W4 /permissive- /WX /EHsc)
else()
  target_compile_options(canvas_semantic_g1_04_b_operation_matrix_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
gtest_discover_tests(canvas_semantic_g1_04_b_operation_matrix_test)

add_executable(canvas_semantic_g1_04_b_no_mutation_test g1_04_b_no_mutation_test.cpp)
target_link_libraries(canvas_semantic_g1_04_b_no_mutation_test PRIVATE canvas_runtime_semantic GTest::gtest_main)
target_include_directories(canvas_semantic_g1_04_b_no_mutation_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src)
if(MSVC)
  target_compile_options(canvas_semantic_g1_04_b_no_mutation_test PRIVATE /W4 /permissive- /WX /EHsc)
else()
  target_compile_options(canvas_semantic_g1_04_b_no_mutation_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
gtest_discover_tests(canvas_semantic_g1_04_b_no_mutation_test)

foreach(header IN ITEMS
        canvas/semantic/applied_operation_ledger.hpp
        canvas/semantic/apply_source.hpp
        canvas/semantic/canonical_numeric.hpp
        canvas/semantic/canonical_commit_stamp.hpp
        canvas/semantic/canonical_commit_clock.hpp
        canvas/semantic/canonical_commit_record.hpp
        canvas/semantic/change_set.hpp
        canvas/semantic/erase_mask.hpp
        canvas/semantic/object_content.hpp
        canvas/semantic/object_store.hpp
        canvas/semantic/object_record.hpp
        canvas/semantic/indexed_object_store.hpp
        canvas/semantic/property_value.hpp
        canvas/semantic/reference_object_store.hpp
        canvas/semantic/operation_id.hpp
        canvas/semantic/operation.hpp
        canvas/semantic/operation_fingerprint.hpp
        canvas/semantic/idempotency.hpp
        canvas/semantic/order_key.hpp
        canvas/semantic/semantic_generation.hpp
        canvas/semantic/semantic_geometry.hpp
        canvas/semantic/semantic_id.hpp
        canvas/semantic/semantic_error.hpp
        canvas/semantic/snapshot.hpp
        canvas/semantic/staged_object_view.hpp
        canvas/semantic/restore_planner.hpp
        canvas/semantic/operation_specific_validation.hpp
        canvas/semantic/apply_plan.hpp
        canvas/semantic/operation_engine.hpp
        canvas/semantic/replay.hpp
        canvas/semantic/stateful_validation.hpp
        canvas/semantic/hierarchy_validation.hpp
        canvas/semantic/operation_state_validator.hpp
        canvas/semantic/geometry_accounting_v1.hpp
        canvas/semantic/codec.hpp)
  string(REPLACE "/" "_" target_suffix ${header})
  string(REPLACE "." "_" target_suffix ${target_suffix})
  set(source ${CMAKE_CURRENT_BINARY_DIR}/self_contained_${target_suffix}.cpp)
  file(WRITE ${source} "#include \"${header}\"\n")
  add_library(canvas_semantic_${target_suffix} OBJECT ${source})
  target_link_libraries(canvas_semantic_${target_suffix} PRIVATE canvas_runtime_semantic)
  if(MSVC)
    target_compile_options(canvas_semantic_${target_suffix} PRIVATE /W4 /permissive- /WX /EHsc)
  else()
    target_compile_options(canvas_semantic_${target_suffix} PRIVATE -Wall -Wextra -Wpedantic -Werror)
  endif()
endforeach()

add_executable(canvas_semantic_g1_04_c_fixture_decoder_test
  g1_04_c_fixture_decoder_test.cpp
  ../tools/g1_04_c_fixture_decoder.cpp)
target_include_directories(canvas_semantic_g1_04_c_fixture_decoder_test PRIVATE ../tools)
target_include_directories(canvas_semantic_g1_04_c_fixture_decoder_test PRIVATE ${PROJECT_SOURCE_DIR}/.deps/nlohmann-json/single_include)
target_compile_definitions(canvas_semantic_g1_04_c_fixture_decoder_test PRIVATE G1_C_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
target_link_libraries(canvas_semantic_g1_04_c_fixture_decoder_test PRIVATE canvas_runtime_semantic GTest::gtest_main)
if(MSVC)
  target_compile_options(canvas_semantic_g1_04_c_fixture_decoder_test PRIVATE /EHsc)
endif()
gtest_discover_tests(canvas_semantic_g1_04_c_fixture_decoder_test)

add_executable(canvas_semantic_g1_04_c_projection_test
  g1_04_c_projection_test.cpp
  ../tools/g1_04_c_fixture_decoder.cpp
  ../tools/g1_04_c_fixture_runtime.cpp
  ../tools/g1_04_c_projection.cpp
  ../tools/g1_04_c_observer.cpp)
target_include_directories(canvas_semantic_g1_04_c_projection_test PRIVATE ../tools)
target_include_directories(canvas_semantic_g1_04_c_projection_test PRIVATE ../src)
target_include_directories(canvas_semantic_g1_04_c_projection_test PRIVATE ${PROJECT_SOURCE_DIR}/.deps/nlohmann-json/single_include)
target_compile_definitions(canvas_semantic_g1_04_c_projection_test PRIVATE G1_C_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
target_link_libraries(canvas_semantic_g1_04_c_projection_test PRIVATE canvas_runtime_semantic GTest::gtest_main)
if(MSVC)
  target_compile_options(canvas_semantic_g1_04_c_projection_test PRIVATE /EHsc)
endif()
gtest_discover_tests(canvas_semantic_g1_04_c_projection_test)

add_executable(canvas_semantic_g1_06_projection_test
  g1_06_projection_test.cpp
  ../tools/g1_06_projection.cpp)
target_include_directories(canvas_semantic_g1_06_projection_test PRIVATE ../tools)
target_include_directories(canvas_semantic_g1_06_projection_test PRIVATE ../src)
target_include_directories(canvas_semantic_g1_06_projection_test PRIVATE ${PROJECT_SOURCE_DIR}/.deps/nlohmann-json/single_include)
target_compile_definitions(canvas_semantic_g1_06_projection_test PRIVATE
  G1_06_PROJECTION_SOURCE_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../tools/g1_06_projection.cpp"
  G1_06_PROJECTION_HEADER_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../tools/g1_06_projection.hpp")
target_link_libraries(canvas_semantic_g1_06_projection_test PRIVATE canvas_runtime_semantic GTest::gtest_main)
if(MSVC)
  target_compile_options(canvas_semantic_g1_06_projection_test PRIVATE /W4 /permissive- /WX /EHsc)
else()
  target_compile_options(canvas_semantic_g1_06_projection_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
gtest_discover_tests(canvas_semantic_g1_06_projection_test TEST_PREFIX "g1_06_projection.")

add_executable(canvas_semantic_g1_06_projection_differential_test
  g1_06_projection_differential_test.cpp
  ../tools/g1_06_projection.cpp)
target_include_directories(canvas_semantic_g1_06_projection_differential_test PRIVATE ../tools)
target_include_directories(canvas_semantic_g1_06_projection_differential_test PRIVATE ../src)
target_include_directories(canvas_semantic_g1_06_projection_differential_test PRIVATE ${PROJECT_SOURCE_DIR}/.deps/nlohmann-json/single_include)
target_link_libraries(canvas_semantic_g1_06_projection_differential_test PRIVATE canvas_runtime_semantic GTest::gtest_main)
if(MSVC)
  target_compile_options(canvas_semantic_g1_06_projection_differential_test PRIVATE /W4 /permissive- /WX /EHsc)
else()
  target_compile_options(canvas_semantic_g1_06_projection_differential_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
gtest_discover_tests(canvas_semantic_g1_06_projection_differential_test TEST_PREFIX "g1_06_projection.")

add_executable(canvas_semantic_g1_06_replay_test
  g1_06_replay_test.cpp)
target_link_libraries(canvas_semantic_g1_06_replay_test
  PRIVATE canvas_runtime_semantic GTest::gtest_main)
target_include_directories(canvas_semantic_g1_06_replay_test
  PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src)
if(MSVC)
  target_compile_options(canvas_semantic_g1_06_replay_test PRIVATE /W4 /permissive- /WX /EHsc)
else()
  target_compile_options(canvas_semantic_g1_06_replay_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
gtest_discover_tests(canvas_semantic_g1_06_replay_test TEST_PREFIX "g1_06_replay.")

add_executable(canvas_semantic_g1_06_replay_differential_test
  g1_06_replay_differential_test.cpp
  ../tools/g1_06_projection.cpp)
target_link_libraries(canvas_semantic_g1_06_replay_differential_test
  PRIVATE canvas_runtime_semantic GTest::gtest_main)
target_include_directories(canvas_semantic_g1_06_replay_differential_test
  PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src
          ${CMAKE_CURRENT_SOURCE_DIR}/../tools
          ${PROJECT_SOURCE_DIR}/.deps/nlohmann-json/single_include)
target_compile_definitions(canvas_semantic_g1_06_replay_differential_test
  PRIVATE G1_06_REPLAY_SOURCE_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../src/replay.cpp")
if(MSVC)
  target_compile_options(canvas_semantic_g1_06_replay_differential_test PRIVATE /W4 /permissive- /WX /EHsc)
else()
  target_compile_options(canvas_semantic_g1_06_replay_differential_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
gtest_discover_tests(canvas_semantic_g1_06_replay_differential_test TEST_PREFIX "g1_06_replay.")

add_executable(canvas_semantic_g1_06_digest_test
  g1_06_digest_test.cpp
  ../tools/g1_06_projection.cpp
  ../tools/g1_06_digest.cpp)
target_include_directories(canvas_semantic_g1_06_digest_test PRIVATE ../tools)
target_include_directories(canvas_semantic_g1_06_digest_test PRIVATE ../src)
target_include_directories(canvas_semantic_g1_06_digest_test PRIVATE ${PROJECT_SOURCE_DIR}/.deps/nlohmann-json/single_include)
target_compile_definitions(canvas_semantic_g1_06_digest_test PRIVATE
  G1_06_DIGEST_SOURCE_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../tools/g1_06_digest.cpp"
  G1_06_DIGEST_HEADER_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../tools/g1_06_digest.hpp")
target_link_libraries(canvas_semantic_g1_06_digest_test PRIVATE canvas_runtime_semantic GTest::gtest_main)
if(MSVC)
  target_compile_options(canvas_semantic_g1_06_digest_test PRIVATE /W4 /permissive- /WX /EHsc)
else()
  target_compile_options(canvas_semantic_g1_06_digest_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
gtest_discover_tests(canvas_semantic_g1_06_digest_test TEST_PREFIX "g1_06_digest.")

add_executable(canvas_semantic_g1_04_c_observer_contract_test
  g1_04_c_observer_contract_test.cpp
  ../tools/g1_04_c_fixture_decoder.cpp
  ../tools/g1_04_c_fixture_runtime.cpp
  ../tools/g1_04_c_projection.cpp
  ../tools/g1_04_c_observer.cpp)
target_include_directories(canvas_semantic_g1_04_c_observer_contract_test PRIVATE ../tools)
target_include_directories(canvas_semantic_g1_04_c_observer_contract_test PRIVATE ../src)
target_include_directories(canvas_semantic_g1_04_c_observer_contract_test PRIVATE ${PROJECT_SOURCE_DIR}/.deps/nlohmann-json/single_include)
target_compile_definitions(canvas_semantic_g1_04_c_observer_contract_test PRIVATE G1_C_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
target_link_libraries(canvas_semantic_g1_04_c_observer_contract_test PRIVATE canvas_runtime_semantic GTest::gtest_main)
if(MSVC)
  target_compile_options(canvas_semantic_g1_04_c_observer_contract_test PRIVATE /EHsc)
endif()
gtest_discover_tests(canvas_semantic_g1_04_c_observer_contract_test)

add_executable(canvas_semantic_g1_04_c_observer_coverage_test
  g1_04_c_observer_coverage_test.cpp
  ../tools/g1_04_c_fixture_decoder.cpp
  ../tools/g1_04_c_fixture_runtime.cpp
  ../tools/g1_04_c_projection.cpp
  ../tools/g1_04_c_observer.cpp)
target_include_directories(canvas_semantic_g1_04_c_observer_coverage_test PRIVATE ../tools)
target_include_directories(canvas_semantic_g1_04_c_observer_coverage_test PRIVATE ../src)
target_include_directories(canvas_semantic_g1_04_c_observer_coverage_test PRIVATE ${PROJECT_SOURCE_DIR}/.deps/nlohmann-json/single_include)
target_compile_definitions(canvas_semantic_g1_04_c_observer_coverage_test PRIVATE G1_C_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
target_link_libraries(canvas_semantic_g1_04_c_observer_coverage_test PRIVATE canvas_runtime_semantic GTest::gtest_main)
if(MSVC)
  target_compile_options(canvas_semantic_g1_04_c_observer_coverage_test PRIVATE /EHsc)
endif()
gtest_discover_tests(canvas_semantic_g1_04_c_observer_coverage_test)

add_executable(canvas_semantic_g1_04_c_observation_export
  ../tools/g1_04_c_observation_export.cpp
  ../tools/g1_04_c_fixture_decoder.cpp
  ../tools/g1_04_c_fixture_runtime.cpp
  ../tools/g1_04_c_projection.cpp
  ../tools/g1_04_c_observer.cpp)
target_include_directories(canvas_semantic_g1_04_c_observation_export PRIVATE ../tools)
target_include_directories(canvas_semantic_g1_04_c_observation_export PRIVATE ../src)
target_include_directories(canvas_semantic_g1_04_c_observation_export PRIVATE ${PROJECT_SOURCE_DIR}/.deps/nlohmann-json/single_include)
target_link_libraries(canvas_semantic_g1_04_c_observation_export PRIVATE canvas_runtime_semantic)
if(MSVC)
  target_compile_options(canvas_semantic_g1_04_c_observation_export PRIVATE /EHsc)
endif()

add_test(
    NAME canvas_semantic_runtime_boundaries
    COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/tools/check_runtime_boundaries.py
            --root ${PROJECT_SOURCE_DIR})

add_executable(canvas_semantic_operation_engine_15_operation_conformance_test
  operation_engine_15_operation_conformance_test.cpp shape_kind_operation_test.cpp
  retained_shape_paint_test.cpp)
target_link_libraries(canvas_semantic_operation_engine_15_operation_conformance_test
  PRIVATE canvas_runtime_semantic GTest::gtest_main)
target_include_directories(canvas_semantic_operation_engine_15_operation_conformance_test
  PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src)
if(MSVC)
  target_compile_options(canvas_semantic_operation_engine_15_operation_conformance_test PRIVATE /W4 /permissive- /WX /EHsc)
else()
  target_compile_options(canvas_semantic_operation_engine_15_operation_conformance_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
gtest_discover_tests(canvas_semantic_operation_engine_15_operation_conformance_test)

add_executable(canvas_semantic_g1_06_integration_test
  g1_06_integration_test.cpp
  ../tools/g1_06_projection.cpp
  ../tools/g1_06_digest.cpp)
target_link_libraries(canvas_semantic_g1_06_integration_test
  PRIVATE canvas_runtime_semantic GTest::gtest_main)
target_include_directories(canvas_semantic_g1_06_integration_test
  PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src
          ${CMAKE_CURRENT_SOURCE_DIR}/../tools
          ${PROJECT_SOURCE_DIR}/.deps/nlohmann-json/single_include)
if(MSVC)
  target_compile_options(canvas_semantic_g1_06_integration_test PRIVATE /W4 /permissive- /WX /EHsc)
else()
  target_compile_options(canvas_semantic_g1_06_integration_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
gtest_discover_tests(canvas_semantic_g1_06_integration_test TEST_PREFIX "g1_06_integration.")

add_executable(canvas_semantic_resource_manifest_test resource_manifest_test.cpp)
target_link_libraries(canvas_semantic_resource_manifest_test PRIVATE canvas_runtime_semantic GTest::gtest_main)
target_compile_features(canvas_semantic_resource_manifest_test PRIVATE cxx_std_20)
if(MSVC)
  target_compile_options(canvas_semantic_resource_manifest_test PRIVATE /W4 /permissive- /WX /EHsc)
else()
  target_compile_options(canvas_semantic_resource_manifest_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
gtest_discover_tests(canvas_semantic_resource_manifest_test TEST_PREFIX "resource_manifest.")

if(CANVAS_SEMANTIC_ENABLE_PROTOBUF)
  add_executable(axiom_cpu_snapshot_envelope_tests cpu_snapshot_envelope_test.cpp)
  target_link_libraries(axiom_cpu_snapshot_envelope_tests PRIVATE canvas_runtime_semantic GTest::gtest_main protobuf::libprotobuf)
  target_include_directories(axiom_cpu_snapshot_envelope_tests PRIVATE ../src ${CMAKE_CURRENT_BINARY_DIR}/../generated)
  target_compile_definitions(axiom_cpu_snapshot_envelope_tests PRIVATE AXIOM_SOURCE_ROOT="${PROJECT_SOURCE_DIR}")
  add_test(NAME CpuSnapshotEnvelope COMMAND axiom_cpu_snapshot_envelope_tests)
endif()
if(CANVAS_SEMANTIC_ENABLE_PROTOBUF)
 add_executable(axiom_cpu_erase_preparation_tests cpu_erase_preparation_test.cpp)
 target_link_libraries(axiom_cpu_erase_preparation_tests PRIVATE canvas_runtime_semantic GTest::gtest_main)
 target_include_directories(axiom_cpu_erase_preparation_tests PRIVATE ../src)
 target_compile_definitions(axiom_cpu_erase_preparation_tests PRIVATE AXIOM_SOURCE_ROOT="${PROJECT_SOURCE_DIR}")
 add_test(NAME CpuErasePreparation COMMAND axiom_cpu_erase_preparation_tests)
endif()

if(CANVAS_SEMANTIC_ENABLE_PROTOBUF)
 add_executable(axiom_cpu_erase_allocation_tests cpu_erase_allocation_test.cpp)
 target_link_libraries(axiom_cpu_erase_allocation_tests PRIVATE canvas_runtime_semantic GTest::gtest_main)
 target_include_directories(axiom_cpu_erase_allocation_tests PRIVATE ../src)
 if(MSVC)
   target_compile_options(axiom_cpu_erase_allocation_tests PRIVATE /EHsc)
 endif()
 add_test(NAME CpuEraseAtomicAllocation COMMAND axiom_cpu_erase_allocation_tests)
endif()

if(TARGET canvas_semantic_g1_04_c_observation_export)
  # The accepted C1 manifest names all 90 cases, including the build-only size boundary.
  find_package(Python3 REQUIRED COMPONENTS Interpreter)
  set(g1_c_generated "${CMAKE_CURRENT_BINARY_DIR}/g1-04-c/generated")
  add_custom_target(canvas_semantic_g1_04_c_fixtures
    COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/verification/tools/materialize_g1_04_c.py" "${g1_c_generated}"
    VERBATIM)
  foreach(consumer IN ITEMS projection_test observer_contract_test observer_coverage_test observation_export)
    set(target_name "canvas_semantic_g1_04_c_${consumer}")
    add_dependencies(${target_name} canvas_semantic_g1_04_c_fixtures)
    target_compile_definitions(${target_name} PRIVATE G1_C_MANIFEST="${g1_c_generated}/manifest.json")
  endforeach()
  target_compile_definitions(canvas_semantic_g1_04_c_observation_export PRIVATE
    G1_C_ACCEPTED_MANIFEST="${PROJECT_SOURCE_DIR}/verification/corpus/semantic/v1/g1-04-c/generated/manifest.json")
endif()
