#include "dock.hpp"
#include "destination-dialog.hpp"
#include "platforms.hpp"
#include "ui-common.hpp"

#include <obs-frontend-api.h>
#include <obs-module.h>
#include <obs-hotkey.h>

#include <QDateTime>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <ctime>

namespace msd {

namespace {
obs_hotkey_id g_hkStart = OBS_INVALID_HOTKEY_ID;
obs_hotkey_id g_hkStop = OBS_INVALID_HOTKEY_ID;
} // namespace

MultistreamDock::MultistreamDock(QWidget *parent) : QWidget(parent)
{
	cfg_.Load();
	BuildUi();

	for (const auto &c : cfg_.destinations) {
		auto *d = new Destination(c, this);
		dests_.push_back(d);
	}
	RebuildCards();

	g_hkStart = obs_hotkey_register_frontend(
		"msd.start_all", "Multistream: Start all destinations",
		[](void *data, obs_hotkey_id, obs_hotkey_t *, bool pressed) {
			if (pressed)
				QMetaObject::invokeMethod(static_cast<MultistreamDock *>(data), [d = static_cast<MultistreamDock *>(data)] { d->StartAll(); }, Qt::QueuedConnection);
		},
		this);
	g_hkStop = obs_hotkey_register_frontend(
		"msd.stop_all", "Multistream: Stop all destinations",
		[](void *data, obs_hotkey_id, obs_hotkey_t *, bool pressed) {
			if (pressed)
				QMetaObject::invokeMethod(static_cast<MultistreamDock *>(data), [d = static_cast<MultistreamDock *>(data)] { d->StopAll(); }, Qt::QueuedConnection);
		},
		this);
	if (cfg_.hotkeyStartAll)
		obs_hotkey_load(g_hkStart, cfg_.hotkeyStartAll);
	if (cfg_.hotkeyStopAll)
		obs_hotkey_load(g_hkStop, cfg_.hotkeyStopAll);

	timer_ = new QTimer(this);
	timer_->setInterval(1000);
	connect(timer_, &QTimer::timeout, this, &MultistreamDock::Tick);
	// Don't call into OBS's frontend here: this runs from obs_module_post_load,
	// before OBS's main window and outputs exist. OnObsReady() starts the timer.
}

void MultistreamDock::OnObsReady()
{
	if (obsReady_ || shuttingDown_)
		return;
	obsReady_ = true;
	monitor_.SetFrontendReady(true);
	timer_->start();
	Tick();
}

MultistreamDock::~MultistreamDock()
{
	Shutdown();
}

// ---------------------------------------------------------------------------------
// UI

void MultistreamDock::BuildUi()
{
	auto *outer = new QVBoxLayout(this);
	outer->setContentsMargins(0, 0, 0, 0);
	auto *scroll = new QScrollArea(this);
	scroll->setWidgetResizable(true);
	scroll->setFrameShape(QFrame::NoFrame);
	outer->addWidget(scroll);

	auto *content = new QWidget(scroll);
	scroll->setWidget(content);
	auto *root = new QVBoxLayout(content);
	root->setContentsMargins(6, 6, 6, 6);
	root->setSpacing(6);

	// --- Health panel ---------------------------------------------------------------
	auto *health = new QFrame(content);
	health->setFrameShape(QFrame::StyledPanel);
	auto *hl = new QVBoxLayout(health);
	hl->setContentsMargins(8, 6, 8, 6);
	hl->setSpacing(4);

	auto *upRow = new QHBoxLayout();
	uploadLabel_ = new QLabel(health);
	uploadLabel_->setTextFormat(Qt::RichText);
	testBtn_ = new QPushButton("Test upload", health);
	testBtn_->setToolTip("Measure your upload speed (about 12 seconds). Destinations that are live will make the result lower.");
	uploadMenu_ = new QToolButton(health);
	uploadMenu_->setText(QStringLiteral("⋯"));
	uploadMenu_->setPopupMode(QToolButton::InstantPopup);
	auto *um = new QMenu(uploadMenu_);
	um->addAction("Enter upload speed manually...", this, [this] { EnterUploadManually(); });
	um->addAction("Forget upload speed", this, [this] {
		cfg_.uploadKbps = 0;
		cfg_.uploadTestedAt = 0;
		Save();
		RefreshAll();
	});
	uploadMenu_->setMenu(um);
	upRow->addWidget(uploadLabel_, 1);
	upRow->addWidget(testBtn_);
	upRow->addWidget(uploadMenu_);
	hl->addLayout(upRow);

	uploadBar_ = new QProgressBar(health);
	uploadBar_->setRange(0, 100);
	uploadBar_->setTextVisible(true);
	uploadBar_->setToolTip("How much of your upload all running + Start-all destinations would use. Keep it under 75%.");
	hl->addWidget(uploadBar_);

	systemLabel_ = new QLabel(health);
	systemLabel_->setWordWrap(true);
	systemLabel_->setStyleSheet("font-size: small;");
	hl->addWidget(systemLabel_);

	auto *fRow = new QHBoxLayout();
	findingsToggle_ = new QToolButton(health);
	findingsToggle_->setAutoRaise(true);
	findingsToggle_->setToolButtonStyle(Qt::ToolButtonTextOnly);
	connect(findingsToggle_, &QToolButton::clicked, this, [this] {
		findingsExpanded_ = !findingsExpanded_;
		RefreshAll();
	});
	fRow->addWidget(findingsToggle_);
	fRow->addStretch(1);
	hl->addLayout(fRow);
	findingsLabel_ = new QLabel(health);
	findingsLabel_->setWordWrap(true);
	findingsLabel_->setTextFormat(Qt::RichText);
	findingsLabel_->setStyleSheet("font-size: small;");
	hl->addWidget(findingsLabel_);
	root->addWidget(health);

	connect(testBtn_, &QPushButton::clicked, this, &MultistreamDock::RunSpeedTest);

	// --- Controls ---------------------------------------------------------------------
	auto *controls = new QHBoxLayout();
	startAll_ = new QPushButton(QStringLiteral("▶ Start all"), content);
	stopAll_ = new QPushButton(QStringLiteral("■ Stop all"), content);
	auto *add = new QPushButton("+ Add", content);
	add->setToolTip("Add a streaming destination");
	controls->addWidget(startAll_);
	controls->addWidget(stopAll_);
	controls->addStretch(1);
	controls->addWidget(add);
	root->addLayout(controls);
	connect(startAll_, &QPushButton::clicked, this, [this] {
		// Warn before going live with settings the advisor thinks will fail.
		int problems = 0;
		QString list;
		for (const auto &f : findings_)
			if (f.severity == Severity::Problem) {
				problems++;
				list += "• " + QString::fromStdString(f.title) + "\n";
			}
		if (problems &&
		    QMessageBox::warning(this, "Multistream",
					 QString("These settings are likely to cause problems:\n\n%1\nStart anyway?").arg(list),
					 QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes)
			return;
		StartAll();
	});
	connect(stopAll_, &QPushButton::clicked, this, &MultistreamDock::StopAll);
	connect(add, &QPushButton::clicked, this, &MultistreamDock::AddDestination);

	emptyHint_ = new QLabel("No destinations yet. Click <b>+ Add</b> to add Twitch, YouTube, Facebook, Kick or any RTMP server.",
				content);
	emptyHint_->setWordWrap(true);
	root->addWidget(emptyHint_);

	cardsLayout_ = new QVBoxLayout();
	cardsLayout_->setSpacing(6);
	root->addLayout(cardsLayout_);
	root->addStretch(1);
}

void MultistreamDock::AddCard(Destination *d, int index)
{
	auto *card = new DestinationCard(d, this);
	card->onEdit = [this, d] { EditDestination(d); };
	card->onDelete = [this, d] { DeleteDestination(d); };
	card->onDuplicate = [this, d] { DuplicateDestination(d); };
	card->onMoveUp = [this, d] { Move(d, -1); };
	card->onMoveDown = [this, d] { Move(d, +1); };
	card->onConfigChanged = [this] {
		Save();
		RefreshAll();
	};
	connect(d, &Destination::Changed, card, [this, card] {
		auto it = std::find(cards_.begin(), cards_.end(), card);
		if (it != cards_.end())
			card->Refresh(findings_, (int)(it - cards_.begin()));
	});
	if (index < 0 || index > (int)cards_.size())
		index = (int)cards_.size();
	cards_.insert(cards_.begin() + index, card);
	cardsLayout_->insertWidget(index, card);
}

void MultistreamDock::RebuildCards()
{
	for (auto *c : cards_)
		c->deleteLater();
	cards_.clear();
	for (auto *d : dests_)
		AddCard(d);
	RefreshAll();
}

// ---------------------------------------------------------------------------------
// Destinations

void MultistreamDock::AddDestination()
{
	DestinationConfig c;
	c.id = NewId();
	c.name = "New destination";
	c.platformId = "twitch";
	auto encoders = AvailableH264Encoders();
	if (!encoders.empty())
		c.encoderId = encoders.front().id; // hardware first, if there is one

	const int index = (int)dests_.size();
	DestinationDialog dlg(
		c, false,
		[this, index](const DestinationConfig &draft) {
			SystemProfile sys = Profile();
			return Advisor::Evaluate(sys, Plan(sys, index, &draft), index);
		},
		this);
	if (dlg.exec() != QDialog::Accepted)
		return;

	auto *d = new Destination(dlg.Result(), this);
	dests_.push_back(d);
	AddCard(d);
	Save();
	RefreshAll();
}

void MultistreamDock::EditDestination(Destination *d)
{
	auto it = std::find(dests_.begin(), dests_.end(), d);
	if (it == dests_.end())
		return;
	const int index = (int)(it - dests_.begin());
	DestinationDialog dlg(
		d->Config(), d->Active(),
		[this, index](const DestinationConfig &draft) {
			SystemProfile sys = Profile();
			return Advisor::Evaluate(sys, Plan(sys, index, &draft), index);
		},
		this);
	if (dlg.exec() != QDialog::Accepted)
		return;
	d->SetConfig(dlg.Result());
	cards_[index]->ReloadConfig();
	Save();
	RefreshAll();
}

void MultistreamDock::DuplicateDestination(Destination *d)
{
	auto it = std::find(dests_.begin(), dests_.end(), d);
	if (it == dests_.end())
		return;
	DestinationConfig c = d->Config();
	c.id = NewId();
	c.name += " (copy)";
	c.key.clear(); // a key can only be used once at a time
	const int index = (int)(it - dests_.begin()) + 1;
	auto *copy = new Destination(c, this);
	dests_.insert(dests_.begin() + index, copy);
	AddCard(copy, index);
	Save();
	RefreshAll();
	EditDestination(copy);
}

void MultistreamDock::DeleteDestination(Destination *d)
{
	auto it = std::find(dests_.begin(), dests_.end(), d);
	if (it == dests_.end() || d->Active())
		return;
	const int index = (int)(it - dests_.begin());
	dests_.erase(it);
	DestinationCard *card = cards_[index];
	cards_.erase(cards_.begin() + index);
	cardsLayout_->removeWidget(card);
	card->deleteLater();
	d->deleteLater();
	Save();
	RefreshAll();
}

void MultistreamDock::Move(Destination *d, int delta)
{
	auto it = std::find(dests_.begin(), dests_.end(), d);
	if (it == dests_.end())
		return;
	int from = (int)(it - dests_.begin());
	int to = from + delta;
	if (to < 0 || to >= (int)dests_.size())
		return;
	std::swap(dests_[from], dests_[to]);
	std::swap(cards_[from], cards_[to]);
	for (auto *c : cards_)
		cardsLayout_->removeWidget(c);
	for (auto *c : cards_)
		cardsLayout_->addWidget(c);
	Save();
	RefreshAll();
}

// ---------------------------------------------------------------------------------
// Start / stop

void MultistreamDock::StartAll()
{
	if (!obsReady_)
		return;
	QStringList failed;
	const bool mainLive = obsReady_ && obs_frontend_streaming_active();
	for (auto *d : dests_) {
		const auto &c = d->Config();
		if (!c.enabled || d->Active())
			continue;
		if (c.useMainEncoder && !mainLive) {
			failed << QString("%1: waits for OBS's Start Streaming (shares its encoder)").arg(QString::fromStdString(c.name));
			continue;
		}
		if (!d->Start())
			failed << QString("%1: %2").arg(QString::fromStdString(c.name), d->LastError());
	}
	RefreshAll();
	if (!failed.isEmpty() && isVisible())
		QMessageBox::warning(this, "Multistream", "Some destinations didn't start:\n\n" + failed.join("\n"));
}

void MultistreamDock::StopAll()
{
	for (auto *d : dests_)
		if (d->Active())
			d->Stop();
	RefreshAll();
}

void MultistreamDock::OnObsStreamStarted()
{
	for (auto *d : dests_)
		if (d->Config().syncWithObs && !d->Active())
			d->Start();
	RefreshAll();
}

void MultistreamDock::OnObsStreamStopping()
{
	// Destinations sharing OBS's encoder must stop before it goes away.
	for (auto *d : dests_)
		if (d->Active() && (d->Config().syncWithObs || d->Config().useMainEncoder))
			d->Stop();
	RefreshAll();
}

void MultistreamDock::Shutdown()
{
	if (shuttingDown_)
		return;
	if (timer_)
		timer_->stop();
	if (speedTest_)
		speedTest_->Cancel();
	Save();
	shuttingDown_ = true;
	if (g_hkStart != OBS_INVALID_HOTKEY_ID)
		obs_hotkey_unregister(g_hkStart);
	if (g_hkStop != OBS_INVALID_HOTKEY_ID)
		obs_hotkey_unregister(g_hkStop);
	g_hkStart = g_hkStop = OBS_INVALID_HOTKEY_ID;
	for (auto *c : cards_)
		delete c;
	cards_.clear();
	for (auto *d : dests_)
		delete d; // force-stops and releases OBS objects
	dests_.clear();
}

void MultistreamDock::Save()
{
	if (shuttingDown_)
		return; // already saved and torn down
	cfg_.destinations.clear();
	for (auto *d : dests_)
		cfg_.destinations.push_back(d->Config());
	if (g_hkStart != OBS_INVALID_HOTKEY_ID) {
		obs_data_array_release(cfg_.hotkeyStartAll);
		cfg_.hotkeyStartAll = obs_hotkey_save(g_hkStart);
	}
	if (g_hkStop != OBS_INVALID_HOTKEY_ID) {
		obs_data_array_release(cfg_.hotkeyStopAll);
		cfg_.hotkeyStopAll = obs_hotkey_save(g_hkStop);
	}
	cfg_.Save();
}

// ---------------------------------------------------------------------------------
// Upload speed

void MultistreamDock::RunSpeedTest()
{
	if (speedTest_ && speedTest_->Running()) {
		speedTest_->Cancel();
		return;
	}
	const bool anyLive = std::any_of(dests_.begin(), dests_.end(), [](Destination *d) { return d->Active(); });
	if ((anyLive || (obsReady_ && obs_frontend_streaming_active())) &&
	    QMessageBox::question(this, "Multistream",
				  "You're streaming right now, so the test will measure only the upload that's left over, and it may "
				  "briefly cause dropped frames.\n\nRun the test anyway?") != QMessageBox::Yes)
		return;

	if (!speedTest_)
		speedTest_ = std::make_unique<SpeedTest>();
	testBtn_->setText("Cancel");
	QPointer<MultistreamDock> self(this);
	speedTest_->Start(
		cfg_.speedTestUrl,
		[self](double kbps, double fraction) {
			QMetaObject::invokeMethod(
				self,
				[self, kbps, fraction] {
					if (!self)
						return;
					self->uploadLabel_->setText(QString("Testing upload... %1% %2")
									   .arg((int)(fraction * 100))
									   .arg(kbps > 0 ? "• " + FormatMbps(kbps) : QString()));
				},
				Qt::QueuedConnection);
		},
		[self](double kbps, std::string error) {
			QMetaObject::invokeMethod(
				self,
				[self, kbps, error] {
					if (!self || self->shuttingDown_)
						return;
					self->testBtn_->setText("Test upload");
					if (!error.empty()) {
						if (error != "Cancelled.")
							QMessageBox::warning(
								self, "Multistream",
								QString("The upload test didn't work:\n%1\n\nYou can enter your upload speed manually from the ⋯ menu (use the upload number from your internet plan or speedtest.net).")
									.arg(QString::fromStdString(error)));
					} else {
						self->cfg_.uploadKbps = kbps;
						self->cfg_.uploadTestedAt = (long long)std::time(nullptr);
						self->cfg_.uploadManual = false;
						self->Save();
						blog(LOG_INFO, "[multistream-dock] Upload test: %.1f Mbps", kbps / 1000.0);
					}
					self->RefreshAll();
				},
				Qt::QueuedConnection);
		});
}

void MultistreamDock::EnterUploadManually()
{
	bool ok = false;
	double mbps = QInputDialog::getDouble(this, "Multistream", "Your upload speed in Mbps (megabits per second):",
					      cfg_.uploadKbps > 0 ? cfg_.uploadKbps / 1000.0 : 10.0, 0.5, 10000, 1, &ok);
	if (!ok)
		return;
	cfg_.uploadKbps = mbps * 1000.0;
	cfg_.uploadTestedAt = (long long)std::time(nullptr);
	cfg_.uploadManual = true;
	Save();
	RefreshAll();
}

// ---------------------------------------------------------------------------------
// Advisor input

SystemProfile MultistreamDock::Profile() const
{
	SystemProfile s = monitor_.Profile();
	s.uploadKbps = cfg_.uploadKbps;
	s.uploadMeasured = cfg_.uploadKbps > 0;
	return s;
}

PlanItem MultistreamDock::ToPlanItem(const DestinationConfig &c, const Destination *live, const SystemProfile &sys) const
{
	PlanItem p;
	p.name = c.name;
	p.enabled = c.enabled;
	p.platformId = c.platformId;
	p.server = c.server;
	p.key = c.key;
	p.useMainEncoder = c.useMainEncoder;
	p.audioKbps = c.audioKbps;

	if (c.useMainEncoder) {
		p.width = sys.baseWidth;
		p.height = sys.baseHeight;
		p.fps = sys.baseFps;
		p.videoKbps = sys.mainVideoKbps > 0 ? sys.mainVideoKbps : c.videoKbps;
		if (sys.mainAudioKbps > 0)
			p.audioKbps = sys.mainAudioKbps;
		p.encoderKind = sys.mainEncoderKind;
		p.encoderName = "OBS stream encoder";
	} else {
		p.height = c.scaleHeight > 0 && c.scaleHeight < sys.baseHeight ? c.scaleHeight : sys.baseHeight;
		p.width = sys.baseHeight > 0 ? (int)std::lround(double(sys.baseWidth) * p.height / sys.baseHeight) : sys.baseWidth;
		p.fps = sys.baseFps / std::max(1, c.fpsDivisor);
		p.videoKbps = c.videoKbps;
		p.encoderKind = KindFromEncoderId(c.encoderId);
		const char *n = obs_encoder_get_display_name(c.encoderId.c_str());
		p.encoderName = n ? n : c.encoderId;
		p.x264Preset = c.x264Preset;
	}

	if (live && live->Active()) {
		p.live = true;
		p.measuredKbps = live->Stats().sendKbps;
		p.droppedPercent = live->Stats().droppedPercent;
		p.congestion = live->Stats().congestion;
	}
	return p;
}

std::vector<PlanItem> MultistreamDock::Plan(const SystemProfile &sys, int replaceIndex, const DestinationConfig *replacement) const
{
	std::vector<PlanItem> plan;
	for (int i = 0; i < (int)dests_.size(); i++) {
		if (i == replaceIndex && replacement) {
			// Edited destination: judge it as if it would be started.
			PlanItem p = ToPlanItem(*replacement, dests_[i], sys);
			p.enabled = true;
			plan.push_back(p);
		} else {
			plan.push_back(ToPlanItem(dests_[i]->Config(), dests_[i], sys));
		}
	}
	if (replacement && replaceIndex >= (int)dests_.size()) {
		PlanItem p = ToPlanItem(*replacement, nullptr, sys);
		p.enabled = true;
		plan.push_back(p);
	}
	return plan;
}

// ---------------------------------------------------------------------------------
// Refresh

void MultistreamDock::Tick()
{
	if (shuttingDown_ || !obsReady_)
		return;
	monitor_.Tick();
	for (auto *d : dests_)
		d->Tick();
	RefreshAll();
}

void MultistreamDock::RefreshAll()
{
	if (shuttingDown_)
		return;
	const SystemProfile sys = Profile();
	const std::vector<PlanItem> plan = Plan(sys);
	findings_ = Advisor::Evaluate(sys, plan);

	// Upload line
	if (!(speedTest_ && speedTest_->Running())) {
		if (cfg_.uploadKbps > 0) {
			QString when;
			if (cfg_.uploadTestedAt > 0) {
				qint64 ago = QDateTime::currentSecsSinceEpoch() - cfg_.uploadTestedAt;
				when = ago < 3600	? QString("%1 min ago").arg(std::max<qint64>(1, ago / 60))
				       : ago < 172800 ? QString("%1 h ago").arg(ago / 3600)
						      : QString("%1 days ago").arg(ago / 86400);
			}
			uploadLabel_->setText(QString("<b>Upload:</b> %1 <span style='opacity:0.7'>(%2 %3)</span>")
						      .arg(FormatMbps(cfg_.uploadKbps), cfg_.uploadManual ? "entered" : "tested", when));
		} else {
			uploadLabel_->setText("<b>Upload:</b> not tested");
		}
	}

	const UploadBudget up = Advisor::Upload(sys, plan);
	Severity upSev = up.ratio > 0.95 ? Severity::Problem : up.ratio > 0.75 ? Severity::Warning : Severity::Ok;
	if (up.availableKbps > 0) {
		uploadBar_->setValue(std::min(100, (int)std::lround(up.ratio * 100)));
		uploadBar_->setFormat(QString("Planned %1 of %2 (%3%)")
					      .arg(FormatMbps(up.plannedKbps), FormatMbps(up.availableKbps))
					      .arg((int)std::lround(up.ratio * 100)));
	} else {
		uploadBar_->setValue(0);
		uploadBar_->setFormat(QString("Planned %1 • test upload to compare").arg(FormatMbps(up.plannedKbps)));
	}
	uploadBar_->setStyleSheet(QString("QProgressBar::chunk { background-color: %1; }").arg(SeverityColor(upSev).name()));

	// System line
	const CpuBudget cpu = Advisor::Cpu(sys, plan);
	QString sysText = QString("PC: %1 cores / %2 threads, %3 GB RAM")
				  .arg(sys.physicalCores)
				  .arg(sys.logicalCores)
				  .arg(monitor_.TotalRamBytes() / (1024.0 * 1024 * 1024), 0, 'f', 0);
	if (sys.obsCpuPercent >= 0)
		sysText += QString(" • OBS CPU %1%").arg(sys.obsCpuPercent, 0, 'f', 0);
	sysText += QString(" • Encode lag %1% • Render lag %2%")
			   .arg(std::max(0.0, sys.encodeLagPercent), 0, 'f', 1)
			   .arg(std::max(0.0, sys.renderLagPercent), 0, 'f', 1);
	if (cpu.estimatedCores > 0)
		sysText += QString(" • x264 needs ~%1 of %2 cores").arg(cpu.estimatedCores, 0, 'f', 1).arg(cpu.availableCores, 0, 'f', 1);
	if (sys.mainStreaming)
		sysText += QString(" • OBS stream: %1").arg(FormatKbps(sys.mainVideoKbps));
	systemLabel_->setText(sysText);

	// Global findings
	int global = 0, perDest = 0;
	Severity worst = Severity::Ok;
	QString html;
	for (const auto &f : findings_) {
		worst = std::max(worst, f.severity);
		if (f.item < 0) {
			global++;
			html += FindingHtml(f) + "<br>";
		} else {
			perDest++;
		}
	}
	QString summary = worst == Severity::Ok ? QString("%1 All checks passed").arg(SeverityIcon(Severity::Ok))
						: QString("%1 %2 check%3 need attention")
							  .arg(SeverityIcon(worst))
							  .arg(global + perDest)
							  .arg(global + perDest == 1 ? "" : "s");
	findingsToggle_->setText(summary + (global ? (findingsExpanded_ ? "  ▴" : "  ▾") : QString()));
	findingsToggle_->setStyleSheet(QString("color:%1; font-weight:bold;").arg(SeverityColor(worst).name()));
	if (perDest && global)
		html += QString("<span style='opacity:0.7'>%1 more on the destinations below.</span>").arg(perDest);
	findingsLabel_->setText(html);
	findingsLabel_->setVisible(findingsExpanded_ && global > 0);

	// Buttons
	const bool anyActive = std::any_of(dests_.begin(), dests_.end(), [](Destination *d) { return d->Active(); });
	const bool anyStartable = std::any_of(dests_.begin(), dests_.end(), [](Destination *d) { return d->Config().enabled && !d->Active(); });
	startAll_->setEnabled(anyStartable);
	stopAll_->setEnabled(anyActive);
	emptyHint_->setVisible(dests_.empty());

	for (int i = 0; i < (int)cards_.size(); i++)
		cards_[i]->Refresh(findings_, i);
}

} // namespace msd
