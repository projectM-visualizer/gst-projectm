/*
 * GStreamer
 * Copyright (C) <1999> Erik Walthinsen <omega@cse.ogi.edu>
 * Copyright (C) 2002,2007 David A. Schleef <ds@schleef.org>
 * Copyright (C) 2008 Julien Isorce <julien.isorce@gmail.com>
 * Copyright (C) 2015 Matthew Waters <matthew@centricular.com>
 * Copyright (C) 2019 Philippe Normand <philn@igalia.com>
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Library General Public
 * License as published by the Free Software Foundation; either
 * version 2 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Library General Public License for more details.
 *
 * You should have received a copy of the GNU Library General Public
 * License along with this library; if not, write to the
 * Free Software Foundation, Inc., 51 Franklin St, Fifth Floor,
 * Boston, MA 02110-1301, USA.
 */

/*
 * The code in this file is based on code from
 * GStreamer / gst-plugins-base / 1.19.2: gst-libs/gst/gl/gstglbasesrc.c
 * Git Repository:
 * https://github.com/GStreamer/gst-plugins-base/blob/master/gst-libs/gst/gl/gstglbasesrc.c
 * Original copyright notice has been retained at the top of this file.
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "gstglbaseaudiovisualizer.h"
#include <gst/base/gstadapter.h>
#include <gst/gl/gl.h>

#ifdef PROJECTM_GLES
#define PROJECTM_GL_NAME "OpenGL ES"
#define PROJECTM_GL_API "gles2"
#else
#define PROJECTM_GL_NAME "desktop OpenGL"
#define PROJECTM_GL_API "opengl3"
#endif

/**
 * SECTION:GstGLBaseAudioVisualizer
 * @short_description: #GstAudioVisualizer subclass for injecting OpenGL
 * resources in a pipeline
 * @title: GstGLBaseAudioVisualizer
 * @see_also: #GstAudioVisualizer
 *
 * Wrapper for GstAudioVisualizer for handling OpenGL contexts.
 *
 * #GstGLBaseAudioVisualizer handles the nitty gritty details of retrieving an
 * OpenGL context. It also provides `gl_start()` and `gl_stop()` virtual methods
 * that ensure an OpenGL context is available and current in the calling thread
 * for initializing and cleaning up OpenGL dependent resources. The `gl_render`
 * virtual method is used to perform OpenGL rendering.
 */

#define GST_CAT_DEFAULT gst_gl_base_audio_visualizer_debug
GST_DEBUG_CATEGORY_STATIC(GST_CAT_DEFAULT);

struct _GstGLBaseAudioVisualizerPrivate {
  GstBufferPool *pool;    /* of GL memory, NULL if the frames are downloaded */
  gboolean pool_outdated; /* it belongs to a context that's gone */
  gint64 earliest_time;   /* frames before this running time are late */
  GstClockTime frame_duration;
  guint64 dropped;
  GstGLContext *other_context;

  gint64 n_frames; /* total frames sent */
  gboolean gl_result;
  gboolean gl_started;

  GRecMutex context_lock;

  /* Audio not rendered yet, starting at the next video frame. Only used from
   * the streaming thread, or while it is stopped. */
  GstAdapter *adapter;
  guint64 frame_index; /* frames since the last discontinuity */
  GstPadChainFunction parent_chain;
};

/* Properties */
enum { PROP_0 };

#define gst_gl_base_audio_visualizer_parent_class parent_class
G_DEFINE_ABSTRACT_TYPE_WITH_CODE(
    GstGLBaseAudioVisualizer, gst_gl_base_audio_visualizer,
    GST_TYPE_AUDIO_VISUALIZER,
    G_ADD_PRIVATE(GstGLBaseAudioVisualizer)
        GST_DEBUG_CATEGORY_INIT(gst_gl_base_audio_visualizer_debug,
                                "glbaseaudiovisualizer", 0,
                                "glbaseaudiovisualizer element"););

static void gst_gl_base_audio_visualizer_finalize(GObject *object);
static void gst_gl_base_audio_visualizer_set_property(GObject *object,
                                                      guint prop_id,
                                                      const GValue *value,
                                                      GParamSpec *pspec);
static void gst_gl_base_audio_visualizer_get_property(GObject *object,
                                                      guint prop_id,
                                                      GValue *value,
                                                      GParamSpec *pspec);

static void gst_gl_base_audio_visualizer_set_context(GstElement *element,
                                                     GstContext *context);
static GstStateChangeReturn
gst_gl_base_audio_visualizer_change_state(GstElement *element,
                                          GstStateChange transition);

static gboolean gst_gl_base_audio_visualizer_render(GstAudioVisualizer *bscope,
                                                    GstBuffer *audio,
                                                    GstVideoFrame *video);
static void gst_gl_base_audio_visualizer_start(GstGLBaseAudioVisualizer *glav);
static void gst_gl_base_audio_visualizer_stop(GstGLBaseAudioVisualizer *glav);
static gboolean
gst_gl_base_audio_visualizer_decide_allocation(GstAudioVisualizer *gstav,
                                               GstQuery *query);

static gboolean
gst_gl_base_audio_visualizer_default_setup(GstGLBaseAudioVisualizer *glav);
static gboolean
gst_gl_base_audio_visualizer_default_gl_start(GstGLBaseAudioVisualizer *glav);
static void
gst_gl_base_audio_visualizer_default_gl_stop(GstGLBaseAudioVisualizer *glav);
static gboolean gst_gl_base_audio_visualizer_default_gl_render(
    GstGLBaseAudioVisualizer *glav, GstBuffer *audio, GstVideoFrame *video);

static gboolean gst_gl_base_audio_visualizer_find_gl_context_unlocked(
    GstGLBaseAudioVisualizer *glav);

static gboolean gst_gl_base_audio_visualizer_setup(GstAudioVisualizer *gstav);

static GstPadProbeReturn
gst_gl_base_audio_visualizer_src_event(GstPad *pad, GstPadProbeInfo *info,
                                       gpointer data);

