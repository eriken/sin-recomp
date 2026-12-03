// SiN for macOS: SDL3 window + OpenGL renderer on top of the engine host and the
// original gameplay library.
//   sin [--assets <dir>] [--game <libsin_game.dylib>] [map]
//   sin --selftest [--game <libsin_game.dylib>]   (CI smoke test: libraries load, the
//                      game library or what builds it, movie codecs)
// Controls: WASD move, mouse look, Space jump, Ctrl crouch, Shift walk,
// left click fire, E use, 1-9 weapons, mouse wheel next/previous weapon, F5 quicksave,
// F9 quickload, F10 mute, Tab (or F1/M) mission computer, Esc menu (also frees the mouse).
#include "../engine.h"
#include "glapi.h"
#include "renderer.h"
#include "sound.h"
#include "effects.h"
#include "hud.h"
#include "framecmds.h"
#include "menu.h"
#include "options.h"
#include "screentext.h"
#include "terminal.h"
#include "movie.h"
#include "launcher.h"
#include "gamedata.h"
#include "gamebuild.h"
#include "images.h"
#include "gameoptions.h"
#include <mutex>
#include "view.h"
#include <SDL3/SDL.h>
#include <cmath>
#include <cstdio>
#include <deque>
#include <map>
#include <sstream>
#include <string>

using namespace sinengine;

#include <unistd.h>
#include <climits>
#include <cstdlib>
#include <sys/stat.h>
#include <dlfcn.h>
#include <spawn.h>
#include <signal.h>
#include <sys/wait.h>
extern char** environ;
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif

// Directory of the running executable (inside SiN.app this is Contents/MacOS/).
static std::string basePath() {
	char path[PATH_MAX], resolved[PATH_MAX];
	uint32_t size = sizeof path;
#ifdef __APPLE__
	if (_NSGetExecutablePath(path, &size) == 0 && realpath(path, resolved)) {
		std::string p = resolved;
		return p.substr(0, p.find_last_of('/') + 1);
	}
#endif
	const char* b = SDL_GetBasePath();
	return b ? b : "./";
}
static std::string parentDir(const std::string& dir) { // "/a/b/c/" -> "/a/b/"
	if (dir.size() <= 1) return dir;
	size_t slash = dir.find_last_of('/', dir.size() - 2);
	return slash == std::string::npos ? dir : dir.substr(0, slash + 1);
}
static bool isDir(const std::string& p) { struct stat st; return stat(p.c_str(), &st) == 0 && S_ISDIR(st.st_mode); }
static bool isFile(const std::string& p) { struct stat st; return stat(p.c_str(), &st) == 0 && S_ISREG(st.st_mode); }

// SiN's game code. Development builds have libsin_game.dylib next to the
// executable; the release app doesn't carry Ritual's code and builds it on the
// player's Mac (gamebuild.h) from Contents/Resources/gamebuild into
// ~/Games/SiN Recomp/game. SIN_TEST_NO_BUNDLED_GAME=1 makes a development build
// behave like the release app.
static std::string bundledGame() { return basePath() + "libsin_game.dylib"; }
static bool gameIsBundled() {
	const char* t = getenv("SIN_TEST_NO_BUNDLED_GAME");
	return !(t && *t == '1') && isFile(bundledGame());
}
static std::string gameBuildResources() {
	if (isDir(basePath() + "gamebuild")) return basePath() + "gamebuild";   // bare development binary
	return parentDir(basePath()) + "Resources/gamebuild";                    // .app/Contents/MacOS -> Contents/Resources
}

// Walks up from the executable (bare binary or inside SiN.app) to find the
// repository's work/assets/baseq2 with the user's game archives.
static std::string findAssets() {
	std::string dir = basePath();
	for (int i = 0; i < 8; i++) {
		if (isDir(dir + "work/assets/baseq2")) return dir + "work/assets/baseq2";
		if (isDir(dir + "assets/baseq2")) return dir + "assets/baseq2";
		dir = parentDir(dir);
	}
	return "work/assets/baseq2";
}

static sinclient::Options options;
// config.txt sits next to the save folder (~/Library/Application Support/SiN Recomp/).
static std::string configPath() {
	std::string dir = engine.saveDir;
	size_t slash = dir.find_last_of('/');
	return (slash == std::string::npos ? std::string(".") : dir.substr(0, slash)) + "/config.txt";
}

static float startAt[3] = {0, 0, 0}, startYaw = 0;
static bool startAtPending = false;

// The release pipeline's smoke test, no window or game data needed: starting at
// all proves every linked library resolves (dyld), then the game library must
// load with its GetGameAPI, and FFmpeg must decode SiN's movie codecs.
static int selftest(int argc, char** argv) {
	int failures = 0;
	auto check = [&](bool ok, const std::string& what) { printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str()); failures += !ok; };
	int v = SDL_GetVersion();
	check(v > 0, "SDL " + std::to_string(SDL_VERSIONNUM_MAJOR(v)) + "." + std::to_string(SDL_VERSIONNUM_MINOR(v)) + "." + std::to_string(SDL_VERSIONNUM_MICRO(v)));
	// The release app carries what builds the game code instead of the code itself;
	// --game <library> checks one built from it (the release pipeline builds one).
	std::string lib = isFile(bundledGame()) ? bundledGame() : "";
	for (int i = 2; i + 1 < argc; i++) if (std::string(argv[i]) == "--game") lib = argv[i + 1];
	std::string res = gameBuildResources();
	for (const char* f : {"build_game.sh", "source.sha256", "compat_gcc.h", "compat.h", "game_sources.txt", "SiN-gameplay-macos.sinpatch", "sinpatch.py", "build.id"})
		check(isFile(res + "/" + f), std::string("game code build: ") + f);
	if (!lib.empty()) {
		void* game = dlopen(lib.c_str(), RTLD_NOW | RTLD_LOCAL);
		check(game != nullptr, "game library " + lib + (game ? "" : std::string(": ") + dlerror()));
		check(game && dlsym(game, "GetGameAPI"), "GetGameAPI exported");
	} else printf("--   no game library in the app (built on the player's Mac)\n");
	for (const char* codec : {"cinepak", "indeo5", "pcm_u8", "pcm_s16le", "theora", "vorbis"}) check(sinclient::Movie::canDecode(codec), std::string("movie decoder ") + codec);
#ifdef SIN_RECOMP_VERSION
	printf("SiN Recomp %s: %s\n", SIN_RECOMP_VERSION, failures ? "self-test FAILED" : "self-test passed");
#endif
	// Leave without running the game library's static destructors: it was
	// loaded but never started, and its teardown assumes a running game.
	fflush(stdout);
	_exit(failures ? 1 : 0);
}

