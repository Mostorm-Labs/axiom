# PR checks re-use the installed SDK's Release graph. Keep assertions in the
# test drivers without changing the runtime, compiler flags or install surface.
if(CMAKE_CURRENT_SOURCE_DIR STREQUAL CMAKE_SOURCE_DIR)
    function(axiom_pr_render_assertions)
        get_property(targets DIRECTORY "${CMAKE_SOURCE_DIR}/runtime/render" PROPERTY BUILDSYSTEM_TARGETS)
        foreach(driver IN LISTS targets)
            if(driver MATCHES "^axiom_.*_tests$")
                target_compile_options(${driver} PRIVATE -UNDEBUG)
            endif()
        endforeach()
        if(APPLE AND TARGET axiom_navigation_mask_reuse_tests)
            # The navigation target already supplies the shared clock. The
            # other Metal fixtures additionally observe completed presentations.
            set_property(SOURCE runtime/render/src/skia_navigation_tiles.cpp runtime/render/src/skia_renderer.cpp
                TARGET_DIRECTORY canvas_runtime_render APPEND PROPERTY COMPILE_DEFINITIONS AXIOM_CONTINUOUS_ZOOM_OBSERVATION=1)
            foreach(driver axiom_navigation_display_workavoidance_tests
                           axiom_progressive_proof_tests)
                target_compile_definitions(${driver} PRIVATE AXIOM_NAV_SHARING_OBSERVATION=1 AXIOM_CONTINUOUS_ZOOM_OBSERVATION=1)
            endforeach()
        endif()
    endfunction()
    cmake_language(DEFER CALL axiom_pr_render_assertions)
endif()
