/*
 * This file is part of the DXX-Rebirth project <https://github.com/dxx-rebirth/dxx-rebirth/>.
 * It is copyright by its individual contributors, as recorded in the
 * project's Git history.  See COPYING.txt at the top level for license
 * terms and a link to the Git history.
 */
/*
 *
 * Headless event dispatch.  There are no input devices, so event_poll only
 * delivers the begin-loop, idle, and end-loop notifications.
 *
 */

#include <algorithm>
#include "event.h"
#include "key.h"
#include "mouse.h"
#include "window.h"
#include "timer.h"
#include "cmd.h"
#include "config.h"
#include "inferno.h"
#include "args.h"

namespace dcx {

window_event_result event_poll()
{
	const window *const front_window = window_get_front();
	window_event_result highest_result = window_event_result::ignored;
	event_send(d_event_begin_loop{});
	// A front window that changed during begin-loop must not receive an idle event
	// that was meant for its predecessor.
	if (front_window == window_get_front())
	{
		const d_event ievent{event_type::idle};
		highest_result = std::max(event_send(ievent), highest_result);
	}
	event_send(d_event_end_loop{});
	return highest_result;
}

void event_flush()
{
}

window_event_result call_default_handler(const d_event &event)
{
	return standard_handler(event);
}

window_event_result event_send(const d_event &event)
{
	window *wind;
	window_event_result handled = window_event_result::ignored;

	for (wind = window_get_front(); wind && handled == window_event_result::ignored; wind = window_get_prev(*wind))
		if (wind->is_visible())
		{
			handled = wind->send_event(event);

			if (handled == window_event_result::deleted) // break away if necessary: window_send_event() could have closed wind by now
				break;
			if (wind->is_modal())
				break;
		}

	if (handled == window_event_result::ignored)
		return call_default_handler(event);

	return handled;
}

// Process one iteration of the event loop: poll (no devices), run queued
// commands, and give every visible window a chance to run its frame.
window_event_result event_process()
{
	window *wind = window_get_front();
	window_event_result highest_result;

	timer_update();

	highest_result = event_poll();

	cmd_queue_process();

	if ((highest_result == window_event_result::deleted) || (window_get_front() != wind))
		return highest_result;

	const d_event event{event_type::window_draw};
	for (wind = window_get_first(); wind != nullptr;)
	{
		if (wind->is_visible())
		{
			auto prev = window_get_prev(*wind);
			auto result = wind->send_event(event);
			highest_result = std::max(result, highest_result);
			if (result == window_event_result::deleted)
			{
				if (!prev)
				{
					wind = window_get_first();
					continue;
				}
				wind = prev;
			}
		}
		wind = window_get_next(*wind);
	}

	gr_flip();

	return highest_result;
}

void event_enable_focus()
{
	mouse_disable_cursor();
}

void event_disable_focus()
{
	mouse_enable_cursor();
}

}
