/*
 * This file is part of the DXX-Rebirth project.
 * See COPYING.txt for license terms.
 */

/*
 * Render-side smoothing of remote ships.
 *
 * A remote ship is simulated from sparse position packets.  Each packet
 * carries the authoritative pose of the ship at the time it was sent.
 * Applying it directly to the render pose makes the ship visibly snap by the
 * accumulated prediction error.  RemoteShipSmoother instead keeps:
 *
 *  - a target pose, advanced by dead-reckoning from the last packet;
 *  - a position error and an orientation error, equal to the difference
 *    between the pose that was being drawn and the new target pose at the
 *    instant that a packet arrived.
 *
 * Both errors decay exponentially toward zero, so the pose that is drawn is
 * continuous across packet arrival and converges on the target.  The errors
 * are discarded outright (a snap) when a packet reports a teleport, when it
 * is the first one, or when the straight path from the pose that was being
 * drawn to the new target crosses a wall: the ship must not be shown
 * sliding through geometry.
 *
 * This is purely visual.  The authoritative object state, the victim's hit
 * registration, MULTI_FIRE muzzle checks and portal culling all continue to
 * use the unmodified object pose.
 *
 * The core below is independent of game state.  Anything that needs the level
 * geometry is a `Trace` functor supplied by the caller:
 *
 *     smooth_trace_result trace(const smooth_vec3 &from, uint32_t from_segment, const smooth_vec3 &to);
 *
 * which moves a point from `from` toward `to` and reports where it stopped,
 * the segment it stopped in, and whether a wall stopped it.  The game
 * implements it with find_vector_intersection; the unit tests implement it
 * with a plane.  Positions are in world units, where F1_0 is 1.0.
 */

#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace dcx::net_smooth {

struct smooth_vec3
{
	double x{0}, y{0}, z{0};
	constexpr smooth_vec3 operator+(const smooth_vec3 &o) const { return {x + o.x, y + o.y, z + o.z}; }
	constexpr smooth_vec3 operator-(const smooth_vec3 &o) const { return {x - o.x, y - o.y, z - o.z}; }
	constexpr smooth_vec3 operator*(const double s) const { return {x * s, y * s, z * s}; }
	constexpr bool operator==(const smooth_vec3 &) const = default;
	[[nodiscard]] double length() const { return std::sqrt(x * x + y * y + z * z); }
};

struct smooth_quat
{
	double w{1}, x{0}, y{0}, z{0};
	constexpr bool operator==(const smooth_quat &) const = default;
};

[[nodiscard]] constexpr double dot(const smooth_vec3 &a, const smooth_vec3 &b)
{
	return a.x * b.x + a.y * b.y + a.z * b.z;
}

