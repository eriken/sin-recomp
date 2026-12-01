#include "launcher.h"
#include "gamedata.h"
#include "gamebuild.h"
#include "menu.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace sinclient {

// Rows: Install dependencies and Copy the Terminal command (only while Apple's
// Command Line Tools are missing and the game code has to be built here), Play,
// Import from GOG, Import from Steam, Intro movies, Uninstall, Quit (Full Screen
// is in the game's Video menu).
std::vector<Launcher::Row> Launcher::rows() const {
	std::vector<Row> r;
	if (toolsMissing()) { r.push_back(RowInstall); r.push_back(RowCopy); }
	for (Row x : {RowPlay, RowGog, RowSteam, RowIntros, RowUninstall, RowQuit}) r.push_back(x);
	return r;
}

// Greyed out (still selectable: Enter says why).
bool Launcher::rowOff(Row row) const {
	switch (row) {
	case RowPlay: return !dataReady_ || (!gameCodeReady() && !toolsReady_);
	case RowGog: case RowSteam: return toolsMissing();
	case RowUninstall: return !installed_;
	default: return false;
	}
}

Launcher::Row Launcher::selectedRow() const {
	auto r = rows();
	return r[std::min<size_t>(selected_, r.size() - 1)];
}

void Launcher::select(Row row) {
	auto r = rows();
	for (size_t i = 0; i < r.size(); i++) if (r[i] == row) selected_ = int(i);
}

void Launcher::setGameCode(bool needed, bool toolsReady, bool built) {
	Row was = selectedRow();
	bool missingBefore = toolsMissing();
	buildNeeded_ = needed;
	toolsReady_ = toolsReady;
	built_ = built;
	if (toolsMissing() && !missingBefore) select(RowInstall);   // the first thing to do
	else if (!toolsMissing() && (was == RowInstall || was == RowCopy)) select(dataReady_ ? RowPlay : RowGog);
	else select(was);
}

bool Launcher::confirming() {
	if (confirm_ && std::chrono::steady_clock::now() >= confirmUntil_) confirm_ = false;
	return confirm_;
}

Launcher::Action Launcher::key(Key k, Options& o) {
	if (busy_) return Action::None;
	if (k != Key::Enter || !confirming()) confirm_ = false;   // anything but Enter again cancels Uninstall
	int n = int(rows().size());
	if (k == Key::Up) { selected_ = (selected_ + n - 1) % n; return Action::None; }
	if (k == Key::Down) { selected_ = (selected_ + 1) % n; return Action::None; }
	if (k == Key::Back) return Action::Quit;
	bool change = k == Key::Left || k == Key::Right || k == Key::Enter;
	Row row = selectedRow();
	if (row == RowIntros && change) { o.introMovies = !o.introMovies; return Action::OptionsChanged; }
	if (k != Key::Enter) return Action::None;
	const char* toolsFirst = "First install Apple's Command Line Tools (Install dependencies, at the top).";
	switch (row) {
	case RowInstall: return Action::InstallTools;
	case RowCopy: return Action::CopyCommand;
	case RowPlay:
		if (!dataReady_) { message_ = toolsMissing() ? toolsFirst : "Import SiN Gold first, from GOG or Steam."; return Action::None; }
		if (!gameCodeReady()) {
			if (!toolsReady_) { message_ = toolsFirst; return Action::None; }
			startBuild(true);   // then the game starts
			return Action::None;
		}
		return Action::Play;
	case RowGog: if (toolsMissing()) { message_ = toolsFirst; return Action::None; } return Action::ImportGog;
	case RowSteam: if (toolsMissing()) { message_ = toolsFirst; return Action::None; } return Action::ImportSteam;
	case RowUninstall:
		if (!installed_) { message_ = "Nothing to uninstall."; return Action::None; }
		if (!confirm_) {
			confirm_ = true;
			confirmUntil_ = std::chrono::steady_clock::now() + std::chrono::seconds(kConfirmSeconds);
			return Action::None;
		}
		confirm_ = false;
		return Action::Uninstall;
	case RowQuit: return Action::Quit;
	default: return Action::None;
	}
}