int main(int argc, char** argv) {
	if (argc > 1 && std::string(argv[1]) == "--selftest") return selftest(argc, argv);
	// --import <GOG .pkg | Steam's SiN Gold folder> <folder>: the launcher's import, from the command line (testing).
	if (argc > 3 && std::string(argv[1]) == "--import") {
		std::string error;
		int last = -1;
		bool ok = sinclient::importGameData(argv[2], argv[3], [&](float p, const std::string& what) {
			int pct = int(p * 100);
			if (pct / 10 != last / 10) { printf("import: %3d%% %s\n", pct, what.c_str()); fflush(stdout); last = pct; }
		}, error);
		printf("import: %s\n", ok ? "done" : ("failed: " + error).c_str());
		return ok ? 0 : 1;
	}
	std::string assets = findAssets(), library, map = "bank";
	// Launched from Finder/open (no terminal): log next to the build output.
	if (!isatty(1)) {
		std::string dir = basePath();
		if (dir.find(".app/Contents/MacOS/") != std::string::npos) dir = parentDir(parentDir(parentDir(dir)));
		std::string log = dir + "sin.log";
		// The launcher starts the log; the game it starts (--play) adds to it.
		// Both append, so neither writes over the other's lines (F12 positions).
		bool child = false;
		for (int i = 1; i < argc; i++) child |= strcmp(argv[i], "--play") == 0;
		if (!child) if (FILE* f = fopen(log.c_str(), "w")) fclose(f);
		freopen(log.c_str(), "a", stdout);
		freopen(log.c_str(), "a", stderr);
		setvbuf(stdout, nullptr, _IOLBF, 0);
	}
	bool mapGiven = false, assetsGiven = false, menuStart = false, gameGiven = false;
	for (int i = 1; i < argc; i++) {
		std::string a = argv[i];
		if (a == "--assets" && i + 1 < argc) { assets = argv[++i]; assetsGiven = true; }
		else if (a == "--game" && i + 1 < argc) { library = argv[++i]; gameGiven = true; }
		else if (a == "--play") mapGiven = menuStart = true;   // started by the launcher: the game, on its main menu
		else if (a == "--at" && i + 1 < argc) {   // testing: --at x,y,z[,yaw] places the player (in god mode) once he has control
			float yaw = 0;
			int n = sscanf(argv[++i], "%f,%f,%f,%f", &startAt[0], &startAt[1], &startAt[2], &yaw);
			startAtPending = n >= 3;
			startYaw = yaw;
		}
		else { map = a; mapGiven = true; }
	}
	// Full screen as a borderless window over the whole screen, not a macOS
	// full-screen Space: in a Space, switching away (Cmd+Tab) and back left the
	// window covered and without focus.
	SDL_SetHint(SDL_HINT_VIDEO_MAC_FULLSCREEN_SPACES, "0");
	// SDL keeps the display awake (no screen saver, no display sleep) while it
	// runs: right for the game, not for the launcher left open beside it.
	if (!mapGiven && !startAtPending) SDL_SetHint(SDL_HINT_VIDEO_ALLOW_SCREENSAVER, "1");
	if (!SDL_Init(SDL_INIT_VIDEO)) { fprintf(stderr, "SDL_Init: %s\n", SDL_GetError()); return 1; }
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 2);
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, SDL_GL_CONTEXT_FORWARD_COMPATIBLE_FLAG);
	SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
	SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
	// Port addition: 4x multisample anti-aliasing (smooth polygon edges).
	SDL_GL_SetAttribute(SDL_GL_MULTISAMPLEBUFFERS, 1);
	int msaa = getenv("SIN_MSAA") ? atoi(getenv("SIN_MSAA")) : 4;   // SIN_MSAA=n: samples (0 = off), for testing
	SDL_GL_SetAttribute(SDL_GL_MULTISAMPLEBUFFERS, msaa > 0);
	SDL_GL_SetAttribute(SDL_GL_MULTISAMPLESAMPLES, msaa);
	SDL_Window* window = SDL_CreateWindow("SiN", 1280, 720, SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
	if (!window) { fprintf(stderr, "SDL_CreateWindow: %s\n", SDL_GetError()); return 1; }
	SDL_GLContext gl = SDL_GL_CreateContext(window);
	if (!gl) {   // no multisampling here: without anti-aliasing
		SDL_GL_SetAttribute(SDL_GL_MULTISAMPLEBUFFERS, 0);
		SDL_GL_SetAttribute(SDL_GL_MULTISAMPLESAMPLES, 0);
		gl = SDL_GL_CreateContext(window);
	}
	if (!gl) { fprintf(stderr, "SDL_GL_CreateContext: %s\n", SDL_GetError()); return 1; }
	SDL_GL_SetSwapInterval(1);
	glapiLoad((void* (*)(const char*))SDL_GL_GetProcAddress);
	int samples = 0;
	SDL_GL_GetAttribute(SDL_GL_MULTISAMPLESAMPLES, &samples);
	printf("GL: %s %s, %dx MSAA\n", (const char*)glGetString(GL_RENDERER), (const char*)glGetString(GL_VERSION), samples);

	// Game data: --assets, else the repository's work/assets/baseq2 (development),
	// else the copy the launcher installed in ~/Games/SiN Recomp. Saves and
	// config.txt stay apart, in Application Support (appData), which importing
	// and uninstalling never touch.
	const char* home = getenv("HOME");
	std::string appData = std::string(home ? home : ".") + "/Library/Application Support/SiN Recomp";
	const std::string installDir = sinclient::installDir(), legacyDir = sinclient::legacyInstallDir();
	const std::string devAssets = assets;
	// The port runs on SiN Gold's data (GOG's pak0..5.sin: the 1.00 CD's pak0..3 plus the 1.11
	// patch archives; or Steam's pak0..1.sin + locale/en); the original CD alone (pak0..3) isn't accepted.
	auto hasData = [](const std::string& dir) { return sinclient::isGoldData(dir); };
	auto hasCdOnly = [](const std::string& dir) {
		struct stat st;
		return stat((dir + "/pak0.sin").c_str(), &st) == 0 && stat((dir + "/pak4.sin").c_str(), &st) != 0;
	};
	// Versions up to 0.1.31 installed the data in Application Support/SiN Recomp/baseq2:
	// move it once to ~/Games (renames on the same disk; only the game's own files).
	if (hasData(legacyDir) && !hasData(installDir)) {
		std::string moveError;
		if (sinclient::moveGameData(legacyDir, installDir, moveError)) printf("game data: moved %s to %s\n", legacyDir.c_str(), installDir.c_str());
		else printf("game data: %s\n", moveError.c_str());
	}
	auto installedData = [&]() { return hasData(installDir) || !hasData(legacyDir) ? installDir : legacyDir; };
	if (!assetsGiven && !hasData(assets)) assets = installedData();
	if (engine.saveDir.empty()) engine.saveDir = getenv("SIN_SAVE_DIR") ? getenv("SIN_SAVE_DIR") : appData + "/save";
	options.load(configPath());
	// The game code: given, carried by the app (development), or built on this Mac.
	const bool buildNeeded = !gameGiven && !gameIsBundled();
	const std::string gameResources = gameBuildResources(), gameDir = sinclient::gameBuildDir();
	if (!gameGiven) library = buildNeeded ? sinclient::builtGameLibrary(gameResources, gameDir) : bundledGame();
	// The menu's Video Mode: Default to Enhanced x3 are a window 800, 1200,
	// 1400 or 1600 wide, its height following the screen's shape, shrunk to fit
	// the screen's usable area; Native is full screen at the screen's resolution.
	auto applyWindow = [&]() {
		options.fullscreen = options.videoMode == sinclient::Options::kNative;
		SDL_SetWindowFullscreen(window, options.fullscreen);
		if (options.fullscreen) return;
		SDL_DisplayID display = SDL_GetDisplayForWindow(window);
		SDL_Rect full{0, 0, 1920, 1080}, usable{0, 0, 1920, 1080};
		SDL_GetDisplayBounds(display, &full);
		SDL_GetDisplayUsableBounds(display, &usable);
		double w = sinclient::Options::renderWidth(options.videoMode), h = w * full.h / std::max(1, full.w);
		double fit = std::min({1.0, usable.w / w, (usable.h - 32) / h});   // room for the title bar
		SDL_SetWindowSize(window, int(w * fit), int(h * fit));
		SDL_SetWindowPosition(window, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
	};

	sinclient::Renderer renderer;
	std::string error;
	if (!renderer.init(error)) { SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "SiN renderer", error.c_str(), window); return 1; }
	bool mounted = false;
	auto mount = [&]() {
		if (mounted || !hasData(assets)) return mounted;
		try { engine.fs.mount(assets); mounted = true; } catch (const std::exception& e) { printf("game data: %s\n", e.what()); }
		renderer.forgetTexture("pics/conchars.tga");   // the game's own font from now on
		return mounted;
	};
	// Before there's game data the launcher still needs a font: SDL's built-in
	// 8x8 one, drawn into the console font's 16x16 grid.
	auto fallbackFont = [&]() {
		SDL_Surface* atlas = SDL_CreateSurface(128, 128, SDL_PIXELFORMAT_RGBA32);
		SDL_Renderer* soft = atlas ? SDL_CreateSoftwareRenderer(atlas) : nullptr;
		if (!soft) { if (atlas) SDL_DestroySurface(atlas); return; }
		SDL_SetRenderDrawColor(soft, 0, 0, 0, 0);
		SDL_RenderClear(soft);
		SDL_SetRenderDrawColor(soft, 255, 255, 255, 255);
		for (int c = 33; c < 127; c++) { char str[2] = {char(c), 0}; SDL_RenderDebugText(soft, float(c % 16 * 8), float(c / 16 * 8), str); }
		SDL_RenderPresent(soft);
		renderer.provideTexture("pics/conchars.tga", (const uint8_t*)atlas->pixels, 128, 128);
		SDL_DestroyRenderer(soft);
		SDL_DestroySurface(atlas);
	};
	if (!mount()) fallbackFont();

	// The launcher, unless a level, --at or --play was given: a window half the
	// screen's width and height, centred. Play starts the game as a separate
	// process (this app with --play) and the launcher stays open; while that
	// game runs, Play doesn't start another.
	if (!mapGiven && !startAtPending) {
		pid_t game = 0;
		auto gameRunning = [&]() {
			if (game > 0 && waitpid(game, nullptr, WNOHANG) != 0) game = 0;   // it quit (or is gone)
			return game > 0;
		};
		auto startGame = [&]() {
			std::string exe = basePath() + "sin";
			std::vector<std::string> args = {exe, "--play"};
			if (assetsGiven) { args.push_back("--assets"); args.push_back(assets); }
			if (!library.empty()) { args.push_back("--game"); args.push_back(library); }
			std::vector<char*> argvs;
			for (auto& a : args) argvs.push_back(a.data());
			argvs.push_back(nullptr);
			pid_t pid = 0;
			if (posix_spawn(&pid, exe.c_str(), nullptr, nullptr, argvs.data(), environ) == 0) game = pid;
			else printf("launcher: couldn't start %s\n", exe.c_str());
		};
		SDL_SetWindowFullscreen(window, false);
		SDL_Rect full{0, 0, 1920, 1080};
		SDL_GetDisplayBounds(SDL_GetDisplayForWindow(window), &full);
		SDL_SetWindowSize(window, full.w / 2, full.h / 2);
		SDL_SetWindowPosition(window, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
		sinclient::Launcher launcher;
		launcher.setData(mounted, assets);
		auto anyInstalled = [&]() { return hasData(installDir) || hasCdOnly(installDir) || hasData(legacyDir) || hasCdOnly(legacyDir); };
		launcher.setInstalled(anyInstalled(), installDir);
		// Building the game code here: Apple's Command Line Tools first (checked
		// every 2 s while they're missing: Apple's installer runs beside us).
		bool toolsReady = !buildNeeded || sinclient::buildToolsInstalled();
		Uint64 toolsChecked = SDL_GetTicks();
		launcher.setGameCode(buildNeeded, toolsReady, !library.empty());
		launcher.setBuilder([&](const std::function<void(float, const std::string&)>& progress, std::string& err) {
			return sinclient::buildGame(gameResources, gameDir, progress, err);
		});
		if (!mounted && (hasCdOnly(assets) || hasCdOnly(installDir) || hasCdOnly(legacyDir)))
			launcher.setMessage("Your game data is the original SiN (1.00). Import SiN Gold, from GOG or Steam.");
		std::mutex pickLock;
		std::string picked;
		bool pickerClosed = false;   // the file picker took the keyboard: take it back
		for (;;) {
			// The screen is still: sleep until something happens (a key, the window
			// shown or resized) instead of redrawing every display frame, waking a few
			// times a second to see whether the game quit, and more often while an
			// import's progress bar moves.
			SDL_Event ev;
			bool got = SDL_WaitEventTimeout(&ev, launcher.busy() || launcher.animating() ? 16 : 250);
			for (; got; got = SDL_PollEvent(&ev)) {
				if (ev.type == SDL_EVENT_QUIT) return 0;
				using L = sinclient::Launcher;
				// The mouse: window points to the drawing's pixels.
				auto toPixels = [&](float& mx, float& my) {
					int pw, ph, ww, wh;
					SDL_GetWindowSizeInPixels(window, &pw, &ph);
					SDL_GetWindowSize(window, &ww, &wh);
					mx *= float(pw) / std::max(1, ww);
					my *= float(ph) / std::max(1, wh);
				};
				L::Action a = L::Action::None;
				if (ev.type == SDL_EVENT_MOUSE_MOTION) { float mx = ev.motion.x, my = ev.motion.y; toPixels(mx, my); launcher.hover(mx, my); continue; }
				if (ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN && ev.button.button == SDL_BUTTON_LEFT) {
					float mx = ev.button.x, my = ev.button.y;
					toPixels(mx, my);
					a = launcher.click(mx, my, options);
				} else if (ev.type != SDL_EVENT_KEY_DOWN) continue;
				SDL_Keycode k = ev.type == SDL_EVENT_KEY_DOWN ? ev.key.key : SDLK_UNKNOWN;
				if (k == SDLK_UNKNOWN) {}
				else if (k == SDLK_C) a = launcher.key(L::Key::Copy, options);
				else if (k == SDLK_UP) a = launcher.key(L::Key::Up, options);
				else if (k == SDLK_DOWN) a = launcher.key(L::Key::Down, options);
				else if (k == SDLK_LEFT) a = launcher.key(L::Key::Left, options);
				else if (k == SDLK_RIGHT) a = launcher.key(L::Key::Right, options);
				else if (k == SDLK_RETURN || k == SDLK_KP_ENTER || k == SDLK_SPACE) a = launcher.key(L::Key::Enter, options);
				else if (k == SDLK_ESCAPE) a = launcher.key(L::Key::Back, options);
				if (a == L::Action::Quit) return 0;
				if (a == L::Action::Play) {
					if (gameRunning()) launcher.setMessage("SiN is already running.");
					else { startGame(); launcher.setMessage(game > 0 ? "SiN is running." : "SiN couldn't be started."); }
				}
				if (a == L::Action::OptionsChanged) options.save(configPath());
				if (a == L::Action::InstallTools) {
					if (sinclient::buildToolsInstalled()) launcher.setMessage("Apple's Command Line Tools are already installed.");
					else if (sinclient::installBuildTools()) launcher.setMessage("Apple's installer is opening: click Install, then agree to Apple's licence.");
					else launcher.setMessage("Apple's installer couldn't be opened: use Copy the Terminal command instead.");
				}
				if (a == L::Action::CopyCommand) {
					if (SDL_SetClipboardText(sinclient::buildToolsCommand())) {
						launcher.copied();
						launcher.setMessage(std::string("Copied \"") + sinclient::buildToolsCommand() + "\". Paste it in Terminal (Cmd+V), press Return.");
					} else launcher.setMessage(std::string("Couldn't copy. In Terminal, type: ") + sinclient::buildToolsCommand());
				}
				if (a == L::Action::Uninstall) {
					// Removes only the installed game data (~/Games/SiN Recomp, and an old
					// install in Application Support/baseq2); saves and config.txt stay.
					std::string err;
					if (gameRunning()) launcher.setMessage("Quit SiN before uninstalling.");
					else if (!sinclient::uninstallGameData(installDir, err) || !sinclient::uninstallGameData(legacyDir, err))
						launcher.setMessage("Uninstall failed: " + err);
					else {
						// Forget the removed archives; a development copy (or --assets) may still be there.
						engine.fs = sinengine::FileSystem();
						mounted = false;
						if (!assetsGiven) assets = hasData(devAssets) ? devAssets : installDir;
						if (!mount()) fallbackFont();
						launcher.setData(mounted, assets);
						if (buildNeeded) library = sinclient::builtGameLibrary(gameResources, gameDir);
						launcher.setGameCode(buildNeeded, toolsReady, !library.empty());
						launcher.setMessage("Game data removed. Your saves and settings are kept.");
					}
					launcher.setInstalled(anyInstalled(), installDir);
				}
				if (a == L::Action::ImportGog || a == L::Action::ImportSteam) {
					// GOG: a file picker for the .pkg; Steam: a folder picker. Both open in Downloads.
					static const SDL_DialogFileFilter filters[] = {{"GOG's SiN Gold installer (.pkg)", "pkg"}};
					struct Pick { std::mutex* lock; std::string* path; bool* closed; };
					static Pick pick;
					static std::string downloads;
					pick = {&pickLock, &picked, &pickerClosed};
					downloads = std::string(home ? home : ".") + "/Downloads";
					auto done = [](void* user, const char* const* files, int) {
						auto* p = (Pick*)user;
						std::lock_guard<std::mutex> g(*p->lock);
						if (files && files[0]) *p->path = files[0];
						*p->closed = true;   // chosen or cancelled
					};
					if (a == L::Action::ImportGog) SDL_ShowOpenFileDialog(done, &pick, window, filters, 1, downloads.c_str(), false);
					else SDL_ShowOpenFolderDialog(done, &pick, window, downloads.c_str(), false);
				}
			}
			{
				std::lock_guard<std::mutex> g(pickLock);
				if (!picked.empty()) { launcher.startImport(picked, installDir); picked.clear(); }
				if (pickerClosed) { SDL_RaiseWindow(window); pickerClosed = false; }
			}
			// Testing: SIN_TEST_LAUNCHER_PLAY=<s>[,<s>...] presses Play at those seconds (logs what happened).
			if (const char* t = getenv("SIN_TEST_LAUNCHER_PLAY")) {
				static std::vector<float> at;
				static bool parsed = false;
				static Uint64 start = SDL_GetTicks();
				if (!parsed) { parsed = true; std::stringstream ss(t); std::string x; while (std::getline(ss, x, ',')) at.push_back(float(atof(x.c_str()))); }
				if (!at.empty() && (SDL_GetTicks() - start) / 1000.f >= at.front()) {
					at.erase(at.begin());
					if (gameRunning()) launcher.setMessage("SiN is already running.");
					else { startGame(); launcher.setMessage(game > 0 ? "SiN is running." : "SiN couldn't be started."); }
					printf("launcher: play -> game pid %d\n", int(game));
					fflush(stdout);
				}
			}
			static bool wasRunning = false;
			bool running = gameRunning();
			if (wasRunning && !running) launcher.setMessage("");
			wasRunning = running;
			if (buildNeeded && !toolsReady && SDL_GetTicks() - toolsChecked > 2000) {
				toolsChecked = SDL_GetTicks();
				if ((toolsReady = sinclient::buildToolsInstalled())) {
					launcher.setGameCode(buildNeeded, toolsReady, !library.empty());
					launcher.setMessage(mounted ? "Command Line Tools installed. Press Play." : "Command Line Tools installed. Now import SiN Gold, from GOG or Steam.");
				}
			}
			bool playAfter = false;
			if (launcher.jobFinished(playAfter)) {
				// An import (then the game code's build) or a build alone.
				if (!mounted && hasData(assetsGiven ? assets : installDir)) {
					if (!assetsGiven) assets = installDir;
					launcher.setData(mount(), assets);
				}
				if (buildNeeded) library = sinclient::builtGameLibrary(gameResources, gameDir);
				launcher.setGameCode(buildNeeded, toolsReady, !library.empty());
				if (launcher.jobError().empty()) {
					if (playAfter) {
						if (gameRunning()) launcher.setMessage("SiN is already running.");
						else { startGame(); launcher.setMessage(game > 0 ? "SiN is running." : "SiN couldn't be started."); }
					} else launcher.setMessage(mounted ? "Imported. Ready to play." : "Imported, but the data can't be read.");
				}
				launcher.setInstalled(anyInstalled(), installDir);
			}
			int w, h;
			SDL_GetWindowSizeInPixels(window, &w, &h);
			glViewport(0, 0, w, h);
			sinclient::View lv{};
			lv.width = w; lv.height = h;
			launcher.draw(renderer, lv, options, mounted && engine.fs.exists("pics/sin_logo1.tga"));
			// Testing: SIN_TEST_LAUNCHER=<prefix>:<s>=<what>[;...] at those real seconds
			// saves the launcher as <prefix>-N.ppm (what = shot) or presses a key (up,
			// down, enter, back), and quits after the last.
			if (const char* t = getenv("SIN_TEST_LAUNCHER")) {
				static std::vector<std::pair<float, std::string>> events;
				static std::string prefix;
				static bool parsed = false;
				static Uint64 start = SDL_GetTicks();
				static int shots = 0;
				if (!parsed) {
					parsed = true;
					std::string spec = t;
					size_t colon = spec.rfind(':');
					prefix = spec.substr(0, colon);
					std::stringstream ss(colon == std::string::npos ? "" : spec.substr(colon + 1));
					std::string e;
					while (std::getline(ss, e, ';')) {
						size_t eq = e.find('=');
						if (eq != std::string::npos) events.push_back({float(atof(e.c_str())), e.substr(eq + 1)});
					}
				}
				while (!events.empty() && (SDL_GetTicks() - start) / 1000.f >= events.front().first) {
					std::string what = events.front().second;
					events.erase(events.begin());
					using L = sinclient::Launcher;
					L::Action a = L::Action::None;
					if (what == "up") a = launcher.key(L::Key::Up, options);
					else if (what == "down") a = launcher.key(L::Key::Down, options);
					else if (what == "enter") a = launcher.key(L::Key::Enter, options);
					else if (what == "back") a = launcher.key(L::Key::Back, options);
					else if (what == "copy") a = launcher.key(L::Key::Copy, options);
					else if (what == "shot") {
						std::vector<uint8_t> pixels(size_t(w) * h * 4);
						glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
						std::string name = prefix + "-" + std::to_string(shots++) + ".ppm";
						if (FILE* f = fopen(name.c_str(), "wb")) {
							fprintf(f, "P6\n%d %d\n255\n", w, h);
							for (int y = h - 1; y >= 0; y--)
								for (int x = 0; x < w; x++) fwrite(&pixels[(size_t(y) * w + x) * 4], 1, 3, f);
							fclose(f);
						}
					}
					printf("launcher test: %s -> action %d\n", what.c_str(), int(a));
					fflush(stdout);
					if (a == L::Action::Play) { startGame(); printf("launcher: play -> game pid %d\n", int(game)); }
					if (a == L::Action::CopyCommand && SDL_SetClipboardText(sinclient::buildToolsCommand())) {
						launcher.copied();
						launcher.setMessage(std::string("Copied \"") + sinclient::buildToolsCommand() + "\". Paste it in Terminal (Cmd+V), press Return.");
					}
					if (events.empty()) return 0;
				}
			}
			SDL_GL_SwapWindow(window);
		}
	}
	applyWindow();
	if (mount()) {
		// Ring menu pictures turned about the ring's centre (the middle of
		// hc_logo_main / hc_logo_game: 238, 247 in the menu's 640x480 frame), saved
		// in memory under a new name. `turn` is in degrees, counter-clockwise;
		// src is where the picture is drawn now (top-left), dst the new picture's
		// box (its top-left and size). The ring has five segments 72 degrees apart.
		auto turnPicture = [&](const std::string& from, const std::string& to, float srcX, float srcY, float turn,
		                       float dstX, float dstY, int w, int h) {
			sinengine::Bytes data;
			if (!engine.fs.read(from, data)) return;
			sinclient::Image img = sinclient::decodeTGA(data);
			if (!img.valid()) return;
			const float cx = 238, cy = 247;
			const float a = -turn * float(M_PI) / 180, c = std::cos(a), sn = std::sin(a);
			auto texel = [&](int x, int y, int k) -> float {
				if (x < 0 || y < 0 || x >= img.width || y >= img.height) return 0;
				return img.rgba[(size_t(y) * img.width + x) * 4 + k];
			};
			std::string tga(18, '\0');   // uncompressed 32-bit, top-left origin
			tga[2] = 2;
			tga[12] = char(w & 255); tga[13] = char(w >> 8);
			tga[14] = char(h & 255); tga[15] = char(h >> 8);
			tga[16] = 32; tga[17] = 0x28;
			for (int y = 0; y < h; y++)
				for (int x = 0; x < w; x++) {
					// This texel's place on the ring (y up), turned back into the source picture.
					float dx = dstX + x + 0.5f - cx, dy = -(dstY + y + 0.5f - cy);
					float sx = dx * c - dy * sn, sy = dx * sn + dy * c;
					float u = cx + sx - srcX - 0.5f, v = cy - sy - srcY - 0.5f;
					int u0 = int(std::floor(u)), v0 = int(std::floor(v));
					float fu = u - u0, fv = v - v0, out[4];
					for (int k = 0; k < 4; k++)   // bilinear, colour weighted by alpha
						out[k] = (texel(u0, v0, k) * (1 - fu) + texel(u0 + 1, v0, k) * fu) * (1 - fv) +
						         (texel(u0, v0 + 1, k) * (1 - fu) + texel(u0 + 1, v0 + 1, k) * fu) * fv;
					float alpha = out[3];
					if (alpha > 0) {
						float wsum = 0, rgb[3] = {0, 0, 0};
						for (int oy = 0; oy < 2; oy++)
							for (int ox = 0; ox < 2; ox++) {
								float wgt = (ox ? fu : 1 - fu) * (oy ? fv : 1 - fv) * texel(u0 + ox, v0 + oy, 3);
								for (int k = 0; k < 3; k++) rgb[k] += texel(u0 + ox, v0 + oy, k) * wgt;
								wsum += wgt;
							}
						for (int k = 0; k < 3; k++) out[k] = wsum > 0 ? rgb[k] / wsum : 0;
					}
					tga += char(std::lround(out[2])); tga += char(std::lround(out[1])); tga += char(std::lround(out[0])); tga += char(std::lround(alpha));
				}
			engine.fs.addFile(to, tga);
		};
		for (std::string n : {"0", "1"}) {
			// The main menu's Multiplayer sits in the right segment (where
			// Headquarters was); its pictures are drawn for the left one (Controls'
			// place, about 162 degrees): turned -144 degrees into Headquarters' box.
			turnPicture("pics/menuop_multiplayer_" + n + ".tga", "pics/menuop_multiplayer_right_" + n + ".tga", 90, 87, -144, 263, 87, 128, 256);
			// The game menu keeps New Game (top), Load Game and Save Game (View Demos
			// and Multiplayer are gone), side by side over the top of the ring: Load
			// turned from -54 to 18 degrees (View Demos' place), Save from -126 to
			// 162 (Multiplayer's), each on a 320x320 square around the ring (78..398, 87..407).
			turnPicture("pics/menuop_loadgame_" + n + ".tga", "pics/menuop_loadgame_ring_" + n + ".tga", 241, 268, 72, 78, 87, 320, 320);
			turnPicture("pics/menuop_savegame_" + n + ".tga", "pics/menuop_savegame_ring_" + n + ".tga", 106, 267, -72, 78, 87, 320, 320);
		}
	}
	if (!mount()) {
		std::string msg = "No SiN Gold game data in " + assets + ". Start the app without arguments and import it from SiN Gold: GOG's installer (.pkg) or Steam's game folder.";
		SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "SiN", msg.c_str(), window);
		return 1;
	}
	if (library.empty()) {
		SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "SiN", "SiN's game code isn't built yet. Open SiN Recomp without arguments and press Play: it builds it first.", window);
		return 1;
	}
	try {
		engine.loadGame(library);
		engine.imports.cvar_set("skill", std::to_string(options.skill).c_str());
		if (!menuStart) engine.newGame(map);   // from the launcher: no level until the menu starts or loads one
	} catch (const std::exception& e) {
		fprintf(stderr, "startup failed: %s\n", e.what());
		SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "SiN", e.what(), window);
		return 1;
	}
	printf("assets %s, game %s, %s\n", assets.c_str(), library.c_str(), menuStart ? "main menu" : ("map " + map).c_str());

	sinclient::Sound sound;
	if (!sound.init()) printf("sound: no audio device, running silent\n");

	SDL_SetWindowRelativeMouseMode(window, true);
	float viewAngles[3] = {0, 0, 0}; // command-space angles (the server adds delta_angles)
	float& sensitivity = options.sensitivity;
	Uint64 last = SDL_GetTicksNS();
	double accumulator = 0;
	std::string lastTitle;
	sinclient::PlayerViewLerp viewLerp;
	float viewSmooth[3] = {0, 0, 0};   // what's left of game-frame steps (movers carrying the player), shown over 0.1 s
	double viewSmoothLeft = 0;
	const bool viewSmoothOff = getenv("SIN_NO_VIEW_SMOOTH") != nullptr;   // testing: the view jumps with game frames
	const bool debugView = getenv("SIN_DEBUG_VIEW") != nullptr;           // testing: logs the view's step every display frame
	sinclient::Effects effects;
	sinclient::FrameCommands frameCommands;
	sinclient::Hud hud;
	sinclient::ScreenText screenText;
	sinclient::Terminal terminal;   // in-world computer consoles
	double realTime = 0;
	sinclient::Menu menu;
	// After a load or level change the game restores delta_angles for its saved
	// view; re-derive the mouse angles so command + delta_angles = that view.
	auto syncViewAngles = [&]() {
		const edict_t* p = engine.edict(1);
		if (!p->client) return;
		const player_state_t& ps = p->client->ps;
		for (int i = 0; i < 2; i++) viewAngles[i] = ps.viewangles[i] - SHORT2ANGLE(ps.pmove.delta_angles[i]);
		viewAngles[PITCH] = std::remainder(viewAngles[PITCH], 360.f);
		accumulator = 0;
	};
	// A level is being played (none before the menu's first new game or load).
	auto levelLoaded = [&]() { return !engine.world.name.empty() && engine.game && engine.edict(1)->client; };
	bool dead = false;   // the player died (or the mission failed): only a load or new game goes on
	auto doSave = [&](const std::string& slot) {
		if (!levelLoaded() || dead) { menu.notify("No game to save", float(realTime)); return; }
		std::string error;
		if (engine.saveSlot(slot, error)) menu.notify("Saved: " + sinclient::Menu::slotLabel(slot), float(realTime));
		else menu.notify("Save failed: " + error, float(realTime));
	};
	auto doLoad = [&](const std::string& slot) {
		std::string error;
		if (engine.loadSlot(slot, error)) { terminal.reset(); syncViewAngles(); menu.notify("Loaded: " + sinclient::Menu::slotLabel(slot), float(realTime)); }
		else menu.notify("Load failed: " + error, float(realTime));
	};
	sinclient::HarmlessRats harmlessRats;
	engine.afterFrame = [&](sinengine::Engine& e) { harmlessRats.update(e); };
	auto applyOptions = [&]() {
		sound.musicVolume = options.musicOn ? options.musicVolume : 0;
		sound.effectsVolume = options.effectsVolume;
		sound.dialogVolume = options.dialogVolume;
		engine.imports.cvar_set("dialog", std::to_string(options.dialog).c_str());
		auto hand = options.cvars.find("hand");
		engine.setHand(hand == options.cvars.end() ? 0 : std::clamp(atoi(hand->second.c_str()), 0, 2));
		// Video: brightness (sin.exe: vid_gamma = 1.8 - con_brightness / 10), texture
		// filtering, vsync (Sync Every Frame), particles, dynamic lights, tessellation.
		// The original's advanced video options aren't offered: the best of each
		// (trilinear filtering for the world and models, vsync, every effect on).
		float gamma = std::clamp(1.8f - float(atof(options.video("con_brightness").c_str())) / 10, 0.3f, 1.5f);
		renderer.setVideo(gamma, GL_LINEAR_MIPMAP_LINEAR, GL_LINEAR_MIPMAP_LINEAR);
		SDL_GL_SetSwapInterval(1);
		effects.particlesOn = effects.lightsOn = effects.tessellationOn = true;
		auto rats = options.cvars.find("port_harmlessrats");   // Game Options' Harmless Rats, on by default
		harmlessRats.on = rats == options.cvars.end() || atoi(rats->second.c_str()) != 0;
	};
	applyOptions();
	auto doNewGame = [&](const std::string& level) {
		try {
			engine.imports.cvar_set("skill", std::to_string(options.skill).c_str());
			engine.restartGame(level);
			terminal.reset();
			syncViewAngles();
			menu.notify(std::string("New game: ") + sinclient::Options::skillName(options.skill), float(realTime));
		} catch (const std::exception& e) { menu.notify(std::string("New game failed: ") + e.what(), float(realTime)); }
	};
	auto setMenu = [&](bool open) {
		if (open) menu.open(); else menu.close();
		SDL_SetWindowRelativeMouseMode(window, !open);
	};
	bool running = true;
	// A key in the menu and what it leads to.
	auto menuKey = [&](sinclient::Menu::Key key) {
		using A = sinclient::Menu::Action;
		A a = menu.key(key, engine, options);
		if (a == A::Quit) running = false;
		else if (a == A::OptionsChanged) { applyOptions(); options.save(configPath()); }
		else if (a == A::VideoChanged) { applyOptions(); applyWindow(); options.save(configPath()); }
		else if (a == A::NewGame) { options.save(configPath()); dead = false; doNewGame(menu.newGameMap()); setMenu(false); }
		else if (a == A::Save) { doSave(menu.slot()); setMenu(false); }
		else if (a == A::Load) { dead = false; doLoad(menu.slot()); setMenu(false); }
		else if (a == A::Resume) {
			if (levelLoaded() && !dead) setMenu(false);
			else setMenu(true);   // nothing to go back to: the main menu stays
		}
		if (getenv("SIN_TEST_MENU")) printf("menu: key %d -> action %d, selected %d (map %s, slot %s)\n", int(key), int(a), menu.selectedIndex(), menu.newGameMap().c_str(), menu.slot().c_str());
	};
	// Actions that happen on a press (held ones are read when building the usercmd).
	using B = sinclient::Bindings;
	auto pressed = [&](int input) {
		int a = options.bindings.action(input);
		if (a == B::MissionComputer) engine.clientCommand("showinfo");   // SiN's key was Tab
		else if (a == B::QuickSave) doSave("quick");
		else if (a == B::QuickLoad) doLoad("quick");
		else if (a == B::Mute) sound.setMuted(!sound.muted());
		else if (a == B::NextWeapon) engine.clientCommand("weapnext");
		else if (a == B::PrevWeapon) engine.clientCommand("weapprev");
		else if (a == B::InvUse) engine.clientCommand("invuse");
		else if (a == B::InvNext) engine.clientCommand("invnext");
		else if (a == B::InvPrev) engine.clientCommand("invprev");
		else if (a >= B::Weapon1 && a <= B::Weapon9) {
			static const char* weapons[] = {"Fists", "Magnum", "Shotgun", "AssaultRifle", "ChainGun", "SniperRifle", "RocketLauncher", "SpiderMine", "PulseRifle"};
			engine.clientCommand(std::string("use ") + weapons[a - B::Weapon1]);
		}
	};
	// The Controls page waiting for a key: the next key, button or wheel turn is it (Esc cancels).
	auto capture = [&](int input) {
		if (menu.capture(input, options)) options.save(configPath());
	};
	// Movies: a level change's "video.avi+map" (the ending), and the Ritual logo
	// and intro at startup when the launcher's "Intro movies" is on.
	sinclient::Movie movie;
	std::deque<std::string> movies;
	if ((!mapGiven || menuStart) && !startAtPending && (options.introMovies || getenv("SIN_INTRO_MOVIES"))) movies = {"ritual_logo.avi", "sintro.avi"};
	Uint64 movieStart = 0;
	auto stopMovie = [&]() { printf("movie: stopped after %.1f s\n", double(SDL_GetTicksNS() - movieStart) / 1e9); movie.close(); sound.setMovie(false); };
	const bool debugFps = getenv("SIN_DEBUG_FPS") != nullptr;
	double sum[5] = {}, peak[5] = {};
	int frames = 0;
	Uint64 statStart = SDL_GetTicksNS();
	while (running) {
		SDL_Event ev;
		while (SDL_PollEvent(&ev)) {
			if (ev.type == SDL_EVENT_WINDOW_FOCUS_GAINED || ev.type == SDL_EVENT_WINDOW_FOCUS_LOST || ev.type == SDL_EVENT_WINDOW_OCCLUDED ||
			    ev.type == SDL_EVENT_WINDOW_EXPOSED || ev.type == SDL_EVENT_WINDOW_ENTER_FULLSCREEN || ev.type == SDL_EVENT_WINDOW_LEAVE_FULLSCREEN ||
			    ev.type == SDL_EVENT_WINDOW_MINIMIZED || ev.type == SDL_EVENT_WINDOW_RESTORED)
				printf("window: event 0x%x flags 0x%llx\n", ev.type, (unsigned long long)SDL_GetWindowFlags(window));
			if (ev.type == SDL_EVENT_QUIT) running = false;
			else if (movie.playing()) {   // any key or click skips the movie
				if ((ev.type == SDL_EVENT_KEY_DOWN && !ev.key.repeat) || ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN) stopMovie();
			} else if (ev.type == SDL_EVENT_KEY_DOWN && !ev.key.repeat && menu.capturing()) {
				capture(ev.key.key == SDLK_ESCAPE ? B::kNone : int(ev.key.scancode));
			} else if (ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN && menu.capturing()) {
				capture(B::kMouse + ev.button.button);
			} else if (ev.type == SDL_EVENT_MOUSE_WHEEL && menu.capturing()) {
				if (ev.wheel.y != 0) capture(ev.wheel.y > 0 ? B::kWheelUp : B::kWheelDown);
			} else if (ev.type == SDL_EVENT_KEY_DOWN && !ev.key.repeat) {
				SDL_Keycode k = ev.key.key;
				if (screenText.intermissionActive()) {   // end-of-level screen: any key continues
					if (k == SDLK_ESCAPE || screenText.dismissIntermission(float(realTime))) {}
					if (k != SDLK_ESCAPE) continue;
				}
				if (terminal.active() && !menu.isOpen()) {   // at a computer console: keys go to it
					using T = sinclient::Terminal::Key;
					if (k == SDLK_ESCAPE) terminal.key(engine, T::Exit);
					else if (k == SDLK_UP) terminal.key(engine, T::Up);
					else if (k == SDLK_DOWN) terminal.key(engine, T::Down);
					else if (k == SDLK_RETURN || k == SDLK_KP_ENTER) terminal.key(engine, T::Enter);
					else if (k == SDLK_BACKSPACE) terminal.key(engine, T::Backspace);
					else {
						int a = options.bindings.action(int(ev.key.scancode));
						if (a == B::QuickSave || a == B::QuickLoad || a == B::Mute) pressed(int(ev.key.scancode));
					}
					continue;
				}
				if (menu.isOpen()) {
					using K = sinclient::Menu::Key;
					if (k == SDLK_UP) menuKey(K::Up);
					else if (k == SDLK_DOWN) menuKey(K::Down);
					else if (k == SDLK_LEFT) menuKey(K::Left);
					else if (k == SDLK_RIGHT) menuKey(K::Right);
					else if (k == SDLK_RETURN || k == SDLK_KP_ENTER || k == SDLK_SPACE) menuKey(K::Enter);
					else if (k == SDLK_ESCAPE) menuKey(K::Back);
					else if (k == SDLK_F1) menuKey(K::Help);
					else if (k == SDLK_BACKSPACE) menuKey(K::Clear);
					continue;
				}
				if (k == SDLK_ESCAPE) setMenu(true);
				else if (k == SDLK_F11) {   // testing: fly through walls (the game's noclip cheat)
					static bool flying = false;
					flying = !flying;
					engine.clientCommand("noclip");
					menu.notify(flying ? "Fly mode on (F11)" : "Fly mode off", float(realTime));
				} else if (k == SDLK_F12) {   // testing: where am I? (for --at)
					const float* o = engine.edict(1)->s.origin;
					char where[128];
					snprintf(where, sizeof where, "%s --at %.0f,%.0f,%.0f,%.0f", engine.world.name.c_str(), o[0], o[1], o[2], viewAngles[YAW] + SHORT2ANGLE(engine.edict(1)->client->ps.pmove.delta_angles[YAW]));
					printf("position: %s\n", where);
					menu.notify(where, float(realTime));
				} else pressed(int(ev.key.scancode));
			} else if (ev.type == SDL_EVENT_TEXT_INPUT && terminal.active() && !menu.isOpen()) {
				terminal.text(engine, ev.text.text);
			} else if (ev.type == SDL_EVENT_MOUSE_MOTION && SDL_GetWindowRelativeMouseMode(window) && !menu.isOpen() && !terminal.active()) {
				viewAngles[YAW] -= ev.motion.xrel * sensitivity;
				viewAngles[PITCH] = std::fmax(-89.f, std::fmin(89.f, viewAngles[PITCH] + ev.motion.yrel * sensitivity * (options.invertMouse ? -1 : 1)));
			} else if (ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN && screenText.intermissionActive()) {
				screenText.dismissIntermission(float(realTime));
			} else if (ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN && !menu.isOpen() && !terminal.active()) {
				pressed(B::kMouse + ev.button.button);
			} else if (ev.type == SDL_EVENT_MOUSE_WHEEL && !menu.isOpen() && !terminal.active()) {
				if (ev.wheel.y != 0) pressed(ev.wheel.y > 0 ? B::kWheelUp : B::kWheelDown);
			}
		}
		// A movie plays instead of the game (paused) until it ends or is skipped.
		if (!engine.pendingMovie.empty()) { movies.push_back(engine.pendingMovie); engine.pendingMovie.clear(); }
		if (!movie.playing() && !movies.empty()) {
			// Scripts and the intro name .avi (GOG) or .bik (Steam's thrall.scr: sinend.bik);
			// play whichever the data has: GOG's .avi or Steam's .ogv.
			std::string name = movies.front(), file;
			movies.pop_front();
			std::string stem = engine.fs.baseDir() + "/movies/" + name.substr(0, name.rfind('.'));
			for (std::string ext : {".avi", ".ogv"}) {
				struct stat st;
				if (stat((stem + ext).c_str(), &st) == 0) { file = stem + ext; break; }
			}
			if (!file.empty() && movie.open(file)) { movieStart = SDL_GetTicksNS(); sound.setMovie(true); }
			else printf("movie: %s not found or not playable\n", name.c_str());
		}
		if (movie.playing()) {
			int mw, mh;
			SDL_GetWindowSizeInPixels(window, &mw, &mh);
			if (movie.update(double(SDL_GetTicksNS() - movieStart) / 1e9, sound)) {
				sinclient::View mv{};
				mv.width = mw; mv.height = mh;
				renderer.drawMovieFrame(movie.frame().data(), movie.width(), movie.height(), movie.newFrame(), mv);
				SDL_GL_SwapWindow(window);
				last = SDL_GetTicksNS();
				continue;
			}
			stopMovie();
		}
		Uint64 now = SDL_GetTicksNS();
		double dt = double(now - last) / 1e9;
		last = now;
		if (dt > 0.1) dt = 0.1;

		const bool* keys = SDL_GetKeyboardState(nullptr);
		usercmd_t cmd{};
		cmd.msec = byte(std::fmax(1.0, std::fmin(100.0, dt * 1000)));
		SDL_MouseButtonFlags mouse = SDL_GetMouseState(nullptr, nullptr);
		const sinclient::Bindings& bind = options.bindings;
		auto held = [&](int a) { return !menu.isOpen() && bind.held(a, keys, mouse); };
		// Always Run (the original's cl_run, default on): the Run key (+speed) switches to the other pace.
		auto it = options.cvars.find("cl_run");
		bool alwaysRun = it == options.cvars.end() || atoi(it->second.c_str()) != 0;
		float speed = alwaysRun != held(B::Walk) ? 400 : 200;
		cmd.forwardmove = short((held(B::Forward) - held(B::Back)) * speed);
		cmd.sidemove = short((held(B::Right) - held(B::Left)) * speed);
		cmd.upmove = short((held(B::Jump) ? 200 : 0) - (held(B::Crouch) ? 200 : 0));
		if (held(B::Fire)) cmd.buttons |= BUTTON_ATTACK;
		if (held(B::Use)) cmd.buttons |= BUTTON_USE;
		for (int i = 0; i < 3; i++) cmd.angles[i] = short(ANGLE2SHORT(viewAngles[i]));
		if (terminal.active()) { cmd.forwardmove = cmd.sidemove = cmd.upmove = 0; cmd.buttons = 0; }   // typing, not walking

		// --at: once the level's opening has handed over control, move the player there.
		if (startAtPending) {
			static int held = 0;
			auto* c = engine.edict(1)->client;
			held = c && c->ps.pmove.pm_type != PM_FREEZE && c->ps.pmove.pm_type != PM_LOCKVIEW ? held + 1 : 0;
			if (held > 30) {
				engine.clientCommand("god 1");   // a test spot may be somewhere deadly
				engine.movePlayer(startAt);
				viewAngles[YAW] = startYaw - SHORT2ANGLE(c->ps.pmove.delta_angles[YAW]);
				viewAngles[PITCH] = 0;
				startAtPending = false;
			}
		}
		Uint64 t0 = SDL_GetTicksNS();
		std::string levelBefore = engine.world.name;
		try {
			if (!menu.isOpen() && !screenText.intermissionActive()) {   // the menu and end-of-level screen pause the game
				engine.clientThink(cmd);
				accumulator += dt;
				while (accumulator >= FRAMETIME) {
					accumulator -= FRAMETIME;
					float before[3];
					int serial = engine.levelSerial;
					bool player = engine.edict(1)->client != nullptr;
					if (player) for (int k = 0; k < 3; k++) before[k] = engine.edict(1)->client->ps.pmove.origin[k] * 0.125f;
					engine.serverFrame();
					// Quake II's prediction error smoothing (CL_CheckPredictionError): the
					// view follows the player's own movement every display frame, but a
					// mover (the subway train, lifts) carries the player only in the 10 Hz
					// game frame. Spread that step over the next 0.1 s instead of jumping;
					// more than 80 units is a teleport, shown at once.
					if (player && serial == engine.levelSerial && !viewSmoothOff) {
						float step[3], length = 0;
						for (int k = 0; k < 3; k++) { step[k] = engine.edict(1)->client->ps.pmove.origin[k] * 0.125f - before[k]; length += step[k] * step[k]; }
						if (length > 0 && length < 80 * 80) {
							for (int k = 0; k < 3; k++) viewSmooth[k] -= step[k];
							viewSmoothLeft = FRAMETIME;
						} else if (length > 0) { VectorClear(viewSmooth); viewSmoothLeft = 0; }
					}
				}
			}
			// Client commands from the game. After the player dies (or a script fails
			// the mission) the game stops running the level and asks for the load
			// menu every frame (G_RunFrame: con_clearfade, menu_loadgame).
			for (const std::string& line : engine.clientEvents) {
				std::string word = line.substr(0, line.find_first_of(" \t"));
				if (word == "menu_loadgame" && !menu.isOpen()) { dead = true; setMenu(true); menu.openLoad(); }
				else if (word == "con_clearfade") screenText.clearFade();
			}
			engine.clientEvents.clear();
		} catch (const std::exception& e) {
			SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "SiN", e.what(), window);
			break;
		}
		int w, h;
		SDL_GetWindowSizeInPixels(window, &w, &h);
		sinclient::View view;
		view.width = w; view.height = h;
		Uint64 t1 = SDL_GetTicksNS(), t2 = t1;
		bool level = levelLoaded();
		if (level) {
			viewLerp.update(engine);
			view = sinclient::playerView(engine, w, h, cmd.angles, &viewLerp, float(accumulator / FRAMETIME));
			if (viewSmoothLeft > 0) {
				float keep = float(std::max(0.0, viewSmoothLeft - dt) / viewSmoothLeft);
				viewSmoothLeft = std::max(0.0, viewSmoothLeft - dt);
				for (int k = 0; k < 3; k++) viewSmooth[k] *= keep;
			}
			if (engine.edict(1)->client && !(engine.edict(1)->client->ps.pmove.pm_flags & PMF_NO_PREDICTION))
				for (int k = 0; k < 3; k++) view.origin[k] += viewSmooth[k];
			if (debugView) {
				static float last[3];
				printf("view: t %.3f step %.2f %.2f %.2f\n", realTime, view.origin[0] - last[0], view.origin[1] - last[1], view.origin[2] - last[2]);
				VectorCopy(view.origin, last);
			}
			sinclient::crosshairState(engine, view);
			if (options.crosshair == 0) view.crosshair = false;   // the original menu's "Crosshair: None"
			view.crosshairStyle = options.crosshair;
			view.hand = engine.hand;
			t1 = SDL_GetTicksNS();
			const auto& commands = frameCommands.update(engine);
			sound.update(engine, view, commands);
			effects.parse(engine);
			// Testing: SIN_TEST_PARTICLES=<style>,<count>,<flags>@<seconds> fires a (style -1: an explosion of scale count/64)
			// TE_PARTICLES burst 80 units in front of the camera, aimed back at it.
			static bool testParticlesDone = getenv("SIN_TEST_PARTICLES") == nullptr;
			if (!testParticlesDone) {
				int style = 0, count = 0, flags = 0;
				float at = 0;
				if (sscanf(getenv("SIN_TEST_PARTICLES"), "%d,%d,%d@%f", &style, &count, &flags, &at) == 4 && realTime >= at) {
					vec3_t forward, right, up, angles = {view.angles[0], view.angles[1], view.angles[2]}, org, dir;
					AngleVectors(angles, forward, right, up);
					for (int k = 0; k < 3; k++) { org[k] = view.origin[k] + forward[k] * 80; dir[k] = -forward[k]; }
					effects.testBurst(engine, org, dir, style, count, flags);
					testParticlesDone = true;
				}
			}
			screenText.parse(engine, float(realTime));
			hud.parse(engine);
			terminal.update(engine, float(realTime));
			if (terminal.active() != SDL_TextInputActive(window)) {
				if (terminal.active()) SDL_StartTextInput(window); else SDL_StopTextInput(window);
			}
			renderer.setTerminal(&terminal, float(realTime));
			effects.frameCommands(engine, commands, view);
			for (const sinclient::TessRequest& q : effects.tessRequests()) {
				std::vector<sinclient::TessTri> tris;
				float origin[3], angles[3], alpha;
				renderer.tesselate(engine, q, tris, origin, angles, alpha);
				effects.spawnDebris(engine, q, tris, origin, angles, alpha);
			}
			effects.tessRequests().clear();
			effects.update(engine, float(dt));
			for (auto& r : effects.soundRequests()) sound.playAt(engine, r.name, r.origin, r.volume);
			effects.soundRequests().clear();
			view.particles = &effects.particles();
			view.sprites = &effects.sprites();
			view.lights = &effects.lights();
			view.beams = &effects.beams();
			view.models = &effects.models();
			view.debris = &effects.debris();
			realTime += dt;
			engine.sounds.clear();
			engine.messages.clear();
			// Testing: SIN_TEST_POSE=<model text>,<anim>,<frame>,<distance>,<turn>@<seconds>
			// stands the first entity whose model name contains the text in front of the
			// camera, <distance> units away on the player's floor, facing the camera turned
			// by <turn> degrees, frozen in that animation frame (-1: played at 10 a second),
			// with what it carries. The game still runs its AI; this only overrides what is drawn.
			if (const char* env = getenv("SIN_TEST_POSE")) {
				static int posed = -1;
				char text[64] = "", anim[64] = "";
				int frame = 0; float dist = 80, turn = 0, at = 0;
				if (sscanf(env, "%63[^,],%63[^,],%d,%f,%f@%f", text, anim, &frame, &dist, &turn, &at) == 6 && realTime >= at && engine.game) {
					// "<model>+<carried>": one that carries something whose model contains <carried>.
					std::string want = text, carried;
					if (size_t plus = want.find('+'); plus != std::string::npos) { carried = want.substr(plus + 1); want.resize(plus); }
					auto modelName = [&](int index) -> const std::string& { return engine.configstrings[CS_MODELS + index]; };
					if (posed < 0)
						for (int i = 2; i < engine.game->num_edicts && posed < 0; i++) {
							const edict_t* ent = engine.edict(i);
							if (!ent->inuse || !ent->s.modelindex || modelName(ent->s.modelindex).find(want) == std::string::npos) continue;
							bool has = carried.empty();
							for (int c = 2; c < engine.game->num_edicts && !has; c++) {
								const edict_t* ch = engine.edict(c);
								has = ch->inuse && ch->s.parent == i &&
								      ((ch->s.modelindex && modelName(ch->s.modelindex).find(carried) != std::string::npos) ||
								       (ch->s.gunmodelindex > 0 && modelName(ch->s.gunmodelindex).find(carried) != std::string::npos));
							}
							if (has) {
								posed = i;
								SDL_Log("pose: entity %d %s", i, modelName(ent->s.modelindex).c_str());
								for (int c = 2; c < engine.game->num_edicts; c++) {
									const edict_t* ch = engine.edict(c);
									if (ch->inuse && ch->s.parent == i)
										SDL_Log("pose:   carries %d %s gun %s bone %d", c, modelName(ch->s.modelindex).c_str(),
										        ch->s.gunmodelindex > 0 ? modelName(ch->s.gunmodelindex).c_str() : "-", ch->s.bone.group_num);
								}
							}
						}
					if (posed > 0) {
						edict_t* ent = engine.edict(posed);
						const edict_t* player = engine.edict(1);
						float yaw = view.angles[YAW] * float(M_PI) / 180;
						ent->s.origin[0] = view.origin[0] + std::cos(yaw) * dist;
						ent->s.origin[1] = view.origin[1] + std::sin(yaw) * dist;
						ent->s.origin[2] = player->s.origin[2];
						ent->s.angles[0] = ent->s.angles[2] = 0;
						ent->s.angles[YAW] = view.angles[YAW] + 180 + turn;
						if (sinengine::SinModel* m = sinengine::models.get(ent->s.modelindex))
							for (size_t a = 0; a < m->animations.size(); a++)
								if (m->animations[a].name == anim) {
									ent->s.anim = int(a);
									int n = std::max(1, int(m->animations[a].frames.size()));
									ent->s.frame = frame >= 0 ? std::min(frame, n - 1) : int(realTime * 10) % n;
								}
						renderer.forgetLerp(posed);
					}
				}
			}
			t2 = SDL_GetTicksNS();
			renderer.renderFrame(engine, view);
			if (engine.world.name != levelBefore) syncViewAngles();
			if (!menu.isOpen()) {
				hud.draw(renderer, engine, view, float(realTime), screenText.pickups(), options.hudFile);
				screenText.draw(renderer, engine, view, float(realTime));
			}
			screenText.drawIntermission(renderer, engine, view);
		} else {   // no level yet (started from the launcher): the menu on black
			realTime += dt;
			engine.sounds.clear();
			engine.messages.clear();
			glViewport(0, 0, w, h);
			glClearColor(0, 0, 0, 1);
			glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
			if (!menu.isOpen()) setMenu(true);
		}
		menu.draw(renderer, engine, options, view, float(realTime));
		for (const std::string& s : menu.takeSounds()) sound.playLocal(engine, s);
		for (; sinclient::ScreenText::typeClicks > 0; sinclient::ScreenText::typeClicks--) sound.playLocal(engine, "menu_type");
		menu.drawMessage(renderer, view, float(realTime));
		Uint64 t3 = SDL_GetTicksNS();
		// Testing: SIN_SCREENSHOT=<file prefix>:<seconds>[,<seconds>...] saves the
		// frame as <prefix>-N.ppm at those times (real seconds), then quits.
		static std::vector<double> shotTimes;
		static std::string shotPrefix;
		static bool shotsParsed = false;
		if (!shotsParsed) {
			shotsParsed = true;
			if (const char* env = getenv("SIN_SCREENSHOT")) {
				std::string spec = env;
				size_t colon = spec.rfind(':');
				shotPrefix = spec.substr(0, colon);
				for (size_t p = colon + 1; colon != std::string::npos && p < spec.size();) {
					shotTimes.push_back(atof(spec.c_str() + p));
					size_t comma = spec.find(',', p);
					p = comma == std::string::npos ? spec.size() : comma + 1;
				}
			}
		}
		// Testing: SIN_CLIENT_COMMAND=<command>@<seconds> runs a player command
		// (as a key would) at that real time, e.g. "showinfo@40".
		static bool clientCommandDone = false;
		if (!clientCommandDone) {
			if (const char* env = getenv("SIN_CLIENT_COMMAND")) {
				std::string spec = env;
				size_t at = spec.rfind('@');
				if (at != std::string::npos && realTime >= atof(spec.c_str() + at + 1)) {
					engine.clientCommand(spec.substr(0, at));
					clientCommandDone = true;
				}
			} else clientCommandDone = true;
		}
		// Testing: SIN_TEST_LOOK=<yaw>,<pitch>@<seconds>[;...] turns the view by
		// that much (degrees, as the mouse would) at those real times.
		if (const char* env = getenv("SIN_TEST_LOOK")) {
			static size_t next = 0;
			std::string spec = env;
			size_t p = 0;
			for (size_t i = 0; i < next && p != std::string::npos; i++) {
				p = spec.find(';', p);
				if (p != std::string::npos) p++;
			}
			if (p != std::string::npos && p < spec.size()) {
				float yaw = 0, pitch = 0, at = 0;
				if (sscanf(spec.c_str() + p, "%f,%f@%f", &yaw, &pitch, &at) == 3 && realTime >= at) {
					viewAngles[YAW] += yaw;
					viewAngles[PITCH] = std::fmax(-89.f, std::fmin(89.f, viewAngles[PITCH] + pitch));
					next++;
				}
			}
		}
		// Testing: SIN_TEST_MENU=<menu level>@<seconds>[:<keys>] opens the menu there,
		// then presses keys (up, down, left, right, enter, back, help, clear), one a frame.
		static bool testMenuDone = getenv("SIN_TEST_MENU") == nullptr;
		static std::vector<std::string> testKeys;
		if (!testMenuDone) {
			std::string spec = getenv("SIN_TEST_MENU");
			size_t at = spec.find('@'), colon = spec.find(':');
			if (at != std::string::npos && realTime >= atof(spec.c_str() + at + 1)) {
				setMenu(true);
				menu.openAt(engine, spec.substr(0, at));
				testMenuDone = true;
				if (colon != std::string::npos) {
					std::stringstream keys(spec.substr(colon + 1));
					for (std::string k; std::getline(keys, k, ',');) testKeys.push_back(k);
				}
			}
		} else if (!testKeys.empty()) {
			using K = sinclient::Menu::Key;
			static const std::map<std::string, K> names = {{"up", K::Up}, {"down", K::Down}, {"left", K::Left}, {"right", K::Right},
			                                               {"enter", K::Enter}, {"back", K::Back}, {"help", K::Help}, {"clear", K::Clear}};
			auto it = names.find(testKeys.front());
			testKeys.erase(testKeys.begin());
			if (it != names.end() && menu.isOpen()) menuKey(it->second);
		}
		static int shotCount = 0;
		if (shotCount < int(shotTimes.size()) && realTime >= shotTimes[size_t(shotCount)]) {
			std::vector<uint8_t> pixels(size_t(view.width) * view.height * 4);
			glReadPixels(0, 0, view.width, view.height, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
			std::string name = shotPrefix + "-" + std::to_string(shotCount++) + ".ppm";
			if (FILE* f = fopen(name.c_str(), "wb")) {
				fprintf(f, "P6\n%d %d\n255\n", view.width, view.height);
				for (int y = view.height - 1; y >= 0; y--)
					for (int x = 0; x < view.width; x++) fwrite(&pixels[(size_t(y) * view.width + x) * 4], 1, 3, f);
				fclose(f);
				printf("screenshot: %s\n", name.c_str());
			}
			if (shotCount == int(shotTimes.size())) running = false;
		}
		SDL_GL_SwapWindow(window);
		Uint64 t4 = SDL_GetTicksNS();
		std::string title = engine.world.name.empty() ? "SiN" : "SiN - " + engine.world.name;
		if (lastTitle != title) { SDL_SetWindowTitle(window, title.c_str()); lastTitle = title; } // AppKit title updates are slow
		if (debugFps) { // SIN_DEBUG_FPS=1: frame rate and where each frame's time goes
			Uint64 t5 = SDL_GetTicksNS();
			double ms[5] = {(t1 - t0) / 1e6, (t2 - t1) / 1e6, (t3 - t2) / 1e6, (t4 - t3) / 1e6, (t5 - t0) / 1e6};
			for (int k = 0; k < 5; k++) { sum[k] += ms[k]; peak[k] = std::fmax(peak[k], ms[k]); }
			frames++;
			if (t5 - statStart >= 1000000000ull) {
				printf("fps %d | avg/max ms: game %.1f/%.1f sound %.1f/%.1f draw %.1f/%.1f swap %.1f/%.1f total %.1f/%.1f\n", frames,
				       sum[0] / frames, peak[0], sum[1] / frames, peak[1], sum[2] / frames, peak[2], sum[3] / frames, peak[3], sum[4] / frames, peak[4]);
				frames = 0; statStart = t5;
				for (int k = 0; k < 5; k++) sum[k] = peak[k] = 0;
			}
		}
	}
	sound.shutdown();
	SDL_GL_DestroyContext(gl);
	SDL_DestroyWindow(window);
	SDL_Quit();
	return 0;
}
