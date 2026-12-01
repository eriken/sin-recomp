#include "sound.h"
#include "../models.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <sstream>
#include <tuple>

using namespace sinengine;

namespace sinclient {

static const int kRate = 44100;
static const int kMaxVoices = 128;
static const float kFullVolume = 80;   // Quake II SOUND_FULLVOLUME: no falloff within this distance
// The original's defaults (sin.exe): s_volume 0.7 for effects, s_musicvolume 0.7
// for music and s_dialogvolume 1.0 for script dialogue, each on its own; the
// options scale these (100% = the original).
static const float kEffectsVolume = 0.7f, kMusicVolume = 0.7f, kDialogVolume = 1.0f;
static const bool kDebug = getenv("SIN_DEBUG_SOUND") != nullptr; // logs started sounds and output level

bool Sound::init() {
	if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) { printf("sound: %s\n", SDL_GetError()); return false; }
	SDL_AudioSpec spec{SDL_AUDIO_F32, 2, kRate};
	stream_ = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, callback, this);
	if (!stream_) { printf("sound: %s\n", SDL_GetError()); return false; }
	SDL_ResumeAudioStreamDevice(stream_);
	return true;
}

void Sound::shutdown() {
	if (stream_) SDL_DestroyAudioStream(stream_);
	stream_ = nullptr;
}

// Loads and converts a WAV (PCM or IMA ADPCM, any rate) to mono float at 44.1 kHz.
const Sound::Sample* Sound::sample(const Engine& e, const std::string& rawName, int channels) {
	std::string name = FileSystem::normalize(rawName);
	std::string key = channels == 2 ? "stereo:" + name : name;
	auto it = samples_.find(key);
	if (it != samples_.end()) return it->second.data.empty() ? nullptr : &it->second;
	Sample& s = samples_[key];
	s.channels = channels;
	Bytes file;
	if (!e.fs.read("sound/" + name, file) && !e.fs.read(name, file)) { printf("sound: missing %s\n", name.c_str()); return nullptr; }
	SDL_AudioSpec spec;
	Uint8* pcm = nullptr;
	Uint32 length = 0;
	if (!SDL_LoadWAV_IO(SDL_IOFromConstMem(file.data(), file.size()), true, &spec, &pcm, &length)) {
		printf("sound: %s: %s\n", name.c_str(), SDL_GetError());
		return nullptr;
	}
	SDL_AudioSpec want{SDL_AUDIO_F32, channels, kRate};
	Uint8* converted = nullptr;
	int convertedLength = 0;
	if (SDL_ConvertAudioSamples(&spec, pcm, int(length), &want, &converted, &convertedLength)) {
		s.data.assign((float*)converted, (float*)converted + convertedLength / sizeof(float));
		SDL_free(converted);
	}
	SDL_free(pcm);
	return s.data.empty() ? nullptr : &s;
}

void Sound::start(const Engine& e, const std::string& name, int entity, int channel, const float* origin, bool positioned,
                  bool local, float volume, float attenuation, float pitch, float timeofs, float fadetime, bool dialog) {
	const Sample* s = sample(e, name);
	if (!s) return;
	Voice v;
	v.sample = s;
	v.entity = entity;
	v.channel = channel & 7; // CHAN_NO_PHS_ADD / CHAN_RELIABLE are network flags
	v.positioned = positioned;
	v.local = local;
	v.dialog = dialog;
	v.volume = volume;
	// Quake II: ATTN_STATIC falls off twice as fast as the others.
	v.distMult = attenuation * (attenuation == ATTN_STATIC ? 0.001f : 0.0005f);
	v.step = pitch > 0 ? pitch : 1;
	v.delay = int(std::max(0.f, timeofs) * kRate);
	v.fadeIn = int(std::max(0.f, fadetime) * kRate);
	if (origin) VectorCopy(origin, v.origin);
	v.serial = ++serial_;
	spatialize(e, v);
	if (kDebug)
		printf("sound: t=%.1f %s ent %d chan %d vol %.2f attn %.4f -> L %.2f R %.2f%s\n", e.time, name.c_str(), entity, v.channel,
		       volume, v.distMult, v.left, v.right, dialog ? " (dialogue)" : local ? " (local)" : "");
	std::lock_guard<std::mutex> guard(lock_);
	// A new sound on an entity's channel replaces the old one (stopsound plays
	// "null_sound" on the channel for exactly this reason).
	if (v.channel != CHAN_AUTO)
		for (auto& o : voices_)
			if (!o.loop && o.entity == entity && o.channel == v.channel) o.alive = false;
	voices_.erase(std::remove_if(voices_.begin(), voices_.end(), [](const Voice& o) { return !o.alive; }), voices_.end());
	makeRoom();
	voices_.push_back(v);
}

