#include "config.hpp"

#include <obs-module.h>
#include <util/platform.h>
#include <util/bmem.h>

#include <algorithm>
#include <chrono>
#include <random>

namespace msd {

std::string NewId()
{
	static std::mt19937_64 rng{(uint64_t)std::chrono::high_resolution_clock::now().time_since_epoch().count()};
	static const char *hex = "0123456789abcdef";
	std::string s;
	uint64_t v = rng();
	for (int i = 0; i < 16; i++, v >>= 4)
		s.push_back(hex[v & 15]);
	return s;
}

static std::string Str(obs_data_t *d, const char *k)
{
	const char *v = obs_data_get_string(d, k);
	return v ? v : "";
}

obs_data_t *DestinationConfig::ToData() const
{
	obs_data_t *d = obs_data_create();
	obs_data_set_string(d, "id", id.c_str());
	obs_data_set_string(d, "name", name.c_str());
	obs_data_set_string(d, "platform", platformId.c_str());
	obs_data_set_string(d, "server", server.c_str());
	obs_data_set_string(d, "key", key.c_str());
	obs_data_set_bool(d, "enabled", enabled);
	obs_data_set_bool(d, "sync_with_obs", syncWithObs);
	obs_data_set_bool(d, "use_main_encoder", useMainEncoder);
	obs_data_set_string(d, "encoder", encoderId.c_str());
	obs_data_set_string(d, "x264_preset", x264Preset.c_str());
	obs_data_set_int(d, "scale_height", scaleHeight);
	obs_data_set_int(d, "fps_divisor", fpsDivisor);
	obs_data_set_int(d, "video_kbps", videoKbps);
	obs_data_set_int(d, "audio_kbps", audioKbps);
	obs_data_set_int(d, "audio_track", audioTrack);
	obs_data_set_bool(d, "auto_adjust", autoAdjust);
	obs_data_set_int(d, "min_kbps", minKbps);
	return d;
}

DestinationConfig DestinationConfig::FromData(obs_data_t *d)
{
	DestinationConfig c;
	obs_data_set_default_string(d, "name", c.name.c_str());
	obs_data_set_default_string(d, "platform", c.platformId.c_str());
	obs_data_set_default_bool(d, "enabled", c.enabled);
	obs_data_set_default_string(d, "encoder", c.encoderId.c_str());
	obs_data_set_default_string(d, "x264_preset", c.x264Preset.c_str());
	obs_data_set_default_int(d, "fps_divisor", c.fpsDivisor);
	obs_data_set_default_int(d, "video_kbps", c.videoKbps);
	obs_data_set_default_int(d, "audio_kbps", c.audioKbps);
	obs_data_set_default_int(d, "audio_track", c.audioTrack);
	obs_data_set_default_bool(d, "auto_adjust", c.autoAdjust);
	obs_data_set_default_int(d, "min_kbps", c.minKbps);

	c.id = Str(d, "id");
	if (c.id.empty())
		c.id = NewId();
	c.name = Str(d, "name");
	c.platformId = Str(d, "platform");
	c.server = Str(d, "server");
	c.key = Str(d, "key");
	c.enabled = obs_data_get_bool(d, "enabled");
	c.syncWithObs = obs_data_get_bool(d, "sync_with_obs");
	c.useMainEncoder = obs_data_get_bool(d, "use_main_encoder");
	c.encoderId = Str(d, "encoder");
	c.x264Preset = Str(d, "x264_preset");
	c.scaleHeight = (int)obs_data_get_int(d, "scale_height");
	c.fpsDivisor = std::max(1, (int)obs_data_get_int(d, "fps_divisor"));
	c.videoKbps = std::max(200, (int)obs_data_get_int(d, "video_kbps"));
	c.audioKbps = std::max(32, (int)obs_data_get_int(d, "audio_kbps"));
	c.audioTrack = std::min(6, std::max(1, (int)obs_data_get_int(d, "audio_track")));
	c.autoAdjust = obs_data_get_bool(d, "auto_adjust");
	c.minKbps = std::max(200, (int)obs_data_get_int(d, "min_kbps"));
	return c;
}

DockConfig::~DockConfig()
{
	obs_data_array_release(hotkeyStartAll);
	obs_data_array_release(hotkeyStopAll);
}

std::string DockConfig::Path()
{
	char *p = obs_module_config_path("config.json");
	std::string s = p ? p : "";
	bfree(p);
	return s;
}

void DockConfig::Load()
{
	destinations.clear();
	obs_data_t *root = obs_data_create_from_json_file_safe(Path().c_str(), "bak");
	if (!root)
		return;

	obs_data_array_t *arr = obs_data_get_array(root, "destinations");
	for (size_t i = 0, n = obs_data_array_count(arr); i < n; i++) {
		obs_data_t *item = obs_data_array_item(arr, i);
		destinations.push_back(DestinationConfig::FromData(item));
		obs_data_release(item);
	}
	obs_data_array_release(arr);

	uploadKbps = obs_data_get_double(root, "upload_kbps");
	uploadTestedAt = obs_data_get_int(root, "upload_tested_at");
	uploadManual = obs_data_get_bool(root, "upload_manual");
	const char *url = obs_data_get_string(root, "speed_test_url");
	if (url && *url)
		speedTestUrl = url;

	obs_data_array_release(hotkeyStartAll);
	obs_data_array_release(hotkeyStopAll);
	hotkeyStartAll = obs_data_get_array(root, "hotkey_start_all");
	hotkeyStopAll = obs_data_get_array(root, "hotkey_stop_all");
	obs_data_release(root);
}

void DockConfig::Save() const
{
	obs_data_t *root = obs_data_create();
	obs_data_array_t *arr = obs_data_array_create();
	for (const auto &d : destinations) {
		obs_data_t *item = d.ToData();
		obs_data_array_push_back(arr, item);
		obs_data_release(item);
	}
	obs_data_set_array(root, "destinations", arr);
	obs_data_array_release(arr);

	obs_data_set_double(root, "upload_kbps", uploadKbps);
	obs_data_set_int(root, "upload_tested_at", uploadTestedAt);
	obs_data_set_bool(root, "upload_manual", uploadManual);
	obs_data_set_string(root, "speed_test_url", speedTestUrl.c_str());
	if (hotkeyStartAll)
		obs_data_set_array(root, "hotkey_start_all", hotkeyStartAll);
	if (hotkeyStopAll)
		obs_data_set_array(root, "hotkey_stop_all", hotkeyStopAll);

	std::string path = Path();
	char *dir = obs_module_config_path("");
	if (dir) {
		os_mkdirs(dir);
		bfree(dir);
	}
	if (!obs_data_save_json_safe(root, path.c_str(), "tmp", "bak"))
		blog(LOG_WARNING, "[multistream-dock] Could not save %s", path.c_str());
	obs_data_release(root);
}

} // namespace msd
