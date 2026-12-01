// Building SiN's gameplay library on the player's Mac. The release app doesn't
// contain Ritual's code: it carries Contents/Resources/gamebuild (build_game.sh,
// the port's patch, a checksum list of the original files) and builds
// libsin_game.dylib with Apple's Command Line Tools into ~/Games/SiN Recomp/game,
// from the source downloaded at a pinned commit (work/engine/gamebuild).
// Development builds keep the library next to the executable and never build.
#pragma once
#include <functional>
#include <string>

namespace sinclient {

// Apple's Command Line Tools (or Xcode) are installed: xcode-select knows a
// developer folder with clang++ in it. Never runs the compiler itself (without
// the tools, /usr/bin/clang++ opens macOS's install dialog).
// SIN_TEST_TOOLS_MISSING=1 answers no (testing the launcher).
bool buildToolsInstalled();
// Opens Apple's installer for the Command Line Tools (xcode-select --install);
// returns false if it couldn't be started.
bool installBuildTools();
// The Terminal command that does the same.
inline const char* buildToolsCommand() { return "xcode-select --install"; }

// Where the built library goes: ~/Games/SiN Recomp/game (SIN_GAME_DIR for testing).
std::string gameBuildDir();
// The library in `dir` built from this app's files (its build.id matches the
// one in `resources`), or "" if there's none or it's out of date.
std::string builtGameLibrary(const std::string& resources, const std::string& dir);
// Runs `resources`/build_game.sh all `dir`, reporting progress 0..1 with a short
// description; the script's output goes to the log (stdout). On failure `error`
// says why in a line.
bool buildGame(const std::string& resources, const std::string& dir,
               const std::function<void(float, const std::string&)>& progress, std::string& error);

} // namespace sinclient
