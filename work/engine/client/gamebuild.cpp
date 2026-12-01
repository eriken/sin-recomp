#include "gamebuild.h"
#include "gamedata.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <spawn.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>

extern char** environ;

namespace sinclient {

static bool isFile(const std::string& p) { struct stat st; return stat(p.c_str(), &st) == 0 && S_ISREG(st.st_mode); }

// A single-quoted shell word ('it'\''s').
static std::string quote(const std::string& s) {
	std::string q = "'";
	for (char c : s) q += c == '\'' ? std::string("'\\''") : std::string(1, c);
	return q + "'";
}

static std::string readFirstLine(const std::string& path) {
	std::ifstream in(path);
	std::string line;
	std::getline(in, line);
	return line;
}

bool buildToolsInstalled() {
	if (const char* t = getenv("SIN_TEST_TOOLS_MISSING"); t && *t == '1') return false;
	std::string dir;
	if (FILE* p = popen("/usr/bin/xcode-select -p 2>/dev/null", "r")) {
		char line[1024];
		if (fgets(line, sizeof line, p)) dir = line;
		pclose(p);
	}
	while (!dir.empty() && (dir.back() == '\n' || dir.back() == '/')) dir.pop_back();
	if (dir.empty()) return false;
	// Command Line Tools: <dir>/usr/bin; Xcode: its default toolchain.
	return isFile(dir + "/usr/bin/clang++") || isFile(dir + "/Toolchains/XcodeDefault.xctoolchain/usr/bin/clang++");
}

bool installBuildTools() {
	const char* argv[] = {"/usr/bin/xcode-select", "--install", nullptr};
	pid_t pid = 0;
	if (posix_spawn(&pid, argv[0], nullptr, nullptr, (char* const*)argv, environ) != 0) return false;
	// It opens Apple's installer and returns; reap it off the launcher's thread.
	std::thread([pid]() { int status = 0; waitpid(pid, &status, 0); }).detach();
	return true;
}

std::string gameBuildDir() {
	if (const char* d = getenv("SIN_GAME_DIR"); d && *d) return d;   // testing
	return installDir() + "/game";
}

std::string builtGameLibrary(const std::string& resources, const std::string& dir) {
	std::string want = readFirstLine(resources + "/build.id");
	if (want.empty() || !isFile(dir + "/libsin_game.dylib")) return "";
	return readFirstLine(dir + "/build.id") == want ? dir + "/libsin_game.dylib" : "";
}

bool buildGame(const std::string& resources, const std::string& dir,
               const std::function<void(float, const std::string&)>& progress, std::string& error) {
	std::string command = "/bin/sh " + quote(resources + "/build_game.sh") + " all " + quote(dir) + " 2>&1";
	printf("gamebuild: %s\n", command.c_str());
	fflush(stdout);
	FILE* p = popen(command.c_str(), "r");
	if (!p) { error = "couldn't start the build"; return false; }
	char buf[4096];
	int total = 0, compiled = 0;
	std::string last;
	// The compile step is most of the time: progress runs 0.10..0.98 over it.
	while (fgets(buf, sizeof buf, p)) {
		std::string line = buf;
		while (!line.empty() && (line.back() == '\n' || line.back() == '\r')) line.pop_back();
		if (line.empty()) continue;
		if (line.compare(0, 9, "compiled ") == 0) {
			compiled++;
			if (total > 0) progress(0.10f + 0.88f * compiled / total, "Compiling SiN's game code");
			continue;
		}
		printf("gamebuild: %s\n", line.c_str());
		if (line.compare(0, 9, "progress ") == 0) {
			char* end = nullptr;
			float f = strtof(line.c_str() + 9, &end);
			progress(f, end && *end == ' ' ? std::string(end + 1) : std::string());
		} else if (line.compare(0, 6, "total ") == 0) total = atoi(line.c_str() + 6);
		else if (line.compare(0, 7, "error: ") == 0) last = line.substr(7);
		else last = line;
	}
	int status = pclose(p);
	fflush(stdout);
	bool ok = WIFEXITED(status) && WEXITSTATUS(status) == 0 && !builtGameLibrary(resources, dir).empty();
	if (!ok) error = last.empty() ? "building SiN's game code failed" : last;
	return ok;
}

} // namespace sinclient
