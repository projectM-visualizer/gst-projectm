#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include <gst/gl/gl.h>
#include <gst/gst.h>

#include <projectM-4/playlist.h>
#include <projectM-4/projectM.h>

#include "plugin.h"
#include "projectm.h"

GST_DEBUG_CATEGORY_STATIC(projectm_debug);
#define GST_CAT_DEFAULT projectm_debug

static void log_message(const char *message, projectm_log_level level,
                        void *user_data) {
  GstDebugLevel gst_level;

  switch (level) {
  case PROJECTM_LOG_LEVEL_TRACE:
    gst_level = GST_LEVEL_TRACE;
    break;
  case PROJECTM_LOG_LEVEL_DEBUG:
    gst_level = GST_LEVEL_DEBUG;
    break;
  case PROJECTM_LOG_LEVEL_WARN:
    gst_level = GST_LEVEL_WARNING;
    break;
  case PROJECTM_LOG_LEVEL_ERROR:
  case PROJECTM_LOG_LEVEL_FATAL:
    gst_level = GST_LEVEL_ERROR;
    break;
  default:
    gst_level = GST_LEVEL_INFO;
    break;
  }
  GST_CAT_LEVEL_LOG(GST_CAT_DEFAULT, gst_level, NULL, "%s", message);
}

// Only for the GL thread, which makes all calls to projectM. The application
// may use projectM as well, and have its own callback.
static void forward_log_messages(void) {
  const GstDebugLevel threshold =
      gst_debug_category_get_threshold(GST_CAT_DEFAULT);
  projectm_log_level level = PROJECTM_LOG_LEVEL_ERROR;

  if (threshold >= GST_LEVEL_TRACE)
    level = PROJECTM_LOG_LEVEL_TRACE;
  else if (threshold >= GST_LEVEL_DEBUG)
    level = PROJECTM_LOG_LEVEL_DEBUG;
  else if (threshold >= GST_LEVEL_INFO)
    level = PROJECTM_LOG_LEVEL_INFO;
  else if (threshold >= GST_LEVEL_WARNING)
    level = PROJECTM_LOG_LEVEL_WARN;

  projectm_set_log_callback(log_message, true, NULL);
  projectm_set_log_level(level, true);
}

static void on_preset_switch(bool is_hard_cut, unsigned int index,
                             void *user_data) {
  GstProjectM *plugin = user_data;
  char *name = projectm_playlist_item(plugin->playlist, index);

  GST_INFO_OBJECT(plugin, "Switched to preset %u: %s", index,
                  GST_STR_NULL(name));
  gst_projectm_post_preset_switched(plugin, name, index, is_hard_cut);
  projectm_playlist_free_string(name);
}

// projectM keeps this for as long as the process runs, and uses it for all
// instances. The context of the first one may be gone by then, so this looks
// for the one that is in use now.
static void *get_gl_function(const char *name, void *user_data) {
  GstGLContext *context = gst_gl_context_get_current();

  return context ? gst_gl_context_get_proc_address(context, name) : NULL;
}

// Rounded down, so that nothing takes a frame longer than asked
static double round_duration(double seconds) {
  const guint64 steps = seconds * PROJECTM_TIME_STEPS;
  return MAX(steps, 1) / (double)PROJECTM_TIME_STEPS;
}

static void log_version(GstProjectM *plugin) {
  char *version = projectm_get_version_string();
  char *commit = projectm_get_vcs_version_string();

  GST_INFO_OBJECT(plugin, "Using projectM %s, commit %s", version, commit);
  projectm_free_string(version);
  projectm_free_string(commit);
}

