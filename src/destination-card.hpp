// One destination's row in the dock: status, start/stop, live bitrate control and stats.
#pragma once

#include "advisor.hpp"
#include "destination.hpp"

#include <QFrame>

#include <functional>

class QLabel;
class QPushButton;
class QToolButton;
class QSlider;
class QSpinBox;
class QCheckBox;
class QProgressBar;

namespace msd {

class DestinationCard : public QFrame {
	Q_OBJECT

public:
	DestinationCard(Destination *dest, QWidget *parent = nullptr);

	Destination *Dest() const { return dest_; }

	std::function<void()> onEdit;
	std::function<void()> onDelete;
	std::function<void()> onDuplicate;
	std::function<void()> onMoveUp;
	std::function<void()> onMoveDown;
	std::function<void()> onConfigChanged; // something saved-worthy changed

	// findings: the advisor output for the whole plan; index: this card's position in it
	void Refresh(const std::vector<Finding> &findings, int index);
	void ReloadConfig(); // after the edit dialog changed settings

private:
	void ToggleStartStop();
	void CommitBitrate(int kbps);
	int MaxKbps() const;

	Destination *dest_;
	QLabel *dot_;
	QLabel *name_;
	QLabel *state_;
	QLabel *summary_;
	QPushButton *startStop_;
	QToolButton *menu_;
	QSlider *slider_;
	QSpinBox *spin_;
	QLabel *liveNote_;
	QCheckBox *auto_;
	QCheckBox *inAll_;
	QCheckBox *withObs_;
	QLabel *stats_;
	QProgressBar *congestion_;
	QLabel *finding_;
	bool updating_ = false;
};

} // namespace msd
