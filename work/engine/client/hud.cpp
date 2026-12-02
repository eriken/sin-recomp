#include "hud.h"
#include "images.h"
#include "menu.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <sstream>

using namespace sinengine;

namespace sinclient {

// Reads the layout, dropping // comments, into tokens ("quoted strings" whole).
void Hud::load(const Engine& e, bool lowRes, const std::string& name) {
	loaded_ = true;
	lowRes_ = lowRes;
	file_ = name;
	tokens_.clear();
	Bytes data;
	std::string base = "huds/" + name;
	if (!e.fs.read(base + (lowRes ? ".hdl" : ".hdh"), data) && !e.fs.read(base + ".hdh", data) && !e.fs.read("huds/hud01.hdh", data)) {
		printf("hud: missing %s.hdh\n", base.c_str());
		return;
	}
	std::istringstream in(std::string(data.begin(), data.end()));
	std::string line;
	while (std::getline(in, line)) {
		size_t c = line.find("//");
		if (c != std::string::npos) line.erase(c);
		for (size_t i = 0; i < line.size();) {
			if (isspace((unsigned char)line[i])) { i++; continue; }
			std::string t;
			if (line[i] == '"') {
				size_t end = line.find('"', i + 1);
				t = line.substr(i + 1, end == std::string::npos ? std::string::npos : end - i - 1);
				i = end == std::string::npos ? line.size() : end + 1;
			} else {
				while (i < line.size() && !isspace((unsigned char)line[i])) t += line[i++];
			}
			tokens_.push_back(t);
		}
	}
}

void Hud::armorColor(const Engine& e, int amount, float out[4]) {
	if (!rampLoaded_) {
		rampLoaded_ = true;
		Bytes data;
		if (e.fs.read("pics/armordamage.tga", data)) {
			Image img = decodeTGA(data);
			for (int i = 0; img.valid() && i < img.width; i++)
				for (int c = 0; c < 3; c++) armorRamp_.push_back(img.rgba[size_t(i) * 4 + c] / 255.f);
		}
	}
	int n = int(armorRamp_.size() / 3);
	if (!n) { out[0] = out[1] = out[2] = 0.5f; return; }
	int i = std::clamp(amount, 0, std::min(99, n - 1));
	out[0] = armorRamp_[i * 3]; out[1] = armorRamp_[i * 3 + 1]; out[2] = armorRamp_[i * 3 + 2];
}

void Hud::parse(const Engine& e) {
	if (floatingMap_ != e.world.name) { floating_.clear(); floatingMap_ = e.world.name; }
	for (const NetMessage& m : e.messages) {
		if (m.data.size() < 3 || m.data[0] != 5) continue;   // svc_inventory
		auto shortAt = [&](size_t at) { int16_t v = 0; if (at + 2 <= m.data.size()) memcpy(&v, &m.data[at], 2); return int(v); };
		int n = shortAt(1);
		floating_.clear();
		for (int i = 0; i < n && 3 + size_t(i) * 4 + 4 <= m.data.size(); i++) floating_.push_back({shortAt(3 + size_t(i) * 4), shortAt(5 + size_t(i) * 4)});
		printf("floating inventory: %d item(s)", int(floating_.size()));
		for (const Floating& f : floating_) printf(" %s x%d", f.icon > 0 && f.icon < MAX_IMAGES ? e.configstrings[CS_IMAGES + f.icon].c_str() : "?", f.amount);
		printf("\n");
	}
}

void Hud::draw(Renderer& r, const Engine& e, const View& v, float realTime, const std::vector<Pickup>& pickups, const std::string& hudFile) {
	const edict_t* player = e.edict(1);
	if (!player->client) return;
	const player_state_t& ps = player->client->ps;
	const short* st = ps.stats;

	// Damage/pickup/underwater tint the game blends into the view (Player::CalcBlend).
	if (ps.blend[3] > 0) {
		float tint[4] = {ps.blend[0], ps.blend[1], ps.blend[2], std::min(ps.blend[3], 0.8f)};
		r.fillRect(0, 0, float(v.width), float(v.height), tint, v);
	}
	if (!(st[STAT_LAYOUTS] & DRAW_STATS)) return;  // hidden during cutscenes (hidestats)

	bool lowRes = v.height < 480;
	if (!loaded_ || lowRes != lowRes_ || hudFile != file_) load(e, lowRes, hudFile);
	const std::vector<std::string>& t = tokens_;

	// Layout units are 640x480 pixels, scaled by whole steps to the window.
	float s = std::max(1.f, std::floor(v.height / 480.f));
	float x = 0, y = float(v.height);   // the next item's bottom-left corner on screen
	float color[4] = {1, 1, 1, 1};
	int serverFrame = int(e.time * 10);
	auto stat = [&](int i) { return i >= 0 && i < MAX_STATS ? int(st[i]) : 0; };
	auto image = [&](int index) -> std::string {
		if (index <= 0 || index >= MAX_IMAGES) return "";
		const std::string& n = e.configstrings[CS_IMAGES + index];
		return n.empty() ? "" : "pics/" + n + ".tga";
	};
	auto num = [&](size_t& i) { return i + 1 < t.size() ? float(atof(t[++i].c_str())) : 0.f; };
	auto size = [&](size_t& i, bool width) {   // a w/h argument in pixels
		if (i + 1 >= t.size()) return 0.f;
		const std::string& a = t[++i];
		if (a == "screenwidth") return float(v.width);
		if (a == "screenheight") return float(v.height);
		return float(atof(a.c_str())) * s;
	};
	auto pic = [&](const std::string& name, float alpha = 1) {
		int w = 0, h = 0;
		if (name.empty() || !r.picSize(name, w, h)) return;
		float tint[4] = {1, 1, 1, alpha};
		r.drawPic(name, x, y - h * s, w * s, h * s, v, tint);
	};
	auto text = [&](const std::string& str, float px, float py, float alpha = 1) {   // bottom-left at px,py
		float c[4] = {color[0], color[1], color[2], color[3] * alpha};
		Menu::text(r, v, str, px, py - 8 * s, 8 * s, c);
	};
	// 16x24 digits centred in a 3-digit field; red = anum_* (otherwise num_*).
	auto digits = [&](int value, bool red) {
		std::string str = std::to_string(value);
		if (str.size() > 3) str.resize(3);
		float px = x + (3 - int(str.size())) * 16 * s / 2;
		for (char c : str) {
			std::string name = std::string("pics/") + (red ? "anum_" : "num_") + (c == '-' ? "minus" : std::string(1, c)) + ".tga";
			r.drawPic(name, px, y - 24 * s, 16 * s, 24 * s, v);
			px += 16 * s;
		}
	};
	auto blink = [&]() { return (serverFrame >> 2) & 1; };

	// Conditionals: each level remembers whether its enclosing level is drawn and
	// whether one of its branches was taken.
	struct Level { bool parent, taken, active; };
	std::vector<Level> levels;
	bool active = true;
	auto condition = [&](const std::string& k, size_t& i) {
		if (k == "ifdm") return false;   // single player
		int n = int(num(i));
		return k == "ifpowerup" ? stat(STAT_POWERUPTYPE) == n : stat(n) != 0;
	};

	for (size_t i = 0; i < t.size(); i++) {
		const std::string& k = t[i];
		if (k == "if" || k == "ifpowerup" || k == "ifdm") {
			bool c = condition(k, i);
			levels.push_back({active, c, active && c});
			active = levels.back().active;
			continue;
		}
		if (k == "else") {
			if (levels.empty()) continue;
			Level& l = levels.back();
			if (i + 1 < t.size() && (t[i + 1] == "if" || t[i + 1] == "ifpowerup" || t[i + 1] == "ifdm")) {
				bool c = condition(t[++i], i);
				l.active = l.parent && !l.taken && c;
				l.taken = l.taken || c;
			} else {
				l.active = l.parent && !l.taken;
				l.taken = true;
			}
			active = l.active;
			continue;
		}
		if (k == "endif") {
			if (!levels.empty()) { active = levels.back().parent; levels.pop_back(); }
			continue;
		}
		// Positions and colours, and skipping the arguments of commands not drawn.
		if (k == "xl") { x = num(i) * s; continue; }
		if (k == "xr") { float n = num(i); x = v.width + (n <= 0 ? n : -n) * s; continue; }
		if (k == "xv") { x = v.width / 2.f + num(i) * s; continue; }
		if (k == "yb") { float n = num(i); y = v.height - std::fabs(n) * s; continue; }
		if (k == "yt") { float n = num(i); y = -(n <= 0 ? n : -n) * s; continue; }
		if (k == "yv") { y = v.height / 2.f - num(i) * s; continue; }
		if (k == "fc") { float c[4]; for (float& f : c) f = num(i); if (active) std::copy(c, c + 4, color); continue; }

		if (k == "fill") {
			float c[4]; for (float& f : c) f = num(i);
			float w = size(i, true), h = size(i, false);
			if (active) r.fillRect(x, y - h, w, h, c, v);
		} else if (k == "picn" && i + 1 < t.size()) {
			std::string name = t[++i];
			if (active) pic("pics/" + name + ".tga");
		} else if (k == "pic") {
			int n = int(num(i));
			if (active) pic(image(stat(n)));
		} else if (k == "string" && i + 1 < t.size()) {
			std::string str = t[++i];
			if (active) text(str, x, y);
		} else if (k == "anim" && i + 2 < t.size()) {
			int frames = std::max(1, int(num(i)));
			std::string prefix = t[++i];
			if (active) pic("pics/" + prefix + std::to_string(int(realTime * 10) % frames + 1) + ".tga");
		} else if (k == "hnum") {
			int health = stat(STAT_HEALTH);
			if (active) digits(health, health <= 0 || (health <= 25 && blink()));
		} else if (k == "anum") {
			int ammo = stat(STAT_AMMO);
			if (active && ammo > 0) digits(ammo, ammo <= 5 && blink());
		} else if (k == "num") {
			int n = int(num(i));
			if (active) digits(stat(n), false);
		} else if (k == "smnum") {
			int n = int(num(i));
			if (active) text(std::to_string(stat(n)), x, y);
		} else if (k == "clipammo") {
			if (active && stat(STAT_CLIPAMMO) >= 0) text(std::to_string(stat(STAT_CLIPAMMO)), x, y);
		} else if (k == "hbar" || k == "rbar") {
			float w = size(i, true), h = size(i, false);
			if (!active) continue;
			int amount = std::clamp(stat(k == "hbar" ? STAT_HEALTH : STAT_ARMOR), 0, 100);
			float green[4] = {0, 1, 0, 1}, red[4] = {1, 0, 0, 1}, blue[4] = {0, 0, 1, 0.5f};
			r.fillRect(x, y - h, w, h, green, v);
			r.fillRect(x, y - h, w, h * (1 - amount * 0.01f), k == "hbar" ? red : blue, v);
		} else if (k == "arbar") {
			int n = int(num(i));
			float w = size(i, true), h = size(i, false);
			if (!active) continue;
			float c[4] = {0, 0, 0, 0.3f};
			armorColor(e, stat(n), c);
			r.fillRect(x, y - h, w, h, c, v);
		} else if (k == "pickhealth" || k == "pickweap" || k == "pickarmor" || k == "pickitem") {
			std::string dir = i + 1 < t.size() ? t[++i] : "up";
			if (!active) continue;
			const char* prefix = k == "pickhealth" ? "p_" : k == "pickweap" ? "w_" : k == "pickarmor" ? "a_" : "i_";
			float px = x, py = y;
			for (const Pickup& p : pickups) {
				if (realTime >= p.until || p.icon <= 0 || p.icon >= MAX_IMAGES) continue;
				const std::string& name = e.configstrings[CS_IMAGES + p.icon];
				if (strncmp(name.c_str(), prefix, 2)) continue;
				int w = 0, h = 0;
				if (!r.picSize("pics/" + name + ".tga", w, h)) continue;
				float alpha = std::min(1.f, (p.until - realTime) / 4), tint[4] = {1, 1, 1, alpha};
				r.drawPic("pics/" + name + ".tga", px, py - h * s, w * s, h * s, v, tint);
				float white[4] = {1, 1, 1, alpha};
				Menu::text(r, v, std::to_string(p.amount), px + s, py - 9 * s, 8 * s, white);   // inside the icon, as clipammo
				if (dir == "up") py -= h * s;
				else if (dir == "down") py += h * s;
				else if (dir == "left") px -= w * s;
				else px += w * s;
			}
		} else if (k == "drawinv") {
			if (!active) continue;
			float px = x;
			for (const Floating& f : floating_) {
				std::string name = image(f.icon);
				int w = 0, h = 0;
				if (name.empty() || !r.picSize(name, w, h)) continue;
				float tint[4] = {1, 1, 1, 1};
				r.drawPic(name, px, y - h * s, w * s, h * s, v, tint);
				text(std::to_string(f.amount), px, y);
				px += w * s;
			}
		} else if (k == "drawnotify" || k == "drawmessage") {
			num(i);
		}
		// anything unknown draws nothing.
	}
}

} // namespace sinclient