[[nodiscard]] constexpr smooth_vec3 cross(const smooth_vec3 &a, const smooth_vec3 &b)
{
	return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

[[nodiscard]] constexpr double dot(const smooth_quat &a, const smooth_quat &b)
{
	return a.w * b.w + a.x * b.x + a.y * b.y + a.z * b.z;
}

[[nodiscard]] constexpr smooth_quat conjugate(const smooth_quat &q)
{
	return {q.w, -q.x, -q.y, -q.z};
}

// Hamilton product: the rotation `b` followed by the rotation `a`.
[[nodiscard]] constexpr smooth_quat operator*(const smooth_quat &a, const smooth_quat &b)
{
	return {
		a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z,
		a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
		a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
		a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
	};
}

[[nodiscard]] inline smooth_quat normalized(const smooth_quat &q)
{
	const double n = std::sqrt(dot(q, q));
	if (!(n > 1e-12))
		return smooth_quat{};
	const double inv = 1.0 / n;
	return {q.w * inv, q.x * inv, q.y * inv, q.z * inv};
}

// Rotation of `radians` about `axis`, which need not be normalized.
[[nodiscard]] inline smooth_quat quat_from_axis_angle(const smooth_vec3 &axis, const double radians)
{
	const double len = axis.length();
	if (!(len > 1e-12))
		return {};
	const double half = radians * 0.5;
	const double s = std::sin(half) / len;
	return {std::cos(half), axis.x * s, axis.y * s, axis.z * s};
}

// Rotation by the rotation vector `v`: its direction is the axis, its length the angle in radians.
[[nodiscard]] inline smooth_quat quat_from_rotation_vector(const smooth_vec3 &v)
{
	return quat_from_axis_angle(v, v.length());
}

/* Choose the sign of `q` so that it is in the hemisphere nearest identity.
 * q and -q are the same rotation, but only the one with w >= 0 is the short
 * way around.
 */
[[nodiscard]] constexpr smooth_quat shortest_arc(const smooth_quat &q)
{
	return q.w < 0 ? smooth_quat{-q.w, -q.x, -q.y, -q.z} : q;
}

/* Spherical linear interpolation from `a` to `b` along the shortest arc.
 * t == 0 returns a, t == 1 returns b.
 */
[[nodiscard]] inline smooth_quat slerp(const smooth_quat &a, smooth_quat b, const double t)
{
	double cos_theta = dot(a, b);
	if (cos_theta < 0)
	{
		b = {-b.w, -b.x, -b.y, -b.z};
		cos_theta = -cos_theta;
	}
	double ka, kb;
	if (cos_theta > 0.9995)
	{
		// Nearly parallel: sin(theta) is too small to divide by.  Interpolate linearly.
		ka = 1.0 - t;
		kb = t;
	}
	else
	{
		const double theta = std::acos(std::min(cos_theta, 1.0));
		const double inv_sin = 1.0 / std::sin(theta);
		ka = std::sin((1.0 - t) * theta) * inv_sin;
		kb = std::sin(t * theta) * inv_sin;
	}
	return normalized({
		a.w * ka + b.w * kb,
		a.x * ka + b.x * kb,
		a.y * ka + b.y * kb,
		a.z * ka + b.z * kb,
	});
}

// The angle in radians of the rotation `q`, in [0, pi].
[[nodiscard]] inline double quat_angle(const smooth_quat &q)
{
	const auto s = shortest_arc(normalized(q));
	return 2.0 * std::acos(std::min(s.w, 1.0));
}

/* An orientation as three orthonormal axes in world coordinates.  This is the
 * layout of vms_matrix: right, up, forward.
 */
struct smooth_axes
{
	smooth_vec3 right, up, forward;
};

[[nodiscard]] inline smooth_quat quat_from_axes(const smooth_axes &a)
{
	// The rotation matrix has the axes as its columns.
	const double m00 = a.right.x, m01 = a.up.x, m02 = a.forward.x;
	const double m10 = a.right.y, m11 = a.up.y, m12 = a.forward.y;
	const double m20 = a.right.z, m21 = a.up.z, m22 = a.forward.z;
	const double trace = m00 + m11 + m22;
	smooth_quat q;
	if (trace > 0)
	{
		const double s = std::sqrt(trace + 1.0) * 2.0;
		q = {0.25 * s, (m21 - m12) / s, (m02 - m20) / s, (m10 - m01) / s};
	}
	else if (m00 > m11 && m00 > m22)
	{
		const double s = std::sqrt(1.0 + m00 - m11 - m22) * 2.0;
		q = {(m21 - m12) / s, 0.25 * s, (m01 + m10) / s, (m02 + m20) / s};
	}
	else if (m11 > m22)
	{
		const double s = std::sqrt(1.0 + m11 - m00 - m22) * 2.0;
		q = {(m02 - m20) / s, (m01 + m10) / s, 0.25 * s, (m12 + m21) / s};
	}
	else
	{
		const double s = std::sqrt(1.0 + m22 - m00 - m11) * 2.0;
		q = {(m10 - m01) / s, (m02 + m20) / s, (m12 + m21) / s, 0.25 * s};
	}
	return shortest_arc(normalized(q));
}

[[nodiscard]] inline smooth_axes axes_from_quat(const smooth_quat &input)
{
	const auto q = normalized(input);
	const double xx = q.x * q.x, yy = q.y * q.y, zz = q.z * q.z;
	const double xy = q.x * q.y, xz = q.x * q.z, yz = q.y * q.z;
	const double wx = q.w * q.x, wy = q.w * q.y, wz = q.w * q.z;
	return {
		.right = {1 - 2 * (yy + zz), 2 * (xy + wz), 2 * (xz - wy)},
		.up = {2 * (xy - wz), 1 - 2 * (xx + zz), 2 * (yz + wx)},
		.forward = {2 * (xz + wy), 2 * (yz - wx), 1 - 2 * (xx + yy)},
	};
}

/* Sequence numbers are 16-bit and wrap.  `sequence` is newer than `previous`
 * if it is ahead by less than half the range.  A duplicate is not newer.
 */
[[nodiscard]] constexpr bool sequence_is_newer(const uint16_t sequence, const uint16_t previous)
{
	const uint16_t distance = static_cast<uint16_t>(sequence - previous);
	return distance != 0 && distance < 0x8000u;
}

struct smooth_trace_result
{
	smooth_vec3 position;
	uint32_t segment;
	/* True if a wall stopped the move short of the destination.  A trace that
	 * cannot be evaluated at all (for example, because the start point is not
	 * in the stated segment) must also report true, with `position` equal to
	 * the start.
	 */
	bool hit_wall;
};

struct smooth_config
{
	// Base smoothing time constant, before the jitter term is added.
	double base_smooth_ms{60};
	double min_tau_ms{30};
	double max_tau_ms{120};
	// Weight of the interarrival jitter estimate in the time constant.
	double jitter_gain{1.5};
	// A position error larger than this is a teleport: snap instead of smoothing.
	double teleport_distance{20.0};
	// Bound on the acceleration that is inferred from consecutive velocities, in world units/s^2.
	double max_acceleration{200.0};
	// Packets further apart than this (in sender time) carry no usable acceleration.
	double stale_dt_s{0.25};
	// Do not dead-reckon further than this beyond the most recent packet.
	double max_extrapolation_s{0.5};
	// A single update never advances more than this, to survive hitches.
	double max_step_s{0.25};
};

[[nodiscard]] inline double smoothing_tau_ms(const smooth_config &c, const double jitter_ms)
{
	return std::clamp(c.base_smooth_ms + c.jitter_gain * jitter_ms, c.min_tau_ms, c.max_tau_ms);
}

// One received position packet, with positions already converted to world units.
struct smooth_sample
{
	uint16_t sequence;
	uint32_t sender_ms;
	smooth_vec3 position;
	smooth_vec3 velocity;
	smooth_quat orientation;
	/* Angular velocity about the ship's own right, up and forward axes, in
	 * radians per second.
	 */
	smooth_vec3 angular_velocity;
	uint32_t segment;
};

struct smooth_pose
{
	smooth_vec3 position;
	smooth_quat orientation;
	uint32_t segment;
};

enum class smooth_packet_result : uint8_t
{
	rejected,	// out of order or duplicate; no state changed
	accepted,	// errors preserved and will decay
	snapped,	// errors discarded
};

class RemoteShipSmoother
{
public:
	struct statistics
	{
		uint32_t accepted{0};
		uint32_t rejected{0};
		uint32_t snaps{0};
		uint32_t wall_snaps{0};
	};

	explicit RemoteShipSmoother(const smooth_config &c = {}) : config(c) {}

	void set_config(const smooth_config &c) { config = c; }
	[[nodiscard]] const smooth_config &get_config() const { return config; }

	[[nodiscard]] bool has_pose() const { return initialized; }
	[[nodiscard]] double jitter_ms() const { return jitter; }
	[[nodiscard]] double tau_ms() const { return smoothing_tau_ms(config, jitter); }
	[[nodiscard]] const smooth_vec3 &position_error() const { return pos_err; }
	[[nodiscard]] const smooth_quat &orientation_error() const { return orient_err; }
	[[nodiscard]] const smooth_pose &target() const { return target_pose; }
	[[nodiscard]] const smooth_vec3 &target_velocity_now() const { return target_velocity; }
	[[nodiscard]] const smooth_vec3 &acceleration() const { return accel; }
	[[nodiscard]] const smooth_pose &render() const { return render_pose; }
	[[nodiscard]] const statistics &stats() const { return counters; }
	[[nodiscard]] double last_packet_time() const { return last_recv_time; }
	[[nodiscard]] uint16_t latest_sequence() const { return last_sequence; }
	/* The sender's clock, extrapolated to `now_s` from the latest packet.  A
	 * caller with no timestamp of its own can use this to keep the jitter
	 * estimate undisturbed.
	 */
	[[nodiscard]] uint32_t estimated_sender_ms(const double now_s) const
	{
		return last_sample.sender_ms + static_cast<uint32_t>(std::max(now_s - last_recv_time, 0.0) * 1000.0);
	}

	// Forget everything.  The next packet is a first packet.
	void reset()
	{
		*this = RemoteShipSmoother{config};
	}

	/* Discard the errors and adopt `s` as both the target and the drawn pose.
	 * Use this when the ship is known to have teleported (respawn).
	 */
	void snap(const smooth_sample &s, const double now_s, const bool sample_has_sequence = true)
	{
		const auto previous_sequence = last_sequence;
		const auto previous_known = sequence_known;
		adopt_sample(s, now_s);
		if (!sample_has_sequence)
		{
			/* The sample did not come from pdata, so its sequence is
			 * meaningless.  Keep whatever ordering state existed: if there was
			 * none, the next pdata packet is accepted whatever its sequence.
			 */
			last_sequence = previous_sequence;
			sequence_known = previous_known;
		}
		pos_err = {};
		orient_err = {};
		render_pose = target_pose;
		last_update = now_s;
		initialized = true;
		prev_arrival = now_s;
		prev_sender_ms = s.sender_ms;
		++counters.snaps;
	}

	/* Feed one packet that arrived at `now_s` (seconds, monotonic).
	 * Packets that are not newer than the latest accepted one are rejected
	 * and leave all state untouched.
	 */
	template<typename Trace>
	smooth_packet_result on_packet(const smooth_sample &s, const double now_s, Trace &&trace)
	{
		if (initialized && sequence_known && !sequence_is_newer(s.sequence, last_sequence))
		{
			++counters.rejected;
			return smooth_packet_result::rejected;
		}
		if (!initialized)
		{
			snap(s, now_s);
			++counters.accepted;
			return smooth_packet_result::snapped;
		}

		// Bring the drawn pose up to date so that the error is measured against what is on screen.
		update(now_s, trace);
		const smooth_pose previous_render = render_pose;
		const smooth_sample previous_sample = last_sample;

		update_jitter_state(s, now_s);

		/* Acceleration from the change in velocity between consecutive
		 * samples.  It is zero if the samples are too far apart in time to
		 * be related, or if the ship jumped.
		 */
		const double dt = static_cast<double>(static_cast<int32_t>(s.sender_ms - previous_sample.sender_ms)) * 1e-3;
		const bool jumped = (s.position - previous_sample.position).length() > config.teleport_distance;
		smooth_vec3 new_accel{};
		if (dt > 0.002 && dt <= config.stale_dt_s && !jumped)
			new_accel = clamp_length((s.velocity - previous_sample.velocity) * (1.0 / dt), config.max_acceleration);

		adopt_sample(s, now_s);
		accel = new_accel;
		++counters.accepted;

		const smooth_vec3 new_pos_err = previous_render.position - s.position;
		const smooth_quat new_orient_err = shortest_arc(normalized(previous_render.orientation * conjugate(target_pose.orientation)));

		bool snap_now = new_pos_err.length() > config.teleport_distance;
		bool wall = false;
		if (!snap_now)
		{
			const auto path = trace(previous_render.position, previous_render.segment, s.position);
			wall = path.hit_wall;
			snap_now = wall;
		}
		if (snap_now)
		{
			pos_err = {};
			orient_err = {};
			render_pose = target_pose;
			++counters.snaps;
			if (wall)
				++counters.wall_snaps;
			return smooth_packet_result::snapped;
		}
		pos_err = new_pos_err;
		orient_err = new_orient_err;
		// The drawn pose is unchanged by the arrival of the packet.
		render_pose = previous_render;
		return smooth_packet_result::accepted;
	}

	/* Advance to `now_s`: dead-reckon the target, decay the errors, and clamp
	 * the drawn position so that it stays inside the level.  Safe to call any
	 * number of times with the same `now_s`.
	 */
	template<typename Trace>
	void update(const double now_s, Trace &&trace)
	{
		if (!initialized)
			return;
		const double dt = std::clamp(now_s - last_update, 0.0, config.max_step_s);
		if (dt <= 0)
			return;
		last_update = now_s;

		advance_target(now_s, dt, trace);

		const double decay = std::exp(-(dt * 1000.0) / tau_ms());
		pos_err = pos_err * decay;
		orient_err = slerp(smooth_quat{}, orient_err, decay);

		const smooth_vec3 wanted = target_pose.position + pos_err;
		if (pos_err == smooth_vec3{})
		{
			render_pose.position = target_pose.position;
			render_pose.segment = target_pose.segment;
		}
		else
		{
			const auto r = trace(target_pose.position, target_pose.segment, wanted);
			render_pose.position = r.position;
			render_pose.segment = r.segment;
			if (r.hit_wall)
				pos_err = r.position - target_pose.position;
		}
		render_pose.orientation = shortest_arc(normalized(orient_err * target_pose.orientation));
	}

private:
	smooth_config config;
	bool initialized{false};
	smooth_pose target_pose{};
	smooth_pose render_pose{};
	smooth_vec3 target_velocity{};
	smooth_vec3 target_angular_velocity{};
	smooth_vec3 accel{};
	smooth_vec3 pos_err{};
	smooth_quat orient_err{};
	smooth_sample last_sample{};
	uint16_t last_sequence{0};
	bool sequence_known{false};	// false until a pdata packet has supplied last_sequence
	double target_time{0};	// arrival time of the packet that the target is advanced from
	double last_update{0};
	double last_recv_time{0};
	double jitter{0};	// RFC 3550 interarrival jitter, ms
	statistics counters{};

	[[nodiscard]] static smooth_vec3 clamp_length(const smooth_vec3 &v, const double max_length)
	{
		const double len = v.length();
		return len > max_length ? v * (max_length / len) : v;
	}

	void adopt_sample(const smooth_sample &s, const double now_s)
	{
		target_pose = {s.position, shortest_arc(normalized(s.orientation)), s.segment};
		target_velocity = s.velocity;
		target_angular_velocity = s.angular_velocity;
		accel = {};
		last_sample = s;
		last_sequence = s.sequence;
		sequence_known = true;
		target_time = now_s;
		last_recv_time = now_s;
	}

	/* RFC 3550 section 6.4.1.  D is the difference in spacing between two
	 * packets at the receiver and at the sender; J is a running mean of |D|
	 * with gain 1/16.  The sender clock need not agree with ours, because only
	 * differences are used.
	 */
	void update_jitter_state(const smooth_sample &s, const double now_s)
	{
		const double arrival_delta_ms = (now_s - prev_arrival) * 1000.0;
		const double sender_delta_ms = static_cast<double>(static_cast<int32_t>(s.sender_ms - prev_sender_ms));
		const double d = std::abs(arrival_delta_ms - sender_delta_ms);
		jitter += (d - jitter) / 16.0;
		prev_arrival = now_s;
		prev_sender_ms = s.sender_ms;
	}
	double prev_arrival{0};
	uint32_t prev_sender_ms{0};

	template<typename Trace>
	void advance_target(const double now_s, const double dt, Trace &trace)
	{
		const double since_packet = now_s - target_time;
		if (since_packet > config.max_extrapolation_s)
			return;
		// Do not carry acceleration beyond the interval for which it was measured.
		const smooth_vec3 a = since_packet <= config.stale_dt_s ? accel : smooth_vec3{};
		const smooth_vec3 step = target_velocity * dt + a * (0.5 * dt * dt);
		target_velocity = target_velocity + a * dt;
		if (step != smooth_vec3{})
		{
			const auto r = trace(target_pose.position, target_pose.segment, target_pose.position + step);
			target_pose.position = r.position;
			target_pose.segment = r.segment;
			if (r.hit_wall)
			{
				// Stopped by a wall: do not keep pushing against it.
				target_velocity = {};
				accel = {};
			}
		}
		if (target_angular_velocity != smooth_vec3{})
		{
			// The angular velocity is in the ship's own frame, so the new rotation is applied on the right.
			target_pose.orientation = shortest_arc(normalized(target_pose.orientation * quat_from_rotation_vector(target_angular_velocity * dt)));
		}
	}
};

/*
 * Synthetic impairment of the receive path, for testing the smoother with
 * packet loss, latency and jitter on a loopback or LAN connection.  Each
 * packet is either dropped or given a release time; because the jitter is
 * independent per packet, a later packet can be released first, which also
 * exercises out-of-order rejection.
 */
struct impairment_config
{
	double lag_ms{0};
	double jitter_ms{0};
	double loss_percent{0};
	[[nodiscard]] constexpr bool enabled() const
	{
		return lag_ms > 0 || jitter_ms > 0 || loss_percent > 0;
	}
};

class PacketImpairment
{
	impairment_config config;
	uint64_t state;

	// xorshift64*: small, deterministic and good enough for a test impairment.
	[[nodiscard]] uint64_t next()
	{
		state ^= state >> 12;
		state ^= state << 25;
		state ^= state >> 27;
		return state * 0x2545F4914F6CDD1DULL;
	}

	// Uniform in [0, 1).
	[[nodiscard]] double uniform()
	{
		return static_cast<double>(next() >> 11) * (1.0 / 9007199254740992.0);
	}

public:
	explicit PacketImpairment(const impairment_config &c = {}, const uint64_t seed = 0x9E3779B97F4A7C15ULL) :
		config(c), state(seed ? seed : 1)
	{
	}

	void set_config(const impairment_config &c) { config = c; }
	[[nodiscard]] const impairment_config &get_config() const { return config; }

	/* Decide the fate of a packet that arrived at `now_s`.  Returns nothing
	 * if it is dropped, otherwise the time at which to deliver it, which is
	 * never earlier than `now_s`.
	 */
	[[nodiscard]] std::optional<double> schedule(const double now_s)
	{
		if (config.loss_percent > 0 && uniform() * 100.0 < config.loss_percent)
			return std::nullopt;
		const double offset_ms = config.lag_ms + (config.jitter_ms > 0 ? (uniform() * 2.0 - 1.0) * config.jitter_ms : 0.0);
		return now_s + std::max(offset_ms, 0.0) * 1e-3;
	}
};

}

