// Client effects from the game's temp-entity messages (svc_temp_entity in
// engine.messages): bullet impacts, blood, sparks and explosions.
// TE_PARTICLES / TE_RANDOM_PARTICLES follow sin.exe's CL_ParseTEnt: particle
// colours are SiN "light styles" (CS_LIGHTS configstrings, set by global0.scr:
// letters per channel or a colour-ramp image) played at 10 frames a second.
// Bullet impacts follow its ricochet (gunsmoke and debris styles), explosions
// its fireball, sprites, light and particles (explosion()), fist strikes its
// 10 particles.
#pragma once
#include "../engine.h"
#include "renderer.h"
#include "framecmds.h"
#include "../models.h"
#include <array>
#include <map>
#include <memory>
#include <random>
#include <vector>

namespace sinclient {

// A light style string (CS_LIGHTS) as sin.exe parses it: one RGBA byte set per
// frame (0..255 = brightness 0..2; letters 'a'..'z' in steps of 10.2, after an
// optional 'L'; R/G/B/A channel groups or a colour-ramp .tga). Particles and
// the world's lightmaps both use it.
std::vector<std::array<uint8_t, 4>> parseLightStyle(const sinengine::Engine& e, const std::string& text, bool* hasAlpha = nullptr);

class Effects {
public:
	// Reads this frame's messages (call before engine.messages is cleared).
	void parse(const sinengine::Engine& engine);
	// Client-side bullets from .def frame commands ("shootbullets"): the
	// original client traced these itself to draw impacts; the server only
	// sends ricochets and blood. `view` is the first-person camera.
	void frameCommands(const sinengine::Engine& engine, const std::vector<FrameCommand>& events, const View& view);
	// Advances particles, sprites and lights by dt seconds and rebuilds the
	// lists the renderer draws (adds lights for RF_DLIGHT entities).
	void update(const sinengine::Engine& engine, float dt);
	// Testing (SIN_TEST_PARTICLES): a TE_PARTICLES burst of light style `number`.
	void testBurst(const sinengine::Engine& engine, const float org[3], const float dir[3], int number, int count, int flags);
	const std::vector<Particle3D>& particles() const { return visible_; }
	const std::vector<SpriteDraw>& sprites() const { return spriteDraws_; }
	const std::vector<DynamicLight>& lights() const { return lightDraws_; }
	const std::vector<ModelDraw>& models() const { return modelDraws_; }
	const std::vector<BeamDraw>& beams() const { return beamDraws_; }
	// Sounds effects asked for this frame (shell casings bouncing); main plays them.
	struct SoundRequest { std::string name; float origin[3]; float volume = 1; };
	// Things breaking (TE_TESSELATE, bullet chips): the renderer cuts the pieces
	// (Renderer::tesselate), spawnDebris throws them as sin.exe did.
	std::vector<TessRequest>& tessRequests() { return tessRequests_; }
	void spawnDebris(const sinengine::Engine& engine, const TessRequest& q, const std::vector<TessTri>& tris,
	                 const float origin[3], const float angles[3], float alpha);
	const std::vector<DebrisDraw>& debris() const { return debrisDraws_; }
	// The original menu's Advanced Video switches: Particles, Dynamic Lights, Tessellation.
	bool particlesOn = true, lightsOn = true, tessellationOn = true;
	std::vector<SoundRequest>& soundRequests() { return soundRequests_; }

private:
	// A light style as particle colours (sin.exe CL_SetLightstyle): up to 64
	// RGBA frames, 10 a second.
	struct Style { std::vector<std::array<uint8_t, 4>> frames; bool hasAlpha = false; };
	const Style* style(const sinengine::Engine& e, int number);
	std::map<std::string, Style> styles_;
	struct Particle {
		const Style* style = nullptr;   // set: sin.exe particle (colour from the style, pos = org + vel t + accel t^2)
		int frame = -1;                 // PARTICLE_RANDOM: the fixed frame (fades over 3 s)
		float accelZ = -40;             // .def spawnparticle "gravity" replaces it
		float org[3];
		float pos[3], vel[3];
		float size, life, age = 0;
		float color[4];
		float gravity;       // fraction of world gravity (800 units/s^2)
		float drag;          // velocity lost per second (0..1)
		bool additive;
	};
	struct Spray {          // how a burst of particles moves and looks
		float color[4];
		float speed[2];      // min, max
		float size[2];
		float life[2];
		float gravity, drag, spread;  // spread: 0 = along dir, 1 = hemisphere, 2 = any direction
		bool additive;
	};
	void spray(const float org[3], const float dir[3], int count, const Spray& s);
	void burst(const Style* st, const float org[3], const float dir[3], int count, int flags);   // sin.exe CL_Particles
	// A bullet hitting something (sin.exe 0x41c9b0): the trace's point, plane,
	// surface and what it hit (world chips need the surface's texture).
	void impact(const sinengine::Engine& e, const trace_t& tr, int ricochet = 0);
	float rand(float a, float b) { return std::uniform_real_distribution<float>(a, b)(rng_); }

