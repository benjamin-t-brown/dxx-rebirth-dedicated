/*
 * This file is part of the DXX-Rebirth project.
 * See COPYING.txt for license terms.
 */
#include "dxxsconf.h"

#if DXX_USE_UDP
#include "multi_authorize.h"
#include "net_udp_rate_limit.h"
#endif

#undef main
#define BOOST_TEST_DYN_LINK
#define BOOST_TEST_MODULE Rebirth multiplayer authorization
#include <boost/test/unit_test.hpp>

#if DXX_USE_UDP
using namespace dcx;
using namespace dsx;
using namespace dcx::udp_packet;
using enum multiplayer_command_t;

namespace {

template <multiplayer_command_t Opcode>
auto test_command()
{
	std::array<uint8_t, command_length<Opcode>> bytes{};
	bytes.front() = underlying_value(Opcode);
	return bytes;
}

bool authorized(std::span<const uint8_t> bytes, const netflag_flag items = netflag_flag::None, const laser_level granted_level = laser_level::_1,
	const game_mode_flags mode = {}, const bool can_score = false)
{
	const auto command = read_multiplayer_command(bytes);
	return command && bytes.empty() && authorize_client_command(*command, 1, items, granted_level, mode, can_score);
}

}

BOOST_AUTO_TEST_CASE(client_cannot_send_host_commands)
{
	constexpr multiplayer_command_t host_commands[]{
		MULTI_GMODE_UPDATE, MULTI_DO_BOUNTY, MULTI_KILL_HOST, MULTI_CONTROLCEN, MULTI_KILLGOALS, MULTI_HEARTBEAT,
		MULTI_SAVE_GAME, MULTI_RESTORE_GAME,
#if DXX_BUILD_DESCENT == 2
		MULTI_FINISH_GAME, MULTI_WALL_STATUS, MULTI_LIGHT, MULTI_START_TRIGGER, MULTI_SEISMIC, MULTI_STOLEN_ITEMS,
#endif
	};
	std::array<uint8_t, UPID_MDATA_BUF_SIZE> buffer{};
	for (const auto opcode : host_commands)
	{
		buffer[0] = underlying_value(opcode);
		std::span<const uint8_t> bytes{buffer};
		const auto command = read_multiplayer_command(bytes);
		BOOST_REQUIRE(command.has_value());
		BOOST_TEST(!authorize_client_command(*command, 1, netflag_flag::None, laser_level::_1, {}, false));
	}
	BOOST_TEST(authorized(test_command<MULTI_KILL_CLIENT>()));
}

BOOST_AUTO_TEST_CASE(parser_inspects_later_commands_and_rejects_bad_framing)
{
	const std::array<uint8_t, 5> batch{{
		underlying_value(MULTI_QUIT), 1,
		underlying_value(MULTI_GMODE_UPDATE), 0, 0,
	}};
	std::span<const uint8_t> remaining{batch};
	const auto first = read_multiplayer_command(remaining);
	BOOST_REQUIRE(first.has_value());
	BOOST_TEST(authorized(first->bytes));
	const auto second = read_multiplayer_command(remaining);
	BOOST_REQUIRE(second.has_value());
	BOOST_TEST(!authorized(second->bytes));
	BOOST_TEST(remaining.empty());
	remaining = std::span{batch}.subspan(2, 2);
	BOOST_TEST(!read_multiplayer_command(remaining).has_value());
	const std::array<uint8_t, 1> unknown{{0xff}};
	remaining = unknown;
	BOOST_TEST(!read_multiplayer_command(remaining).has_value());
}

BOOST_AUTO_TEST_CASE(private_chat_resolves_only_the_intended_players)
{
	const std::array<std::string_view, MAX_PLAYERS> callsigns{{
		"Ace", "Aces", "BlueSpy", "1Spy", "Wing",
	}};
	const std::array<std::string_view, 2> teams{{"Blue", "Red"}};
	const uint8_t red_players = 0b1110;
	const auto recipients = [&](const std::string_view text) {
		return multi_chat_resolve(multi_chat_addressee(text), callsigns, teams, red_players).to_ulong();
	};
	BOOST_TEST(recipients("Ace: secret") == 0b00001u);
	BOOST_TEST(recipients("Wi: secret") == 0b10000u);
	BOOST_TEST(recipients("Ac: ambiguous") == 0u);
	BOOST_TEST(recipients("Nobody: secret") == 0u);
	BOOST_TEST(recipients("Blue: team") == 0b10001u);
	BOOST_TEST(recipients("1: team") == 0b10001u);
	BOOST_TEST(recipients("public") == (1u << MAX_PLAYERS) - 1);
}