static GstPadProbeReturn
gst_gl_base_audio_visualizer_peer_caps(GstPad *pad, GstPadProbeInfo *info,
                                       gpointer data);

static GstFlowReturn gst_gl_base_audio_visualizer_chain(GstPad *pad,
                                                        GstObject *parent,
                                                        GstBuffer *buffer);
static GstPadProbeReturn
gst_gl_base_audio_visualizer_sink_event(GstPad *pad, GstPadProbeInfo *info,
                                        gpointer data);

static void
gst_gl_base_audio_visualizer_class_init(GstGLBaseAudioVisualizerClass *klass) {
  GObjectClass *gobject_class = G_OBJECT_CLASS(klass);
  GstAudioVisualizerClass *gstav_class = GST_AUDIO_VISUALIZER_CLASS(klass);
  GstElementClass *element_class = GST_ELEMENT_CLASS(klass);

  gobject_class->finalize = gst_gl_base_audio_visualizer_finalize;
  gobject_class->set_property = gst_gl_base_audio_visualizer_set_property;
  gobject_class->get_property = gst_gl_base_audio_visualizer_get_property;

  element_class->set_context =
      GST_DEBUG_FUNCPTR(gst_gl_base_audio_visualizer_set_context);

  element_class->change_state =
      GST_DEBUG_FUNCPTR(gst_gl_base_audio_visualizer_change_state);

  gstav_class->decide_allocation =
      GST_DEBUG_FUNCPTR(gst_gl_base_audio_visualizer_decide_allocation);
  gstav_class->setup = GST_DEBUG_FUNCPTR(gst_gl_base_audio_visualizer_setup);

  gstav_class->render = GST_DEBUG_FUNCPTR(gst_gl_base_audio_visualizer_render);

  klass->supported_gl_api = GST_GL_API_ANY;
  klass->gl_start =
      GST_DEBUG_FUNCPTR(gst_gl_base_audio_visualizer_default_gl_start);
  klass->gl_stop =
      GST_DEBUG_FUNCPTR(gst_gl_base_audio_visualizer_default_gl_stop);
  klass->gl_render =
      GST_DEBUG_FUNCPTR(gst_gl_base_audio_visualizer_default_gl_render);
  klass->setup = GST_DEBUG_FUNCPTR(gst_gl_base_audio_visualizer_default_setup);
}

static void gst_gl_base_audio_visualizer_init(GstGLBaseAudioVisualizer *glav) {
  glav->priv = gst_gl_base_audio_visualizer_get_instance_private(glav);
  glav->priv->gl_started = FALSE;
  glav->priv->gl_result = TRUE;
  glav->context = NULL;
  g_rec_mutex_init(&glav->priv->context_lock);

  glav->priv->adapter = gst_adapter_new();

  /* The default fades the previous frame on the CPU, only for it to be
   * overwritten */
  gst_util_set_object_arg(G_OBJECT(glav), "shader", "none");

  GstPad *sinkpad = gst_element_get_static_pad(GST_ELEMENT(glav), "sink");
  glav->priv->parent_chain = GST_PAD_CHAINFUNC(sinkpad);
  gst_pad_set_chain_function(
      sinkpad, GST_DEBUG_FUNCPTR(gst_gl_base_audio_visualizer_chain));
  gst_pad_add_probe(sinkpad,
                    GST_PAD_PROBE_TYPE_EVENT_DOWNSTREAM |
                        GST_PAD_PROBE_TYPE_EVENT_FLUSH,
                    gst_gl_base_audio_visualizer_sink_event, glav, NULL);
  gst_object_unref(sinkpad);

  GstPad *srcpad = gst_element_get_static_pad(GST_ELEMENT(glav), "src");
  gst_pad_add_probe(srcpad, GST_PAD_PROBE_TYPE_EVENT_UPSTREAM,
                    gst_gl_base_audio_visualizer_src_event, glav, NULL);
  gst_pad_add_probe(
      srcpad, GST_PAD_PROBE_TYPE_QUERY_DOWNSTREAM | GST_PAD_PROBE_TYPE_PULL,
      gst_gl_base_audio_visualizer_peer_caps, glav, NULL);
  gst_object_unref(srcpad);

  gst_gl_base_audio_visualizer_start(glav);
}

static void gst_gl_base_audio_visualizer_finalize(GObject *object) {
  GstGLBaseAudioVisualizer *glav = GST_GL_BASE_AUDIO_VISUALIZER(object);
  gst_gl_base_audio_visualizer_stop(glav);

  g_rec_mutex_clear(&glav->priv->context_lock);
  gst_clear_object(&glav->priv->pool);
  g_object_unref(glav->priv->adapter);

  G_OBJECT_CLASS(parent_class)->finalize(object);
}

static void gst_gl_base_audio_visualizer_set_property(GObject *object,
                                                      guint prop_id,
                                                      const GValue *value,
                                                      GParamSpec *pspec) {
  GstGLBaseAudioVisualizer *glav = GST_GL_BASE_AUDIO_VISUALIZER(object);

  switch (prop_id) {
  default:
    G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
    break;
  }
}

static void gst_gl_base_audio_visualizer_get_property(GObject *object,
                                                      guint prop_id,
                                                      GValue *value,
                                                      GParamSpec *pspec) {
  GstGLBaseAudioVisualizer *glav = GST_GL_BASE_AUDIO_VISUALIZER(object);

  switch (prop_id) {
  default:
    G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
    break;
  }
}

