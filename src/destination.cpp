#include "destination.hpp"
#include "platforms.hpp"

#include <obs-frontend-api.h>
#include <obs-module.h>
#include <util/platform.h>

#include <QMetaObject>
#include <QPointer>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>

#define LOG(level, fmt, ...) blog(level, "[multistream-dock] " fmt, ##__VA_ARGS__)

namespace msd {

const char *StateLabel(DestState s)
{
	switch (s) {
	case DestState::Offline:
		return "Offline";
	case DestState::Starting:
		return "Connecting...";
	case DestState::Live:
		return "LIVE";
	case DestState::Reconnecting:
		return "Reconnecting...";
	case DestState::Stopping:
		return "Stopping...";
	case DestState::Failed:
		return "Failed";
	}
	return "";
}

Destination::Destination(DestinationConfig cfg, QObject *parent) : QObject(parent), cfg_(std::move(cfg)) {}

Destination::~Destination()
{
	if (output_) {
		signal_handler_t *sh = obs_output_get_signal_handler(output_);
		signal_handler_disconnect(sh, "start", OnStart, this);
		signal_handler_disconnect(sh, "stop", OnStop, this);
		signal_handler_disconnect(sh, "reconnect", OnReconnect, this);
		signal_handler_disconnect(sh, "reconnect_success", OnReconnected, this);
		obs_output_force_stop(output_);
	}
	Release();
}

void Destination::SetConfig(const DestinationConfig &cfg)
{
	const int oldKbps = cfg_.videoKbps;
	cfg_ = cfg;
	if (Active() && cfg.videoKbps != oldKbps)
		SetBitrate(cfg.videoKbps);
}

void Destination::SetState(DestState s)
{
	state_ = s;
	emit Changed();
}

// Each encoder plugin names its CBR mode slightly differently ("CBR" vs "cbr").
static void SetCbr(obs_data_t *settings, const std::string &encoderId)
{
	obs_data_t *defaults = obs_encoder_defaults(encoderId.c_str());
	const char *rc = defaults ? obs_data_get_string(defaults, "rate_control") : "";
	bool lower = rc && *rc && std::islower((unsigned char)rc[0]);
	obs_data_set_string(settings, "rate_control", lower ? "cbr" : "CBR");
	obs_data_release(defaults);
}

bool Destination::Start()
{
	if (Active())
		return true;
	lastError_.clear();

	std::string server = cfg_.server, key = cfg_.key;
	if (server.empty() || key.empty()) {
		lastError_ = "Server URL and stream key are required.";
		SetState(DestState::Failed);
		return false;
	}

	const std::string pid = cfg_.platformId == "custom" ? GuessPlatformFromUrl(server) : cfg_.platformId;
	const Platform &plat = FindPlatform(pid);
	const std::string tag = "msd: " + cfg_.name;

	// --- Encoders -----------------------------------------------------------------
	if (cfg_.useMainEncoder) {
		obs_output_t *main = obs_frontend_get_streaming_output();
		if (!main || !obs_output_active(main)) {
			obs_output_release(main);
			lastError_ = "This destination shares OBS's stream encoder. Click Start Streaming in OBS first.";
			SetState(DestState::Failed);
			return false;
		}
		venc_ = obs_encoder_get_ref(obs_output_get_video_encoder(main));
		aenc_ = obs_encoder_get_ref(obs_output_get_audio_encoder(main, 0));
		obs_output_release(main);
		ownEncoders_ = false;
		liveBitrate_ = false;
	} else {
		obs_data_t *vs = obs_data_create();
		SetCbr(vs, cfg_.encoderId);
		obs_data_set_int(vs, "bitrate", cfg_.videoKbps);
		obs_data_set_int(vs, "keyint_sec", plat.keyintSec > 0 ? plat.keyintSec : 2);
		if (cfg_.encoderId == "obs_x264")
			obs_data_set_string(vs, "preset", cfg_.x264Preset.c_str());
		venc_ = obs_video_encoder_create(cfg_.encoderId.c_str(), (tag + " video").c_str(), vs, nullptr);
		obs_data_release(vs);

		if (venc_) {
			obs_encoder_set_video(venc_, obs_get_video());
			obs_video_info ovi = {};
			if (cfg_.scaleHeight > 0 && obs_get_video_info(&ovi) && (uint32_t)cfg_.scaleHeight < ovi.output_height) {
				uint32_t h = (uint32_t)cfg_.scaleHeight & ~1u;
				uint32_t w = (uint32_t)std::lround(double(ovi.output_width) * h / ovi.output_height) & ~1u;
				obs_encoder_set_scaled_size(venc_, w, h);
			}
			if (cfg_.fpsDivisor > 1)
				obs_encoder_set_frame_rate_divisor(venc_, (uint32_t)cfg_.fpsDivisor);
		}

		obs_data_t *as = obs_data_create();
		obs_data_set_int(as, "bitrate", cfg_.audioKbps);
		aenc_ = obs_audio_encoder_create("ffmpeg_aac", (tag + " audio").c_str(), as, (size_t)(cfg_.audioTrack - 1),
						 nullptr);
		obs_data_release(as);
		if (aenc_)
			obs_encoder_set_audio(aenc_, obs_get_audio());

		ownEncoders_ = true;
		liveBitrate_ = (obs_get_encoder_caps(cfg_.encoderId.c_str()) & OBS_ENCODER_CAP_DYN_BITRATE) != 0;
	}

	if (!venc_ || !aenc_) {
		lastError_ = venc_ ? "Could not create the AAC audio encoder."
				   : QString("Could not create the video encoder \"%1\". Pick another encoder in Edit.")
					     .arg(QString::fromStdString(cfg_.encoderId));
		Release();
		SetState(DestState::Failed);
		return false;
	}

	// --- Service + output ---------------------------------------------------------
	obs_data_t *ss = obs_data_create();
	obs_data_set_string(ss, "server", server.c_str());
	obs_data_set_string(ss, "key", key.c_str());
	obs_data_set_bool(ss, "use_auth", false);
	service_ = obs_service_create_private("rtmp_custom", (tag + " service").c_str(), ss);
	obs_data_release(ss);

	output_ = obs_output_create("rtmp_output", (tag + " output").c_str(), nullptr, nullptr);
	if (!service_ || !output_) {
		lastError_ = "OBS could not create an RTMP output.";
		Release();
		SetState(DestState::Failed);
		return false;
	}

	obs_output_set_service(output_, service_);
	obs_output_set_video_encoder(output_, venc_);
	obs_output_set_audio_encoder(output_, aenc_, 0);
	obs_output_set_reconnect_settings(output_, 25, 3);

	signal_handler_t *sh = obs_output_get_signal_handler(output_);
	signal_handler_connect(sh, "start", OnStart, this);
	signal_handler_connect(sh, "stop", OnStop, this);
	signal_handler_connect(sh, "reconnect", OnReconnect, this);
	signal_handler_connect(sh, "reconnect_success", OnReconnected, this);

	stats_ = DestStats{};
	stats_.currentVideoKbps = cfg_.videoKbps;
	autoKbps_ = cfg_.videoKbps;
	lastBytes_ = 0;
	lastBytesTime_ = os_gettime_ns();
	lastDropped_ = 0;
	calmSeconds_ = 0;
	cooldown_ = 0;
	SetState(DestState::Starting);

	LOG(LOG_INFO, "Starting \"%s\" (%s, %d kbps, %s)", cfg_.name.c_str(), plat.displayName.c_str(), cfg_.videoKbps,
	    cfg_.useMainEncoder ? "shared OBS encoder" : cfg_.encoderId.c_str());

	if (!obs_output_start(output_)) {
		const char *err = obs_output_get_last_error(output_);
		lastError_ = err && *err ? QString::fromUtf8(err) : "The output failed to start.";
		signal_handler_disconnect(sh, "start", OnStart, this);
		signal_handler_disconnect(sh, "stop", OnStop, this);
		signal_handler_disconnect(sh, "reconnect", OnReconnect, this);
		signal_handler_disconnect(sh, "reconnect_success", OnReconnected, this);
		Release();
		SetState(DestState::Failed);
		return false;
	}
	return true;
}

void Destination::Stop()
{
	if (!output_)
		return;
	SetState(DestState::Stopping);
	obs_output_stop(output_);
}

void Destination::Release()
{
	obs_output_release(output_);
	obs_service_release(service_);
	obs_encoder_release(venc_);
	obs_encoder_release(aenc_);
	output_ = nullptr;
	service_ = nullptr;
	venc_ = nullptr;
	aenc_ = nullptr;
}

// ---- OBS signals (arrive on OBS threads; hop to the UI thread) ---------------------

void Destination::OnStart(void *data, calldata_t *)
{
	QPointer<Destination> self = static_cast<Destination *>(data);
	QMetaObject::invokeMethod(
		self,
		[self] {
			if (!self)
				return;
			self->startedAt_ = os_gettime_ns();
			self->SetState(DestState::Live);
		},
		Qt::QueuedConnection);
}

void Destination::OnStop(void *data, calldata_t *cd)
{
	QPointer<Destination> self = static_cast<Destination *>(data);
	const long long code = calldata_int(cd, "code");
	const char *lastErr = calldata_string(cd, "last_error");
	QString err = lastErr && *lastErr ? QString::fromUtf8(lastErr) : QString();
	QMetaObject::invokeMethod(
		self,
		[self, code, err] {
			if (!self || !self->output_)
				return;
			signal_handler_t *sh = obs_output_get_signal_handler(self->output_);
			signal_handler_disconnect(sh, "start", OnStart, self.data());
			signal_handler_disconnect(sh, "stop", OnStop, self.data());
			signal_handler_disconnect(sh, "reconnect", OnReconnect, self.data());
			signal_handler_disconnect(sh, "reconnect_success", OnReconnected, self.data());
			self->Release();
			self->stats_ = DestStats{};

			if (code == OBS_OUTPUT_SUCCESS) {
				self->SetState(DestState::Offline);
				return;
			}
			switch (code) {
			case OBS_OUTPUT_BAD_PATH:
				self->lastError_ = "Bad server URL.";
				break;
			case OBS_OUTPUT_CONNECT_FAILED:
				self->lastError_ = "Couldn't connect to the server.";
				break;
			case OBS_OUTPUT_INVALID_STREAM:
				self->lastError_ = "The server rejected the stream key.";
				break;
			case OBS_OUTPUT_DISCONNECTED:
				self->lastError_ = "Disconnected and couldn't reconnect.";
				break;
			case OBS_OUTPUT_ENCODE_ERROR:
				self->lastError_ = "Encoder error.";
				break;
			default:
				self->lastError_ = "Stream stopped unexpectedly.";
			}
			if (!err.isEmpty())
				self->lastError_ += " " + err;
			LOG(LOG_WARNING, "\"%s\" stopped: %s", self->cfg_.name.c_str(), self->lastError_.toUtf8().constData());
			self->SetState(DestState::Failed);
		},
		Qt::QueuedConnection);
}

void Destination::OnReconnect(void *data, calldata_t *)
{
	QPointer<Destination> self = static_cast<Destination *>(data);
	QMetaObject::invokeMethod(
		self,
		[self] {
			if (self && self->output_)
				self->SetState(DestState::Reconnecting);
		},
		Qt::QueuedConnection);
}

void Destination::OnReconnected(void *data, calldata_t *)
{
	QPointer<Destination> self = static_cast<Destination *>(data);
	QMetaObject::invokeMethod(
		self,
		[self] {
			if (self && self->output_)
				self->SetState(DestState::Live);
		},
		Qt::QueuedConnection);
}

// ---- Bitrate --------------------------------------------------------------------

bool Destination::CanChangeBitrateLive() const
{
	if (cfg_.useMainEncoder)
		return false;
	if (Active())
		return liveBitrate_;
	return (obs_get_encoder_caps(cfg_.encoderId.c_str()) & OBS_ENCODER_CAP_DYN_BITRATE) != 0;
}

void Destination::ApplyEncoderBitrate(int kbps)
{
	if (!venc_ || !ownEncoders_ || !liveBitrate_)
		return;
	obs_data_t *s = obs_encoder_get_settings(venc_);
	obs_data_set_int(s, "bitrate", kbps);
	obs_encoder_update(venc_, s);
	obs_data_release(s);
	stats_.currentVideoKbps = kbps;
}

bool Destination::SetBitrate(int kbps)
{
	kbps = std::max(200, kbps);
	cfg_.videoKbps = kbps;
	cfg_.minKbps = std::min(cfg_.minKbps, kbps);
	if (!Active() || !ownEncoders_)
		return false;
	if (!liveBitrate_)
		return false;
	autoKbps_ = kbps;
	calmSeconds_ = 0;
	ApplyEncoderBitrate(kbps);
	LOG(LOG_INFO, "\"%s\" bitrate -> %d kbps", cfg_.name.c_str(), kbps);
	emit Changed();
	return true;
}

// ---- Once-a-second stats + auto-adjust --------------------------------------------

void Destination::Tick()
{
	if (!output_ || state_ == DestState::Stopping)
		return;

	const uint64_t now = os_gettime_ns();
	const uint64_t bytes = obs_output_get_total_bytes(output_);
	const double secs = (now - lastBytesTime_) / 1e9;
	if (secs > 0.2 && bytes >= lastBytes_) {
		stats_.sendKbps = (bytes - lastBytes_) * 8.0 / 1000.0 / secs;
		lastBytes_ = bytes;
		lastBytesTime_ = now;
	}

	const int total = obs_output_get_total_frames(output_);
	const int dropped = obs_output_get_frames_dropped(output_);
	stats_.droppedFrames = dropped;
	stats_.droppedPercent = total > 0 ? 100.0 * dropped / total : 0;
	stats_.congestion = obs_output_get_congestion(output_);
	stats_.uptimeSec = startedAt_ && state_ != DestState::Starting ? (int64_t)((now - startedAt_) / 1000000000ULL) : 0;
	if (!ownEncoders_ && venc_) {
		obs_data_t *s = obs_encoder_get_settings(venc_);
		stats_.currentVideoKbps = (int)obs_data_get_int(s, "bitrate");
		obs_data_release(s);
	}

	// Auto-adjust: back off quickly when the link struggles, recover slowly.
	if (cfg_.autoAdjust && ownEncoders_ && liveBitrate_ && state_ == DestState::Live) {
		const int newDrops = dropped - lastDropped_;
		const bool struggling = stats_.congestion > 0.30 || newDrops > 0;
		if (cooldown_ > 0)
			cooldown_--;

		if (struggling && cooldown_ == 0 && autoKbps_ > cfg_.minKbps) {
			autoKbps_ = std::max(cfg_.minKbps, (int)(autoKbps_ * 0.80));
			ApplyEncoderBitrate(autoKbps_);
			LOG(LOG_INFO, "\"%s\" congested (%.2f, %d new drops): lowering to %d kbps", cfg_.name.c_str(),
			    stats_.congestion, newDrops, autoKbps_);
			cooldown_ = 3;
			calmSeconds_ = 0;
		} else if (stats_.congestion < 0.05 && newDrops == 0) {
			if (++calmSeconds_ >= 10 && autoKbps_ < cfg_.videoKbps) {
				autoKbps_ = std::min(cfg_.videoKbps, (int)(autoKbps_ * 1.08) + 50);
				ApplyEncoderBitrate(autoKbps_);
				calmSeconds_ = 0;
			}
		} else {
			calmSeconds_ = 0;
		}
	}
	lastDropped_ = dropped;
	emit Changed();
}

} // namespace msd
