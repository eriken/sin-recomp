// Using in-world computer terminals (SiN's "console" entities).
//
// Using a console makes the game send "use <consolename>" (svc_console_command);
// the client then owns the keyboard until the game sends "pku <consolename>"
// (Player::KickConsole), which follows "exitcon" (Esc) or damage. While at a
// console the client talks to the game with its console commands:
//   consolepos <number> <char>     type a character into the console's cmdline
//   consoleneg <number>            backspace
//   consolecmd <name> "<text>"     hand a line (or a menu item's value) to the
//                                  level script waiting on the console (coninput)
//   consoleret <number>            clear the cmdline after a line is entered
// Scripts give a console a menu file ("conmenufile"): header items and
// selectable items, each with a layout drawn normally, one drawn when selected
// and an action ("consolecmd 1"). The console's focus says whether keys move
// through that menu or type into the cmdline.
//
// The protocol is the game's; the presentation follows sin.exe's console code
// (white text, typed line in the bottom row with font glyph 10/11 as the cursor,
// highlighted menu items drawn as their selitem layout; see Renderer::updateConsoles).
// Scripts echo entered lines themselves.
#pragma once
#include "../engine.h"
#include <map>
#include <string>
#include <vector>

namespace sinclient {

class Terminal {
public:
	enum class Key { Up, Down, Enter, Backspace, Exit };

	// Reads "use"/"pku" from this frame's messages and follows each console's
	// text buffer. Call before the engine's messages are cleared.
	void update(sinengine::Engine& e, float now);
	bool active() const { return !active_.empty(); }
	void key(sinengine::Engine& e, Key k);
	void text(sinengine::Engine& e, const char* utf8);   // typed characters
	void reset() { active_.clear(); mirrors_.clear(); selection_.clear(); }

	// What a console's screen shows besides its layout.
	struct Screen {
		std::string text;                  // scrolling text (the game buffer)
		std::vector<std::string> menu;     // menu layouts, the selected item's highlight applied
		bool input = false;                // show the typed line
		std::string line;                  // typed line
		bool cursor = false;               // cursor visible (blinks while typing)
	};
	Screen screen(const sinengine::Engine& e, const std::string& name, float now) const;
	// The selectable actions of a console's current menu, in order ("consolecmd 1", ...),
	// empty when its keys type instead (for the test bot).
	std::vector<std::string> menuActions(const sinengine::Engine& e, const std::string& name) const;

private:
	struct MenuItem { std::string layout, selected, action; bool selectable = false; };
	struct Mirror { std::string text; int seenEnd = 0; float cleared = -2; bool init = false; };
	struct Selection { std::string file; float updated = -2; int item = 0; };

	const netconsole_t* find(const sinengine::Engine& e, const std::string& name, int* number = nullptr) const;
	const std::vector<MenuItem>& menu(const sinengine::Engine& e, const std::string& file) const;
	bool menuShown(const netconsole_t* con) const;
	bool menuFocus(const sinengine::Engine& e, const netconsole_t* con) const;
	int selectedItem(const sinengine::Engine& e, const netconsole_t* con) const;
	void sync(const sinengine::Engine& e);

	std::string active_, map_;
	std::map<std::string, Mirror> mirrors_;
	mutable std::map<std::string, Selection> selection_;
	mutable std::map<std::string, std::vector<MenuItem>> menus_;
};

} // namespace sinclient
