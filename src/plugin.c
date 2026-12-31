#include <projectM-4/parameters.h>
#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#ifdef USE_GLEW
#include <GL/glew.h>
#endif
#include <gst/gl/gstglfuncs.h>
#include <math.h>
#include <string.h>

#include <gst/gst.h>
#include <gst/pbutils/gstaudiovisualizer.h>

#include <projectM-4/projectM.h>

#include "caps.h"
#include "config.h"
#include "debug.h"
#include "enums.h"
#include "gstglbaseaudiovisualizer.h"
#include "plugin.h"
#include "projectm.h"

GST_DEBUG_CATEGORY_STATIC(gst_projectm_debug);
#define GST_CAT_DEFAULT gst_projectm_debug

struct _GstProjectMPrivate {
  GLenum gl_format;
  projectm_handle handle;

  GstClockTime last_pts;
  GstClockTime time; // never goes backwards

  // Offscreen render target. Headless GL contexts (EGL surfaceless) have no
  // default framebuffer to draw to.
  GLuint fbo[2]; // what projectM renders, and the same upside down
  GLuint fbo_texture[2];
  size_t fbo_width;
  size_t fbo_height;
  GLuint nv12_program[2]; // brightness and color
  GLuint nv12_vao;
  void(GSTGLAPI *bind_sampler)(GLuint unit, GLuint sampler);
};

G_DEFINE_TYPE_WITH_CODE(GstProjectM, gst_projectm,
                        GST_TYPE_GL_BASE_AUDIO_VISUALIZER,
                        G_ADD_PRIVATE(GstProjectM)
                            GST_DEBUG_CATEGORY_INIT(gst_projectm_debug,
                                                    "gstprojectm", 0,
                                                    "Plugin Root"));

void gst_projectm_set_property(GObject *object, guint property_id,
                               const GValue *value, GParamSpec *pspec) {
  GstProjectM *plugin = GST_PROJECTM(object);

  const gchar *property_name = g_param_spec_get_name(pspec);
  GST_DEBUG_OBJECT(plugin, "set-property <%s>", property_name);

  switch (property_id) {
  case PROP_PRESET_PATH:
    g_free(plugin->preset_path);
    plugin->preset_path = g_strdup(g_value_get_string(value));
    break;
  case PROP_TEXTURE_DIR_PATH:
    g_free(plugin->texture_dir_path);
    plugin->texture_dir_path = g_strdup(g_value_get_string(value));
    break;
  case PROP_BEAT_SENSITIVITY:
    plugin->beat_sensitivity = g_value_get_float(value);
    break;
  case PROP_HARD_CUT_DURATION:
    plugin->hard_cut_duration = g_value_get_double(value);
    break;
  case PROP_HARD_CUT_ENABLED:
    plugin->hard_cut_enabled = g_value_get_boolean(value);
    break;
  case PROP_HARD_CUT_SENSITIVITY:
    plugin->hard_cut_sensitivity = g_value_get_float(value);
    break;
  case PROP_SOFT_CUT_DURATION:
    plugin->soft_cut_duration = g_value_get_double(value);
    break;
  case PROP_PRESET_DURATION:
    plugin->preset_duration = g_value_get_double(value);
    break;
  case PROP_MESH_SIZE: {
    const gchar *meshSizeStr = g_value_get_string(value);
    gint width, height;

    gchar **parts = g_strsplit(meshSizeStr, ",", 2);

    if (parts && g_strv_length(parts) == 2) {
      width = atoi(parts[0]);
      height = atoi(parts[1]);

      plugin->mesh_width = width;
      plugin->mesh_height = height;
    }
    g_strfreev(parts);
  } break;
  case PROP_ASPECT_CORRECTION:
    plugin->aspect_correction = g_value_get_boolean(value);
    break;
  case PROP_EASTER_EGG:
    plugin->easter_egg = g_value_get_float(value);
    break;
  case PROP_PRESET_LOCKED:
    plugin->preset_locked = g_value_get_boolean(value);
    break;
  case PROP_ENABLE_PLAYLIST:
    plugin->enable_playlist = g_value_get_boolean(value);
    break;
  case PROP_SHUFFLE_PRESETS:
    plugin->shuffle_presets = g_value_get_boolean(value);
    break;
  default:
    G_OBJECT_WARN_INVALID_PROPERTY_ID(object, property_id, pspec);
    break;
  }
}

