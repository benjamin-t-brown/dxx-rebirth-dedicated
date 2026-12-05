/*
 * This file is part of the DXX-Rebirth project <https://github.com/dxx-rebirth/dxx-rebirth/>.
 * It is copyright by its individual contributors, as recorded in the
 * project's Git history.  See COPYING.txt at the top level for license
 * terms and a link to the Git history.
 */
/*
 *
 * Headless keyboard driver.  There is no keyboard, so the pressed-key table
 * stays empty and the only key events are the ones that game code
 * synthesizes with event_keycommand_send.
 *
 */

#include <algorithm>
#include <array>
#include <cstring>
#include "dxxsconf.h"
#include "event.h"
#include "key.h"
#include "timer.h"
#include "window.h"
#include "args.h"
#include "dsx-ns.h"

namespace dcx {

namespace {

struct d_event_keycommand : d_event
{
	const unsigned keycode;
	const source src;
	constexpr d_event_keycommand(const event_type t, const unsigned keycode, const source src) :
		d_event{t}, keycode{keycode}, src{src}
	{
	}
};

}

pressed_keys keyd_pressed;
fix64 keyd_time_when_last_pressed;
std::array<unsigned char, KEY_BUFFER_SIZE> unicode_frame_buffer;

// Same labels as the SDL driver, so that key names in saved configuration
// files and in log output agree.  Entries past the end of the table are
// zero-initialized, as in the SDL driver.
constexpr std::array<key_props, 256> key_properties = {{
#include "key_table.inc"
}};

unsigned char key_ascii()
{
	return 255;
}

void pressed_keys::update(const std::size_t keycode, const uint8_t down)
{
	constexpr unsigned all_modifiers_combined = KEY_SHIFTED | KEY_ALTED | KEY_CTRLED | KEY_DEBUGGED | KEY_METAED;
	constexpr unsigned all_modifiers_shifted = all_modifiers_combined >> modifier_shift;
	static_assert(all_modifiers_combined == all_modifiers_shifted << modifier_shift, "shift error");
	static_assert(all_modifiers_shifted == static_cast<uint8_t>(all_modifiers_shifted), "truncation error");
	uint8_t mask;
	keyd_pressed.update_pressed(keycode, down);
	switch (keycode)
	{
		case KEY_LSHIFT:
		case KEY_RSHIFT:
			mask = KEY_SHIFTED >> modifier_shift;
			break;
		case KEY_LALT:
		case KEY_RALT:
			mask = KEY_ALTED >> modifier_shift;
			break;
		case KEY_LCTRL:
		case KEY_RCTRL:
			mask = KEY_CTRLED >> modifier_shift;
			break;
		case KEY_DELETE:
			mask = KEY_DEBUGGED >> modifier_shift;
			break;
		case KEY_LMETA:
		case KEY_RMETA:
			mask = KEY_METAED >> modifier_shift;
			break;
		default:
			return;
	}
	if (down)
		modifier_cache |= mask;
	else
		modifier_cache &= ~mask;
}

void key_init()
{
	key_toggle_repeat(1);
	keyd_time_when_last_pressed = timer_query();
	key_flush();
}

void key_flush()
{
	unicode_frame_buffer = {};
	keyd_pressed = {};
}

void event_keycommand_send(const unsigned key)
{
	event_send(d_event_keycommand{event_type::key_command, key, d_event_keycommand::source::joystick});
}

int event_key_get(const d_event &event)
{
	auto &e = static_cast<const d_event_keycommand &>(event);
	assert(e.type == event_type::key_command || e.type == event_type::key_release);
	return e.keycode;
}

d_event::source event_key_get_source(const d_event &event)
{
	return static_cast<const d_event_keycommand &>(event).src;
}

// same as above but without mod states
int event_key_get_raw(const d_event &event)
{
	return event_key_get(event) & ~(KEY_SHIFTED | KEY_ALTED | KEY_CTRLED | KEY_DEBUGGED | KEY_METAED);
}

void key_toggle_repeat1()
{
	key_flush();
}

void key_toggle_repeat0()
{
	key_flush();
}

}