void Launcher::startImport(const std::string& image, const std::string& destination) {
	if (busy_) return;
	if (worker_.joinable()) worker_.join();
	busy_ = true;
	finished_ = false;
	playAfter_ = false;
	jobError_.clear();
	message_.clear();
	bool build = buildNeeded_ && !built_ && builder_;
	worker_ = std::thread([this, image, destination, build]() {
		auto report = [this](const char* phase) {
			return [this, phase](float p, const std::string& what) {
				std::lock_guard<std::mutex> g(lock_);
				phase_ = phase;
				progress_ = p;
				progressText_ = what;
			};
		};
		std::string error;
		bool ok = importGameData(image, destination, report("import"), error);
		if (!ok) jobError_ = "Import failed: " + (error.empty() ? std::string("unknown error") : error);
		// The game code next, so Play is ready when this is done.
		else if (build && !builder_(report("build"), error)) jobError_ = "Imported, but building SiN's game code failed: " + error;
		busy_ = false;
		finished_ = true;
	});
}

void Launcher::startBuild(bool playAfter) {
	if (busy_ || !builder_) return;
	if (worker_.joinable()) worker_.join();
	busy_ = true;
	finished_ = false;
	playAfter_ = playAfter;
	jobError_.clear();
	message_.clear();
	worker_ = std::thread([this]() {
		std::string error;
		bool ok = builder_([this](float p, const std::string& what) {
			std::lock_guard<std::mutex> g(lock_);
			phase_ = "build";
			progress_ = p;
			progressText_ = what;
		}, error);
		if (!ok) jobError_ = "Building SiN's game code failed: " + error;
		busy_ = false;
		finished_ = true;
	});
}

bool Launcher::jobFinished(bool& playAfter) {
	if (!finished_) return false;
	finished_ = false;
	if (worker_.joinable()) worker_.join();
	playAfter = playAfter_ && jobError_.empty();
	playAfter_ = false;
	return true;
}