void gst_projectm_get_property(GObject *object, guint property_id,
                               GValue *value, GParamSpec *pspec) {
  GstProjectM *plugin = GST_PROJECTM(object);

  const gchar *property_name = g_param_spec_get_name(pspec);
  GST_DEBUG_OBJECT(plugin, "get-property <%s>", property_name);

  switch (property_id) {
  case PROP_PRESET_PATH:
    g_value_set_string(value, plugin->preset_path);
    break;
  case PROP_TEXTURE_DIR_PATH:
    g_value_set_string(value, plugin->texture_dir_path);
    break;
  case PROP_BEAT_SENSITIVITY:
    g_value_set_float(value, plugin->beat_sensitivity);
    break;
  case PROP_HARD_CUT_DURATION:
    g_value_set_double(value, plugin->hard_cut_duration);
    break;
  case PROP_HARD_CUT_ENABLED:
    g_value_set_boolean(value, plugin->hard_cut_enabled);
    break;
  case PROP_HARD_CUT_SENSITIVITY:
    g_value_set_float(value, plugin->hard_cut_sensitivity);
    break;
  case PROP_SOFT_CUT_DURATION:
    g_value_set_double(value, plugin->soft_cut_duration);
    break;
  case PROP_PRESET_DURATION:
    g_value_set_double(value, plugin->preset_duration);
    break;
  case PROP_MESH_SIZE: {
    gchar *meshSizeStr =
        g_strdup_printf("%lu,%lu", plugin->mesh_width, plugin->mesh_height);
    g_value_set_string(value, meshSizeStr);
    g_free(meshSizeStr);
    break;
  }
  case PROP_ASPECT_CORRECTION:
    g_value_set_boolean(value, plugin->aspect_correction);
    break;
  case PROP_EASTER_EGG:
    g_value_set_float(value, plugin->easter_egg);
    break;
  case PROP_PRESET_LOCKED:
    g_value_set_boolean(value, plugin->preset_locked);
    break;
  case PROP_ENABLE_PLAYLIST:
    g_value_set_boolean(value, plugin->enable_playlist);
    break;
  case PROP_SHUFFLE_PRESETS:
    g_value_set_boolean(value, plugin->shuffle_presets);
    break;
  default:
    G_OBJECT_WARN_INVALID_PROPERTY_ID(object, property_id, pspec);
    break;
  }
}

static void gst_projectm_init(GstProjectM *plugin) {
  plugin->priv = gst_projectm_get_instance_private(plugin);

  // Set default values for properties
  plugin->preset_path = DEFAULT_PRESET_PATH;
  plugin->texture_dir_path = DEFAULT_TEXTURE_DIR_PATH;
  plugin->beat_sensitivity = DEFAULT_BEAT_SENSITIVITY;
  plugin->hard_cut_duration = DEFAULT_HARD_CUT_DURATION;
  plugin->hard_cut_enabled = DEFAULT_HARD_CUT_ENABLED;
  plugin->hard_cut_sensitivity = DEFAULT_HARD_CUT_SENSITIVITY;
  plugin->soft_cut_duration = DEFAULT_SOFT_CUT_DURATION;
  plugin->preset_duration = DEFAULT_PRESET_DURATION;
  plugin->enable_playlist = DEFAULT_ENABLE_PLAYLIST;
  plugin->shuffle_presets = DEFAULT_SHUFFLE_PRESETS;

  const gchar *meshSizeStr = DEFAULT_MESH_SIZE;
  gint width, height;

  gchar **parts = g_strsplit(meshSizeStr, ",", 2);

  if (parts && g_strv_length(parts) == 2) {
    width = atoi(parts[0]);
    height = atoi(parts[1]);

    plugin->mesh_width = width;
    plugin->mesh_height = height;

    g_strfreev(parts);
  }

  plugin->aspect_correction = DEFAULT_ASPECT_CORRECTION;
  plugin->easter_egg = DEFAULT_EASTER_EGG;
  plugin->preset_locked = DEFAULT_PRESET_LOCKED;
  plugin->priv->handle = NULL;
}

static void gst_projectm_finalize(GObject *object) {
  GstProjectM *plugin = GST_PROJECTM(object);
  g_free(plugin->preset_path);
  g_free(plugin->texture_dir_path);
  G_OBJECT_CLASS(gst_projectm_parent_class)->finalize(object);
}

static void delete_fbo(GstProjectM *plugin, const GstGLFuncs *gl) {
  if (plugin->priv->fbo[0]) {
    gl->DeleteFramebuffers(2, plugin->priv->fbo);
    gl->DeleteTextures(2, plugin->priv->fbo_texture);
    plugin->priv->fbo[0] = 0;
  }
}

#ifdef PROJECTM_GLES
#define GLSL_HEADER "#version 300 es\nprecision highp float;\n"
#else
#define GLSL_HEADER "#version 330 core\n"
#endif

// Converts what projectM rendered, which is upside down, to NV12
static const char *nv12_vertex_shader = GLSL_HEADER
    "void main() {\n"
    "  gl_Position = vec4(gl_VertexID == 1 ? 3.0 : -1.0,\n"
    "                     gl_VertexID == 2 ? 3.0 : -1.0, 0.0, 1.0);\n"
    "}\n";
