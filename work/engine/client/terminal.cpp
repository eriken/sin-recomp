#include "terminal.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <sstream>

using namespace sinengine;

namespace sinclient {

static const int kSvcConsoleCommand = 6;   // g_local.h
static const int kSpawnMenu = 4;           // console spawnflags: SCROLL 2, MENU 4

const netconsole_t* Terminal::find(const Engine& e, const std::string& name, int* number) const {
	if (!e.game || !e.game->consoles) return nullptr;
	for (int i = 1; i <= e.game->num_consoles; i++) {
		auto* c = (const netconsole_t*)((const char*)e.game->consoles + size_t(e.game->console_size) * i);
		if (c->inuse && name == c->s.console_name) {
			if (number) *number = i;
			return c;
		}
	}
	return nullptr;
}

// Menu files: "headeritem", "menuitem", "selitem" and "actionitem" each take a
// quoted string (layouts escape their own quotes as \"); "enditem" closes an
// item. In-world menus have a single "menulevel".
const std::vector<Terminal::MenuItem>& Terminal::menu(const Engine& e, const std::string& file) const {
	auto it = menus_.find(file);
	if (it != menus_.end()) return it->second;
	std::vector<MenuItem>& items = menus_[file];
	Bytes data;
	if (file.empty() || !e.fs.read(FileSystem::normalize(file), data)) return items;
	std::string s(data.begin(), data.end());
	MenuItem item;
	bool open = false;
	size_t i = 0;
	auto quoted = [&]() {
		std::string out;
		while (i < s.size() && (s[i] == ' ' || s[i] == '\t')) i++;
		if (i >= s.size() || s[i] != '"') return out;
		for (i++; i < s.size() && s[i] != '"' && s[i] != '\n'; i++) {
			if (s[i] == '\\' && i + 1 < s.size() && s[i + 1] == '"') { out += '"'; i++; }
			else out += s[i];
		}
		i++;
		return out;
	};
	while (i < s.size()) {
		if (s.compare(i, 2, "//") == 0) { while (i < s.size() && s[i] != '\n') i++; continue; }
		if (!isalpha((unsigned char)s[i])) { i++; continue; }
		size_t start = i;
		while (i < s.size() && isalpha((unsigned char)s[i])) i++;
		std::string word = s.substr(start, i - start);
		// A few files run "enditem" into the next keyword ("enditemmenulevel").
		if (word.compare(0, 7, "enditem") == 0) {
			if (open) items.push_back(item);
			item = MenuItem();
			open = false;
			i = start + 7;
		} else if (word == "headeritem") { item = MenuItem(); item.layout = quoted(); open = true; }
		else if (word == "menuitem") { item = MenuItem(); item.layout = quoted(); item.selectable = true; open = true; }
		else if (word == "selitem") item.selected = quoted();
		else if (word == "actionitem") item.action = quoted();
		else while (i < s.size() && s[i] != '\n') i++;   // menulevel, slideritem, ...
	}
	if (open) items.push_back(item);
	return items;
}

bool Terminal::menuShown(const netconsole_t* con) const {
	return con->s.menu_file[0] && ((con->s.spawnflags & kSpawnMenu) || con->s.menuactive);
}

// Keys move through the menu when the console's focus is on it and it has
// something to select; otherwise they type into the cmdline.
bool Terminal::menuFocus(const Engine& e, const netconsole_t* con) const {
	if (!menuShown(con) || con->s.focus != MENU3D) return false;
	for (auto& item : menu(e, con->s.menu_file))
		if (item.selectable) return true;
	return false;
}

// The highlighted item (index into the menu), back on the first selectable
// item whenever the script loads a menu file.
int Terminal::selectedItem(const Engine& e, const netconsole_t* con) const {
	const auto& items = menu(e, con->s.menu_file);
	Selection& sel = selection_[con->s.console_name];
	if (sel.file != con->s.menu_file || sel.updated != con->s.menufile_update_time) {
		sel.file = con->s.menu_file;
		sel.updated = con->s.menufile_update_time;
		sel.item = -1;
		for (size_t i = 0; i < items.size(); i++)
			if (items[i].selectable) { sel.item = int(i); break; }
	}
	return sel.item;
}

// The client's copy of each console's text, read from the game's circular
// buffer by absolute index (as the original client received it over the network).
void Terminal::sync(const Engine& e) {
	if (!e.game || !e.game->conbuffers) return;
	for (int n = 1; n <= e.game->num_consoles; n++) {
		auto* con = (const netconsole_t*)((const char*)e.game->consoles + size_t(e.game->console_size) * n);
		if (!con->inuse) continue;
		auto* buf = (const netconbuffer_t*)((const char*)e.game->conbuffers + size_t(e.game->conbuffer_size) * n);
		Mirror& m = mirrors_[con->s.console_name];
		auto range = [&](int count) {
			std::string out;
			int len = (buf->s.end - buf->s.start + MAX_BUFFER_LENGTH) % MAX_BUFFER_LENGTH;
			count = std::min(count, len);
			for (int i = (buf->s.end - count + MAX_BUFFER_LENGTH) % MAX_BUFFER_LENGTH; i != buf->s.end; i = (i + 1) % MAX_BUFFER_LENGTH)
				out += buf->s.buffer[i];
			return out;
		};
		if (!m.init || m.cleared != con->s.cleared_console_time || buf->s.end_index < m.seenEnd) {
			m.text = range(MAX_BUFFER_LENGTH);
			m.init = true;
			m.cleared = con->s.cleared_console_time;
		} else if (buf->s.end_index > m.seenEnd) {
			m.text += range(buf->s.end_index - m.seenEnd);
		}
		m.seenEnd = buf->s.end_index;
		if (m.text.size() > 4 * MAX_BUFFER_LENGTH) m.text.erase(0, m.text.size() - 2 * MAX_BUFFER_LENGTH);
	}
}

void Terminal::update(Engine& e, float) {
	if (map_ != e.world.name) { map_ = e.world.name; reset(); }
	for (const NetMessage& m : e.messages) {
		if (m.data.size() < 2 || m.data[0] != kSvcConsoleCommand) continue;
		std::string cmd((const char*)&m.data[1], strnlen((const char*)&m.data[1], m.data.size() - 1));
		std::istringstream in(cmd);
		std::string word, name;
		in >> word >> name;
		if (word == "use" && find(e, name)) active_ = name;
		else if (word == "pku" && name == active_) active_.clear();
	}
	if (!active_.empty() && !find(e, active_)) active_.clear();
	sync(e);
}

void Terminal::key(Engine& e, Key k) {
	int number = 0;
	const netconsole_t* con = find(e, active_, &number);
	if (!con) { active_.clear(); return; }
	if (k == Key::Exit) { e.clientCommand("exitcon"); active_.clear(); return; }   // the game answers with "pku"
	std::string name = con->s.console_name;
	if (menuFocus(e, con)) {
		const auto& items = menu(e, con->s.menu_file);
		int cur = selectedItem(e, con);
		if (k == Key::Up || k == Key::Down) {
			int n = int(items.size()), step = k == Key::Up ? -1 : 1;
			for (int i = 1; i <= n; i++) {
				int j = ((cur + step * i) % n + n) % n;
				if (items[size_t(j)].selectable) { selection_[name].item = j; break; }
			}
		} else if (k == Key::Enter && cur >= 0) {
			std::string action = items[size_t(cur)].action;
			if (action.compare(0, 10, "consolecmd") == 0) {
				std::string value = action.substr(10);
				value.erase(0, value.find_first_not_of(" \t"));
				e.clientCommand("consolecmd " + name + " \"" + value + "\"");
			} else if (!action.empty()) {
				e.clientCommand(action);
			}
		}
		return;
	}
	if (k == Key::Backspace) e.clientCommand("consoleneg " + std::to_string(number));
	else if (k == Key::Enter) {
		std::string line = con->s.linepos > 1 ? std::string(con->s.cmdline + 1, strnlen(con->s.cmdline + 1, MAXCMDLINE - 1)) : "";
		e.clientCommand("consolecmd " + name + " \"" + line + "\"");
		e.clientCommand("consoleret " + std::to_string(number));
	}
}

void Terminal::text(Engine& e, const char* utf8) {
	int number = 0;
	const netconsole_t* con = find(e, active_, &number);
	if (!con || menuFocus(e, con)) return;
	for (const char* p = utf8; *p; p++) {
		unsigned char c = (unsigned char)*p;
		if (c < 32 || c > 126 || c == '"') continue;   // the cmdline is plain ASCII
		e.clientCommand("consolepos " + std::to_string(number) + " " + std::to_string(int(c)));
	}
}

std::vector<std::string> Terminal::menuActions(const Engine& e, const std::string& name) const {
	std::vector<std::string> out;
	const netconsole_t* con = find(e, name);
	if (!con || !menuFocus(e, con)) return out;
	for (auto& item : menu(e, con->s.menu_file))
		if (item.selectable) out.push_back(item.action);
	return out;
}

Terminal::Screen Terminal::screen(const Engine& e, const std::string& name, float now) const {
	Screen out;
	const netconsole_t* con = find(e, name);
	if (!con) return out;
	auto m = mirrors_.find(name);
	if (m != mirrors_.end()) out.text = m->second.text;
	if (menuShown(con)) {
		const auto& items = menu(e, con->s.menu_file);
		int sel = selectedItem(e, con);
		bool focus = menuFocus(e, con);
		for (size_t i = 0; i < items.size(); i++)
			out.menu.push_back(focus && int(i) == sel && !items[i].selected.empty() ? items[i].selected : items[i].layout);
	}
	bool here = active_ == name;
	out.input = (here && !menuFocus(e, con)) || con->s.linepos > 1;
	if (out.input) out.line = con->s.linepos > 1 ? std::string(con->s.cmdline + 1, strnlen(con->s.cmdline + 1, MAXCMDLINE - 1)) : "";
	out.cursor = here && out.input && std::fmod(now, 0.6f) < 0.35f;
	return out;
}

} // namespace sinclient
