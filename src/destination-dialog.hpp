// Add/edit a destination. Re-runs the advisor on every change so problems show
// up before you go live.
#pragma once

#include "advisor.hpp"
#include "config.hpp"
#include "system-monitor.hpp"

#include <QDialog>

#include <functional>

class QLineEdit;
class QComboBox;
class QSpinBox;
class QCheckBox;
class QRadioButton;
class QLabel;
class QTimer;
class QWidget;
class QDialogButtonBox;

namespace msd {

class DestinationDialog : public QDialog {
	Q_OBJECT

public:
	// evaluate(draft) returns findings for the draft as if it were saved (global ones included).
	using Evaluator = std::function<std::vector<Finding>(const DestinationConfig &draft)>;

	DestinationDialog(const DestinationConfig &cfg, bool active, Evaluator evaluate, QWidget *parent = nullptr);

	DestinationConfig Result() const;

private:
	void PlatformChanged();
	void UpdateVisibility();
	void ScheduleCheck();
	void RunCheck();

	DestinationConfig base_;
	bool active_;
	Evaluator evaluate_;
	std::vector<EncoderChoice> encoders_;

	QLineEdit *name_;
	QComboBox *platform_;
	QComboBox *server_;
	QLineEdit *key_;
	QLabel *keyHelp_;
	QRadioButton *ownEnc_;
	QRadioButton *sharedEnc_;
	QWidget *ownBox_;
	QComboBox *encoder_;
	QLabel *presetLabel_;
	QComboBox *preset_;
	QComboBox *resolution_;
	QComboBox *fps_;
	QSpinBox *video_;
	QComboBox *audio_;
	QComboBox *track_;
	QCheckBox *auto_;
	QSpinBox *minKbps_;
	QCheckBox *inAll_;
	QCheckBox *withObs_;
	QLabel *checks_;
	QTimer *debounce_;
	QDialogButtonBox *buttons_;
};

} // namespace msd
