#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include <gst/gst.h>

#include <projectM-4/playlist.h>
#include <projectM-4/projectM.h>

#include "plugin.h"
#include "projectm.h"

GST_DEBUG_CATEGORY_STATIC(projectm_debug);
#define GST_CAT_DEFAULT projectm_debug

// Rounded down, so that nothing takes a frame longer than asked
static double round_duration(double seconds) {
  const guint64 steps = seconds * PROJECTM_TIME_STEPS;
  return MAX(steps, 1) / (double)PROJECTM_TIME_STEPS;
}

projectm_handle projectm_init(GstProjectM *plugin) {
  projectm_handle handle = NULL;
  projectm_playlist_handle playlist = NULL;

  GST_DEBUG_CATEGORY_INIT(projectm_debug, "projectm", 0, "ProjectM");

  GstAudioVisualizer *bscope = GST_AUDIO_VISUALIZER(plugin);

  // Create ProjectM instance
  GST_DEBUG_OBJECT(plugin, "Creating projectM instance..");
  handle = projectm_create();

  if (!handle) {
    GST_DEBUG_OBJECT(
        plugin,
        "project_create() returned NULL, projectM instance was not created!");
    return NULL;
  } else {
    GST_DEBUG_OBJECT(plugin, "Created projectM instance!");
  }

  if (plugin->enable_playlist) {
    GST_DEBUG_OBJECT(plugin, "Playlist enabled");

    // initialize preset playlist
    playlist = projectm_playlist_create(handle);
    plugin->playlist = playlist;
    projectm_playlist_set_shuffle(playlist, plugin->shuffle_presets);
    // projectm_playlist_set_preset_switched_event_callback(_playlist,
    // &ProjectMWrapper::PresetSwitchedEvent, static_cast<void*>(this));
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
