#include "renderer.h"
#include "effects.h"
#include "../cmodel.h"
#include <sstream>
#include "images.h"
#include "screentext.h"
#include "menu.h"
#include "../models.h"
#include <algorithm>
#include <cmath>
#include <array>
#include <cfloat>
#include <set>
#include <cstring>

using namespace sinengine;

namespace sinclient {

// ------------------------------------------------------------------ math (column-major 4x4)
static void identity(float* m) { memset(m, 0, 64); m[0] = m[5] = m[10] = m[15] = 1; }
static void multiply(const float* a, const float* b, float* out) {
	float r[16];
	for (int c = 0; c < 4; c++)
		for (int row = 0; row < 4; row++) {
			float s = 0;
			for (int k = 0; k < 4; k++) s += a[k * 4 + row] * b[c * 4 + k];
			r[c * 4 + row] = s;
		}
	memcpy(out, r, 64);
}
// Quake's AngleVectors convention; the model matrix columns are forward, left, up.
static void entityMatrix(const float* origin, const float* angles, float scale, float* m) {
	vec3_t f, r, u;
	vec3_t a = {angles[0], angles[1], angles[2]};
	AngleVectors(a, f, r, u);
	identity(m);
	for (int i = 0; i < 3; i++) {
		m[0 + i] = f[i] * scale;
		m[4 + i] = -r[i] * scale;
		m[8 + i] = u[i] * scale;
		m[12 + i] = origin[i];
	}
}
static void perspective(float fovx, float aspect, float znear, float zfar, float* m) {
	float fovy = 2 * std::atan(std::tan(fovx * float(M_PI) / 360) / aspect);
	float f = 1 / std::tan(fovy / 2);
	memset(m, 0, 64);
	m[0] = f / aspect; m[5] = f;
	m[10] = (zfar + znear) / (znear - zfar); m[11] = -1;
	m[14] = 2 * zfar * znear / (znear - zfar);
}
// Quake world -> GL eye space (x forward, y left, z up  ->  -z forward, -x left, y up).
static void viewMatrix(const float* origin, const float* angles, float* m) {
	float cam[16], inv[16], axis[16];
	entityMatrix(origin, angles, 1, cam);
	// inverse of a rigid transform
	identity(inv);
	for (int r = 0; r < 3; r++)
		for (int c = 0; c < 3; c++) inv[c * 4 + r] = cam[r * 4 + c];
	for (int r = 0; r < 3; r++) inv[12 + r] = -(inv[r] * origin[0] + inv[4 + r] * origin[1] + inv[8 + r] * origin[2]);
	// Quake axes -> GL axes
	memset(axis, 0, 64);
	axis[0 * 4 + 2] = -1; // x(forward) -> -z
	axis[1 * 4 + 0] = -1; // y(left)    -> -x
	axis[2 * 4 + 1] = 1;  // z(up)      -> y
	axis[15] = 1;
	multiply(axis, inv, m);
}

// ------------------------------------------------------------------ shaders
static GLuint compile(GLenum type, const char* src, std::string& error) {
	GLuint s = glCreateShader(type);
	glShaderSource(s, 1, &src, nullptr);
	glCompileShader(s);
	GLint ok = 0;
	glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
	if (!ok) { char log[2048]; glGetShaderInfoLog(s, sizeof log, nullptr, log); error = log; }
	return s;
}
static GLuint program(const char* vs, const char* fs, std::vector<const char*> attributes, std::string& error) {
	GLuint p = glCreateProgram();
	glAttachShader(p, compile(GL_VERTEX_SHADER, vs, error));
	glAttachShader(p, compile(GL_FRAGMENT_SHADER, fs, error));
	for (size_t i = 0; i < attributes.size(); i++) glBindAttribLocation(p, GLuint(i), attributes[i]);
	glLinkProgram(p);
	GLint ok = 0;
	glGetProgramiv(p, GL_LINK_STATUS, &ok);
	if (!ok) { char log[2048]; glGetProgramInfoLog(p, sizeof log, nullptr, log); error += log; return 0; }
	return p;
}

static const char* worldVS = R"(#version 150
in vec3 position; in vec2 uv; in vec2 lm;
uniform mat4 mvp; uniform mat4 model; uniform vec2 scroll;
out vec2 vuv; out vec2 vlm; out vec3 wpos;
void main() { vuv = uv + scroll; vlm = lm; wpos = (model * vec4(position, 1.0)).xyz; gl_Position = mvp * vec4(position, 1.0); })";
static const char* worldFS = R"(#version 150
in vec2 vuv; in vec2 vlm; in vec3 wpos;
uniform sampler2D tex; uniform sampler2D lightmap; uniform float alpha; uniform float gamma; uniform bool coverage;
out vec4 color;
const int MAX_LIGHTS = 8;
uniform int numLights; uniform vec4 lights[MAX_LIGHTS]; uniform vec3 lightColors[MAX_LIGHTS];
vec3 dynamicLight(vec3 p) {
	vec3 sum = vec3(0.0);
	for (int i = 0; i < numLights; i++) {
		float d = distance(p, lights[i].xyz);
		sum += lightColors[i] * max(0.0, 1.0 - d / lights[i].w);
	}
	return sum;
}
// See-through texels (masked textures, model skins): cut at half alpha. With
// multisampling and an opaque draw (coverage), the edge goes through alpha-to-
// coverage instead: alpha is sharpened to about one pixel's width around the
// cut, so the edge is as crisp as before but anti-aliased (Ben Golus's
// "anti-aliased alpha test"). Port addition; the original cut texels hard.
float cutout(float a) {
	if (coverage) {
		float c = (a - 0.5) / max(fwidth(a), 0.0001) + 0.5;
		if (c <= 0.0) discard;
		return clamp(c, 0.0, 1.0);
	}
	if (a < 0.5) discard;
	return alpha;
}
void main() {
	vec4 t = texture(tex, vuv);
	float a = cutout(t.a);
	t.rgb = pow(t.rgb, vec3(gamma));
	vec3 light = texture(lightmap, vlm).rgb * 2.0 + dynamicLight(wpos);
	color = vec4(min(t.rgb * light, vec3(1.0)), a);
})";
// Models are lit per vertex as ref_gl lit them (Quake II's GL_DrawAliasFrameLerp):
// the vertex colour is shadelight x the normal's dot (computed on the CPU, clamped to 1).
static const char* modelVS = R"(#version 150
in vec3 position; in vec2 uv; in vec3 shade;
uniform mat4 mvp; uniform mat4 model;
out vec2 vuv; out vec3 vshade; out vec3 wpos;
void main() { vuv = uv; vshade = shade; wpos = (model * vec4(position, 1.0)).xyz; gl_Position = mvp * vec4(position, 1.0); })";
static const char* modelFS = R"(#version 150
in vec2 vuv; in vec3 vshade; in vec3 wpos;
uniform sampler2D tex; uniform float alpha; uniform float light; uniform float gamma; uniform bool coverage;
out vec4 color;
const int MAX_LIGHTS = 8;
uniform int numLights; uniform vec4 lights[MAX_LIGHTS]; uniform vec3 lightColors[MAX_LIGHTS];
vec3 dynamicLight(vec3 p) {
	vec3 sum = vec3(0.0);
	for (int i = 0; i < numLights; i++) {
		float d = distance(p, lights[i].xyz);
		sum += lightColors[i] * max(0.0, 1.0 - d / lights[i].w);
	}
	return sum;
}
// See-through texels (masked textures, model skins): cut at half alpha. With
// multisampling and an opaque draw (coverage), the edge goes through alpha-to-
// coverage instead: alpha is sharpened to about one pixel's width around the
// cut, so the edge is as crisp as before but anti-aliased (Ben Golus's
// "anti-aliased alpha test"). Port addition; the original cut texels hard.
float cutout(float a) {
	if (coverage) {
		float c = (a - 0.5) / max(fwidth(a), 0.0001) + 0.5;
		if (c <= 0.0) discard;
		return clamp(c, 0.0, 1.0);
	}
	if (a < 0.5) discard;
	return alpha;
}
void main() {
	vec4 t = texture(tex, vuv);
	float a = cutout(t.a);
	t.rgb = pow(t.rgb, vec3(gamma));
	color = vec4(min(t.rgb * (vshade * light + dynamicLight(wpos)), vec3(1.0)), a);
})";

// 2D pictures (HUD, crosshair): positions in window pixels, alpha blended.
static const char* picVS = R"(#version 150
in vec2 position; in vec2 uv;
uniform vec2 screen;
out vec2 vuv;
void main() { vuv = uv; gl_Position = vec4(position.x / screen.x * 2.0 - 1.0, 1.0 - position.y / screen.y * 2.0, 0.0, 1.0); })";
static const char* picFS = R"(#version 150
in vec2 vuv;
uniform sampler2D tex; uniform vec4 tint; uniform float gamma;
out vec4 color;
void main() { vec4 t = texture(tex, vuv); t.rgb = pow(t.rgb, vec3(gamma)); color = t * tint; })";
// Particles: camera-facing quads built on the CPU, textured with pics/particle.tga.
static const char* particleVS = R"(#version 150
in vec3 position; in vec2 uv; in vec4 rgba;
uniform mat4 mvp;
out vec2 vuv; out vec4 vcolor;
void main() { vuv = uv; vcolor = rgba; gl_Position = mvp * vec4(position, 1.0); })";
static const char* particleFS = R"(#version 150
in vec2 vuv; in vec4 vcolor;
uniform sampler2D tex; uniform float gamma;
out vec4 color;
void main() { vec4 t = texture(tex, vuv); t.rgb = pow(t.rgb, vec3(gamma)); color = t * vcolor; })";

// See-through texels keep whatever colour the artist left there (magenta in the
// font, menus and masked textures), and filtering blends it into the edges as a
// pink fringe. Give each one the average colour of its visible neighbours (a few
// passes reach the mipmaps' wider footprint); alpha is untouched.
static std::vector<uint8_t> bleedTransparent(int w, int h, const uint8_t* rgba) {
	std::vector<uint8_t> out(rgba, rgba + size_t(w) * h * 4);
	std::vector<uint8_t> known(size_t(w) * h);
	bool any = false;
	for (size_t i = 0; i < known.size(); i++) { known[i] = out[i * 4 + 3] > 0; any |= !known[i]; }
	if (!any) return out;
	for (int pass = 0; pass < 4; pass++) {
		std::vector<uint8_t> next = known;
		for (int y = 0; y < h; y++)
			for (int x = 0; x < w; x++) {
				size_t i = size_t(y) * w + x;
				if (known[i]) continue;
				int sum[3] = {0, 0, 0}, n = 0;
				for (int dy = -1; dy <= 1; dy++)
					for (int dx = -1; dx <= 1; dx++) {
						int nx = x + dx, ny = y + dy;
						if (nx < 0 || ny < 0 || nx >= w || ny >= h) continue;
						size_t j = size_t(ny) * w + nx;
						if (!known[j]) continue;
						for (int c = 0; c < 3; c++) sum[c] += out[j * 4 + c];
						n++;
					}
				if (!n) continue;
				for (int c = 0; c < 3; c++) out[i * 4 + c] = uint8_t(sum[c] / n);
				next[i] = 1;
			}
		known.swap(next);
	}
	for (size_t i = 0; i < known.size(); i++)   // far from anything visible: black
		if (!known[i]) out[i * 4] = out[i * 4 + 1] = out[i * 4 + 2] = 0;
	return out;
}

static GLuint uploadTexture(int w, int h, const uint8_t* rgba, bool mipmap, bool repeat) {
	GLuint id;
	glGenTextures(1, &id);
	glBindTexture(GL_TEXTURE_2D, id);
	glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
	std::vector<uint8_t> clean = bleedTransparent(w, h, rgba);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, clean.data());
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, mipmap ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, repeat ? GL_REPEAT : GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, repeat ? GL_REPEAT : GL_CLAMP_TO_EDGE);
	if (mipmap) glGenerateMipmap(GL_TEXTURE_2D);
	return id;
}

bool Renderer::init(std::string& error) {
	worldProgram_ = program(worldVS, worldFS, {"position", "uv", "lm"}, error);
	modelProgram_ = program(modelVS, modelFS, {"position", "uv", "shade"}, error);
	picProgram_ = program(picVS, picFS, {"position", "uv"}, error);
	if (!worldProgram_ || !modelProgram_ || !picProgram_) return false;
	glUseProgram(picProgram_);
	glUniform1i(glGetUniformLocation(picProgram_, "tex"), 0);
	picScreen_ = glGetUniformLocation(picProgram_, "screen");
	picTint_ = glGetUniformLocation(picProgram_, "tint");
	particleProgram_ = program(particleVS, particleFS, {"position", "uv", "rgba"}, error);
	if (!particleProgram_) return false;
	glUseProgram(particleProgram_);
	glUniform1i(glGetUniformLocation(particleProgram_, "tex"), 0);
	for (GLuint prog : {worldProgram_, modelProgram_, picProgram_, particleProgram_}) {   // gamma 1: textures as they are
		glUseProgram(prog);
		glUniform1f(glGetUniformLocation(prog, "gamma"), gamma_);
	}
	particleMvp_ = glGetUniformLocation(particleProgram_, "mvp");
	glGenVertexArrays(1, &particleVao_);
	glGenBuffers(1, &particleVbo_);
	glBindVertexArray(particleVao_);
	glBindBuffer(GL_ARRAY_BUFFER, particleVbo_);
	glEnableVertexAttribArray(0); glEnableVertexAttribArray(1); glEnableVertexAttribArray(2);
	glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 36, (void*)0);
	glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 36, (void*)12);
	glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, 36, (void*)20);
	glUseProgram(picProgram_);
	glGenVertexArrays(1, &picVao_);
	glGenBuffers(1, &picVbo_);
	glBindVertexArray(picVao_);
	glBindBuffer(GL_ARRAY_BUFFER, picVbo_);
	glEnableVertexAttribArray(0); glEnableVertexAttribArray(1);
	glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 16, (void*)0);
	glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 16, (void*)8);
	glUseProgram(worldProgram_);
	glUniform1i(glGetUniformLocation(worldProgram_, "tex"), 0);
	glUniform1i(glGetUniformLocation(worldProgram_, "lightmap"), 1);
	worldMvp_ = glGetUniformLocation(worldProgram_, "mvp");
	worldAlpha_ = glGetUniformLocation(worldProgram_, "alpha");
	worldCoverage_ = glGetUniformLocation(worldProgram_, "coverage");
	worldScroll_ = glGetUniformLocation(worldProgram_, "scroll");
	worldModel_ = glGetUniformLocation(worldProgram_, "model");
	worldNumLights_ = glGetUniformLocation(worldProgram_, "numLights");
	worldLights_ = glGetUniformLocation(worldProgram_, "lights");
	worldLightColors_ = glGetUniformLocation(worldProgram_, "lightColors");
	glUseProgram(modelProgram_);
	glUniform1i(glGetUniformLocation(modelProgram_, "tex"), 0);
	modelMvp_ = glGetUniformLocation(modelProgram_, "mvp");
	modelAlpha_ = glGetUniformLocation(modelProgram_, "alpha");
	modelCoverage_ = glGetUniformLocation(modelProgram_, "coverage");
	modelLight_ = glGetUniformLocation(modelProgram_, "light");
	modelModel_ = glGetUniformLocation(modelProgram_, "model");
	modelNumLights_ = glGetUniformLocation(modelProgram_, "numLights");
	modelLights_ = glGetUniformLocation(modelProgram_, "lights");
	modelLightColors_ = glGetUniformLocation(modelProgram_, "lightColors");
	GLint samples = 0;
	glGetIntegerv(GL_SAMPLES, &samples);   // the window's multisampling (SIN_MSAA)
	multisample_ = samples > 1 && !getenv("SIN_NO_COVERAGE");   // SIN_NO_COVERAGE=1: hard cut edges, for comparing
	uint8_t white[4] = {255, 255, 255, 255};
	white_ = uploadTexture(1, 1, white, false, true);
	{ uint8_t half[4] = {128, 128, 128, 255}; neutralLight_ = uploadTexture(1, 1, half, false, true); }   // lightmaps are doubled: 128 leaves colours as they are
	glGenVertexArrays(1, &modelVao_);
	glGenBuffers(1, &modelVbo_);
	glBindVertexArray(modelVao_);
	glBindBuffer(GL_ARRAY_BUFFER, modelVbo_);
	glEnableVertexAttribArray(0); glEnableVertexAttribArray(1); glEnableVertexAttribArray(2);
	glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 32, (void*)0);
	glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 32, (void*)12);
	glVertexAttribPointer(2, 3, GL_FLOAT, GL_FALSE, 32, (void*)20);
	return true;
}

