option(CANVAS_RENDER_ENABLE_SKIA_HEADLESS
    "Build the private G3 Headless Skia backend" OFF)
option(CANVAS_RENDER_ENABLE_SKIA_PROGRAMMABLE_BRUSH
    "Build the shared Skia programmable-DAB renderer" OFF)

add_library(canvas_runtime_render STATIC
    src/damage_tracker.cpp
    src/render_group_manager.cpp
    src/navigation_pixel_validity.cpp
    src/selection_region_geometry.cpp
    src/visibility_resolver.cpp
    src/direct_reference_source.cpp
    src/frame_plan.cpp
    src/editing_overlay.cpp
    src/render_backend.cpp
    src/surface_lifecycle.cpp
    src/render_target.cpp
    src/runtime_app_binding.cpp
    src/runtime_frame_coordinator.cpp
    src/presentation_tracker.cpp
    src/canonical_handoff.cpp
    src/preview_surface.cpp)
target_link_libraries(canvas_runtime_render PUBLIC canvas_runtime_scheduling canvas_runtime_resources)

include("${PROJECT_SOURCE_DIR}/cmake/AxiomRenderMemoryBudget.cmake")
axiom_render_memory_compile_definitions(canvas_runtime_render)

if(EMSCRIPTEN AND (CANVAS_RENDER_ENABLE_SKIA_HEADLESS OR
                   CANVAS_RENDER_ENABLE_SKIA_PROGRAMMABLE_BRUSH))
    target_sources(canvas_runtime_render PRIVATE src/webgl_surface_backend.cpp)
endif()

# Native Metal also runs the candidate executor without the Web worker profile.
if(BUILD_TESTING AND CANVAS_RENDER_ENABLE_SKIA_HEADLESS AND NOT EMSCRIPTEN AND
   (APPLE OR AXIOM_CPU_PENDING_ERASE))
  add_executable(axiom_cpu_candidate_executor_tests tests/cpu_candidate_executor_test.cpp)
  target_link_libraries(axiom_cpu_candidate_executor_tests PRIVATE canvas_runtime_render canvas_runtime_interaction CanvasSkia::Skia)
  add_test(NAME G5CpuCandidateExecutor COMMAND axiom_cpu_candidate_executor_tests)
  add_executable(axiom_cpu_contour_reuse_tests tests/cpu_contour_reuse_test.cpp)
  target_link_libraries(axiom_cpu_contour_reuse_tests PRIVATE canvas_runtime_render canvas_runtime_interaction CanvasSkia::Skia)
  add_test(NAME G5CpuContourReuse COMMAND axiom_cpu_contour_reuse_tests --core)
  add_test(NAME G5CpuContourReusePixels COMMAND axiom_cpu_contour_reuse_tests)
endif()

if(BUILD_TESTING AND CANVAS_RENDER_ENABLE_SKIA_HEADLESS AND AXIOM_CPU_PENDING_ERASE)
 foreach(kind numeric protocol compatibility)
  add_executable(axiom_cpu_local_exact_${kind}_tests tests/cpu_local_exact_${kind}_test.cpp)
  target_link_libraries(axiom_cpu_local_exact_${kind}_tests PRIVATE canvas_runtime_render canvas_runtime_interaction CanvasSkia::Skia)
  target_include_directories(axiom_cpu_local_exact_${kind}_tests PRIVATE "${PROJECT_SOURCE_DIR}/.deps/nlohmann-json/single_include")
 endforeach()
 add_test(NAME G5CpuLocalExactNumeric COMMAND axiom_cpu_local_exact_numeric_tests "${CMAKE_CURRENT_BINARY_DIR}/cpu-local-numeric.json")
 add_test(NAME G5CpuLocalExactCornerContact COMMAND axiom_cpu_local_exact_numeric_tests "${CMAKE_CURRENT_BINARY_DIR}/cpu-local-corner-contact.json" --corner-contact)
 add_test(NAME G5CpuLocalExactIdentity COMMAND axiom_cpu_local_exact_protocol_tests "${CMAKE_CURRENT_BINARY_DIR}/cpu-local-identity.json")
 add_test(NAME G5CpuLocalExactCompatibility COMMAND axiom_cpu_local_exact_compatibility_tests)
endif()

if(CANVAS_RENDER_ENABLE_SKIA_HEADLESS OR CANVAS_RENDER_ENABLE_SKIA_PROGRAMMABLE_BRUSH)
    if(CANVAS_RENDER_ENABLE_SKIA_HEADLESS)
      add_executable(axiom_headless_canvas_demo
        tools/headless_canvas_demo.cpp)
      target_link_libraries(axiom_headless_canvas_demo PRIVATE canvas_runtime_render)
      target_compile_features(axiom_headless_canvas_demo PRIVATE cxx_std_20)
      target_compile_definitions(axiom_headless_canvas_demo PRIVATE
        G3_07_SOURCE_ROOT="${PROJECT_SOURCE_DIR}")
    endif()
endif()

