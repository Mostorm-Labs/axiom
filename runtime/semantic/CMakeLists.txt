add_library(canvas_runtime_semantic STATIC
    src/applied_operation_ledger.cpp
    src/change_set.cpp
    src/resource_manifest.cpp
    src/managed_fonts.cpp
    src/sha256_internal.cpp
    src/indexed_object_store.cpp
    src/idempotency.cpp
    src/object_index.cpp
    src/reference_object_store.cpp
    src/table_cell_text.cpp
    src/table_content.cpp
    src/semantic_types.cpp
    src/container_operation_normalization.cpp
    src/container_operation_validation.cpp
    src/container_operation_mapping.cpp
    src/container_topology_plan.cpp
    src/normalizer.cpp
    src/operation_fingerprint.cpp
    src/operation_state_validator.cpp
    src/staged_object_view.cpp
    src/hierarchy_validation.cpp
    src/connector_validation.cpp
    src/stateful_validation.cpp
    src/validator.cpp
    src/delete_closure.cpp
    src/hierarchy_capability_validation.cpp
    src/restore_planner.cpp
    src/operation_specific_validation.cpp
    src/rich_text_state_plan.cpp
    src/rich_text_state.cpp
    src/codec.cpp
    src/brush_engine_codec.cpp
    src/snapshot.cpp
    src/snapshot_bootstrap.cpp
    src/protobuf_object_mapping.cpp
    src/compact_stroke_mapping.cpp
    src/replay.cpp
    src/apply_plan.cpp
    src/atomic_apply.cpp
    src/change_set_builder.cpp
    src/operation_engine.cpp)