static constexpr int kSurfMasked = 0x2;   // SiN's texinfo flag for see-through faces (the game's header calls it SURF_SLICK, from Quake II)

Renderer::Texture& Renderer::texture(const std::string& name, bool tga) {
	auto it = textures_.find(name);
	if (it != textures_.end()) return it->second;
	Texture& t = textures_[name];
	Bytes data;
	Image img;
	// "<name>#m": a world face the map marks masked (texinfo flag 0x2), which
	// ref_gl cuts magenta on even when the texture's own header doesn't say so
	// (the ladders, tr_ladder_*).
	bool masked = !tga && name.size() > 2 && name.compare(name.size() - 2, 2, "#m") == 0;
	std::string file = masked ? name.substr(0, name.size() - 2) : name;
	if (tga ? engine.fs.read(file, data) : engine.fs.read("textures/" + file + ".swl", data))
		img = tga ? decodeTGA(data) : decodeSWL(data, masked);
	if (img.valid()) {
		t.id = uploadTexture(img.width, img.height, img.rgba.data(), true, true);
		t.width = img.width; t.height = img.height;
		t.contents = img.contents;
		t.nonlit = img.nonlit;
		for (int k = 0; k < 3; k++) t.color[k] = img.color[k];
	} else {
		static const uint8_t missing[16] = {255, 0, 255, 255, 40, 40, 40, 255, 40, 40, 40, 255, 255, 0, 255, 255};
		t.id = uploadTexture(2, 2, missing, false, true);
	}
	return t;
}

void Renderer::provideTexture(const std::string& name, const uint8_t* rgba, int w, int h) {
	Texture& t = textures_[name];
	if (t.id) glDeleteTextures(1, &t.id);
	t.id = uploadTexture(w, h, rgba, false, false);
	t.width = w;
	t.height = h;
}

void Renderer::forgetTexture(const std::string& name) {
	auto it = textures_.find(name);
	if (it == textures_.end()) return;
	if (it->second.id) glDeleteTextures(1, &it->second.id);
	textures_.erase(it);
}

GLuint Renderer::skinTexture(const std::string& path) {
	auto it = skins_.find(path);
	if (it != skins_.end()) return it->second;
	Bytes data;
	Image img;
	if (engine.fs.read(path, data)) img = decodeTGA(data);
	GLuint id = img.valid() ? uploadTexture(img.width, img.height, img.rgba.data(), true, false) : white_;
	if (id != white_) {
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GLint(skinMin_));
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, magFor(skinMin_));
		glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT, anisotropy());
	}
	return skins_[path] = id;
}

// The original's video settings: vid_gamma on every texture (Quake II's gamma
// table, pow(c, gamma), not the lightmaps), and gl_texturemode /
// gl_skintexturemode (magnification follows: nearest for the NEAREST modes).
GLint Renderer::magFor(GLenum min) { return min == GL_NEAREST || min == GL_NEAREST_MIPMAP_NEAREST || min == GL_NEAREST_MIPMAP_LINEAR ? GL_NEAREST : GL_LINEAR; }

void Renderer::setVideo(float gamma, GLenum worldMin, GLenum skinMin) {
	if (gamma != gamma_) {
		gamma_ = gamma;
		for (GLuint prog : {worldProgram_, modelProgram_, picProgram_, particleProgram_}) {
			glUseProgram(prog);
			glUniform1f(glGetUniformLocation(prog, "gamma"), gamma_);
		}
	}
	if (worldMin != worldMin_ || skinMin != skinMin_) {
		worldMin_ = worldMin;
		skinMin_ = skinMin;
		applyFilters();
	}
}

// Port addition: anisotropic filtering (the most the GPU offers, at most 16x)
// keeps floors and walls sharp at shallow angles.
float Renderer::anisotropy() {
	static float a = -1;
	if (a < 0) { GLfloat m = 1; glGetFloatv(GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT, &m); glGetError(); a = std::clamp(m, 1.f, 16.f); }
	return a;
}

void Renderer::applyFilters() {
	for (auto& [name, t] : textures_)
		if (t.world && t.id) {
			glBindTexture(GL_TEXTURE_2D, t.id);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GLint(worldMin_));
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, magFor(worldMin_));
			glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT, anisotropy());
		}
	for (auto& [path, id] : skins_)
		if (id && id != white_) {
			glBindTexture(GL_TEXTURE_2D, id);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GLint(skinMin_));
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, magFor(skinMin_));
			glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT, anisotropy());
		}
}

// ------------------------------------------------------------------ world
namespace {
int32_t rd32(const Bytes& b, size_t p) { return int32_t(b[p] | b[p + 1] << 8 | b[p + 2] << 16 | uint32_t(b[p + 3]) << 24); }
int16_t rd16(const Bytes& b, size_t p) { return int16_t(b[p] | b[p + 1] << 8); }
uint16_t rdu16(const Bytes& b, size_t p) { return uint16_t(b[p] | b[p + 1] << 8); }
float rdf(const Bytes& b, size_t p) { int32_t i = rd32(b, p); float f; memcpy(&f, &i, 4); return f; }

struct Atlas {
	static constexpr int size = 2048;
	std::vector<uint8_t> rgba = std::vector<uint8_t>(size_t(size) * size * 4, 255);
	int x = 0, y = 0, row = 0;
	bool place(int w, int h, int& ox, int& oy) {
		if (x + w + 2 > size) { x = 0; y += row; row = 0; }
		if (y + h + 2 > size) return false;
		ox = x + 1; oy = y + 1;
		x += w + 2; row = std::max(row, h + 2);
		return true;
	}
};

// Light style brightness from CS_LIGHTS strings ('a' = 0, 'm' = 1, 'z' = 2).
} // namespace

void Renderer::loadWorld(const Engine& engine) {
	Bytes b;
	if (!engine.fs.read("maps/" + engine.world.name + ".bsp", b)) return;
	loadedMap_ = engine.world.name;
	auto lump = [&](int n, int& ofs, int& len) { ofs = rd32(b, 8 + 8 * n); len = rd32(b, 12 + 8 * n); };
	int vOfs, vLen, eOfs, eLen, seOfs, seLen, fOfs, fLen, tOfs, tLen, lOfs, lLen, mOfs, mLen;
	lump(2, vOfs, vLen); lump(11, eOfs, eLen); lump(12, seOfs, seLen); lump(6, fOfs, fLen);
	lump(5, tOfs, tLen); lump(7, lOfs, lLen); lump(13, mOfs, mLen);
	int numFaces = fLen / 36, numModels = mLen / 48;
	auto vertex = [&](int i, float* out) { for (int k = 0; k < 3; k++) out[k] = rdf(b, vOfs + 12 * i + 4 * k); };

	std::vector<Atlas> atlases(1);
	struct Pending { std::string texture; bool translucent; float alpha; int page; std::vector<Vertex> verts; float scroll[2]; std::string group; int texW, texH; };
	std::vector<std::vector<Pending>> perModel(numModels);
	std::vector<int> faceModel(numFaces, 0);
	for (int m = 0; m < numModels; m++) {
		int first = rd32(b, mOfs + 48 * m + 40), count = rd32(b, mOfs + 48 * m + 44);
		for (int f = first; f < first + count && f < numFaces; f++) faceModel[f] = m;
	}
	std::map<std::pair<int, std::string>, size_t> batchIndex[1024];
	std::vector<Vertex> skyVerts;   // world sky faces: drawn into depth only, the skybox shows through
	// Console entities from the map's entity string: brush model -> consolename.
	std::map<int, std::string> consoleModels;
	std::set<std::string> consoleNames;
	{
		const std::string& es = engine.world.entityString;
		size_t p = 0;
		while ((p = es.find('{', p)) != std::string::npos) {
			size_t end = es.find('}', p);
			if (end == std::string::npos) break;
			std::string block = es.substr(p, end - p);
			auto value = [&](const char* key) {
				std::string k = std::string("\"") + key + "\"";
				size_t at = block.find(k);
				if (at == std::string::npos) return std::string();
				size_t a = block.find('"', at + k.size()), z = a == std::string::npos ? a : block.find('"', a + 1);
				return z == std::string::npos ? std::string() : block.substr(a + 1, z - a - 1);
			};
			std::string model = value("model");
			if (value("classname") == "console" && model.size() > 1 && model[0] == '*') consoleModels[atoi(model.c_str() + 1)] = value("consolename");
			if (value("classname") == "console") consoleNames.insert(value("consolename"));
			p = end + 1;
		}
	}
	std::map<std::pair<int, std::string>, std::vector<Vertex>> consoleVerts;   // by brush model and console name
	tessFaces_.clear();
	litFaces_.clear();
	tessInfos_.assign(size_t(tLen / 180), {});
	for (size_t t = 0; t < tessInfos_.size(); t++) {
		size_t tp = tOfs + 180 * t;
		char name[65] = {};
		memcpy(name, &b[tp + 36], 64);
		TessInfo& ti = tessInfos_[t];
		char group[33] = {};
		memcpy(group, &b[tp + 148], 32);
		ti.name = group[0] ? std::string(group) : std::to_string(t);   // the surface's name, as sin.exe's map loader gives it
		ti.flags = rd32(b, tp + 32);
		ti.surfType = (ti.flags >> 27) & 15;
		float translucence = rdf(b, tp + 124);
		ti.alpha = translucence > 0 ? 1 - translucence : 1;
		for (int i = 0; i < 2; i++) for (int k = 0; k < 4; k++) ti.vecs[i][k] = rdf(b, tp + 16 * i + 4 * k);
		if (ti.flags & (SURF_SKY | SURF_NODRAW)) continue;
		bool tga = name[0] == '@';
		Texture& tex = texture(tga ? std::string(name + 1) : std::string(name) + (ti.flags & kSurfMasked ? "#m" : ""), tga);
		tex.world = true;
		ti.texture = tex.id; ti.width = tex.width; ti.height = tex.height;
	}

	for (int f = 0; f < numFaces; f++) {
		size_t fp = fOfs + 36 * size_t(f);
		int firstEdge = rd32(b, fp + 4), numEdges = rd16(b, fp + 8), ti = rd16(b, fp + 10), lightofs = rd32(b, fp + 28);
		if (numEdges < 3 || ti < 0) continue;
		size_t tp = tOfs + 180 * size_t(ti);
		int flags = rd32(b, tp + 32);
		if ((flags & SURF_SKY) && faceModel[f] == 0) {
			std::vector<std::array<float, 3>> sky;
			for (int e = 0; e < numEdges; e++) {
				int se = rd32(b, seOfs + 4 * (firstEdge + e));
				int v = se >= 0 ? rdu16(b, eOfs + 4 * se) : rdu16(b, eOfs + 4 * (-se) + 2);
				std::array<float, 3> p; vertex(v, p.data()); sky.push_back(p);
			}
			for (size_t i = 1; i + 1 < sky.size(); i++)
				for (size_t k : {size_t(0), i, i + 1}) { Vertex v{}; memcpy(v.pos, sky[k].data(), 12); skyVerts.push_back(v); }
			continue;
		}
		if (flags & (SURF_SKY | SURF_NODRAW | 0x100 | 0x200)) continue; // sky, nodraw, hint, skip
		char texname[65] = {};
		memcpy(texname, &b[tp + 36], 64);
		float translucence = rdf(b, tp + 124);
		float vecs[2][4];
		for (int i = 0; i < 2; i++) for (int k = 0; k < 4; k++) vecs[i][k] = rdf(b, tp + 16 * i + 4 * k);
		bool tga = texname[0] == '@';
		std::string maskedSuffix = !tga && (flags & kSurfMasked) ? "#m" : "";
		Texture& tex = texture(tga ? std::string(texname + 1) : std::string(texname) + maskedSuffix, tga);

		std::vector<std::array<float, 3>> poly;
		for (int e = 0; e < numEdges; e++) {
			int se = rd32(b, seOfs + 4 * (firstEdge + e));
			int v = se >= 0 ? rdu16(b, eOfs + 4 * se) : rdu16(b, eOfs + 4 * (-se) + 2);
			std::array<float, 3> p; vertex(v, p.data()); poly.push_back(p);
		}
		// lightmap extents on the 16-unit grid
		float mins[2] = {1e9f, 1e9f}, maxs[2] = {-1e9f, -1e9f};
		std::vector<std::array<float, 2>> st;
		for (auto& p : poly) {
			std::array<float, 2> c;
			for (int i = 0; i < 2; i++) {
				c[i] = p[0] * vecs[i][0] + p[1] * vecs[i][1] + p[2] * vecs[i][2] + vecs[i][3];
				mins[i] = std::min(mins[i], c[i]); maxs[i] = std::max(maxs[i], c[i]);
			}
			st.push_back(c);
		}
		// A console's screen face: texture coordinates stretched over the whole face.
		// The face names its console by its surface name (texinfo +148), on whatever
		// brush model it sits: chem2's reception monitor is a func_wall whose screen is
		// named con_reception, while the console entity itself stands at the gate.
		// Faces without a name belong to the console entity whose model they're on.
		char surfName[33] = {};
		memcpy(surfName, &b[tp + 148], 32);
		std::string conName = surfName[0] ? std::string(surfName) : consoleModels.count(faceModel[f]) ? consoleModels[faceModel[f]] : "";
		if ((flags & SURF_CONSOLE) && !conName.empty() && consoleNames.count(conName)) {
			auto& out = consoleVerts[{faceModel[f], conName}];
			for (size_t i = 1; i + 1 < poly.size(); i++)
				for (size_t k : {size_t(0), i, i + 1}) {
					Vertex v{};
					memcpy(v.pos, poly[k].data(), 12);
					v.uv[0] = (st[k][0] - mins[0]) / std::max(1.f, maxs[0] - mins[0]);
					v.uv[1] = 1 - (st[k][1] - mins[1]) / std::max(1.f, maxs[1] - mins[1]);   // off-screen textures are bottom-up
					out.push_back(v);
				}
			continue;
		}
		int bmin[2], extent[2];
		for (int i = 0; i < 2; i++) { bmin[i] = int(std::floor(mins[i] / 16)); extent[i] = int(std::ceil(maxs[i] / 16)) - bmin[i] + 1; }
		int styles = 0;
		for (int s = 0; s < 16 && b[fp + 12 + s] != 255; s++) styles++;
		bool lit = !(flags & SURF_NONLIT) && lightofs >= 0 && styles > 0 && extent[0] <= 512 && extent[1] <= 512 &&
		           size_t(lOfs) + size_t(lightofs) + size_t(extent[0]) * extent[1] * 3 * styles <= size_t(lOfs + lLen);
		int page = 0, ax = 0, ay = 0;
		if (lit) {
			if (!atlases.back().place(extent[0], extent[1], ax, ay)) atlases.emplace_back(), atlases.back().place(extent[0], extent[1], ax, ay);
			page = int(atlases.size()) - 1;
			LitFace lf{page, ax, ay, extent[0], extent[1], std::min(styles, 4), {255, 255, 255, 255}, size_t(lightofs)};
			for (int s = 0; s < lf.count; s++) lf.style[s] = b[fp + 12 + s];
			litFaces_.push_back(lf);
		}
		int model = faceModel[f];
		std::string key = std::string(texname) + maskedSuffix;
		// Water textures are see-through, as SiN drew them (lava isn't); the
		// texture's own header marks them (CONTENTS_WATER).
		bool water = (tex.contents & CONTENTS_WATER) && !(tex.contents & CONTENTS_LAVA);
		bool translucent = translucence > 0 || (flags & SURF_ADD) || water;
		float alpha = translucence > 0 ? 1 - std::min(translucence, 0.9f) : water ? 0.5f : 1.f;
		// Scrolling surfaces (SURF_TRANSLATE): trans_mag texels per second, trans_angle in texture space.
		float scroll[2] = {0, 0};
		if (flags & SURF_TRANSLATE) {
			float mag = rdf(b, tp + 104), ang = float(int(rd32(b, tp + 108))) * float(M_PI) / 180;
			scroll[0] = mag * std::cos(ang) / tex.width;
			scroll[1] = mag * std::sin(ang) / tex.height;
		}
		// Named surface groups (not plain numbers) are what scripts change at run time.
		char groupName[33] = {};
		memcpy(groupName, &b[tp + 148], 32);
		std::string group = groupName[0] && !isdigit((unsigned char)groupName[0]) ? groupName : "";
		char scrollKey[48];
		snprintf(scrollKey, sizeof scrollKey, "#%g,%g", scroll[0], scroll[1]);
		auto bk = std::make_pair(lit ? page : -1, key + (translucent ? "#t" : "") + scrollKey + "#g" + group);
		auto& index = batchIndex[std::min(model, 1023)];
		if (!index.count(bk)) { index[bk] = perModel[model].size(); perModel[model].push_back({key, translucent, alpha, lit ? page : -1, {}, {scroll[0], scroll[1]}, group, tex.width, tex.height}); }
		Pending& out = perModel[model][index[bk]];
		{
			TessFace tf;
			tf.model = model; tf.texinfo = ti; tf.texture = tex.id; tf.flags = flags; tf.surfType = (flags >> 27) & 15;
			tf.alpha = translucence > 0 ? 1 - translucence : 1;
			tf.lit = lit; tf.page = page;
			for (int k = 0; k < 3; k++) tf.unlit[k] = tex.nonlit * ((flags & 0x8000) ? tex.color[k] : 1.f);
			int planenum = rdu16(b, fp);
			int pOfs, pLen;
			lump(1, pOfs, pLen);
			for (int k = 0; k < 3; k++) tf.normal[k] = rdf(b, pOfs + 20 * planenum + 4 * k);
			tf.dist = rdf(b, pOfs + 20 * planenum + 12);
			if (rd16(b, fp + 2)) { for (int k = 0; k < 3; k++) tf.normal[k] = -tf.normal[k]; tf.dist = -tf.dist; }
			for (size_t k = 0; k < poly.size(); k++) {
				TessVertex v;
				memcpy(v.pos, poly[k].data(), 12);
				v.st[0] = st[k][0] / tex.width; v.st[1] = st[k][1] / tex.height;
				v.lm[0] = lit ? (ax + (st[k][0] / 16 - bmin[0]) + 0.5f) / Atlas::size : 0;
				v.lm[1] = lit ? (ay + (st[k][1] / 16 - bmin[1]) + 0.5f) / Atlas::size : 0;
				tf.verts.push_back(v);
			}
			tessFaces_.push_back(std::move(tf));
		}
		for (size_t i = 1; i + 1 < poly.size(); i++)
			for (size_t k : {size_t(0), i, i + 1}) {
				Vertex v;
				memcpy(v.pos, poly[k].data(), 12);
				v.uv[0] = st[k][0] / tex.width; v.uv[1] = st[k][1] / tex.height;
				if (lit) {
					v.lm[0] = (ax + (st[k][0] / 16 - bmin[0]) + 0.5f) / Atlas::size;
					v.lm[1] = (ay + (st[k][1] / 16 - bmin[1]) + 0.5f) / Atlas::size;
				} else v.lm[0] = v.lm[1] = 0;
				out.verts.push_back(v);
			}
	}
	lightmapCpu_.clear();
	for (auto& a : atlases) lightmapCpu_.push_back(std::move(a.rgba));
	lightData_.assign(b.begin() + lOfs, b.begin() + lOfs + lLen);
	for (auto& st : lightStyles_) st = StyleState();
	updateLightStyles(engine);
	for (const LitFace& f : litFaces_) composeLightmap(f);
	for (GLuint id : lightmapPages_) glDeleteTextures(1, &id);
	lightmapPages_.clear();
	for (auto& rgba : lightmapCpu_) lightmapPages_.push_back(uploadTexture(Atlas::size, Atlas::size, rgba.data(), false, false));

	std::vector<Vertex> all;
	submodels_.assign(numModels, {});
	for (int m = 0; m < numModels; m++)
		for (auto& p : perModel[m]) {
			Batch batch{texture(p.texture[0] == '@' ? p.texture.substr(1) : p.texture, p.texture[0] == '@').id, p.page,
			            int(all.size()), int(p.verts.size()), p.translucent, p.alpha, {p.scroll[0], p.scroll[1]}, p.group, p.texW, p.texH};
			all.insert(all.end(), p.verts.begin(), p.verts.end());
			submodels_[m].batches.push_back(batch);
		}
	for (auto& sc : consoleScreens_) { if (sc.fbo) glDeleteFramebuffers(1, &sc.fbo); if (sc.tex) glDeleteTextures(1, &sc.tex); }
	consoleScreens_.clear();
	for (auto& [key, verts] : consoleVerts) {
		ConsoleScreen sc;
		sc.model = key.first;
		sc.name = key.second;
		sc.first = int(all.size());
		sc.count = int(verts.size());
		all.insert(all.end(), verts.begin(), verts.end());
		consoleScreens_.push_back(sc);
	}
	skyFirst_ = int(all.size());
	skyCount_ = int(skyVerts.size());
	all.insert(all.end(), skyVerts.begin(), skyVerts.end());
	if (!worldVao_) { glGenVertexArrays(1, &worldVao_); glGenBuffers(1, &worldVbo_); }
	glBindVertexArray(worldVao_);
	glBindBuffer(GL_ARRAY_BUFFER, worldVbo_);
	glBufferData(GL_ARRAY_BUFFER, all.size() * sizeof(Vertex), all.data(), GL_STATIC_DRAW);
	worldCpu_ = all;
	applyFilters();
	glEnableVertexAttribArray(0); glEnableVertexAttribArray(1); glEnableVertexAttribArray(2);
	glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex), (void*)0);
	glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex), (void*)12);
	glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex), (void*)20);
}

