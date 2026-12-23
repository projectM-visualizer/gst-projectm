/* Tests that run the element in a pipeline and look at the frames it renders.
 *
 * The fixtures cover at least 75% of the frame in red, which projectM's
 * built-in idle preset never comes close to. */

#include <glib/gstdio.h>
#include <gst/audio/audio.h>
#include <gst/check/gstcheck.h>
#include <gst/video/video.h>

#define WIDTH 64
#define HEIGHT 48
#define RED_PRESET FIXTURES_DIR "/solid-red.milk"
#define WAVE_PRESET FIXTURES_DIR "/../presets/200-wave.milk"

#define SOURCE "audiotestsrc wave=silence num-buffers=30 ! audioconvert ! "
#define SINK                                                                   \
  " ! video/x-raw,format=ABGR,width=64,height=48,framerate=30/1 ! "            \
  "fakesink sync=false signal-handoffs=true name="

typedef struct {
  guint frames;
  gdouble red; /* share of red pixels in the last frame */
  GstClockTime last_pts;
} Output;

static void on_frame(GstElement *sink, GstBuffer *buffer, GstPad *pad,
                     gpointer data) {
  Output *out = data;
  GstVideoInfo info;
  GstVideoFrame frame;
  GstCaps *caps = gst_pad_get_current_caps(pad);
  guint red = 0, transparent = 0;

  fail_unless(gst_video_info_from_caps(&info, caps));
  gst_caps_unref(caps);
  fail_unless_equals_int(GST_VIDEO_INFO_WIDTH(&info), WIDTH);
  fail_unless_equals_int(GST_VIDEO_INFO_HEIGHT(&info), HEIGHT);

  fail_unless(GST_BUFFER_PTS_IS_VALID(buffer));
  if (out->frames > 0)
    fail_unless(GST_BUFFER_PTS(buffer) > out->last_pts,
                "timestamps don't increase");
  out->last_pts = GST_BUFFER_PTS(buffer);

  fail_unless(gst_video_frame_map(&frame, &info, buffer, GST_MAP_READ));
  for (gint y = 0; y < HEIGHT; y++) {
    const guint8 *p = (const guint8 *)GST_VIDEO_FRAME_PLANE_DATA(&frame, 0) +
                      y * GST_VIDEO_FRAME_PLANE_STRIDE(&frame, 0);
    for (gint x = 0; x < WIDTH; x++, p += 4) {
      red += p[3] > 200 && p[2] < 50 && p[1] < 50;
      transparent += p[0] < 255;
    }
  }
  gst_video_frame_unmap(&frame);
  fail_unless_equals_int(transparent, 0);

  out->red = (gdouble)red / (WIDTH * HEIGHT);
  out->frames++;
}

static GstElement *create_pipeline(const gchar *description) {
  GError *error = NULL;
  GstElement *pipeline = gst_parse_launch(description, &error);

  fail_unless(error == NULL, "%s", error ? error->message : "");
  return pipeline;
}

static void connect_output(GstElement *pipeline, const gchar *sink_name,
                           Output *out) {
  GstElement *sink = gst_bin_get_by_name(GST_BIN(pipeline), sink_name);

  memset(out, 0, sizeof(*out));
  g_signal_connect(sink, "handoff", G_CALLBACK(on_frame), out);
  gst_object_unref(sink);
}

static void play_until_eos(GstElement *pipeline) {
  GstBus *bus = gst_element_get_bus(pipeline);
  GstMessage *msg;

  gst_element_set_state(pipeline, GST_STATE_PLAYING);
  msg = gst_bus_timed_pop_filtered(bus, 30 * GST_SECOND,
                                   GST_MESSAGE_EOS | GST_MESSAGE_ERROR);
  fail_unless(msg != NULL, "pipeline did not finish");
  if (GST_MESSAGE_TYPE(msg) == GST_MESSAGE_ERROR) {
    GError *error;
    gchar *debug;
    gst_message_parse_error(msg, &error, &debug);
    fail("pipeline error: %s (%s)", error->message, debug);
  }
  gst_message_unref(msg);
  gst_object_unref(bus);
  gst_element_set_state(pipeline, GST_STATE_NULL);
}

