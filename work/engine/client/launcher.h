// The launcher: the first screen of the app (skipped when a level or --at is
// given on the command line, for testing). It finds or imports the game data
// (from the player's SiN Gold, GOG's installer or Steam's folder, into
// ~/Games/SiN Recomp; Uninstall removes it again, keeping saves and settings),
// builds SiN's game code on this Mac when the app doesn't carry it (release
// builds: gamebuild.h; Apple's Command Line Tools first, "Install dependencies"),
// holds the start-up settings (intro movies) and starts the game as a separate
// process (main_sdl.cpp: this app with --play), staying open; while that game
// runs, Play doesn't start another. Drawn with the same console font as the
// in-game menu.
#pragma once
#include "options.h"
#include "renderer.h"
#include <atomic>
#include <chrono>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace sinclient {

class Launcher {
public:
	enum class Key { Up, Down, Left, Right, Enter, Back, Copy };
	enum class Action { None, Play, ImportGog, ImportSteam, Uninstall, Quit, OptionsChanged, InstallTools, CopyCommand };
	// Runs the game code's build (gamebuild.h buildGame) with a progress callback.
	using Builder = std::function<bool(const std::function<void(float, const std::string&)>&, std::string&)>;
	~Launcher() { if (worker_.joinable()) worker_.join(); }

	// dataReady: SiN Gold's data is where the game will look; dataPath: that folder.
	void setData(bool ready, const std::string& path) { dataReady_ = ready; dataPath_ = path; }
	// installed: there's an install to remove (Uninstall is offered); dir: where it is.
	void setInstalled(bool installed, const std::string& dir) { installed_ = installed; installDir_ = dir; if (!installed) confirm_ = false; }
	// The game code: needed = the app doesn't carry it, so it's built here, which
	// needs Apple's Command Line Tools (toolsReady); built = it's built and up to date.
	void setGameCode(bool needed, bool toolsReady, bool built);
	bool toolsMissing() const { return buildNeeded_ && !toolsReady_; }
	bool gameCodeReady() const { return !buildNeeded_ || built_; }
	void setBuilder(Builder b) { builder_ = std::move(b); }
	Action key(Key k, Options& options);
	// The mouse, in the same pixels as draw()'s view: hovering selects a row,
	// a click chooses it (as Enter) or, on the clipboard icon, copies the command.
	void hover(float x, float y);
	Action click(float x, float y, Options& options);
	// The command was copied: the icon flips to a check, and back after kCopiedSeconds.
	void copied();
	// Something moves on screen (the icon's flip): redraw often.
	bool animating() const;
	void draw(Renderer& r, const View& v, const Options& options, bool logo);

	// Importing (then building the game code, when it's needed and not built)
	// and building alone run on a thread; the launcher shows their progress.
	void startImport(const std::string& image, const std::string& destination);
	void startBuild(bool playAfter);
	bool busy() const { return busy_; }
	// Returns true once when a job has just finished (check jobError()); playAfter:
	// it was started by Play, which should now start the game.
	bool jobFinished(bool& playAfter);
	const std::string& jobError() const { return jobError_; }
	void setMessage(const std::string& m) { message_ = m; }

private:
	enum Row { RowInstall, RowPlay, RowGog, RowSteam, RowIntros, RowUninstall, RowQuit };
	std::vector<Row> rows() const;
	bool rowOff(Row row) const;
	Row selectedRow() const;
	void select(Row row);
	int selected_ = 0;
	struct Rect { float x = 0, y = 0, w = 0, h = 0; bool has(float px, float py) const { return px >= x && px < x + w && py >= y && py < y + h; } };
	std::vector<std::pair<Row, Rect>> rowRects_;   // where draw() put each row, for the mouse
	Rect iconRect_;                                 // the clipboard icon (none: w 0)
	bool iconHover_ = false;
	std::chrono::steady_clock::time_point copiedAt_;
	bool copiedShown_ = false;
	static constexpr float kCopiedSeconds = 5;
	void drawCopyIcon(Renderer& r, const View& v, float x, float y, float size);
	bool dataReady_ = false, installed_ = false;
	bool buildNeeded_ = false, toolsReady_ = true, built_ = true;
	bool confirm_ = false;   // Uninstall asked once: Enter again removes the data...
	std::chrono::steady_clock::time_point confirmUntil_;   // ...until then (kConfirmSeconds)
	static constexpr int kConfirmSeconds = 5;
	bool confirming();   // confirm_, cancelled once its time is up
	std::string dataPath_, message_, installDir_;
	Builder builder_;
	std::thread worker_;
	std::atomic<bool> busy_{false}, finished_{false};
	bool playAfter_ = false;
	std::mutex lock_;
	float progress_ = 0;
	std::string phase_, progressText_, jobError_;
};

} // namespace sinclient
