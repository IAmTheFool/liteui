#pragma once

#include "liteui/core/input.hpp"

#include <xkbcommon/xkbcommon.h>

// xkb keysym -> liteui Key (Key::Unknown for keys liteui has no name for).
Key xkbKeysymToKey(xkb_keysym_t sym);
