#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "liteui/core/color.hpp"
#include "liteui/core/dynamic.hpp"
#include "liteui/core/events.hpp"
#include "liteui/core/input.hpp"
#include "liteui/gfx/canvas_context.hpp"
#include "liteui/gfx/canvas_damage.hpp"
#include "liteui/layout/style.hpp"
#include "liteui/widgets/canvas.hpp"
#include "liteui/widgets/image.hpp"
#include "liteui/widgets/svg.hpp"
#include "liteui/widgets/text.hpp"
#include "liteui/widgets/text_input.hpp"

// Opaque platform types referenced (by pointer only) from View::Computed, so
// the public headers never need the platform SDK headers.
#if defined(_WIN32)
struct IDWriteTextLayout;
struct ID2D1Bitmap;
struct ID2D1Bitmap1;
#endif

// A node in the retained layout tree. Set `style` and `children`; the engine
// fills in `computed` (absolute window pixel coordinates) during layout.
// Renderers only ever read `computed`, never re-derive it from `style`.
class View {
public:
  Style style;
  std::vector<View> children;

  // Identity within a keyed sibling list. Set automatically by
  // reconcileChildren from the key that built this node; empty means
  // "not keyed" — such a child is never matched across a rebuild.
  std::string key;

  // Keyed children. Instead of filling `children` up front, a view can
  // declare which keys it should hold and how to build one child per key.
  // checkForUpdates() polls keysSource after every dispatched event; when
  // the list differs from what's currently built, reconcileChildren()
  // matches old children to new keys by `key` and moves survivors over
  // untouched — cached text texture/layout, canvas surface, scroll offset
  // and hover state included — so adding or removing one row costs one
  // build, not a re-rasterization of the whole list.
  std::function<std::vector<std::string>()> keysSource;
  std::function<View(const std::string &key)> itemBuilder;

  // True for a View created via addChild(Text) — a text leaf. isText
  // implies children.empty() always; text/textStyle are meaningless
  // otherwise.
  bool isText = false;
  Dynamic<std::string> text;
  TextStyle textStyle;

  // True for a View created via addChild(Canvas) — a canvas leaf. isCanvas
  // implies children.empty() always (a canvas has no flow children of its
  // own); onPaint is meaningless otherwise. See the Canvas struct's own
  // comment for what "invoked" means here.
  bool isCanvas = false;
  std::function<void(CanvasContext &)> onPaint;

  // ---- Pointer events (DOM pointer-events model) -------------------------
  // Full dispatch/capture/bubbling rules: see the "Pointer events" comment
  // above PointerEvent. In short: events go to the deepest view with a
  // handler, bubble up through ancestors with handlers until one calls
  // e.stopPropagation(), and a press captures the pointer so drags keep
  // working outside the view. Buttons are a field, not separate handlers:
  // `if (e.button == MouseButton::Middle) ...`.
  PointerHandler onPointerDown;
  PointerHandler onPointerMove; // hover (buttons == 0) and drag moves
  PointerHandler onPointerUp;
  // The press can no longer complete: the OS took the mouse (alt-tab, a
  // system dialog, a window-move grab) or a scroll pan claimed it.
  PointerHandler onPointerCancel;
  // Do not bubble. Follow the same hover flag as Style::hoverColor.
  PointerHandler onPointerEnter;
  PointerHandler onPointerLeave;
  PointerHandler onDoubleClick; // after a 2nd left click (clickCount == 2)
  PointerHandler onAuxClick;    // middle-button click
  PointerHandler onContextMenu; // right-button click, fired on release
  WheelHandler onWheel;         // falls through to overflow scrolling unless
                                // a handler calls e.stopPropagation()

  // File / text dragged in from another application. See DropEvent for the
  // full rules. A view with onDrop is a drop target; the others are optional
  // and only ever fire on the view that has onDrop.
  DropHandler onDrop;
  DropHandler onDragEnter;
  DropHandler onDragOver;
  DropHandler onDragLeave;

  // Left-button click (press and release on the same view). Accepts
  // `[&](PointerEvent &e) {...}` (bubbles unless stopped) or the shorter
  // `[&] {...}` (runs, then ends bubbling) — see PointerCallback.
  PointerCallback onClick;

