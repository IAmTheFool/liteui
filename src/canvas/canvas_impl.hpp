#pragma once

// The platform's canvas backend. Two complete, independent definitions of
// CanvasContextImpl exist (one per platform), each exposing the identical
// public method surface described in the Canvas struct's own comment. The
// public CanvasContext methods (canvas_context.cpp) forward to it.
//   Windows: Direct2D          (canvas/d2d/canvas_d2d.hpp)
//   Linux:   OpenGL ES 3.0     (canvas/gl/gl_canvas_context.hpp)

#if defined(_WIN32)
#include "canvas/d2d/canvas_d2d.hpp"
#else
#include "canvas/gl/gl_canvas_context.hpp"
#endif
