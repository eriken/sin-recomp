// Builds the render view from the player's player_state_t, the same data the
// original client received. Covers normal play and scripted camera views
// (Player::SetCameraValues writes into the same fields).
//
// The game writes the view fields only at the end of each 10 Hz game frame,
// while the player moves every display frame. Like Quake II's client:
// - when the game allows prediction (PMF_NO_PREDICTION clear: normal play, not
//   cutscenes, vehicles or death) the view uses this frame's command angles +
//   delta_angles, so mouse look is immediate;
// - view bob and gun sway (viewoffset, kick_angles, gunoffset, gunangles) are
//   blended between the last two game frames (cl.lerpfrac) so the weapon moves
//   smoothly with the camera;
// - scripted cameras (cutscenes) blend position, angles and fov between game
//   frames too, snapping on cuts (a large jump in one game frame).
#pragma once
#include "renderer.h"
#include <cmath>
#include <string>

namespace sinclient {

// Remembers the player's view fields at the last two game frames.
class PlayerViewLerp {
public:
	void update(const sinengine::Engine& e) {
		const edict_t* player = e.edict(1);
		if (!player->client) return;
		if (e.framenum == frame_ && e.world.name == map_) return;
		bool fresh = e.world.name != map_ || e.framenum < frame_;
		frame_ = e.framenum;
		map_ = e.world.name;
		State now = capture(player->client->ps);
		prev_ = fresh ? now : cur_;
		cur_ = now;
	}

	// Blended field: a + (b - a) * f, snapping big jumps (respawn, teleport, camera cuts).
	void blend(const player_state_t& ps, float f, float viewoffset[3], float kick[3], float gunoffset[3], float gunangles[3]) const {
		State now = capture(ps);
		bool valid = frame_ >= 0 && f < 1;
		for (int i = 0; i < 3; i++) {
			viewoffset[i] = mix(prev_.viewoffset[i], now.viewoffset[i], f, valid, 16);
			gunoffset[i] = mix(prev_.gunoffset[i], now.gunoffset[i], f, valid, 16);
			kick[i] = mixAngle(prev_.kick[i], now.kick[i], f, valid);
			gunangles[i] = mixAngle(prev_.gunangles[i], now.gunangles[i], f, valid);
		}
	}