  // Fired once per relayout(), right after placeNode() finalizes this
  // node's absolute on-screen box. Lets the app read a view's real
  // x/y/w/h to drive some other view's position — e.g. anchoring a
  // dropdown/menu to the button that opened it.
  std::function<void(float x, float y, float w, float h)> onLayout;

  // Set true to make this view eligible to receive keyboard focus via
  // click-to-focus (see LiteUI::setFocus). Views default to non-focusable
  // — a plain container/box should never steal focus from whatever the
  // user was actually typing into.
  bool focusable = false;

  // Fired when this view gains/loses keyboard focus. Typical use: a text
  // input shows/hides its caret here.
  std::function<void()> onFocus;
  std::function<void()> onBlur;

  std::function<bool()> wantsFocus;

  // Fired only while this view is the focused view (see LiteUI::focusedView_).
  // No bubbling in v1 — exactly one view receives these, the one that has
  // focus. onKeyDown fires on repeat too (both platform-native repeat on
  // Windows, and LiteUI's own repeat timer on Linux — see the Linux
  // keyboard listener).
  std::function<void(KeyEvent)> onKeyDown;
  std::function<void(KeyEvent)> onKeyUp;

  // Fired only while focused, with an already-composed UTF-32 codepoint —
  // this is what a text field should append, not onKeyDown. Separate from
  // onKeyDown because "what character was typed" depends on shift/layout/
  // dead keys in a way a raw Key never captures.
  std::function<void(uint32_t codepoint)> onTextInput;

  // isCanvas nodes only. Library-internal hook for the built-in Image node:
  // polled every dispatch cycle, before canvasDamage is drained, so it can
  // pick up a new dynamic source and report it through canvasDamage.
  std::function<void()> canvasPoll;
  // See Canvas::damage. isCanvas nodes only.
  std::shared_ptr<CanvasDamage> canvasDamage;

  Dynamic<bool> disabled = false;

  struct Computed {
    float x = 0, y = 0, w = 0, h = 0; // border-box, absolute window coords

    // Set by LiteUI::updateHover from pointer position on every move
    // event; drives style.hoverColor at paint time. Not app-sourced.
    mutable bool isHovered = false;

    // True whenever this node's own paint output may be stale — flipped
    // by checkForUpdates()/updateHover() on any actual change. Nothing reads or
    // clears it yet (both paintView/renderView walk unconditionally today);
    // this is scaffolding for per-node skip logic later.
    mutable bool dirty = true;

    // Only meaningful when style.overflowX/Y != Visible. contentW/contentH
    // is how big this view's children naturally want to be (the scrollable
    // extent); scrollX/scrollY is how far the content is currently
    // scrolled, always clamped to [0, max(0, content - viewport)]. A
    // non-scrollable view leaves these at 0 and they're simply unused.
    float contentW = 0, contentH = 0;
    float scrollX = 0, scrollY = 0;

    // Only meaningful for isCanvas nodes. Starts true so the very first
    // paint/render pass always invokes onPaint at least once; cleared by
    // whichever backend (re)builds the cached backing surface below, and
    // set again only by reported damage or a resize (see
    // ensureCanvasTargetGl/ensureCanvasTarget) — plain repaints (e.g. from
    // an unrelated sibling's hover change) do NOT re-invoke onPaint.
    mutable bool canvasNeedsRedraw = true;
    // What the pending redraw has to repaint. `Full`
    // starts true and is set again by anything that destroys the pixels;
    // otherwise canvasDamageRect is the bounding box of the invalidated
    // rectangles drained since the last repaint (logical units). Both are
    // reset by the backend after onPaint ran. UI thread only.
    mutable bool canvasFullRepaint = true;
    mutable DirtyRect canvasDamageRect;