static const char *nv12_fragment_shader[2] = {
    GLSL_HEADER
    "uniform sampler2D image;\n"
    "uniform vec3 weights;\n"
    "uniform vec4 range;\n"
    "out float luma;\n"
    "void main() {\n"
    "  ivec2 pos = ivec2(gl_FragCoord.xy);\n"
    "  pos.y = textureSize(image, 0).y - 1 - pos.y;\n"
    "  luma = range.x + range.y * dot(texelFetch(image, pos, 0).rgb, "
    "weights);\n"
    "}\n",
    // A color sample covers two by two pixels. It either belongs to the middle
    // of them, or in one or both directions to the first one.
    GLSL_HEADER
    "uniform sampler2D image;\n"
    "uniform vec3 weights;\n"
    "uniform vec4 range;\n"
    "uniform vec3 across;\n"
    "uniform vec3 down;\n"
    "out vec2 chroma;\n"
    "void main() {\n"
    "  ivec2 size = textureSize(image, 0);\n"
    "  vec3 rgb = vec3(0.0);\n"
    "  for (int y = -1; y <= 1; y++) {\n"
    "    for (int x = -1; x <= 1; x++) {\n"
    "      ivec2 pos = 2 * ivec2(gl_FragCoord.xy) + ivec2(x, y);\n"
    "      pos = clamp(pos, ivec2(0), size - 1);\n"
    "      pos.y = size.y - 1 - pos.y;\n"
    "      rgb += across[x + 1] * down[y + 1] * texelFetch(image, pos, "
    "0).rgb;\n"
    "    }\n"
    "  }\n"
    "  chroma = range.z + range.w * 0.5 * (rgb.br - dot(rgb, weights)) /\n"
    "                         (1.0 - weights.br);\n"
    "}\n"};

static GLuint compile_shader(GstProjectM *plugin, const GstGLFuncs *gl,
                             GLenum type, const char *source) {
  GLuint shader = gl->CreateShader(type);
  GLint ok = 0;
  gl->ShaderSource(shader, 1, &source, NULL);
  gl->CompileShader(shader);
  gl->GetShaderiv(shader, GL_COMPILE_STATUS, &ok);
  if (!ok) {
    gchar log[1024] = "";
    gl->GetShaderInfoLog(shader, sizeof(log), NULL, log);
    GST_ERROR_OBJECT(plugin, "Can't compile the NV12 shader: %s", log);
  }
  return shader;
}

static gboolean ensure_nv12(GstProjectM *plugin, const GstGLFuncs *gl) {
  if (plugin->priv->nv12_vao)
    return TRUE;
  gboolean linked = TRUE;
  for (gint i = 0; i < 2; i++) {
    GLuint program = gl->CreateProgram();
    GLuint vertex =
        compile_shader(plugin, gl, GL_VERTEX_SHADER, nv12_vertex_shader);
    GLuint fragment =
        compile_shader(plugin, gl, GL_FRAGMENT_SHADER, nv12_fragment_shader[i]);
    GLint ok = 0;
    gl->AttachShader(program, vertex);
    gl->AttachShader(program, fragment);
    gl->LinkProgram(program);
    gl->GetProgramiv(program, GL_LINK_STATUS, &ok);
    linked &= ok != 0;
    gl->DeleteShader(vertex);
    gl->DeleteShader(fragment);
    plugin->priv->nv12_program[i] = program;
  }
  gl->GenVertexArrays(1, &plugin->priv->nv12_vao);
  plugin->priv->bind_sampler = gst_gl_context_get_proc_address(
      GST_GL_BASE_AUDIO_VISUALIZER(plugin)->context, "glBindSampler");
  linked &= plugin->priv->bind_sampler != NULL;
  return linked;
}

// How much the pixel before, the first and the second one count
static void set_chroma_site(const GstGLFuncs *gl, GLint location,
                            gboolean cosited) {
  if (cosited)
    gl->Uniform3f(location, 0.25, 0.5, 0.25);
  else
    gl->Uniform3f(location, 0, 0.5, 0.5);
}

