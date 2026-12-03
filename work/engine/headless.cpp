// Headless test runner: loads a map through the real game entry points and
// reports which engine services the game used and which are still missing.
//   sin_headless <assets dir> <game library> <map> [frames]
//   sin_headless <assets dir> --maps             lists the maps in the archives
// Ends with one "== RESULT" line (see test_maps.sh).
#include "client/gameoptions.h"
#include "engine.h"
#include <filesystem>
#include "bot.h"
#include "play.h"
#include "progress.h"
#include "models.h"
#include <map>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <csignal>
#include <execinfo.h>
#include <unistd.h>

static void crashHandler(int sig) {
	void* frames[64];
	int n = backtrace(frames, 64);
	fprintf(stderr, "== crash (signal %d), backtrace:\n", sig);
	backtrace_symbols_fd(frames, n, 2);
	_exit(128 + sig);
}

using namespace sinengine;

static sinclient::HarmlessRats harmlessRats;

int main(int argc, char** argv) {
	// SIN_HARMLESS_RATS=0|1: the Harmless Rats game option (the app's default is on).
	if (getenv("SIN_HARMLESS_RATS")) {
		harmlessRats.on = atoi(getenv("SIN_HARMLESS_RATS")) != 0;
		engine.afterFrame = [](sinengine::Engine& e) { harmlessRats.update(e); };
	}
	if (argc >= 3 && std::string(argv[2]) == "--maps") {
		engine.fs.mount(argv[1]);
		for (auto& name : engine.fs.list("maps/", ".bsp")) printf("%s\n", name.substr(5, name.size() - 9).c_str());
		return 0;
	}
	// Story order for the level select: sin_headless <assets> --levels
	if (argc >= 3 && std::string(argv[2]) == "--levels") {
		engine.fs.mount(argv[1]);
		for (auto& l : engine.storyLevels("intro_start")) printf("%-16s %s\n", l.map.c_str(), l.title.c_str());
		return 0;
	}
	// Progression: sin_headless <assets> <lib> --exittest <map> | --campaign [start]
	if (argc >= 4 && (std::string(argv[3]) == "--exittest" || std::string(argv[3]) == "--campaign" || std::string(argv[3]) == "--walktest")) {
		setvbuf(stdout, nullptr, _IONBF, 0);
		engine.fs.mount(argv[1]);
		if (!getenv("SIN_SAVE_DIR")) { char t[] = "/tmp/sin-progress-XXXXXX"; if (mkdtemp(t)) engine.saveDir = std::string(t) + "/save"; }
		engine.loadGame(argv[2]);
		Progress p;
		try {
			if (std::string(argv[3]) == "--campaign") return p.campaign(argc > 4 ? argv[4] : "intro_start");
			if (std::string(argv[3]) == "--walktest" && argc > 4) { int n = walkTest(p, argv[4]); printf("== walktest %s: %d exit(s) reached on foot\n", argv[4], n); return 0; }
			if (argc < 5) { fprintf(stderr, "--exittest needs a map\n"); return 2; }
			int failures = p.exitTest(argv[4]);
			printf("== exittest %s: %d failure(s)\n", argv[4], failures);
			return failures ? 1 : 0;
		} catch (const std::exception& e) { printf("FAIL exception: %s\n", e.what()); return 1; }
	}
	// New-game restarts: sin_headless <assets> <lib> --restarttest
	if (argc >= 4 && std::string(argv[3]) == "--restarttest") {
		setvbuf(stdout, nullptr, _IONBF, 0);
		engine.fs.mount(argv[1]);
		{ char t[] = "/tmp/sin-restart-XXXXXX"; if (mkdtemp(t)) engine.saveDir = std::string(t) + "/save"; }
		engine.loadGame(argv[2]);
		usercmd_t cmd{};
		cmd.msec = 100;
		int failures = 0;
		for (const char* map : {"bank", "abandon", "csite", "bank"}) {
			try {
				engine.restartGame(map);
				for (int f = 0; f < 100; f++) engine.runFrame(cmd);
				int owned = 0;
				for (int i = 2; i < engine.game->num_edicts; i++) owned += engine.edict(i)->inuse && engine.edict(i)->s.parent == 1;
				printf("PASS %s after restart: health %d, edicts %d, weapons on player %d, skill %s\n", map, engine.playerHealth(),
				       engine.game->num_edicts, owned, engine.cvars.count("skill") ? engine.cvars["skill"]->string : "?");
			} catch (const std::exception& e) { printf("FAIL %s: %s\n", map, e.what()); failures++; }
		}
		return failures;
	}
	// Loading saves: sin_headless <assets> <lib> --loadtest <slot>... loads each slot
	// from SIN_SAVE_DIR (use a copy: loading rewrites its "current" folder) and
	// runs 30 s of game time.
	if (argc >= 5 && std::string(argv[3]) == "--loadtest") {
		setvbuf(stdout, nullptr, _IONBF, 0);
		engine.fs.mount(argv[1]);
		engine.loadGame(argv[2]);
		int failures = 0;
		for (int a = 4; a < argc; a++) {
			std::string error;
			if (!engine.loadSlot(argv[a], error)) { printf("FAIL load %s: %s\n", argv[a], error.c_str()); failures++; continue; }
			usercmd_t cmd{};
			cmd.msec = 100;
			for (int f = 0; f < 300; f++) engine.runFrame(cmd);
			printf("PASS %s: %s, 30 s run, health %d\n", argv[a], engine.world.name.c_str(), engine.playerHealth());
		}
		return failures;
	}
	// Vehicle speed check: sin_headless <assets> <lib> --drivetest <map> <model text> [thinks per game frame...]
	// Puts the player in the first vehicle whose model name contains the text, holds
	// forward (run speed) for 1.5 s and prints the vehicle's speed every 0.1 s, once for
	// each number of ClientThinks per 0.1 s game frame (1 = 10 fps, 12 = 120 fps).
	if (argc >= 6 && std::string(argv[3]) == "--drivetest") {
		setvbuf(stdout, nullptr, _IONBF, 0);
		std::vector<int> rates;
		for (int a = 6; a < argc; a++) rates.push_back(std::max(1, atoi(argv[a])));
		if (rates.empty()) rates = {1, 12};
		engine.fs.mount(argv[1]);
		engine.loadGame(argv[2]);
		for (int rate : rates) {
			engine.newGame(argv[4]);
			usercmd_t cmd{};
			cmd.msec = 100;
			for (int f = 0, held = 0; f < 1800 && held < 10; f++) {
				engine.runFrame(cmd);
				auto* c = engine.edict(1)->client;
				held = c && c->ps.pmove.pm_type != PM_FREEZE && c->ps.pmove.pm_type != PM_LOCKVIEW ? held + 1 : 0;
			}
			int vehicle = 0;
			for (int i = 2; i < engine.game->num_edicts && !vehicle; i++) {
				edict_t* x = engine.edict(i);
				if (x->inuse && x->s.modelindex && engine.configstrings[CS_MODELS + x->s.modelindex].find(argv[5]) != std::string::npos) vehicle = i;
			}
			if (!vehicle) { printf("FAIL no entity with model %s\n", argv[5]); return 1; }
			// Stand beside it (on its left, 80 units out), face it and press use, as a player would.
			edict_t* v = engine.edict(vehicle);
			float yaw = v->s.angles[YAW] * float(M_PI / 180);
			float spot[3] = {v->s.origin[0] - std::sin(yaw) * 80, v->s.origin[1] + std::cos(yaw) * 80, v->s.origin[2] + 8};
			engine.movePlayer(spot);
			for (int f = 0; f < 5; f++) engine.runFrame(cmd);
			const float* p = engine.edict(1)->s.origin;
			float look = std::atan2(v->s.origin[1] - p[1], v->s.origin[0] - p[0]) * float(180 / M_PI);
			auto* cl = engine.edict(1)->client;
			cmd.angles[YAW] = short(ANGLE2SHORT(look) - cl->ps.pmove.delta_angles[YAW]);
			cmd.angles[PITCH] = short(ANGLE2SHORT(20.f) - cl->ps.pmove.delta_angles[PITCH]);
			for (int f = 0; f < 3; f++) engine.runFrame(cmd);
			cmd.buttons = BUTTON_USE;
			engine.runFrame(cmd);
			cmd.buttons = 0;
			for (int f = 0; f < 10; f++) engine.runFrame(cmd);
			cmd.forwardmove = 400;
			cmd.msec = byte(100 / rate);
			float last[3] = {v->s.origin[0], v->s.origin[1], v->s.origin[2]};
			printf("%d thinks per game frame (%d fps), vehicle %d, player type %d:", rate, rate * 10, vehicle, engine.edict(1)->client->ps.pmove.pm_type);
			for (int f = 1; f <= 15; f++) {
				for (int k = 0; k < rate; k++) engine.clientThink(cmd);
				engine.serverFrame();
				float dx = v->s.origin[0] - last[0], dy = v->s.origin[1] - last[1];
				printf(" %.0f", std::sqrt(dx * dx + dy * dy) * 10);
				memcpy(last, v->s.origin, sizeof last);
			}
			printf(" units/s\n");
		}
		return 0;
	}
	// Save/load and level-revisit check: sin_headless <assets> <lib> --savetest <map> [other map]
	if (argc >= 5 && std::string(argv[3]) == "--savetest") {
		setvbuf(stdout, nullptr, _IONBF, 0);
		std::string map = argv[4], other = argc > 5 ? argv[5] : "abandon";
		int failures = 0;
		auto check = [&](bool ok, const char* what) { printf("%s %s\n", ok ? "PASS" : "FAIL", what); failures += !ok; };
		try {
			engine.fs.mount(argv[1]);
			if (!getenv("SIN_SAVE_DIR")) { char t[] = "/tmp/sin-savetest-XXXXXX"; if (mkdtemp(t)) engine.saveDir = std::string(t) + "/save"; }
			engine.loadGame(argv[2]);
			engine.newGame(map);
			usercmd_t cmd{};
			cmd.msec = 100;
			auto run = [&](int frames) { for (int f = 0; f < frames; f++) engine.runFrame(cmd); };
			auto control = [&]() { auto* c = engine.edict(1)->client; return c && c->ps.pmove.pm_type != PM_FREEZE && c->ps.pmove.pm_type != PM_LOCKVIEW; };
			// Wait until scripts hand over control for a full second (a map's first
			// frame briefly leaves the player free before its opening cutscene).
			for (int f = 0, held = 0; f < 1800 && held < 10; f++) { run(1); held = control() ? held + 1 : 0; }
			cmd.forwardmove = 200;
			run(20);
			cmd.forwardmove = 0;
			run(2);
			// Snapshot: player and every monster's position.
			auto snapshot = [&]() {
				std::map<int, std::array<float, 3>> snap;
				for (int i = 1; i < engine.game->num_edicts; i++) {
					edict_t* x = engine.edict(i);
					if (x->inuse && (i == 1 || (x->svflags & SVF_MONSTER))) snap[i] = {x->s.origin[0], x->s.origin[1], x->s.origin[2]};
				}
				return snap;
			};
			auto distance = [](const std::array<float, 3>& a, const std::array<float, 3>& b) {
				return std::sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2])); };
			auto saved = snapshot();
			int savedHealth = engine.playerHealth();
			bool savedControl = control();
			std::string error;
			check(engine.saveSlot("t1", error), ("save to slot t1 " + error).c_str());
			auto info = engine.saveInfo("t1");
			check(info.exists && info.map == map, ("slot t1 records map " + info.map + " (" + info.title + ", " + info.when + ")").c_str());
			cmd.sidemove = 200;
			run(30);
			cmd.sidemove = 0;
			auto moved = snapshot();
			printf("     player moved %.0f units after saving\n", distance(moved[1], saved[1]));
			// SIN_HARMLESS_RATS_LOAD=0|1: switch Harmless Rats between saving and loading.
			if (getenv("SIN_HARMLESS_RATS_LOAD")) harmlessRats.on = atoi(getenv("SIN_HARMLESS_RATS_LOAD")) != 0;
			check(engine.loadSlot("t1", error), ("load slot t1 " + error).c_str());
			auto loaded = snapshot();
			printf("     player %.1f units from the saved spot, health %d (saved %d)\n", distance(loaded[1], saved[1]), engine.playerHealth(), savedHealth);
			check(distance(loaded[1], saved[1]) < 1, "player back at the saved position");
			check(engine.playerHealth() == savedHealth, "player health restored");
			int same = 0, total = 0;
			for (auto& [i, p] : saved) if (i != 1) { total++; same += loaded.count(i) && distance(loaded[i], p) < 1; }
			printf("     %d of %d monsters at their saved positions\n", same, total);
			check(same == total, "monsters restored");
			run(5);
			// A scripted sequence running at save time (the walk can trigger one)
			// should still be running after loading.
			check(control() == savedControl, savedControl ? "player has control after loading" : "scripted sequence still running after loading");
			// Revisit: leave for another level and come back.
			cmd.forwardmove = 200;
			run(10);
			cmd.forwardmove = 0;
			auto leaving = snapshot();
			bool leftWithControl = control();
			engine.changeMap(other);
			run(10);
			check(engine.world.name == other, ("arrived in " + other).c_str());
			check(engine.saveInfo("autosave").exists, "autosave written on level change");
			engine.changeMap(map);
			auto back = snapshot();
			int kept = 0, monsters = 0;
			for (auto& [i, p] : leaving) if (i != 1) { monsters++; kept += back.count(i) != 0; }
			printf("     %d of %d monsters still there after returning\n", kept, monsters);
			// Returning runs the level ten seconds to settle, so its AI and scripts
			// may remove a few; a respawned level would show none of the old ones.
			check(engine.world.name == map && kept * 5 >= monsters * 4, ("returned to " + map + " with its monsters").c_str());
			check(engine.edict(1)->inuse && engine.playerHealth() > 0, "player spawned on return");
			run(10);
			if (leftWithControl) check(control(), "player has control after returning");
			else printf("     (left during a scripted sequence; control on return not checked)\n");
		} catch (const std::exception& e) { printf("FAIL exception: %s\n", e.what()); failures++; }
		printf("== savetest %s: %d failure(s)\n", failures ? "FAILED" : "passed", failures);
		return failures ? 1 : 0;
	}
	if (argc < 4) { fprintf(stderr, "usage: %s <assets dir> <game library> <map> [frames]\n", argv[0]); return 2; }
	if (std::string(argv[3]) == "--model" && argc > 4) {
		// Inspect a model definition: sin_headless <assets> <lib> --model models/x.def
		engine.fs.mount(argv[1]);
		SinModel m;
		std::string error;
		if (!m.load(engine.fs, argv[4], error)) { printf("load failed: %s\n", error.c_str()); return 1; }
		printf("path %s scale %.2f vertices %d groups %zu skins %zu anims %zu bones %zu init cmds %zu\n", m.path.c_str(), m.scale,
		       m.vertexCount, m.groups.size(), m.skins.size(), m.animations.size(), m.bones.size(), m.serverInit.commands.size());
		for (auto& g : m.groups) printf("  group id %d '%s' flags %x damage %.1f tris %zu\n", g.id, g.name.c_str(), g.flags, g.damage, g.triangles.size());
		for (auto& [n, b] : m.bones) {
			printf("  bone %s group %d orientation %.0f %.0f %.0f", n.c_str(), b.group, b.orientation[0], b.orientation[1], b.orientation[2]);
			if (!m.animations.empty() && !m.animations[0].frames.empty() && b.group >= 0 && b.group < int(m.groups.size()) &&
			    b.triangle < int(m.groups[size_t(b.group)].triangles.size()))
				for (int k = 0; k < 3; k++) {
					const Vec3& p = m.animations[0].frames[0].positions[m.groups[size_t(b.group)].triangles[size_t(b.triangle)][k]];
					printf("  v%d %.1f %.1f %.1f", k, p.x, p.y, p.z);
				}
			printf("\n");
			// SIN_BONE_ANIM=<anim>: the bone's place and forward/left/up in every frame of that animation.
			if (const char* want = getenv("SIN_BONE_ANIM"))
				for (size_t a = 0; a < m.animations.size(); a++) {
					if (m.animations[a].name != want) continue;
					for (int f = 0; f < int(m.animations[a].frames.size()); f++) {
						vec3_t trans[3], pos;
						if (!m.boneTransform(b.group, b.triangle, b.orientation, int(a), f, 1, trans, pos)) continue;
						printf("    %s %2d at %6.1f %6.1f %6.1f  fwd %5.2f %5.2f %5.2f  left %5.2f %5.2f %5.2f  up %5.2f %5.2f %5.2f\n", want, f,
						       pos[0], pos[1], pos[2], trans[0][0], trans[0][1], trans[0][2], trans[1][0], trans[1][1], trans[1][2],
						       trans[2][0], trans[2][1], trans[2][2]);
					}
				}
		}
		if (!m.animations.empty() && !m.animations[0].frames.empty()) {
			vec3_t mins, maxs;
			m.bounds(1, mins, maxs);
			printf("  bounds (unscaled) %.1f %.1f %.1f .. %.1f %.1f %.1f\n", mins[0], mins[1], mins[2], maxs[0], maxs[1], maxs[2]);
		}
		// Winding: how many triangles' (v1-v0)x(v2-v0) points away from the model's middle (first frame).
		if (!m.animations.empty() && !m.animations[0].frames.empty()) {
			const auto& pos = m.animations[0].frames[0].positions;
			double c[3] = {0, 0, 0};
			for (const Vec3& p : pos) { c[0] += p.x; c[1] += p.y; c[2] += p.z; }
			for (double& k : c) k /= std::max<size_t>(1, pos.size());
			int out = 0, total = 0;
			for (auto& g : m.groups)
				for (auto& t : g.triangles) {
					const Vec3 &a = pos[size_t(t[0])], &b = pos[size_t(t[1])], &d = pos[size_t(t[2])];
					double e1[3] = {b.x - a.x, b.y - a.y, b.z - a.z}, e2[3] = {d.x - a.x, d.y - a.y, d.z - a.z};
					double n[3] = {e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0]};
					double mid[3] = {(a.x + b.x + d.x) / 3 - c[0], (a.y + b.y + d.y) / 3 - c[1], (a.z + b.z + d.z) / 3 - c[2]};
					out += n[0] * mid[0] + n[1] * mid[1] + n[2] * mid[2] > 0;
					total++;
				}
			printf("  winding: (v1-v0)x(v2-v0) points outward on %d of %d triangles\n", out, total);
		}
		for (auto& a : m.animations) {
			printf("  anim %-12s frames %3zu dur %.2f server cmds:", a.name.c_str(), a.frames.size(), a.duration);
			for (auto& [f, l] : a.serverCommands) for (auto& c : l->commands) printf(" [%d:%s]", f, c[0].c_str());
			printf("\n");
		}
		return 0;
	}
	int frames = argc > 4 ? atoi(argv[4]) : 50;
	int fightSeconds = argc > 5 ? atoi(argv[5]) : 0; // optional: let the bot fight for this long afterwards
	int status = 0;
	std::string stage = "start";   // how far the run got, for the RESULT line
	float walked = -1;            // furthest horizontal distance reached by the walk test
	float controlAt = -1;         // game time when the player first had control
	int spawnedCount = 0;
	signal(SIGABRT, crashHandler);
	signal(SIGSEGV, crashHandler);
	try {
		engine.fs.mount(argv[1]);
		// Each run gets its own save folder (test_maps.sh runs maps in parallel).
		if (!getenv("SIN_SAVE_DIR")) {
			char tmpl[] = "/tmp/sin-headless-XXXXXX";
			if (mkdtemp(tmpl)) engine.saveDir = std::string(tmpl) + "/save";
		}
		engine.loadGame(argv[2]);
		// SIN_SET="name=value,name=value" sets game cvars (e.g. sv_showdamage=1, skill=2).
		if (const char* set = getenv("SIN_SET")) {
			std::string all = set;
			for (size_t p = 0; p < all.size();) {
				size_t comma = all.find(',', p);
				std::string kv = all.substr(p, comma == std::string::npos ? std::string::npos : comma - p);
				size_t eq = kv.find('=');
				if (eq != std::string::npos) engine.imports.cvar_set(kv.substr(0, eq).c_str(), kv.substr(eq + 1).c_str());
				if (comma == std::string::npos) break;
				p = comma + 1;
			}
		}
		stage = "spawn";
		{ std::error_code ec; std::filesystem::remove_all(engine.slotDir("current"), ec); }
		engine.spawnMap(argv[3], "");
		int spawned = 0;
		for (int i = 0; i < engine.game->num_edicts; i++) spawned += engine.edict(i)->inuse;
		spawnedCount = spawned;
		printf("== SpawnEntities: %d edicts in use (num_edicts %d)\n", spawned, engine.game->num_edicts);
		stage = "connect";
		engine.connectPlayer();
		printf("== player connected\n");
		stage = "run";
		usercmd_t cmd{};
		cmd.msec = 100;
		edict_t* player = engine.edict(1);
		auto report = [&](const char* label) {
			vec3_t down;
			VectorCopy(player->s.origin, down);
			down[2] -= 1024;
			vec3_t zero = {0, 0, 0};
			trace_t t = engine.imports.trace(player->s.origin, zero, zero, down, player, MASK_PLAYERSOLID);
			printf("== %s (t=%.1fs): player at %.1f %.1f %.1f, floor %.1f below, health %d, pm_type %d\n", label, engine.time,
			       player->s.origin[0], player->s.origin[1], player->s.origin[2],
			       player->s.origin[2] - t.endpos[2], engine.playerHealth(),
			       player->client ? int(player->client->ps.pmove.pm_type) : -1);
		};
		for (int f = 0; f < frames; f++) engine.runFrame(cmd);
		report("idle");
		// SIN_COMMAND runs a console command after the idle phase (e.g. "gamemap abandon").
		if (const char* command = getenv("SIN_COMMAND")) {
			engine.addCommand(std::string(command) + "\n");
			engine.runFrame(cmd);
			engine.runFrame(cmd);
			report("after command");
			printf("== now on %s, armor %d, weapon edicts:", engine.world.name.c_str(), player->client->ps.stats[STAT_ARMOR_BODY]);
			for (int i = 2; i < engine.game->num_edicts; i++)
				if (engine.edict(i)->inuse && engine.edict(i)->s.parent == 1) printf(" %s", engine.configstrings[CS_MODELS + engine.edict(i)->s.modelindex].c_str());
			printf("\n");
		}
		// SIN_WAIT_CONTROL=<seconds>: keep running while a scripted sequence holds
		// the player (cutscenes, intro maps), following any level changes.
		auto hasControl = [&]() {
			player = engine.edict(1);
			if (!player->client) return false;
			int t = player->client->ps.pmove.pm_type;
			return t != PM_FREEZE && t != PM_LOCKVIEW && t != PM_DEAD && t != PM_GIB;
		};
		float waitLimit = engine.time + (getenv("SIN_WAIT_CONTROL") ? float(atof(getenv("SIN_WAIT_CONTROL"))) : 0.f);
		// Control must last a full second: a level change briefly leaves the
		// player free for a frame before the new map's opening script freezes it.
		int heldFrames = 0;
		while (heldFrames < 10 && engine.time < waitLimit) {
			engine.runFrame(cmd);
			heldFrames = hasControl() ? heldFrames + 1 : 0;
		}
		if (heldFrames < 10) { report("no control"); stage = "cutscene"; throw std::runtime_error("player never got control"); }
		controlAt = engine.time;
		report("control");
		// Walk 3 s in each of four directions, twice; record the furthest point
		// reached, so a wall in one direction (or a lift ride that starts the
		// level) doesn't fail a player who can walk.
		stage = "walk";
		vec3_t walkStart;
		VectorCopy(player->s.origin, walkStart);
		walked = 0;
		for (int dir = 0; dir < 8; dir++) {
			cmd.forwardmove = dir % 4 == 0 ? 200 : dir % 4 == 2 ? -200 : 0;
			cmd.sidemove = dir % 4 == 1 ? 200 : dir % 4 == 3 ? -200 : 0;
			for (int f = 0; f < 30; f++) {
				engine.runFrame(cmd);
				player = engine.edict(1);
				float dx = player->s.origin[0] - walkStart[0], dy = player->s.origin[1] - walkStart[1];
				walked = std::fmax(walked, std::sqrt(dx * dx + dy * dy));
			}
		}
		cmd.forwardmove = cmd.sidemove = 0;
		report("walked");
		stage = "done";
		if (fightSeconds > 0) {
			Bot bot;
			bot.targetFilter = argc > 6 ? argv[6] : "";
			if (argc > 7) { printf("== client command: %s\n", argv[7]); engine.clientCommand(argv[7]); }
			printf("== bot: %d living monsters\n", bot.livingMonsters());
			{
				std::map<std::string, int> kinds;
				for (int i = 2; i < engine.game->num_edicts; i++)
					if (Bot::isMonster(engine.edict(i))) kinds[engine.configstrings[CS_MODELS + engine.edict(i)->s.modelindex]]++;
				for (auto& [k, n] : kinds) printf("   monster model x%d: %s\n", n, k.c_str());
				auto& st = player->client->ps.stats;
				printf("   player stats:");
				for (int i = 0; i < 16; i++) printf(" %d", st[i]);
				printf("\n   player gun: model %d anim %d\n", player->s.gunmodelindex, player->s.gunanim);
				for (int i = 2; i < engine.game->num_edicts; i++) {
					edict_t* e = engine.edict(i);
					if (e->inuse && (e->owner == player || e->s.parent == 1))
						printf("   player-owned edict %d: model %s parent %d svflags %x\n", i,
						       engine.configstrings[CS_MODELS + e->s.modelindex].c_str(), e->s.parent, e->svflags);
				}
			}
			for (int f = 0; f < fightSeconds * 10; f++) {
				int target = bot.think(cmd);
				engine.runFrame(cmd);
				if (f % 50 == 49)
					printf("== bot t=%.0fs: health %d armor %d/%d/%d, monsters alive %d, shots %d, target %d at %.0f %.0f %.0f\n", engine.time,
					       engine.playerHealth(), engine.edict(1)->client->ps.stats[STAT_ARMOR_HEAD],
					       engine.edict(1)->client->ps.stats[STAT_ARMOR_BODY], engine.edict(1)->client->ps.stats[STAT_ARMOR_LEGS], bot.livingMonsters(), bot.shotsFired, target,
					       target ? engine.edict(target)->s.origin[0] : 0.f, target ? engine.edict(target)->s.origin[1] : 0.f,
					       target ? engine.edict(target)->s.origin[2] : 0.f);
				if (engine.playerHealth() <= 0) { printf("== bot: player died at t=%.1fs\n", engine.time); break; }
			}
		}
	} catch (const std::exception& e) {
		printf("== FAILED: %s\n", e.what());
		status = 1;
	}
	{
		int missing = 0;
		std::string names;
		for (auto& [name, n] : engine.unimplemented) { missing++; names += (names.empty() ? "" : ",") + name; }
		for (char& c : names) if (c == ' ') c = '_';
		printf("== RESULT map=%s stage=%s now_on=%s edicts=%d control_at=%.1f walked=%.0f health=%d missing=%d %s\n", argv[3], stage.c_str(),
		       engine.world.name.c_str(), spawnedCount, controlAt, walked, engine.game ? engine.playerHealth() : 0, missing, names.c_str());
	}
	std::map<int, int> svc;
	for (auto& m : engine.messages) if (!m.data.empty()) svc[m.data[0]]++;
	printf("== %zu sounds, %zu messages (by svc:", engine.sounds.size(), engine.messages.size());
	for (auto& [op, n] : svc) printf(" %d=%d", op, n);
	printf("), %zu client events\n", engine.clientEvents.size());
	std::map<std::string, int> soundNames;
	for (auto& e : engine.sounds) soundNames[engine.configstrings[CS_SOUNDS + e.soundindex]]++;
	for (auto& [n, c] : soundNames) printf("   sound x%d: %s\n", c, n.c_str());
	std::map<std::string, int> events;
	for (auto& e : engine.clientEvents) events[e]++;
	for (auto& [e, n] : events) printf("   client event x%d: %s\n", n, e.c_str());
	printf("== engine services used (calls):\n");
	for (auto& [name, n] : engine.calls)
		printf("   %-24s %8ld%s\n", name.c_str(), n, engine.unimplemented.count(name) ? "   <- not implemented yet" : "");
	return status;
}
