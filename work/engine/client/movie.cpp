#include "movie.h"
#include "sound.h"
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/channel_layout.h>
#include <libavutil/imgutils.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>
}
#include <cstdio>

namespace sinclient {

static AVCodecContext* openDecoder(AVFormatContext* fmt, int stream) {
	const AVCodec* codec = avcodec_find_decoder(fmt->streams[stream]->codecpar->codec_id);
	if (!codec) return nullptr;
	AVCodecContext* c = avcodec_alloc_context3(codec);
	if (avcodec_parameters_to_context(c, fmt->streams[stream]->codecpar) < 0 || avcodec_open2(c, codec, nullptr) < 0) {
		avcodec_free_context(&c);
		return nullptr;
	}
	return c;
}

bool Movie::canDecode(const char* codec) { return avcodec_find_decoder_by_name(codec) != nullptr; }

bool Movie::open(const std::string& path) {
	close();
	if (avformat_open_input(&fmt_, path.c_str(), nullptr, nullptr) < 0) { fmt_ = nullptr; return false; }
	if (avformat_find_stream_info(fmt_, nullptr) < 0) { close(); return false; }
	videoStream_ = av_find_best_stream(fmt_, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
	audioStream_ = av_find_best_stream(fmt_, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
	if (videoStream_ < 0 || !(video_ = openDecoder(fmt_, videoStream_))) { printf("movie: %s: no video decoder\n", path.c_str()); close(); return false; }
	if (audioStream_ >= 0) audio_ = openDecoder(fmt_, audioStream_);
	videoTimeBase_ = av_q2d(fmt_->streams[videoStream_]->time_base);
	width_ = video_->width;
	height_ = video_->height;
	sws_ = sws_getContext(width_, height_, video_->pix_fmt, width_, height_, AV_PIX_FMT_RGBA, SWS_BILINEAR, nullptr, nullptr, nullptr);
	if (audio_) {
		AVChannelLayout stereo = AV_CHANNEL_LAYOUT_STEREO;
		if (swr_alloc_set_opts2(&swr_, &stereo, AV_SAMPLE_FMT_FLT, 44100, &audio_->ch_layout, audio_->sample_fmt, audio_->sample_rate, 0, nullptr) < 0 ||
		    swr_init(swr_) < 0)
			swr_free(&swr_);
	}
	packet_ = av_packet_alloc();
	decoded_ = av_frame_alloc();
	frame_.assign(size_t(width_) * height_ * 4, 0);
	ended_ = false;
	audioQueued_ = 0;
	printf("movie: %s %dx%d (%s%s%s)\n", path.c_str(), width_, height_, video_->codec->name, audio_ ? ", " : "", audio_ ? audio_->codec->name : "");
	return true;
}

void Movie::close() {
	if (packet_) av_packet_free(&packet_);
	if (decoded_) av_frame_free(&decoded_);
	if (video_) avcodec_free_context(&video_);
	if (audio_) avcodec_free_context(&audio_);
	if (sws_) { sws_freeContext(sws_); sws_ = nullptr; }
	if (swr_) swr_free(&swr_);
	if (fmt_) avformat_close_input(&fmt_);
	pending_.clear();
	videoStream_ = audioStream_ = -1;
}

bool Movie::decodeSome(Sound& sound) {
	if (av_read_frame(fmt_, packet_) < 0) {
		// End of file: flush the decoders' last frames.
		if (!ended_) { avcodec_send_packet(video_, nullptr); if (audio_) avcodec_send_packet(audio_, nullptr); }
		ended_ = true;
	} else {
		AVCodecContext* c = packet_->stream_index == videoStream_ ? video_ : packet_->stream_index == audioStream_ ? audio_ : nullptr;
		if (c) avcodec_send_packet(c, packet_);
		av_packet_unref(packet_);
	}
	while (avcodec_receive_frame(video_, decoded_) == 0) {
		Pending p;
		int64_t pts = decoded_->best_effort_timestamp != AV_NOPTS_VALUE ? decoded_->best_effort_timestamp : decoded_->pts;
		p.time = pts == AV_NOPTS_VALUE ? (pending_.empty() ? 0 : pending_.back().time + 1 / 15.0) : double(pts) * videoTimeBase_;
		p.rgba.resize(size_t(width_) * height_ * 4);
		uint8_t* dst[1] = {p.rgba.data()};
		int stride[1] = {width_ * 4};
		sws_scale(sws_, decoded_->data, decoded_->linesize, 0, height_, dst, stride);
		pending_.push_back(std::move(p));
	}
	while (audio_ && swr_ && avcodec_receive_frame(audio_, decoded_) == 0) {
		int out = swr_get_out_samples(swr_, decoded_->nb_samples);
		std::vector<float> buf(size_t(std::max(out, 0)) * 2);
		uint8_t* dst[1] = {(uint8_t*)buf.data()};
		int got = swr_convert(swr_, dst, out, (const uint8_t**)decoded_->extended_data, decoded_->nb_samples);
		if (got > 0) { sound.movieAudio(buf.data(), got); audioQueued_ += got / 44100.0; }
	}
	return !ended_;
}

bool Movie::update(double seconds, Sound& sound) {
	if (!fmt_) return false;
	// Keep a little decoded ahead: the next video frame, and half a second of audio.
	int guard = 0;
	while (!ended_ && guard++ < 200 && (pending_.empty() || pending_.back().time < seconds + 0.2 || audioQueued_ < seconds + 0.5))
		decodeSome(sound);
	// Show the newest frame that is due.
	while (!pending_.empty() && pending_.front().time <= seconds) {
		frame_.swap(pending_.front().rgba);
		pending_.pop_front();
		newFrame_ = true;
	}
	if (ended_ && pending_.empty() && seconds >= audioQueued_) { close(); return false; }
	return true;
}

} // namespace sinclient