static void gst_gl_base_audio_visualizer_set_context(GstElement *element,
                                                     GstContext *context) {
  GstGLBaseAudioVisualizer *glav = GST_GL_BASE_AUDIO_VISUALIZER(element);
  GstGLBaseAudioVisualizerClass *klass =
      GST_GL_BASE_AUDIO_VISUALIZER_GET_CLASS(glav);
  GstGLDisplay *old_display, *new_display;

  g_rec_mutex_lock(&glav->priv->context_lock);
  old_display = glav->display ? gst_object_ref(glav->display) : NULL;
  gst_gl_handle_set_context(element, context, &glav->display,
                            &glav->priv->other_context);
  if (glav->display)
    gst_gl_display_filter_gl_api(glav->display, klass->supported_gl_api);
  new_display = glav->display ? gst_object_ref(glav->display) : NULL;

  if (old_display && new_display) {
    if (old_display != new_display) {
      /* projectM's objects belong to the old context */
      gst_gl_base_audio_visualizer_stop(glav);
      /* render() gets a context for the new display, and notices that the pool
       * is for another one */
    }
  }
  gst_clear_object(&old_display);
  gst_clear_object(&new_display);
  g_rec_mutex_unlock(&glav->priv->context_lock);

  GST_ELEMENT_CLASS(parent_class)->set_context(element, context);
}

static gboolean
gst_gl_base_audio_visualizer_default_gl_start(GstGLBaseAudioVisualizer *glav) {
  return TRUE;
}

static gboolean
gst_gl_base_audio_visualizer_default_setup(GstGLBaseAudioVisualizer *glav) {
  return TRUE;
}

static void gst_gl_base_audio_visualizer_gl_start(GstGLContext *context,
                                                  gpointer data) {
  GstGLBaseAudioVisualizer *glav = GST_GL_BASE_AUDIO_VISUALIZER(data);
  GstGLBaseAudioVisualizerClass *glav_class =
      GST_GL_BASE_AUDIO_VISUALIZER_GET_CLASS(glav);

  GST_INFO_OBJECT(glav, "starting");
  gst_gl_insert_debug_marker(glav->context, "starting element %s",
                             GST_OBJECT_NAME(glav));

  glav->priv->gl_started = glav_class->gl_start(glav);
}

static void
gst_gl_base_audio_visualizer_default_gl_stop(GstGLBaseAudioVisualizer *glav) {}

static void gst_gl_base_audio_visualizer_gl_stop(GstGLContext *context,
                                                 gpointer data) {
  GstGLBaseAudioVisualizer *glav = GST_GL_BASE_AUDIO_VISUALIZER(data);
  GstGLBaseAudioVisualizerClass *glav_class =
      GST_GL_BASE_AUDIO_VISUALIZER_GET_CLASS(glav);

  GST_INFO_OBJECT(glav, "stopping");
  gst_gl_insert_debug_marker(glav->context, "stopping element %s",
                             GST_OBJECT_NAME(glav));

  if (glav->priv->gl_started)
    glav_class->gl_stop(glav);

  glav->priv->gl_started = FALSE;
}

static gboolean gst_gl_base_audio_visualizer_setup(GstAudioVisualizer *gstav) {
  GstGLBaseAudioVisualizer *glav = GST_GL_BASE_AUDIO_VISUALIZER(gstav);
  GstGLBaseAudioVisualizerClass *glav_class =
      GST_GL_BASE_AUDIO_VISUALIZER_GET_CLASS(gstav);

  if (gstav->req_spf == 0) {
    GST_ERROR_OBJECT(glav, "The frame rate is higher than the sample rate");
    return FALSE;
  }

  // cascade setup to the derived plugin after gl initialization has been
  // completed
  return glav_class->setup(glav);
}

static void
gst_gl_base_audio_visualizer_clear_audio(GstGLBaseAudioVisualizer *glav) {
  gst_adapter_clear(glav->priv->adapter);
  glav->priv->frame_index = 0;
  GST_OBJECT_LOCK(glav);
  glav->priv->earliest_time = -1;
  GST_OBJECT_UNLOCK(glav);
}

/* Outputs a frame that stays in GL memory. GstAudioVisualizer would map it for
 * the CPU and clear it first, which means a download and an upload. */
static GstFlowReturn
gst_gl_base_audio_visualizer_push_gl_frame(GstGLBaseAudioVisualizer *glav,
                                           GstPad *srcpad, GstBuffer *audio) {
  GstAudioVisualizer *scope = GST_AUDIO_VISUALIZER(glav);
  const GstClockTime pts = GST_BUFFER_PTS(audio);
  const GstClockTime duration =
      gst_util_uint64_scale_int(GST_SECOND, GST_VIDEO_INFO_FPS_D(&scope->vinfo),
                                GST_VIDEO_INFO_FPS_N(&scope->vinfo));
  GstBuffer *buffer = NULL;
  GstVideoFrame frame = {0};
  GstFlowReturn ret;

  if (GST_CLOCK_TIME_IS_VALID(pts)) {
    GstEvent *event = gst_pad_get_sticky_event(srcpad, GST_EVENT_SEGMENT, 0);
    gint64 earliest_time;

    gst_object_sync_values(GST_OBJECT(glav), pts);

    GST_OBJECT_LOCK(glav);
    glav->priv->frame_duration = duration;
    earliest_time = glav->priv->earliest_time;
    GST_OBJECT_UNLOCK(glav);

    if (event) {
      const GstSegment *segment;
      GstClockTime running_time;

      gst_event_parse_segment(event, &segment);
      running_time = gst_segment_to_running_time(segment, GST_FORMAT_TIME, pts);
      if (GST_CLOCK_TIME_IS_VALID(running_time) && earliest_time >= 0 &&
          running_time + duration <= (guint64)earliest_time) {
        GstMessage *message = gst_message_new_qos(
            GST_OBJECT(glav), FALSE, running_time,
            gst_segment_to_stream_time(segment, GST_FORMAT_TIME, pts), pts,
            duration);
        gst_message_set_qos_stats(message, GST_FORMAT_BUFFERS,
                                  glav->priv->n_frames, ++glav->priv->dropped);
        gst_element_post_message(GST_ELEMENT(glav), message);
        gst_event_unref(event);
        return GST_FLOW_OK;
      }
      gst_event_unref(event);
    }
  }

  if (!gst_buffer_pool_set_active(glav->priv->pool, TRUE)) {
    GST_ELEMENT_ERROR(glav, RESOURCE, SETTINGS,
                      ("Failed to activate the buffer pool"), (NULL));
    return GST_FLOW_ERROR;
  }
  ret = gst_buffer_pool_acquire_buffer(glav->priv->pool, &buffer, NULL);
  if (ret == GST_FLOW_ERROR)
    GST_ELEMENT_ERROR(glav, RESOURCE, FAILED,
                      ("Failed to get a buffer from the pool"),
                      ("%" GST_PTR_FORMAT, glav->priv->pool));
  if (ret != GST_FLOW_OK)
    return ret;
  GST_BUFFER_PTS(buffer) = pts;
  GST_BUFFER_DURATION(buffer) = duration;

  /* The render callback maps it, that has to be done in the GL thread */
  frame.info = scope->vinfo;
  frame.buffer = buffer;
  gst_gl_base_audio_visualizer_render(scope, audio, &frame);
  if (glav->priv->pool_outdated || !glav->priv->gl_result) {
    gst_buffer_unref(buffer);
    return glav->priv->pool_outdated ? GST_FLOW_OK : GST_FLOW_ERROR;
  }
  return gst_pad_push(srcpad, buffer);
}