#ifndef SIN_WORLD_CULL
#define SIN_WORLD_CULL GL_FRONT
#endif
void Renderer::drawBrushModel(int index, const float* model, float alpha) {
	if (index < 0 || index >= int(submodels_.size())) return;
	float mvp[16];
	multiply(viewProj_, model, mvp);
	glUseProgram(worldProgram_);
	glUniformMatrix4fv(worldMvp_, 1, GL_FALSE, mvp);
	glUniformMatrix4fv(worldModel_, 1, GL_FALSE, model);
	glBindVertexArray(worldVao_);
	// World faces are drawn from the front only (Quake II's renderer skips a
	// face when the eye is behind its plane): two-sided decals (the trash on
	// Construction Site's floors) are a face up and a face down in one plane,
	// and drawing both made the dark underside show through in squares.
	glEnable(GL_CULL_FACE);
	glCullFace(SIN_WORLD_CULL);
	for (int pass = 0; pass < 2; pass++) {
		bool translucentPass = pass == 1;
		if (translucentPass) { glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA); glDepthMask(GL_FALSE); }
		setCoverage(worldCoverage_, !translucentPass && alpha >= 1);
		for (auto& batch : submodels_[index].batches) {
			if (batch.liveTranslucent != translucentPass) continue;
			glUniform1f(worldAlpha_, std::min(alpha, batch.liveAlpha));
			glUniform2f(worldScroll_, batch.offset[0], batch.offset[1]);
			glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, batch.texture);
			glActiveTexture(GL_TEXTURE0 + 1);
			// Unlit surfaces (SURF_NONLIT, no lightmap) show their texture as it is.
			glBindTexture(GL_TEXTURE_2D, batch.lightmapPage >= 0 ? lightmapPages_[batch.lightmapPage] : neutralLight_);
			glDrawArrays(GL_TRIANGLES, batch.first, batch.count);
		}
		if (translucentPass) { glDisable(GL_BLEND); glDepthMask(GL_TRUE); }
	}
	setCoverage(worldCoverage_, false);
	glDisable(GL_CULL_FACE);
	for (const ConsoleScreen& sc : consoleScreens_) {
		if (sc.model != index || !sc.tex) continue;
		glUniform1f(worldAlpha_, alpha);
		glUniform2f(worldScroll_, 0, 0);
		glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, sc.tex);
		glActiveTexture(GL_TEXTURE0 + 1); glBindTexture(GL_TEXTURE_2D, neutralLight_);
		glDrawArrays(GL_TRIANGLES, sc.first, sc.count);
	}
	glActiveTexture(GL_TEXTURE0);
}

// ------------------------------------------------------------------ entities
static float lerpAngle(float a, float b, float f) {
	float d = b - a;
	while (d > 180) d -= 360;
	while (d < -180) d += 360;
	return a + d * f;
}

// Records each entity's state when a new game frame has run. The game runs at
// 10 Hz; between frames the renderer blends from the previous state to the
// current one, like Quake II's client did with its two latest snapshots.
void Renderer::updateSnapshots(const Engine& e) {
	if (e.framenum == snapFrame_ && snapMap_ == e.world.name) return;
	bool fresh = snapMap_ != e.world.name || e.framenum < snapFrame_;
	snapFrame_ = e.framenum;
	snapMap_ = e.world.name;
	std::vector<Snapshot> now(e.game->num_edicts);
	for (int i = 1; i < e.game->num_edicts; i++) {
		const edict_t* ent = e.edict(i);
		Snapshot& s = now[i];
		s.valid = ent->inuse && ent->s.modelindex;
		VectorCopy(ent->s.origin, s.origin);
		VectorCopy(ent->s.angles, s.angles);
		s.modelindex = ent->s.modelindex;
		s.anim = ent->s.anim;
		s.frame = ent->s.frame;
	}
	prev_ = fresh ? now : std::move(cur_);
	cur_ = std::move(now);
}

Renderer::Lerped Renderer::lerped(const Engine& e, int number) const {
	const edict_t* ent = e.edict(number);
	Lerped l;
	VectorCopy(ent->s.origin, l.origin);
	VectorCopy(ent->s.angles, l.angles);
	l.oldAnim = ent->s.anim;
	l.oldFrame = ent->s.frame;
	// The player moves every display frame (ClientThink), so it is already smooth.
	if (number == 1 || number >= int(prev_.size()) || lerp_ >= 1) return l;
	const Snapshot& old = prev_[number];
	if (!old.valid || old.modelindex != ent->s.modelindex) return l; // just spawned or model swapped
	float f = std::max(0.f, lerp_);
	vec3_t d;
	VectorSubtract(ent->s.origin, old.origin, d);
	if (DotProduct(d, d) < 256.f * 256.f) // a bigger jump is a teleport: snap
		for (int k = 0; k < 3; k++) {
			l.origin[k] = old.origin[k] + d[k] * f;
			l.angles[k] = lerpAngle(old.angles[k], ent->s.angles[k], f);
		}
	if (old.anim != ent->s.anim || old.frame != ent->s.frame) {
		l.frameLerp = true;
		l.oldAnim = old.anim;
		l.oldFrame = old.frame;
		l.frac = f;
	}
	return l;
}

