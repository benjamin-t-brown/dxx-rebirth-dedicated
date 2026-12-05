/*
 * This file is part of the DXX-Rebirth project.  See COPYING.txt.
 */

/*
 * Dedicated server glue for the map vote controller in common/main/mapvote.h:
 * routes chat commands and vote_cast packets to the controller and delivers
 * its replies as server notices.
 */

#include "dxxsconf.h"

#if DXX_DEDICATED

#include "dedicated.h"
#include "multi.h"
#include "net_udp.h"
#include "net_udp_v17.h"
#include "player.h"

#include <optional>
#include <string>
#include <utility>

namespace dsx {
namespace {

std::optional<::dcx::mapvote::controller> vote_controller;
bool rtv_pending = false;
bool vote_dirty = false;

}

void dedicated_mapvote_configure(const ::dcx::mapvote::config &config, std::vector<::dcx::mapvote::map_entry> pool, const uint32_t seed)
{
	vote_controller.emplace(config, std::move(pool), seed);
	rtv_pending = false;
	vote_dirty = false;
}

::dcx::mapvote::controller &dedicated_mapvote()
{
	return *vote_controller;
}

void dedicated_mapvote_notice(const std::string_view text)
{
	dedicated_udp_send_notice(-1, ::dcx::mapvote::sanitize_title(text, 200));
}

bool dedicated_mapvote_handle_chat(const unsigned pnum, const std::string_view text)
{
	if (!vote_controller || !::dcx::mapvote::is_vote_command(text))
		return false;
	if (!dedicated_udp_is_voter(pnum))
		return true;	// ignore commands from players that are not in the match
	const std::string name{static_cast<const char *>(vcplayerptr(pnum)->callsign)};
	const auto result = vote_controller->handle_chat(pnum, name, text, dedicated_udp_match_player_count());
	for (const auto &line : result.to_sender)
		dedicated_udp_send_notice(static_cast<int>(pnum), ::dcx::mapvote::sanitize_title(line, 200));
	for (const auto &line : result.to_all)
		dedicated_mapvote_notice(line);
	if (result.rtv_passed)
		rtv_pending = true;
	if (result.vote_changed)
	{
		if (const auto choice = vote_controller->vote_of(pnum))
			dedicated_udp_set_vote_choice(pnum, static_cast<uint8_t>(*choice));
		vote_dirty = true;
	}
	return result.handled;
}

void dedicated_mapvote_cast(const unsigned pnum, const uint8_t option_index)
{
	if (vote_controller && vote_controller->cast_vote(pnum, option_index))
		vote_dirty = true;
}

bool dedicated_mapvote_take_rtv()
{
	return std::exchange(rtv_pending, false);
}

bool dedicated_mapvote_take_dirty()
{
	return std::exchange(vote_dirty, false);
}

void dedicated_mapvote_sync_players()
{
	if (!vote_controller)
		return;
	for (unsigned i = 1; i < MAX_PLAYERS; ++i)
		if (!dedicated_udp_is_voter(i) && vote_controller->vote_of(i))
		{
			vote_controller->drop_player(i);
			dedicated_udp_set_vote_choice(i, ::dcx::udp_packet::vote_no_selection);
			vote_dirty = true;
		}
}

}

#endif
