/* Tests for the element's interface. None of these need an OpenGL context. */

#include <gst/audio/audio.h>
#include <gst/check/gstcheck.h>

static GstElement *element;

static void setup(void) { element = gst_check_setup_element("projectm"); }

static void teardown(void) { gst_check_teardown_element(element); }

GST_START_TEST(test_defaults) {
  gchar *preset, *texture_dir, *mesh_size;
  gdouble preset_duration;
  gboolean enable_playlist, shuffle_presets, preset_locked;

  g_object_get(element, "preset", &preset, "texture-dir", &texture_dir,
               "mesh-size", &mesh_size, "preset-duration", &preset_duration,
               "enable-playlist", &enable_playlist, "shuffle-presets",
               &shuffle_presets, "preset-locked", &preset_locked, NULL);

  fail_unless(preset == NULL);
  fail_unless(texture_dir == NULL);
  fail_unless_equals_string(mesh_size, "48,32");
  fail_unless_equals_float(preset_duration, 0.0);
  fail_unless(enable_playlist);
  fail_unless(shuffle_presets);
  fail_if(preset_locked);

  g_free(mesh_size);
}
GST_END_TEST;

/* The defaults shown by gst-inspect have to match what a new element uses. */
GST_START_TEST(test_documented_defaults_match) {
  guint n_props;
  GParamSpec **props =
      g_object_class_list_properties(G_OBJECT_GET_CLASS(element), &n_props);

  for (guint i = 0; i < n_props; i++) {
    GValue value = G_VALUE_INIT;

    if (props[i]->owner_type != G_OBJECT_TYPE(element) ||
        !(props[i]->flags & G_PARAM_READABLE))
      continue;

    g_value_init(&value, props[i]->value_type);
    g_object_get_property(G_OBJECT(element), props[i]->name, &value);
    fail_unless(g_param_value_defaults(props[i], &value),
                "%s: actual and documented default differ", props[i]->name);
    g_value_unset(&value);
  }
  g_free(props);
}
GST_END_TEST;

/* Fading the previous frame is wasted, projectM draws over all of it */
GST_START_TEST(test_no_fade_by_default) {
  GEnumValue *value;
  gint shader;

  g_object_get(element, "shader", &shader, NULL);
  value = g_enum_get_value(
      g_type_class_peek(g_type_from_name("GstAudioVisualizerShader")), shader);
  fail_unless_equals_string(value->value_nick, "none");
}
GST_END_TEST;

GST_START_TEST(test_set_properties) {
  gchar *preset, *texture_dir, *mesh_size;
  gfloat beat_sensitivity, hard_cut_sensitivity, easter_egg;
  gdouble hard_cut_duration, soft_cut_duration, preset_duration;
  gboolean hard_cut_enabled, aspect_correction, preset_locked, enable_playlist,
      shuffle_presets;

  g_object_set(element, "preset", "/a", "texture-dir", "/b", "beat-sensitivity",
               2.0, "hard-cut-duration", 4.0, "hard-cut-enabled", TRUE,
               "hard-cut-sensitivity", 0.5, "soft-cut-duration", 5.0,
               "preset-duration", 6.0, "mesh-size", "64,36",
               "aspect-correction", FALSE, "easter-egg", 0.25, "preset-locked",
               TRUE, "enable-playlist", FALSE, "shuffle-presets", FALSE, NULL);
  /* Strings can be set more than once */
  g_object_set(element, "preset", "/c", "texture-dir", "/d", NULL);

  g_object_get(element, "preset", &preset, "texture-dir", &texture_dir,
               "beat-sensitivity", &beat_sensitivity, "hard-cut-duration",
               &hard_cut_duration, "hard-cut-enabled", &hard_cut_enabled,
               "hard-cut-sensitivity", &hard_cut_sensitivity,
               "soft-cut-duration", &soft_cut_duration, "preset-duration",
               &preset_duration, "mesh-size", &mesh_size, "aspect-correction",
               &aspect_correction, "easter-egg", &easter_egg, "preset-locked",
               &preset_locked, "enable-playlist", &enable_playlist,
               "shuffle-presets", &shuffle_presets, NULL);

  fail_unless_equals_string(preset, "/c");
  fail_unless_equals_string(texture_dir, "/d");
  fail_unless_equals_float(beat_sensitivity, 2.0);
  fail_unless_equals_float(hard_cut_duration, 4.0);
  fail_unless(hard_cut_enabled);
  fail_unless_equals_float(hard_cut_sensitivity, 0.5);
  fail_unless_equals_float(soft_cut_duration, 5.0);
  fail_unless_equals_float(preset_duration, 6.0);
  fail_unless_equals_string(mesh_size, "64,36");
  fail_if(aspect_correction);
  fail_unless_equals_float(easter_egg, 0.25);
  fail_unless(preset_locked);
  fail_if(enable_playlist);
  fail_if(shuffle_presets);

  g_free(preset);
  g_free(texture_dir);
  g_free(mesh_size);
}
GST_END_TEST;

