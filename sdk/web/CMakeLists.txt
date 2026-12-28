add_executable(axiom_js_runtime bridge.cpp)
target_link_libraries(axiom_js_runtime PRIVATE AxiomPlatform::WebAdapter axiom_sdk_session)
target_compile_features(axiom_js_runtime PRIVATE cxx_std_20)
target_compile_options(axiom_js_runtime PRIVATE -Wall -Wextra -Wpedantic -Werror -fexceptions)
target_include_directories(axiom_js_runtime PRIVATE
  "${PROJECT_SOURCE_DIR}/.deps/nlohmann-json/single_include"
  "${PROJECT_SOURCE_DIR}/sdk/common")
set(_axiom_web_exports "'_axiom_js_call','_axiom_js_import_legacy','_axiom_js_import_legacy_advance','_axiom_js_nearhub_planned','_axiom_js_bytes','_axiom_js_size','_malloc','_free'")
if(AXIOM_G5_UR0_DIAGNOSTICS)
  string(APPEND _axiom_web_exports ",'_axiom_g5_trace_control','_axiom_g5_trace_bytes','_axiom_g5_trace_size'")
endif()
set(_axiom_engine_directory "${CMAKE_CURRENT_BINARY_DIR}/internal")
if(AXIOM_ENABLE_NEARHUB_IMPORT)
  add_executable(axiom_nearhub_planner_worker
    internal/nearhub_planner_bridge.cpp
    "${PROJECT_SOURCE_DIR}/sdk/common/importers/nearhub/nearhub_legacy.cpp"
    "${PROJECT_SOURCE_DIR}/runtime/semantic/src/sha256_internal.cpp")
  target_compile_features(axiom_nearhub_planner_worker PRIVATE cxx_std_20)
  target_compile_definitions(axiom_nearhub_planner_worker PRIVATE AXIOM_NEARHUB_WEB_WORKER=1)
  target_include_directories(axiom_nearhub_planner_worker PRIVATE
    "${PROJECT_SOURCE_DIR}/sdk/common" "${PROJECT_SOURCE_DIR}/runtime/semantic/include"
    "${PROJECT_SOURCE_DIR}/.deps/nlohmann-json/single_include")
  target_compile_options(axiom_nearhub_planner_worker PRIVATE -Wall -Wextra -Wpedantic -Werror -fexceptions)
  target_link_options(axiom_nearhub_planner_worker PRIVATE -fexceptions --no-entry
    -sMODULARIZE=1 -sEXPORT_ES6=1 -sEXPORT_NAME=createNearHubPlanner -sENVIRONMENT=worker
    -sASYNCIFY=1 -sASYNCIFY_STACK_SIZE=262144 -sALLOW_MEMORY_GROWTH=1
    "-sEXPORTED_FUNCTIONS=['_axiom_nearhub_worker_begin','_axiom_nearhub_worker_source_begin','_axiom_nearhub_worker_source_append','_axiom_nearhub_worker_source_end','_axiom_nearhub_worker_prepare','_axiom_nearhub_worker_next','_axiom_nearhub_worker_close','_malloc','_free']"
    "-sEXPORTED_RUNTIME_METHODS=['ccall','HEAPU8']")
  set_target_properties(axiom_nearhub_planner_worker PROPERTIES OUTPUT_NAME nearhub-planner SUFFIX .mjs
    RUNTIME_OUTPUT_DIRECTORY "${_axiom_engine_directory}")
  configure_file(internal/nearhub-worker.mjs "${_axiom_engine_directory}/nearhub-worker.mjs" COPYONLY)
  add_dependencies(axiom_js_runtime axiom_nearhub_planner_worker)
  install(FILES "$<TARGET_FILE:axiom_nearhub_planner_worker>"
    "${_axiom_engine_directory}/nearhub-planner.wasm"
    "${_axiom_engine_directory}/nearhub-worker.mjs" DESTINATION js/internal)
