// SiN's single-player HUD. The original client drew it from a layout file in the
// game data, huds/hud01.hdh (huds/hud01.hdl at low resolutions), in the same
// layout language as the game's other screens plus HUD commands; this interprets
// that file. The meaning of each command was read from sin.exe's HUD code:
//  - if <stat> / ifpowerup <type> / ifdm, else (also "else if..."), endif
//  - fill r g b a w h (w/h may be screenwidth/screenheight), picn <pic>, pic <stat> (an image index),
//    string "text", fc r g b a (text colour), anim <frames> <prefix> (10 frames a second)
//  - hnum (health), anum (ammo), num <stat>: 16x24 digits, centred in a 3-digit field;
//    blue (num_*), or blinking red (anum_*) when health is 25 or less / ammo 5 or less
//    (red when health is 0; no ammo number at 0)
//  - smnum <stat>, clipammo: numbers in the console font
//  - hbar w h: health bar, green with the missing part red; rbar w h: total armour,
//    green with the missing part blue at half alpha; arbar <stat> w h: a 30% fill in
//    the pics/armordamage.tga colour for that armour piece (0-99)
//  - pickhealth / pickweap / pickarmor / pickitem <up|down|left|right>: recent pickups
//    whose icon starts p_ / w_ / a_ / i_, stacked that way, each fading over 4 s
//    with its amount in the icon's corner (placement of the amount is our choice)
//  - drawinv: the "floating inventory", icons of the items on a dead body the player
//    touches (svc_inventory: short count, then short icon index and short amount each;
//    sent again empty 0.4 s after the touching stops); each icon is drawn at the
//    position with its amount ("%d", console font) at the same corner, the next one
//    an icon's width to the right (sin.exe 0x4327f6)
//  - drawnotify, drawmessage: multiplayer and console text, not drawn
#pragma once
#include "../engine.h"
#include "renderer.h"
#include <string>
#include <vector>

namespace sinclient {

struct Pickup { int icon = 0, amount = 0; float until = 0; };

class Hud {
public:
	// hudFile: huds/<name>.hdh (hud01 bottom, hud02 top, hud03 left, hud04 right), the original menu's "HUD Layout".
	void draw(Renderer& r, const sinengine::Engine& e, const View& view, float realTime, const std::vector<Pickup>& pickups,
	          const std::string& hudFile = "hud01");

	// Reads this frame's svc_inventory messages (call before the messages are cleared).
	void parse(const sinengine::Engine& e);

private:
	struct Floating { int icon, amount; };
	std::vector<Floating> floating_;
	std::string floatingMap_;
	void load(const sinengine::Engine& e, bool lowRes, const std::string& name);
	void armorColor(const sinengine::Engine& e, int amount, float out[4]);
	std::vector<std::string> tokens_;
	bool loaded_ = false, lowRes_ = false;
	std::string file_;
	std::vector<float> armorRamp_; // pics/armordamage.tga: 100 colours, red (0) to green (99)
	bool rampLoaded_ = false;
};

} // namespace sinclient
