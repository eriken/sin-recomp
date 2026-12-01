// Player options, kept in config.txt next to the saves
// (~/Library/Application Support/SiN Recomp/config.txt).
#pragma once
#include "bindings.h"
#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>

namespace sinclient {

struct Options {
	float sensitivity = 0.15f;     // degrees per mouse count
	// Volumes 0..1; 1 = the original's defaults (music as loud as effects,
	// script dialogue a little louder).
	float musicVolume = 1.0f;
	float effectsVolume = 1.0f;
	float dialogVolume = 1.0f;
	int skill = 1;                 // 0 easy, 1 normal, 2 hard, 3 very hard (new games)
	bool invertMouse = false;
	bool subtitles = true;         // the game's "dialog" cvar: 3 (text and speech) or 2 (speech only)
	bool introMovies = false;      // launcher: Ritual logo and intro movie at start
	bool fullscreen = false;       // the menu's Video Mode Native (videoMode 4)
	int videoMode = 0;             // the menu's Video Mode: Default, Enhanced, Enhanced x2, x3 (a window), Native (full screen)
	bool musicOn = true;           // the original menu's "Music: Off/On" (s_music)
	int crosshair = 1;             // 0: none (the original's crosshair setting)
	std::string hudFile = "hud01"; // huds/<name>.hdh: bottom (hud01), top, left, right (hud02..04)
	int dialog = 3;                // the game's "dialog" cvar: 0 off, 1 text, 2 speech, 3 both (subtitles = 1 or 3)
	// Other settings of the original menu that have no effect here (mouse filter,
	// look spring, sound quality...), kept so the menu shows what was chosen.
	std::map<std::string, std::string> cvars;
	Bindings bindings;

	// The original's video settings kept in `cvars`: con_brightness (gamma =
	// 1.8 - b / 10, default 8 = 1.0). Its advanced ones aren't offered; the
	// port uses the best of each (see applyOptions in main_sdl.cpp).
	static std::string videoDefault(const std::string& n) {
		static const std::map<std::string, std::string> d = {{"con_brightness", "8"}};
		auto it = d.find(n);
		return it == d.end() ? "" : it->second;
	}
	std::string video(const std::string& n) const {
		auto it = cvars.find(n);
		return it != cvars.end() ? it->second : videoDefault(n);
	}
	// Pixels across the 3D view is drawn at: 800, then 50%, 75% and 100% more;
	// the height follows the window's shape, and the window's own size caps it.
	static constexpr int kNative = 4;
	static const char* videoModeName(int m) {
		static const char* names[] = {"Default", "Enhanced", "Enhanced x2", "Enhanced x3", "Native"};
		return names[std::clamp(m, 0, kNative)];
	}
	static int renderWidth(int m) {
		static const int widths[] = {800, 1200, 1400, 1600};
		return widths[std::clamp(m, 0, 3)];
	}

	static const char* skillName(int s) {
		static const char* names[] = {"Easy", "Normal", "Hard", "Very Hard"};
		return names[std::clamp(s, 0, 3)];
	}

	void load(const std::string& path) {
		std::ifstream f(path);
		std::string key, value;
		while (f >> key >> value) {
			float v = float(atof(value.c_str()));
			if (key == "sensitivity") sensitivity = std::clamp(v, 0.02f, 1.0f);
			else if (key == "music_volume") musicVolume = std::clamp(v, 0.f, 1 / 0.7f);
			else if (key == "effects_volume") effectsVolume = std::clamp(v, 0.f, 1 / 0.7f);
			else if (key == "dialog_volume") dialogVolume = std::clamp(v, 0.f, 1.f);
			else if (key == "skill") skill = std::clamp(int(v), 0, 3);
			else if (key == "invert_mouse") invertMouse = v != 0;
			else if (key == "subtitles") { subtitles = v != 0; if (!subtitles && dialog == 3) dialog = 2; }
			else if (key == "dialog") { dialog = std::clamp(int(v), 0, 3); subtitles = dialog == 1 || dialog == 3; }
			else if (key == "music") musicOn = v != 0;
			else if (key == "crosshair") crosshair = std::clamp(int(v), 0, 5);
			else if (key == "hud") hudFile = value;
			else if (key == "cvar") { std::string rest; std::getline(f, rest); size_t b = rest.find_first_not_of(" \t"); cvars[value] = b == std::string::npos ? "" : rest.substr(b); }
			else if (key == "intro_movies") introMovies = v != 0;
			else if (key == "fullscreen" && v != 0) videoMode = kNative;   // earlier versions' Full Screen
			else if (key == "video_mode") videoMode = std::max(videoMode == kNative ? kNative : 0, std::clamp(int(v), 0, kNative));
			else if (key.compare(0, 5, "bind_") == 0)
				for (int a = 0; a < Bindings::Count; a++)
					if (key.substr(5) == Bindings::id(a)) bindings.load(a, value == "none" ? "" : value);
		}
	}
	void save(const std::string& path) const {
		std::error_code ec;
		std::filesystem::create_directories(std::filesystem::path(path).parent_path(), ec);
		std::ofstream f(path);
		f << "sensitivity " << sensitivity << "\nmusic_volume " << musicVolume << "\neffects_volume " << effectsVolume << "\ndialog_volume " << dialogVolume
		  << "\nskill " << skill << "\ninvert_mouse " << (invertMouse ? 1 : 0) << "\nsubtitles " << (subtitles ? 1 : 0)
		  << "\nintro_movies " << (introMovies ? 1 : 0) << "\nvideo_mode " << videoMode << "\ndialog " << dialog
		  << "\nmusic " << (musicOn ? 1 : 0) << "\ncrosshair " << crosshair << "\nhud " << hudFile << "\n";
		for (auto& [k, v] : cvars) f << "cvar " << k << " " << v << "\n";
		for (int a = 0; a < Bindings::Count; a++) f << "bind_" << Bindings::id(a) << " " << bindings.save(a) << "\n";
	}
};

} // namespace sinclient
