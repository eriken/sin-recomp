// Navigation for the headless bot: where can the player walk, and how does he
// get from here to there?
//
// The walkable map is grown from the player's position over the world brushes
// (CM_BoxTrace on the world model only, so doors and other moving brushes don't
// cut it up; the walker opens them at run time): steps of 32 units in eight
// directions with the player's box, stepping up at most STEPSIZE (18) and
// dropping at most 250 units, onto floors no steeper than pmove's 0.7. Routes
// are shortest paths over that graph. Knows nothing about particular maps.
#pragma once
#include "bot.h"
#include "cmodel.h"
#include "engine.h"
#include <algorithm>
#include <cmath>
#include <queue>
#include <set>
#include <unordered_map>
#include <vector>

namespace sinengine {

struct Nav {
	struct Node {
		vec3_t p;
		bool duck = false;     // only fits crouched
		bool water = false;    // swimming (waist deep or more)
		std::vector<int> next;
		std::vector<int> jump; // the subset of `next` reached with a jump
		std::vector<int> ride; // the subset of `next` reached by riding this lift
		int lift = 0;          // > 0: standing on this lift (edict number)
		bool hang = false;     // the top of a ladder whose way out is shut (a lid, a hatch): hold on there
	};
	// A lift: a brush entity flat enough to stand on (absmin/absmax), found by the caller.
	struct Lift { int edict; vec3_t mins, maxs; };
	std::vector<Node> nodes;
	std::unordered_map<long long, int> index;
	static constexpr float kStep = 32, kStepUp = 18, kMaxDrop = 600;   // the bot plays in god mode: falls don't hurt
	static constexpr float kStand = STAND_HEIGHT, kCrouch = CROUCH_HEIGHT;   // 72, 36
	static constexpr float kJumpUp = 40;   // a jump clears ledges this high

	static long long key(const vec3_t p) {
		long long x = (long long)std::floor(p[0] / kStep + 0.5f), y = (long long)std::floor(p[1] / kStep + 0.5f),
		          z = (long long)std::floor(p[2] / 24 + 0.5f);
		return ((x & 0xfffff) << 40) | ((y & 0xfffff) << 20) | (z & 0xfffff);
	}
	static trace_t trace(const vec3_t a, const vec3_t b, float height) {
		// A unit wider than the player each side: routes must leave room to
		// spare, since the real player is never exactly on the grid.
		vec3_t mins = {-17, -17, 0}, maxs = {17, 17, height};
		return CM_BoxTrace(a, b, mins, maxs, 0, MASK_PLAYERSOLID);
	}
	static bool fits(const vec3_t p, float height) { trace_t t = trace(p, p, height); return !t.startsolid && !t.allsolid; }
	static bool clear(const vec3_t a, const vec3_t b, float height) { trace_t t = trace(a, b, height); return !t.startsolid && t.fraction >= 1; }
	static bool inWater(const vec3_t p) { vec3_t waist = {p[0], p[1], p[2] + 28}; return CM_PointContents(waist, 0) & CONTENTS_WATER; }

	// Puts a point on the floor below it (within kStepUp above, kMaxDrop below).
	bool ground(const vec3_t at, vec3_t out, float height, float up = kStepUp) const {
		vec3_t top = {at[0], at[1], at[2] + up}, bottom = {at[0], at[1], at[2] - kMaxDrop};
		trace_t t = trace(top, bottom, height);
		if (t.startsolid || t.allsolid || t.fraction >= 1 || t.plane.normal[2] < 0.7f) return false;
		VectorCopy(t.endpos, out);
		out[2] += 0.25f;
		return !(CM_PointContents(out, 0) & (CONTENTS_LAVA | CONTENTS_SOLID));
	}

	int add(const vec3_t p) {
		long long k = key(p);
		auto it = index.find(k);
		if (it != index.end()) return it->second;
		nodes.push_back(Node());
		VectorCopy(p, nodes.back().p);
		nodes.back().duck = !fits(p, kStand);
		nodes.back().water = inWater(p);
		index[k] = int(nodes.size()) - 1;
		return int(nodes.size()) - 1;
	}