projectm_handle projectm_init(GstProjectM *plugin) {
  projectm_handle handle = NULL;
  projectm_playlist_handle playlist = NULL;

  GST_DEBUG_CATEGORY_INIT(projectm_debug, "projectm", 0, "ProjectM");

  GstAudioVisualizer *bscope = GST_AUDIO_VISUALIZER(plugin);

  forward_log_messages();

  // Create ProjectM instance
  GST_DEBUG_OBJECT(plugin, "Creating projectM instance..");
  handle = projectm_create_with_opengl_load_proc(get_gl_function, NULL);

  if (!handle) {
    GST_DEBUG_OBJECT(
        plugin,
        "project_create() returned NULL, projectM instance was not created!");
    return NULL;
  } else {
    GST_DEBUG_OBJECT(plugin, "Created projectM instance!");
    log_version(plugin);
  }

  if (plugin->enable_playlist) {
    GST_DEBUG_OBJECT(plugin, "Playlist enabled");

    // initialize preset playlist
    playlist = projectm_playlist_create(handle);
    plugin->playlist = playlist;
    projectm_playlist_set_shuffle(playlist, plugin->shuffle_presets);
    projectm_playlist_set_preset_switched_event_callback(
        playlist, on_preset_switch, plugin);
  } else {
    GST_DEBUG_OBJECT(plugin, "Playlist disabled");
  }

  // Log properties
  GST_INFO_OBJECT(
      plugin,
      "Using Properties: "
      "preset=%s, "
      "texture-dir=%s, "
      "beat-sensitivity=%f, "
      "hard-cut-duration=%f, "
      "hard-cut-enabled=%d, "
      "hard-cut-sensitivity=%f, "
      "soft-cut-duration=%f, "
      "preset-duration=%f, "
      "mesh-size=(%lu, %lu)"
      "aspect-correction=%d, "
      "easter-egg=%f, "
      "preset-locked=%d, "
      "enable-playlist=%d, "
      "shuffle-presets=%d",
      plugin->preset_path, plugin->texture_dir_path, plugin->beat_sensitivity,
      plugin->hard_cut_duration, plugin->hard_cut_enabled,
      plugin->hard_cut_sensitivity, plugin->soft_cut_duration,
      plugin->preset_duration, plugin->mesh_width, plugin->mesh_height,
      plugin->aspect_correction, plugin->easter_egg, plugin->preset_locked,
      plugin->enable_playlist, plugin->shuffle_presets);

  // Load presets if a path is provided. With the playlist enabled the path can
  // be a directory (searched recursively) or a single preset file; without it,
  // only a single preset file can be loaded.
  if (plugin->preset_path != NULL) {
    if (playlist != NULL) {
      // add_path only scans directories, so single files are added directly
      int added_count = g_file_test(plugin->preset_path, G_FILE_TEST_IS_REGULAR)
                            ? projectm_playlist_add_preset(
                                  playlist, plugin->preset_path, false)
                            : projectm_playlist_add_path(
                                  playlist, plugin->preset_path, true, false);
      // Directories are read in whatever order the filesystem returns them
      projectm_playlist_sort(playlist, 0, projectm_playlist_size(playlist),
                             SORT_PREDICATE_FULL_PATH, SORT_ORDER_ASCENDING);
      GST_INFO("Loaded preset path: %s, presets found: %d", plugin->preset_path,
               added_count);
    } else if (g_file_test(plugin->preset_path, G_FILE_TEST_IS_REGULAR)) {
      projectm_load_preset_file(handle, plugin->preset_path, false);
      GST_INFO("Loaded preset file: %s", plugin->preset_path);
    } else {
      GST_WARNING_OBJECT(plugin,
                         "preset=%s is not a file. Loading a preset directory "
                         "requires enable-playlist=true.",
                         plugin->preset_path);
    }
  }

  // Set texture search path if directory path is provided
  if (plugin->texture_dir_path != NULL) {
    const gchar *texturePaths[1] = {plugin->texture_dir_path};
    projectm_set_texture_search_paths(handle, texturePaths, 1);
  }

  // Set properties
  projectm_set_beat_sensitivity(handle, plugin->beat_sensitivity);
  projectm_set_hard_cut_duration(handle, plugin->hard_cut_duration);
  projectm_set_hard_cut_enabled(handle, plugin->hard_cut_enabled);
  projectm_set_hard_cut_sensitivity(handle, plugin->hard_cut_sensitivity);
  // With 0, projectM never considers the transition finished and stops
  // switching presets
  projectm_set_soft_cut_duration(
      handle, round_duration(MAX(plugin->soft_cut_duration, 0.001)));

  // projectM randomizes preset durations by this much, 1 second by default. It
  // has to be set before the first preset is loaded.
  projectm_set_easter_egg(handle, plugin->easter_egg);

  // Set preset duration, or set to in infinite duration if zero
  if (plugin->preset_duration > 0.0) {
    projectm_set_preset_duration(handle,
                                 round_duration(plugin->preset_duration));
  } else {
    projectm_set_preset_duration(handle, 999999.0);
  }

  // Kick off the first preset. projectM only switches away from its idle
  // preset when a preset ends, so without this an infinite duration (the
  // default) or a single-preset playlist would never show the given presets.
  //
  // The index is picked here rather than with projectm_playlist_play_next()
  // because released projectM versions (up to 4.1.6) pick shuffle indices from
  // [0, size] inclusive, and an out-of-range pick silently loads nothing.
  guint playlist_size = playlist != NULL ? projectm_playlist_size(playlist) : 0;
  if (playlist_size > 0) {
    guint first = plugin->shuffle_presets
                      ? (guint)g_random_int_range(0, (gint32)playlist_size)
                      : 0;
    projectm_playlist_set_position(playlist, first, true);
  }

  projectm_set_mesh_size(handle, plugin->mesh_width, plugin->mesh_height);
  projectm_set_aspect_correction(handle, plugin->aspect_correction);
  projectm_set_preset_locked(handle, plugin->preset_locked);

  projectm_set_window_size(handle, GST_VIDEO_INFO_WIDTH(&bscope->vinfo),
                           GST_VIDEO_INFO_HEIGHT(&bscope->vinfo));

  return handle;
}

// void projectm_render(GstProjectM *plugin, gint16 *samples, gint sample_count)
// {
//     GST_DEBUG_OBJECT(plugin, "Rendering %d samples", sample_count);

//     projectm_pcm_add_int16(plugin->handle, samples, sample_count,
//     PROJECTM_STEREO);

//     projectm_opengl_render_frame(plugin->handle);
// }