endif()
set(_axiom_web_environment web)
if(AXIOM_WEB_PTHREADS)
  set(_axiom_web_environment web,worker)
  set(_axiom_pthread_cleanup "${CMAKE_CURRENT_SOURCE_DIR}/internal/dispose-pthreads.js")
  target_link_options(axiom_js_runtime PRIVATE -pthread -sPTHREAD_POOL_SIZE=2 -sPTHREAD_POOL_SIZE_STRICT=2
    "--post-js=${_axiom_pthread_cleanup}")
  set_property(TARGET axiom_js_runtime APPEND PROPERTY LINK_DEPENDS "${_axiom_pthread_cleanup}")
endif()
set(_axiom_observe_fetch "${CMAKE_CURRENT_SOURCE_DIR}/internal/observe-fetch.js")
set(_axiom_wasm_artifact_script "${CMAKE_CURRENT_SOURCE_DIR}/internal/embed-wasm-artifact.cmake")
set_property(TARGET axiom_js_runtime APPEND PROPERTY LINK_DEPENDS
  "${_axiom_observe_fetch}" "${_axiom_wasm_artifact_script}")
target_link_options(axiom_js_runtime PRIVATE
  -fexceptions
  # Managed text restore exceeds Emscripten's 64 KiB default before WebGL
  # setup. Match the W17/W19 Session stack in the installed main engine.
  -sSTACK_SIZE=4194304
  --no-entry -sMODULARIZE=1 -sEXPORT_ES6=1 "-sENVIRONMENT=${_axiom_web_environment}"
  "--pre-js=${_axiom_observe_fetch}"
  -sALLOW_MEMORY_GROWTH=1 -sMIN_WEBGL_VERSION=2 -sMAX_WEBGL_VERSION=2
  "-sEXPORTED_FUNCTIONS=[${_axiom_web_exports}]"
  "-sEXPORTED_RUNTIME_METHODS=['UTF8ToString','stringToNewUTF8','stringToUTF16','HEAPU8']")
set_target_properties(axiom_js_runtime PROPERTIES OUTPUT_NAME axiom SUFFIX .mjs
  RUNTIME_OUTPUT_DIRECTORY "${_axiom_engine_directory}")
include("${CMAKE_CURRENT_SOURCE_DIR}/cpu-worker.cmake")
add_custom_command(TARGET axiom_js_runtime POST_BUILD
  COMMAND ${CMAKE_COMMAND} "-DWASM_FILE=${_axiom_engine_directory}/axiom.wasm"
    "-DWASM_LOADER=$<TARGET_FILE:axiom_js_runtime>" -P "${_axiom_wasm_artifact_script}"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "${_axiom_engine_directory}/axiom.wasm" "${CMAKE_CURRENT_BINARY_DIR}/axiom.wasm")
set(_api_source "${PROJECT_SOURCE_DIR}/sdk/api")
file(GLOB _api_internal RELATIVE "${_api_source}" CONFIGURE_DEPENDS
  "${_api_source}/internal/*.mjs" "${_api_source}/internal/*.mts")
foreach(file axiom.mjs axiom.d.mts scene-json.md scene-json.schema.json ${_api_internal})
  configure_file("${_api_source}/${file}" "${CMAKE_CURRENT_BINARY_DIR}/api/${file}" COPYONLY)
  get_filename_component(_api_subdir "${file}" DIRECTORY)
  install(FILES "${CMAKE_CURRENT_BINARY_DIR}/api/${file}" DESTINATION "js/api/${_api_subdir}")
endforeach()
foreach(file axiom.mjs axiom.d.mts package.json README.md)
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/${file}")
  file(READ "${CMAKE_CURRENT_SOURCE_DIR}/${file}" _web_source)
  string(REPLACE "'../api/" "'./api/" _web_source "${_web_source}")
  file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/${file}" "${_web_source}")
  install(FILES "${CMAKE_CURRENT_BINARY_DIR}/${file}" DESTINATION js)
endforeach()
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS internal/anchor-layer.mjs)
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/internal/anchor-layer.mjs" _anchor_source)
string(REPLACE "'../../api/" "'../api/" _anchor_source "${_anchor_source}")
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/internal/anchor-layer.mjs" "${_anchor_source}")
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/internal/anchor-layer.mjs" DESTINATION js/internal)
find_package(Python3 REQUIRED COMPONENTS Interpreter)
execute_process(COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/release/version_identity.py"
  --repo "${PROJECT_SOURCE_DIR}" --output "${CMAKE_CURRENT_BINARY_DIR}" --build-number "${AXIOM_BUILD_NUMBER}"
  COMMAND_ERROR_IS_FATAL ANY OUTPUT_QUIET)