static Output render(const gchar *properties) {
  gchar *description =
      g_strdup_printf(SOURCE "projectm %s" SINK "out", properties);
  GstElement *pipeline = create_pipeline(description);
  Output out;

  connect_output(pipeline, "out", &out);
  play_until_eos(pipeline);
  gst_object_unref(pipeline);
  g_free(description);

  fail_unless(out.frames > 0, "no frames rendered");
  return out;
}

GST_START_TEST(test_idle_preset) { fail_unless(render("").red < 0.1); }
GST_END_TEST;

static const gchar *red_properties[] = {
    "preset=" RED_PRESET,
    "preset=" RED_PRESET " enable-playlist=false",
    "preset=" RED_PRESET " preset-locked=true",
    "preset=" FIXTURES_DIR,
    "preset=" FIXTURES_DIR " preset-locked=true",
    "preset=" FIXTURES_DIR " preset-duration=10",
    "preset=" FIXTURES_DIR " shuffle-presets=false",
};

GST_START_TEST(test_preset_is_loaded) {
  /* Shuffling used to miss the preset in some runs only */
  for (gint i = 0; i < 3; i++) {
    gdouble red = render(red_properties[__i__]).red;
    fail_unless(red > 0.5, "%s: only %.0f%% red", red_properties[__i__],
                red * 100);
  }
}
GST_END_TEST;

/* The output has to be the finished image, not an intermediate one */
GST_START_TEST(test_composite_shader) {
  gdouble red = render("preset=" FIXTURES_DIR "/shader/composite-red.milk").red;
  fail_unless(red > 0.99, "only %.0f%% red", red * 100);
}
GST_END_TEST;

/* Without shuffling, directories play in alphabetical order */
GST_START_TEST(test_directory_order) {
  gchar *dir = g_dir_make_tmp("projectm-XXXXXX", NULL);
  gchar *preset, *properties;

  g_file_get_contents(RED_PRESET, &preset, NULL, NULL);
  /* Create the first one last, in case the filesystem keeps the order */
  for (gint i = 20; i >= 0; i--) {
    gchar *path = g_strdup_printf("%s/%02d.milk", dir, i);
    fail_unless(
        g_file_set_contents(path, i == 0 ? preset : "[preset00]\n", -1, NULL));
    g_free(path);
  }

  properties = g_strdup_printf("preset=%s shuffle-presets=false", dir);
  gdouble red = render(properties).red;

  for (gint i = 0; i <= 20; i++) {
    gchar *path = g_strdup_printf("%s/%02d.milk", dir, i);
    g_remove(path);
    g_free(path);
  }
  g_rmdir(dir);
  g_free(properties);
  g_free(preset);
  g_free(dir);

  fail_unless(red > 0.5, "the first preset was not played first");
}
GST_END_TEST;

/* Not supported, but must not crash */
GST_START_TEST(test_directory_without_playlist) {
  fail_unless(render("preset=" FIXTURES_DIR " enable-playlist=false").red <
              0.1);
}
GST_END_TEST;

GST_START_TEST(test_missing_preset) {
  render("preset=" FIXTURES_DIR "/does-not-exist");
}
GST_END_TEST;

GST_START_TEST(test_two_elements) {
  GstElement *pipeline =
      create_pipeline(SOURCE "projectm preset=" RED_PRESET SINK "a " SOURCE
                             "projectm preset=" RED_PRESET SINK "b");
  Output a, b;

  connect_output(pipeline, "a", &a);
  connect_output(pipeline, "b", &b);
  play_until_eos(pipeline);
  gst_object_unref(pipeline);

  fail_unless(a.frames > 0 && b.frames > 0);
  fail_unless(a.red > 0.5 && b.red > 0.5);
}
GST_END_TEST;

