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
    endfunction()
    cmake_language(DEFER CALL axiom_pr_render_assertions)
endif()
