// Streaming platform presets: default ingest servers and the limits each
// platform publishes. Pure C++ (no OBS / Qt) so it can be unit tested.
#pragma once

#include <string>
#include <vector>

namespace msd {

struct IngestServer {
	std::string name;
	std::string url;
};

struct Platform {
	std::string id;          // stable id stored in config ("twitch", "custom", ...)
	std::string displayName; // shown in the UI
	std::vector<IngestServer> servers;
	int maxVideoKbps = 0; // 0 = no published limit
	int maxAudioKbps = 0;
	int maxFps = 0;
	int keyintSec = 2;
	int recommendedVideoKbps = 0; // sensible starting point for new destinations
	std::string keyHelp;          // where users find their stream key
};

const std::vector<Platform> &AllPlatforms();
const Platform &FindPlatform(const std::string &id); // falls back to "custom"

// Guess a platform from an ingest URL (used when the user picks "Custom" but
// pastes a URL we recognise, so limits still apply).
std::string GuessPlatformFromUrl(const std::string &url);

} // namespace msd