GST_START_TEST(test_restart) {
  GstElement *pipeline =
      create_pipeline(SOURCE "projectm preset=" RED_PRESET SINK "out");
  Output out;

  connect_output(pipeline, "out", &out);
  for (gint i = 0; i < 2; i++) {
    memset(&out, 0, sizeof(out));
    play_until_eos(pipeline);
    fail_unless(out.frames > 0, "no frames in run %d", i + 1);
    fail_unless(out.red > 0.5, "preset not shown in run %d", i + 1);
  }
  gst_object_unref(pipeline);
}
GST_END_TEST;

static void grab_frame(GstElement *sink, GstBuffer *buffer, GstPad *pad,
                       gpointer data) {
  GstBuffer **last = data;
  gst_buffer_replace(last, buffer);
}

static GstBuffer *last_frame(const gchar *wave, const gchar *format) {
  gchar *description = g_strdup_printf(
      "audiotestsrc wave=%s num-buffers=30 ! audioconvert ! "
      "audio/x-raw,format=%s ! projectm preset=" WAVE_PRESET SINK "out",
      wave, format);
  GstElement *pipeline = create_pipeline(description);
  GstElement *sink = gst_bin_get_by_name(GST_BIN(pipeline), "out");
  GstBuffer *last = NULL;

  g_signal_connect(sink, "handoff", G_CALLBACK(grab_frame), &last);
  play_until_eos(pipeline);
  gst_object_unref(sink);
  gst_object_unref(pipeline);
  g_free(description);

  fail_unless(last != NULL, "no frames rendered");
  return last;
}

static const gchar *audio_formats[] = {GST_AUDIO_NE(F32), GST_AUDIO_NE(S16)};

/* The preset draws the waveform, a flat line for silence */
GST_START_TEST(test_audio_reaches_preset) {
  GstBuffer *silent = last_frame("silence", audio_formats[__i__]);
  GstBuffer *loud = last_frame("sine", audio_formats[__i__]);
  GstMapInfo a, b;
  guint different = 0;

  gst_buffer_map(silent, &a, GST_MAP_READ);
  gst_buffer_map(loud, &b, GST_MAP_READ);
  fail_unless_equals_int(a.size, b.size);
  for (gsize i = 0; i < a.size; i += 4)
    different += ABS(a.data[i + 3] - b.data[i + 3]) > 50;
  gst_buffer_unmap(silent, &a);
  gst_buffer_unmap(loud, &b);
  gst_buffer_unref(silent);
  gst_buffer_unref(loud);

  fail_unless(different > 100, "only %u pixels react to %s audio", different,
              audio_formats[__i__]);
}
GST_END_TEST;

static void change_size(GstElement *sink, GstBuffer *buffer, GstPad *pad,
                        gpointer data) {
  GstElement *filter = data;
  GstCaps *caps = gst_pad_get_current_caps(pad);
  GstVideoInfo info;
  GstVideoFrame frame;
  guint red = 0;

  fail_unless(gst_video_info_from_caps(&info, caps));
  gst_caps_unref(caps);
  fail_unless(gst_video_frame_map(&frame, &info, buffer, GST_MAP_READ));
  for (gint y = 0; y < info.height; y++) {
    const guint8 *p = (const guint8 *)GST_VIDEO_FRAME_PLANE_DATA(&frame, 0) +
                      y * GST_VIDEO_FRAME_PLANE_STRIDE(&frame, 0);
    for (gint x = 0; x < info.width; x++, p += 4)
      red += p[3] > 200 && p[2] < 50 && p[1] < 50;
  }
  gst_video_frame_unmap(&frame);
  fail_unless(red > info.width * info.height / 2, "%dx%d: only %u px red",
              info.width, info.height, red);

  /* Alternate between a larger and a smaller size */
  caps =
      gst_caps_from_string(info.width == 64 ? "video/x-raw,width=320,height=240"
                                            : "video/x-raw,width=64,height=48");
  g_object_set(filter, "caps", caps, NULL);
  gst_caps_unref(caps);
}

