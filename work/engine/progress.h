// Progression tests for the headless runner: do the levels' exits lead on?
//
//   sin_headless <assets> <lib> --exittest <map>     every exit of one map
//   sin_headless <assets> <lib> --campaign [start]   follow the story through
//                                                    the exits, from intro_start
//
// Exits are the maps' own trigger_changelevel entities (read from the entity
// string); levels that end in a cutscene change level from their scripts and
// are followed while waiting for control. The test moves the player into an
// exit with the game's own script command ("*1 origin x y z", run through the
// testthread cheat from an in-memory script), so the trigger fires exactly as
// when the player walks in. It skips the walking, fighting and puzzles in
// between: an exit that only opens after an objective (a trigger the script
// enables, or one behind a locked door) shows up as "no level change".
#pragma once
#include "bot.h"
#include "nav.h"
#include "engine.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace sinengine {

struct Progress {
	struct Exit {
		std::string model, map, targetname;
		int spawnflags = 0;
		bool placed = false;      // a linked edict was found for it
		float absmin[3] = {0, 0, 0}, absmax[3] = {0, 0, 0};
		float center[3] = {0, 0, 0};   // a spot inside it where the player fits
	};

	usercmd_t cmd{};
	int scriptCount = 0;
	std::vector<std::string> arrivals;   // every map entered, in order

	Progress() { cmd.msec = 100; }

	bool control() {
		auto* c = engine.edict(1)->client;
		if (!c) return false;
		int t = c->ps.pmove.pm_type;
		return t != PM_FREEZE && t != PM_LOCKVIEW && t != PM_DEAD && t != PM_GIB;
	}
	void frame() {
		std::string before = engine.world.name;
		engine.runFrame(cmd);
		if (engine.world.name != before) arrivals.push_back(engine.world.name);
	}
	// Runs until the player has held control for a second (following level
	// changes made by cutscene scripts), or the time limit passes.
	bool waitControl(float seconds) {
		float limit = engine.time + seconds;
		std::string map = engine.world.name;
		for (int held = 0; held < 10;) {
			if (engine.world.name != map) { map = engine.world.name; limit = engine.time + seconds; }   // new level: new clock
			if (engine.time > limit) return false;
			frame();
			held = control() ? held + 1 : 0;
		}
		return true;
	}

	// Entities in the current map's entity string with their keys.
	static std::vector<std::map<std::string, std::string>> entities() {
		std::vector<std::map<std::string, std::string>> out;
		const std::string& s = engine.world.entityString;
		std::map<std::string, std::string>* cur = nullptr;
		std::vector<std::string> pair;
		for (size_t i = 0; i < s.size(); i++) {
			if (s[i] == '{') { out.emplace_back(); cur = &out.back(); pair.clear(); }
			else if (s[i] == '}') cur = nullptr;
			else if (s[i] == '"' && cur) {
				size_t end = s.find('"', i + 1);
				if (end == std::string::npos) break;
				pair.push_back(s.substr(i + 1, end - i - 1));
				if (pair.size() == 2) { (*cur)[pair[0]] = pair[1]; pair.clear(); }
				i = end;
			}
		}
		return out;
	}

	std::vector<Exit> exits() {
		std::vector<Exit> out;
		for (auto& ent : entities()) {
			auto cls = ent.find("classname");
			if (cls == ent.end() || cls->second != "trigger_changelevel") continue;
			Exit x;
			x.model = ent["model"];
			x.map = ent["map"];
			x.targetname = ent["targetname"];
			x.spawnflags = atoi(ent["spawnflags"].c_str());
			for (int i = 2; i < engine.game->num_edicts && !x.model.empty(); i++) {
				edict_t* e = engine.edict(i);
				if (!e->inuse || !e->s.modelindex || engine.configstrings[CS_MODELS + e->s.modelindex] != x.model) continue;
				x.placed = e->absmax[0] > e->absmin[0];
				if (!fit(e->absmin, e->absmax, x.center))   // nowhere free inside: its middle
					for (int k = 0; k < 3; k++) x.center[k] = (e->absmin[k] + e->absmax[k]) * 0.5f;
				VectorCopy(e->absmin, x.absmin);
				VectorCopy(e->absmax, x.absmax);
				break;
			}
			out.push_back(x);
		}
		return out;
	}