// With every voice taken, drop one that can't be heard (out of range: loops come
// back when the listener nears them), else the quietest, keeping dialogue.
void Sound::makeRoom() {
	if (int(voices_.size()) < kMaxVoices) return;
	auto rank = [](const Voice& v) { return std::make_tuple(v.left + v.right > 0, v.dialog, v.left + v.right, v.serial); };
	voices_.erase(std::min_element(voices_.begin(), voices_.end(), [&](const Voice& a, const Voice& b) { return rank(a) < rank(b); }));
}

// Quake II's S_SpatializeOrigin.
void Sound::spatialize(const Engine& e, Voice& v) {
	if (v.entity > 0 && !v.positioned && v.entity < e.game->num_edicts) VectorCopy(e.edict(v.entity)->s.origin, v.origin);
	// Volumes above 1 (the game allows up to 4) only carry further: the mixer caps
	// each side at full, as Quake II's and SiN's did (leftvol <= 255).
	if (v.local || v.entity == 1 || v.distMult == 0) { v.left = v.right = std::min(v.volume, 1.f); return; }
	vec3_t dir;
	VectorSubtract(v.origin, listenerOrigin_, dir);
	float dist = VectorNormalize(dir) - kFullVolume;
	if (dist < 0) dist = 0;
	dist *= v.distMult;
	float dot = DotProduct(listenerRight_, dir);
	float rscale = 0.5f * (1 + dot), lscale = 0.5f * (1 - dot);
	v.right = std::clamp(v.volume * (1 - dist) * rscale, 0.f, 1.f);
	v.left = std::clamp(v.volume * (1 - dist) * lscale, 0.f, 1.f);
}

void Sound::footstep(const Engine& e, int number) {
	const edict_t* ent = e.edict(number);
	if (ent->s.effects & EF_NOFOOTSTEPS) return;
	vec3_t from, to;
	VectorCopy(ent->s.origin, from);
	VectorCopy(ent->s.origin, to);
	from[2] += 1;
	to[2] += std::min(ent->mins[2], 0.f) - 16;
	trace_t tr = e.imports.trace(from, nullptr, nullptr, to, (edict_t*)ent, MASK_SOLID);
	if (tr.fraction >= 1 || tr.allsolid) return;
	// Folder under sound/footstep/ for each SURF_TYPE_* (SURFACETYPE_FROM_FLAGS).
	static const char* folders[16] = {"pave", "pave", "metal", "pave", "pave", "dirt", "pave", "mtlgrate",
	                                  "pave", "pave", "metal", "gravel", "grass", "pave", "vent", "water"};
	int type = tr.surface ? SURFACETYPE_FROM_FLAGS(tr.surface->flags) : 0;
	vec3_t feet;
	VectorCopy(ent->s.origin, feet);
	feet[2] += 4;
	const char* folder = (e.imports.pointcontents(feet) & MASK_WATER) ? "water" : folders[type & 15];
	auto files = e.fs.list(std::string("sound/footstep/") + folder + "/", ".wav");
	if (files.empty()) return;
	std::string file = files[std::uniform_int_distribution<size_t>(0, files.size() - 1)(rng_)];
	float volume = number == 1 ? 0.5f : 1.f;
	start(e, file.substr(6), number, CHAN_AUTO, nullptr, false, false, volume, ATTN_NORM, 1, 0);
}