	// Scripted camera: position, angles and fov, snapping on cuts.
	void blendCamera(const player_state_t& ps, float f, float origin[3], float angles[3], float& fov) const {
		State now = capture(ps);
		bool valid = frame_ >= 0 && f < 1;
		float d2 = 0, maxTurn = 0;
		for (int i = 0; i < 3; i++) {
			float d = now.camera[i] - prev_.camera[i];
			d2 += d * d;
			maxTurn = std::fmax(maxTurn, std::fabs(std::remainder(now.cameraAngles[i] - prev_.cameraAngles[i], 360.f)));
		}
		if (!valid || d2 > 96.f * 96.f || maxTurn > 45) return; // a cut: keep the latest shot
		for (int i = 0; i < 3; i++) {
			origin[i] = prev_.camera[i] + (now.camera[i] - prev_.camera[i]) * f;
			angles[i] = prev_.cameraAngles[i] + std::remainder(now.cameraAngles[i] - prev_.cameraAngles[i], 360.f) * f;
		}
		if (prev_.fov > 1 && now.fov > 1) fov = prev_.fov + (now.fov - prev_.fov) * f;
	}

private:
	struct State { float viewoffset[3], kick[3], gunoffset[3], gunangles[3], camera[3], cameraAngles[3], fov; };
	static State capture(const player_state_t& ps) {
		State s;
		s.fov = ps.fov;
		for (int i = 0; i < 3; i++) {
			s.camera[i] = ps.pmove.origin[i] * 0.125f + ps.viewoffset[i];
			s.cameraAngles[i] = ps.viewangles[i] + ps.kick_angles[i];
			s.viewoffset[i] = ps.viewoffset[i];
			s.kick[i] = ps.kick_angles[i];
			s.gunoffset[i] = ps.gunoffset[i];
			s.gunangles[i] = ps.gunangles[i];
		}
		return s;
	}
	static float mix(float a, float b, float f, bool valid, float maxJump) {
		return valid && std::fabs(b - a) < maxJump ? a + (b - a) * f : b;
	}
	static float mixAngle(float a, float b, float f, bool valid) {
		float d = std::remainder(b - a, 360.f);
		return valid && std::fabs(d) < 45 ? a + d * f : b;
	}
	State prev_{}, cur_{};
	int frame_ = -1;
	std::string map_;
};

// `lerp` is the fraction from the previous game frame to the latest (View::lerp).
inline View playerView(const sinengine::Engine& e, int width, int height, const short* cmdAngles = nullptr,
                       const PlayerViewLerp* lerper = nullptr, float lerp = 1) {
	View v;
	v.width = width; v.height = height;
	v.lerp = lerp;
	const edict_t* player = e.edict(1);
	if (!player->client) { VectorCopy(player->s.origin, v.origin); VectorClear(v.angles); return v; }
	const player_state_t& ps = player->client->ps;
	bool predicted = !(ps.pmove.pm_flags & PMF_NO_PREDICTION);
	float viewoffset[3], kick[3];
	for (int i = 0; i < 3; i++) {
		viewoffset[i] = ps.viewoffset[i];
		kick[i] = ps.kick_angles[i];
		v.gunOffset[i] = ps.gunoffset[i];
		v.gunAngles[i] = ps.gunangles[i];
	}
	// Scripted cameras cut between shots, so only blend during normal play.
	if (lerper && predicted) lerper->blend(ps, lerp, viewoffset, kick, v.gunOffset, v.gunAngles);
	for (int i = 0; i < 3; i++) {
		v.origin[i] = ps.pmove.origin[i] * 0.125f + viewoffset[i];
		v.angles[i] = ps.viewangles[i] + kick[i];
	}
	if (cmdAngles && predicted) {
		for (int i = 0; i < 3; i++) v.angles[i] = SHORT2ANGLE(short(cmdAngles[i] + ps.pmove.delta_angles[i])) + kick[i];
		v.angles[PITCH] = std::fmax(-89.f, std::fmin(89.f, v.angles[PITCH])); // Pmove's pitch limit
	}
	v.fov = ps.fov > 1 && ps.fov < 179 ? ps.fov : 90;
	if (lerper && !predicted) lerper->blendCamera(ps, lerp, v.origin, v.angles, v.fov);
	return v;
}

// Crosshair (drawn by the client, as in the original): shown in normal play
// while alive, lit when the aim trace hits a living monster, zoom variant while
// a scoped weapon is zoomed.
inline void crosshairState(const sinengine::Engine& e, View& v) {
	const edict_t* player = e.edict(1);
	if (!player->client) return;
	const player_state_t& ps = player->client->ps;
	int type = ps.pmove.pm_type;
	v.crosshair = !(ps.pmove.pm_flags & PMF_NO_PREDICTION) || type == PM_INVEHICLE || type == PM_INVEHICLE_ZOOM;
	if (type == PM_DEAD || type == PM_GIB || type == PM_FREEZE || type == PM_LOCKVIEW) v.crosshair = false;
	v.zoomed = type == PM_ZOOM || type == PM_INVEHICLE_ZOOM;
	if (!v.crosshair) return;
	vec3_t forward, right, up, end, start, angles = {v.angles[0], v.angles[1], v.angles[2]};
	AngleVectors(angles, forward, right, up);
	VectorCopy(v.origin, start);
	VectorMA(start, 8192, forward, end);
	trace_t tr = e.imports.trace(start, nullptr, nullptr, end, (edict_t*)player, MASK_SHOT);
	v.crosshairOn = tr.ent && tr.ent != e.edict(0) && (tr.ent->svflags & SVF_MONSTER) && !(tr.ent->svflags & SVF_DEADMONSTER);
}

} // namespace sinclient