#ifdef DXX_BUILD_DESCENT
#include "dsx-ns.h"
#include "fwd-gr.h"
#include "fwd-object.h"
#include "fwd-player.h"
#include "fwd-segment.h"
#include "vecmat.h"

namespace dsx {

/* The pose at which to draw a ship.  For anything that is not a smoothed
 * remote ship, this is the object's own pose.  `segnum` is always the segment
 * that contains the pose, and is never farther from the object's own segment
 * than the renderer's own tolerance for an object that straddles a portal.
 */
struct smoothed_render_pose
{
	vms_vector pos;
	vms_matrix orient;
	segnum_t segnum;
};

[[nodiscard]] smoothed_render_pose get_smoothed_render_pose(const object_base &obj);

/* Reset all smoothing state, such as when a level starts. */
void net_smooth_reset_all();
void net_smooth_reset_player(playernum_t);
/* The ship of `pnum` has been teleported to the pose in `obj`. */
void net_smooth_snap_player(playernum_t, const object_base &obj);
/* A pdata packet was just applied to `obj`; feed it to the smoother. */
void net_smooth_on_pdata(playernum_t, const object_base &obj, uint16_t sequence, uint32_t sender_ms);
/* Apply -net-smooth-ms to every smoother. */
void net_smooth_configure();
void net_smooth_draw_debug_hud(grs_canvas &canvas);

/* Synthetic impairment configured by -net-sim-lag, -net-sim-jitter and
 * -net-sim-loss, applied to incoming pdata packets only (the sequenced,
 * unreliable position stream).  Reliable traffic is never touched.
 */
[[nodiscard]] const ::dcx::net_smooth::impairment_config &net_sim_config();
// Returns nothing if the packet is to be dropped, otherwise the time at which to deliver it.
[[nodiscard]] std::optional<double> net_sim_schedule(double now_s);

}
#endif
