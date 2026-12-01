#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>
#include "liteui/core/color.hpp"
#include "liteui/gfx/canvas_damage.hpp"
#include "liteui/gfx/canvas_image.hpp"
#include "liteui/gfx/canvas_sampling.hpp"
#include "liteui/gfx/canvas_texture.hpp"
#include "liteui/gfx/canvas_types.hpp"
#include "liteui/layout/view.hpp"
#include "liteui/widgets/text.hpp"
#include "canvas/gl/gl_cpu.hpp"
#include "canvas/gl/gl_text.hpp"

#if !defined(_WIN32)
#include "platform/linux_common.hpp"
#endif

#if !defined(_WIN32)
namespace liteui_canvas_gl {
// Owns the GL objects shared by every canvas node (one program, one VAO,
// one streaming vertex buffer) and the per-frame batching state. Lives in
// LiteUIImpl, created after the EGL context is current and destroyed before
// it is released. Per-node GPU objects (texture + FBOs) live in the node's
// View::Computed and are created/freed by buildTarget/freeTarget.
//
// Implemented: per-node RGBA8 target (MSAA when available) + resolve,
// flat-colour triangle batching, CTM, globalAlpha, Porter-Duff blend modes,
// fillRect/clearRect/strokeRect, path recording, fill (NonZero/EvenOdd),
// stroke (caps, joins, miter limit, dashes), clip, flat shadows,
// measureText.
// gradients (linear, and radial with the full two-circle model),
// drawImage (cropped, bilinear or nearest, cached per node), putImageData,
// getImageData (GPU readback on request), fillText (Pango-shaped glyph
// bitmaps in a shared GPU atlas, tinted by any paint), strokeText (true
// glyph outlines through the GPU stroker).
// all twelve globalCompositeOperation modes (Screen and the Porter-Duff
// operators with blend factors; Multiply by reading back the canvas so far),
// colour (emoji) glyphs for solid fill colours.
// Notes: with a gradient fill, emoji draw as silhouettes tinted by the
// gradient (colour glyphs are baked with a solid colour).
//
// Stencil layout (8 bits per canvas target):
//   bits 7..4  clip level L (0 = unclipped, up to 15 nested clip() calls)
//   bits 3..0  scratch, used while rasterizing one fill/stroke/clip shape
// A shape is drawn in two passes ("stencil, then cover"): first its
// triangles update the scratch bits only where the clip level matches
// (winding count, parity, or plain coverage for strokes); then a covering
// quad paints (or raises the clip level) wherever the scratch bits are
// non-zero, and zeroes them again. This gives exact NonZero/EvenOdd fills
// and overlap-free strokes (no double blending at joins) with no CPU
// scan conversion. Limits: NonZero winding is counted in the 4-bit scratch
// nibble, modulo 16, so a point wound around 16 (or 32...) times by one path
// would drop out of a NonZero fill or clip; EvenOdd uses parity and strokes
// use a set-flag, so neither can wrap.
class Renderer {
public:
  static constexpr size_t kMaxVerts = 60000; // multiple of 3

  // Needs a current GLES 3.0 context. False (after printing the compiler
  // log) if the shader fails to build; the caller decides how to react.
  bool init();

  // Must run while the context is still current.
  void destroy();

  // The context is gone and every name with it: forget them WITHOUT touching
  // GL (a stale name could collide with an object of the replacement
  // context), then init() can run again on the new context.
  void abandon();

  bool ready() const { return prog_ != 0; }

  // ---- per-node GPU target ------------------------------------------
  // The node's pixels live in c.canvasTexture (RGBA8, premultiplied). It is
  // wrapped by c.canvasFbo. If the driver offers multisampling, drawing goes
  // to c.canvasMsaaFbo (4x MSAA colour + depth/stencil renderbuffers) and is
  // resolved into the texture by end(); otherwise drawing goes straight to
  // c.canvasFbo, which then owns the depth/stencil renderbuffer.
  static void freeTarget(const View::Computed &c);

  static bool buildTarget(const View::Computed &c, int w, int h);

  // ---- one canvas redraw -------------------------------------------
  // Saves the window renderer's GL state, binds `c`'s draw FBO, clears it to
  // transparent and prepares for batched drawing. Pair with end().
  // With `damage` non-null (and non-empty) only that device-pixel box is
  // cleared and drawn into; the rest of the target keeps its contents.
  void begin(const View::Computed &c, int w, int h,
             const liteui_canvas_damage::DeviceRect *damage = nullptr);

  // Flushes, resolves MSAA into the node's texture and restores the window
  // renderer's GL state exactly as begin() found it.
  void end(const View::Computed &c);