// Sound commands from .def client frame commands (see framecmds.h).
void Sound::frameCommands(const Engine& e, const std::vector<FrameCommand>& events) {
	for (const FrameCommand& c : events) {
		const auto& args = *c.args;
		if (c.name == "footstep") { footstep(e, c.entity); continue; }
		if ((c.name != "randomsound" && c.name != "localsound") || args.size() < 2) continue;
		// Same argument order as the game's "randomsound" event:
		// alias [volume] [channel] [attenuation] [pitch] [timeofs] [fadetime] [flags]
		auto num = [&](size_t k, float def) { return args.size() > k ? float(atof(args[k].c_str())) : def; };
		const char* name = c.model->findClientAlias(args[1], models.rng);
		if (!name) name = models.findGlobalAlias(args[1]);
		if (!name) name = clientAlias(e, args[1]);
		std::string file = name ? name : args[1];
		if (file.size() < 4 || strcasecmp(file.c_str() + file.size() - 4, ".wav")) continue;
		bool local = c.name == "localsound";
		start(e, file, c.entity, int(num(3, CHAN_BODY)), nullptr, false, local, num(2, 1), num(4, ATTN_NORM), num(5, 1), num(6, 0));
	}
}

const char* Sound::clientAlias(const Engine& e, const std::string& alias) {
	if (!clientAliasesLoaded_) {
		clientAliasesLoaded_ = true;
		for (const std::string& file : e.fs.list("global/", ".scr")) {
			Bytes data;
			if (!e.fs.read(file, data)) continue;
			std::istringstream in(std::string(data.begin(), data.end()));
			std::string line;
			while (std::getline(in, line)) {
				size_t c = line.find("//");
				if (c != std::string::npos) line.erase(c);
				std::istringstream w(line);
				std::string side, cmd, name, path;
				if (!(w >> side >> cmd >> name >> path) || strcasecmp(side.c_str(), "client") || strcasecmp(cmd.c_str(), "aliascache")) continue;
				if (path.size() > 1 && path.front() == '"') path = path.substr(1, path.size() - 2);
				clientAliases_.push_back({name, path});
			}
		}
	}
	// Variants are the alias plus digits (impact_bulletcase1, impact_bulletcase2).
	std::vector<const std::string*> matches;
	for (auto& [name, path] : clientAliases_) {
		if (name.size() < alias.size() || strncasecmp(name.c_str(), alias.c_str(), alias.size())) continue;
		bool digits = true;
		for (size_t i = alias.size(); i < name.size(); i++) digits &= isdigit((unsigned char)name[i]) != 0;
		if (digits) matches.push_back(&path);
	}
	if (matches.empty()) return nullptr;
	return matches[std::uniform_int_distribution<size_t>(0, matches.size() - 1)(rng_)]->c_str();
}

void Sound::playAt(const Engine& e, const std::string& name, const float origin[3], float volume) {
	if (!stream_) return;
	const char* alias = models.findGlobalAlias(name);
	if (!alias) alias = clientAlias(e, name);
	std::string file = alias ? alias : name;
	if (file.size() < 4 || strcasecmp(file.c_str() + file.size() - 4, ".wav")) return;
	start(e, file, 0, CHAN_AUTO, origin, true, false, volume, ATTN_NORM, 1, 0, 0);
}

void Sound::playLocal(const Engine& e, const std::string& name, float volume) {
	if (!stream_) return;
	const char* alias = models.findGlobalAlias(name);
	if (!alias) alias = clientAlias(e, name);
	std::string file = alias ? alias : name;
	if (file.size() < 4 || strcasecmp(file.c_str() + file.size() - 4, ".wav")) return;
	start(e, file, 0, CHAN_AUTO, nullptr, false, true, volume, ATTN_NORM, 1, 0, 0);
}

