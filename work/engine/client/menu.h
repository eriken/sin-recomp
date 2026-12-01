// The original game menu: menus/main.mnu from the game data, the script sin.exe
// ran on its "maincon" console. It defines a global layout (the frame art, the
// animated SiN logo, date and time) and menu levels of items: pictures and
// strings drawn with SiN's layout language (normal, and "selitem" when
// highlighted, with a blinking cursor), lists and sliders bound to settings,
// key bindings, and actions (pushmenu, popmenu, stuffcmd, function loadgame...).
// Settings named by the original's cvars (s_volume, sensitivity, m_pitch,
// dialog, crosshair, cl_hudfile...) map onto Options; ones with no meaning
// here are remembered but have no effect. Multiplayer and the video driver
// screens are not available; View Demos is removed. One addition: a level select on the
// single-player skill screen (for testing and replaying levels).
#pragma once
#include "../engine.h"
#include "options.h"
#include "renderer.h"
#include <map>
#include <string>
#include <vector>

namespace sinclient {

class Menu {
public:
	enum class Action { None, Resume, Save, Load, NewGame, OptionsChanged, VideoChanged, Quit };   // VideoChanged: Apply Changes (window)
	enum class Key { Up, Down, Left, Right, Enter, Back, Clear, Help };   // Clear: Backspace (clears a binding), Help: F1

	int selectedIndex() const { return stack_.empty() ? -1 : stack_.back().selected; }   // testing
	bool isOpen() const { return !stack_.empty(); }
	void open() { stack_.clear(); push("main"); }
	void openLoad() { stack_.clear(); push("main"); push("loadgame"); }   // after the player dies (menu_loadgame); Esc: the main menu
	void close() { stack_.clear(); capturing_ = -1; }
	// Testing (SIN_TEST_MENU): the main menu with `level` opened on top.
	void openAt(const sinengine::Engine& e, const std::string& level) {
		if (!loaded_) load(e);
		open();
		if (level == "levelselect") ensureLevels(e);
		if (level != "main" && levels_.count(level)) push(level);
	}
	Action key(Key k, const sinengine::Engine& e, Options& options);
	// A key binding waiting for its key (the app sends the next input to
	// capture(); Bindings::kNone cancels). Returns true when a binding changed.
	bool capturing() const { return capturing_ >= 0; }
	bool capture(int input, Options& options);
	const std::string& slot() const { return slot_; }       // Save/Load
	const std::string& newGameMap() const { return map_; }  // NewGame
	void draw(Renderer& r, const sinengine::Engine& e, const Options& options, const View& v, float now);

	// Short message at the top of the screen (saved, loaded, errors, the
	// original's centerprints).
	void notify(const std::string& text, float now) { message_ = text; messageUntil_ = now + 2.5f; }
	// sin.exe's menu sounds asked for since the last call (global aliases
	// menu_in, menu_move, menu_out: opening a screen, moving, going back).
	std::vector<std::string> takeSounds() { std::vector<std::string> s; s.swap(sounds_); return s; }
	void drawMessage(Renderer& r, const View& v, float now);

	// Text in SiN's console font; size is the glyph height in pixels.
	static void text(Renderer& r, const View& v, const std::string& s, float x, float y, float size, const float tint[4] = nullptr);
	// Text in a frame made of the font's box characters, as the original's
	// dialogue and "boxtext" (Quake II's text box). x, bottom: the frame's
	// bottom-left corner; lines split at '\n'. style 1: characters 1-9 (blue
	// frame: dialogue, boxtext); style 2: characters 18-26 (purple frame: box,
	// boxstring). minCols/minLines: an empty box ("box w h").
	static void textBox(Renderer& r, const View& v, const std::string& s, float x, float bottom, float size, float alpha = 1,
	                    int style = 1, size_t minCols = 0, size_t minLines = 0);
	// Save slots as the original numbered them: 0 is the autosave written on
	// every level change (load only), 1-9 the player's.
	static std::string slotName(int number) { return number == 0 ? "autosave" : "slot" + std::to_string(number); }
	static std::string slotLabel(const std::string& slot);

private:
	struct Entry { std::string label, command; };
	struct Item {
		enum Type { Header, Plain, List, Slider, Bind, Field } type = Header;
		std::string layout, selected, help, action, local;
		int helpLines = 0;
		std::string cvar;                 // list, slider, field
		std::vector<Entry> entries;       // list
		int listDefault = 0;
		float min = 0, max = 1, def = 0, steps = 10;   // slider
		std::string bindCommand, bindLabel;            // bind
		int autoIndex = -1;               // placed by the level's autoheight
	};
	struct Level {
		std::vector<Item> items;
		std::string autoCommand;   // "autoheight oyt -140": items stacked from there
		float autoStart = 0, yspace = 0, padding = 0;
		bool autoheight = false;
		int start = -1;            // item selected on opening (else the first selectable)
	};
	void load(const sinengine::Engine& e);
	void push(const std::string& level);
	int firstSelection(const std::string& level) const;   // the item selected when a level opens
	bool selectable(const Item& item) const { return item.type != Item::Header; }
	std::string expand(const sinengine::Engine& e, const Options& o, const Level& level, const Item& item, const std::string& layout) const;
	Action run(const std::string& action, const Item& item, const sinengine::Engine& e, Options& o);
	Action console(const std::string& commands, Options& o);
	std::string cvar(const Options& o, const std::string& name) const;
	void setCvar(Options& o, const std::string& name, const std::string& value);
	int listIndex(const Options& o, const Item& item) const;
	float sliderValue(const Options& o, const Item& item) const;
	int bindAction(const std::string& command) const;
	void ensureLevels(const sinengine::Engine& e);

	bool loaded_ = false;
	std::vector<std::string> global_;
	std::map<std::string, Level> levels_;
	struct Place { std::string level; int selected = 0; };
	std::vector<Place> stack_;
	std::map<std::string, int> listMemory_;   // lists not tied to a setting
	int capturing_ = -1;                      // binding action waiting for a key
	bool help_ = false;
	float now_ = 0;
	std::string slot_, map_;
	std::vector<sinengine::Engine::Level> levels;   // story order, for the level select
	std::string message_;
	float messageUntil_ = 0;
	std::vector<std::string> sounds_;
};

} // namespace sinclient