// World transform of entity `number` without its own scale, following attachment
// chains (s.parent + bone). Matches the game's Entity::GetBone/setAngles: the bone
// position already includes the parent's scale, the parent's orientation is a pure
// rotation, and the child adds its local offset (s.vieworigin) and local angles
// (s.viewangles) in bone space.
bool Renderer::entityTransform(const Engine& e, int number, float* out, int depth) {
	const edict_t* ent = e.edict(number);
	if (ent->s.parent > 0 && ent->s.parent < e.game->num_edicts && depth < 4) {
		const edict_t* parent = e.edict(ent->s.parent);
		float parentMatrix[16];
		if (!entityTransform(e, ent->s.parent, parentMatrix, depth + 1)) return false;
		SinModel* pm = models.get(parent->s.modelindex);
		vec3_t trans[3], pos;
		vec3_t orient = {ent->s.bone.orientation[0], ent->s.bone.orientation[1], ent->s.bone.orientation[2]};
		float pscale = parent->s.scale > 0 ? parent->s.scale : 1;
		if (!pm || !pm->boneTransform(ent->s.bone.group_num, ent->s.bone.tri_num, orient, parent->s.anim, parent->s.frame, pscale, trans, pos))
			return false;
		// Follow the parent's animation blend so attachments stay in its hands.
		Lerped pl = lerped(e, ent->s.parent);
		vec3_t oldTrans[3], oldPos;
		if (pl.frameLerp && pm->boneTransform(ent->s.bone.group_num, ent->s.bone.tri_num, orient, pl.oldAnim, pl.oldFrame, pscale, oldTrans, oldPos))
			for (int r = 0; r < 3; r++) {
				pos[r] = oldPos[r] + (pos[r] - oldPos[r]) * pl.frac;
				for (int c = 0; c < 3; c++) trans[r][c] = oldTrans[r][c] + (trans[r][c] - oldTrans[r][c]) * pl.frac;
			}
		float bone[16], local[16], zero[3] = {0, 0, 0}, bonePlusLocal[16];
		identity(bone);
		for (int r = 0; r < 3; r++)
			for (int c = 0; c < 3; c++) bone[r * 4 + c] = trans[r][c];
		for (int c = 0; c < 3; c++) bone[12 + c] = pos[c] + ent->s.vieworigin[c];
		entityMatrix(zero, ent->s.viewangles, 1, local);
		multiply(bone, local, bonePlusLocal);
		multiply(parentMatrix, bonePlusLocal, out);
		// The bone's axes are a mirror image (forward x left = -up), and so is this
		// matrix. The game keeps an attached entity's turn as angles (setAngles:
		// MatrixToEulerAngles of the forward row and the left/up rows' heights), which
		// drops the mirroring; drawing the matrix as it is showed carried guns mirrored
		// and inside out.
		float* f = out; const float* l = out + 4; const float* u = out + 8;
		float len = std::sqrt(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
		if (len > 0) {
			double sp = std::clamp(double(f[2] / len), -1.0, 1.0), theta = -std::asin(sp);
			vec3_t ang;
			ang[0] = float(theta * 180 / M_PI);
			if (std::cos(theta) > 8192 * FLT_EPSILON) {
				ang[1] = float(std::atan2(f[1], f[0]) * 180 / M_PI);
				ang[2] = float(std::atan2(l[2], u[2]) * 180 / M_PI);
			} else {
				ang[1] = float(-std::atan2(l[0], l[1]) * 180 / M_PI);
				ang[2] = 0;
			}
			float origin[3] = {out[12], out[13], out[14]};
			entityMatrix(origin, ang, 1, out);
		}
		return true;
	}
	Lerped l = lerped(e, number);
	entityMatrix(l.origin, l.angles, 1, out);
	return true;
}

void Renderer::drawAliasModel(const Engine& e, const edict_t* ent, const float* model, int modelIndex, bool gunModel, bool viewWeapon) {
	SinModel* m = models.get(modelIndex);
	if (!m || m->animations.empty()) return;
	// A carried weapon's third-person model animates with gunanim/gunframe.
	int anim = std::clamp(gunModel ? ent->s.gunanim : ent->s.anim, 0, int(m->animations.size()) - 1);
	const auto& frames = m->animations[anim].frames;
	const auto& current = frames[std::clamp(gunModel ? ent->s.gunframe : ent->s.frame, 0, int(frames.size()) - 1)].positions;
	// Blend from the previous game frame's pose (any animation of the same model).
	const std::vector<Vec3>* old = nullptr;
	Lerped l = lerped(e, e.number(ent));
	if (!gunModel && l.frameLerp && l.frac < 1 && l.oldAnim >= 0 && l.oldAnim < int(m->animations.size())) {
		const auto& of = m->animations[l.oldAnim].frames;
		if (!of.empty()) {
			old = &of[std::clamp(l.oldFrame, 0, int(of.size()) - 1)].positions;
			if (old->size() != current.size()) old = nullptr;
		}
	}
	const std::vector<Vec3>* positionsPtr = &current;
	if (old) {
		blendScratch_.resize(current.size());
		for (size_t v = 0; v < current.size(); v++) {
			const Vec3 &a = (*old)[v], &b = current[v];
			blendScratch_[v] = {a.x + (b.x - a.x) * l.frac, a.y + (b.y - a.y) * l.frac, a.z + (b.z - a.z) * l.frac};
		}
		positionsPtr = &blendScratch_;
	}
	const auto& normals = frames[std::clamp(gunModel ? ent->s.gunframe : ent->s.frame, 0, int(frames.size()) - 1)].normals;
	float shade[3];
	modelShadeLight(e, ent->s.renderfx | (viewWeapon ? RF_MINLIGHT : 0), ent->s.lightofs, model, shade);
	// RF_CUSTOMSKIN (the player): the skin is named by the player's configstring,
	// "name\\model\\skin", and loaded from models/<model>/<skin>.tga, extensions
	// stripped (sin.exe CL_LoadClientinfo 0x4133d0). Scripts change it: chem2
	// dresses Blade in the chemical suit with "*1 skin blade_chembase.tga".
	std::string custom;
	if (!gunModel && (ent->s.renderfx & RF_CUSTOMSKIN) && ent->s.skinnum >= 0 && ent->s.skinnum < MAX_CLIENTS) {
		const std::string& info = e.configstrings[CS_PLAYERSKINS + ent->s.skinnum];
		size_t a = info.find('\\'), b = a == std::string::npos ? a : info.find('\\', a + 1);
		if (b != std::string::npos) {
			auto strip = [](std::string s) { size_t dot = s.rfind('.'); if (dot != std::string::npos && s.find('/', dot) == std::string::npos) s.resize(dot); return s; };
			std::string path = FileSystem::normalize("models/" + strip(info.substr(a + 1, b - a - 1)) + "/" + strip(info.substr(b + 1)) + ".tga");
			if (e.fs.exists(path)) custom = path;
		}
	}
	drawMesh(m, *positionsPtr, gunModel ? 0 : ent->s.skinnum,
	         (ent->s.renderfx & RF_TRANSLUCENT) && ent->s.alpha > 0 ? ent->s.alpha : 1.f, model, &normals, shade,
	         custom.empty() ? nullptr : &custom);
}

// ref_gl's R_DrawAliasModel lighting (0x12013810): the world light 24 units above
// the model's origin (R_LightPoint), full white for RF_FULLBRIGHT, at least 0.1 for
// RF_MINLIGHT (the view weapon), a pulse for RF_GLOW, and RF_LIGHTOFFSET adding
// lightofs/127 (never below a third of the light, at most 1).
void Renderer::modelShadeLight(const Engine& e, int renderfx, int lightofs, const float* model, float shade[3]) const {
	if (renderfx & RF_FULLBRIGHT) { shade[0] = shade[1] = shade[2] = 1; return; }
	float p[3] = {model[12], model[13], model[14] + 24};   // z - (-24): SiN origins are at the feet
	lightPoint(p, shade, false);
	if (renderfx & RF_MINLIGHT) {
		if (shade[0] <= 0.1f && shade[1] <= 0.1f && shade[2] <= 0.1f) shade[0] = shade[1] = shade[2] = 0.1f;
	}
	if (renderfx & RF_GLOW) {
		float pulse = 0.1f * std::sin(e.time * 7);
		for (int i = 0; i < 3; i++) shade[i] = std::max(shade[i] + pulse, shade[i] * 0.8f);
	}
	if (renderfx & RF_LIGHTOFFSET)
		for (int i = 0; i < 3; i++) shade[i] = std::min(1.f, std::max(shade[i] + lightofs * (1.f / 127), shade[i] / 3));
}

// Quake II's r_avertexnormal_dots (identical to ref_gl's table at 0x120320ec).
static const float anormDots[16][256] = {
#include "anormtab.h"
};

void Renderer::drawMesh(const SinModel* m, const std::vector<Vec3>& positions, int skinIndex, float alpha, const float* model,
                        const std::vector<uint8_t>* normals, const float shade[3], const std::string* skinPath) {
	int skin = std::clamp(skinIndex, 0, std::max(0, int(m->skins.size()) - 1));
	GLuint skinId = skinPath ? skinTexture(*skinPath)
	              : m->skins.empty() ? white_ : skinTexture(FileSystem::normalize(m->path + "/" + m->skins[skin].second));
	float mvp[16];
	multiply(viewProj_, model, mvp);
	glUseProgram(modelProgram_);
	glUniformMatrix4fv(modelMvp_, 1, GL_FALSE, mvp);
	glUniformMatrix4fv(modelModel_, 1, GL_FALSE, model);
	glUniform1f(modelAlpha_, alpha);
	glUniform1f(modelLight_, 1.f);
	setCoverage(modelCoverage_, alpha >= 1);
	glActiveTexture(GL_TEXTURE0);
	glBindTexture(GL_TEXTURE_2D, skinId);
	// Models are drawn one-sided, as the original renderer drew them (only the
	// faces turned towards the viewer: from inside a model, e.g. the helicopter
	// the player rides in, its hull doesn't block the view); groups marked
	// "twosided" are drawn from both sides, after the others.
	// The dots row by the model's yaw, quantised to 16 (Quake II: (int)(yaw * 16 / 360) & 15).
	const float* dots = anormDots[int(std::atan2(model[1], model[0]) * float(180 / M_PI) * (16.f / 360)) & 15];
	modelScratch_.clear();
	size_t oneSided = 0;
	for (int pass = 0; pass < 2; pass++) {
	if (pass == 1) oneSided = modelScratch_.size() / 8;
	for (size_t g = 0; g < m->groups.size(); g++) {
		const auto& group = m->groups[g];
		if (group.flags & MDL_GROUP_NODRAW) continue;
		if (bool(group.flags & MDL_GROUP_TWOSIDED) != (pass == 1)) continue;
		for (size_t t = 0; t < group.drawTriangles.size(); t++) {
			const auto& tri = group.drawTriangles[t];
			const auto& tuv = group.drawUVs[t];
			for (int k = 0; k < 3; k++) {
				const auto& p = positions[tri[k]];
				const auto& uv = m->uvs[std::min<size_t>(tuv[k], m->uvs.size() - 1)];
				// ref_gl 0x120133bf: colour = shadelight x dots[normal], white for fullbright groups.
				float c[3] = {1, 1, 1};
				if (!(group.flags & MDL_GROUP_FULLBRIGHT)) {
					float dot = normals && size_t(tri[k]) < normals->size() ? dots[(*normals)[tri[k]]] : 1.f;
					for (int i = 0; i < 3; i++) c[i] = std::min(1.f, shade[i] * dot);
				}
				modelScratch_.insert(modelScratch_.end(), {p.x, p.y, p.z, uv[0], uv[1], c[0], c[1], c[2]});
			}
		}
	}
	}
	glBindVertexArray(modelVao_);
	glBindBuffer(GL_ARRAY_BUFFER, modelVbo_);
	glBufferData(GL_ARRAY_BUFFER, modelScratch_.size() * sizeof(float), modelScratch_.data(), GL_DYNAMIC_DRAW);
	// Model triangles are wound clockwise from outside: their front faces are
	// GL_FRONT here, culled as Quake II's renderer did (glCullFace(GL_FRONT)).
	static const char* cull = getenv("SIN_MODEL_CULL");   // testing: "front" (default), "back" or "off"
	bool front = !(cull && !strcmp(cull, "back"));
	if (!(cull && !strcmp(cull, "off"))) {
		glEnable(GL_CULL_FACE);
		glCullFace((front != mirrored_) ? GL_FRONT : GL_BACK);   // a mirrored view (left-handed gun) turns the winding
	}
	glDrawArrays(GL_TRIANGLES, 0, GLsizei(oneSided));
	glDisable(GL_CULL_FACE);
	glDrawArrays(GL_TRIANGLES, GLsizei(oneSided), GLsizei(modelScratch_.size() / 8 - oneSided));
	setCoverage(modelCoverage_, false);
}

// Alpha-to-coverage for an opaque draw with the world or model program (bound):
// the shader's sharpened alpha becomes the share of samples covered.
void Renderer::setCoverage(GLint location, bool on) {
	on = on && multisample_;
	glUniform1i(location, on);
	if (on) glEnable(GL_SAMPLE_ALPHA_TO_COVERAGE);
	else glDisable(GL_SAMPLE_ALPHA_TO_COVERAGE);
}

// The menu's Video Mode: the 3D view is drawn renderWidth pixels wide (the
// height following the window's shape) into an off-screen buffer and scaled
// up to the window; at or above the window's own size it's drawn directly.
// The crosshair (and the HUD and menus, drawn after) stay at full sharpness.
void Renderer::renderFrame(const Engine& e, const View& view) {
	if (loadedMap_ != e.world.name) loadWorld(e);
	lerp_ = std::clamp(view.lerp, 0.f, 1.f);
	updateSnapshots(e);
	updateConsoles(e);
	updateSurfaces(e);
	if (updateLightStyles(e)) {
		for (const LitFace& f : litFaces_) {
			bool changed = false;
			for (int s = 0; s < f.count; s++) changed |= lightStyleChanged_[f.style[s]];
			if (!changed) continue;
			composeLightmap(f);
			glBindTexture(GL_TEXTURE_2D, lightmapPages_[size_t(f.page)]);
			glPixelStorei(GL_UNPACK_ROW_LENGTH, Atlas::size);
			glTexSubImage2D(GL_TEXTURE_2D, 0, f.x - 1, f.y - 1, f.w + 2, f.h + 2, GL_RGBA, GL_UNSIGNED_BYTE,
			                &lightmapCpu_[size_t(f.page)][(size_t(f.y - 1) * Atlas::size + size_t(f.x - 1)) * 4]);
			glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
		}
	}
	bool scaled = view.renderWidth > 0 && view.renderWidth < view.width;
	View scene = view;
	if (scaled) {
		scene.width = view.renderWidth;
		scene.height = std::max(2, int(std::lround(double(view.renderWidth) * view.height / view.width)));
		if (!sceneFbo_ || sceneW_ != scene.width || sceneH_ != scene.height) {
			if (!sceneFbo_) { glGenFramebuffers(1, &sceneFbo_); glGenRenderbuffers(1, &sceneColor_); glGenRenderbuffers(1, &sceneDepth_); }
			sceneW_ = scene.width; sceneH_ = scene.height;
			glBindRenderbuffer(GL_RENDERBUFFER, sceneColor_);
			glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, sceneW_, sceneH_);
			glBindRenderbuffer(GL_RENDERBUFFER, sceneDepth_);
			glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, sceneW_, sceneH_);
			glBindFramebuffer(GL_FRAMEBUFFER, sceneFbo_);
			glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, sceneColor_);
			glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, sceneDepth_);
		}
		glBindFramebuffer(GL_FRAMEBUFFER, sceneFbo_);
	}
	drawScene(e, scene);
	if (scaled) {
		glBindFramebuffer(GL_READ_FRAMEBUFFER, sceneFbo_);
		glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
		glBlitFramebuffer(0, 0, scene.width, scene.height, 0, 0, view.width, view.height, GL_COLOR_BUFFER_BIT, GL_LINEAR);
		glBindFramebuffer(GL_FRAMEBUFFER, 0);
	}
	glViewport(0, 0, view.width, view.height);
	drawCrosshair(view);
}