// Draws what projectM rendered into the two textures of an NV12 frame
static void draw_nv12(GstProjectM *plugin, const GstGLFuncs *gl,
                      GstVideoFrame *video) {
  // projectM expects to find the state as it left it
  static const GLenum caps[] = {GL_BLEND, GL_DEPTH_TEST, GL_CULL_FACE,
                                GL_SCISSOR_TEST};
  GLboolean enabled[G_N_ELEMENTS(caps)];
  GLint viewport[4], unit, texture, sampler, vao, program;
  const GstVideoInfo *info = &video->info;
  gdouble red = 0.2126, blue = 0.0722;
  gint offset[GST_VIDEO_MAX_COMPONENTS], scale[GST_VIDEO_MAX_COMPONENTS];

  gst_video_color_matrix_get_Kr_Kb(info->colorimetry.matrix, &red, &blue);
  gst_video_color_range_offsets(info->colorimetry.range, info->finfo, offset,
                                scale);

  for (guint i = 0; i < G_N_ELEMENTS(caps); i++) {
    enabled[i] = gl->IsEnabled(caps[i]);
    gl->Disable(caps[i]);
  }
  gl->GetIntegerv(GL_VIEWPORT, viewport);
  gl->GetIntegerv(GL_CURRENT_PROGRAM, &program);
  gl->GetIntegerv(GL_VERTEX_ARRAY_BINDING, &vao);
  gl->GetIntegerv(GL_ACTIVE_TEXTURE, &unit);
  gl->ActiveTexture(GL_TEXTURE0);
  gl->GetIntegerv(GL_TEXTURE_BINDING_2D, &texture);
  gl->GetIntegerv(GL_SAMPLER_BINDING, &sampler);

  gl->BindTexture(GL_TEXTURE_2D, plugin->priv->fbo_texture[0]);
  // A sampler would override the filter of the texture
  plugin->priv->bind_sampler(0, 0);
  gl->BindVertexArray(plugin->priv->nv12_vao);
  gl->BindFramebuffer(GL_FRAMEBUFFER, plugin->priv->fbo[1]);
  for (gint i = 0; i < 2; i++) {
    gl->FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                             GL_TEXTURE_2D,
                             *(guint *)GST_VIDEO_FRAME_PLANE_DATA(video, i), 0);
    gl->Viewport(0, 0, GST_VIDEO_FRAME_COMP_WIDTH(video, i),
                 GST_VIDEO_FRAME_COMP_HEIGHT(video, i));
    const GLuint nv12 = plugin->priv->nv12_program[i];
    gl->UseProgram(nv12);
    gl->Uniform3f(gl->GetUniformLocation(nv12, "weights"), red, 1 - red - blue,
                  blue);
    gl->Uniform4f(gl->GetUniformLocation(nv12, "range"), offset[0] / 255.0,
                  scale[0] / 255.0, offset[1] / 255.0, scale[1] / 255.0);
    if (i == 1) {
      set_chroma_site(gl, gl->GetUniformLocation(nv12, "across"),
                      info->chroma_site & GST_VIDEO_CHROMA_SITE_H_COSITED);
      set_chroma_site(gl, gl->GetUniformLocation(nv12, "down"),
                      info->chroma_site & GST_VIDEO_CHROMA_SITE_V_COSITED);
    }
    gl->DrawArrays(GL_TRIANGLES, 0, 3);
  }
  // A texture that stays attached outlives its buffer
  gl->FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D,
                           0, 0);

  gl->UseProgram(program);
  gl->BindVertexArray(vao);
  plugin->priv->bind_sampler(0, sampler);
  gl->BindTexture(GL_TEXTURE_2D, texture);
  gl->ActiveTexture(unit);
  gl->Viewport(viewport[0], viewport[1], viewport[2], viewport[3]);
  for (guint i = 0; i < G_N_ELEMENTS(caps); i++) {
    if (enabled[i])
      gl->Enable(caps[i]);
  }
}

static gboolean ensure_fbo(GstProjectM *plugin, const GstGLFuncs *gl,
                           size_t width, size_t height) {
  GLint max_size = 0;
  gboolean complete = TRUE;

  if (plugin->priv->fbo[0] && plugin->priv->fbo_width == width &&
      plugin->priv->fbo_height == height) {
    return TRUE;
  }
  delete_fbo(plugin, gl);

  gl->GetIntegerv(GL_MAX_TEXTURE_SIZE, &max_size);
  if (MAX(width, height) > (size_t)max_size) {
    GST_ERROR_OBJECT(plugin, "Frames can't be larger than %d pixels", max_size);
    return FALSE;
  }

  gl->GenTextures(2, plugin->priv->fbo_texture);
  gl->GenFramebuffers(2, plugin->priv->fbo);
  for (gint i = 0; i < 2; i++) {
    gl->BindTexture(GL_TEXTURE_2D, plugin->priv->fbo_texture[i]);
    // No alpha channel, projectM leaves random values in it
    gl->TexImage2D(GL_TEXTURE_2D, 0, GL_RGB8, width, height, 0, GL_RGB,
                   GL_UNSIGNED_BYTE, NULL);
    gl->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    gl->BindTexture(GL_TEXTURE_2D, 0);
    gl->BindFramebuffer(GL_FRAMEBUFFER, plugin->priv->fbo[i]);
    gl->FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                             GL_TEXTURE_2D, plugin->priv->fbo_texture[i], 0);
    complete &=
        gl->CheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
  }
  if (!complete) {
    GST_ERROR_OBJECT(plugin, "Offscreen framebuffer is incomplete");
    delete_fbo(plugin, gl);
    return FALSE;
  }
  plugin->priv->fbo_width = width;
  plugin->priv->fbo_height = height;
  return TRUE;
}

static void gst_projectm_gl_stop(GstGLBaseAudioVisualizer *src) {
  GstProjectM *plugin = GST_PROJECTM(src);
  const GstGLFuncs *gl = src->context->gl_vtable;

  delete_fbo(plugin, gl);
  if (plugin->priv->nv12_vao) {
    gl->DeleteVertexArrays(1, &plugin->priv->nv12_vao);
    gl->DeleteProgram(plugin->priv->nv12_program[0]);
    gl->DeleteProgram(plugin->priv->nv12_program[1]);
    plugin->priv->nv12_vao = 0;
  }
  if (plugin->priv->handle) {
    GST_DEBUG_OBJECT(plugin, "Destroying ProjectM instance");
    // The playlist has callbacks registered with the instance
    g_clear_pointer(&plugin->playlist, projectm_playlist_destroy);
    projectm_destroy(plugin->priv->handle);
    plugin->priv->handle = NULL;
  }
}

