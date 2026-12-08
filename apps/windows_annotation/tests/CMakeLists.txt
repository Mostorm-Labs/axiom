cmake_minimum_required(VERSION 3.30)
project(AxiomAnnotationConsumerTest LANGUAGES CXX)
find_package(AxiomSDK 1 CONFIG REQUIRED)

add_executable(axiom_annotation_test sdk_overlay_test.cpp)
target_compile_features(axiom_annotation_test PRIVATE cxx_std_20)
set_property(TARGET axiom_annotation_test PROPERTY MSVC_RUNTIME_LIBRARY MultiThreaded)
target_link_libraries(axiom_annotation_test PRIVATE Axiom::SDK dwmapi gdi32 user32)
axiom_deploy(axiom_annotation_test)

enable_testing()
add_test(NAME AxiomAnnotationOverlay COMMAND axiom_annotation_test)
add_test(NAME AxiomAnnotationInkPresenter COMMAND axiom_annotation_test --ink-presenter)
add_test(NAME AxiomAnnotationBlueInkPreview COMMAND axiom_annotation_test --blue-ink-preview)
add_test(NAME AxiomAnnotationBrushUntilRelease COMMAND axiom_annotation_test --brush-until-release)
set_tests_properties(AxiomAnnotationOverlay AxiomAnnotationInkPresenter AxiomAnnotationBlueInkPreview AxiomAnnotationBrushUntilRelease
  PROPERTIES TIMEOUT 45 RUN_SERIAL TRUE)
