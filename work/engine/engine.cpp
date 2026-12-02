#include "engine.h"
#include "world.h"
#include "models.h"
#include <cstring>
#include <dlfcn.h>
#include <cctype>
#include <stdexcept>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <set>
#include <fstream>
#include "cmodel.h"

namespace sinengine {

Engine engine;

static int32_t le32(const uint8_t* p) { return int32_t(p[0] | p[1] << 8 | p[2] << 16 | uint32_t(p[3]) << 24); }
static float lef(const uint8_t* p) { int32_t i = le32(p); float f; memcpy(&f, &i, 4); return f; }

// SiN "RBSP" version 1: Quake II's lump layout plus a lightinfo lump (see bspc sinfiles.h).
enum { LUMP_ENTITIES = 0, LUMP_MODELS = 13, HEADER_LUMPS = 20 };

void World::load(const FileSystem& fs, const std::string& map) {
	Bytes b;
	if (!fs.read("maps/" + map + ".bsp", b)) throw std::runtime_error("Map not found: " + map);
	if (b.size() < 8 + 8 * HEADER_LUMPS || memcmp(b.data(), "RBSP", 4) || le32(&b[4]) != 1)
		throw std::runtime_error("Not a SiN RBSP v1 map: " + map);
	auto lump = [&](int n, size_t recordSize, int32_t& ofs, int32_t& len) {
		ofs = le32(&b[8 + 8 * n]); len = le32(&b[12 + 8 * n]);
		if (ofs < 0 || len < 0 || size_t(ofs) + len > b.size() || (recordSize && len % recordSize))
			throw std::runtime_error("Bad lump " + std::to_string(n) + " in " + map);
	};
	name = map;
	int32_t ofs, len;
	lump(LUMP_ENTITIES, 0, ofs, len);
	entityString.assign((const char*)&b[ofs], strnlen((const char*)&b[ofs], len));
	lump(LUMP_MODELS, 48, ofs, len);
	models.clear();
	for (int32_t p = ofs; p < ofs + len; p += 48) {
		BspModel m{};
		for (int i = 0; i < 3; i++) {
			m.mins[i] = lef(&b[p + 4 * i]) - 1; // spread the bounds by one unit, as Quake II's CMod_LoadSubmodels
			m.maxs[i] = lef(&b[p + 12 + 4 * i]) + 1;
			m.origin[i] = lef(&b[p + 24 + 4 * i]);
		}
		m.headnode = le32(&b[p + 36]);
		models.push_back(m);
	}
}


void Engine::loadGame(const std::string& path) {
	libraryPath = path;
	library = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
	if (!library) throw std::runtime_error(std::string("dlopen: ") + dlerror());
	auto getGameAPI = (game_export_t * (*)(game_import_t*)) dlsym(library, "GetGameAPI");
	if (!getGameAPI) throw std::runtime_error("GetGameAPI not exported");
	imports = makeImports();
	game_import_t& imports = this->imports;
	// Single-player defaults, as a listen server sets them before game Init.
	imports.cvar("maxclients", "1", CVAR_SERVERINFO | CVAR_LATCH);
	imports.cvar("deathmatch", "0", CVAR_SERVERINFO | CVAR_LATCH);
	imports.cvar("coop", "0", CVAR_SERVERINFO | CVAR_LATCH);
	imports.cvar("skill", "1", CVAR_SERVERINFO | CVAR_LATCH);
	if (saveDir.empty()) {
		const char* env = getenv("SIN_SAVE_DIR");
		const char* home = getenv("HOME");
		saveDir = env ? env : std::string(home ? home : ".") + "/Library/Application Support/SiN Recomp/save";
	}
	game = getGameAPI(&imports);
	if (!game || game->apiversion != GAME_API_VERSION) throw std::runtime_error("Game API version mismatch");
	game->Init();
}

void Engine::spawnMap(const std::string& map, const std::string& spawnpoint, bool loadgame) {
	world.load(fs, map);
	Bytes bsp;
	fs.read("maps/" + map + ".bsp", bsp);
	World_SetWorldModel(CM_LoadSinMap(bsp.data(), int(bsp.size())));
	SV_ClearWorld();
	for (auto& s : configstrings) s.clear();
	models.clear();
	configstrings[CS_NAME] = map;
	// Model index 1 is the world; inline brush models follow as "*1", "*2", ... (as Quake II's SV_SpawnServer).
	configstrings[CS_MODELS + 1] = "maps/" + map + ".bsp";
	for (size_t i = 1; i < world.models.size(); i++) configstrings[CS_MODELS + 1 + i] = "*" + std::to_string(i);
	this->imports.cvar_forceset("mapname", map.c_str());
	framenum = 0;
	time = 0;
	game->SpawnEntities(map.c_str(), world.entityString.c_str(), spawnpoint.c_str());
	levelSerial++;
	// The map's surfaces for the game's surface manager (SpawnEntities resets it),
	// so scripts can change named surface groups: scrolling, translucence.
	if (game->CreateSurfaces && CM_NumSurfaces() > 0) game->CreateSurfaces(CM_Surfaces(), CM_NumSurfaces());
	// Two settling frames, as Quake II's SV_SpawnServer runs before clients join.
	game->RunFrame();
	game->RunFrame();
	// SV_CheckForSavegame: a level visited before (or the one a save game is in)
	// comes back from save/current. When returning to it, run it for ten seconds
	// so movers settle.
	if (readLevelFile() && !loadgame)
		for (int i = 0; i < 100; i++) game->RunFrame();
}

void Engine::restartGame(const std::string& map) {
	if (game) game->Shutdown();
	game = nullptr;
	if (library) dlclose(library);
	library = nullptr;
	commandBuffer.clear();
	pendingMap.clear();
	sounds.clear();
	messages.clear();
	clientEvents.clear();
	world.name.clear();
	loadGame(libraryPath);
	newGame(map);
}

std::vector<std::string> Engine::levelExits(const World& w, const std::string& map) const {
	auto lower = [](std::string s) { for (char& c : s) c = char(tolower((unsigned char)c)); return s; };
	std::vector<std::string> exits;
	for (size_t p = w.entityString.find("\"map\""); p != std::string::npos; p = w.entityString.find("\"map\"", p + 5)) {
		size_t a = w.entityString.find('"', p + 5), b = a == std::string::npos ? a : w.entityString.find('"', a + 1);
		if (b != std::string::npos) exits.push_back(w.entityString.substr(a + 1, b - a - 1));
	}
	Bytes script;
	if (fs.read("maps/" + map + ".scr", script)) {
		std::string text(script.begin(), script.end()), prev;
		std::string token;
		for (size_t i = 0; i <= text.size(); i++) {
			char c = i < text.size() ? text[i] : ' ';
			if (isspace((unsigned char)c) || c == '"' || c == ';') {
				if (!token.empty()) {
					std::string t = lower(token);
					if (prev == "gamemap" || prev == "map") exits.push_back(token);
					prev = t;
					token.clear();
				}
			} else token += c;
		}
	}
	return exits;
}

std::vector<Engine::Level> Engine::storyLevels(const std::string& start) const {
	auto exists = [&](const std::string& m) { return fs.exists("maps/" + m + ".bsp"); };
	auto lower = [](std::string s) { for (char& c : s) c = char(tolower((unsigned char)c)); return s; };
	auto mapOf = [&](std::string t) {   // "*map$spawn" -> "map"
		t = lower(t);
		if (!t.empty() && t[0] == '*') t.erase(0, 1);
		if (t.rfind('+') != std::string::npos) t.erase(0, t.rfind('+') + 1);   // "video.avi+map"
		size_t d = t.find('$');
		if (d != std::string::npos) t.resize(d);
		return t;
	};
	std::vector<Level> out;
	std::vector<std::string> queue{lower(start)};
	std::set<std::string> seen{lower(start)};
	for (size_t q = 0; q < queue.size(); q++) {
		const std::string& map = queue[q];
		World w;
		try { w.load(fs, map); } catch (...) { continue; }
		// Title: the worldspawn "message" key (the first entity in the string).
		std::string title;
		size_t m = w.entityString.find("\"message\"");
		size_t firstEnd = w.entityString.find('}');
		if (m != std::string::npos && m < firstEnd) {
			size_t a = w.entityString.find('"', m + 9), b = a == std::string::npos ? a : w.entityString.find('"', a + 1);
			if (b != std::string::npos) title = w.entityString.substr(a + 1, b - a - 1);
		}
		if (!title.empty()) out.push_back({map, title});
		std::vector<std::string> exits = levelExits(w, map);
		for (auto& x : exits) {
			std::string next = mapOf(x);
			if (!next.empty() && exists(next) && seen.insert(next).second) queue.push_back(next);
		}
	}
	return out;
}

void Engine::newGame(const std::string& map) {
	std::error_code ec;
	std::filesystem::remove_all(slotDir("current"), ec);
	spawnMap(map, "");
	connectPlayer();
}

// The game's Player keeps health on its Entity; the engine only sees player_state_t stats.
int Engine::playerHealth() {
	edict_t* ent = edict(1);
	return ent->client ? ent->client->ps.stats[STAT_HEALTH] : 0;
}

// The player's userinfo: handedness (0 right, 1 left, 2 center) from the menu.
std::string Engine::userinfo() const { return "\\name\\Blade\\skin\\blade\\hand\\" + std::to_string(hand) + "\\fov\\90"; }

void Engine::setHand(int h) {
	if (h == hand) return;
	hand = h;
	if (game && game->num_edicts > 1 && edict(1)->inuse && edict(1)->client) game->ClientUserinfoChanged(edict(1), userinfo().c_str());
}

void Engine::connectPlayer() {
	edict_t* ent = edict(1);
	std::string info = userinfo();
	std::vector<char> userinfo(info.begin(), info.end());
	userinfo.push_back(0);
	if (!game->ClientConnect(ent, userinfo.data())) throw std::runtime_error("ClientConnect refused the player");
	game->ClientBegin(ent, false);
}

void Engine::runFrame(const usercmd_t& cmd) {
	clientThink(cmd);
	serverFrame();
}

void Engine::clientThink(const usercmd_t& cmd) {
	usercmd_t c = cmd;
	game->ClientThink(edict(1), &c);
}

void Engine::serverFrame() {
	framenum++;
	time = framenum * 0.1f;
	game->RunFrame();
	if (afterFrame) afterFrame(*this);
	// Testing: SIN_SCRIPT_AT=<game seconds>:<line>;<line>... runs those script
	// lines once at that time (an in-memory script, as movePlayer does).
	if (const char* spec = getenv("SIN_SCRIPT_AT")) {
		static bool done = false;
		const char* colon = strchr(spec, ':');
		if (!done && colon && time >= atof(spec) && edict(1)->client) {
			done = true;
			std::string text;
			for (const char* p = colon + 1; *p; p++) text += *p == ';' ? '\n' : *p;
			runScript(text);
			printf("[script at %.1f] %s\n", time, colon + 1);
		}
	}
	// Testing: SIN_WATCH_HEALTH=1 logs the player's health changes.
	if (getenv("SIN_WATCH_HEALTH") && edict(1)->client) {
		static int lastHealth = -9999;
		int h = playerHealth();
		if (h != lastHealth) {
			printf("[health] t %.1f %d -> %d", time, lastHealth, h);
			if (h < lastHealth) {   // who's close: monsters within 200 units
				const float* p = edict(1)->s.origin;
				for (int i = 2; i < game->num_edicts; i++) {
					const edict_t* e = edict(i);
					if (!e->inuse || !(e->svflags & SVF_MONSTER) || !e->s.modelindex) continue;
					float d = std::sqrt((e->s.origin[0] - p[0]) * (e->s.origin[0] - p[0]) + (e->s.origin[1] - p[1]) * (e->s.origin[1] - p[1]) + (e->s.origin[2] - p[2]) * (e->s.origin[2] - p[2]));
					if (d < 200) printf(" | %d %s %.0f", i, configstrings[CS_MODELS + e->s.modelindex].c_str(), d);
				}
			}
			printf("\n");
			lastHealth = h;
		}
	}
	// Testing: SIN_WATCH_MODEL=<text> logs entities whose model name contains it when their animation, flags or position change.
	if (const char* watch = getenv("SIN_WATCH_MODEL")) {
		static std::map<int, int> last;
		for (int i = 1; i < game->num_edicts; i++) {
			const edict_t* e = edict(i);
			if (!e->inuse || !e->s.modelindex) continue;
			const std::string& name = configstrings[CS_MODELS + e->s.modelindex];
			if (name.find(watch) == std::string::npos) continue;
			auto it = last.find(i);
			// Logged again when the animation, flags or (to 8 units) position change.
			int key = e->s.anim ^ (e->svflags << 8) ^ (e->s.renderfx << 16) ^ (int(e->s.origin[0]) / 8 * 31 + int(e->s.origin[1]) / 8 * 17 + int(e->s.origin[2]) / 8);
			if (it != last.end() && it->second == key) continue;
			last[i] = key;
			SinModel* m = models.get(e->s.modelindex);
			const char* anim = m && e->s.anim >= 0 && e->s.anim < int(m->animations.size()) ? m->animations[size_t(e->s.anim)].name.c_str() : "?";
			printf("[watch] t %.1f ent %d %s anim %s at %.0f %.0f %.0f svflags 0x%x renderfx 0x%x scale %.2f frame %d\n", time, i, name.c_str(), anim, e->s.origin[0], e->s.origin[1], e->s.origin[2],
				e->svflags, e->s.renderfx, e->s.scale, e->s.frame);
		}
	}
	executeCommands();
	if (!pendingMap.empty()) {
		std::string target;
		target.swap(pendingMap);
		changeMap(target);
	}
}

// Quake II's Cmd_TokenizeString: whitespace-separated tokens, "quoted strings", // comments.
void Engine::tokenize(const std::string& line) {
	args.clear();
	argsLine.clear();
	size_t i = 0;
	while (i < line.size()) {
		while (i < line.size() && (unsigned char)line[i] <= ' ') i++;
		if (i >= line.size() || (line[i] == '/' && i + 1 < line.size() && line[i + 1] == '/')) break;
		if (args.size() == 1) argsLine = line.substr(i);
		std::string t;
		if (line[i] == '"') {
			i++;
			while (i < line.size() && line[i] != '"') t += line[i++];
			if (i < line.size()) i++;
		} else {
			while (i < line.size() && (unsigned char)line[i] > ' ') t += line[i++];
		}
		args.push_back(t);
	}
	while (!argsLine.empty() && (unsigned char)argsLine.back() <= ' ') argsLine.pop_back();
}

// Runs buffered console commands. Commands are separated by newlines or ';' outside quotes.
void Engine::executeCommands() {
	for (int guard = 0; !commandBuffer.empty() && guard < 1000; guard++) {
		size_t end = 0;
		bool quoted = false;
		for (; end < commandBuffer.size(); end++) {
			char c = commandBuffer[end];
			if (c == '"') quoted = !quoted;
			if ((!quoted && c == ';') || c == '\n') break;
		}
		std::string line = commandBuffer.substr(0, end);
		commandBuffer.erase(0, end < commandBuffer.size() ? end + 1 : end);
		tokenize(line);
		if (args.empty()) continue;
		std::string cmd = args[0];
		for (char& ch : cmd) ch = char(tolower((unsigned char)ch));
		if (cmd == "gamemap" || cmd == "map") {
			if (args.size() > 1) pendingMap = args[1];
		} else if (cmd == "sv" && game) {
			args.erase(args.begin());
			game->ServerCommand();
		} else if (cvars.count(args[0])) {
			if (args.size() > 1) imports.cvar_set(args[0].c_str(), args[1].c_str());
		} else if (cmd == "set" && args.size() > 2) {
			imports.cvar_set(args[1].c_str(), args[2].c_str());
		} else {
			// Menus, fades, stopsound, cinematics and the like belong to the client.
			clientEvents.push_back(line);
		}
	}
	args.clear();
	argsLine.clear();
}

void Engine::runScript(const std::string& lines) {
	clientCommand("testthread " + FileSystem::generatedScript(lines) + " run");
}

void Engine::movePlayer(const float pos[3]) {
	char line[96];
	snprintf(line, sizeof line, "*1 origin \"%.0f %.0f %.0f\"", pos[0], pos[1], pos[2]);
	runScript(line);
}

void Engine::clientCommand(const std::string& line) {
	tokenize(line);
	if (!args.empty()) game->ClientCommand(edict(1));
	args.clear();
	argsLine.clear();
}

// Level change (Quake II's SV_GameMap, single player): "*map" starts a new unit,
// "map$spawnpoint" picks the arrival point. The game keeps the player's persistent
// data across SpawnEntities itself (G_SaveClientData on exit).
// TODO: WriteLevel/ReadLevel so revisited levels keep their state.
void Engine::changeMap(const std::string& target) {
	std::string name = target, spawnpoint;
	if (!name.empty() && name[0] == '*') name.erase(0, 1);
	// "video.avi+map" (Quake II: play a cinematic, then load the map): the map
	// loads now and the client plays the video over it, the game paused.
	size_t plus = name.rfind('+');
	if (plus != std::string::npos) { pendingMovie = name.substr(0, plus); name.erase(0, plus + 1); }
	size_t dollar = name.find('$');
	if (dollar != std::string::npos) { spawnpoint = name.substr(dollar + 1); name = name.substr(0, dollar); }
	printf("== level change: %s%s%s\n", name.c_str(), spawnpoint.empty() ? "" : " at ", spawnpoint.c_str());
	// SV_GameMap: "*map" starts a new unit (forget visited levels); otherwise
	// keep the level being left so it can be revisited.
	std::error_code ec;
	if (!target.empty() && target[0] == '*') std::filesystem::remove_all(slotDir("current"), ec);
	else if (!world.name.empty()) writeLevelFile(true);
	spawnMap(name, spawnpoint);
	game->ClientBegin(edict(1), false);
	// Autosave on arrival, as Quake II copies save/current to save0.
	try { writeServerFile(true); copySlot("current", "autosave"); }
	catch (const std::exception& e) { printf("autosave failed: %s\n", e.what()); }
}

} // namespace sinengine

