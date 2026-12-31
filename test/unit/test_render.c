/* Tests that run the element in a pipeline and look at the frames it renders.
 *
 * The fixtures cover at least 75% of the frame in red, which projectM's
 * built-in idle preset never comes close to. */

#include <glib/gstdio.h>
#include <gst/audio/audio.h>
#include <gst/check/gstcheck.h>
#include <gst/check/gstharness.h>
#include <gst/gl/gl.h>
#include <gst/video/video.h>
#include <math.h>

#define WIDTH 64
#define HEIGHT 48
#define RED_PRESET FIXTURES_DIR "/solid-red.milk"
#define WAVE_PRESET FIXTURES_DIR "/../presets/200-wave.milk"

#define BASS_PRESET FIXTURES_DIR "/../presets/bass-red.milk"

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

static gboolean frame_is_red(GstBuffer *frame) {
  GstMapInfo map;
  gboolean red;

  fail_unless(frame != NULL, "no frames rendered");
  gst_buffer_map(frame, &map, GST_MAP_READ);
  red = map.data[(HEIGHT / 2 * WIDTH + WIDTH / 8) * 4 + 3] > 128;
  gst_buffer_unmap(frame, &map);
  return red;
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

static void grab_frame(GstElement *sink, GstBuffer *buffer, GstPad *pad,
                       gpointer data);

GST_START_TEST(test_orientation) {
  GstElement *pipeline =
      create_pipeline(SOURCE "projectm preset=" FIXTURES_DIR
                             "/../presets/top-red.milk" SINK "out");
  GstElement *sink = gst_bin_get_by_name(GST_BIN(pipeline), "out");
  GstBuffer *last = NULL;
  GstMapInfo map;

  g_signal_connect(sink, "handoff", G_CALLBACK(grab_frame), &last);
  play_until_eos(pipeline);
  gst_object_unref(sink);
  gst_object_unref(pipeline);

  fail_unless(last != NULL, "no frames rendered");
  gst_buffer_map(last, &map, GST_MAP_READ);
  for (gint y = 0; y < HEIGHT; y++) {
    const guint8 red = map.data[(y * WIDTH + WIDTH / 2) * 4 + 3];
    if (y < HEIGHT / 4 - 1)
      fail_unless(red > 200, "row %d from the top is not red", y);
    else if (y > HEIGHT / 4 + 1)
      fail_unless(red < 50, "row %d from the top is red", y);
  }
  gst_buffer_unmap(last, &map);
  gst_buffer_unref(last);
}
GST_END_TEST;

/* Renders without a copy in system memory and downloads the last frame */
static GstBuffer *render_gl_memory(const gchar *preset, const gchar *format) {
  gchar *description = g_strdup_printf(
      SOURCE "projectm preset=%s ! "
             "video/x-raw(memory:GLMemory),format=%s,width=64,height=48,"
             "framerate=30/1 ! gldownload ! video/x-raw,format=%s ! "
             "fakesink sync=false signal-handoffs=true name=out",
      preset, format, format);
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

/* Bytes of a red frame. Small frames are BT.601 in NV12. */
static const struct {
  const gchar *format;
  gsize size;
  gint planes;
  guint8 first[4], second[2];
} gl_formats[] = {
    {"RGBA", WIDTH * HEIGHT * 4, 1, {255, 0, 0, 255}, {0}},
    {"NV12", WIDTH * HEIGHT * 3 / 2, 2, {81, 81, 81, 81}, {90, 240}},
};

GST_START_TEST(test_gl_memory) {
  const gchar *format = gl_formats[__i__].format;
  const gint row = WIDTH * (gl_formats[__i__].planes == 1 ? 4 : 1);
  GstElementFactory *factory = gst_element_factory_find("gldownload");
  GstBuffer *frame;
  GstMapInfo map;

  if (!factory) {
    g_print("Skipping %s, gldownload isn't installed\n", format);
    return;
  }
  gst_object_unref(factory);

  frame = render_gl_memory(FIXTURES_DIR "/shader/composite-red.milk", format);
  gst_buffer_map(frame, &map, GST_MAP_READ);
  fail_unless_equals_int(map.size, gl_formats[__i__].size);
  for (gsize i = 0; i < map.size; i++) {
    const guint8 expected = i < (gsize)row * HEIGHT
                                ? gl_formats[__i__].first[i % 4]
                                : gl_formats[__i__].second[i % 2];
    fail_unless(ABS(map.data[i] - expected) <= 1, "%s: byte %d is %d, not %d",
                format, (gint)i, map.data[i], expected);
  }
  gst_buffer_unmap(frame, &map);
  gst_buffer_unref(frame);

  /* The top quarter is red, the rest is black */
  frame = render_gl_memory(FIXTURES_DIR "/../presets/top-red.milk", format);
  gst_buffer_map(frame, &map, GST_MAP_READ);
  fail_unless(map.data[row * 2 + row / 2] > 60, "%s is upside down", format);
  fail_unless(map.data[row * (HEIGHT - 3) + row / 2] < 30, "%s is upside down",
              format);
  if (gl_formats[__i__].planes == 2) {
    const guint8 *color = map.data + row * HEIGHT;
    fail_unless(color[row * 2 + 1] > 200, "color is upside down");
    fail_unless(color[row * (HEIGHT / 2 - 3) + 1] < 140,
                "color is upside down");
  }
  gst_buffer_unmap(frame, &map);
  gst_buffer_unref(frame);
}
GST_END_TEST;

/* Answers for an element whose OpenGL context shares nothing with others */
static GstPadProbeReturn offer_foreign_pool(GstPad *pad, GstPadProbeInfo *info,
                                            gpointer data) {
  GstQuery *query = GST_PAD_PROBE_INFO_QUERY(info);

  if (GST_QUERY_TYPE(query) != GST_QUERY_ALLOCATION)
    return GST_PAD_PROBE_OK;
  gst_query_add_allocation_pool(query, data, WIDTH * HEIGHT * 4, 0, 0);
  return GST_PAD_PROBE_HANDLED;
}

/* Would show other textures, usually black ones, so it has to be an error */
GST_START_TEST(test_gl_memory_not_shared) {
  GstGLDisplay *display = gst_gl_display_new();
  GstGLContext *context = gst_gl_context_new(display);
  GstElement *pipeline = create_pipeline(
      SOURCE "projectm ! video/x-raw(memory:GLMemory),format=RGBA,width=64,"
             "height=48,framerate=30/1 ! fakesink sync=false name=out");
  GstElement *sink = gst_bin_get_by_name(GST_BIN(pipeline), "out");
  GstPad *pad = gst_element_get_static_pad(sink, "sink");
  GstBus *bus = gst_element_get_bus(pipeline);
  GstBufferPool *pool;
  GstMessage *msg;
  GError *error = NULL;

  fail_unless(gst_gl_context_create(context, NULL, &error), "%s",
              error ? error->message : "");
  pool = gst_gl_buffer_pool_new(context);
  gst_pad_add_probe(pad, GST_PAD_PROBE_TYPE_QUERY_DOWNSTREAM,
                    offer_foreign_pool, pool, NULL);

  gst_element_set_state(pipeline, GST_STATE_PLAYING);
  msg = gst_bus_timed_pop_filtered(bus, 30 * GST_SECOND,
                                   GST_MESSAGE_EOS | GST_MESSAGE_ERROR);
  fail_unless(msg != NULL, "pipeline did not finish");
  fail_unless_equals_int(GST_MESSAGE_TYPE(msg), GST_MESSAGE_ERROR);
  gst_message_parse_error(msg, &error, NULL);
  fail_unless(strstr(error->message, "can't share textures") != NULL, "%s",
              error->message);

  g_error_free(error);
  gst_message_unref(msg);
  gst_element_set_state(pipeline, GST_STATE_NULL);
  gst_object_unref(bus);
  gst_object_unref(pad);
  gst_object_unref(sink);
  gst_object_unref(pipeline);
  gst_object_unref(pool);
  gst_object_unref(context);
  gst_object_unref(display);
}
GST_END_TEST;

typedef struct {
  GstDebugLevel level;
  const gchar *text;
  gint count;
} PoolLog;

static void find_pool_log(GstDebugCategory *category, GstDebugLevel level,
                          const gchar *file, const gchar *function, gint line,
                          GObject *object, GstDebugMessage *debug_message,
                          gpointer data) {
  PoolLog *log = data;

  if (level == log->level &&
      g_str_equal(gst_debug_category_get_name(category),
                  "glbaseaudiovisualizer") &&
      strstr(gst_debug_message_get(debug_message), log->text))
    g_atomic_int_inc(&log->count);
}

static void watch_pool_log(PoolLog *log) {
  gst_debug_set_threshold_for_name("glbaseaudiovisualizer", GST_LEVEL_INFO);
  gst_debug_add_log_function(find_pool_log, log, NULL);
}

static gint pool_log_count(PoolLog *log) {
  gst_debug_remove_log_function(find_pool_log);
  return g_atomic_int_get(&log->count);
}

typedef struct {
  gboolean other_context;
  GstBufferPool *pool;
  guint from_pool, from_others, broken;
} OfferedPool;

static GstPadProbeReturn offer_pool(GstPad *pad, GstPadProbeInfo *info,
                                    gpointer data) {
  OfferedPool *offered = data;
  GstQuery *query = GST_PAD_PROBE_INFO_QUERY(info);

  if (GST_QUERY_TYPE(query) != GST_QUERY_ALLOCATION || !offered->pool)
    return GST_PAD_PROBE_OK;
  gst_query_add_allocation_pool(query, offered->pool, WIDTH * HEIGHT * 4, 0, 0);
  return GST_PAD_PROBE_HANDLED;
}

/* Offers a pool from the second frame on, the first one has the context */
static void count_pool_frames(GstElement *sink, GstBuffer *buffer, GstPad *pad,
                              gpointer data) {
  OfferedPool *offered = data;
  GstMapInfo map;

  fail_unless(gst_is_gl_memory(gst_buffer_peek_memory(buffer, 0)));
  if (!offered->pool) {
    GstGLContext *context =
        GST_GL_BASE_MEMORY_CAST(gst_buffer_peek_memory(buffer, 0))->context;

    if (offered->other_context) {
      GstGLContext *other = gst_gl_context_new(context->display);
      GError *error = NULL;

      fail_unless(gst_gl_context_create(other, context, &error), "%s",
                  error ? error->message : "");
      offered->pool = gst_gl_buffer_pool_new(other);
      gst_object_unref(other);
    } else {
      offered->pool = gst_gl_buffer_pool_new(context);
    }
    gst_pad_push_event(pad, gst_event_new_reconfigure());
    return;
  }
  if (buffer->pool == offered->pool)
    offered->from_pool++;
  else
    offered->from_others++;
  gst_buffer_map(buffer, &map, GST_MAP_READ);
  if (map.data[(HEIGHT / 2 * WIDTH + WIDTH / 8) * 4] <= 128)
    offered->broken++;
  gst_buffer_unmap(buffer, &map);
}

/* As in the element: gldownload offers pools of DMABufs since 1.26 */
static gboolean downstream_pools_are_used(void) {
  guint major, minor, micro, nano;

  gst_version(&major, &minor, &micro, &nano);
  return major > 1 || (major == 1 && minor >= 26);
}

/* gldownload offers a pool whose textures are DMABufs. A pool with another
 * context that shares textures isn't used, its textures would have to be
 * created there. Before GStreamer 1.26 no pool from downstream is used. */
GST_START_TEST(test_gl_memory_pool_from_downstream) {
  GstElement *pipeline = create_pipeline(
      SOURCE "projectm preset=" RED_PRESET " ! "
             "video/x-raw(memory:GLMemory),format=RGBA,width=64,height=48,"
             "framerate=30/1 ! fakesink sync=false signal-handoffs=true "
             "name=out");
  GstElement *sink = gst_bin_get_by_name(GST_BIN(pipeline), "out");
  GstPad *pad = gst_element_get_static_pad(sink, "sink");
  OfferedPool offered = {.other_context = __i__};
  PoolLog log = {.level = GST_LEVEL_INFO, .text = "is not"};

  gst_pad_add_probe(pad, GST_PAD_PROBE_TYPE_QUERY_DOWNSTREAM, offer_pool,
                    &offered, NULL);
  g_signal_connect(sink, "handoff", G_CALLBACK(count_pool_frames), &offered);
  watch_pool_log(&log);
  play_until_eos(pipeline);
  /* Says why if it is because of the context */
  fail_unless_equals_int(pool_log_count(&log) > 0,
                         offered.other_context && downstream_pools_are_used());

  fail_unless(offered.from_pool + offered.from_others > 10, "only %u frames",
              offered.from_pool + offered.from_others);
  fail_unless_equals_int(offered.broken, 0);
  fail_unless_equals_int(offered.other_context || !downstream_pools_are_used()
                             ? offered.from_pool
                             : offered.from_others,
                         0);

  gst_object_unref(pad);
  gst_object_unref(sink);
  gst_object_unref(pipeline);
  gst_clear_object(&offered.pool);
}
GST_END_TEST;

typedef struct {
  GstElement *filter;
  GstBufferPool *pool;
  guint frames, wrong_size;
} ReusedPool;

static GstPadProbeReturn offer_pool_again(GstPad *pad, GstPadProbeInfo *info,
                                          gpointer data) {
  ReusedPool *reused = data;
  GstQuery *query = GST_PAD_PROBE_INFO_QUERY(info);

  if (GST_QUERY_TYPE(query) != GST_QUERY_ALLOCATION || !reused->pool)
    return GST_PAD_PROBE_OK;
  gst_query_add_allocation_pool(query, reused->pool, 0, 0, 0);
  return GST_PAD_PROBE_HANDLED;
}

static void change_size_of_pool(GstElement *sink, GstBuffer *buffer,
                                GstPad *pad, gpointer data) {
  ReusedPool *reused = data;
  GstMemory *memory = gst_buffer_peek_memory(buffer, 0);
  GstCaps *caps = gst_pad_get_current_caps(pad);
  GstVideoInfo info;

  fail_unless(gst_is_gl_memory(memory));
  fail_unless(gst_video_info_from_caps(&info, caps));
  gst_caps_unref(caps);
  if (!reused->pool) {
    reused->pool =
        gst_gl_buffer_pool_new(GST_GL_BASE_MEMORY_CAST(memory)->context);
    gst_pad_push_event(pad, gst_event_new_reconfigure());
    return;
  }
  reused->frames++;
  if (gst_gl_memory_get_texture_width((GstGLMemory *)memory) != info.width ||
      gst_gl_memory_get_texture_height((GstGLMemory *)memory) != info.height)
    reused->wrong_size++;
  if (reused->frames == 5) {
    caps = gst_caps_from_string(
        "video/x-raw(memory:GLMemory),format=RGBA,width=320,height=240");
    g_object_set(reused->filter, "caps", caps, NULL);
    gst_caps_unref(caps);
  }
}

/* An element can offer the pool that it offered before. It is in use then and
 * keeps the size that it has. */
GST_START_TEST(test_gl_memory_pool_of_other_size) {
  GstElement *pipeline = create_pipeline(
      SOURCE "projectm preset=" RED_PRESET " ! capsfilter name=filter caps="
             "video/x-raw(memory:GLMemory),format=RGBA,width=64,height=48 ! "
             "fakesink sync=false signal-handoffs=true name=out");
  GstElement *sink = gst_bin_get_by_name(GST_BIN(pipeline), "out");
  GstPad *pad = gst_element_get_static_pad(sink, "sink");
  ReusedPool reused = {.filter =
                           gst_bin_get_by_name(GST_BIN(pipeline), "filter")};

  gst_pad_add_probe(pad, GST_PAD_PROBE_TYPE_QUERY_DOWNSTREAM, offer_pool_again,
                    &reused, NULL);
  PoolLog log = {.level = GST_LEVEL_INFO, .text = "can't be configured"};

  g_signal_connect(sink, "handoff", G_CALLBACK(change_size_of_pool), &reused);
  watch_pool_log(&log);
  play_until_eos(pipeline);
  fail_unless_equals_int(pool_log_count(&log) > 0, downstream_pools_are_used());

  fail_unless(reused.frames > 10, "only %u frames", reused.frames);
  fail_unless_equals_int(reused.wrong_size, 0);

  gst_object_unref(pad);
  gst_object_unref(sink);
  gst_object_unref(reused.filter);
  gst_object_unref(pipeline);
  gst_clear_object(&reused.pool);
}
GST_END_TEST;

typedef GstGLBufferPool FailingPool;
typedef GstGLBufferPoolClass FailingPoolClass;
GType failing_pool_get_type(void);
G_DEFINE_TYPE(FailingPool, failing_pool, GST_TYPE_GL_BUFFER_POOL)

static GstFlowReturn failing_pool_acquire(GstBufferPool *pool,
                                          GstBuffer **buffer,
                                          GstBufferPoolAcquireParams *params) {
  return GST_FLOW_ERROR;
}

static void failing_pool_class_init(FailingPoolClass *klass) {
  GST_BUFFER_POOL_CLASS(klass)->acquire_buffer = failing_pool_acquire;
}

static void failing_pool_init(FailingPool *pool) {}

static void offer_failing_pool(GstElement *sink, GstBuffer *buffer, GstPad *pad,
                               gpointer data) {
  OfferedPool *offered = data;

  if (!offered->pool) {
    GstGLContext *context =
        GST_GL_BASE_MEMORY_CAST(gst_buffer_peek_memory(buffer, 0))->context;

    offered->pool = g_object_new(failing_pool_get_type(), NULL);
    gst_object_ref_sink(offered->pool);
    GST_GL_BUFFER_POOL(offered->pool)->context = gst_object_ref(context);
    gst_pad_push_event(pad, gst_event_new_reconfigure());
  }
}

/* A pool from downstream can fail in ways that our own doesn't, the pool of
 * gldownload when it can't import a DMABuf. The element has to say so. */
GST_START_TEST(test_gl_memory_pool_without_buffers) {
  GstElement *pipeline = create_pipeline(
      SOURCE "projectm name=visualizer preset=" RED_PRESET " ! "
             "video/x-raw(memory:GLMemory),format=RGBA,width=64,height=48,"
             "framerate=30/1 ! fakesink sync=false signal-handoffs=true "
             "name=out");
  GstElement *sink = gst_bin_get_by_name(GST_BIN(pipeline), "out");
  GstPad *pad = gst_element_get_static_pad(sink, "sink");
  OfferedPool offered = {0};
  GstBus *bus = gst_element_get_bus(pipeline);
  GstMessage *msg;
  guint errors = 0;

  gst_pad_add_probe(pad, GST_PAD_PROBE_TYPE_QUERY_DOWNSTREAM, offer_pool,
                    &offered, NULL);
  g_signal_connect(sink, "handoff", G_CALLBACK(offer_failing_pool), &offered);
  gst_element_set_state(pipeline, GST_STATE_PLAYING);
  msg = gst_bus_timed_pop_filtered(bus, 30 * GST_SECOND,
                                   GST_MESSAGE_EOS | GST_MESSAGE_ERROR);
  fail_unless(msg != NULL, "pipeline did not finish");
  /* The source sends EOS after the error, which must not post it again */
  while (msg && GST_MESSAGE_TYPE(msg) == GST_MESSAGE_ERROR) {
    if (g_str_equal(GST_OBJECT_NAME(GST_MESSAGE_SRC(msg)), "visualizer")) {
      GError *error = NULL;

      gst_message_parse_error(msg, &error, NULL);
      fail_unless(
          strstr(error->message, "Failed to get a buffer from the pool"), "%s",
          error->message);
      g_error_free(error);
      errors++;
    }
    gst_message_unref(msg);
    msg = gst_bus_timed_pop_filtered(bus, GST_SECOND / 2, GST_MESSAGE_ERROR);
  }
  gst_clear_message(&msg);
  gst_element_set_state(pipeline, GST_STATE_NULL);
  /* Before GStreamer 1.26 the pool isn't used */
  fail_unless_equals_int(errors, downstream_pools_are_used() ? 1 : 0);

  gst_object_unref(bus);
  gst_object_unref(pad);
  gst_object_unref(sink);
  gst_object_unref(pipeline);
  gst_clear_object(&offered.pool);
}
GST_END_TEST;

/* Says once that a frame was 200 ms late */
static void report_late(GstElement *sink, GstBuffer *buffer, GstPad *pad,
                        gpointer data) {
  guint *frames = data;

  if (++*frames == 5)
    gst_pad_push_event(pad, gst_event_new_qos(GST_QOS_TYPE_UNDERFLOW, 0.5,
                                              200 * GST_MSECOND,
                                              GST_BUFFER_PTS(buffer)));
}

/* Late frames are skipped in the same way in both kinds of memory */
GST_START_TEST(test_late_frames) {
  static const gchar *const caps[] = {
      "video/x-raw,format=ABGR",
      "video/x-raw(memory:GLMemory),format=RGBA",
  };
  guint frames[2] = {0};

  for (guint i = 0; i < 2; i++) {
    gchar *description = g_strdup_printf(
        "audiotestsrc wave=silence num-buffers=60 ! audioconvert ! projectm ! "
        "%s,width=64,height=48,framerate=30/1 ! "
        "fakesink sync=false qos=false signal-handoffs=true name=out",
        caps[i]);
    GstElement *pipeline = create_pipeline(description);
    GstElement *sink = gst_bin_get_by_name(GST_BIN(pipeline), "out");

    g_signal_connect(sink, "handoff", G_CALLBACK(report_late), &frames[i]);
    play_until_eos(pipeline);
    gst_object_unref(sink);
    gst_object_unref(pipeline);
    g_free(description);
  }
  /* 60 buffers of 1024 samples would be about 42 frames */
  fail_unless(frames[0] < 40, "no frames were skipped");
  fail_unless_equals_int(frames[0], frames[1]);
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

typedef struct {
  gboolean red;
  guint count;
  guint frames;          /* since the last switch */
  guint late;            /* for all presets together */
  guint expected;        /* frames per preset */
  GstClockTime last_pts; /* of the first frame after the last switch */
} Switches;

/* With OpenGL ES, some of projectM's transitions start with the new preset
 * instead of the old one. The preset before it is a frame short then, and the
 * new one a frame long. */
#ifdef PROJECTM_GLES
#define EARLY_FRAMES 1
#else
#define EARLY_FRAMES 0
#endif

static void count_switches(GstElement *sink, GstBuffer *buffer, GstPad *pad,
                           gpointer data) {
  Switches *switches = data;
  const gboolean red = frame_is_red(buffer);

  if (red != switches->red) {
    if (switches->count > 1) /* the first preset starts a little later */
      switches->late +=
          MAX(switches->frames, switches->expected + EARLY_FRAMES) -
          (switches->expected + EARLY_FRAMES);
    switches->count++;
    switches->frames = 0;
    switches->last_pts = GST_BUFFER_PTS(buffer);
  }
  switches->frames++;
  switches->red = red;
}

typedef struct {
  guint count;
  guint last_index;
  GstClockTime first_timestamp;
  GstClockTime last_timestamp;
  gboolean named; /* all of them had the path of their preset */
} SwitchMessages;

static GstBusSyncReply on_switch_message(GstBus *bus, GstMessage *msg,
                                         gpointer data) {
  SwitchMessages *messages = data;
  const GstStructure *s = gst_message_get_structure(msg);
  const gchar *preset;
  gboolean hard_cut;

  if (GST_MESSAGE_TYPE(msg) != GST_MESSAGE_ELEMENT ||
      !gst_structure_has_name(s, "projectm-preset-switched"))
    return GST_BUS_PASS;

  preset = gst_structure_get_string(s, "preset");
  fail_unless(gst_structure_get_uint(s, "index", &messages->last_index));
  fail_unless(gst_structure_get_boolean(s, "hard-cut", &hard_cut));
  fail_unless(
      gst_structure_get_clock_time(s, "timestamp", &messages->last_timestamp));
  if (messages->count == 0)
    messages->first_timestamp = messages->last_timestamp;
  messages->named =
      (messages->count == 0 || messages->named) && preset != NULL &&
      g_str_has_suffix(preset, messages->last_index == 0 ? "a.milk" : "b.milk");
  messages->count++;
  return GST_BUS_PASS;
}

/* Alternates between a red and a black preset. Collects the messages about
 * that if asked to. */
static Switches switch_presets(guint frames_per_preset, guint audio_buffers,
                               SwitchMessages *messages) {
  gchar *dir = g_dir_make_tmp("projectm-XXXXXX", NULL);
  gchar *red_path = g_build_filename(dir, "a.milk", NULL);
  gchar *black_path = g_build_filename(dir, "b.milk", NULL);
  gchar *preset, *description, *color;
  Switches switches = {.expected = frames_per_preset};

  g_file_get_contents(RED_PRESET, &preset, NULL, NULL);
  fail_unless(g_file_set_contents(red_path, preset, -1, NULL));
  color = strstr(preset, "ib_r=1");
  fail_unless(color != NULL);
  color[strlen("ib_r=")] = '0';
  fail_unless(g_file_set_contents(black_path, preset, -1, NULL));
  description = g_strdup_printf(
      "audiotestsrc wave=silence num-buffers=%u ! "
      "audioconvert ! projectm preset=%s shuffle-presets=false "
      "preset-duration=%u.%u soft-cut-duration=0" SINK "out",
      audio_buffers, dir, frames_per_preset / 30, frames_per_preset % 30 / 3);
  GstElement *pipeline = create_pipeline(description);
  GstElement *sink = gst_bin_get_by_name(GST_BIN(pipeline), "out");

  g_signal_connect(sink, "handoff", G_CALLBACK(count_switches), &switches);
  if (messages) {
    GstBus *bus = gst_element_get_bus(pipeline);
    gst_bus_set_sync_handler(bus, on_switch_message, messages, NULL);
    gst_object_unref(bus);
  }
  play_until_eos(pipeline);
  gst_object_unref(sink);
  gst_object_unref(pipeline);

  g_remove(red_path);
  g_remove(black_path);
  g_rmdir(dir);
  g_free(description);
  g_free(preset);
  g_free(red_path);
  g_free(black_path);
  g_free(dir);

  return switches;
}

/* Presets switch without a transition, and keep switching */
GST_START_TEST(test_no_soft_cut) {
  /* In 4.6 seconds. The first one is from no frame to a red frame. */
  fail_unless_equals_int(switch_presets(30, 200, NULL).count, 5);
}
GST_END_TEST;

/* The application is told about each preset, and when it was switched to */
GST_START_TEST(test_preset_switched_message) {
  SwitchMessages messages = {0};
  Switches switches = switch_presets(30, 100, &messages); /* 2.3 seconds */

  fail_unless_equals_int(switches.count, 3);
  fail_unless_equals_int(messages.count, 3);
  fail_unless(messages.named, "a message had the wrong preset");
  fail_unless_equals_int(messages.last_index, 0);
  fail_if(GST_CLOCK_TIME_IS_VALID(messages.first_timestamp),
          "the first preset is loaded before any frame");
  /* The new preset shows up in the frame after the switch, at the latest */
  fail_unless(messages.last_timestamp <= switches.last_pts);
  fail_unless(switches.last_pts - messages.last_timestamp <= GST_SECOND / 30);
}
GST_END_TEST;

static GstBusSyncReply keep_preset_name(GstBus *bus, GstMessage *msg,
                                        gpointer data) {
  gchar **name = data;

  if (GST_MESSAGE_TYPE(msg) == GST_MESSAGE_ELEMENT &&
      gst_message_has_name(msg, "projectm-preset-switched") && !*name)
    *name = g_strdup(
        gst_structure_get_string(gst_message_get_structure(msg), "preset"));
  return GST_BUS_PASS;
}

/* File names don't have to be UTF-8, but GStreamer drops strings that aren't */
GST_START_TEST(test_preset_switched_message_not_utf8) {
  gchar *dir = g_dir_make_tmp("projectm-XXXXXX", NULL);
  gchar *path = g_build_filename(dir, "not\377utf8.milk", NULL);
  gchar *preset, *description, *name = NULL;

  g_file_get_contents(RED_PRESET, &preset, NULL, NULL);
  if (g_file_set_contents(path, preset, -1, NULL)) {
    description = g_strdup_printf(SOURCE "projectm preset=%s" SINK "out", dir);
    GstElement *pipeline = create_pipeline(description);
    GstBus *bus = gst_element_get_bus(pipeline);

    gst_bus_set_sync_handler(bus, keep_preset_name, &name, NULL);
    gst_object_unref(bus);
    play_until_eos(pipeline);
    gst_object_unref(pipeline);
    g_free(description);

    fail_unless(name != NULL, "the message had no preset");
    fail_unless(g_utf8_validate(name, -1, NULL));
    fail_unless(g_str_has_suffix(name, "utf8.milk"), "%s", name);
    g_remove(path);
  } else {
    g_printerr("Skipped, file names have to be UTF-8 here\n");
  }
  g_rmdir(dir);
  g_free(name);
  g_free(preset);
  g_free(path);
  g_free(dir);
}
GST_END_TEST;

/* Each preset starts counting when the last one ended, so being a frame late
 * adds up */
static const guint preset_frames[] = {30, 51}; /* 1.7 seconds is no multiple of
                                                  projectM's time steps */

GST_START_TEST(test_preset_duration) {
  Switches switches = switch_presets(preset_frames[__i__], 850, NULL);

  fail_unless(switches.count > 9, "only %u switches in 19 seconds",
              switches.count);
  fail_unless_equals_int(switches.late, 0);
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

static void set_audio_format(GstHarness *h, const gchar *format) {
  gchar *caps = g_strdup_printf("audio/x-raw,format=%s,rate=44100,channels=2,"
                                "channel-mask=(bitmask)3,layout=interleaved",
                                format);
  gst_harness_set_src_caps_str(h, caps);
  g_free(caps);
}

/* Pushes 1001 samples, a sine on the left channel and silence on the right.
 * With broken set, all samples are NaN. */
static void push_left(GstHarness *h, guint index, gboolean is_float,
                      gboolean broken) {
  const guint samples = 1001;
  GstBuffer *buffer =
      gst_buffer_new_allocate(NULL, samples * (is_float ? 8 : 4), NULL);
  GstMapInfo map;

  gst_buffer_map(buffer, &map, GST_MAP_WRITE);
  for (guint i = 0; i < samples; i++) {
    const gdouble value = broken ? NAN : 0.5 * sin(i * 0.02);
    if (is_float) {
      ((gfloat *)map.data)[2 * i] = value;
      ((gfloat *)map.data)[2 * i + 1] = broken ? NAN : 0;
    } else {
      ((gint16 *)map.data)[2 * i] = value * 32000;
      ((gint16 *)map.data)[2 * i + 1] = 0;
    }
  }
  gst_buffer_unmap(buffer, &map);
  GST_BUFFER_PTS(buffer) =
      gst_util_uint64_scale(index, samples * GST_SECOND, 44100);
  fail_unless_equals_int(gst_harness_push(h, buffer), GST_FLOW_OK);
}

static gboolean last_is_red(GstHarness *h) {
  GstBuffer *last = NULL, *buffer;
  GstMapInfo map;
  gboolean red;

  while ((buffer = gst_harness_try_pull(h))) {
    gst_buffer_replace(&last, buffer);
    gst_buffer_unref(buffer);
  }
  fail_unless(last != NULL, "no frames rendered");
  gst_buffer_map(last, &map, GST_MAP_READ);
  red = map.data[(HEIGHT / 2 * WIDTH + WIDTH / 8) * 4 + 3] > 128;
  gst_buffer_unmap(last, &map);
  gst_buffer_unref(last);
  return red;
}

static GstHarness *create_bass_harness(void) {
  return gst_harness_new_parse("projectm preset=" BASS_PRESET
                               " ! capsfilter caps=video/x-raw,"
                               "format=ABGR,width=64,height=48,framerate=30/1");
}

/* Samples left from the old format must not be read as the new one. That
 * swapped the channels for the rest of the stream. */
GST_START_TEST(test_audio_format_change) {
  GstHarness *h = create_bass_harness();

  set_audio_format(h, GST_AUDIO_NE(S16));
  for (guint i = 0; i < 11; i++)
    push_left(h, i, FALSE, FALSE);
  set_audio_format(h, GST_AUDIO_NE(F32));
  for (guint i = 11; i < 100; i++)
    push_left(h, i, TRUE, FALSE);
  fail_unless(last_is_red(h), "left channel is gone after the change");
  gst_harness_teardown(h);
}
GST_END_TEST;

/* Many microphones are mono and use another sample rate */
GST_START_TEST(test_convert_mono) {
  GstElement *pipeline = create_pipeline(
      "audiotestsrc num-buffers=30 ! audio/x-raw,channels=1,rate=48000 ! "
      "audioconvert ! audioresample ! projectm" SINK "out");
  Output out;

  connect_output(pipeline, "out", &out);
  play_until_eos(pipeline);
  gst_object_unref(pipeline);
  fail_unless(out.frames > 0, "no frames rendered");
}
GST_END_TEST;

GST_START_TEST(test_nan_samples) {
  GstHarness *h = create_bass_harness();

  set_audio_format(h, GST_AUDIO_NE(F32));
  for (guint i = 0; i < 100; i++)
    push_left(h, i, TRUE, i == 20);
  fail_unless(last_is_red(h), "no bass after a buffer of NaNs");
  gst_harness_teardown(h);
}
GST_END_TEST;

#define BASS_SOURCE "audiotestsrc freq=100 num-buffers=300 ! audioconvert ! "

/* The beat detection depends on the time between frames */
GST_START_TEST(test_beats_after_restart) {
  GstElement *pipeline =
      create_pipeline(BASS_SOURCE "projectm preset=" BASS_PRESET SINK "out");
  GstElement *sink = gst_bin_get_by_name(GST_BIN(pipeline), "out");
  GstBuffer *last = NULL;

  g_signal_connect(sink, "handoff", G_CALLBACK(grab_frame), &last);
  for (gint i = 0; i < 2; i++) {
    play_until_eos(pipeline);
    fail_unless(frame_is_red(last), "no reaction to bass in run %d", i + 1);
    gst_clear_buffer(&last);
  }
  gst_object_unref(sink);
  gst_object_unref(pipeline);
}
GST_END_TEST;

GST_START_TEST(test_beats_after_seek_back) {
  GstElement *pipeline =
      create_pipeline(BASS_SOURCE "projectm preset=" BASS_PRESET SINK "out");
  GstElement *sink = gst_bin_get_by_name(GST_BIN(pipeline), "out");
  GstBuffer *last = NULL;

  g_signal_connect(sink, "handoff", G_CALLBACK(grab_frame), &last);
  gst_element_set_state(pipeline, GST_STATE_PAUSED);
  gst_element_get_state(pipeline, NULL, NULL, GST_CLOCK_TIME_NONE);
  fail_unless(gst_element_seek_simple(pipeline, GST_FORMAT_TIME,
                                      GST_SEEK_FLAG_FLUSH, 5 * GST_SECOND));
  gst_element_get_state(pipeline, NULL, NULL, GST_CLOCK_TIME_NONE);
  fail_unless(gst_element_seek_simple(pipeline, GST_FORMAT_TIME,
                                      GST_SEEK_FLAG_FLUSH, GST_SECOND));
  play_until_eos(pipeline);
  fail_unless(frame_is_red(last), "no reaction to bass");
  gst_clear_buffer(&last);
  gst_object_unref(sink);
  gst_object_unref(pipeline);
}
GST_END_TEST;

/* Properties set while stopped apply to the next run */
GST_START_TEST(test_change_preset_while_stopped) {
  GstElement *pipeline = create_pipeline(
      SOURCE "projectm name=visualizer preset=" WAVE_PRESET SINK "out");
  GstElement *visualizer = gst_bin_get_by_name(GST_BIN(pipeline), "visualizer");
  Output out;

  connect_output(pipeline, "out", &out);
  play_until_eos(pipeline);
  fail_unless(out.red < 0.1);

  g_object_set(visualizer, "preset", RED_PRESET, NULL);
  memset(&out, 0, sizeof(out));
  play_until_eos(pipeline);
  fail_unless(out.red > 0.5, "still shows the old preset");
  gst_object_unref(visualizer);
  gst_object_unref(pipeline);
}
GST_END_TEST;

typedef struct {
  guint frames;
  guint frames_before_stream; /* when the last stream started */
} StreamFrames;

static GstPadProbeReturn count_stream_frames(GstPad *pad, GstPadProbeInfo *info,
                                             gpointer data) {
  StreamFrames *count = data;

  if (info->type & GST_PAD_PROBE_TYPE_BUFFER)
    count->frames++;
  else if (GST_EVENT_TYPE(GST_PAD_PROBE_INFO_EVENT(info)) ==
           GST_EVENT_STREAM_START)
    count->frames_before_stream = count->frames;
  return GST_PAD_PROBE_OK;
}

/* Two songs in a row: the end of the first one is not a whole frame */
GST_START_TEST(test_last_frame_of_stream) {
  GstElement *pipeline =
      create_pipeline("concat name=songs ! audioconvert ! projectm" SINK
                      "out audiotestsrc num-buffers=21 ! songs. "
                      "audiotestsrc num-buffers=21 ! songs.");
  GstElement *sink = gst_bin_get_by_name(GST_BIN(pipeline), "out");
  GstPad *pad = gst_element_get_static_pad(sink, "sink");
  StreamFrames count = {0};

  gst_pad_add_probe(
      pad, GST_PAD_PROBE_TYPE_BUFFER | GST_PAD_PROBE_TYPE_EVENT_DOWNSTREAM,
      count_stream_frames, &count, NULL);
  play_until_eos(pipeline);
  /* 21 buffers of 1024 samples last for 14.6 frames */
  fail_unless_equals_int(count.frames_before_stream, 15);
  fail_unless_equals_int(count.frames, 2 * 15);
  gst_object_unref(pad);
  gst_object_unref(sink);
  gst_object_unref(pipeline);
}
GST_END_TEST;

/* Sending the same segment again must not cut frames short */
GST_START_TEST(test_repeated_segment) {
  GstHarness *h = gst_harness_new("projectm");
  GstSegment segment;

  gst_harness_set_src_caps_str(
      h, "audio/x-raw,format=" GST_AUDIO_NE(
             S16) ",rate=44100,channels=2,channel-mask=(bitmask)3,"
                  "layout=interleaved");
  gst_harness_set_sink_caps_str(
      h, "video/x-raw,format=ABGR,width=64,height=48,framerate=30/1");
  gst_segment_init(&segment, GST_FORMAT_TIME);
  for (gint i = 0; i < 10; i++) {
    GstBuffer *buffer = gst_buffer_new_allocate(NULL, 1000 * 4, NULL);

    gst_buffer_memset(buffer, 0, 0, 1000 * 4);
    GST_BUFFER_PTS(buffer) = gst_util_uint64_scale(i * 1000, GST_SECOND, 44100);
    fail_unless(gst_harness_push_event(h, gst_event_new_segment(&segment)));
    fail_unless_equals_int(gst_harness_push(h, buffer), GST_FLOW_OK);
  }
  fail_unless(gst_harness_push_event(h, gst_event_new_eos()));
  /* 10000 samples last for 6.8 frames */
  fail_unless_equals_int(gst_harness_buffers_received(h), 7);
  gst_harness_teardown(h);
}
GST_END_TEST;

static void set_new_gl_display(GstElement *element) {
  GstGLDisplay *display = gst_gl_display_new();
  GstContext *context = gst_context_new(GST_GL_DISPLAY_CONTEXT_TYPE, TRUE);

  gst_context_set_gl_display(context, display);
  gst_element_set_context(element, context);
  gst_context_unref(context);
  gst_object_unref(display);
}

/* Applications can hand over their own display at any time */
GST_START_TEST(test_change_display) {
  GstElement *pipeline = create_pipeline(
      SOURCE "projectm name=visualizer preset=" RED_PRESET SINK "out");
  GstElement *visualizer = gst_bin_get_by_name(GST_BIN(pipeline), "visualizer");
  Output out;

  connect_output(pipeline, "out", &out);
  gst_element_set_state(pipeline, GST_STATE_PAUSED);
  gst_element_get_state(pipeline, NULL, NULL, GST_CLOCK_TIME_NONE);
  set_new_gl_display(visualizer);
  play_until_eos(pipeline);
  fail_unless(out.red > 0.5);
  gst_object_unref(visualizer);
  gst_object_unref(pipeline);
}
GST_END_TEST;

static void count_other_frames(GstElement *sink, GstBuffer *buffer, GstPad *pad,
                               gpointer data) {
  if (!frame_is_red(buffer))
    (*(guint *)data)++;
}

GST_START_TEST(test_change_display_while_playing) {
  GstElement *pipeline = create_pipeline(
      "audiotestsrc is-live=true num-buffers=100 ! audioconvert ! "
      "projectm name=visualizer preset=" RED_PRESET SINK "out");
  GstElement *visualizer = gst_bin_get_by_name(GST_BIN(pipeline), "visualizer");
  GstElement *sink = gst_bin_get_by_name(GST_BIN(pipeline), "out");
  guint broken = 0;

  g_signal_connect(sink, "handoff", G_CALLBACK(count_other_frames), &broken);
  gst_element_set_state(pipeline, GST_STATE_PLAYING);
  for (gint i = 0; i < 40; i++) {
    g_usleep(20000);
    set_new_gl_display(visualizer);
  }
  play_until_eos(pipeline);
  fail_unless_equals_int(broken, 0);
  gst_object_unref(sink);
  gst_object_unref(visualizer);
  gst_object_unref(pipeline);
}
GST_END_TEST;

/* Mapping downloads the texture in the context that it belongs to */
static void count_other_gl_frames(GstElement *sink, GstBuffer *buffer,
                                  GstPad *pad, gpointer data) {
  guint *frames = data; /* all, not red */
  GstMapInfo map;

  fail_unless(gst_is_gl_memory(gst_buffer_peek_memory(buffer, 0)));
  gst_buffer_map(buffer, &map, GST_MAP_READ);
  frames[0]++;
  if (map.data[(HEIGHT / 2 * WIDTH + WIDTH / 8) * 4] <= 128)
    frames[1]++;
  gst_buffer_unmap(buffer, &map);
}

GST_START_TEST(test_change_display_gl_memory) {
  GstElement *pipeline = create_pipeline(
      "audiotestsrc is-live=true num-buffers=100 ! audioconvert ! "
      "projectm name=visualizer preset=" RED_PRESET " ! "
      "video/x-raw(memory:GLMemory),format=RGBA,width=64,height=48,"
      "framerate=30/1 ! fakesink sync=false signal-handoffs=true name=out");
  GstElement *visualizer = gst_bin_get_by_name(GST_BIN(pipeline), "visualizer");
  GstElement *sink = gst_bin_get_by_name(GST_BIN(pipeline), "out");
  guint frames[2] = {0};

  g_signal_connect(sink, "handoff", G_CALLBACK(count_other_gl_frames), frames);
  gst_element_set_state(pipeline, GST_STATE_PLAYING);
  for (gint i = 0; i < 40; i++) {
    g_usleep(20000);
    set_new_gl_display(visualizer);
  }
  play_until_eos(pipeline);
  fail_unless(frames[0] > 60, "only %u frames", frames[0]);
  fail_unless_equals_int(frames[1], 0);
  gst_object_unref(sink);
  gst_object_unref(visualizer);
  gst_object_unref(pipeline);
}
GST_END_TEST;

typedef struct {
  GstElement *visualizer;
  GstGLContext *context; /* what the sink stays with */
  guint gl_frames, system_frames, broken;
} KeptContext;

/* Answers for a sink that prefers GL memory, and has its own context later */
static GstPadProbeReturn answer_as_gl_sink(GstPad *pad, GstPadProbeInfo *info,
                                           gpointer data) {
  KeptContext *kept = data;
  GstQuery *query = GST_PAD_PROBE_INFO_QUERY(info);
  const gchar *type;

  if (GST_QUERY_TYPE(query) == GST_QUERY_CAPS) {
    GstCaps *caps = gst_caps_from_string(
        "video/x-raw(memory:GLMemory),format=RGBA,width=64,height=48,"
        "framerate=30/1,texture-target=2D;"
        "video/x-raw(memory:GLMemory),format=NV12,width=64,height=48,"
        "framerate=30/1,texture-target=2D;"
        "video/x-raw,format=ABGR,width=64,height=48,framerate=30/1");
    gst_query_set_caps_result(query, caps);
    gst_caps_unref(caps);
    return GST_PAD_PROBE_HANDLED;
  }
  if (GST_QUERY_TYPE(query) == GST_QUERY_CONTEXT && kept->context &&
      gst_query_parse_context_type(query, &type) &&
      strcmp(type, "gst.gl.local_context") == 0) {
    GstContext *context = gst_context_new(type, FALSE);
    gst_structure_set(gst_context_writable_structure(context), "context",
                      GST_TYPE_GL_CONTEXT, kept->context, NULL);
    gst_query_set_context(query, context);
    gst_context_unref(context);
    return GST_PAD_PROBE_HANDLED;
  }
  return GST_PAD_PROBE_OK;
}

static void change_display_and_caps(GstElement *sink, GstBuffer *buffer,
                                    GstPad *pad, gpointer data) {
  KeptContext *kept = data;
  GstCaps *caps = gst_pad_get_current_caps(pad);
  const gboolean gl_memory = gst_caps_features_contains(
      gst_caps_get_features(caps, 0), GST_CAPS_FEATURE_MEMORY_GL_MEMORY);

  gst_caps_unref(caps);
  if (!gl_memory) {
    kept->system_frames++;
    kept->broken += !frame_is_red(buffer);
  } else if (++kept->gl_frames == 5) {
    GstMemory *memory = gst_buffer_peek_memory(buffer, 0);
    kept->context = gst_object_ref(GST_GL_BASE_MEMORY_CAST(memory)->context);
    set_new_gl_display(kept->visualizer);
    gst_pad_push_event(pad, gst_event_new_reconfigure());
  }
}

/* The caps are negotiated before there is a context for the new display */
GST_START_TEST(test_change_display_and_caps) {
  GstElement *pipeline =
      create_pipeline(SOURCE "projectm name=visualizer preset=" RED_PRESET
                             " ! fakesink sync=false signal-handoffs=true "
                             "name=out");
  GstElement *sink = gst_bin_get_by_name(GST_BIN(pipeline), "out");
  GstPad *pad = gst_element_get_static_pad(sink, "sink");
  KeptContext kept = {0};

  kept.visualizer = gst_bin_get_by_name(GST_BIN(pipeline), "visualizer");
  gst_pad_add_probe(pad, GST_PAD_PROBE_TYPE_QUERY_DOWNSTREAM, answer_as_gl_sink,
                    &kept, NULL);
  g_signal_connect(sink, "handoff", G_CALLBACK(change_display_and_caps), &kept);
  play_until_eos(pipeline);
  fail_unless_equals_int(kept.gl_frames, 5);
  fail_unless(kept.system_frames > 0);
  fail_unless_equals_int(kept.broken, 0);

  gst_object_unref(pad);
  gst_object_unref(sink);
  gst_object_unref(kept.visualizer);
  gst_object_unref(pipeline);
  gst_clear_object(&kept.context);
}
GST_END_TEST;

/* Must not start projectM before the properties are set */
GST_START_TEST(test_set_display_twice) {
  GstElement *pipeline =
      create_pipeline(SOURCE "projectm name=visualizer" SINK "out");
  GstElement *visualizer = gst_bin_get_by_name(GST_BIN(pipeline), "visualizer");
  Output out;

  connect_output(pipeline, "out", &out);
  set_new_gl_display(visualizer);
  set_new_gl_display(visualizer);
  g_object_set(visualizer, "preset", RED_PRESET, NULL);
  play_until_eos(pipeline);
  fail_unless(out.red > 0.5);
  gst_object_unref(visualizer);
  gst_object_unref(pipeline);
}
GST_END_TEST;

#ifdef __linux__
#define MESA_EGL "/usr/share/glvnd/egl_vendor.d/50_mesa.json"

#ifdef PROJECTM_GLES
#define PROJECTM_API GST_GL_API_GLES2
#else
#define PROJECTM_API GST_GL_API_OPENGL3
#endif

/* Not every GStreamer or driver supports desktop OpenGL on EGL */
static gboolean use_egl(void) {
  GstGLDisplay *display;
  GstGLContext *context = NULL;

  g_setenv("GST_GL_PLATFORM", "egl", TRUE);
  /* Other drivers may need a real screen */
  if (g_file_test(MESA_EGL, G_FILE_TEST_EXISTS))
    g_setenv("__EGL_VENDOR_LIBRARY_FILENAMES", MESA_EGL, FALSE);

  display = gst_gl_display_new();
  gst_gl_display_filter_gl_api(display, PROJECTM_API);
  GST_OBJECT_LOCK(display);
  gst_gl_display_create_context(display, NULL, &context, NULL);
  GST_OBJECT_UNLOCK(display);
  gst_object_unref(display);
  if (!context) {
    g_printerr("Skipped, no EGL with the API projectM needs\n");
    return FALSE;
  }
  gst_object_unref(context);
  return TRUE;
}

/* EGL prefers OpenGL ES if the element accepts it, which a projectM for desktop
 * OpenGL can't use */
GST_START_TEST(test_egl) {
  if (use_egl())
    fail_unless(render("preset=" RED_PRESET).red > 0.5);
}
GST_END_TEST;

typedef struct {
  GstPad *upstream; /* of gldownload, so that only projectm negotiates again */
  guint frames, other_pool;
} DMABufOutput;

static GstPadProbeReturn check_pool(GstPad *pad, GstPadProbeInfo *info,
                                    gpointer data) {
  DMABufOutput *out = data;
  GstBufferPool *pool = GST_PAD_PROBE_INFO_BUFFER(info)->pool;

  if (!pool || !g_str_equal(G_OBJECT_TYPE_NAME(pool), "GstGLDMABufBufferPool"))
    out->other_pool++;
  return GST_PAD_PROBE_OK;
}

static void on_dmabuf(GstElement *sink, GstBuffer *buffer, GstPad *pad,
                      gpointer data) {
  DMABufOutput *out = data;

  if (++out->frames == 5)
    gst_pad_push_event(out->upstream, gst_event_new_reconfigure());
}

/* gldownload offers a pool that renders into the DMABufs of the VA element,
 * and a new one around the same DMABufs when projectm negotiates again */
GST_START_TEST(test_dmabuf_pool) {
  GstElement *va = gst_element_factory_make("vapostproc", NULL);

  if (va && downstream_pools_are_used() && use_egl()) {
    GstElement *pipeline = create_pipeline(
        SOURCE
        "projectm preset=" RED_PRESET " ! "
        "video/x-raw(memory:GLMemory),format=RGBA,width=64,height=48,"
        "framerate=30/1 ! gldownload name=download ! "
        "video/x-raw(memory:DMABuf) ! vapostproc ! "
        /* It has no pool to offer if it passes the frames on as they are */
        "video/x-raw(memory:VAMemory),format=NV12 ! "
        "fakesink sync=false signal-handoffs=true name=out");
    GstElement *download = gst_bin_get_by_name(GST_BIN(pipeline), "download");
    GstElement *sink = gst_bin_get_by_name(GST_BIN(pipeline), "out");
    DMABufOutput out = {.upstream =
                            gst_element_get_static_pad(download, "sink")};

    gst_pad_add_probe(out.upstream, GST_PAD_PROBE_TYPE_BUFFER, check_pool, &out,
                      NULL);
    g_signal_connect(sink, "handoff", G_CALLBACK(on_dmabuf), &out);
    play_until_eos(pipeline);

    fail_unless(out.frames > 10, "only %u frames", out.frames);
    fail_unless_equals_int(out.other_pool, 0);

    gst_object_unref(out.upstream);
    gst_object_unref(sink);
    gst_object_unref(download);
    gst_object_unref(pipeline);
  }
  gst_clear_object(&va);
}
GST_END_TEST;

/* The window creates an OpenGL ES context, which a projectM for desktop OpenGL
 * can't share */
GST_START_TEST(test_egl_window) {
  GstElement *window = gst_element_factory_make("glimagesink", NULL);

  if (window && use_egl()) {
    GstElement *pipeline =
        create_pipeline(SOURCE "projectm preset=" RED_PRESET
                               " ! video/x-raw,width=64,height=48 ! "
                               "glimagesink sync=false");
    play_until_eos(pipeline);
    gst_object_unref(pipeline);
  }
  gst_clear_object(&window);
}
GST_END_TEST;

/* The same, but nothing asks for system memory. It has to be used anyway. */
GST_START_TEST(test_glimagesink_egl) {
  GstElement *window = gst_element_factory_make("glimagesink", NULL);

  g_setenv("GST_GL_WINDOW", "surfaceless", TRUE);
  if (window && use_egl()) {
    GstElement *pipeline =
        create_pipeline(SOURCE "projectm ! glimagesink sync=false");
    play_until_eos(pipeline);
    gst_object_unref(pipeline);
  }
  gst_clear_object(&window);
}
GST_END_TEST;
#endif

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

static void expect_error(const gchar *description) {
  GstElement *pipeline = create_pipeline(description);
  GstBus *bus = gst_element_get_bus(pipeline);
  GstMessage *msg;

  gst_element_set_state(pipeline, GST_STATE_PLAYING);
  msg = gst_bus_timed_pop_filtered(bus, 30 * GST_SECOND,
                                   GST_MESSAGE_EOS | GST_MESSAGE_ERROR);
  fail_unless(msg != NULL, "pipeline did not finish");
  fail_unless_equals_int(GST_MESSAGE_TYPE(msg), GST_MESSAGE_ERROR);
  gst_message_unref(msg);
  gst_object_unref(bus);
  /* Must not hang */
  gst_element_set_state(pipeline, GST_STATE_NULL);
  gst_object_unref(pipeline);
}

/* Remembers the largest piece of memory it was asked for */
typedef GstAllocator LargestAllocator;
typedef GstAllocatorClass LargestAllocatorClass;
G_DEFINE_TYPE(LargestAllocator, largest_allocator, GST_TYPE_ALLOCATOR)

static GstAllocator *system_allocator;
static gsize largest;

static GstMemory *largest_allocator_alloc(GstAllocator *allocator, gsize size,
                                          GstAllocationParams *params) {
  largest = MAX(largest, size);
  return gst_allocator_alloc(system_allocator, size, params);
}

static void largest_allocator_class_init(LargestAllocatorClass *klass) {
  klass->alloc = largest_allocator_alloc;
}

static void largest_allocator_init(LargestAllocator *allocator) {}

/* A frame must not come with all audio since the start, or each one takes
 * longer than the one before */
GST_START_TEST(test_audio_does_not_pile_up) {
  GstElement *pipeline = create_pipeline(
      "audiotestsrc num-buffers=200 ! audio/x-raw,format=S16LE,rate=44100,"
      "channels=2 ! projectm" SINK "out");

  system_allocator = gst_allocator_find(GST_ALLOCATOR_SYSMEM);
  gst_allocator_set_default(g_object_new(largest_allocator_get_type(), NULL));
  play_until_eos(pipeline);
  gst_allocator_set_default(gst_object_ref(system_allocator));
  gst_object_unref(pipeline);

  /* A tenth of a second. A frame has a thirtieth. */
  fail_unless(largest > 0);
  fail_unless(largest < 4410 * 4, "%d bytes at once", (gint)largest);
}
GST_END_TEST;

/* There would be frames without any audio */
GST_START_TEST(test_frame_rate_above_sample_rate) {
  expect_error(SOURCE "projectm ! video/x-raw,width=64,height=48,"
                      "framerate=50000/1 ! fakesink");
}
GST_END_TEST;

typedef struct {
  GstDebugLevel level;
  const gchar *text;
  gint count;
} Message;

static void find_message(GstDebugCategory *category, GstDebugLevel level,
                         const gchar *file, const gchar *function, gint line,
                         GObject *object, GstDebugMessage *debug_message,
                         gpointer data) {
  Message *message = data;

  if (level == message->level &&
      g_str_equal(gst_debug_category_get_name(category), "projectm") &&
      strstr(gst_debug_message_get(debug_message), message->text))
    g_atomic_int_inc(&message->count);
}

static gint count_messages(const gchar *properties, GstDebugLevel level,
                           const gchar *text) {
  Message message = {.level = level, .text = text};

  gst_debug_set_threshold_for_name("projectm", GST_LEVEL_INFO);
  gst_debug_add_log_function(find_message, &message, NULL);
  render(properties);
  gst_debug_remove_log_function(find_message);
  return g_atomic_int_get(&message.count);
}

GST_START_TEST(test_log_preset_switch) {
  fail_unless_equals_int(count_messages("preset=" RED_PRESET, GST_LEVEL_INFO,
                                        "Switched to preset 0: " RED_PRESET),
                         1);
}
GST_END_TEST;

/* projectM replaces the shader and only logs that */
GST_START_TEST(test_log_broken_shader) {
  gchar *path = g_build_filename(g_get_tmp_dir(), "projectm-XXXXXX.milk", NULL);
  const gint fd = g_mkstemp(path);
  gchar *properties = g_strdup_printf("preset=%s", path);

  fail_unless(fd >= 0);
  g_close(fd, NULL);
  fail_unless(
      g_file_set_contents(path,
                          "MILKDROP_PRESET_VERSION=201\nPSVERSION=2\n"
                          "PSVERSION_WARP=0\nPSVERSION_COMP=2\n[preset00]\n"
                          "comp_1=`shader_body\ncomp_2=`{\n"
                          "comp_3=`ret = does_not_exist;\ncomp_4=`}\n",
                          -1, NULL));
  const gint count = count_messages(properties, GST_LEVEL_WARNING, "");
  g_remove(path);
  g_free(properties);
  g_free(path);

  fail_unless(count > 0, "the broken shader was not logged");
}
GST_END_TEST;

/* Too large for a texture. Must not hang or bring down the process. */
GST_START_TEST(test_failed_render) {
  expect_error(SOURCE "projectm ! video/x-raw,width=40000,height=16,"
                      "framerate=30/1 ! fakesink");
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
  tcase_add_test(tc, test_orientation);
  tcase_add_loop_test(tc, test_gl_memory, 0, G_N_ELEMENTS(gl_formats));
  tcase_add_test(tc, test_gl_memory_not_shared);
  tcase_add_loop_test(tc, test_gl_memory_pool_from_downstream, 0, 2);
  tcase_add_test(tc, test_gl_memory_pool_of_other_size);
  tcase_add_test(tc, test_gl_memory_pool_without_buffers);
  tcase_add_test(tc, test_late_frames);
  tcase_add_test(tc, test_directory_order);
  tcase_add_test(tc, test_no_soft_cut);
  tcase_add_test(tc, test_preset_switched_message);
  tcase_add_test(tc, test_preset_switched_message_not_utf8);
  tcase_add_loop_test(tc, test_preset_duration, 0, G_N_ELEMENTS(preset_frames));
  tcase_add_test(tc, test_directory_without_playlist);
  tcase_add_test(tc, test_missing_preset);
  tcase_add_test(tc, test_two_elements);
  tcase_add_test(tc, test_restart);
  tcase_add_test(tc, test_resize);
  tcase_add_loop_test(tc, test_audio_reaches_preset, 0,
                      G_N_ELEMENTS(audio_formats));
  tcase_add_test(tc, test_audio_format_change);
  tcase_add_test(tc, test_convert_mono);
  tcase_add_test(tc, test_nan_samples);
  tcase_add_test(tc, test_audio_does_not_pile_up);
  tcase_add_test(tc, test_beats_after_restart);
  tcase_add_test(tc, test_beats_after_seek_back);
  tcase_add_test(tc, test_change_preset_while_stopped);
  tcase_add_loop_test(tc, test_frame_rate, 0, G_N_ELEMENTS(frame_rates));
  tcase_add_test(tc, test_frame_rate_above_sample_rate);
  tcase_add_test(tc, test_log_preset_switch);
  tcase_add_test(tc, test_log_broken_shader);
  tcase_add_test(tc, test_failed_render);
  tcase_add_test(tc, test_last_frame_of_stream);
  tcase_add_test(tc, test_repeated_segment);
  tcase_add_test(tc, test_change_display);
  tcase_add_test(tc, test_change_display_while_playing);
  tcase_add_test(tc, test_change_display_gl_memory);
  tcase_add_test(tc, test_change_display_and_caps);
  tcase_add_test(tc, test_set_display_twice);
#ifdef __linux__
  tcase_add_test(tc, test_egl);
  tcase_add_test(tc, test_egl_window);
  tcase_add_test(tc, test_dmabuf_pool);
  tcase_add_test(tc, test_glimagesink_egl);
#endif
  return s;
}

GST_CHECK_MAIN(render);
