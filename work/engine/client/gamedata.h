// SiN Gold's game data: importing it from GOG's macOS installer (.pkg) or Steam's
// SiN Gold folder into the folder the game reads, and checking a folder holds it.
// Nothing is installed or run.
#pragma once
#include <functional>
#include <string>

namespace sinclient {

// Copies SiN Gold's data into `destination`, reporting progress 0..1 with a short
// description: from GOG's .pkg (pak0..5.sin: the CD's pak0..3 plus the 1.11 patch
// archives pak4..5, and movies/*.avi) or from an installed game's folder (or the
// sin.exe in it): Steam's (pak0..1.sin, locale/en, movies/*.ogv), or a Windows
// install of GOG's. The original 1.00 game (no pak4/pak5) is refused. Movies already
// there with the right size are kept; what an earlier import of the other layout
// left is removed.
bool importGameData(const std::string& source, const std::string& destination,
                    const std::function<void(float, const std::string&)>& progress, std::string& error);

// Where the launcher installs the game data: ~/Games/SiN Recomp. Saves and
// config.txt stay in ~/Library/Application Support/SiN Recomp, which an import
// or uninstall never touches. legacyInstallDir() is where versions up to 0.1.31
// put it (Application Support/SiN Recomp/baseq2).
std::string installDir();
std::string legacyInstallDir();

// The game data's own files in `dir`: pak*.sin, movies/, locale/, game/ (SiN's
// game code built on this Mac, gamebuild.h), an unfinished import's leftovers
// (.gog-import, *.part) and the old disc import's vm_*.cfg. Nothing else is ever
// moved or removed.
// Removes them (and `dir` itself if that leaves it empty). Returns false if
// something couldn't be removed.
bool uninstallGameData(const std::string& dir, std::string& error);
// Moves them from `from` into `to` (renames: the same disk), then tidies `from`
// as uninstallGameData does. Used once to move an old install to installDir().
bool moveGameData(const std::string& from, const std::string& to, std::string& error);

// `dir` holds SiN Gold's data: GOG's (pak0..5.sin) or Steam's (pak0..1.sin + locale/en).
bool isGoldData(const std::string& dir);

} // namespace sinclient