static void check_pad_accepts(const gchar *pad_name, const gchar *caps_str) {
  GstPadTemplate *templ = gst_element_get_pad_template(element, pad_name);
  GstCaps *caps = gst_caps_from_string(caps_str);
  GstCaps *templ_caps;

  fail_unless(templ != NULL, "no %s pad template", pad_name);
  templ_caps = gst_pad_template_get_caps(templ);
  fail_unless(gst_caps_can_intersect(templ_caps, caps), "%s pad rejects %s",
              pad_name, caps_str);
  gst_caps_unref(templ_caps);
  gst_caps_unref(caps);
}

GST_START_TEST(test_pad_caps) {
  check_pad_accepts("sink", "audio/x-raw,format=" GST_AUDIO_NE(
                                S16) ",layout=interleaved,channels=2,"
                                     "rate=44100");
  check_pad_accepts("sink", "audio/x-raw,format=" GST_AUDIO_NE(
                                F32) ",layout=interleaved,channels=2,"
                                     "rate=44100");
  check_pad_accepts("src", "video/x-raw,format=ABGR,width=320,height=240,"
                           "framerate=30/1");
}
GST_END_TEST;

GST_START_TEST(test_projectm_version) {
  GstElementFactory *factory = gst_element_get_factory(element);
  GstPlugin *plugin =
      gst_plugin_feature_get_plugin(GST_PLUGIN_FEATURE(factory));
  const gchar *description = gst_element_factory_get_metadata(
      factory, GST_ELEMENT_METADATA_DESCRIPTION);

  fail_unless_equals_string(gst_plugin_get_description(plugin), description);
  fail_unless(strstr(description, "projectM " PROJECTM_VERSION ",") != NULL,
              "%s", description);
  gst_object_unref(plugin);
}
GST_END_TEST;

GST_START_TEST(test_plugin_version) {
  GstElementFactory *factory = gst_element_get_factory(element);
  GstPlugin *plugin =
      gst_plugin_feature_get_plugin(GST_PLUGIN_FEATURE(factory));

  fail_unless_equals_string(gst_plugin_get_version(plugin), PLUGIN_VERSION);
  gst_object_unref(plugin);
}
GST_END_TEST;

static Suite *element_suite(void) {
  Suite *s = suite_create("element");
  TCase *tc = tcase_create("general");

  suite_add_tcase(s, tc);
  tcase_add_checked_fixture(tc, setup, teardown);
  tcase_add_test(tc, test_defaults);
  tcase_add_test(tc, test_documented_defaults_match);
  tcase_add_test(tc, test_no_fade_by_default);
  tcase_add_test(tc, test_set_properties);
  tcase_add_test(tc, test_pad_caps);
  tcase_add_test(tc, test_projectm_version);
  tcase_add_test(tc, test_plugin_version);
  return s;
}

GST_CHECK_MAIN(element);