void Renderer::drawScene(const Engine& e, const View& view) {
	// Screen size (sin.exe's SCR_CalcVrect, Quake II's): viewsize 40-100 percent
	// of the screen, the width a multiple of 8, the height of 2, centred; the
	// border is tiled with pics/backtile.
	int size = std::clamp(view.viewSize, 40, 100);
	int vw = view.width * size / 100 & ~7, vh = view.height * size / 100 & ~1;
	int vx = (view.width - vw) / 2, vy = (view.height - vh) / 2;
	float proj[16], viewM[16];
	perspective(view.fov, float(vw) / float(vh), 4, 16384, proj);
	viewMatrix(view.origin, view.angles, viewM);
	multiply(proj, viewM, viewProj_);

	glViewport(0, 0, view.width, view.height);
	glClearColor(0.05f, 0.05f, 0.07f, 1);
	glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
	if (size < 100) {
		int tw = 64, th = 64;
		picSize("pics/backtile.tga", tw, th);
		float scale = std::max(1.f, std::floor(view.height / 480.f));
		drawPicRegion("pics/backtile.tga", 0, 0, float(view.width), float(view.height), 0, 0,
		              view.width / (tw * scale), view.height / (th * scale), view);
	}
	glViewport(vx, view.height - vy - vh, vw, vh);
	glEnable(GL_SCISSOR_TEST);
	glScissor(vx, view.height - vy - vh, vw, vh);
	glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
	glEnable(GL_DEPTH_TEST);
	glDepthFunc(GL_LEQUAL);
	glDisable(GL_CULL_FACE);
	setLights(view);
	spriteQueue_.clear();
	drawSky(e, view);

	float identityM[16];
	identity(identityM);
	drawBrushModel(0, identityM, 1);

	std::vector<int> weaponModels;
	for (int i = 1; i < e.game->num_edicts; i++) {
		const edict_t* ent = e.edict(i);
		if (!ent->inuse || !ent->s.modelindex || (ent->svflags & SVF_NOCLIENT)) continue;
		if (ent->s.renderfx & RF_DONTDRAW) continue;
		// The player's own body carries RF_VIEWERMODEL while the view is its eyes;
		// the game clears it while a camera (cutscene) looks on (Player::SetCameraValues
		// callers, player.cpp), so the body is drawn then, like any character.
		if ((ent->s.renderfx & RF_BEAM) || (ent->s.effects & EF_BEAMEFFECT)) continue;   // drawBeams
		// The player's weapon is attached to the player; in first person its own
		// model (view_*.def) is drawn in view space. It inherits RF_VIEWERMODEL
		// from the player, so that flag doesn't hide it here.
		// Away from the eyes it loses that flag too and is drawn in the player's hand.
		if ((ent->s.parent == 1 && (ent->s.renderfx & RF_VIEWERMODEL)) || (ent->s.renderfx & RF_WEAPONMODEL)) { weaponModels.push_back(i); continue; }
		if (ent->s.renderfx & RF_VIEWERMODEL) continue;
		const std::string& name = e.configstrings[CS_MODELS + ent->s.modelindex];
		float m[16];
		if (!name.empty() && name[0] == '*') {
			Lerped l = lerped(e, i);
			entityMatrix(l.origin, l.angles, 1, m);
			drawBrushModel(atoi(name.c_str() + 1), m, (ent->s.renderfx & RF_TRANSLUCENT) && ent->s.alpha > 0 ? ent->s.alpha : 1.f);
		} else if (isSpritePath(name)) {
			// Sprite entities: bullet holes, blood splats, explosions, glows, tracers.
			const SpriteModel* sm = loadSprite(e.fs, name);
			if (sm) {
				Lerped l = lerped(e, i);
				vec3_t f, r, u, a = {l.angles[0], l.angles[1], l.angles[2]};
				AngleVectors(a, f, r, u);
				float axes[3][3] = {{f[0], f[1], f[2]}, {-r[0], -r[1], -r[2]}, {u[0], u[1], u[2]}};
				float alpha = (ent->s.renderfx & RF_TRANSLUCENT) && ent->s.alpha > 0 ? ent->s.alpha : 1.f;
				// EF_AUTO_ANIMATE (fires, pulse rifle shots, fx_sprite, splats): the client
				// picks the frame, (time in ms / 100) % frames, 10 a second (sin.exe 0x4087e7).
				int frame = (ent->s.effects & EF_AUTO_ANIMATE) ? int(e.time * 10) : ent->s.frame;
				queueSprite(sm, frame, l.origin, axes, ent->s.scale > 0 ? ent->s.scale : 1, alpha, l.angles[ROLL]);
			}
		} else if (name.size() > 4 && name.compare(name.size() - 4, 4, ".def") == 0) {
			if (entityTransform(e, i, m)) {
				float scale = ent->s.scale > 0 ? ent->s.scale : 1;
				for (int k = 0; k < 12; k++) m[k] *= scale; // own scale only, never the parent's
				// Weapons carried by other characters keep the first-person model in
				// modelindex and their third-person model in gunmodelindex (Weapon::AttachGun).
				if (ent->s.gunmodelindex > 0) drawAliasModel(e, ent, m, ent->s.gunmodelindex, true);
				else drawAliasModel(e, ent, m, ent->s.modelindex);
			}
		}
	}
	// Client models (shell casings and the like).
	if (view.models)
		for (const ModelDraw& d : *view.models) {
			if (!d.model || d.model->animations.empty()) continue;
			const auto& frames = d.model->animations[std::clamp(d.anim, 0, int(d.model->animations.size()) - 1)].frames;
			if (frames.empty()) continue;
			float m[16], shade[3];
			entityMatrix(d.origin, d.angles, d.scale, m);
			modelShadeLight(e, 0, 0, m, shade);
			const auto& fr = frames[std::clamp(d.frame, 0, int(frames.size()) - 1)];
			drawMesh(d.model, fr.positions, 0, d.alpha, m, &fr.normals, shade);
		}
	// Client sprites: free-standing, or attached to a bone of a world entity.
	// Sprites on the first-person weapon wait for its view-space matrix below.
	std::vector<const SpriteDraw*> onWeapon;
	if (view.sprites)
		for (const SpriteDraw& d : *view.sprites) {
			const SpriteModel* sm = loadSprite(e.fs, d.sprite);
			if (!sm) continue;
			if (d.entity <= 0) {
				vec3_t f, r, u, a = {d.angles[0], d.angles[1], d.angles[2]};
				AngleVectors(a, f, r, u);
				float axes[3][3] = {{f[0], f[1], f[2]}, {-r[0], -r[1], -r[2]}, {u[0], u[1], u[2]}};
				queueSprite(sm, d.frame, d.origin, axes, d.scale, d.alpha, d.roll);
				continue;
			}
			if (d.entity >= e.game->num_edicts) continue;
			if (std::find(weaponModels.begin(), weaponModels.end(), d.entity) != weaponModels.end()) { onWeapon.push_back(&d); continue; }
			float m[16], pos[3], axes[3][3];
			if (!entityTransform(e, d.entity, m) || !boneWorld(e, d.entity, d.bone, m, pos, axes)) continue;
			for (int k = 0; k < 3; k++) pos[k] += axes[0][k] * d.offset[0] + axes[1][k] * d.offset[1] + axes[2][k] * d.offset[2];
			queueSprite(sm, d.frame, pos, axes, d.scale, d.alpha, d.roll);
		}
	drawSprites(spriteQueue_, view);
	drawBeams(e, view);
	drawDebris(view);
	drawParticles(view);

	// First-person weapon: authored in view space, drawn over the world. Hidden
	// while a scripted camera (cutscene) has moved the view away from the player.
	const edict_t* viewer = e.edict(1);
	float dx = view.origin[0] - viewer->s.origin[0], dy = view.origin[1] - viewer->s.origin[1];
	if (dx * dx + dy * dy > 32 * 32 || std::fabs(view.origin[2] - viewer->s.origin[2]) > 96) weaponModels.clear();
	glClear(GL_DEPTH_BUFFER_BIT);
	// Handedness (Quake II's hand): left mirrors the gun across the screen,
	// center (off) doesn't draw it.
	if (view.hand == 2) weaponModels.clear();
	float unmirrored[16];
	memcpy(unmirrored, viewProj_, sizeof unmirrored);
	// sin.exe 1.11 (ref_gl R_DrawAliasModel 0x12013810): the gun gets its own
	// projection, 75 degrees vertically, when mirrored or when the view is wider
	// than 90 degrees (1.00 mirrored it with the scene's own projection).
	bool gunMirrored = view.hand == 1 && !weaponModels.empty();
	if (gunMirrored || view.fov > 90) {
		int size = std::clamp(view.viewSize, 40, 100);
		float aspect = float(view.width * size / 100 & ~7) / float(view.height * size / 100 & ~1);
		float proj[16], viewM[16];
		perspective(2 * std::atan(std::tan(75 * float(M_PI) / 360) * aspect) * 360 / float(M_PI), aspect, 4, 4096, proj);
		viewMatrix(view.origin, view.angles, viewM);
		multiply(proj, viewM, viewProj_);
	}
	if (gunMirrored) {
		for (int c = 0; c < 4; c++) viewProj_[c * 4] = -viewProj_[c * 4];   // clip x flipped
		mirrored_ = true;
	}
	for (int i : weaponModels) {
		const edict_t* ent = e.edict(i);
		// Quake II: gun at vieworg + gunoffset, angles viewangles + gunangles.
		float origin[3], angles[3], m[16];
		for (int k = 0; k < 3; k++) {
			origin[k] = view.origin[k] + view.gunOffset[k];
			angles[k] = view.angles[k] + view.gunAngles[k];
		}
		entityMatrix(origin, angles, 1, m);
		drawAliasModel(e, ent, m, ent->s.modelindex, false, true);   // the view weapon: RF_MINLIGHT, as Quake II's client gave it
		// Muzzle flashes and other sprites attached to this weapon's bones.
		for (const SpriteDraw* d : onWeapon) {
			if (d->entity != i) continue;
			float pos[3], axes[3][3];
			if (!boneWorld(e, i, d->bone, m, pos, axes)) continue;
			for (int k = 0; k < 3; k++) pos[k] += axes[0][k] * d->offset[0] + axes[1][k] * d->offset[1] + axes[2][k] * d->offset[2];
			queueSprite(loadSprite(e.fs, d->sprite), d->frame, pos, axes, d->scale, d->alpha, d->roll);
		}
	}
	drawSprites(spriteQueue_, view);
	memcpy(viewProj_, unmirrored, sizeof unmirrored);
	mirrored_ = false;
	glDisable(GL_SCISSOR_TEST);
}

// ------------------------------------------------------------------ 2D
void Renderer::quad2D(GLuint id, float x, float y, float w, float h, const View& view, const float tint[4], float u0, float v0, float u1, float v1) {
	static const float white[4] = {1, 1, 1, 1};
	if (!tint) tint = white;
	float verts[] = {x, y, u0, v0, x + w, y, u1, v0, x, y + h, u0, v1, x + w, y, u1, v0, x + w, y + h, u1, v1, x, y + h, u0, v1};
	glUseProgram(picProgram_);
	glUniform2f(picScreen_, float(view.width), float(view.height));
	glUniform4f(picTint_, tint[0], tint[1], tint[2], tint[3]);
	glDisable(GL_DEPTH_TEST);
	glEnable(GL_BLEND);
	glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	glActiveTexture(GL_TEXTURE0);
	glBindTexture(GL_TEXTURE_2D, id);
	glBindVertexArray(picVao_);
	glBindBuffer(GL_ARRAY_BUFFER, picVbo_);
	glBufferData(GL_ARRAY_BUFFER, sizeof verts, verts, GL_DYNAMIC_DRAW);
	glDrawArrays(GL_TRIANGLES, 0, 6);
	glDisable(GL_BLEND);
	glEnable(GL_DEPTH_TEST);
}

void Renderer::drawPic(const std::string& name, float x, float y, float w, float h, const View& view, const float tint[4]) {
	quad2D(texture(name, true).id, x, y, w, h, view, tint);
}

void Renderer::drawPicRegion(const std::string& name, float x, float y, float w, float h, float u0, float v0, float u1, float v1,
                             const View& view, const float tint[4]) {
	quad2D(texture(name, true).id, x, y, w, h, view, tint, u0, v0, u1, v1);
}

void Renderer::fillRect(float x, float y, float w, float h, const float rgba[4], const View& view) {
	quad2D(white_, x, y, w, h, view, rgba);
}

bool Renderer::picSize(const std::string& name, int& w, int& h) {
	if (!engine.fs.exists(name)) return false;
	Texture& t = texture(name, true);
	w = t.width; h = t.height;
	return true;
}

// Client particles (blood, sparks, dust): camera-facing quads, alpha-blended
// then additive, depth-tested against the world but not writing depth.
void Renderer::drawParticles(const View& view) {
	if (!view.particles || view.particles->empty()) return;
	vec3_t forward, right, up, angles = {view.angles[0], view.angles[1], view.angles[2]};
	AngleVectors(angles, forward, right, up);
	glUseProgram(particleProgram_);
	glUniformMatrix4fv(particleMvp_, 1, GL_FALSE, viewProj_);
	glActiveTexture(GL_TEXTURE0);
	glBindTexture(GL_TEXTURE_2D, texture("pics/particle.tga", true).id);
	glBindVertexArray(particleVao_);
	glBindBuffer(GL_ARRAY_BUFFER, particleVbo_);
	glEnable(GL_BLEND);
	glDepthMask(GL_FALSE);
	for (int pass = 0; pass < 2; pass++) {
		bool additive = pass == 1;
		glBlendFunc(GL_SRC_ALPHA, additive ? GL_ONE : GL_ONE_MINUS_SRC_ALPHA);
		particleScratch_.clear();
		for (const Particle3D& p : *view.particles) {
			if (p.additive != additive) continue;
			float size = p.size;
			if (size < 0) {   // Quake II: 1 unit up close, growing 0.4% a unit of depth
				float depth = 0;
				for (int k = 0; k < 3; k++) depth += (p.pos[k] - view.origin[k]) * forward[k];
				size = -size * (depth < 20 ? 1 : 1 + depth * 0.004f);
			}
			float h = size * 0.5f, c[4][3];
			for (int k = 0; k < 3; k++) {
				c[0][k] = p.pos[k] + (-right[k] + up[k]) * h;
				c[1][k] = p.pos[k] + (right[k] + up[k]) * h;
				c[2][k] = p.pos[k] + (-right[k] - up[k]) * h;
				c[3][k] = p.pos[k] + (right[k] - up[k]) * h;
			}
			static const float uv[4][2] = {{0, 0}, {1, 0}, {0, 1}, {1, 1}};
			for (int idx : {0, 1, 2, 1, 3, 2})
				particleScratch_.insert(particleScratch_.end(), {c[idx][0], c[idx][1], c[idx][2], uv[idx][0], uv[idx][1],
				                                                p.color[0], p.color[1], p.color[2], p.color[3]});
		}
		if (particleScratch_.empty()) continue;
		glBufferData(GL_ARRAY_BUFFER, particleScratch_.size() * sizeof(float), particleScratch_.data(), GL_DYNAMIC_DRAW);
		glDrawArrays(GL_TRIANGLES, 0, GLsizei(particleScratch_.size() / 9));
	}
	glDepthMask(GL_TRUE);
	glDisable(GL_BLEND);
}

// The original client's crosshair pictures (pics/ch1_*), scaled with the window
// height like a 640x480 HUD so they keep their size on Retina displays.
void Renderer::drawCrosshair(const View& view) {
	if (!view.crosshair) return;
	// sin.exe: pics/ch<style>[_zoom]_on|off, the menu's crosshair 1-5 (Cross, Triad, Circle, Angle, Dot).
	std::string name = "pics/ch" + std::to_string(std::clamp(view.crosshairStyle, 1, 5)) + "_" + (view.zoomed ? "zoom_" : "") +
	                   (view.crosshairOn ? "on" : "off") + ".tga";
	Texture& t = texture(name, true);
	float scale = std::max(1.f, std::floor(view.height / 480.f));
	float w = t.width * scale, h = t.height * scale;
	drawPic(name, std::floor((view.width - w) / 2), std::floor((view.height - h) / 2), w, h, view);
}

// ------------------------------------------------------------------ lights and sprites
void Renderer::setLights(const View& view) {
	float pos[8 * 4] = {}, color[8 * 3] = {};
	int n = 0;
	if (view.lights)
		for (const DynamicLight& l : *view.lights) {
			if (n == 8) break;
			for (int k = 0; k < 3; k++) { pos[n * 4 + k] = l.pos[k]; color[n * 3 + k] = l.color[k]; }
			pos[n * 4 + 3] = std::max(1.f, l.radius);
			n++;
		}
	glUseProgram(worldProgram_);
	glUniform1i(worldNumLights_, n);
	glUniform4fv(worldLights_, 8, pos);
	glUniform3fv(worldLightColors_, 8, color);
	glUseProgram(modelProgram_);
	glUniform1i(modelNumLights_, n);
	glUniform4fv(modelLights_, 8, pos);
	glUniform3fv(modelLightColors_, 8, color);
}