static GstPadProbeReturn
gst_gl_base_audio_visualizer_src_event(GstPad *pad, GstPadProbeInfo *info,
                                       gpointer data) {
  GstGLBaseAudioVisualizer *glav = GST_GL_BASE_AUDIO_VISUALIZER(data);
  GstEvent *event = GST_PAD_PROBE_INFO_EVENT(info);

  if (GST_EVENT_TYPE(event) == GST_EVENT_QOS) {
    GstClockTimeDiff diff;
    GstClockTime timestamp;

    gst_event_parse_qos(event, NULL, NULL, &diff, &timestamp);
    if (GST_CLOCK_TIME_IS_VALID(timestamp)) {
      GST_OBJECT_LOCK(glav);
      /* As in GstAudioVisualizer: if it's late, aim for a later frame */
      glav->priv->earliest_time =
          timestamp +
          (diff > 0 ? 2 * diff + (GstClockTimeDiff)glav->priv->frame_duration
                    : diff);
      GST_OBJECT_UNLOCK(glav);
    }
  }
  return GST_PAD_PROBE_OK;
}

/* Whether an element downstream already has a context, and it can't share
 * textures with ours */
static gboolean has_foreign_context(GstGLBaseAudioVisualizer *glav) {
  GstGLContext *other = NULL;
  gboolean result = FALSE;

  if (gst_gl_query_local_gl_context(GST_ELEMENT(glav), GST_PAD_SRC, &other) &&
      other) {
    g_rec_mutex_lock(&glav->priv->context_lock);
    if (glav->context)
      result = !gst_gl_context_can_share(other, glav->context);
    else
      /* As in _find_local_gl_context_unlocked(), or it won't be used */
      result =
          other->display != glav->display ||
          !(gst_gl_context_get_gl_api(other) &
            GST_GL_BASE_AUDIO_VISUALIZER_GET_CLASS(glav)->supported_gl_api);
    g_rec_mutex_unlock(&glav->priv->context_lock);
  }
  gst_clear_object(&other);
  return result;
}

/* Sinks change their state first, so glimagesink may have made an OpenGL ES
 * context before we could ask for desktop OpenGL. Leaves GL memory out of what
 * downstream accepts then, unless there's nothing else. */
static GstPadProbeReturn
gst_gl_base_audio_visualizer_peer_caps(GstPad *pad, GstPadProbeInfo *info,
                                       gpointer data) {
  GstGLBaseAudioVisualizer *glav = GST_GL_BASE_AUDIO_VISUALIZER(data);
  GstQuery *query = GST_PAD_PROBE_INFO_QUERY(info);
  GstCaps *caps, *template, *system;

  if (GST_QUERY_TYPE(query) != GST_QUERY_CAPS)
    return GST_PAD_PROBE_OK;
  gst_query_parse_caps_result(query, &caps);
  if (!caps)
    return GST_PAD_PROBE_OK;

  template = gst_pad_get_pad_template_caps(pad);
  system = gst_caps_intersect_full(caps, template, GST_CAPS_INTERSECT_FIRST);
  gst_caps_unref(template);
  system = gst_caps_make_writable(system);
  for (guint i = gst_caps_get_size(system); i-- > 0;) {
    if (gst_caps_features_contains(gst_caps_get_features(system, i),
                                   GST_CAPS_FEATURE_MEMORY_GL_MEMORY))
      gst_caps_remove_structure(system, i);
  }
  if (!gst_caps_is_empty(system) && has_foreign_context(glav)) {
    GST_INFO_OBJECT(glav, "can't share textures downstream, using system "
                          "memory");
    gst_query_set_caps_result(query, system);
  }
  gst_caps_unref(system);
  return GST_PAD_PROBE_OK;
}

/* An empty buffer only negotiates the output format */
static GstFlowReturn
gst_gl_base_audio_visualizer_negotiate(GstGLBaseAudioVisualizer *glav,
                                       GstPad *pad) {
  GstBuffer *empty = gst_buffer_new();
  GST_BUFFER_FLAG_SET(empty, GST_BUFFER_FLAG_DISCONT);
  return glav->priv->parent_chain(pad, GST_OBJECT(glav), empty);
}

/* Renders the frames covered by the queued audio. With drain set, the rest is
 * padded with silence instead of waiting for more.
 *
 * GstAudioVisualizer keeps the last req_spf samples of every input buffer and
 * renders them again with the next one, so the number of frames it outputs
 * depends on the size of the input buffers instead of on the frame rate. It
 * outputs exactly one frame for a buffer of req_spf samples if it has no
 * leftover samples, and DISCONT makes it drop those. */
