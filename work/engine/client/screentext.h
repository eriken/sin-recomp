// On-screen text the game sends, and SiN's layout language that most of it uses.
//  - svc_console_command (6) strings: "dia <icon> \"text\"" dialogue subtitles,
//    "pl <icon> <amount>" pickups, "spr <time> <text>" script prints,
//    "fi/fo <time> r g b" fades;
//  - gi.centerprintf layouts ("jcx yv 20 string \"This door is jammed.\"");
//  - the mission computer: the "missioncon" console's layout, shown while the
//    game sets DRAW_MISSIONCPU (the player's "showinfo" command toggles it).
// The client that interpreted all this was never released; the layout commands
// and their meaning are reconstructed from how the game and scripts use them.
#pragma once
#include "../engine.h"
#include "renderer.h"
#include "hud.h"
#include <deque>
#include <string>
#include <vector>

namespace sinclient {

class ScreenText {
public:
	void parse(sinengine::Engine& e, float now);   // reads messages and centerPrints (call before they're cleared)
	void draw(Renderer& r, const sinengine::Engine& e, const View& v, float now);
	void clearFade() { fade_ = Fade(); }   // "con_clearfade"
	const std::vector<Pickup>& pickups() const { return pickups_; }   // "pl" notices, drawn by the HUD

	// End-of-level screen ("imf <layouts/...>" + "iml <objectives>"): shown as the
	// next level loads, game paused, until the player presses a key.
	bool intermissionActive() const { return intermission_.active; }
	bool dismissIntermission(float now);   // false while it has only just appeared
	void drawIntermission(Renderer& r, const sinengine::Engine& e, const View& v);

	// Where a layout is drawn: its area (screen or console panel) and the frame
	// that o* commands use, in screen pixels.
	struct Area { float cx, cy, left, top, right, bottom, frameLeft, frameTop, frameRight, frameBottom; };
	static Area screenArea(const View& v, float frameScale);
	// Clocks for the menu's timed commands (seconds): now, when the menu screen
	// opened ("fade" fades in from it) and when the selection last changed
	// ("type 1" types the next string out from it).
	static inline float clock = 0, opened = -1e9f, typed = -1e9f;
	// Characters typed out ("type 1") since the app last played sin.exe's
	// "menu_type" click for them (one a non-space character).
	static inline int typeClicks = 0;
	// Draws a layout string; `scale` is screen pixels per layout unit.
	static void drawLayout(Renderer& r, const sinengine::Engine& e, const View& v, const std::string& layout, const Area& area,
	                       float scale, float alpha = 1, int maxChars = -1,   // maxChars: typewriter effect
	                       float glyphSize = 0);   // text height in pixels (0: 8 layout units)

private:
	struct Timed { std::string text; int icon = 0; int amount = 0; float until = 0, start = 0; };
	Timed dialog_, center_;   // center_: centerprints and "spr" captions share sin.exe's one maincon layout
	std::vector<Pickup> pickups_;
	struct Fade { float r = 0, g = 0, b = 0, from = 0, to = 0, start = 0, time = 0; } fade_;
	std::string map_;
	struct Intermission { bool active = false; std::string file, extra; float shown = 0; } intermission_;
};

} // namespace sinclient