	// Grows the walkable graph from `start` (breadth first, up to maxNodes).
	// Lifts link their platform to the floors beside their shaft, and the
	// graph grows on from there.
	void build(const vec3_t start, size_t maxNodes = 200000, const std::vector<Lift>& lifts = {}) {
		nodes.clear();
		index.clear();
		vec3_t s;
		if (inWater(start)) VectorCopy(start, s);
		else if (!ground(start, s, kStand) && !ground(start, s, kCrouch)) VectorCopy(start, s);
		std::vector<int> queue{add(s)};
		auto link = [&](int from, const vec3_t at, bool jump) {
			size_t before = nodes.size();
			int to = add(at);
			if (to == from) return;
			auto& n = nodes[size_t(from)];
			if (std::find(n.next.begin(), n.next.end(), to) == n.next.end()) {
				n.next.push_back(to);
				if (jump) n.jump.push_back(to);
			}
			if (nodes.size() > before) queue.push_back(to);
		};
		std::vector<char> liftDone(lifts.size(), 0);
		size_t q = 0;
		for (bool grew = true; grew;) {
		grew = false;
		for (; q < queue.size() && nodes.size() < maxNodes; q++) {
			int from = queue[q];
			vec3_t p;
			VectorCopy(nodes[size_t(from)].p, p);
			if (nodes[size_t(from)].water) { swim(from, p, link); continue; }
			if (nodes[size_t(from)].hang) continue;
			for (int dx = -1; dx <= 1; dx++)
				for (int dy = -1; dy <= 1; dy++) {
					if (!dx && !dy) continue;
					vec3_t a, b, land;
					a[0] = p[0]; a[1] = p[1]; a[2] = p[2] + kStepUp;
					b[0] = p[0] + dx * kStep; b[1] = p[1] + dy * kStep; b[2] = a[2];
					// Standing, or else crouched (vents, low gaps).
					float h = nodes[size_t(from)].duck ? kCrouch : kStand;
					trace_t t = trace(a, b, h);
					// A ladder in the way: climb it, up to where the step clears.
					if (!t.startsolid && t.fraction < 1 && (t.contents & CONTENTS_LADDER)) {
						// Climbing hugs the ladder: rise from where the box touches it.
						vec3_t c = {a[0] + (b[0] - a[0]) * t.fraction, a[1] + (b[1] - a[1]) * t.fraction, a[2]};
						for (int k = 1; k <= 64; k++) {
							vec3_t c2 = {c[0], c[1], c[2] + k * 16.f}, b2 = {b[0], b[1], b[2] + k * 16.f};
							if (!clear(c, c2, h)) {
								// Shut at the top: a place hanging on the ladder, under what shuts it,
								// to use it from (a manhole lid); not walked on from.
								if (k > 3) {
									vec3_t top = {c[0], c[1], c[2] + (k - 1) * 16.f - kStepUp};
									size_t before = nodes.size();
									link(from, top, false);
									if (nodes.size() > before) nodes.back().hang = true;
								}
								break;
							}
							trace_t across = trace(c2, b2, h);
							if (across.startsolid) break;
							if (across.fraction >= 1) { if (ground(b2, land, h)) link(from, land, false); break; }
						}
					}
					// Walk there in short steps, as pmove does (one stair at a time);
					// stepping into deep water starts swimming.
					auto walk = [&](float height, vec3_t out) {
						vec3_t cur;
						VectorCopy(p, cur);
						for (int s = 1; s <= 4; s++) {
							vec3_t from2 = {cur[0], cur[1], cur[2] + kStepUp};
							vec3_t to2 = {p[0] + dx * kStep * s / 4, p[1] + dy * kStep * s / 4, from2[2]};
							trace_t st = trace(from2, to2, height);
							if (st.startsolid || st.fraction < 1) return false;
							vec3_t next;
							if (!ground(to2, next, height)) {
								vec3_t at = {to2[0], to2[1], cur[2]};
								if (inWater(at)) { VectorCopy(at, out); return true; }
								return false;
							}
							if (next[2] > cur[2] + kStepUp - 1) return false;
							VectorCopy(next, cur);
							if (inWater(cur) && s < 4) break;
						}
						VectorCopy(cur, out);
						return true;
					};
					if (walk(h, land) || (h == kStand && walk(kCrouch, land))) { link(from, land, false); continue; }
					// Blocked or a gap: a running jump, up a ledge or across.
					if (nodes[size_t(from)].duck) continue;
					vec3_t top = {p[0], p[1], p[2] + kJumpUp + kStepUp};
					if (!clear(a, top, kStand)) continue;
					for (int k = 2; k <= 4; k++) {
						vec3_t over = {p[0] + dx * kStep * k, p[1] + dy * kStep * k, top[2]};
						if (!clear(top, over, kStand)) break;
						if (ground(over, land, kStand, 0) && land[2] <= p[2] + kJumpUp && !inWater(land)) { link(from, land, true); break; }
					}
				}
		}
		// Lifts beside the places reached so far: link and grow on.
		for (size_t l = 0; l < lifts.size(); l++) {
			if (liftDone[l]) continue;
			const Lift& lift = lifts[l];
			bool near = false;
			for (const Node& n : nodes)
				if (n.p[0] > lift.mins[0] - 96 && n.p[0] < lift.maxs[0] + 96 && n.p[1] > lift.mins[1] - 96 && n.p[1] < lift.maxs[1] + 96) { near = true; break; }
			if (!near) continue;
			liftDone[l] = 1;
			size_t before = queue.size();
			addLift(lift, queue);
			if (queue.size() > before) grew = true;
		}
		}
	}

