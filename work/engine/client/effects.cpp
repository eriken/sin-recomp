#include "effects.h"
#include "../cmodel.h"
#include "sprites.h"
#include "images.h"
#include <strings.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <cstdlib>

using namespace sinengine;

namespace sinclient {

static const int kSvcTempEntity = 3;

// Quake II's vectoangles (the game's own copy lives in the game library).
void toAngles(const float v[3], float angles[3]);
void toAngles(const float v[3], float angles[3]) {
	float yaw = 0, pitch = 0;
	if (v[0] == 0 && v[1] == 0) pitch = v[2] > 0 ? 90.f : 270.f;
	else {
		yaw = std::atan2(v[1], v[0]) * 180.f / float(M_PI);
		if (yaw < 0) yaw += 360;
		pitch = std::atan2(v[2], std::sqrt(v[0] * v[0] + v[1] * v[1])) * 180.f / float(M_PI);
		if (pitch < 0) pitch += 360;
	}
	angles[0] = -pitch; angles[1] = yaw; angles[2] = 0;
}   // svc_temp_entity (g_local.h)
static const size_t kMaxParticles = 4096;

// Reads the engine's message encoding (imports.cpp): positions, directions and
// angles are 32-bit floats; bytes and shorts as written.
namespace {
struct Reader {
	const Bytes& b;
	size_t p = 0;
	bool ok = true;
	explicit Reader(const Bytes& data) : b(data) {}
	bool need(size_t n) { if (p + n > b.size()) ok = false; return ok; }
	int byte() { return need(1) ? b[p++] : 0; }
	int shortv() { if (!need(2)) return 0; int16_t v; memcpy(&v, &b[p], 2); p += 2; return v; }
	float f32() { if (!need(4)) return 0; float v; memcpy(&v, &b[p], 4); p += 4; return v; }
	void vec(float v[3]) { for (int i = 0; i < 3; i++) v[i] = f32(); }
};
}

// SiN passes a palette "light style" with particle effects; the client's colour
// table was never released. 121/127 are blood (SpawnBlood, Sentient damage),
// 122 sparks (SpawnSparks, armour hits), 120 fist strikes.
// A light style string as colours, as sin.exe parses it: an image name (a
// one-row colour ramp, each pixel quantised to a letter) or letters 'a'..'z'
// (0..255 in steps of 10.2), optionally after 'L', grouped by channel after
// 'R', 'G', 'B' and 'A' (no channel letters: grey). Channels shorter than the
// longest repeat their last value; a missing channel is 0.
std::vector<std::array<uint8_t, 4>> parseLightStyle(const Engine& e, const std::string& text, bool* hasAlpha) {
	struct { std::vector<std::array<uint8_t, 4>> frames; bool hasAlpha = false; } st;
	if (hasAlpha) *hasAlpha = false;
	auto level = [](int letter) { return uint8_t(std::min(255.f, std::max(0, letter) * 127.5f * 0.08f)); };
	std::string src = text;
	if (src.size() > 4 && !strcasecmp(src.c_str() + src.size() - 4, ".tga")) {
		Bytes data;
		Image img;
		if (e.fs.read(src, data)) img = decodeTGA(data);
		if (!img.valid()) return {};
		src.clear();
		const char names[4] = {'R', 'G', 'B', 'A'};
		for (int c = 0; c < 4; c++) {
			src += names[c];
			for (int x = 0; x < std::min(img.width, 64); x++) src += char('a' + int(img.rgba[size_t(x) * 4 + c] / 255.f * 25));
		}
	}
	if (!src.empty() && src[0] == 'L') src.erase(0, 1);
	size_t channel[4] = {src.find('R'), src.find('G'), src.find('B'), src.find('A')};
	bool any = false;
	for (size_t c : channel) any |= c != std::string::npos;
	if (!any) {
		for (size_t i = 0; i < std::min<size_t>(src.size(), 63); i++) {
			uint8_t v = level(src[i] - 'a');
			st.frames.push_back({v, v, v, 1});
		}
		return st.frames;
	}
	if (hasAlpha) *hasAlpha = channel[3] != std::string::npos;
	std::vector<uint8_t> values[4];
	size_t frames = 0;
	for (int c = 0; c < 4; c++) {
		if (channel[c] == std::string::npos) continue;
		for (size_t i = channel[c] + 1; i < src.size() && src[i] >= 'a' && src[i] <= 'z' && values[c].size() < 64; i++)
			values[c].push_back(level(src[i] - 'a'));
		frames = std::max(frames, values[c].size());
	}
	for (size_t f = 0; f < frames; f++) {
		std::array<uint8_t, 4> rgba{};
		for (int c = 0; c < 4; c++)
			rgba[size_t(c)] = values[c].empty() ? 0 : values[c][std::min(f, values[c].size() - 1)];
		st.frames.push_back(rgba);
	}
	return st.frames;
}

const Effects::Style* Effects::style(const Engine& e, int number) {
	if (number < 0 || number >= MAX_LIGHTSTYLES) return nullptr;
	std::string text = e.configstrings[CS_LIGHTS + number];
	if (text.empty()) return nullptr;
	auto it = styles_.find(text);
	if (it != styles_.end()) return it->second.frames.empty() ? nullptr : &it->second;
	Style& st = styles_[text];
	st.frames = parseLightStyle(e, text, &st.hasAlpha);
	if (getenv("SIN_DEBUG_PARTICLES")) {
		printf("particles: style %d \"%s\":", number, text.c_str());
		for (auto& f : st.frames) printf(" %d,%d,%d,%d", f[0], f[1], f[2], f[3]);
		printf("\n");
	}
	return st.frames.empty() ? nullptr : &st;
}

void Effects::burst(const Style* st, const float org[3], const float dir[3], int count, int flags) {
	// sin.exe: each starts at org and moves along dir at 20-35 units/s with
	// the same amount (0-15) of random spread, falling (accel -40, as
	// org + vel t + accel t^2).
	for (int i = 0; i < count && particles_.size() < kMaxParticles; i++) {
		Particle p{};
		p.style = st;
		int d = int(rng_() & 15);
		for (int k = 0; k < 3; k++) {
			p.org[k] = p.pos[k] = org[k];
			p.vel[k] = dir[k] * float(d + 20) + rand(-1, 1) * float(d);
		}
		if (flags & PARTICLE_RANDOM) p.frame = int(rng_() % st->frames.size());
		p.size = -1.5f;
		p.life = 1e9f;
		p.additive = (flags & (PARTICLE_ADDITIVE | PARTICLE_OVERBRIGHT)) != 0;
		particles_.push_back(p);
	}
}

// sin.exe's big explosion (TE_ROCKET_EXPLOSION, TE_SCALED_EXPLOSION): a fireball
// (models/sphere.def), the explode.spr animation and two randomly rolled smoke
// rings, each growing from nothing (TEMPMODEL_ANIMATE_SCALE, rates 15, 3, 10 and
// 6 x scale a second) as it fades; an orange light (radius 240 x scale); and
// 256 x scale particles of light style 123 (orangeglow) scattered up to 16 x
// scale units and flying out at up to 192 x scale units a second.
// Its fade subtracts age/life from alpha every frame, so it depends on frame
// rate; sinFade reproduces it at 30 fps (lives 16, 10 and 3 give about 1, 0.8
// and 0.45 seconds).
void Effects::explosion(const Engine& e, const float org[3], float scale) {
	if (const SinModel* m = clientModel(e, "models/sphere.def")) {
		TempModel t;
		t.draw.model = m;
		for (int k = 0; k < 3; k++) t.draw.origin[k] = org[k];
		t.life = 16;
		t.growRate = 15 * scale;
		t.sinFade = 16;
		if (tempModels_.size() < 256) tempModels_.push_back(t);
	}
	auto ring = [&](const char* sprite, float rate, float life, bool animate, bool roll) {
		TempSprite t;
		t.draw.sprite = sprite;
		for (int k = 0; k < 3; k++) t.draw.origin[k] = org[k];
		if (roll) t.draw.roll = rand(0, 360);
		t.life = life;
		t.growRate = rate * scale;
		t.sinFade = life;
		t.animate = t.animateOnce = animate;
		t.fps = 10;
		addSprite(e, t);
	};
	ring("sprites/explode.spr", 3, 10, true, false);
	ring("sprites/smokering.spr", 10, 3, false, true);
	ring("sprites/smokering.spr", 6, 3, false, true);
	TempLight l;
	l.light.color[0] = 1; l.light.color[1] = 0.4f; l.light.color[2] = 0;
	l.light.radius = 240 * scale;
	l.life = 1;
	memcpy(l.light.pos, org, 3 * sizeof(float));
	tempLights_.push_back(l);
	if (const Style* st = style(e, 123)) {
		int count = int(scale * 256);
		for (int i = 0; i < count && particles_.size() < kMaxParticles; i++) {
			Particle p{};
			p.style = st;
			for (int k = 0; k < 3; k++) {
				p.org[k] = p.pos[k] = org[k] + float(int(rng_() % 32) - 16) * scale;
				p.vel[k] = float(int(rng_() % 384) - 192) * scale;
			}
			p.size = -1.5f;
			p.life = 1e9f;
			particles_.push_back(p);
		}
	}
}

void Effects::testBurst(const Engine& e, const float org[3], const float dir[3], int number, int count, int flags) {
	if (number == -1) { explosion(e, org, count / 64.f); return; }   // style -1: an explosion of scale count/64
	if (number == -5) {   // style -5: the entity nearest the middle of the view breaks, as a TE_TESSELATE with the defaults (type `count`)
		int best = 0;
		float bestDot = 0.8f;
		for (int n = 2; n < e.game->num_edicts; n++) {
			const edict_t* x = e.edict(n);
			if (!x->inuse || !x->s.modelindex || (x->svflags & SVF_NOCLIENT)) continue;
			if (count == TESSELATE_EXPANDANDSHRINK || count == TESSELATE_IMPLODE)   // character deaths: models only
				if (e.configstrings[CS_MODELS + x->s.modelindex][0] == '*' || !(x->svflags & SVF_MONSTER)) continue;
			float c[3], len = 0, dot = 0;
			for (int k = 0; k < 3; k++) { c[k] = (x->absmin[k] + x->absmax[k]) * 0.5f - (org[k] + dir[k] * 80); len += c[k] * c[k]; }
			len = std::sqrt(len);
			if (len < 1 || len > 1500) continue;
			for (int k = 0; k < 3; k++) dot -= c[k] / len * dir[k];
			if (dot > bestDot) { bestDot = dot; best = n; }
		}
		if (!best) { fprintf(stderr, "test: nothing in view to break\n"); return; }
		TessRequest q;
		q.entity = best;
		for (int k = 0; k < 3; k++) q.dir[k] = -dir[k];
		if (count > 0) q.type = count;
		if (q.type == TESSELATE_EXPANDANDSHRINK) { q.minSize = 1; q.maxSize = 1000; q.percent = 255; q.thickness = 0; q.lightstyle = 126; }   // the ion hit
		fprintf(stderr, "test: breaking entity %d (%s), type %d\n", q.entity, e.configstrings[CS_MODELS + e.edict(best)->s.modelindex].c_str(), q.type);
		tessRequests_.push_back(q);
		return;
	}
	if (number == -4) {   // style -4: `count` bullet hits on whatever is 80 units back along -dir and beyond
		for (int i = 0; i < std::max(1, count); i++) {
			vec3_t from, to;
			for (int k = 0; k < 3; k++) { from[k] = org[k] + dir[k] * 80; to[k] = org[k] - dir[k] * 4000 + rand(-30, 30); }
			trace_t tr = e.imports.fulltrace(from, nullptr, nullptr, to, 0, e.edict(1), MASK_SHOT);
			if (tr.fraction < 1) impact(e, tr);
		}
		return;
	}
	if (number == -2 || number == -3) {   // a stun-gun lightning (-2) or pulse beam (-3) across the view, for 2 s
		BeamDraw d;
		vec3_t side = {dir[1], -dir[0], 0};
		for (int k = 0; k < 3; k++) { d.start[k] = org[k] - side[k] * 60; d.end[k] = org[k] + side[k] * 60; }
		d.def = number == -2 ? "models/lightning.def" : "models/beam.def";
		if (number == -2) { d.lightning = true; d.minOffset = 1; d.maxOffset = 12; }
		d.seed = rng_();
		tempBeams_.push_back({d, 2});
		return;
	}
	if (const Style* st = style(e, number)) burst(st, org, dir, count, flags);
}

void Effects::spray(const float org[3], const float dir[3], int count, const Spray& s) {
	for (int i = 0; i < count && particles_.size() < kMaxParticles; i++) {
		Particle p;
		float d[3];
		for (int k = 0; k < 3; k++) d[k] = rand(-1, 1);
		float len = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]) + 1e-6f;
		for (int k = 0; k < 3; k++) d[k] /= len;
		if (s.spread < 2) {
			// Bias toward the surface normal (or along it for spread 0).
			if (d[0] * dir[0] + d[1] * dir[1] + d[2] * dir[2] < 0) for (int k = 0; k < 3; k++) d[k] = -d[k];
			for (int k = 0; k < 3; k++) d[k] = dir[k] * (1 - s.spread * 0.6f) + d[k] * s.spread * 0.6f;
		}
		float speed = rand(s.speed[0], s.speed[1]);
		for (int k = 0; k < 3; k++) { p.pos[k] = org[k] + dir[k]; p.vel[k] = d[k] * speed; }
		p.size = rand(s.size[0], s.size[1]);
		p.life = rand(s.life[0], s.life[1]);
		memcpy(p.color, s.color, sizeof p.color);
		p.gravity = s.gravity;
		p.drag = s.drag;
		p.additive = s.additive;
		particles_.push_back(p);
	}
}

