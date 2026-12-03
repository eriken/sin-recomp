// SiN client renderer (OpenGL 3.2 core). Draws the current map and every
// entity the game reports through entity_state_t: inline brush models and
// .def models with their current animation frame. Nothing here knows about
// particular maps or entity classes.
#pragma once
#include "../engine.h"
#include "../models.h"
#include "glapi.h"
#include "sprites.h"
#include "terminal.h"
#include <chrono>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace sinclient {

// A camera-facing particle in world space (see effects.h).
struct Particle3D {
	float pos[3];
	float size;          // world units; negative: Quake II's distance-scaled particle, times -size
	float color[4];      // rgba 0..1
	bool additive;
};

// A beam of a .def model's texture from start to end (func_beam's EF_BEAMEFFECT,
// .def "shootbeam"): a glowing ribbon, or a jagged bolt for lightning.
struct BeamDraw {
	float start[3], end[3];
	std::string def;             // the model whose texture is strung along
	float scale = 1, alpha = 1;
	bool lightning = false, animate = false, fast = false, randomAlpha = false;
	float minOffset = 0, maxOffset = 0;   // lightning: sideways swing of the joints
	unsigned seed = 0;
};

// A short-lived light (muzzle flashes, TE_DLIGHT, RF_DLIGHT entities).
struct DynamicLight {
	float pos[3];
	float radius;
	float color[3];
};

// A client sprite: at a world position with entity-style angles, or attached
// to an entity's bone (resolved by the renderer each frame, so a muzzle flash
// stays on the gun barrel). Effects (effects.h) produce these.
struct SpriteDraw {
	std::string sprite;                 // e.g. "sprites/gunblast.spr"
	int frame = 0;
	float origin[3] = {0, 0, 0}, angles[3] = {0, 0, 0};
	int entity = 0;                     // > 0: attached to this entity's bone
	std::string bone;
	float offset[3] = {0, 0, 0};        // in bone space (forward, left, up)
	float scale = 1, alpha = 1, roll = 0;
};

// A client-side model (shell casings and other .def models effects spawn).
struct ModelDraw {
	const sinengine::SinModel* model = nullptr;
	float origin[3] = {0, 0, 0}, angles[3] = {0, 0, 0};
	int anim = 0, frame = 0;
	float scale = 1, alpha = 1;
};

// The original's breaking pieces (sin.exe 0x419f30, ref_gl's tesselation):
// TE_TESSELATE and bullet chips. A request names what to cut and how the
// pieces fly; the renderer cuts the triangles (tesselate), effects move them.
struct TessRequest {
	int entity = 0;                  // 0: a chip of the world surface `surface` at `origin`
	int minSize = TESS_DEFAULT_MIN_SIZE, maxSize = TESS_DEFAULT_MAX_SIZE;
	float dir[3] = {0, 0, 0};
	float power = TESS_DEFAULT_POWER;
	float percent = TESS_DEFAULT_PERCENT * 255;   // 0..255 of the pieces kept
	int thickness = TESS_DEFAULT_MIN_SIZE;
	float origin[3] = {0, 0, 0};
	std::string surface;             // world chips: the texture hit
	int type = TESSELATE_FALL, lightstyle = TESS_DEFAULT_LIGHTSTYLE;
};
// One piece as cut (ref_gl's triangle entity): vertices with texture
// coordinates (0..1 of the texture) and light colour (lightmap 0..1).
struct TessTri {
	GLuint texture = 0;
	float alpha = 1;
	int surfType = 0;                // SURF_TYPE_* >> 27 (bounce sounds)
	float pos[3][3], st[3][2], rgb[3][3];
};
// A piece to draw this frame: world-space triangles.
struct DebrisDraw {
	GLuint texture = 0;
	float alpha = 1;
	int count = 0;                   // triangles (1, or 4 for a thick piece)
	float pos[12][3], st[12][2], rgb[12][3];
};

