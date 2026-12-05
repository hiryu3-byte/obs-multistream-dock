#include "destination-card.hpp"
#include "platforms.hpp"
#include "system-monitor.hpp"
#include "ui-common.hpp"

#include <obs.h>

#include <QCheckBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QSlider>
#include <QSpinBox>
#include <QToolButton>
#include <QVBoxLayout>

namespace msd {

DestinationCard::DestinationCard(Destination *dest, QWidget *parent) : QFrame(parent), dest_(dest)
{
	setFrameShape(QFrame::StyledPanel);
	setObjectName("msdCard");

	auto *root = new QVBoxLayout(this);
	root->setContentsMargins(8, 6, 8, 6);
	root->setSpacing(4);

	// Header: ● Name  [state]        [Start] [⋯]
	auto *header = new QHBoxLayout();
	dot_ = new QLabel(QStringLiteral("●"), this);
	name_ = new QLabel(this);
	QFont bold = name_->font();
	bold.setBold(true);
	name_->setFont(bold);
	state_ = new QLabel(this);
	startStop_ = new QPushButton(this);
	startStop_->setMinimumWidth(70);
	menu_ = new QToolButton(this);
	menu_->setText(QStringLiteral("⋯"));
	menu_->setPopupMode(QToolButton::InstantPopup);
	menu_->setToolTip("More");

	auto *m = new QMenu(menu_);
	m->addAction("Edit settings...", this, [this] {
		if (onEdit)
			onEdit();
	});
	m->addAction("Duplicate", this, [this] {
		if (onDuplicate)
			onDuplicate();
	});
	m->addAction("Move up", this, [this] {
		if (onMoveUp)
			onMoveUp();
	});
	m->addAction("Move down", this, [this] {
		if (onMoveDown)
			onMoveDown();
	});
	m->addSeparator();
	m->addAction("Delete", this, [this] {
		if (dest_->Active()) {
			QMessageBox::information(this, "Multistream", "Stop this destination before deleting it.");
			return;
		}
		if (QMessageBox::question(this, "Multistream",
					  QString("Delete \"%1\"?").arg(QString::fromStdString(dest_->Config().name))) ==
			    QMessageBox::Yes &&
		    onDelete)
			onDelete();
	});
	menu_->setMenu(m);

	header->addWidget(dot_);
	header->addWidget(name_, 1);
	header->addWidget(state_);
	header->addWidget(startStop_);
	header->addWidget(menu_);
	root->addLayout(header);

	summary_ = new QLabel(this);
	summary_->setStyleSheet("opacity: 0.75; font-size: small;");
	summary_->setWordWrap(true);
	root->addWidget(summary_);

	// Bitrate: [slider] [spin kbps]
	auto *br = new QHBoxLayout();
	br->addWidget(new QLabel("Bitrate", this));
	slider_ = new QSlider(Qt::Horizontal, this);
	slider_->setSingleStep(100);
	slider_->setPageStep(500);
	spin_ = new QSpinBox(this);
	spin_->setSuffix(" kbps");
	spin_->setSingleStep(250);
	spin_->setKeyboardTracking(false);
	br->addWidget(slider_, 1);
	br->addWidget(spin_);
	root->addLayout(br);

	liveNote_ = new QLabel(this);
	liveNote_->setStyleSheet("font-size: small;");
	liveNote_->setWordWrap(true);
	root->addWidget(liveNote_);

	// Options
	auto *opts = new QHBoxLayout();
	auto_ = new QCheckBox("Auto-adjust", this);
	auto_->setToolTip("Lower the bitrate automatically when this connection gets congested, then recover when it clears.");
	inAll_ = new QCheckBox("In Start all", this);
	inAll_->setToolTip("Include this destination when you press Start all.");
	withObs_ = new QCheckBox("With OBS stream", this);
	withObs_->setToolTip("Start and stop together with OBS's own Start Streaming button.");
	opts->addWidget(auto_);
	opts->addWidget(inAll_);
	opts->addWidget(withObs_);
	opts->addStretch(1);
	root->addLayout(opts);

	// Live stats
	auto *st = new QHBoxLayout();
	stats_ = new QLabel(this);
	stats_->setStyleSheet("font-size: small;");
	congestion_ = new QProgressBar(this);
	congestion_->setRange(0, 100);
	congestion_->setTextVisible(false);
	congestion_->setFixedHeight(6);
	congestion_->setMaximumWidth(80);
	congestion_->setToolTip("Network congestion to this server");
	st->addWidget(stats_, 1);
	st->addWidget(congestion_);
	root->addLayout(st);

	finding_ = new QLabel(this);
	finding_->setWordWrap(true);
	finding_->setTextFormat(Qt::RichText);
	finding_->setStyleSheet("font-size: small;");
	root->addWidget(finding_);

	// Wiring
	connect(startStop_, &QPushButton::clicked, this, &DestinationCard::ToggleStartStop);
	connect(slider_, &QSlider::valueChanged, this, [this](int v) {
		if (!updating_) {
			updating_ = true;
			spin_->setValue(v);
			updating_ = false;
		}
	});
	connect(slider_, &QSlider::sliderReleased, this, [this] { CommitBitrate(slider_->value()); });
	connect(slider_, &QSlider::actionTriggered, this, [this](int action) {
		// keyboard / page clicks (not drags) commit straight away
		if (action != QAbstractSlider::SliderMove && !slider_->isSliderDown())
			QMetaObject::invokeMethod(this, [this] { CommitBitrate(slider_->value()); }, Qt::QueuedConnection);
	});
	connect(spin_, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int v) {
		if (updating_)
			return;
		updating_ = true;
		slider_->setValue(v);
		updating_ = false;
		CommitBitrate(v);
	});
	connect(auto_, &QCheckBox::toggled, this, [this](bool on) {
		if (updating_)
			return;
		dest_->Config().autoAdjust = on;
		if (onConfigChanged)
			onConfigChanged();
	});
	connect(inAll_, &QCheckBox::toggled, this, [this](bool on) {
		if (updating_)
			return;
		dest_->Config().enabled = on;
		if (onConfigChanged)
			onConfigChanged();
	});
	connect(withObs_, &QCheckBox::toggled, this, [this](bool on) {
		if (updating_)
			return;
		dest_->Config().syncWithObs = on;
		if (onConfigChanged)
			onConfigChanged();
	});

