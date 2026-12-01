#include "launcher.h"
#include "gamedata.h"
#include "menu.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace sinclient {

// Rows: Play, Import from GOG, Import from Steam, Intro movies, Uninstall, Quit (Full
// Screen is in the game's Video menu).
enum Row { RowPlay, RowGog, RowSteam, RowIntros, RowUninstall, RowQuit, RowCount };

bool Launcher::confirming() {
	if (confirm_ && std::chrono::steady_clock::now() >= confirmUntil_) confirm_ = false;
	return confirm_;
}

Launcher::Action Launcher::key(Key k, Options& o) {
	if (importing_) return Action::None;
	if (k != Key::Enter || !confirming()) confirm_ = false;   // anything but Enter again cancels Uninstall
	if (k == Key::Up) { selected_ = (selected_ + RowCount - 1) % RowCount; return Action::None; }
	if (k == Key::Down) { selected_ = (selected_ + 1) % RowCount; return Action::None; }
	if (k == Key::Back) return Action::Quit;
	bool change = k == Key::Left || k == Key::Right || k == Key::Enter;
	if (selected_ == RowIntros && change) { o.introMovies = !o.introMovies; return Action::OptionsChanged; }
	if (k != Key::Enter) return Action::None;
	switch (selected_) {
	case RowPlay: if (dataReady_) return Action::Play; message_ = "Import SiN Gold first, from GOG or Steam."; return Action::None;
	case RowGog: return Action::ImportGog;
	case RowSteam: return Action::ImportSteam;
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
	if (importing_) return;
	if (worker_.joinable()) worker_.join();
	importing_ = true;
	finished_ = false;
	importError_.clear();
	message_.clear();
	worker_ = std::thread([this, image, destination]() {
		std::string error;
		bool ok = importGameData(image, destination, [this](float p, const std::string& what) {
			std::lock_guard<std::mutex> g(lock_);
			progress_ = p;
			progressText_ = what;
		}, error);
		importError_ = ok ? "" : error.empty() ? "import failed" : error;
		importing_ = false;
		finished_ = true;
	});
}

bool Launcher::importFinished() {
	if (!finished_) return false;
	finished_ = false;
	if (worker_.joinable()) worker_.join();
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
	const char* rows[RowCount] = {"Play", "Import SiN Gold from GOG...", "Import SiN Gold from Steam...", "Intro movies at start", "Uninstall game data...", "Quit"};
	std::string values[RowCount] = {"", "", "", o.introMovies ? "On" : "Off", "", ""};
	float x = std::max(glyph, (v.width - 44 * glyph) / 2);
	for (int i = 0; i < RowCount; i++) {
		bool sel = i == selected_;
		bool off = (i == RowPlay && !dataReady_) || (i == RowUninstall && !installed_);
		const float* tint = off ? grey : sel ? hi : white;
		if (sel) Menu::text(r, v, ">", x, y, glyph, hi);
		Menu::text(r, v, rows[i], x + glyph * 2, y, glyph, tint);
		if (!values[i].empty()) Menu::text(r, v, "< " + values[i] + " >", x + glyph * 38, y, glyph, sel ? hi : white);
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
	if (importing_) {
		std::lock_guard<std::mutex> g(lock_);
		char line[160];
		snprintf(line, sizeof line, "Importing %s ... %d%%", progressText_.c_str(), int(progress_ * 100));
		status = line;
		float barW = 44 * glyph * 0.8f, bg[4] = {0.2f, 0.2f, 0.2f, 1}, fg[4] = {0.9f, 0.45f, 0.1f, 1};
		r.fillRect(x + glyph * 2, y + glyph * 1.5f, barW, glyph * 0.6f, bg, v);
		r.fillRect(x + glyph * 2, y + glyph * 1.5f, barW * progress_, glyph * 0.6f, fg, v);
	} else if (confirming()) {
		// Counts down; the launcher redraws at least 4 times a second.
		int left = int(std::ceil(std::chrono::duration<float>(confirmUntil_ - std::chrono::steady_clock::now()).count()));
		status = "Press Enter again within " + std::to_string(std::max(1, left)) + " s to remove the game data. Saves and settings are kept.";
	}
	else if (!message_.empty()) status = message_;
	else if (!importError_.empty()) status = "Import failed: " + importError_;
	else if (dataReady_) status = "Game data: " + tilde(dataPath_);
	else status = "No game data yet: import SiN Gold, from GOG or Steam.";
	Menu::text(r, v, status, x + glyph * 2, y, small, importError_.empty() && !confirm_ ? gold : hi);
	// What to pick, while an import item is selected.
	const char* hint = nullptr;
	if (selected_ == RowGog) hint = "Pick GOG's SiN Gold installer for Mac (sin_gold_...pkg) in Downloads.";
	if (selected_ == RowSteam) hint = "Pick Steam's SiN Gold folder (e.g. Downloads/SiN-Steam): see the read-me.";
	std::string uninstallHint = "Removes the game data from " + tilde(installDir_) + ". Saves and settings stay.";
	if (selected_ == RowUninstall && !confirm_) hint = uninstallHint.c_str();
	if (hint && !importing_) Menu::text(r, v, hint, x + glyph * 2, y + small * 2, small, grey);
	const char* help = "Up/Down select   Left/Right change   Enter choose   Esc quit";
	Menu::text(r, v, help, (v.width - strlen(help) * small) / 2, v.height - small * 4, small, grey);
#ifndef SIN_RECOMP_VERSION
#define SIN_RECOMP_VERSION "dev"
#endif
	std::string version = std::string("SiN Recomp ") + SIN_RECOMP_VERSION;
	Menu::text(r, v, version, v.width - (version.size() + 2) * small, v.height - small * 2, small, grey);
}

} // namespace sinclient