static GstFlowReturn
gst_gl_base_audio_visualizer_render_queued(GstGLBaseAudioVisualizer *glav,
                                           GstPad *pad, gboolean drain) {
  GstAudioVisualizer *scope = GST_AUDIO_VISUALIZER(glav);
  GstAdapter *adapter = glav->priv->adapter;
  GstPad *srcpad = GST_PAD(GST_ELEMENT(glav)->srcpads->data);
  GstFlowReturn ret = GST_FLOW_OK;

  while (ret == GST_FLOW_OK && gst_adapter_available(adapter) > 0) {
    if (gst_pad_needs_reconfigure(srcpad) ||
        GST_VIDEO_INFO_FPS_N(&scope->vinfo) == 0) {
      ret = gst_gl_base_audio_visualizer_negotiate(glav, pad);
      if (ret != GST_FLOW_OK)
        break;
      if (GST_VIDEO_INFO_FPS_N(&scope->vinfo) == 0)
        return GST_FLOW_NOT_NEGOTIATED;
    }

    const gint rate = GST_AUDIO_INFO_RATE(&scope->ainfo);
    const gint bpf = GST_AUDIO_INFO_BPF(&scope->ainfo);
    const gint fps_n = GST_VIDEO_INFO_FPS_N(&scope->vinfo);
    const gint fps_d = GST_VIDEO_INFO_FPS_D(&scope->vinfo);
    const guint64 frame = glav->priv->frame_index;

    /* Frames don't have to cover a whole number of samples. Work from the
     * frame number so that rounding errors don't add up. */
    const gsize advance =
        bpf * (gst_util_uint64_scale(frame + 1, (guint64)rate * fps_d, fps_n) -
               gst_util_uint64_scale(frame, (guint64)rate * fps_d, fps_n));
    const gsize size = (gsize)scope->req_spf * bpf;
    const gsize available = gst_adapter_available(adapter);
    GstBuffer *buffer;
    GstClockTime pts;
    guint64 distance;

    if (available < MAX(size, advance) && !drain)
      break;

    pts = gst_adapter_prev_pts(adapter, &distance);
    if (GST_CLOCK_TIME_IS_VALID(pts))
      pts += gst_util_uint64_scale(distance / bpf, GST_SECOND, rate);

    if (available >= size) {
      buffer = gst_buffer_make_writable(gst_adapter_get_buffer(adapter, size));
    } else {
      GstMapInfo map;
      buffer = gst_buffer_new_allocate(NULL, size, NULL);
      gst_buffer_map(buffer, &map, GST_MAP_WRITE);
      gst_adapter_copy(adapter, map.data, 0, available);
      memset(map.data + available, 0, size - available);
      gst_buffer_unmap(buffer, &map);
    }
    GST_BUFFER_PTS(buffer) = pts;
    GST_BUFFER_FLAG_SET(buffer, GST_BUFFER_FLAG_DISCONT);

    gst_adapter_flush(adapter, MIN(advance, available));
    glav->priv->frame_index++;

    while (glav->priv->pool) {
      ret = gst_gl_base_audio_visualizer_push_gl_frame(glav, srcpad, buffer);
      if (!glav->priv->pool_outdated)
        break;
      /* The display changed. This may also switch to system memory. */
      glav->priv->pool_outdated = FALSE;
      gst_pad_mark_reconfigure(srcpad);
      ret = gst_gl_base_audio_visualizer_negotiate(glav, pad);
      if (ret != GST_FLOW_OK)
        break;
    }
    if (glav->priv->pool || ret != GST_FLOW_OK)
      gst_buffer_unref(buffer);
    else
      ret = glav->priv->parent_chain(pad, GST_OBJECT(glav), buffer);
    if (!glav->priv->gl_result) {
      glav->priv->gl_result = TRUE;
      ret = GST_FLOW_ERROR;
    }
  }

  /* Upstream sends EOS after an error. Rendering the rest then would fail and
   * post the error again. */
  if (ret == GST_FLOW_ERROR)
    gst_gl_base_audio_visualizer_clear_audio(glav);

  return ret;
}

static GstFlowReturn gst_gl_base_audio_visualizer_chain(GstPad *pad,
                                                        GstObject *parent,
                                                        GstBuffer *buffer) {
  GstGLBaseAudioVisualizer *glav = GST_GL_BASE_AUDIO_VISUALIZER(parent);

  if (GST_BUFFER_IS_DISCONT(buffer))
    gst_gl_base_audio_visualizer_clear_audio(glav);

  gst_adapter_push(glav->priv->adapter, buffer);
  return gst_gl_base_audio_visualizer_render_queued(glav, pad, FALSE);
}

static GstPadProbeReturn
gst_gl_base_audio_visualizer_sink_event(GstPad *pad, GstPadProbeInfo *info,
                                        gpointer data) {
  GstGLBaseAudioVisualizer *glav = GST_GL_BASE_AUDIO_VISUALIZER(data);

  switch (GST_EVENT_TYPE(GST_PAD_PROBE_INFO_EVENT(info))) {
  case GST_EVENT_SEGMENT: {
    /* What is queued belongs to the old segment */
    GstEvent *old = gst_pad_get_sticky_event(pad, GST_EVENT_SEGMENT, 0);
    const GstSegment *old_segment = NULL, *segment;
    gst_event_parse_segment(GST_PAD_PROBE_INFO_EVENT(info), &segment);
    if (old)
      gst_event_parse_segment(old, &old_segment);
    if (!old_segment || !gst_segment_is_equal(old_segment, segment))
      gst_gl_base_audio_visualizer_render_queued(glav, pad, TRUE);
    gst_clear_event(&old);
    break;
  }
  case GST_EVENT_STREAM_START:
  case GST_EVENT_EOS:
    gst_gl_base_audio_visualizer_render_queued(glav, pad, TRUE);
    break;
  case GST_EVENT_CAPS: {
    /* What is queued still has the old format */
    GstCaps *old_caps = gst_pad_get_current_caps(pad), *caps;
    gst_event_parse_caps(GST_PAD_PROBE_INFO_EVENT(info), &caps);
    if (old_caps && !gst_caps_is_equal(old_caps, caps))
      gst_gl_base_audio_visualizer_render_queued(glav, pad, TRUE);
    gst_clear_caps(&old_caps);
    break;
  }
  case GST_EVENT_FLUSH_STOP:
    gst_gl_base_audio_visualizer_clear_audio(glav);
    break;
  default:
    break;
  }
  return GST_PAD_PROBE_OK;
}

