cmake_minimum_required(VERSION 3.30)

project(canvas_v2_pocs VERSION 0.1.0 LANGUAGES C CXX)
include(cmake/AxiomSdkVersion.cmake)
include(cmake/AxiomBuildInfo.cmake)

option(AXIOM_G5_UR0_DIAGNOSTICS "Enable non-installed private UR0 observation variant" OFF)
if(AXIOM_G5_UR0_DIAGNOSTICS)
  if(NOT EMSCRIPTEN)
    message(FATAL_ERROR "UR0 diagnostics variant is Web qualification only; native collector tests are target-local")
  endif()
  add_compile_definitions(AXIOM_G5_UR0_DIAGNOSTICS=1)
  install(CODE "message(FATAL_ERROR \"UR0 qualification artifacts are not consumer install packages\")")
endif()
option(AXIOM_ENABLE_FRAME_TIMING "Enable private canonical-frame stage diagnostics (not a release profile)" OFF)
if(AXIOM_ENABLE_FRAME_TIMING)
  add_compile_definitions(AXIOM_ENABLE_FRAME_TIMING=1)
endif()

option(CANVAS_POC01_BUILD_TESTS "Build POC-01 unit and acceptance tests" ON)
option(CANVAS_POC01_ENABLE_SKIA "Build the Skia renderer and platform surfaces" OFF)
option(CANVAS_POC01_ENABLE_SANITIZERS "Enable available address/undefined behavior sanitizers" OFF)
option(CANVAS_POC01_WARNINGS_AS_ERRORS "Treat project warnings as errors" ON)
option(CANVAS_BUILD_POC01 "Build the POC-01 Shared Engine experiment" ON)
option(CANVAS_BUILD_POC02 "Build the POC-02 Ink Engine experiment" OFF)
option(CANVAS_POC02_BUILD_TESTS "Build POC-02 unit and conformance tests" ON)
option(CANVAS_POC02_ENABLE_SKIA "Build the POC-02 Skia preview adapter" OFF)
option(CANVAS_POC02_BUILD_PLATFORM_SHELLS "Build standalone POC-02 platform shells" ON)
option(CANVAS_POC02_ENABLE_SANITIZERS "Enable POC-02 address/undefined sanitizers" OFF)
option(CANVAS_POC02_WARNINGS_AS_ERRORS "Treat POC-02 warnings as errors" ON)
option(CANVAS_BUILD_POC03 "Build the POC-03 100K Scene experiment" OFF)
option(CANVAS_POC03_BUILD_TESTS "Build POC-03 unit and acceptance tests" ON)
option(CANVAS_POC03_ENABLE_SKIA "Build the POC-03 Skia compositor probe" OFF)
option(CANVAS_POC03_ENABLE_INK_INTEGRATION "Integrate the experimental POC-02 Ink contract" OFF)
option(CANVAS_POC03_ENABLE_SANITIZERS "Enable POC-03 host sanitizers" OFF)
option(CANVAS_BUILD_RF01 "Build the RF-01 Scene Rendering Foundation" OFF)
option(CANVAS_RF01_BUILD_TESTS "Build RF-01 contract and atomicity tests" ON)
option(CANVAS_BUILD_RENDER "Build the G3 Render Core foundation" OFF)
option(AXIOM_BUILD_RUNTIME_QUALIFICATION "Build retained Runtime qualification fixtures and tests" ON)
option(AXIOM_BUILD_QUALIFICATION_WEB_HOST "Build the legacy Web qualification fixture (not a product app)" OFF)
option(CANVAS_RENDER_BUILD_TESTS "Build G3 Render Core contract tests" ON)
option(CANVAS_BUILD_SEMANTIC "Build the G1 Semantic Kernel type boundary" OFF)
option(CANVAS_SEMANTIC_ENABLE_PROTOBUF "Build the semantic codec against generated Protobuf C++ runtime" OFF)
option(CANVAS_BUILD_POC05 "Build the POC-05 Hybrid Surface experiment" OFF)
option(CANVAS_POC05_BUILD_TESTS "Build POC-05 unit and contract tests" ON)
option(CANVAS_POC05_ENABLE_SANITIZERS "Enable POC-05 host sanitizers" OFF)
option(CANVAS_POC05_ENABLE_SKIA "Render the POC-05 Windows canvas with Skia" OFF)
option(AXIOM_BUILD_VERIFICATION "Build verification-only native hooks and hosts" OFF)
option(AXIOM_BUILD_BRUSH_LAB "Build the G4.5 programmable-brush qualification host" OFF)
option(AXIOM_BUILD_DEBUG_UI "Build the G4.5 Debug UI contracts/controller" OFF)
option(AXIOM_BUILD_MINIMAL_RUNTIME_HOST "Build the Windows Runtime verification shell by default" OFF)
option(AXIOM_BUILD_LEGACY_CANVAS_DEMO "Build the retired axiom_canvas_demo compatibility target (verification only)" OFF)
option(AXIOM_INSTALL_DEVELOPER_COMPONENTS "Install internal static archives for locked developer consumers" OFF)
option(AXIOM_BUILD_WINDOWS_SDK "Build the Windows consumer DLL" OFF)
option(CANVAS_BUILD_CONTROL "Build the shared RuntimeFacade control service" OFF)
if(CANVAS_BUILD_ARC OR CANVAS_BUILD_POC06)
  message(FATAL_ERROR "Arc/FastInk are retired; use the current Runtime and SDK adapters or an earlier source revision for historical reproduction")
