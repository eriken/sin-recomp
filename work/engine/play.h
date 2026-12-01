// The test bot playing toward an exit (sin_headless --walktest): it walks the
// route when there is one; when the way is shut it goes to the nearest thing a
// player would try (an item to pick up, a button, a trigger area, a terminal
// and its menu entries), then tries the exit again. Places it gets stuck at
// are shut for routing until something has happened. Knows nothing about
// particular maps: everything comes from the edicts and the entity string.
#pragma once
#include "client/terminal.h"
#include "nav.h"
#include "progress.h"
#include <algorithm>
#include <cmath>
#include <set>
#include <sstream>

namespace sinengine {

struct Player {
	Progress& run;
	explicit Player(Progress& p) : run(p) {}
	bool verbose = getenv("WALK_DEBUG") != nullptr;

	struct Interest {
		enum Kind { Item, Button, Trigger, Terminal, Shoot } kind = Item;
		int edict = 0, node = -1;
		std::string name, console;
	};

	static std::string lower(std::string t) { for (char& ch : t) ch = char(tolower((unsigned char)ch)); return t; }
	// Targetnames the level's script gives a use thread ("$name onuse label").
	const std::set<std::string>& usable() {
		if (usableMap_ == engine.world.name) return usable_;
		usableMap_ = engine.world.name;
		usable_.clear();
		sinengine::Bytes text;
		if (engine.fs.read("maps/" + engine.world.name + ".scr", text)) {
			std::string t = lower(std::string(text.begin(), text.end()));
			for (size_t at = 0; (at = t.find("onuse", at)) != std::string::npos; at += 5) {
				size_t line = t.rfind('\n', at);
				line = line == std::string::npos ? 0 : line + 1;
				size_t d = t.find('$', line);
				if (d == std::string::npos || d > at) continue;
				size_t e = d + 1;
				while (e < at && (isalnum((unsigned char)t[e]) || t[e] == '_')) e++;
				if (t.find_first_not_of(" \t", e) == at) usable_.insert(t.substr(d + 1, e - d - 1));
			}
		}
		if (verbose) printf("     %zu usable script objects\n", usable_.size());
		return usable_;
	}
	std::set<std::string> usable_;
	std::string usableMap_;

	// Things to try, read from the edicts; brush entities by their classname.
	std::vector<Interest> interests(const Nav& nav) {
		std::map<std::string, std::map<std::string, std::string>> byModel;
		for (auto& ent : Progress::entities()) if (ent.count("model")) byModel[ent["model"]] = ent;
		std::vector<Interest> out;
		for (int i = 2; i < engine.game->num_edicts; i++) {
			edict_t* e = engine.edict(i);
			if (!e->inuse || !e->s.modelindex || e->s.parent) continue;
			const std::string& model = engine.configstrings[CS_MODELS + e->s.modelindex];
			Interest in;
			in.edict = i;
			vec3_t c;
			for (int k = 0; k < 3; k++) c[k] = (e->absmin[k] + e->absmax[k]) * 0.5f;
			if (model.size() > 4 && model.compare(model.size() - 4, 4, ".def") == 0) {
				if (e->solid != SOLID_TRIGGER) continue;   // pickups touch, monsters and props don't
				in.kind = Interest::Item;
				in.name = model;
				in.node = nav.nearest(e->s.origin, 96);
			} else if (!model.empty() && model[0] == '*') {
				auto it = byModel.find(model);
				if (it == byModel.end()) continue;
				std::string cls = it->second["classname"];
				in.name = cls + " " + model;
				if (cls == "func_button") { in.kind = Interest::Button; in.node = nav.nearest(c, 128); }
				else if (cls == "func_scriptobject" && usable().count(lower(it->second["targetname"]))) {
					// Script objects the level's script answers when used (handles, lids, lockers).
					in.kind = Interest::Button;
					in.name += " '" + it->second["targetname"] + "'";
					in.node = nav.nearest(c, 160);
				}
				else if (cls == "console" && !(atoi(it->second["spawnflags"].c_str()) & 1)) {   // 1: NOUSE
					in.kind = Interest::Terminal;
					in.console = it->second["consolename"];
					in.node = nav.nearest(c, 128);
				} else if (cls == "trigger_damagethreshold" || cls == "func_explodingwall" || cls == "func_shatter") {
					// Things to shoot: a place within range that sees it.
					in.kind = Interest::Shoot;
					in.node = sightNode(nav, c);
				} else if (cls.compare(0, 8, "trigger_") == 0 && cls != "trigger_changelevel" && cls != "trigger_hurt" && e->solid == SOLID_TRIGGER) {
					in.kind = Interest::Trigger;
					in.node = Progress::goalNode(nav, c, e->absmin, e->absmax);
				} else continue;
			} else continue;
			if (getenv("INTEREST_DEBUG") && model == getenv("INTEREST_DEBUG")) printf("     debug %s: solid %d node %d abs %.0f %.0f %.0f .. %.0f %.0f %.0f\n", in.name.c_str(), e->solid, in.node, e->absmin[0], e->absmin[1], e->absmin[2], e->absmax[0], e->absmax[1], e->absmax[2]);
			if (in.node >= 0) out.push_back(in);
		}
		return out;
	}

