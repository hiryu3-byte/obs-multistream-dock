// The "Multistream" dock: health panel, destination cards, start/stop controls.
#pragma once

#include "advisor.hpp"
#include "config.hpp"
#include "destination-card.hpp"
#include "destination.hpp"
#include "speed-test.hpp"
#include "system-monitor.hpp"

#include <QWidget>

#include <memory>
#include <vector>

class QLabel;
class QPushButton;
class QProgressBar;
class QVBoxLayout;
class QTimer;
class QToolButton;

namespace msd {

class MultistreamDock : public QWidget {
	Q_OBJECT

public:
	explicit MultistreamDock(QWidget *parent = nullptr);
	~MultistreamDock() override;

	void StartAll();
	void StopAll();
	void OnObsStreamStarted();
	void OnObsStreamStopping();
	void Shutdown(); // OBS is exiting: stop everything, save
	void OnObsReady(); // OBS_FRONTEND_EVENT_FINISHED_LOADING

	DockConfig &Settings() { return cfg_; }
	void Save();

private:
	void BuildUi();
	void AddCard(Destination *d, int index = -1);
	void RebuildCards();
	void AddDestination();
	void EditDestination(Destination *d);
	void DuplicateDestination(Destination *d);
	void DeleteDestination(Destination *d);
	void Move(Destination *d, int delta);
	void RunSpeedTest();
	void EnterUploadManually();

	void Tick();
	void RefreshAll();

	SystemProfile Profile() const;
	PlanItem ToPlanItem(const DestinationConfig &c, const Destination *live, const SystemProfile &sys) const;
	std::vector<PlanItem> Plan(const SystemProfile &sys, int replaceIndex = -1, const DestinationConfig *replacement = nullptr) const;

	DockConfig cfg_;
	std::vector<Destination *> dests_; // owned via QObject parent
	std::vector<DestinationCard *> cards_;
	SystemMonitor monitor_;
	std::unique_ptr<SpeedTest> speedTest_;
	std::vector<Finding> findings_;

	QTimer *timer_ = nullptr;
	QLabel *uploadLabel_ = nullptr;
	QPushButton *testBtn_ = nullptr;
	QToolButton *uploadMenu_ = nullptr;
	QProgressBar *uploadBar_ = nullptr;
	QLabel *systemLabel_ = nullptr;
	QLabel *findingsLabel_ = nullptr;
	QToolButton *findingsToggle_ = nullptr;
	QPushButton *startAll_ = nullptr;
	QPushButton *stopAll_ = nullptr;
	QLabel *emptyHint_ = nullptr;
	QVBoxLayout *cardsLayout_ = nullptr;
	bool findingsExpanded_ = true;
	bool shuttingDown_ = false;
	bool obsReady_ = false;
};

} // namespace msd
