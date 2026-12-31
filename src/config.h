#ifndef __GST_PROJECTM_CONFIG_H__
#define __GST_PROJECTM_CONFIG_H__

#include <glib.h>

#include <projectM-4/version.h>

G_BEGIN_DECLS

/**
 * @brief Plugin Details
 */

#define PACKAGE "GstProjectM"
#define PACKAGE_NAME "GstProjectM"
#define PACKAGE_LICENSE "LGPL"
#define PACKAGE_ORIGIN "https://github.com/projectM-visualizer/gst-projectm"

// Names the projectM that the plugin was built with. A shared one can be
// replaced later, the debug output has the version in use.
#define PACKAGE_DESCRIPTION                                                    \
  "projectM audio visualizer (projectM " PROJECTM_VERSION_STRING               \
  ", commit " PROJECTM_VERSION_VCS ")"

// PACKAGE_VERSION comes from CMake

/**
 * @brief ProjectM Settings (defaults)
 */

#define DEFAULT_PRESET_PATH NULL
#define DEFAULT_TEXTURE_DIR_PATH NULL
#define DEFAULT_BEAT_SENSITIVITY 1.0
#define DEFAULT_HARD_CUT_DURATION 3.0
#define DEFAULT_HARD_CUT_ENABLED FALSE
#define DEFAULT_HARD_CUT_SENSITIVITY 1.0
#define DEFAULT_SOFT_CUT_DURATION 3.0
#define DEFAULT_PRESET_DURATION 0.0
#define DEFAULT_MESH_SIZE "48,32"
#define DEFAULT_ASPECT_CORRECTION TRUE
#define DEFAULT_EASTER_EGG 0.0
#define DEFAULT_PRESET_LOCKED FALSE
#define DEFAULT_ENABLE_PLAYLIST TRUE
#define DEFAULT_SHUFFLE_PRESETS TRUE // depends on ENABLE_PLAYLIST

G_END_DECLS

#endif /* __GST_PROJECTM_CONFIG_H__ */