    // Last polled result when text/disabled/value hold a callback; unused
    // (and untouched) when they hold a plain value — see resolveDynamic.
    mutable std::string resolvedText;
    mutable bool resolvedDisabled = false;
    mutable float resolvedValue = 0.0f;
    mutable Color resolvedBackgroundColor{0, 0, 0, 0};
    mutable Size resolvedWidth = Size::fit();
    mutable Size resolvedHeight = Size::fit();
    mutable float resolvedBorderWidth = 0.0f;
    mutable Color resolvedBorderColor{0, 0, 0};
    mutable float resolvedBorderRadius = 0.0f;
    mutable float resolvedLeft = std::numeric_limits<float>::quiet_NaN();
    mutable float resolvedTop = std::numeric_limits<float>::quiet_NaN();
    mutable float resolvedRight = std::numeric_limits<float>::quiet_NaN();
    mutable float resolvedBottom = std::numeric_limits<float>::quiet_NaN();
    mutable Display resolvedDisplay = Display::Flex;
    mutable Visibility resolvedVisibility = Visibility::Visible;
    mutable Cursor resolvedCursor = Cursor::Inherit;
    mutable int resolvedZIndex = 0;
    mutable Color resolvedTextColor{0, 0, 0};
    mutable float resolvedFontSize = 16.0f;
    mutable FontWeight resolvedFontWeight = FontWeight::Regular;
    mutable FontStyle resolvedFontStyle = FontStyle::Normal;
    mutable EdgeInsets resolvedMargin;
    mutable EdgeInsets resolvedPadding;
    mutable std::optional<Color> resolvedScrollTrackColor;
    mutable std::optional<Color> resolvedScrollThumbColor;
    // Key list the current `children` were built for; compared against
    // keysSource each poll to decide whether to reconcile at all.
    mutable std::vector<std::string> resolvedKeys;

