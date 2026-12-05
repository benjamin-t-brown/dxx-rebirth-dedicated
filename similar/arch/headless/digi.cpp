/*
 * This file is part of the DXX-Rebirth project <https://github.com/dxx-rebirth/dxx-rebirth/>.
 * It is copyright by its individual contributors, as recorded in the
 * project's Git history.  See COPYING.txt at the top level for license
 * terms and a link to the Git history.
 */
/*
 * Headless sound system.  A dedicated server has no audio device, so every
 * request to play a sound succeeds without producing output and every channel
 * reports as idle.
 */

#include "digi.h"
#include "console.h"
#include "dsx-ns.h"

namespace dcx {

#ifdef _WIN32
// songs.cpp calls the native MIDI hooks on Windows.  There is no MIDI device.
void digi_win32_pause_midi_song()
{
}

void digi_win32_resume_midi_song()
{
}

void digi_win32_stop_midi_song()
{
}

void digi_win32_set_midi_volume(int)
{
}

int digi_win32_play_midi_song(const char *, int)
{
	return 0;
}
#endif

int digi_volume = SOUND_MAX_VOLUME;

}

namespace dsx {

void digi_select_system()
{
	con_puts(CON_NORMAL, "Sound output disabled: headless dedicated server");
}

int digi_init()
{
	digi_init_sounds();
	return 0;
}

void digi_close()
{
}

void digi_set_channel_volume(const sound_channel, const int)
{
}

void digi_set_channel_pan(const sound_channel, const sound_pan)
{
}

sound_channel digi_start_sound(const sound_effect, const fix, const sound_pan, const int, const int, const int, sound_object *const)
{
	return sound_channel::None;
}

void digi_stop_sound(const sound_channel)
{
}

void digi_end_sound(const sound_channel)
{
}

int digi_is_channel_playing(const sound_channel)
{
	return 0;
}

void digi_stop_all_channels()
{
}

void digi_set_digi_volume(const int)
{
}

}
