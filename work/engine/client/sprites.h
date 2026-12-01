// SiN sprite models (.spr): text files listing TGA frames plus how to draw them.
//   SPRT
//   scale 1.25                  world units per texel
//   path gfx/sprites            folder of the frames
//   type parallel_oriented      parallel | parallel_oriented | oriented | oriented_cross | oriented_star
//   origin 0.5 0                pivot as a fraction of width/height (default centre)
//   overbright                  drawn additively (glows, flashes)
//   worldlit                    lit by the world (bullet holes, blood)
//   base firebase.tga           static base layer (ignored for now)
//   frame0.tga ...
#pragma once
#include "../fs.h"
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace sinclient {

struct SpriteModel {
	enum Type { Parallel, ParallelOriented, Oriented, OrientedCross, OrientedStar };
	Type type = ParallelOriented;
	float scale = 1;
	float originX = 0.5f, originY = 0.5f;
	bool overbright = false, worldlit = false;
	std::vector<std::string> frames;    // full TGA paths
};

// Sprites by path (e.g. "sprites/gunblast.spr"); nullptr if missing or not a sprite.
const SpriteModel* loadSprite(const sinengine::FileSystem& fs, const std::string& path);

inline bool isSpritePath(const std::string& name) {
	return name.size() > 4 && name.compare(name.size() - 4, 4, ".spr") == 0;
}

} // namespace sinclient