	// A lift's platform (its top, centred) linked both ways to every floor
	// beside its shaft, at any height within 1500 units.
	void addLift(const Lift& lift, std::vector<int>& queue) {
		vec3_t top = {(lift.mins[0] + lift.maxs[0]) * 0.5f, (lift.mins[1] + lift.maxs[1]) * 0.5f, lift.maxs[2] + 0.25f};
		if (!fits(top, kStand)) return;
		size_t before = nodes.size();
		int pn = add(top);
		nodes[size_t(pn)].lift = lift.edict;
		if (nodes.size() > before) queue.push_back(pn);
		float hx = (lift.maxs[0] - lift.mins[0]) * 0.5f + 24, hy = (lift.maxs[1] - lift.mins[1]) * 0.5f + 24;
		std::set<long long> levels;
		for (float dz = -1500; dz <= 1500; dz += 16)
			for (int side = 0; side < 4; side++) {
				vec3_t at = {top[0] + (side == 0 ? hx : side == 1 ? -hx : 0), top[1] + (side == 2 ? hy : side == 3 ? -hy : 0), top[2] + dz}, land;
				if (!ground(at, land, kStand) || std::fabs(land[2] - at[2]) > 8 || !fits(land, kStand) || inWater(land)) continue;
				long long k = key(land);
				if (!levels.insert(k).second) continue;
				size_t b2 = nodes.size();
				int ln = add(land);
				if (nodes.size() > b2) queue.push_back(ln);
				bool level = std::fabs(land[2] - top[2]) < kStepUp;
				for (auto [a, b] : {std::make_pair(pn, ln), std::make_pair(ln, pn)}) {
					auto& n = nodes[size_t(a)];
					if (std::find(n.next.begin(), n.next.end(), b) == n.next.end()) {
						n.next.push_back(b);
						if (!level) n.ride.push_back(b);   // a different height: ride the lift
					}
				}
			}
	}

	// Swimming: eight directions plus up and down; out onto ground where it
	// rises above the water (climbing out over the edge).
	template <class Link> void swim(int from, const vec3_t p, Link& link) {
		static const int dirs[10][3] = {{1,0,0},{-1,0,0},{0,1,0},{0,-1,0},{1,1,0},{1,-1,0},{-1,1,0},{-1,-1,0},{0,0,1},{0,0,-1}};
		for (auto& d : dirs) {
			vec3_t t = {p[0] + d[0] * kStep, p[1] + d[1] * kStep, p[2] + d[2] * kStep};
			vec3_t land;
			if (clear(p, t, kCrouch)) {
				if (inWater(t)) { link(from, t, false); continue; }
				if (ground(t, land, kStand)) { link(from, land, false); continue; }
			}
			if (d[2]) continue;
			// The edge of the pool: up and over.
			vec3_t up = {p[0], p[1], p[2] + 48}, over = {t[0], t[1], t[2] + 48};
			if (clear(p, up, kCrouch) && clear(up, over, kCrouch) && ground(over, land, kStand)) link(from, land, true);
		}
	}

	int nearest(const vec3_t p, float maxDist = 96) const {
		int best = -1;
		float bestD = maxDist * maxDist;
		for (size_t i = 0; i < nodes.size(); i++) {
			vec3_t d;
			VectorSubtract(nodes[i].p, p, d);
			d[2] *= 2;   // prefer the same floor
			float dd = DotProduct(d, d);
			if (dd < bestD) { bestD = dd; best = int(i); }
		}
		return best;
	}