endif()
set(AXIOM_DEBUG_UI_PROFILE "off" CACHE STRING "Debug UI profile: off, reference, controller, full")
set_property(CACHE AXIOM_DEBUG_UI_PROFILE PROPERTY STRINGS off reference controller full)
set(_AXIOM_DEBUG_UI_PROFILES off reference controller full)
option(AXIOM_DEBUG_UI_ENABLE_TRACE "Enable bounded Debug UI trace capability" OFF)
option(AXIOM_DEBUG_UI_ENABLE_SIBLING_OVERLAY "Enable non-default SiblingOverlay candidate" OFF)
if(NOT AXIOM_DEBUG_UI_PROFILE IN_LIST _AXIOM_DEBUG_UI_PROFILES)
  message(FATAL_ERROR "AXIOM_DEBUG_UI_PROFILE must be one of off, reference, controller, full")
endif()
if(NOT AXIOM_DEBUG_UI_PROFILE STREQUAL "off" AND NOT AXIOM_BUILD_DEBUG_UI)
  message(FATAL_ERROR "AXIOM_DEBUG_UI_PROFILE requires AXIOM_BUILD_DEBUG_UI=ON")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Skia's Windows GN toolchain is intentionally built against the static MSVC
# runtime. Keep every CMake target (including tests) on the same CRT so static
# archive link contracts remain consistent under clang-cl.
if(MSVC)
  if(CANVAS_POC01_ENABLE_SANITIZERS)
    # Clang's Windows AddressSanitizer runtime cannot link against the debug
    # static CRT. Retain a Debug build with symbols, but use /MT so the
    # sanitizer check matches the release Skia archive's CRT contract.
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded")
    if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
      message(FATAL_ERROR "POC-01 Windows sanitizers require the pinned clang-cl toolchain")
    endif()
    execute_process(
      COMMAND ${CMAKE_CXX_COMPILER} -print-resource-dir
      RESULT_VARIABLE CANVAS_POC01_CLANG_RESOURCE_STATUS
      OUTPUT_VARIABLE CANVAS_POC01_CLANG_RESOURCE_DIR
      OUTPUT_STRIP_TRAILING_WHITESPACE
    )
    file(TO_CMAKE_PATH "${CANVAS_POC01_CLANG_RESOURCE_DIR}"
         CANVAS_POC01_CLANG_RESOURCE_DIR)
    set(CANVAS_POC01_ASAN_RUNTIME
        "${CANVAS_POC01_CLANG_RESOURCE_DIR}/lib/windows/clang_rt.asan-x86_64.lib")
    if(NOT CANVAS_POC01_CLANG_RESOURCE_STATUS EQUAL 0 OR
       NOT EXISTS "${CANVAS_POC01_ASAN_RUNTIME}")
      message(FATAL_ERROR
        "clang-cl AddressSanitizer runtime was not found: ${CANVAS_POC01_ASAN_RUNTIME}")
    endif()
    # Apply instrumentation to the Runtime, tests, GoogleTest and C helpers.
    # Mixing annotated and unannotated MSVC STL objects is a link-time error.
    add_compile_options(/fsanitize=address)
    # CMake drives lld-link directly for the MSVC ABI, so supply the static-CRT
    # ASan runtime explicitly instead of forwarding a compiler-driver flag.
    add_link_options(
      /INCREMENTAL:NO
      "/wholearchive:${CANVAS_POC01_ASAN_RUNTIME}"
    )
  elseif(DEFINED CANVAS_SKIA_SDK_VARIANT AND
         CANVAS_SKIA_SDK_VARIANT MATCHES "^(release|debug|asan)$")
    # R1 Full SDK archives use Skia's static release CRT contract for every
    # variant. Debug and ASan retain assertions, instrumentation, and symbols,
    # but must not switch their consumers to /MTd.
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded")
    add_compile_definitions(
      _ITERATOR_DEBUG_LEVEL=0
      _HAS_ITERATOR_DEBUGGING=0
    )
  else()
    # Historical POC consumers do not select an SDK variant. Preserve their
    # established Debug CRT behavior so their locked reports stay reproducible.
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  endif()
endif()

