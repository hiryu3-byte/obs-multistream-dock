#include "system-monitor.hpp"

#include <obs-frontend-api.h>
#include <media-io/video-io.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <numeric>

namespace msd {

static std::string Lower(std::string s)
{
	std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return (char)std::tolower(c); });
	return s;
}

EncoderKind KindFromEncoderId(const std::string &rawId)
{
	const std::string id = Lower(rawId);
	if (id.find("nvenc") != std::string::npos)
		return EncoderKind::Nvidia;
	if (id.find("qsv") != std::string::npos)
		return EncoderKind::Intel;
	if (id.find("amf") != std::string::npos)
		return EncoderKind::Amd;
	if (id.find("videotoolbox") != std::string::npos || id.find("apple") != std::string::npos)
		return EncoderKind::Apple;
	if (id.find("vaapi") != std::string::npos)
		return EncoderKind::OtherHardware;
	return EncoderKind::Software;
}

std::string KindLabel(EncoderKind k)
{
	switch (k) {
	case EncoderKind::Software:
		return "CPU";
	case EncoderKind::Nvidia:
		return "NVIDIA GPU";
	case EncoderKind::Intel:
		return "Intel GPU";
	case EncoderKind::Amd:
		return "AMD GPU";
	case EncoderKind::Apple:
		return "Apple media engine";
	default:
		return "GPU";
	}
}

std::vector<EncoderChoice> AvailableH264Encoders()
{
	std::vector<EncoderChoice> out;
	const char *id = nullptr;
	for (size_t i = 0; obs_enum_encoder_types(i, &id); i++) {
		if (!id || obs_get_encoder_type(id) != OBS_ENCODER_VIDEO)
			continue;
		const char *codec = obs_get_encoder_codec(id);
		if (!codec || strcmp(codec, "h264") != 0)
			continue;
		uint32_t caps = obs_get_encoder_caps(id);
		if (caps & (OBS_ENCODER_CAP_DEPRECATED | OBS_ENCODER_CAP_INTERNAL))
			continue;
		const char *name = obs_encoder_get_display_name(id);
		out.push_back({id, name ? name : id, KindFromEncoderId(id), (caps & OBS_ENCODER_CAP_DYN_BITRATE) != 0});
	}
	// Hardware first: it's what most multi-destination setups should use.
	std::stable_sort(out.begin(), out.end(), [](const EncoderChoice &a, const EncoderChoice &b) {
		return (a.kind != EncoderKind::Software) > (b.kind != EncoderKind::Software);
	});
	return out;
}

SystemMonitor::SystemMonitor()
{
	cpu_ = os_cpu_usage_info_start();
	profile_.logicalCores = os_get_logical_cores();
	profile_.physicalCores = os_get_physical_cores();
	ramBytes_ = os_get_sys_total_size();
}

SystemMonitor::~SystemMonitor()
{
	os_cpu_usage_info_destroy(cpu_);
}

static int SettingInt(obs_encoder_t *enc, const char *key)
{
	if (!enc)
		return 0;
	obs_data_t *s = obs_encoder_get_settings(enc);
	int v = s ? (int)obs_data_get_int(s, key) : 0;
	obs_data_release(s);
	return v;
}

void SystemMonitor::Tick()
{
	// Canvas
	obs_video_info ovi = {};
	if (obs_get_video_info(&ovi)) {
		profile_.baseWidth = (int)ovi.output_width;
		profile_.baseHeight = (int)ovi.output_height;
		profile_.baseFps = ovi.fps_den ? double(ovi.fps_num) / ovi.fps_den : 30.0;
	}

	// CPU (average of the last 5 seconds so the number doesn't jump around)
	if (cpu_) {
		cpuWindow_.push_back(os_cpu_usage_info_query(cpu_));
		while (cpuWindow_.size() > 5)
			cpuWindow_.pop_front();
		profile_.obsCpuPercent = std::accumulate(cpuWindow_.begin(), cpuWindow_.end(), 0.0) / cpuWindow_.size();
	}

	// Lag over a 10 second window
	video_t *video = obs_get_video();
	Sample s{video ? video_output_get_skipped_frames(video) : 0, video ? video_output_get_total_frames(video) : 0,
		 obs_get_lagged_frames(), obs_get_total_frames()};
	window_.push_back(s);
	while (window_.size() > 10)
		window_.pop_front();
	const Sample &a = window_.front();
	uint32_t encTotal = s.encTotal - a.encTotal;
	uint32_t renderTotal = s.renderTotal - a.renderTotal;
	profile_.encodeLagPercent = encTotal > 0 ? 100.0 * (s.encSkipped - a.encSkipped) / encTotal : 0;
	profile_.renderLagPercent = renderTotal > 0 ? 100.0 * (s.renderLagged - a.renderLagged) / renderTotal : 0;

	// OBS's own stream (it shares the upload link)
	profile_.mainStreaming = false;
	profile_.mainVideoKbps = profile_.mainAudioKbps = 0;
	if (!frontendReady_)
		return;
	profile_.mainStreaming = obs_frontend_streaming_active();
	if (obs_output_t *main = obs_frontend_get_streaming_output()) {
		obs_encoder_t *venc = obs_output_get_video_encoder(main);
		obs_encoder_t *aenc = obs_output_get_audio_encoder(main, 0);
		profile_.mainVideoKbps = SettingInt(venc, "bitrate");
		profile_.mainAudioKbps = SettingInt(aenc, "bitrate");
		if (venc) {
			const char *id = obs_encoder_get_id(venc);
			profile_.mainEncoderKind = KindFromEncoderId(id ? id : "");
			obs_data_t *st = obs_encoder_get_settings(venc);
			const char *preset = st ? obs_data_get_string(st, "preset") : nullptr;
			profile_.mainX264Preset = preset && *preset ? preset : "veryfast";
			obs_data_release(st);
		}
		obs_output_release(main);
	}
}

} // namespace msd