// ---------------------------------------------------------------- music
// SiN soundtracks (music/<name>.mus): "path music/bank", "<mood> <file.wav>",
// and "!<mood> loop|interrupt|restart|volume x". Tracks are under sound/<path>/.
static const char* kMoodNames[] = {"none", "normal", "action", "suspense", "mystery", "success", "failure", "surprise",
                                   "special", "aux1", "aux2", "aux3", "aux4", "aux5", "aux6", "aux7"};
static int moodNumber(const std::string& name) {
	for (int i = 0; i < int(sizeof kMoodNames / sizeof *kMoodNames); i++) if (name == kMoodNames[i]) return i;
	return -1;
}

void Sound::loadSoundtrack(const Engine& e, const std::string& name) {
	soundtrack_ = name;
	moods_.clear();
	moodPos_.clear();
	playingMood_ = -1;
	if (name.empty()) return;
	std::string path = FileSystem::normalize(name);
	if (path.find('/') == std::string::npos) path = "music/" + path;
	if (path.size() < 4 || path.compare(path.size() - 4, 4, ".mus")) path += ".mus";
	Bytes data;
	if (!e.fs.read(path, data)) { printf("music: missing %s\n", path.c_str()); return; }
	std::string folder;
	std::istringstream in(std::string(data.begin(), data.end()));
	std::string line;
	while (std::getline(in, line)) {
		size_t c = line.find("//");
		if (c != std::string::npos) line.erase(c);
		std::istringstream w(line);
		std::string key, value;
		if (!(w >> key)) continue;
		for (char& ch : key) ch = char(tolower((unsigned char)ch));
		if (key == "path") { w >> folder; continue; }
		if (key[0] == '!') {
			int mood = moodNumber(key.substr(1));
			if (mood < 0 || !(w >> value)) continue;
			MoodTrack& t = moods_[mood];
			if (value == "loop") t.loop = true;
			else if (value == "interrupt") t.interrupt = true;
			else if (value == "restart") t.restart = true;
			else if (value == "volume") w >> t.volume;
			continue;
		}
		int mood = moodNumber(key);
		if (mood >= 0 && (w >> value)) moods_[mood].file = folder + "/" + value;
	}
	// Decode every track up front so mood changes never stall a frame.
	for (auto& [mood, t] : moods_) if (!t.file.empty()) sample(e, t.file, 2);
	printf("music: %s, %zu moods\n", path.c_str(), moods_.size());
}

// The game picks the mood (Player::UpdateMusic: action while fighting, success
// and failure from scripts) in player_state; the client plays it. One-shot
// moods (no "loop") fall back to the fallback mood when they end.
void Sound::updateMusic(const Engine& e) {
	std::string want = e.configstrings[CS_SOUNDTRACK];
	if (want != soundtrack_) {
		{
			std::lock_guard<std::mutex> guard(lock_);
			for (auto& m : music_) { m.target = 0; m.rate = 1.0f / (0.5f * kRate); }
		}
		loadSoundtrack(e, want);   // decodes outside the mixer lock
	}
	const edict_t* player = e.edict(1);
	if (!player->client || moods_.empty()) return;
	int current = player->client->ps.current_music_mood, fallback = player->client->ps.fallback_music_mood;
	std::lock_guard<std::mutex> guard(lock_);
	if (music_[0].ended && music_[0].mood == current) finishedMood_ = current;
	if (current != finishedMood_) finishedMood_ = -1;   // a new mood was asked for
	int mood = finishedMood_ == current ? fallback : current;
	if (!moods_.count(mood) || moods_[mood].file.empty()) mood = moods_.count(fallback) ? fallback : mood;
	if (mood == playingMood_ || !moods_.count(mood) || moods_[mood].file.empty()) return;
	const MoodTrack& t = moods_[mood];
	const Sample* s = sample(e, t.file, 2);
	if (!s) return;
	// Remember where a looping mood was, then crossfade (fast for "interrupt").
	if (music_[0].sample && music_[0].loop) moodPos_[music_[0].mood] = music_[0].pos;
	float fade = t.interrupt ? 0.3f : 2.0f;
	music_[1] = music_[0];
	music_[1].target = 0;
	music_[1].rate = 1.0f / (fade * kRate);
	MusicVoice v;
	v.sample = s;
	v.mood = mood;
	v.loop = t.loop;
	v.pos = (t.restart || !t.loop) ? 0 : moodPos_[mood];
	v.target = t.volume;
	v.gain = 0;
	v.rate = t.volume / (fade * kRate);
	music_[0] = v;
	playingMood_ = mood;
	if (kDebug) printf("music: mood %s -> %s (%s, %s)\n", playingMood_ >= 0 ? kMoodNames[mood] : "?", t.file.c_str(),
	                   t.loop ? "loop" : "once", t.interrupt ? "interrupt" : "crossfade");
}