	// Movement for spawned sprites and models (.def "physics", "touchdie", "bounce").
	struct Motion {
		float vel[3] = {0, 0, 0};
		bool moving = false, gravity = false, touchDie = false, bounce = false, resting = false;
		std::string bounceSound;   // played on the first bounce
		bool bounced = false;
		int bounceSounds = 0;   // clinks so far (each bounce hard enough, a few at most)
	};
	// Moves `pos` one step; false if the thing hit something and should vanish.
	bool move(const sinengine::Engine& e, Motion& m, float pos[3], float dt);
	// Where an entity (or one of its bones) is, for spawn/bonespawn.
	bool emitter(const sinengine::Engine& e, int entity, const std::string& bone, const View& view, float pos[3], float axes[3][3]);
	void spawnCommand(const sinengine::Engine& e, const FrameCommand& c, const View& view);
	const sinengine::SinModel* clientModel(const sinengine::Engine& e, const std::string& path);
	std::map<std::string, std::unique_ptr<sinengine::SinModel>> clientModels_;
	std::vector<ModelDraw> modelDraws_;
	std::vector<SoundRequest> soundRequests_;
	std::vector<TessRequest> tessRequests_;
	// Breaking pieces (sin.exe's tesselation pieces, 512 at most): moved in
	// steps of 0.1 s and drawn between steps. Times in ms of debrisClock_.
	struct Piece {
		GLuint texture = 0;
		int count = 1;                          // triangles: 1, or 4 for a thick one (a tetrahedron)
		float local[12][3], st[12][2], rgb[12][3];
		float origin[3], oldOrigin[3], vel[3], accel[3];
		float angles[3], oldAngles[3], avel[3], aaccel[3];
		float drawOrigin[3], drawAngles[3];
		int type = 1, state = 0, flags = 3, lightstyle = 125, surfType = 0;
		double last = 0, timer = 0, die = 0;
		float alpha = 1, fade = 0, drawAlpha = 1;
	};
	std::vector<Piece> pieces_;
	std::vector<DebrisDraw> debrisDraws_;
	double debrisClock_ = 0;
	unsigned restCount_ = 0;   // pieces come to rest so far: each lies a little higher
	float trailClock_ = 0;
	// Entity trails (sin.exe 0x40b7f0, Quake II's diminishing trail): EF_GIB blood,
	// EF_ROCKET smoke; per entity the last place and the trail count.
	struct EntityTrail { float last[3]; int count = 1024; int seen = 0; };
	std::map<int, EntityTrail> entityTrails_;
	int trailPass_ = 0;
	void entityTrails(const sinengine::Engine& e);
	void stepPiece(const sinengine::Engine& e, Piece& p);   // sin.exe 0x41a8e0 (falling pieces)
	void stepBurstPiece(Piece& p);                          // 0x41ace0 / 0x41af70 (expand-and-shrink, implode)
	void clink(const Piece& p);
	float crand() { return rand(-1, 1); }
	struct TempSprite {
		SpriteDraw draw;
		float life, age = 0;
		bool alphaFade = false, animate = false, animateOnce = false;
		float fps = 10, baseScale = 1;
		bool scaleAnim = false, bulletHole = false;
		int frames = 1;
		Motion motion;
		float growRate = 0;   // > 0: scale = growRate * age (TEMPMODEL_ANIMATE_SCALE)
		float sinFade = 0;    // > 0: sin.exe's frame-rate-bound fade, at 30 fps (see explosion())
	};
	struct TempModel {
		ModelDraw draw;
		float life, age = 0;
		bool alphaFade = false;
		bool animate = false, animateOnce = false;   // step through the animation's frames (TE_TEMPMODEL)
		float fps = 10;
		Motion motion;
		float growRate = 0, sinFade = 0;   // as TempSprite
	};
	std::vector<TempModel> tempModels_;
	struct TempBeam { BeamDraw draw; float life, age = 0; };
	std::vector<TempBeam> tempBeams_;
	std::vector<BeamDraw> beamDraws_;
	void particleCommand(const sinengine::Engine& e, const FrameCommand& c, const View& view);
	void beamCommand(const sinengine::Engine& e, const FrameCommand& c, const View& view);
	void explosion(const sinengine::Engine& e, const float org[3], float scale);
	struct TempLight { DynamicLight light; float life, age = 0; };
	void addSprite(const sinengine::Engine& e, TempSprite t);
	std::vector<TempSprite> tempSprites_;
	std::vector<TempLight> tempLights_;
	std::vector<SpriteDraw> spriteDraws_;
	std::vector<DynamicLight> lightDraws_;
	std::vector<Particle> particles_;
	std::vector<Particle3D> visible_;
	std::mt19937 rng_{1998};
	std::string map_;
};

} // namespace sinclient
