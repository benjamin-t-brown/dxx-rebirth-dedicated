/*
 * This file is part of the DXX-Rebirth project.  See COPYING.txt.
 */
#include "dxxsconf.h"
#include "dedicated.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <json/json.h>

#ifndef _WIN32
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>
#endif

#include "args.h"
#include "bm.h"
#include "config.h"
#include "d_levelstate.h"
#include "endlevel.h"
#include "game.h"
#include "mapvote.h"
#include "gameseq.h"
#include "inferno.h"
#include "mission.h"
#include "net_udp.h"
#include "net_udp_v17.h"
#include "palette.h"
#include "physfsx.h"
#include "player.h"
#include "strutil.h"
#include "text.h"
#include "timer.h"

namespace dsx {
namespace {
using clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

volatile std::sig_atomic_t stop_requested = 0;
bool intermission_requested = false;

void stop_server(int)
{
	stop_requested = 1;
}

struct server_config
{
	std::string name = "Descent Dedicated";
	network_game_type mode = network_game_type::anarchy;
	std::vector<std::string> mission_pool;
	unsigned max_players = MAX_PLAYABLE_PLAYERS;
	unsigned pps = 20;
	unsigned playtime = 0;
	unsigned kill_goal = 0;
	unsigned intermission = 3;
	unsigned vote_time = 20;
	::dcx::mapvote::config mapvote;
	uint16_t udp_port = UDP_PORT_DEFAULT;
	bool shareware = true;
	std::string admin_socket;
};

server_config read_config(const std::string &path)
{
	server_config config;
	if (path.empty())
		return config;
	std::ifstream file(path, std::ios::binary);
	if (!file)
		throw std::runtime_error("Cannot open server config " + path);

	Json::CharReaderBuilder reader;
	Json::CharReaderBuilder::strictMode(&reader.settings_);
	Json::Value root;
	std::string error;
	if (!Json::parseFromStream(reader, file, &root, &error) || !root.isObject())
		throw std::runtime_error("Invalid server config " + path + ": " + error);

	const auto double_value = [&](const char *key, const double fallback) {
		if (!root.isMember(key))
			return fallback;
		const auto &value = root[key];
		if (!value.isNumeric() || value.asDouble() <= 0.0 || value.asDouble() > 1.0)
			throw std::runtime_error(std::string(key) + " must be a number in (0, 1]");
		return value.asDouble();
	};
	const auto string_value = [&](const char *key, const std::string &fallback) {
		if (!root.isMember(key))
			return fallback;
		const auto &value = root[key];
		if (!value.isString() || value.asString().find('\0') != std::string::npos)
			throw std::runtime_error(std::string(key) + " must be a string");
		return value.asString();
	};
	const auto unsigned_value = [&](const char *key, const unsigned fallback, const unsigned low, const unsigned high) {
		if (!root.isMember(key))
			return fallback;
		const auto &value = root[key];
		if (value.type() == Json::realValue || !value.isUInt() || value.asUInt() < low || value.asUInt() > high)
			throw std::runtime_error(std::string(key) + " must be an integer in " + std::to_string(low) + ".." + std::to_string(high));
		return value.asUInt();
	};

	config.name = string_value("game_name", config.name);
	if (!udp_packet::valid_display_text(config.name, NETGAME_NAME_LEN))
		throw std::runtime_error("game_name must be 1 to " + std::to_string(NETGAME_NAME_LEN) + " printable ASCII characters");

	const auto mode = string_value("mode", "anarchy");
	if (mode == "team_anarchy")
		config.mode = network_game_type::team_anarchy;
	else if (mode == "robot_anarchy")
		config.mode = network_game_type::robot_anarchy;
	else if (mode == "cooperative")
		config.mode = network_game_type::cooperative;
	else if (mode == "bounty")
		config.mode = network_game_type::bounty;
#if DXX_BUILD_DESCENT == 2
	else if (mode == "capture_flag")
		config.mode = network_game_type::capture_flag;
#endif
	else if (mode != "anarchy")
		throw std::runtime_error("Unsupported server mode " + mode);

	const auto data_mode = string_value("data_mode", "shareware");
	if (data_mode != "shareware" && data_mode != "retail")
		throw std::runtime_error("data_mode must be shareware or retail");
	config.shareware = data_mode == "shareware";
	config.max_players = unsigned_value("max_players", config.max_players, 1, MAX_PLAYABLE_PLAYERS);
	config.pps = unsigned_value("pps", config.pps, MIN_PPS, MAX_PPS);
	config.playtime = unsigned_value("playtime_seconds", config.playtime, 0, std::numeric_limits<fix>::max() / F1_0);
	config.kill_goal = unsigned_value("kill_goal", config.kill_goal, 0, std::numeric_limits<int16_t>::max());
	config.intermission = unsigned_value("intermission_seconds", config.intermission, 1, 120);
	// "vote_seconds" is the former name of intermission_vote_sec.
	config.vote_time = unsigned_value("vote_seconds", config.vote_time, 0, 120);
	config.vote_time = unsigned_value("intermission_vote_sec", config.vote_time, 0, 120);
	config.mapvote.intermission_vote_sec = config.vote_time;
	config.mapvote.vote_options_count = unsigned_value("vote_options_count", config.mapvote.vote_options_count, 1, ::dcx::mapvote::max_ballot_options);
	config.mapvote.exclude_recent_maps = unsigned_value("exclude_recent_maps", config.mapvote.exclude_recent_maps, 0, 64);
	config.mapvote.rtv_threshold = double_value("rtv_threshold", config.mapvote.rtv_threshold);
	config.mapvote.early_lock_threshold = double_value("early_lock_threshold", config.mapvote.early_lock_threshold);
	if (root.isMember("allow_extend_current"))
	{
		if (!root["allow_extend_current"].isBool())
			throw std::runtime_error("allow_extend_current must be a boolean");
		config.mapvote.allow_extend_current = root["allow_extend_current"].asBool();
	}
	config.udp_port = static_cast<uint16_t>(unsigned_value("udp_port", config.udp_port, 1, UINT16_MAX));
	config.admin_socket = string_value("admin_socket_path", {});
	if (root.isMember("mission_pool"))
	{
		const auto &pool = root["mission_pool"];
		if (!pool.isArray() || pool.empty())
			throw std::runtime_error("mission_pool must be a nonempty array of mission names");
		for (const auto &entry : pool)
		{
			if (!entry.isString() || entry.asString().empty() || entry.asString().find('\0') != std::string::npos)
				throw std::runtime_error("mission_pool entries must be nonempty strings");
			config.mission_pool.push_back(entry.asString());
		}
	}
	return config;
}

enum class admin_command
{
	none,
	next,
	vote,
};

class admin_socket
{
#ifndef _WIN32
	int fd = -1;
	std::string path;
#endif
public:
	explicit admin_socket(const std::string &name)
	{
		if (name.empty())
			return;
#ifdef _WIN32
		throw std::runtime_error("admin_socket_path requires a Unix server");
#else
		sockaddr_un address{};
		if (name.size() >= sizeof(address.sun_path))
			throw std::runtime_error("admin_socket_path is too long");
		address.sun_family = AF_UNIX;
		name.copy(address.sun_path, name.size());
		path = name;
		fd = socket(AF_UNIX, SOCK_DGRAM, 0);
		if (fd < 0)
			throw std::runtime_error("Cannot open the dedicated admin socket");
		// Permit commands from the server account. Restrict the socket at bind
		// time so there is no interval with broader permissions.
		const auto mask = umask(0077);
		const auto result = bind(fd, reinterpret_cast<const sockaddr *>(&address), sizeof(address));
		umask(mask);
		if (result != 0)
		{
			close(fd);
			throw std::runtime_error("Cannot bind admin_socket_path " + name);
		}
#endif
	}