  // ---- drawing (between begin() and end()) -------------------------
  // `n` must be a multiple of 3 (independent triangles).
  // Large submissions are split into batch-sized pieces (always on triangle
  // boundaries), so one big path can't overflow the vertex buffer.
  void draw(const Vertex *v, size_t n);

  // What the stencil/colour state is currently set up to do (see the stencil
  // layout in the class comment). Changing it ends the current batch.
  enum class Mode {
    Off,          // plain colour drawing, no stencil
    ClipTest,     // colour drawing, only where the clip level == `level`
    CountWinding, // scratch bits += winding of front/back faces (NonZero)
    CountEvenOdd, // scratch bits ^= 1 per triangle (EvenOdd)
    CountUnion,   // scratch flag set by any triangle (strokes: union of pieces)
    CoverFill,    // colour where scratch != 0, then zero the scratch
    CoverClip,    // raise level -> level+1 where scratch != 0
    ReduceClip    // lower every pixel above `level` back to `level`
  };

  void setMode(Mode m, int level);

  // ---- paint ---------------------------------------------------------
  // Selects what colour the following triangles get (see Vertex). Changing
  // the paint ends the current batch.
  void setPaintSolid();
  // The image filter lives in a sampler object bound to unit 0 (shared by all
  // images), not in the texture's own parameters: one cached texture can be
  // drawn smooth and nearest in the same frame. The filter is part of the
  // paint key, so changing it ends the current batch (draws are queued until
  // flush(), and a queued quad must keep the filter it was issued with).
  // Mipmap requires the texture to have a complete mip chain
  // (generateMipmaps()), otherwise the texture is incomplete and samples black.
  void setPaintTexture(GLuint tex,
                       liteui_canvas_sampling::ImageFilter filter =
                           liteui_canvas_sampling::ImageFilter::Linear);
  // Builds the mip chain of an image texture (RGBA8, premultiplied, so the
  // averaging is alpha-correct; mutable storage, so any size works in ES 3.0).
  // Called lazily, the first time a minified draw needs it. Flushes first:
  // binding the texture on unit 0 would otherwise change what queued draws
  // sample.
  void generateMipmaps(GLuint tex);
  // `inv` = column-major device->user matrix (see invert2x3).
  void setPaintGradient(const CanvasGradient &g, const float inv[9]);

  // ---- app-owned textures ----------------------------------------------
  // The GPU texture for `t`, created on first use and then kept current by
  // uploading only the rectangles that changed since the last call (the
  // CanvasTexture's CPU copy is premultiplied RGBA8, uploaded as is). With
  // `wantMips` the mip chain is (re)built if it is stale, i.e. lazily, only
  // for a minified draw, and again only after the pixels changed. 0 if the
  // texture is invalid or larger than the GPU supports. Dead textures are
  // released as a side effect.
  GLuint textureFor(const std::shared_ptr<CanvasTexture> &t, bool wantMips);

  // ---- images --------------------------------------------------------
  // Uploads `img` (straight RGBA8) as a premultiplied RGBA8 texture, so
  // bilinear filtering doesn't bleed colour out of transparent pixels.
  // 0 if it is too large for the GPU or its pixel buffer is too short.
  GLuint uploadImage(const CanvasImage &img);
  // Frees a texture once the current pass has been flushed (it may still be
  // referenced by queued draws until then).
  void deferDelete(GLuint t) { trash_.push_back(t); }

  // Copies the w x h region at (x, y) of the node's finished pixels into
  // `dst` (premultiplied RGBA8, row 0 = canvas row y). Flushes queued work,
  // resolves just that region from the MSAA target, and reads it back: the
  // only point where pixels leave the GPU.
  void readback(const View::Computed &c, int x, int y, int w, int h,
                uint8_t *dst);

  // ---- text ----------------------------------------------------------
  // Selects how fragments use the glyph atlases at their (u,v): turns
  // textured quads into tinted glyph masks or full-colour glyphs.
  // 0 off, 1 mono glyph (coverage x paint), 2 colour glyph (own colours),
  // 3 colour glyph silhouette (its alpha x paint — used for shadows).
  void setMask(int mode);

  // Hooks the canvas context calls through its renderer type, so a test
  // renderer can substitute fake glyph bitmaps and outlines.
  static bool rasterizeText(const std::string &text, const TextStyle &ts,
                            float scale, const Color *bake, RasterText &out) {
    return liteui_canvas_gl::rasterizeText(text, ts, scale, bake, out);
  }
  static bool outlineText(const std::string &text, const TextStyle &ts,
                          float tolerance, std::vector<OutlineContour> &out,
                          TextBox &box) {
    return liteui_canvas_gl::outlineText(text, ts, tolerance, out, box);
  }

  bool findText(const std::string &key, TextEntry &out) const;

