#pragma once

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <utility>
#include <vector>

#include "liteui/gfx/canvas_damage.hpp"
#include "liteui/gfx/canvas_image.hpp"
#include "liteui/gfx/pixel_format.hpp"

// ---- App-owned textures ---------------------------------------------------
// How the bytes handed to CanvasTexture::update() encode transparency.
enum class TextureAlpha : uint8_t {
  Straight,     // colour is NOT multiplied by alpha (what CanvasImage holds)
  Premultiplied // colour already multiplied by alpha: copied as-is, fastest
};

// A picture the APP owns and updates one rectangle at a time, then draws with
// CanvasContext::drawTexture(). Built for tile-based progressive renderers:
// a tile arrives, update() it, redraw; nothing else is re-sent or re-converted
// (compare drawImage(), whose one-slot cache is keyed on the pixel buffer's
// address and cannot see in-place edits).
//
// THREAD SAFE. A CanvasTexture is a plain CPU object: it can be created,
// updated and destroyed on ANY thread, before a window exists, and one
// CanvasTexture can be drawn in several canvases or windows. It keeps a
// premultiplied RGBA8 copy of its pixels (4 bytes per pixel of CPU memory, on
// top of the GPU copy), which is what makes it safe off the UI thread and lets
// a lost GPU device or context be recovered without any help from the app. The
// GPU copy is created lazily the first time the texture is drawn, and brought
// up to date with ONLY the rectangles changed since then (glTexSubImage2D /
// CopyFromMemory).
//
//   auto tex = std::make_shared<CanvasTexture>(4096, 4096);
//   tex->setNotify([&ui] { ui.wake(); });            // optional
//   // worker thread: a tile finished
//   tex->update(tx, ty, 256, 256, tilePixels, 256 * 4);
//   damage->invalidate(tx * zoom, ty * zoom, 256 * zoom, 256 * zoom);
//   // Canvas::onPaint
//   ctx.drawTexture(tex, sx, sy, sw, sh, dx, dy, dw, dh);
//
// update() does NOT redraw anything by itself: a canvas only repaints when it
// is told to (Canvas::damage), exactly as with any other
// drawing.
//
// Format: only PixelFormat::RGBA8_UNORM is supported for now (valid() is false
// for the others, so a float format fails loudly, not silently).
//
// CanvasTexture::wrap(image) is the variant for a picture that is already
// built and never edited afterwards (a decoded photo, a finished render): it
// SHARES the CanvasImage's pixels instead of copying them, so it costs no CPU
// memory beyond the image itself. It is immutable (update()/clear() return
// false / do nothing), takes the image's straight alpha as is, and
// premultiplies when the pixels are first uploaded, on the thread that draws.
// The caller promises not to modify the image while the texture exists;
// replace the image (and wrap the new one) to change the picture.
class CanvasTexture {
public:
  // One changed rectangle of the premultiplied RGBA8 pixels, rows contiguous.
  struct Patch {
    int x = 0, y = 0, w = 0, h = 0;
    std::vector<uint8_t> px;
  };
  // What a consumer (a window's GPU cache) must apply to catch up.
  struct Delta {
    bool full = false;    // patches holds one patch covering the whole texture
    uint64_t version = 0; // pass back as `since` on the next collect()
    std::vector<Patch> patches;
  };

  // Largest pixel buffer a CanvasTexture will allocate (the CPU copy).
  static constexpr size_t kMaxBytes = size_t(1) << 31;