void Launcher::draw(Renderer& r, const View& v, const Options& o, bool logo) {
	float s = std::max(1.f, std::floor(v.height / 480.f));
	float glyph = 8 * s * 1.5f, small = 8 * s;
	float black[4] = {0.02f, 0.02f, 0.03f, 1};
	r.fillRect(0, 0, float(v.width), float(v.height), black, v);
	float y = v.height * 0.08f;
	if (logo) {
		int lw = 256, lh = 128;
		r.picSize("pics/sin_logo1.tga", lw, lh);
		r.drawPic("pics/sin_logo1.tga", (v.width - lw * s) / 2, y, lw * s, lh * s, v);
		y += lh * s + glyph;
	} else {
		float red[4] = {0.9f, 0.15f, 0.1f, 1};
		float big = glyph * 3;
		Menu::text(r, v, "SiN", (v.width - 3 * big) / 2, y, big, red);
		y += big * 2;
	}
	float gold[4] = {1.0f, 0.75f, 0.3f, 1}, white[4] = {0.85f, 0.85f, 0.85f, 1}, hi[4] = {1.0f, 0.55f, 0.15f, 1}, grey[4] = {0.55f, 0.55f, 0.55f, 1};
	auto list = rows();
	Row sel = selectedRow();
	float x = std::max(glyph, (v.width - 44 * glyph) / 2);
	for (Row row : list) {
		const char* label = "";
		std::string value;
		switch (row) {
		case RowInstall: label = "Install dependencies..."; break;
		case RowCopy: label = "Copy the Terminal command"; break;
		case RowPlay: label = "Play"; break;
		case RowGog: label = "Import SiN Gold from GOG..."; break;
		case RowSteam: label = "Import SiN Gold from Steam..."; break;
		case RowIntros: label = "Intro movies at start"; value = o.introMovies ? "On" : "Off"; break;
		case RowUninstall: label = "Uninstall game data..."; break;
		case RowQuit: label = "Quit"; break;
		}
		bool on = row == sel;
		const float* tint = rowOff(row) ? grey : on ? hi : white;
		if (on) Menu::text(r, v, ">", x, y, glyph, hi);
		Menu::text(r, v, label, x + glyph * 2, y, glyph, tint);
		if (!value.empty()) Menu::text(r, v, "< " + value + " >", x + glyph * 38, y, glyph, on ? hi : white);
		y += glyph * 1.6f;
	}
	y += glyph;
	auto tilde = [](std::string p) {   // /Users/x/Games/... reads as ~/Games/...
		const char* h = getenv("HOME");
		if (h && *h && p.compare(0, strlen(h), h) == 0) p = "~" + p.substr(strlen(h));
		return p;
	};
	// Status: where the data is, the import's progress, or a message.
	std::string status;
	bool problem = false;
	if (busy_) {
		std::lock_guard<std::mutex> g(lock_);
		char line[200];
		if (phase_ == "import") snprintf(line, sizeof line, "Importing %s ... %d%%", progressText_.c_str(), int(progress_ * 100));
		else snprintf(line, sizeof line, "%s ... %d%%", progressText_.empty() ? "Building SiN's game code" : progressText_.c_str(), int(progress_ * 100));
		status = line;
		float barW = 44 * glyph * 0.8f, bg[4] = {0.2f, 0.2f, 0.2f, 1}, fg[4] = {0.9f, 0.45f, 0.1f, 1};
		r.fillRect(x + glyph * 2, y + glyph * 1.5f, barW, glyph * 0.6f, bg, v);
		r.fillRect(x + glyph * 2, y + glyph * 1.5f, barW * progress_, glyph * 0.6f, fg, v);
	} else if (confirming()) {
		// Counts down; the launcher redraws at least 4 times a second.
		int left = int(std::ceil(std::chrono::duration<float>(confirmUntil_ - std::chrono::steady_clock::now()).count()));
		status = "Press Enter again within " + std::to_string(std::max(1, left)) + " s to remove the game data. Saves and settings are kept.";
		problem = true;
	}
	else if (!message_.empty()) status = message_;
	else if (!jobError_.empty()) { status = jobError_; problem = true; }
	else if (toolsMissing()) status = "First install Apple's Command Line Tools: they build SiN's game code here.";
	else if (dataReady_ && !gameCodeReady()) status = "Ready: Play builds SiN's game code first (under a minute).";
	else if (dataReady_) status = "Game data: " + tilde(dataPath_);
	else status = "No game data yet: import SiN Gold, from GOG or Steam.";
	Menu::text(r, v, status, x + glyph * 2, y, small, problem ? hi : gold);
	// What to pick, while an import item is selected.
	const char* hint = nullptr;
	if (sel == RowInstall) hint = "Opens Apple's installer for its free Command Line Tools: click Install there.";
	std::string copyHint = std::string("Copies \"") + buildToolsCommand() + "\", for Terminal, if the installer won't open.";
	if (sel == RowCopy) hint = copyHint.c_str();
	if (sel == RowGog) hint = "Pick GOG's SiN Gold installer for Mac (sin_gold_...pkg) in Downloads.";
	if (sel == RowSteam) hint = "Pick Steam's SiN Gold folder (e.g. Downloads/SiN-Steam): see the project page.";
	std::string uninstallHint = "Removes the game data and game code from " + tilde(installDir_) + ". Saves stay.";
	if (sel == RowUninstall && !confirm_) hint = uninstallHint.c_str();
	if (hint && !busy_) Menu::text(r, v, hint, x + glyph * 2, y + small * 2, small, grey);
	const char* help = "Up/Down select   Left/Right change   Enter choose   Esc quit";
	Menu::text(r, v, help, (v.width - strlen(help) * small) / 2, v.height - small * 4, small, grey);
#ifndef SIN_RECOMP_VERSION
#define SIN_RECOMP_VERSION "dev"
#endif
	std::string version = std::string("SiN Recomp ") + SIN_RECOMP_VERSION;
	Menu::text(r, v, version, v.width - (version.size() + 2) * small, v.height - small * 2, small, grey);
}

} // namespace sinclient
