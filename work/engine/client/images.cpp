#include "images.h"

namespace sinclient {

static uint32_t u32(const std::vector<uint8_t>& b, size_t p) { return b[p] | b[p + 1] << 8 | b[p + 2] << 16 | uint32_t(b[p + 3]) << 24; }
static uint16_t u16(const std::vector<uint8_t>& b, size_t p) { return uint16_t(b[p] | b[p + 1] << 8); }

Image decodeSWL(const std::vector<uint8_t>& b, bool forceMasked) {
	Image img;
	if (b.size() < 1236) return img;
	uint32_t w = u32(b, 64), h = u32(b, 68), off = u32(b, 1100);
	if (!w || !h || w > 8192 || h > 8192 || off < 1236 || size_t(off) + size_t(w) * h > b.size()) return img;
	img.width = int(w); img.height = int(h);
	img.contents = int(u32(b, 1184));
	auto f32 = [&](size_t p) { uint32_t v = u32(b, p); float f; memcpy(&f, &v, 4); return f; };
	img.nonlit = f32(1196);
	for (int k = 0; k < 3; k++) img.color[k] = f32(1224 + 4 * k);
	img.rgba.resize(size_t(w) * h * 4);
	// Masked textures (grates, pipes, fences, clock hands) set bit 0x2 in the
	// header flags at 1180; their see-through pixels are the ones coloured magenta
	// (255, 0, 255), whichever palette slot holds it (often 255, but the clock
	// hands use 17). Solid textures are never cut: about 1,700 of them use slot
	// 255 for ordinary pixels, and punching those out left holes in walls.
	// forceMasked: the face using it is marked masked in the map (ladders).
	bool masked = forceMasked || (u32(b, 1180) & 2);
	for (size_t i = 0; i < size_t(w) * h; i++) {
		const uint8_t* c = &b[72 + size_t(b[off + i]) * 4];
		for (int k = 0; k < 3; k++) img.rgba[i * 4 + k] = c[k];
		bool key = c[0] > 240 && c[1] < 16 && c[2] > 240;
		img.rgba[i * 4 + 3] = masked && key ? 0 : 255;
	}
	return img;
}

Image decodeTGA(const std::vector<uint8_t>& b) {
	Image img;
	if (b.size() < 18) return img;
	int idLength = b[0], mapType = b[1], kind = b[2], mapFirst = u16(b, 3), mapCount = u16(b, 5), mapBits = b[7];
	int w = u16(b, 12), h = u16(b, 14), bits = b[16], desc = b[17];
	bool rle = kind == 9 || kind == 10;
	bool indexed = (kind == 1 || kind == 9) && mapType == 1 && bits == 8;
	bool truecolor = (kind == 2 || kind == 10) && (bits == 24 || bits == 32);
	if (!w || !h || (!indexed && !truecolor)) return img;
	size_t p = 18 + idLength;
	std::vector<uint8_t> palette(256 * 4, 255);
	if (mapType == 1) {
		int bpp = mapBits / 8;
		for (int i = 0; i < mapCount && p + bpp <= b.size(); i++, p += bpp) {
			int idx = mapFirst + i;
			if (idx >= 256) continue;
			palette[idx * 4 + 0] = b[p + 2]; palette[idx * 4 + 1] = b[p + 1]; palette[idx * 4 + 2] = b[p + 0];
			palette[idx * 4 + 3] = bpp == 4 ? b[p + 3] : 255;
		}
	}
	int pixelBytes = indexed ? 1 : bits / 8;
	size_t count = size_t(w) * h;
	std::vector<uint8_t> raw(count * pixelBytes);
	if (!rle) {
		if (p + raw.size() > b.size()) return img;
		std::copy(b.begin() + p, b.begin() + p + raw.size(), raw.begin());
	} else {
		size_t out = 0;
		while (out < raw.size() && p < b.size()) {
			int header = b[p++], n = (header & 127) + 1;
			if (header & 128) {
				if (p + pixelBytes > b.size()) return img;
				for (int i = 0; i < n && out < raw.size(); i++, out += pixelBytes) std::copy(b.begin() + p, b.begin() + p + pixelBytes, raw.begin() + out);
				p += pixelBytes;
			} else {
				size_t bytes = size_t(n) * pixelBytes;
				if (p + bytes > b.size()) return img;
				size_t take = std::min(bytes, raw.size() - out);
				std::copy(b.begin() + p, b.begin() + p + take, raw.begin() + out);
				p += bytes; out += take;
			}
		}
	}
	img.width = w; img.height = h;
	img.rgba.resize(count * 4);
	bool topDown = desc & 0x20, rightToLeft = desc & 0x10;
	for (int y = 0; y < h; y++)
		for (int x = 0; x < w; x++) {
			size_t src = size_t(y) * w + x;
			int dy = topDown ? y : h - 1 - y, dx = rightToLeft ? w - 1 - x : x;
			uint8_t* d = &img.rgba[(size_t(dy) * w + dx) * 4];
			if (indexed) { const uint8_t* c = &palette[raw[src] * 4]; d[0] = c[0]; d[1] = c[1]; d[2] = c[2]; d[3] = c[3]; }
			else { const uint8_t* s = &raw[src * pixelBytes]; d[0] = s[2]; d[1] = s[1]; d[2] = s[0]; d[3] = pixelBytes == 4 ? s[3] : 255; }
		}
	return img;
}

} // namespace sinclient
