/*
 * This file is part of the DXX-Rebirth project <https://github.com/dxx-rebirth/dxx-rebirth/>.
 * It is copyright by its individual contributors, as recorded in the
 * project's Git history.  See COPYING.txt at the top level for license
 * terms and a link to the Git history.
 */
/*
 * Headless graphics driver.  The software renderer draws into an ordinary
 * heap buffer.  Nothing is ever displayed, so flipping the buffer is a no-op
 * and a mode change cannot fail.
 */

#include <algorithm>
#include <memory>
#include "gr.h"
#include "grdef.h"
#include "palette.h"
#include "game.h"
#include "console.h"
#include "u_mem.h"
#include "dxxerror.h"
#include "args.h"
#include "config.h"
#include "d_range.h"

namespace dcx {

static int gr_installed;

void gr_flip()
{
}

int gr_check_fullscreen()
{
	return 0;
}

void gr_toggle_fullscreen()
{
}

}

namespace dsx {

int gr_set_mode(const screen_mode mode)
{
	const unsigned w = SM_W(mode), h = SM_H(mode);
	*grd_curscreen = {};
	grd_curscreen->headless_pixels = std::make_unique<color_palette_index[]>(static_cast<std::size_t>(w) * h);
	grd_curscreen->set_screen_width_height(w, h);
	grd_curscreen->sc_aspect = fixdiv(grd_curscreen->get_screen_width() * CGameCfg.AspectX, grd_curscreen->get_screen_height() * CGameCfg.AspectY);
	gr_init_canvas(grd_curscreen->sc_canvas, reinterpret_cast<unsigned char *>(grd_curscreen->headless_pixels.get()), bm_mode::linear, w, h);
	window_update_canvases();
	gr_set_default_canvas();
	return 0;
}

int gr_init()
{
	// Only do this function once!
	if (gr_installed == 1)
		return -1;

	grd_curscreen = std::make_unique<grs_screen>();

	grd_curscreen->sc_canvas.cv_fade_level = GR_FADE_OFF;
	grd_curscreen->sc_canvas.cv_font = nullptr;
	grd_curscreen->sc_canvas.cv_font_fg_color = 0;
	grd_curscreen->sc_canvas.cv_font_bg_color = 0;
	gr_set_current_canvas(&grd_curscreen->sc_canvas);

	gr_installed = 1;
	return 0;
}

void gr_close()
{
	if (gr_installed == 1)
	{
		gr_installed = 0;
		grd_curscreen.reset();
	}
}

}

namespace dcx {

// There is no display, so a palette only has to be remembered.  The fade table
// is still computed, because the software renderer reads it.
void gr_palette_step_up(int, int, int)
{
}

void gr_palette_load(const palette_array_t &pal)
{
	copy_bound_palette(gr_current_pal, pal);

	std::array<uint8_t, 64> gamma;
	for (const unsigned i : xrange(64u))
		gamma[i] = static_cast<uint8_t>((14.0 * i) / 32.0 + 0.5);

	for (unsigned j = 0; j < 256; ++j)
	{
		const auto c = gr_find_closest_color(gamma[gr_palette[j].r], gamma[gr_palette[j].g], gamma[gr_palette[j].b]);
		gr_fade_table[(gr_fade_level{14})][j] = c;
	}
	reset_computed_colors();
	gr_remap_color_fonts();
}

void gr_palette_read(palette_array_t &pal)
{
	pal = gr_current_pal;
}

}