void gst_projectm_post_preset_switched(GstProjectM *plugin, const gchar *preset,
                                       guint index, gboolean is_hard_cut) {
  // File names can be any bytes, but GStreamer drops strings that aren't UTF-8
  gchar *valid = preset && !g_utf8_validate(preset, -1, NULL)
                     ? g_utf8_make_valid(preset, -1)
                     : NULL;
  // The time of the frame that is being rendered. The first preset is loaded
  // before there is one.
  GstStructure *structure =
      gst_structure_new("projectm-preset-switched", "preset", G_TYPE_STRING,
                        valid ? valid : preset, "index", G_TYPE_UINT, index,
                        "hard-cut", G_TYPE_BOOLEAN, is_hard_cut, "timestamp",
                        GST_TYPE_CLOCK_TIME, plugin->priv->last_pts, NULL);

  gst_element_post_message(
      GST_ELEMENT(plugin),
      gst_message_new_element(GST_OBJECT(plugin), structure));
  g_free(valid);
}

static gboolean gst_projectm_gl_start(GstGLBaseAudioVisualizer *glav) {
  // Cast the audio visualizer to the ProjectM plugin
  GstProjectM *plugin = GST_PROJECTM(glav);

#ifdef USE_GLEW
  GST_DEBUG_OBJECT(plugin, "Initializing GLEW");
  GLenum err = glewInit();
  if (GLEW_OK != err) {
    GST_ERROR_OBJECT(plugin, "GLEW initialization failed");
    return FALSE;
  }
#endif

  // Check if ProjectM instance exists, and create if not
  if (!plugin->priv->handle) {
    // Create ProjectM instance
    plugin->priv->last_pts = GST_CLOCK_TIME_NONE;
    plugin->priv->time = 0;
    plugin->priv->handle = projectm_init(plugin);
    if (!plugin->priv->handle) {
#ifdef PROJECTM_GLES
      GST_ERROR_OBJECT(plugin,
                       "ProjectM could not be initialized. This plugin was "
                       "built for a projectM that uses OpenGL ES.");
#else
      GST_ERROR_OBJECT(plugin,
                       "ProjectM could not be initialized. If it was built "
                       "with ENABLE_GLES, build this plugin with "
                       "-DPROJECTM_GLES=ON.");
#endif
      return FALSE;
    }
    gl_error_handler(glav->context, plugin);
  }

  return TRUE;
}

static gboolean gst_projectm_setup(GstGLBaseAudioVisualizer *glav) {
  GstAudioVisualizer *bscope = GST_AUDIO_VISUALIZER(glav);
  GstProjectM *plugin = GST_PROJECTM(glav);

  // Calculate depth based on pixel stride and bits
  gint depth = bscope->vinfo.finfo->pixel_stride[0] *
               ((bscope->vinfo.finfo->bits >= 8) ? 8 : 1);

  // GstAudioVisualizer already set req_spf to the samples covered by one frame.
  // Asking for a different amount makes it output frames at the wrong rate.

  // get GStreamer video format and map it to the corresponding OpenGL pixel
  // format
  const GstVideoFormat video_format = GST_VIDEO_INFO_FORMAT(&bscope->vinfo);

  // TODO: why is the reversed byte order needed when copying pixel data from
  // OpenGL ?
  switch (video_format) {
  case GST_VIDEO_FORMAT_ABGR:
    plugin->priv->gl_format = GL_RGBA;
    break;

  case GST_VIDEO_FORMAT_NV12:
  case GST_VIDEO_FORMAT_RGBA:
    // Only in GL memory, nothing is copied
    break;

  default:
    GST_ERROR_OBJECT(plugin, "Unsupported video format: %d", video_format);
    return FALSE;
  }

  // Log audio info
  GST_DEBUG_OBJECT(
      glav, "Audio Information <Channels: %d, SampleRate: %d, Description: %s>",
      bscope->ainfo.channels, bscope->ainfo.rate,
      bscope->ainfo.finfo->description);

  // Log video info
  GST_DEBUG_OBJECT(glav,
                   "Video Information <Dimensions: %dx%d, FPS: %d/%d, Depth: "
                   "%dbit, SamplesPerFrame: %d>",
                   GST_VIDEO_INFO_WIDTH(&bscope->vinfo),
                   GST_VIDEO_INFO_HEIGHT(&bscope->vinfo), bscope->vinfo.fps_n,
                   bscope->vinfo.fps_d, depth, bscope->req_spf);

  return TRUE;
}

