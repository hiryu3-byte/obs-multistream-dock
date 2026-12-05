#include "advisor.hpp"
#include "platforms.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>
#include <tuple>

namespace msd {

namespace {

constexpr double kWireOverhead = 1.06;   // RTMP chunk headers + TCP/IP
constexpr double kUploadWarn = 0.75;     // keep 25% headroom for bursts and other traffic
constexpr double kUploadProblem = 0.95;
constexpr double kCpuShare = 0.65;       // share of physical cores we let encoders take
constexpr int kNvencSessionLimit = 8;    // GeForce driver limit on simultaneous encodes

std::string Fmt(const char *fmt, double a = 0, double b = 0, double c = 0)
{
	char buf[512];
	std::snprintf(buf, sizeof(buf), fmt, a, b, c);
	return buf;
}

std::string Mbps(double kbps)
{
	return Fmt("%.1f Mbps", kbps / 1000.0);
}

std::string Label(const PlanItem &p)
{
	return p.name.empty() ? std::string("This destination") : p.name;
}

bool StartsWith(const std::string &s, const char *prefix)
{
	const size_t n = std::char_traits<char>::length(prefix);
	if (s.size() < n)
		return false;
	for (size_t i = 0; i < n; i++)
		if (std::tolower((unsigned char)s[i]) != prefix[i])
			return false;
	return true;
}

std::string Trim(const std::string &s)
{
	size_t b = s.find_first_not_of(" \t\r\n");
	if (b == std::string::npos)
		return {};
	size_t e = s.find_last_not_of(" \t\r\n");
	return s.substr(b, e - b + 1);
}

// Items that will be on the wire at the same time if the user presses "Start all".
bool Counts(const PlanItem &p)
{
	return p.enabled || p.live;
}

} // namespace

double Advisor::WireKbps(int videoKbps, int audioKbps)
{
	return (std::max(0, videoKbps) + std::max(0, audioKbps)) * kWireOverhead;
}

double Advisor::BitsPerPixel(int videoKbps, int width, int height, double fps)
{
	if (width <= 0 || height <= 0 || fps <= 0)
		return 0;
	return (videoKbps * 1000.0) / (double(width) * height * fps);
}

int Advisor::SuggestedHeight(int videoKbps, double fps)
{
	static const int heights[] = {1440, 1080, 936, 864, 720, 540, 480, 360};
	for (int h : heights) {
		int w = (h * 16 / 9 + 1) & ~1;
		if (BitsPerPixel(videoKbps, w, h, fps) >= 0.05)
			return h;
	}
	return 360;
}

double Advisor::X264Cores(const std::string &preset, int width, int height, double fps)
{
	// Rough cores of a current desktop CPU needed for one 1080p30 encode.
	static const std::map<std::string, double> per1080p30 = {
		{"ultrafast", 0.6}, {"superfast", 1.0}, {"veryfast", 1.5}, {"faster", 2.2},
		{"fast", 3.0},      {"medium", 4.0},    {"slow", 6.0},     {"slower", 9.0},
		{"veryslow", 14.0}, {"placebo", 30.0},
	};
	auto it = per1080p30.find(preset);
	double base = it == per1080p30.end() ? 1.5 : it->second;
	double scale = (double(std::max(width, 0)) * std::max(height, 0) * std::max(fps, 0.0)) / (1920.0 * 1080.0 * 30.0);
	return base * scale;
}

UploadBudget Advisor::Upload(const SystemProfile &sys, const std::vector<PlanItem> &plan)
{
	UploadBudget b;
	for (const auto &p : plan)
		if (Counts(p))
			b.plannedKbps += WireKbps(p.videoKbps, p.audioKbps);
	if (sys.mainStreaming)
		b.plannedKbps += WireKbps(sys.mainVideoKbps, sys.mainAudioKbps);
	b.availableKbps = sys.uploadKbps;
	b.ratio = sys.uploadKbps > 0 ? b.plannedKbps / sys.uploadKbps : 0;
	return b;
}

CpuBudget Advisor::Cpu(const SystemProfile &sys, const std::vector<PlanItem> &plan)
{
	CpuBudget b;
	for (const auto &p : plan)
		if (Counts(p) && !p.useMainEncoder && p.encoderKind == EncoderKind::Software)
			b.estimatedCores += X264Cores(p.x264Preset, p.width, p.height, p.fps);
	if (sys.mainStreaming && sys.mainEncoderKind == EncoderKind::Software)
		b.estimatedCores += X264Cores(sys.mainX264Preset, sys.baseWidth, sys.baseHeight, sys.baseFps);

	int cores = sys.physicalCores > 0 ? sys.physicalCores : (sys.logicalCores > 0 ? sys.logicalCores / 2 : 0);
	b.availableCores = cores * kCpuShare;
	b.ratio = b.availableCores > 0 ? b.estimatedCores / b.availableCores : 0;
	return b;
}

std::vector<Finding> Advisor::Evaluate(const SystemProfile &sys, const std::vector<PlanItem> &plan, int onlyItem)
{
	std::vector<Finding> out;
	auto add = [&](Severity s, int item, std::string title, std::string detail) {
		if (onlyItem >= 0 && item >= 0 && item != onlyItem)
			return;
		out.push_back({s, item, std::move(title), std::move(detail)});
	};

	// ---- Per-destination checks -------------------------------------------------
	std::map<std::pair<std::string, std::string>, int> seen;
	for (int i = 0; i < (int)plan.size(); i++) {
		const PlanItem &p = plan[i];
		const std::string who = Label(p);
		const std::string server = Trim(p.server);
		const std::string key = Trim(p.key);

		if (server.empty()) {
			add(Severity::Problem, i, who + ": no server URL", "Pick an ingest server or paste the RTMP URL from your platform.");
		} else if (!StartsWith(server, "rtmp://") && !StartsWith(server, "rtmps://")) {
			add(Severity::Problem, i, who + ": server must start with rtmp:// or rtmps://",
			    "Copy the full ingest URL from your platform's stream settings.");
		}
		if (key.empty())
			add(Severity::Problem, i, who + ": no stream key", "Paste the stream key from your platform's dashboard.");

		if (!server.empty() && !key.empty()) {
			auto k = std::make_pair(server, key);
			auto it = seen.find(k);
			if (it != seen.end())
				add(Severity::Problem, i, who + " uses the same server and key as " + Label(plan[it->second]),
				    "A platform only accepts one connection per key - the second one will kick the first off.");
			else
				seen[k] = i;
		}

		if (p.useMainEncoder && !sys.mainStreaming && !p.live)
			add(Severity::Info, i, who + " shares OBS's stream encoder",
			    "It can only go live while OBS's own Start Streaming is running. Choose a separate encoder to stream it on its own.");

		std::string pid = p.platformId == "custom" ? GuessPlatformFromUrl(server) : p.platformId;
		const Platform &plat = FindPlatform(pid);
		if (plat.maxVideoKbps > 0 && p.videoKbps > plat.maxVideoKbps)
			add(Severity::Warning, i,
			    who + Fmt(": %.0f kbps is above the platform limit", p.videoKbps),
			    plat.displayName + Fmt(" accepts up to %.0f kbps of video. Extra bitrate is wasted upload or makes the platform reject/transcode the stream. Lower it to %.0f kbps or less.",
						     plat.maxVideoKbps, plat.maxVideoKbps));
		if (plat.maxAudioKbps > 0 && p.audioKbps > plat.maxAudioKbps)
			add(Severity::Warning, i, who + Fmt(": audio %.0f kbps is above the platform limit", p.audioKbps),
			    plat.displayName + Fmt(" accepts up to %.0f kbps of audio.", plat.maxAudioKbps));
		if (plat.maxFps > 0 && p.fps > plat.maxFps + 0.5)
			add(Severity::Warning, i, who + Fmt(": %.0f fps is above the platform limit", p.fps),
			    plat.displayName + Fmt(" accepts up to %.0f fps. Use half frame rate for this destination.", plat.maxFps));

		double bpp = BitsPerPixel(p.videoKbps, p.width, p.height, p.fps);
		if (bpp > 0 && bpp < 0.035) {
			int h = SuggestedHeight(p.videoKbps, p.fps);
			add(Severity::Warning, i,
			    who + Fmt(": %.0f kbps is too low for %.0fp at %.0f fps", p.videoKbps, p.height, p.fps),
			    Fmt("Motion will look blocky. Scale this destination to %.0fp, lower its frame rate, or raise the bitrate.", h));
		} else if (bpp > 0 && bpp < 0.05) {
			add(Severity::Info, i, who + ": bitrate is on the low side for this resolution",
			    "Fine for talking or slides; fast games may look soft. Consider scaling down one step.");
		}

		if (p.live) {
			if (p.droppedPercent >= 1.0)
				add(Severity::Problem, i, who + Fmt(": dropping %.1f%% of frames", p.droppedPercent),
				    "The connection to this platform can't keep up. Lower its bitrate, turn on Auto-adjust, or try a closer server.");
			else if (p.congestion >= 0.5)
				add(Severity::Warning, i, who + ": network congestion",
				    "Data is backing up on the way to this server. Auto-adjust will lower the bitrate if it's on.");
		}
	}

	// ---- Upload bandwidth -----------------------------------------------------
	UploadBudget up = Advisor::Upload(sys, plan);
	if (up.plannedKbps > 0) {
		if (sys.uploadKbps <= 0) {
			add(Severity::Info, -1, "Upload speed not tested yet",
			    "Run the upload test so the dock can tell you whether all destinations fit (" + Mbps(up.plannedKbps) + " planned).");
		} else if (up.ratio > kUploadProblem) {
			add(Severity::Problem, -1,
			    "Not enough upload: " + Mbps(up.plannedKbps) + " planned, " + Mbps(sys.uploadKbps) + " available",
			    "Every destination will drop frames. Lower bitrates or turn off a destination until the total is under " +
				    Mbps(sys.uploadKbps * kUploadWarn) + ".");
		} else if (up.ratio > kUploadWarn) {
			add(Severity::Warning, -1,
			    Fmt("Upload is tight: %.0f%% of your measured speed", up.ratio * 100),
			    "Keep streams under 75% of upload (" + Mbps(sys.uploadKbps * kUploadWarn) +
				    ") so a busy moment on your network doesn't cause drops.");
		}
	}

	// ---- CPU (software x264) ---------------------------------------------------
	CpuBudget cpu = Advisor::Cpu(sys, plan);
	if (cpu.estimatedCores > 0 && cpu.availableCores > 0) {
		if (cpu.ratio > 1.0)
			add(Severity::Problem, -1,
			    Fmt("x264 encoding needs about %.1f cores; about %.1f are safe to use", cpu.estimatedCores, cpu.availableCores),
			    "Switch some destinations to a hardware encoder (NVENC, Quick Sync, AMF), use a faster x264 preset, a lower resolution, or share OBS's encoder.");
		else if (cpu.ratio > 0.75)
			add(Severity::Warning, -1, Fmt("x264 encoding will use a large share of the CPU (~%.0f%% of the safe budget)", cpu.ratio * 100),
			    "Games and OBS itself also need CPU. A hardware encoder for one destination would leave more room.");
	}
	if (sys.obsCpuPercent >= 85)
		add(Severity::Problem, -1, Fmt("OBS is using %.0f%% of the CPU", sys.obsCpuPercent),
		    "Expect stutter and skipped frames. Reduce software encodes or lower resolution/frame rate.");
	else if (sys.obsCpuPercent >= 70)
		add(Severity::Warning, -1, Fmt("OBS is using %.0f%% of the CPU", sys.obsCpuPercent), "There's little headroom left for another encode.");

	// ---- GPU encoders ------------------------------------------------------------
	int nvenc = 0, otherHw = 0;
	for (const auto &p : plan) {
		if (!Counts(p) || p.useMainEncoder)
			continue;
		if (p.encoderKind == EncoderKind::Nvidia)
			nvenc++;
		else if (p.encoderKind != EncoderKind::Software)
			otherHw++;
	}
	if (sys.mainStreaming && sys.mainEncoderKind == EncoderKind::Nvidia)
		nvenc++;
	else if (sys.mainStreaming && sys.mainEncoderKind != EncoderKind::Software)
		otherHw++;
	if (nvenc > kNvencSessionLimit)
		add(Severity::Problem, -1, Fmt("%.0f NVENC encodes at once", nvenc),
		    Fmt("GeForce drivers allow about %.0f at a time; extra destinations will fail to start. Share an encoder or use x264 for some.",
			kNvencSessionLimit));
	else if (nvenc + otherHw > 3)
		add(Severity::Info, -1, Fmt("%.0f hardware encodes at once", nvenc + otherHw),
		    "Each one adds GPU load on top of your game. If the game's frame rate drops, share OBS's encoder for destinations with the same settings.");

	// ---- Identical separate encoders --------------------------------------------
	std::map<std::tuple<std::string, int, int, int, int>, int> sameCount;
	for (const auto &p : plan)
		if (Counts(p) && !p.useMainEncoder)
			sameCount[{p.encoderName, p.width, p.height, (int)std::lround(p.fps), p.videoKbps}]++;
	for (const auto &kv : sameCount)
		if (kv.second >= 2) {
			add(Severity::Info, -1, Fmt("%.0f destinations encode identical video separately", kv.second),
			    "If one of them matches OBS's main stream settings, set it to \"Use OBS stream encoder\" to save CPU/GPU.");
			break;
		}

	// ---- Live render/encode health ----------------------------------------------
	if (sys.encodeLagPercent >= 0.5)
		add(Severity::Problem, -1, Fmt("Encoder overloaded: %.1f%% of frames skipped", sys.encodeLagPercent),
		    "Your encoders can't keep up. Use a faster preset, lower resolution or frame rate, or move a destination to another encoder.");
	if (sys.renderLagPercent >= 0.5)
		add(Severity::Warning, -1, Fmt("Rendering lag: %.1f%% of frames missed", sys.renderLagPercent),
		    "The GPU is busy (often the game). Cap the game's frame rate or run OBS as administrator.");

	std::stable_sort(out.begin(), out.end(), [](const Finding &a, const Finding &b) { return a.severity > b.severity; });
	return out;
}

Severity Advisor::Worst(const std::vector<Finding> &findings, int item)
{
	Severity s = Severity::Ok;
	for (const auto &f : findings)
		if (item == -2 || f.item == item || f.item == -1)
			s = std::max(s, f.severity);
	return s;
}

} // namespace msd
