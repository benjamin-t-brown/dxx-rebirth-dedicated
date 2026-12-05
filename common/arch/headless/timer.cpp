/*
 * This file is part of the DXX-Rebirth project <https://github.com/dxx-rebirth/dxx-rebirth/>.
 * It is copyright by its individual contributors, as recorded in the
 * project's Git history.  See COPYING.txt at the top level for license
 * terms and a link to the Git history.
 */
/*
 *
 * Headless timer functions, using only the C++ standard library
 *
 */

#include <chrono>
#include <thread>

#include "fwd-game.h"
#include "maths.h"
#include "timer.h"
#include "config.h"
#include "game.h"
#include "multi.h"

namespace dcx {

namespace {

using clock_type = std::chrono::steady_clock;

// Milliseconds since the first call.  Truncated to 32 bits, like SDL_GetTicks,
// so that callers observe the same wraparound behavior.
static uint32_t headless_ticks()
{
	static const auto epoch = clock_type::now();
	return static_cast<uint32_t>(std::chrono::duration_cast<std::chrono::milliseconds>(clock_type::now() - epoch).count());
}

static fix64 F64_RunTime = 0;

}

fix64 timer_update()
{
	static bool already_initialized;
	static fix64 last_tv;
	const fix64 cur_tv = static_cast<fix64>(headless_ticks()) * F1_0 / 1000;
	const fix64 prev_tv = last_tv;
	fix64 runtime = F64_RunTime;
	last_tv = cur_tv;
	if (unlikely(!already_initialized))
	{
		already_initialized = true;
	}
	else if (likely(prev_tv < cur_tv))
		F64_RunTime = (runtime += (cur_tv - prev_tv));
	return runtime;
}

fix64 timer_query()
{
	return F64_RunTime;
}

void timer_delay_ms(const unsigned milliseconds)
{
	std::this_thread::sleep_for(std::chrono::milliseconds(milliseconds));
}

// Replacement for timer_delay which considers calc time the program needs between frames (not reentrant)
void timer_delay_bound(const unsigned bound)
{
	static uint32_t FrameStart;

	uint32_t start = FrameStart;
	const auto multiplayer{+(Game_mode & GM_MULTI)};
	for (;;)
	{
		const uint32_t tv_now = headless_ticks();
		if (multiplayer)
			multi_do_frame(); // during long wait, keep packets flowing
		timer_delay_ms(1);
		if (unlikely(start > tv_now))
			start = tv_now;
		if (unlikely(tv_now - start >= bound))
		{
			FrameStart = tv_now;
			break;
		}
	}
}

}
