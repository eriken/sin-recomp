// SiN model system. Binary layouts follow docs/model-format-notes.md
// (decoded from the retail data); the .def grammar was surveyed across all 447
// retail definitions.
#include "models.h"
#include <cctype>
#include <cmath>
#include <cstring>

namespace sinengine {

ModelRegistry models;

namespace {

int32_t rd32(const Bytes& b, size_t p) { return int32_t(b[p] | b[p + 1] << 8 | b[p + 2] << 16 | uint32_t(b[p + 3]) << 24); }
uint16_t rdu16(const Bytes& b, size_t p) { return uint16_t(b[p] | b[p + 1] << 8); }
float rdf(const Bytes& b, size_t p) { int32_t i = rd32(b, p); float f; memcpy(&f, &i, 4); return f; }

std::string lower(std::string s) { for (char& c : s) c = char(tolower((unsigned char)c)); return s; }
bool endsWith(const std::string& s, const char* suffix) {
	size_t n = strlen(suffix);
	return s.size() >= n && lower(s.substr(s.size() - n)) == suffix;
}
bool isNumber(const std::string& s) {
	if (s.empty()) return false;
	char* end;
	strtod(s.c_str(), &end);
	return *end == 0;
}

// Removes // and /* */ comments.
std::string stripComments(const std::string& text) {
	std::string out;
	out.reserve(text.size());
	for (size_t i = 0; i < text.size(); i++) {
		if (text[i] == '/' && i + 1 < text.size() && text[i + 1] == '/') {
			while (i < text.size() && text[i] != '\n') i++;
			out += '\n';
		} else if (text[i] == '/' && i + 1 < text.size() && text[i + 1] == '*') {
			i += 2;
			while (i + 1 < text.size() && !(text[i] == '*' && text[i + 1] == '/')) { if (text[i] == '\n') out += '\n'; i++; }
			i++;
		} else if (text[i] != '\r') out += text[i];
	}
	return out;
}

std::vector<std::string> tokenize(const std::string& line) {
	std::vector<std::string> tokens;
	size_t i = 0;
	while (i < line.size()) {
		while (i < line.size() && isspace((unsigned char)line[i])) i++;
		if (i >= line.size()) break;
		std::string t;
		if (line[i] == '"') {
			i++;
			while (i < line.size() && line[i] != '"') t += line[i++];
			i++;
		} else {
			while (i < line.size() && !isspace((unsigned char)line[i])) t += line[i++];
		}
		tokens.push_back(t);
	}
	return tokens;
}

// "name" matches "name" and "name<digits>" (how the game asks for random variants).
bool variantOf(const std::string& candidate, const std::string& name) {
	if (candidate.size() < name.size() || strncasecmp(candidate.c_str(), name.c_str(), name.size())) return false;
	for (size_t i = name.size(); i < candidate.size(); i++)
		if (!isdigit((unsigned char)candidate[i])) return false;
	return true;
}

int surfaceType(const std::string& w) {
	static const char* names[] = {"none", "wood", "metal", "stone", "concrete", "dirt", "flesh", "grill",
	                              "glass", "fabric", "monitor", "gravel", "vegetation", "paper", "duct", "water"};
	for (int i = 1; i < 16; i++) if (w == names[i]) return i;
	return -1;
}

int groupFlag(const std::string& w) {
	if (w == "fullbright") return MDL_GROUP_FULLBRIGHT;
	if (w == "envmapped" || w == "envmapped_silver") return MDL_GROUP_ENVMAPPED_SILVER;
	if (w == "envmapped_gold") return MDL_GROUP_ENVMAPPED_GOLD;
	if (w == "translucent33") return MDL_GROUP_TRANSLUCENT_33;
	if (w == "translucent66") return MDL_GROUP_TRANSLUCENT_66;
	if (w == "nodraw") return MDL_GROUP_NODRAW;
	if (w == "ricochet") return MDL_GROUP_RICOCHET;
	if (w == "nodamage" || w == "skin_no_damage") return MDL_GROUP_SKIN_NO_DAMAGE;
	if (w == "masked") return MDL_GROUP_MASKED;
	if (w == "twosided") return MDL_GROUP_TWOSIDED;
	if (w == "skin1") return MDL_GROUP_SKINOFFSET_BIT0;
	if (w == "skin2") return MDL_GROUP_SKINOFFSET_BIT1;
	int type = surfaceType(w);
	if (type > 0) return type << 8; // MDL_GROUP_SURFACETYPE_BIT0..3
	return 0;
}

} // namespace

sinmdl_cmd_t* ModelCommandList::finish() {
	if (commands.empty()) return nullptr;
	cmd.num_cmds = 0;
	for (auto& c : commands) {
		if (cmd.num_cmds >= SINMDL_CMD_MAX_CMDS || c.empty()) continue;
		auto& out = cmd.cmds[cmd.num_cmds++];
		out.num_args = 0;
		for (auto& a : c)
			if (out.num_args < SINMDL_CMD_MAX_ARGS) out.args[out.num_args++] = const_cast<char*>(a.c_str());
	}
	return &cmd;
}

bool SinModel::loadMesh(const FileSystem& fs, const std::string& file, std::string& error) {
	Bytes b;
	if (!fs.read(file, b)) { error = "missing " + file; return false; }
	if (b.size() < 28 || memcmp(b.data(), "SBM ", 4) || rd32(b, 4) != 1) { error = "not SBM v1: " + file; return false; }
	vertexCount = rd32(b, 8);
	int numUVs = rd32(b, 12);
	int numGroups = rd32(b, 16);
	size_t uvOffset = rd32(b, 20);
	if (numUVs < 0 || uvOffset + size_t(numUVs) * 8 > b.size()) { error = "bad SBM uvs: " + file; return false; }
	uvs.resize(numUVs);
	for (int i = 0; i < numUVs; i++) uvs[i] = {rdf(b, uvOffset + 8 * i), rdf(b, uvOffset + 8 * i + 4)};
	if (numGroups < 0 || 28 + size_t(numGroups) * 24 > b.size()) { error = "bad SBM groups: " + file; return false; }
	groups.clear();
	for (int g = 0; g < numGroups; g++) {
		size_t p = 28 + size_t(g) * 24;
		ModelGroup group;
		group.id = rd32(b, p);
		int numTris = rd32(b, p + 4);
		size_t faces = p + rd32(b, p + 16);
		if (numTris < 0 || faces + size_t(numTris) * 16 > b.size()) { error = "bad SBM triangles: " + file; return false; }
		for (int t = 0; t < numTris; t++) {
			size_t at = faces + size_t(t) * 16;
			group.triangles.push_back({rdu16(b, at), rdu16(b, at + 2), rdu16(b, at + 4)});
			group.triangleUVs.push_back({rdu16(b, at + 6), rdu16(b, at + 8), rdu16(b, at + 10)});
		}
		// GL commands (ref_gl 0x12012cd0): count (>0 strip, <0 fan), then count x {s, t, vertex}; 0 ends.
		int numCmds = rd32(b, p + 8);
		size_t cmds = p + rd32(b, p + 12);   // relative to the group record, like the faces
		if (numCmds > 0 && cmds + size_t(numCmds) * 4 <= b.size()) {
			size_t at = cmds, end = cmds + size_t(numCmds) * 4;
			while (at + 4 <= end) {
				int count = int(rd32(b, at)); at += 4;
				if (count == 0) break;
				bool fan = count < 0;
				count = std::abs(count);
				if (at + size_t(count) * 12 > end) break;
				std::vector<int> vi(count), ui(count);
				for (int k = 0; k < count; k++, at += 12) {
					ui[k] = int(uvs.size());
					uvs.push_back({rdf(b, at), rdf(b, at + 4)});
					vi[k] = int(rd32(b, at + 8));
				}
				for (int k = 0; k + 2 < count; k++) {
					std::array<int, 3> t, u;
					if (fan) { t = {vi[0], vi[k + 1], vi[k + 2]}; u = {ui[0], ui[k + 1], ui[k + 2]}; }
					else if (k % 2 == 0) { t = {vi[k], vi[k + 1], vi[k + 2]}; u = {ui[k], ui[k + 1], ui[k + 2]}; }
					else { t = {vi[k + 1], vi[k], vi[k + 2]}; u = {ui[k + 1], ui[k], ui[k + 2]}; }
					if (t[0] < vertexCount && t[1] < vertexCount && t[2] < vertexCount) { group.drawTriangles.push_back(t); group.drawUVs.push_back(u); }
				}
			}
		}
		if (group.drawTriangles.empty()) { group.drawTriangles = group.triangles; group.drawUVs = group.triangleUVs; }
		groups.push_back(std::move(group));
	}
	return true;
}

bool SinModel::loadAnimation(const FileSystem& fs, ModelAnimation& anim, std::string& error) {
	Bytes b;
	if (!fs.read(anim.file, b)) { error = "missing " + anim.file; return false; }
	if (b.size() < 128 || memcmp(b.data(), "SAM ", 4) || rd32(b, 4) != 1) { error = "not SAM v1: " + anim.file; return false; }
	anim.duration = rdf(b, 108);
	int verts = rd32(b, 112), count = rd32(b, 116), first = rd32(b, 120);
	if (verts != vertexCount) { error = "vertex count mismatch: " + anim.file; return false; }
	if (count <= 0 || first < 128 || size_t(first) + size_t(count) * 44 > b.size()) { error = "bad SAM frames: " + anim.file; return false; }
	for (int i = 0; i < count; i++) {
		size_t p = first + size_t(i) * 44;
		ModelAnimation::Frame f;
		f.delta = {rdf(b, p) * scale, rdf(b, p + 4) * scale, rdf(b, p + 8) * scale};
		f.time = rdf(b, p + 12);
		Vec3 s{rdf(b, p + 16), rdf(b, p + 20), rdf(b, p + 24)}, t{rdf(b, p + 28), rdf(b, p + 32), rdf(b, p + 36)};
		size_t v = p + rd32(b, p + 40);
		if (v + size_t(verts) * 4 > b.size()) { error = "bad SAM vertices: " + anim.file; return false; }
		f.positions.resize(verts);
		f.normals.resize(verts);
		// The .def's origin is added before the scale (sin.exe 0x4571b8: (translate + origin) * scale).
		for (int j = 0; j < verts; j++, v += 4) {
			f.positions[j] = {(b[v] * s.x + t.x + origin.x) * scale, (b[v + 1] * s.y + t.y + origin.y) * scale, (b[v + 2] * s.z + t.z + origin.z) * scale};
			f.normals[j] = b[v + 3];
		}
		anim.totalDelta.x += f.delta.x; anim.totalDelta.y += f.delta.y; anim.totalDelta.z += f.delta.z;
		anim.frames.push_back(std::move(f));
	}
	return true;
}

bool SinModel::load(const FileSystem& fs, const std::string& defPath, std::string& error) {
	Bytes raw;
	if (!fs.read(defPath, raw)) { error = "missing " + defPath; return false; }
	std::string text = stripComments(std::string(raw.begin(), raw.end()));
	std::vector<std::vector<std::string>> lines;
	{
		size_t start = 0;
		while (start <= text.size()) {
			size_t end = text.find('\n', start);
			if (end == std::string::npos) end = text.size();
			auto tokens = tokenize(text.substr(start, end - start));
			if (!tokens.empty()) lines.push_back(tokens);
			start = end + 1;
		}
	}
	if (lines.empty() || lower(lines[0][0]) != "sdef") { error = "not an SDEF file: " + defPath; return false; }

	auto file = [&](const std::string& name) { return FileSystem::normalize(path.empty() ? name : path + "/" + name); };
	std::string mesh;
	struct PendingGroup { int id; std::vector<std::string> words; };
	std::vector<PendingGroup> ids;
	std::vector<std::vector<std::string>> groupSettings;
	enum { HEADER, INIT, MAIN } section = HEADER;
	std::vector<std::vector<std::string>> mainLines;

	for (size_t i = 1; i < lines.size(); i++) {
		auto& w = lines[i];
		std::string k = lower(w[0]);
		if (k == "!init:") { section = INIT; continue; }
		if (k == "!main:") { section = MAIN; continue; }
		if (section == INIT) {
			// "server ..." and "client ..." go to that side; a line without either goes
			// to both (sin.exe's SINMDL_LoadDEFfile; e.g. the rocket turret's
			// "weapon ShotRocketLauncher").
			bool server = k != "client", client = k != "server";
			std::vector<std::string> args((k == "server" || k == "client") ? w.begin() + 1 : w.begin(), w.end());
			if (args.empty()) continue;
			if (server) serverInit.add(args);
			if (client) {
				clientInit.add(args);
				if (args.size() > 2 && lower(args[0]) == "aliascache")
					clientAliases.push_back({args[1], args[2], args.size() > 3 ? float(atof(args[3].c_str())) : 1.f});
			}
			continue;
		}
		if (section == MAIN) { mainLines.push_back(w); continue; }
		// header
		if (k == "path" && w.size() > 1) path = w[1];
		else if (k == "scale" && w.size() > 1) scale = float(atof(w[1].c_str()));
		else if (k == "origin" && w.size() > 3) origin = {float(atof(w[1].c_str())), float(atof(w[2].c_str())), float(atof(w[3].c_str()))};
		else if (k == "id" && w.size() > 3 && lower(w[2]) == "group") ids.push_back({atoi(w[1].c_str()), {w.begin() + 3, w.end()}});
		else if (k == "group" && w.size() > 2) groupSettings.push_back({w.begin() + 1, w.end()});
		else if (w.size() == 1 && endsWith(k, ".sbm")) mesh = w[0];
		// A skin on its own is named by its file name without the extension (sin.exe
		// 0x455920: the token with its last 4 characters cut), so entities' "skin
		// car_base5" finds car_base5.tga; with two words, by the first.
		else if (w.size() == 1 && endsWith(k, ".tga")) skins.push_back({w[0].substr(0, w[0].size() - 4), w[0]});
		else if (w.size() == 1 && endsWith(k, ".sam")) {
			std::string stem = k.substr(k.find_last_of('/') + 1);
			animations.push_back({stem.substr(0, stem.size() - 4), w[0]});
		} else if (w.size() == 2 && endsWith(w[1], ".tga")) skins.push_back({k, w[1]});
		else if (w.size() == 2 && endsWith(w[1], ".sam")) animations.push_back({k, w[1]});
	}
	if (mesh.empty()) { error = "no base mesh in " + defPath; return false; }
	if (!loadMesh(fs, file(mesh), error)) return false;

	// Group names, flags and bones ("id N group name [flags] [bone name [p y r]] [flags]").
	for (auto& g : ids) {
		for (size_t index = 0; index < groups.size(); index++) {
			// .def ids are 1-based; the .sbm stores them 0-based (def "id 200" is sbm group 199).
			if (groups[index].id + 1 != g.id || g.words.empty()) continue;
			ModelGroup& group = groups[index];
			group.name = g.words[0];
			for (size_t j = 1; j < g.words.size(); j++) {
				std::string word = lower(g.words[j]);
				if (word == "bone" && j + 1 < g.words.size()) {
					ModelBone bone;
					bone.group = int(index);
					std::string name = g.words[++j];
					for (int a = 0; a < 3 && j + 1 < g.words.size() && isNumber(g.words[j + 1]); a++)
						bone.orientation[a] = float(atof(g.words[++j].c_str()));
					bones[lower(name)] = bone;
				} else group.flags |= groupFlag(word);
			}
		}
	}
	for (auto& s : groupSettings) {
		for (auto& group : groups) {
			if (strcasecmp(group.name.c_str(), s[0].c_str())) continue;
			for (size_t j = 1; j < s.size(); j++) {
				std::string word = lower(s[j]);
				if (word == "damage" && j + 1 < s.size()) group.damage = float(atof(s[++j].c_str()));
				else group.flags |= groupFlag(word);
			}
		}
	}

	// Animations: drop entries whose files are missing (retail defs contain a few typos).
	std::vector<ModelAnimation> loaded;
	for (auto& a : animations) {
		a.file = file(a.file);
		std::string animError;
		if (loadAnimation(fs, a, animError)) loaded.push_back(std::move(a));
	}
	animations = std::move(loaded);
	if (animations.empty()) { error = "no animations in " + defPath; return false; }

	// Frame commands: "server|client <anim> <frame|first|start|last|end> <command> [args...]".
	for (auto& w : mainLines) {
		if (w.size() < 4) continue;
		std::string side = lower(w[0]);
		if (side != "server" && side != "client") continue;
		std::vector<std::string> args(w.begin() + 3, w.end());
		std::string which = lower(w[2]);
		for (auto& anim : animations) {
			if (strcasecmp(anim.name.c_str(), w[1].c_str())) continue;
			int last = int(anim.frames.size()) - 1;
			int frame = which == "first" || which == "start" ? 0 : which == "last" || which == "end" ? last : atoi(which.c_str());
			if (frame < 0 || frame > last) continue;
			auto& table = side == "server" ? anim.serverCommands : anim.clientCommands;
			auto& list = table[frame];
			if (!list) list = std::make_unique<ModelCommandList>();
			list->add(args);
		}
	}
	for (auto& anim : animations) {
		for (auto& [frame, list] : anim.serverCommands) list->finish();
		for (auto& [frame, list] : anim.clientCommands) list->finish();
	}
	serverInitCmd = serverInit.finish();
	clientInit.finish();
	return true;
}

int SinModel::animForName(const std::string& name) const {
	for (size_t i = 0; i < animations.size(); i++)
		if (!strcasecmp(animations[i].name.c_str(), name.c_str())) return int(i);
	return -1;
}

int SinModel::randomAnim(const std::string& name, std::mt19937& rng) const {
	std::vector<int> candidates;
	for (size_t i = 0; i < animations.size(); i++)
		if (variantOf(animations[i].name, name)) candidates.push_back(int(i));
	if (candidates.empty()) return -1;
	return candidates[std::uniform_int_distribution<size_t>(0, candidates.size() - 1)(rng)];
}

void SinModel::bounds(float s, vec3_t mins, vec3_t maxs) const {
	const auto& positions = animations[0].frames[0].positions;
	for (int i = 0; i < 3; i++) { mins[i] = 99999; maxs[i] = -99999; }
	for (auto& p : positions) {
		float v[3] = {p.x * s, p.y * s, p.z * s};
		for (int i = 0; i < 3; i++) { mins[i] = std::min(mins[i], v[i]); maxs[i] = std::max(maxs[i], v[i]); }
	}
	if (positions.empty()) { VectorClear(mins); VectorClear(maxs); }
}

// Bones are marked by a small triangle in their group. Origin is the triangle's
// middle (the average of its corners, sin.exe 1.11 0x451560). The axes are
// sin.exe 1.11's (0x4515b0, called by GetBoneTransform 0x4572dd): with Q and P the
// triangle's first and second edges (v1-v0, v2-v0), each normalised, the rows are
// Q x P (the normal, not renormalised), Q x (Q x P) and -Q; the bone's authored
// orientation (pitch yaw roll) then turns them: AngleVectors with right made left
// (0x452700), times those rows (0x450e70).
bool SinModel::boneTransform(int group, int triangle, const vec3_t orientation, int anim, int frame, float s,
                             vec3_t trans[3], vec3_t pos) const {
	if (group < 0 || group >= int(groups.size()) || anim < 0 || anim >= int(animations.size())) return false;
	const auto& tris = groups[group].triangles;
	if (triangle < 0 || triangle >= int(tris.size())) return false;
	const auto& frames = animations[anim].frames;
	const auto& f = frames[std::max(0, std::min(frame, int(frames.size()) - 1))];
	vec3_t v[3];
	for (int k = 0; k < 3; k++) {
		const Vec3& p = f.positions[tris[triangle][k]];
		v[k][0] = p.x * s; v[k][1] = p.y * s; v[k][2] = p.z * s;
	}
	vec3_t q, pv, axes[3];
	VectorSubtract(v[1], v[0], q);
	VectorSubtract(v[2], v[0], pv);
	VectorNormalize(q);
	VectorNormalize(pv);
	CrossProduct(q, pv, axes[0]);
	CrossProduct(q, axes[0], axes[1]);
	VectorScale(q, -1, axes[2]);
	vec3_t rot[3], angles;
	VectorCopy(orientation, angles);
	AngleVectors(angles, rot[0], rot[1], rot[2]);
	VectorScale(rot[1], -1, rot[1]);   // right -> left
	for (int r = 0; r < 3; r++)
		for (int c = 0; c < 3; c++)
			trans[r][c] = rot[r][0] * axes[0][c] + rot[r][1] * axes[1][c] + rot[r][2] * axes[2][c];
	for (int i = 0; i < 3; i++) pos[i] = (v[0][i] + v[1][i] + v[2][i]) * (1.f / 3.f);
	return true;
}

static const char* pickAlias(const std::vector<ModelAlias>& list, const std::string& alias, std::mt19937& rng) {
	float total = 0;
	for (auto& a : list) if (variantOf(a.alias, alias)) total += a.weight;
	if (total <= 0) return nullptr;
	float r = std::uniform_real_distribution<float>(0, total)(rng);
	for (auto& a : list) {
		if (!variantOf(a.alias, alias)) continue;
		if ((r -= a.weight) <= 0) return a.name.c_str();
	}
	for (auto it = list.rbegin(); it != list.rend(); ++it) if (variantOf(it->alias, alias)) return it->name.c_str();
	return nullptr;
}

const char* SinModel::findAlias(const std::string& alias, std::mt19937& rng) const { return pickAlias(aliases, alias, rng); }
const char* SinModel::findClientAlias(const std::string& alias, std::mt19937& rng) const {
	const char* name = pickAlias(clientAliases, alias, rng);
	return name ? name : pickAlias(aliases, alias, rng);
}
const char* ModelRegistry::findGlobalAlias(const std::string& alias) { return pickAlias(globalAliases, alias, rng); }

SinModel* ModelRegistry::get(int index) {
	if (index <= 0 || index >= MAX_MODELS) return nullptr;
	auto it = models_.find(index);
	if (it != models_.end()) return it->second.get();
	if (failed_.count(index)) return nullptr;
	const std::string& name = engine.configstrings[CS_MODELS + index];
	if (!endsWith(name, ".def")) { failed_.insert(index); return nullptr; }
	auto model = std::make_unique<SinModel>();
	std::string error;
	if (!model->load(engine.fs, name, error)) {
		printf("Model %s not loaded: %s\n", name.c_str(), error.c_str());
		failed_.insert(index);
		return nullptr;
	}
	return (models_[index] = std::move(model)).get();
}

} // namespace sinengine