  // Packs `rt` into the shared atlas (shelf packing) and remembers it under
  // `key`. When the atlas is full everything is discarded and re-created on
  // demand — after flushing, because queued draws may still sample the old
  // contents. False if the bitmap can't fit even in an empty atlas.
  bool addText(const std::string &key, const RasterText &rt, TextEntry &out);

  // Drops the clip back to `level` (used by restore()).
  void reduceClip(int level);

  // Changing the blend mode ends the current batch: the GPU applies one
  // blend state per draw call, and order must be preserved.
  void setBlend(CompositeOp op);

  void flush();

private:
  // Modes whose draws write colour (as opposed to stencil-only passes).
  static bool writesColor(Mode m) {
    return m == Mode::Off || m == Mode::ClipTest || m == Mode::CoverFill;
  }

  // Copies the node's pixels drawn so far into backdrop_ so the shader can
  // read them (Multiply). A multisampled target can't be copied directly,
  // so it is resolved into the node's texture first; the single-sample FBO
  // is then the copy source either way. Sampling a separate texture (never
  // the one being drawn into) avoids a feedback loop.
  void captureBackdrop();

  static GLuint compile(GLenum type, const char *src);

  static GLenum glFactor(BlendFactor f);
  static void applyBlend(CompositeOp op) {
    const BlendFactors f = blendFactorsFor(op);
    glBlendFuncSeparate(glFactor(f.srcRgb), glFactor(f.dstRgb),
                        glFactor(f.srcA), glFactor(f.dstA));
  }

  struct Saved {
    GLboolean scissor = GL_FALSE, blend = GL_FALSE;
    GLint fbo = 0, program = 0, vao = 0, arrayBuf = 0;
    GLint srcRgb = GL_ONE, dstRgb = GL_ZERO, srcA = GL_ONE, dstA = GL_ZERO;
    GLint activeTex = GL_TEXTURE0, tex0 = 0, tex1 = 0, tex2 = 0, tex3 = 0,
          tex4 = 0;
    GLint sampler0 = 0; // sampler object bound to unit 0 (0 = none)
    GLint viewport[4] = {0, 0, 0, 0};
    GLint scissorBox[4] = {0, 0, 0, 0};
    GLfloat clear[4] = {0, 0, 0, 0};
  } saved_;
  // Retained-canvas partial redraw: set by begin() when only `damage_` (device
  // pixels, y = canvas row = framebuffer row) is being repainted. The scissor
  // test stays enabled over that box for the whole pass, which confines the
  // clear, every draw and the MSAA resolve to it.
  bool partial_ = false;
  liteui_canvas_damage::DeviceRect damage_;
  // GPU copies of the app's Textures (see textureFor).
  struct GlTex {
    GLuint tex = 0;
    bool mips = false; // the mip chain reflects the current pixels
  };
  liteui_texture::TextureTable<GlTex> textures_;

  enum class PaintKind { None, Solid, Texture, Gradient };
  bool sameGradient(const CanvasGradient &g, const float inv[9]) const;

  GLuint prog_ = 0, vao_ = 0, vbo_ = 0, ramp_ = 0;
  GLint uSize_ = -1, uMode_ = -1, uInv_ = -1, uG_ = -1, uR_ = -1;
  GLint maxTex_ = 2048;
  PaintKind paintKind_ = PaintKind::None;
  GLuint tex_ = 0;
  liteui_canvas_sampling::ImageFilter filter_ =
      liteui_canvas_sampling::ImageFilter::Linear; // of the current Texture paint
  GLuint samplers_[3] = {0, 0, 0}; // indexed by ImageFilter
  CanvasGradient grad_;
  float inv_[9] = {0, 0, 0, 0, 0, 0, 0, 0, 0};
  std::vector<uint8_t> rampBuf_, upBuf_;
  std::vector<GLuint> trash_;

  // Glyph atlas bookkeeping.
  void resetAtlas() {
    texts_.clear();
    packer_.reset();
    cpacker_.reset();
  }
  GLuint atlas_ = 0, colorAtlas_ = 0, backdrop_ = 0;
  GLint atlasSize_ = 1024, colorAtlasSize_ = 512;
  GLint uMask_ = -1, uBlend_ = -1;
  int maskMode_ = 0;
  int backdropW_ = 0, backdropH_ = 0;
  const View::Computed *cur_ = nullptr; // node being drawn (between begin/end)
  ShelfPacker packer_, cpacker_;
  std::unordered_map<std::string, TextEntry> texts_;
  int w_ = 0, h_ = 0;
  CompositeOp op_ = CompositeOp::SourceOver;
  Mode mode_ = Mode::Off;
  int level_ = 0;
  std::vector<Vertex> batch_;
};
} // namespace liteui_canvas_gl
#endif // !_WIN32