// World position and axes (forward, left, up) of a named bone on entity `number`,
// given the entity's rigid world matrix. Uses the model the renderer draws for
// it (a carried weapon's third-person model when gunmodelindex is set).
bool Renderer::boneWorld(const Engine& e, int number, const std::string& boneName, const float* m,
                         float pos[3], float axes[3][3]) {
	const edict_t* ent = e.edict(number);
	bool gun = ent->s.gunmodelindex > 0 && ent->s.parent != 1;
	SinModel* model = models.get(gun ? ent->s.gunmodelindex : ent->s.modelindex);
	if (!model) return false;
	std::string key = boneName;
	for (char& c : key) c = char(tolower((unsigned char)c));
	auto it = model->bones.find(key);
	if (it == model->bones.end()) return false;
	vec3_t trans[3], p, orient = {it->second.orientation[0], it->second.orientation[1], it->second.orientation[2]};
	float scale = ent->s.scale > 0 ? ent->s.scale : 1;
	if (!model->boneTransform(it->second.group, it->second.triangle, orient, gun ? ent->s.gunanim : ent->s.anim,
	                          gun ? ent->s.gunframe : ent->s.frame, scale, trans, p))
		return false;
	// Follow the same pose blend the model is drawn with (drawAliasModel), so a
	// muzzle flash sits on the barrel the player actually sees.
	Lerped l = lerped(e, number);
	vec3_t oldTrans[3], oldP;
	if (!gun && l.frameLerp && l.frac < 1 &&
	    model->boneTransform(it->second.group, it->second.triangle, orient, l.oldAnim, l.oldFrame, scale, oldTrans, oldP))
		for (int r = 0; r < 3; r++) {
			p[r] = oldP[r] + (p[r] - oldP[r]) * l.frac;
			for (int c = 0; c < 3; c++) trans[r][c] = oldTrans[r][c] + (trans[r][c] - oldTrans[r][c]) * l.frac;
		}
	for (int k = 0; k < 3; k++) pos[k] = m[12 + k] + m[0 + k] * p[0] + m[4 + k] * p[1] + m[8 + k] * p[2];
	for (int r = 0; r < 3; r++)
		for (int k = 0; k < 3; k++) axes[r][k] = m[0 + k] * trans[r][0] + m[4 + k] * trans[r][1] + m[8 + k] * trans[r][2];
	return true;
}

void Renderer::queueSprite(const SpriteModel* m, int frame, const float origin[3], const float axes[3][3], float scale,
                           float alpha, float roll) {
	if (!m || alpha <= 0) return;
	QueuedSprite q;
	q.model = m;
	q.frame = frame;
	memcpy(q.origin, origin, sizeof q.origin);
	memcpy(q.axes, axes, sizeof q.axes);
	q.scale = scale; q.alpha = alpha; q.roll = roll;
	spriteQueue_.push_back(q);
}

// Builds the quads for each sprite type (see sprites.h) and draws them with the
// particle program: alpha-blended, or additive for overbright sprites.
void Renderer::drawSprites(std::vector<QueuedSprite>& list, const View& view) {
	if (list.empty()) return;
	vec3_t vf, vr, vu, va = {view.angles[0], view.angles[1], view.angles[2]};
	AngleVectors(va, vf, vr, vu);
	glUseProgram(particleProgram_);
	glUniformMatrix4fv(particleMvp_, 1, GL_FALSE, viewProj_);
	glActiveTexture(GL_TEXTURE0);
	glBindVertexArray(particleVao_);
	glBindBuffer(GL_ARRAY_BUFFER, particleVbo_);
	glEnable(GL_BLEND);
	glDepthMask(GL_FALSE);
	for (const QueuedSprite& q : list) {
		const SpriteModel& m = *q.model;
		const std::string& frameName = m.frames[size_t(std::max(0, q.frame)) % m.frames.size()];
		Texture& t = texture(frameName, true);
		float w = t.width * m.scale * q.scale, h = t.height * m.scale * q.scale;
		// Quad planes as (right, up) pairs.
		std::vector<std::pair<std::array<float, 3>, std::array<float, 3>>> planes;
		auto vec = [](const float* v, float sign = 1) { return std::array<float, 3>{v[0] * sign, v[1] * sign, v[2] * sign}; };
		if (m.type == SpriteModel::Parallel || m.type == SpriteModel::ParallelOriented) {
			float c = std::cos(q.roll * float(M_PI) / 180), s = std::sin(q.roll * float(M_PI) / 180);
			std::array<float, 3> right, up;
			for (int k = 0; k < 3; k++) {
				right[k] = m.type == SpriteModel::Parallel ? vr[k] : vr[k] * c + vu[k] * s;
				up[k] = m.type == SpriteModel::Parallel ? vu[k] : vu[k] * c - vr[k] * s;
			}
			planes.push_back({right, up});
		} else {
			// Oriented: the sprite faces along the entity's forward axis.
			std::array<float, 3> right = vec(q.axes[1], -1), up = vec(q.axes[2]), forward = vec(q.axes[0]);
			planes.push_back({right, up});
			if (m.type == SpriteModel::OrientedCross) planes.push_back({forward, up});
			if (m.type == SpriteModel::OrientedStar)
				for (int i = 1; i < 3; i++) {
					float a = i * float(M_PI) / 3, c = std::cos(a), s = std::sin(a);
					std::array<float, 3> r2;
					for (int k = 0; k < 3; k++) r2[k] = right[k] * c + forward[k] * s;
					planes.push_back({r2, up});
				}
		}
		float shade = m.worldlit ? 0.7f : 1.f;
		particleScratch_.clear();
		for (auto& [right, up] : planes) {
			float x0 = -w * m.originX, x1 = w * (1 - m.originX), y0 = -h * m.originY, y1 = h * (1 - m.originY);
			float corner[4][3];
			float xs[4] = {x0, x1, x0, x1}, ys[4] = {y1, y1, y0, y0};
			for (int c = 0; c < 4; c++)
				for (int k = 0; k < 3; k++) corner[c][k] = q.origin[k] + right[k] * xs[c] + up[k] * ys[c];
			static const float uv[4][2] = {{0, 0}, {1, 0}, {0, 1}, {1, 1}};
			for (int idx : {0, 1, 2, 1, 3, 2})
				particleScratch_.insert(particleScratch_.end(), {corner[idx][0], corner[idx][1], corner[idx][2], uv[idx][0], uv[idx][1],
				                                                shade, shade, shade, q.alpha});
		}
		glBlendFunc(GL_SRC_ALPHA, m.overbright ? GL_ONE : GL_ONE_MINUS_SRC_ALPHA);
		glBindTexture(GL_TEXTURE_2D, t.id);
		glBufferData(GL_ARRAY_BUFFER, particleScratch_.size() * sizeof(float), particleScratch_.data(), GL_DYNAMIC_DRAW);
		glDrawArrays(GL_TRIANGLES, 0, GLsizei(particleScratch_.size() / 9));
	}
	glDepthMask(GL_TRUE);
	glDisable(GL_BLEND);
	list.clear();
}

// ------------------------------------------------------------------ sky
// Quake II's skybox layout (gl_warp.c): face i shows env/<name><suffix>, with
// each corner's direction built from (s, t, 1) by st_to_vec.
void Renderer::drawSky(const Engine& e, const View& view) {
	static const char* suffixes[6] = {"rt", "bk", "lf", "ft", "up", "dn"};
	static const int order[6] = {0, 2, 1, 3, 4, 5};
	static const int stToVec[6][3] = {{3, -1, 2}, {-3, 1, 2}, {1, 3, 2}, {-1, -3, 2}, {-2, -1, 3}, {2, -1, -3}};
	std::string name = e.configstrings[CS_SKY];
	if (name.empty()) name = "sky_";
	if (name != skyName_) {
		skyName_ = name;
		for (int i = 0; i < 6; i++) {
			Bytes data;
			Image img;
			if (engine.fs.read("env/" + name + suffixes[i] + ".tga", data)) img = decodeTGA(data);
			skyTextures_[i] = img.valid() ? uploadTexture(img.width, img.height, img.rgba.data(), false, false) : white_;
		}
	}
	glUseProgram(particleProgram_);
	glUniformMatrix4fv(particleMvp_, 1, GL_FALSE, viewProj_);
	glActiveTexture(GL_TEXTURE0);
	glBindVertexArray(particleVao_);
	glBindBuffer(GL_ARRAY_BUFFER, particleVbo_);
	glDisable(GL_DEPTH_TEST);
	glDepthMask(GL_FALSE);
	const float dist = 2048;
	for (int axis = 0; axis < 6; axis++) {
		particleScratch_.clear();
		static const float st[4][2] = {{-1, -1}, {-1, 1}, {1, 1}, {1, -1}};
		float corner[4][5];
		for (int c = 0; c < 4; c++) {
			float b[3] = {st[c][0] * dist, st[c][1] * dist, dist};
			for (int j = 0; j < 3; j++) {
				int k = stToVec[axis][j];
				corner[c][j] = view.origin[j] + (k < 0 ? -b[-k - 1] : b[k - 1]);
			}
			// Half-texel inset hides the seams between faces.
			corner[c][3] = std::clamp((st[c][0] + 1) * 0.5f, 0.002f, 0.998f);
			corner[c][4] = 1 - std::clamp((st[c][1] + 1) * 0.5f, 0.002f, 0.998f);
		}
		for (int idx : {0, 1, 2, 0, 2, 3})
			particleScratch_.insert(particleScratch_.end(), {corner[idx][0], corner[idx][1], corner[idx][2], corner[idx][3], corner[idx][4], 1, 1, 1, 1});
		glBindTexture(GL_TEXTURE_2D, skyTextures_[order[axis]]);
		glBufferData(GL_ARRAY_BUFFER, particleScratch_.size() * sizeof(float), particleScratch_.data(), GL_DYNAMIC_DRAW);
		glDrawArrays(GL_TRIANGLES, 0, 6);
	}
	glDepthMask(GL_TRUE);
	glEnable(GL_DEPTH_TEST);
	// Sky faces write depth only, so geometry behind them stays hidden.
	if (skyCount_ > 0) {
		float identityM[16], mvp[16];
		identity(identityM);
		multiply(viewProj_, identityM, mvp);
		glUseProgram(worldProgram_);
		glUniformMatrix4fv(worldMvp_, 1, GL_FALSE, mvp);
		glUniformMatrix4fv(worldModel_, 1, GL_FALSE, identityM);
		glUniform1f(worldAlpha_, 1);
		glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, white_);
		glActiveTexture(GL_TEXTURE0 + 1); glBindTexture(GL_TEXTURE_2D, white_);
		glActiveTexture(GL_TEXTURE0);
		glBindVertexArray(worldVao_);
		glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
		glDrawArrays(GL_TRIANGLES, skyFirst_, skyCount_);
		glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
	}
}

// ------------------------------------------------------------------ consoles
void Renderer::drawMovieFrame(const uint8_t* rgba, int w, int h, bool changed, const View& view) {
	glViewport(0, 0, view.width, view.height);
	glClearColor(0, 0, 0, 1);
	glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
	if (!movieTexture_ || changed) {
		if (!movieTexture_) glGenTextures(1, &movieTexture_);
		glBindTexture(GL_TEXTURE_2D, movieTexture_);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	}
	float sw = float(view.width), sh = float(view.height);
	float dw = std::min(sw, sh * 4 / 3), dh = dw * 3 / 4;
	float white[4] = {1, 1, 1, 1};
	glDisable(GL_DEPTH_TEST);
	quad2D(movieTexture_, (sw - dw) / 2, (sh - dh) / 2, dw, dh, view, white);
	glEnable(GL_DEPTH_TEST);
}

// ------------------------------------------------------------------ tesselation
// ref_gl.dll's tesselation (its export at 0x12016200): pieces are triangles cut
// from the thing breaking. Each is halved across its longest bounding-box axis
// until the box's diagonal is at most maxSize; smaller than minSize ones are
// dropped; of the rest, `percent`/254 are kept by a running total (not at
// random), at most 256.
namespace {
struct TessCut {
	int minSize, maxSize, percent, acc = 0;
	std::vector<TessTri>* out;
	bool near = false;          // models with a point: only pieces within maxSize of it
	float point[3] = {0, 0, 0};
	bool emit(const TessTri& t) {
		if (out->size() >= 256) return false;
		acc += percent;
		if (acc < 254) return true;
		acc %= 254;
		out->push_back(t);
		return true;
	}
	bool cut(const TessTri& t) {
		float mins[3] = {9999, 9999, 9999}, maxs[3] = {-9999, -9999, -9999};
		for (int v = 0; v < 3; v++)
			for (int k = 0; k < 3; k++) { mins[k] = std::min(mins[k], t.pos[v][k]); maxs[k] = std::max(maxs[k], t.pos[v][k]); }
		float ext[3] = {maxs[0] - mins[0], maxs[1] - mins[1], maxs[2] - mins[2]};
		float size = std::sqrt(ext[0] * ext[0] + ext[1] * ext[1] + ext[2] * ext[2]);
		if (size > float(maxSize)) {
			int axis = 0;
			for (int k = 1; k < 3; k++) if (ext[k] > ext[axis]) axis = k;
			int lo = -1, hi = -1, other = 0;
			for (int v = 0; v < 3; v++) {
				if (t.pos[v][axis] == mins[axis] && lo == -1) lo = v;
				else if (t.pos[v][axis] == maxs[axis] && hi == -1) hi = v;
				else other = v;
			}
			if (lo < 0 || hi < 0) return true;
			float mid[3], midRgb[3], midSt[2];
			for (int k = 0; k < 3; k++) { mid[k] = (t.pos[lo][k] + t.pos[hi][k]) * 0.5f; midRgb[k] = (t.rgb[lo][k] + t.rgb[hi][k]) * 0.5f; }
			for (int k = 0; k < 2; k++) midSt[k] = (t.st[lo][k] + t.st[hi][k]) * 0.5f;
			for (int half = 0; half < 2; half++) {
				TessTri n = t;
				int first = half ? hi : lo;
				memcpy(n.pos[0], t.pos[first], 12); memcpy(n.st[0], t.st[first], 8); memcpy(n.rgb[0], t.rgb[first], 12);
				memcpy(n.pos[1], mid, 12); memcpy(n.st[1], midSt, 8); memcpy(n.rgb[1], midRgb, 12);
				memcpy(n.pos[2], t.pos[other], 12); memcpy(n.st[2], t.st[other], 8); memcpy(n.rgb[2], t.rgb[other], 12);
				if (!cut(n)) return false;
			}
			return true;
		}
		if (size < float(minSize)) return true;
		if (near) {
			float d = 0;
			for (int k = 0; k < 3; k++) { float c = (mins[k] + maxs[k]) * 0.5f - point[k]; d += c * c; }
			if (std::sqrt(d) > float(maxSize)) return true;
		}
		return emit(t);
	}
};

// Quake II's PerpendicularVector.
void perpendicular(const float src[3], float dst[3]) {
	int pos = 0;
	float minelem = 1;
	for (int i = 0; i < 3; i++) if (std::fabs(src[i]) < minelem) { pos = i; minelem = std::fabs(src[i]); }
	float temp[3] = {0, 0, 0};
	temp[pos] = 1;
	float inv = 1 / (src[0] * src[0] + src[1] * src[1] + src[2] * src[2]);
	float d = (temp[0] * src[0] + temp[1] * src[1] + temp[2] * src[2]) * inv;
	for (int k = 0; k < 3; k++) dst[k] = temp[k] - d * src[k] * 1;
	float len = std::sqrt(dst[0] * dst[0] + dst[1] * dst[1] + dst[2] * dst[2]);
	if (len > 0) for (int k = 0; k < 3; k++) dst[k] /= len;
}
} // namespace

void Renderer::lightmapColor(int page, const float lm[2], float rgb[3]) const {
	if (page < 0 || page >= int(lightmapCpu_.size())) { rgb[0] = rgb[1] = rgb[2] = 0.5f; return; }
	int x = std::clamp(int(lm[0] * Atlas::size), 0, Atlas::size - 1), y = std::clamp(int(lm[1] * Atlas::size), 0, Atlas::size - 1);
	const uint8_t* d = &lightmapCpu_[size_t(page)][(size_t(y) * Atlas::size + x) * 4];
	for (int k = 0; k < 3; k++) rgb[k] = d[k] / 255.f;
}

