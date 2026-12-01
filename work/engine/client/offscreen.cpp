// Linux offscreen test host: runs a map through the engine and writes rendered
// frames as PPM images, using Mesa's surfaceless EGL (no window, no display).
//   sin_offscreen <assets> <game lib> <map> <seconds> [shot-every-seconds] [out-prefix]
// SIN_BOT=thug lets the headless bot play after the idle period.
#include "../engine.h"
#include "../bot.h"
#include "glapi.h"
#include "renderer.h"
#include "view.h"
#include <cstdio>
#include <cstdlib>
#include <dlfcn.h>
#include <string>
#include <vector>

typedef void* EGLDisplay; typedef void* EGLConfig; typedef void* EGLContext; typedef int EGLint;
static void* egl;
static void* eglProc(const char* name) {
	static auto getProc = (void* (*)(const char*))dlsym(egl, "eglGetProcAddress");
	return getProc(name);
}

static bool createContext() {
	egl = dlopen("libEGL.so.1", RTLD_NOW);
	if (!egl) return false;
	auto getPlatformDisplay = (EGLDisplay(*)(unsigned, void*, const EGLint*))eglProc("eglGetPlatformDisplayEXT");
	EGLDisplay d = getPlatformDisplay(0x31DD /* EGL_PLATFORM_SURFACELESS_MESA */, nullptr, nullptr);
	EGLint major, minor;
	if (!d || !((unsigned (*)(EGLDisplay, EGLint*, EGLint*))dlsym(egl, "eglInitialize"))(d, &major, &minor)) return false;
	EGLint attrs[] = {0x3040 /* RENDERABLE_TYPE */, 0x0008 /* OPENGL_BIT */, 0x3038};
	EGLConfig config; EGLint n = 0;
	((unsigned (*)(EGLDisplay, const EGLint*, EGLConfig*, EGLint, EGLint*))dlsym(egl, "eglChooseConfig"))(d, attrs, &config, 1, &n);
	((unsigned (*)(unsigned))dlsym(egl, "eglBindAPI"))(0x30A2 /* OPENGL_API */);
	EGLint ctxAttrs[] = {0x3098, 3, 0x30FB, 2, 0x30FD, 1, 0x3038}; // 3.2 core
	EGLContext ctx = ((EGLContext(*)(EGLDisplay, EGLConfig, EGLContext, const EGLint*))dlsym(egl, "eglCreateContext"))(d, n ? config : nullptr, nullptr, ctxAttrs);
	if (!ctx) return false;
	((unsigned (*)(EGLDisplay, void*, void*, EGLContext))dlsym(egl, "eglMakeCurrent"))(d, nullptr, nullptr, ctx);
	return glapiLoad(eglProc);
}

int main(int argc, char** argv) {
	if (argc < 5) { fprintf(stderr, "usage: %s <assets> <game lib> <map> <seconds> [shot-every] [prefix]\n", argv[0]); return 2; }
	float seconds = float(atof(argv[4])), every = argc > 5 ? float(atof(argv[5])) : seconds;
	std::string prefix = argc > 6 ? argv[6] : "shot";
	const int W = 960, H = 540;
	if (!createContext()) { fprintf(stderr, "no EGL context\n"); return 1; }
	printf("GL: %s\n", (const char*)glGetString(GL_RENDERER));
	using namespace sinengine;
	try {
		engine.fs.mount(argv[1]);
		engine.loadGame(argv[2]);
		engine.newGame(argv[3]);
	} catch (const std::exception& ex) { fprintf(stderr, "%s\n", ex.what()); return 1; }

	sinclient::Renderer renderer;
	std::string error;
	if (!renderer.init(error)) { fprintf(stderr, "renderer: %s\n", error.c_str()); return 1; }
	GLuint fbo, color, depth;
	glGenFramebuffers(1, &fbo); glBindFramebuffer(GL_FRAMEBUFFER, fbo);
	glGenRenderbuffers(1, &color); glBindRenderbuffer(GL_RENDERBUFFER, color);
	glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, W, H);
	glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, color);
	glGenRenderbuffers(1, &depth); glBindRenderbuffer(GL_RENDERBUFFER, depth);
	glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, W, H);
	glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, depth);

	const char* botTarget = getenv("SIN_BOT");
	float botAfter = getenv("SIN_BOT_AFTER") ? float(atof(getenv("SIN_BOT_AFTER"))) : 0;
	Bot bot;
	if (botTarget) bot.targetFilter = botTarget;
	usercmd_t cmd{};
	cmd.msec = 100;
	float nextShot = every;
	int shot = 0;
	std::vector<uint8_t> pixels(size_t(W) * H * 4);
	while (engine.time < seconds) {
		if (botTarget && engine.time >= botAfter) bot.think(cmd);
		engine.runFrame(cmd);
		if (engine.time + 1e-3f >= nextShot) {
			nextShot += every;
			sinclient::View v = sinclient::playerView(engine, W, H);
			const player_state_t* gps = engine.edict(1)->client ? &engine.edict(1)->client->ps : nullptr;
			for (int k = 0; k < 3 && gps; k++) { v.gunOffset[k] = gps->gunoffset[k]; v.gunAngles[k] = gps->gunangles[k]; }
			renderer.renderFrame(engine, v);
			glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
			char name[512];
			snprintf(name, sizeof name, "%s-%02d.ppm", prefix.c_str(), shot++);
			FILE* f = fopen(name, "wb");
			fprintf(f, "P6\n%d %d\n255\n", W, H);
			for (int y = H - 1; y >= 0; y--)
				for (int x = 0; x < W; x++) fwrite(&pixels[(size_t(y) * W + x) * 4], 1, 3, f);
			fclose(f);
			if (getenv("SIN_LIST_ATTACHED"))
				for (int i = 2; i < engine.game->num_edicts; i++) {
					const edict_t* x = engine.edict(i);
					if (x->inuse && x->s.parent == 1)
						printf("  attached to player: %d %s renderfx %x effects %x svflags %x\n", i,
						       engine.configstrings[CS_MODELS + x->s.modelindex].c_str(), x->s.renderfx, x->s.effects, x->svflags);
				}
			printf("%s: t=%.1f view %.0f %.0f %.0f angles %.0f %.0f fov %.0f\n", name, engine.time, v.origin[0], v.origin[1], v.origin[2], v.angles[0], v.angles[1], v.fov);
		}
	}
	return 0;
}
