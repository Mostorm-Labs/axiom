include(${PROJECT_SOURCE_DIR}/cmake/AxiomHostTextFont.cmake)
axiom_resolve_host_text_font()

# Imported package targets are directory-scoped. Resolve the accepted SDK in
# this consumer too; a sibling Render directory does not make them visible.
if(NOT TARGET CanvasSkia::Skia)
  find_package(CanvasSkia CONFIG REQUIRED
    PATHS "${CANVAS_SKIA_SDK_ROOT}/lib/cmake/CanvasSkia"
    NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH)
endif()
add_library(axiom_minimal_windows_surface STATIC
  windows_d3d12_surface_provider.cpp windows_runtime_adapter.cpp)
# Preserve the existing developer component and .lib name.
add_library(AxiomPlatform::WindowsSurface ALIAS axiom_minimal_windows_surface)
if(AXIOM_INSTALL_DEVELOPER_COMPONENTS AND MSVC AND CMAKE_BUILD_TYPE STREQUAL "Release" AND CMAKE_MSVC_RUNTIME_LIBRARY STREQUAL "MultiThreaded")
  install(TARGETS axiom_minimal_windows_surface ARCHIVE DESTINATION lib)
  install(FILES "${PROJECT_SOURCE_DIR}/runtime/composition/include/canvas/platform/windows_runtime_adapter.hpp"
    DESTINATION include/canvas/platform)
endif()
target_include_directories(axiom_minimal_windows_surface PUBLIC
  ${CMAKE_CURRENT_SOURCE_DIR}
  ${PROJECT_SOURCE_DIR}/runtime/render/include
  ${PROJECT_SOURCE_DIR}/runtime/foundation/include
  ${PROJECT_SOURCE_DIR}/runtime/semantic/include
  ${PROJECT_SOURCE_DIR}/runtime/scene/include
  ${CANVAS_SKIA_SDK_ROOT})
target_include_directories(axiom_minimal_windows_surface PRIVATE
  ${PROJECT_SOURCE_DIR}/runtime/platform/fonts ${AXIOM_HOST_FONT_INCLUDE})
target_link_libraries(axiom_minimal_windows_surface PUBLIC d3d12 dxgi dcomp imm32 comctl32 gdi32)
target_link_libraries(axiom_minimal_windows_surface PUBLIC canvas_runtime_composition)
if(TARGET CanvasSkia::Skia)
  target_link_libraries(axiom_minimal_windows_surface PUBLIC CanvasSkia::Skia)
endif()
target_compile_features(axiom_minimal_windows_surface PUBLIC cxx_std_20)
target_compile_definitions(axiom_minimal_windows_surface PUBLIC CANVAS_RENDER_HAS_SKIA=1)
target_include_directories(axiom_minimal_windows_surface PUBLIC
  ${PROJECT_SOURCE_DIR}/runtime/interaction/include
  ${PROJECT_SOURCE_DIR}/runtime/input/include)
if(MSVC)
  target_compile_options(axiom_minimal_windows_surface PRIVATE /W4 /permissive- /WX /EHsc /wd4201 /wd4244 /wd4267)
endif()
