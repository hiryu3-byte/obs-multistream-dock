// Collects what the advisor needs from OBS and the PC: cores, OBS CPU use,
// render/encode lag, OBS's own stream settings and the list of usable encoders.
#pragma once

#include "advisor.hpp"

#include <obs.h>
#include <util/platform.h>

#include <deque>
#include <string>
#include <vector>

namespace msd {

struct EncoderChoice {
	std::string id;
	std::string name;
	EncoderKind kind;
	bool liveBitrate; // bitrate can change while streaming
};

EncoderKind KindFromEncoderId(const std::string &id);
std::vector<EncoderChoice> AvailableH264Encoders();
std::string KindLabel(EncoderKind k);

class SystemMonitor {
public:
	SystemMonitor();
	~SystemMonitor();

	// Call once a second from the UI thread.
	void Tick();

	// Snapshot for the advisor. uploadKbps is filled in by the caller.
	const SystemProfile &Profile() const { return profile_; }

	uint64_t TotalRamBytes() const { return ramBytes_; }

	// OBS's frontend (main window, stream output) only exists after
	// OBS_FRONTEND_EVENT_FINISHED_LOADING; calling into it earlier crashes OBS.
	void SetFrontendReady(bool ready) { frontendReady_ = ready; }

private:
	struct Sample {
		uint32_t encSkipped, encTotal, renderLagged, renderTotal;
	};

	os_cpu_usage_info_t *cpu_ = nullptr;
	std::deque<Sample> window_; // last few seconds of counters
	std::deque<double> cpuWindow_;
	SystemProfile profile_;
	uint64_t ramBytes_ = 0;
	bool frontendReady_ = false;
};

} // namespace msd