# Match Skia's inline ABI to the published SDK variant independently of the
# application's NDEBUG setting. Tests deliberately keep standard assertions on
# while consuming the release SDK.
if(CANVAS_SKIA_SDK_VARIANT STREQUAL "release")
  add_compile_definitions(SK_RELEASE)
elseif(CANVAS_SKIA_SDK_VARIANT MATCHES "^(debug|asan)$")
  add_compile_definitions(SK_DEBUG)
endif()

include(CTest)
if(EMSCRIPTEN)
  option(AXIOM_WEB_PTHREADS "Build the Web SDK main engine with shared memory and pthreads" OFF)
  if(AXIOM_WEB_PTHREADS)
    # The CPU sidecar is a separate WASM module with its own fixed, private heap.
    add_compile_options("$<$<NOT:$<STREQUAL:$<TARGET_PROPERTY:NAME>,axiom_cpu_worker_kernel>>:-pthread>")
  endif()
endif()
option(AXIOM_FC08_QUALIFICATION_HOOKS "Enable private FC08 owner checkpoints in explicit verification builds" OFF)
if(AXIOM_FC08_QUALIFICATION_HOOKS AND
   (NOT BUILD_TESTING OR NOT AXIOM_BUILD_FC08_VERIFICATION))
  message(FATAL_ERROR "FC08 qualification hooks require BUILD_TESTING and AXIOM_BUILD_FC08_VERIFICATION")
endif()
if(AXIOM_BUILD_VERIFICATION)
  add_subdirectory(verification/native/platform)
endif()
if(CANVAS_BUILD_CONTROL OR CANVAS_BUILD_RF01 OR CANVAS_BUILD_SEMANTIC OR CANVAS_BUILD_RENDER OR
   AXIOM_BUILD_BRUSH_LAB OR AXIOM_BUILD_DEBUG_UI)
  add_subdirectory(runtime/foundation)
endif()
if(CANVAS_BUILD_CONTROL OR CANVAS_BUILD_RENDER OR CANVAS_BUILD_RF01 OR AXIOM_BUILD_DEBUG_UI OR AXIOM_BUILD_BRUSH_LAB)
  add_subdirectory(runtime/control)
endif()
if(CANVAS_BUILD_SEMANTIC OR CANVAS_BUILD_RF01 OR CANVAS_BUILD_RENDER)
  add_subdirectory(runtime/semantic)
endif()
if(CANVAS_BUILD_RF01 OR CANVAS_BUILD_RENDER)
  add_subdirectory(runtime/text)
  add_subdirectory(runtime/scene)
endif()
if(CANVAS_BUILD_RENDER OR CANVAS_BUILD_RF01)
  add_subdirectory(runtime/interaction)
endif()
if(CANVAS_BUILD_RENDER OR CANVAS_BUILD_RF01 OR AXIOM_BUILD_BRUSH_LAB)
  add_subdirectory(runtime/input)
  add_subdirectory(runtime/ink)
