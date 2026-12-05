/*
 * This file is part of the DXX-Rebirth project <https://github.com/dxx-rebirth/dxx-rebirth/>.
 * It is copyright by its individual contributors, as recorded in the
 * project's Git history.  See COPYING.txt at the top level for license
 * terms and a link to the Git history.
 */
/*
 *
 * Headless mouse driver.  There is no pointing device, so the position is
 * fixed at the origin and no mouse events are ever generated.
 *
 */

#include "event.h"
#include "mouse.h"
#include "window.h"
#include "gr.h"

namespace dcx {

d_event_mousebutton::d_event_mousebutton(const event_type etype, const mbtn b) :
	d_event{etype}, button{b}
{
}

void mouse_init()
{
}

void mouse_close()
{
}

void mouse_flush()
{
}

std::tuple<int, int, int> mouse_get_pos()
{
	return {0, 0, 0};
}

window_event_result mouse_in_window(window *)
{
	return window_event_result::ignored;
}

void mouse_enable_cursor()
{
}

void mouse_disable_cursor()
{
}

void mouse_cursor_autohide()
{
}

}
