/*
 * This file is part of the DXX-Rebirth project.  See COPYING.txt.
 */
#pragma once

#include <cstdint>
#include "dsx-ns.h"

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
#endif

}
