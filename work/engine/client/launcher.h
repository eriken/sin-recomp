// The launcher: the first screen of the app (skipped when a level or --at is
// given on the command line, for testing). It finds or imports the game data
// (from the player's SiN Gold, GOG's installer or Steam's folder, into
// ~/Games/SiN Recomp; Uninstall removes it again, keeping saves and settings), holds the start-up settings (intro movies) and starts
// the game as a separate process (main_sdl.cpp: this app with --play), staying
// open; while that game runs, Play doesn't start another. Drawn with the same console font as the in-game menu.
#pragma once
#include "options.h"
#include "renderer.h"
#include <atomic>
#include <chrono>
#include <mutex>
#include <string>
#include <thread>

namespace sinclient {

class Launcher {
public:
	enum class Key { Up, Down, Left, Right, Enter, Back };
	enum class Action { None, Play, ImportGog, ImportSteam, Uninstall, Quit, OptionsChanged };
	~Launcher() { if (worker_.joinable()) worker_.join(); }

	// dataReady: SiN Gold's data is where the game will look; dataPath: that folder.
	void setData(bool ready, const std::string& path) { dataReady_ = ready; dataPath_ = path; }
	// installed: there's an install to remove (Uninstall is offered); dir: where it is.
	void setInstalled(bool installed, const std::string& dir) { installed_ = installed; installDir_ = dir; if (!installed) confirm_ = false; }
	Action key(Key k, Options& options);
	void draw(Renderer& r, const View& v, const Options& options, bool logo);

	// Importing runs on a thread; the launcher shows its progress.
	void startImport(const std::string& image, const std::string& destination);
	bool importing() const { return importing_; }
	// Returns true once when an import has just finished (check importError()).
	bool importFinished();
	const std::string& importError() const { return importError_; }
	void setMessage(const std::string& m) { message_ = m; }

private:
	int selected_ = 0;
	bool dataReady_ = false, installed_ = false;
	bool confirm_ = false;   // Uninstall asked once: Enter again removes the data...
	std::chrono::steady_clock::time_point confirmUntil_;   // ...until then (kConfirmSeconds)
	static constexpr int kConfirmSeconds = 5;
	bool confirming();   // confirm_, cancelled once its time is up
	std::string dataPath_, message_, installDir_;
	std::thread worker_;
	std::atomic<bool> importing_{false}, finished_{false};
	std::mutex lock_;
	float progress_ = 0;
	std::string progressText_, importError_;
};

} // namespace sinclient
