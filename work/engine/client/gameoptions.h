// Port options that change how the original plays, done through the game's own
// script commands and data (never engine code), so turning one off gives back
// the original.
#pragma once
#include "../engine.h"
#include <cstring>
#include <set>
#include <string>

namespace sinclient {

// Harmless Rats (Game Options, cvar port_harmlessrats, on by default). Each
// rat's AI states come from global/rat.scr: on seeing an enemy or being bumped
// it goes to simple_sightenemy, then wandermeleeattack (chase and bite). With
// the option on, every rat in the level gets those states pointed at rat.scr's
// own idle (wandering) and is sent to idle once, through the same script
// commands the level scripts use; with it off, they get rat.scr's originals
// (the same as they spawn with, so only rats saved with the option on change).
// It runs after each game frame for rats not yet done, so it reaches
// rats in a fresh level, in a loaded save and when the option changes mid-game.
// Rats can still be hurt and killed.
//
// Never replace a game script under its own name: saves record script threads
// by file and position, and a changed global/rat.scr crashed loading older
// saves (G_ProcessPendingEvents). global/rat_harmless.scr is kept in memory
// only because saves from 2026-11-17's first version point into it.
class HarmlessRats {
public:
	bool on = true;

	void update(sinengine::Engine& e) {
		if (!e.game || !e.edict(1)->client) return;
		if (!providedCopy_) { provideOldCopy(e.fs); providedCopy_ = true; }
		// A new level or load, or the option changed: every rat again. Off also
		// gives rats saved with the option on their original states back.
		if (e.levelSerial != serial_ || on != applied_) {
			serial_ = e.levelSerial;
			applied_ = on;
			done_.clear();
		}
		std::string lines;
		for (int i = 2; i < e.game->num_edicts; i++) {
			const edict_t* x = e.edict(i);
			if (!x->inuse || !x->s.modelindex || done_.count(i)) continue;
			const std::string& model = e.configstrings[CS_MODELS + x->s.modelindex];
			if (model != "models/rat.def") continue;
			done_.insert(i);
			std::string n = "*" + std::to_string(i);
			for (const char* s : {"sightenemy", "default_sightenemy"})
				lines += n + " definestate " + s + (on ? " global/rat.scr::idle\n" : " global/baseai.scr::simple_sightenemy\n");
			lines += n + " definestate simpleattack " + (on ? "global/rat.scr::idle\n" : "global/baseai.scr::wandermeleeattack\n");
			for (const char* s : {"activate", "use"})
				lines += n + " definestate " + s + (on ? " global/rat.scr::idle\n" : " global/baseai.scr::attackentity\n");
			if (on) lines += n + " state idle\n";
			e.runScript(lines);   // one script per rat: the lines go into its name
			lines.clear();
		}
	}

private:
	int serial_ = -1;
	bool applied_ = false, providedCopy_ = false;
	std::set<int> done_;

	static void provideOldCopy(sinengine::FileSystem& fs) {
		sinengine::Bytes scr;
		if (!fs.read("global/rat.scr", scr)) return;
		std::string script(scr.begin(), scr.end());
		for (const char* attack : {"global/baseai.scr::simple_sightenemy", "global/baseai.scr::wandermeleeattack", "global/baseai.scr::attackentity"})
			for (size_t at = 0; (at = script.find(attack, at)) != std::string::npos; at += 4) script.replace(at, strlen(attack), "idle");
		fs.addFile("global/rat_harmless.scr", script);
	}
};

} // namespace sinclient
