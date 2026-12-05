// Minimal self-contained tests for the advisor and platform presets.
// Build: c++ -std=c++17 -I../src advisor_test.cpp ../src/advisor.cpp ../src/platforms.cpp
#include "advisor.hpp"
#include "platforms.hpp"

#include <cmath>
#include <cstdio>
#include <string>

using namespace msd;

static int failures = 0;
#define CHECK(cond)                                                              \
	do {                                                                     \
		if (!(cond)) {                                                   \
			std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); \
			failures++;                                              \
		}                                                                \
	} while (0)

static bool Has(const std::vector<Finding> &f, Severity s, const std::string &needle, int item = -2)
{
	for (const auto &x : f)
		if (x.severity == s && (item == -2 || x.item == item) &&
		    (x.title.find(needle) != std::string::npos || x.detail.find(needle) != std::string::npos))
			return true;
	return false;
}

static PlanItem Item(const char *name, const char *platform, const char *server, const char *key, int kbps)
{
	PlanItem p;
	p.name = name;
	p.platformId = platform;
	p.server = server;
	p.key = key;
	p.videoKbps = kbps;
	p.encoderName = "NVIDIA NVENC H.264";
	p.encoderKind = EncoderKind::Nvidia;
	return p;
}

static SystemProfile Sys(double uploadKbps)
{
	SystemProfile s;
	s.physicalCores = 8;
	s.logicalCores = 16;
	s.uploadKbps = uploadKbps;
	s.uploadMeasured = uploadKbps > 0;
	return s;
}

