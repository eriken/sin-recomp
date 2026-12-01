// A minimal headless "player" used to exercise gameplay: it aims at the nearest
// visible monster and fires, or walks toward the nearest one it cannot see.
// It knows nothing about specific maps; everything it uses is engine-visible state.
#pragma once
#include "engine.h"
#include <cmath>
#include <cstdio>
#include <string>

namespace sinengine {

struct Bot {
	int shotsFired = 0;
	std::string targetFilter; // only target monsters whose model name contains this (empty = any)
	bool triggerHeld = false;

	static bool isMonster(const edict_t* e) { return e->inuse && (e->svflags & SVF_MONSTER) && !(e->svflags & SVF_DEADMONSTER); }

	static void center(const edict_t* e, vec3_t out) {
		for (int i = 0; i < 3; i++) out[i] = e->s.origin[i] + (e->mins[i] + e->maxs[i]) * 0.5f;
	}

	bool visible(edict_t* player, edict_t* target) {
		vec3_t eye, aim, zero = {0, 0, 0};
		VectorCopy(player->s.origin, eye);
		eye[2] += player->client ? player->client->ps.viewoffset[2] : 40;
		center(target, aim);
		trace_t t = engine.imports.trace(eye, zero, zero, aim, player, MASK_SHOT);
		return t.ent == target;
	}

	int livingMonsters() {
		int n = 0;
		for (int i = 1; i < engine.game->num_edicts; i++) n += isMonster(engine.edict(i));
		return n;
	}

	// Builds this frame's command. Returns the targeted edict number or 0.
	int think(usercmd_t& cmd) {
		edict_t* player = engine.edict(1);
		cmd = usercmd_t{};
		cmd.msec = 100;
		if (!player->client) return 0;
		edict_t* best = nullptr;
		bool bestVisible = false;
		float bestDist = 1e9f;
		for (int i = 2; i < engine.game->num_edicts; i++) {
			edict_t* e = engine.edict(i);
			if (!isMonster(e)) continue;
			if (!targetFilter.empty() && engine.configstrings[CS_MODELS + e->s.modelindex].find(targetFilter) == std::string::npos) continue;
			vec3_t d;
			VectorSubtract(e->s.origin, player->s.origin, d);
			float dist = VectorLength(d);
			bool vis = dist < 2048 && visible(player, e);
			if ((vis && !bestVisible) || (vis == bestVisible && dist < bestDist)) { best = e; bestVisible = vis; bestDist = dist; }
		}
		if (!best) return 0;
		vec3_t eye, aim, dir, angles;
		VectorCopy(player->s.origin, eye);
		eye[2] += player->client->ps.viewoffset[2];
		center(best, aim);
		VectorSubtract(aim, eye, dir);
		angles[YAW] = std::atan2(dir[1], dir[0]) * 180 / float(M_PI);
		angles[PITCH] = -std::atan2(dir[2], std::sqrt(dir[0] * dir[0] + dir[1] * dir[1])) * 180 / float(M_PI);
		angles[ROLL] = 0;
		for (int i = 0; i < 3; i++)
			cmd.angles[i] = short(ANGLE2SHORT(angles[i]) - player->client->ps.pmove.delta_angles[i]);
		if (bestVisible) {
			triggerHeld = !triggerHeld; // tap the trigger: semi-automatic weapons need a release
			if (triggerHeld) { cmd.buttons |= BUTTON_ATTACK; shotsFired++; }
		} else {
			cmd.forwardmove = 200;
		}
		return engine.number(best);
	}
};

} // namespace sinengine