BOOST_AUTO_TEST_CASE(team_chat_uses_playable_player_bits_when_a_dedicated_host_holds_slot_0)
{
	// Slot 0 is the host.  Team bit 0 belongs to slot 1.
	const std::array<std::string_view, MAX_PLAYERS> callsigns{{
		"", "Ace", "Bob", "Cy",
	}};
	const std::array<std::string_view, 2> teams{{"Blue", "Red"}};
	const uint8_t red_players = 0b0001;
	const auto recipients = [&](const std::string_view text) {
		return multi_chat_resolve(multi_chat_addressee(text), callsigns, teams, red_players, 1).to_ulong();
	};
	BOOST_TEST(recipients("Red: team") == 0b0010u);
	BOOST_TEST(recipients("Blue: team") == 0b1100u);
}

BOOST_AUTO_TEST_CASE(fire_checks_sender_weapon_and_upgrades_in_all_wire_forms)
{
	auto fire = test_command<MULTI_FIRE>();
	fire[1] = 1;
	fire[2] = underlying_value(primary_weapon_index::vulcan);
	BOOST_TEST(!authorized(fire));
	BOOST_TEST(authorized(fire, netflag_flag::NETFLAG_DOVULCAN));
	fire[1] = 2;
	BOOST_TEST(!authorized(fire, netflag_flag::NETFLAG_DOVULCAN));
	fire[1] = 1;
	fire[2] = underlying_value(primary_weapon_index::laser);
	BOOST_TEST(authorized(fire));
	fire[3] = underlying_value(laser_level::_2);
	BOOST_TEST(!authorized(fire));
	BOOST_TEST(authorized(fire, netflag_flag::NETFLAG_DOLASER));
	BOOST_TEST(authorized(fire, netflag_flag::None, laser_level::_2));
	fire[3] = underlying_value(laser_level::_1);
	fire[4] = LASER_QUAD;
	BOOST_TEST(!authorized(fire));
	BOOST_TEST(authorized(fire, netflag_flag::NETFLAG_DOQUAD));
	fire[2] = 0xff;
	BOOST_TEST(!authorized(fire, netflag_flag::NETFLAG_DOQUAD));

	auto track = test_command<MULTI_FIRE_TRACK>();
	track[1] = 1;
	track[2] = MISSILE_ADJUST + underlying_value(secondary_weapon_index::homing);
	BOOST_TEST(!authorized(track));
	BOOST_TEST(authorized(track, netflag_flag::NETFLAG_DOHOMING));
	auto bomb = test_command<MULTI_FIRE_BOMB>();
	bomb[1] = 1;
	bomb[2] = MISSILE_ADJUST + underlying_value(secondary_weapon_index::proximity);
	BOOST_TEST(!authorized(bomb));
	BOOST_TEST(authorized(bomb, netflag_flag::NETFLAG_DOPROXIM));
	PUT_INTEL_SHORT(&bomb[17], uint16_t{MAX_OBJECTS});
	BOOST_TEST(!authorized(bomb, netflag_flag::NETFLAG_DOPROXIM));
#if DXX_BUILD_DESCENT == 2
	fire[2] = underlying_value(primary_weapon_index::laser);
	fire[3] = underlying_value(laser_level::_5);
	fire[4] = 0;
	BOOST_TEST(!authorized(fire, netflag_flag::NETFLAG_DOLASER));
	BOOST_TEST(authorized(fire, netflag_flag::NETFLAG_DOSUPERLASER));
#endif
}

