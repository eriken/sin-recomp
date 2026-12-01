#include "screentext.h"
#include "menu.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <sstream>

using namespace sinengine;

namespace sinclient {

static const int kSvcConsoleCommand = 6;   // g_local.h

// Splits on spaces, keeping "quoted strings" (quotes removed) as one token.
static std::vector<std::string> tokens(const std::string& s) {
	std::vector<std::string> out;
	size_t i = 0;
	while (i < s.size()) {
		while (i < s.size() && isspace((unsigned char)s[i])) i++;
		if (i >= s.size()) break;
		std::string t;
		if (s[i] == '"') {
			for (i++; i < s.size() && s[i] != '"'; i++) t += s[i];
			i++;
			out.push_back(t);
			continue;
		}
		while (i < s.size() && !isspace((unsigned char)s[i])) t += s[i++];
		out.push_back(t);
	}
	return out;
}

static std::string imageName(const Engine& e, int index) {
	if (index <= 0 || index >= MAX_IMAGES) return "";
	const std::string& n = e.configstrings[CS_IMAGES + index];
	return n.empty() ? "" : "pics/" + n + ".tga";
}

void ScreenText::parse(Engine& e, float now) {
	if (map_ != e.world.name) { map_ = e.world.name; dialog_ = center_ = Timed(); pickups_.clear(); }
	pickups_.erase(std::remove_if(pickups_.begin(), pickups_.end(), [&](const Pickup& p) { return now >= p.until; }), pickups_.end());
	for (const NetMessage& m : e.messages) {
		if (m.data.size() < 2 || m.data[0] != kSvcConsoleCommand) continue;
		std::string cmd((const char*)&m.data[1], strnlen((const char*)&m.data[1], m.data.size() - 1));
		auto t = tokens(cmd);
		if (t.empty()) continue;
		if (t[0] == "dia" && t.size() >= 3) {
			// As sin.exe: 0.7 s a word, at least 6 words' worth; the next line
			// replaces the current one.
			int words = 1 + int(std::count(t[2].begin(), t[2].end(), ' '));
			dialog_ = {t[2], atoi(t[1].c_str()), 0, now + std::max(6, words) * 0.7f};
		} else if (t[0] == "pl" && t.size() >= 3) {
			// Only real pickups: not the starting loadout handed over as a level
			// begins, and not while the HUD is hidden (cutscenes).
			const edict_t* player = e.edict(1);
			bool hudShown = player->client && (player->client->ps.stats[STAT_LAYOUTS] & DRAW_STATS);
			printf("pickup: %s x%s at %.1f%s\n", imageName(e, atoi(t[1].c_str())).c_str(), t[2].c_str(), e.time,
			       e.time < 1.0f || !hudShown ? " (not shown)" : "");
			if (e.time < 1.0f || !hudShown) continue;
			// The original kept 15, each shown for 4 seconds.
			if (pickups_.size() < 15) pickups_.push_back({atoi(t[1].c_str()), atoi(t[2].c_str()), now + 4});
		} else if (t[0] == "spr" && t.size() >= 3) {
			// "spr <time> <layout>": a timed layout (the opening caption), maybe typed out.
			size_t at = cmd.find(t[1]) + t[1].size();
			center_ = {cmd.substr(at), 0, 0, now + float(atof(t[1].c_str())), now};
		} else if (t[0] == "imf" && t.size() >= 2) {
			// The intermission layout file, high-resolution version preferred.
			Bytes data;
			std::string base = FileSystem::normalize(t[1]);
			if (e.fs.read(base + ".imh", data) || e.fs.read(base + ".iml", data)) {
				std::string text(data.begin(), data.end()), clean;
				std::istringstream lines(text);
				std::string line;
				while (std::getline(lines, line)) {
					size_t c = line.find("//");
					clean += (c == std::string::npos ? line : line.substr(0, c)) + "\n";
				}
				intermission_.file = clean;
				intermission_.active = true;
				intermission_.shown = now;
			}
		} else if (t[0] == "iml") {
			intermission_.extra = cmd.size() > 4 ? cmd.substr(4) : "";
		} else if ((t[0] == "fo" || t[0] == "fi") && t.size() >= 5) {
			// fo: fade to the colour over time and hold; fi: fade in from it.
			float current = fade_.time > 0 ? fade_.from + (fade_.to - fade_.from) * std::clamp((now - fade_.start) / fade_.time, 0.f, 1.f) : fade_.to;
			fade_ = {float(atof(t[2].c_str())), float(atof(t[3].c_str())), float(atof(t[4].c_str())),
			         t[0] == "fo" ? current : 1.f, t[0] == "fo" ? 1.f : 0.f, now, std::max(0.01f, float(atof(t[1].c_str())))};
		}
	}
	for (const std::string& c : e.centerPrints) center_ = {c, 0, 0, now + 2.5f, now};   // scr_centertime 2.5
	e.centerPrints.clear();
}

// SiN layouts are y-up and every item is anchored at its bottom-left corner
// (a fill at "oyt -180" with height 168 sits above that point). x*/y* commands
// work in the area (screen or console panel): xv/yv from its centre, xl/xr and
// yt/yb from its edges, inward for the usual signs (xr -90, yt -32, yb 12).
// o* commands do the same in a centred 640x480 frame (intermission screens).
void ScreenText::drawLayout(Renderer& r, const Engine& e, const View& v, const std::string& layout, const Area& a, float scale,
                            float alpha, int maxChars, float glyphSize) {
	auto t = tokens(layout);
	int budget = maxChars;
	float x = a.cx, y = a.cy, glyph = glyphSize > 0 ? glyphSize : 8 * scale;   // y: screen y of the next item's bottom edge
	float color[4] = {1, 1, 1, alpha};
	enum { None, Left, Right, Center } justX = None;
	enum { NoneY, Top, Bottom, Middle } justY = NoneY;
	float rightMargin = 0;
	bool cursor = false, typeNext = false;   // sin.exe "cursor" (toggles) and "type 1" (the next string)
	auto num = [&](size_t& i) { return i + 1 < t.size() ? float(atof(t[++i].c_str())) : 0.f; };
	auto isNum = [&](size_t i) { return i < t.size() && (isdigit((unsigned char)t[i][0]) || t[i][0] == '-' || t[i][0] == '.'); };
	// Top-left corner on screen for an item of size w x h at the current position.
	auto place = [&](float w, float h, float& px, float& py) {
		px = justX == Center ? (a.left + a.right) / 2 - w / 2 : justX == Left ? a.left : justX == Right ? a.right - rightMargin - w : x;
		py = justY == Middle ? (a.top + a.bottom) / 2 - h / 2 : justY == Top ? a.top : justY == Bottom ? a.bottom - h : y - h;
		justX = None; justY = NoneY; rightMargin = 0;
	};
	bool raw = false;   // "rawstring": no cursor or typing (the menu's slider and list values)
	auto text = [&](std::string str, float size, bool box) {
		if (typeNext) {   // typed out at 10 characters a second (sin.exe), a click a character
			typeNext = false;
			size_t n = std::min(str.size(), size_t(std::max(0.f, (clock - typed) * 10)));
			static float lastStart = -1;
			static size_t lastCount = 0;
			if (lastStart != typed) { lastStart = typed; lastCount = 0; }
			for (size_t c = lastCount; c < n; c++) typeClicks += str[c] != ' ' && str[c] != '\n';
			lastCount = std::max(lastCount, n);
			str.resize(n);
		}
		if (budget >= 0) { int n = int(str.size()); str.resize(std::min<size_t>(str.size(), size_t(std::max(0, budget)))); budget -= n; }
		std::vector<std::string> lines(1);   // real newlines or the characters \n
		for (size_t c = 0; c < str.size(); c++) {
			if (str[c] == '\n') lines.emplace_back();
			else if (str[c] == '\\' && c + 1 < str.size() && str[c + 1] == 'n') { lines.emplace_back(); c++; }
			else lines.back() += str[c];
		}
		size_t widest = 0;
		for (auto& l : lines) widest = std::max(widest, l.size());
		float lineH = size * 1.25f, px, py;
		if (box) {   // the font's text box, as sin.exe's boxtext
			std::string joined;
			for (size_t l = 0; l < lines.size(); l++) joined += (l ? "\n" : "") + lines[l];
			float h = (lines.size() + 2) * size;
			place((widest + 2) * size, h, px, py);
			Menu::textBox(r, v, joined, px, py + h, size, alpha);
			return;
		}
		place(widest * size, (lines.size() - 1) * lineH + size, px, py);
		for (size_t l = 0; l < lines.size(); l++) Menu::text(r, v, lines[l], px, py + l * lineH, size, color);
		// sin.exe's menu cursor: font glyph 13 one character left of the string,
		// shown two thirds of every 0.3 s.
		if (cursor && !raw && int(clock * 10) % 3 != 0) Menu::text(r, v, std::string(1, char(13)), px - size, py, size, color);
	};
	for (size_t i = 0; i < t.size(); i++) {
		const std::string& k = t[i];
		if (k == "xv") x = a.cx + num(i) * scale;
		else if (k == "yv") y = a.cy - num(i) * scale;
		else if (k == "xl") x = a.left + num(i) * scale;
		else if (k == "xr") { float n = num(i); x = a.right + (n <= 0 ? n : -n) * scale; }
		else if (k == "yt") { float n = num(i); y = a.top - (n <= 0 ? n : -n) * scale; }
		else if (k == "yb") { float n = num(i); y = a.bottom - (n >= 0 ? n : -n) * scale; }
		else if (k == "oxl") x = a.frameLeft + num(i) * scale;
		else if (k == "oxr") { float n = num(i); x = a.frameRight + (n <= 0 ? n : -n) * scale; }
		else if (k == "oyt") { float n = num(i); y = a.frameTop - (n <= 0 ? n : -n) * scale; }
		else if (k == "oyb") y = a.frameBottom - num(i) * scale;
		else if (k == "jcx") justX = Center;
		else if (k == "jcy") justY = Middle;
		else if (k == "jl") justX = Left;
		else if (k == "jr") { justX = Right; if (isNum(i + 1)) rightMargin = num(i) * scale; }
		else if (k == "jt") justY = Top;
		else if (k == "jb") justY = Bottom;
		else if (k == "type") { if (i + 1 < t.size() && t[++i] != "0") typeNext = true; }   // "type 1": the next string typed out
		else if (k == "cursor") cursor = !cursor;
		else if (k == "fade" || k == "fadein") {   // sin.exe: alpha rises a third a second from the screen opening, up to the value
			float target = num(i);
			alpha = std::min(target, std::max(0.f, (clock - opened) / 3));
		} else if (k == "anim" && i + 2 < t.size()) {   // "anim <frames> <prefix>": pics/<prefix>1.. at 10 a second
			int frames = std::max(1, int(num(i)));
			std::string name = "pics/" + t[++i] + std::to_string(int(clock * 10) % frames + 1) + ".tga";
			int w = 0, h = 0;
			if (!r.picSize(name, w, h)) continue;
			float px, py;
			place(w * scale, h * scale, px, py);
			float tint[4] = {1, 1, 1, alpha};
			r.drawPic(name, px, py, w * scale, h * scale, v, tint);
		}
		else if (k == "fc") { for (int c = 0; c < 4; c++) color[c] = num(i); color[3] *= alpha; }
		else if (k == "fullfill") { float c[4]; for (int j = 0; j < 4; j++) c[j] = num(i); c[3] *= alpha; r.fillRect(0, 0, float(v.width), float(v.height), c, v); }
		else if (k == "fill") {
			float c[4]; for (int j = 0; j < 4; j++) c[j] = num(i); c[3] *= alpha;
			float w = num(i) * scale, h = num(i) * scale, px, py;
			place(w, h, px, py);
			r.fillRect(px, py, w, h, c, v);
		} else if (k == "border" || k == "loadbar") {
			float w = num(i) * scale, h = num(i) * scale, px, py, th = std::max(1.f, scale);
			place(w, h, px, py);
			if (k == "loadbar") { r.fillRect(px, py, w, h, color, v); continue; }   // loading is instant here: a full bar
			r.fillRect(px, py, w, th, color, v); r.fillRect(px, py + h - th, w, th, color, v);
			r.fillRect(px, py, th, h, color, v); r.fillRect(px + w - th, py, th, h, color, v);
		} else if (k == "box") {   // "box w h": an empty purple frame w x h characters inside
			size_t w = size_t(std::max(0.f, num(i))), h = size_t(std::max(0.f, num(i)));
			float px, py, bh = (h + 2) * glyph;
			place((w + 2) * glyph, bh, px, py);
			Menu::textBox(r, v, "", px, py + bh, glyph, alpha, 2, w, h);
		} else if (k == "boxstring" && i + 1 < t.size()) {   // text in the purple frame
			std::string str = t[++i];
			float px, py, bh = 3 * glyph;
			place((str.size() + 2) * glyph, bh, px, py);
			Menu::textBox(r, v, str, px, py + bh, glyph, alpha, 2);
		} else if (k == "rawstring" && i + 1 < t.size()) {
			raw = true;
			text(t[++i], glyph, false);
			raw = false;
		} else if ((k == "string" || k == "string2" || k == "bstring" || k == "boxtext") && i + 1 < t.size()) {
			std::string str = t[++i];
			text(str, k == "bstring" ? glyph * 1.5f : glyph, k == "boxtext");
		} else if (k == "hstring" && i + 4 < t.size()) {   // hstring x y highlight "text"
			i += 3;
			text(t[++i], glyph, false);
		} else if ((k == "picn" || k == "spicn" || k == "icon") && i + 1 < t.size()) {
			std::string name;
			if (k == "icon") name = imageName(e, atoi(t[++i].c_str()));
			else {
				name = t[++i];
				if (name.size() < 4 || name.compare(name.size() - 4, 4, ".tga")) name += ".tga";
				name = "pics/" + name;
			}
			float sx = 1, sy = 1;
			if (k == "spicn") { sx = num(i); sy = num(i); }
			int w = 32, h = 32;
			if (name.empty() || !r.picSize(name, w, h)) continue;
			float pw = w * sx * scale, ph = h * sy * scale, px, py;
			place(pw, ph, px, py);
			float tint[4] = {1, 1, 1, alpha};
			r.drawPic(name, px, py, pw, ph, v, tint);
		} else if (k == "time" || k == "bindstring") {
			if (k == "bindstring") i += 2;   // key names: not shown yet
		}
	}
}

// Layout area helpers: the whole screen with a centred 640x480 frame for o* commands.
ScreenText::Area ScreenText::screenArea(const View& v, float frameScale) {
	Area a;
	a.left = 0; a.top = 0; a.right = float(v.width); a.bottom = float(v.height);
	a.cx = v.width / 2.f; a.cy = v.height / 2.f;
	a.frameLeft = a.cx - 320 * frameScale; a.frameRight = a.cx + 320 * frameScale;
	a.frameTop = a.cy - 240 * frameScale; a.frameBottom = a.cy + 240 * frameScale;
	return a;
}

bool ScreenText::dismissIntermission(float now) {
	if (!intermission_.active || now - intermission_.shown < 1.0f) return false;
	intermission_ = Intermission();
	return true;
}

void ScreenText::drawIntermission(Renderer& r, const Engine& e, const View& v) {
	if (!intermission_.active) return;
	// The .imh layouts are authored for 640x480; scale that frame to the window.
	float s = std::min(v.width / 640.f, v.height / 480.f);
	Area a = screenArea(v, s);
	drawLayout(r, e, v, intermission_.file, a, s);
	drawLayout(r, e, v, intermission_.extra, a, s);
	float grey[4] = {0.7f, 0.7f, 0.7f, 1};
	const char* hint = "Press any key to continue";
	float glyph = 8 * std::max(1.f, std::floor(v.height / 480.f));
	Menu::text(r, v, hint, (v.width - strlen(hint) * glyph) / 2, a.frameBottom - 12 * s - glyph * 1.5f, glyph, grey);   // above the load bar
}

void ScreenText::draw(Renderer& r, const Engine& e, const View& v, float now) {
	float s = std::max(1.f, std::floor(v.height / 480.f));
	float glyph = 8 * s;

	// Script fades (fo/fi) cover the view and HUD; text is drawn on top.
	if (fade_.time > 0) {
		float f = fade_.from + (fade_.to - fade_.from) * std::clamp((now - fade_.start) / fade_.time, 0.f, 1.f);
		if (f > 0) {
			float c[4] = {fade_.r, fade_.g, fade_.b, f};
			r.fillRect(0, 0, float(v.width), float(v.height), c, v);
		}
	}

	// Mission computer, as sin.exe draws it: over the whole screen (o* commands in
	// a centred 640x480 frame), a 30x20 purple frame with a "Mission Status" title
	// box on its top edge, then the "missioncon" console's layout, or "No Mission
	// Objectives" when it's empty.
	const edict_t* player = e.edict(1);
	if (player->client && (player->client->ps.stats[STAT_LAYOUTS] & DRAW_MISSIONCPU)) {
		for (int i = 1; i <= e.game->num_consoles; i++) {
			auto* con = (const netconsole_t*)((const char*)e.game->consoles + size_t(e.game->console_size) * i);
			if (!con->inuse || strcmp(con->s.console_name, "missioncon")) continue;
			Area area = screenArea(v, s);
			drawLayout(r, e, v, "jcx jcy box 30 20 jcx yv 88 boxstring \"Mission Status\"", area, s);
			drawLayout(r, e, v, con->s.layout[0] ? con->s.layout : "jcx jcy bstring \"No Mission Objectives\"", area, s);
			break;
		}
	}

	// Centerprints (locked doors and the like) and script captions ("spr"), as
	// sin.exe: on the 640x480 screen layout, fading over their last second,
	// "type 1" text typed out from when it arrived.
	if (now < center_.until) {
		float keep = typed;
		typed = center_.start;
		drawLayout(r, e, v, center_.text, screenArea(v, s), s, std::min(1.f, center_.until - now));
		typed = keep;
	}

	// Dialogue subtitles, as sin.exe draws them: the speaker's portrait at
	// "xl 140 yb 22" and the line in a font box at "xl 208 yb 22" (640x480 units;
	// "xl 10" / "xl 76" below 640x480), wrapped at scr_dialogwidth (30, or 22)
	// characters, fading over its last second.
	if (now < dialog_.until && !dialog_.text.empty()) {
		float alpha = std::min(1.f, dialog_.until - now);
		bool lowRes = v.width < 640 && v.height < 480;
		size_t width = lowRes ? 22 : 30;
		std::string wrapped;
		size_t column = 0;
		std::istringstream words(dialog_.text);
		std::string word;
		while (words >> word) {
			if (column > 0 && column + 1 + word.size() > width) { wrapped += '\n'; column = 0; }
			else if (column > 0) { wrapped += ' '; column++; }
			wrapped += word;
			column += word.size();
		}
		float bottom = v.height - 22 * s;
		std::string portrait = imageName(e, dialog_.icon);
		int w = 64, h = 64;
		if (!portrait.empty() && r.picSize(portrait, w, h)) {
			float tint[4] = {1, 1, 1, alpha};
			r.drawPic(portrait, (lowRes ? 10 : 140) * s, bottom - h * s, w * s, h * s, v, tint);
		}
		Menu::textBox(r, v, wrapped, (lowRes ? 76 : 208) * s, bottom, glyph, alpha);
	}
}

} // namespace sinclient