struct View {
	vec3_t origin;
	vec3_t angles;      // pitch yaw roll, degrees
	float fov = 90;
	// Fraction of the way from the previous 10 Hz game frame to the latest one.
	// Entities are drawn between those two states so motion and animation stay
	// smooth at any display rate (Quake II's cl.lerpfrac). 1 = latest state.
	float lerp = 1;
	// First-person weapon placement relative to the view (player_state gunoffset/gunangles).
	float gunOffset[3] = {0, 0, 0}, gunAngles[3] = {0, 0, 0};
	bool crosshair = false, crosshairOn = false, zoomed = false; // see crosshairState() in view.h
	int crosshairStyle = 1;      // pics/ch1..ch5 (the menu's Crosshair setting)
	int viewSize = 100;          // percent of the window the 3D view fills (40-100; the original's Screen Size, not offered)
	int hand = 0;                // the menu's Handedness: 0 right, 1 left (gun mirrored), 2 center (gun hidden)
	int renderWidth = 0;         // the menu's Video Mode: pixels across the 3D view is drawn at (0: the window's own)
	const std::vector<Particle3D>* particles = nullptr;           // client effects, drawn in the world
	const std::vector<SpriteDraw>* sprites = nullptr;
	const std::vector<ModelDraw>* models = nullptr;
	const std::vector<DynamicLight>* lights = nullptr;
	const std::vector<struct BeamDraw>* beams = nullptr;          // client beams (.def shootbeam)
	const std::vector<DebrisDraw>* debris = nullptr;              // breaking pieces and bullet chips
	int width = 1280, height = 720;
};

class Renderer {
public:
	// 2D overlay in window pixels (top-left origin). Tint multiplies the picture.
	void drawPic(const std::string& name, float x, float y, float w, float h, const View& view,
	             const float tint[4] = nullptr);
	void fillRect(float x, float y, float w, float h, const float rgba[4], const View& view);
	// Part of a picture: texture coordinates u0..u1, v0..v1 (font glyphs).
	void drawPicRegion(const std::string& name, float x, float y, float w, float h, float u0, float v0, float u1, float v1,
	                   const View& view, const float tint[4] = nullptr);
	bool picSize(const std::string& name, int& w, int& h);  // false if the picture is missing
	bool init(std::string& error);       // needs a current GL context
	void loadWorld(const sinengine::Engine& engine);
	void renderFrame(const sinengine::Engine& engine, const View& view);
	void drawScene(const sinengine::Engine& engine, const View& view);   // the 3D view, into the bound framebuffer
	// Cuts what a TE_TESSELATE (or a bullet chip) breaks into pieces, as the
	// original renderer did: the entity's origin, angles and alpha come back
	// with the pieces (in the entity's own space; world chips in world space).
	// Video settings (the original menu's): gamma on textures, and the world's
	// and models' texture filtering (GL_LINEAR_MIPMAP_NEAREST and the like).
	void setVideo(float gamma, GLenum worldMin, GLenum skinMin);
	void tesselate(const sinengine::Engine& e, const TessRequest& q, std::vector<TessTri>& out, float origin[3], float angles[3], float& alpha);
	// A texture made by the app (the launcher's fallback font before game data
	// exists); forget() drops it so the game's own file loads next time.
	void provideTexture(const std::string& name, const uint8_t* rgba, int w, int h);
	void forgetTexture(const std::string& name);
	// A movie frame (RGBA), letterboxed to 4:3 on black, over the whole window.
	void drawMovieFrame(const uint8_t* rgba, int w, int h, bool changed, const View& view);
	GLuint movieTexture_ = 0;
	// Console screens show menus, typed lines and echoes from the terminal client.
	void setTerminal(const Terminal* terminal, float now) { terminal_ = terminal; terminalTime_ = now; }
	std::string mapName() const { return loadedMap_; }

private:
	struct Vertex { float pos[3]; float uv[2]; float lm[2]; };
	struct Batch {
		GLuint texture; int lightmapPage; int first, count; bool translucent; float alpha;
		float scroll[2];             // uv per second from the map (SURF_TRANSLATE)
		std::string group;           // named surface group the game can change at run time ("" if none)
		int texW = 64, texH = 64;
		float offset[2] = {0, 0};    // accumulated scroll
		bool liveTranslucent = false; float liveAlpha = 1;   // this frame's, after the game's changes
	};
	void updateSurfaces(const sinengine::Engine& e);   // the game's surface states (scripts: scroll, translucence)
	std::vector<Vertex> worldCpu_;                      // a copy of the world vertex buffer (for shattering)
	// For tesselation: every drawn face (polygon, texture, light per vertex),
	// the map's texinfos by name, and the lightmap pages on the CPU.
	struct TessVertex { float pos[3], st[2], lm[2]; };
	struct TessFace {
		int model = 0, texinfo = 0;
		GLuint texture = 0; float alpha = 1; int surfType = 0, flags = 0;
		bool lit = false; int page = 0;
		float unlit[3] = {0, 0, 0};   // R_LightPoint's light for an unlit face: the texture's nonlit value (x its colour with flag 0x8000)
		float normal[3], dist;
		std::vector<TessVertex> verts;
	};
	struct TessInfo { std::string name; GLuint texture = 0; int width = 64, height = 64; float alpha = 1; int surfType = 0, flags = 0; float vecs[2][4]; };
	float gamma_ = 1;
	bool multisample_ = false;   // the window has multisampling: masked edges use alpha-to-coverage
	GLint worldCoverage_ = -1, modelCoverage_ = -1;
	void setCoverage(GLint location, bool on);
	bool mirrored_ = false;   // the left-handed gun's mirrored projection (face winding reversed)
	GLuint sceneFbo_ = 0, sceneColor_ = 0, sceneDepth_ = 0;   // Video Mode: the 3D view below window resolution
	int sceneW_ = 0, sceneH_ = 0;
	GLenum worldMin_ = GL_LINEAR_MIPMAP_NEAREST, skinMin_ = GL_LINEAR_MIPMAP_NEAREST;
	static GLint magFor(GLenum min);
	static float anisotropy();
	void applyFilters();
	std::vector<TessFace> tessFaces_;
	std::vector<TessInfo> tessInfos_;
	std::vector<std::vector<uint8_t>> lightmapCpu_;
	// Light styles on the world (sin.exe CL_RunLightStyles, 0x40a9d0): every lit
	// face keeps its per-style lightmaps, recombined when a style's value changes
	// (flickering lights, lights switched by scripts, the generator in csite).
	struct LitFace { int page, x, y, w, h, count; uint8_t style[4]; size_t data; };
	std::vector<LitFace> litFaces_;
	std::vector<uint8_t> lightData_;
	struct StyleState { std::string text; std::vector<std::array<uint8_t, 4>> frames; int startTick = 0; float rgb[3] = {1, 1, 1}; };
	StyleState lightStyles_[256];
	bool lightStyleChanged_[256] = {};
	bool updateLightStyles(const sinengine::Engine& e);   // true when a value changed
	void composeLightmap(const LitFace& f);
	void lightmapColor(int page, const float lm[2], float rgb[3]) const;
	void lightPoint(const float p[3], float rgb[3], bool doubled = false) const;      // ref_gl R_LightPoint: the light on the floor below
	void drawDebris(const View& view);
	double lastSurfaceUpdate_ = 0;
	struct SubModel { std::vector<Batch> batches; };
	struct Texture { GLuint id = 0; int width = 64, height = 64; int contents = 0; bool world = false; float nonlit = 0, color[3] = {1, 1, 1}; };
	struct ModelMesh {
		std::vector<GLuint> skins;
		std::vector<std::string> skinNames;
	};