  CanvasTexture(int width, int height,
                PixelFormat format = PixelFormat::RGBA8_UNORM,
                TextureAlpha alpha = TextureAlpha::Straight)
      : id_(nextId_.fetch_add(1, std::memory_order_relaxed) + 1),
        format_(format), alpha_(alpha) {
    if (width > 0 && height > 0 && format == PixelFormat::RGBA8_UNORM &&
        static_cast<size_t>(width) <=
            kMaxBytes / 4 / static_cast<size_t>(height)) {
      w_ = width;
      h_ = height;
      px_.assign(static_cast<size_t>(w_) * h_ * 4, 0); // transparent black
    }
  }
  // See "wrap" above. Invalid (valid() is false) for a null or empty image,
  // one whose pixel buffer is shorter than width * height * 4, or an oversized
  // one.
  explicit CanvasTexture(std::shared_ptr<const CanvasImage> image)
      : id_(nextId_.fetch_add(1, std::memory_order_relaxed) + 1),
        format_(PixelFormat::RGBA8_UNORM), alpha_(TextureAlpha::Straight),
        src_(std::move(image)) {
    if (src_ && src_->width > 0 && src_->height > 0 &&
        static_cast<size_t>(src_->width) <=
            kMaxBytes / 4 / static_cast<size_t>(src_->height) &&
        src_->pixels.size() >=
            static_cast<size_t>(src_->width) * src_->height * 4) {
      w_ = src_->width;
      h_ = src_->height;
    } else {
      src_.reset();
    }
  }
  static std::shared_ptr<CanvasTexture>
  wrap(std::shared_ptr<const CanvasImage> image) {
    return std::make_shared<CanvasTexture>(std::move(image));
  }
  // True for a texture made by wrap(): it shows another image's pixels and
  // cannot be updated.
  bool wrapped() const { return src_ != nullptr; }
  ~CanvasTexture() { deaths_.fetch_add(1, std::memory_order_relaxed); }
  CanvasTexture(const CanvasTexture &) = delete;
  CanvasTexture &operator=(const CanvasTexture &) = delete;

  // False for non-positive or oversized dimensions and unsupported formats;
  // update() then returns false and drawTexture() draws nothing.
  bool valid() const { return w_ > 0; }
  int width() const { return w_; }
  int height() const { return h_; }
  PixelFormat format() const { return format_; }
  TextureAlpha alphaMode() const { return alpha_; }
  uint64_t id() const { return id_; } // unique per CanvasTexture, never reused
  // Bumped by every update()/clear(); lets an app see that something changed.
  uint64_t version() const {
    std::lock_guard<std::mutex> lk(m_);
    return version_;
  }

