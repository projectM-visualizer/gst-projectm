find_package(PkgConfig REQUIRED)
pkg_check_modules(GST_CHECK REQUIRED IMPORTED_TARGET gstreamer-check-1.0 gstreamer-audio-1.0 gstreamer-gl-1.0 gstreamer-video-1.0)

# Rendering needs an OpenGL context. Use a virtual X server when available so
# the tests also run on headless machines and don't open windows.
find_program(XVFB_RUN xvfb-run)
option(TEST_RENDERING "Run the tests that need an OpenGL context" ON)

function(add_plugin_test name)
    cmake_parse_arguments(ARG "GL" "" "" ${ARGN})

    add_executable(test_${name} unit/test_${name}.c)
    target_link_libraries(test_${name} PRIVATE PkgConfig::GST_CHECK $<$<BOOL:${UNIX}>:m>)
    target_compile_definitions(test_${name} PRIVATE
        FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures")
    if(PROJECTM_GLES)
        target_compile_definitions(test_${name} PRIVATE PROJECTM_GLES)
    endif()
    add_dependencies(test_${name} gstprojectm)

    set(launcher)
    if(ARG_GL AND XVFB_RUN)
        set(launcher ${XVFB_RUN} -a)
    endif()
    add_test(NAME ${name} COMMAND ${launcher} $<TARGET_FILE:test_${name}>)

    # A registry per test keeps the user's own registry untouched and avoids
    # races with ctest -j.
    set_tests_properties(${name} PROPERTIES
        TIMEOUT 300
        ENVIRONMENT "GST_PLUGIN_PATH_1_0=$<TARGET_FILE_DIR:gstprojectm>;GST_REGISTRY_1_0=${CMAKE_CURRENT_BINARY_DIR}/${name}.registry;CK_DEFAULT_TIMEOUT=60")
    if(ARG_GL)
        set_tests_properties(${name} PROPERTIES LABELS gl)
    endif()
    # On X11, GStreamer uses GLX by default, where it can't create OpenGL ES
    # contexts.
    if(PROJECTM_GLES AND UNIX AND NOT APPLE)
        set_property(TEST ${name} APPEND PROPERTY ENVIRONMENT "GST_GL_PLATFORM=egl")
    endif()
endfunction()

add_plugin_test(element)
target_compile_definitions(test_element PRIVATE
    PROJECTM_VERSION="${projectM4_VERSION}"
    PLUGIN_VERSION="${GSTPROJECTM_VERSION}")
if(TEST_RENDERING)
    add_plugin_test(render GL)
endif()