	admin_socket(const admin_socket &) = delete;
	admin_socket &operator=(const admin_socket &) = delete;

	~admin_socket()
	{
#ifndef _WIN32
		if (fd >= 0)
		{
			close(fd);
			unlink(path.c_str());
		}
#endif
	}

	int descriptor() const
	{
#ifndef _WIN32
		return fd;
#else
		return -1;
#endif
	}

	admin_command read_command() const
	{
		auto pending = admin_command::none;
#ifndef _WIN32
		if (fd >= 0)
		{
			std::array<char, 16> buf;
			for (unsigned budget = 0; budget != 16; ++budget)
			{
				const auto size = recv(fd, buf.data(), buf.size(), MSG_DONTWAIT);
				if (size < 0)
					break;
				const std::string_view command(buf.data(), size);
				if (command == "next" || command == "next\n")
					pending = admin_command::next;
				else if (pending == admin_command::none && (command == "vote" || command == "vote\n"))
					pending = admin_command::vote;
			}
		}
#endif
		return pending;
	}
};

struct rotation_level
{
	std::string mission_path;
	std::string slug;
	std::string title;
	int level;
};

const char *load_server_mission(const std::string &path)
{
	mission_entry_predicate predicate{};
	predicate.filesystem_name = path.c_str();
#if DXX_BUILD_DESCENT == 1
	if (path == "descent")
		predicate.filesystem_name = D1_MISSION_FILENAME;
#endif
	return load_mission_by_name(predicate, mission_name_type::guess);
}

bool matches_shareware(const descent_hog_size size)
{
#if DXX_BUILD_DESCENT == 1
	return size == descent_hog_size::pc_shareware_v14 || size == descent_hog_size::pc_shareware_v10 ||
		size == descent_hog_size::mac_shareware;
#else
	return size == descent_hog_size::d2_shareware || size == descent_hog_size::d2_mac_shareware;
#endif
}

bool supported_level_file(const std::string &path, const char *const name, const bool shareware, const descent_hog_size base_size)
{
	auto file = PHYSFSX_openReadBuffered(name).first;
	if (!file)
	{
		auto local = path.substr(0, path.find_last_of('/') + 1) + name;
		file = PHYSFSX_openReadBuffered_updateCase(local.data()).first;
	}
	if (!file || PHYSFS_fileLength(file) <= 20)
		return false;
	std::array<uint32_t, 4> header;
	if (PHYSFS_readBytes(file, header.data(), sizeof(header)) != sizeof(header))
		return false;
	const auto version = INTEL_INT(header[1]);
	const auto mine = INTEL_INT(header[2]);
	const auto game = INTEL_INT(header[3]);
	if (INTEL_INT(header[0]) != 0x504c564c || mine < 16 || game <= mine ||
		std::cmp_greater_equal(game, PHYSFS_fileLength(file)))
		return false;
	if (!shareware)
		return true;

	const auto extension = std::strrchr(name, '.');
	if (!extension)
		return false;
#if DXX_BUILD_DESCENT == 1
	return version == 1 && (!d_stricmp(extension, ".sdl") ||
		(base_size == descent_hog_size::mac_shareware && !d_stricmp(extension, ".rdl")));
#else
	if (!(version == 5 && !d_stricmp(extension, ".sl2")) &&
		!(base_size == descent_hog_size::d2_mac_shareware && version >= 2 && version <= 5 && !d_stricmp(extension, ".rl2")))
		return false;
	// The shareware PIG supplies the textures for GROUPA. The palette name
	// follows the offsets, and pre-v5 levels also carry a four-byte field.
	if (version < 5 && !PHYSFS_seek(file, sizeof(header) + sizeof(uint32_t)))
		return false;
	PHYSFSX_gets_line_t<FILENAME_LEN> palette;
	return PHYSFSX_fgets(palette, file) && PHYSFS_tell(file) <= mine &&
		!d_stricmp(palette.line().data(), "groupa.256");
#endif
}

std::vector<rotation_level> scan_rotation(server_config &config, const descent_hog_size base_size)
{
	if (config.mission_pool.empty())
	{
#if DXX_BUILD_DESCENT == 1
		config.mission_pool.emplace_back("descent");
#else
		config.mission_pool.emplace_back(config.shareware ? "d2demo" : "d2");
#endif
	}

	std::vector<rotation_level> rotation;
	for (const auto &path : config.mission_pool)
	{
		Current_mission.reset();
		if (const auto error = load_server_mission(path))
		{
			std::fprintf(stderr, "Skipping mission %s: %s\n", path.c_str(), error);
			continue;
		}
		const auto &mission = *Current_mission;
		std::string slug = &*mission.filename;
#if DXX_BUILD_DESCENT == 1
		if (slug.empty())
			slug = "descent";
		else if (!d_stricmp(slug.c_str(), "descent"))
		{
			std::fprintf(stderr, "Skipping mission %s: descent is the built-in mission slug\n", path.c_str());
			continue;
		}
#else
		if (config.shareware && mission.descent_version != Mission::descent_version_type::descent2)
		{
			std::fprintf(stderr, "Skipping mission %s: requires game data outside D2 shareware\n", path.c_str());
			continue;
		}
#endif
		if (!udp_packet::valid_mission_slug(slug) ||
			(config.mode == network_game_type::cooperative && ANARCHY_ONLY_MISSION))
		{
			std::fprintf(stderr, "Skipping mission %s: incompatible mission name or game mode\n", path.c_str());
			continue;
		}
		for (int level = 1; level <= mission.last_level; ++level)
		{
			const char *name = mission.level_names[level - 1];
			if (!supported_level_file(mission.path, name, config.shareware, base_size))
			{
				std::fprintf(stderr, "Skipping %s level %d (%s): %s\n", path.c_str(), level, name,
					config.shareware ? "missing or incompatible with shareware data" : "missing or invalid level file");
				continue;
			}
			rotation.push_back({path, slug, mission.mission_name.data(), level});
		}
	}
	Current_mission.reset();
	if (rotation.empty())
		throw std::runtime_error("No compatible levels in mission_pool");
	return rotation;
}

void load_rotation_level(const rotation_level &level)
{
	dedicated_udp_reset_level();
	Current_mission.reset();
	if (const auto error = load_server_mission(level.mission_path))
		throw std::runtime_error(level.mission_path + ": " + error);
	Netgame.mission_name.copy_if(level.slug.c_str(), level.slug.size() + 1);
	Netgame.mission_title = Current_mission->mission_name;
	Netgame.mission_sha256 = net_udp_current_mission_sha256();
	if (StartNewLevel(level.level) == window_event_result::close)
		throw std::runtime_error("Could not start " + level.slug + " level " + std::to_string(level.level));
	Network_status = network_state::playing;
	std::printf("LoadingMission complete: %s level %d (checksum %u)\n",
		level.slug.c_str(), level.level, Netgame.segments_checksum);
	dedicated_udp_announce_level();
}

bool kill_goal_reached(const unsigned goal)
{
	if (!goal)
		return false;
	if (+(Game_mode & GM_TEAM))
		return std::cmp_greater_equal(std::max(team_kills[team_number::blue], team_kills[team_number::red]), goal);
	const auto &objects = LevelUniqueObjectState.Objects.vcptr;
	for (unsigned i = 1; i < N_players; ++i)
		if (const auto &player = *vcplayerptr(i); player_connection_is_participant(player.connected) &&
			std::cmp_greater_equal(objects(player.objnum)->ctype.player_info.KillGoalCount, goal))
			return true;
	return false;
}

::dcx::mapvote::map_entry to_map_entry(const rotation_level &level)
{
	auto title = ::dcx::mapvote::sanitize_title(level.title);
	if (title.empty())
		title = level.slug.substr(0, udp_packet::vote_title_max_length);
	return {level.slug, std::move(title), level.level};
}

std::size_t rotation_index_for(const std::vector<rotation_level> &rotation, const ::dcx::mapvote::map_entry &map)
{
	for (std::size_t i = 0; i < rotation.size(); ++i)
		if (rotation[i].slug == map.slug && rotation[i].level == map.levelnum)
			return i;
	for (std::size_t i = 0; i < rotation.size(); ++i)
		if (rotation[i].slug == map.slug)
			return i;
	return 0;
}

/* One map per mission: players vote for missions, which start at their first
 * compatible level. */
std::vector<::dcx::mapvote::map_entry> make_vote_pool(const std::vector<rotation_level> &rotation)
{
	std::vector<::dcx::mapvote::map_entry> pool;
	for (const auto &level : rotation)
		if (std::ranges::none_of(pool, [&](const auto &m) { return m.slug == level.slug; }))
			pool.push_back(to_map_entry(level));
	return pool;
}

udp_packet::vote_state_packet make_vote_packet(const ::dcx::mapvote::controller &mv, const udp_packet::vote_phase phase, const uint16_t seconds)
{
	udp_packet::vote_state_packet packet{phase, seconds, {}, udp_packet::vote_no_selection};
	const auto counts = mv.tally();
	for (std::size_t i = 0; i < mv.ballot().size(); ++i)
	{
		const auto &map = mv.ballot()[i].map;
		auto title = map.title.empty() ? map.slug.substr(0, udp_packet::vote_title_max_length) : map.title;
		packet.options.push_back({map.slug, std::move(title), map.levelnum, static_cast<uint16_t>(counts[i])});
	}
	return packet;
}

void run_matches(const server_config &config, const std::vector<rotation_level> &rotation, const admin_socket &admin)
{
	auto state = dedicated_match_state::loading_mission;
	std::size_t current = 0;
	std::size_t next = 0;
	auto last_frame = clock::now();
	auto last_announcement = last_frame;
	auto intermission_end = last_frame;
	auto last_vote_update = last_frame;
	auto &mapvote = dedicated_mapvote();
	const bool voting_enabled = config.vote_time && (mapvote.pool().size() > 1 || config.mapvote.allow_extend_current);

	const auto finish_vote = [&] {
		const auto result = mapvote.resolve();
		next = rotation_index_for(rotation, result.map);
		const bool fallback = result.reason == ::dcx::mapvote::resolution_reason::rotation_fallback;
		net_udp_send_vote_state(make_vote_packet(mapvote, fallback ? udp_packet::vote_phase::failed : udp_packet::vote_phase::passed, 0));
		const auto title = fallback ? rotation[next].title : result.map.title;
		dedicated_mapvote_notice(fallback
			? "No votes. Next map by rotation: " + title
			: "Next map: " + title + " (" + std::to_string(result.votes) + " vote" + (result.votes == 1 ? "" : "s") +
				(result.reason == ::dcx::mapvote::resolution_reason::tie_break ? ", tie broken by ballot order)" : ")"));
		std::printf("Map vote result: %s level %d (%s)\n", rotation[next].slug.c_str(), rotation[next].level,
			fallback ? "rotation" : "vote");
		dedicated_udp_reset_votes();
		mapvote.reset();
	};

	while (!stop_requested)
	{
		if (state == dedicated_match_state::loading_mission)
		{
			current = next;
			load_rotation_level(rotation[current]);
			mapvote.note_map_played(rotation[current].slug);
			mapvote.reset();
			(void)dedicated_mapvote_take_rtv();
			(void)dedicated_mapvote_take_dirty();
			state = dedicated_match_state::waiting_for_players;
			std::printf("WaitingForPlayers on UDP port %u\n", static_cast<unsigned>(config.udp_port));
		}

		const auto poll_timeout = state == dedicated_match_state::playing
			? std::clamp<int64_t>(std::chrono::ceil<std::chrono::milliseconds>(last_frame + 5ms - clock::now()).count(), 0, 5)
			: dedicated_udp_join_in_progress() ? 5 : 50;
		dedicated_udp_wait(static_cast<int>(poll_timeout));
		if (stop_requested)
			break;
		dedicated_udp_pump();
		const auto now = clock::now();
		const auto admin_action = admin.read_command();
		const auto playing_count = dedicated_udp_match_player_count();

		if (state != dedicated_match_state::intermission && now - last_announcement >= 500ms)
		{
			last_announcement = now;
			dedicated_udp_announce_level();
		}
		if (state == dedicated_match_state::waiting_for_players && playing_count)
		{
			state = dedicated_match_state::playing;
			last_frame = now;
			std::puts("Playing");
		}

		const char *end_reason = nullptr;
		if (state == dedicated_match_state::playing)
		{
			if (now - last_frame >= 5ms)
			{
				// Bound physics time after a stall. Socket handling never waits for this step.
				const auto elapsed = std::min(now - last_frame, clock::duration{50ms});
				const auto elapsed_us = std::chrono::duration_cast<std::chrono::microseconds>(elapsed).count();
				dedicated_game_frame(static_cast<fix>(elapsed_us * F1_0 / 1000000));
				last_frame = now;
			}
			if (kill_goal_reached(config.kill_goal))
				end_reason = "kill goal";
			else if (config.playtime && ThisLevelTime >= Netgame.PlayTimeAllowed)
				end_reason = "playtime";
			else if (LevelUniqueObjectState.ControlCenterState.Control_center_destroyed)
				end_reason = "reactor destroyed";
			else if (intermission_requested || dedicated_udp_all_players_finished())
				end_reason = "level complete";
			else if (dedicated_mapvote_take_rtv())
				end_reason = "rtv";
			else if (voting_enabled && admin_action == admin_command::vote)
				end_reason = "admin vote";
		}
		if (admin_action == admin_command::next && state != dedicated_match_state::intermission)
			end_reason = "admin";
		if (end_reason)
		{
			intermission_requested = false;
			state = dedicated_match_state::intermission;
			Network_status = network_state::endlevel;
			LevelUniqueObjectState.ControlCenterState.Countdown_seconds_left = 0;
			multi::udp::dispatch->send_endlevel_packet();
			std::printf("Intermission (%s)\n", end_reason);

			next = (current + 1) % rotation.size();
			auto intermission_seconds = config.intermission;
			if (voting_enabled && playing_count && admin_action != admin_command::next)
			{
				intermission_seconds = std::max(intermission_seconds, config.vote_time);
				dedicated_udp_reset_votes();
				mapvote.begin_ballot(rotation[current].slug, to_map_entry(rotation[next]), rotation[current].level);
				net_udp_send_vote_state(make_vote_packet(mapvote, udp_packet::vote_phase::voting, static_cast<uint16_t>(intermission_seconds)));
				for (const auto &line : mapvote.ballot_summary(intermission_seconds))
					dedicated_mapvote_notice(line);
				last_vote_update = now;
			}
			last_announcement = now;
			intermission_end = now + std::chrono::seconds{intermission_seconds};
		}
		if (state == dedicated_match_state::intermission)
		{
			bool done = now >= intermission_end;
			if (mapvote.current_phase() == ::dcx::mapvote::phase::voting)
			{
				dedicated_mapvote_sync_players();
				if (done || !playing_count || mapvote.early_lock(playing_count))
				{
					finish_vote();
					done = true;
				}
				else if (dedicated_mapvote_take_dirty() || now - last_vote_update >= 1s)
				{
					last_vote_update = now;
					net_udp_send_vote_state(make_vote_packet(mapvote, udp_packet::vote_phase::voting,
						static_cast<uint16_t>(std::chrono::ceil<std::chrono::seconds>(intermission_end - now).count())));
				}
			}
			if (done)
				state = dedicated_match_state::loading_mission;
			else if (now - last_announcement >= 1s)
			{
				last_announcement = now;
				multi::udp::dispatch->send_endlevel_packet();
			}
		}
		else if (state == dedicated_match_state::playing && !playing_count)
		{
			state = dedicated_match_state::waiting_for_players;
			std::puts("WaitingForPlayers");
		}
	}
}

}

void dedicated_request_intermission()
{
	intermission_requested = true;
}

int run_dedicated_server(char *base_hog)
{
	std::signal(SIGINT, stop_server);
	std::signal(SIGTERM, stop_server);
#ifdef SIGBREAK
	std::signal(SIGBREAK, stop_server);
#endif
	try
	{
		auto config = read_config(CGameArg.SysServerConfig);
		const auto base_size = descent_hog_size{PHYSFSX_fsize(base_hog)};
		if (config.shareware != matches_shareware(base_size))
			throw std::runtime_error("data_mode does not match the installed base HOG");

		load_text();
		ReadConfigFile(CGameCfg, GameCfg);
		const auto arch = arch_init();
		gr_set_mode(Game_screen_mode);
#if DXX_BUILD_DESCENT == 1
		gr_use_palette_table("palette.256");
#else
		gr_use_palette_table("groupa.256");
#endif
		gamedata_init(LevelSharedRobotInfoState);
		struct game_data_cleanup
		{
			~game_data_cleanup()
			{
				Current_mission.reset();
				gamedata_close();
			}
		} game_data;
		std::puts("Dedicated game data loaded");
		if (CGameArg.DbgNoRun || stop_requested)
			return EXIT_SUCCESS;

		const auto rotation = scan_rotation(config, base_size);
		if (stop_requested)
			return EXIT_SUCCESS;
		const admin_socket admin(config.admin_socket);
		dedicated_mapvote_configure(config.mapvote, make_vote_pool(rotation),
			static_cast<uint32_t>(std::chrono::steady_clock::now().time_since_epoch().count()));

		init_game();
		InterfaceUniqueState.PilotName = "Server";
		if (!dedicated_udp_open(config.udp_port, admin.descriptor()))
			throw std::runtime_error("Cannot start UDP listener on port " + std::to_string(config.udp_port));
		struct udp_cleanup
		{
			~udp_cleanup() { dedicated_udp_close(); }
		} udp;
		InitPlayerObject();

		Netgame.game_name.copy_if(config.name.c_str(), config.name.size() + 1);
		Netgame.gamemode = config.mode;
		Netgame.difficulty = cast_clamp_difficulty(2);
		Netgame.max_numplayers = config.max_players + 1;
		Netgame.PacketsPerSec = config.pps;
		Netgame.PacketLossPrevention = 1;
		Netgame.AllowedItems = Netgame.MaskAllKnownAllowedItems;
		Netgame.BrightPlayers = 1;
		Netgame.InvulAppear = 4;
		Netgame.PlayTimeAllowed = d_time_fix{i2f(config.playtime)};
		Netgame.KillGoal = config.kill_goal % 5 == 0 ? config.kill_goal / 5 : 0;
		Netgame.team_vector = 0xaa;
		GameUniqueState.Difficulty_level = Netgame.difficulty;

		run_matches(config, rotation, admin);
		std::puts("Dedicated server shutting down");
		return EXIT_SUCCESS;
	}
	catch (const std::exception &error)
	{
		std::fprintf(stderr, "Dedicated server: %s\n", error.what());
		return EXIT_FAILURE;
	}
}

}
