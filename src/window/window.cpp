// window/window.cpp
//
// The public LiteUI class: a thin facade over LiteUIImpl.

#include <liteui/window.hpp>

#include "window/window_impl.hpp"

namespace {
LiteUI *liteui_currentFacade_ = nullptr;
} // namespace

LiteUI::LiteUI(const std::string &title, int width, int height,
               bool hideTitlebar)
    : p_(new LiteUIImpl(title, width, height, hideTitlebar)) {
  liteui_currentFacade_ = this;
}

LiteUI::~LiteUI() {
  if (liteui_currentFacade_ == this)
    liteui_currentFacade_ = nullptr;
  delete p_;
}

void LiteUI::run() { p_->run(); }

void LiteUI::setRoot(View view) { p_->setRoot(std::move(view)); }

void LiteUI::requestClose() { p_->requestClose(); }

void LiteUI::requestMinimize() { p_->requestMinimize(); }

void LiteUI::requestMaximize() { p_->requestMaximize(); }

void LiteUI::requestMove() { p_->requestMove(); }

bool LiteUI::isMaximized() const { return p_->isMaximized(); }

void LiteUI::setOnCloseRequest(std::function<void()> fn) {
  p_->setOnCloseRequest(std::move(fn));
}

void LiteUI::forceClose() { p_->forceClose(); }

KeyModifiers LiteUI::modifiers() const { return p_->modifiers(); }

int LiteUI::addInterval(int ms, std::function<void()> fn) {
  return p_->addInterval(ms, std::move(fn));
}

void LiteUI::removeInterval(int handle) { p_->removeInterval(handle); }

void LiteUI::setWindowBackground(Color c) { p_->setWindowBackground(c); }

void LiteUI::setScrollbarColors(Color track, Color thumb) {
  p_->setScrollbarColors(track, thumb);
}

void LiteUI::addShortcut(KeyModifiers mods, Key key, std::function<void()> fn) {
  p_->addShortcut(mods, key, std::move(fn));
}

void LiteUI::requestRepaint() { p_->requestRepaint(); }

LiteUI *LiteUI::current() { return liteui_currentFacade_; }

void LiteUI::wake() { p_->wake(); }

float LiteUI::contentScale() const { return p_->contentScale(); }

void LiteUI::setScaleChangedHandler(std::function<void()> fn) {
  p_->setScaleChangedHandler(std::move(fn));
}

void LiteUI::setFileDropHandler(std::function<void(DropEvent &)> fn) {
  p_->setFileDropHandler(std::move(fn));
}

void LiteUI::setWakeHandler(std::function<void()> fn) {
  p_->setWakeHandler(std::move(fn));
}