include(${PROJECT_SOURCE_DIR}/cmake/AxiomManagedFonts.cmake)
axiom_generate_managed_fonts("${CMAKE_CURRENT_BINARY_DIR}/managed_font_catalog.inc" catalog)
target_include_directories(canvas_runtime_semantic PUBLIC include PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
if(AXIOM_FC08_QUALIFICATION_HOOKS)
  # Header layout and private access must agree in every linked owner/consumer.
  target_compile_definitions(canvas_runtime_semantic PUBLIC AXIOM_FC08_QUALIFICATION_HOOKS=1)
endif()
target_link_libraries(canvas_runtime_semantic PUBLIC canvas_runtime_foundation)
target_compile_features(canvas_runtime_semantic PUBLIC cxx_std_20)

if(CANVAS_SEMANTIC_ENABLE_PROTOBUF)
  find_package(Protobuf CONFIG REQUIRED)
  if(NOT TARGET protobuf::libprotobuf)
    message(FATAL_ERROR "Semantic runtime requires protobuf::libprotobuf")
  endif()
  # The executable runs on the build host; the package supplies target libraries.
  # Never infer a generator from the target package, including in native builds.
  set(AXIOM_PROTOC "" CACHE FILEPATH "Host protoc executable for Axiom semantic code generation")
  if(NOT AXIOM_PROTOC OR NOT EXISTS "${AXIOM_PROTOC}" OR IS_DIRECTORY "${AXIOM_PROTOC}")
    message(FATAL_ERROR "Semantic code generation requires a valid AXIOM_PROTOC host executable")
  endif()
  set(AXIOM_PROTO_ROOT ${PROJECT_SOURCE_DIR}/schema/axiom/v1/proto)
  set(AXIOM_PROTO_GENERATED_ROOT ${CMAKE_CURRENT_BINARY_DIR}/generated)
  file(GLOB_RECURSE AXIOM_PROTO_FILES CONFIGURE_DEPENDS
       "${AXIOM_PROTO_ROOT}/*.proto")
  set(AXIOM_PROTO_RELATIVE_FILES)
  set(AXIOM_PROTO_GENERATED_CC)
  set(AXIOM_PROTO_GENERATED_H)
  foreach(proto IN LISTS AXIOM_PROTO_FILES)
    file(RELATIVE_PATH relative_proto "${AXIOM_PROTO_ROOT}" "${proto}")
    list(APPEND AXIOM_PROTO_RELATIVE_FILES "${relative_proto}")
    string(REGEX REPLACE "\\.proto$" ".pb.cc" generated_cc "${relative_proto}")
    string(REGEX REPLACE "\\.proto$" ".pb.h" generated_h "${relative_proto}")
    list(APPEND AXIOM_PROTO_GENERATED_CC "${AXIOM_PROTO_GENERATED_ROOT}/${generated_cc}")
    list(APPEND AXIOM_PROTO_GENERATED_H "${AXIOM_PROTO_GENERATED_ROOT}/${generated_h}")
  endforeach()
  if(CMAKE_CXX_COMPILER_ID MATCHES "AppleClang|Clang")
    set(AXIOM_PROTO_GENERATED_COMPILE_OPTIONS
      -Wno-nullability-extension
      -Wno-deprecated-declarations)
    if(MSVC)
      list(APPEND AXIOM_PROTO_GENERATED_COMPILE_OPTIONS
        -Wno-invalid-offsetof
        /wd4100)
    endif()
    set_source_files_properties(${AXIOM_PROTO_GENERATED_CC}
      PROPERTIES COMPILE_OPTIONS "${AXIOM_PROTO_GENERATED_COMPILE_OPTIONS}")
  elseif(MSVC)
    set_source_files_properties(${AXIOM_PROTO_GENERATED_CC}
      PROPERTIES COMPILE_OPTIONS "/wd4100")
  elseif(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    set_source_files_properties(${AXIOM_PROTO_GENERATED_CC}
      PROPERTIES COMPILE_OPTIONS "-Wno-deprecated-declarations")
  endif()
  add_custom_command(
    OUTPUT ${AXIOM_PROTO_GENERATED_CC} ${AXIOM_PROTO_GENERATED_H}
    COMMAND ${CMAKE_COMMAND} -E make_directory "${AXIOM_PROTO_GENERATED_ROOT}"
    COMMAND "${AXIOM_PROTOC}"
            --proto_path=${AXIOM_PROTO_ROOT}
            --cpp_out=${AXIOM_PROTO_GENERATED_ROOT}
            ${AXIOM_PROTO_RELATIVE_FILES}
    DEPENDS "${AXIOM_PROTOC}" ${AXIOM_PROTO_FILES}
    WORKING_DIRECTORY "${AXIOM_PROTO_ROOT}"
    VERBATIM)
  target_sources(canvas_runtime_semantic PRIVATE ${AXIOM_PROTO_GENERATED_CC})
  target_include_directories(canvas_runtime_semantic PRIVATE "${AXIOM_PROTO_GENERATED_ROOT}")
  target_link_libraries(canvas_runtime_semantic PRIVATE protobuf::libprotobuf)
  target_compile_definitions(canvas_runtime_semantic PUBLIC CANVAS_SEMANTIC_PROTOBUF=1)
  add_subdirectory(tools)
endif()

if(MSVC)
  target_compile_options(canvas_runtime_semantic PRIVATE /W4 /permissive- /WX /EHsc)
else()
  target_compile_options(canvas_runtime_semantic PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()

if(BUILD_TESTING AND CANVAS_SEMANTIC_ENABLE_PROTOBUF)
  add_executable(axiom_ink_v2_compact_tests tests/ink_v2_compact_test.cpp)
  target_link_libraries(axiom_ink_v2_compact_tests PRIVATE canvas_runtime_semantic)
  if(MSVC)
    target_compile_options(axiom_ink_v2_compact_tests PRIVATE /EHsc)
  else()
    target_compile_options(axiom_ink_v2_compact_tests PRIVATE -fexceptions)
  endif()
  add_test(NAME InkV2Compact COMMAND axiom_ink_v2_compact_tests)
endif()
if(CANVAS_BUILD_SEMANTIC AND BUILD_TESTING)
  if(NOT EXISTS ${PROJECT_SOURCE_DIR}/.deps/googletest/CMakeLists.txt)
    message(FATAL_ERROR "Missing GoogleTest. Run: python3 tools/bootstrap_deps.py --core")
  endif()
  set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
  set(gtest_force_shared_crt OFF CACHE BOOL "" FORCE)
  add_subdirectory(${PROJECT_SOURCE_DIR}/.deps/googletest
                   ${CMAKE_BINARY_DIR}/_deps/googletest EXCLUDE_FROM_ALL)

  add_executable(canvas_semantic_read_view_contract_test
    tests/semantic_read_view_contract_test.cpp)
  target_link_libraries(canvas_semantic_read_view_contract_test
    PRIVATE canvas_runtime_semantic GTest::gtest_main)
  if(MSVC)
    target_compile_options(canvas_semantic_read_view_contract_test
      PRIVATE /W4 /permissive- /WX /EHsc)
  else()
    target_compile_options(canvas_semantic_read_view_contract_test
      PRIVATE -Wall -Wextra -Wpedantic -Werror)
  endif()
  add_test(NAME canvas_semantic_read_view_contract_test
           COMMAND canvas_semantic_read_view_contract_test)

  add_subdirectory(tests)
endif()

option(AXIOM_BUILD_OPERATION_CODEC_BENCHMARK "Build private Operation codec benchmark" OFF)
if(AXIOM_BUILD_OPERATION_CODEC_BENCHMARK)
  if(NOT CANVAS_SEMANTIC_ENABLE_PROTOBUF)
    message(FATAL_ERROR "Operation codec benchmark requires CANVAS_SEMANTIC_ENABLE_PROTOBUF")
  endif()
  add_executable(axiom_operation_codec_benchmark ${PROJECT_SOURCE_DIR}/verification/benchmarks/operation_codec/operation_codec_bench.cpp)
  target_link_libraries(axiom_operation_codec_benchmark PRIVATE canvas_runtime_semantic)
  add_executable(axiom_operation_codec_fixtures ${PROJECT_SOURCE_DIR}/verification/benchmarks/operation_codec/fixtures.cpp)
  target_link_libraries(axiom_operation_codec_fixtures PRIVATE canvas_runtime_semantic)
endif()

option(AXIOM_BUILD_PROTOCOL_FIXTURES "Build native protocol verification fixtures" OFF)
if(AXIOM_BUILD_PROTOCOL_FIXTURES)
  if(NOT CANVAS_SEMANTIC_ENABLE_PROTOBUF)
    message(FATAL_ERROR "Protocol fixtures require Semantic Protobuf")
  endif()
  add_executable(axiom_parser_kinds_fixture ${PROJECT_SOURCE_DIR}/verification/benchmarks/operation_codec/kinds_fixture.cpp)
  target_link_libraries(axiom_parser_kinds_fixture PRIVATE canvas_runtime_semantic)
endif()