// R_LightPoint: the light of the world surface straight below the point.
void Renderer::lightPoint(const float p[3], float rgb[3], bool doubled) const {
	rgb[0] = rgb[1] = rgb[2] = 0.5f;
	vec3_t start = {p[0], p[1], p[2]}, end = {p[0], p[1], p[2] - 2048}, zero = {0, 0, 0};
	trace_t t = CM_BoxTrace(start, end, zero, zero, 0, MASK_SOLID);
	if (t.fraction >= 1) { rgb[0] = rgb[1] = rgb[2] = 1; return; }   // nothing below: white (ref_gl 0x12007654)
	for (const TessFace& f : tessFaces_) {
		if (f.model != 0) continue;
		if (std::fabs(f.normal[0] * t.endpos[0] + f.normal[1] * t.endpos[1] + f.normal[2] * t.endpos[2] - f.dist) > 1) continue;
		// Inside the polygon: on the same side of every edge (BSP faces wind clockwise seen from the front).
		bool pos = true, neg = true;
		for (size_t i = 0; i < f.verts.size() && (pos || neg); i++) {
			const float* a = f.verts[i].pos; const float* b = f.verts[(i + 1) % f.verts.size()].pos;
			float e[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, w[3] = {t.endpos[0] - a[0], t.endpos[1] - a[1], t.endpos[2] - a[2]};
			float c[3] = {e[1] * w[2] - e[2] * w[1], e[2] * w[0] - e[0] * w[2], e[0] * w[1] - e[1] * w[0]};
			float side = c[0] * f.normal[0] + c[1] * f.normal[1] + c[2] * f.normal[2];
			if (side < -0.01f) pos = false;
			if (side > 0.01f) neg = false;
		}
		bool inside = pos || neg;
		if (!inside) continue;
		if (!f.lit) { for (int k = 0; k < 3; k++) rgb[k] = f.unlit[k] * (doubled ? 2 : 1); return; }   // ref_gl 0x12007245: unlit faces give the texture's nonlit value
		// The face's lightmap coordinates at the point, from its corners (texture space is affine on the plane).
		const TessVertex &a = f.verts[0], &b = f.verts[1], &c = f.verts[f.verts.size() - 1];
		float e1[3], e2[3], w[3];
		for (int k = 0; k < 3; k++) { e1[k] = b.pos[k] - a.pos[k]; e2[k] = c.pos[k] - a.pos[k]; w[k] = t.endpos[k] - a.pos[k]; }
		float d11 = e1[0] * e1[0] + e1[1] * e1[1] + e1[2] * e1[2], d12 = e1[0] * e2[0] + e1[1] * e2[1] + e1[2] * e2[2];
		float d22 = e2[0] * e2[0] + e2[1] * e2[1] + e2[2] * e2[2];
		float w1 = w[0] * e1[0] + w[1] * e1[1] + w[2] * e1[2], w2 = w[0] * e2[0] + w[1] * e2[1] + w[2] * e2[2];
		float den = d11 * d22 - d12 * d12;
		if (std::fabs(den) < 1e-6f) return;
		float u = (w1 * d22 - w2 * d12) / den, v = (w2 * d11 - w1 * d12) / den;
		float lm[2];
		for (int k = 0; k < 2; k++) lm[k] = a.lm[k] + (b.lm[k] - a.lm[k]) * u + (c.lm[k] - a.lm[k]) * v;
		lightmapColor(f.page, lm, rgb);
		if (doubled) for (int k = 0; k < 3; k++) rgb[k] *= 2;   // the world is drawn at twice ref_gl's light scale; models match it
		return;
	}
}

void Renderer::tesselate(const Engine& e, const TessRequest& q, std::vector<TessTri>& out, float origin[3], float angles[3], float& alpha) {
	out.clear();
	for (int k = 0; k < 3; k++) origin[k] = angles[k] = 0;
	alpha = 1;
	TessCut cut{q.minSize, q.maxSize, int(q.percent), 0, &out};
	// A surface as a fan of triangles around the middle of its bounds (at most 10).
	auto fan = [&](const TessFace& f) {
		float mins[3] = {9999, 9999, 9999}, maxs[3] = {-9999, -9999, -9999}, smin[2] = {9999, 9999}, smax[2] = {-9999, -9999};
		float lmin[2] = {9999, 9999}, lmax[2] = {-9999, -9999};
		for (const TessVertex& v : f.verts) {
			for (int k = 0; k < 3; k++) { mins[k] = std::min(mins[k], v.pos[k]); maxs[k] = std::max(maxs[k], v.pos[k]); }
			for (int k = 0; k < 2; k++) {
				smin[k] = std::min(smin[k], v.st[k]); smax[k] = std::max(smax[k], v.st[k]);
				lmin[k] = std::min(lmin[k], v.lm[k]); lmax[k] = std::max(lmax[k], v.lm[k]);
			}
		}
		TessVertex centre;
		for (int k = 0; k < 3; k++) centre.pos[k] = (mins[k] + maxs[k]) * 0.5f;
		for (int k = 0; k < 2; k++) { centre.st[k] = (smin[k] + smax[k]) * 0.5f; centre.lm[k] = (lmin[k] + lmax[k]) * 0.5f; }
		size_t n = f.verts.size();
		for (size_t i = 0; i < n && i < 10; i++) {
			TessTri t;
			t.texture = f.texture; t.alpha = f.alpha; t.surfType = f.surfType;
			const TessVertex* v[3] = {&f.verts[i], &centre, &f.verts[(i + 1) % n]};
			for (int c = 0; c < 3; c++) {
				memcpy(t.pos[c], v[c]->pos, 12);
				memcpy(t.st[c], v[c]->st, 8);
				if (f.lit) lightmapColor(f.page, v[c]->lm, t.rgb[c]); else t.rgb[c][0] = t.rgb[c][1] = t.rgb[c][2] = 0.5f;
			}
			cut.cut(t);
		}
	};
	if (q.entity > 0 && q.entity < e.game->num_edicts) {
		const edict_t* ent = e.edict(q.entity);
		const std::string& name = e.configstrings[CS_MODELS + ent->s.modelindex];
		SinModel* m = name.size() > 1 && name[0] != '*' ? models.get(ent->s.modelindex) : nullptr;
		if (m && !m->animations.empty()) {
			// A model (ref_gl 0x12015dc0): every triangle of its current pose, turned and
			// scaled with the entity, relative to its origin; all lit by the light at its
			// feet; each group's skin, translucence (33: 0.66, 66: 0.33) and surface type.
			Lerped l = lerped(e, q.entity);
			memcpy(origin, l.origin, 12);
			if (ent->s.alpha > 0 && ent->s.alpha < 1) alpha = ent->s.alpha;
			int anim = std::clamp(ent->s.anim, 0, int(m->animations.size()) - 1);
			const auto& frames = m->animations[size_t(anim)].frames;
			if (frames.empty()) return;
			const auto& positions = frames[size_t(std::clamp(ent->s.frame, 0, int(frames.size()) - 1))].positions;
			float mat[16], zero[3] = {0, 0, 0};
			entityMatrix(zero, l.angles, ent->s.scale > 0 ? ent->s.scale : 1, mat);
			float light[3], feet[3] = {l.origin[0], l.origin[1], l.origin[2] + 16};   // ref_gl 0x12015e8b: z - (-16), 16 above
			lightPoint(feet, light);
			if (q.origin[0] || q.origin[1] || q.origin[2]) {
				cut.near = true;
				for (int k = 0; k < 3; k++) cut.point[k] = q.origin[k] - l.origin[k];
			}
			for (const auto& g : m->groups) {
				if (g.flags & MDL_GROUP_NODRAW) continue;
				int skin = ent->s.skinnum + (g.flags & 3);
				if (skin < 0 || skin >= int(m->skins.size())) skin = 0;
				GLuint tex = m->skins.empty() ? white_ : skinTexture(FileSystem::normalize(m->path + "/" + m->skins[size_t(skin)].second));
				float galpha = (g.flags & MDL_GROUP_TRANSLUCENT_33) ? 0.66f : (g.flags & MDL_GROUP_TRANSLUCENT_66) ? 0.33f : 1.f;
				for (size_t t = 0; t < g.triangles.size(); t++) {
					TessTri tri;
					tri.texture = tex; tri.alpha = galpha; tri.surfType = (g.flags >> 8) & 15;
					for (int c = 0; c < 3; c++) {
						const Vec3& p = positions[size_t(std::clamp(g.triangles[t][c], 0, int(positions.size()) - 1))];
						for (int k = 0; k < 3; k++) tri.pos[c][k] = mat[k] * p.x + mat[4 + k] * p.y + mat[8 + k] * p.z;
						const auto& uv = m->uvs[std::min<size_t>(size_t(g.triangleUVs[t][c]), m->uvs.size() - 1)];
						tri.st[c][0] = uv[0]; tri.st[c][1] = uv[1];
						memcpy(tri.rgb[c], light, 12);
					}
					if (!cut.cut(tri)) return;
				}
			}
			return;
		}
		// A brush entity: every surface of its model, in its own space.
		if (name.size() < 2 || name[0] != '*') return;
		int index = atoi(name.c_str() + 1);
		Lerped l = lerped(e, q.entity);
		memcpy(origin, l.origin, 12);
		memcpy(angles, l.angles, 12);
		if (ent->s.alpha > 0 && ent->s.alpha < 1) alpha = ent->s.alpha;
		for (const TessFace& f : tessFaces_)
			if (f.model == index && !(f.flags & SURF_NODRAW)) fan(f);
		return;
	}
	// A chip of the world (bullet hits): the first texinfo of the surface's group
	// (ref_gl compares the trace surface's name with each texinfo's).
	if (q.surface.empty()) return;
	int info = -1;
	for (size_t i = 0; i < tessInfos_.size() && info < 0; i++)
		if (tessInfos_[i].name == q.surface) info = int(i);
	if (info < 0) return;
	const TessInfo& ti = tessInfos_[size_t(info)];
	if (!ti.texture) return;
	if (q.origin[0] == 0 && q.origin[1] == 0 && q.origin[2] == 0) {   // no point: the first surface using it, whole
		for (const TessFace& f : tessFaces_) if (f.texinfo == info) { fan(f); break; }
		return;
	}
	// A square maxSize across, facing dir, centred on the point, lit by the light there; two triangles.
	float light[3];
	lightPoint(q.origin, light);
	float a1[3], a2[3];
	perpendicular(q.dir, a1);
	a2[0] = a1[1] * q.dir[2] - a1[2] * q.dir[1];
	a2[1] = a1[2] * q.dir[0] - a1[0] * q.dir[2];
	a2[2] = a1[0] * q.dir[1] - a1[1] * q.dir[0];
	float half = float(q.maxSize / 2), corner[4][3], cst[4][2];
	for (int k = 0; k < 3; k++) {
		float A = a1[k] * half, B = a2[k] * half;
		corner[0][k] = q.origin[k] - A - B;
		corner[1][k] = q.origin[k] - A + B;
		corner[2][k] = q.origin[k] + A - B;
		corner[3][k] = q.origin[k] + A + B;
	}
	for (int c = 0; c < 4; c++) {
		cst[c][0] = (corner[c][0] * ti.vecs[0][0] + corner[c][1] * ti.vecs[0][1] + corner[c][2] * ti.vecs[0][2] + ti.vecs[0][3]) / float(ti.width);
		cst[c][1] = (corner[c][0] * ti.vecs[1][0] + corner[c][1] * ti.vecs[1][1] + corner[c][2] * ti.vecs[1][2] + ti.vecs[1][3]) / float(ti.height);
	}
	static const int order[2][3] = {{0, 1, 2}, {1, 3, 2}};
	for (auto& o : order) {
		TessTri t;
		t.texture = ti.texture; t.alpha = ti.alpha; t.surfType = ti.surfType;
		for (int c = 0; c < 3; c++) { memcpy(t.pos[c], corner[o[c]], 12); memcpy(t.st[c], cst[o[c]], 8); memcpy(t.rgb[c], light, 12); }
		cut.cut(t);
	}
}

// Pieces as ref_gl drew them (0x12016310, 0x120163e0): each vertex's light
// times the texture, at the piece's alpha. Its lightmaps and the pieces' light
// are on the same scale, so pieces are as bright as the surface they came from
// (here: the world's doubled lightmap). Solid pieces write depth; see-through
// ones (alpha < 1) blend without writing it, drawn after.
void Renderer::drawDebris(const View& view) {
	if (!view.debris || view.debris->empty()) return;
	glUseProgram(particleProgram_);
	glUniformMatrix4fv(particleMvp_, 1, GL_FALSE, viewProj_);
	glActiveTexture(GL_TEXTURE0);
	glBindVertexArray(particleVao_);
	glBindBuffer(GL_ARRAY_BUFFER, particleVbo_);
	glEnable(GL_BLEND);
	glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	for (int pass = 0; pass < 2; pass++) {
		bool seeThrough = pass == 1;
		glDepthMask(seeThrough ? GL_FALSE : GL_TRUE);
		std::map<GLuint, std::vector<float>> byTexture;
		for (const DebrisDraw& d : *view.debris) {
			if ((d.alpha < 1) != seeThrough) continue;
			auto& out = byTexture[d.texture];
			for (int v = 0; v < d.count * 3; v++)
				out.insert(out.end(), {d.pos[v][0], d.pos[v][1], d.pos[v][2], d.st[v][0], d.st[v][1],
				                       std::min(1.f, d.rgb[v][0] * 2), std::min(1.f, d.rgb[v][1] * 2), std::min(1.f, d.rgb[v][2] * 2), d.alpha});
		}
		for (auto& [tex, verts] : byTexture) {
			glBindTexture(GL_TEXTURE_2D, tex);
			glBufferData(GL_ARRAY_BUFFER, verts.size() * sizeof(float), verts.data(), GL_DYNAMIC_DRAW);
			glDrawArrays(GL_TRIANGLES, 0, GLsizei(verts.size() / 9));
		}
	}
	glDepthMask(GL_TRUE);
	glDisable(GL_BLEND);
}

// sin.exe CL_RunLightStyles (0x40a9d0): ten times a second each style steps
// to its next frame (looping; a new string starts again at its first), its
// bytes times 2/255 the light's colour; a style never set is full white (1).
bool Renderer::updateLightStyles(const Engine& e) {
	int tick = int(std::floor(e.time * 10));
	bool any = false;
	for (int i = 0; i < 256; i++) {
		StyleState& st = lightStyles_[i];
		const std::string& text = e.configstrings[CS_LIGHTS + i];
		if (text != st.text) {
			st.text = text;
			st.frames = text.empty() ? std::vector<std::array<uint8_t, 4>>() : parseLightStyle(e, text);
			st.startTick = tick;
		}
		float rgb[3] = {1, 1, 1};
		if (!st.frames.empty()) {
			const auto& f = st.frames[size_t(std::max(0, tick - st.startTick)) % st.frames.size()];
			for (int c = 0; c < 3; c++) rgb[c] = f[size_t(c)] * (2.f / 255.f);
		}
		lightStyleChanged_[i] = rgb[0] != st.rgb[0] || rgb[1] != st.rgb[1] || rgb[2] != st.rgb[2];
		if (lightStyleChanged_[i]) { memcpy(st.rgb, rgb, sizeof rgb); any = true; }
	}
	return any;
}

// A face's lightmap from its styles' current values (with a one-texel border
// copied from the edge for filtering), scaled down where it would pass 255.
void Renderer::composeLightmap(const LitFace& f) {
	size_t layer = size_t(f.w) * f.h * 3;
	if (f.data + layer * f.count > lightData_.size() || f.page >= int(lightmapCpu_.size())) return;
	std::vector<uint8_t>& page = lightmapCpu_[size_t(f.page)];
	for (int y = -1; y <= f.h; y++)
		for (int x = -1; x <= f.w; x++) {
			int sx = std::clamp(x, 0, f.w - 1), sy = std::clamp(y, 0, f.h - 1);
			float rgb[3] = {0, 0, 0};
			for (int s = 0; s < f.count; s++) {
				const float* scale = lightStyles_[f.style[s]].rgb;
				const uint8_t* src = &lightData_[f.data + s * layer + (size_t(sy) * f.w + sx) * 3];
				for (int c = 0; c < 3; c++) rgb[c] += src[c] * scale[c];
			}
			float peak = std::max({rgb[0], rgb[1], rgb[2], 255.f});
			uint8_t* d = &page[(size_t(f.y + y) * Atlas::size + (f.x + x)) * 4];
			for (int c = 0; c < 3; c++) d[c] = uint8_t(rgb[c] * 255.f / peak);
		}
}

void Renderer::updateSurfaces(const Engine& e) {
	double now = clock_();
	float dt = lastSurfaceUpdate_ > 0 ? float(std::min(now - lastSurfaceUpdate_, 0.25)) : 0.f;
	lastSurfaceUpdate_ = now;
	// The game's named surface groups (SurfaceModifier: trans_mag, trans_angle, translucence, ...).
	std::map<std::string, const surface_state_t*> live;
	if (e.game && e.game->surfaces)
		for (int i = 1; i <= e.game->num_surfaces; i++) {
			auto* ns = (const netsurface_t*)((const char*)e.game->surfaces + size_t(e.game->surface_size) * i);
			if (ns->inuse && ns->s.name) live[ns->s.name] = &ns->s;
		}
	for (auto& sub : submodels_)
		for (Batch& b : sub.batches) {
			float speed[2] = {b.scroll[0], b.scroll[1]};
			b.liveTranslucent = b.translucent;
			b.liveAlpha = b.alpha;
			if (!b.group.empty()) {
				auto it = live.find(b.group);
				if (it != live.end()) {
					const surface_state_t& s = *it->second;
					float ang = s.trans_angle * float(M_PI) / 180;
					speed[0] = s.trans_state ? s.trans_mag * std::cos(ang) / b.texW : 0;
					speed[1] = s.trans_state ? s.trans_mag * std::sin(ang) / b.texH : 0;
					if (s.translucence > 0) { b.liveTranslucent = true; b.liveAlpha = 1 - std::min(s.translucence, 0.95f); }
				}
			}
			for (int k = 0; k < 2; k++) b.offset[k] = std::fmod(b.offset[k] + speed[k] * dt, 1.f);
		}
}

void Renderer::drawBeams(const Engine& e, const View& view) {
	for (int i = 1; i < e.game->num_edicts; i++) {
		const edict_t* ent = e.edict(i);
		if (!ent->inuse || !ent->s.modelindex || (ent->svflags & SVF_NOCLIENT) || (ent->s.renderfx & RF_DONTDRAW)) continue;
		bool model = ent->s.effects & EF_BEAMEFFECT;
		if (!model && !(ent->s.renderfx & RF_BEAM)) continue;
		float alpha = ent->s.alpha > 0 ? ent->s.alpha : 1;
		if (!model) {   // Quake II line: s.frame is the diameter
			float color[3] = {ent->s.color_r, ent->s.color_g, ent->s.color_b};
			BeamDraw d;
			for (int k = 0; k < 3; k++) { d.start[k] = ent->s.origin[k]; d.end[k] = ent->s.old_origin[k]; }
			d.scale = ent->s.frame > 0 ? float(ent->s.frame) : 4;
			d.alpha = alpha;
			drawBeam(e, view, d, color);
			continue;
		}
		BeamDraw d;
		for (int k = 0; k < 3; k++) { d.start[k] = ent->s.origin[k]; d.end[k] = ent->s.old_origin[k]; }
		d.def = e.configstrings[CS_MODELS + ent->s.modelindex];
		d.scale = ent->s.scale > 0 ? ent->s.scale : 1;
		d.alpha = alpha;
		int flags = ent->s.skinnum;
		d.lightning = flags & BEAM_LIGHTNING_EFFECT;
		d.animate = flags & BEAM_AUTO_ANIMATE;
		d.fast = flags & BEAM_ANIMATE_FAST;
		d.randomAlpha = flags & BEAM_RANDOM_ALPHA;
		d.minOffset = float(ent->s.radius);
		d.maxOffset = float(ent->s.frame);
		d.seed = unsigned(i) * 2654435761u;
		drawBeam(e, view, d);
	}
	if (view.beams) for (const BeamDraw& d : *view.beams) drawBeam(e, view, d);
}

void Renderer::drawBeam(const Engine& e, const View& view, const BeamDraw& bd, const float* lineColor) {
	const float* a = bd.start;
	const float* b = bd.end;
	vec3_t dir;
	VectorSubtract(b, a, dir);
	float length = VectorLength(dir);
	if (length < 1) return;
	VectorScale(dir, 1 / length, dir);
	float alpha = bd.alpha;
	float color[3] = {1, 1, 1};
	float width;
	GLuint tex = white_;
	int segments = 1;
	float jitterMin = 0, jitterMax = 0;
	unsigned seed = bd.seed;
	if (!lineColor) {
		// The .def names the texture: "path <dir>" and its first .tga.
		const std::string& def = bd.def;
		auto found = beamTextures_.find(def);
		if (found == beamTextures_.end()) {
			std::string path, texName;
			Bytes data;
			if (engine.fs.read(FileSystem::normalize(def.find('/') == std::string::npos ? "models/" + def : def), data)) {
				std::istringstream in(std::string(data.begin(), data.end()));
				std::string word;
				while (in >> word) {
					if (word == "path") in >> path;
					else if (texName.empty() && word.size() > 4 && word.compare(word.size() - 4, 4, ".tga") == 0) texName = word;
				}
			}
			BeamTexture bt;
			if (!texName.empty()) {
				bt.path = FileSystem::normalize(path + "/" + texName);
				// Soft edges (the texture fades out across the beam) make a ribbon;
				// an opaque one (lightning) is a thin bolt, as its model was.
				Bytes img;
				if (engine.fs.read(bt.path, img)) {
					Image im = decodeTGA(img);
					if (im.valid()) bt.soft = im.rgba[3] < 128 || im.rgba[size_t(im.width - 1) * 4 + 3] < 128;
				}
			}
			found = beamTextures_.emplace(def, bt).first;
		}
		if (!found->second.path.empty()) tex = skinTexture(found->second.path);
		width = (found->second.soft ? 16.f : 3.f) * bd.scale;
		segments = std::max(1, int(length / 64));
		// Gentle bends, as in the original (its offsets read as the full swing).
		if (bd.lightning) { jitterMin = bd.minOffset * 0.5f; jitterMax = bd.maxOffset * 0.5f; }
		// Lightning re-forms ten times a second (faster when asked).
		if (bd.lightning || bd.animate) seed += unsigned(e.time * (bd.fast ? 20 : 10)) * 40503u;
		if (bd.randomAlpha) alpha *= 0.5f + 0.5f * float((seed >> 8) % 1000) / 1000.f;
	} else {
		width = bd.scale;
		color[0] = lineColor[0]; color[1] = lineColor[1]; color[2] = lineColor[2];
	}
	// Joints along the beam, pushed sideways for lightning; the ends stay put.
	std::vector<std::array<float, 3>> joints;
	vec3_t side1, side2;
	PerpendicularVector(side1, dir);
	CrossProduct(dir, side1, side2);
	auto rnd = [&]() { seed = seed * 1664525u + 1013904223u; return float((seed >> 8) & 0xffff) / 65535.f; };
	for (int s = 0; s <= segments; s++) {
		std::array<float, 3> p;
		for (int k = 0; k < 3; k++) p[k] = a[k] + dir[k] * length * s / segments;
		if (s > 0 && s < segments && jitterMax > 0) {
			float r = jitterMin + (jitterMax - jitterMin) * rnd(), ang = rnd() * 2 * float(M_PI);
			for (int k = 0; k < 3; k++) p[k] += (side1[k] * std::cos(ang) + side2[k] * std::sin(ang)) * r;
		}
		joints.push_back(p);
	}
	// A ribbon facing the camera.
	particleScratch_.clear();
	for (size_t s = 0; s + 1 < joints.size(); s++) {
		const auto& p0 = joints[s];
		const auto& p1 = joints[s + 1];
		vec3_t seg = {p1[0] - p0[0], p1[1] - p0[1], p1[2] - p0[2]}, toEye, across;
		for (int k = 0; k < 3; k++) toEye[k] = view.origin[k] - (p0[k] + p1[k]) * 0.5f;
		CrossProduct(seg, toEye, across);
		float l = VectorLength(across);
		if (l < 1e-4f) continue;
		VectorScale(across, width * 0.5f / l, across);
		float corner[4][3];
		for (int k = 0; k < 3; k++) {
			corner[0][k] = p0[k] - across[k]; corner[1][k] = p0[k] + across[k];
			corner[2][k] = p1[k] - across[k]; corner[3][k] = p1[k] + across[k];
		}
		static const float uv[4][2] = {{0, 0}, {1, 0}, {0, 1}, {1, 1}};   // u across the beam, v along it
		for (int idx : {0, 1, 2, 1, 3, 2})
			particleScratch_.insert(particleScratch_.end(), {corner[idx][0], corner[idx][1], corner[idx][2], uv[idx][0], uv[idx][1],
			                                                color[0], color[1], color[2], alpha});
	}
	if (particleScratch_.empty()) return;
	glUseProgram(particleProgram_);
	glUniformMatrix4fv(particleMvp_, 1, GL_FALSE, viewProj_);
	glActiveTexture(GL_TEXTURE0);
	glBindVertexArray(particleVao_);
	glBindBuffer(GL_ARRAY_BUFFER, particleVbo_);
	glEnable(GL_BLEND);
	glDepthMask(GL_FALSE);
	glBlendFunc(GL_SRC_ALPHA, GL_ONE);   // beams glow
	glBindTexture(GL_TEXTURE_2D, tex);
	glBufferData(GL_ARRAY_BUFFER, particleScratch_.size() * sizeof(float), particleScratch_.data(), GL_DYNAMIC_DRAW);
	glDrawArrays(GL_TRIANGLES, 0, GLsizei(particleScratch_.size() / 9));
	glDepthMask(GL_TRUE);
	glDisable(GL_BLEND);
}

void Renderer::updateConsoles(const Engine& e) {
	if (consoleScreens_.empty() || !e.game) return;
	GLint viewport[4];
	glGetIntegerv(GL_VIEWPORT, viewport);
	bool bound = false;
	for (ConsoleScreen& sc : consoleScreens_) {
		const netconsole_t* con = nullptr;
		int number = 0;
		for (int i = 1; i <= e.game->num_consoles; i++) {
			auto* c = (const netconsole_t*)((const char*)e.game->consoles + size_t(e.game->console_size) * i);
			if (c->inuse && sc.name == c->s.console_name) { con = c; number = i; break; }
		}
		if (!con) continue;
		// Text buffer: the circular buffer between start and end, or the terminal
		// client's copy, plus its menu and typed line.
		Terminal::Screen extra;
		if (terminal_) extra = terminal_->screen(e, sc.name, terminalTime_);
		else if (e.game->conbuffers) {
			auto* buf = (const netconbuffer_t*)((const char*)e.game->conbuffers + size_t(e.game->conbuffer_size) * number);
			for (int i = buf->s.start; i != buf->s.end && extra.text.size() < MAX_BUFFER_LENGTH; i = (i + 1) % MAX_BUFFER_LENGTH)
				extra.text += buf->s.buffer[i];
		}
		const std::string& text = extra.text;
		std::string content = std::string(con->s.layout) + '\x01' + text + '\x01' + std::to_string(con->s.fraction);
		for (auto& l : extra.menu) content += '\x02' + l;
		int blink = (int(terminalTime_ * 1000) >> 8) & 1;   // sin.exe: cursor glyph 10/11, swapping every 256 ms
		if (extra.input) content += '\x03' + extra.line + char(10 + blink);
		if (content == sc.content && sc.tex) continue;
		sc.content = content;
		float vw = con->s.virtual_width > 0 ? con->s.virtual_width : 640, vh = con->s.virtual_height > 0 ? con->s.virtual_height : 480;
		int w = vw > vh * 2 ? 1024 : 512, h = std::max(64, int(w * vh / vw));
		if (!sc.fbo || sc.w != w || sc.h != h) {
			if (sc.fbo) { glDeleteFramebuffers(1, &sc.fbo); glDeleteTextures(1, &sc.tex); }
			glGenTextures(1, &sc.tex);
			glBindTexture(GL_TEXTURE_2D, sc.tex);
			glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
			glGenFramebuffers(1, &sc.fbo);
			glBindFramebuffer(GL_FRAMEBUFFER, sc.fbo);
			glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, sc.tex, 0);
			sc.w = w; sc.h = h;
		}
		glBindFramebuffer(GL_FRAMEBUFFER, sc.fbo);
		bound = true;
		glViewport(0, 0, w, h);
		glClearColor(0, 0, 0, 1);   // console faces are black (GENERIC/misc/black, dredd/black)
		glClear(GL_COLOR_BUFFER_BIT);
		View screen;
		screen.width = w; screen.height = h;
		float scale = w / vw;
		ScreenText::Area a{w / 2.f, h / 2.f, 0, 0, float(w), float(h), 0, 0, float(w), float(h)};
		// Text is sized to the console's character grid (cols x rows), like its text buffer.
		float cellW = float(w) / std::max(8, con->s.cols), cellH = float(h) / std::max(1, con->s.rows);
		ScreenText::drawLayout(*this, e, screen, con->s.layout, a, scale, 1, -1, std::min(cellW, cellH));
		for (auto& l : extra.menu) ScreenText::drawLayout(*this, e, screen, l, a, scale, 1, -1, std::min(cellW, cellH));
		// Scrolling text, as sin.exe draws it: white, wrapped at the console's
		// columns, the newest line just above the bottom row, which is kept for the
		// typed line (no prompt; the cursor is font glyph 10/11), up to the lower
		// `fraction` of the screen.
		if (!text.empty() || extra.input) {
			int cols = std::max(8, con->s.cols), rows = std::max(1, con->s.rows);
			std::vector<std::string> lines(1);
			for (char c : text) {
				if (c == '\n') lines.emplace_back();
				else if (int(lines.back().size()) >= cols) lines.emplace_back(1, c);
				else if (c >= 32) lines.back() += c;
			}
			if (lines.back().empty()) lines.pop_back();
			std::string in;
			if (extra.input) {
				in = extra.line + char(10 + blink);
				if (int(in.size()) > cols) in = in.substr(in.size() - size_t(cols));
			}
			lines.push_back(in);   // the bottom row: typed line, or empty
			float glyph = std::min(float(w) / cols, float(h) / rows);
			float fraction = con->s.fraction > 0 && con->s.fraction <= 1 ? con->s.fraction : 1;
			int visible = std::max(1, int(h * fraction / glyph));
			float white[4] = {1, 1, 1, 1};
			int firstLine = std::max(0, int(lines.size()) - visible);
			float y = h - glyph * float(int(lines.size()) - firstLine);   // newest line at the bottom
			for (int i = firstLine; i < int(lines.size()); i++, y += glyph)
				Menu::text(*this, screen, lines[size_t(i)], 0, y, glyph, white);
		}
	}
	if (bound) {
		glBindFramebuffer(GL_FRAMEBUFFER, 0);
		glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
	}
}

} // namespace sinclient