	// A spot inside a trigger's box where the player's box fits (the middle of
	// an exit can be inside a wall or a door frame): a grid, nearest the centre first.
	static bool fit(const vec3_t mins, const vec3_t maxs, float out[3]) {
		vec3_t pmins = {-16, -16, 0}, pmaxs = {16, 16, CROUCH_HEIGHT};   // SiN player box, crouched (origin at the feet)
		edict_t* player = engine.edict(1);
		float best = 1e9f;
		bool found = false;
		for (int i = 0; i <= 8; i++)
			for (int j = 0; j <= 8; j++)
				for (int k = 0; k <= 8; k++) {
					vec3_t p = {mins[0] + (maxs[0] - mins[0]) * i / 8, mins[1] + (maxs[1] - mins[1]) * j / 8, mins[2] + (maxs[2] - mins[2]) * k / 8};
					trace_t t = engine.imports.trace(p, pmins, pmaxs, p, player, MASK_PLAYERSOLID);
					if (t.startsolid || t.allsolid) continue;
					float d = std::fabs(i - 4.f) + std::fabs(j - 4.f) + std::fabs(k - 4.f);
					if (d < best) { best = d; VectorCopy(p, out); found = true; }
				}
		return found;
	}

	void teleport(const float p[3]) { engine.movePlayer(p); }

	// Walks into an exit; returns the map the level changed to, or "".
	std::string take(const Exit& x, float seconds = 5) {
		if (!x.placed) return "";
		std::string from = engine.world.name;
		teleport(x.center);
		for (float limit = engine.time + seconds; engine.time < limit;) {
			frame();
			if (engine.world.name != from) return engine.world.name;
		}
		return "";
	}

	// A place for the player that overlaps a box (an exit or trigger), else one
	// below it (a lift carries the player up), else the nearest to `point`.
	static int goalNode(const Nav& nav, const float point[3], const float* boxMin, const float* boxMax) {
		int g = -1;
		float best = 1e30f;
		for (size_t i = 0; i < nav.nodes.size(); i++) {
			const float* q = nav.nodes[i].p;
			if (q[0] + 16 < boxMin[0] || q[0] - 16 > boxMax[0] || q[1] + 16 < boxMin[1] || q[1] - 16 > boxMax[1] ||
			    q[2] + (nav.nodes[i].duck ? Nav::kCrouch : Nav::kStand) < boxMin[2] || q[2] > boxMax[2]) continue;
			vec3_t d;
			VectorSubtract(q, point, d);
			if (DotProduct(d, d) < best) { best = DotProduct(d, d); g = int(i); }
		}
		if (g >= 0) return g;
		for (size_t i = 0; i < nav.nodes.size(); i++) {
			const float* q = nav.nodes[i].p;
			if (q[0] < boxMin[0] || q[0] > boxMax[0] || q[1] < boxMin[1] || q[1] > boxMax[1] || q[2] > boxMin[2] || q[2] < boxMin[2] - 400) continue;
			if (boxMin[2] - q[2] < best) { best = boxMin[2] - q[2]; g = int(i); }
		}
		return g >= 0 ? g : nav.nearest(point, 160);
	}

	// The combat bot plays for up to `seconds`; returns the map the level
	// changed to (by its own script), or "". The player can't die meanwhile.
	std::string play(float seconds) {
		std::string from = engine.world.name;
		engine.clientCommand("god 1");   // this checks progression, not the bot's aim
		Bot bot;
		for (float limit = engine.time + seconds; engine.time < limit;) {
			bot.think(cmd);
			cmd.msec = 100;
			frame();
			if (engine.world.name != from) { cmd = usercmd_t{}; cmd.msec = 100; printf("     %s: level ended by its script after %.0f s of play\n", from.c_str(), seconds - (limit - engine.time)); return engine.world.name; }
			if (engine.playerHealth() <= 0) { printf("     %s: the bot died after %.0f s\n", from.c_str(), seconds - (limit - engine.time)); break; }
		}
		cmd = usercmd_t{};
		cmd.msec = 100;
		return "";
	}

	static std::string mapOf(std::string t) {   // "*map$spawn" -> "map"
		for (char& c : t) c = char(tolower((unsigned char)c));
		if (!t.empty() && t[0] == '*') t.erase(0, 1);
		if (t.rfind('+') != std::string::npos) t.erase(0, t.rfind('+') + 1);   // "video.avi+map"
		size_t d = t.find('$');
		if (d != std::string::npos) t.resize(d);
		return t;
	}

	static std::string describe(const Exit& x) {
		std::string d = x.map;
		if (!x.targetname.empty()) d += " (enabled by script: " + x.targetname + ")";
		if (!x.placed) d += " (no trigger in the level)";
		return d;
	}

