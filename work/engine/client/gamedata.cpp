#include "gamedata.h"
#include <strings.h>
#include <cstdlib>
#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

extern char** environ;

namespace sinclient {

static std::string lower(std::string s) { for (char& c : s) c = char(tolower((unsigned char)c)); return s; }

// SiN Gold's data, in one of two layouts:
// - GOG (its macOS installer; also a Windows install of GOG's or a disc's): pak0..5.sin, the
//   original CD's pak0..3 (unchanged) plus the 1.11 patch archives pak4..5, and
//   movies/*.avi.
// - Steam (Nightdive's 2015 re-release): pak0..1.sin (the same files repacked, a few
//   maps and textures updated), English dialogue scripts, menus and menu pictures
//   loose under locale/en, and movies/*.ogv (the same films as Theora/Vorbis).
static const int kPaks = 6, kSteamPaks = 2;
enum class DataKind { None, Gold, Steam, CdOnly };

static bool isArchive(const std::filesystem::path& dir, int i) {
	std::ifstream a(dir / ("pak" + std::to_string(i) + ".sin"), std::ios::binary);
	char magic[4] = {};
	a.read(magic, 4);
	return memcmp(magic, "SPAK", 4) == 0;
}

static DataKind dataKind(const std::filesystem::path& dir) {
	int n = 0;
	while (n < 10 && isArchive(dir, n)) n++;
	std::error_code ec;
	if (n >= kPaks) return DataKind::Gold;
	if (n == kSteamPaks && std::filesystem::is_directory(dir / "locale" / "en", ec)) return DataKind::Steam;
	if (n == 4) return DataKind::CdOnly;
	return DataKind::None;
}

// Checks `dir` holds SiN Gold's data (either layout).
static bool checkArchives(const std::string& dir, std::string& error) {
	DataKind k = dataKind(dir);
	if (k == DataKind::Gold || k == DataKind::Steam) return true;
	error = k == DataKind::CdOnly ? "only the original CD's archives (pak0..3.sin) are there" : "SiN Gold's archives (pak0.sin ...) are missing";
	return false;
}

// After an import: takes away what an earlier import of the other layout left
// (archives past this one's, Steam's loose files, the other kind of movies), so the
// two never mix.
static void removeStale(const std::filesystem::path& dest, DataKind kind) {
	std::error_code ec;
	for (int i = kind == DataKind::Steam ? kSteamPaks : kPaks; i < 10; i++) std::filesystem::remove(dest / ("pak" + std::to_string(i) + ".sin"), ec);
	if (kind != DataKind::Steam) std::filesystem::remove_all(dest / "locale", ec);
	const char* other = kind == DataKind::Steam ? ".avi" : ".ogv";
	std::vector<std::filesystem::path> drop;
	for (auto it = std::filesystem::directory_iterator(dest / "movies", ec); !ec && it != std::filesystem::directory_iterator(); it.increment(ec))
		if (lower(it->path().extension().string()) == other) drop.push_back(it->path());
	for (auto& p : drop) std::filesystem::remove(p, ec);
}

static const char* kNotGold =
	"this is the original SiN (version 1.00). SiN Recomp needs SiN Gold, from GOG or Steam";

// Runs a command (no shell) and waits, calling `tick` about 10 times a second meanwhile.
static bool run(const std::vector<std::string>& args, const std::function<void()>& tick, std::string& error) {
	std::vector<char*> argv;
	for (auto& a : args) argv.push_back(const_cast<char*>(a.c_str()));
	argv.push_back(nullptr);
	pid_t pid = 0;
	if (posix_spawn(&pid, argv[0], nullptr, nullptr, argv.data(), environ) != 0) { error = "can't run " + args[0]; return false; }
	for (;;) {
		int status = 0;
		pid_t r = waitpid(pid, &status, WNOHANG);
		if (r == pid) {
			if (WIFEXITED(status) && WEXITSTATUS(status) == 0) return true;
			error = args[0] + " failed";
			return false;
		}
		if (r < 0) { error = "lost track of " + args[0]; return false; }
		tick();
		usleep(100000);
	}
}

static uint64_t treeSize(const std::filesystem::path& dir) {
	std::error_code ec;
	uint64_t total = 0;
	for (auto it = std::filesystem::recursive_directory_iterator(dir, ec); !ec && it != std::filesystem::recursive_directory_iterator(); it.increment(ec))
		if (it->is_regular_file(ec)) total += it->file_size(ec);
	return total;
}

// GOG's SiN Gold installer for macOS (.pkg): a xar archive whose package.pkg/Scripts
// (a gzipped cpio) holds a Wine bottle with "GOG Games/Sin Gold/base". The system's
// tar reads both; only the archives and movies are taken out, nothing is installed or run.
static bool importGogPackage(const std::string& pkg, const std::string& destination,
                             const std::function<void(float, const std::string&)>& progress, std::string& error) {
	namespace fs = std::filesystem;
	std::error_code ec;
	fs::path work = fs::path(destination) / ".gog-import";
	fs::remove_all(work, ec);
	fs::create_directories(work / "out", ec);
	if (ec) { error = "can't write " + work.string(); return false; }
	uint64_t pkgSize = fs::file_size(pkg, ec);
	progress(0, "SiN Gold installer");
	if (!run({"/usr/bin/tar", "-xf", pkg, "-C", work.string(), "package.pkg/Scripts"}, [&]() {
		    std::error_code e;
		    uint64_t got = fs::file_size(work / "package.pkg/Scripts", e);
		    progress(pkgSize && !e ? 0.4f * std::min(1.f, float(double(got) / double(pkgSize))) : 0.f, "SiN Gold installer");
	    }, error)) { fs::remove_all(work, ec); error = "can't read the installer (" + error + ")"; return false; }
	fs::path scripts = work / "package.pkg/Scripts";
	uint64_t packed = fs::file_size(scripts, ec);
	if (ec || !packed) { fs::remove_all(work, ec); error = "this isn't GOG's SiN Gold installer (no game files inside)"; return false; }
	if (!run({"/usr/bin/tar", "-xf", scripts.string(), "-C", (work / "out").string(),
	          "--include", "*/Sin Gold/base/pak*.sin", "--include", "*/Sin Gold/base/movies/*.avi"}, [&]() {
		    // The game files are most of the installer; the rest is the Wine bottle.
		    progress(0.4f + 0.55f * std::min(1.f, float(double(treeSize(work / "out")) / (double(packed) * 0.9))), "game data");
	    }, error)) { fs::remove_all(work, ec); error = "can't unpack the installer (" + error + ")"; return false; }
	// Move what was found into place (same volume: a rename).
	fs::create_directories(fs::path(destination) / "movies", ec);
	int paks = 0;
	for (auto it = fs::recursive_directory_iterator(work / "out", ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
		if (!it->is_regular_file(ec)) continue;
		std::string name = lower(it->path().filename().string());
		bool movie = it->path().parent_path().filename() == "movies";
		fs::path target = fs::path(destination) / (movie ? "movies/" + name : name);
		fs::remove(target, ec);
		fs::rename(it->path(), target, ec);
		if (ec) { fs::remove_all(work, ec); error = "can't move " + name + " into place"; return false; }
		if (!movie) paks++;
	}
	fs::remove_all(work, ec);
	if (paks == 0) { error = "this isn't GOG's SiN Gold installer (no game archives inside)"; return false; }
	if (!checkArchives(destination, error)) return false;
	removeStale(destination, DataKind::Gold);
	progress(1, "done");
	return true;
}

// An installed SiN Gold: the game's folder (or its base folder, or the sin.exe in it),
// from Steam (steamcmd's download, or a Windows PC's Steam library); a Windows
// install of GOG's SiN Gold has the GOG layout and works too.
static bool importFolder(const std::string& chosen, const std::string& destination,
                         const std::function<void(float, const std::string&)>& progress, std::string& error) {
	namespace fs = std::filesystem;
	std::error_code ec;
	fs::path src = chosen;
	if (!fs::is_directory(src, ec)) src = src.parent_path();
	if (isArchive(src / "base", 0)) src /= "base";
	DataKind kind = dataKind(src);
	if (kind == DataKind::CdOnly) { error = kNotGold; return false; }
	if (kind == DataKind::None) { error = "no SiN Gold in this folder (no base/pak0.sin): pick the folder steamcmd downloaded, e.g. Downloads/SiN-Steam"; return false; }
	std::vector<std::pair<fs::path, fs::path>> copy;   // source, path under destination
	for (int i = 0; i < (kind == DataKind::Steam ? kSteamPaks : kPaks); i++) copy.push_back({src / ("pak" + std::to_string(i) + ".sin"), "pak" + std::to_string(i) + ".sin"});
	const char* movieExt = kind == DataKind::Steam ? ".ogv" : ".avi";
	for (auto it = fs::directory_iterator(src / "movies", ec); !ec && it != fs::directory_iterator(); it.increment(ec))
		if (it->is_regular_file(ec) && lower(it->path().extension().string()) == movieExt) copy.push_back({it->path(), "movies/" + lower(it->path().filename().string())});
	if (kind == DataKind::Steam) {
		fs::path locale = src / "locale" / "en";
		for (auto it = fs::recursive_directory_iterator(locale, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec))
			if (it->is_regular_file(ec)) copy.push_back({it->path(), "locale/en" / it->path().lexically_relative(locale)});
	}
	uint64_t total = 0, done = 0;
	for (auto& c : copy) total += fs::file_size(c.first, ec);
	for (auto& [from, rel] : copy) {
		fs::path target = fs::path(destination) / rel;
		uint64_t size = fs::file_size(from, ec);
		fs::create_directories(target.parent_path(), ec);
		if (fs::exists(target, ec) && fs::file_size(target, ec) == size && rel.extension() != ".sin") { done += size; continue; }
		// Write beside, then rename, so a cancelled import never leaves half a file.
		fs::path part = target.string() + ".part";
		FILE* in = fopen(from.c_str(), "rb");
		FILE* out = in ? fopen(part.c_str(), "wb") : nullptr;
		if (!out) { if (in) fclose(in); error = "can't copy " + rel.string(); return false; }
		std::vector<uint8_t> buffer(1 << 20);
		size_t n;
		bool ok = true;
		while ((n = fread(buffer.data(), 1, buffer.size(), in)) > 0) {
			if (fwrite(buffer.data(), 1, n, out) != n) { ok = false; break; }
			done += n;
			progress(total ? float(double(done) / double(total)) : 1.f, rel.filename().string());
		}
		ok = ok && !ferror(in);
		fclose(in);
		if (fclose(out) != 0) ok = false;
		if (!ok) { fs::remove(part, ec); error = "copying " + rel.string() + " failed"; return false; }
		fs::rename(part, target, ec);
		if (ec) { error = "can't finish " + target.string(); return false; }
	}
	if (!checkArchives(destination, error)) return false;
	removeStale(destination, kind);
	progress(1, "done");
	return true;
}

bool importGameData(const std::string& source, const std::string& destination,
                    const std::function<void(float, const std::string&)>& progress, std::string& error) {
	std::error_code ec;
	std::filesystem::path p = source;
	if (std::filesystem::is_directory(p, ec) || lower(p.filename().string()) == "sin.exe") return importFolder(source, destination, progress, error);
	if (lower(p.extension().string()) == ".pkg") return importGogPackage(source, destination, progress, error);
	error = "pick GOG's SiN Gold installer (.pkg) or Steam's SiN Gold folder";
	return false;
}

static std::string home() { const char* h = getenv("HOME"); return h ? h : "."; }
std::string installDir() { return home() + "/Games/SiN Recomp"; }
std::string legacyInstallDir() { return home() + "/Library/Application Support/SiN Recomp/baseq2"; }

// The game data's files and folders directly in `dir` (see gamedata.h).
static std::vector<std::filesystem::path> gameFiles(const std::filesystem::path& dir) {
	std::vector<std::filesystem::path> out;
	std::error_code ec;
	for (auto it = std::filesystem::directory_iterator(dir, ec); !ec && it != std::filesystem::directory_iterator(); it.increment(ec)) {
		std::string name = lower(it->path().filename().string());
		bool pak = name.size() > 7 && name.compare(0, 3, "pak") == 0 && name.compare(name.size() - 4, 4, ".sin") == 0;
		bool part = name.size() > 5 && name.compare(name.size() - 5, 5, ".part") == 0;
		// vm_*.cfg: video presets the old disc import copied too.
		bool vm = name.compare(0, 3, "vm_") == 0 && name.size() > 7 && name.compare(name.size() - 4, 4, ".cfg") == 0;
		if (pak || part || vm || name == "movies" || name == "locale" || name == ".gog-import" || name == "game") out.push_back(it->path());
	}
	return out;
}

static void removeIfEmpty(const std::filesystem::path& dir) {
	std::error_code ec;
	std::filesystem::remove(dir / ".DS_Store", ec);   // Finder's, if it's the only thing left
	if (std::filesystem::is_empty(dir, ec) && !ec) std::filesystem::remove(dir, ec);
}

bool uninstallGameData(const std::string& dir, std::string& error) {
	std::error_code ec;
	if (!std::filesystem::is_directory(dir, ec)) return true;   // nothing installed
	for (auto& p : gameFiles(dir)) {
		std::filesystem::remove_all(p, ec);
		if (ec) { error = "can't remove " + p.string(); return false; }
	}
	removeIfEmpty(dir);
	return true;
}

bool moveGameData(const std::string& from, const std::string& to, std::string& error) {
	namespace fs = std::filesystem;
	std::error_code ec;
	fs::create_directories(to, ec);
	if (ec) { error = "can't make " + to; return false; }
	for (auto& p : gameFiles(from)) {
		fs::path target = fs::path(to) / p.filename();
		fs::remove_all(target, ec);
		fs::rename(p, target, ec);
		if (ec) { error = "can't move " + p.string() + " to " + to; return false; }
	}
	removeIfEmpty(from);
	return true;
}

bool isGoldData(const std::string& dir) {
	std::string error;
	return checkArchives(dir, error);
}

} // namespace sinclient
