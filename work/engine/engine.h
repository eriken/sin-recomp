// SiN engine host: the engine side of SiN's game/engine boundary (game_import_t).
// The original gameplay library runs unmodified on top of this; nothing here
// knows about specific maps, entities or scripts.
#pragma once
#include <algorithm>
#include <cmath>
extern "C" {
#include "q_shared.h"
#include "game.h"
}
#undef min // the 1998 headers define these as macros
#undef max
#include "fs.h"
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace sinengine {

struct BspModel { vec3_t mins, maxs, origin; int headnode; };

struct World {
	std::string name;           // e.g. "bank"
	std::string entityString;
	std::vector<BspModel> models;
	void load(const FileSystem& fs, const std::string& map);
};

// A sound the game started this frame (for the client's mixer).
struct SoundEvent {
	int entity;            // edict number, or 0 for positioned/world sounds
	bool positioned;
	vec3_t origin;
	int channel, soundindex;
	float volume, attenuation, timeofs, pitch, fadetime;
	int flags;
};

// A network message the game wrote with gi.Write* and sent with multicast/unicast.
// Single-player only: messages are kept in the engine's own lossless encoding
// (floats are written as 32-bit IEEE values) rather than Quake II's packed protocol.
struct NetMessage {
	int to;                // client edict number for unicast, 0 for multicast
	bool reliable;
	int multicast;         // multicast_t when to == 0
	vec3_t origin;
	Bytes data;            // first byte is the svc_* opcode
};

// Engine-wide state shared by the import implementations.
struct Engine {
	FileSystem fs;
	World world;
	game_export_t* game = nullptr;
	void* library = nullptr;
	std::vector<std::string> configstrings = std::vector<std::string>(MAX_CONFIGSTRINGS);
	std::map<std::string, cvar_t*> cvars;
	float time = 0;
	int framenum = 0;
	int levelSerial = 0;   // counts level spawns and level loads (a new set of entities)
	// Called after every game frame (the client's game options: client/gameoptions.h).
	std::function<void(Engine&)> afterFrame;

	// Per-import call counters, used to find what the game actually relies on.
	std::map<std::string, long> calls;
	std::map<std::string, long> unimplemented;

	edict_t* edict(int n) const { return (edict_t*)((char*)game->edicts + game->edict_size * n); }
	int number(const edict_t* e) const { return int(((const char*)e - (const char*)game->edicts) / game->edict_size); }
	int findIndex(int start, int max, const char* name, bool create);

	void loadGame(const std::string& libraryPath);
	// Loads a map: SpawnEntities with the full entity string, two settling
	// frames, then (Quake II's SV_CheckForSavegame) restores the level from
	// save/current if it was visited before or a save game is being loaded.
	void spawnMap(const std::string& map, const std::string& spawnpoint, bool loadgame = false);
	void newGame(const std::string& map);      // wipes save/current, spawns, connects the player
	// A new game from the menu: like Quake II's "map" command, shut the game
	// library down and load it fresh (no weapons or script variables carry over),
	// then start `map` at the current skill.
	void restartGame(const std::string& map);
	std::string libraryPath;

	// Single-player levels in story order with their titles, found by following
	// each map's exits ("map" keys and gamemap commands in its script) from `start`.
	struct Level { std::string map, title; };
	std::vector<Level> storyLevels(const std::string& start) const;
	// A map's exits as written ("map$spawnpoint"): trigger "map" keys, then
	// map/gamemap commands in its level script.
	std::vector<std::string> levelExits(const World& w, const std::string& map) const;
	void connectPlayer();
	void runFrame(const usercmd_t& cmd);   // ClientThink + one 10 Hz world frame
	// Real-time clients: movement every display frame, world frames at 10 Hz.
	void clientThink(const usercmd_t& cmd);
	void serverFrame();

	// Sound and messages produced since the client last drained them.
	std::vector<SoundEvent> sounds;
	std::vector<NetMessage> messages;
	Bytes messageBuffer; // being written with gi.Write*

	// Console: AddCommandString text runs after the current frame (Quake II's Cbuf).
	std::string commandBuffer;
	std::vector<std::string> args;   // tokens for gi.argc/argv while a command runs
	std::string argsLine;            // gi.args: everything after argv[0]
	std::vector<std::string> clientEvents; // UI/console commands for the client (menus, fades, ...)
	std::string pendingMovie;              // "video.avi+map": the video the client plays before the map
	std::vector<std::string> centerPrints; // gi.centerprintf layouts for the client ("jcx yv 20 string ...")
	std::string pendingMap;          // set by gamemap/map; applied between frames
	void addCommand(const std::string& text) { commandBuffer += text; }
	void executeCommands();
	void tokenize(const std::string& line);
	void clientCommand(const std::string& line); // a command typed by the player (gi.ClientCommand)
	// The menu's Handedness (the userinfo "hand": 0 right, 1 left, 2 center):
	// the game shoots from that side; the client mirrors or hides the gun.
	int hand = 0;
	void setHand(int h);
	std::string userinfo() const;
	// Runs script lines once, as a level script would, through the testthread
	// cheat. The script's name carries its lines (FileSystem::generatedScript),
	// so it reads the same in any session: saves list every script a level
	// loaded and check each one's CRC on load. Keep the lines short.
	void runScript(const std::string& lines);
	// Moves the player with the game's own script command ("*1 origin x y z").
	// For tests and the app's --at option.
	void movePlayer(const float pos[3]);
	void changeMap(const std::string& target);  // "map" or "map$spawnpoint"

	// Saves (Quake II's sv_ccmds layout): saveDir/<slot>/ holds game.ssv
	// (WriteGame), <map>.sav (WriteLevel per visited level), <map>.sv2
	// (configstrings and area portals) and server.ssv (map, time, title).
	std::string saveDir;                   // default ~/Library/Application Support/SiN Recomp/save
	bool saveSlot(const std::string& slot, std::string& error);
	bool loadSlot(const std::string& slot, std::string& error);
	// data: which game data the save was made with (dataId()); saves are only loaded on the same data.
	struct SaveInfo { bool exists = false; std::string map, title, when, data; };
	std::string dataId() const;   // the mounted archives' sizes, e.g. "194635743,193031131,..."

	SaveInfo saveInfo(const std::string& slot) const;
	std::string slotDir(const std::string& slot) const { return saveDir + "/" + slot; }
	void writeLevelFile(bool autosave);
	bool readLevelFile();
	void writeServerFile(bool autosave);
	void copySlot(const std::string& from, const std::string& to);

	int playerHealth();
	game_import_t imports{};
};

extern Engine engine;
game_import_t makeImports();

} // namespace sinengine