	// Lifts: moving brush entities (script objects, doors, platforms, trains)
	// flat and wide enough to stand on.
	std::vector<Nav::Lift> lifts() {
		std::set<std::string> movers;
		for (auto& ent : Progress::entities()) {
			const std::string& cls = ent["classname"];
			if (ent.count("model") && (cls == "func_scriptobject" || cls == "func_door" || cls == "func_plat" || cls == "func_train")) movers.insert(ent["model"]);
		}
		std::vector<Nav::Lift> out;
		for (int i = 2; i < engine.game->num_edicts; i++) {
			edict_t* e = engine.edict(i);
			if (!e->inuse || !e->s.modelindex || e->solid != SOLID_BSP) continue;
			if (!movers.count(engine.configstrings[CS_MODELS + e->s.modelindex])) continue;
			float sx = e->absmax[0] - e->absmin[0], sy = e->absmax[1] - e->absmin[1], sz = e->absmax[2] - e->absmin[2];
			if (sx < 48 || sy < 48 || sz > 64) continue;
			Nav::Lift l;
			l.edict = i;
			VectorCopy(e->absmin, l.mins);
			VectorCopy(e->absmax, l.maxs);
			out.push_back(l);
		}
		if (verbose) printf("     %zu lift candidates\n", out.size());
		return out;
	}

	// A place 64-600 units from `target` with a clear view of it (eye height), nearest first.
	static int sightNode(const Nav& nav, const float target[3]) {
		int best = -1;
		float bestD = 1e30f;
		for (size_t i = 0; i < nav.nodes.size(); i++) {
			const float* q = nav.nodes[i].p;
			vec3_t eye = {q[0], q[1], q[2] + 60}, d, zero = {0, 0, 0}, t = {target[0], target[1], target[2]};
			VectorSubtract(t, eye, d);
			float dd = DotProduct(d, d);
			if (dd < 64 * 64 || dd > 600 * 600 || dd >= bestD) continue;
			if (CM_BoxTrace(eye, t, zero, zero, 0, MASK_SOLID).fraction < 0.98f) continue;
			bestD = dd;
			best = int(i);
		}
		return best;
	}

	void look(const float at[3]) {
		edict_t* pl = engine.edict(1);
		vec3_t eye = {pl->s.origin[0], pl->s.origin[1], pl->s.origin[2] + 60}, d;
		VectorSubtract(at, eye, d);
		float yaw = std::atan2(d[1], d[0]) * 180 / float(M_PI), pitch = -std::atan2(d[2], std::sqrt(d[0] * d[0] + d[1] * d[1])) * 180 / float(M_PI);
		run.cmd.angles[YAW] = short(ANGLE2SHORT(yaw) - pl->client->ps.pmove.delta_angles[YAW]);
		run.cmd.angles[PITCH] = short(ANGLE2SHORT(pitch) - pl->client->ps.pmove.delta_angles[PITCH]);
	}
	void idle() { run.cmd = usercmd_t{}; run.cmd.msec = 100; }
	// Runs frames; false if the level changed meanwhile.
	bool frames(int n, const std::string& from) {
		for (int f = 0; f < n; f++) { run.frame(); if (engine.world.name != from) return false; }
		return true;
	}