	ReloadConfig();
}

int DestinationCard::MaxKbps() const
{
	const auto &c = dest_->Config();
	const std::string pid = c.platformId == "custom" ? GuessPlatformFromUrl(c.server) : c.platformId;
	const Platform &p = FindPlatform(pid);
	int max = p.maxVideoKbps > 0 ? p.maxVideoKbps : 20000;
	return std::max(max, c.videoKbps);
}

void DestinationCard::ReloadConfig()
{
	updating_ = true;
	const auto &c = dest_->Config();
	name_->setText(QString::fromStdString(c.name));

	slider_->setRange(500, MaxKbps());
	spin_->setRange(200, 100000);
	slider_->setValue(c.videoKbps);
	spin_->setValue(c.videoKbps);
	auto_->setChecked(c.autoAdjust);
	inAll_->setChecked(c.enabled);
	withObs_->setChecked(c.syncWithObs);

	const bool shared = c.useMainEncoder;
	slider_->setEnabled(!shared);
	spin_->setEnabled(!shared);
	auto_->setEnabled(!shared);

	QString enc;
	if (shared) {
		enc = "OBS stream encoder (shared)";
	} else {
		const char *n = obs_encoder_get_display_name(c.encoderId.c_str());
		enc = n ? QString::fromUtf8(n) : QString::fromStdString(c.encoderId);
		enc += c.scaleHeight > 0 ? QString(" • %1p").arg(c.scaleHeight) : QString(" • canvas size");
		if (c.fpsDivisor > 1)
			enc += " • half fps";
	}
	const Platform &p = FindPlatform(c.platformId);
	summary_->setText(QString("%1 • %2 • audio %3 kbps (track %4)")
				  .arg(QString::fromStdString(p.displayName), enc)
				  .arg(c.audioKbps)
				  .arg(c.audioTrack));
	updating_ = false;
}

