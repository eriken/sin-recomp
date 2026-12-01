// SiN's movies (movies/*.avi from the CD: the Ritual logo and intro in
// Cinepak, the ending in Indeo 5), decoded with FFmpeg. The app plays the logo
// and intro at startup and a level change's "video.avi+map" before that map;
// the game is paused meanwhile and any key skips.
#pragma once
#include <cstdint>
#include <deque>
#include <string>
#include <vector>

struct AVFormatContext;
struct AVCodecContext;
struct AVFrame;
struct AVPacket;
struct SwsContext;
struct SwrContext;

namespace sinclient {

class Sound;

class Movie {
public:
	~Movie() { close(); }
	bool open(const std::string& path);   // false if missing or undecodable
	void close();
	bool playing() const { return fmt_ != nullptr; }
	// Decodes up to `seconds` into the movie (sending its audio to `sound`);
	// false once it has finished.
	bool update(double seconds, Sound& sound);
	const std::vector<uint8_t>& frame() const { return frame_; }   // RGBA, width x height
	int width() const { return width_; }
	int height() const { return height_; }
	bool newFrame() { bool n = newFrame_; newFrame_ = false; return n; }
	// For the self-test: can this build decode the codec (e.g. "cinepak", "indeo5")?
	static bool canDecode(const char* codec);

private:
	bool decodeSome(Sound& sound);   // reads one packet; false at the end
	AVFormatContext* fmt_ = nullptr;
	AVCodecContext* video_ = nullptr;
	AVCodecContext* audio_ = nullptr;
	int videoStream_ = -1, audioStream_ = -1;
	SwsContext* sws_ = nullptr;
	SwrContext* swr_ = nullptr;
	AVPacket* packet_ = nullptr;
	AVFrame* decoded_ = nullptr;
	double videoTimeBase_ = 0;
	struct Pending { double time; std::vector<uint8_t> rgba; };
	std::deque<Pending> pending_;
	std::vector<uint8_t> frame_;
	int width_ = 0, height_ = 0;
	bool newFrame_ = false, ended_ = false;
	double audioQueued_ = 0;   // seconds of audio handed to the mixer
};

} // namespace sinclient
