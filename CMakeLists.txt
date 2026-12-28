cmake_minimum_required(VERSION 3.21 FATAL_ERROR)

include(CheckCXXSymbolExists)

set(OpenGL_GL_PREFERENCE "GLVND")

project(gstprojectm VERSION 0.0.2)

set(GSTPROJECTM_VERSION "" CACHE STRING "Version shown by gst-inspect-1.0, if it isn't the one above, e.g. 1.0.0-beta1")
if(NOT GSTPROJECTM_VERSION)
    set(GSTPROJECTM_VERSION "${PROJECT_VERSION}")
endif()

list(APPEND CMAKE_MODULE_PATH "${CMAKE_SOURCE_DIR}/cmake")

find_package(projectM4 4.1.0 REQUIRED Playlist)

# These came with projectM 4.2, but development builds before the release still
# call themselves 4.1. Without them the plugin would fail to build or to load.
# This links as C++, which a static projectM needs.
set(CMAKE_REQUIRED_LIBRARIES libprojectM::projectM)
foreach(function projectm_set_frame_time projectm_opengl_render_frame_fbo projectm_set_log_callback projectm_create_with_opengl_load_proc)
    check_cxx_symbol_exists(${function} "projectM-4/projectM.h" HAVE_${function})
    if(NOT HAVE_${function})
        unset(HAVE_${function} CACHE) # look again after an upgrade
        message(FATAL_ERROR "projectM is too old, ${function} is missing. Version 4.2 or a build of its master branch is needed.")
    endif()
endforeach()
unset(CMAKE_REQUIRED_LIBRARIES)

# projectM supports either desktop OpenGL or OpenGL ES, chosen when it is built,
# and has no way to ask for which.
option(PROJECTM_GLES "projectM was built with ENABLE_GLES=ON" OFF)

find_package(GStreamer REQUIRED COMPONENTS gstreamer-audio gstreamer-gl gstreamer-pbutils gstreamer-video)
find_package(GLIB2 REQUIRED)

add_library(gstprojectm SHARED
    src/caps.h
    src/caps.c
    src/debug.h
    src/debug.c
    src/config.h
    src/enums.h
    src/plugin.h
    src/plugin.c
    src/projectm.h
    src/projectm.c
    src/gstglbaseaudiovisualizer.h
    src/gstglbaseaudiovisualizer.c
)

target_include_directories(gstprojectm
    PUBLIC
        ${GSTREAMER_INCLUDE_DIRS}
        ${GSTREAMER_BASE_INCLUDE_DIRS}
        ${GSTREAMER_AUDIO_INCLUDE_DIRS}
        ${GSTREAMER_GL_INCLUDE_DIRS}
        ${GLIB2_INCLUDE_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}
)

# The GStreamer GL headers include GL/glext.h, which the Windows SDK lacks.
if(WIN32)
    find_path(GLEXT_INCLUDE_DIR GL/glext.h REQUIRED)
    target_include_directories(gstprojectm PRIVATE ${GLEXT_INCLUDE_DIR})
endif()

target_compile_definitions(gstprojectm PRIVATE PACKAGE_VERSION="${GSTPROJECTM_VERSION}")

message(STATUS "GSTREAMER_INCLUDE_DIRS: ${GSTREAMER_INCLUDE_DIRS}")
message(STATUS "GSTREAMER_LIBRARIES: ${GSTREAMER_LIBRARIES}")
message(STATUS "GSTREAMER_BASE_INCLUDE_DIRS: ${GSTREAMER_BASE_INCLUDE_DIRS}")
message(STATUS "GSTREAMER_BASE_LIBRARIES: ${GSTREAMER_BASE_LIBRARIES}")
message(STATUS "GSTREAMER_AUDIO_INCLUDE_DIRS: ${GSTREAMER_AUDIO_INCLUDE_DIRS}")
message(STATUS "GSTREAMER_AUDIO_LIBRARIES: ${GSTREAMER_AUDIO_LIBRARIES}")
message(STATUS "GSTREAMER_GL_INCLUDE_DIRS: ${GSTREAMER_GL_INCLUDE_DIRS}")
message(STATUS "GSTREAMER_GL_LIBRARIES: ${GSTREAMER_GL_LIBRARIES}")
message(STATUS "GLIB2_INCLUDE_DIR: ${GLIB2_INCLUDE_DIR}")
message(STATUS "GLIB2_LIBRARIES: ${GLIB2_LIBRARIES}")
message(STATUS "CMAKE_CURRENT_SOURCE_DIR: ${CMAKE_CURRENT_SOURCE_DIR}")

# GLEW needs to be initialized if libprojectM depends on it.
if(TARGET GLEW::glew OR TARGET GLEW::glew_s)
    target_compile_definitions(gstprojectm
            PRIVATE
            USE_GLEW
    )
endif()

if(PROJECTM_GLES)
    target_compile_definitions(gstprojectm PRIVATE PROJECTM_GLES)
endif()

target_link_libraries(gstprojectm
    PRIVATE
        libprojectM::projectM
        libprojectM::playlist
    PUBLIC
        ${GSTREAMER_LIBRARIES}
        ${GSTREAMER_BASE_LIBRARIES}
        ${GSTREAMER_AUDIO_LIBRARIES}
        ${GSTREAMER_VIDEO_LIBRARIES}
        ${GSTREAMER_GL_LIBRARIES}
        ${GSTREAMER_PBUTILS_LIBRARIES}
        ${GLIB2_LIBRARIES}
        ${GLIB2_GOBJECT_LIBRARIES}
)

# Keep a static projectM to ourselves. The application may use another one.
if(UNIX AND NOT APPLE)
    target_link_options(gstprojectm PRIVATE LINKER:--exclude-libs,ALL)
endif()

include(GNUInstallDirs)
if(WIN32)
    install(FILES $<TARGET_FILE:gstprojectm> DESTINATION "${CMAKE_INSTALL_LIBDIR}/gstreamer-1.0")
else()
    # The GStreamer the plugin gets copied to, or else the one from Homebrew, on
    # Apple and on Intel processors
    if(APPLE)
        set_target_properties(gstprojectm PROPERTIES
            INSTALL_RPATH "@loader_path/..;/opt/homebrew/lib;/usr/local/lib")
    endif()
    install(TARGETS gstprojectm DESTINATION "${CMAKE_INSTALL_LIBDIR}/gstreamer-1.0")
endif()
include(Packaging)

option(BUILD_TESTING "Build the tests (needs gstreamer-check)" OFF)
if(BUILD_TESTING)
    enable_testing()
    add_subdirectory(test)
endif()
