// game_import_t implementation. Services are either implemented for real or
// counted in engine.unimplemented so a run reports exactly what is still missing.
#include <filesystem>
#include "engine.h"
#include "world.h"
#include "models.h"
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>

extern "C" void PreviewEnginePmove(pmove_t* pmove); // Quake II pmove adapted for SiN (pmove.c)

namespace sinengine {

#define COUNT(name) (engine.calls[name]++)
#define MISSING(name) (engine.calls[name]++, engine.unimplemented[name]++)

static std::string format(const char* fmt, va_list args) {
	char buffer[8192];
	vsnprintf(buffer, sizeof buffer, fmt, args);
	return buffer;
}

// ---------------------------------------------------------------- printing
static void bprintf(int, const char* fmt, ...) { COUNT("bprintf"); va_list a; va_start(a, fmt); fputs(format(fmt, a).c_str(), stdout); va_end(a); }
static void dprintf_(const char* fmt, ...) { COUNT("dprintf"); va_list a; va_start(a, fmt); fputs(format(fmt, a).c_str(), stdout); va_end(a); }
static void printf_(const char* fmt, ...) { COUNT("printf"); va_list a; va_start(a, fmt); fputs(format(fmt, a).c_str(), stdout); va_end(a); }
static void cprintf(edict_t*, int, const char* fmt, ...) { COUNT("cprintf"); va_list a; va_start(a, fmt); fputs(format(fmt, a).c_str(), stdout); va_end(a); }
static void centerprintf(edict_t*, const char* fmt, ...) { COUNT("centerprintf"); va_list a; va_start(a, fmt); engine.centerPrints.push_back(format(fmt, a)); va_end(a); }
static void error(const char* fmt, ...) {
	COUNT("error");
	va_list a; va_start(a, fmt); std::string message = format(fmt, a); va_end(a);
	throw std::runtime_error("Game error: " + message);
}

// ---------------------------------------------------------------- configstrings and indices
static void configstring(int num, const char* string) {
	COUNT("configstring");
	if (num < 0 || num >= MAX_CONFIGSTRINGS) error("configstring: bad index %i", num);
	engine.configstrings[num] = string ? string : "";
}

int Engine::findIndex(int start, int max, const char* name, bool create) {
	if (!name || !name[0]) return 0;
	for (int i = 1; i < max; i++) {
		if (configstrings[start + i].empty()) {
			if (!create) return 0;
			configstrings[start + i] = name;
			return i;
		}
		if (configstrings[start + i] == name) return i;
	}
	error("findIndex: overflow");
	return 0;
}
static int modelindex(const char* n) { COUNT("modelindex"); return engine.findIndex(CS_MODELS, MAX_MODELS, n, true); }
static int soundindex(const char* n) { COUNT("soundindex"); return engine.findIndex(CS_SOUNDS, MAX_SOUNDS, n, true); }
static int imageindex(const char* n) { COUNT("imageindex"); return engine.findIndex(CS_IMAGES, MAX_IMAGES, n, true); }
static int itemindex(const char* n) { COUNT("itemindex"); return engine.findIndex(CS_ITEMS, MAX_ITEMS, n, true); }

// ---------------------------------------------------------------- entity linking and collision
static void linkentity(edict_t* ent) { COUNT("linkentity"); SV_LinkEdict(ent); }
static void unlinkentity(edict_t* ent) { COUNT("unlinkentity"); SV_UnlinkEdict(ent); }
static int BoxEdicts(vec3_t mins, vec3_t maxs, edict_t** list, int maxcount, int areatype) {
	COUNT("BoxEdicts");
	return SV_AreaEdicts(mins, maxs, list, maxcount, areatype);
}

static void setmodel(edict_t* ent, const char* name) {
	COUNT("setmodel");
	if (!name) error("setmodel: NULL");
	// The world (edict 0) is model 1 and never linked, as in Quake II. SiN's World
	// stores its model as "*1", which a save game replays through setmodel; as an
	// inline model that would be the first door/platform (or nothing at all).
	if (ent == engine.edict(0)) { ent->s.modelindex = 1; return; }
	ent->s.modelindex = modelindex(name);
	if (name[0] == '*') { // inline brush models set their size immediately (as Quake II's PF_setmodel)
		cmodel_t* model = CM_InlineModel(name);
		VectorCopy(model->mins, ent->mins);
		VectorCopy(model->maxs, ent->maxs);
		SV_LinkEdict(ent);
	}
}

static trace_t trace(vec3_t start, vec3_t mins, vec3_t maxs, vec3_t end, edict_t* passent, int mask) {
	COUNT("trace");
	static vec3_t zero = {0, 0, 0};
	trace_t t = SV_Trace(start, mins ? mins : zero, maxs ? maxs : zero, end, passent, mask);
	VectorSubtract(end, start, t.dir);
	VectorNormalize(t.dir);
	return t;
}
static const char* Group_NumToName(int i, int n);

// The line start-end against a .def model's triangles in its current pose
// (animation frame, angles, scale, as the renderer draws it). Fills the
// nearest hit: fraction along the line, group, triangle, point and normal.
static bool meshHit(const edict_t* e, const vec3_t start, const vec3_t end, float& frac, sinmdl_intersection_t& hit) {
	SinModel* m = models.get(e->s.modelindex);
	if (!m || m->animations.empty() || m->groups.empty()) return false;
	const auto& anim = m->animations[size_t(std::clamp(e->s.anim, 0, int(m->animations.size()) - 1))];
	if (anim.frames.empty()) return false;
	const auto& frame = anim.frames[size_t(std::clamp(e->s.frame, 0, int(anim.frames.size()) - 1))];
	const auto& pos = frame.positions;
	float scale = e->s.scale > 0 ? e->s.scale : 1;
	vec3_t f, r, u, a = {e->s.angles[0], e->s.angles[1], e->s.angles[2]};
	AngleVectors(a, f, r, u);
	auto world = [&](const Vec3& p, vec3_t out) {   // columns forward, left, up (the renderer's entityMatrix)
		for (int k = 0; k < 3; k++) out[k] = e->s.origin[k] + (f[k] * p.x - r[k] * p.y + u[k] * p.z) * scale;
	};
	vec3_t dir;
	VectorSubtract(end, start, dir);
	// As sin.exe's model trace (1.11 0x4575e0): only
	// triangles facing the shooter count: two or more of their vertex normals
	// (Quake II's 162, the 4th byte of each vertex) point against the line,
	// unless their group is two-sided; nodraw and masked groups never count. So
	// a shot from inside a model (the helicopter the player rides) leaves it.
	// Without normals, the face: triangles wind clockwise from outside, so
	// (v1-v0)x(v2-v0) points inward.
	static const float anorms[162][3] = {
#include "anorms.h"
	};
	bool facing[162];
	for (int n = 0; n < 162; n++) {
		const float* v = anorms[n];
		vec3_t w;
		for (int k = 0; k < 3; k++) w[k] = f[k] * v[0] - r[k] * v[1] + u[k] * v[2];
		facing[n] = DotProduct(w, dir) < 0;
	}
	bool useNormals = frame.normals.size() == pos.size();
	bool found = false;
	for (size_t g = 0; g < m->groups.size(); g++) {
		int flags = m->groups[g].flags;
		if (flags & (MDL_GROUP_NODRAW | MDL_GROUP_MASKED)) continue;
		bool twoSided = flags & MDL_GROUP_TWOSIDED;
		for (size_t ti = 0; ti < m->groups[g].triangles.size(); ti++) {
			const auto& tri = m->groups[g].triangles[ti];
			if (size_t(tri[0]) >= pos.size() || size_t(tri[1]) >= pos.size() || size_t(tri[2]) >= pos.size()) continue;
			vec3_t v0, v1, v2, e1, e2, p, q, s, inward;
			world(pos[size_t(tri[0])], v0); world(pos[size_t(tri[1])], v1); world(pos[size_t(tri[2])], v2);
			VectorSubtract(v1, v0, e1);
			VectorSubtract(v2, v0, e2);
			CrossProduct(e1, e2, inward);
			if (!twoSided) {
				if (useNormals) {
					int n = 0;
					for (int k = 0; k < 3; k++) n += frame.normals[size_t(tri[k])] < 162 && facing[frame.normals[size_t(tri[k])]];
					if (n < 2) continue;   // seen from behind
				} else if (DotProduct(inward, dir) <= 0) continue;
			}
			CrossProduct(dir, e2, p);
			float det = DotProduct(e1, p);
			if (std::fabs(det) < 1e-8f) continue;   // parallel
			float inv = 1 / det;
			VectorSubtract(start, v0, s);
			float bu = DotProduct(s, p) * inv;
			if (bu < 0 || bu > 1) continue;
			CrossProduct(s, e1, q);
			float bv = DotProduct(dir, q) * inv;
			if (bv < 0 || bu + bv > 1) continue;
			float t = DotProduct(e2, q) * inv;
			if (t < 0 || t > 1 || (found && t >= frac)) continue;
			found = true;
			frac = t;
			hit.valid = true;
			hit.group = hit.parentgroup = int(g);
			hit.tri_num = int(ti);
			hit.damage_multiplier = m->groups[g].damage;
			for (int k = 0; k < 3; k++) hit.position[k] = start[k] + dir[k] * t;
			CrossProduct(e1, e2, hit.normal);
			VectorNormalize(hit.normal);
			if (DotProduct(hit.normal, dir) > 0) VectorScale(hit.normal, -1, hit.normal);   // facing the shooter
		}
	}
	return found;
}

// SiN's fulltrace: a trace that also intersects model triangles, so a hit
// reports the body part (trace.intersect: group, damage multiplier) for
// location damage, per-part armour and ricochets. A model whose box the line
// reaches, or starts inside (sin.exe tests those too), counts only where the
// line meets its triangles; otherwise the line carries on past it (set aside,
// not solid, and traced again from the start, the shooter still ignored).
static trace_t fulltrace(vec3_t start, vec3_t mins, vec3_t maxs, vec3_t end, float, edict_t* pass, int mask) {
	engine.calls["fulltrace"]++;
	trace_t t{};
	std::vector<std::pair<edict_t*, solid_t>> setAside;
	for (int tries = 0; tries < 8; tries++) {
		t = trace(start, mins, maxs, end, pass, mask);
		edict_t* hitEnt = t.ent;
		if (!hitEnt || hitEnt == engine.edict(0) || hitEnt->solid != SOLID_BBOX) break;
		const std::string& name = engine.configstrings[CS_MODELS + hitEnt->s.modelindex];
		if (name.size() < 4 || name.compare(name.size() - 4, 4, ".def") != 0) break;
		if (!models.get(hitEnt->s.modelindex) || models.get(hitEnt->s.modelindex)->animations.empty()) break;   // no mesh: the box stands in
		if (hitEnt->svflags & SVF_USEBBOX) break;                                                                // the game asked for its box
		float frac = 1;
		sinmdl_intersection_t hit{};
		if (meshHit(hitEnt, start, end, frac, hit)) {
			t.fraction = frac;
			t.startsolid = t.allsolid = false;
			VectorCopy(hit.position, t.endpos);
			VectorCopy(hit.normal, t.plane.normal);
			t.intersect = hit;
			break;
		}
		// Through the gap (between the legs, past an arm, out of a helicopter): beyond this model.
		setAside.push_back({hitEnt, hitEnt->solid});
		hitEnt->solid = SOLID_NOT;
	}
	for (auto& [ent, solid] : setAside) ent->solid = solid;
	static bool debug = getenv("SIN_DEBUG_FULLTRACE") != nullptr;
	if (debug)
		printf("[fulltrace] t %.1f player %.0f %.0f %.0f pass %d start %.0f %.0f %.0f end %.0f %.0f %.0f -> frac %.3f ent %d (%s) startsolid %d group %s x%.2f\n",
		       engine.time, engine.edict(1)->s.origin[0], engine.edict(1)->s.origin[1], engine.edict(1)->s.origin[2],
		       pass ? engine.number(pass) : -1, start[0], start[1], start[2], end[0], end[1], end[2], t.fraction,
		       t.ent ? engine.number(t.ent) : -1, t.ent ? engine.configstrings[CS_MODELS + t.ent->s.modelindex].c_str() : "", t.startsolid,
		       t.intersect.valid && t.ent ? Group_NumToName(t.ent->s.modelindex, t.intersect.group) : "-", t.intersect.valid ? t.intersect.damage_multiplier : 0.f);
	return t;
}
static int pointcontents(vec3_t p) { COUNT("pointcontents"); return SV_PointContents(p); }

// Quake II's PF_inPVS / PF_inPHS.
static qboolean inVisSet(vec3_t p1, vec3_t p2, bool hearing) {
	int leaf = CM_PointLeafnum(p1);
	int area1 = CM_LeafArea(leaf);
	byte* mask = hearing ? CM_ClusterPHS(CM_LeafCluster(leaf)) : CM_ClusterPVS(CM_LeafCluster(leaf));
	leaf = CM_PointLeafnum(p2);
	int cluster = CM_LeafCluster(leaf);
	int area2 = CM_LeafArea(leaf);
	if (cluster == -1) return false;
	if (mask && !(mask[cluster >> 3] & (1 << (cluster & 7)))) return false;
	return CM_AreasConnected(area1, area2);
}
static qboolean inPVS(vec3_t p1, vec3_t p2) { COUNT("inPVS"); return inVisSet(p1, p2, false); }
static qboolean inPHS(vec3_t p1, vec3_t p2) { COUNT("inPHS"); return inVisSet(p1, p2, true); }
static void SetAreaPortalState(int portal, qboolean open) { COUNT("SetAreaPortalState"); CM_SetAreaPortalState(portal, open); }
static qboolean AreasConnected(int a, int b) { COUNT("AreasConnected"); return CM_AreasConnected(a, b); }
static void Pmove(pmove_t* pm) { COUNT("Pmove"); PreviewEnginePmove(pm); }

// ---------------------------------------------------------------- sound and network messages
static void sound(edict_t* ent, int channel, int index, float volume, float attenuation, float timeofs, float pitch, float fadetime, int flags) {
	COUNT("sound");
	SoundEvent e{};
	e.entity = ent ? engine.number(ent) : 0;
	if (ent) VectorCopy(ent->s.origin, e.origin);
	e.channel = channel; e.soundindex = index; e.volume = volume; e.attenuation = attenuation;
	e.timeofs = timeofs; e.pitch = pitch; e.fadetime = fadetime; e.flags = flags;
	engine.sounds.push_back(e);
}
static void positioned_sound(vec3_t origin, edict_t* ent, int channel, int index, float volume, float attenuation, float timeofs, float pitch, float fadetime, int flags) {
	COUNT("positioned_sound");
	SoundEvent e{};
	e.entity = ent ? engine.number(ent) : 0;
	e.positioned = true;
	if (origin) VectorCopy(origin, e.origin); else if (ent) VectorCopy(ent->s.origin, e.origin);
	e.channel = channel; e.soundindex = index; e.volume = volume; e.attenuation = attenuation;
	e.timeofs = timeofs; e.pitch = pitch; e.fadetime = fadetime; e.flags = flags;
	engine.sounds.push_back(e);
}

static void put(const void* p, size_t n) { auto* b = (const uint8_t*)p; engine.messageBuffer.insert(engine.messageBuffer.end(), b, b + n); }
static void WriteChar(int c) { COUNT("WriteChar"); int8_t v = int8_t(c); put(&v, 1); }
static void WriteByte(int c) { COUNT("WriteByte"); uint8_t v = uint8_t(c); put(&v, 1); }
static void WriteShort(int c) { COUNT("WriteShort"); int16_t v = int16_t(c); put(&v, 2); }
static void WriteLong(int c) { COUNT("WriteLong"); int32_t v = c; put(&v, 4); }
static void WriteFloat(float f) { COUNT("WriteFloat"); put(&f, 4); }
static void WriteString(const char* s) { COUNT("WriteString"); if (!s) s = ""; put(s, strlen(s) + 1); }
static void WritePosition(vec3_t p) { COUNT("WritePosition"); put(p, 12); }
static void WriteDir(vec3_t d) { COUNT("WriteDir"); put(d, 12); }
static void WriteAngle(float f) { COUNT("WriteAngle"); put(&f, 4); }
static void multicast(vec3_t origin, multicast_t to) {
	COUNT("multicast");
	NetMessage m{};
	m.to = 0; m.multicast = to; m.reliable = to >= MULTICAST_ALL_R;
	if (origin) VectorCopy(origin, m.origin);
	m.data.swap(engine.messageBuffer);
	engine.messages.push_back(std::move(m));
}
static void unicast(edict_t* ent, qboolean reliable) {
	COUNT("unicast");
	NetMessage m{};
	m.to = ent ? engine.number(ent) : 0; m.reliable = reliable;
	m.data.swap(engine.messageBuffer);
	engine.messages.push_back(std::move(m));
}

// Duration of a WAV file in seconds (the game uses it to time dialogue and scripts).
static float SoundLength(const char* path) {
	COUNT("SoundLength");
	if (!path) return 0;
	Bytes b;
	if (!engine.fs.read(std::string("sound/") + path, b) && !engine.fs.read(path, b)) return 0;
	if (b.size() < 12 || memcmp(b.data(), "RIFF", 4) || memcmp(b.data() + 8, "WAVE", 4)) return 0;
	uint32_t byteRate = 0, dataSize = 0;
	for (size_t p = 12; p + 8 <= b.size();) {
		uint32_t size = b[p + 4] | b[p + 5] << 8 | b[p + 6] << 16 | uint32_t(b[p + 7]) << 24;
		if (!memcmp(&b[p], "fmt ", 4) && p + 16 <= b.size()) byteRate = b[p + 16] | b[p + 17] << 8 | b[p + 18] << 16 | uint32_t(b[p + 19]) << 24;
		if (!memcmp(&b[p], "data", 4)) { dataSize = size; break; }
		p += 8 + size + (size & 1);
	}
	return byteRate ? float(dataSize) / float(byteRate) : 0;
}

// ---------------------------------------------------------------- memory
struct TagHeader { TagHeader* prev; TagHeader* next; int tag; int size; };
static TagHeader tagged = {&tagged, &tagged, 0, 0};
static void* TagMalloc(int size, int tag) {
	COUNT("TagMalloc");
	auto* h = (TagHeader*)calloc(1, sizeof(TagHeader) + size);
	if (!h) error("TagMalloc: out of memory");
	h->tag = tag; h->size = size;
	h->next = tagged.next; h->prev = &tagged; tagged.next->prev = h; tagged.next = h;
	return h + 1;
}
static void TagFree(void* block) {
	COUNT("TagFree");
	if (!block) return;
	auto* h = (TagHeader*)block - 1;
	h->prev->next = h->next; h->next->prev = h->prev;
	free(h);
}
static void FreeTags(int tag) {
	COUNT("FreeTags");
	for (TagHeader* h = tagged.next; h != &tagged;) { TagHeader* next = h->next; if (h->tag == tag) TagFree(h + 1); h = next; }
}

// ---------------------------------------------------------------- cvars and commands
static cvar_t* cvar_set(const char* name, const char* value);
static cvar_t* cvar(const char* name, const char* value, int flags) {
	COUNT("cvar");
	auto it = engine.cvars.find(name);
	if (it != engine.cvars.end()) { it->second->flags |= flags; return it->second; }
	if (!value) return nullptr;
	auto* v = new cvar_t{};
	v->name = strdup(name);
	v->string = strdup(value);
	v->value = float(atof(value));
	v->flags = flags;
	v->modified = true;
	engine.cvars[name] = v;
	return v;
}
static cvar_t* cvar_set(const char* name, const char* value) {
	COUNT("cvar_set");
	cvar_t* v = cvar(name, value, 0);
	if (strcmp(v->string, value)) { free(v->string); v->string = strdup(value); v->value = float(atof(value)); v->modified = true; }
	return v;
}
static cvar_t* cvar_forceset(const char* name, const char* value) { return cvar_set(name, value); }
static int argc() { COUNT("argc"); return int(engine.args.size()); }
static const char* argv(int n) { COUNT("argv"); return n >= 0 && n < int(engine.args.size()) ? engine.args[n].c_str() : ""; }
static const char* args() { COUNT("args"); return engine.argsLine.c_str(); }
static void AddCommandString(const char* text) { COUNT("AddCommandString"); if (text) engine.addCommand(text); }
static void DebugGraph(float, int) {}

// ---------------------------------------------------------------- files
static int LoadFile(const char* path, void** buffer, int tag) {
	COUNT("LoadFile");
	Bytes data;
	if (!engine.fs.read(path, data)) { if (buffer) *buffer = nullptr; return -1; }
	if (buffer) {
		char* b = (char*)TagMalloc(int(data.size()) + 1, tag);
		memcpy(b, data.data(), data.size());
		*buffer = b;
	}
	return int(data.size());
}
static const char* GameDir() { COUNT("GameDir"); return engine.fs.baseDir().c_str(); }
static const char* PlayerDir() { COUNT("PlayerDir"); return engine.fs.baseDir().c_str(); }
// Creates the folders leading up to a file path (the game's Archiver writes saves with fopen).
static void CreatePath(const char* path) {
	COUNT("CreatePath");
	std::string p = path ? path : "";
	size_t slash = p.find_last_of('/');
	if (slash != std::string::npos && slash > 0) {
		std::error_code ec;
		std::filesystem::create_directories(p.substr(0, slash), ec);
	}
}

// ---------------------------------------------------------------- models (.def / .sbm / .sam)
static SinModel* model(int index) { return models.get(index); }
static ModelAnimation* anim(int index, int a) {
	SinModel* m = model(index);
	return m && a >= 0 && a < int(m->animations.size()) ? &m->animations[a] : nullptr;
}
static ModelAnimation::Frame* frame(int index, int a, int f) {
	ModelAnimation* an = anim(index, a);
	return an && f >= 0 && f < int(an->frames.size()) ? &an->frames[f] : nullptr;
}
static qboolean IsModel(int i) { COUNT("IsModel"); return model(i) != nullptr; }
static int NumAnims(int i) { COUNT("NumAnims"); SinModel* m = model(i); return m ? int(m->animations.size()) : 0; }
static int NumSkins(int i) { COUNT("NumSkins"); SinModel* m = model(i); return m ? int(m->skins.size()) : 0; }
static int NumGroups(int i) { COUNT("NumGroups"); SinModel* m = model(i); return m ? int(m->groups.size()) : 0; }
static sinmdl_cmd_t* InitCommands(int i) { COUNT("InitCommands"); SinModel* m = model(i); return m ? m->serverInitCmd : nullptr; }
static void CalculateBounds(int i, float scale, vec3_t mins, vec3_t maxs) {
	COUNT("CalculateBounds");
	SinModel* m = model(i);
	if (m) m->bounds(scale, mins, maxs); else { VectorClear(mins); VectorClear(maxs); }
}
static const char* Anim_NameForNum(int i, int a) { COUNT("Anim_NameForNum"); ModelAnimation* an = anim(i, a); return an ? an->name.c_str() : ""; }
static int Anim_NumForName(int i, const char* n) { COUNT("Anim_NumForName"); SinModel* m = model(i); return m && n ? m->animForName(n) : -1; }
static int Anim_Random(int i, const char* n) { COUNT("Anim_Random"); SinModel* m = model(i); return m && n ? m->randomAnim(n, models.rng) : -1; }
static int Anim_NumFrames(int i, int a) { COUNT("Anim_NumFrames"); ModelAnimation* an = anim(i, a); return an ? int(an->frames.size()) : 0; }
static float Anim_Time(int i, int a) { COUNT("Anim_Time"); ModelAnimation* an = anim(i, a); return an ? an->duration : 0; }
static void Anim_Delta(int i, int a, vec3_t d) {
	COUNT("Anim_Delta");
	ModelAnimation* an = anim(i, a);
	if (an) { d[0] = an->totalDelta.x; d[1] = an->totalDelta.y; d[2] = an->totalDelta.z; } else VectorClear(d);
}
static sinmdl_cmd_t* Frame_Commands(int i, int a, int f) {
	COUNT("Frame_Commands");
	ModelAnimation* an = anim(i, a);
	if (!an) return nullptr;
	auto it = an->serverCommands.find(f);
	return it == an->serverCommands.end() ? nullptr : it->second->finish();
}
static void Frame_Delta(int i, int a, int f, vec3_t d) {
	COUNT("Frame_Delta");
	ModelAnimation::Frame* fr = frame(i, a, f);
	if (fr) { d[0] = fr->delta.x; d[1] = fr->delta.y; d[2] = fr->delta.z; } else VectorClear(d);
}
// Time per frame. The game advances by int(FRAMETIME / Frame_Time), truncating, so a
// value even one ulp above 0.1 for a 10 fps animation would stall it on one frame.
// Frames are evenly spaced, and when that spacing is within rounding error of
// FRAMETIME / n the exact quotient is returned.
static float Frame_Time(int i, int a, int f) {
	COUNT("Frame_Time");
	ModelAnimation* an = anim(i, a);
	if (!an || f < 0 || f >= int(an->frames.size()) || an->duration <= 0) return 0;
	float t = an->duration / float(an->frames.size());
	float ratio = float(FRAMETIME) / t;
	float whole = std::round(ratio);
	if (whole >= 1 && std::fabs(ratio - whole) < 1e-3f) return float(FRAMETIME) / whole;
	return t;
}
static const char* Skin_NameForNum(int i, int n) {
	COUNT("Skin_NameForNum");
	SinModel* m = model(i);
	return m && n >= 0 && n < int(m->skins.size()) ? m->skins[n].first.c_str() : "";
}
static int Skin_NumForName(int i, const char* n) {
	COUNT("Skin_NumForName");
	SinModel* m = model(i);
	if (m && n) for (size_t k = 0; k < m->skins.size(); k++) if (!strcasecmp(m->skins[k].first.c_str(), n)) return int(k);
	return -1;
}
static int Group_NameToNum(int i, const char* n) {
	COUNT("Group_NameToNum");
	SinModel* m = model(i);
	if (m && n) for (size_t k = 0; k < m->groups.size(); k++) if (!strcasecmp(m->groups[k].name.c_str(), n)) return int(k);
	return -1;
}
static const char* Group_NumToName(int i, int n) {
	COUNT("Group_NumToName");
	SinModel* m = model(i);
	return m && n >= 0 && n < int(m->groups.size()) ? m->groups[n].name.c_str() : "";
}
static float Group_DamageMultiplier(int i, int n) {
	COUNT("Group_DamageMultiplier");
	SinModel* m = model(i);
	return m && n >= 0 && n < int(m->groups.size()) ? m->groups[n].damage : 1;
}
static int Group_Flags(int i, int n) {
	COUNT("Group_Flags");
	SinModel* m = model(i);
	return m && n >= 0 && n < int(m->groups.size()) ? m->groups[n].flags : 0;
}
static qboolean GetBoneInfo(int i, const char* name, int* group, int* tri, vec3_t orientation) {
	COUNT("GetBoneInfo");
	SinModel* m = model(i);
	if (!m || !name) return false;
	auto it = m->bones.find(name);
	if (it == m->bones.end()) {
		std::string lowered(name);
		for (char& c : lowered) c = char(tolower((unsigned char)c));
		it = m->bones.find(lowered);
		if (it == m->bones.end()) return false;
	}
	if (group) *group = it->second.group;
	if (tri) *tri = it->second.triangle;
	if (orientation) VectorCopy(it->second.orientation, orientation);
	return true;
}
static const char* GetBoneGroupName(int i, const char* name) {
	COUNT("GetBoneGroupName");
	int group, tri;
	vec3_t o;
	if (!GetBoneInfo(i, name, &group, &tri, o)) return nullptr;
	return model(i)->groups[group].name.c_str();
}
static qboolean GetBoneTransform(int i, int group, int tri, vec3_t orientation, int a, int f, float scale, vec3_t* trans, vec3_t pos) {
	COUNT("GetBoneTransform");
	SinModel* m = model(i);
	return m && m->boneTransform(group, tri, orientation, a, f, scale, trans, pos);
}
static qboolean Alias_Add(int i, const char* alias, const char* name, float weight) {
	COUNT("Alias_Add");
	SinModel* m = model(i);
	if (!m || !alias || !name) return false;
	m->aliases.push_back({alias, name, weight});
	return true;
}
static const char* Alias_FindRandom(int i, const char* alias) {
	COUNT("Alias_FindRandom");
	SinModel* m = model(i);
	return m && alias ? m->findAlias(alias, models.rng) : nullptr;
}
static void Alias_Dump(int) {}
static void Alias_Clear(int i) { COUNT("Alias_Clear"); if (SinModel* m = model(i)) m->aliases.clear(); }
static qboolean GlobalAlias_Add(const char* alias, const char* name, float weight) {
	COUNT("GlobalAlias_Add");
	if (!alias || !name) return false;
	models.globalAliases.push_back({alias, name, weight});
	return true;
}
static const char* GlobalAlias_FindRandom(const char* alias) { COUNT("GlobalAlias_FindRandom"); return alias ? models.findGlobalAlias(alias) : nullptr; }
static void GlobalAlias_Dump() {}
static void GlobalAlias_Clear() { COUNT("GlobalAlias_Clear"); models.globalAliases.clear(); }

// ---------------------------------------------------------------- misc
static unsigned short CalcCRC(const char* start, int count) {
	COUNT("CalcCRC");
	unsigned short crc = 0xffff; // CRC-CCITT, as Quake II's CRC_Block
	for (int i = 0; i < count; i++) {
		crc ^= (unsigned char)start[i] << 8;
		for (int b = 0; b < 8; b++) crc = (crc & 0x8000) ? (crc << 1) ^ 0x1021 : crc << 1;
	}
	return crc;
}
static int Surf_NumSurfaces() { COUNT("Surf_NumSurfaces"); return CM_NumSurfaces(); }
static csurface_t* Surf_Surfaces() { COUNT("Surf_Surfaces"); return CM_Surfaces(); }
static void IncrementStatusCount(int) {}
static debugline_t* debugLines = nullptr;
static int numDebugLines = 0;

game_import_t makeImports() {
	game_import_t i{};
	i.bprintf = bprintf; i.dprintf = dprintf_; i.printf = printf_; i.cprintf = cprintf; i.centerprintf = centerprintf;
	i.sound = sound; i.positioned_sound = positioned_sound; i.configstring = configstring; i.error = error;
	i.modelindex = modelindex; i.soundindex = soundindex; i.imageindex = imageindex; i.itemindex = itemindex;
	i.setmodel = setmodel; i.trace = trace; i.fulltrace = fulltrace; i.pointcontents = pointcontents;
	i.inPVS = inPVS; i.inPHS = inPHS; i.SetAreaPortalState = SetAreaPortalState; i.AreasConnected = AreasConnected;
	i.linkentity = linkentity; i.unlinkentity = unlinkentity; i.BoxEdicts = BoxEdicts; i.Pmove = Pmove;
	i.multicast = multicast; i.unicast = unicast;
	i.WriteChar = WriteChar; i.WriteByte = WriteByte; i.WriteShort = WriteShort; i.WriteLong = WriteLong;
	i.WriteFloat = WriteFloat; i.WriteString = WriteString; i.WritePosition = WritePosition; i.WriteDir = WriteDir; i.WriteAngle = WriteAngle;
	i.TagMalloc = TagMalloc; i.TagFree = TagFree; i.FreeTags = FreeTags;
	i.cvar = cvar; i.cvar_set = cvar_set; i.cvar_forceset = cvar_forceset;
	i.argc = argc; i.argv = argv; i.args = args; i.AddCommandString = AddCommandString; i.DebugGraph = DebugGraph;
	i.LoadFile = LoadFile; i.GameDir = GameDir; i.PlayerDir = PlayerDir; i.CreatePath = CreatePath; i.SoundLength = SoundLength;
	i.IsModel = IsModel; i.NumAnims = NumAnims; i.NumSkins = NumSkins; i.NumGroups = NumGroups; i.InitCommands = InitCommands;
	i.CalculateBounds = CalculateBounds; i.Anim_NameForNum = Anim_NameForNum; i.Anim_NumForName = Anim_NumForName;
	i.Anim_Random = Anim_Random; i.Anim_NumFrames = Anim_NumFrames; i.Anim_Time = Anim_Time; i.Anim_Delta = Anim_Delta;
	i.Frame_Commands = Frame_Commands; i.Frame_Delta = Frame_Delta; i.Frame_Time = Frame_Time;
	i.Skin_NameForNum = Skin_NameForNum; i.Skin_NumForName = Skin_NumForName;
	i.Group_NameToNum = Group_NameToNum; i.Group_NumToName = Group_NumToName;
	i.Group_DamageMultiplier = Group_DamageMultiplier; i.Group_Flags = Group_Flags;
	i.GetBoneInfo = GetBoneInfo; i.GetBoneGroupName = GetBoneGroupName; i.GetBoneTransform = GetBoneTransform;
	i.Alias_Add = Alias_Add; i.Alias_FindRandom = Alias_FindRandom; i.Alias_Dump = Alias_Dump; i.Alias_Clear = Alias_Clear;
	i.GlobalAlias_Add = GlobalAlias_Add; i.GlobalAlias_FindRandom = GlobalAlias_FindRandom;
	i.GlobalAlias_Dump = GlobalAlias_Dump; i.GlobalAlias_Clear = GlobalAlias_Clear;
	i.CalcCRC = CalcCRC; i.Surf_NumSurfaces = Surf_NumSurfaces; i.Surf_Surfaces = Surf_Surfaces;
	i.IncrementStatusCount = IncrementStatusCount;
	i.DebugLines = &debugLines; i.numDebugLines = &numDebugLines;
	return i;
}

} // namespace sinengine
