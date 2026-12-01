// Key bindings: which keys and mouse buttons do what. Up to two inputs per
// action; saved in config.txt as "bind_<action> <input>[,<input>]" with SDL's
// key names ("W", "Left Ctrl") and MOUSE1-5 / MWHEELUP / MWHEELDOWN.
// Esc (menu) and the testing keys F11/F12 are fixed and not listed here.
#pragma once
#include <SDL3/SDL.h>
#include <algorithm>
#include <array>
#include <string>
#include <vector>

namespace sinclient {

struct Bindings {
	enum Action {
		Forward, Back, Left, Right, Jump, Crouch, Walk, Fire, Use, NextWeapon, PrevWeapon,
		Weapon1, Weapon2, Weapon3, Weapon4, Weapon5, Weapon6, Weapon7, Weapon8, Weapon9,
		QuickSave, QuickLoad, MissionComputer, Mute,
		InvUse, InvPrev, InvNext, Count
	};
	// An input: a keyboard scancode, a mouse button (kMouse + 1..5) or the wheel.
	static constexpr int kMouse = 1000, kWheelUp = 2000, kWheelDown = 2001, kNone = -1;
	static constexpr int kMax = 2;
	std::array<std::array<int, kMax>, Count> keys;

	Bindings() { defaults(); }

	static const char* id(int a) {   // config names
		static const char* n[] = {"forward", "back", "left", "right", "jump", "crouch", "walk", "fire", "use", "nextweapon", "prevweapon",
		                          "weapon1", "weapon2", "weapon3", "weapon4", "weapon5", "weapon6", "weapon7", "weapon8", "weapon9",
		                          "quicksave", "quickload", "missioncomputer", "mute",
		                          "invuse", "invprev", "invnext"};
		return n[a];
	}
	static const char* label(int a) {   // menu names
		static const char* n[] = {"Move forward", "Move back", "Strafe left", "Strafe right", "Jump", "Crouch", "Walk", "Fire", "Use / reload",
		                          "Next weapon", "Previous weapon", "Fists", "Magnum", "Shotgun", "Assault rifle", "Chaingun", "Sniper rifle",
		                          "Rocket launcher", "Spider mines", "Pulse rifle", "Quicksave", "Quickload", "Mission computer", "Mute",
		                          "Use item", "Previous item", "Next item"};
		return n[a];
	}
	static std::array<int, kMax> defaultFor(int a) {
		auto k = [](SDL_Scancode s) { return int(s); };
		switch (a) {
		case Forward: return {k(SDL_SCANCODE_W), k(SDL_SCANCODE_UP)};
		case Back: return {k(SDL_SCANCODE_S), k(SDL_SCANCODE_DOWN)};
		case Left: return {k(SDL_SCANCODE_A), kNone};
		case Right: return {k(SDL_SCANCODE_D), kNone};
		case Jump: return {k(SDL_SCANCODE_SPACE), kNone};
		case Crouch: return {k(SDL_SCANCODE_LCTRL), k(SDL_SCANCODE_C)};
		case Walk: return {k(SDL_SCANCODE_LSHIFT), k(SDL_SCANCODE_RSHIFT)};
		case Fire: return {kMouse + 1, kNone};
		case Use: return {k(SDL_SCANCODE_E), kNone};
		case NextWeapon: return {kWheelDown, kNone};
		case PrevWeapon: return {kWheelUp, kNone};
		case QuickSave: return {k(SDL_SCANCODE_F5), kNone};
		case QuickLoad: return {k(SDL_SCANCODE_F9), kNone};
		case MissionComputer: return {k(SDL_SCANCODE_TAB), k(SDL_SCANCODE_M)};
		case Mute: return {k(SDL_SCANCODE_F10), kNone};
		// The original's default.cfg for these.
		case InvUse: return {k(SDL_SCANCODE_RETURN), kNone};
		case InvPrev: return {k(SDL_SCANCODE_LEFTBRACKET), kNone};
		case InvNext: return {k(SDL_SCANCODE_RIGHTBRACKET), kNone};
		default: break;
		}
		if (a >= Weapon1 && a <= Weapon9) return {k(SDL_Scancode(SDL_SCANCODE_1 + (a - Weapon1))), kNone};
		return {kNone, kNone};
	}
	void defaults() { for (int a = 0; a < Count; a++) keys[size_t(a)] = defaultFor(a); }

