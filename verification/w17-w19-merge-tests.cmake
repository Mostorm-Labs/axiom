# Private merge-candidate regression targets: link the actual production owners.
if(BUILD_TESTING AND CANVAS_BUILD_SEMANTIC AND NOT EMSCRIPTEN)
  function(axiom_merge_regression name source owner)
    add_executable(${name} "${PROJECT_SOURCE_DIR}/${source}")
    target_link_libraries(${name} PRIVATE ${owner})
    target_include_directories(${name} PRIVATE "${PROJECT_SOURCE_DIR}/runtime/semantic/src")
    target_compile_features(${name} PRIVATE cxx_std_20)
    if(MSVC)
      target_compile_options(${name} PRIVATE /UNDEBUG)
    else()
      target_compile_options(${name} PRIVATE -UNDEBUG)
    endif()
    add_test(NAME ${name} COMMAND ${name})
  endfunction()

  axiom_merge_regression(merge_component_expansion runtime/semantic/tests/component_expansion_candidate_test.cpp canvas_runtime_semantic)
  axiom_merge_regression(merge_component_frame runtime/semantic/tests/component_expansion_frame_test.cpp canvas_runtime_interaction)
  axiom_merge_regression(merge_frame_constraints runtime/interaction/tests/frame_component_constraints_test.cpp canvas_runtime_interaction)
  axiom_merge_regression(merge_component_properties verification/w18-components/component_property_resolution_test.cpp canvas_runtime_semantic)
  axiom_merge_regression(merge_component_runtime verification/w18-components/component_property_runtime_test.cpp canvas_runtime_editor)
  axiom_merge_regression(merge_variable_objects runtime/interaction/tests/document_variable_object_values_test.cpp canvas_runtime_interaction)
  axiom_merge_regression(merge_variable_text_projection runtime/interaction/tests/document_variable_text_style_projection_test.cpp canvas_runtime_interaction)
  if(CANVAS_SEMANTIC_ENABLE_PROTOBUF)
    axiom_merge_regression(merge_variable_theme_commit runtime/interaction/tests/document_variable_theme_commit_test.cpp canvas_runtime_editor)
  endif()
  axiom_merge_regression(merge_variable_theme_switch runtime/interaction/tests/document_variable_theme_switch_test.cpp canvas_runtime_editor)
  axiom_merge_regression(merge_variable_frame_text_subtree runtime/interaction/tests/document_variable_frame_text_subtree_test.cpp canvas_runtime_interaction)
  axiom_merge_regression(merge_frame_projection_fence runtime/scene/tests/frame_unverified_projection_test.cpp canvas_runtime_scene)
  axiom_merge_regression(merge_frame_scene_index runtime/scene/tests/derived_geometry_test.cpp canvas_runtime_scene)
  axiom_merge_regression(merge_frame_runtime_fence runtime/interaction/tests/w17_runtime_design_scene_test.cpp canvas_runtime_editor)
  axiom_merge_regression(merge_frame_region_geometry runtime/interaction/tests/frame_region_geometry_test.cpp canvas_runtime_editor)
  if(AXIOM_FC08_QUALIFICATION_HOOKS AND CANVAS_SEMANTIC_ENABLE_PROTOBUF)
    axiom_merge_regression(merge_frame_history_fault verification/w18-components/frame_history_fault_integration_test.cpp canvas_runtime_editor)
  endif()
  axiom_merge_regression(merge_retired_root_fence runtime/interaction/tests/frame_retired_root_scene_test.cpp canvas_runtime_editor)
  axiom_merge_regression(merge_component_write_rejection verification/w18-components/component_write_rejection_test.cpp canvas_runtime_editor)
  axiom_merge_regression(merge_first_component_builder verification/w18-components/first_component_builder_test.cpp canvas_runtime_interaction)
  target_include_directories(merge_first_component_builder PRIVATE "${PROJECT_SOURCE_DIR}/runtime/interaction/src")
  if(CANVAS_SEMANTIC_ENABLE_PROTOBUF)
    axiom_merge_regression(merge_component_appearance_budget verification/w18-components/component_identity_appearance_budget_test.cpp canvas_runtime_semantic)
    axiom_merge_regression(merge_first_component_styled_builder verification/w18-components/first_component_styled_builder_test.cpp canvas_runtime_interaction)
    target_include_directories(merge_first_component_styled_builder PRIVATE "${PROJECT_SOURCE_DIR}/runtime/interaction/src")
    axiom_merge_regression(merge_first_component_runtime_gate verification/w18-components/first_component_runtime_gate_test.cpp canvas_runtime_composition)
    target_include_directories(merge_first_component_runtime_gate PRIVATE "${PROJECT_SOURCE_DIR}/runtime/interaction/src")
  endif()

  # Exercise the actual EditorHistory implementation linked from Interaction;
  # the historical FC08 executable separately compiles its own copy.
  if(CANVAS_SEMANTIC_ENABLE_PROTOBUF AND TARGET axiom_fc08_section_history_inputs)
    axiom_merge_regression(merge_history_lineage runtime/semantic/tests/fc08_section_history_test.cpp canvas_runtime_interaction)
    target_link_libraries(merge_history_lineage PRIVATE GTest::gtest_main protobuf::libprotobuf)
    target_include_directories(merge_history_lineage PRIVATE
      "${PROJECT_SOURCE_DIR}/runtime/interaction/src"
      "${PROJECT_SOURCE_DIR}/.deps/nlohmann-json/single_include"
      "${PROJECT_BINARY_DIR}/runtime/semantic/generated")
    target_compile_definitions(merge_history_lineage PRIVATE
      AXIOM_SOURCE_ROOT="${PROJECT_SOURCE_DIR}"
      AXIOM_FC08_HISTORY_FIXTURE_DIR="${PROJECT_BINARY_DIR}/runtime/semantic/tests/fc08-section-history")
    add_dependencies(merge_history_lineage axiom_fc08_section_history_inputs)
  endif()

  # Some pre-existing W17 test targets use assert without undefining NDEBUG.
  foreach(target axiom_frame_layout_tests axiom_frame_font_metadata_tests axiom_editor_history_tests)
    if(MSVC)
      target_compile_options(${target} PRIVATE /UNDEBUG)
    else()
      target_compile_options(${target} PRIVATE -UNDEBUG)
    endif()
  endforeach()

  if(CANVAS_RENDER_ENABLE_SKIA_HEADLESS)
    find_package(CanvasSkia CONFIG REQUIRED PATHS "${CANVAS_SKIA_SDK_ROOT}/lib/cmake/CanvasSkia" NO_DEFAULT_PATH)
    axiom_merge_regression(merge_frame_audited_candidate runtime/interaction/tests/frame_layout_audited_candidate_test.cpp canvas_runtime_editor)
    axiom_merge_regression(merge_frame_audited_text runtime/interaction/tests/frame_layout_audited_text_test.cpp canvas_runtime_composition)
    axiom_merge_regression(merge_frame_themed_text runtime/interaction/tests/frame_layout_themed_text_test.cpp canvas_runtime_composition)
    axiom_merge_regression(merge_frame_mixed_text runtime/interaction/tests/frame_layout_mixed_text_test.cpp canvas_runtime_composition)
    axiom_merge_regression(merge_frame_scoped_text runtime/interaction/tests/frame_layout_scoped_composition_test.cpp canvas_runtime_composition)
    axiom_merge_regression(merge_resource_scene runtime/interaction/tests/w17_composition_resource_scene_test.cpp canvas_runtime_composition)
    axiom_merge_regression(merge_variable_text_font runtime/interaction/tests/document_variable_text_font_test.cpp canvas_runtime_composition)
    axiom_merge_regression(merge_owned_text_measurement runtime/composition/tests/w19_owned_text_measurement_test.cpp canvas_runtime_composition)
    # Legacy diagnostic is deliberately test-only: it copies the live graph
    # before the shared bounded same-graph audit and never proves admission.
    target_sources(merge_owned_text_measurement PRIVATE
      "${PROJECT_SOURCE_DIR}/runtime/composition/tests/w19_owned_text_measurement.cpp")
    foreach(target merge_frame_audited_candidate merge_frame_audited_text merge_frame_themed_text merge_frame_mixed_text merge_frame_scoped_text merge_resource_scene merge_variable_text_font merge_owned_text_measurement)
      target_compile_definitions(${target} PRIVATE AXIOM_RUNTIME_QUALIFICATION=1
        W17_FONT_PATH="${CanvasSkia_FONT_PATH}" W17_CJK_FONT_PATH="${CanvasSkia_CJK_FONT_PATH}"
        W17_LATIN_FONT_PATH="${PROJECT_SOURCE_DIR}/assets/fonts/imported/NotoSansLatin/NotoSans-Latin-Regular.ttf"
        W19_FONT_PATH="${CanvasSkia_FONT_PATH}" W19_CJK_FONT_PATH="${CanvasSkia_CJK_FONT_PATH}")
    endforeach()
    foreach(target axiom_frame_layout_text_tests axiom_frame_layout_cross_test)
      if(MSVC)
        target_compile_options(${target} PRIVATE /UNDEBUG)
      else()
        target_compile_options(${target} PRIVATE -UNDEBUG)
      endif()
    endforeach()
  endif()
endif()
