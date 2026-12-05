/*
 * This file is part of the DXX-Rebirth project.  See COPYING.txt.
 */
#pragma once

#include <cstdint>
#include <string_view>
#include <vector>
#include "dsx-ns.h"
#include "mapvote.h"

namespace dcx::udp_packet {
struct vote_state_packet;
}

namespace dsx {

enum class dedicated_match_state
{
	waiting_for_players,
	playing,
	intermission,
	loading_mission,
};

#if DXX_DEDICATED
int run_dedicated_server(char *base_hog);
void dedicated_game_frame(int32_t frametime);
void dedicated_request_intermission();
void dedicated_level_ready();

bool dedicated_udp_open(uint16_t port, int admin_fd);
void dedicated_udp_wait(int milliseconds);
void dedicated_udp_close();
void dedicated_udp_reset_level();
void dedicated_udp_pump();
void dedicated_udp_announce_level();
bool dedicated_udp_join_in_progress();
unsigned dedicated_udp_match_player_count();
bool dedicated_udp_all_players_finished();
void dedicated_udp_reset_votes();
void dedicated_udp_tally_votes(::dcx::udp_packet::vote_state_packet &);
/* Send a chat-style notice to one player, or to everyone if pnum is negative. */
void dedicated_udp_send_notice(int pnum, std::string_view text);
bool dedicated_udp_is_voter(unsigned pnum);
void dedicated_udp_set_vote_choice(unsigned pnum, uint8_t choice);

/* Map vote glue (similar/main/mapvote.cpp). */
void dedicated_mapvote_configure(const ::dcx::mapvote::config &, std::vector<::dcx::mapvote::map_entry> pool, uint32_t seed);
::dcx::mapvote::controller &dedicated_mapvote();
/* Handle a chat line from a player.  Returns true if it was a vote command. */
bool dedicated_mapvote_handle_chat(unsigned pnum, std::string_view text);
/* A vote_cast packet arrived from a player. */
void dedicated_mapvote_cast(unsigned pnum, uint8_t option_index);
/* True once after enough players typed /rtv. */
bool dedicated_mapvote_take_rtv();
/* True once after a player's vote changed. */
bool dedicated_mapvote_take_dirty();
/* Discard votes of players that left. */
void dedicated_mapvote_sync_players();
void dedicated_mapvote_notice(std::string_view text);
#endif

}
