add_executable(axiom_fc08_section_geometry_tests fc08_section_geometry_test.cpp)
target_link_libraries(axiom_fc08_section_geometry_tests PRIVATE canvas_runtime_scene GTest::gtest_main)
target_include_directories(axiom_fc08_section_geometry_tests PRIVATE ${PROJECT_SOURCE_DIR}/runtime/semantic/src)
if(MSVC)
    target_compile_options(axiom_fc08_section_geometry_tests PRIVATE /W4 /permissive- /WX /EHsc)
else()
    target_compile_options(axiom_fc08_section_geometry_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
add_test(NAME FC08SectionGeometry COMMAND axiom_fc08_section_geometry_tests)

add_executable(canvas_rf01_scene_atomicity_test scene_atomicity_test.cpp)
target_link_libraries(canvas_rf01_scene_atomicity_test
    PRIVATE canvas_runtime_scene_fakes canvas_runtime_semantic)

if(MSVC)
    target_compile_options(canvas_rf01_scene_atomicity_test PRIVATE /W4 /permissive- /WX /EHsc)
else()
    target_compile_options(
        canvas_rf01_scene_atomicity_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()

add_test(NAME canvas_rf01_scene_atomicity COMMAND canvas_rf01_scene_atomicity_test)

add_executable(canvas_rf01_full_rebuild_test scene_full_rebuild_test.cpp)
target_link_libraries(canvas_rf01_full_rebuild_test PRIVATE canvas_runtime_scene_fakes)

if(MSVC)
    target_compile_options(canvas_rf01_full_rebuild_test PRIVATE /W4 /permissive- /WX /EHsc)
else()
    target_compile_options(
        canvas_rf01_full_rebuild_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()

add_test(NAME canvas_rf01_full_rebuild COMMAND canvas_rf01_full_rebuild_test)

add_executable(canvas_rf01_scene_binding_test scene_binding_test.cpp)
target_link_libraries(canvas_rf01_scene_binding_test PRIVATE canvas_runtime_scene_fakes)

if(MSVC)
    target_compile_options(canvas_rf01_scene_binding_test PRIVATE /W4 /permissive- /WX /EHsc)
else()
    target_compile_options(
        canvas_rf01_scene_binding_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()

add_test(NAME canvas_rf01_scene_binding COMMAND canvas_rf01_scene_binding_test)

add_executable(canvas_g2_a0_semantic_generation_binding
    semantic_generation_binding_test.cpp)
target_compile_options(canvas_g2_a0_semantic_generation_binding PRIVATE -UNDEBUG)
target_link_libraries(canvas_g2_a0_semantic_generation_binding
    PRIVATE canvas_runtime_scene canvas_runtime_semantic canvas_runtime_scene_fakes)

if(MSVC)
    target_compile_options(
        canvas_g2_a0_semantic_generation_binding PRIVATE /W4 /permissive- /WX /EHsc)
else()
    target_compile_options(
        canvas_g2_a0_semantic_generation_binding PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()

add_test(NAME canvas_g2_a0_semantic_generation_binding
         COMMAND canvas_g2_a0_semantic_generation_binding)

add_executable(canvas_g2_a1_runtime_record_projection
    runtime_record_projection_test.cpp)
target_compile_options(canvas_g2_a1_runtime_record_projection PRIVATE -UNDEBUG)
target_link_libraries(canvas_g2_a1_runtime_record_projection
    PRIVATE canvas_runtime_scene canvas_runtime_semantic)
target_include_directories(canvas_g2_a1_runtime_record_projection
    PRIVATE ${PROJECT_SOURCE_DIR}/runtime/semantic/src)
if(MSVC)
    target_compile_options(canvas_g2_a1_runtime_record_projection PRIVATE /W4 /permissive- /WX /EHsc)
else()
    target_compile_options(canvas_g2_a1_runtime_record_projection PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
add_test(NAME canvas_g2_a1_runtime_record_projection
         COMMAND canvas_g2_a1_runtime_record_projection)

add_executable(canvas_g5_geometry_chunk_locality
    geometry_chunk_locality_test.cpp)
target_compile_options(canvas_g5_geometry_chunk_locality PRIVATE -UNDEBUG)
target_link_libraries(canvas_g5_geometry_chunk_locality PRIVATE canvas_runtime_scene canvas_runtime_semantic)
target_compile_features(canvas_g5_geometry_chunk_locality PRIVATE cxx_std_20)
add_test(NAME G5GeometryChunkLocality COMMAND canvas_g5_geometry_chunk_locality)

add_executable(canvas_g2_a2_bounds_system_test bounds_system_test.cpp)
target_compile_options(canvas_g2_a2_bounds_system_test PRIVATE -UNDEBUG)
target_link_libraries(canvas_g2_a2_bounds_system_test PRIVATE canvas_runtime_scene)
target_compile_features(canvas_g2_a2_bounds_system_test PRIVATE cxx_std_20)
add_test(NAME canvas_g2_a2_bounds_system COMMAND canvas_g2_a2_bounds_system_test)

if(NOT TARGET GTest::gtest_main)
    # RF-01 can build Scene tests without enabling the Semantic test suite.
    # Consume the same locked core dependency used by that suite.
    if(NOT EXISTS "${PROJECT_SOURCE_DIR}/.deps/googletest/CMakeLists.txt")
        message(FATAL_ERROR "Missing GoogleTest. Run: python3 tools/bootstrap_deps.py --core")
    endif()
    set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
    set(gtest_force_shared_crt OFF CACHE BOOL "" FORCE)
    add_subdirectory("${PROJECT_SOURCE_DIR}/.deps/googletest"
                     "${CMAKE_BINARY_DIR}/_deps/googletest" EXCLUDE_FROM_ALL)
endif()

add_executable(canvas_fc05_route_test fc05_route_test.cpp)
target_link_libraries(canvas_fc05_route_test PRIVATE canvas_runtime_scene GTest::gtest_main)
if(MSVC)
    target_compile_options(canvas_fc05_route_test PRIVATE /W4 /permissive- /WX /EHsc)
else()
    target_compile_options(canvas_fc05_route_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
add_test(NAME FC05Route COMMAND canvas_fc05_route_test)

add_executable(axiom_rich_text_layout_red_test rich_text_layout_red_test.cpp)
target_link_libraries(axiom_rich_text_layout_red_test PRIVATE canvas_runtime_scene)

add_executable(canvas_fc02_shape_label_scene_test shape_label_scene_test.cpp)
target_compile_options(canvas_fc02_shape_label_scene_test PRIVATE -UNDEBUG)
target_link_libraries(canvas_fc02_shape_label_scene_test PRIVATE canvas_runtime_scene canvas_runtime_semantic)
target_include_directories(canvas_fc02_shape_label_scene_test PRIVATE ${PROJECT_SOURCE_DIR}/runtime/semantic/src)
if(TARGET axiom_text_layout_tests)
    target_compile_definitions(canvas_fc02_shape_label_scene_test PRIVATE
        AXIOM_LABEL_FONT="${CANVAS_SKIA_SDK_ROOT}/resources/fonts/Roboto-Regular.ttf")
endif()
target_compile_features(canvas_fc02_shape_label_scene_test PRIVATE cxx_std_20)
add_test(NAME canvas_fc02_shape_label_scene COMMAND canvas_fc02_shape_label_scene_test)

add_executable(canvas_g2_a2_reference_geometry_test reference_geometry_test.cpp)
target_compile_options(canvas_g2_a2_reference_geometry_test PRIVATE -UNDEBUG)
target_link_libraries(canvas_g2_a2_reference_geometry_test PRIVATE canvas_runtime_scene)
target_compile_features(canvas_g2_a2_reference_geometry_test PRIVATE cxx_std_20)
add_test(NAME canvas_g2_a2_reference_geometry COMMAND canvas_g2_a2_reference_geometry_test)

add_executable(canvas_g2_a2_scene_impact_test scene_impact_test.cpp)
target_compile_options(canvas_g2_a2_scene_impact_test PRIVATE -UNDEBUG)
target_link_libraries(canvas_g2_a2_scene_impact_test PRIVATE canvas_runtime_scene)
target_compile_features(canvas_g2_a2_scene_impact_test PRIVATE cxx_std_20)
add_test(NAME canvas_g2_a2_scene_impact COMMAND canvas_g2_a2_scene_impact_test)

add_executable(canvas_fc03_image_scene_test fc03_image_scene_test.cpp)
target_include_directories(canvas_fc03_image_scene_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_include_directories(canvas_fc03_image_scene_test PRIVATE ${PROJECT_SOURCE_DIR}/runtime/semantic/src)
target_link_libraries(canvas_fc03_image_scene_test PRIVATE
    canvas_runtime_scene canvas_runtime_semantic canvas_runtime_scene_fakes)
target_compile_features(canvas_fc03_image_scene_test PRIVATE cxx_std_20)
if(MSVC)
    target_compile_options(canvas_fc03_image_scene_test PRIVATE /W4 /permissive- /WX /EHsc /UNDEBUG)
else()
    target_compile_options(canvas_fc03_image_scene_test PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
endif()
add_test(NAME FC03ImageScene COMMAND canvas_fc03_image_scene_test)

add_executable(canvas_g2_a2_dependency_closure_test dependency_closure_test.cpp)
target_compile_options(canvas_g2_a2_dependency_closure_test PRIVATE -UNDEBUG)
target_link_libraries(canvas_g2_a2_dependency_closure_test PRIVATE canvas_runtime_scene)
target_compile_features(canvas_g2_a2_dependency_closure_test PRIVATE cxx_std_20)
add_test(NAME canvas_g2_a2_dependency_closure COMMAND canvas_g2_a2_dependency_closure_test)

add_executable(canvas_g2_a3_full_incremental_equivalence
    full_incremental_equivalence_test.cpp)
target_compile_options(canvas_g2_a3_full_incremental_equivalence PRIVATE -UNDEBUG)
target_link_libraries(canvas_g2_a3_full_incremental_equivalence
    PRIVATE canvas_runtime_scene canvas_runtime_semantic)
target_include_directories(canvas_g2_a3_full_incremental_equivalence
    PRIVATE ${PROJECT_SOURCE_DIR}/runtime/semantic/src)
target_compile_features(canvas_g2_a3_full_incremental_equivalence PRIVATE cxx_std_20)
add_test(NAME canvas_g2_a3_full_incremental_equivalence
         COMMAND canvas_g2_a3_full_incremental_equivalence)

# These standalone tests use assert as their test oracle in every configuration.
foreach(g2_test IN ITEMS
        canvas_g2_a0_semantic_generation_binding
        canvas_g2_a1_runtime_record_projection
        canvas_g2_a2_bounds_system_test
        canvas_g2_a2_reference_geometry_test
        canvas_g2_a2_scene_impact_test
        canvas_g2_a2_dependency_closure_test
        canvas_g2_a3_full_incremental_equivalence)
    if(MSVC)
        target_compile_options(${g2_test} PRIVATE /UNDEBUG)
    else()
        target_compile_options(${g2_test} PRIVATE -UNDEBUG)
    endif()
endforeach()


add_executable(canvas_g2_a4_scene_delta_test scene_delta_test.cpp)
target_link_libraries(canvas_g2_a4_scene_delta_test PRIVATE canvas_runtime_scene_fakes)
target_compile_features(canvas_g2_a4_scene_delta_test PRIVATE cxx_std_20)
add_test(NAME canvas_g2_a4_scene_delta COMMAND canvas_g2_a4_scene_delta_test)

add_executable(canvas_g2_a6_incremental_equivalence
    incremental_runtime_coordinator_test.cpp
    incremental_runtime_full_oracle_adapter.cpp)
target_link_libraries(canvas_g2_a6_incremental_equivalence
    PRIVATE canvas_runtime_scene canvas_runtime_semantic canvas_runtime_scene_fakes)
target_include_directories(canvas_g2_a6_incremental_equivalence
    PRIVATE ${PROJECT_SOURCE_DIR}/runtime/semantic/src ${PROJECT_SOURCE_DIR}/runtime/interaction/include)
target_compile_features(canvas_g2_a6_incremental_equivalence PRIVATE cxx_std_20)
add_test(NAME canvas_g2_a6_incremental_equivalence
         COMMAND canvas_g2_a6_incremental_equivalence)

add_executable(canvas_g2_a6_atomic_publication
    incremental_runtime_atomic_publication_test.cpp)
target_include_directories(canvas_g2_a6_atomic_publication PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(canvas_g2_a6_atomic_publication
    PRIVATE canvas_runtime_scene canvas_runtime_semantic canvas_runtime_scene_fakes)
target_compile_features(canvas_g2_a6_atomic_publication PRIVATE cxx_std_20)
add_test(NAME canvas_g2_a6_atomic_publication COMMAND canvas_g2_a6_atomic_publication)

add_executable(canvas_g2_a6_recovery
    incremental_runtime_recovery_test.cpp
    incremental_runtime_full_oracle_adapter.cpp)
target_include_directories(canvas_g2_a6_recovery PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(canvas_g2_a6_recovery
    PRIVATE canvas_runtime_scene canvas_runtime_semantic canvas_runtime_scene_fakes)
target_compile_features(canvas_g2_a6_recovery PRIVATE cxx_std_20)
add_test(NAME canvas_g2_a6_recovery COMMAND canvas_g2_a6_recovery)

# G2-A5 P36 uses a standalone executable so the frozen spatial oracle can be
# compiled and executed even when an unrelated Scene target fails earlier in
# the full repository build. The exact production spatial sources are compiled
# into this target; no mock implementation is substituted.
add_executable(canvas_g2_a5_spatial_index_differential_test
    spatial_index_differential_test.cpp
    ../src/linear_spatial_index.cpp
    ../src/uniform_grid_spatial_index.cpp)
target_include_directories(canvas_g2_a5_spatial_index_differential_test PRIVATE
    ${PROJECT_SOURCE_DIR}/runtime/scene/include
    ${PROJECT_SOURCE_DIR}/runtime/semantic/include
    ${PROJECT_SOURCE_DIR}/runtime/foundation/include)
target_compile_features(canvas_g2_a5_spatial_index_differential_test PRIVATE cxx_std_20)
if(MSVC)
    target_compile_options(canvas_g2_a5_spatial_index_differential_test PRIVATE /W4 /permissive- /WX /EHsc)
else()
    target_compile_options(canvas_g2_a5_spatial_index_differential_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
add_test(NAME canvas_g2_a5_spatial_index_differential
         COMMAND canvas_g2_a5_spatial_index_differential_test)
add_custom_command(TARGET canvas_g2_a5_spatial_index_differential_test POST_BUILD
    COMMAND canvas_g2_a5_spatial_index_differential_test
    COMMENT "Run GT-G2-00-A5 P36 spatial differential oracle")
add_dependencies(canvas_runtime_scene canvas_g2_a5_spatial_index_differential_test)

add_executable(canvas_g2_a5_d6_spatial_index_benchmark
    spatial_index_d6_benchmark.cpp
    ../src/linear_spatial_index.cpp
    ../src/uniform_grid_spatial_index.cpp)
target_include_directories(canvas_g2_a5_d6_spatial_index_benchmark PRIVATE
    ${PROJECT_SOURCE_DIR}/runtime/scene/include
    ${PROJECT_SOURCE_DIR}/runtime/semantic/include
    ${PROJECT_SOURCE_DIR}/runtime/foundation/include)
target_compile_features(canvas_g2_a5_d6_spatial_index_benchmark PRIVATE cxx_std_20)
if(MSVC)
    target_compile_options(canvas_g2_a5_d6_spatial_index_benchmark PRIVATE /W4 /permissive- /WX /EHsc)
else()
    target_compile_options(canvas_g2_a5_d6_spatial_index_benchmark PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
add_test(NAME canvas_g2_a5_d6_spatial_index_benchmark
         COMMAND canvas_g2_a5_d6_spatial_index_benchmark
                 --output=${CMAKE_CURRENT_BINARY_DIR}/GT-G2-00-A5-D6-Performance-Evidence-v0.1.json)

add_executable(canvas_rf01_damage_view_test damage_view_test.cpp)
target_link_libraries(canvas_rf01_damage_view_test PRIVATE canvas_runtime_scene)

if(MSVC)
    target_compile_options(canvas_rf01_damage_view_test PRIVATE /W4 /permissive- /WX /EHsc)
else()
    target_compile_options(
        canvas_rf01_damage_view_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()

add_test(NAME canvas_rf01_damage_view COMMAND canvas_rf01_damage_view_test)

add_library(canvas_rf01_public_abi_c OBJECT public_abi_c_test.c)
target_include_directories(canvas_rf01_public_abi_c PRIVATE ${PROJECT_SOURCE_DIR})
set_target_properties(canvas_rf01_public_abi_c PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON)

add_library(canvas_rf01_public_abi_cpp OBJECT public_abi_cpp_test.cpp)
target_include_directories(canvas_rf01_public_abi_cpp PRIVATE ${PROJECT_SOURCE_DIR})
target_compile_features(canvas_rf01_public_abi_cpp PRIVATE cxx_std_20)

if(MSVC)
    target_compile_options(canvas_rf01_public_abi_c PRIVATE /W4 /WX)
    target_compile_options(canvas_rf01_public_abi_cpp PRIVATE /W4 /permissive- /WX /EHsc)
else()
    target_compile_options(canvas_rf01_public_abi_c PRIVATE -Wall -Wextra -Wpedantic -Werror)
    target_compile_options(
        canvas_rf01_public_abi_cpp PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()

foreach(header IN ITEMS
        canvas/foundation/object_id.hpp
        canvas/foundation/result.hpp
        canvas/foundation/revision.hpp
        canvas/foundation/stable_order_key.hpp
        canvas/foundation/world_geometry.hpp
        canvas/scene/damage_tracker.hpp
        canvas/scene/direct_render_scene.hpp
        canvas/scene/render_scene.hpp
        canvas/scene/scene.hpp
        canvas/scene/scene_binding.hpp
        canvas/scene/scene_compiler.hpp
        canvas/scene/scene_frame.hpp
        canvas/scene/scene_query.hpp
        canvas/scene/scene_record_store.hpp
        canvas/scene/scene_types.hpp
        canvas/scene/scene_view.hpp
        canvas/scene/shadow_render_scene.hpp
        canvas/scene/spatial_index.hpp
        canvas/scene/spatial_delta.hpp
        canvas/scene/linear_spatial_index.hpp
        canvas/scene/uniform_grid_spatial_index.hpp)
    string(REPLACE "/" "_" target_suffix ${header})
    string(REPLACE "." "_" target_suffix ${target_suffix})
    set(source ${CMAKE_CURRENT_BINARY_DIR}/self_contained_${target_suffix}.cpp)
    file(WRITE ${source} "#include \"${header}\"\n")
    add_library(canvas_rf01_${target_suffix} OBJECT ${source})
    target_link_libraries(canvas_rf01_${target_suffix} PRIVATE canvas_runtime_scene)
    if(MSVC)
        target_compile_options(
            canvas_rf01_${target_suffix} PRIVATE /W4 /permissive- /WX /EHsc)
    else()
        target_compile_options(
            canvas_rf01_${target_suffix} PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
endforeach()

find_package(Python3 REQUIRED COMPONENTS Interpreter)
# The Semantic test profile already runs this repository-wide checker.
if(NOT CANVAS_BUILD_SEMANTIC)
    add_test(
        NAME canvas_rf01_module_boundaries
        COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/tools/check_runtime_boundaries.py
                --root ${PROJECT_SOURCE_DIR})
endif()
add_test(
    NAME canvas_rf01_public_abi_manifest
    COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/tools/check_runtime_abi_manifest.py
            --root ${PROJECT_SOURCE_DIR})

add_executable(canvas_fc01_derived_geometry_test derived_geometry_test.cpp)
target_link_libraries(canvas_fc01_derived_geometry_test PRIVATE canvas_runtime_scene)
target_compile_features(canvas_fc01_derived_geometry_test PRIVATE cxx_std_20)
if(MSVC)
  target_compile_options(canvas_fc01_derived_geometry_test PRIVATE /W4 /permissive- /WX /EHsc)
endif()
add_test(NAME canvas_fc01_derived_geometry COMMAND canvas_fc01_derived_geometry_test)

add_executable(axiom_ur2c_mask_scene_tests ur2c_mask_only_scene_test.cpp)
target_link_libraries(axiom_ur2c_mask_scene_tests PRIVATE canvas_runtime_scene canvas_runtime_semantic canvas_runtime_scene_fakes)
target_include_directories(axiom_ur2c_mask_scene_tests PRIVATE ${PROJECT_SOURCE_DIR}/runtime/semantic/src)
target_compile_features(axiom_ur2c_mask_scene_tests PRIVATE cxx_std_20)
add_test(NAME G5UR2CMaskOnlyScene COMMAND axiom_ur2c_mask_scene_tests)
add_test(NAME G5UR2CMixedMaskScene COMMAND axiom_ur2c_mask_scene_tests --mixed)
add_test(NAME G5MixedIndependentInkInsert COMMAND axiom_ur2c_mask_scene_tests --insert)
add_test(NAME SceneBackgroundReuse COMMAND axiom_ur2c_mask_scene_tests --background)
add_test(NAME SceneMixedInkRemoval COMMAND axiom_ur2c_mask_scene_tests --remove)
add_test(NAME SceneGroupedInkAppend COMMAND axiom_ur2c_mask_scene_tests --append)
add_test(NAME SceneGroupedShapeAppend COMMAND axiom_ur2c_mask_scene_tests --shapes)
add_test(NAME SceneGroupedShapeFallback COMMAND axiom_ur2c_mask_scene_tests --shape-fallback)
add_test(NAME SceneNestedGroupEdit COMMAND axiom_ur2c_mask_scene_tests --group-child)
add_test(NAME SceneShapeLabelEdit COMMAND axiom_ur2c_mask_scene_tests --shape-label)
add_test(NAME SceneRootRichTextCreate COMMAND axiom_ur2c_mask_scene_tests --root-text-create)
add_test(NAME SceneConnectorDependencies COMMAND axiom_ur2c_mask_scene_tests --connector-closure)
add_test(NAME SceneGroupedLabelWithLinks COMMAND axiom_ur2c_mask_scene_tests --group-label-links)
add_test(NAME G5UR2CAtomicRecovery COMMAND axiom_ur2c_mask_scene_tests --atomic)