	static std::string name(int input) {
		if (input == kNone) return "";
		if (input == kWheelUp) return "MWHEELUP";
		if (input == kWheelDown) return "MWHEELDOWN";
		if (input > kMouse && input <= kMouse + 5) return "MOUSE" + std::to_string(input - kMouse);
		const char* n = SDL_GetScancodeName(SDL_Scancode(input));
		return n && *n ? n : "?";
	}
	static int parse(const std::string& s) {
		if (s == "MWHEELUP") return kWheelUp;
		if (s == "MWHEELDOWN") return kWheelDown;
		if (s.size() == 6 && s.compare(0, 5, "MOUSE") == 0 && s[5] >= '1' && s[5] <= '5') return kMouse + (s[5] - '0');
		SDL_Scancode sc = SDL_GetScancodeFromName(s.c_str());
		return sc == SDL_SCANCODE_UNKNOWN ? kNone : int(sc);
	}
	// For the config file: names joined by commas (spaces in key names kept as underscores).
	std::string save(int a) const {
		std::string out;
		for (int in : keys[size_t(a)]) {
			if (in == kNone) continue;
			std::string n = name(in);
			std::replace(n.begin(), n.end(), ' ', '_');
			out += (out.empty() ? "" : ",") + n;
		}
		return out.empty() ? "none" : out;
	}
	void load(int a, const std::string& value) {
		keys[size_t(a)] = {kNone, kNone};
		size_t slot = 0, p = 0;
		while (p <= value.size() && slot < kMax) {
			size_t c = value.find(',', p);
			std::string n = value.substr(p, c == std::string::npos ? std::string::npos : c - p);
			std::replace(n.begin(), n.end(), '_', ' ');
			int in = parse(n);
			if (in != kNone) keys[size_t(a)][slot++] = in;
			if (c == std::string::npos) break;
			p = c + 1;
		}
	}
	// For the menu: mouse and wheel in words.
	static std::string display(int input) {
		static const char* mouse[] = {"Left mouse", "Middle mouse", "Right mouse", "Mouse 4", "Mouse 5"};
		if (input == kWheelUp) return "Wheel up";
		if (input == kWheelDown) return "Wheel down";
		if (input > kMouse && input <= kMouse + 5) return mouse[input - kMouse - 1];
		return name(input);
	}
	std::string describe(int a) const {
		std::string out;
		for (int in : keys[size_t(a)]) if (in != kNone) out += (out.empty() ? "" : " or ") + display(in);
		return out.empty() ? "--" : out;
	}

	// Binds an input to an action as its first key (the old first moves to second),
	// taking it away from any other action.
	void bind(int a, int input) {
		for (auto& ks : keys) for (int& k : ks) if (k == input) k = kNone;
		auto& ks = keys[size_t(a)];
		ks[1] = ks[0] == input ? ks[1] : ks[0];
		ks[0] = input;
		for (auto& other : keys) if (other[0] == kNone) std::swap(other[0], other[1]);
	}
	// Which action an input triggers, or -1.
	int action(int input) const {
		for (int a = 0; a < Count; a++) for (int k : keys[size_t(a)]) if (k == input && k != kNone) return a;
		return -1;
	}
	// Held: any of the action's keys or mouse buttons is down.
	bool held(int a, const bool* keyboard, SDL_MouseButtonFlags mouse) const {
		for (int k : keys[size_t(a)]) {
			if (k >= 0 && k < SDL_SCANCODE_COUNT && keyboard[k]) return true;
			if (k > kMouse && k <= kMouse + 5 && (mouse & SDL_BUTTON_MASK(k - kMouse))) return true;
		}
		return false;
	}
};

} // namespace sinclient