void Sound::update(const Engine& e, const View& listener, const std::vector<FrameCommand>& events) {
	if (!stream_) return;
	vec3_t forward, up;
	vec3_t angles = {listener.angles[0], listener.angles[1], listener.angles[2]};
	AngleVectors(angles, forward, listenerRight_, up);
	VectorCopy(listener.origin, listenerOrigin_);
	updateMusic(e);
	vec3_t eye = {listener.origin[0], listener.origin[1], listener.origin[2]};
	bool underwater = (e.imports.pointcontents(eye) & MASK_WATER) != 0;
	if (kDebug && underwater != underwater_) printf("sound: t=%.1f %s water\n", e.time, underwater ? "under" : "out of");
	underwater_ = underwater;
	if (map_ != e.world.name) {
		map_ = e.world.name;
		std::lock_guard<std::mutex> guard(lock_);
		voices_.clear();
	}

	for (const SoundEvent& s : e.sounds) {
		if (s.soundindex <= 0 || s.soundindex >= MAX_SOUNDS) continue;
		const std::string& name = e.configstrings[CS_SOUNDS + s.soundindex];
		if (name.empty()) continue;
		float pitch = s.pitch > 0 ? s.pitch : 1;
		if (s.flags & (SOUND_RANDOM_PITCH_20 | SOUND_RANDOM_PITCH_40)) {
			float range = (s.flags & SOUND_RANDOM_PITCH_40) ? 0.2f : 0.1f;
			pitch *= 1 + std::uniform_real_distribution<float>(-range, range)(rng_);
		}
		// Script dialogue is started on the world entity with SOUND_LOCAL_DIALOG:
		// it has no place in the level and plays at full volume in both ears.
		bool dialog = (s.flags & SOUND_LOCAL_DIALOG) != 0;   // at the dialogue volume
		bool local = dialog || (s.entity == 0 && !s.positioned);
		start(e, name, s.entity, s.channel, s.origin, s.positioned, local, s.volume, s.attenuation, pitch, s.timeofs, s.fadetime, dialog);
	}
	frameCommands(e, events);

	// Looping sounds: entity_state_t.sound = soundindex | attenuation << 14.
	std::map<int, std::pair<int, int>> loops; // entity -> (soundindex, attenuation)
	for (int i = 1; i < e.game->num_edicts; i++) {
		const edict_t* ent = e.edict(i);
		if (ent->inuse && (ent->s.sound & 0x3fff)) loops[i] = {ent->s.sound & 0x3fff, (ent->s.sound >> 14) & 3};
	}
	std::vector<std::pair<int, std::pair<int, int>>> toStart;
	{
		std::lock_guard<std::mutex> guard(lock_);
		for (auto& v : voices_) {
			if (!v.loop) continue;
			auto it = loops.find(v.entity);
			const std::string* want = it == loops.end() || it->second.first >= MAX_SOUNDS ? nullptr : &e.configstrings[CS_SOUNDS + it->second.first];
			if (!want || samples_.count(FileSystem::normalize(*want)) == 0 || &samples_[FileSystem::normalize(*want)] != v.sample) v.alive = false;
			else loops.erase(it);
		}
		for (auto& [entity, sound] : loops) toStart.push_back({entity, sound});
		for (auto& v : voices_) spatialize(e, v);
		// Quake II and SiN played every entity looping the same sound as one
		// channel, adding their volumes and capping at full; cap our copies the same.
		std::map<const Sample*, std::pair<float, float>> sums;
		for (auto& v : voices_) if (v.loop && v.alive) { sums[v.sample].first += v.left; sums[v.sample].second += v.right; }
		for (auto& v : voices_) {
			if (!v.loop || !v.alive) continue;
			auto [l, r] = sums[v.sample];
			if (l > 1) v.left /= l;
			if (r > 1) v.right /= r;
		}
	}
	for (auto& [entity, sound] : toStart) {
		if (sound.first >= MAX_SOUNDS) continue;
		const Sample* s = sample(e, e.configstrings[CS_SOUNDS + sound.first]);
		if (!s) continue;
		Voice v;
		v.sample = s;
		v.entity = entity;
		v.loop = true;
		v.distMult = sound.second * (sound.second == ATTN_STATIC ? 0.001f : 0.0005f);
		v.serial = ++serial_;
		// Start loops at a random point so identical machines don't play in phase.
		v.pos = std::uniform_real_distribution<double>(0, double(s->data.size()))(rng_);
		spatialize(e, v);
		std::lock_guard<std::mutex> guard(lock_);
		if (int(voices_.size()) >= kMaxVoices && v.left + v.right <= 0) continue;   // out of range; try again next frame
		makeRoom();
		voices_.push_back(v);
	}
}

