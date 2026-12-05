// Settings advisor: looks at the planned destinations, the measured upload speed and
// what we know about this PC, and explains which settings are likely to cause trouble.
// Pure C++ (no OBS / Qt) so every rule is unit tested.
#pragma once

#include <string>
#include <vector>

namespace msd {

enum class Severity { Ok = 0, Info = 1, Warning = 2, Problem = 3 };

enum class EncoderKind { Software, Nvidia, Intel, Amd, Apple, OtherHardware };

struct SystemProfile {
	int logicalCores = 0;
	int physicalCores = 0;
	double uploadKbps = 0; // 0 = not measured yet
	bool uploadMeasured = false;

	// OBS's own canvas
	int baseWidth = 1920;
	int baseHeight = 1080;
	double baseFps = 30;

	// OBS's main "Start Streaming" output, which shares the same upload link.
	bool mainStreaming = false;
	int mainVideoKbps = 0;
	int mainAudioKbps = 0;
	EncoderKind mainEncoderKind = EncoderKind::Software;
	std::string mainX264Preset = "veryfast";

	// Live measurements (negative = unknown)
	double obsCpuPercent = -1;   // OBS process CPU, 0-100 of the whole machine
	double encodeLagPercent = -1; // frames skipped because encoders couldn't keep up
	double renderLagPercent = -1; // frames missed because rendering was too slow
};

struct PlanItem {
	std::string name;
	bool enabled = true; // part of "Start all"
	bool live = false;   // output currently running
	std::string platformId = "custom";
	std::string server;
	std::string key;

	bool useMainEncoder = false; // reuse OBS's stream encoder (no extra CPU/GPU)
	std::string encoderName;     // display name, used in messages
	EncoderKind encoderKind = EncoderKind::Software;
	std::string x264Preset = "veryfast";
	int width = 1920;
	int height = 1080;
	double fps = 30;
	int videoKbps = 4500;
	int audioKbps = 160;

	// Live stats (only meaningful when live)
	double measuredKbps = 0;
	double droppedPercent = 0;
	double congestion = 0; // 0..1 from OBS
};

struct Finding {
	Severity severity = Severity::Info;
	int item = -1; // index into the plan, -1 = applies to everything
	std::string title;
	std::string detail; // what to do about it
};

struct UploadBudget {
	double plannedKbps = 0; // everything that would be sent at once, incl. overhead
	double availableKbps = 0;
	double ratio = 0; // planned / available, 0 if unknown
};

struct CpuBudget {
	double estimatedCores = 0; // cores' worth of software (x264) encoding
	double availableCores = 0;
	double ratio = 0;
};

class Advisor {
public:
	// Every rule. `onlyItem` >= 0 limits per-destination findings to that item
	// (used by the edit dialog) while still including global ones.
	static std::vector<Finding> Evaluate(const SystemProfile &sys, const std::vector<PlanItem> &plan, int onlyItem = -1);

	static UploadBudget Upload(const SystemProfile &sys, const std::vector<PlanItem> &plan);
	static CpuBudget Cpu(const SystemProfile &sys, const std::vector<PlanItem> &plan);

	// Kbps a destination really sends: video + audio + ~6% RTMP/TCP overhead.
	static double WireKbps(int videoKbps, int audioKbps);
	// Bits per pixel; ~0.05-0.1 looks good for H.264 game/desktop content.
	static double BitsPerPixel(int videoKbps, int width, int height, double fps);
	// Largest common 16:9 height that this bitrate can carry cleanly at `fps`.
	static int SuggestedHeight(int videoKbps, double fps);
	// Cores of a modern desktop CPU needed for one x264 encode.
	static double X264Cores(const std::string &preset, int width, int height, double fps);

	static Severity Worst(const std::vector<Finding> &findings, int item = -2);
};

} // namespace msd
