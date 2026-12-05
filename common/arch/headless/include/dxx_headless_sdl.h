/*
 * This file is part of the DXX-Rebirth project <https://github.com/dxx-rebirth/dxx-rebirth/>.
 * It is copyright by its individual contributors, as recorded in the
 * project's Git history.  See COPYING.txt at the top level for license
 * terms and a link to the Git history.
 */
/*
 * Header-only stand-in for the handful of SDL declarations that shared
 * headers mention.  It is only on the include path when `dedicated=1`.
 *
 * A headless dedicated server never opens a window, never plays audio, and
 * never reads an input device, so none of these declarations is ever backed
 * by a function in libSDL.  Nothing here may call into SDL, and no build that
 * includes this file may link against SDL.
 */
#pragma once

#include <cstdint>

#define SDL_MAJOR_VERSION	2
#define SDL_MINOR_VERSION	0
#define SDL_PATCHLEVEL	0

using Uint8 = std::uint8_t;
using Sint8 = std::int8_t;
using Uint16 = std::uint16_t;
using Sint16 = std::int16_t;
using Uint32 = std::uint32_t;
using Sint32 = std::int32_t;
using Uint64 = std::uint64_t;
using Sint64 = std::int64_t;

using SDL_Keycode = Sint32;

struct SDL_Window;
struct SDL_Surface;
struct SDL_RWops;
struct SDL_AudioSpec;
struct SDL_AudioStream;