void Sound::callback(void* user, SDL_AudioStream* stream, int additional, int) {
	Sound* self = (Sound*)user;
	int frames = additional / int(2 * sizeof(float));
	if (frames <= 0) return;
	self->mixBuffer_.assign(size_t(frames) * 2, 0.f);
	self->mix(self->mixBuffer_.data(), frames);
	SDL_PutAudioStreamData(stream, self->mixBuffer_.data(), frames * 2 * int(sizeof(float)));
}

void Sound::movieAudio(const float* stereo, int frames) {
	std::lock_guard<std::mutex> guard(lock_);
	movieAudio_.insert(movieAudio_.end(), stereo, stereo + size_t(frames) * 2);
}

void Sound::setMovie(bool on) {
	std::lock_guard<std::mutex> guard(lock_);
	movie_ = on;
	if (!on) movieAudio_.clear();
}

// Limiter: loud passages are turned down smoothly (gain follows the peaks, fast
// down, back up over about a quarter second) instead of having each sample bent,
// which distorted sustained loud music; a soft clip catches whatever slips past.
void Sound::limit(float* out, int frames) {
	const float threshold = 0.8f;
	const float attack = 1 - std::exp(-1.f / (0.002f * kRate)), release = 1 - std::exp(-1.f / (0.25f * kRate));
	for (int i = 0; i < frames; i++) {
		float peak = std::max(std::fabs(out[i * 2]), std::fabs(out[i * 2 + 1]));
		float want = peak > threshold ? threshold / peak : 1;
		limiterGain_ += (want - limiterGain_) * (want < limiterGain_ ? attack : release);
		for (int c = 0; c < 2; c++) {
			float x = out[i * 2 + c] * limiterGain_, a = std::fabs(x);
			if (a > threshold) x = std::copysign(threshold + (1 - threshold) * std::tanh((a - threshold) / (1 - threshold)), x);
			out[i * 2 + c] = x;
		}
	}
}