	// Places the walker found shut (doors, gates, things in the way).
	std::vector<char> shut;
	// Shuts the places within `radius` of a node (all the parallel routes
	// through a doorway), keeping those near `keep` (where the player stands) open.
	void shutAround(int n, float radius, const float keep[3]) {
		shut.resize(nodes.size(), 0);
		for (size_t i = 0; i < nodes.size(); i++) {
			vec3_t d, k;
			VectorSubtract(nodes[i].p, nodes[size_t(n)].p, d);
			VectorSubtract(nodes[i].p, keep, k);
			if (DotProduct(d, d) <= radius * radius && DotProduct(k, k) > 40 * 40) shut[i] = 1;
		}
	}

	// Shortest distances (Dijkstra) from a node, avoiding shut places.
	struct Tree { std::vector<float> dist; std::vector<int> prev; };
	Tree tree(int from, int stopAt = -1) const {
		Tree t{std::vector<float>(nodes.size(), 1e30f), std::vector<int>(nodes.size(), -1)};
		if (from < 0) return t;
		using Item = std::pair<float, int>;
		std::priority_queue<Item, std::vector<Item>, std::greater<Item>> open;
		t.dist[size_t(from)] = 0;
		open.push({0, from});
		while (!open.empty()) {
			auto [d, n] = open.top();
			open.pop();
			if (n == stopAt) break;
			if (d > t.dist[size_t(n)]) continue;
			for (int m : nodes[size_t(n)].next) {
				if (!shut.empty() && shut[size_t(m)]) continue;
				vec3_t v;
				VectorSubtract(nodes[size_t(m)].p, nodes[size_t(n)].p, v);
				float nd = d + VectorLength(v);
				if (nd < t.dist[size_t(m)]) { t.dist[size_t(m)] = nd; t.prev[size_t(m)] = n; open.push({nd, m}); }
			}
		}
		return t;
	}
	static std::vector<int> pathTo(const Tree& t, int to) {
		if (to < 0 || t.dist[size_t(to)] >= 1e30f) return {};
		std::vector<int> out;
		for (int n = to; n >= 0; n = t.prev[size_t(n)]) out.insert(out.begin(), n);
		return out;
	}
	// Shortest route between two nodes; empty if unreachable.
	std::vector<int> route(int from, int to) const { return pathTo(tree(from, to), to); }
};

// Follows a route with usercmds: runs toward the next waypoint, opens doors
// (use) and jumps when blocked, and shoots monsters it can see on the way.
struct Walker {
	const Nav* nav = nullptr;
	std::vector<int> path;
	size_t at = 0;
	float stuckSince = 0;
	size_t stuckAt = size_t(-1);   // the stuck clock starts with the first think
	float rideSince = -1;
	float lastZ = -1e9f, lastYaw = 0;   // highest point on this leg (climbing), last direction
	size_t climbAt = size_t(-1);
	int tries = 0;
	Bot gunner;

	enum class State { Walking, Arrived, Stuck };