	Texture& texture(const std::string& name, bool tga);
	GLuint skinTexture(const std::string& path);
	void drawBrushModel(int index, const float* matrix, float alpha);
	void drawAliasModel(const sinengine::Engine& engine, const edict_t* ent, const float* model, int modelIndex, bool gunModel = false, bool viewWeapon = false);
	void drawMesh(const sinengine::SinModel* m, const std::vector<sinengine::Vec3>& positions, int skin, float alpha, const float* model,
	              const std::vector<uint8_t>* normals, const float shade[3], const std::string* skinPath = nullptr);
	void modelShadeLight(const sinengine::Engine& e, int renderfx, int lightofs, const float* model, float shade[3]) const;
	// 2D overlay: draws an image at pixel position (x, y) top-left, size w x h.
	void drawCrosshair(const View& view);
	bool entityTransform(const sinengine::Engine& engine, int number, float* out, int depth = 0);

	// Entity state at the end of each game frame, for interpolation.
public:
	// Testing (SIN_TEST_POSE): draw this entity where its state says, without blending.
	void forgetLerp(int number) { if (number >= 0 && number < int(prev_.size())) prev_[number].valid = false; }
private:
	struct Snapshot { bool valid = false; float origin[3], angles[3]; int modelindex = 0, anim = 0, frame = 0; };
	// Where to draw an entity this display frame.
	struct Lerped {
		float origin[3], angles[3];
		bool frameLerp = false;     // blend old -> current animation frame
		int oldAnim = 0, oldFrame = 0;
		float frac = 1;             // weight of the current frame
	};
	void updateSnapshots(const sinengine::Engine& engine);
	Lerped lerped(const sinengine::Engine& engine, int number) const;
	std::vector<Snapshot> prev_, cur_;
	int snapFrame_ = -1;
	std::string snapMap_;
	float lerp_ = 1;