GST_START_TEST(test_resize) {
  GstElement *pipeline = create_pipeline(
      SOURCE "projectm preset=" RED_PRESET
             " ! capsfilter name=filter caps=video/x-raw,width=64,height=48 ! "
             "fakesink name=out sync=false signal-handoffs=true");
  GstElement *sink = gst_bin_get_by_name(GST_BIN(pipeline), "out");
  GstElement *filter = gst_bin_get_by_name(GST_BIN(pipeline), "filter");

  g_signal_connect(sink, "handoff", G_CALLBACK(change_size), filter);
  play_until_eos(pipeline);
  gst_object_unref(filter);
  gst_object_unref(sink);
  gst_object_unref(pipeline);
}
GST_END_TEST;

static const struct {
  gint fps_n, fps_d;
  gint buffer_samples;
} frame_rates[] = {{24, 1, 1024},      {30, 1, 1024}, {30, 1, 4410},
                   {60, 1, 1024},      {60, 1, 100},  {30000, 1001, 1024},
                   {60000, 1001, 4410}};

typedef struct {
  gint fps_n, fps_d;
  guint frames;
} FrameClock;

static void check_timestamp(GstElement *sink, GstBuffer *buffer, GstPad *pad,
                            gpointer data) {
  FrameClock *clock = data;
  GstClockTime expected = gst_util_uint64_scale(
      clock->frames, GST_SECOND * clock->fps_d, clock->fps_n);
  GstClockTimeDiff diff = GST_CLOCK_DIFF(expected, GST_BUFFER_PTS(buffer));

  /* Frames start on a whole audio sample */
  fail_unless(ABS(diff) <= GST_SECOND / 44100 + 1,
              "frame %u is off by %" G_GINT64_FORMAT " ns", clock->frames,
              diff);
  clock->frames++;
}

/* The frame rate must not depend on the size of the audio buffers, and the
 * video has to be as long as the audio. */
GST_START_TEST(test_frame_rate) {
  const gint buffer_samples = frame_rates[__i__].buffer_samples;
  const gint buffers = 2 * 44100 / buffer_samples;
  FrameClock clock = {frame_rates[__i__].fps_n, frame_rates[__i__].fps_d, 0};
  gchar *description = g_strdup_printf(
      "audiotestsrc wave=silence samplesperbuffer=%d num-buffers=%d ! "
      "audio/x-raw,rate=44100 ! audioconvert ! projectm ! "
      "video/x-raw,width=64,height=48,framerate=%d/%d ! "
      "fakesink name=out sync=false signal-handoffs=true",
      buffer_samples, buffers, clock.fps_n, clock.fps_d);
  GstElement *pipeline = create_pipeline(description);
  GstElement *sink = gst_bin_get_by_name(GST_BIN(pipeline), "out");

  g_signal_connect(sink, "handoff", G_CALLBACK(check_timestamp), &clock);
  gst_object_unref(sink);
  play_until_eos(pipeline);
  gst_object_unref(pipeline);
  g_free(description);

  fail_unless_equals_int(
      clock.frames,
      gst_util_uint64_scale_ceil((guint64)buffer_samples * buffers, clock.fps_n,
                                 (guint64)44100 * clock.fps_d));
}
GST_END_TEST;

static Suite *render_suite(void) {
  Suite *s = suite_create("render");
  TCase *tc = tcase_create("general");

  suite_add_tcase(s, tc);
  tcase_add_test(tc, test_idle_preset);
  tcase_add_loop_test(tc, test_preset_is_loaded, 0,
                      G_N_ELEMENTS(red_properties));
  tcase_add_test(tc, test_composite_shader);
  tcase_add_test(tc, test_directory_order);
  tcase_add_test(tc, test_directory_without_playlist);
  tcase_add_test(tc, test_missing_preset);
  tcase_add_test(tc, test_two_elements);
  tcase_add_test(tc, test_restart);
  tcase_add_test(tc, test_resize);
  tcase_add_loop_test(tc, test_audio_reaches_preset, 0,
                      G_N_ELEMENTS(audio_formats));
  tcase_add_loop_test(tc, test_frame_rate, 0, G_N_ELEMENTS(frame_rates));
  return s;
}

GST_CHECK_MAIN(render);