void DestinationCard::CommitBitrate(int kbps)
{
	if (dest_->Config().videoKbps == kbps)
		return;
	dest_->SetBitrate(kbps);
	if (onConfigChanged)
		onConfigChanged();
}

void DestinationCard::ToggleStartStop()
{
	if (dest_->Active())
		dest_->Stop();
	else if (!dest_->Start())
		QMessageBox::warning(this, "Multistream",
				     QString("Couldn't start \"%1\":\n%2").arg(QString::fromStdString(dest_->Config().name), dest_->LastError()));
}

void DestinationCard::Refresh(const std::vector<Finding> &findings, int index)
{
	const DestState s = dest_->State();
	const DestStats &st = dest_->Stats();
	const bool active = dest_->Active();

	QColor dotColor = QColor(0x80, 0x80, 0x80);
	if (s == DestState::Live)
		dotColor = st.droppedPercent >= 1 || st.congestion >= 0.5 ? SeverityColor(Severity::Warning)
									    : SeverityColor(Severity::Ok);
	else if (s == DestState::Starting || s == DestState::Reconnecting || s == DestState::Stopping)
		dotColor = SeverityColor(Severity::Warning);
	else if (s == DestState::Failed)
		dotColor = SeverityColor(Severity::Problem);
	dot_->setStyleSheet(QString("color:%1;").arg(dotColor.name()));

	QString stateText = StateLabel(s);
	if (s == DestState::Live && st.uptimeSec > 0)
		stateText += " " + FormatDuration(st.uptimeSec);
	state_->setText(stateText);
	state_->setToolTip(s == DestState::Failed ? dest_->LastError() : QString());
	startStop_->setText(active ? "Stop" : "Start");
	startStop_->setEnabled(s != DestState::Stopping);

	if (active) {
		QString t = QString("Sending %1").arg(FormatKbps(st.sendKbps));
		if (!dest_->Config().useMainEncoder && st.currentVideoKbps && st.currentVideoKbps != dest_->Config().videoKbps)
			t += QString(" (auto: %1)").arg(FormatKbps(st.currentVideoKbps));
		t += QString(" • Dropped %1 (%2%)").arg(st.droppedFrames).arg(st.droppedPercent, 0, 'f', 1);
		stats_->setText(t);
		congestion_->setValue((int)(st.congestion * 100));
		congestion_->setVisible(true);
	} else {
		stats_->setText(s == DestState::Failed ? QString("<span style='color:%1'>%2</span>")
								  .arg(SeverityColor(Severity::Problem).name(),
								       dest_->LastError().toHtmlEscaped())
						       : QString());
		congestion_->setVisible(false);
	}

	if (dest_->Config().useMainEncoder)
		liveNote_->setText("Uses OBS's own stream bitrate. Change it in OBS Settings → Output.");
	else if (!dest_->CanChangeBitrateLive())
		liveNote_->setText("This encoder can't change bitrate while live; new bitrate applies next start.");
	else
		liveNote_->setText(active ? "Bitrate changes apply instantly." : QString());
	liveNote_->setVisible(!liveNote_->text().isEmpty());

	// Worst finding that is specific to this destination
	const Finding *worst = nullptr;
	int count = 0;
	for (const auto &f : findings)
		if (f.item == index) {
			count++;
			if (!worst || f.severity > worst->severity)
				worst = &f;
		}
	if (worst) {
		QString html = FindingHtml(*worst, false);
		if (count > 1)
			html += QString(" <span style='opacity:0.7'>(+%1 more - see Edit)</span>").arg(count - 1);
		finding_->setText(html);
		QString tip;
		for (const auto &f : findings)
			if (f.item == index)
				tip += QString::fromStdString(f.title + "\n" + f.detail + "\n\n");
		finding_->setToolTip(tip.trimmed());
		finding_->setVisible(true);
	} else {
		finding_->setVisible(false);
	}
}

} // namespace msd