	State think(usercmd_t& cmd) {
		edict_t* player = engine.edict(1);
		cmd = usercmd_t{};
		cmd.msec = 100;
		if (!player->client) return State::Stuck;
		if (at >= path.size()) return State::Arrived;
		// Next waypoint: skip those already passed (close enough).
		while (at < path.size()) {
			const float* w = nav->nodes[size_t(path[at])].p;
			float dx = w[0] - player->s.origin[0], dy = w[1] - player->s.origin[1];
			float near = nav->nodes[size_t(path[at])].water ? 28 : 20;
			if (dx * dx + dy * dy < near * near && std::fabs(w[2] - player->s.origin[2]) < 48) at++;
			else break;
		}
		if (at >= path.size()) return State::Arrived;
		if (at != stuckAt) { stuckAt = at; stuckSince = engine.time; }
		const float* w = nav->nodes[size_t(path[at])].p;
		float flatToW = std::hypot(w[0] - player->s.origin[0], w[1] - player->s.origin[1]);
		// Right under (or over) the waypoint the direction is noise: keep the last one.
		float moveYaw = flatToW < 8 ? lastYaw : std::atan2(w[1] - player->s.origin[1], w[0] - player->s.origin[0]) * 180 / float(M_PI);
		lastYaw = moveYaw;
		// Climbing a long ladder is progress too.
		if (at != climbAt) { climbAt = at; lastZ = player->s.origin[2]; }
		if (w[2] - player->s.origin[2] > 40 && player->s.origin[2] > lastZ + 4) { stuckSince = engine.time; lastZ = player->s.origin[2]; }
		// Fight what it can see; otherwise look where it goes.
		usercmd_t fire{};
		int target = gunner.think(fire);
		float viewYaw = moveYaw, viewPitch = 0;
		if (target && fire.forwardmove == 0) {   // the gunner walks only when it can't see its target
			viewYaw = SHORT2ANGLE(short(fire.angles[YAW] + player->client->ps.pmove.delta_angles[YAW]));
			viewPitch = SHORT2ANGLE(short(fire.angles[PITCH] + player->client->ps.pmove.delta_angles[PITCH]));
			cmd.buttons |= fire.buttons;
		}
		const Nav::Node& node = nav->nodes[size_t(path[at])];
		// Riding a lift: stay on the platform, press use now and then, and wait
		// until it has brought the player level with the next floor.
		if (at > 0) {
			const Nav::Node& prev = nav->nodes[size_t(path[at - 1])];
			if (prev.lift && std::find(prev.ride.begin(), prev.ride.end(), path[at]) != prev.ride.end() &&
			    std::fabs(w[2] - player->s.origin[2]) > 24) {
				if (rideSince < 0) rideSince = engine.time;
				float dx = prev.p[0] - player->s.origin[0], dy = prev.p[1] - player->s.origin[1];
				float hold = std::atan2(dy, dx) * 180 / float(M_PI);
				float angles[3] = {0, hold, 0};
				for (int i = 0; i < 3; i++) cmd.angles[i] = short(ANGLE2SHORT(angles[i]) - player->client->ps.pmove.delta_angles[i]);
				if (dx * dx + dy * dy > 12 * 12) cmd.forwardmove = 150;
				if (int(engine.time * 10) % 20 < 2) cmd.buttons |= BUTTON_USE;
				stuckSince = engine.time;   // waiting isn't being stuck...
				return engine.time - rideSince > 25 ? State::Stuck : State::Walking;   // ...for up to 25 s
			}
		}
		rideSince = -1;
		bool swimming = player->client->ps.pmove.pm_flags & PMF_ON_GROUND ? false : (node.water || Nav::inWater(player->s.origin));
		float dz = w[2] - player->s.origin[2];
		if (swimming) {   // swim toward the waypoint in 3-D
			float flat = std::sqrt((w[0] - player->s.origin[0]) * (w[0] - player->s.origin[0]) + (w[1] - player->s.origin[1]) * (w[1] - player->s.origin[1]));
			if (!target) viewPitch = -std::atan2(dz, std::fmax(flat, 1.f)) * 180 / float(M_PI);
			cmd.upmove = dz > 12 ? 300 : dz < -12 ? -300 : 0;
		} else if (dz > 40) viewPitch = -60;   // climbing a ladder: look up and push forward
		if (node.duck || (at > 0 && nav->nodes[size_t(path[at - 1])].duck)) cmd.upmove = -200;   // crouch
		// A jump link: jump as the edge comes up.
		if (at > 0) {
			const auto& j = nav->nodes[size_t(path[at - 1])].jump;
			float flat = std::sqrt((w[0] - player->s.origin[0]) * (w[0] - player->s.origin[0]) + (w[1] - player->s.origin[1]) * (w[1] - player->s.origin[1]));
			if (std::find(j.begin(), j.end(), path[at]) != j.end() && flat < 140) cmd.upmove = 300;
		}
		float rel = (moveYaw - viewYaw) * float(M_PI) / 180;
		cmd.forwardmove = short(std::cos(rel) * 300);
		cmd.sidemove = short(-std::sin(rel) * 300);
		float angles[3] = {viewPitch, viewYaw, 0};
		for (int i = 0; i < 3; i++) cmd.angles[i] = short(ANGLE2SHORT(angles[i]) - player->client->ps.pmove.delta_angles[i]);
		// No progress: open doors and press switches, then try jumping.
		float stuck = engine.time - stuckSince;
		if (stuck > 1.0f) cmd.buttons |= (int(engine.time * 10) % 4 < 2) ? BUTTON_USE : 0;
		if (stuck > 2.0f && int(engine.time * 10) % 10 == 0) cmd.upmove = 200;
		if (stuck > 4.0f) return State::Stuck;
		return State::Walking;
	}
};

} // namespace sinengine
