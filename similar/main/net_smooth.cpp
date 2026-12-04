/*
 * This file is part of the DXX-Rebirth project.
 * See COPYING.txt for license terms.
 */

/*
 * Game-side glue for RemoteShipSmoother: one smoother per remote player, fed
 * from the pdata_v2 receive path, with level collision supplied by
 * find_vector_intersection.  See common/main/net_smooth.h for the model.
 */

#include <array>
#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>

#include "net_smooth.h"
#include "args.h"
#include "d_levelstate.h"
#include "fvi.h"
#include "game.h"
#include "gamefont.h"
#include "gameseg.h"
#include "gr.h"
#include "inferno.h"
#include "multi.h"
#include "newdemo.h"
#include "object.h"
#include "player.h"
#include "segment.h"
#include "timer.h"

namespace dsx {

namespace {

using namespace ::dcx::net_smooth;

constexpr double fix_to_world = 1.0 / static_cast<double>(F1_0);
// rotvel is in fixang (65536 per turn) per second.
constexpr double fixang_to_radians = 2.0 * std::numbers::pi / 65536.0;
// How far to stop short of a wall hit, in world units, so that the point stays inside the segment.
constexpr double wall_backoff = 1.0 / 32.0;
// The smoother is not trusted if no packet has arrived for this long, in seconds.
constexpr double smoother_timeout_s = 1.0;

std::array<RemoteShipSmoother, MAX_PLAYERS> smoothers;
PacketImpairment impairment;

smooth_vec3 to_smooth(const vms_vector &v)
{
	return {v.x * fix_to_world, v.y * fix_to_world, v.z * fix_to_world};
}

vms_vector to_vms(const smooth_vec3 &v)
{
	const auto conv = [](const double d) {
		return static_cast<fix>(std::lround(d * static_cast<double>(F1_0)));
	};
	return {conv(v.x), conv(v.y), conv(v.z)};
}

smooth_quat to_smooth(const vms_matrix &m)
{
	return quat_from_axes({to_smooth(m.rvec), to_smooth(m.uvec), to_smooth(m.fvec)});
}

vms_matrix to_vms(const smooth_quat &q)
{
	const auto a = axes_from_quat(q);
	// The axes are unit vectors, so the conversion does not need the world scale.
	const auto conv = [](const smooth_vec3 &v) {
		const auto c = [](const double d) {
			return static_cast<fix>(std::lround(d * static_cast<double>(F1_0)));
		};
		return vms_vector{c(v.x), c(v.y), c(v.z)};
	};
	return {conv(a.right), conv(a.up), conv(a.forward)};
}

double now_seconds()
{
	return static_cast<double>(timer_query()) * fix_to_world;
}

/* Move a point through the level with FVI.  This is a point trace (radius 0),
 * and uses the flags that ship physics uses, so a grate that stops a ship also
 * stops its smoothed image.
 */
smooth_trace_result trace_level(const objnum_t objnum, const smooth_vec3 &from, const uint32_t from_segment, const smooth_vec3 &to)
{
	auto &Objects = LevelUniqueObjectState.Objects;
	if (from_segment >= Segments.get_count())
		return {from, from_segment, true};
	const auto p0 = to_vms(from);
	const auto p1 = to_vms(to);
	fvi_info hit_data;
	const auto fate = find_vector_intersection(fvi_query{
		p0,
		p1,
		fvi_query::unused_ignore_obj_list,
		fvi_query::unused_LevelUniqueObjectState,
		fvi_query::unused_Robot_info,
		0,
		Objects.vcptridx(objnum),
	}, static_cast<segnum_t>(from_segment), 0, hit_data);
	switch (fate)
	{
		case fvi_hit_type::None:
			return {to, static_cast<uint32_t>(hit_data.hit_seg), false};
		case fvi_hit_type::BadP0:
			return {from, from_segment, true};
		case fvi_hit_type::Wall:
		case fvi_hit_type::Object:
			break;
	}
	const auto hit = to_smooth(hit_data.hit_pnt);
	const auto travelled = hit - from;
	const double length = travelled.length();
	const auto stop = length > wall_backoff ? from + travelled * ((length - wall_backoff) / length) : from;
	return {stop, static_cast<uint32_t>(hit_data.hit_seg), true};
}

RemoteShipSmoother *smoother_for(const object_base &obj)
{
	if (obj.type != object_type::OBJ_PLAYER || !(Game_mode & GM_MULTI) || Newdemo_state == ND_STATE_PLAYBACK)
		return nullptr;
	const unsigned pnum = get_player_id(obj);
	if (pnum >= MAX_PLAYERS || pnum == Player_num)
		return nullptr;
	return &smoothers[pnum];
}

smooth_sample make_sample(const object_base &obj, const uint16_t sequence, const uint32_t sender_ms)
{
	const auto &rv = obj.mtype.phys_info.rotvel;
	return {
		.sequence = sequence,
		.sender_ms = sender_ms,
		.position = to_smooth(obj.pos),
		.velocity = to_smooth(obj.mtype.phys_info.velocity),
		.orientation = to_smooth(obj.orient),
		/* The game applies rotvel as (pitch, heading, bank) angles about the
		 * ship's right, up and forward axes, in units of fixang per second.
		 */
		.angular_velocity = {rv.x * fixang_to_radians, rv.y * fixang_to_radians, rv.z * fixang_to_radians},
		.segment = static_cast<uint32_t>(obj.segnum),
	};
}

}

void net_smooth_configure()
{
	smooth_config c;
	c.base_smooth_ms = static_cast<double>(std::clamp(CGameArg.NetSmoothMs, 0, 1000));
	for (auto &s : smoothers)
		s.set_config(c);
	impairment.set_config({
		.lag_ms = static_cast<double>(std::max(CGameArg.NetSimLagMs, 0)),
		.jitter_ms = static_cast<double>(std::max(CGameArg.NetSimJitterMs, 0)),
		.loss_percent = static_cast<double>(std::clamp(CGameArg.NetSimLossPercent, 0, 100)),
	});
}

const impairment_config &net_sim_config()
{
	return impairment.get_config();
}

std::optional<double> net_sim_schedule(const double now_s)
{
	return impairment.schedule(now_s);
}

void net_smooth_reset_all()
{
	net_smooth_configure();
	for (auto &s : smoothers)
		s.reset();
}

void net_smooth_reset_player(const playernum_t pnum)
{
	if (pnum < smoothers.size())
		smoothers[pnum].reset();
}

void net_smooth_snap_player(const playernum_t pnum, const object_base &obj)
{
	if (pnum >= smoothers.size() || pnum == Player_num)
		return;
	auto &s = smoothers[pnum];
	const double now = now_seconds();
	/* A position that is not from pdata has no usable timestamp or
	 * 16-bit sequence.  Extrapolate the sender clock so that the jitter
	 * estimate is undisturbed, and leave the sequence ordering untouched: a
	 * smoother that has not seen pdata yet accepts the first packet it gets.
	 */
	s.snap(make_sample(obj, s.latest_sequence(), s.estimated_sender_ms(now)), now, false);
}

void net_smooth_on_pdata(const playernum_t pnum, const object_base &obj, const uint16_t sequence, const uint32_t sender_ms)
{
	if (pnum >= smoothers.size() || pnum == Player_num || CGameArg.NetSmoothMs <= 0)
		return;
	auto &s = smoothers[pnum];
	const auto objnum = vcplayerptr(pnum)->objnum;
	const double now = now_seconds();
	s.on_packet(make_sample(obj, sequence, sender_ms), now, [objnum](const smooth_vec3 &from, const uint32_t segment, const smooth_vec3 &to) {
		return trace_level(objnum, from, segment, to);
	});
}

smoothed_render_pose get_smoothed_render_pose(const object_base &obj)
{
	const smoothed_render_pose own{obj.pos, obj.orient, obj.segnum};
	if (CGameArg.NetSmoothMs <= 0)
		return own;
	const auto s = smoother_for(obj);
	if (!s || !s->has_pose())
		return own;
	const auto &plr = *vcplayerptr(get_player_id(obj));
	if (plr.connected != player_connection_status::playing)
		return own;
	const double now = now_seconds();
	if (now - s->last_packet_time() > smoother_timeout_s)
		return own;
	s->update(now, [objnum = plr.objnum](const smooth_vec3 &from, const uint32_t segment, const smooth_vec3 &to) {
		return trace_level(objnum, from, segment, to);
	});

	const auto &r = s->render();
	const auto pos = to_vms(r.position);
	/* If the smoother has drifted from the object, the object was moved by
	 * something that did not tell the smoother.  Do not draw a ship in the
	 * wrong place; the next packet will resynchronize.
	 */
	if (vm_vec_dist_quick(pos, obj.pos) > static_cast<fix>(s->get_config().teleport_distance * F1_0))
		return own;
	const auto segnum = static_cast<segnum_t>(r.segment);
	if (r.segment >= Segments.get_count())
		return own;
	if (segnum != obj.segnum)
	{
		/* The renderer culls by obj.segnum.  A pose that is in a neighboring
		 * segment is acceptable only if it is within the object's own radius
		 * of obj.segnum, which is the tolerance the renderer allows for an
		 * object that straddles a portal.  Otherwise the ship could be drawn
		 * where the portal culling has already discarded it.
		 */
		auto &LevelSharedVertexState = LevelSharedSegmentState.get_vertex_state();
		auto &vcvertptr = LevelSharedVertexState.get_vertices().vcptr;
		if (get_seg_masks(vcvertptr, pos, vcsegptr(obj.segnum), obj.size).sidemask != sidemask_t{})
			return own;
	}
	return {pos, to_vms(r.orientation), segnum};
}

void net_smooth_draw_debug_hud(grs_canvas &canvas)
{
	auto &game_font = *GAME_FONT;
	gr_set_fontcolor(canvas, BM_XRGB(0, 31, 0), TRANSPARENCY_COLOR);
	const int line = game_font.ft_h + 1;
	int y = FSPACY(40);
	const int x = FSPACX(2);
	if (const auto &sim = net_sim_config(); sim.enabled())
	{
		gr_printf(canvas, game_font, x, y, "net-sim lag %.0fms jitter %.0fms loss %.0f%%", sim.lag_ms, sim.jitter_ms, sim.loss_percent);
		y += line;
	}
	for (unsigned pnum = 0; pnum != MAX_PLAYERS; ++pnum)
	{
		const auto &s = smoothers[pnum];
		if (pnum == Player_num || !s.has_pose())
			continue;
		const auto &st = s.stats();
		const double pos_err = s.position_error().length();
		const double deg = quat_angle(s.orientation_error()) * 180.0 / std::numbers::pi;
		gr_printf(canvas, game_font, x, y, "P%u J%.1fms tau%.0fms err %.2fu/%.1fdeg ok%u old%u snap%u(w%u)",
			pnum, s.jitter_ms(), s.tau_ms(), pos_err, deg, st.accepted, st.rejected, st.snaps, st.wall_snaps);
		y += line;
	}
}

}
