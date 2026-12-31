# Settings for cpack, which makes the packages of a release. See
# docs/PACKAGING.md.

# DISTRIB_INFO needs 3.22. That only matters for packages, not for the plugin.
if(CMAKE_VERSION VERSION_LESS 3.22)
    return()
endif()

# Packages contain projectM. With a shared one they would need a package of a
# projectM release that is new enough, which doesn't exist yet.
get_target_property(projectm_type libprojectM::projectM TYPE)
if(NOT projectm_type STREQUAL "STATIC_LIBRARY")
    return()
endif()

if(WIN32)
    set(name gstprojectm)
    set(license_dir .)
    set(CPACK_GENERATOR ZIP)
    set(CPACK_PACKAGE_FILE_NAME "gstprojectm-${GSTPROJECTM_VERSION}-windows-x64-static-gl")
elseif(APPLE)
    set(name gstprojectm)
    set(license_dir .)
    set(CPACK_GENERATOR TGZ)
    set(CPACK_PACKAGE_FILE_NAME "gstprojectm-${GSTPROJECTM_VERSION}-macos-static-gl")
else()
    cmake_host_system_information(RESULT distro QUERY DISTRIB_INFO)
    if("${distro_ID};${distro_ID_LIKE}" MATCHES "debian")
        set(name gstreamer1.0-projectm-static-gl)
        set(license_dir "${CMAKE_INSTALL_DATADIR}/doc/${name}")
        set(CPACK_GENERATOR DEB)
    elseif("${distro_ID};${distro_ID_LIKE}" MATCHES "fedora")
        set(name gstreamer1-projectm-static-gl)
        set(license_dir "${CMAKE_INSTALL_DATADIR}/licenses/${name}")
        set(CPACK_GENERATOR RPM)
    else()
        return()
    endif()
endif()

install(FILES LICENSE DESTINATION "${license_dir}")
if(CPACK_GENERATOR STREQUAL "DEB")
    install(FILES packaging/THIRD-PARTY.txt DESTINATION "${license_dir}" RENAME copyright)
else()
    install(FILES packaging/THIRD-PARTY.txt DESTINATION "${license_dir}")
endif()

set(CPACK_PACKAGE_NAME "${name}")
set(CPACK_PACKAGE_VERSION "${GSTPROJECTM_VERSION}")
set(CPACK_PACKAGE_VENDOR "projectM")
set(CPACK_PACKAGE_CONTACT "projectM Visualizer <projectm.visualizer@gmail.com>")
set(CPACK_PACKAGE_HOMEPAGE_URL "https://github.com/projectM-visualizer/gst-projectm")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "GStreamer plugin for projectM music visualizations")
set(CPACK_PACKAGE_DESCRIPTION "Adds the projectm element, which turns audio into video using presets made for
MilkDrop. Includes projectM ${projectM4_VERSION}, built for desktop OpenGL.")
set(CPACK_STRIP_FILES ON)
set(CPACK_VERBATIM_VARIABLES ON)

# 1.0.0~beta1 is older than 1.0.0 for both package managers
string(REPLACE "-" "~" package_version "${GSTPROJECTM_VERSION}")

# The names of the files have no tilde, because GitHub replaces it.
if(CPACK_GENERATOR STREQUAL "DEB")
    execute_process(COMMAND dpkg --print-architecture
        OUTPUT_VARIABLE arch OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
    set(CPACK_DEBIAN_FILE_NAME "${name}_${GSTPROJECTM_VERSION}_${distro_ID}${distro_VERSION_ID}_${arch}.deb")
    set(CPACK_DEBIAN_PACKAGE_VERSION "${package_version}")
    # So that an upgrade of the distribution also upgrades the package
    set(CPACK_DEBIAN_PACKAGE_RELEASE "1~${distro_ID}${distro_VERSION_ID}")
    set(CPACK_DEBIAN_PACKAGE_SECTION libs)
    set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
    set(CPACK_DEBIAN_PACKAGE_RECOMMENDS gstreamer1.0-plugins-base)
    set(CPACK_DEBIAN_PACKAGE_CONFLICTS "gstreamer1.0-projectm-static-gles, gstreamer1.0-projectm-dynamic")
    set(CPACK_DEBIAN_PACKAGE_REPLACES "${CPACK_DEBIAN_PACKAGE_CONFLICTS}")
elseif(CPACK_GENERATOR STREQUAL "RPM")
    set(CPACK_RPM_FILE_NAME "${name}-${GSTPROJECTM_VERSION}-1.${distro_ID}${distro_VERSION_ID}.${CMAKE_SYSTEM_PROCESSOR}.rpm")
    set(CPACK_RPM_PACKAGE_VERSION "${package_version}")
    set(CPACK_RPM_PACKAGE_RELEASE 1)
    set(CPACK_RPM_PACKAGE_RELEASE_DIST ON)
    set(CPACK_RPM_PACKAGE_DESCRIPTION "${CPACK_PACKAGE_DESCRIPTION}")
    set(CPACK_RPM_PACKAGE_RELOCATABLE OFF)
    set(CPACK_RPM_PACKAGE_LICENSE "LGPL-2.1-or-later AND MIT AND BSD-3-Clause AND Apache-2.0")
    set(CPACK_RPM_PACKAGE_CONFLICTS "gstreamer1-projectm-static-gles, gstreamer1-projectm-dynamic")
    set(CPACK_RPM_EXCLUDE_FROM_AUTO_FILELIST_ADDITION
        "/usr/${CMAKE_INSTALL_LIBDIR}/gstreamer-1.0" /usr/share/licenses)
endif()

# Changing the plugin while installing it can leave it without a valid signature,
# which Apple processors need. This is one without an identity.
if(APPLE)
    install(CODE "execute_process(
        COMMAND codesign --force --sign - \"\$ENV{DESTDIR}\${CMAKE_INSTALL_PREFIX}/${CMAKE_INSTALL_LIBDIR}/gstreamer-1.0/libgstprojectm.dylib\"
        COMMAND_ERROR_IS_FATAL ANY)")
endif()

include(CPack)
