// src/clipboard/clipboard_wayland.cpp

// Clipboard: native Wayland backend (wl_data_device).

#include "clipboard/clipboard_internal.hpp"
#include "platform/linux_common.hpp"
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <utility>
#include <vector>
#include "core/drop.hpp"

namespace liteui_clipboard {
namespace detail {
const std::vector<std::string> & WlClipboard::textMimes() {
    static const std::vector<std::string> m = {
        "text/plain;charset=utf-8", "text/plain", "UTF8_STRING", "STRING",
        "TEXT"};
    return m;
  }

void WlClipboard::bindManager(wl_registry *registry, uint32_t name, uint32_t version) {
    if (mgr_)
      return;
    mgr_ = static_cast<wl_data_device_manager *>(wl_registry_bind(
        registry, name, &wl_data_device_manager_interface,
        std::min<uint32_t>(version, 3)));
    createDevice();
  }

void WlClipboard::shutdown() {
    if (nativeClipboard() == this)
      nativeClipboard() = nullptr;
    for (Writer &w : writers_)
      if (w.fd >= 0)
        ::close(w.fd);
    writers_.clear();
    for (DropReader &r : readers_)
      if (r.fd >= 0)
        ::close(r.fd);
    readers_.clear();
    dnd_ = {};
    hooks_ = {};
    // A selection we still own dies with this process. Hand it to wl-copy /
    // xclip first so it survives, as tool-made copies always did.
    if (persistOnExit() && src_ && srcData_ && !srcData_->empty())
      persist();
    if (src_) {
      wl_data_source_destroy(src_);
      src_ = nullptr;
    }
    srcData_.reset();
    srcKind_ = SrcKind::None;
    srcMimes_.clear();
    for (OfferInfo &o : offers_)
      wl_data_offer_destroy(o.offer);
    offers_.clear();
    selOffer_ = nullptr;
    if (dev_) {
#ifdef WL_DATA_DEVICE_RELEASE_SINCE_VERSION
      if (wl_data_device_get_version(dev_) >= WL_DATA_DEVICE_RELEASE_SINCE_VERSION)
        wl_data_device_release(dev_);
      else
#endif
        wl_data_device_destroy(dev_);
      dev_ = nullptr;
    }
    if (mgr_) {
      wl_data_device_manager_destroy(mgr_);
      mgr_ = nullptr;
    }
    seat_ = nullptr;
    focused_ = false;
    haveSerial_ = false;
  }

size_t WlClipboard::appendPollFds(std::vector<pollfd> &fds) const {
    for (const Writer &w : writers_)
      fds.push_back({w.fd, POLLOUT, 0});
    for (const DropReader &r : readers_)
      fds.push_back({r.fd, POLLIN, 0});
    polledWriters_ = writers_.size();
    polledReaders_ = readers_.size();
    return polledWriters_ + polledReaders_;
  }

int WlClipboard::pollTimeoutMs() const {
    if (readers_.empty())
      return -1;
    const auto now = Clock::now();
    long best = -1;
    for (const DropReader &r : readers_) {
      const auto dl = std::min(r.last + std::chrono::milliseconds(kReadIdleMs),
                               r.start + std::chrono::milliseconds(kReadTotalMs));
      const long ms = static_cast<long>(
          std::max<long long>(0, std::chrono::duration_cast<std::chrono::milliseconds>(dl - now).count()) + 1);
      if (best < 0 || ms < best)
        best = ms;
    }
    return static_cast<int>(best);
  }

void WlClipboard::servicePolled(const pollfd *fds, size_t n) {
    const size_t nw = std::min(polledWriters_, n);
    const size_t nr = std::min(polledReaders_, n - nw);
    polledWriters_ = polledReaders_ = 0;
    size_t keep = 0;
    for (size_t i = 0; i < writers_.size(); ++i) {
      const bool finished =
          (i < nw && fds[i].revents != 0) ? pumpWriter(writers_[i]) : false;
      if (!finished) {
        if (keep != i)
          writers_[keep] = std::move(writers_[i]);
        ++keep;
      }
    }
    writers_.resize(keep);
    serviceReaders(fds + nw, nr);
  }

ClipStatus WlClipboard::hasPng() {
    if (src_) // we own the selection (the echo event may not have arrived yet)
      return srcKind_ == SrcKind::Image ? ClipStatus::Ok : ClipStatus::None;
    return (selOffer_ && offerHasPng(selOffer_)) ? ClipStatus::Ok
                                                 : ClipStatus::None;
  }

ClipStatus WlClipboard::readPng(std::vector<uint8_t> &png) {
    png.clear();
    // Our own selection: serve it directly. Asking the compositor would make
    // us wait on ourselves (we are blocked right here).
    if (src_) {
      if (srcKind_ != SrcKind::Image || !srcData_)
        return ClipStatus::None;
      png = *srcData_;
      return ClipStatus::Ok;
    }
    if (!selOffer_ || !offerHasPng(selOffer_))
      return ClipStatus::None;
    const ClipStatus st = receive(kPng, kMaxImageBytes, png);
    if (st != ClipStatus::Ok)
      return st;
    if (!hasPngSignature(png)) {
      png.clear();
      return ClipStatus::Error;
    }
    return ClipStatus::Ok;
  }

ClipStatus WlClipboard::writePng(const std::vector<uint8_t> &png) {
    if (png.empty())
      return ClipStatus::Error;
    return setSelection(SrcKind::Image, {std::string(kPng)},
                        std::vector<uint8_t>(png));
  }

ClipStatus WlClipboard::readText(std::string &utf8) {
    utf8.clear();
    if (src_) {
      if (srcKind_ != SrcKind::Text || !srcData_)
        return ClipStatus::None;
      utf8.assign(srcData_->begin(), srcData_->end());
      return ClipStatus::Ok;
    }
    if (!selOffer_)
      return ClipStatus::None;
    bool latin1 = false;
    const std::string mime = pickTextMime(selOffer_, latin1);
    if (mime.empty())
      return ClipStatus::None;
    std::vector<uint8_t> bytes;
    const ClipStatus st = receive(mime, kMaxTextBytes, bytes);
    if (st != ClipStatus::Ok)
      return st;
    if (latin1) {
      utf8.reserve(bytes.size() + bytes.size() / 4);
      for (const uint8_t b : bytes) {
        if (b < 0x80) {
          utf8.push_back(static_cast<char>(b));
        } else {
          utf8.push_back(static_cast<char>(0xC0 | (b >> 6)));
          utf8.push_back(static_cast<char>(0x80 | (b & 0x3F)));
        }
      }
    } else {
      utf8.assign(bytes.begin(), bytes.end());
    }
    return ClipStatus::Ok;
  }

void WlClipboard::createDevice() {
    if (dev_ || !mgr_ || !seat_)
      return;
    dev_ = wl_data_device_manager_get_data_device(mgr_, seat_);
    if (!dev_)
      return;
    wl_data_device_add_listener(dev_, &deviceListener, this);
    nativeClipboard() = this;
  }

ClipStatus WlClipboard::setSelection(SrcKind kind, const std::vector<std::string> &mimes,
                          std::vector<uint8_t> bytes) {
    if (!canWrite())
      return ClipStatus::Unsupported;
    wl_data_source *ns = wl_data_device_manager_create_data_source(mgr_);
    if (!ns)
      return ClipStatus::Error;
    wl_data_source_add_listener(ns, &sourceListener, this);
    for (const std::string &m : mimes)
      wl_data_source_offer(ns, m.c_str());
    if (src_)
      wl_data_source_destroy(src_);
    src_ = ns;
    srcKind_ = kind;
    srcMimes_ = mimes;
    srcData_ = std::make_shared<const std::vector<uint8_t>>(std::move(bytes));
    wl_data_device_set_selection(dev_, ns, serial_);
    flush();
    return ClipStatus::Ok;
  }

ClipStatus WlClipboard::receive(const std::string &mime, size_t limit,
                     std::vector<uint8_t> &out) {
    out.clear();
    int fds[2];
    if (pipe2(fds, O_CLOEXEC) != 0)
      return ClipStatus::Error;
    wl_data_offer_receive(selOffer_, mime.c_str(), fds[1]);
    ::close(fds[1]); // the compositor now holds the write end
    flush();

    const auto deadline =
        Clock::now() + std::chrono::milliseconds(kReadTotalMs);
    bool ok = true, tooBig = false;
    uint8_t buf[65536];
    for (;;) {
      const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(
                            deadline - Clock::now())
                            .count();
      if (left <= 0) {
        ok = false;
        break;
      }
      pollfd p{fds[0], POLLIN, 0};
      const int r = ::poll(&p, 1, static_cast<int>(std::min<long>(left, kReadIdleMs)));
      if (r < 0 && errno == EINTR)
        continue;
      if (r <= 0) { // timeout (source stalled) or poll error
        ok = false;
        break;
      }
      const ssize_t n = ::read(fds[0], buf, sizeof(buf));
      if (n < 0 && (errno == EINTR || errno == EAGAIN))
        continue;
      if (n < 0) {
        ok = false;
        break;
      }
      if (n == 0) // EOF: the source finished
        break;
      if (out.size() + static_cast<size_t>(n) > limit) {
        tooBig = true;
        break;
      }
      out.insert(out.end(), buf, buf + n);
    }
    ::close(fds[0]);
    if (!ok || tooBig) {
      out.clear();
      return ClipStatus::Error;
    }
    return out.empty() ? ClipStatus::None : ClipStatus::Ok;
  }

std::string WlClipboard::normMime(const std::string &m) {
    std::string r;
    for (const char c : m)
      if (c != ' ')
        r.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    return r;
  }

std::string WlClipboard::pickTextMime(wl_data_offer *o, bool &latin1) {
    latin1 = false;
    const OfferInfo *info = findOffer(o);
    if (!info)
      return {};
    static const char *const pref[] = {"text/plain;charset=utf-8",
                                       "utf8_string", "text/plain", "string"};
    for (const char *p : pref)
      for (const std::string &m : info->mimes)
        if (normMime(m) == p) {
          latin1 = std::strcmp(p, "string") == 0;
          return m;
        }
    return {};
  }

void WlClipboard::persist() {
    const Tools &t = tools();
    const std::string &cmd =
        srcKind_ == SrcKind::Text ? t.copyCmd : t.imageCopyCmd;
    if (cmd.empty() || srcKind_ == SrcKind::None)
      return;
    SigPipeGuard guard;
    FILE *pipe = popen((cmd + " 2>/dev/null").c_str(), "w");
    if (!pipe)
      return;
    std::fwrite(srcData_->data(), 1, srcData_->size(), pipe);
    pclose(pipe);
  }

bool WlClipboard::srcOffers(const char *mime) const {
    for (const std::string &m : srcMimes_)
      if (m == mime)
        return true;
    return false;
  }

void WlClipboard::flush() {
    if (!display_)
      return;
    for (int tries = 0; tries < 50; ++tries) {
      if (wl_display_flush(display_) != -1 || errno != EAGAIN)
        return;
      pollfd p{wl_display_get_fd(display_), POLLOUT, 0};
      ::poll(&p, 1, 100);
    }
  }

WlClipboard::OfferInfo * WlClipboard::findOffer(wl_data_offer *o) {
    for (OfferInfo &i : offers_)
      if (i.offer == o)
        return &i;
    return nullptr;
  }

bool WlClipboard::offerHasPng(wl_data_offer *o) {
    const OfferInfo *i = findOffer(o);
    if (!i)
      return false;
    for (const std::string &m : i->mimes)
      if (m == kPng)
        return true;
    return false;
  }

void WlClipboard::dropOffer(wl_data_offer *o) {
    for (size_t i = 0; i < offers_.size(); ++i)
      if (offers_[i].offer == o) {
        wl_data_offer_destroy(o);
        offers_.erase(offers_.begin() + static_cast<std::ptrdiff_t>(i));
        break;
      }
    if (selOffer_ == o)
      selOffer_ = nullptr;
  }

void WlClipboard::dropDndOffers() {
    for (size_t i = 0; i < offers_.size();) {
      if (offers_[i].dnd && !offers_[i].busy) {
        wl_data_offer_destroy(offers_[i].offer);
        offers_.erase(offers_.begin() + static_cast<std::ptrdiff_t>(i));
      } else {
        ++i;
      }
    }
  }

bool WlClipboard::pumpWriter(Writer &w) {
    SigPipeGuard guard; // a reader that closed early must not kill the app
    while (w.off < w.data->size()) {
      const size_t chunk = std::min<size_t>(w.data->size() - w.off, 65536);
      const ssize_t k = ::write(w.fd, w.data->data() + w.off, chunk);
      if (k > 0) {
        w.off += static_cast<size_t>(k);
        continue;
      }
      if (k < 0 && errno == EINTR)
        continue;
      if (k < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
        return false; // pipe full: resume when poll() says POLLOUT
      break;          // EPIPE or another error: the reader is gone
    }
    ::close(w.fd);
    w.fd = -1;
    return true;
  }

bool WlClipboard::hasMimeNoCase(const OfferInfo &i, const char *want,
                            std::string *spelling) {
    for (const std::string &m : i.mimes)
      if (normMime(m) == want) {
        if (spelling)
          *spelling = m;
        return true;
      }
    return false;
  }

void WlClipboard::applyAccept(bool ok) {
    DndSession &d = dnd_;
    if (!d.active || !d.offer)
      return;
    const bool want = ok && (d.files || d.text);
    if (d.sentOnce && want == d.accepted)
      return;
    d.sentOnce = true;
    d.accepted = want;
    wl_data_offer_accept(d.offer, d.serial, want ? d.mime.c_str() : nullptr);
    if (wl_data_offer_get_version(d.offer) >= 3) {
      const uint32_t a = want ? WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY
                              : WL_DATA_DEVICE_MANAGER_DND_ACTION_NONE;
      wl_data_offer_set_actions(d.offer, a, a);
    }
    if (display_)
      wl_display_flush(display_);
  }

void WlClipboard::startDropRead(float x, float y) {
    DndSession d = dnd_;
    dnd_ = {};
    int fds[2];
    if (::pipe2(fds, O_CLOEXEC) != 0) {
      failDrop(d.offer);
      return;
    }
    const int fl = fcntl(fds[0], F_GETFL);
    if (fl >= 0)
      fcntl(fds[0], F_SETFL, fl | O_NONBLOCK); // only OUR end
    if (OfferInfo *i = findOffer(d.offer))
      i->busy = true;
    wl_data_offer_receive(d.offer, d.mime.c_str(), fds[1]);
    ::close(fds[1]);
    if (display_)
      wl_display_flush(display_);
    DropReader r;
    r.fd = fds[0];
    r.offer = d.offer;
    r.files = d.files;
    r.latin1 = d.latin1 && !d.files;
    r.x = x;
    r.y = y;
    r.start = r.last = Clock::now();
    readers_.push_back(std::move(r));
  }

void WlClipboard::failDrop(wl_data_offer *o) {
    if (OfferInfo *i = findOffer(o))
      i->busy = false;
    dropOffer(o);
    if (hooks_.leave)
      hooks_.leave();
  }

WlClipboard::ReadState WlClipboard::pumpReader(DropReader &r) {
    char tmp[4096];
    for (;;) {
      const ssize_t k = ::read(r.fd, tmp, sizeof tmp);
      if (k > 0) {
        r.buf.append(tmp, static_cast<size_t>(k));
        r.last = Clock::now();
        if (r.buf.size() > kMaxDropBytes)
          return ReadState::Failed;
        continue;
      }
      if (k == 0)
        return ReadState::Done;
      if (errno == EINTR)
        continue;
      if (errno == EAGAIN || errno == EWOULDBLOCK)
        return ReadState::Pending;
      return ReadState::Failed;
    }
  }

void WlClipboard::serviceReaders(const pollfd *fds, size_t n) {
    if (readers_.empty())
      return;
    const auto now = Clock::now();
    std::vector<DropReader> done, failed;
    size_t keep = 0;
    for (size_t i = 0; i < readers_.size(); ++i) {
      DropReader &r = readers_[i];
      ReadState st = ReadState::Pending;
      if (i < n && fds[i].revents != 0)
        st = pumpReader(r);
      if (st == ReadState::Pending &&
          (now - r.last > std::chrono::milliseconds(kReadIdleMs) ||
           now - r.start > std::chrono::milliseconds(kReadTotalMs)))
        st = ReadState::Failed;
      if (st == ReadState::Pending) {
        if (keep != i)
          readers_[keep] = std::move(readers_[i]);
        ++keep;
      } else if (st == ReadState::Done) {
        done.push_back(std::move(r));
      } else {
        failed.push_back(std::move(r));
      }
    }
    readers_.resize(keep);
    // Callbacks run app code: only after readers_ is consistent again.
    for (DropReader &r : failed) {
      ::close(r.fd);
      failDrop(r.offer);
    }
    for (DropReader &r : done)
      completeDrop(r);
  }

void WlClipboard::completeDrop(DropReader &r) {
    ::close(r.fd);
    r.fd = -1;
    std::vector<std::string> paths;
    std::string text;
    if (r.files) {
      std::vector<std::string> other;
      paths = liteui_drop::parseUriList(r.buf, &other);
      if (paths.empty() && !other.empty()) {
        for (size_t i = 0; i < other.size(); ++i)
          text += (i ? "\n" : "") + other[i];
      }
    } else {
      text = r.latin1 ? liteui_drop::latin1ToUtf8(r.buf) : std::move(r.buf);
      while (!text.empty() && text.back() == '\0')
        text.pop_back();
    }
    // Tell the source we are done (v3, and only valid after a negotiated
    // action — guaranteed here: we only read after checking it), then free it.
    if (OfferInfo *i = findOffer(r.offer))
      i->busy = false;
    if (wl_data_offer_get_version(r.offer) >= 3)
      wl_data_offer_finish(r.offer);
    dropOffer(r.offer);
    if (display_)
      wl_display_flush(display_);
    if (paths.empty() && text.empty()) {
      if (hooks_.leave)
        hooks_.leave();
      return;
    }
    if (hooks_.drop)
      hooks_.drop(r.x, r.y, std::move(paths), std::move(text));
  }

void WlClipboard::devDataOffer(void *d, wl_data_device *, wl_data_offer *o) {
    auto *self = static_cast<WlClipboard *>(d);
    OfferInfo info;
    info.offer = o;
    self->offers_.push_back(std::move(info));
    wl_data_offer_add_listener(o, &offerListener, self);
  }

void WlClipboard::devEnter(void *d, wl_data_device *, uint32_t serial,
                       wl_surface *, wl_fixed_t fx, wl_fixed_t fy,
                       wl_data_offer *o) {
    auto *self = static_cast<WlClipboard *>(d);
    if (!o)
      return;
    OfferInfo *i = self->findOffer(o);
    if (!i)
      return;
    i->dnd = true;
    // A drag we never saw end (a compositor that skipped `leave`).
    if (self->dnd_.active && self->dnd_.offer != o) {
      self->dnd_ = {};
      self->dropDndOffers();
      i = self->findOffer(o);
      if (!i)
        return;
    }
    DndSession &s = self->dnd_;
    s = {};
    s.active = true;
    s.offer = o;
    s.serial = serial;
    s.files = hasMimeNoCase(*i, "text/uri-list", &s.mime);
    if (!s.files) {
      bool latin1 = false;
      s.mime = self->pickTextMime(o, latin1);
      s.latin1 = latin1;
    }
    s.text = !s.files && !s.mime.empty();
    s.lastX = static_cast<float>(wl_fixed_to_double(fx));
    s.lastY = static_cast<float>(wl_fixed_to_double(fy));
    bool ok = false;
    if (self->hooks_.enter)
      ok = self->hooks_.enter(static_cast<float>(wl_fixed_to_double(fx)),
                              static_cast<float>(wl_fixed_to_double(fy)),
                              s.files, s.text);
    self->applyAccept(ok);
  }

void WlClipboard::devLeave(void *d, wl_data_device *) {
    auto *self = static_cast<WlClipboard *>(d);
    const bool wasActive = self->dnd_.active;
    self->dnd_ = {};
    if (wasActive && self->hooks_.leave)
      self->hooks_.leave();
    self->dropDndOffers(); // a read in flight keeps its offer (busy)
  }

void WlClipboard::devMotion(void *d, wl_data_device *, uint32_t, wl_fixed_t fx,
                        wl_fixed_t fy) {
    auto *self = static_cast<WlClipboard *>(d);
    if (!self->dnd_.active)
      return;
    bool ok = false;
    if (self->hooks_.over)
      ok = self->hooks_.over(static_cast<float>(wl_fixed_to_double(fx)),
                             static_cast<float>(wl_fixed_to_double(fy)));
    self->applyAccept(ok);
    self->dnd_.lastX = static_cast<float>(wl_fixed_to_double(fx));
    self->dnd_.lastY = static_cast<float>(wl_fixed_to_double(fy));
  }

void WlClipboard::devDrop(void *d, wl_data_device *) {
    auto *self = static_cast<WlClipboard *>(d);
    DndSession &s = self->dnd_;
    if (!s.active || !s.offer) {
      self->dropDndOffers();
      return;
    }
    // finish() is a protocol ERROR unless an action was negotiated, so only
    // go on when the compositor confirmed one (v3) and we accepted.
    const bool v3 = wl_data_offer_get_version(s.offer) >= 3;
    const bool actionOk =
        !v3 || s.action == WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY;
    if (!s.accepted || !actionOk || (!s.files && !s.text)) {
      self->dnd_ = {};
      if (self->hooks_.leave)
        self->hooks_.leave();
      self->dropDndOffers();
      return;
    }
    self->startDropRead(s.lastX, s.lastY);
  }

void WlClipboard::devSelection(void *d, wl_data_device *, wl_data_offer *o) {
    auto *self = static_cast<WlClipboard *>(d);
    wl_data_offer *old = self->selOffer_;
    self->selOffer_ = o; // may be null: the clipboard was cleared
    if (old && old != o)
      self->dropOffer(old);
  }

void WlClipboard::srcSend(void *d, wl_data_source *s, const char *mime,
                      int32_t fd) {
    auto *self = static_cast<WlClipboard *>(d);
    if (s != self->src_ || !self->srcData_ || !self->srcOffers(mime)) {
      ::close(fd);
      return;
    }
    const int fl = fcntl(fd, F_GETFL);
    if (fl >= 0)
      fcntl(fd, F_SETFL, fl | O_NONBLOCK);
    fcntl(fd, F_SETFD, FD_CLOEXEC);
    Writer w;
    w.fd = fd;
    w.data = self->srcData_;
    if (!self->pumpWriter(w)) // pipe full: finish from the poll() loop
      self->writers_.push_back(std::move(w));
  }

void WlClipboard::srcCancelled(void *d, wl_data_source *s) {
    auto *self = static_cast<WlClipboard *>(d);
    if (s == self->src_) {
      self->src_ = nullptr;
      self->srcData_.reset(); // in-flight writes still hold their own copy
      self->srcKind_ = SrcKind::None;
      self->srcMimes_.clear();
    }
    wl_data_source_destroy(s);
  }
} // namespace detail
} // namespace liteui_clipboard