	// At a terminal: use it, then choose its menu entries one after another
	// (scripts load new menus as entries are chosen), then step away.
	sinclient::Terminal terminal;
	int terminalChoices = 0;
	bool useTerminal(const Interest& in, const float at[3], const std::string& from) {
		engine.messages.clear();
		for (int f = 0; f < 10; f++) {
			idle(); look(at);
			if (f % 4 < 2) run.cmd.buttons |= BUTTON_USE;
			run.frame();
			terminal.update(engine, engine.time);
			engine.messages.clear();
			if (engine.world.name != from) return false;
			if (terminal.active()) break;
		}
		if (!terminal.active()) return true;
		std::set<std::string> tried;
		for (int choice = 0; choice < 12; choice++) {
			auto actions = terminal.menuActions(engine, in.console);
			const netconsole_t* con = nullptr;
			for (int i = 1; i <= engine.game->num_consoles; i++) {
				auto* c = (const netconsole_t*)((const char*)engine.game->consoles + size_t(engine.game->console_size) * i);
				if (c->inuse && in.console == c->s.console_name) con = c;
			}
			std::string menuFile = con ? con->s.menu_file : "";
			std::string pick;
			for (auto& a : actions) if (!tried.count(menuFile + "|" + a)) { pick = a; break; }
			if (pick.empty()) break;
			tried.insert(menuFile + "|" + pick);
			std::string value = pick.compare(0, 10, "consolecmd") == 0 ? pick.substr(10) : "";
			value.erase(0, value.find_first_not_of(" \t"));
			if (verbose) printf("       terminal %s: %s (menu %s)\n", in.console.c_str(), pick.c_str(), menuFile.c_str());
			if (!value.empty()) engine.clientCommand("consolecmd " + in.console + " \"" + value + "\"");
			else engine.clientCommand(pick);
			terminalChoices++;
			idle();
			for (int f = 0; f < 10; f++) { run.frame(); terminal.update(engine, engine.time); engine.messages.clear(); if (engine.world.name != from) return false; }
		}
		engine.clientCommand("exitcon");
		terminal.reset();
		idle();
		return frames(5, from);
	}

