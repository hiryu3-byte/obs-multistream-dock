#include "platforms.hpp"

#include <algorithm>
#include <cctype>

namespace msd {

// Limits mirror OBS Studio 33's own service list (plugins/rtmp-services/data/services.json).
const std::vector<Platform> &AllPlatforms()
{
	static const std::vector<Platform> platforms = {
		{"custom", "Custom RTMP / RTMPS", {}, 0, 0, 0, 2, 4500, "Use the server URL and stream key your service gave you."},
		{"twitch",
		 "Twitch",
		 {{"US East (N. Virginia)", "rtmp://use10.contribute.live-video.net/app/"},
		  {"US East (Ohio)", "rtmp://use20.contribute.live-video.net/app/"},
		  {"US West (Oregon)", "rtmp://usw20.contribute.live-video.net/app/"},
		  {"Asia Pacific (Singapore)", "rtmp://aps10.contribute.live-video.net/app/"},
		  {"Asia Pacific (Sydney)", "rtmp://aps20.contribute.live-video.net/app/"}},
		 6000,
		 320,
		 0,
		 2,
		 6000,
		 "Twitch: Creator Dashboard > Settings > Stream > Primary Stream key."},
		{"youtube",
		 "YouTube (RTMPS)",
		 {{"Primary", "rtmps://a.rtmps.youtube.com:443/live2"},
		  {"Backup", "rtmps://b.rtmps.youtube.com:443/live2?backup=1"},
		  {"Primary (legacy RTMP)", "rtmp://a.rtmp.youtube.com/live2"}},
		 51000,
		 160,
		 0,
		 2,
		 6000,
		 "YouTube: Studio > Create > Go live > Stream > Stream key."},
		{"facebook",
		 "Facebook Live",
		 {{"Default", "rtmps://rtmp-api.facebook.com:443/rtmp/"}},
		 9000,
		 128,
		 60,
		 2,
		 6000,
		 "Facebook: Live Producer > Streaming software > Stream key."},
		{"x",
		 "X (Twitter)",
		 {{"US West: California", "rtmp://ca.pscp.tv:80/x"},
		  {"US West: Oregon", "rtmp://or.pscp.tv:80/x"},
		  {"US East: Virginia", "rtmp://va.pscp.tv:80/x"}},
		 12000,
		 128,
		 60,
		 3,
		 6000,
		 "X: Media Studio > Producer > Sources > RTMP."},
		{"trovo",
		 "Trovo",
		 {{"Default", "rtmp://livepush.trovo.live/live/"}},
		 9000,
		 160,
		 0,
		 2,
		 6000,
		 "Trovo: Creator Studio > Stream settings."},
		{"kick",
		 "Kick",
		 {},
		 0,
		 0,
		 0,
		 2,
		 6000,
		 "Kick: Dashboard > Settings > Stream URL & Key (copy both)."},
	};
	return platforms;
}

const Platform &FindPlatform(const std::string &id)
{
	for (const auto &p : AllPlatforms())
		if (p.id == id)
			return p;
	return AllPlatforms().front();
}

static std::string Lower(std::string s)
{
	std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return (char)std::tolower(c); });
	return s;
}

std::string GuessPlatformFromUrl(const std::string &rawUrl)
{
	const std::string url = Lower(rawUrl);
	auto has = [&](const char *s) {
		return url.find(s) != std::string::npos;
	};
	// Twitch and Kick both run on Amazon IVS. Twitch uses "ingest.global-contribute" or
	// regional "<region>.contribute" hosts; Kick uses "<channel-id>.global-contribute".
	if (has("ingest.global-contribute.live-video.net") || has("twitch.tv"))
		return "twitch";
	if (has("kick.com") || has("global-contribute.live-video.net"))
		return "kick";
	if (has("contribute.live-video.net"))
		return "twitch";
	if (has("youtube.com"))
		return "youtube";
	if (has("facebook.com"))
		return "facebook";
	if (has("pscp.tv"))
		return "x";
	if (has("trovo.live"))
		return "trovo";
	if (has("kick.com") || has("global-contribute.live-video.net"))
		return "kick";
	return "custom";
}

} // namespace msd