endif()
if(CANVAS_BUILD_RENDER OR CANVAS_BUILD_RF01)
  add_subdirectory(runtime/resources)
  add_subdirectory(runtime/scheduling)
  add_subdirectory(runtime/render)
  add_subdirectory(runtime/composition)
  add_subdirectory(sdk/common EXCLUDE_FROM_ALL)
  option(AXIOM_BUILD_NATIVE_SDK "Build the shared native Session/view binding" OFF)
  option(AXIOM_BUILD_JS_SDK "Build the standalone JavaScript/WASM SDK" OFF)
  if(EMSCRIPTEN AND (AXIOM_BUILD_JS_SDK OR AXIOM_INSTALL_DEVELOPER_COMPONENTS OR
                      (CANVAS_BUILD_RENDER AND AXIOM_BUILD_LEGACY_CANVAS_DEMO)))
    add_subdirectory(runtime/platform/web)
  endif()
  if(EMSCRIPTEN AND AXIOM_BUILD_JS_SDK)
    add_subdirectory(sdk/web)
  endif()
  # Initial C++ consumer profile: Windows x64 Release with the locked static
  # Semantic and Skia SDKs. Other platforms require their own package profile.
  if(AXIOM_INSTALL_DEVELOPER_COMPONENTS AND WIN32 AND MSVC AND NOT EMSCRIPTEN AND CANVAS_SEMANTIC_ENABLE_PROTOBUF AND CANVAS_RENDER_ENABLE_SKIA_HEADLESS
     AND CMAKE_BUILD_TYPE STREQUAL "Release" AND CMAKE_MSVC_RUNTIME_LIBRARY STREQUAL "MultiThreaded")
    install(TARGETS canvas_runtime_composition canvas_runtime_editor canvas_runtime_interaction
      canvas_runtime_render canvas_runtime_scene canvas_runtime_text canvas_runtime_ink
      canvas_runtime_input canvas_runtime_control canvas_runtime_semantic
      ARCHIVE DESTINATION lib)
    install(DIRECTORY runtime/foundation/include/ runtime/semantic/include/ runtime/input/include/ DESTINATION include PATTERN "g5_observation.hpp" EXCLUDE)
    install(FILES runtime/composition/include/canvas/runtime/runtime_composition.hpp
      runtime/composition/include/canvas/runtime/resource_binding.hpp DESTINATION include/canvas/runtime)
    install(FILES "${CANVAS_SKIA_SDK_ROOT}/runtime/windows/icudtl.dat" DESTINATION share/AxiomRuntime)
    get_filename_component(_axiom_semantic_root "${Protobuf_DIR}/../../.." ABSOLUTE)
    file(SHA256 "${_axiom_semantic_root}/manifest.json" AXIOM_RUNTIME_SEMANTIC_MANIFEST_SHA256)
    file(SHA256 "${CANVAS_SKIA_SDK_ROOT}/manifest.json" AXIOM_RUNTIME_SKIA_MANIFEST_SHA256)
    configure_file(cmake/AxiomRuntimeConfig.cmake.in AxiomRuntimeConfig.cmake @ONLY)
    install(FILES "${CMAKE_CURRENT_BINARY_DIR}/AxiomRuntimeConfig.cmake"
      DESTINATION lib/cmake/AxiomRuntime)
  endif()
  if(AXIOM_INSTALL_DEVELOPER_COMPONENTS AND EMSCRIPTEN AND CANVAS_SEMANTIC_ENABLE_PROTOBUF AND CANVAS_RENDER_ENABLE_SKIA_HEADLESS
     AND CMAKE_BUILD_TYPE STREQUAL "Release")
    install(TARGETS canvas_runtime_composition canvas_runtime_editor canvas_runtime_interaction
      canvas_runtime_render canvas_runtime_scene canvas_runtime_text canvas_runtime_ink
      canvas_runtime_input canvas_runtime_control canvas_runtime_semantic ARCHIVE DESTINATION lib)
    install(DIRECTORY runtime/foundation/include/ runtime/semantic/include/ runtime/input/include/ DESTINATION include PATTERN "g5_observation.hpp" EXCLUDE)
    install(FILES runtime/composition/include/canvas/runtime/runtime_composition.hpp
      runtime/composition/include/canvas/runtime/resource_binding.hpp DESTINATION include/canvas/runtime)
    install(FILES runtime/composition/include/canvas/platform/web_runtime_adapter.hpp
      DESTINATION include/canvas/platform)
    get_filename_component(_axiom_semantic_root "${Protobuf_DIR}/../../.." ABSOLUTE)
    file(SHA256 "${_axiom_semantic_root}/manifest.json" AXIOM_RUNTIME_SEMANTIC_MANIFEST_SHA256)
    file(SHA256 "${CANVAS_SKIA_SDK_ROOT}/manifest.json" AXIOM_RUNTIME_SKIA_MANIFEST_SHA256)
    execute_process(COMMAND "${CMAKE_CXX_COMPILER}" --version OUTPUT_VARIABLE _axiom_web_compiler_version
      RESULT_VARIABLE _axiom_web_compiler_result OUTPUT_STRIP_TRAILING_WHITESPACE)
    if(NOT _axiom_web_compiler_result EQUAL 0)
      message(FATAL_ERROR "Could not identify the Emscripten compiler")
    endif()
    string(REGEX MATCH "^[^\r\n]+" AXIOM_RUNTIME_WEB_COMPILER_ID "${_axiom_web_compiler_version}")
    configure_file(cmake/AxiomRuntimeWebConfig.cmake.in AxiomRuntimeConfig.cmake @ONLY)
    install(FILES "${CMAKE_CURRENT_BINARY_DIR}/AxiomRuntimeConfig.cmake" DESTINATION lib/cmake/AxiomRuntime)
  endif()
  if(WIN32 AND (CANVAS_RENDER_ENABLE_SKIA_HEADLESS OR CANVAS_RENDER_ENABLE_SKIA_PROGRAMMABLE_BRUSH))
    add_subdirectory(runtime/platform/windows)
  endif()
  if(BUILD_TESTING OR AXIOM_BUILD_MINIMAL_RUNTIME_HOST OR AXIOM_BUILD_DEBUG_UI)
    add_subdirectory(verification/minimal_runtime_host)
  endif()
  if((AXIOM_BUILD_WINDOWS_SDK OR AXIOM_BUILD_NATIVE_SDK) AND WIN32 AND MSVC
     AND CANVAS_SEMANTIC_ENABLE_PROTOBUF AND CANVAS_RENDER_ENABLE_SKIA_HEADLESS)
    add_subdirectory(sdk/windows)
  endif()
  if(AXIOM_BUILD_NATIVE_SDK)
    add_subdirectory(sdk/native)
  endif()