	GLuint worldProgram_ = 0, modelProgram_ = 0, picProgram_ = 0, picVao_ = 0, picVbo_ = 0;
	GLint picScreen_ = -1, picTint_ = -1;
	GLuint particleProgram_ = 0, particleVao_ = 0, particleVbo_ = 0;
	GLint particleMvp_ = -1;
	std::vector<float> particleScratch_;
	void drawParticles(const View& view);
	// Sprites: axes are forward, left, up (entity convention).
	struct QueuedSprite { const SpriteModel* model; int frame; float origin[3]; float axes[3][3]; float scale, alpha, roll; };
	void queueSprite(const SpriteModel* m, int frame, const float origin[3], const float axes[3][3], float scale, float alpha, float roll);
	void drawSprites(std::vector<QueuedSprite>& list, const View& view);
	bool boneWorld(const sinengine::Engine& e, int entity, const std::string& bone, const float* entityMatrix,
	               float pos[3], float axes[3][3]);
	void setLights(const View& view);
	// Sky: CS_SKY names a Quake II-style cube (env/<name>rt/bk/lf/ft/up/dn.tga).
	void drawSky(const sinengine::Engine& e, const View& view);
	// In-world consoles (terminals, ATMs): each "console" entity's brush model
	// has a SURF_CONSOLE face that shows its layout and text buffer, rendered
	// into an off-screen texture when the console's content changes.
	struct ConsoleScreen {
		int model = 0;
		std::string name;              // consolename, matched to globals.consoles
		int first = 0, count = 0;      // vertices in the world buffer
		GLuint fbo = 0, tex = 0;
		int w = 0, h = 0;
		std::string content;           // what was last rendered
	};
	std::vector<ConsoleScreen> consoleScreens_;
	GLuint neutralLight_ = 0;          // lightmap value that leaves screen colours as they are
	void updateConsoles(const sinengine::Engine& e);
	// Beams (func_beam): Quake II-style coloured lines (RF_BEAM) and model
	// beams (EF_BEAMEFFECT: the .def's texture strung along, jagged for lightning).
	void drawBeams(const sinengine::Engine& e, const View& view);
	// lineColor: a plain Quake II line (RF_BEAM) of width b.scale instead of a model beam.
	void drawBeam(const sinengine::Engine& e, const View& view, const BeamDraw& b, const float* lineColor = nullptr);
	struct BeamTexture { std::string path; bool soft = false; };   // soft: transparent edges (a ribbon), else a thin bolt
	std::map<std::string, BeamTexture> beamTextures_;   // by .def
	const Terminal* terminal_ = nullptr;
	static double clock_() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
	float terminalTime_ = 0;
	std::string skyName_;
	GLuint skyTextures_[6] = {0, 0, 0, 0, 0, 0};
	int skyFirst_ = 0, skyCount_ = 0;     // sky faces in the world vertex buffer (depth only)
	std::vector<QueuedSprite> spriteQueue_;
	GLint worldModel_ = -1, worldNumLights_ = -1, worldLights_ = -1, worldLightColors_ = -1;
	GLint modelModel_ = -1, modelNumLights_ = -1, modelLights_ = -1, modelLightColors_ = -1;
	void quad2D(GLuint texture, float x, float y, float w, float h, const View& view, const float tint[4],
	            float u0 = 0, float v0 = 0, float u1 = 1, float v1 = 1);
	GLint worldScroll_ = -1;
	GLint worldMvp_ = -1, worldAlpha_ = -1, modelMvp_ = -1, modelAlpha_ = -1, modelLight_ = -1;
	GLuint worldVao_ = 0, worldVbo_ = 0, modelVao_ = 0, modelVbo_ = 0;
	std::vector<GLuint> lightmapPages_;
	std::vector<SubModel> submodels_;
	std::map<std::string, Texture> textures_;
	std::map<std::string, GLuint> skins_;
	GLuint white_ = 0;
	std::string loadedMap_;
	float viewProj_[16];
	std::vector<float> modelScratch_;
	std::vector<sinengine::Vec3> blendScratch_;
};

} // namespace sinclient
