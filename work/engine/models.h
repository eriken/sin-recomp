// SiN model system: .def model definitions with their .sbm base mesh and .sam
// animations. Answers the game's model queries (animations, frame timing and
// movement, per-frame commands, groups, skins, bones, sound aliases).
#pragma once
#include "engine.h"
#include <memory>
#include <array>
#include <random>
#include <set>

namespace sinengine {

struct Vec3 { float x = 0, y = 0, z = 0; };

struct ModelCommandList {
	// Backing storage for the char* arguments handed to the game.
	std::vector<std::vector<std::string>> commands;
	sinmdl_cmd_t cmd{};
	void add(std::vector<std::string> args) { commands.push_back(std::move(args)); }
	sinmdl_cmd_t* finish(); // builds `cmd` from `commands`; NULL if empty
};

struct ModelGroup {
	int id = 0;              // numeric id stored in the .sbm
	std::string name;        // from "id N group <name>" in the .def
	int flags = 0;           // MDL_GROUP_*
	float damage = 1;
	std::vector<std::array<int, 3>> triangles;
	std::vector<std::array<int, 3>> triangleUVs; // indices into SinModel::uvs
	// What the renderer draws: the .sbm's GL command lists (strips and fans, as ref_gl draws
	// them), turned into triangles with GL's winding. Their winding, unlike the plain triangle
	// list's, is consistent (the helicopter's list has most of its triangles reversed).
	std::vector<std::array<int, 3>> drawTriangles;
	std::vector<std::array<int, 3>> drawUVs;     // indices into SinModel::uvs
};

struct ModelBone { int group = -1; int triangle = 0; vec3_t orientation{}; };

struct ModelAnimation {
	std::string name, file;
	float duration = 0;
	struct Frame { float time; Vec3 delta; std::vector<Vec3> positions; std::vector<uint8_t> normals; };   // normals: Quake II normal index per vertex (the 4th byte), for lighting
	std::vector<Frame> frames;
	Vec3 totalDelta;
	std::map<int, std::unique_ptr<ModelCommandList>> serverCommands; // by frame
	std::map<int, std::unique_ptr<ModelCommandList>> clientCommands; // by frame (client effects/sounds)
};

struct ModelAlias { std::string alias, name; float weight; };

class SinModel {
public:
	bool load(const FileSystem& fs, const std::string& defPath, std::string& error);

	std::string path;
	float scale = 1;
	Vec3 origin;
	int vertexCount = 0;
	std::vector<std::array<float, 2>> uvs;
	std::vector<ModelGroup> groups;
	std::vector<std::pair<std::string, std::string>> skins; // name, file
	std::vector<ModelAnimation> animations;
	std::map<std::string, ModelBone> bones;
	std::vector<ModelAlias> aliases;
	std::vector<ModelAlias> clientAliases; // "client aliascache" in the .def (sounds the client plays)
	ModelCommandList serverInit, clientInit;
	sinmdl_cmd_t* serverInitCmd = nullptr;

	int animForName(const std::string& name) const;
	int randomAnim(const std::string& name, std::mt19937& rng) const;
	void bounds(float scale, vec3_t mins, vec3_t maxs) const;
	bool boneTransform(int group, int triangle, const vec3_t orientation, int anim, int frame, float scale,
	                   vec3_t trans[3], vec3_t pos) const;
	const char* findAlias(const std::string& alias, std::mt19937& rng) const;
	const char* findClientAlias(const std::string& alias, std::mt19937& rng) const; // client, then server aliases

private:
	bool loadMesh(const FileSystem& fs, const std::string& file, std::string& error);
	bool loadAnimation(const FileSystem& fs, ModelAnimation& anim, std::string& error);
};

// Registry keyed by model index (configstring CS_MODELS + index).
class ModelRegistry {
public:
	void clear() { models_.clear(); failed_.clear(); }
	SinModel* get(int modelindex); // loads on first use; NULL if not a .def model
	std::vector<ModelAlias> globalAliases;
	std::mt19937 rng{12345};
	const char* findGlobalAlias(const std::string& alias);
private:
	std::map<int, std::unique_ptr<SinModel>> models_;
	std::set<int> failed_;
};

extern ModelRegistry models;

} // namespace sinengine