void Sound::mix(float* out, int frames) {
	std::lock_guard<std::mutex> guard(lock_);
	if (muted_) return;
	if (movie_) {   // a movie plays: only its soundtrack
		for (int i = 0; i < frames * 2 && !movieAudio_.empty(); i++) { out[i] += movieAudio_.front() * effectsVolume; movieAudio_.pop_front(); }
		limit(out, frames);   // the same limiter as the game's mix
		if (kDebug) {
			static float peak = 0; static long mixed = 0;
			for (int i = 0; i < frames * 2; i++) peak = std::max(peak, std::fabs(out[i]));
			if ((mixed += frames) >= kRate) { printf("sound: movie 1 s, peak %.2f, %zu samples queued\n", peak, movieAudio_.size() / 2); mixed = 0; peak = 0; }
		}
		return;
	}
	for (auto& v : voices_) {
		if (!v.alive) continue;
		const auto& d = v.sample->data;
		size_t size = d.size();
		float gain = v.dialog ? kDialogVolume * dialogVolume : kEffectsVolume * effectsVolume;
		for (int i = 0; i < frames; i++) {
			if (v.delay > 0) { v.delay--; continue; }
			if (v.pos >= double(size)) {
				if (!v.loop) { v.alive = false; break; }
				v.pos = std::fmod(v.pos, double(size));
			}
			size_t k = size_t(v.pos);
			float frac = float(v.pos - double(k));
			float next = k + 1 < size ? d[k + 1] : (v.loop ? d[0] : d[k]);
			float x = d[k] + (next - d[k]) * frac;
			if (v.fadeIn > 0 && v.played < v.fadeIn) x *= float(v.played++) / float(v.fadeIn);
			out[i * 2] += x * v.left * gain;
			out[i * 2 + 1] += x * v.right * gain;
			v.pos += v.step;
		}
	}
	// Underwater: muffle effects with a one-pole low-pass (about 1 kHz) and soften them.
	if (underwater_)
		for (int i = 0; i < frames; i++)
			for (int c = 0; c < 2; c++) {
				lowpass_[c] += 0.13f * (out[i * 2 + c] - lowpass_[c]);
				out[i * 2 + c] = lowpass_[c] * 0.8f;
			}
	float effectsPeak = 0;
	if (kDebug) for (int i = 0; i < frames * 2; i++) effectsPeak = std::max(effectsPeak, std::fabs(out[i]));
	// Music, mixed after the effects so it isn't muffled.
	for (MusicVoice& m : music_) {
		if (!m.sample || (m.gain <= 0 && m.target <= 0)) continue;
		const auto& d = m.sample->data;
		size_t framesIn = d.size() / 2;
		for (int i = 0; i < frames && framesIn; i++) {
			if (m.gain < m.target) m.gain = std::min(m.target, m.gain + m.rate);
			else if (m.gain > m.target) m.gain = std::max(m.target, m.gain - m.rate);
			size_t k = size_t(m.pos);
			if (k >= framesIn) {
				if (!m.loop) { m.ended = true; m.target = m.gain = 0; break; }
				m.pos = 0; k = 0;
			}
			float g = m.gain * musicVolume * kMusicVolume;
			out[i * 2] += d[k * 2] * g;
			out[i * 2 + 1] += d[k * 2 + 1] * g;
			m.pos += 1;
		}
	}
	limit(out, frames);
	if (kDebug) {
		static float peak = 0, fxPeak = 0; static long mixed = 0;
		for (int i = 0; i < frames * 2; i++) peak = std::max(peak, std::fabs(out[i]));
		fxPeak = std::max(fxPeak, effectsPeak);
		int audible = 0, loops = 0;
		for (auto& v : voices_) { audible += v.left + v.right > 0; loops += v.loop; }
		if ((mixed += frames) >= kRate) {
			printf("sound: mixed 1 s, %zu voices (%d loops, %d audible), effects peak %.2f, output peak %.2f\n", voices_.size(), loops, audible, fxPeak, peak);
			static int reports = 0;
			if (++reports % 10 == 0)   // every 10 s: the audible loops
				for (auto& v : voices_)
					if (v.loop && v.left + v.right > 0)
						for (auto& [name, smp] : samples_)
							if (&smp == v.sample) printf("sound:   loop %s ent %d L %.2f R %.2f\n", name.c_str(), v.entity, v.left, v.right);
			mixed = 0; peak = fxPeak = 0;
		}
	}
	voices_.erase(std::remove_if(voices_.begin(), voices_.end(), [](const Voice& v) { return !v.alive; }), voices_.end());
}

} // namespace sinclient
