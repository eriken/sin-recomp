#include "fs.h"
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <stdexcept>

namespace sinengine {

static uint32_t le32(const uint8_t* p) { return p[0] | p[1] << 8 | p[2] << 16 | uint32_t(p[3]) << 24; }

std::string FileSystem::normalize(std::string name) {
	for (char& c : name) {
		if (c == '\\') c = '/';
		else if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
	}
	while (!name.empty() && name[0] == '/') name.erase(0, 1);
	return name;
}

void FileSystem::mount(const std::string& directory) {
	base_ = directory;
	for (int i = 0; i < 10; i++) {
		std::string path = directory + "/pak" + std::to_string(i) + ".sin";
		std::ifstream f(path, std::ios::binary);
		if (!f) {
			if (i == 0) throw std::runtime_error("Cannot open " + path);
			break;
		}
		uint8_t header[12];
		f.read((char*)header, 12);
		if (!f || memcmp(header, "SPAK", 4)) throw std::runtime_error("Not a SPAK archive: " + path);
		uint32_t dirofs = le32(header + 4), dirlen = le32(header + 8);
		if (dirlen % 128) throw std::runtime_error("Bad SPAK directory: " + path);
		Bytes dir(dirlen);
		f.seekg(dirofs);
		f.read((char*)dir.data(), dirlen);
		if (!f) throw std::runtime_error("Short SPAK directory: " + path);
		for (uint32_t k = 0; k < dirlen; k += 128) {
			char name[121] = {};
			memcpy(name, &dir[k], 120);
			files_[normalize(name)] = {path, le32(&dir[k + 120]), le32(&dir[k + 124])};
		}
	}
	// Steam's release keeps its English text and menu pictures as loose files.
	std::error_code ec;
	std::filesystem::path locale = std::filesystem::path(directory) / "locale" / "en";
	for (auto it = std::filesystem::recursive_directory_iterator(locale, ec); !ec && it != std::filesystem::recursive_directory_iterator(); it.increment(ec)) {
		if (!it->is_regular_file(ec)) continue;
		files_[normalize(it->path().lexically_relative(locale).generic_string())] = {it->path().string(), 0, uint32_t(it->file_size(ec))};
	}
}

std::string FileSystem::generatedScript(const std::string& lines) {
	static const char digits[] = "0123456789abcdef";
	std::string name = kGenerated;
	for (unsigned char c : lines) { name += digits[c >> 4]; name += digits[c & 15]; }
	return name + ".scr";
}

bool FileSystem::readGenerated(const std::string& n, Bytes& out) {
	size_t start = strlen(kGenerated);
	if (n.compare(0, start, kGenerated) != 0 || n.size() < start + 4 || n.compare(n.size() - 4, 4, ".scr") != 0) return false;
	std::string text = "run:\n";
	for (size_t i = start; i + 1 < n.size() - 4; i += 2) {
		auto hex = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; };
		int hi = hex(n[i]), lo = hex(n[i + 1]);
		if (hi < 0 || lo < 0) return false;
		text += char(hi * 16 + lo);
	}
	text += "\nend\n";
	out.assign(text.begin(), text.end());
	return true;
}

bool FileSystem::exists(const std::string& name) const {
	std::string n = normalize(name);
	Bytes unused;
	return files_.count(n) != 0 || memory_.count(n) != 0 || readGenerated(n, unused);
}

bool FileSystem::read(const std::string& name, Bytes& out) const {
	// Absolute paths are files on disk (save games written by the game's Archiver).
	if (!name.empty() && name[0] == '/') {
		std::ifstream f(name, std::ios::binary | std::ios::ate);
		if (!f) return false;
		out.resize(size_t(f.tellg()));
		f.seekg(0);
		f.read((char*)out.data(), out.size());
		return bool(f);
	}
	auto mem = memory_.find(normalize(name));
	if (mem != memory_.end()) { out = mem->second; return true; }
	auto it = files_.find(normalize(name));
	if (it == files_.end()) return readGenerated(normalize(name), out);
	std::ifstream f(it->second.archive, std::ios::binary);
	out.resize(it->second.size);
	f.seekg(it->second.offset);
	f.read((char*)out.data(), out.size());
	return bool(f);
}

std::vector<std::string> FileSystem::list(const std::string& prefix, const std::string& suffix) const {
	std::vector<std::string> result;
	for (auto& [name, entry] : files_)
		if (name.compare(0, prefix.size(), prefix) == 0 && name.size() >= suffix.size() &&
		    name.compare(name.size() - suffix.size(), suffix.size(), suffix) == 0)
			result.push_back(name);
	return result;
}

} // namespace sinengine