if(CANVAS_RENDER_ENABLE_SKIA_HEADLESS OR CANVAS_RENDER_ENABLE_SKIA_PROGRAMMABLE_BRUSH)
    if(NOT CANVAS_SKIA_SDK_ROOT)
        message(FATAL_ERROR "CANVAS_SKIA_SDK_ROOT is required for the Headless Skia consumer")
    endif()
    list(APPEND CMAKE_PREFIX_PATH "${CANVAS_SKIA_SDK_ROOT}")
    find_package(CanvasSkia CONFIG REQUIRED
        PATHS "${CANVAS_SKIA_SDK_ROOT}/lib/cmake/CanvasSkia"
        NO_DEFAULT_PATH
        NO_CMAKE_FIND_ROOT_PATH)
    find_package(Python3 COMPONENTS Interpreter REQUIRED)
    set(CANVAS_CHALK_GENERATED_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated")
    set(CANVAS_COMPACT_MATERIAL_HEADERS)
    foreach(material coverage material)
      if(material STREQUAL "coverage")
        set(material_symbol kInkCoverageSksl)
      else()
        set(material_symbol kInkMaterialSksl)
      endif()
      add_custom_command(
        OUTPUT "${CANVAS_CHALK_GENERATED_DIR}/ink_${material}_sksl.hpp"
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_binary.py"
                "${CANVAS_CHALK_GENERATED_DIR}/ink_${material}_sksl.hpp" "${material_symbol}"
                "${PROJECT_SOURCE_DIR}/runtime/ink/assets/compact-material-v1/${material}.sksl"
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_binary.py"
                "${PROJECT_SOURCE_DIR}/runtime/ink/assets/compact-material-v1/${material}.sksl")
      list(APPEND CANVAS_COMPACT_MATERIAL_HEADERS "${CANVAS_CHALK_GENERATED_DIR}/ink_${material}_sksl.hpp")
    endforeach()
    foreach(part coverage material)
      add_custom_command(OUTPUT "${CANVAS_CHALK_GENERATED_DIR}/crayon_${part}_v3_sksl.hpp"
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_binary.py"
                "${CANVAS_CHALK_GENERATED_DIR}/crayon_${part}_v3_sksl.hpp" "kCrayon_${part}_v3"
                "${PROJECT_SOURCE_DIR}/runtime/ink/assets/crayon-material-v3/${part}.sksl" --coverage-batch
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_binary.py"
                "${PROJECT_SOURCE_DIR}/runtime/ink/assets/crayon-material-v3/${part}.sksl")
      list(APPEND CANVAS_COMPACT_MATERIAL_HEADERS "${CANVAS_CHALK_GENERATED_DIR}/crayon_${part}_v3_sksl.hpp")
    endforeach()
    set(directional_crayon "${PROJECT_SOURCE_DIR}/runtime/ink/assets/crayon-directional-v1/coverage.sksl")
    add_custom_command(OUTPUT "${CANVAS_CHALK_GENERATED_DIR}/crayon_directional_sksl.hpp"
      COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_binary.py"
              "${CANVAS_CHALK_GENERATED_DIR}/crayon_directional_sksl.hpp" kDirectionalCrayon "${directional_crayon}" --coverage-batch
      DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_binary.py" "${directional_crayon}")
    list(APPEND CANVAS_COMPACT_MATERIAL_HEADERS "${CANVAS_CHALK_GENERATED_DIR}/crayon_directional_sksl.hpp")
    set(dry_edge_crayon "${PROJECT_SOURCE_DIR}/runtime/ink/assets/crayon-dry-edge-v1/coverage.sksl")
    add_custom_command(OUTPUT "${CANVAS_CHALK_GENERATED_DIR}/crayon_dry_edge_sksl.hpp"
      COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_binary.py"
              "${CANVAS_CHALK_GENERATED_DIR}/crayon_dry_edge_sksl.hpp" kDryEdgeCrayon "${dry_edge_crayon}" --coverage-batch
      DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_binary.py" "${dry_edge_crayon}")
    list(APPEND CANVAS_COMPACT_MATERIAL_HEADERS "${CANVAS_CHALK_GENERATED_DIR}/crayon_dry_edge_sksl.hpp")
    set(mottled_crayon "${PROJECT_SOURCE_DIR}/runtime/ink/assets/crayon-mottled-v1/coverage.sksl")
    add_custom_command(OUTPUT "${CANVAS_CHALK_GENERATED_DIR}/crayon_mottled_sksl.hpp"
      COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_binary.py"
              "${CANVAS_CHALK_GENERATED_DIR}/crayon_mottled_sksl.hpp" kMottledCrayon "${mottled_crayon}" --coverage-batch
      DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_binary.py" "${mottled_crayon}")
    list(APPEND CANVAS_COMPACT_MATERIAL_HEADERS "${CANVAS_CHALK_GENERATED_DIR}/crayon_mottled_sksl.hpp")
    foreach(part coverage material)
      add_custom_command(OUTPUT "${CANVAS_CHALK_GENERATED_DIR}/drywet_${part}_v3_sksl.hpp"
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_binary.py"
                "${CANVAS_CHALK_GENERATED_DIR}/drywet_${part}_v3_sksl.hpp" "kDryWet_${part}_v3"
                "${PROJECT_SOURCE_DIR}/runtime/ink/assets/chalk-watercolor-v3/${part}.sksl"
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_binary.py"
                "${PROJECT_SOURCE_DIR}/runtime/ink/assets/chalk-watercolor-v3/${part}.sksl")
      list(APPEND CANVAS_COMPACT_MATERIAL_HEADERS "${CANVAS_CHALK_GENERATED_DIR}/drywet_${part}_v3_sksl.hpp")
    endforeach()
    foreach(part coverage material)
      set(watercolor_wash "${PROJECT_SOURCE_DIR}/runtime/ink/assets/watercolor-wash-v1/${part}.sksl")
      add_custom_command(OUTPUT "${CANVAS_CHALK_GENERATED_DIR}/watercolor_wash_${part}_sksl.hpp"
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_binary.py"
                "${CANVAS_CHALK_GENERATED_DIR}/watercolor_wash_${part}_sksl.hpp" "kWatercolorWash_${part}"
                "${watercolor_wash}" --coverage-batch
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_binary.py" "${watercolor_wash}")
      list(APPEND CANVAS_COMPACT_MATERIAL_HEADERS "${CANVAS_CHALK_GENERATED_DIR}/watercolor_wash_${part}_sksl.hpp")
    endforeach()
    set(chalk_grain_edge "${PROJECT_SOURCE_DIR}/runtime/ink/assets/chalk-grain-edge-v1/coverage.sksl")
    add_custom_command(OUTPUT "${CANVAS_CHALK_GENERATED_DIR}/chalk_grain_edge_sksl.hpp"
      COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_binary.py"
              "${CANVAS_CHALK_GENERATED_DIR}/chalk_grain_edge_sksl.hpp" kChalkGrainEdge "${chalk_grain_edge}" --coverage-batch
      DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_binary.py" "${chalk_grain_edge}")
    list(APPEND CANVAS_COMPACT_MATERIAL_HEADERS "${CANVAS_CHALK_GENERATED_DIR}/chalk_grain_edge_sksl.hpp")
    set(pencil_graphite "${PROJECT_SOURCE_DIR}/runtime/ink/assets/pencil-graphite-v1/coverage.sksl")
    add_custom_command(OUTPUT "${CANVAS_CHALK_GENERATED_DIR}/pencil_graphite_sksl.hpp"
      COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_binary.py"
              "${CANVAS_CHALK_GENERATED_DIR}/pencil_graphite_sksl.hpp" kPencilGraphite "${pencil_graphite}" --coverage-batch
      DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_binary.py" "${pencil_graphite}")
    list(APPEND CANVAS_COMPACT_MATERIAL_HEADERS "${CANVAS_CHALK_GENERATED_DIR}/pencil_graphite_sksl.hpp")
    add_custom_target(canvas_compact_material_assets DEPENDS ${CANVAS_COMPACT_MATERIAL_HEADERS})
    add_custom_command(
      OUTPUT "${CANVAS_CHALK_GENERATED_DIR}/ink_material_v2_sksl.hpp"
      COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_binary.py"
              "${CANVAS_CHALK_GENERATED_DIR}/ink_material_v2_sksl.hpp" "kInkMaterialV2Sksl"
              "${PROJECT_SOURCE_DIR}/runtime/ink/assets/compact-material-v2/material.sksl"
      DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_binary.py"
              "${PROJECT_SOURCE_DIR}/runtime/ink/assets/compact-material-v2/material.sksl")
    add_custom_target(canvas_compact_material_v2_assets DEPENDS "${CANVAS_CHALK_GENERATED_DIR}/ink_material_v2_sksl.hpp")
    add_dependencies(canvas_runtime_render canvas_compact_material_v2_assets)
    add_custom_command(OUTPUT "${CANVAS_CHALK_GENERATED_DIR}/ink_coverage_v3_sksl.hpp"
      COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_binary.py"
              "${CANVAS_CHALK_GENERATED_DIR}/ink_coverage_v3_sksl.hpp" kInkCoverageV3Sksl
              "${PROJECT_SOURCE_DIR}/runtime/ink/assets/compact-material-v3/coverage.sksl" --coverage-batch
      DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_binary.py"
              "${PROJECT_SOURCE_DIR}/runtime/ink/assets/compact-material-v3/coverage.sksl")
    add_custom_target(canvas_compact_coverage_v3_assets DEPENDS "${CANVAS_CHALK_GENERATED_DIR}/ink_coverage_v3_sksl.hpp")
    add_dependencies(canvas_runtime_render canvas_compact_coverage_v3_assets)
    add_dependencies(canvas_runtime_render canvas_compact_material_assets)
    add_custom_command(
      OUTPUT "${CANVAS_CHALK_GENERATED_DIR}/chalk_shape_png.hpp"
      COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_binary.py"
              "${CANVAS_CHALK_GENERATED_DIR}/chalk_shape_png.hpp"
              "kCanvasChalkShapePng"
              "${PROJECT_SOURCE_DIR}/runtime/ink/assets/chalk-grain-v1/shape-screenshot-extract-v2.png"
      DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_binary.py"
              "${PROJECT_SOURCE_DIR}/runtime/ink/assets/chalk-grain-v1/shape-screenshot-extract-v2.png")
    add_custom_command(
      OUTPUT "${CANVAS_CHALK_GENERATED_DIR}/chalk_grain_png.hpp"
      COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_binary.py"
              "${CANVAS_CHALK_GENERATED_DIR}/chalk_grain_png.hpp"
              "kCanvasChalkGrainPng"
              "${PROJECT_SOURCE_DIR}/runtime/ink/assets/chalk-grain-v1/grain-screenshot-extract-v2.png"
      DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_binary.py"
              "${PROJECT_SOURCE_DIR}/runtime/ink/assets/chalk-grain-v1/grain-screenshot-extract-v2.png")
    add_custom_command(
      OUTPUT "${CANVAS_CHALK_GENERATED_DIR}/membrane_shape_png.hpp"
      COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_binary.py"
              "${CANVAS_CHALK_GENERATED_DIR}/membrane_shape_png.hpp"
              "kCanvasMembraneShapePng"
              "${PROJECT_SOURCE_DIR}/runtime/ink/assets/membrane-v1/shape.png"
      DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_binary.py"
              "${PROJECT_SOURCE_DIR}/runtime/ink/assets/membrane-v1/shape.png")
    add_custom_command(
      OUTPUT "${CANVAS_CHALK_GENERATED_DIR}/membrane_grain_png.hpp"
      COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_binary.py"
              "${CANVAS_CHALK_GENERATED_DIR}/membrane_grain_png.hpp"
              "kCanvasMembraneGrainPng"
              "${PROJECT_SOURCE_DIR}/runtime/ink/assets/membrane-v1/grain.png"
      DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_binary.py"
              "${PROJECT_SOURCE_DIR}/runtime/ink/assets/membrane-v1/grain.png")
    add_custom_target(canvas_chalk_texture_assets DEPENDS
      "${CANVAS_CHALK_GENERATED_DIR}/chalk_shape_png.hpp"
      "${CANVAS_CHALK_GENERATED_DIR}/chalk_grain_png.hpp"
      "${CANVAS_CHALK_GENERATED_DIR}/membrane_shape_png.hpp"
      "${CANVAS_CHALK_GENERATED_DIR}/membrane_grain_png.hpp")
    add_dependencies(canvas_runtime_render canvas_chalk_texture_assets)
    target_include_directories(canvas_runtime_render PRIVATE "${CANVAS_CHALK_GENERATED_DIR}")
    target_sources(canvas_runtime_render PRIVATE src/skia_headless_backend.cpp src/reference_validation_cache.cpp)
    target_sources(canvas_runtime_render PRIVATE src/image_resource.cpp src/image_encode.cpp)
    # Accepted Skia binaries omit RTTI; this private SkWStream subclass must match.
    if(MSVC)
      set_property(SOURCE src/image_encode.cpp APPEND PROPERTY COMPILE_OPTIONS /GR-)
    else()
      set_property(SOURCE src/image_encode.cpp APPEND PROPERTY COMPILE_OPTIONS -fno-rtti)
    endif()
    target_sources(canvas_runtime_render PRIVATE src/skia_text_resources.cpp)
    target_sources(canvas_runtime_render PRIVATE src/brush_outline_skia_path.cpp)
    target_sources(canvas_runtime_render PRIVATE src/skia_scene_renderer.cpp)
    target_sources(canvas_runtime_render PRIVATE src/skia_compact_material.cpp src/render_execution.cpp)
    target_sources(canvas_runtime_render PRIVATE src/skia_ink_backend.cpp)
    target_sources(canvas_runtime_render PRIVATE src/skia_surface_provider.cpp)
    target_sources(canvas_runtime_render PRIVATE src/cpu_exact_path_kernel.cpp src/cpu_local_exact.cpp src/cpu_candidate_executor.cpp)
    if(EMSCRIPTEN AND AXIOM_WEB_PTHREADS)
      # Emscripten otherwise discards catches; a depleted pthread pool must
      # return the candidate to the owner even if the second lane fails to start.
      set_property(SOURCE src/cpu_candidate_executor.cpp APPEND PROPERTY COMPILE_OPTIONS -fexceptions)
    elseif(BUILD_TESTING AND CANVAS_RENDER_ENABLE_SKIA_HEADLESS AND AXIOM_CPU_PENDING_ERASE AND NOT EMSCRIPTEN)
      set_property(SOURCE src/cpu_candidate_executor.cpp APPEND PROPERTY COMPILE_DEFINITIONS AXIOM_TEST_CPU_CANDIDATE_EXECUTOR)
      find_package(Threads REQUIRED)
      target_link_libraries(canvas_runtime_render PRIVATE Threads::Threads)
    endif()
    target_sources(canvas_runtime_render PRIVATE src/cpu_worker_protocol.cpp)
    if(EMSCRIPTEN)
      # Keep the resource-denial handlers for both staged and regular
      # preparation. Link-time exception support alone drops these catches.
      set_property(SOURCE src/skia_render_cache.cpp src/skia_renderer.cpp APPEND PROPERTY COMPILE_OPTIONS -fexceptions)
    endif()
    target_sources(canvas_runtime_render PRIVATE src/skia_renderer.cpp src/navigation_overview.cpp src/compact_preview_coverage.cpp src/material_preview_cache.cpp)
    target_sources(canvas_runtime_render PRIVATE src/skia_render_cache.cpp src/skia_object_runs.cpp src/skia_ink_layers.cpp src/skia_mask_history.cpp src/skia_navigation_tiles.cpp src/skia_prepared_geometry.cpp
        src/prepared_body_job.cpp)
    target_sources(canvas_runtime_render PRIVATE src/skia_brush_renderer.cpp)
    target_link_libraries(canvas_runtime_render PRIVATE CanvasSkia::Skia CanvasSkia::Paragraph)
    target_compile_definitions(canvas_runtime_render PUBLIC CANVAS_RENDER_HAS_SKIA=1)
endif()
target_include_directories(canvas_runtime_render PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${PROJECT_SOURCE_DIR}/runtime/scene/include
    ${PROJECT_SOURCE_DIR}/runtime/text/include)
target_link_libraries(canvas_runtime_render PUBLIC
    canvas_runtime_foundation canvas_runtime_semantic canvas_runtime_scene
    canvas_runtime_ink canvas_runtime_input)
target_compile_features(canvas_runtime_render PUBLIC cxx_std_20)

if(MSVC)
    target_compile_options(canvas_runtime_render PRIVATE /W4 /permissive- /WX /EHsc)
    target_compile_options(canvas_runtime_render PRIVATE /wd4702)
else()
    target_compile_options(canvas_runtime_render PRIVATE -Wall -Wextra -Wpedantic -Werror)
    if(EMSCRIPTEN)
        include(CheckCXXCompilerFlag)
        include(CMakePushCheckState)
        cmake_push_check_state(RESET)
        set(CMAKE_REQUIRED_FLAGS "-Werror")
        check_cxx_compiler_flag("-Wno-missing-designated-field-initializers"
            AXIOM_HAVE_MISSING_DESIGNATED_FIELD_SUPPRESSION)
        cmake_pop_check_state()
        if(AXIOM_HAVE_MISSING_DESIGNATED_FIELD_SUPPRESSION)
            target_compile_options(canvas_runtime_render PRIVATE
                -Wno-missing-designated-field-initializers)
        endif()
    endif()
endif()

# These contracts use CPU-side budgets, fake completion services and scene data.
# They need neither a Skia archive nor a GPU on a native host.
if(BUILD_TESTING AND (CANVAS_RENDER_ENABLE_SKIA_HEADLESS OR
   (CANVAS_RENDER_BUILD_TESTS AND NOT CMAKE_CROSSCOMPILING)))
    add_executable(axiom_gpu_retirement_contract_tests tests/gpu_retirement_contract_test.cpp)
    target_include_directories(axiom_gpu_retirement_contract_tests PRIVATE src)
    target_link_libraries(axiom_gpu_retirement_contract_tests PRIVATE canvas_runtime_render)
    add_test(NAME G5GpuRetirementContract COMMAND axiom_gpu_retirement_contract_tests)
    add_executable(axiom_tile_work_tests tests/tile_work_test.cpp)
    find_package(Threads REQUIRED)
    target_link_libraries(axiom_tile_work_tests PRIVATE canvas_runtime_render Threads::Threads)
    target_compile_features(axiom_tile_work_tests PRIVATE cxx_std_20)
    add_test(NAME G5TileWork COMMAND axiom_tile_work_tests)
    add_executable(axiom_render_damage_tests tests/damage_ownership_test.cpp)
    target_link_libraries(axiom_render_damage_tests PRIVATE canvas_runtime_render)
    add_test(NAME G5RenderDamage COMMAND axiom_render_damage_tests)
    add_executable(axiom_object_interaction_continuity_r2_tests
        tests/object_interaction_continuity_r2_test.cpp)
    target_link_libraries(axiom_object_interaction_continuity_r2_tests PRIVATE canvas_runtime_render)
    add_test(NAME G5ObjectInteractionLayoutIdentity
        COMMAND axiom_object_interaction_continuity_r2_tests)
endif()

if(BUILD_TESTING AND CANVAS_RENDER_ENABLE_SKIA_HEADLESS)
    add_executable(axiom_ur3_webgl_extensions_tests tests/ur3_webgl_extensions_test.cpp)
    target_compile_features(axiom_ur3_webgl_extensions_tests PRIVATE cxx_std_20)
    if(MSVC)
        target_compile_options(axiom_ur3_webgl_extensions_tests PRIVATE /W4 /WX /UNDEBUG)
    else()
        target_compile_options(axiom_ur3_webgl_extensions_tests PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
    endif()
    add_test(NAME UR3WebGlExtensionRenewal COMMAND axiom_ur3_webgl_extensions_tests)
    add_executable(axiom_gpu_resource_recovery_tests tests/gpu_resource_recovery_test.cpp)
    target_link_libraries(axiom_gpu_resource_recovery_tests PRIVATE canvas_runtime_render CanvasSkia::Skia)
    if(APPLE)
        target_link_libraries(axiom_gpu_resource_recovery_tests PRIVATE "-framework Foundation" objc)
        add_test(NAME G5GpuResourceRecovery COMMAND axiom_gpu_resource_recovery_tests)
    endif()
    add_executable(axiom_settled_zoom_start_tests tests/settled_zoom_start_test.cpp)
    target_link_libraries(axiom_settled_zoom_start_tests PRIVATE canvas_runtime_render CanvasSkia::Skia)
    target_include_directories(axiom_settled_zoom_start_tests PRIVATE "${PROJECT_SOURCE_DIR}/.deps/nlohmann-json/single_include")
    if(APPLE)
        target_link_libraries(axiom_settled_zoom_start_tests PRIVATE "-framework Foundation" objc)
        add_test(NAME G5HighDensityInsertedInk COMMAND axiom_settled_zoom_start_tests --high-density-ink)
    endif()
    add_test(NAME G5SettledZoomStart COMMAND axiom_settled_zoom_start_tests "${CMAKE_CURRENT_BINARY_DIR}/settled-zoom-start.json")
    add_test(NAME G5ColdZoomConnector COMMAND axiom_settled_zoom_start_tests --connector)
    add_executable(axiom_canonical_prepared_body_tests tests/canonical_prepared_body_test.cpp)
    target_link_libraries(axiom_canonical_prepared_body_tests PRIVATE canvas_runtime_render CanvasSkia::Skia)
    if(APPLE)
        target_link_libraries(axiom_canonical_prepared_body_tests PRIVATE "-framework Foundation" objc)
        # The default mode requires Metal. --bounded below uses CPU paths.
        add_test(NAME G5CanonicalPreparedBody COMMAND axiom_canonical_prepared_body_tests)
    endif()
    if(APPLE)
      add_executable(axiom_navigation_display_workavoidance_tests tests/navigation_display_workavoidance_test.cpp)
      target_link_libraries(axiom_navigation_display_workavoidance_tests PRIVATE canvas_runtime_render CanvasSkia::Skia "-framework Foundation" objc)
      target_include_directories(axiom_navigation_display_workavoidance_tests PRIVATE "${PROJECT_SOURCE_DIR}/.deps/nlohmann-json/single_include")
      add_test(NAME G5NavigationDisplayWorkavoidance COMMAND axiom_navigation_display_workavoidance_tests "${CMAKE_CURRENT_BINARY_DIR}/pc-proof-correctness.json")
      add_executable(axiom_progressive_clarity_tests tests/continuous_zoom_quality_test.cpp)
      target_link_libraries(axiom_progressive_clarity_tests PRIVATE canvas_runtime_render CanvasSkia::Skia "-framework Foundation" objc)
      target_include_directories(axiom_progressive_clarity_tests PRIVATE "${PROJECT_SOURCE_DIR}/.deps/nlohmann-json/single_include")
    endif()

    if(NOT EMSCRIPTEN)
        add_executable(axiom_temporary_retirement_safety_tests tests/temporary_retirement_safety_test.cpp)
        target_link_libraries(axiom_temporary_retirement_safety_tests PRIVATE canvas_runtime_render CanvasSkia::Skia)
        target_include_directories(axiom_temporary_retirement_safety_tests PRIVATE "${PROJECT_SOURCE_DIR}/.deps/nlohmann-json/single_include")
        add_test(NAME G5TemporaryRetirementSafetyRaster COMMAND axiom_temporary_retirement_safety_tests --raster)
    endif()
    if(APPLE)
        add_executable(axiom_temporary_retirement_wait_tests tests/temporary_retirement_wait_test.cpp)
        target_link_libraries(axiom_temporary_retirement_wait_tests PRIVATE canvas_runtime_render CanvasSkia::Skia "-framework Foundation" objc)
        target_include_directories(axiom_temporary_retirement_wait_tests PRIVATE "${PROJECT_SOURCE_DIR}/.deps/nlohmann-json/single_include")
        add_test(NAME G5TemporaryRetirementWait COMMAND axiom_temporary_retirement_wait_tests "${CMAKE_CURRENT_BINARY_DIR}/temporary-retirement-wait.json")
        target_compile_definitions(axiom_temporary_retirement_safety_tests PRIVATE AXIOM_TRANSIENT_DISPLAY_TESTS=1)
        target_link_libraries(axiom_temporary_retirement_safety_tests PRIVATE "-framework Foundation" objc)
        add_test(NAME G5TemporaryRetirementSafety COMMAND axiom_temporary_retirement_safety_tests "${CMAKE_CURRENT_BINARY_DIR}/temporary-retirement-safety.json")
        add_executable(axiom_temporary_retirement_completion_tests tests/temporary_retirement_completion_test.cpp)
        target_compile_definitions(axiom_temporary_retirement_completion_tests PRIVATE AXIOM_TRANSIENT_DISPLAY_TESTS=1)
        target_link_libraries(axiom_temporary_retirement_completion_tests PRIVATE canvas_runtime_render CanvasSkia::Skia "-framework Foundation" objc)
        target_include_directories(axiom_temporary_retirement_completion_tests PRIVATE "${PROJECT_SOURCE_DIR}/.deps/nlohmann-json/single_include")
        add_test(NAME G5TemporaryRetirementCompletion COMMAND axiom_temporary_retirement_completion_tests "${CMAKE_CURRENT_BINARY_DIR}/temporary-retirement-completion.json")
    endif()
    add_executable(axiom_canonical_latency_body_material_tests tests/canonical_latency_body_material_test.cpp)
    target_link_libraries(axiom_canonical_latency_body_material_tests PRIVATE canvas_runtime_render CanvasSkia::Skia)
    target_include_directories(axiom_canonical_latency_body_material_tests PRIVATE "${PROJECT_SOURCE_DIR}/.deps/nlohmann-json/single_include")
    if(APPLE)
        target_link_libraries(axiom_canonical_latency_body_material_tests PRIVATE "-framework Foundation" objc)
        add_test(NAME G5CanonicalLatencyBodyCore COMMAND axiom_canonical_latency_body_material_tests --core)
        add_test(NAME G5CanonicalLatencyBodyMaterial COMMAND axiom_canonical_latency_body_material_tests "${CMAKE_CURRENT_BINARY_DIR}/canonical-latency-body-material.json")
    endif()
    add_executable(axiom_postworker_render_reuse_tests tests/postworker_render_reuse_test.cpp)
    target_link_libraries(axiom_postworker_render_reuse_tests PRIVATE canvas_runtime_render CanvasSkia::Skia)
    target_include_directories(axiom_postworker_render_reuse_tests PRIVATE "${PROJECT_SOURCE_DIR}/.deps/nlohmann-json/single_include")
    if(APPLE)
        target_link_libraries(axiom_postworker_render_reuse_tests PRIVATE "-framework Foundation" objc)
        foreach(reuse_case warm leases)
            add_test(NAME G5PostworkerRenderReuse-${reuse_case}-core COMMAND axiom_postworker_render_reuse_tests
                ${reuse_case} "${CMAKE_CURRENT_BINARY_DIR}/render-reuse-${reuse_case}-core.json" --core)
        endforeach()
        foreach(reuse_case canonical warm cold leases rotation preview-prefix preview-gles v1-erase)
            add_test(NAME G5PostworkerRenderReuse-${reuse_case} COMMAND axiom_postworker_render_reuse_tests ${reuse_case} "${CMAKE_CURRENT_BINARY_DIR}/render-reuse-${reuse_case}.json")
        endforeach()
    endif()
    add_executable(axiom_cpu_postworker_replay_tests tests/cpu_postworker_replay_test.cpp)
    target_link_libraries(axiom_cpu_postworker_replay_tests PRIVATE canvas_runtime_render CanvasSkia::Skia)
    target_include_directories(axiom_cpu_postworker_replay_tests PRIVATE "${PROJECT_SOURCE_DIR}/.deps/nlohmann-json/single_include")
    add_test(NAME G5CpuPostworkerReplayReuse COMMAND axiom_cpu_postworker_replay_tests "${CMAKE_CURRENT_BINARY_DIR}/cpu-postworker-replay.json")
    if(AXIOM_ENABLE_FRAME_TIMING)
        add_executable(axiom_reference_validation_cache_tests tests/reference_validation_cache_test.cpp)
        target_compile_definitions(axiom_reference_validation_cache_tests PRIVATE AXIOM_TRANSIENT_DISPLAY_TESTS=1)
        target_link_libraries(axiom_reference_validation_cache_tests PRIVATE canvas_runtime_render CanvasSkia::Skia)
        target_include_directories(axiom_reference_validation_cache_tests PRIVATE "${PROJECT_SOURCE_DIR}/.deps/nlohmann-json/single_include")
        if(APPLE)
            target_link_libraries(axiom_reference_validation_cache_tests PRIVATE "-framework Foundation" objc)
        endif()
        add_test(NAME G5ImmutableValidationWork COMMAND axiom_reference_validation_cache_tests "${CMAKE_CURRENT_BINARY_DIR}/immutable-validation.json")
        foreach(mode handoff import confirm)
            add_test(NAME G5ImmutableValidationPressure_${mode} COMMAND axiom_reference_validation_cache_tests --remaining-mandatory ${mode})
        endforeach()
        add_test(NAME G5ImmutableValidationTransientPressure COMMAND axiom_reference_validation_cache_tests --transient-metadata-pressure)
        add_test(NAME G5ImmutableValidationPressureSafety COMMAND axiom_reference_validation_cache_tests --pressure-safety)
        add_test(NAME G5ImmutableValidationGpuAdmission COMMAND axiom_reference_validation_cache_tests --gpu-admission-safety)
        add_test(NAME G5ImmutableValidationCoverageLayer COMMAND axiom_reference_validation_cache_tests --coverage-layer-pressure)
        add_executable(axiom_render_range_traversal_tests tests/render_range_traversal_test.cpp)
        target_link_libraries(axiom_render_range_traversal_tests PRIVATE canvas_runtime_render CanvasSkia::Skia)
        target_include_directories(axiom_render_range_traversal_tests PRIVATE "${PROJECT_SOURCE_DIR}/.deps/nlohmann-json/single_include")
        if(NOT MSVC)
            target_compile_options(axiom_render_range_traversal_tests PRIVATE -fno-rtti)
        endif()
        if(APPLE)
            target_link_libraries(axiom_render_range_traversal_tests PRIVATE "-framework Foundation" objc)
        endif()
        add_test(NAME G5RenderRangeTraversal COMMAND axiom_render_range_traversal_tests "${CMAKE_CURRENT_BINARY_DIR}/render-range-traversal.json")
    endif()
    add_test(NAME G5CanonicalPreparedBodyBounded COMMAND axiom_canonical_prepared_body_tests --bounded)
    if(APPLE)
        add_test(NAME G5FountainEdgeCoverage COMMAND axiom_canonical_prepared_body_tests --fountain-edges)
        add_test(NAME G5CanonicalPreparedBodyPixels COMMAND axiom_canonical_prepared_body_tests --pixels)
        add_test(NAME G5CanonicalPreparedWorkingSet COMMAND axiom_canonical_prepared_body_tests --working-set)
    endif()
    add_executable(axiom_prepared_body_index_tests tests/prepared_body_index_test.cpp)
    target_link_libraries(axiom_prepared_body_index_tests PRIVATE canvas_runtime_render CanvasSkia::Skia)
    if(APPLE)
        target_link_libraries(axiom_prepared_body_index_tests PRIVATE "-framework Foundation" objc)
    endif()
    add_test(NAME G5PreparedBodyIndexCore COMMAND axiom_prepared_body_index_tests --core)
    add_test(NAME G5PreparedBodyIndex COMMAND axiom_prepared_body_index_tests)
    add_executable(axiom_render_execution_tests tests/render_execution_test.cpp)
    target_link_libraries(axiom_render_execution_tests PRIVATE canvas_runtime_render CanvasSkia::Skia)
    add_test(NAME G5RenderExecution COMMAND axiom_render_execution_tests)
    add_executable(axiom_erase_hit_tests tests/erase_hit_test.cpp)
    target_link_libraries(axiom_erase_hit_tests PRIVATE canvas_runtime_render)
    add_test(NAME G5EraseExactHit COMMAND axiom_erase_hit_tests)
    add_executable(axiom_render_batch_tests tests/skia_batch_test.cpp)
    target_link_libraries(axiom_render_batch_tests PRIVATE canvas_runtime_render CanvasSkia::Skia)
    target_compile_definitions(axiom_render_batch_tests PRIVATE G47_LATIN_FONT="${CanvasSkia_FONT_PATH}")
    if(MSVC)
        target_compile_options(axiom_render_batch_tests PRIVATE /GR-)
    else()
        target_compile_options(axiom_render_batch_tests PRIVATE -fno-rtti)
    endif()
    add_test(NAME G5SkiaBatch COMMAND axiom_render_batch_tests)
    add_executable(axiom_render_object_run_tests tests/skia_object_run_test.cpp)
    target_link_libraries(axiom_render_object_run_tests PRIVATE canvas_runtime_render CanvasSkia::Skia)
    target_compile_definitions(axiom_render_object_run_tests PRIVATE
      G47_LATIN_FONT="${CanvasSkia_FONT_PATH}"
      G47_IMAGE_FIXTURE="${PROJECT_SOURCE_DIR}/verification/fixtures/g47/image-stripes.png")
    add_test(NAME G5SkiaObjectRuns COMMAND axiom_render_object_run_tests)
    if(NOT EMSCRIPTEN AND CANVAS_RENDER_BUILD_TESTS)
        add_executable(axiom_incremental_erase_damage_tests tests/incremental_erase_damage_test.cpp)
        target_link_libraries(axiom_incremental_erase_damage_tests PRIVATE canvas_runtime_render CanvasSkia::Skia)
        add_test(NAME G5IncrementalEraseDamage COMMAND axiom_incremental_erase_damage_tests)
    endif()
    add_executable(axiom_render_cache_tests tests/render_cache_test.cpp)
    target_link_libraries(axiom_render_cache_tests PRIVATE canvas_runtime_render CanvasSkia::Skia)
    target_include_directories(axiom_render_cache_tests PRIVATE "${CANVAS_SKIA_SDK_ROOT}")
    if(MSVC)
        target_compile_options(axiom_render_cache_tests PRIVATE /GR-)
    else()
        target_compile_options(axiom_render_cache_tests PRIVATE -fno-rtti)
    endif()
    add_test(NAME G5RenderCache COMMAND axiom_render_cache_tests)
    add_test(NAME G5BackgroundBatching COMMAND axiom_render_cache_tests --background-batching)
    add_test(NAME LocalEditPresentation COMMAND axiom_render_cache_tests --local-edit-presentation)
    add_test(NAME G5OpaqueObjectLayers COMMAND axiom_render_cache_tests --opaque-object-layers)
    add_test(NAME G5LayerBounds COMMAND axiom_render_cache_tests --layer-bounds)
    add_test(NAME G5RetainedViewportEdge COMMAND axiom_render_cache_tests --retained-viewport-edge)
    add_test(NAME G5NavigationParentProbe COMMAND axiom_render_cache_tests --navigation-parent-probe)
    add_test(NAME G5ZoomInAfterInk COMMAND axiom_render_cache_tests --zoom-in-after-ink)
    add_test(NAME G5DragPreviewZoomHandoff COMMAND axiom_render_cache_tests --drag-preview-zoom-handoff)
    add_test(NAME G5ZoomInAfterShape COMMAND axiom_render_cache_tests --zoom-in-after-shape)
    add_test(NAME G5ConfirmedInkInsertNavigation COMMAND axiom_render_cache_tests --confirmed-ink-navigation)
    add_test(NAME G5DisjointMaskReplay COMMAND axiom_render_cache_tests --disjoint-mask-replay)
    add_test(NAME G5AppendedStrokeNavigation COMMAND axiom_render_cache_tests --appended-stroke-navigation)
    add_test(NAME G5TranslatedEdgeQueries COMMAND axiom_render_cache_tests --translated-edge-queries)
    add_test(NAME G5MovingRegionalPreparation COMMAND axiom_render_cache_tests --moving-regional-preparation)
    add_test(NAME G5ForegroundOverRestoredNavigation COMMAND axiom_render_cache_tests --foreground-over-restored-navigation)
    add_test(NAME G5ForegroundOverRestoredSource COMMAND axiom_render_cache_tests --foreground-over-restored-source)
    add_test(NAME G5MovingPanMaskedInk COMMAND axiom_render_cache_tests --moving-pan-masked-ink)
    add_test(NAME G5LargeFrozenEraseNavigation COMMAND axiom_render_cache_tests --large-frozen-erase-navigation)
    add_test(NAME G5IdleNavigationQuery COMMAND axiom_render_cache_tests --idle-navigation-query)
    add_test(NAME G5MarqueeSceneReuse COMMAND axiom_render_cache_tests --marquee-scene-only)
    add_test(NAME G5CanonicalPreparedCompatibility COMMAND axiom_render_cache_tests --exact-pressure-only)
    add_test(NAME G5LiveEraseGpuMiss COMMAND axiom_render_cache_tests --live-erase-gpu-miss-only)
    add_test(NAME G5LiveEraseDpr COMMAND axiom_render_cache_tests --live-dpr-only)
    add_test(NAME G5EraseScratchDamage COMMAND axiom_render_cache_tests --erase-scratch-only)
    add_test(NAME G5TranslatedV4Drag COMMAND axiom_render_cache_tests --translated-v4-only)
    add_test(NAME G5InkBodyMaskReuse COMMAND axiom_render_cache_tests --body-mask-only)
    add_test(NAME G5RegionalMaskValidity COMMAND axiom_render_cache_tests --regional-mask-only)
    add_test(NAME G5MaskedNavigationProgress COMMAND axiom_render_cache_tests --masked-progress-only)
    add_test(NAME G5V4CoverageFallback COMMAND axiom_render_cache_tests --v4-fallback-only)
    add_test(NAME G5MaskedCanonicalRecovery COMMAND axiom_render_cache_tests --masked-canonical-only)
    add_test(NAME G5ErasedMixedNavigation COMMAND axiom_render_cache_tests --masked-mixed-only)
    add_test(NAME G5RetainedZoomReentry COMMAND axiom_render_cache_tests --reentry-only)
    add_test(NAME G5MixedNavigationReentry COMMAND axiom_render_cache_tests --mixed-reentry-only)
    add_executable(axiom_ur2d_selection_up_tests tests/ur2d_selection_up_test.cpp)
    target_link_libraries(axiom_ur2d_selection_up_tests PRIVATE canvas_runtime_render CanvasSkia::Skia)
    add_test(NAME G5UR2DSelectionLocality COMMAND axiom_ur2d_selection_up_tests --candidate "${CMAKE_CURRENT_BINARY_DIR}/ur2d-selection")
    add_executable(axiom_erase_exact_canonical_tests tests/erase_exact_canonical_test.cpp)
    target_link_libraries(axiom_erase_exact_canonical_tests PRIVATE canvas_runtime_render CanvasSkia::Skia)
    add_test(NAME G5EraseExactCanonical COMMAND axiom_erase_exact_canonical_tests --verify "${CMAKE_CURRENT_BINARY_DIR}/erase-exact-canonical")
    add_executable(axiom_exact_query_working_set_tests tests/exact_query_working_set_test.cpp)
    add_executable(axiom_long_query_preparation_tests tests/long_query_preparation_test.cpp)
    add_executable(axiom_cpu_exact_kernel_tests tests/cpu_exact_kernel_test.cpp)
    add_executable(axiom_cpu_worker_protocol_tests tests/cpu_worker_protocol_test.cpp)
    add_executable(axiom_cpu_worker_behavior_red tests/cpu_worker_behavior_red.cpp)
    foreach(cpu_test axiom_cpu_exact_kernel_tests axiom_cpu_worker_protocol_tests axiom_cpu_worker_behavior_red)
      target_link_libraries(${cpu_test} PRIVATE canvas_runtime_render CanvasSkia::Skia)
      target_compile_features(${cpu_test} PRIVATE cxx_std_20)
    endforeach()
    add_test(NAME G5CpuExactKernel COMMAND axiom_cpu_exact_kernel_tests)
    add_test(NAME G5CpuWorkerProtocol COMMAND axiom_cpu_worker_protocol_tests)
    target_link_libraries(axiom_long_query_preparation_tests PRIVATE canvas_runtime_render CanvasSkia::Skia)
    target_compile_definitions(axiom_long_query_preparation_tests PRIVATE AXIOM_UR2D_TESTS=1)
    target_compile_features(axiom_long_query_preparation_tests PRIVATE cxx_std_20)
    add_test(NAME G5LongQueryPreparationPath COMMAND axiom_long_query_preparation_tests
      "${CMAKE_CURRENT_BINARY_DIR}/long-query-preparation.json")
    add_executable(axiom_exact_history_path_residency_tests tests/exact_history_path_residency_test.cpp)
    target_link_libraries(axiom_exact_history_path_residency_tests PRIVATE canvas_runtime_render CanvasSkia::Skia)
    target_compile_definitions(axiom_exact_history_path_residency_tests PRIVATE AXIOM_UR2D_TESTS=1)
    add_executable(axiom_exact_history_path_memory_tests tests/exact_history_path_memory_test.cpp)
    target_link_libraries(axiom_exact_history_path_memory_tests PRIVATE canvas_runtime_render CanvasSkia::Skia)
    target_compile_definitions(axiom_exact_history_path_memory_tests PRIVATE AXIOM_UR2D_TESTS=1)
    add_test(NAME G5ExactHistoryPathResidency COMMAND axiom_exact_history_path_residency_tests
      "${PROJECT_SOURCE_DIR}/verification/fixtures/g5/convergence-idle-up/long1600/final.axsnap"
      "${CMAKE_CURRENT_BINARY_DIR}/exact-history-path-residency.json" --verify)
    add_test(NAME G5ExactHistoryPathMemory COMMAND axiom_exact_history_path_memory_tests
      "${CMAKE_CURRENT_BINARY_DIR}/exact-history-path-memory.json")
    if(APPLE AND AXIOM_BUILD_RUNTIME_QUALIFICATION)
      add_executable(axiom_crossframe_history_runtime_tests tests/crossframe_history_runtime_test.cpp)
      target_link_libraries(axiom_crossframe_history_runtime_tests PRIVATE canvas_runtime_composition CanvasSkia::Skia "-framework Metal" "-framework Foundation")
      target_compile_definitions(axiom_crossframe_history_runtime_tests PRIVATE AXIOM_RUNTIME_QUALIFICATION=1 AXIOM_UR2D_TESTS=1)
      target_compile_features(axiom_crossframe_history_runtime_tests PRIVATE cxx_std_20)
      add_test(NAME G5CrossframeHistoryRuntime COMMAND axiom_crossframe_history_runtime_tests
        "${PROJECT_SOURCE_DIR}/verification/fixtures/g5/baseline-tail/growth6/initial.axsnap"
        "${CMAKE_CURRENT_BINARY_DIR}/crossframe-history-runtime.json" 10)
      set_tests_properties(G5CrossframeHistoryRuntime PROPERTIES ENVIRONMENT "CFH_VERIFY=1" TIMEOUT 180)
      add_executable(axiom_long_query_preparation_runtime_tests tests/long_query_preparation_runtime_test.cpp)
      target_link_libraries(axiom_long_query_preparation_runtime_tests PRIVATE canvas_runtime_composition CanvasSkia::Skia "-framework Metal" "-framework Foundation")
      target_compile_definitions(axiom_long_query_preparation_runtime_tests PRIVATE AXIOM_RUNTIME_QUALIFICATION=1 AXIOM_UR2D_TESTS=1)
      target_compile_features(axiom_long_query_preparation_runtime_tests PRIVATE cxx_std_20)
      add_test(NAME G5LongQueryPreparationRuntime COMMAND axiom_long_query_preparation_runtime_tests
        "${PROJECT_SOURCE_DIR}/verification/fixtures/g5/baseline-tail/growth6/initial.axsnap"
        "${CMAKE_CURRENT_BINARY_DIR}/long-query-preparation-runtime.json" 1)
      set_tests_properties(G5LongQueryPreparationRuntime PROPERTIES TIMEOUT 120)

    endif()
    add_executable(axiom_exact_owner_residency_tests tests/exact_owner_residency_test.cpp)
    add_executable(axiom_exact_owner_residency_pixels tests/exact_owner_residency_pixels.cpp)
    target_link_libraries(axiom_exact_owner_residency_pixels PRIVATE canvas_runtime_render CanvasSkia::Skia)
    if(APPLE)
      add_test(NAME G5ExactOwnerResidencyPixels COMMAND axiom_exact_owner_residency_pixels)
    endif()
    target_compile_definitions(axiom_exact_owner_residency_tests PRIVATE AXIOM_EXACT_OWNER_RESIDENCY=1)
    target_link_libraries(axiom_exact_owner_residency_tests PRIVATE canvas_runtime_render CanvasSkia::Skia)
    add_test(NAME G5ExactOwnerResidency COMMAND axiom_exact_owner_residency_tests
      "${PROJECT_SOURCE_DIR}/verification/fixtures/g5/baseline-tail/growth6/initial.axsnap"
      "${PROJECT_SOURCE_DIR}/verification/fixtures/g5/baseline-tail/growth6/final.axsnap"
      "${CMAKE_CURRENT_BINARY_DIR}/exact-owner-residency.json")
    target_compile_definitions(axiom_exact_query_working_set_tests PRIVATE AXIOM_EXACT_QUERY_WORKING_SET=1)
    target_link_libraries(axiom_exact_query_working_set_tests PRIVATE canvas_runtime_render CanvasSkia::Skia)
    add_test(NAME G5ExactQueryWorkingSet COMMAND axiom_exact_query_working_set_tests --verify
      "${PROJECT_SOURCE_DIR}/verification/fixtures/g5/baseline-tail/growth6/initial.axsnap"
      "${PROJECT_SOURCE_DIR}/verification/fixtures/g5/baseline-tail/growth6/final.axsnap"
      "${CMAKE_CURRENT_BINARY_DIR}/exact-query-working-set.json")
    add_executable(axiom_image_resource_tests tests/image_resource_test.cpp)
    target_link_libraries(axiom_image_resource_tests PRIVATE canvas_runtime_render)
    target_compile_features(axiom_image_resource_tests PRIVATE cxx_std_20)
    target_compile_definitions(axiom_image_resource_tests PRIVATE
      G47_IMAGE_FIXTURE="${PROJECT_SOURCE_DIR}/verification/fixtures/g47/image-stripes.png")
    if(MSVC)
      target_compile_options(axiom_image_resource_tests PRIVATE /W4 /permissive- /WX /EHsc /UNDEBUG)
    else()
      target_compile_options(axiom_image_resource_tests PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
    endif()
    add_test(NAME G47ImageResource COMMAND axiom_image_resource_tests)
    add_executable(axiom_text_pipeline_tests tests/text_pipeline_test.cpp)
    target_link_libraries(axiom_text_pipeline_tests PRIVATE canvas_runtime_render)
    target_include_directories(axiom_text_pipeline_tests PRIVATE ${PROJECT_SOURCE_DIR}/runtime/scene/tests)
    target_compile_definitions(axiom_text_pipeline_tests PRIVATE G47_LATIN_FONT="${CanvasSkia_FONT_PATH}")
    if(MSVC)
      target_compile_options(axiom_text_pipeline_tests PRIVATE /UNDEBUG)
    else()
      target_compile_options(axiom_text_pipeline_tests PRIVATE -UNDEBUG)
    endif()
    if(WIN32 AND CanvasSkia_ICU_DATA_PATH)
      add_custom_command(TARGET axiom_text_pipeline_tests POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CanvasSkia_ICU_DATA_PATH}"
          "$<TARGET_FILE_DIR:axiom_text_pipeline_tests>/icudtl.dat")
    endif()
    add_test(NAME G47TextPipeline COMMAND axiom_text_pipeline_tests)

    add_executable(axiom_render_brush_outline_skia_path_tests
        tests/brush_outline_skia_path_test.cpp)
    # This test consumes SkPath directly: use the locked SDK imported target,
    # as production does, instead of treating SDK headers as project headers.
    target_link_libraries(axiom_render_brush_outline_skia_path_tests
        PRIVATE canvas_runtime_render CanvasSkia::Skia)
    target_compile_definitions(axiom_render_brush_outline_skia_path_tests
        PRIVATE G45_SOURCE_ROOT="${PROJECT_SOURCE_DIR}")
    target_compile_features(axiom_render_brush_outline_skia_path_tests PRIVATE cxx_std_20)
    if(MSVC)
        target_compile_options(axiom_render_brush_outline_skia_path_tests
            PRIVATE /W4 /permissive- /WX /EHsc /UNDEBUG)
    else()
        target_compile_options(axiom_render_brush_outline_skia_path_tests
            PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
    endif()
    add_test(NAME G45BrushOutlineSkiaPath
        COMMAND axiom_render_brush_outline_skia_path_tests)

    add_executable(axiom_render_skia_ink_backend_tests
        tests/skia_ink_backend_test.cpp)
    target_link_libraries(axiom_render_skia_ink_backend_tests PRIVATE canvas_runtime_render)
    target_compile_features(axiom_render_skia_ink_backend_tests PRIVATE cxx_std_20)
    if(MSVC)
        target_compile_options(axiom_render_skia_ink_backend_tests
            PRIVATE /W4 /permissive- /WX /EHsc /UNDEBUG)
        if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
            target_compile_options(axiom_render_skia_ink_backend_tests
                PRIVATE /clang:-Wno-deprecated-declarations)
        else()
            target_compile_options(axiom_render_skia_ink_backend_tests PRIVATE /wd4996)
        endif()
    else()
      target_compile_options(axiom_render_skia_ink_backend_tests
        PRIVATE -Wall -Wextra -Wpedantic -Werror -Wno-deprecated-declarations -UNDEBUG)
    endif()
    add_test(NAME G4WindowsSkiaInkViewport
        COMMAND axiom_render_skia_ink_backend_tests)
    add_executable(axiom_render_skia_brush_primitive_tests
        tests/skia_brush_primitive_test.cpp)
    target_link_libraries(axiom_render_skia_brush_primitive_tests PRIVATE canvas_runtime_render)
    target_compile_features(axiom_render_skia_brush_primitive_tests PRIVATE cxx_std_20)
    if(MSVC)
        target_compile_options(axiom_render_skia_brush_primitive_tests
            PRIVATE /W4 /permissive- /WX /EHsc /UNDEBUG)
        if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
            target_compile_options(axiom_render_skia_brush_primitive_tests
                PRIVATE /clang:-Wno-deprecated-declarations)
        else()
            target_compile_options(axiom_render_skia_brush_primitive_tests PRIVATE /wd4996)
        endif()
    else()
        target_compile_options(axiom_render_skia_brush_primitive_tests PRIVATE -Wall -Wextra -Wpedantic -Werror -Wno-deprecated-declarations -UNDEBUG)
    endif()
    add_test(NAME G4SkiaBrushPrimitiveDab COMMAND axiom_render_skia_brush_primitive_tests)
    add_executable(axiom_render_chalk_texture_tests
        tests/chalk_texture_test.cpp)
    target_link_libraries(axiom_render_chalk_texture_tests PRIVATE canvas_runtime_render CanvasSkia::Skia)
    target_compile_features(axiom_render_chalk_texture_tests PRIVATE cxx_std_20)
    if(MSVC)
      target_compile_options(axiom_render_chalk_texture_tests
        PRIVATE /W4 /permissive- /WX /EHsc /UNDEBUG /wd4267 /wd4201)
    else()
      target_compile_options(axiom_render_chalk_texture_tests PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
      target_compile_options(axiom_render_chalk_texture_tests PRIVATE
        -Wno-error=gnu-zero-variadic-macro-arguments -Wno-error=nested-anon-types
        -Wno-error=gnu-anonymous-struct)
    endif()
    add_test(NAME G4SkiaChalkTexture COMMAND axiom_render_chalk_texture_tests)
    add_executable(axiom_render_chalk_continuous_texture_tests
        tests/chalk_continuous_texture_test.cpp)
    target_link_libraries(axiom_render_chalk_continuous_texture_tests PRIVATE canvas_runtime_render CanvasSkia::Skia)
    target_compile_features(axiom_render_chalk_continuous_texture_tests PRIVATE cxx_std_20)
    if(MSVC)
      target_compile_options(axiom_render_chalk_continuous_texture_tests
        PRIVATE /W4 /permissive- /WX /EHsc /UNDEBUG /wd4267 /wd4201)
    else()
      target_compile_options(axiom_render_chalk_continuous_texture_tests PRIVATE -Wall -Wextra -Wpedantic -Werror
        -Wno-error=gnu-zero-variadic-macro-arguments -Wno-error=nested-anon-types
        -Wno-error=gnu-anonymous-struct -UNDEBUG)
    endif()
    add_test(NAME G4SkiaChalkContinuousTexture COMMAND axiom_render_chalk_continuous_texture_tests)
    add_executable(axiom_ink_v2_work_tests tests/ink_v2_work_test.cpp)
    target_link_libraries(axiom_ink_v2_work_tests PRIVATE canvas_runtime_render)
    add_test(NAME InkV2Work COMMAND axiom_ink_v2_work_tests)
    add_test(NAME InkV2RetinaPreview COMMAND axiom_ink_v2_work_tests retina)
    add_executable(axiom_hot_preview_tile_tests tests/hot_preview_tile_test.cpp)
    target_link_libraries(axiom_hot_preview_tile_tests PRIVATE canvas_runtime_render CanvasSkia::Skia)
    add_test(NAME G5HotPreviewTile COMMAND axiom_hot_preview_tile_tests)
    add_executable(axiom_ink_v2_material_tests tests/ink_v2_material_test.cpp)
    target_link_libraries(axiom_ink_v2_material_tests PRIVATE canvas_runtime_render CanvasSkia::Skia)
    target_include_directories(axiom_ink_v2_material_tests PRIVATE "${CANVAS_SKIA_SDK_ROOT}")
    foreach(material marker chalk crayon water parity presets sampling cache scene-mask visual tuning quality wax directional-wax dry-edge-wax mottled-wax wax-mask drywet drywet-parity drywet-mask watercolor-wash chalk-grain-edge pencil-grain chunk-range preview-locality transformed-material-mask)
      add_test(NAME InkV2Material-${material} COMMAND axiom_ink_v2_material_tests ${material})
    endforeach()
endif()

if(BUILD_TESTING AND CANVAS_RENDER_ENABLE_SKIA_HEADLESS)
    add_executable(axiom_runtime_app_binding_tests
        tests/runtime_app_binding_test.cpp)
    target_link_libraries(axiom_runtime_app_binding_tests PRIVATE canvas_runtime_render)
    target_compile_features(axiom_runtime_app_binding_tests PRIVATE cxx_std_20)
    if(MSVC)
      target_compile_options(axiom_runtime_app_binding_tests PRIVATE /W4 /permissive- /WX /EHsc /UNDEBUG)
    else()
      target_compile_options(axiom_runtime_app_binding_tests PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
    endif()
    add_test(NAME G3RuntimeAppBinding COMMAND axiom_runtime_app_binding_tests)

    add_executable(axiom_runtime_isolation_tests
        tests/runtime_isolation_test.cpp)
    target_link_libraries(axiom_runtime_isolation_tests PRIVATE canvas_runtime_render)
    target_compile_features(axiom_runtime_isolation_tests PRIVATE cxx_std_20)
    if(MSVC)
      target_compile_options(axiom_runtime_isolation_tests PRIVATE /W4 /permissive- /WX /EHsc /UNDEBUG)
    else()
      target_compile_options(axiom_runtime_isolation_tests PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
    endif()
    add_test(NAME FC00XRuntimeIsolation COMMAND axiom_runtime_isolation_tests)
endif()

if(CANVAS_RENDER_BUILD_TESTS AND BUILD_TESTING AND CANVAS_RENDER_ENABLE_SKIA_HEADLESS)
    add_executable(axiom_render_headless_canvas_demo_tests
        tests/headless_canvas_demo_test.cpp)
    target_link_libraries(axiom_render_headless_canvas_demo_tests PRIVATE canvas_runtime_render)
    target_compile_features(axiom_render_headless_canvas_demo_tests PRIVATE cxx_std_20)
    target_compile_definitions(axiom_render_headless_canvas_demo_tests PRIVATE
        G3_07_DEMO_BINARY="$<TARGET_FILE:axiom_headless_canvas_demo>"
        G3_07_SOURCE_ROOT="${PROJECT_SOURCE_DIR}")
    if(MSVC)
        target_compile_options(axiom_render_headless_canvas_demo_tests
            PRIVATE /W4 /permissive- /WX /EHsc /UNDEBUG)
    else()
        target_compile_options(axiom_render_headless_canvas_demo_tests
            PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
    endif()
    add_dependencies(axiom_render_headless_canvas_demo_tests axiom_headless_canvas_demo)
    add_test(NAME G3HeadlessCanvasDemo COMMAND axiom_render_headless_canvas_demo_tests)

    add_executable(axiom_render_headless_skia_tests
        tests/skia_headless_backend_test.cpp)
    target_link_libraries(axiom_render_headless_skia_tests PRIVATE canvas_runtime_render CanvasSkia::Skia)
    target_compile_features(axiom_render_headless_skia_tests PRIVATE cxx_std_20)
    if(MSVC)
        target_compile_options(axiom_render_headless_skia_tests
            PRIVATE /W4 /permissive- /WX /EHsc /UNDEBUG)
    else()
        target_compile_options(axiom_render_headless_skia_tests
            PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG
                -Wno-missing-field-initializers)
    endif()
    add_test(NAME G3HeadlessSkia COMMAND axiom_render_headless_skia_tests)
    add_test(NAME FC05ConnectorPendingRaster COMMAND axiom_render_headless_skia_tests connector-pending)
    add_test(NAME FC05StickyFractionalProduction COMMAND axiom_render_headless_skia_tests production-sticky-fractional)
    add_test(NAME FC01TriangleConnectorRaster COMMAND axiom_render_headless_skia_tests fc01)

    add_executable(axiom_render_skia_chunk_range_entry_tests
        tests/skia_chunk_range_entry_test.cpp)
    target_link_libraries(axiom_render_skia_chunk_range_entry_tests PRIVATE
        canvas_runtime_render CanvasSkia::Skia)
    target_include_directories(axiom_render_skia_chunk_range_entry_tests PRIVATE
        "${CANVAS_SKIA_SDK_ROOT}")
    target_compile_features(axiom_render_skia_chunk_range_entry_tests PRIVATE cxx_std_20)
    if(MSVC)
        target_compile_options(axiom_render_skia_chunk_range_entry_tests
            PRIVATE /W4 /permissive- /WX /EHsc /UNDEBUG)
    else()
        target_compile_options(axiom_render_skia_chunk_range_entry_tests PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG
            -Wno-error=gnu-zero-variadic-macro-arguments -Wno-error=nested-anon-types
            -Wno-error=gnu-anonymous-struct)
    endif()
    add_test(NAME G5SkiaChunkRangeEntry
        COMMAND axiom_render_skia_chunk_range_entry_tests)
    add_executable(axiom_corner_join_tests tests/corner_join_test.cpp)
    target_link_libraries(axiom_corner_join_tests PRIVATE canvas_runtime_render CanvasSkia::Skia)
    target_include_directories(axiom_corner_join_tests PRIVATE "${CANVAS_SKIA_SDK_ROOT}")
    target_compile_features(axiom_corner_join_tests PRIVATE cxx_std_20)
    add_test(NAME G5CornerJoin COMMAND axiom_corner_join_tests)
    add_test(NAME G5FountainCrest COMMAND axiom_corner_join_tests --fountain-crest)
    add_executable(axiom_prepared_geometry_tests tests/prepared_geometry_test.cpp)
    target_link_libraries(axiom_prepared_geometry_tests PRIVATE canvas_runtime_render CanvasSkia::Skia)
    target_include_directories(axiom_prepared_geometry_tests PRIVATE "${CANVAS_SKIA_SDK_ROOT}")
    target_compile_features(axiom_prepared_geometry_tests PRIVATE cxx_std_20)
    if(MSVC)
      target_compile_options(axiom_prepared_geometry_tests PRIVATE /W4 /permissive- /WX /EHsc /UNDEBUG /GR-)
    else()
      # Published Skia omits RTTI for SkNoDrawCanvas. The recording oracle
      # derives from that SDK type and does not use RTTI itself.
      target_compile_options(axiom_prepared_geometry_tests PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG -fno-rtti
        -Wno-missing-field-initializers -Wno-error=gnu-zero-variadic-macro-arguments
        -Wno-error=nested-anon-types -Wno-error=gnu-anonymous-struct)
    endif()
    add_test(NAME G5PreparedGeometry COMMAND axiom_prepared_geometry_tests)
endif()

if(CANVAS_RENDER_BUILD_TESTS AND BUILD_TESTING)
    add_executable(axiom_runtime_frame_coordinator_tests
        tests/runtime_frame_coordinator_test.cpp)
    target_link_libraries(axiom_runtime_frame_coordinator_tests PRIVATE canvas_runtime_render)
    target_compile_features(axiom_runtime_frame_coordinator_tests PRIVATE cxx_std_20)
    if(MSVC)
      target_compile_options(axiom_runtime_frame_coordinator_tests PRIVATE /W4 /permissive- /WX /EHsc /UNDEBUG)
    else()
      target_compile_options(axiom_runtime_frame_coordinator_tests PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
    endif()
    add_test(NAME FC00XFrameCoordinator COMMAND axiom_runtime_frame_coordinator_tests)

    add_executable(axiom_render_target_tests tests/render_target_test.cpp)
    target_link_libraries(axiom_render_target_tests PRIVATE canvas_runtime_render)
    target_compile_features(axiom_render_target_tests PRIVATE cxx_std_20)
    if(MSVC)
        target_compile_options(axiom_render_target_tests PRIVATE /W4 /permissive- /WX /EHsc /UNDEBUG)
    else()
        target_compile_options(axiom_render_target_tests PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
    endif()
    add_test(NAME G3RenderTargetSwitching COMMAND axiom_render_target_tests)

    # These tests exercise the Skia-only providers below.  Keep them out of
    # non-Skia host configurations (such as POC-03/RF-01), where the provider
    # symbols are intentionally not compiled into canvas_runtime_render.
    if(CANVAS_RENDER_ENABLE_SKIA_HEADLESS)
      add_executable(axiom_render_skia_surface_provider_tests
          tests/skia_surface_provider_test.cpp)
      target_link_libraries(axiom_render_skia_surface_provider_tests
          PRIVATE canvas_runtime_render)
      target_compile_features(axiom_render_skia_surface_provider_tests PRIVATE cxx_std_20)
      if(MSVC)
        target_compile_options(axiom_render_skia_surface_provider_tests
          PRIVATE /W4 /permissive- /WX /EHsc /UNDEBUG)
      else()
        target_compile_options(axiom_render_skia_surface_provider_tests
          PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
      endif()
      add_test(NAME G3SkiaSurfaceProvider COMMAND axiom_render_skia_surface_provider_tests)

      add_executable(axiom_render_preview_surface_tests
          tests/preview_surface_test.cpp)
      target_link_libraries(axiom_render_preview_surface_tests
          PRIVATE canvas_runtime_render)
      target_compile_features(axiom_render_preview_surface_tests PRIVATE cxx_std_20)
      if(MSVC)
        target_compile_options(axiom_render_preview_surface_tests
          PRIVATE /W4 /permissive- /WX /EHsc /UNDEBUG)
      else()
        target_compile_options(axiom_render_preview_surface_tests
          PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
      endif()
      add_test(NAME G3PreviewSurface COMMAND axiom_render_preview_surface_tests)
    endif()

    add_executable(axiom_render_surface_presentation_tests
        tests/surface_presentation_test.cpp)
    target_link_libraries(axiom_render_surface_presentation_tests PRIVATE canvas_runtime_render)
    target_compile_features(axiom_render_surface_presentation_tests PRIVATE cxx_std_20)

    if(MSVC)
        target_compile_options(axiom_render_surface_presentation_tests
            PRIVATE /W4 /permissive- /WX /EHsc /UNDEBUG)
    else()
        target_compile_options(axiom_render_surface_presentation_tests
            PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
    endif()

    add_test(NAME G3SurfacePresentation COMMAND axiom_render_surface_presentation_tests)

    add_executable(axiom_render_frame_state_tests
        tests/frame_state_contract_test.cpp)
    target_link_libraries(axiom_render_frame_state_tests PRIVATE canvas_runtime_render)
    target_compile_features(axiom_render_frame_state_tests PRIVATE cxx_std_20)

    if(MSVC)
        target_compile_options(axiom_render_frame_state_tests
            PRIVATE /W4 /permissive- /WX /EHsc /UNDEBUG)
    else()
        target_compile_options(axiom_render_frame_state_tests
            PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
    endif()

    add_test(NAME G3FrameState COMMAND axiom_render_frame_state_tests)

    add_executable(axiom_render_editing_overlay_tests
        tests/editing_overlay_test.cpp)
    target_link_libraries(axiom_render_editing_overlay_tests PRIVATE canvas_runtime_render)
    target_compile_features(axiom_render_editing_overlay_tests PRIVATE cxx_std_20)
    if(MSVC)
        target_compile_options(axiom_render_editing_overlay_tests PRIVATE /W4 /permissive- /WX /EHsc /UNDEBUG)
    else()
        target_compile_options(axiom_render_editing_overlay_tests PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
    endif()
    add_test(NAME G46EditingOverlay COMMAND axiom_render_editing_overlay_tests)

    add_executable(axiom_render_visibility_tests
        tests/visibility_resolver_test.cpp)
    target_link_libraries(axiom_render_visibility_tests
        PRIVATE canvas_runtime_render canvas_runtime_scene)
    target_include_directories(axiom_render_visibility_tests
        PRIVATE ${PROJECT_SOURCE_DIR}/runtime/semantic/src)
    target_compile_features(axiom_render_visibility_tests PRIVATE cxx_std_20)

    if(MSVC)
        target_compile_options(axiom_render_visibility_tests
            PRIVATE /W4 /permissive- /WX /EHsc)
    else()
        target_compile_options(axiom_render_visibility_tests
            PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
    endif()

    add_test(NAME G3Visibility COMMAND axiom_render_visibility_tests)

    add_executable(axiom_render_direct_reference_tests
        tests/direct_reference_source_test.cpp)
    target_link_libraries(axiom_render_direct_reference_tests
        PRIVATE canvas_runtime_render canvas_runtime_scene canvas_runtime_semantic)
    target_include_directories(axiom_render_direct_reference_tests
        PRIVATE ${PROJECT_SOURCE_DIR}/runtime/semantic/src)
    target_compile_features(axiom_render_direct_reference_tests PRIVATE cxx_std_20)

    if(MSVC)
        target_compile_options(axiom_render_direct_reference_tests
            PRIVATE /W4 /permissive- /WX /EHsc)
    else()
        target_compile_options(axiom_render_direct_reference_tests
            PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
    endif()

    add_test(NAME G3DirectReference COMMAND axiom_render_direct_reference_tests)

    if(CANVAS_RENDER_ENABLE_SKIA_HEADLESS)
        add_executable(axiom_transient_reference_tests tests/transient_reference_test.cpp)
        target_link_libraries(axiom_transient_reference_tests PRIVATE
            canvas_runtime_render canvas_runtime_ink CanvasSkia::Skia)
        target_include_directories(axiom_transient_reference_tests PRIVATE
            ${PROJECT_SOURCE_DIR}/runtime/semantic/src)
        target_compile_features(axiom_transient_reference_tests PRIVATE cxx_std_20)
        add_test(NAME G5TransientReference COMMAND axiom_transient_reference_tests)
    endif()

    add_executable(axiom_render_frame_orchestration_tests
        tests/frame_orchestration_test.cpp)
    target_link_libraries(axiom_render_frame_orchestration_tests
        PRIVATE canvas_runtime_render canvas_runtime_scene canvas_runtime_semantic)
    target_compile_features(axiom_render_frame_orchestration_tests PRIVATE cxx_std_20)

    if(MSVC)
        target_compile_options(axiom_render_frame_orchestration_tests
            PRIVATE /W4 /permissive- /WX /EHsc /UNDEBUG)
    else()
        target_compile_options(axiom_render_frame_orchestration_tests
            PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
    endif()

    add_test(NAME G3FrameOrchestration COMMAND axiom_render_frame_orchestration_tests)

    add_executable(axiom_canonical_handoff_tests tests/canonical_handoff_test.cpp)
    target_link_libraries(axiom_canonical_handoff_tests PRIVATE canvas_runtime_render)
    target_compile_features(axiom_canonical_handoff_tests PRIVATE cxx_std_20)
    if(MSVC)
        target_compile_options(axiom_canonical_handoff_tests PRIVATE /W4 /permissive- /WX /EHsc /UNDEBUG)
    else()
        target_compile_options(axiom_canonical_handoff_tests PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
    endif()
    add_test(NAME G4CanonicalHandoff COMMAND axiom_canonical_handoff_tests)
endif()

if(CANVAS_RENDER_BUILD_TESTS AND BUILD_TESTING)
  add_executable(axiom_shared_scene_tests tests/shared_scene_test.cpp)
  target_link_libraries(axiom_shared_scene_tests PRIVATE canvas_runtime_render)
  if(TARGET CanvasSkia::Skia)
    target_link_libraries(axiom_shared_scene_tests PRIVATE CanvasSkia::Skia)
  endif()
  target_include_directories(axiom_shared_scene_tests PRIVATE ${PROJECT_SOURCE_DIR}/runtime/semantic/src)
  target_compile_features(axiom_shared_scene_tests PRIVATE cxx_std_20)
  add_test(NAME G5SharedScenePayload COMMAND axiom_shared_scene_tests --payload)
  add_test(NAME G5SharedSceneSnapshot COMMAND axiom_shared_scene_tests --snapshot)
  add_test(NAME G5SharedSceneIndex COMMAND axiom_shared_scene_tests --index)
  add_test(NAME G5SharedSceneReaders COMMAND axiom_shared_scene_tests --readers)
  if(CANVAS_RENDER_ENABLE_SKIA_HEADLESS)
    add_test(NAME G5NavigationBackgroundPrewarm COMMAND axiom_shared_scene_tests --background-prewarm)
    add_test(NAME G5SharedSceneRetention COMMAND axiom_shared_scene_tests --retention)
    add_test(NAME G5SharedSceneParity COMMAND axiom_shared_scene_tests --parity)
  endif()
endif()

if(BUILD_TESTING AND AXIOM_BUILD_RUNTIME_QUALIFICATION AND NOT EMSCRIPTEN)
  if(CANVAS_RENDER_ENABLE_SKIA_HEADLESS)
    add_executable(g5_transient_reference_component
      ${PROJECT_SOURCE_DIR}/verification/runners/g5/native/transient_reference.cpp)
    target_link_libraries(g5_transient_reference_component PRIVATE
      canvas_runtime_render canvas_runtime_ink)
    target_include_directories(g5_transient_reference_component PRIVATE
      ${PROJECT_SOURCE_DIR}/runtime/semantic/src
      ${PROJECT_SOURCE_DIR}/.deps/nlohmann-json/single_include)
    target_compile_features(g5_transient_reference_component PRIVATE cxx_std_20)
    add_executable(axiom_ur0_fixture_oracle
      ${PROJECT_SOURCE_DIR}/verification/runners/g5/ur0/fixture_oracle.cpp
      ${PROJECT_SOURCE_DIR}/runtime/ink/src/compact_brush_session.cpp
      ${PROJECT_SOURCE_DIR}/runtime/ink/src/compact_brush_quality.cpp)
    target_link_libraries(axiom_ur0_fixture_oracle PRIVATE
      canvas_runtime_render canvas_runtime_ink CanvasSkia::Skia)
    target_include_directories(axiom_ur0_fixture_oracle PRIVATE
      ${PROJECT_SOURCE_DIR}/.deps/nlohmann-json/single_include)
    target_compile_features(axiom_ur0_fixture_oracle PRIVATE cxx_std_20)
    # Match WASM scalar arithmetic for the independent knot replay. Native ARM
    # contraction otherwise changes a few coordinates by ~1e-13. This flag is
    # oracle-local; no production or third-party library is rebuilt/replaced.
    if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
      target_compile_options(axiom_ur0_fixture_oracle PRIVATE -ffp-contract=off)
    endif()
  endif()
  add_executable(axiom_g5_observation_identity_tests tests/g5_observation_identity_test.cpp
    ${PROJECT_SOURCE_DIR}/runtime/foundation/src/g5_observation.cpp)
  target_compile_definitions(axiom_g5_observation_identity_tests PRIVATE AXIOM_G5_UR0_DIAGNOSTICS=1)
  target_include_directories(axiom_g5_observation_identity_tests PRIVATE
    ${PROJECT_SOURCE_DIR}/runtime/foundation/include ${PROJECT_SOURCE_DIR}/runtime/semantic/include
    ${PROJECT_SOURCE_DIR}/runtime/render/include ${PROJECT_SOURCE_DIR}/runtime/resources/include
    ${PROJECT_SOURCE_DIR}/runtime/scene/include ${PROJECT_SOURCE_DIR}/runtime/ink/include
    ${PROJECT_SOURCE_DIR}/runtime/input/include ${PROJECT_SOURCE_DIR}/runtime/text/include
    ${PROJECT_SOURCE_DIR}/.deps/nlohmann-json/single_include)
  target_compile_features(axiom_g5_observation_identity_tests PRIVATE cxx_std_20)
  add_test(NAME G5Ur0ObservationIdentity COMMAND axiom_g5_observation_identity_tests)
endif()

if(BUILD_TESTING AND CANVAS_RENDER_ENABLE_SKIA_HEADLESS)
    add_executable(axiom_ur2a_current_composition_tests tests/ur2a_current_composition_test.cpp)
    target_link_libraries(axiom_ur2a_current_composition_tests PRIVATE canvas_runtime_render CanvasSkia::Skia)
    target_include_directories(axiom_ur2a_current_composition_tests PRIVATE ${PROJECT_SOURCE_DIR}/runtime/semantic/src)
    target_compile_features(axiom_ur2a_current_composition_tests PRIVATE cxx_std_20)
    if(MSVC)
        target_compile_options(axiom_ur2a_current_composition_tests PRIVATE /UNDEBUG)
    else()
        target_compile_options(axiom_ur2a_current_composition_tests PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
    endif()
    add_test(NAME G5UR2ACompositionProof COMMAND axiom_ur2a_current_composition_tests)
endif()

if(BUILD_TESTING AND CANVAS_RENDER_ENABLE_SKIA_HEADLESS AND APPLE)
    add_executable(axiom_ur2a_mask_isolation_tests tests/ur2a_mask_isolation_test.cpp)
    target_link_libraries(axiom_ur2a_mask_isolation_tests PRIVATE canvas_runtime_render CanvasSkia::Skia "-framework Foundation" objc)
    target_compile_features(axiom_ur2a_mask_isolation_tests PRIVATE cxx_std_20)
    target_compile_options(axiom_ur2a_mask_isolation_tests PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
    add_test(NAME G5UR2AMaskIsolationDirect COMMAND axiom_ur2a_mask_isolation_tests direct)
    add_test(NAME G5UR2AMaskIsolationPrepared COMMAND axiom_ur2a_mask_isolation_tests prepared)
    add_test(NAME G5UR2AMaskIsolationBackdrop COMMAND axiom_ur2a_mask_isolation_tests backdrop)
    add_test(NAME G5UR2AMaskIsolationLegacy COMMAND axiom_ur2a_mask_isolation_tests legacy)
endif()

if(BUILD_TESTING AND AXIOM_BUILD_RUNTIME_QUALIFICATION AND CANVAS_RENDER_ENABLE_SKIA_HEADLESS AND NOT EMSCRIPTEN)
  add_executable(axiom_ur2b_exact_oracle ${PROJECT_SOURCE_DIR}/verification/runners/g5/ur2b_exact_oracle.cpp)
  target_link_libraries(axiom_ur2b_exact_oracle PRIVATE canvas_runtime_render canvas_runtime_ink CanvasSkia::Skia)
  target_include_directories(axiom_ur2b_exact_oracle PRIVATE ${PROJECT_SOURCE_DIR}/.deps/nlohmann-json/single_include)
  target_compile_features(axiom_ur2b_exact_oracle PRIVATE cxx_std_20)
endif()

if(BUILD_TESTING AND AXIOM_BUILD_RUNTIME_QUALIFICATION AND CANVAS_RENDER_ENABLE_SKIA_HEADLESS AND NOT EMSCRIPTEN)
  add_executable(axiom_ur2b_exact_query_tests tests/ur2b_exact_query_test.cpp)
  target_link_libraries(axiom_ur2b_exact_query_tests PRIVATE canvas_runtime_render CanvasSkia::Skia)
  if(APPLE)
    target_link_libraries(axiom_ur2b_exact_query_tests PRIVATE "-framework Foundation" objc)
    add_test(NAME G5UR2BExactBodySharing COMMAND axiom_ur2b_exact_query_tests BodySharing)
  endif()
  target_include_directories(axiom_ur2b_exact_query_tests PRIVATE ${PROJECT_SOURCE_DIR}/.deps/nlohmann-json/single_include)
  target_compile_features(axiom_ur2b_exact_query_tests PRIVATE cxx_std_20)
  foreach(kind Parity Locality Invalidation Pressure)
    add_test(NAME G5UR2BExact${kind} COMMAND axiom_ur2b_exact_query_tests ${kind})
  endforeach()
endif()

if(TARGET axiom_ur2b_exact_oracle)
  add_executable(axiom_ur2b_exact_candidate ${PROJECT_SOURCE_DIR}/verification/runners/g5/ur2b_exact_oracle.cpp)
  target_link_libraries(axiom_ur2b_exact_candidate PRIVATE canvas_runtime_render canvas_runtime_ink CanvasSkia::Skia)
  target_include_directories(axiom_ur2b_exact_candidate PRIVATE ${PROJECT_SOURCE_DIR}/.deps/nlohmann-json/single_include)
  target_compile_definitions(axiom_ur2b_exact_candidate PRIVATE UR2B_CANDIDATE_QUERY=1)
  target_compile_features(axiom_ur2b_exact_candidate PRIVATE cxx_std_20)
endif()

if(BUILD_TESTING AND CANVAS_RENDER_ENABLE_SKIA_HEADLESS)
 add_executable(axiom_ur2c_mask_history_tests tests/ur2c_mask_history_test.cpp)
 target_link_libraries(axiom_ur2c_mask_history_tests PRIVATE canvas_runtime_render CanvasSkia::Skia)
 if(APPLE)
  target_link_libraries(axiom_ur2c_mask_history_tests PRIVATE "-framework Foundation" objc)
  add_test(NAME G5UR2CHistoryProgressSafety COMMAND axiom_ur2c_mask_history_tests --progress-safety)
  add_test(NAME G5UR2CHistoryProgress COMMAND axiom_ur2c_mask_history_tests --progress)
  add_test(NAME G5UR2CHistoryExactParity COMMAND axiom_ur2c_mask_history_tests --exact)
  add_test(NAME G5UR2CHistoryPlanReuse COMMAND axiom_ur2c_mask_history_tests --reuse)
 endif()
 add_test(NAME G5UR2CHistoryInvalidation COMMAND axiom_ur2c_mask_history_tests --invalidation)
 add_test(NAME G5UR2CLeaseAccounting COMMAND axiom_ur2c_mask_history_tests --lease)
 add_test(NAME G5UR2CHistoryAdmission COMMAND axiom_ur2c_mask_history_tests --admission)
endif()

# Private native fault injection is never compiled into ordinary Web consumers.
if(CANVAS_RENDER_BUILD_TESTS AND CANVAS_RENDER_ENABLE_SKIA_HEADLESS AND NOT EMSCRIPTEN)
 add_executable(axiom_g5_convergence_context_tests tests/g5_convergence_context_test.cpp)
 target_link_libraries(axiom_g5_convergence_context_tests PRIVATE canvas_runtime_render CanvasSkia::Skia)
 target_compile_definitions(axiom_g5_convergence_context_tests PRIVATE AXIOM_TRANSIENT_DISPLAY_TESTS=1)
 target_compile_features(axiom_g5_convergence_context_tests PRIVATE cxx_std_20)
 if(MSVC)
  target_compile_options(axiom_g5_convergence_context_tests PRIVATE /W4 /WX /UNDEBUG)
 else()
  target_compile_options(axiom_g5_convergence_context_tests PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
 endif()
 add_test(NAME G5ConvergenceContextRelease COMMAND axiom_g5_convergence_context_tests)
 target_compile_definitions(canvas_runtime_render PRIVATE AXIOM_TRANSIENT_DISPLAY_TESTS=1)
 if(AXIOM_BUILD_RUNTIME_QUALIFICATION)
  target_compile_definitions(canvas_runtime_render PRIVATE AXIOM_UR2D_TESTS=1)
 endif()
 add_executable(axiom_render_memory_budget_tests tests/render_memory_budget_test.cpp)
 target_compile_definitions(axiom_render_memory_budget_tests PRIVATE AXIOM_TRANSIENT_DISPLAY_TESTS=1)
 axiom_render_memory_compile_definitions(axiom_render_memory_budget_tests)
 target_link_libraries(axiom_render_memory_budget_tests PRIVATE canvas_runtime_render CanvasSkia::Skia)
 if(APPLE)
  target_link_libraries(axiom_render_memory_budget_tests PRIVATE "-framework Foundation" objc)
 endif()
 add_test(NAME G5RenderMemoryBudget COMMAND axiom_render_memory_budget_tests)
 # The retry driver has no implementation outside Metal.
 if(APPLE)
  add_executable(axiom_transient_display_retry_tests tests/transient_display_retry_test.cpp)
  target_compile_definitions(axiom_transient_display_retry_tests PRIVATE AXIOM_TRANSIENT_DISPLAY_TESTS=1)
  target_compile_definitions(axiom_transient_display_retry_tests PRIVATE G47_LATIN_FONT="${CanvasSkia_FONT_PATH}")
  target_link_libraries(axiom_transient_display_retry_tests PRIVATE canvas_runtime_render CanvasSkia::Skia)
  target_link_libraries(axiom_transient_display_retry_tests PRIVATE "-framework Foundation" objc)
  add_test(NAME G5TransientDisplayRetryPixels COMMAND axiom_transient_display_retry_tests --pixels "${CMAKE_CURRENT_BINARY_DIR}/transient-display-pixels")
  add_test(NAME G5TransientDisplayContinuity COMMAND axiom_transient_display_retry_tests --continuity "${CMAKE_CURRENT_BINARY_DIR}/transient-display-continuity")
  add_test(NAME G5TransientDisplayRecovery COMMAND axiom_transient_display_retry_tests --recovery "${CMAKE_CURRENT_BINARY_DIR}/transient-display-recovery")
  add_test(NAME G5ObjectInteractionStaticOracle COMMAND axiom_transient_display_retry_tests --object-continuity "${CMAKE_CURRENT_BINARY_DIR}/object-continuity")
  add_test(NAME G5ObjectInteractionDenseMixed COMMAND axiom_transient_display_retry_tests --dense-objects "${CMAKE_CURRENT_BINARY_DIR}/object-continuity-dense")
  add_test(NAME G5DesktopRenderBudgetArea COMMAND axiom_transient_display_retry_tests --desktop-budget "${CMAKE_CURRENT_BINARY_DIR}/desktop-budget-area")
  add_test(NAME G5TransientDisplayHandoff COMMAND axiom_transient_display_retry_tests --handoff "${CMAKE_CURRENT_BINARY_DIR}/transient-display-handoff")
  add_test(NAME G5TransientDisplayHandoffInflight COMMAND axiom_transient_display_retry_tests --handoff-inflight "${CMAKE_CURRENT_BINARY_DIR}/transient-display-handoff-inflight")
 endif()
 add_executable(axiom_transient_display_trajectory_oracle "${PROJECT_SOURCE_DIR}/verification/runners/g5/transient_display_trajectory_oracle.cpp")
 target_link_libraries(axiom_transient_display_trajectory_oracle PRIVATE canvas_runtime_render canvas_runtime_interaction CanvasSkia::Skia)
endif()

if(BUILD_TESTING AND CANVAS_RENDER_ENABLE_SKIA_HEADLESS)
 foreach(kind protocol long_path)
  add_executable(axiom_cpu_pending_${kind}_tests tests/cpu_pending_${kind}_test.cpp)
  target_link_libraries(axiom_cpu_pending_${kind}_tests PRIVATE canvas_runtime_render CanvasSkia::Skia)
 endforeach()
 add_test(NAME G5CpuPendingProtocol COMMAND axiom_cpu_pending_protocol_tests)
 add_test(NAME G5CpuPendingLongPath COMMAND axiom_cpu_pending_long_path_tests "${CMAKE_CURRENT_BINARY_DIR}/cpu-pending7200.path")
 set_tests_properties(G5CpuPendingLongPath PROPERTIES TIMEOUT 120)
endif()

if(BUILD_TESTING AND CANVAS_RENDER_ENABLE_SKIA_HEADLESS)
 foreach(kind custody cache)
  add_executable(axiom_cpu_history_${kind}_tests tests/cpu_history_${kind}_test.cpp)
  target_link_libraries(axiom_cpu_history_${kind}_tests PRIVATE canvas_runtime_render CanvasSkia::Skia)
  target_compile_definitions(axiom_cpu_history_${kind}_tests PRIVATE AXIOM_UR2D_TESTS=1)
 endforeach()
 add_test(NAME G5CpuHistoryCustody COMMAND axiom_cpu_history_custody_tests "${CMAKE_CURRENT_BINARY_DIR}/cpu-history-custody.json")
 add_test(NAME G5CpuHistoryCache COMMAND axiom_cpu_history_cache_tests)
 set_tests_properties(G5CpuHistoryCustody G5CpuHistoryCache PROPERTIES TIMEOUT 120)
endif()

if(BUILD_TESTING AND CANVAS_RENDER_ENABLE_SKIA_HEADLESS)
 add_executable(axiom_cpu_prefix_continuation_tests tests/cpu_prefix_continuation_test.cpp)
 target_link_libraries(axiom_cpu_prefix_continuation_tests PRIVATE canvas_runtime_render CanvasSkia::Skia)
 add_test(NAME G5CpuPrefixContinuation COMMAND axiom_cpu_prefix_continuation_tests)
 set_tests_properties(G5CpuPrefixContinuation PROPERTIES TIMEOUT 120)
endif()

if(BUILD_TESTING AND CANVAS_RENDER_ENABLE_SKIA_HEADLESS AND NOT EMSCRIPTEN)
    add_executable(axiom_navigation_overview_tests tests/navigation_overview_test.cpp)
    target_link_libraries(axiom_navigation_overview_tests PRIVATE canvas_runtime_render CanvasSkia::Skia)
    add_test(NAME G5NavigationOverview COMMAND axiom_navigation_overview_tests)
endif()

option(AXIOM_RENDER_BUILD_MASK_SHARING_TESTS "Build private prepared-mask sharing qualification tests" OFF)
# This driver uses nm::counts unconditionally, including on Apple. Build it
# only in the private graph that instruments the library supplying those counts.
if(BUILD_TESTING AND AXIOM_RENDER_BUILD_MASK_SHARING_TESTS AND CANVAS_RENDER_BUILD_TESTS AND CANVAS_RENDER_ENABLE_SKIA_HEADLESS AND NOT EMSCRIPTEN)
 target_compile_definitions(canvas_runtime_render PRIVATE AXIOM_NAV_MASK_DIAGNOSTICS=1 AXIOM_MASK_PRIMITIVE_OBSERVATION=1)
 add_executable(axiom_navigation_mask_reuse_tests tests/navigation_mask_reuse_test.cpp)
 target_compile_definitions(axiom_navigation_mask_reuse_tests PRIVATE AXIOM_NAV_MASK_DIAGNOSTICS=1)
 target_link_libraries(axiom_navigation_mask_reuse_tests PRIVATE canvas_runtime_render CanvasSkia::Skia)
 target_include_directories(axiom_navigation_mask_reuse_tests PRIVATE "${PROJECT_SOURCE_DIR}/.deps/nlohmann-json/single_include")
 if(APPLE)
  # The Apple fixture installs the clock used by the navigation owner.
  target_compile_definitions(axiom_navigation_mask_reuse_tests PRIVATE AXIOM_NAV_SHARING_OBSERVATION=1)
  set_property(SOURCE src/skia_navigation_tiles.cpp src/skia_renderer.cpp APPEND PROPERTY COMPILE_DEFINITIONS AXIOM_NAV_SHARING_OBSERVATION=1)
  target_link_libraries(axiom_navigation_mask_reuse_tests PRIVATE "-framework Metal" "-framework Foundation")
  add_test(NAME G5NavigationMaskReuse COMMAND axiom_navigation_mask_reuse_tests)
  set_tests_properties(G5NavigationMaskReuse PROPERTIES TIMEOUT 120)
 endif()
 set(mask_cases progress quota safety streaming interleaved filled-raster filled-core)
 if(APPLE)
  list(APPEND mask_cases upper filled brush lifecycle)
 endif()
 foreach(case IN LISTS mask_cases)
  add_test(NAME G5NavigationMaskReuse_${case} COMMAND axiom_navigation_mask_reuse_tests --${case})
  set_tests_properties(G5NavigationMaskReuse_${case} PROPERTIES TIMEOUT 120)
 endforeach()
endif()

if(CANVAS_RENDER_BUILD_TESTS AND CANVAS_RENDER_ENABLE_SKIA_HEADLESS AND NOT EMSCRIPTEN)
 foreach(probe IN ITEMS cache_pressure_probe source_adoption_probe)
  add_executable(axiom_nmr_${probe} tests/nmr_${probe}.cpp)
  target_link_libraries(axiom_nmr_${probe} PRIVATE canvas_runtime_render CanvasSkia::Skia)
  target_include_directories(axiom_nmr_${probe} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
 endforeach()
endif()

if(CANVAS_RENDER_BUILD_TESTS AND CANVAS_RENDER_ENABLE_SKIA_HEADLESS AND NOT EMSCRIPTEN)
 if(TARGET axiom_navigation_mask_reuse_tests)
  set(repair_cases repair-reaper repair-adoption repair-interleaved-raster repair-interleaved-core)
  if(APPLE)
   list(APPEND repair_cases repair-interleaved)
  endif()
  foreach(case IN LISTS repair_cases)
   add_test(NAME G5NavigationMaskRepair_${case} COMMAND axiom_navigation_mask_reuse_tests --${case})
   set_tests_properties(G5NavigationMaskRepair_${case} PROPERTIES TIMEOUT 120)
  endforeach()
 endif()
 add_test(NAME G5NavigationMaskRepair_control_reaper COMMAND axiom_nmr_cache_pressure_probe)
 add_test(NAME G5NavigationMaskRepair_control_adoption COMMAND axiom_nmr_source_adoption_probe)
endif()

if(TARGET axiom_navigation_mask_reuse_tests)
 add_executable(axiom_mask_primitive_factorial tests/mask_primitive_factorial.cpp)
 target_compile_definitions(axiom_mask_primitive_factorial PRIVATE AXIOM_NAV_MASK_DIAGNOSTICS=1 AXIOM_MASK_PRIMITIVE_OBSERVATION=1)
 target_link_libraries(axiom_mask_primitive_factorial PRIVATE canvas_runtime_render CanvasSkia::Skia)
 target_include_directories(axiom_mask_primitive_factorial PRIVATE "${PROJECT_SOURCE_DIR}/.deps/nlohmann-json/single_include")

 add_executable(axiom_mask_primitive_sharing_tests tests/mask_primitive_sharing_test.cpp)
 target_compile_definitions(axiom_mask_primitive_sharing_tests PRIVATE AXIOM_NAV_MASK_DIAGNOSTICS=1 AXIOM_MASK_PRIMITIVE_OBSERVATION=1)
 target_link_libraries(axiom_mask_primitive_sharing_tests PRIVATE canvas_runtime_render CanvasSkia::Skia)
 target_include_directories(axiom_mask_primitive_sharing_tests PRIVATE "${PROJECT_SOURCE_DIR}/.deps/nlohmann-json/single_include")
 set(sharing_cases identity policy superseded reverse lifetime cardinality query)
 if(APPLE)
  target_link_libraries(axiom_mask_primitive_sharing_tests PRIVATE "-framework Metal" "-framework Foundation")
  list(APPEND sharing_cases GPU renderer strict-confirm)
 endif()
 foreach(case IN LISTS sharing_cases)
 add_test(NAME G5MaskPrimitiveSharing_${case} COMMAND axiom_mask_primitive_sharing_tests ${case})
 set_tests_properties(G5MaskPrimitiveSharing_${case} PROPERTIES TIMEOUT 120)
 endforeach()
 # These verification drivers include skia_erase_mask.hpp via the shared
 # fixture or mask history. Match the library's inline definitions without
 # propagating its fault hooks to SDK consumers.
 foreach(driver IN ITEMS axiom_canonical_latency_body_material_tests axiom_postworker_render_reuse_tests
                         axiom_temporary_retirement_safety_tests axiom_navigation_mask_reuse_tests
                         axiom_mask_primitive_sharing_tests axiom_cpu_local_exact_protocol_tests
                         axiom_cpu_local_exact_numeric_tests axiom_nmr_cache_pressure_probe
                         axiom_nmr_source_adoption_probe)
  if(TARGET ${driver})
   target_compile_definitions(${driver} PRIVATE AXIOM_TRANSIENT_DISPLAY_TESTS=1)
  endif()
 endforeach()
endif()

option(AXIOM_RENDER_BUILD_IMMEDIATE_ERASE_NAVIGATION_TESTS "Private immediate erase navigation regression" OFF)
if(BUILD_TESTING AND CANVAS_RENDER_ENABLE_SKIA_HEADLESS AND AXIOM_RENDER_BUILD_IMMEDIATE_ERASE_NAVIGATION_TESTS AND APPLE)
 add_executable(axiom_immediate_erase_navigation_tests tests/immediate_erase_navigation_test.cpp)
 target_link_libraries(axiom_immediate_erase_navigation_tests PRIVATE canvas_runtime_render)
 target_include_directories(axiom_immediate_erase_navigation_tests PRIVATE "${CANVAS_SKIA_SDK_ROOT}" "${PROJECT_SOURCE_DIR}/.deps/nlohmann-json/single_include")
 add_test(NAME G5ImmediateEraseNavigation COMMAND axiom_immediate_erase_navigation_tests "${PROJECT_SOURCE_DIR}/verification/fixtures/g5/baseline-tail/growth6/initial.axsnap" "${CMAKE_CURRENT_BINARY_DIR}/ien.json")
 set_tests_properties(G5ImmediateEraseNavigation PROPERTIES TIMEOUT 120)
endif()

option(AXIOM_RENDER_BUILD_ERASE_FEEDBACK_FRAME_TESTS "Private erase feedback frame mechanism/pixels" OFF)
if(BUILD_TESTING AND CANVAS_RENDER_ENABLE_SKIA_HEADLESS AND AXIOM_RENDER_BUILD_ERASE_FEEDBACK_FRAME_TESTS AND APPLE)
 add_executable(axiom_erase_feedback_frame_tests tests/erase_feedback_frame_test.cpp)
 target_compile_definitions(axiom_erase_feedback_frame_tests PRIVATE AXIOM_TRANSIENT_DISPLAY_TESTS=1)
 target_link_libraries(axiom_erase_feedback_frame_tests PRIVATE canvas_runtime_render)
 target_include_directories(axiom_erase_feedback_frame_tests PRIVATE "${CANVAS_SKIA_SDK_ROOT}" "${PROJECT_SOURCE_DIR}/.deps/nlohmann-json/single_include")
 add_test(NAME G5EraseFeedbackFrame COMMAND axiom_erase_feedback_frame_tests "${CMAKE_CURRENT_BINARY_DIR}/eff.json")
 set_tests_properties(G5EraseFeedbackFrame PROPERTIES TIMEOUT 120)
endif()

option(AXIOM_RENDER_BUILD_HIDPI_PREVIEW_TESTS "Build native Metal material preview regressions" OFF)
if(BUILD_TESTING AND CANVAS_RENDER_ENABLE_SKIA_HEADLESS AND AXIOM_RENDER_BUILD_HIDPI_PREVIEW_TESTS AND APPLE AND NOT EMSCRIPTEN)
    add_executable(axiom_hidpi_material_preview_tests tests/hidpi_material_preview_test.cpp)
    target_link_libraries(axiom_hidpi_material_preview_tests PRIVATE canvas_runtime_render CanvasSkia::Skia "-framework Metal" "-framework Foundation" objc)
    target_include_directories(axiom_hidpi_material_preview_tests PRIVATE "${PROJECT_SOURCE_DIR}/.deps/nlohmann-json/single_include")
    add_test(NAME G5HiDpiMaterialPixels COMMAND axiom_hidpi_material_preview_tests --pixels "${CMAKE_CURRENT_BINARY_DIR}/hidpi-pixels.json")
    add_test(NAME G5HiDpiMixedPreview COMMAND axiom_hidpi_material_preview_tests --mixed)
    add_test(NAME G5HiDpiMaterialBudget COMMAND axiom_hidpi_material_preview_tests --lifecycle "${CMAKE_CURRENT_BINARY_DIR}/hidpi-budget.json")

    add_executable(axiom_hidpi_preview_lifecycle_tests tests/hidpi_preview_runtime_lifecycle_test.cpp)
    target_compile_definitions(axiom_hidpi_preview_lifecycle_tests PRIVATE AXIOM_RUNTIME_QUALIFICATION=1)
    target_link_libraries(axiom_hidpi_preview_lifecycle_tests PRIVATE canvas_runtime_composition CanvasSkia::Skia "-framework Metal" "-framework Foundation" objc)
    target_include_directories(axiom_hidpi_preview_lifecycle_tests PRIVATE "${PROJECT_SOURCE_DIR}/.deps/nlohmann-json/single_include")
    add_test(NAME G5HiDpiPreviewLifecycle COMMAND axiom_hidpi_preview_lifecycle_tests "${CMAKE_CURRENT_BINARY_DIR}/hidpi-lifecycle.json")
endif()
