// Client-side .def frame commands ("client <anim> <frame> <command> ..."):
// after each game frame, lists the commands of every animation frame each
// entity reached since the previous game frame. Sound (randomsound, localsound,
// footstep) and effects (shootbullets) consume them.
#pragma once
#include "../engine.h"
#include "../models.h"
#include <algorithm>
#include <string>
#include <vector>

namespace sinclient {

struct FrameCommand {
	int entity;
	const sinengine::SinModel* model;
	const std::vector<std::string>* args;   // args[0] is the command name
	std::string name;                       // args[0] in lower case
};

class FrameCommands {
public:
	// Call once per display frame; produces events only when a new game frame ran.
	const std::vector<FrameCommand>& update(const sinengine::Engine& e) {
		events_.clear();
		bool fresh = map_ != e.world.name || e.framenum < frame_;
		if (!fresh && e.framenum == frame_) return events_;
		frame_ = e.framenum;
		if (fresh) { map_ = e.world.name; last_.clear(); }
		last_.resize(e.game->num_edicts);
		for (int i = 1; i < e.game->num_edicts; i++) {
			const edict_t* ent = e.edict(i);
			State& last = last_[i];
			State now{ent->inuse ? ent->s.modelindex : -1, ent->s.anim, ent->s.frame};
			sinengine::SinModel* m = now.modelindex > 0 ? sinengine::models.get(now.modelindex) : nullptr;
			bool sameModel = last.modelindex == now.modelindex;
			bool changed = !sameModel || last.anim != now.anim || last.frame != now.frame;
			State before = last;
			last = now;
			// On a fresh map, only record states: don't fire every entity's frame-0 commands at once.
			if (fresh || !m || now.anim < 0 || now.anim >= int(m->animations.size())) continue;
			const sinengine::ModelAnimation& anim = m->animations[now.anim];
			if (anim.clientCommands.empty() || anim.frames.empty()) continue;
			// The game advances int(FRAMETIME / frame time) frames per game frame
			// (Entity::AnimateFrame). When that step is a whole number of loops the
			// state looks unchanged, but the frame was reached again: 1-frame
			// emitters (smoke, steam) and fast looping fire animations.
			if (!changed) {
				float frameTime = anim.duration / float(anim.frames.size());   // as the engine's Frame_Time
				int step = frameTime > 0 ? std::max(1, int(0.1f / frameTime + 1e-3f)) : 1;
				if (step % int(anim.frames.size()) != 0) continue;
				for (const auto& args : commandsAt(anim, now.frame)) events_.push_back({i, m, args, lower((*args)[0])});
				continue;
			}
			// Frames reached since the last game frame (an animation can advance
			// several frames per game frame and wrap around).
			std::vector<int> frames;
			int count = int(anim.frames.size());
			if (sameModel && before.anim == now.anim && before.frame >= 0) {
				for (int f = before.frame + 1, n = 0; n < count; f++, n++) {
					frames.push_back(f % count);
					if (f % count == now.frame) break;
				}
			} else {
				for (int f = 0; f <= now.frame && f < count; f++) frames.push_back(f);
			}
			for (int f : frames) {
				auto it = anim.clientCommands.find(f);
				if (it == anim.clientCommands.end()) continue;
				for (const auto& args : it->second->commands) {
					if (args.empty()) continue;
					std::string name = args[0];
					for (char& c : name) c = char(tolower((unsigned char)c));
					events_.push_back({i, m, &args, name});
				}
			}
		}
		return events_;
	}

private:
	static std::string lower(std::string s) { for (char& c : s) c = char(tolower((unsigned char)c)); return s; }
	static std::vector<const std::vector<std::string>*> commandsAt(const sinengine::ModelAnimation& anim, int frame) {
		std::vector<const std::vector<std::string>*> out;
		auto it = anim.clientCommands.find(frame);
		if (it != anim.clientCommands.end())
			for (const auto& args : it->second->commands) if (!args.empty()) out.push_back(&args);
		return out;
	}
	struct State { int modelindex = -1, anim = -1, frame = -1; };
	std::vector<State> last_;
	std::vector<FrameCommand> events_;
	std::string map_;
	int frame_ = -1;
};

} // namespace sinclient