#if DXX_BUILD_DESCENT == 2
BOOST_AUTO_TEST_CASE(scoring_checks_mode_sender_and_orb_count)
{
	const auto capture_mode = static_cast<game_mode_flags>(GM_CAPTURE);
	const auto hoard_mode = static_cast<game_mode_flags>(GM_HOARD);
	auto capture = test_command<MULTI_CAPTURE_BONUS>();
	capture[1] = 1;
	BOOST_TEST(authorized(capture, netflag_flag::None, laser_level::_1, capture_mode, true));
	BOOST_TEST(!authorized(capture, netflag_flag::None, laser_level::_1, capture_mode, false));
	BOOST_TEST(!authorized(capture, netflag_flag::None, laser_level::_1, hoard_mode, true));
	capture[1] = MAX_PLAYERS;
	BOOST_TEST(!authorized(capture, netflag_flag::None, laser_level::_1, capture_mode, true));

	auto orb = test_command<MULTI_ORB_BONUS>();
	orb[1] = 1;
	BOOST_TEST(!authorized(orb, netflag_flag::None, laser_level::_1, hoard_mode, true));
	orb[2] = player_info::max_hoard_orbs;
	BOOST_TEST(authorized(orb, netflag_flag::None, laser_level::_1, hoard_mode, true));
	++orb[2];
	BOOST_TEST(!authorized(orb, netflag_flag::None, laser_level::_1, hoard_mode, true));
}
#endif

BOOST_AUTO_TEST_CASE(address_key_ignores_ports_and_normalizes_mapped_ipv4)
{
	_sockaddr sender{};
	sender.sin.sin_family = AF_INET;
	sender.sin.sin_addr.s_addr = 0x0100007f;
	sender.sin.sin_port = 1234;
	const auto ip = request_ip(sender);
	BOOST_REQUIRE(ip.has_value());
	sender.sin.sin_port = 5678;
	BOOST_TEST((request_ip(sender) == ip));
#if DXX_USE_IPv6
	_sockaddr mapped{};
	mapped.sin6.sin6_family = AF_INET6;
	std::ranges::copy(*ip, mapped.sin6.sin6_addr.s6_addr);
	BOOST_TEST((request_ip(mapped) == ip));
	mapped.sin6.sin6_addr.s6_addr[0] = 0x20;
	BOOST_TEST((request_ip(mapped) != ip));
#endif
	sender.sin.sin_addr.s_addr = 0x0200007f;
	BOOST_TEST((request_ip(sender) != ip));
}

BOOST_AUTO_TEST_CASE(ip_buckets_refill_and_keep_request_classes_independent)
{
	request_rate_limiter<4> limiter;
	const ip_key first{};
	auto second = first;
	second.back() = 1;
	using enum request_kind;
	BOOST_TEST(limiter.allow(first, full_info, 0));
	BOOST_TEST(limiter.allow(first, full_info, 0));
	BOOST_TEST(!limiter.allow(first, full_info, F1_0 / 2 - 1));
	BOOST_TEST(limiter.allow(second, full_info, F1_0 / 2 - 1));
	BOOST_TEST(limiter.allow(first, full_info, F1_0 / 2));
	BOOST_TEST(!limiter.allow(first, full_info, F1_0 / 2));
	for (unsigned i = 0; i < 4; ++i)
		BOOST_TEST(limiter.allow(first, lite_info, F1_0 / 2));
	BOOST_TEST(!limiter.allow(first, lite_info, F1_0 / 2));
	BOOST_TEST(limiter.allow(first, join, F1_0 / 2));
	BOOST_TEST(limiter.allow(first, join, F1_0 / 2));
	BOOST_TEST(!limiter.allow(first, join, F1_0));
	BOOST_TEST(limiter.allow(second, join, F1_0));
	BOOST_TEST(limiter.allow(first, join, 10 * F1_0));
	BOOST_TEST(limiter.allow(first, join, 10 * F1_0));
	BOOST_TEST(!limiter.allow(first, join, 10 * F1_0));
}

BOOST_AUTO_TEST_CASE(fixed_capacity_evicts_the_least_recently_used_ip)
{
	request_rate_limiter<2> limiter;
	const ip_key first{};
	auto second = first, third = first;
	second.back() = 1;
	third.back() = 2;
	const auto kind = request_kind::full_info;
	for (const auto &ip : {first, second})
	{
		BOOST_TEST(limiter.allow(ip, kind, 0));
		BOOST_TEST(limiter.allow(ip, kind, 0));
	}
	BOOST_TEST(!limiter.allow(first, kind, 0));
	BOOST_TEST(limiter.allow(third, kind, 0));
	BOOST_TEST(!limiter.allow(first, kind, 0));
	BOOST_TEST(limiter.allow(second, kind, 0));
}
#endif
