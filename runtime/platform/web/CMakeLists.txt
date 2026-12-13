include(${PROJECT_SOURCE_DIR}/cmake/AxiomHostTextFont.cmake)
axiom_resolve_host_text_font()

add_library(axiom_sdk_web_runtime_adapter STATIC web_runtime_adapter.cpp)
target_link_libraries(axiom_sdk_web_runtime_adapter PUBLIC canvas_runtime_composition)
target_include_directories(axiom_sdk_web_runtime_adapter PRIVATE
  "${PROJECT_SOURCE_DIR}/runtime/platform/fonts" "${AXIOM_HOST_FONT_INCLUDE}")
target_compile_features(axiom_sdk_web_runtime_adapter PUBLIC cxx_std_20)
target_compile_options(axiom_sdk_web_runtime_adapter PRIVATE -Wall -Wextra -Wpedantic -Werror)
add_library(AxiomPlatform::WebAdapter ALIAS axiom_sdk_web_runtime_adapter)
set_target_properties(axiom_sdk_web_runtime_adapter PROPERTIES OUTPUT_NAME axiom_web_runtime_adapter)

if(AXIOM_INSTALL_DEVELOPER_COMPONENTS AND CANVAS_SEMANTIC_ENABLE_PROTOBUF AND CANVAS_RENDER_ENABLE_SKIA_HEADLESS
   AND CMAKE_BUILD_TYPE STREQUAL "Release")
  install(TARGETS axiom_sdk_web_runtime_adapter ARCHIVE DESTINATION lib)
  install(FILES "${PROJECT_SOURCE_DIR}/verification/sdk_web_external/README.md"
    DESTINATION share/AxiomRuntime)
endif()