endif()
if(AXIOM_BUILD_DEBUG_UI)
  add_subdirectory(debug_ui)
endif()
if(CANVAS_BUILD_RENDER AND AXIOM_BUILD_LEGACY_CANVAS_DEMO)
  # Retired G3 host; the supported Web entrypoint is demos/web/example.html.
  add_subdirectory(verification/legacy_canvas)
endif()
if((BUILD_TESTING AND AXIOM_BUILD_RUNTIME_QUALIFICATION OR AXIOM_BUILD_QUALIFICATION_WEB_HOST)
   AND (CANVAS_BUILD_RENDER OR CANVAS_BUILD_RF01))
  add_subdirectory(verification/runtime_qualification)
endif()
if(CANVAS_BUILD_RENDER OR AXIOM_BUILD_BRUSH_LAB)
  add_subdirectory(apps/brush_lab)
endif()
if(CANVAS_BUILD_POC01)
  add_subdirectory(pocs/shared_engine)
endif()
if(CANVAS_BUILD_POC02)
  add_subdirectory(pocs/ink_engine)
endif()
if(CANVAS_BUILD_POC03 OR CANVAS_BUILD_POC05)
  add_subdirectory(pocs/large_scene)
endif()
if(CANVAS_BUILD_POC05)
  add_subdirectory(pocs/hybrid_surface)
endif()

option(AXIOM_BUILD_FC08_VERIFICATION "Build isolated FC08 verification materialization hosts" OFF)
if(AXIOM_BUILD_FC08_VERIFICATION)
  add_subdirectory(tests/fc08)
endif()

# Private engineering fixture/observer; never installed or exposed by the SDK.
if(BUILD_TESTING AND CANVAS_SEMANTIC_ENABLE_PROTOBUF AND TARGET canvas_runtime_render)
  add_executable(axiom_g5_scale_fixture verification/runners/g5/native/scale_fixture.cpp)
  target_link_libraries(axiom_g5_scale_fixture PRIVATE canvas_runtime_render canvas_runtime_ink)
  target_include_directories(axiom_g5_scale_fixture PRIVATE "${CMAKE_SOURCE_DIR}/.deps/nlohmann-json/single_include")
  target_compile_features(axiom_g5_scale_fixture PRIVATE cxx_std_20)
  find_package(Python3 COMPONENTS Interpreter QUIET)
  if(Python3_Interpreter_FOUND)
    add_test(NAME G5ScaleFixtureContract COMMAND "${Python3_EXECUTABLE}"
      "${CMAKE_SOURCE_DIR}/verification/tests/test_g5_scale_fixture.py" "$<TARGET_FILE:axiom_g5_scale_fixture>")
  endif()
endif()
