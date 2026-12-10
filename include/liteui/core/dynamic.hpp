#pragma once

#include <functional>
#include <variant>

// A field settable as either a fixed value or a callback polled after each
// dispatched event (see checkForUpdates) — lets author code write
// `x = "hello";` or `x = []{ return someVar; };` through plain assignment.
template <class T> using Dynamic = std::variant<T, std::function<T()>>;

// What every read site outside checkForUpdates should call: the stored
// value directly if it's static (always fresh, no indirection), or `cache`
// — the last value checkForUpdates polled from the callback — if dynamic.
template <class T>
inline const T &resolveDynamic(const Dynamic<T> &field, const T &cache) {
  if (auto *v = std::get_if<T>(&field))
    return *v;
  return cache; // NOLINT(bugprone-return-const-ref-from-parameter)
}

// The result may alias `cache`, so a temporary there would dangle as soon as
// the full expression ends. Reject it at compile time.
template <class T>
const T &resolveDynamic(const Dynamic<T> &, T &&) = delete;

// For a Dynamic<> field built from a source that's inherently never a
// callback (Canvas::setFont's plain params, a TextInput's
// plain fields, ...) — no polled cache exists or is needed for these, so
// there's nothing to fall back to. Throws (via std::get) if that
// assumption is ever violated, rather than silently resolving to a wrong
// default.
template <class T> inline const T &resolveStatic(const Dynamic<T> &field) {
  return std::get<T>(field);
}

// ---------------- Layout engine: Size / Style / View ----------------