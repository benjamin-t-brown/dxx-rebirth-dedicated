/*
 * This file is part of the DXX-Rebirth project <https://github.com/dxx-rebirth/dxx-rebirth/>.
 * It is copyright by its individual contributors, as recorded in the
 * project's Git history.  See COPYING.txt at the top level for license
 * terms and a link to the Git history.
 */
// Main init and de-init functions for a headless dedicated server.  No
// display, audio device, or input device is opened.

#include "songs.h"
#include "key.h"
#include "digi.h"
#include "mouse.h"
#include "gr.h"
#include "dxxerror.h"
#include "text.h"
#include "args.h"
#include "window.h"
#include "dxxsconf.h"

namespace dsx {

static void arch_close()
{
	songs_uninit();
	gr_close();
	mouse_close();
	digi_close();
}

arch_atexit::~arch_atexit()
{
	arch_close();
}

arch_atexit arch_init()
{
	key_init();
	digi_select_system();
	digi_init();
	mouse_init();
	if (const auto t = gr_init(); t != 0)
		Error(TXT_CANT_INIT_GFX, t);
	return {};
}

}