namespace sinengine {

// ---------------------------------------------------------------- save files
static void writeString(FILE* f, const std::string& s) {
	uint32_t n = uint32_t(s.size());
	fwrite(&n, 4, 1, f);
	fwrite(s.data(), 1, n, f);
}
static bool readString(FILE* f, std::string& s) {
	uint32_t n;
	if (fread(&n, 4, 1, f) != 1 || n > (1u << 20)) return false;
	s.resize(n);
	return fread(s.data(), 1, n, f) == n;
}

// <map>.sv2 (configstrings + area portals) and <map>.sav (the game's level).
// With autosave (leaving a level) the game drops the player first, so they
// spawn at the arrival point when they come back.
void Engine::writeLevelFile(bool autosave) {
	std::string dir = slotDir("current");
	std::filesystem::create_directories(dir);
	std::string base = dir + "/" + world.name;
	FILE* f = fopen((base + ".sv2").c_str(), "wb");
	if (!f) throw std::runtime_error("Can't write " + base + ".sv2");
	uint32_t count = 0;
	for (auto& c : configstrings) count += !c.empty();
	fwrite(&count, 4, 1, f);
	for (uint32_t i = 0; i < configstrings.size(); i++)
		if (!configstrings[i].empty()) { fwrite(&i, 4, 1, f); writeString(f, configstrings[i]); }
	CM_WritePortalState(f);
	fclose(f);
	game->WriteLevel((base + ".sav").c_str(), autosave);
}

bool Engine::readLevelFile() {
	std::string base = slotDir("current") + "/" + world.name;
	if (!std::filesystem::exists(base + ".sav")) return false;
	FILE* f = fopen((base + ".sv2").c_str(), "rb");
	if (f) {
		for (auto& c : configstrings) c.clear();
		uint32_t count = 0;
		if (fread(&count, 4, 1, f) == 1)
			for (uint32_t n = 0; n < count; n++) {
				uint32_t i;
				std::string value;
				if (fread(&i, 4, 1, f) != 1 || !readString(f, value)) break;
				if (i < configstrings.size()) configstrings[i] = value;
			}
		CM_ReadPortalState(f);
		fclose(f);
		models.clear();   // model indices follow the restored configstrings
	}
	SV_ClearWorld();
	game->ReadLevel((base + ".sav").c_str());
	levelSerial++;
	return true;
}

// server.ssv: what the menu shows and which map to load; game.ssv: WriteGame.
void Engine::writeServerFile(bool autosave) {
	std::string dir = slotDir("current");
	std::filesystem::create_directories(dir);
	{
		std::ofstream f(dir + "/server.ssv");
		char when[64];
		time_t now = ::time(nullptr);
		strftime(when, sizeof when, "%Y-%m-%d %H:%M", localtime(&now));
		f << world.name << "\n" << configstrings[CS_NAME] << "\n" << when << "\n" << dataId() << "\n";
	}
	game->WriteGame((dir + "/game.ssv").c_str(), autosave);
}

void Engine::copySlot(const std::string& from, const std::string& to) {
	std::error_code ec;
	std::filesystem::remove_all(slotDir(to), ec);
	std::filesystem::create_directories(slotDir(to));
	if (std::filesystem::exists(slotDir(from)))
		std::filesystem::copy(slotDir(from), slotDir(to), std::filesystem::copy_options::recursive | std::filesystem::copy_options::overwrite_existing);
}

Engine::SaveInfo Engine::saveInfo(const std::string& slot) const {
	SaveInfo info;
	std::ifstream f(slotDir(slot) + "/server.ssv");
	if (!f) return info;
	info.exists = std::getline(f, info.map) && std::getline(f, info.title) && std::getline(f, info.when);
	if (info.exists) std::getline(f, info.data);   // missing in saves from before the data check
	return info;
}

std::string Engine::dataId() const {
	std::string id;
	std::error_code ec;
	for (int i = 0; i < 10; i++) {
		auto size = std::filesystem::file_size(fs.baseDir() + "/pak" + std::to_string(i) + ".sin", ec);
		if (ec) break;
		id += (i ? "," : "") + std::to_string(size);
	}
	return id;
}

// SV_Savegame_f: write the current level and game, then copy save/current to the slot.
bool Engine::saveSlot(const std::string& slot, std::string& error) {
	try {
		const edict_t* player = edict(1);
		if (!player->inuse || playerHealth() <= 0) { error = "Can't save while dead"; return false; }
		writeLevelFile(false);
		writeServerFile(false);
		copySlot("current", slot);
		return true;
	} catch (const std::exception& e) { error = e.what(); return false; }
}

// SV_Loadgame_f: copy the slot to save/current, ReadGame, then start its map
// in load mode (ReadLevel restores everything, the player included).
bool Engine::loadSlot(const std::string& slot, std::string& error) {
	SaveInfo info = saveInfo(slot);
	if (!info.exists) { error = "Empty slot"; return false; }
	// A save only fits the game data it was made with: its script threads point into the level
	// scripts of that data (saves made on the original 1.00 CD crash on SiN Gold's scripts).
	if (info.data != dataId()) { error = "This save was made with other game data (another release of SiN); start a new game"; return false; }
	try {
		copySlot(slot, "current");
		game->ReadGame((slotDir("current") + "/game.ssv").c_str());
		spawnMap(info.map, "", true);
		edict_t* ent = edict(1);
		std::string info = userinfo();
		std::vector<char> userinfo(info.begin(), info.end());
		userinfo.push_back(0);
		game->ClientConnect(ent, userinfo.data());
		game->ClientBegin(ent, true);
		pendingMap.clear();
		commandBuffer.clear();
		return true;
	} catch (const std::exception& e) { error = e.what(); return false; }
}

} // namespace sinengine

// Engine-side printing/errors used by q_shared.c (shared math/string helpers).
#include <cstdarg>
#include <cstdio>
extern "C" void Com_Printf(const char* fmt, ...) {
	va_list a; va_start(a, fmt); vprintf(fmt, a); va_end(a);
}
extern "C" void Com_Error(int, const char* fmt, ...) {
	char b[4096]; va_list a; va_start(a, fmt); vsnprintf(b, sizeof b, fmt, a); va_end(a);
	throw std::runtime_error(std::string("Engine error: ") + b);
}