// Timestamps go backwards when seeking. projectM's beat detection doesn't
// recover from that, so only pass on the time between frames.
static double advance_time(GstProjectM *plugin, GstVideoFrame *frame) {
  const GstClockTime pts = GST_BUFFER_PTS(frame->buffer);
  const GstClockTime last_pts = plugin->priv->last_pts;

  if (GST_CLOCK_TIME_IS_VALID(pts) && GST_CLOCK_TIME_IS_VALID(last_pts)) {
    const GstClockTime elapsed =
        pts > last_pts ? pts - last_pts
                       : gst_util_uint64_scale(GST_SECOND, frame->info.fps_d,
                                               frame->info.fps_n);
    plugin->priv->time += elapsed;
  }
  if (GST_CLOCK_TIME_IS_VALID(pts))
    plugin->priv->last_pts = pts;

  // Presets end when the difference between two times reaches their duration.
  // Timestamps are rounded to nanoseconds, so that can be just too short, which
  // makes them a frame late. Fractions of a power of two hide the rounding,
  // and a double holds them exactly.
  return gst_util_uint64_scale_round(plugin->priv->time, PROJECTM_TIME_STEPS,
                                     GST_SECOND) /
         (double)PROJECTM_TIME_STEPS;
}

static void add_float_samples(GstProjectM *plugin, const gfloat *data,
                              guint samples) {
  gfloat *clean = NULL;

  // A single NaN would stop projectM from reacting to the audio for good
  for (guint i = 0; i < samples * 2; i++) {
    if (!isfinite(data[i])) {
      if (!clean) {
        clean = g_new(gfloat, samples * 2);
        memcpy(clean, data, samples * 2 * sizeof(gfloat));
      }
      clean[i] = 0;
    }
  }
  projectm_pcm_add_float(plugin->priv->handle, clean ? clean : data, samples,
                         PROJECTM_STEREO);
  g_free(clean);
}

// TODO: CLEANUP & ADD DEBUGGING
static gboolean gst_projectm_render(GstGLBaseAudioVisualizer *glav,
                                    GstBuffer *audio, GstVideoFrame *video) {
  GstProjectM *plugin = GST_PROJECTM(glav);

  GstMapInfo audioMap;
  gboolean result = TRUE;

  // get current gst (PTS) time and set projectM time
  projectm_set_frame_time(plugin->priv->handle, advance_time(plugin, video));

  // AUDIO
  gst_buffer_map(audio, &audioMap, GST_MAP_READ);

  // GST_DEBUG_OBJECT(plugin, "Audio Samples: %u, Offset: %lu, Offset End: %lu,
  // Sample Rate: %d, FPS: %d, Required Samples Per Frame: %d",
  //                  audioMap.size / 8, audio->offset, audio->offset_end,
  //                  bscope->ainfo.rate, bscope->vinfo.fps_n, bscope->req_spf);

  const GstAudioInfo *ainfo = &GST_AUDIO_VISUALIZER(glav)->ainfo;
  const guint samples = audioMap.size / GST_AUDIO_INFO_BPF(ainfo);

  if (GST_AUDIO_INFO_FORMAT(ainfo) == GST_AUDIO_FORMAT_F32) {
    add_float_samples(plugin, (const gfloat *)audioMap.data, samples);
  } else {
    projectm_pcm_add_int16(plugin->priv->handle, (const gint16 *)audioMap.data,
                           samples, PROJECTM_STEREO);
  }

  // GST_DEBUG_OBJECT(plugin, "Audio Data: %d %d %d %d", ((gint16
  // *)audioMap.data)[100], ((gint16 *)audioMap.data)[101], ((gint16
  // *)audioMap.data)[102], ((gint16 *)audioMap.data)[103]);

  // VIDEO
  const GstGLFuncs *glFunctions = glav->context->gl_vtable;

  const size_t width = GST_VIDEO_FRAME_WIDTH(video);
  const size_t height = GST_VIDEO_FRAME_HEIGHT(video);
  size_t window_width, window_height;

  projectm_set_fps(plugin->priv->handle,
                   MAX(1, gst_util_uint64_scale_round(1, video->info.fps_n,
                                                      video->info.fps_d)));

  // The caps can change while playing. The size has to match the frame, or
  // ReadPixels writes past the end of it.
  projectm_get_window_size(plugin->priv->handle, &window_width, &window_height);
  if (window_width != width || window_height != height) {
    projectm_set_window_size(plugin->priv->handle, width, height);
  }

  if (!ensure_fbo(plugin, glFunctions, width, height)) {
    gst_buffer_unmap(audio, &audioMap);
    return FALSE;
  }
  projectm_opengl_render_frame_fbo(plugin->priv->handle, plugin->priv->fbo[0]);
  result = gl_error_handler(glav->context, plugin);

  const gboolean gl_memory = (video->map[0].flags & GST_MAP_GL) != 0;
  if (gl_memory && GST_VIDEO_FRAME_FORMAT(video) == GST_VIDEO_FORMAT_NV12) {
    gst_buffer_unmap(audio, &audioMap);
    if (!ensure_nv12(plugin, glFunctions))
      return FALSE;
    draw_nv12(plugin, glFunctions, video);
    return gl_error_handler(glav->context, plugin) && result;
  }

  // OpenGL returns the bottom row first, GStreamer expects the top row
  glFunctions->BindFramebuffer(GL_READ_FRAMEBUFFER, plugin->priv->fbo[0]);
  glFunctions->BindFramebuffer(GL_DRAW_FRAMEBUFFER, plugin->priv->fbo[1]);
  glFunctions->FramebufferTexture2D(
      GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D,
      gl_memory ? *(guint *)GST_VIDEO_FRAME_PLANE_DATA(video, 0)
                : plugin->priv->fbo_texture[1],
      0);
  glFunctions->BlitFramebuffer(0, 0, width, height, 0, height, width, 0,
                               GL_COLOR_BUFFER_BIT, GL_NEAREST);
  if (gl_memory) {
    // A texture that stays attached outlives its buffer
    glFunctions->FramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                                      GL_TEXTURE_2D, 0, 0);
  } else {
    glFunctions->BindFramebuffer(GL_READ_FRAMEBUFFER, plugin->priv->fbo[1]);
#ifdef PROJECTM_GLES
    // OpenGL ES can only return the bytes in the opposite order
    guint32 *pixels = (guint32 *)GST_VIDEO_FRAME_PLANE_DATA(video, 0);
    glFunctions->ReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE,
                            pixels);
    for (size_t i = 0; i < width * height; i++)
      pixels[i] = GUINT32_SWAP_LE_BE(pixels[i]);