static gboolean gst_gl_base_audio_visualizer_default_gl_render(
    GstGLBaseAudioVisualizer *glav, GstBuffer *audio, GstVideoFrame *video) {
  return TRUE;
}

typedef struct {
  GstGLBaseAudioVisualizer *glav;
  GstBuffer *in_audio;
  GstVideoFrame *out_video;
} GstGLRenderCallbackParams;

static void
gst_gl_base_audio_visualizer_gl_thread_render_callback(gpointer params) {
  GstGLRenderCallbackParams *cb_params = (GstGLRenderCallbackParams *)params;
  GstGLBaseAudioVisualizerClass *klass =
      GST_GL_BASE_AUDIO_VISUALIZER_GET_CLASS(cb_params->glav);

  // inside gl thread: call virtual render function with audio and video
  if (cb_params->glav->priv->pool) {
    GstBuffer *buffer = cb_params->out_video->buffer;
    GstGLSyncMeta *sync_meta = gst_buffer_get_gl_sync_meta(buffer);
    GstVideoFrame frame;

    if (!gst_video_frame_map(&frame, &cb_params->out_video->info, buffer,
                             GST_MAP_WRITE | GST_MAP_GL)) {
      cb_params->glav->priv->gl_result = FALSE;
      return;
    }
    cb_params->glav->priv->gl_result =
        klass->gl_render(cb_params->glav, cb_params->in_audio, &frame);
    gst_video_frame_unmap(&frame);
    // Elements downstream draw into whatever is bound
    gst_gl_context_clear_framebuffer(cb_params->glav->context);
    if (sync_meta)
      gst_gl_sync_meta_set_sync_point(sync_meta, cb_params->glav->context);
    return;
  }
  cb_params->glav->priv->gl_result = klass->gl_render(
      cb_params->glav, cb_params->in_audio, cb_params->out_video);
}

static gboolean gst_gl_base_audio_visualizer_render(GstAudioVisualizer *bscope,
                                                    GstBuffer *audio,
                                                    GstVideoFrame *video) {
  GstGLBaseAudioVisualizer *glav = GST_GL_BASE_AUDIO_VISUALIZER(bscope);
  GstGLRenderCallbackParams cb_params;
  GstGLWindow *window;

  g_rec_mutex_lock(&glav->priv->context_lock);

  // wrap params into cb_params struct to pass them to the GL window/thread via
  // userdata pointer
  cb_params.glav = glav;
  cb_params.in_audio = audio;
  cb_params.out_video = video;

  /* set_context can drop it while playing */
  if (!glav->context &&
      !gst_gl_base_audio_visualizer_find_gl_context_unlocked(glav)) {
    g_rec_mutex_unlock(&glav->priv->context_lock);
    glav->priv->gl_result = FALSE;
    return TRUE;
  }

  if (glav->priv->pool &&
      GST_GL_BUFFER_POOL(glav->priv->pool)->context != glav->context) {
    /* Its textures don't exist in this context. render_queued negotiates and
     * renders the frame again. */
    g_rec_mutex_unlock(&glav->priv->context_lock);
    glav->priv->pool_outdated = TRUE;
    return TRUE;
  }

  window = gst_gl_context_get_window(glav->context);

  // dispatch render call through the gl thread
  // call is blocking, accessing audio and video params from gl thread *should*
  // be safe
  gst_gl_window_send_message(
      window,
      GST_GL_WINDOW_CB(gst_gl_base_audio_visualizer_gl_thread_render_callback),
      &cb_params);

  gst_object_unref(window);

  /* Before 1.24.4, GstAudioVisualizer only ever adds to this buffer. Each
   * frame would copy all audio since the start. */
  gst_buffer_remove_all_memory(audio);

  g_rec_mutex_unlock(&glav->priv->context_lock);

  if (glav->priv->gl_result) {
    glav->priv->n_frames++;
  } else {
    // gl error
    GST_ELEMENT_ERROR(glav, RESOURCE, NOT_FOUND,
                      (("failed to render audio visualizer")),
                      (("A GL error occurred")));
  }

  // GstAudioVisualizer keeps a lock forever if this fails. render_queued
  // checks gl_result instead.
  return TRUE;
}

static void gst_gl_base_audio_visualizer_start(GstGLBaseAudioVisualizer *glav) {
  glav->priv->n_frames = 0;
  glav->priv->dropped = 0;
  glav->priv->earliest_time = -1;
}

static void gst_gl_base_audio_visualizer_stop(GstGLBaseAudioVisualizer *glav) {
  g_rec_mutex_lock(&glav->priv->context_lock);

  if (glav->context) {
    if (glav->priv->gl_started)
      gst_gl_context_thread_add(glav->context,
                                gst_gl_base_audio_visualizer_gl_stop, glav);

    gst_object_unref(glav->context);
  }

  glav->context = NULL;
  g_rec_mutex_unlock(&glav->priv->context_lock);
}

static gboolean
_find_local_gl_context_unlocked(GstGLBaseAudioVisualizer *glav) {
  GstGLContext *context, *prev_context;
  gboolean ret;

  if (glav->context && glav->context->display == glav->display)
    return TRUE;

  context = prev_context = glav->context;
  g_rec_mutex_unlock(&glav->priv->context_lock);
  /* we need to drop the lock to query as another element may also be
   * performing a context query on us which would also attempt to take the
   * context_lock. Our query could block on the same lock in the other element.
   */
  ret = gst_gl_query_local_gl_context(GST_ELEMENT(glav), GST_PAD_SRC, &context);
  g_rec_mutex_lock(&glav->priv->context_lock);
  if (ret) {
    if (glav->context != prev_context) {
      /* we need to recheck everything since we dropped the lock and the
       * context has changed */
      if (glav->context && glav->context->display == glav->display) {
        if (context != glav->context)
          gst_clear_object(&context);
        return TRUE;
      }
    }

    /* The frames are downloaded anyway, so an unsuitable context downstream
     * doesn't matter */
    if (context->display == glav->display &&
        (gst_gl_context_get_gl_api(context) &
         GST_GL_BASE_AUDIO_VISUALIZER_GET_CLASS(glav)->supported_gl_api)) {
      glav->context = context;
      return TRUE;
    }
    if (context != glav->context)
      gst_clear_object(&context);
  }
  return FALSE;
}

