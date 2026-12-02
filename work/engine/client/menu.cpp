#include "menu.h"
#include "screentext.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <ctime>
#include <sstream>
#include <strings.h>

#ifndef SIN_RECOMP_VERSION
#define SIN_RECOMP_VERSION "dev"
#endif

using namespace sinengine;

namespace sinclient {

std::string Menu::slotLabel(const std::string& slot) {
	if (slot == "quick") return "Quicksave";
	if (slot == "autosave") return "Autosave";
	if (slot.compare(0, 4, "slot") == 0) return "Slot " + slot.substr(4);
	return slot;
}

namespace {

struct Token { std::string text; bool quoted = false; int line = 0; };

// The .mnu file as tokens: // comments dropped, "quoted strings" whole with \"
// and \\ unescaped (\n stays for the layout language).
std::vector<Token> tokenize(const std::string& s) {
	std::vector<Token> out;
	size_t i = 0;
	int line = 1;
	while (i < s.size()) {
		char c = s[i];
		if (c == '\n') line++;
		if (isspace((unsigned char)c)) { i++; continue; }
		if (c == '/' && i + 1 < s.size() && s[i + 1] == '/') { while (i < s.size() && s[i] != '\n') i++; continue; }
		Token t;
		t.line = line;
		if (c == '"') {
			t.quoted = true;
			for (i++; i < s.size() && s[i] != '"'; i++) {
				if (s[i] == '\\' && i + 1 < s.size() && (s[i + 1] == '"' || s[i + 1] == '\\')) i++;
				t.text += s[i];
			}
			i++;
		} else {
			while (i < s.size() && !isspace((unsigned char)s[i])) t.text += s[i++];
		}
		out.push_back(t);
	}
	return out;
}

// A layout string's words (quoted strings whole, quotes removed).
std::vector<std::string> words(const std::string& s) {
	std::vector<std::string> out;
	for (auto& t : tokenize(s)) out.push_back(t.text);
	return out;
}

std::string quote(const std::string& s) { return "\"" + s + "\""; }

std::string number(float v) {
	char b[32];
	snprintf(b, sizeof b, "%g", v);
	return b;
}

}  // namespace

void Menu::load(const Engine& e) {
	loaded_ = true;
	Bytes data;
	if (!e.fs.read("menus/main.mnu", data)) { printf("menu: missing menus/main.mnu\n"); return; }
	std::vector<Token> t = tokenize(std::string(data.begin(), data.end()));
	Level* level = nullptr;
	float padding = 0;
	Item* item = nullptr;
	// ifdemo / else / endif: this is the full game, so the demo branches are skipped.
	std::vector<bool> active;
	auto on = [&]() { return std::all_of(active.begin(), active.end(), [](bool b) { return b; }); };
	auto finish = [&]() { item = nullptr; };
	for (size_t i = 0; i < t.size(); i++) {
		const std::string& k = t[i].text;
		auto next = [&]() -> std::string { return i + 1 < t.size() ? t[++i].text : ""; };
		auto nextf = [&]() { return float(atof(next().c_str())); };
		if (!t[i].quoted && k == "ifdemo") { active.push_back(false); continue; }
		if (!t[i].quoted && k == "else" && !active.empty()) { active.back() = !active.back(); continue; }
		if (!t[i].quoted && k == "endif" && !active.empty()) { active.pop_back(); continue; }
		if (!on()) continue;
		if (k == "globlayout") { global_ = {next()}; continue; }
		if (k == "appgloblayout") { global_.push_back(next()); continue; }
		// sin.exe keeps padding from one menulevel to the next (a parser variable
		// menulevel doesn't reset): advanced_video, which sets none, gets 6.
		if (k == "menulevel") { level = &levels_[next()]; level->padding = padding; finish(); continue; }
		if (!level) continue;
		if (k == "autoheight") { level->autoheight = true; level->autoCommand = next(); level->autoStart = nextf(); continue; }
		if (k == "yspace") { level->yspace = nextf(); continue; }
		if (k == "padding") { level->padding = padding = nextf(); continue; }
		auto start = [&](Item::Type type) {
			level->items.emplace_back();
			item = &level->items.back();
			item->type = type;
			// Headers after autoheight are stacked too (Load Game's "Press F9 to Quick
			// Load" is the first row, the saves follow inside the box below it).
			if (level->autoheight) {
				int n = 0;
				for (auto& it : level->items) n += it.autoIndex >= 0;
				item->autoIndex = n;
			}
		};
		if (k == "headeritem") { start(Item::Header); item->layout = next(); continue; }
		if (k == "menuitem" || k == "selmenuitem") { start(Item::Plain); item->layout = next(); continue; }
		if (k == "listitem") {
			start(Item::List);
			item->cvar = next();
			item->listDefault = int(nextf());
			item->layout = next();
			continue;
		}
		if (k == "numitems" && item && item->type == Item::List) {
			int n = int(nextf());
			for (int j = 0; j < n && i + 1 < t.size(); j++) {
				Entry en;
				en.label = next();
				// A choice's command, if any, is on the same line as its label.
				if (i + 1 < t.size() && t[i + 1].quoted && t[i + 1].line == t[i].line) en.command = next();
				item->entries.push_back(en);
			}
			continue;
		}
		if (k == "slideritem") {
			start(Item::Slider);
			item->cvar = next();
			item->min = nextf(); item->max = nextf(); item->def = nextf(); item->steps = std::max(1.f, nextf());
			item->layout = next();
			continue;
		}
		if (k == "binditem") { start(Item::Bind); item->bindCommand = next(); item->bindLabel = next(); item->layout = next(); continue; }
		if (k == "fielditem" || k == "fielditemnum") {
			start(Item::Field);
			item->cvar = next();
			next(); next(); next();   // max length, width, default
			item->layout = next();
			continue;
		}
		if (k == "deathmatchinfo_listitem" || k == "playermodel_listitem" || k == "playerskin_listitem") { start(Item::Header); continue; }
		if (!item) continue;
		if (k == "selitem") item->selected = next();
		else if (k == "helpdata") { item->help = next(); item->helpLines = int(nextf()); }
		else if (k == "actionitem") item->action = next();
		else if (k == "localdata") item->local = next();
		else if (k == "enditem") finish();
	}
	// The Video screen without what has no meaning here: the six presets for
	// 1998 machines (and their description), the video driver, the 8/16-bit
	// texture mode, Full Screen (Video Mode Native), Screen Size, the advanced options (the port uses the best
	// of each) and the console; Video Mode offers the port's drawing
	// resolutions; the rest moves up to close the gaps.
	// One player, no logons: the main menu's Quit exits at once (the original
	// went to a screen offering "Logon as a new user..." or "Quit the game...",
	// per-user configurations on a shared PC). The frame's "Logged in as:"
	// shows the constant "Blade" (cvar("player")).
	levels_.erase("ask2quit");
	levels_.erase("logon");
	// The main menu also loses Headquarters (the training level): Multiplayer
	// moves from the Game screen into its place.
	auto mainLevel = levels_.find("main");
	auto gameLevel = levels_.find("game_selection");
	if (mainLevel != levels_.end() && gameLevel != levels_.end()) {
		auto& gameItems = gameLevel->second.items;
		auto multi = std::find_if(gameItems.begin(), gameItems.end(), [](const Item& it) { return it.action == "pushmenu multiplayer"; });
		for (Item& it : mainLevel->second.items) {
			if (it.action == "pushmenu ask2quit") {
				it.action = "stuffcmd quit";
				it.help = "jcx yv -160 boxtext \"This option exits the game.\"";
				it.helpLines = 3;
			}
			if (it.action.find("map training") != std::string::npos && multi != gameItems.end()) {
				// Multiplayer's pictures and text at Headquarters' place in the ring.
				auto place = [](std::string text) {   // the right segment, pictures turned for it (main_sdl.cpp)
					for (size_t at; (at = text.find("oxl 90 oyt -343")) != std::string::npos;) text.replace(at, 15, "oxl 263 oyt -343");   // Headquarters' place
					for (size_t at = 0; (at = text.find("menuop_multiplayer_", at)) != std::string::npos; at += 25) text.replace(at, 19, "menuop_multiplayer_right_");
					return text;
				};
				it.layout = place(multi->layout);
				it.selected = place(multi->selected);
				it.help = multi->help;
				it.helpLines = multi->helpLines;
				it.action = multi->action;
			}
		}
		if (multi != gameItems.end()) gameItems.erase(multi);
		// The main menu opens on Game, so Enter goes straight to it.
		auto& mainItems = mainLevel->second.items;
		auto game = std::find_if(mainItems.begin(), mainItems.end(), [](const Item& it) { return it.action == "pushmenu game_selection"; });
		if (game != mainItems.end()) mainLevel->second.start = int(game - mainItems.begin());
	}
	// The game menu without View Demos (no demos here): Save Game, New Game and
	// Load Game side by side over the top of the ring, Load and Save turned 72
	// degrees (pictures made in main_sdl.cpp); Save moves first so the items
	// still go clockwise.
	if (gameLevel != levels_.end()) {
		auto& items = gameLevel->second.items;
		items.erase(std::remove_if(items.begin(), items.end(), [](const Item& it) { return it.action.find("q1") != std::string::npos; }), items.end());
		static const std::pair<const char*, const char*> moves[] = {
			{"oxl 241 oyt -396 picn menuop_loadgame_", "oxl 78 oyt -407 picn menuop_loadgame_ring_"},
			{"oxl 106 oyt -395 picn menuop_savegame_", "oxl 78 oyt -407 picn menuop_savegame_ring_"}};
		for (Item& it : items)
			for (std::string* text : {&it.layout, &it.selected})
				for (auto& [from, to] : moves)
					for (size_t at; (at = text->find(from)) != std::string::npos;) text->replace(at, strlen(from), to);
		auto newGame = std::find_if(items.begin(), items.end(), [](const Item& it) { return it.action == "pushmenu singleplayer"; });
		auto save = std::find_if(items.begin(), items.end(), [](const Item& it) { return it.action == "pushmenu savegame"; });
		if (newGame != items.end() && save != items.end() && newGame < save) std::rotate(newGame, save, save + 1);
		auto opened = std::find_if(items.begin(), items.end(), [](const Item& it) { return it.action == "pushmenu singleplayer"; });
		if (opened != items.end()) gameLevel->second.start = int(opened - items.begin());   // New Game selected on opening, as before
	}
	// Game Options without the mouse filter, joystick, look spring, look strafe
	// and free look (the mouse always looks; no joystick support).
	auto game = levels_.find("gameoptions");
	if (game != levels_.end()) {
		auto& items = game->second.items;
		items.erase(std::remove_if(items.begin(), items.end(), [](const Item& it) {
			return it.cvar == "m_filter" || it.cvar == "in_joystick" || it.cvar == "lookspring" || it.cvar == "lookstrafe" || it.cvar == "freelook";
		}), items.end());
		// Port addition: Harmless Rats (client/gameoptions.h), styled as Always Run.
		auto run = std::find_if(items.begin(), items.end(), [](const Item& it) { return it.cvar == "cl_run"; });
		if (run != items.end()) {
			Item rats = *run;
			rats.cvar = "port_harmlessrats";
			rats.listDefault = 1;
			rats.local = "cvarclamp 0 1 port_harmlessrats";
			for (std::string* text : {&rats.layout, &rats.selected})
				for (size_t at; (at = text->find("Always Run:")) != std::string::npos;) text->replace(at, 11, "Harmless Rats:");
			rats.help = "jcx yv -160 boxtext \"Rats don't attack you; you can still\nkill them. Off: as in the original game.\nTakes effect from the next level or load.\"";
			rats.helpLines = 7;
			items.push_back(rats);
		}
		int n = 0;
		for (Item& it : items) if (it.autoIndex >= 0) it.autoIndex = n++;
	}
	// The Keys screen without what the port doesn't use: keyboard turning and
	// looking, sidestep (+strafe), use weapon, mouse look, keyboard look, the
	// way to multiplayer setup and the two "restore default" entries.
	auto keys = levels_.find("bindings");
	if (keys != levels_.end()) {
		static const char* hidden[] = {"+left", "+right", "+strafe", "weaponuse", "+lookup", "+lookdown", "centerview", "+mlook", "+klook"};
		auto& items = keys->second.items;
		items.erase(std::remove_if(items.begin(), items.end(), [](const Item& it) {
			return (it.type == Item::Bind && std::find_if(std::begin(hidden), std::end(hidden), [&](const char* h) { return it.bindCommand == h; }) != std::end(hidden)) ||
			       it.action == "pushmenu playersetup" ||   // "Go to Multiplayer Setup...": no multiplayer
			       it.action.find("exec default") != std::string::npos;   // the two "Restore default ... configuration..."
		}), items.end());
		int n = 0;
		for (Item& it : items) if (it.autoIndex >= 0) it.autoIndex = n++;
	}
	// The Audio screen without the 1998 sound hardware choices (sound quality,
	// CD music: the music switch covers it, DirectSound compatibility, 3D sound
	// hardware); "Sound FX Volume" is "Sound Volume".
	auto audio = levels_.find("audio");
	if (audio != levels_.end()) {
		auto& items = audio->second.items;
		items.erase(std::remove_if(items.begin(), items.end(), [](const Item& it) {
			return it.cvar == "con_unused" || it.cvar == "cd_nocd" || it.cvar == "s_primary" || it.cvar == "s_use3dsound";
		}), items.end());
		for (Item& it : items)
			for (std::string* text : {&it.layout, &it.selected, &it.help})
				for (size_t at; (at = text->find("Sound FX Volume")) != std::string::npos;) text->replace(at, 15, "Sound Volume");
		int n = 0;   // stacked again without the gaps (autoheight)
		for (Item& it : items) if (it.autoIndex >= 0) it.autoIndex = n++;
	}
	auto video = levels_.find("video");
	if (video != levels_.end()) {
		auto& items = video->second.items;
		items.erase(std::remove_if(items.begin(), items.end(), [](const Item& it) {
			return it.action.find("exec vm_") != std::string::npos || it.cvar == "con_driver" || it.cvar == "con_texmode" || it.cvar == "con_fullscreen" ||
			       it.cvar == "viewsize" || it.action.find("advanced_video") != std::string::npos ||
			       it.action.find("toggleconsole") != std::string::npos ||
			       (it.type == Item::Header && (it.layout.find("oyt -150 ") != std::string::npos || it.layout.find("oyt -160 ") != std::string::npos ||
			                                    it.layout.find("oyt -170 ") != std::string::npos || it.layout.find("oyt -180 ") != std::string::npos));
		}), items.end());
		static const std::pair<const char*, const char*> moves[] = {
			{"oyt -274 ", "oyt -150 "}, {"oyt -300 ", "oyt -170 "}, {"oyt -340 ", "oyt -180 "},
			{"oyt -360 ", "oyt -200 "}, {"oyt -370 ", "oyt -210 "}};
		for (Item& it : items) {
			for (std::string* text : {&it.layout, &it.selected})
				for (auto& [from, to] : moves)
					for (size_t at; (at = text->find(from)) != std::string::npos;) text->replace(at, strlen(from), to);
			if (it.cvar == "con_vidmode") {
				it.entries.clear();
				for (int m = 0; m <= Options::kNative; m++) it.entries.push_back({std::string(" ") + Options::videoModeName(m), ""});
				it.help = "jcx yv -90 boxtext \"The window's size: Default is 800 wide,\nEnhanced 1200, Enhanced x2 1400 and\nEnhanced x3 1600. Native fills the whole\nscreen at its own resolution.\nChoose Apply Changes...\"";
				it.helpLines = 7;
			}
		}
	}
	// Credits: Ritual's team (the original's list, roles beside the names), then
	// Nightdive's re-release and this port. Shown at once (the original typed
	// its first line out), on fixed rows.
	auto credits = levels_.find("credits");
	if (credits != levels_.end()) {
		Level& l = credits->second;
		auto back = std::find_if(l.items.begin(), l.items.end(), [](const Item& it) { return it.action == "popmenu"; });
		Item ret;
		if (back != l.items.end()) ret = *back;
		ret.type = Item::Plain;
		ret.action = "popmenu";
		ret.autoIndex = -1;
		ret.layout = "fc 0.7 0.7 0.7 0.7 oxl 90 oyt -392 string \"Return to the Main Menu...\"";
		ret.selected = "fc 1 1 1 1 oxl 90 oyt -392 cursor string \"Return to the Main Menu...\"";
		l = Level();
		auto header = [&](const std::string& layout) { Item it; it.layout = layout; l.items.push_back(it); };
		float y = -110;
		auto row = [&](float step, const std::string& text) {
			y -= step;
			header("oyt " + number(y) + " " + text);
		};
		auto title = [&](float step, const char* name) { row(step, "fc 1 1 1 1 jcx string " + quote(name)); };
		auto credit = [&](const char* role, const char* names) {
			row(11, std::string("fc 1 1 1 1 oxl 90 string ") + quote(role) + " fc 0.53 0.53 0.83 0.8 oxl 225 string " + quote(names));
		};
		auto more = [&](const char* names) { row(11, std::string("fc 0.53 0.53 0.83 0.8 oxl 225 string ") + quote(names)); };
		row(0, "fc 1 1 1 1 oxl 90 string \"Accessing HC data files...listing found.\"");
		title(25, "R I T U A L   E N T E R T A I N M E N T");
		y -= 9;
		credit("ARTISTS", "Beau Anderson, Robert M. Atkins,");
		more("Michael Hadwin, Brandon Riza, Joel Thomas");
		credit("BIZ", "Ron Dimant and Harry Miller");
		credit("LEVEL DESIGNERS", "Patrick Hook, Levelord, Tom Mustaine,");
		more("Charlie Wiederhold, Matthias Worch");
		credit("PROGRAMMERS", "Scott Alden, Mark Dochtermann, Jim Dose");
		credit("PROJECT MANAGER", "Joe Selinske");
		credit("SOUND AND MUSIC", "Zack Belica");
		credit("SUPPORT", "Don MacAskill");
		title(30, "N I G H T D I V E   S T U D I O S");
		y -= 9;
		credit("RE-RELEASE", "SiN Gold on Steam, 2015");
		title(30, "S I N   R E C O M P");
		y -= 9;
		credit("PROJECT LEAD", "Erik Wessel");
		credit("ENGINEERING", "Claude (Anthropic)");
		l.items.push_back(ret);
	}
	// The port's addition: a level select under the skill choices.
	auto sp = levels_.find("singleplayer");
	if (sp != levels_.end()) {
		Item it;
		it.type = Item::Plain;
		it.layout = "fc 0.7 0.7 0.7 0.7 oxl 190 oyt -326 string \"Level select...\"";
		it.selected = "fc 1 1 1 0.6 oxl 390 yv 0 type 1 string \"Start any level\nat the skill\nchosen last...\" fc 1 1 1 1 oxl 190 oyt -326 cursor string \"Level select...\"";
		it.action = "pushmenu levelselect";
		sp->second.items.push_back(it);
	}
	// Levels opened before the script was read (the main menu at start-up).
	for (Place& p : stack_) p.selected = firstSelection(p.level);
}

void Menu::ensureLevels(const Engine& e) {
	if (levels.empty()) levels = e.storyLevels("intro_start");
	if (levels_.count("levelselect")) return;
	Level& l = levels_["levelselect"];
	Item header;
	header.layout = "fade 0.5 jcx oyt -128 box 17 1";
	l.items.push_back(header);
	header.layout = "fc 1 1 1 1 jcx oyt -120 string \"LEVEL SELECT\"";
	l.items.push_back(header);
	l.autoheight = true;
	l.autoCommand = "oyt";
	l.autoStart = -150;
	l.padding = 2;
	int n = 0;
	for (auto& lv : levels) {
		Item it;
		it.type = Item::Plain;
		std::string label = lv.title + (lv.map.find("cinema") != std::string::npos ? " (cutscene)" : "");
		it.layout = "fc 0.7 0.7 0.7 0.7 oxl 180 string " + quote(label);
		it.selected = "fc 1 1 1 1 oxl 180 cursor string " + quote(label);
		it.action = "stuffcmd " + quote("menu_close; map " + lv.map);
		it.autoIndex = n++;
		l.items.push_back(it);
	}
}

int Menu::firstSelection(const std::string& name) const {
	auto it = levels_.find(name);
	if (it == levels_.end()) return 0;
	const Level& l = it->second;
	if (l.start >= 0 && l.start < int(l.items.size())) return l.start;
	for (size_t i = 0; i < l.items.size(); i++)
		if (selectable(l.items[i])) return int(i);
	return 0;
}

void Menu::push(const std::string& name) {
	Place p{name, 0};
	auto it = levels_.find(name);
	if (it != levels_.end() || !loaded_) p.selected = firstSelection(name);
	stack_.push_back(p);
	sounds_.push_back("menu_in");
	ScreenText::opened = ScreenText::typed = now_;
	help_ = false;
}

// ------------------------------------------------------------------ settings
// The original's cvars as Options. Volumes: the original's defaults (s_volume
// 0.7, s_musicvolume 0.7, s_dialogvolume 1) are our 100%. Sensitivity: degrees
// per count = sensitivity x m_yaw (0.022), as Quake II.
std::string Menu::cvar(const Options& o, const std::string& n) const {
	if (n == "sensitivity") return number(o.sensitivity / 0.022f);
	if (n == "m_pitch") return o.invertMouse ? "-0.022" : "0.022";
	if (n == "s_volume") return number(o.effectsVolume * 0.7f);
	if (n == "s_musicvolume") return number(o.musicVolume * 0.7f);
	if (n == "s_dialogvolume") return number(o.dialogVolume);
	if (n == "s_music") return o.musicOn ? "1" : "0";
	if (n == "dialog") return std::to_string(o.dialog);
	if (n == "skill") return std::to_string(o.skill);
	if (n == "crosshair") return std::to_string(o.crosshair);
	if (n == "cl_hudfile") return o.hudFile + ".hdh";
	if (n == "player") return "Blade";
	if (n == "version_only") return SIN_RECOMP_VERSION;
	if (n == "con_vidmode") { auto p = o.cvars.find("con_vidmode"); return p != o.cvars.end() ? p->second : std::to_string(o.videoMode); }
	auto it = o.cvars.find(n);
	if (it == o.cvars.end()) return Options::videoDefault(n);
	return it->second;
}

void Menu::setCvar(Options& o, const std::string& n, const std::string& value) {
	float v = float(atof(value.c_str()));
	if (n == "sensitivity") o.sensitivity = std::clamp(v * 0.022f, 0.02f, 1.0f);
	else if (n == "m_pitch") o.invertMouse = v < 0;
	else if (n == "s_volume") o.effectsVolume = std::clamp(v / 0.7f, 0.f, 1 / 0.7f);
	else if (n == "s_musicvolume") o.musicVolume = std::clamp(v / 0.7f, 0.f, 1 / 0.7f);
	else if (n == "s_dialogvolume") o.dialogVolume = std::clamp(v, 0.f, 1.f);
	else if (n == "s_music") o.musicOn = v != 0;
	else if (n == "dialog") { o.dialog = std::clamp(int(v), 0, 3); o.subtitles = o.dialog == 1 || o.dialog == 3; }
	else if (n == "skill") o.skill = std::clamp(int(v), 0, 3);
	else if (n == "crosshair") o.crosshair = std::clamp(int(v), 0, 5);
	else if (n == "cl_hudfile") {
		std::string f = value;
		size_t slash = f.find_last_of('/');
		if (slash != std::string::npos) f = f.substr(slash + 1);
		if (f.size() > 4 && f[f.size() - 4] == '.') f.resize(f.size() - 4);
		if (!f.empty()) o.hudFile = f;
	} else o.cvars[n] = value;
}

// "cvarclamp a b X" / "cvarcond X ifequal v" / "cvarcond X ifless v": the list's
// shown choice from a setting; HUD layout lists match their cl_hudfile command;
// others remember what was chosen.
int Menu::listIndex(const Options& o, const Item& item) const {
	int n = std::max(1, int(item.entries.size()));
	auto w = words(item.local);
	if (w.size() >= 4 && w[0] == "cvarclamp") {
		std::string v = cvar(o, w[3]);
		int i = v.empty() ? item.listDefault : int(atof(v.c_str()));
		return std::clamp(i, int(atof(w[1].c_str())), int(atof(w[2].c_str()))) % n;
	}
	if (w.size() >= 4 && w[0] == "cvarcond") {
		std::string v = cvar(o, w[1]);
		if (v.empty()) return item.listDefault % n;
		float a = float(atof(v.c_str())), b = float(atof(w[3].c_str()));
		bool yes = w[2] == "ifequal" ? a == b : w[2] == "ifless" ? a < b : a > b;
		return yes ? 1 : 0;
	}
	if (w.size() >= 2 && w[0] == "cvaritem") {   // the choice whose value is the setting's
		std::string v = cvar(o, w[1]);
		for (size_t i = 0; i < item.entries.size(); i++)
			if (!strcasecmp(item.entries[i].command.c_str(), v.c_str())) return int(i);
		return item.listDefault % n;
	}
	if (item.cvar == "con_vidmode") return std::clamp(atoi(cvar(o, item.cvar).c_str()), 0, n - 1);
	for (size_t i = 0; i < item.entries.size(); i++)
		if (item.entries[i].command.find("cl_hudfile " + o.hudFile + ".") != std::string::npos) return int(i);
	auto it = o.cvars.find("menu_" + item.cvar);
	if (it != o.cvars.end()) return std::clamp(atoi(it->second.c_str()), 0, n - 1);
	return item.listDefault % n;
}

float Menu::sliderValue(const Options& o, const Item& item) const {
	auto w = words(item.local);
	float v = item.def;
	if (w.size() >= 2 && w[0] == "cvar") { std::string s = cvar(o, w[1]); if (!s.empty()) v = float(atof(s.c_str())); }
	else if (w.size() >= 3 && w[0] == "cvardivide") { std::string s = cvar(o, w[2]); if (!s.empty()) v = float(atof(s.c_str())) * float(atof(w[1].c_str())); }
	else if (w.empty() && !item.cvar.empty()) { std::string s = cvar(o, item.cvar); if (!s.empty()) v = float(atof(s.c_str())); }   // Brightness (con_brightness)
	return std::clamp(v, item.min, item.max);
}

int Menu::bindAction(const std::string& c) const {
	using B = Bindings;
	static const std::map<std::string, int> map = {
		{"+attack", B::Fire}, {"+forward", B::Forward}, {"+back", B::Back}, {"+speed", B::Walk},
		{"+moveleft", B::Left}, {"+moveright", B::Right}, {"weapnext", B::NextWeapon},
		{"+moveup", B::Jump},
		{"+movedown", B::Crouch}, {"+use", B::Use}, {"invuse", B::InvUse}, {"invnext", B::InvNext}, {"invprev", B::InvPrev}};
	auto it = map.find(c);
	return it == map.end() ? -1 : it->second;   // +strafe, weaponuse, +mlook, +klook: not used here
}

// ------------------------------------------------------------------ actions
Menu::Action Menu::console(const std::string& commands, Options& o) {
	Action result = Action::OptionsChanged;
	std::stringstream all(commands);
	std::string one;
	while (std::getline(all, one, ';')) {
		auto w = words(one);
		if (w.empty()) continue;
		const std::string& c = w[0];
		if (c == "menu_close") { if (result == Action::OptionsChanged) result = Action::Resume; }
		else if (c == "map" && w.size() >= 2) { map_ = w[1]; result = Action::NewGame; }
		else if (c == "set" && w.size() >= 3 && w[1] != "deathmatch") setCvar(o, w[1], w[2]);
		else if (c == "cl_hudfile" && w.size() >= 2) setCvar(o, "cl_hudfile", w[1]);
		else if (c == "negate" && w.size() >= 2) setCvar(o, w[1], number(-float(atof(cvar(o, w[1]).c_str()))));
		else if (c == "quit") result = Action::Quit;
		else if (c == "toggleconsole") notify("Not available in SiN Recomp", now_);
	}
	return result;
}

Menu::Action Menu::run(const std::string& action, const Item& item, const Engine& e, Options& o) {
	auto w = words(action);
	if (w.empty()) return Action::None;
	const std::string& c = w[0];
	if (c == "pushmenu" && w.size() >= 2) {
		static const char* unavailable[] = {"multiplayer", "startserver", "joinserver", "addressbook", "playersetup"};
		for (const char* u : unavailable)
			if (w[1] == u) { notify("Not available in SiN Recomp", now_); return Action::None; }
		if (w[1] == "levelselect") ensureLevels(e);
		if (levels_.count(w[1])) push(w[1]);
		return Action::None;
	}
	if (c == "popmenu") { stack_.pop_back(); sounds_.push_back("menu_out"); return stack_.empty() ? Action::Resume : Action::None; }
	if (c == "stuffcmd" && w.size() >= 2) return console(w[1], o);
	if (c == "centerprint" && w.size() >= 2) {
		std::string text = w[1];
		for (size_t p; (p = text.find("\\n")) != std::string::npos;) text.replace(p, 2, " ");
		notify(text, now_);
		return Action::None;
	}
	if (c == "function" && w.size() >= 2) {
		int number = atoi(item.local.c_str());
		if (w[1] == "loadgame") {
			slot_ = slotName(number);
			if (!e.saveInfo(slot_).exists) return Action::None;
			close();
			return Action::Load;
		}
		if (w[1] == "savegame") { slot_ = slotName(number); close(); return Action::Save; }
		if (w[1] == "apply_vid_changes") {   // Video Mode takes effect (sin.exe: gl_mode, vid_fullscreen); Native is full screen
			o.videoMode = std::clamp(atoi(cvar(o, "con_vidmode").c_str()), 0, Options::kNative);
			o.cvars.erase("con_vidmode");
			return Action::VideoChanged;
		}
		if (w[1] == "vid_reset") {   // the shipped video settings
			for (const char* k : {"con_brightness", "con_vidmode"}) o.cvars.erase(k);
			o.videoMode = 0;
			notify("Default video settings restored", now_);
			return Action::OptionsChanged;
		}
		notify("Not available in SiN Recomp", now_);
	}
	return Action::None;
}

Menu::Action Menu::key(Key k, const Engine& e, Options& o) {
	if (!loaded_) load(e);
	if (stack_.empty()) return Action::None;
	auto lit = levels_.find(stack_.back().level);
	if (lit == levels_.end()) { stack_.pop_back(); return stack_.empty() ? Action::Resume : Action::None; }
	Level& level = lit->second;
	int& sel = stack_.back().selected;
	int n = int(level.items.size());
	if (k == Key::Help) { help_ = !help_; return Action::None; }
	if (k == Key::Back) {
		stack_.pop_back();
		sounds_.push_back("menu_out");
		ScreenText::opened = ScreenText::typed = now_;
		help_ = false;
		return stack_.empty() ? Action::Resume : Action::None;
	}
	// On the round picture menus (main menu, Game screen), Left also turns
	// counter-clockwise like Up, and Right clockwise like Down.
	// Also before anything is selected (the main menu opens before the menu file is
	// read, on its header picture): then any ring item counts.
	auto ringItem = [](const Item& it) { return it.type == Item::Plain && it.layout.find("picn menuop_") != std::string::npos; };
	if (k == Key::Left || k == Key::Right) {
		bool ring = false;
		if (sel >= 0 && sel < n && selectable(level.items[size_t(sel)])) ring = ringItem(level.items[size_t(sel)]);
		else for (const Item& it : level.items) ring = ring || (selectable(it) && ringItem(it));
		if (ring) k = k == Key::Left ? Key::Up : Key::Down;
	}
	if (k == Key::Up || k == Key::Down) {
		for (int step = 0; step < n; step++) {
			sel = (sel + (k == Key::Up ? n - 1 : 1)) % n;
			if (selectable(level.items[size_t(sel)])) break;
		}
		ScreenText::typed = now_;
		sounds_.push_back("menu_move");
		return Action::None;
	}
	if (sel < 0 || sel >= n) return Action::None;
	Item& item = level.items[size_t(sel)];
	bool left = k == Key::Left;
	if (item.type == Item::List && (k == Key::Left || k == Key::Right || k == Key::Enter)) {
		int count = int(item.entries.size());
		if (!count) return Action::None;
		int i = (listIndex(o, item) + (left ? count - 1 : 1)) % count;
		auto w = words(item.local);
		if (w.size() >= 2 && w[0] == "cvaritem") {   // the choice's value goes into the setting
			setCvar(o, w[1], item.entries[size_t(i)].command);
			sounds_.push_back("menu_move");
			return Action::OptionsChanged;
		}
		if (item.cvar == "con_vidmode") { setCvar(o, item.cvar, std::to_string(i)); sounds_.push_back("menu_move"); return Action::OptionsChanged; }
		if (w.size() >= 4 && w[0] == "cvarclamp") setCvar(o, w[3], std::to_string(i));
		else if (item.entries[size_t(i)].command.empty() && !(w.size() >= 1 && w[0] == "cvarcond")) o.cvars["menu_" + item.cvar] = std::to_string(i);
		sounds_.push_back("menu_move");
		if (!item.entries[size_t(i)].command.empty()) console(item.entries[size_t(i)].command, o);
		else if (w.size() >= 4 && w[0] == "cvarcond") setCvar(o, w[1], i ? w[3] : "1");
		return Action::OptionsChanged;
	}
	if (item.type == Item::Slider && (k == Key::Left || k == Key::Right)) {
		float v = std::clamp(sliderValue(o, item) + (left ? -1 : 1) * (item.max - item.min) / item.steps, item.min, item.max);
		sounds_.push_back("menu_move");
		auto w = words(item.local);
		if (w.size() >= 2 && w[0] == "cvar") setCvar(o, w[1], number(v));
		else if (w.size() >= 3 && w[0] == "cvardivide") setCvar(o, w[2], number(v / float(atof(w[1].c_str()))));
		else if (w.empty() && !item.cvar.empty()) setCvar(o, item.cvar, number(v));
		return Action::OptionsChanged;
	}
	if (item.type == Item::Bind) {
		int a = bindAction(item.bindCommand);
		if (a < 0) return Action::None;
		if (k == Key::Enter) capturing_ = a;
		else if (k == Key::Clear) { o.bindings.keys[size_t(a)].fill(Bindings::kNone); return Action::OptionsChanged; }
		return Action::None;
	}
	if (k == Key::Enter && !item.action.empty()) return run(item.action, item, e, o);
	return Action::None;
}

bool Menu::capture(int input, Options& o) {
	int a = capturing_;
	capturing_ = -1;
	if (a < 0 || input == Bindings::kNone) return false;
	o.bindings.bind(a, input);
	return true;
}

// ------------------------------------------------------------------ drawing
// The menu-only layout commands become plain ones (strings, fills) here.
std::string Menu::expand(const Engine& e, const Options& o, const Level& level, const Item& item, const std::string& layout) const {
	std::string out;
	auto w = words(layout);
	auto add = [&](const std::string& s) { out += s + " "; };
	auto str = [&](const std::string& s) { add("string " + quote(s)); };
	for (size_t i = 0; i < w.size(); i++) {
		const std::string& k = w[i];
		if (k == "drawsave" && i + 1 < w.size()) {
			std::string slot = slotName(atoi(w[++i].c_str()));
			Engine::SaveInfo info = e.saveInfo(slot);
			// sin.exe (0x44a680) shows the first 31 characters of the save's comment, which it
			// wrote as Quake II did: "%2i:%i%i %2i/%2i  " + the level's name, or
			// "ENTERING " + the name for the autosave.
			std::string label = slot == "autosave" ? "<AUTOSAVE: EMPTY>" : "<EMPTY>";
			if (info.exists) {
				int y = 0, mo = 0, d = 0, h = 0, mi = 0;
				char b[32] = "";
				if (slot == "autosave") label = "ENTERING " + info.title;
				else {
					if (sscanf(info.when.c_str(), "%d-%d-%d %d:%d", &y, &mo, &d, &h, &mi) == 5) snprintf(b, sizeof b, "%2i:%02i %2i/%2i  ", h, mi, mo, d);
					label = b + info.title;
				}
				if (label.size() > 31) label.resize(31);
			}
			str(label);
		} else if (k == "drawslider") {
			// Font characters 128 (left end), 129 (bar), 130 (right end) and 131 (the knob).
			float range = item.max > item.min ? (sliderValue(o, item) - item.min) / (item.max - item.min) : 0;
			std::string s(1, char(128));
			int knob = int(std::lround(range * 9));
			for (int j = 0; j < 10; j++) s += char(j == knob ? 131 : 129);
			s += char(130);
			add("rawstring " + quote(s));
		} else if (k == "drawlist" && i + 1 < w.size()) {
			auto opts = words(w[++i]);
			int chars = 8;
			float c[3] = {0.2f, 0.2f, 0.2f};
			for (size_t j = 0; j + 1 < opts.size(); j++) {
				if (opts[j] == "numchars") chars = atoi(opts[++j].c_str());
				else if (opts[j] == "red") c[0] = float(atof(opts[++j].c_str()));
				else if (opts[j] == "green") c[1] = float(atof(opts[++j].c_str()));
				else if (opts[j] == "blue") c[2] = float(atof(opts[++j].c_str()));
			}
			add("fill " + number(c[0]) + " " + number(c[1]) + " " + number(c[2]) + " 0.8 " + std::to_string(chars * 8) + " 8");
			int idx = listIndex(o, item);
			add("rawstring " + quote(idx < int(item.entries.size()) ? item.entries[size_t(idx)].label : ""));
		} else if (k == "drawbind") {
			int a = bindAction(item.bindCommand);
			std::string label = item.bindLabel;
			label.resize(std::max<size_t>(label.size(), 18), ' ');
			std::string keys = a < 0 ? "(not used)" : capturing_ == a ? "press a key or button" : o.bindings.describe(a);
			str(label + " " + (keys.empty() ? "???" : keys));
		} else if (k == "drawfield") {
			str(cvar(o, item.cvar));
		} else if (k == "cvarstring" && i + 1 < w.size()) {
			str(cvar(o, w[++i]));
		} else if (k == "fdate" && i + 1 < w.size()) {
			i++;
			char b[32];
			time_t now = time(nullptr);
			strftime(b, sizeof b, "%b %d %Y", localtime(&now));
			str(b);
		} else if (k == "time") {
			char b[16];
			time_t now = time(nullptr);
			strftime(b, sizeof b, "%H:%M", localtime(&now));
			str(b);
		} else {
			bool needsQuote = k.empty() || k.find_first_of(" \t") != std::string::npos;
			add(needsQuote ? quote(k) : k);
		}
	}
	(void)level;
	return out;
}

void Menu::draw(Renderer& r, const Engine& e, const Options& o, const View& v, float now) {
	now_ = now;
	ScreenText::clock = now;
	if (!isOpen()) return;
	if (!loaded_) const_cast<Menu*>(this)->load(e);
	float s = std::min(v.width / 640.f, v.height / 480.f);
	ScreenText::Area area = ScreenText::screenArea(v, s);
	float back[4] = {0, 0, 0, 0.6f};
	r.fillRect(0, 0, float(v.width), float(v.height), back, v);
	for (auto& g : global_) ScreenText::drawLayout(r, e, v, expand(e, o, Level(), Item(), g), area, s);
	auto lit = levels_.find(stack_.back().level);
	if (lit == levels_.end()) return;
	const Level& level = lit->second;
	int sel = stack_.back().selected;
	// sin.exe's parser (0x43c5cf): each stacked item moves the position down by its
	// height (8 for a line) plus padding, then is placed there (bottom-left), so the
	// first row is one step below the autoheight spot. yspace is a one-off drop
	// before it, which autoheight resets on every page that uses it.
	float step = 8 + level.padding;
	// Long stacks (the level select) scroll to keep the selection on screen,
	// above the frame's footer (oyt -400).
	int rows = std::max(1, int((400 + level.autoStart) / step)), autoCount = 0, selAuto = 0;
	for (size_t i = 0; i < level.items.size(); i++) {
		if (level.items[i].autoIndex >= 0) autoCount++;
		if (int(i) == sel && level.items[i].autoIndex >= 0) selAuto = level.items[i].autoIndex;
	}
	int first = autoCount > rows ? std::clamp(selAuto - rows / 2, 0, autoCount - rows) : 0;
	for (size_t i = 0; i < level.items.size(); i++) {
		const Item& item = level.items[i];
		bool on = int(i) == sel && selectable(item);
		std::string layout = on && !item.selected.empty() ? item.selected : item.layout;
		if (layout.empty()) continue;
		if (item.autoIndex >= 0) {
			int row = item.autoIndex - first;
			if (row < 0 || row >= rows) continue;
			layout = level.autoCommand + " " + number(level.autoStart - (row + 1) * step) + " " + layout;
		}
		ScreenText::drawLayout(r, e, v, expand(e, o, level, item, layout), area, s);
		if (on && help_ && !item.help.empty()) ScreenText::drawLayout(r, e, v, item.help, area, s);
	}
}

// Half a texel of conchars.tga (128x128): keeps filtering inside each 8x8 cell, so
// the neighbouring character's edge doesn't show as a thin line.
static const float kInset = 0.5f / 128;

void Menu::text(Renderer& r, const View& v, const std::string& s, float x, float y, float size, const float tint[4]) {
	for (unsigned char c : s) {
		if (c != ' ') {
			float u = (c % 16) / 16.f, w = (c / 16) / 16.f;
			r.drawPicRegion("pics/conchars.tga", x, y, size, size, u + kInset, w + kInset, u + 1 / 16.f - kInset, w + 1 / 16.f - kInset, v, tint);
		}
		x += size;
	}
}

void Menu::textBox(Renderer& r, const View& v, const std::string& s, float x, float bottom, float size, float alpha,
                   int style, size_t minCols, size_t minLines) {
	std::vector<std::string> lines(1);
	for (char c : s) { if (c == '\n') lines.emplace_back(); else lines.back() += c; }
	while (lines.size() < minLines) lines.emplace_back();
	size_t cols = minCols;
	for (auto& l : lines) cols = std::max(cols, l.size());
	float tint[4] = {1, 1, 1, alpha};
	float top = bottom - (lines.size() + 2) * size;
	auto cell = [&](int c, float cx, float cy) {
		float u = (c % 16) / 16.f, w = (c / 16) / 16.f;
		r.drawPicRegion("pics/conchars.tga", cx, cy, size, size, u + kInset, w + kInset, u + 1 / 16.f - kInset, w + 1 / 16.f - kInset, v, tint);
	};
	for (size_t row = 0; row < lines.size() + 2; row++) {
		int first = style == 2 ? 18 : 1;
		int base = first + (row == 0 ? 0 : row == lines.size() + 1 ? 6 : 3);
		for (size_t col = 0; col < cols + 2; col++)
			cell(base + (col == 0 ? 0 : col == cols + 1 ? 2 : 1), x + col * size, top + row * size);
	}
	for (size_t l = 0; l < lines.size(); l++) text(r, v, lines[l], x + size, top + (l + 1) * size, size, tint);
}


void Menu::drawMessage(Renderer& r, const View& v, float now) {
	if (now > messageUntil_ || message_.empty()) return;
	float s = std::max(1.f, std::floor(v.height / 480.f));
	float glyph = 8 * s * 1.5f;
	float alpha = std::min(1.f, (messageUntil_ - now) * 2);
	float tint[4] = {1, 0.85f, 0.5f, alpha};
	text(r, v, message_, (v.width - message_.size() * glyph) / 2, glyph * 3, glyph, tint);
}

} // namespace sinclient