	// Every exit of one map, each from a fresh start.
	int exitTest(const std::string& map) {
		int failures = 0;
		engine.newGame(map);
		if (!waitControl(240)) { printf("FAIL %s: player never got control\n", map.c_str()); return 1; }
		std::string start = engine.world.name;
		auto list = exits();
		printf("== %s: %zu exit(s)%s\n", start.c_str(), list.size(), start != map ? (" (reached from " + map + ")").c_str() : "");
		for (size_t i = 0; i < list.size(); i++) {
			if (i > 0) { engine.newGame(map); waitControl(240); }
			std::string to = take(list[i]);
			if (to.empty()) {
				printf("     exit %zu -> %s: no level change\n", i + 1, describe(list[i]).c_str());
				continue;
			}
			bool expected = to == mapOf(list[i].map);
			bool ok = waitControl(240) || engine.world.name == "ending";
			printf("%s exit %zu -> %s: arrived in %s%s%s\n", expected && ok ? "PASS" : "FAIL", i + 1, describe(list[i]).c_str(), to.c_str(),
			       engine.world.name != to ? (", then " + engine.world.name).c_str() : "", ok ? ", player has control" : ", no control");
			failures += !(expected && ok);
		}
		return failures;
	}

	// The story from `start`: at each level take the first exit that leads
	// somewhere new, until the credits or an exit that needs real play.
	int campaign(const std::string& start) {
		int failures = 0;
		std::vector<std::string> skipped, walked;
		std::set<std::pair<std::string, std::string>> taken;   // (level, exit) already used
		engine.newGame(start);
		arrivals = {engine.world.name};
		for (int step = 0; step < 100; step++) {
			if (!waitControl(240)) {
				if (engine.levelExits(engine.world, engine.world.name).empty()) printf("== reached %s, which has no exits: the end\n", engine.world.name.c_str());
				else { printf("FAIL %s: player never got control\n", engine.world.name.c_str()); failures++; }
				break;
			}
			std::string here = engine.world.name;
			std::set<std::string> visited(arrivals.begin(), arrivals.end());
			if (exits().empty() && engine.levelExits(engine.world, here).empty()) {   // no way out: the end of the story
				printf("== reached %s, which has no exits: the end\n", here.c_str());
				break;
			}
			// Exits not taken yet: to new levels first, then back to visited ones
			// (hubs: jungle2 returns to jungle, which then opens the way on).
			std::vector<Exit> list;
			for (int pass = 0; pass < 2; pass++)
				for (auto& x : exits())
					if (!taken.count({here, x.map}) && visited.count(mapOf(x.map)) == size_t(pass)) list.push_back(x);
			std::string to;
			for (auto& x : list) {
				to = take(x);
				printf("     %s: exit -> %s: %s\n", here.c_str(), describe(x).c_str(), to.empty() ? "no level change" : ("went to " + to).c_str());
				if (to.empty()) continue;
				if (to != mapOf(x.map)) { printf("FAIL %s: exit to %s went to %s\n", here.c_str(), x.map.c_str(), to.c_str()); failures++; }
				walked.push_back(here);
				taken.insert({here, x.map});
				break;
			}
			// No usable exit: some levels end from their scripts (the helicopter
			// intro, timed sequences). Let the combat bot play a while.
			if (to.empty()) to = play(120);
			if (!to.empty()) continue;
			// The exit needs real play (objectives, keys, a gunner): skip ahead
			// through the level's first exit to somewhere new.
			std::string next;
			for (int pass = 0; pass < 2 && next.empty(); pass++)
				for (auto& target : engine.levelExits(engine.world, here)) {
					std::string m = mapOf(target);
					if (!taken.count({here, target}) && visited.count(m) == size_t(pass) && engine.fs.exists("maps/" + m + ".bsp")) { next = target; break; }
				}
			if (next.empty()) { printf("FAIL %s: every exit already taken\n", here.c_str()); failures++; break; }
			printf("     %s: needs play to leave; skipping to %s\n", here.c_str(), next.c_str());
			skipped.push_back(here);
			taken.insert({here, next});
			engine.changeMap(next);
			arrivals.push_back(engine.world.name);
		}
		std::string chain;
		for (auto& m : arrivals) chain += (chain.empty() ? "" : " > ") + m;
		auto list = [](const std::vector<std::string>& v) { std::string s; for (auto& m : v) s += (s.empty() ? "" : ", ") + m; return s.empty() ? "-" : s; };
		printf("== route: %s\n", chain.c_str());
		printf("== left through an exit trigger: %zu (%s)\n", walked.size(), list(walked).c_str());
		printf("== needs play to leave (skipped): %zu (%s)\n", skipped.size(), list(skipped).c_str());
		printf("== campaign: %d failure(s)\n", failures);
		return failures ? 1 : 0;
	}
};

} // namespace sinengine