static gboolean gst_gl_base_audio_visualizer_find_gl_context_unlocked(
    GstGLBaseAudioVisualizer *glav) {
  GstGLBaseAudioVisualizerClass *klass =
      GST_GL_BASE_AUDIO_VISUALIZER_GET_CLASS(glav);
  GError *error = NULL;
  gboolean new_context = FALSE;

  GST_DEBUG_OBJECT(
      glav, "attempting to find an OpenGL context, existing %" GST_PTR_FORMAT,
      glav->context);

  if (!glav->context)
    new_context = TRUE;

  if (!gst_gl_ensure_element_data(glav, &glav->display,
                                  &glav->priv->other_context))
    return FALSE;

  gst_gl_display_filter_gl_api(glav->display, klass->supported_gl_api);

  _find_local_gl_context_unlocked(glav);

  if (!glav->context) {
    GST_OBJECT_LOCK(glav->display);
    do {
      if (glav->context) {
        gst_object_unref(glav->context);
        glav->context = NULL;
      }
      /* just get a GL context.  we don't care */
      glav->context =
          gst_gl_display_get_gl_context_for_thread(glav->display, NULL);
      if (glav->context &&
          !(gst_gl_context_get_gl_api(glav->context) & klass->supported_gl_api))
        gst_clear_object(&glav->context);
      if (!glav->context) {
        if (!gst_gl_display_create_context(glav->display,
                                           glav->priv->other_context,
                                           &glav->context, &error)) {
          GST_OBJECT_UNLOCK(glav->display);
          goto context_error;
        }
      }
    } while (!gst_gl_display_add_context(glav->display, glav->context));
    GST_OBJECT_UNLOCK(glav->display);
  }
  GST_INFO_OBJECT(glav, "found OpenGL context %" GST_PTR_FORMAT, glav->context);

  if (new_context || !glav->priv->gl_started) {
    if (glav->priv->gl_started)
      gst_gl_context_thread_add(glav->context,
                                gst_gl_base_audio_visualizer_gl_stop, glav);

    {
      if ((gst_gl_context_get_gl_api(glav->context) &
           klass->supported_gl_api) == 0)
        goto unsupported_gl_api;
    }

    gst_gl_context_thread_add(glav->context,
                              gst_gl_base_audio_visualizer_gl_start, glav);

    if (!glav->priv->gl_started)
      goto error;
  }

  return TRUE;

unsupported_gl_api: {
  GstGLAPI gl_api = gst_gl_context_get_gl_api(glav->context);
  gchar *gl_api_str = gst_gl_api_to_string(gl_api);
  gchar *supported_gl_api_str = gst_gl_api_to_string(klass->supported_gl_api);
  GST_ELEMENT_ERROR(glav, RESOURCE, BUSY,
                    ("GL API's not compatible context: %s supported: %s",
                     gl_api_str, supported_gl_api_str),
                    (NULL));

  g_free(supported_gl_api_str);
  g_free(gl_api_str);
  return FALSE;
}
context_error: {
  if (error) {
    GST_ELEMENT_ERROR(glav, RESOURCE, NOT_FOUND, ("%s", error->message),
                      (NULL));
    g_clear_error(&error);
  } else {
    GST_ELEMENT_ERROR(glav, RESOURCE, NOT_FOUND, (NULL), (NULL));
  }
  if (glav->context)
    gst_object_unref(glav->context);
  glav->context = NULL;
  return FALSE;
}
error: {
  GST_ELEMENT_ERROR(glav, LIBRARY, INIT, ("Subclass failed to initialize."),
                    (NULL));
  return FALSE;
}
}

static gboolean can_share_downstream(GstGLBaseAudioVisualizer *glav,
                                     GstGLContext *context,
                                     GstBufferPool *pool) {
  GstGLContext *other = NULL;
  gboolean result = TRUE;

  if (pool && GST_IS_GL_BUFFER_POOL(pool))
    result =
        gst_gl_context_can_share(GST_GL_BUFFER_POOL(pool)->context, context);
  /* Not every element passes on the pool, tee doesn't */
  if (gst_gl_query_local_gl_context(GST_ELEMENT(glav), GST_PAD_SRC, &other) &&
      other)
    result &= gst_gl_context_can_share(other, context);
  gst_clear_object(&other);
  return result;
}

/* gldownload offers pools of DMABufs since GStreamer 1.26. Before that, a pool
 * from downstream is no better than our own. */
static gboolean downstream_pools_are_useful(void) {
  guint major, minor, micro, nano;

  gst_version(&major, &minor, &micro, &nano);
  return major > 1 || (major == 1 && minor >= 26);
}

static gboolean configure_pool(GstBufferPool *pool, GstQuery *query,
                               GstCaps *caps, guint size, guint min, guint max,
                               gboolean gl_memory) {
  GstStructure *config = gst_buffer_pool_get_config(pool);

  gst_buffer_pool_config_set_params(config, caps, size, min, max);
  gst_buffer_pool_config_add_option(config, GST_BUFFER_POOL_OPTION_VIDEO_META);
  if (gl_memory ||
      gst_query_find_allocation_meta(query, GST_GL_SYNC_META_API_TYPE, NULL))
    gst_buffer_pool_config_add_option(config,
                                      GST_BUFFER_POOL_OPTION_GL_SYNC_META);
  gst_buffer_pool_config_add_option(
      config, GST_BUFFER_POOL_OPTION_VIDEO_GL_TEXTURE_UPLOAD_META);

  return gst_buffer_pool_set_config(pool, config);
}