int main()
{
	// Platform guessing
	CHECK(GuessPlatformFromUrl("rtmp://use10.contribute.live-video.net/app/") == "twitch");
	CHECK(GuessPlatformFromUrl("rtmp://ingest.global-contribute.live-video.net/app") == "twitch");
	CHECK(GuessPlatformFromUrl("rtmps://fa723fc1b171.global-contribute.live-video.net/app") == "kick");
	CHECK(GuessPlatformFromUrl("rtmps://a.rtmps.youtube.com:443/live2") == "youtube");
	CHECK(GuessPlatformFromUrl("rtmp://example.com/live") == "custom");
	CHECK(FindPlatform("nope").id == "custom");
	CHECK(FindPlatform("twitch").maxVideoKbps == 6000);

	// Math helpers
	CHECK(std::fabs(Advisor::WireKbps(6000, 160) - 6529.6) < 0.01);
	CHECK(std::fabs(Advisor::BitsPerPixel(6000, 1920, 1080, 60) - 0.0482) < 0.001);
	CHECK(Advisor::SuggestedHeight(2500, 60) == 540);
	CHECK(Advisor::SuggestedHeight(4500, 30) == 1080);
	CHECK(std::fabs(Advisor::X264Cores("veryfast", 1920, 1080, 60) - 3.0) < 0.01);

	// A clean, sensible setup: nothing above Info
	{
		std::vector<PlanItem> plan = {
			Item("Twitch", "twitch", "rtmp://use10.contribute.live-video.net/app/", "live_abc", 6000),
			Item("YouTube", "youtube", "rtmps://a.rtmps.youtube.com:443/live2", "yt-key", 6000),
		};
		auto f = Advisor::Evaluate(Sys(40000), plan);
		CHECK(Advisor::Worst(f) <= Severity::Info);
		auto up = Advisor::Upload(Sys(40000), plan);
		CHECK(std::fabs(up.plannedKbps - 2 * 6529.6) < 0.1);
	}

	// Missing key / bad scheme / duplicate
	{
		std::vector<PlanItem> plan = {
			Item("A", "custom", "http://x.com/live", "", 3000),
			Item("B", "custom", "rtmp://x.com/live", "k", 3000),
			Item("C", "custom", "rtmp://x.com/live", "k", 3000),
		};
		auto f = Advisor::Evaluate(Sys(50000), plan);
		CHECK(Has(f, Severity::Problem, "rtmp://", 0));
		CHECK(Has(f, Severity::Problem, "no stream key", 0));
		CHECK(Has(f, Severity::Problem, "same server and key", 2));
	}

	// Platform limit
	{
		std::vector<PlanItem> plan = {Item("Twitch", "twitch", "rtmp://use10.contribute.live-video.net/app/", "k", 8000)};
		auto f = Advisor::Evaluate(Sys(50000), plan);
		CHECK(Has(f, Severity::Warning, "above the platform limit", 0));
		// Custom platform with a recognised URL still gets the limit
		plan[0].platformId = "custom";
		f = Advisor::Evaluate(Sys(50000), plan);
		CHECK(Has(f, Severity::Warning, "above the platform limit", 0));
	}

	// Facebook fps limit
	{
		auto p = Item("FB", "facebook", "rtmps://rtmp-api.facebook.com:443/rtmp/", "k", 6000);
		p.fps = 120;
		auto f = Advisor::Evaluate(Sys(50000), {p});
		CHECK(Has(f, Severity::Warning, "fps is above", 0));
	}

	// Upload: tight and over
	{
		std::vector<PlanItem> plan = {
			Item("A", "custom", "rtmp://a/live", "1", 6000),
			Item("B", "custom", "rtmp://b/live", "2", 6000),
		};
		CHECK(Has(Advisor::Evaluate(Sys(15000), plan), Severity::Warning, "Upload is tight"));
		CHECK(Has(Advisor::Evaluate(Sys(10000), plan), Severity::Problem, "Not enough upload"));
		CHECK(Has(Advisor::Evaluate(Sys(0), plan), Severity::Info, "not tested"));
		// Disabled destinations don't count
		plan[1].enabled = false;
		CHECK(!Has(Advisor::Evaluate(Sys(10000), plan), Severity::Problem, "Not enough upload"));
		// OBS's own stream does count
		SystemProfile s = Sys(10000);
		s.mainStreaming = true;
		s.mainVideoKbps = 6000;
		s.mainAudioKbps = 160;
		CHECK(Has(Advisor::Evaluate(s, plan), Severity::Problem, "Not enough upload"));
	}

	// Low bitrate for resolution
	{
		auto p = Item("A", "custom", "rtmp://a/live", "1", 2500);
		p.fps = 60;
		auto f = Advisor::Evaluate(Sys(50000), {p});
		CHECK(Has(f, Severity::Warning, "too low for 1080p", 0));
		CHECK(Has(f, Severity::Warning, "540p", 0));
	}

	// CPU: three 1080p60 x264 "medium" encodes on 8 cores
	{
		std::vector<PlanItem> plan;
		for (int i = 0; i < 3; i++) {
			auto p = Item("X", "custom", "rtmp://a/live", std::to_string(i).c_str(), 6000);
			p.encoderKind = EncoderKind::Software;
			p.encoderName = "x264";
			p.x264Preset = "medium";
			p.fps = 60;
			plan.push_back(p);
		}
		auto f = Advisor::Evaluate(Sys(100000), plan);
		CHECK(Has(f, Severity::Problem, "x264 encoding needs"));
		CHECK(Has(f, Severity::Info, "identical video"));
	}

	// Shared encoder when OBS isn't streaming
	{
		auto p = Item("A", "custom", "rtmp://a/live", "1", 6000);
		p.useMainEncoder = true;
		CHECK(Has(Advisor::Evaluate(Sys(50000), {p}), Severity::Info, "Start Streaming", 0));
	}

	// Live health
	{
		auto p = Item("A", "custom", "rtmp://a/live", "1", 6000);
		p.live = true;
		p.droppedPercent = 3;
		SystemProfile s = Sys(50000);
		s.encodeLagPercent = 2;
		s.obsCpuPercent = 90;
		auto f = Advisor::Evaluate(s, {p});
		CHECK(Has(f, Severity::Problem, "dropping", 0));
		CHECK(Has(f, Severity::Problem, "Encoder overloaded"));
		CHECK(Has(f, Severity::Problem, "OBS is using 90%"));
		CHECK(f.front().severity == Severity::Problem); // sorted worst first
	}

	// onlyItem filter keeps global findings
	{
		std::vector<PlanItem> plan = {Item("A", "custom", "", "", 6000), Item("B", "custom", "rtmp://b/live", "", 6000)};
		auto f = Advisor::Evaluate(Sys(0), plan, 1);
		for (const auto &x : f)
			CHECK(x.item == -1 || x.item == 1);
		CHECK(Has(f, Severity::Info, "not tested"));
	}

	if (failures == 0)
		std::printf("All advisor tests passed\n");
	return failures == 0 ? 0 : 1;
}