if(NOT AXIOM_ENABLE_NEARHUB_IMPORT)
  file(READ "${CMAKE_CURRENT_BINARY_DIR}/package.json" _web_package)
  string(JSON _web_package SET "${_web_package}" axiomFeatures nearhubLegacyImport false)
  file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/package.json" "${_web_package}\n")
endif()
configure_file("${PROJECT_SOURCE_DIR}/sdk/web/pointer_input.mjs" "${CMAKE_CURRENT_BINARY_DIR}/pointer_input.mjs" COPYONLY)
configure_file("${CMAKE_CURRENT_SOURCE_DIR}/text_input.mjs" "${CMAKE_CURRENT_BINARY_DIR}/text_input.mjs" COPYONLY)
get_filename_component(_js_semantic_root "${Protobuf_DIR}/../../.." ABSOLUTE)
file(COPY "${_js_semantic_root}/licenses/" DESTINATION "${CMAKE_CURRENT_BINARY_DIR}/licenses/semantic")
file(COPY "${CANVAS_SKIA_SDK_ROOT}/licenses/" DESTINATION "${CMAKE_CURRENT_BINARY_DIR}/licenses/skia")
configure_file("${PROJECT_SOURCE_DIR}/.deps/nlohmann-json/LICENSE.MIT" "${CMAKE_CURRENT_BINARY_DIR}/licenses/nlohmann-json-LICENSE.MIT" COPYONLY)
install(DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/licenses/semantic"
  "${CMAKE_CURRENT_BINARY_DIR}/licenses/skia" DESTINATION js/licenses)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/licenses/nlohmann-json-LICENSE.MIT" DESTINATION js/licenses)
include(${PROJECT_SOURCE_DIR}/cmake/AxiomManagedFonts.cmake)
axiom_install_startup_font_licenses(js/licenses Unspecified)
foreach(face IN ITEMS Excalifont NotoSansLatin)
  configure_file("${PROJECT_SOURCE_DIR}/assets/fonts/imported/${face}/OFL.txt"
    "${CMAKE_CURRENT_BINARY_DIR}/licenses/fonts/${face}-OFL.txt" COPYONLY)
endforeach()
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/pointer_input.mjs" "${CMAKE_CURRENT_BINARY_DIR}/text_input.mjs" DESTINATION js)
install(FILES "$<TARGET_FILE:axiom_js_runtime>" DESTINATION js/internal)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/axiom.wasm" DESTINATION js)

# Explicit verification probe; excluded from ordinary SDK builds/install.
option(AXIOM_BUILD_G5_COVERAGE_PROBE "Build private exact coverage browser probe" OFF)
if(AXIOM_BUILD_G5_COVERAGE_PROBE)
  add_executable(g5_coverage_probe "${PROJECT_SOURCE_DIR}/runtime/render/tests/render_cache_test.cpp")
  target_link_libraries(g5_coverage_probe PRIVATE canvas_runtime_render)
  target_include_directories(g5_coverage_probe PRIVATE "${CANVAS_SKIA_SDK_ROOT}")
  target_compile_definitions(g5_coverage_probe PRIVATE G5_TEST_WEBGL=1)
  # The accepted Skia SDK omits RTTI; the private SkNoDrawCanvas oracle
  # must use the same policy. This target is never a consumer artifact.
  target_compile_options(g5_coverage_probe PRIVATE -fexceptions -fno-rtti)
  target_compile_features(g5_coverage_probe PRIVATE cxx_std_20)
  # The browser oracle drives SkSL compilation below the native test stack.
  # Reserve its own stack without changing the consumer module.
  target_link_options(g5_coverage_probe PRIVATE -fexceptions -sSTACK_SIZE=2MB
    -sASYNCIFY=1 -sASYNCIFY_STACK_SIZE=262144 -sMODULARIZE=1 -sEXPORT_NAME=createCacheProbe -sENVIRONMENT=web -sALLOW_MEMORY_GROWTH=1 -sMIN_WEBGL_VERSION=2 -sMAX_WEBGL_VERSION=2 -sEXIT_RUNTIME=1)
endif()