// A bullet hitting something, as sin.exe's ricochet (0x41c9b0): nothing on sky
// or without a surface; on a brush entity 8 particles of light style 120
// (gunsmoke); on the world 4 of them and chips of the surface itself (a 5-unit
// square of its texture cut into pieces of 3-5 units, half kept, thrown along
// the normal with power 20, 4-7 units thick, trailing style 125 "debris").
// Other entities: nothing.
void Effects::impact(const Engine& e, const trace_t& tr, int ricochet) {
	if (!tr.surface || (tr.surface->flags & SURF_SKY)) return;
	const float* org = tr.endpos;
	const float* normal = tr.plane.normal;
	// The ricochet sound (0x41b480): on 3 hits in 16, or whenever the server's
	// ricochet byte is set; ricochet_<surface> at full volume, none for others.
	if ((rng_() & 15) < 3 || ricochet) {
		static const char* names[16] = {nullptr, "ricochet_wood", "ricochet_metal", "ricochet_rock", "ricochet_rock", "ricochet_dirt",
		                                "ricochet_flesh", "ricochet_metal", nullptr, nullptr, nullptr, "ricochet_dirt", nullptr, nullptr,
		                                "ricochet_metal", "ricochet_water"};
		if (const char* n = names[(tr.surface->flags >> 27) & 15]) {
			SoundRequest r;
			r.name = n;
			memcpy(r.origin, org, sizeof r.origin);
			soundRequests_.push_back(r);
		}
	}
	if (tr.ent && tr.ent != e.edict(0)) {
		const std::string& model = e.configstrings[CS_MODELS + tr.ent->s.modelindex];
		if (!model.empty() && model[0] == '*')
			if (const Style* smoke = style(e, 120)) burst(smoke, org, normal, 8, 0);
		return;
	}
	if (const Style* smoke = style(e, 120)) burst(smoke, org, normal, 4, 0);
	TessRequest q;
	q.minSize = 3; q.maxSize = 5; q.power = 20; q.percent = 127; q.thickness = 8;
	q.type = TESSELATE_FALLANDTRAIL; q.lightstyle = 125;
	memcpy(q.dir, normal, sizeof q.dir);
	memcpy(q.origin, org, sizeof q.origin);
	q.surface = tr.surface->groupname;
	tessRequests_.push_back(q);
}