static gboolean
gst_gl_base_audio_visualizer_decide_allocation(GstAudioVisualizer *gstav,
                                               GstQuery *query) {
  GstGLBaseAudioVisualizer *glav = GST_GL_BASE_AUDIO_VISUALIZER(gstav);
  GstGLContext *context;
  GstBufferPool *pool = NULL;
  GstCaps *caps;
  guint min, max, size;
  gboolean update_pool, gl_memory, own_pool, configured;

  g_rec_mutex_lock(&glav->priv->context_lock);
  if (!gst_gl_base_audio_visualizer_find_gl_context_unlocked(glav)) {
    g_rec_mutex_unlock(&glav->priv->context_lock);
    return FALSE;
  }
  context = gst_object_ref(glav->context);
  g_rec_mutex_unlock(&glav->priv->context_lock);

  gst_query_parse_allocation(query, &caps, NULL);
  gl_memory = gst_caps_features_contains(gst_caps_get_features(caps, 0),
                                         GST_CAPS_FEATURE_MEMORY_GL_MEMORY);

  if (gst_query_get_n_allocation_pools(query) > 0) {
    gst_query_parse_nth_allocation_pool(query, 0, &pool, &size, &min, &max);

    update_pool = TRUE;
  } else {
    GstVideoInfo vinfo;

    gst_video_info_init(&vinfo);
    gst_video_info_from_caps(&vinfo, caps);
    size = vinfo.size;
    min = max = 0;
    update_pool = FALSE;
  }

  if (gl_memory && !can_share_downstream(glav, context, pool)) {
    /* The same texture name would be a different texture there */
    GST_ELEMENT_ERROR(glav, RESOURCE, SETTINGS,
                      ("The OpenGL context downstream can't share textures "
                       "with projectM, which needs " PROJECTM_GL_NAME ". Set "
                       "GST_GL_API=" PROJECTM_GL_API " or use system memory."),
                      (NULL));
    gst_clear_object(&pool);
    gst_object_unref(context);
    return FALSE;
  }

  /* GL memory needs textures of the context that we render in. A pool from
   * downstream that has it is kept, gldownload exports its textures as DMABuf.
   */
  own_pool = !pool || !GST_IS_GL_BUFFER_POOL(pool);
  if (!own_pool && gl_memory) {
    if (!downstream_pools_are_useful()) {
      own_pool = TRUE;
    } else if (GST_GL_BUFFER_POOL(pool)->context != context) {
      GST_INFO_OBJECT(glav,
                      "not using %" GST_PTR_FORMAT
                      ", its context %" GST_PTR_FORMAT
                      " is not %" GST_PTR_FORMAT " that we render in",
                      pool, GST_GL_BUFFER_POOL(pool)->context, context);
      own_pool = TRUE;
    }
  }
  if (own_pool) {
    gst_clear_object(&pool);
    pool = gst_gl_buffer_pool_new(context);
  }
  configured = configure_pool(pool, query, caps, size, min, max, gl_memory);
  if (!configured && gl_memory && !own_pool) {
    /* It is in use and keeps the caps that it has */
    GST_INFO_OBJECT(glav,
                    "not using %" GST_PTR_FORMAT
                    ", it can't be configured for %" GST_PTR_FORMAT,
                    pool, caps);
    gst_object_unref(pool);
    pool = gst_gl_buffer_pool_new(context);
    configured = configure_pool(pool, query, caps, size, min, max, gl_memory);
  }
  if (!configured && gl_memory) {
    /* It couldn't be activated for the first frame either */
    GST_ERROR_OBJECT(glav,
                     "can't configure %" GST_PTR_FORMAT " for %" GST_PTR_FORMAT,
                     pool, caps);
    gst_object_unref(pool);
    gst_object_unref(context);
    return FALSE;
  }

  gst_object_replace((GstObject **)&glav->priv->pool,
                     gl_memory ? GST_OBJECT(pool) : NULL);

  if (update_pool)
    gst_query_set_nth_allocation_pool(query, 0, pool, size, min, max);
  else
    gst_query_add_allocation_pool(query, pool, size, min, max);

  gst_object_unref(pool);
  gst_object_unref(context);

  return TRUE;
}

static GstStateChangeReturn
gst_gl_base_audio_visualizer_change_state(GstElement *element,
                                          GstStateChange transition) {
  GstGLBaseAudioVisualizer *glav = GST_GL_BASE_AUDIO_VISUALIZER(element);
  GstStateChangeReturn ret = GST_STATE_CHANGE_SUCCESS;

  GST_DEBUG_OBJECT(
      glav, "changing state: %s => %s",
      gst_element_state_get_name(GST_STATE_TRANSITION_CURRENT(transition)),
      gst_element_state_get_name(GST_STATE_TRANSITION_NEXT(transition)));

  if (transition == GST_STATE_CHANGE_NULL_TO_READY) {
    /* Other elements may create the first context. Tell them early that it has
     * to be one that projectM can use. */
    g_rec_mutex_lock(&glav->priv->context_lock);
    if (gst_gl_ensure_element_data(glav, &glav->display,
                                   &glav->priv->other_context))
      gst_gl_display_filter_gl_api(
          glav->display,
          GST_GL_BASE_AUDIO_VISUALIZER_GET_CLASS(glav)->supported_gl_api);
    g_rec_mutex_unlock(&glav->priv->context_lock);
  }

  ret = GST_ELEMENT_CLASS(parent_class)->change_state(element, transition);
  if (ret == GST_STATE_CHANGE_FAILURE)
    return ret;

  switch (transition) {
  case GST_STATE_CHANGE_PAUSED_TO_READY:
    gst_gl_base_audio_visualizer_clear_audio(glav);
    gst_clear_object(&glav->priv->pool);
    /* The next run starts over with the current properties */
    gst_gl_base_audio_visualizer_stop(glav);
    break;
  case GST_STATE_CHANGE_READY_TO_NULL:
    g_rec_mutex_lock(&glav->priv->context_lock);
    gst_clear_object(&glav->priv->other_context);
    gst_clear_object(&glav->display);
    g_rec_mutex_unlock(&glav->priv->context_lock);
    break;
  default:
    break;
  }

  return ret;
}
