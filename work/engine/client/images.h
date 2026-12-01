// Image decoders for SiN's texture formats.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace sinclient {

struct Image {
	int width = 0, height = 0;
	std::vector<uint8_t> rgba;
	int contents = 0;   // SWL: the texture's CONTENTS_* (water, lava, ...)
	float nonlit = 0, color[3] = {1, 1, 1};   // SWL: brightness of unlit faces (1196) and the surface colour (1224)
	bool valid() const { return width > 0 && height > 0; }
};

// SWL wall texture: 64-byte name, width/height at 64/68, 256 RGBX palette at 72,
// four mip offsets at 1100; indexed pixels. Palette index 255 is transparent.
Image decodeSWL(const std::vector<uint8_t>& b, bool forceMasked = false);
// TGA: indexed (8-bit with 24/32-bit palette) or true-colour 24/32-bit, raw or RLE.
Image decodeTGA(const std::vector<uint8_t>& b);

} // namespace sinclient