// sin.exe 0x419f30: pieces from the renderer's cut, each a triangle around its
// own centre (a tetrahedron when thick and opaque), thrown by type. Falling
// types (1, 4): velocity dir * 4 * power plus up to 2 * power on each axis and
// 40 up; spin up to 3 * power degrees a second, changing by up to 2 * power;
// acceleration up to 10 sideways and 350-550 down. They live 15 s at most.
void Effects::spawnDebris(const Engine& e, const TessRequest& q, const std::vector<TessTri>& tris, const float origin[3],
                          const float angles[3], float alpha) {
	if (!tessellationOn) return;   // the menu's Tessellation: Off (cl_tessellation 0)
	float d[3];
	for (int k = 0; k < 3; k++) d[k] = q.dir[k] * 2 * q.power;
	float height = 0;
	if (q.entity > 0 && q.entity < e.game->num_edicts) height = (e.edict(q.entity)->maxs[2] - e.edict(q.entity)->mins[2]) / 2;
	int half = q.thickness >> 1;
	for (const TessTri& t : tris) {
		if (pieces_.size() >= 512) {   // full: let go of pieces at rest or fading first
			auto it = std::find_if(pieces_.begin(), pieces_.end(), [&](const Piece& p) { return p.state != 0 || p.die - debrisClock_ < 150; });
			if (it == pieces_.end()) break;
			pieces_.erase(it);
		}
		Piece p;
		p.texture = t.texture;
		p.type = q.type; p.lightstyle = q.lightstyle; p.surfType = t.surfType;
		float c[3];
		for (int k = 0; k < 3; k++) c[k] = (t.pos[0][k] + t.pos[1][k] + t.pos[2][k]) * (1.f / 3);
		for (int k = 0; k < 3; k++) p.origin[k] = p.oldOrigin[k] = p.drawOrigin[k] = c[k] + origin[k];
		float v[3][3];
		for (int n = 0; n < 3; n++) for (int k = 0; k < 3; k++) v[n][k] = t.pos[n][k] - c[k];
		p.last = p.timer = debrisClock_ - 100;
		p.alpha = alpha < 1 ? alpha : t.alpha;
		p.drawAlpha = p.alpha;
		for (int k = 0; k < 3; k++) p.angles[k] = p.oldAngles[k] = p.drawAngles[k] = q.type == TESSELATE_EXPANDANDSHRINK ? 0 : angles[k];
		int thick = half ? int(rng_() % 0x8000) % half + half : 0;
		auto put = [&](int slot, int n) { memcpy(p.local[slot], v[n], 12); memcpy(p.st[slot], t.st[n], 8); memcpy(p.rgb[slot], t.rgb[n], 12); };
		put(0, 0); put(1, 1); put(2, 2);
		if (thick && t.alpha >= 1) {   // 0x419cc0: a fourth corner behind the first, thick units along the face's normal
			float a[3], b[3], la = 0, lb = 0;
			for (int k = 0; k < 3; k++) { a[k] = v[1][k] - v[0][k]; b[k] = v[2][k] - v[0][k]; la += a[k] * a[k]; lb += b[k] * b[k]; }
			la = std::sqrt(la); lb = std::sqrt(lb);
			if (la > 0) for (int k = 0; k < 3; k++) a[k] /= la;
			if (lb > 0) for (int k = 0; k < 3; k++) b[k] /= lb;
			float n[3] = {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
			float back[3], backSt[2], backRgb[3];
			for (int k = 0; k < 3; k++) { back[k] = v[0][k] - n[k] * float(thick); backRgb[k] = t.rgb[0][k]; }
			memcpy(backSt, t.st[0], 8);
			auto putBack = [&](int slot) { memcpy(p.local[slot], back, 12); memcpy(p.st[slot], backSt, 8); memcpy(p.rgb[slot], backRgb, 12); };
			putBack(3); put(4, 2); put(5, 1);
			putBack(6); put(7, 0); put(8, 2);
			putBack(9); put(10, 1); put(11, 0);
			p.count = 4;
		}
		memset(p.vel, 0, sizeof p.vel); memset(p.accel, 0, sizeof p.accel);
		memset(p.avel, 0, sizeof p.avel); memset(p.aaccel, 0, sizeof p.aaccel);
		if (q.type == TESSELATE_FALL || q.type == TESSELATE_FALLANDTRAIL) {
			for (int k = 0; k < 3; k++) {
				p.vel[k] = d[k] * 2 + crand() * q.power * 2;
				p.avel[k] = crand() * q.power * 3;
				p.aaccel[k] = crand() * q.power * 2;
			}
			p.vel[2] += 40;
			p.accel[0] = crand() * 10; p.accel[1] = crand() * 10; p.accel[2] = -450 + crand() * 100;
		} else if (q.type == TESSELATE_IMPLODE || q.type == TESSELATE_EXPANDANDSHRINK) {
			// The middle of the entity's box (its origin plus half its height).
			float mid[3] = {origin[0], origin[1], origin[2] + height};
			if (q.type == TESSELATE_IMPLODE) {   // toward the middle, there in 0.2 s
				for (int k = 0; k < 3; k++) p.vel[k] = (mid[k] - p.origin[k]) * 5;
			} else {   // out to 64 units from the middle (from the origin's height), there in 0.2 s
				float v[3], len = 0;
				for (int k = 0; k < 3; k++) { v[k] = p.origin[k] - mid[k]; len += v[k] * v[k]; }
				len = std::sqrt(len);
				if (len > 0) for (int k = 0; k < 3; k++) v[k] /= len;
				for (int k = 0; k < 3; k++) p.vel[k] = (origin[k] + v[k] * 64 - p.origin[k]) * 5;
			}
		}
		p.die = debrisClock_ + 15000;
		pieces_.push_back(p);
	}
}

// One 0.1 s step of an expanding (ion) or imploding (quantum) piece (sin.exe
// 0x41ace0, 0x41af70): every 0.2 s it turns back (velocity reversed, spin
// -2.5x then stopped): expand-and-shrink out and back once, implode in, out
// and in again; then it fades over 0.5 s. Bounces keep their speed.
void Effects::stepBurstPiece(Piece& p) {
	if (p.state == -1) return;
	if (debrisClock_ >= p.timer) {
		if (p.state == 0) { p.state = 1; p.fade = 0; p.die = debrisClock_ + 50000; p.timer = debrisClock_ + 200; }
		else if (p.state == 1 || p.state == 2) {
			p.state = p.type == TESSELATE_EXPANDANDSHRINK ? 3 : p.state + 1;
			p.timer = debrisClock_ + 200;
			for (int k = 0; k < 3; k++) { p.vel[k] = -p.vel[k]; p.avel[k] *= -2.5f; }
			p.flags = 1;
		} else if (p.state == 3) {
			p.state = -1;
			p.die = debrisClock_ + 500;
			p.flags = 0;
			p.fade = -(p.alpha * 1000) / 500;
		}
	}
	if (p.state == -1) return;
	if (p.flags & 1) {
		float end[3];
		for (int k = 0; k < 3; k++) { p.vel[k] += p.accel[k] * 0.1f; end[k] = p.origin[k] + p.vel[k] * 0.1f; }
		vec3_t start = {p.origin[0], p.origin[1], p.origin[2]}, stop = {end[0], end[1], end[2]}, mins = {-2, -2, 0}, maxs = {2, 2, 0};
		trace_t t = CM_BoxTrace(start, stop, mins, maxs, 0, CONTENTS_SOLID | CONTENTS_WINDOW);
		if (t.fraction < 1) {
			float speed = std::sqrt(p.vel[0] * p.vel[0] + p.vel[1] * p.vel[1] + p.vel[2] * p.vel[2]);
			for (int k = 0; k < 3; k++) p.vel[k] = ((speed > 0 ? p.vel[k] / speed : 0) + 2 * t.plane.normal[k]) * speed;
			memcpy(p.origin, t.endpos, sizeof p.origin);
			if (speed > 135 && (rng_() & 63) < 16) clink(p);
		} else memcpy(p.origin, end, sizeof end);
	}
	if (p.flags & 2)
		for (int k = 0; k < 3; k++) { p.avel[k] += p.aaccel[k] * 0.1f; p.angles[k] += p.avel[k] * 0.1f; }
}

// A piece hitting something: debris_<surface> (sin.exe 0x41a680).
void Effects::clink(const Piece& p) {
	static const char* names[16] = {"debris_generic", "debris_wood", "debris_metal", "debris_rock", "debris_rock", "debris_rock",
	                                "debris_flesh", "debris_metal", "debris_glass", "debris_generic", "debris_glass",
	                                "debris_rock", "debris_generic", "debris_generic", "debris_metal", "debris_generic"};
	SoundRequest r;
	r.name = names[p.surfType & 15];
	memcpy(r.origin, p.drawOrigin, sizeof r.origin);
	r.volume = 0.5f;
	soundRequests_.push_back(r);
}

// Quake II's vectoangles as sin.exe has it (whole degrees, truncated).
static void debrisAngles(const float v[3], float out[3]) {
	float yaw, pitch;
	if (v[0] == 0 && v[1] == 0) { yaw = 0; pitch = v[2] > 0 ? 90.f : 270.f; }
	else {
		yaw = float(int(std::atan2(v[1], v[0]) * 180 / float(M_PI)));
		if (yaw < 0) yaw += 360;
		float forward = std::sqrt(v[0] * v[0] + v[1] * v[1]);
		pitch = float(int(std::atan2(v[2], forward) * 180 / float(M_PI)));
		if (pitch < 0) pitch += 360;
	}
	out[0] = pitch; out[1] = yaw; out[2] = 0;
}

// One 0.1 s step of a falling piece (sin.exe 0x41a8e0). At rest for 15 s, then
// it fades over 3 s. A hit keeps 30% of the acceleration (gravity anew,
// 400-500), and the piece leaves along its direction plus twice the surface's
// normal at 40% of its speed; above 56.25 units/s a quarter of the bounces
// clink (debris_<surface>); slower than 22.5 on the world, it lies down flat.
void Effects::stepPiece(const Engine& e, Piece& p) {
	(void)e;
	if (p.state == -1) return;
	if (debrisClock_ >= p.timer) {
		if (p.state == 0) p.timer = debrisClock_ + 100000;
		else if (p.state == -6) {
			p.die = debrisClock_ + 3000;
			p.fade = -(p.alpha * 1000) / float(p.die - debrisClock_);
			p.state = -1;
		}
	}
	if (p.state == -1) return;
	if (p.flags & 1) {
		float end[3];
		for (int k = 0; k < 3; k++) { p.vel[k] += p.accel[k] * 0.1f; end[k] = p.origin[k] + p.vel[k] * 0.1f; }
		vec3_t start = {p.origin[0], p.origin[1], p.origin[2]}, stop = {end[0], end[1], end[2]}, mins = {-2, -2, 0}, maxs = {2, 2, 0};
		trace_t t = CM_BoxTrace(start, stop, mins, maxs, 0, CONTENTS_SOLID | CONTENTS_WINDOW);
		if (t.fraction < 1) {
			for (int k = 0; k < 3; k++) p.accel[k] *= 0.3f;
			p.accel[2] = -450 + crand() * 50;
			float len = std::sqrt(p.vel[0] * p.vel[0] + p.vel[1] * p.vel[1] + p.vel[2] * p.vel[2]);
			float speed = len * 0.4f;
			for (int k = 0; k < 3; k++) p.vel[k] = ((len > 0 ? p.vel[k] / len : 0) + 2 * t.plane.normal[k]) * speed;
			for (int k = 0; k < 3; k++) p.origin[k] = t.endpos[k];
			if (speed > 56.25f) {
				if ((rng_() & 63) < 16) clink(p);
			} else if (speed < 22.5f) {   // the world trace only: at rest, lying on the surface
				memset(p.vel, 0, sizeof p.vel); memset(p.accel, 0, sizeof p.accel);
				memset(p.avel, 0, sizeof p.avel); memset(p.aaccel, 0, sizeof p.aaccel);
				p.flags = 0;
				p.state = -6;
				float face[3], a[3], b[3], la = 0, lb = 0, own[3];
				for (int k = 0; k < 3; k++) { a[k] = p.local[1][k] - p.local[0][k]; b[k] = p.local[2][k] - p.local[0][k]; la += a[k] * a[k]; lb += b[k] * b[k]; }
				la = std::sqrt(la); lb = std::sqrt(lb);
				if (la > 0) for (int k = 0; k < 3; k++) a[k] /= la;
				if (lb > 0) for (int k = 0; k < 3; k++) b[k] /= lb;
				face[0] = a[1] * b[2] - a[2] * b[1]; face[1] = a[2] * b[0] - a[0] * b[2]; face[2] = a[0] * b[1] - a[1] * b[0];
				debrisAngles(t.plane.normal, p.angles);
				debrisAngles(face, own);
				for (int k = 0; k < 3; k++) p.angles[k] -= own[k];
				// Lying exactly in the surface's plane its face flickered against
				// the surface (dark squares on a shot plank), and pieces landing on
				// one another flickered against each other (the shattered table's
				// plans in Abandon): each one a slightly different height off it.
				float lift = 0.3f + 0.03f * float(restCount_++ % 32);
				for (int k = 0; k < 3; k++) p.origin[k] += t.plane.normal[k] * lift;
				p.timer = debrisClock_ + 15000;
				p.die = debrisClock_ + 20000;
			}
		} else memcpy(p.origin, end, sizeof end);
	}
	if (p.flags & 2)
		for (int k = 0; k < 3; k++) { p.avel[k] += p.aaccel[k] * 0.1f; p.angles[k] += p.avel[k] * 0.1f; }
}

// "shootbullets [bone] <count> <spread x> <spread y> <spread z> <range>": the
// player's own weapon fires from the view; other entities from their origin
// along their facing. Hits on world geometry and non-monsters get an impact
// puff; living targets already bleed through the server's damage effects.
const SinModel* Effects::clientModel(const Engine& e, const std::string& path) {
	std::string key = FileSystem::normalize(path);
	auto it = clientModels_.find(key);
	if (it != clientModels_.end()) return it->second.get();
	auto m = std::make_unique<SinModel>();
	std::string error;
	if (!m->load(e.fs, key, error)) m.reset();
	return (clientModels_[key] = std::move(m)).get();
}

bool Effects::emitter(const Engine& e, int number, const std::string& bone, const View& view, float pos[3], float axes[3][3]) {
	const edict_t* ent = e.edict(number);
	bool firstPerson = ent->s.parent == 1;
	float origin[3], angles[3];
	for (int k = 0; k < 3; k++) {
		origin[k] = firstPerson ? view.origin[k] + view.gunOffset[k] : ent->s.origin[k];
		angles[k] = firstPerson ? view.angles[k] + view.gunAngles[k] : ent->s.angles[k];
	}
	vec3_t f, r, u, a = {angles[0], angles[1], angles[2]};
	AngleVectors(a, f, r, u);
	float base[3][3] = {{f[0], f[1], f[2]}, {-r[0], -r[1], -r[2]}, {u[0], u[1], u[2]}};
	memcpy(pos, origin, 12);
	memcpy(axes, base, sizeof base);
	if (bone.empty()) return true;
	SinModel* m = sinengine::models.get(ent->s.modelindex);
	if (!m) return true;
	std::string key = bone;
	for (char& ch : key) ch = char(tolower((unsigned char)ch));
	auto it = m->bones.find(key);
	if (it == m->bones.end()) return true;
	vec3_t trans[3], p, orient = {it->second.orientation[0], it->second.orientation[1], it->second.orientation[2]};
	float scale = ent->s.scale > 0 ? ent->s.scale : 1;
	if (!m->boneTransform(it->second.group, it->second.triangle, orient, ent->s.anim, ent->s.frame, scale, trans, p)) return true;
	for (int k = 0; k < 3; k++) pos[k] = origin[k] + base[0][k] * p[0] + base[1][k] * p[1] + base[2][k] * p[2];
	for (int i = 0; i < 3; i++)
		for (int k = 0; k < 3; k++) axes[i][k] = base[0][k] * trans[i][0] + base[1][k] * trans[i][1] + base[2][k] * trans[i][2];
	return true;
}

// "spawnparticle [options]" / "bonespawnparticle <bone> [options]", as sin.exe:
// count (1), lightstyle (120), randstyle (one random frame, fading),
// velocity (each axis a random -v..v), gravity (vertical acceleration, as
// pos += gravity t^2; 0), randoffset (start each axis a random -r..r away),
// overbright (additive).
void Effects::particleCommand(const Engine& e, const FrameCommand& c, const View& view) {
	const auto& a = *c.args;
	bool bone = c.name == "bonespawnparticle";
	size_t i = bone ? 2 : 1;
	if (bone && a.size() < 2) return;
	int count = 1, number = 120;
	bool random = false, overbright = false;
	float velocity = 0, gravity = 0, randOffset = 0;
	for (; i < a.size(); i++) {
		auto next = [&]() { return i + 1 < a.size() ? float(atof(a[++i].c_str())) : 0.f; };
		const std::string& k = a[i];
		if (k == "count") count = int(next());
		else if (k == "lightstyle") number = int(next());
		else if (k == "randstyle") random = true;
		else if (k == "velocity") velocity = next();
		else if (k == "gravity") gravity = next();
		else if (k == "randoffset") randOffset = next();
		else if (k == "overbright") overbright = true;
	}
	const Style* st = style(e, number);
	float pos[3], axes[3][3];
	if (!st || !emitter(e, c.entity, bone ? a[1] : "", view, pos, axes)) return;
	for (int n = 0; n < count && particles_.size() < kMaxParticles; n++) {
		Particle p{};
		p.style = st;
		for (int k = 0; k < 3; k++) {
			p.org[k] = p.pos[k] = pos[k] + rand(-1, 1) * randOffset;
			p.vel[k] = rand(-1, 1) * velocity;
		}
		p.accelZ = gravity;
		if (random) p.frame = int(rng_() % st->frames.size());
		p.size = -1.5f;
		p.life = 1e9f;
		p.additive = overbright;
		particles_.push_back(p);
	}
}

// "shootbeam <bone> <model> [lightning] [length l] [alpha a] [randomalpha]
// [scale s] [animate] [life t] [minoffset o] [maxoffset o] ...": a beam of the
// model's texture from the bone to the first wall within `length`, along the
// view for the player's own weapon, else along the bone (stun gun lightning,
// the pulse rifle's secondary fire, the bee's gun). sin.exe also reads roll,
// randomframe and overlap, but no retail .def uses them; the beam is drawn as
// func_beam's.
void Effects::beamCommand(const Engine& e, const FrameCommand& c, const View& view) {
	const auto& a = *c.args;
	if (a.size() < 3) return;
	BeamDraw d;
	d.def = a[2];
	float length = 512, life = 0.1f;
	for (size_t i = 3; i < a.size(); i++) {
		auto next = [&]() { return i + 1 < a.size() ? float(atof(a[++i].c_str())) : 0.f; };
		const std::string& k = a[i];
		if (k == "lightning") d.lightning = true;
		else if (k == "length") length = next();
		else if (k == "alpha") d.alpha = next();
		else if (k == "randomalpha") d.randomAlpha = true;
		else if (k == "scale") d.scale = next();
		else if (k == "animate") d.animate = true;
		else if (k == "life") life = next();
		else if (k == "minoffset") d.minOffset = next();
		else if (k == "maxoffset") d.maxOffset = next();
		else if (k == "overlap") next();
	}
	float pos[3], axes[3][3];
	if (!emitter(e, c.entity, a[1], view, pos, axes)) return;
	const edict_t* shooter = e.edict(c.entity);
	bool firstPerson = shooter->s.parent == 1;
	vec3_t from, to, forward, right, up;
	if (firstPerson) {
		vec3_t ang = {view.angles[0], view.angles[1], view.angles[2]};
		AngleVectors(ang, forward, right, up);
		VectorCopy(view.origin, from);
	} else {
		VectorCopy(axes[0], forward);
		VectorCopy(pos, from);
	}
	for (int k = 0; k < 3; k++) to[k] = from[k] + forward[k] * length;
	const edict_t* ignore = firstPerson ? e.edict(1) : (shooter->s.parent > 0 ? e.edict(shooter->s.parent) : shooter);
	trace_t tr = e.imports.fulltrace(from, nullptr, nullptr, to, 0, (edict_t*)ignore, MASK_SHOT);
	for (int k = 0; k < 3; k++) { d.start[k] = pos[k]; d.end[k] = tr.endpos[k]; }
	d.seed = rng_();
	if (tempBeams_.size() < 64) tempBeams_.push_back({d, life});
}

// "spawn <model> [options]" and "bonespawn <bone> <model> [options]": sprites
// or models (smoke, steam, bubbles, exhaust, tracers, shell casings) launched
// from an entity or one of its bones. Velocities are in the emitter's frame.
void Effects::spawnCommand(const Engine& e, const FrameCommand& c, const View& view) {
	const auto& a = *c.args;
	bool bone = c.name == "bonespawn";
	if (a.size() < (bone ? 3u : 2u)) return;
	std::string boneName = bone ? a[1] : "", model = bone ? a[2] : a[1];
	float vel[3] = {0, 0, 0}, randVel[3] = {0, 0, 0}, absRandVel[3] = {0, 0, 0}, offsetAngles[3] = {0, 0, 0};
	float scale = 1, scaleMin = -1, scaleMax = -1, life = 1, chance = 1, randOrigin = 0;
	int frame = 0;
	bool physics = false, touchDie = false, bounce = false, alphaFade = false, animate = false, animateOnce = false;
	bool scaleAnim = false, invertPitch = false;
	std::string bounceSound;
	auto num = [&](size_t i, float def) { return i < a.size() ? float(atof(a[i].c_str())) : def; };
	for (size_t i = bone ? 3 : 2; i < a.size(); i++) {
		std::string k = a[i];
		for (char& ch : k) ch = char(tolower((unsigned char)ch));
		if (k == "vel") for (int j = 0; j < 3; j++) vel[j] = num(++i, 0);
		else if (k == "randvel") for (int j = 0; j < 3; j++) randVel[j] = num(++i, 0);
		else if (k == "absrandvel") for (int j = 0; j < 3; j++) absRandVel[j] = num(++i, 0);
		else if (k == "angles") for (int j = 0; j < 3; j++) offsetAngles[j] = num(++i, 0);
		else if (k == "randscale") { scaleMin = num(++i, 1); scaleMax = num(++i, 1); }
		else if (k == "scale") scale = num(++i, 1);
		else if (k == "time") life = num(++i, 1);
		else if (k == "randomspawn" || k == "random") chance = num(++i, 1);
		else if (k == "randorigin") randOrigin = num(++i, 0);
		else if (k == "frame") frame = int(num(++i, 0));
		else if (k == "bouncesound") { if (++i < a.size()) bounceSound = a[i]; }
		else if (k == "physics") physics = true;
		else if (k == "touchdie") touchDie = true;
		else if (k == "bounce") { bounce = true; physics = true; }
		else if (k == "alphafade") alphaFade = true;
		else if (k == "animate") animate = true;
		else if (k == "animateonce") { animate = true; animateOnce = true; }
		else if (k == "scaleanim") scaleAnim = true;
		else if (k == "invertpitch") invertPitch = true;
		// "detail", "lerp": always on here
	}
	if (rand(0, 1) > chance) return;
	float pos[3], axes[3][3];
	if (!emitter(e, c.entity, boneName, view, pos, axes)) return;
	Motion motion;
	for (int k = 0; k < 3; k++) {
		pos[k] += rand(-randOrigin, randOrigin);
		float rv[3] = {rand(-randVel[0], randVel[0]), rand(-randVel[1], randVel[1]), rand(-randVel[2], randVel[2])};
		motion.vel[k] = axes[0][k] * (vel[0] + rv[0]) + axes[1][k] * (vel[1] + rv[1]) + axes[2][k] * (vel[2] + rv[2]) +
		                rand(-absRandVel[k], absRandVel[k]);
	}
	motion.moving = physics || motion.vel[0] || motion.vel[1] || motion.vel[2];
	motion.gravity = physics && !isSpritePath(model);   // sprites (smoke, steam, bubbles) drift; models fall
	motion.touchDie = touchDie;
	motion.bounce = bounce;
	motion.bounceSound = bounceSound;
	if (scaleMin >= 0) scale = rand(scaleMin, scaleMax);
	float angles[3];
	toAngles(axes[0], angles);
	for (int k = 0; k < 3; k++) angles[k] += offsetAngles[k];
	if (invertPitch) angles[0] = -angles[0];
	if (isSpritePath(model)) {
		TempSprite t;
		t.draw.sprite = model;
		memcpy(t.draw.origin, pos, 12);
		memcpy(t.draw.angles, angles, 12);
		t.draw.scale = scale;
		t.draw.frame = frame;
		t.life = life;
		t.alphaFade = alphaFade;
		t.animate = animate;
		t.animateOnce = animateOnce;
		t.scaleAnim = scaleAnim;
		t.motion = motion;
		addSprite(e, t);
	} else if (const SinModel* m = clientModel(e, model)) {
		TempModel t;
		t.draw.model = m;
		memcpy(t.draw.origin, pos, 12);
		memcpy(t.draw.angles, angles, 12);
		t.draw.scale = scale;
		t.life = life;
		t.alphaFade = alphaFade;
		t.motion = motion;
		if (tempModels_.size() < 256) tempModels_.push_back(t);
	}
}

bool Effects::move(const Engine& e, Motion& m, float pos[3], float dt) {
	if (!m.moving || m.resting) return true;
	if (m.gravity) m.vel[2] -= 800 * dt;
	vec3_t from = {pos[0], pos[1], pos[2]}, to;
	for (int k = 0; k < 3; k++) to[k] = pos[k] + m.vel[k] * dt;
	if (!m.touchDie && !m.bounce) { memcpy(pos, to, 12); return true; }
	trace_t tr = e.imports.trace(from, nullptr, nullptr, to, nullptr, MASK_SOLID);
	if (tr.fraction >= 1 && !tr.startsolid) { memcpy(pos, to, 12); return true; }
	if (m.touchDie && !m.bounce) return false;
	// Bounce: reflect, lose energy, settle when slow.
	for (int k = 0; k < 3; k++) pos[k] = tr.endpos[k] + tr.plane.normal[k] * 0.5f;
	float d = DotProduct(m.vel, tr.plane.normal);
	// A clink on each bounce hard enough to hear, quieter as it slows (a casing
	// skittering to rest), at most four per casing.
	float impact = -d;
	if (!m.bounceSound.empty() && m.bounceSounds < 4 && (!m.bounced || impact > 40)) {
		SoundRequest req;
		req.name = m.bounceSound;
		memcpy(req.origin, pos, 12);
		req.volume = m.bounced ? std::clamp(impact / 250.f, 0.25f, 1.f) : 1.f;
		soundRequests_.push_back(req);
		m.bounceSounds++;
	}
	m.bounced = true;
	for (int k = 0; k < 3; k++) m.vel[k] = (m.vel[k] - 1.6f * d * tr.plane.normal[k]) * 0.5f;
	if (DotProduct(m.vel, m.vel) < 30 * 30 && tr.plane.normal[2] > 0.7f) m.resting = true;
	return true;
}

void Effects::addSprite(const Engine& e, TempSprite t) {
	const SpriteModel* m = loadSprite(e.fs, t.draw.sprite);
	if (!m) return;
	t.frames = int(m->frames.size());
	t.baseScale = t.draw.scale;
	tempSprites_.push_back(t);
}

void Effects::frameCommands(const Engine& e, const std::vector<FrameCommand>& events, const View& view) {
	for (const FrameCommand& c : events) {
		const auto& a = *c.args;
		auto num = [&](size_t i, float def) { return i < a.size() ? float(atof(a[i].c_str())) : def; };
		// "attach <bone> <sprite> [time t] [scale s] [origin x y z] [alphafade] [randomroll]":
		// a sprite riding a bone for a moment (muzzle flashes).
		if (c.name == "attach" && a.size() >= 3) {
			TempSprite t;
			t.draw.entity = c.entity;
			t.draw.bone = a[1];
			t.draw.sprite = a[2];
			t.life = 0.1f;
			for (size_t i = 3; i < a.size(); i++) {
				std::string k = a[i];
				for (char& ch : k) ch = char(tolower((unsigned char)ch));
				if (k == "time") t.life = num(++i, 0.1f);
				else if (k == "scale") t.draw.scale = num(++i, 1);
				else if (k == "origin") { for (int j = 0; j < 3; j++) t.draw.offset[j] = num(++i, 0); }
				else if (k == "alphafade") t.alphaFade = true;
				else if (k == "randomroll") t.draw.roll = rand(0, 360);
			}
			addSprite(e, t);
			continue;
		}
		// "dlight r0 r1 g0 g1 b0 b1 radius ...": muzzle light. The colour pairs read as
		// start/end values (magnum orange, stun gun blue-white, pulse rifle blue);
		// the light lasts a tenth of a second at the shooter.
		if (c.name == "dlight" && a.size() >= 8) {
			const edict_t* ent = e.edict(c.entity);
			const edict_t* shooter = ent->s.parent > 0 ? e.edict(ent->s.parent) : ent;
			TempLight l;
			vec3_t f, r, u, ang = {view.angles[0], view.angles[1], view.angles[2]};
			AngleVectors(ang, f, r, u);
			bool firstPerson = e.number(shooter) == 1;
			for (int k = 0; k < 3; k++) l.light.pos[k] = firstPerson ? view.origin[k] + f[k] * 32 : shooter->s.origin[k];
			l.light.color[0] = num(1, 1); l.light.color[1] = num(3, 0.5f); l.light.color[2] = num(5, 0);
			l.light.radius = num(7, 200);
			l.life = 0.1f;
			tempLights_.push_back(l);
			continue;
		}
		if (c.name == "spawn" || c.name == "bonespawn") { spawnCommand(e, c, view); continue; }
		if (c.name == "spawnparticle" || c.name == "bonespawnparticle") { particleCommand(e, c, view); continue; }
		if (c.name == "shootbeam") { beamCommand(e, c, view); continue; }
		if (c.name == "explosion") {   // "explosion <scale>": the TE_SCALED_EXPLOSION effect at the entity
			float pos[3], axes[3][3];
			if (emitter(e, c.entity, "", view, pos, axes)) explosion(e, pos, num(1, 1));
			continue;
		}
		if (c.name != "shootbullets") continue;
		size_t k = 1;
		if (k < a.size() && !isdigit((unsigned char)a[k][0]) && a[k][0] != '-' && a[k][0] != '.') k++; // optional bone name
		int count = std::clamp(int(num(k, 1)), 1, 32);
		float spread[3] = {num(k + 1, 0), num(k + 2, 0), num(k + 3, 0)}, range = num(k + 4, 8192);
		const edict_t* ent = e.edict(c.entity);
		const edict_t* shooter = ent->s.parent > 0 ? e.edict(ent->s.parent) : ent;
		bool firstPerson = e.number(shooter) == 1;
		float start[3], angles[3];
		for (int i = 0; i < 3; i++) {
			start[i] = firstPerson ? view.origin[i] : shooter->s.origin[i];
			angles[i] = firstPerson ? view.angles[i] : shooter->s.angles[i];
		}
		vec3_t forward, right, up, ang = {angles[0], angles[1], angles[2]};
		AngleVectors(ang, forward, right, up);
		for (int n = 0; n < count; n++) {
			vec3_t end, from = {start[0], start[1], start[2]};
			// Spread is in units at 1000 units distance, like the game's bullet spread.
			float sx = rand(-1, 1) * spread[0] / 1000.f, sy = rand(-1, 1) * spread[1] / 1000.f;
			for (int i = 0; i < 3; i++) end[i] = from[i] + (forward[i] + right[i] * sx + up[i] * sy) * range;
			// The game's own model trace (fulltrace), so impacts land where its shots do.
			trace_t tr = e.imports.fulltrace(from, nullptr, nullptr, end, 0, (edict_t*)shooter, MASK_SHOT);
			if (tr.fraction >= 1 || (tr.surface && (tr.surface->flags & SURF_SKY))) continue;
			if (tr.ent && tr.ent != e.edict(0) && (tr.ent->svflags & SVF_MONSTER)) continue;
			float org[3], normal[3];
			for (int i = 0; i < 3; i++) { normal[i] = tr.plane.normal[i]; org[i] = tr.endpos[i]; }
			impact(e, tr);
			// Bullet hole on world geometry. SiN 1.10's Weapon::BulletHole is never
			// called ("FIXME: Make Bullet holes client side"); this places the same
			// sprite the same way, keeping the newest sv_maxbulletholes (32).
			if (tr.ent == e.edict(0) && !(tr.surface && (tr.surface->flags & SURF_NODRAW))) {
				TempSprite hole;
				hole.draw.sprite = "sprites/bullethole.spr";
				float facing[3] = {-normal[0], -normal[1], normal[2]}, angles[3];
				toAngles(facing, angles);
				for (int i = 0; i < 3; i++) { hole.draw.origin[i] = org[i] + normal[i] * 0.2f; hole.draw.angles[i] = angles[i]; }
				hole.life = 60;
				hole.bulletHole = true;
				int holes = 0;
				for (auto& t : tempSprites_) holes += t.bulletHole;
				if (holes >= 32)
					for (auto it = tempSprites_.begin(); it != tempSprites_.end(); ++it)
						if (it->bulletHole) { tempSprites_.erase(it); break; }
				addSprite(e, hole);
			}
		}
	}
}

void Effects::parse(const Engine& e) {
	if (map_ != e.world.name) { particles_.clear(); tempBeams_.clear(); tempSprites_.clear(); tempLights_.clear(); tempModels_.clear(); pieces_.clear(); map_ = e.world.name; }
	for (const NetMessage& m : e.messages) {
		if (m.data.size() < 2 || m.data[0] != kSvcTempEntity) continue;
		Reader r(m.data);
		r.byte();
		int type = r.byte();
		float org[3], dir[3] = {0, 0, 1};
		switch (type) {
		case TE_GUNSHOT: {   // ricochet: dust puff and sparks
			r.vec(org); r.vec(dir);
			int ricochet = r.byte();
			if (!r.ok) break;
			// sin.exe traces 64 units into the surface for what was hit (0x41d9f0).
			vec3_t from = {org[0] + dir[0], org[1] + dir[1], org[2] + dir[2]}, to;
			for (int k = 0; k < 3; k++) to[k] = org[k] - dir[k] * 64;
			trace_t tr = e.imports.trace(from, nullptr, nullptr, to, nullptr, MASK_SHOT);
			if (tr.fraction < 1) impact(e, tr, ricochet);
			break;
		}
		case TE_STRIKE: {    // fists hitting a surface: org, dir, style (120), surface type
			r.vec(org); r.vec(dir);
			int number = r.byte(), surface = r.byte() & 15;
			if (!r.ok) break;
			if (const Style* st = style(e, number)) burst(st, org, dir, 10, 0);   // sin.exe: 10 particles
			// and a sound by surface type (SURF_TYPE_*), as its strike routine.
			const char* sound = surface == 1 ? "strike_wood" : surface == 2 || surface == 7 || surface == 14 ? "strike_metal"
			                  : surface == 3 || surface == 4 ? "strike_rock" : surface == 15 ? "strike_water" : "strike_dirt";
			SoundRequest req;
			req.name = sound;
			memcpy(req.origin, org, sizeof req.origin);
			soundRequests_.push_back(req);
			break;
		}
		case TE_PARTICLES:   // org, dir, style, count, flags (SpawnBlood, SpawnSparks, ...)
		case TE_RANDOM_PARTICLES: {
			r.vec(org); r.vec(dir);
			int number = r.byte(), count = r.byte(), flags = r.byte();
			if (!r.ok) break;
			const Style* st = style(e, number);
			if (getenv("SIN_DEBUG_PARTICLES"))
				printf("particles: style %d (%s) count %d flags %d -> %zu frames%s\n", number, e.configstrings[CS_LIGHTS + number].c_str(), count,
				       flags, st ? st->frames.size() : 0, st && st->hasAlpha ? " with alpha" : "");
			if (!st) break;
			burst(st, org, dir, count, flags);
			break;
		}
		case TE_ROCKET_EXPLOSION:
		case TE_SCALED_EXPLOSION: {
			r.vec(org);
			float scale = type == TE_SCALED_EXPLOSION ? r.byte() / 64.f : 1.f;
			if (r.ok) explosion(e, org, scale);
			break;
		}
		case TE_TEMPMODEL: { // sprites (and models) the server spawns briefly, e.g. explosions
			int flags = r.byte();
			float angles[3] = {0, 0, 0}, scale = 1, alpha = 1, life = 0.1f;
			int anim = 0, tmFlags = 0, owner = 0;
			VectorClear(org);
			if (flags & TM_ORIGIN) r.vec(org);
			if (flags & TM_ANGLES) r.vec(angles);
			if (flags & TM_ANIM) anim = r.byte();
			if (flags & TM_SCALE) scale = r.shortv() / 256.f;
			if (flags & TM_ALPHA) alpha = r.byte() / 255.f;
			if (flags & TM_FLAGS) tmFlags = r.byte();
			if (flags & TM_OWNER) owner = r.shortv();
			if (flags & TM_LIFE) life = (r.shortv() & 0xffff) / 1000.f;
			int modelindex = r.shortv();
			if (!r.ok || modelindex <= 0 || modelindex >= MAX_MODELS) break;
			const std::string& name = e.configstrings[CS_MODELS + modelindex];
			if (owner > 0 && owner < e.game->num_edicts && !(flags & TM_ORIGIN))
				for (int k = 0; k < 3; k++) org[k] = e.edict(owner)->s.origin[k];
			if (!isSpritePath(name)) {
				// A .def model (SiN 1.10 itself only sends sprites here, but the
				// message allows models): placed, animated and faded as asked.
				const SinModel* m = clientModel(e, name);
				if (!m) break;
				TempModel t;
				t.draw.model = m;
				for (int k = 0; k < 3; k++) { t.draw.origin[k] = org[k]; t.draw.angles[k] = angles[k]; }
				if (tmFlags & TEMPMODEL_RANDOM_PITCH) t.draw.angles[PITCH] = rand(0, 360);
				if (tmFlags & TEMPMODEL_RANDOM_YAW) t.draw.angles[YAW] = rand(0, 360);
				if (tmFlags & TEMPMODEL_RANDOM_ROLL) t.draw.angles[ROLL] = rand(0, 360);
				t.draw.scale = scale;
				t.draw.alpha = alpha;
				t.draw.anim = anim;
				t.life = life;
				t.alphaFade = tmFlags & TEMPMODEL_ALPHAFADE;
				t.animate = tmFlags & (TEMPMODEL_AUTO_ANIMATE | TEMPMODEL_ANIMATE_ONCE);
				t.animateOnce = tmFlags & TEMPMODEL_ANIMATE_ONCE;
				t.fps = (tmFlags & TEMPMODEL_ANIMATE_FAST) ? 20 : 10;
				if (tempModels_.size() < 256) tempModels_.push_back(t);
				break;
			}
			TempSprite t;
			t.draw.sprite = name;
			for (int k = 0; k < 3; k++) { t.draw.origin[k] = org[k]; t.draw.angles[k] = angles[k]; }
			t.draw.scale = scale;
			t.draw.alpha = alpha;
			if (tmFlags & TEMPMODEL_RANDOM_ROLL) t.draw.roll = rand(0, 360);
			t.life = life;
			t.alphaFade = tmFlags & TEMPMODEL_ALPHAFADE;
			t.animate = tmFlags & (TEMPMODEL_AUTO_ANIMATE | TEMPMODEL_ANIMATE_ONCE);
			t.animateOnce = tmFlags & TEMPMODEL_ANIMATE_ONCE;
			t.fps = (tmFlags & TEMPMODEL_ANIMATE_FAST) ? 20 : 10;
			addSprite(e, t);
			break;
		}
		case TE_DLIGHT: {    // org, r, g, b, radius/4, decay, life*25.5 (SpawnTempDlight)
			r.vec(org);
			TempLight l;
			for (int k = 0; k < 3; k++) l.light.color[k] = r.byte() / 255.f;
			l.light.radius = r.byte() * 4.f;
			r.byte();
			l.life = std::max(0.05f, r.byte() / 25.5f);
			if (!r.ok) break;
			memcpy(l.light.pos, org, sizeof org);
			tempLights_.push_back(l);
			break;
		}
		case TE_TESSELATE: { // something breaking (TesselateModel): glass, breakables, ion and quantum deaths
			int flags = r.shortv() & 0xffff;
			TessRequest q;
			VectorClear(org);
			if (flags & TESS_ORIGIN) r.vec(org);
			if (flags & TESS_DIR) r.vec(q.dir);
			if (flags & TESS_ENTNUM) q.entity = r.shortv();
			if (flags & TESS_MINSIZE) q.minSize = r.byte();
			if (flags & TESS_MAXSIZE) q.maxSize = r.byte();
			if (flags & TESS_POWER) q.power = float(r.byte());
			if (flags & TESS_PERCENT) q.percent = float(r.byte());
			q.thickness = (flags & TESS_THICK) ? r.byte() : q.minSize;
			if (flags & TESS_LIGHTSTYLE) q.lightstyle = r.byte();
			q.type = (flags & TESS_TYPE) ? r.byte() : TESSELATE_FALL;   // sin.exe: 1 when not sent
			if (!r.ok) break;
			memcpy(q.origin, org, sizeof org);
			if (q.entity <= 0) {   // no entity: the world surface behind the point (sin.exe 0x41d9f0)
				vec3_t from = {org[0], org[1], org[2]}, to;
				for (int k = 0; k < 3; k++) to[k] = org[k] + q.dir[k] * 64;
				trace_t tr = e.imports.trace(from, nullptr, nullptr, to, nullptr, MASK_SHOT);
				if (tr.fraction >= 1 || !tr.surface) break;
				q.entity = 0;
				q.surface = tr.surface->groupname;
				for (int k = 0; k < 3; k++) { q.dir[k] = -q.dir[k]; q.origin[k] = tr.endpos[k]; }
				tessRequests_.push_back(q);
				break;
			}
			if (q.entity >= e.game->num_edicts) break;
			tessRequests_.push_back(q);   // brush entities and models: cut by the renderer as the original
			break;
		}
		default: break;      // beams and others: later blocks
		}
	}
}

// Trails behind moving entities (sin.exe 0x40b7f0, from Quake II's
// CL_DiminishingTrail), every half unit between where the entity was and where
// it is: a particle when rand & 1023 is below the trail count, which starts at
// 1024 and loses 5 a step down to 100. Spread 1 / 5 (orgscale / velscale), 2 / 10
// above 800, 4 / 15 above 900; no acceleration, 40 units/s extra fall. EF_GIB:
// blood (light style 127, PARTICLE_RANDOM: one frame, fading over 3 s); EF_ROCKET
// (SiN's bit 1): gunsmoke (style 120).
void Effects::entityTrails(const Engine& e) {
	trailPass_++;
	for (int i = 1; i < e.game->num_edicts; i++) {
		const edict_t* ent = e.edict(i);
		if (!ent->inuse || !(ent->s.effects & (EF_GIB | EF_ROCKET))) continue;
		auto [it, fresh] = entityTrails_.try_emplace(i);
		EntityTrail& t = it->second;
		bool gone = !fresh && t.seen != trailPass_ - 1;
		t.seen = trailPass_;
		if (fresh || gone) { memcpy(t.last, ent->s.origin, sizeof t.last); t.count = 1024; continue; }
		float move[3], vec[3];
		memcpy(move, t.last, sizeof move);
		for (int k = 0; k < 3; k++) vec[k] = ent->s.origin[k] - t.last[k];
		float len = std::sqrt(vec[0] * vec[0] + vec[1] * vec[1] + vec[2] * vec[2]);
		memcpy(t.last, ent->s.origin, sizeof t.last);
		if (len <= 0 || len > 1024) continue;   // still, or moved by a teleport
		for (int k = 0; k < 3; k++) vec[k] *= 0.5f / len;
		float orgScale = t.count > 900 ? 4 : t.count > 800 ? 2 : 1, velScale = t.count > 900 ? 15 : t.count > 800 ? 10 : 5;
		bool gib = ent->s.effects & EF_GIB;
		const Style* st = style(e, gib ? 127 : 120);
		while (len > 0) {
			len -= 0.5f;
			if (st && int(rng_() & 1023) < t.count && particles_.size() < kMaxParticles) {
				Particle p{};
				p.style = st;
				for (int k = 0; k < 3; k++) {
					p.org[k] = p.pos[k] = move[k] + rand(-1, 1) * orgScale;
					p.vel[k] = rand(-1, 1) * velScale;
				}
				p.vel[2] -= 40;
				p.accelZ = 0;
				if (gib) p.frame = int(rng_() % st->frames.size());
				p.size = -1.5f;
				p.life = 1e9f;
				particles_.push_back(p);
			}
			t.count = std::max(100, t.count - 5);
			for (int k = 0; k < 3; k++) move[k] += vec[k];
		}
	}
	for (auto it = entityTrails_.begin(); it != entityTrails_.end();)
		it = it->second.seen == trailPass_ ? std::next(it) : entityTrails_.erase(it);
}

void Effects::update(const Engine& e, float dt) {
	entityTrails(e);
	// Breaking pieces (sin.exe 0x41b200): a step every 0.1 s, drawn in between;
	// falling-and-trailing ones leave a particle of their light style while
	// they move (each frame in the original; here 30 a second, its frame rate then).
	debrisClock_ += double(dt) * 1000;
	trailClock_ += dt;
	bool trail = trailClock_ >= 1.f / 30;
	if (trail) trailClock_ = std::fmod(trailClock_, 1.f / 30);
	debrisDraws_.clear();
	size_t keepP = 0;
	for (Piece& p : pieces_) {
		if (debrisClock_ >= p.die) continue;
		float frac = float((debrisClock_ - p.last) * 0.001);
		if (frac >= 0.1f) {
			p.alpha += p.fade * frac;
			p.drawAlpha = std::min(p.alpha, 1.f);
			if (p.alpha <= 0) continue;
			memcpy(p.oldOrigin, p.origin, sizeof p.origin);
			memcpy(p.oldAngles, p.angles, sizeof p.angles);
			p.last = debrisClock_;
			frac = 0;
			if (p.type == TESSELATE_FALL || p.type == TESSELATE_FALLANDTRAIL) stepPiece(e, p);
			else if (p.type == TESSELATE_EXPANDANDSHRINK || p.type == TESSELATE_IMPLODE) stepBurstPiece(p);
		}
		frac *= 10;
		if (p.flags & 1) {
			bool moved = false;
			for (int k = 0; k < 3; k++) {
				p.drawOrigin[k] = p.oldOrigin[k] + (p.origin[k] - p.oldOrigin[k]) * frac;
				moved |= p.origin[k] != p.oldOrigin[k];
			}
			if (moved && trail && (p.type == TESSELATE_FALLANDTRAIL || p.type == TESSELATE_EXPANDANDSHRINK))
				if (const Style* st = style(e, p.lightstyle)) { float zero[3] = {0, 0, 0}; burst(st, p.drawOrigin, zero, 1, 0); }
		} else memcpy(p.drawOrigin, p.origin, sizeof p.origin);
		if (p.flags & 2)
			for (int k = 0; k < 3; k++) {
				float a = p.oldAngles[k], b = p.angles[k];
				if (b - a > 180) b -= 360; else if (b - a < -180) b += 360;
				p.drawAngles[k] = a + frac * (b - a);
			}
		else memcpy(p.drawAngles, p.angles, sizeof p.angles);
		pieces_[keepP++] = p;
		// As ref_gl turned pieces (0x12016310): yaw about z, then pitch about y and
		// roll about x, both positive (models turn the other way in pitch and roll).
		DebrisDraw d;
		d.texture = p.texture; d.alpha = p.drawAlpha; d.count = p.count;
		const float rad = float(M_PI) / 180;
		float cy = std::cos(p.drawAngles[1] * rad), sy = std::sin(p.drawAngles[1] * rad);
		float cp = std::cos(p.drawAngles[0] * rad), sp = std::sin(p.drawAngles[0] * rad);
		float cr = std::cos(p.drawAngles[2] * rad), sr = std::sin(p.drawAngles[2] * rad);
		for (int v = 0; v < p.count * 3; v++) {
			const float* l = p.local[v];
			float a[3] = {l[0], l[1] * cr - l[2] * sr, l[1] * sr + l[2] * cr};          // roll about x
			float b[3] = {a[0] * cp + a[2] * sp, a[1], -a[0] * sp + a[2] * cp};         // pitch about y
			float c[3] = {b[0] * cy - b[1] * sy, b[0] * sy + b[1] * cy, b[2]};          // yaw about z
			for (int k = 0; k < 3; k++) d.pos[v][k] = p.drawOrigin[k] + c[k];
			memcpy(d.st[v], p.st[v], 8);
			memcpy(d.rgb[v], p.rgb[v], 12);
		}
		debrisDraws_.push_back(d);
	}
	pieces_.resize(keepP);

	// Sprites: animate, fade, expire.
	spriteDraws_.clear();
	size_t keepS = 0;
	for (TempSprite& t : tempSprites_) {
		t.age += dt;
		if (!move(e, t.motion, t.draw.origin, dt)) continue;
		int frame = t.animate ? int(t.age * t.fps) : t.draw.frame;
		if (t.age >= t.life || (t.animateOnce && frame >= t.frames)) continue;
		float fade = t.sinFade > 0 ? 1 - 15 * t.age * t.age / t.sinFade : 1;
		if (fade <= 0) continue;
		tempSprites_[keepS++] = t;
		SpriteDraw d = t.draw;
		d.alpha *= fade;
		if (t.growRate > 0) d.scale = t.growRate * t.age;
		d.frame = t.animate ? (t.animateOnce ? frame : frame % std::max(1, t.frames)) : t.draw.frame;
		if (t.alphaFade) d.alpha *= 1 - t.age / t.life;
		if (t.scaleAnim) d.scale = t.baseScale * (t.age / t.life);
		spriteDraws_.push_back(d);
	}
	tempSprites_.resize(keepS);
	modelDraws_.clear();
	size_t keepM = 0;
	for (TempModel& t : tempModels_) {
		t.age += dt;
		if (t.age >= t.life || !move(e, t.motion, t.draw.origin, dt)) continue;
		if (t.motion.moving && !t.motion.resting) t.draw.angles[0] += 720 * dt;   // tumble while flying
		if (t.animate && t.draw.model && t.draw.anim >= 0 && t.draw.anim < int(t.draw.model->animations.size())) {
			int frames = std::max(1, int(t.draw.model->animations[size_t(t.draw.anim)].frames.size()));
			int frame = int(t.age * t.fps);
			if (t.animateOnce && frame >= frames) continue;
			t.draw.frame = frame % frames;
		}
		float fade = t.sinFade > 0 ? 1 - 15 * t.age * t.age / t.sinFade : 1;
		if (fade <= 0) continue;
		tempModels_[keepM++] = t;
		ModelDraw d = t.draw;
		d.alpha *= fade;
		if (t.growRate > 0) d.scale = t.growRate * t.age;
		if (t.alphaFade) d.alpha *= 1 - t.age / t.life;
		modelDraws_.push_back(d);
	}
	tempModels_.resize(keepM);
	// Beams from "shootbeam": drawn for their life.
	beamDraws_.clear();
	size_t keepB = 0;
	for (TempBeam& b : tempBeams_) {
		b.age += dt;
		if (b.age >= b.life) continue;
		tempBeams_[keepB++] = b;
		beamDraws_.push_back(b.draw);
	}
	tempBeams_.resize(keepB);
	// Lights: fade out over their life; entities flagged RF_DLIGHT glow steadily.
	lightDraws_.clear();
	size_t keepL = 0;
	for (TempLight& l : tempLights_) {
		l.age += dt;
		if (l.age >= l.life) continue;
		tempLights_[keepL++] = l;
		DynamicLight d = l.light;
		float f = 1 - l.age / l.life;
		for (int k = 0; k < 3; k++) d.color[k] *= f;
		lightDraws_.push_back(d);
	}
	tempLights_.resize(keepL);
	for (int i = 1; i < e.game->num_edicts; i++) {
		const edict_t* ent = e.edict(i);
		if (!ent->inuse || !(ent->s.renderfx & RF_DLIGHT) || ent->s.radius <= 0) continue;
		DynamicLight d;
		memcpy(d.pos, ent->s.origin, sizeof d.pos);
		d.radius = float(ent->s.radius);
		d.color[0] = ent->s.color_r; d.color[1] = ent->s.color_g; d.color[2] = ent->s.color_b;
		lightDraws_.push_back(d);
	}
	visible_.clear();
	size_t keep = 0;
	for (Particle& p : particles_) {
		p.age += dt;
		if (p.style) {   // sin.exe: colour from the style, animated (dies after its last frame) or fixed and fading
			const Style& st = *p.style;
			size_t f = p.frame >= 0 ? size_t(p.frame) : size_t(p.age * 10);
			if (f >= st.frames.size()) continue;
			float c[4];
			for (int k = 0; k < 4; k++) c[k] = st.frames[f][size_t(k)] / 255.f;
			if (!st.hasAlpha) c[3] = 1;
			if (p.frame >= 0) c[3] -= p.age / 3;
			if (c[3] <= 0) continue;
			for (int k = 0; k < 3; k++) p.pos[k] = p.org[k] + p.vel[k] * p.age;
			p.pos[2] += p.accelZ * p.age * p.age;
			particles_[keep++] = p;
			Particle3D v;
			memcpy(v.pos, p.pos, sizeof v.pos);
			v.size = p.size;
			memcpy(v.color, c, sizeof c);
			v.additive = p.additive;
			visible_.push_back(v);
			continue;
		}
		if (p.age >= p.life) continue;
		float damp = std::max(0.f, 1 - p.drag * dt);
		for (int k = 0; k < 3; k++) { p.vel[k] *= damp; p.pos[k] += p.vel[k] * dt; }
		p.vel[2] -= 800 * p.gravity * dt;
		particles_[keep++] = p;
		float t = p.age / p.life, fade = 1 - t * t;   // hold, then fade out
		Particle3D v;
		memcpy(v.pos, p.pos, sizeof v.pos);
		v.size = p.size;
		v.color[0] = p.color[0]; v.color[1] = p.color[1]; v.color[2] = p.color[2];
		v.color[3] = p.color[3] * fade;
		v.additive = p.additive;
		visible_.push_back(v);
	}
	particles_.resize(keep);
	// The original menu's switches (cl_particles, cl_lights).
	if (!particlesOn) { particles_.clear(); visible_.clear(); }
	if (!lightsOn) lightDraws_.clear();
}

} // namespace sinclient
