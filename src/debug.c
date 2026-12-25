#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include <gst/gl/gl.h>
#include <gst/gl/gstglfuncs.h>

#include "debug.h"

gboolean gl_error_handler(GstGLContext *context, gpointer data) {
  GLuint error = context->gl_vtable->GetError();

  switch (error) {
  case GL_NO_ERROR:
    // No error
    break;
  case GL_INVALID_ENUM:
    GST_ERROR(
        "OpenGL Error: GL_INVALID_ENUM - Enumeration parameter is not legal");
    break;
  case GL_INVALID_VALUE:
    GST_ERROR("OpenGL Error: GL_INVALID_VALUE - Value parameter is not legal");
    break;
  case GL_INVALID_OPERATION:
    GST_ERROR("OpenGL Error: GL_INVALID_OPERATION - Set of state is not legal "
              "for the parameters given");
    break;
  case GL_STACK_OVERFLOW:
    GST_ERROR("OpenGL Error: GL_STACK_OVERFLOW - Stack pushing operation would "
              "overflow");
    break;
  case GL_STACK_UNDERFLOW:
    GST_ERROR(
        "OpenGL Error: GL_STACK_UNDERFLOW - Stack popping operation would "
        "underflow");
    break;
  case GL_OUT_OF_MEMORY:
    GST_ERROR("OpenGL Error: GL_OUT_OF_MEMORY - Memory allocation failed");
    break;
  case GL_INVALID_FRAMEBUFFER_OPERATION:
    GST_ERROR("OpenGL Error: GL_INVALID_FRAMEBUFFER_OPERATION - Incomplete "
              "framebuffer operation");
    break;
  case GL_CONTEXT_LOST:
    GST_ERROR("OpenGL Error: GL_CONTEXT_LOST - OpenGL context lost");
    break;
  default:
    GST_ERROR("OpenGL Error: Unknown error code - 0x%x", error);
    break;
  }

  // Others can come from an element that shares the context
  return error != GL_OUT_OF_MEMORY && error != GL_CONTEXT_LOST;
}