  // Copies the w x h rectangle at (x, y) from `data` (row pitch `strideBytes`,
  // at least w * 4) into the texture, converting straight alpha to
  // premultiplied if the texture was made with TextureAlpha::Straight (done on
  // the CALLING thread, outside the lock). The part outside the texture is
  // clipped away, so edge tiles may overhang it. Returns false only for
  // invalid arguments (invalid texture, null data, negative size, short
  // stride); a rectangle entirely outside the texture returns true and
  // changes nothing. Safe to call from any thread, concurrently.
  bool update(int x, int y, int w, int h, const void *data,
              size_t strideBytes) {
    if (src_ || !valid() || !data || w < 0 || h < 0)
      return false; // a wrapped texture is immutable
    if (w == 0 || h == 0)
      return true;
    const auto minRow = minimumRowBytes(static_cast<uint32_t>(w), format_);
    if (!minRow || strideBytes < *minRow)
      return false;
    const long long x0 = x, y0 = y;
    const long long cx0 = std::max<long long>(x0, 0);
    const long long cy0 = std::max<long long>(y0, 0);
    const long long cx1 = std::min<long long>(x0 + w, w_);
    const long long cy1 = std::min<long long>(y0 + h, h_);
    if (cx1 <= cx0 || cy1 <= cy0)
      return true;
    const size_t rw = static_cast<size_t>(cx1 - cx0);
    const size_t rh = static_cast<size_t>(cy1 - cy0);
    const uint8_t *src = static_cast<const uint8_t *>(data) +
                         static_cast<size_t>(cy0 - y0) * strideBytes +
                         static_cast<size_t>(cx0 - x0) * 4;
    size_t srcStride = strideBytes;
    thread_local std::vector<uint8_t> scratch;
    if (alpha_ == TextureAlpha::Straight) {
      scratch.resize(rw * rh * 4);
      for (size_t r = 0; r < rh; ++r)
        premultiplyRow(src + r * strideBytes, scratch.data() + r * rw * 4, rw);
      src = scratch.data();
      srcStride = rw * 4;
    }
    std::function<void()> n;
    {
      std::lock_guard<std::mutex> lk(m_);
      for (size_t r = 0; r < rh; ++r)
        std::memcpy(&px_[((static_cast<size_t>(cy0) + r) * w_ +
                          static_cast<size_t>(cx0)) *
                         4],
                    src + r * srcStride, rw * 4);
      recordLocked({static_cast<int>(cx0), static_cast<int>(cy0),
                    static_cast<int>(cx1), static_cast<int>(cy1)});
      n = notify_;
    }
    if (n)
      n();
    return true;
  }
  // Places a whole CanvasImage (straight alpha) with its top-left at (x, y).
  // Only valid on a Straight-alpha texture; returns false otherwise.
  bool update(int x, int y, const CanvasImage &img) {
    if (alpha_ != TextureAlpha::Straight || img.width <= 0 || img.height <= 0 ||
        img.pixels.size() < static_cast<size_t>(img.width) * img.height * 4)
      return false;
    return update(x, y, img.width, img.height, img.pixels.data(),
                  static_cast<size_t>(img.width) * 4);
  }
  // Resets every pixel to transparent black.
  void clear() {
    if (src_ || !valid())
      return;
    std::function<void()> n;
    {
      std::lock_guard<std::mutex> lk(m_);
      std::fill(px_.begin(), px_.end(), uint8_t(0));
      recordLocked({0, 0, w_, h_});
      n = notify_;
    }
    if (n)
      n();
  }
  // Called after every update()/clear(), on the calling thread, with no lock
  // held (so it may call back into the CanvasTexture). LiteUI::wake() is the
  // intended callback. Set it before starting the threads that update.
  void setNotify(std::function<void()> fn) {
    std::lock_guard<std::mutex> lk(m_);
    notify_ = std::move(fn);
  }
  // Copies the in-bounds w x h rectangle at (x, y) of the CPU copy out as
  // premultiplied RGBA8, rows contiguous. False if it isn't fully inside.
  bool readPixels(int x, int y, int w, int h, std::vector<uint8_t> &out) const {
    if (!valid() || x < 0 || y < 0 || w <= 0 || h <= 0 || x > w_ - w ||
        y > h_ - h)
      return false;
    out.resize(static_cast<size_t>(w) * h * 4);
    if (src_) { // wrapped: premultiplied on the way out, like an upload
      for (int r = 0; r < h; ++r)
        premultiplyRow(&src_->pixels[(static_cast<size_t>(y + r) * w_ + x) * 4],
                       &out[static_cast<size_t>(r) * w * 4],
                       static_cast<size_t>(w));
      return true;
    }
    std::lock_guard<std::mutex> lk(m_);
    for (int r = 0; r < h; ++r)
      std::memcpy(&out[static_cast<size_t>(r) * w * 4],
                  &px_[(static_cast<size_t>(y + r) * w_ + x) * 4],
                  static_cast<size_t>(w) * 4);
    return true;
  }

