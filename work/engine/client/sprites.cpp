#include "sprites.h"
#include <cstdlib>
#include <sstream>

namespace sinclient {

const SpriteModel* loadSprite(const sinengine::FileSystem& fs, const std::string& rawPath) {
	static std::map<std::string, std::unique_ptr<SpriteModel>> cache;
	std::string path = sinengine::FileSystem::normalize(rawPath);
	auto it = cache.find(path);
	if (it != cache.end()) return it->second.get();
	std::unique_ptr<SpriteModel>& slot = cache[path];
	sinengine::Bytes data;
	if (!isSpritePath(path) || !fs.read(path, data)) return nullptr;
	std::istringstream in(std::string(data.begin(), data.end()));
	std::string line, folder = "gfx/sprites";
	auto sprite = std::make_unique<SpriteModel>();
	std::vector<std::string> frameNames;
	bool header = true;
	while (std::getline(in, line)) {
		size_t comment = line.find("//");
		if (comment != std::string::npos) line.erase(comment);
		std::istringstream words(line);
		std::string key;
		if (!(words >> key)) continue;
		for (char& c : key) c = char(tolower((unsigned char)c));
		if (header) { header = false; if (key == "sprt") continue; }
		if (key == "scale") words >> sprite->scale;
		else if (key == "path") words >> folder;
		else if (key == "origin") words >> sprite->originX >> sprite->originY;
		else if (key == "overbright") sprite->overbright = true;
		else if (key == "worldlit") sprite->worldlit = true;
		else if (key == "base") {}
		else if (key == "type") {
			std::string t;
			words >> t;
			if (t == "parallel") sprite->type = SpriteModel::Parallel;
			else if (t == "oriented") sprite->type = SpriteModel::Oriented;
			else if (t == "oriented_cross") sprite->type = SpriteModel::OrientedCross;
			else if (t == "oriented_star") sprite->type = SpriteModel::OrientedStar;
			else sprite->type = SpriteModel::ParallelOriented;
		} else if (key.size() > 4 && key.compare(key.size() - 4, 4, ".tga") == 0) frameNames.push_back(key);
	}
	for (auto& f : frameNames) sprite->frames.push_back(sinengine::FileSystem::normalize(folder + "/" + f));
	if (sprite->frames.empty()) return nullptr;
	slot = std::move(sprite);
	return slot.get();
}

} // namespace sinclient