#else
    glFunctions->ReadPixels(0, 0, width, height, plugin->priv->gl_format,
                            GL_UNSIGNED_INT_8_8_8_8,
                            (guint8 *)GST_VIDEO_FRAME_PLANE_DATA(video, 0));
#endif
  }

  result = gl_error_handler(glav->context, plugin) && result;
  gst_buffer_unmap(audio, &audioMap);

  // GST_DEBUG_OBJECT(plugin, "Video Data: %d %d\n",
  // GST_VIDEO_FRAME_N_PLANES(video), ((uint8_t
  // *)(GST_VIDEO_FRAME_PLANE_DATA(video, 0)))[0]);

  // GST_DEBUG_OBJECT(plugin, "Rendered one frame");

  return result;
}

static void gst_projectm_class_init(GstProjectMClass *klass) {
  GObjectClass *gobject_class = (GObjectClass *)klass;
  GstElementClass *element_class = (GstElementClass *)klass;
  GstGLBaseAudioVisualizerClass *scope_class =
      GST_GL_BASE_AUDIO_VISUALIZER_CLASS(klass);

  // Setup audio and video caps
  const gchar *audio_sink_caps = get_audio_sink_cap(0);
  const gchar *video_src_caps = get_video_src_cap(0);

  gst_element_class_add_pad_template(
      GST_ELEMENT_CLASS(klass),
      gst_pad_template_new("src", GST_PAD_SRC, GST_PAD_ALWAYS,
                           gst_caps_from_string(video_src_caps)));
  gst_element_class_add_pad_template(
      GST_ELEMENT_CLASS(klass),
      gst_pad_template_new("sink", GST_PAD_SINK, GST_PAD_ALWAYS,
                           gst_caps_from_string(audio_sink_caps)));

  gst_element_class_set_static_metadata(
      GST_ELEMENT_CLASS(klass), "ProjectM Visualizer", "Generic",
      PACKAGE_DESCRIPTION,
      "AnomieVision <anomievision@gmail.com> | Tristan Charpentier "
      "<tristan_charpentier@hotmail.com>");

  // Setup properties
  gobject_class->set_property = gst_projectm_set_property;
  gobject_class->get_property = gst_projectm_get_property;

  g_object_class_install_property(
      gobject_class, PROP_PRESET_PATH,
      g_param_spec_string(
          "preset", "Preset",
          "Path to a preset file or a directory of presets. Directories are "
          "searched recursively and need enable-playlist=true. Without "
          "preset-duration the first preset is kept for good.",
          DEFAULT_PRESET_PATH, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS));

  g_object_class_install_property(
      gobject_class, PROP_TEXTURE_DIR_PATH,
      g_param_spec_string("texture-dir", "Texture Directory",
                          "Sets the path to the directory containing textures "
                          "used in the visualizer.",
                          DEFAULT_TEXTURE_DIR_PATH,
                          G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS));

  g_object_class_install_property(
      gobject_class, PROP_BEAT_SENSITIVITY,
      g_param_spec_float(
          "beat-sensitivity", "Beat Sensitivity",
          "Has no effect, libprojectM ignores it since version 4.1. Kept so "
          "that existing pipelines still work.",
          0.0, 5.0, DEFAULT_BEAT_SENSITIVITY,
          G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS));

  g_object_class_install_property(
      gobject_class, PROP_HARD_CUT_DURATION,
      g_param_spec_double("hard-cut-duration", "Hard Cut Duration",
                          "Sets the duration, in seconds, for hard cuts. Hard "
                          "cuts are abrupt transitions in the visualizer.",
                          0.0, 999999.0, DEFAULT_HARD_CUT_DURATION,
                          G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS));

  g_object_class_install_property(
      gobject_class, PROP_HARD_CUT_ENABLED,
      g_param_spec_boolean(
          "hard-cut-enabled", "Hard Cut Enabled",
          "Enables or disables hard cuts. When enabled, the visualizer may "
          "exhibit sudden transitions based on the audio input.",
          DEFAULT_HARD_CUT_ENABLED,
          G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS));

  g_object_class_install_property(
      gobject_class, PROP_HARD_CUT_SENSITIVITY,
      g_param_spec_float(
          "hard-cut-sensitivity", "Hard Cut Sensitivity",
          "Adjusts the sensitivity of the visualizer to hard cuts. Higher "
          "values increase the responsiveness to abrupt changes in audio.",
          0.0, 1.0, DEFAULT_HARD_CUT_SENSITIVITY,
          G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS));

  g_object_class_install_property(
      gobject_class, PROP_SOFT_CUT_DURATION,
      g_param_spec_double(
          "soft-cut-duration", "Soft Cut Duration",
          "Sets the duration, in seconds, for soft cuts. Soft cuts are "
          "smoother transitions between visualizer states.",
          0.0, 999999.0, DEFAULT_SOFT_CUT_DURATION,
          G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS));

  g_object_class_install_property(
      gobject_class, PROP_PRESET_DURATION,
      g_param_spec_double("preset-duration", "Preset Duration",
                          "Sets the duration, in seconds, for each preset. A "
                          "zero value causes the preset to play indefinitely.",
                          0.0, 999999.0, DEFAULT_PRESET_DURATION,
                          G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS));

  g_object_class_install_property(
      gobject_class, PROP_MESH_SIZE,
      g_param_spec_string("mesh-size", "Mesh Size",
                          "Sets the size of the mesh used in rendering. The "
                          "format is 'width,height'.",
                          DEFAULT_MESH_SIZE,
                          G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS));

  g_object_class_install_property(
      gobject_class, PROP_ASPECT_CORRECTION,
      g_param_spec_boolean(
          "aspect-correction", "Aspect Correction",
          "Enables or disables aspect ratio correction. When enabled, the "
          "visualizer adjusts for aspect ratio differences in rendering.",
          DEFAULT_ASPECT_CORRECTION,
          G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS));

  g_object_class_install_property(
      gobject_class, PROP_EASTER_EGG,
      g_param_spec_float(
          "easter-egg", "Easter Egg",
          "Controls the activation of an Easter Egg feature. The value "
          "determines the likelihood of triggering the Easter Egg.",
          0.0, 1.0, DEFAULT_EASTER_EGG,
          G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS));

  g_object_class_install_property(
      gobject_class, PROP_PRESET_LOCKED,
      g_param_spec_boolean(
          "preset-locked", "Preset Locked",
          "Locks or unlocks the current preset. When locked, the visualizer "
          "remains on the current preset without automatic changes.",
          DEFAULT_PRESET_LOCKED, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS));

  g_object_class_install_property(
      gobject_class, PROP_ENABLE_PLAYLIST,
      g_param_spec_boolean(
          "enable-playlist", "Enable Playlist",
          "Enables or disables the playlist feature. When enabled, the "
          "visualizer can switch between presets based on a provided playlist.",
          DEFAULT_ENABLE_PLAYLIST, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS));

  g_object_class_install_property(
      gobject_class, PROP_SHUFFLE_PRESETS,
      g_param_spec_boolean(
          "shuffle-presets", "Shuffle Presets",
          "Enables or disables preset shuffling. When enabled, the visualizer "
          "randomly selects presets from the playlist if presets are provided "
          "and not locked. Playlist must be enabled for this to take effect.",
          DEFAULT_SHUFFLE_PRESETS, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS));

  gobject_class->finalize = gst_projectm_finalize;

#ifdef PROJECTM_GLES
  scope_class->supported_gl_api = GST_GL_API_GLES2; // includes version 3
#else
  scope_class->supported_gl_api = GST_GL_API_OPENGL3;
#endif
  scope_class->gl_start = GST_DEBUG_FUNCPTR(gst_projectm_gl_start);
  scope_class->gl_stop = GST_DEBUG_FUNCPTR(gst_projectm_gl_stop);
  scope_class->gl_render = GST_DEBUG_FUNCPTR(gst_projectm_render);
  scope_class->setup = GST_DEBUG_FUNCPTR(gst_projectm_setup);
}

static gboolean plugin_init(GstPlugin *plugin) {
  GST_DEBUG_CATEGORY_INIT(gst_projectm_debug, "projectm", 0,
                          "projectM visualizer plugin");

  return gst_element_register(plugin, "projectm", GST_RANK_NONE,
                              GST_TYPE_PROJECTM);
}

GST_PLUGIN_DEFINE(GST_VERSION_MAJOR, GST_VERSION_MINOR, projectm,
                  PACKAGE_DESCRIPTION, plugin_init, PACKAGE_VERSION,
                  PACKAGE_LICENSE, PACKAGE_NAME, PACKAGE_ORIGIN)