  // ---- library-internal: how a GPU cache catches up ----
  // Everything that changed since the consumer last saw version `since`
  // (0 = never seen anything: one full patch). Several rectangles that overlap
  // or sit inside each other are sent once; many scattered ones collapse into
  // their bounding box; mostly-changed becomes a full patch. Pixels are copied
  // under the lock, so the consumer never reads memory a worker is writing.
  void collect(uint64_t since, Delta &out) const {
    out.full = false;
    out.patches.clear();
    std::lock_guard<std::mutex> lk(m_);
    out.version = version_;
    if (!valid())
      return;
    if (since == 0) {
      copyPatchLocked({0, 0, w_, h_}, out);
      out.full = true;
      return;
    }
    if (since >= version_)
      return;
    std::vector<Rect> rs;
    for (const Change &c : log_)
      if (c.version > since)
        rs.push_back(c.r);
    std::vector<Rect> keep;
    for (size_t i = 0; i < rs.size(); ++i) {
      bool inside = false;
      for (size_t j = 0; j < rs.size() && !inside; ++j)
        if (j != i && contains(rs[j], rs[i]) && (!(rs[i] == rs[j]) || j < i))
          inside = true;
      if (!inside)
        keep.push_back(rs[i]);
    }
    long long area = 0;
    for (const Rect &r : keep)
      area += static_cast<long long>(r.width()) * r.height();
    const long long total = static_cast<long long>(w_) * h_;
    if (keep.empty())
      return;
    if (area * 5 >= total * 3) {
      copyPatchLocked({0, 0, w_, h_}, out);
      out.full = true;
    } else if (keep.size() > 16) {
      Rect u = keep[0];
      for (const Rect &r : keep)
        u = {std::min(u.x0, r.x0), std::min(u.y0, r.y0), std::max(u.x1, r.x1),
             std::max(u.y1, r.y1)};
      copyPatchLocked(u, out);
    } else {
      for (const Rect &r : keep)
        copyPatchLocked(r, out);
    }
  }
  // Total number of Textures destroyed so far (all threads). A GPU cache
  // compares it with its last value to know when to look for dead entries.
  static uint64_t deathCount() {
    return deaths_.load(std::memory_order_relaxed);
  }

private:
  using Rect = liteui_canvas_damage::DeviceRect;
  struct Change {
    uint64_t version;
    Rect r;
  };
  static constexpr size_t kMaxLog = 64;
  static bool contains(const Rect &a, const Rect &b) {
    return a.x0 <= b.x0 && a.y0 <= b.y0 && a.x1 >= b.x1 && a.y1 >= b.y1;
  }
  void recordLocked(const Rect &r) {
    ++version_;
    log_.push_back({version_, r});
    if (log_.size() > kMaxLog) { // collapse: a superset is always safe
      Rect u = log_[0].r;
      for (const Change &c : log_)
        u = {std::min(u.x0, c.r.x0), std::min(u.y0, c.r.y0),
             std::max(u.x1, c.r.x1), std::max(u.y1, c.r.y1)};
      log_.assign(1, Change{version_, u});
    }
  }
  // Straight -> premultiplied RGBA8 for `n` pixels (same rounding as the
  // canvas's image upload); opaque pixels are copied as is.
  static void premultiplyRow(const uint8_t *s, uint8_t *d, size_t n) {
    for (size_t i = 0; i < n; ++i, s += 4, d += 4) {
      const unsigned a = s[3];
      if (a == 255) {
        d[0] = s[0];
        d[1] = s[1];
        d[2] = s[2];
      } else {
        d[0] = static_cast<uint8_t>((s[0] * a + 127) / 255);
        d[1] = static_cast<uint8_t>((s[1] * a + 127) / 255);
        d[2] = static_cast<uint8_t>((s[2] * a + 127) / 255);
      }
      d[3] = static_cast<uint8_t>(a);
    }
  }
  void copyPatchLocked(const Rect &r, Delta &out) const {
    Patch p;
    p.x = r.x0;
    p.y = r.y0;
    p.w = r.width();
    p.h = r.height();
    p.px.resize(static_cast<size_t>(p.w) * p.h * 4);
    if (src_) { // wrapped: read the shared image, premultiplying as we go
      for (int row = 0; row < p.h; ++row)
        premultiplyRow(
            &src_->pixels[(static_cast<size_t>(r.y0 + row) * w_ + r.x0) * 4],
            &p.px[static_cast<size_t>(row) * p.w * 4],
            static_cast<size_t>(p.w));
      out.patches.push_back(std::move(p));
      return;
    }
    for (int row = 0; row < p.h; ++row)
      std::memcpy(&p.px[static_cast<size_t>(row) * p.w * 4],
                  &px_[(static_cast<size_t>(r.y0 + row) * w_ + r.x0) * 4],
                  static_cast<size_t>(p.w) * 4);
    out.patches.push_back(std::move(p));
  }

