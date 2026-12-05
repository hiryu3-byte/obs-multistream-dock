// One streaming destination at runtime: owns its OBS output, service and
// (unless it shares OBS's encoder) its own video/audio encoders.
#pragma once

#include "config.hpp"

#include <QObject>
#include <QString>

#include <obs.h>

#include <cstdint>

namespace msd {

enum class DestState { Offline, Starting, Live, Reconnecting, Stopping, Failed };

struct DestStats {
	double sendKbps = 0;       // measured over the last second
	double droppedPercent = 0; // frames OBS had to drop for this connection
	int droppedFrames = 0;
	double congestion = 0;     // 0..1
	int currentVideoKbps = 0;  // what the encoder is set to right now (auto-adjust can lower it)
	int64_t uptimeSec = 0;
};

class Destination : public QObject {
	Q_OBJECT

public:
	explicit Destination(DestinationConfig cfg, QObject *parent = nullptr);
	~Destination() override;

	DestinationConfig &Config() { return cfg_; }
	const DestinationConfig &Config() const { return cfg_; }
	void SetConfig(const DestinationConfig &cfg); // takes effect on next start (bitrate applies live)

	bool Start();
	void Stop();
	bool Active() const { return output_ != nullptr; }
	DestState State() const { return state_; }
	const DestStats &Stats() const { return stats_; }
	QString LastError() const { return lastError_; }

	// Change the target video bitrate. Returns true if it took effect immediately.
	bool SetBitrate(int kbps);
	bool CanChangeBitrateLive() const;

	// Called once a second by the dock.
	void Tick();

signals:
	void Changed(); // state or stats updated

private:
	static void OnStart(void *data, calldata_t *cd);
	static void OnStop(void *data, calldata_t *cd);
	static void OnReconnect(void *data, calldata_t *cd);
	static void OnReconnected(void *data, calldata_t *cd);

	void Release();
	void ApplyEncoderBitrate(int kbps);
	void SetState(DestState s);

	DestinationConfig cfg_;
	DestState state_ = DestState::Offline;
	DestStats stats_;
	QString lastError_;

	obs_output_t *output_ = nullptr;
	obs_service_t *service_ = nullptr;
	obs_encoder_t *venc_ = nullptr;
	obs_encoder_t *aenc_ = nullptr;
	bool ownEncoders_ = false;
	bool liveBitrate_ = false;

	uint64_t lastBytes_ = 0;
	uint64_t lastBytesTime_ = 0;
	uint64_t startedAt_ = 0;
	int lastDropped_ = 0;
	int calmSeconds_ = 0;
	int cooldown_ = 0;
	int autoKbps_ = 0;
};

const char *StateLabel(DestState s);

} // namespace msd
