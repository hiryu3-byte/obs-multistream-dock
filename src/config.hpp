// Saved settings: the list of destinations plus dock-wide options.
#pragma once

#include <obs.h>

#include <string>
#include <vector>

namespace msd {

struct DestinationConfig {
	std::string id; // stable, generated once
	std::string name = "New destination";
	std::string platformId = "custom";
	std::string server;
	std::string key;

	bool enabled = true;       // included in "Start all"
	bool syncWithObs = false;  // start/stop together with OBS's Start Streaming

	bool useMainEncoder = false; // reuse OBS's stream encoder instead of encoding again
	std::string encoderId = "obs_x264";
	std::string x264Preset = "veryfast";
	int scaleHeight = 0;  // 0 = OBS canvas output size
	int fpsDivisor = 1;   // 1 = full frame rate, 2 = half
	int videoKbps = 4500;
	int audioKbps = 160;
	int audioTrack = 1;   // 1..6

	bool autoAdjust = true; // lower bitrate automatically when the connection struggles
	int minKbps = 1500;     // auto-adjust never goes below this

	obs_data_t *ToData() const;
	static DestinationConfig FromData(obs_data_t *data);
};

struct DockConfig {
	std::vector<DestinationConfig> destinations;
	double uploadKbps = 0;          // last measured (or manually entered) upload speed
	long long uploadTestedAt = 0;   // unix seconds, 0 = never
	bool uploadManual = false;
	std::string speedTestUrl = "https://speed.cloudflare.com/__up";
	obs_data_array_t *hotkeyStartAll = nullptr; // owned
	obs_data_array_t *hotkeyStopAll = nullptr;  // owned

	DockConfig() = default;
	DockConfig(const DockConfig &) = delete;
	DockConfig &operator=(const DockConfig &) = delete;
	~DockConfig();

	void Load();
	void Save() const;
	static std::string Path();
};

std::string NewId();

} // namespace msd