  static inline std::atomic<uint64_t> nextId_{0};
  static inline std::atomic<uint64_t> deaths_{0};
  const uint64_t id_;
  int w_ = 0, h_ = 0;
  const PixelFormat format_;
  const TextureAlpha alpha_;
  std::shared_ptr<const CanvasImage> src_; // set by wrap(): the shared pixels
  mutable std::mutex m_;
  std::vector<uint8_t>
      px_;               // premultiplied RGBA8, w_ * h_ * 4 (empty if wrapped)
  uint64_t version_ = 1; // 0 is reserved for "consumer has seen nothing"
  std::vector<Change> log_;
  std::function<void()> notify_;
};

namespace liteui_texture {
// One window's GPU-side mirror of the Textures it has drawn: a GPU handle per
// CanvasTexture plus the version it holds. The backends (GL, Direct2D, the GL
// test mock) supply only "create from the full pixels" and "apply one patch";
// the bookkeeping lives here, where it can be tested without a GPU. NOT thread
// safe: use it from the UI thread only.
template <class Handle> class TextureTable {
public:
  struct Entry {
    std::weak_ptr<CanvasTexture> weak;
    Handle handle{};
    uint64_t seen = 0; // CanvasTexture::version() the GPU copy reflects
  };
  // Returns the entry for `t`, created or brought up to date first; nullptr
  // when `t` is invalid or create() fails (nothing is stored, so the next
  // call retries). create(const CanvasTexture&, const CanvasTexture::Patch&
  // full, Handle&)
  // -> bool; apply(Handle&, const CanvasTexture::Patch&). *changed is set when
  // anything was uploaded.
  template <class Create, class Apply>
  Entry *sync(const std::shared_ptr<CanvasTexture> &t, Create &&create,
              Apply &&apply, bool *changed = nullptr) {
    if (changed)
      *changed = false;
    if (!t || !t->valid())
      return nullptr;
    auto it = map_.find(t->id());
    if (it == map_.end()) {
      CanvasTexture::Delta d;
      t->collect(0, d);
      Handle h{};
      if (d.patches.empty() || !create(*t, d.patches.front(), h))
        return nullptr;
      Entry e;
      e.weak = t;
      e.handle = std::move(h);
      e.seen = d.version;
      it = map_.emplace(t->id(), std::move(e)).first;
      if (changed)
        *changed = true;
      return &it->second;
    }
    Entry &e = it->second;
    CanvasTexture::Delta d;
    t->collect(e.seen, d);
    for (const CanvasTexture::Patch &p : d.patches)
      apply(e.handle, p);
    if (changed && !d.patches.empty())
      *changed = true;
    e.seen = d.version;
    return &e;
  }
  // Drops the entries whose CanvasTexture has been destroyed, calling
  // destroy(Handle&) on each. Does nothing unless some CanvasTexture died since
  // the last call, so it is cheap to call on every draw.
  template <class Destroy> void sweep(Destroy &&destroy) {
    const uint64_t deaths = CanvasTexture::deathCount();
    if (deaths == lastDeaths_)
      return;
    lastDeaths_ = deaths;
    for (auto it = map_.begin(); it != map_.end();) {
      if (it->second.weak.expired()) {
        destroy(it->second.handle);
        it = map_.erase(it);
      } else {
        ++it;
      }
    }
  }
  // Drops every entry (device or context loss; or shutdown, with a destroy
  // that really frees). On loss pass a destroy that does nothing: the GPU
  // objects are already gone, and the next draw rebuilds them from the CPU
  // copy.
  template <class Destroy> void clear(Destroy &&destroy) {
    for (auto &kv : map_)
      destroy(kv.second.handle);
    map_.clear();
  }
  size_t size() const { return map_.size(); }

private:
  std::unordered_map<uint64_t, Entry> map_;
  uint64_t lastDeaths_ = 0;
};
} // namespace liteui_texture
