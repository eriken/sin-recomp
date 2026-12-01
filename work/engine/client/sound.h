// SiN client sound: mixes the sounds the game starts (gi.sound / gi.positioned_sound),
// entity looping sounds (entity_state_t.sound) and the client-side sound commands in
// .def animation frames (randomsound, localsound, footstep). Spatialization follows
// Quake II's client (distance falloff by attenuation, left/right pan). Nothing here
// knows about particular maps or entities.
#pragma once
#include "../engine.h"
#include "renderer.h"
#include "framecmds.h"
#include <SDL3/SDL.h>
#include <deque>
#include <map>
#include <mutex>
#include <random>
#include <string>
#include <vector>

namespace sinclient {

class Sound {
public:
	bool init();                 // opens the default playback device; false = run silent
	void shutdown();
	// Once per display frame, after the game ran: starts new sounds, updates
	// positions/loops, and runs .def client sound commands for new animation frames.
	void update(const sinengine::Engine& engine, const View& listener, const std::vector<FrameCommand>& events);
	// A one-off positioned sound from client effects (e.g. shell casings bouncing);
	// `name` is a global alias or a file under sound/.
	void playAt(const sinengine::Engine& engine, const std::string& name, const float origin[3], float volume = 1);
	// A sound with no place in the level (the menu's clicks), by alias or file.
	void playLocal(const sinengine::Engine& engine, const std::string& name, float volume = 1);
	void setMuted(bool m) { muted_ = m; }
	// A movie's soundtrack (44.1 kHz stereo float), played while `movie` holds
	// the game's own sounds and music.
	void movieAudio(const float* stereo, int frames);
	void setMovie(bool on);
	// Player options, 1 = the original's defaults (see kEffectsVolume in sound.cpp).
	float musicVolume = 1.0f;
	float effectsVolume = 1.0f;
	float dialogVolume = 1.0f;
	bool muted() const { return muted_; }

private:
	struct Sample { std::vector<float> data; int channels = 1; }; // 44.1 kHz; mono effects, stereo music
	struct Voice {
		const Sample* sample = nullptr;
		double pos = 0, step = 1;    // in samples; step = pitch
		int delay = 0;               // samples before it starts (timeofs)
		int entity = 0, channel = 0; // channel 0 = auto (never replaced)
		bool positioned = false, local = false, loop = false, alive = true;
		bool dialog = false;         // script dialogue (SOUND_LOCAL_DIALOG): dialogue volume
		float volume = 1, distMult = 0;
		vec3_t origin{};
		float left = 0, right = 0;   // set by spatialize(), read by the mixer
		uint64_t serial = 0;
		int fadeIn = 0, played = 0;  // samples: fade in over fadeIn (gi.sound fadetime)
	};
	// Music (.mus soundtracks): moods map to looping stereo tracks.
	struct MoodTrack { std::string file; bool loop = false, interrupt = false, restart = false; float volume = 1; };
	struct MusicVoice { const Sample* sample = nullptr; double pos = 0; float gain = 0, target = 0, rate = 0; bool loop = false, ended = false; int mood = -1; };
	void updateMusic(const sinengine::Engine& e);
	void loadSoundtrack(const sinengine::Engine& e, const std::string& name);
	std::string soundtrack_;
	// "client aliascache <alias> <file>" lines from global/*.scr: sounds the
	// original client played itself (shell casings and the like).
	std::vector<std::pair<std::string, std::string>> clientAliases_;
	bool clientAliasesLoaded_ = false;
	const char* clientAlias(const sinengine::Engine& e, const std::string& alias);
	std::map<int, MoodTrack> moods_;
	std::map<int, double> moodPos_;      // where each looping mood left off
	MusicVoice music_[2];                // [0] current, [1] fading out
	int playingMood_ = -1;
	int finishedMood_ = -1;            // a one-shot mood that played to its end
	bool underwater_ = false;
	float lowpass_[2] = {0, 0};

	const Sample* sample(const sinengine::Engine& e, const std::string& name, int channels = 1);
	void start(const sinengine::Engine& e, const std::string& name, int entity, int channel, const float* origin, bool positioned,
	           bool local, float volume, float attenuation, float pitch, float timeofs, float fadetime = 0, bool dialog = false);
	void spatialize(const sinengine::Engine& e, Voice& v);
	void frameCommands(const sinengine::Engine& e, const std::vector<FrameCommand>& events);
	void footstep(const sinengine::Engine& e, int entity);
	static void callback(void* user, SDL_AudioStream* stream, int additional, int total);
	void mix(float* out, int frames);
	void limit(float* out, int frames);
	void makeRoom();                 // with lock_ held: frees a voice when all are taken
	float limiterGain_ = 1;

	SDL_AudioStream* stream_ = nullptr;
	std::mutex lock_;
	std::vector<Voice> voices_;
	std::map<std::string, Sample> samples_;
	std::vector<float> mixBuffer_;
	std::mt19937 rng_{1998};
	uint64_t serial_ = 0;
	bool muted_ = false;
	bool movie_ = false;
	std::deque<float> movieAudio_;
	std::string map_;
	vec3_t listenerOrigin_{}, listenerRight_{};
};

} // namespace sinclient