	std::string playTo(const Progress::Exit& x, float seconds, std::string& why) {
		std::string from = engine.world.name;
		engine.clientCommand("god 1");
		Nav nav;
		vec3_t startAt;
		VectorCopy(engine.edict(1)->s.origin, startAt);
		nav.build(startAt, 200000, lifts());
		size_t firstSize = nav.nodes.size();
		if (verbose) for (auto& n : nav.nodes) if (n.hang) printf("     ladder top (shut) at %.0f %.0f %.0f\n", n.p[0], n.p[1], n.p[2]);
		int goal = Progress::goalNode(nav, x.center, x.absmin, x.absmax);
		std::vector<Interest> todo = interests(nav);
		std::set<int> done;
		std::set<int> gaveUp;
		std::map<int, int> stuckOn;   // per target edict (-1: the exit): give up after a few
		int visited = 0, stuckCount = 0, goalTries = 0, reopens = 0, iterations = 0, retries = 0;
		float limit = engine.time + seconds;
		auto changed = [&]() { if (engine.world.name == from) return std::string(); idle(); return engine.world.name; };
		for (; iterations < 3000 && engine.time < limit; iterations++) {
			int here = nav.nearest(engine.edict(1)->s.origin, 128);
			if (here < 0) here = 0;
			Nav::Tree t = nav.tree(here);
			// The exit if it can be reached, else the nearest thing still to try.
			const Interest* doing = nullptr;
			int target = -1;
			if (goal >= 0 && goalTries < 2 && t.dist[size_t(goal)] < 1e30f) target = goal;
			else {
				float best = 1e30f;
				for (auto& in : todo)
					if (!done.count(in.edict) && t.dist[size_t(in.node)] < best) { best = t.dist[size_t(in.node)]; doing = &in; }
				if (doing) target = doing->node;
			}
			if (target < 0) {
				// Nothing reachable: give shut places another chance a few times.
				if (!nav.shut.empty() && reopens < 3) { nav.shut.clear(); reopens++; continue; }
				why = "nothing left to try";
				break;
			}
			if (verbose) printf("     -> %s (%.0f units away)\n", doing ? doing->name.c_str() : "the exit", t.dist[size_t(target)]);
			Walker w;
			w.nav = &nav;
			w.path = Nav::pathTo(t, target);
			Walker::State s;
			while ((s = w.think(run.cmd)) == Walker::State::Walking && engine.time < limit) {
				run.frame();
				if (!changed().empty()) return engine.world.name;
			}
			if (s == Walker::State::Stuck) {
				stuckCount++;
				int key = doing ? doing->edict : -1;
				if (++stuckOn[key] >= 3) {   // this one can't be reached for now
					if (doing) { done.insert(doing->edict); gaveUp.insert(doing->edict); }
					else { goalTries = 2; stuckOn[-1] = 0; }
				}
				if (w.at < w.path.size()) nav.shutAround(w.path[w.at], 64, engine.edict(1)->s.origin);
				if (verbose) {
					// What's in the way, toward the next waypoint?
					edict_t* pl = engine.edict(1);
					std::string what = "nothing (the route itself)";
					if (w.at < w.path.size()) {
						const float* wp = nav.nodes[size_t(w.path[w.at])].p;
						vec3_t a = {pl->s.origin[0], pl->s.origin[1], pl->s.origin[2] + 18}, b = {wp[0], wp[1], wp[2] + 18}, mn = {-16, -16, 0}, mx = {16, 16, 36};
						trace_t tr = engine.imports.trace(a, mn, mx, b, pl, MASK_PLAYERSOLID);
						if (tr.ent && engine.number(tr.ent) > 0) {
							std::string model = engine.configstrings[CS_MODELS + tr.ent->s.modelindex];
							what = model;
							for (auto& ent : Progress::entities())
								if (ent.count("model") && ent["model"] == model) what = ent["classname"] + " " + model + (ent.count("targetname") ? " '" + ent["targetname"] + "'" : "") + (ent.count("key") ? " needs " + ent["key"] : "");
						} else if (tr.fraction < 1) what = "a wall";
					}
					printf("     stuck at %.0f %.0f %.0f: %s\n", pl->s.origin[0], pl->s.origin[1], pl->s.origin[2], what.c_str());
				}
				continue;
			}
			if (s != Walker::State::Arrived) break;   // out of time
			// Arrived: act on it.
			vec3_t at;
			if (doing) { const edict_t* e = engine.edict(doing->edict); for (int k = 0; k < 3; k++) at[k] = (e->absmin[k] + e->absmax[k]) * 0.5f; }
			else VectorCopy(x.center, at);
			if (doing && doing->kind == Interest::Terminal) {
				Interest in = *doing;
				if (!useTerminal(in, at, from)) return changed();
			} else if (doing && doing->kind == Interest::Shoot) {
				for (int f = 0; f < 40; f++) {   // 4 s of fire, tapping the trigger
					idle();
					look(at);
					if (f % 2 == 0) run.cmd.buttons |= BUTTON_ATTACK;
					run.frame();
					if (!changed().empty()) return engine.world.name;
					if (!engine.edict(doing->edict)->inuse) break;   // gone: it broke
				}
			} else {
				for (int f = 0; f < 15; f++) {   // face it, step in, press use
					idle();
					look(at);
					run.cmd.forwardmove = f < 6 ? 150 : 0;
					if (f % 4 < 2) run.cmd.buttons |= BUTTON_USE;
					run.frame();
					if (!changed().empty()) return engine.world.name;
				}
			}
			if (doing) {
				done.insert(doing->edict);
				visited++;
				// A new item (a key) may open what was shut: what we gave up on gets another go.
				if (doing->kind == Interest::Item && !gaveUp.empty() && retries < 8) {
					for (int e : gaveUp) done.erase(e);
					gaveUp.clear();
					stuckOn.clear();
					goalTries = 0;
					retries++;
				}
			}
			else {   // at the exit and nothing happened (a lift that needs something first): wait a while
				for (int f = 0; f < 80; f++) { idle(); if (f % 6 < 2) run.cmd.buttons |= BUTTON_USE; run.frame(); if (!changed().empty()) return engine.world.name; }
				goalTries++;
			}
			// Something may have opened (a door, a lid): the walkable map is grown
			// again from here, shut places get another chance, new things may have appeared.
			nav.shut.clear();
			nav.build(engine.edict(1)->s.origin, 200000, lifts());
			if (nav.nodes.size() * 4 < firstSize) nav.build(startAt, 200000, lifts());   // grown from a bad spot (in water, mid-air)
			goal = Progress::goalNode(nav, x.center, x.absmin, x.absmax);
			todo = interests(nav);
			if (verbose) { const float* o = engine.edict(1)->s.origin; printf("     regrown from %.0f %.0f %.0f: %zu places, %zu things\n", o[0], o[1], o[2], nav.nodes.size(), todo.size()); }
			if (doing && goalTries >= 2) goalTries = 1;   // after trying something, the exit gets one more go
		}
		idle();
		if (verbose)
			for (auto& in : todo)
				if (!done.count(in.edict) || gaveUp.count(in.edict)) {
					const edict_t* e = engine.edict(in.edict);
					printf("     %s: %s at %.0f %.0f %.0f\n", gaveUp.count(in.edict) ? "gave up on" : "not reached", in.name.c_str(), (e->absmin[0] + e->absmax[0]) / 2, (e->absmin[1] + e->absmax[1]) / 2, (e->absmin[2] + e->absmax[2]) / 2);
				}
		vec3_t d;
		VectorSubtract(x.center, engine.edict(1)->s.origin, d);
		char buf[220];
		snprintf(buf, sizeof buf, "%s; %.0f units from the exit; tried %d of %zu things, %d terminal choices; stuck %d times; %d rounds, %.0f s",
		         why.empty() ? (iterations >= 3000 ? "gave up after 3000 rounds" : "out of time") : why.c_str(), VectorLength(d), visited, todo.size(),
		         terminalChoices, stuckCount, iterations, seconds - (limit - engine.time));
		why = buf;
		return "";
	}
};

// Every exit of one map, played toward from a fresh start; returns how many it reached.
inline int walkTest(Progress& run, const std::string& map, float seconds = 14400) {   // game time: four hours play in seconds
	int reached = 0;
	engine.newGame(map);
	if (!run.waitControl(240)) { printf("FAIL %s: player never got control\n", map.c_str()); return 0; }
	auto list = run.exits();
	printf("== %s: %zu exit(s)\n", engine.world.name.c_str(), list.size());
	for (size_t i = 0; i < list.size(); i++) {
		if (i > 0) { engine.newGame(map); run.waitControl(240); }
		if (!list[i].placed) { printf("     exit %zu -> %s\n", i + 1, Progress::describe(list[i]).c_str()); continue; }
		Player player(run);
		std::string why;
		float t0 = engine.time;
		std::string to = player.playTo(list[i], seconds, why);
		if (!to.empty()) reached++;
		printf("%s exit %zu -> %s: %s\n", to.empty() ? "     " : "WALK", i + 1, Progress::describe(list[i]).c_str(),
		       to.empty() ? why.c_str() : ("reached it in " + std::to_string(int(engine.time - t0)) + " s, arrived in " + to).c_str());
	}
	return reached;
}

} // namespace sinengine
