// SiN file system: the SPAK archives (pak0.sin, pak1.sin, ...; GOG's SiN Gold has
// six, Steam's two) plus, for Steam's data, loose files under locale/en.
// SPAK is Quake II's PAK layout with 120-byte names (128-byte directory entries).
#pragma once
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace sinengine {

using Bytes = std::vector<uint8_t>;

class FileSystem {
public:
	// Mounts pak0, pak1, ... from `directory` (up to the first one missing; pak0 is
	// required); later archives override earlier ones, and files under
	// `directory`/locale/en (Steam's Nightdive release: dialogue scripts, menus,
	// menu pictures) override the archives.
	void mount(const std::string& directory);
	bool exists(const std::string& name) const;
	// Returns false if the file is missing.
	bool read(const std::string& name, Bytes& out) const;
	std::vector<std::string> list(const std::string& prefix, const std::string& suffix) const;
	const std::string& baseDir() const { return base_; }

	static std::string normalize(std::string name);
	// Scripts the engine generates (Engine::runScript): the name carries the
	// script lines (hex) and reads as "run:", the lines, "end". A save lists
	// every script its level loaded, and loading reads each again and checks
	// its CRC, so a generated script must read the same in a later session.
	static constexpr const char* kGenerated = "maps/_engine_";
	static std::string generatedScript(const std::string& lines);          // its name
	static bool readGenerated(const std::string& normalizedName, Bytes& out);
	// A file held in memory, found before the archives (test scripts).
	void addFile(const std::string& name, const std::string& text) { memory_[normalize(name)] = Bytes(text.begin(), text.end()); }
	void removeFile(const std::string& name) { memory_.erase(normalize(name)); }

private:
	struct Entry { std::string archive; uint32_t offset, size; };
	std::map<std::string, Entry> files_;
	std::string base_;
	std::map<std::string, Bytes> memory_;
};

} // namespace sinengine