    // Cached platform text backing for isText nodes, rebuilt by the
    // renderer whenever the width it was built for goes stale (a resize
    // or relayout can change how the text wraps). `mutable` so paint
    // code — which only ever sees a `const View&` — can lazily build/
    // rebuild this. Nothing here is ever auto-freed by a destructor (see
    // View::freeTextResources) since Views get copied while a tree is
    // being built (e.g. `root.addChild(heading)` copies `heading`), and
    // an auto-freeing destructor would risk a double-Release/double-
    // glDelete across those copies.
#if defined(_WIN32)
    mutable IDWriteTextLayout *textLayout = nullptr;
    mutable float textLayoutBuiltForWidth = -1.0f;
    mutable std::string textLayoutBuiltForText;
    // Font values the layout above was built for — a Dynamic<> fontSize/
    // fontWeight/fontStyle can change without the text or the box width
    // changing, and that alone must still invalidate the cached layout.
    mutable float textLayoutBuiltForFontSize = -1.0f;
    mutable FontWeight textLayoutBuiltForFontWeight = FontWeight::Regular;
    mutable FontStyle textLayoutBuiltForFontStyle = FontStyle::Normal;
    // The GPU texture this canvas node renders into: a render-target
    // bitmap (ID2D1Bitmap1, B8G8R8A8 premultiplied) on the window's
    // Direct3D 11 device, the size of the node's inner (padding-excluded)
    // content box. onPaint draws into it through a Direct2D device
    // context, and the renderer then draws it into the window every paint
    // pass (see LiteUI::ensureCanvasTarget/paintCanvas) — it never leaves
    // video memory unless the app calls getImageData. Rebuilt whenever the
    // content box resizes, and dropped (then lazily rebuilt) when the
    // device is lost.
    mutable ID2D1Bitmap1 *canvasBitmap = nullptr;
    // CPU-readable twin of canvasBitmap, created on the first getImageData
    // and reused for later calls (a GPU texture can't be mapped directly).
    mutable ID2D1Bitmap1 *canvasStaging = nullptr;
    mutable float canvasBuiltForWidth = -1.0f, canvasBuiltForHeight = -1.0f;
    // Caches the ID2D1Bitmap most recently uploaded by this canvas node's
    // own CanvasContext::drawImage() (see that method's comment), keyed on
    // the source CanvasImage's pixel buffer identity+size+dimensions. A
    // repeat draw of the SAME image content — e.g. re-painting at a new
    // zoom level, or a window resize that leaves the image itself
    // untouched — reuses this instead of reconverting+reuploading every
    // pixel again. It is a plain device resource (any context on the same
    // Direct2D device can draw it), so it survives a canvas resize; it is
    // released on teardown and on device loss (freeTextResources).
    mutable ID2D1Bitmap *cachedImageBitmap = nullptr;
    mutable const void *cachedImagePixels = nullptr;
    mutable size_t cachedImagePixelsSize = 0;
    mutable int cachedImageW = -1, cachedImageH = -1;
#else
    mutable unsigned int textTexture = 0;
    mutable int textTexW = 0, textTexH = 0;
    mutable float textTextureBuiltForWidth = -1.0f;
    mutable std::string textTextureBuiltForText;
    // See textLayoutBuiltForFontSize/Weight/Style above — same reasoning,
    // Linux/Cairo side.
    mutable float textTextureBuiltForFontSize = -1.0f;
    mutable FontWeight textTextureBuiltForFontWeight = FontWeight::Regular;
    mutable FontStyle textTextureBuiltForFontStyle = FontStyle::Normal;
    mutable unsigned int canvasTexture = 0;
    // GPU canvas target: canvasTexture above is the node's RGBA8 target;
    // canvasFbo wraps it. With multisampling available, drawing goes to
    // canvasMsaaFbo (colour+depth/stencil renderbuffers) and is resolved
    // into canvasTexture; otherwise canvasDsRb is attached to canvasFbo
    // itself.
    mutable unsigned int canvasFbo = 0;
    mutable unsigned int canvasMsaaFbo = 0;
    mutable unsigned int canvasMsaaColorRb = 0;
    mutable unsigned int canvasDsRb = 0;
    mutable float canvasBuiltForWidth = -1.0f, canvasBuiltForHeight = -1.0f;
    // Caches the premultiplied RGBA8 texture of the image most recently drawn
    // by this canvas node's own CanvasContext::drawImage() (see that
    // method's comment), keyed on the source CanvasImage's pixel buffer
    // identity+size+dimensions (the fields below). A repeat draw of the
    // SAME image content — e.g. re-painting at a new zoom level, or a
    // window resize that leaves the image untouched — reuses it instead
    // of re-uploading every pixel. It survives a canvas resize; released
    // in freeTextResources, or replaced when drawImage sees a different
    // pixel buffer.
    mutable unsigned int cachedImageTexture = 0;
    mutable bool cachedImageMips = false; // texture above has its mip chain
    mutable const void *cachedImagePixels = nullptr;
    mutable size_t cachedImagePixelsSize = 0;
    mutable int cachedImageW = -1, cachedImageH = -1;
#endif
  } computed;

  void addChild(View child) { children.push_back(std::move(child)); }
  void addChild(Text t) { children.push_back(toView(std::move(t))); }
  void addChild(Canvas c) { children.push_back(toView(std::move(c))); }
  void addChild(TextInput ti) { children.push_back(toView(std::move(ti))); }
  void addChild(Image img) { children.push_back(toView(std::move(img))); }
  void addChild(Svg s) { children.push_back(toView(std::move(s))); }

  // Whether this view clips/scrolls on the given axis.
  bool scrollsX() const { return style.overflowX != Overflow::Visible; }
  bool scrollsY() const { return style.overflowY != Overflow::Visible; }

  // Maximum scrollX/scrollY this view can currently have, given its last
  // computed content size vs its viewport size. 0 when content fits (or
  // the axis doesn't scroll).
  float maxScrollX() const {
    return std::max(0.0f, computed.contentW - computed.w);
  }
  float maxScrollY() const {
    return std::max(0.0f, computed.contentH - computed.h);
  }

  // Frees this node's cached text- and canvas-rendering resources (if
  // any) and recurses into children. Must be called explicitly before a
  // tree is discarded/replaced — see setRoot() and ~LiteUI(), the only
  // two places a live tree is actually retired. (The name predates
  // Canvas support; kept as-is rather than renamed to minimize disruption
  // to any code already calling it.)
  void freeTextResources();

private:
  static View toView(Text t);
  static View toView(Canvas c);
  static View toView(TextInput ti);
  static View toView(Image img);
  static View toView(Svg s);
};
