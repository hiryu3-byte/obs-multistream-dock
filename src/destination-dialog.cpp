#include "destination-dialog.hpp"
#include "platforms.hpp"
#include "ui-common.hpp"

#include <obs.h>

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QScrollArea>
#include <QSpinBox>
#include <QTimer>
#include <QVBoxLayout>

namespace msd {

static void SelectData(QComboBox *box, const QVariant &v)
{
	int i = box->findData(v);
	if (i >= 0)
		box->setCurrentIndex(i);
}

DestinationDialog::DestinationDialog(const DestinationConfig &cfg, bool active, Evaluator evaluate, QWidget *parent)
	: QDialog(parent),
	  base_(cfg),
	  active_(active),
	  evaluate_(std::move(evaluate))
{
	setWindowTitle(cfg.server.empty() ? "Add destination" : "Edit destination");
	setMinimumWidth(520);

	auto *root = new QVBoxLayout(this);

	if (active) {
		auto *note = new QLabel("This destination is live. Bitrate changes apply right away; everything else applies the next time you start it.",
					this);
		note->setWordWrap(true);
		note->setStyleSheet(QString("color:%1;").arg(SeverityColor(Severity::Warning).name()));
		root->addWidget(note);
	}

	// --- Where ---------------------------------------------------------------------
	auto *where = new QGroupBox("Destination", this);
	auto *wf = new QFormLayout(where);
	name_ = new QLineEdit(QString::fromStdString(cfg.name), where);
	platform_ = new QComboBox(where);
	for (const auto &p : AllPlatforms())
		platform_->addItem(QString::fromStdString(p.displayName), QString::fromStdString(p.id));
	SelectData(platform_, QString::fromStdString(cfg.platformId));
	server_ = new QComboBox(where);
	server_->setEditable(true);
	server_->setInsertPolicy(QComboBox::NoInsert);
	key_ = new QLineEdit(QString::fromStdString(cfg.key), where);
	key_->setEchoMode(QLineEdit::Password);
	auto *show = new QPushButton("Show", where);
	show->setCheckable(true);
	connect(show, &QPushButton::toggled, this, [this, show](bool on) {
		key_->setEchoMode(on ? QLineEdit::Normal : QLineEdit::Password);
		show->setText(on ? "Hide" : "Show");
	});
	auto *keyRow = new QHBoxLayout();
	keyRow->addWidget(key_, 1);
	keyRow->addWidget(show);
	keyHelp_ = new QLabel(where);
	keyHelp_->setWordWrap(true);
	keyHelp_->setStyleSheet("opacity:0.75; font-size: small;");
	wf->addRow("Name", name_);
	wf->addRow("Platform", platform_);
	wf->addRow("Server", server_);
	wf->addRow("Stream key", keyRow);
	wf->addRow("", keyHelp_);
	root->addWidget(where);

	// --- Video ---------------------------------------------------------------------
	auto *video = new QGroupBox("Video", this);
	auto *vl = new QVBoxLayout(video);
	ownEnc_ = new QRadioButton("Encode separately (own bitrate, resolution and live bitrate control)", video);
	sharedEnc_ = new QRadioButton("Use OBS's stream encoder (no extra CPU/GPU; same video as OBS's main stream)", video);
	(cfg.useMainEncoder ? sharedEnc_ : ownEnc_)->setChecked(true);
	vl->addWidget(ownEnc_);
	vl->addWidget(sharedEnc_);

	ownBox_ = new QWidget(video);
	auto *of = new QFormLayout(ownBox_);
	of->setContentsMargins(0, 0, 0, 0);
	encoder_ = new QComboBox(ownBox_);
	encoders_ = AvailableH264Encoders();
	for (const auto &e : encoders_)
		encoder_->addItem(QString("%1  (%2)").arg(QString::fromStdString(e.name), QString::fromStdString(KindLabel(e.kind))),
				  QString::fromStdString(e.id));
	if (encoder_->findData(QString::fromStdString(cfg.encoderId)) < 0)
		encoder_->addItem(QString::fromStdString(cfg.encoderId) + " (not available)", QString::fromStdString(cfg.encoderId));
	SelectData(encoder_, QString::fromStdString(cfg.encoderId));

	presetLabel_ = new QLabel("x264 preset", ownBox_);
	preset_ = new QComboBox(ownBox_);
	for (const char *p : {"ultrafast", "superfast", "veryfast", "faster", "fast", "medium", "slow"})
		preset_->addItem(p, QString(p));
	SelectData(preset_, QString::fromStdString(cfg.x264Preset));

	obs_video_info ovi = {};
	obs_get_video_info(&ovi);
	resolution_ = new QComboBox(ownBox_);
	resolution_->addItem(QString("Same as OBS (%1x%2)").arg(ovi.output_width).arg(ovi.output_height), 0);
	for (int h : {1440, 1080, 936, 900, 864, 720, 540, 480, 360})
		if ((uint32_t)h < ovi.output_height)
			resolution_->addItem(QString("%1p").arg(h), h);
	SelectData(resolution_, cfg.scaleHeight);

	const double fps = ovi.fps_den ? double(ovi.fps_num) / ovi.fps_den : 30;
	fps_ = new QComboBox(ownBox_);
	fps_->addItem(QString("Same as OBS (%1 fps)").arg(fps, 0, 'g', 4), 1);
	fps_->addItem(QString("Half (%1 fps)").arg(fps / 2, 0, 'g', 4), 2);
	SelectData(fps_, cfg.fpsDivisor);

	video_ = new QSpinBox(ownBox_);
	video_->setRange(200, 100000);
	video_->setSingleStep(250);
	video_->setSuffix(" kbps");
	video_->setValue(cfg.videoKbps);

	auto_ = new QCheckBox("Lower automatically when the connection struggles, down to", ownBox_);
	auto_->setChecked(cfg.autoAdjust);
	minKbps_ = new QSpinBox(ownBox_);
	minKbps_->setRange(200, 100000);
	minKbps_->setSingleStep(250);
	minKbps_->setSuffix(" kbps");
	minKbps_->setValue(cfg.minKbps);
	auto *autoRow = new QHBoxLayout();
	autoRow->addWidget(auto_);
	autoRow->addWidget(minKbps_);
	autoRow->addStretch(1);

	of->addRow("Encoder", encoder_);
	of->addRow(presetLabel_, preset_);
	of->addRow("Resolution", resolution_);
	of->addRow("Frame rate", fps_);
	of->addRow("Video bitrate", video_);
	of->addRow("", autoRow);
	vl->addWidget(ownBox_);
	root->addWidget(video);

	// --- Audio & behaviour ------------------------------------------------------------
	auto *audio = new QGroupBox("Audio and starting", this);
	auto *af = new QFormLayout(audio);
	audio_ = new QComboBox(audio);
	for (int k : {96, 128, 160, 192, 256, 320})
		audio_->addItem(QString("%1 kbps").arg(k), k);
	SelectData(audio_, cfg.audioKbps);
	track_ = new QComboBox(audio);
	for (int t = 1; t <= 6; t++)
		track_->addItem(QString("Track %1").arg(t), t);
	SelectData(track_, cfg.audioTrack);
	inAll_ = new QCheckBox("Include in Start all", audio);
	inAll_->setChecked(cfg.enabled);
	withObs_ = new QCheckBox("Start and stop with OBS's Start Streaming button", audio);
	withObs_->setChecked(cfg.syncWithObs);
	af->addRow("Audio bitrate", audio_);
	af->addRow("Audio track", track_);
	af->addRow("", inAll_);
	af->addRow("", withObs_);
	root->addWidget(audio);

	// --- Checks ------------------------------------------------------------------
	auto *checksBox = new QGroupBox("Checks for this PC and connection", this);
	auto *cl = new QVBoxLayout(checksBox);
	checks_ = new QLabel(checksBox);
	checks_->setWordWrap(true);
	checks_->setTextFormat(Qt::RichText);
	checks_->setAlignment(Qt::AlignTop | Qt::AlignLeft);
	auto *scroll = new QScrollArea(checksBox);
	scroll->setWidget(checks_);
	scroll->setWidgetResizable(true);
	scroll->setFrameShape(QFrame::NoFrame);
	scroll->setMinimumHeight(110);
	cl->addWidget(scroll);
	root->addWidget(checksBox, 1);

	buttons_ = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
	connect(buttons_, &QDialogButtonBox::accepted, this, &QDialog::accept);
	connect(buttons_, &QDialogButtonBox::rejected, this, &QDialog::reject);
	root->addWidget(buttons_);

	debounce_ = new QTimer(this);
	debounce_->setSingleShot(true);
	debounce_->setInterval(150);
	connect(debounce_, &QTimer::timeout, this, &DestinationDialog::RunCheck);

	// Fill server list for the platform, keeping the saved URL.
	PlatformChanged();
	if (!cfg.server.empty()) {
		int i = server_->findData(QString::fromStdString(cfg.server));
		if (i >= 0)
			server_->setCurrentIndex(i);
		else
			server_->setEditText(QString::fromStdString(cfg.server));
	}

	connect(platform_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this] {
		PlatformChanged();
		ScheduleCheck();
	});
	connect(ownEnc_, &QRadioButton::toggled, this, [this] {
		UpdateVisibility();
		ScheduleCheck();
	});
	connect(encoder_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this] {
		UpdateVisibility();
		ScheduleCheck();
	});
	for (QComboBox *b : {server_, preset_, resolution_, fps_, audio_, track_})
		connect(b, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &DestinationDialog::ScheduleCheck);
	connect(server_, &QComboBox::editTextChanged, this, &DestinationDialog::ScheduleCheck);
	for (QLineEdit *e : {name_, key_})
		connect(e, &QLineEdit::textChanged, this, &DestinationDialog::ScheduleCheck);
	for (QSpinBox *s : {video_, minKbps_})
		connect(s, QOverload<int>::of(&QSpinBox::valueChanged), this, &DestinationDialog::ScheduleCheck);
	for (QCheckBox *c : {auto_, inAll_, withObs_})
		connect(c, &QCheckBox::toggled, this, &DestinationDialog::ScheduleCheck);

	UpdateVisibility();
	RunCheck();
}

void DestinationDialog::PlatformChanged()
{
	const std::string pid = platform_->currentData().toString().toStdString();
	const Platform &p = FindPlatform(pid);
	const QString current = server_->currentText();
	const bool currentFromList = server_->findText(current) >= 0; // a preset, not something the user typed
	server_->blockSignals(true);
	server_->clear();
	for (const auto &s : p.servers)
		server_->addItem(QString("%1  -  %2").arg(QString::fromStdString(s.name), QString::fromStdString(s.url)),
				 QString::fromStdString(s.url));
	if (p.servers.empty())
		server_->setEditText(currentFromList ? QString() : current);
	server_->blockSignals(false);
	server_->lineEdit()->setPlaceholderText(p.servers.empty() ? "rtmp://... or rtmps://..." : "");

	QString help = QString::fromStdString(p.keyHelp);
	if (p.maxVideoKbps > 0)
		help += QString("  Max video bitrate: %1 kbps.").arg(p.maxVideoKbps);
	keyHelp_->setText(help);

	// Suggest a name/bitrate for brand-new destinations
	if (name_->text().isEmpty() || name_->text() == "New destination")
		name_->setText(p.id == "custom" ? "New destination" : QString::fromStdString(p.displayName));
	if (base_.server.empty() && p.recommendedVideoKbps > 0)
		video_->setValue(p.recommendedVideoKbps);
}

void DestinationDialog::UpdateVisibility()
{
	ownBox_->setEnabled(ownEnc_->isChecked());
	const bool x264 = encoder_->currentData().toString() == "obs_x264";
	presetLabel_->setVisible(x264);
	preset_->setVisible(x264);
}

void DestinationDialog::ScheduleCheck()
{
	debounce_->start();
}

void DestinationDialog::RunCheck()
{
	const DestinationConfig draft = Result();
	auto findings = evaluate_ ? evaluate_(draft) : std::vector<Finding>{};

	QString html;
	bool problem = false;
	for (const auto &f : findings) {
		if (f.severity == Severity::Problem && f.item >= 0)
			problem = true;
		html += FindingHtml(f) + "<br><br>";
	}
	if (html.isEmpty())
		html = QString("<span style='color:%1'>%2</span> <b>No problems found.</b> These settings fit your measured upload and this PC.")
			       .arg(SeverityColor(Severity::Ok).name(), SeverityIcon(Severity::Ok));
	checks_->setText(html);

	// Allow saving with problems (e.g. no key yet), but make it obvious.
	buttons_->button(QDialogButtonBox::Ok)->setText(problem ? "Save anyway" : "Save");
}

DestinationConfig DestinationDialog::Result() const
{
	DestinationConfig c = base_;
	c.name = name_->text().trimmed().toStdString();
	if (c.name.empty())
		c.name = "Destination";
	c.platformId = platform_->currentData().toString().toStdString();
	QString server = server_->currentText().trimmed();
	// Picked from the list: the item text is "Name - url"; the data is the url.
	int idx = server_->currentIndex();
	if (idx >= 0 && server_->itemText(idx) == server)
		server = server_->itemData(idx).toString();
	c.server = server.toStdString();
	c.key = key_->text().trimmed().toStdString();
	c.useMainEncoder = sharedEnc_->isChecked();
	c.encoderId = encoder_->currentData().toString().toStdString();
	c.x264Preset = preset_->currentData().toString().toStdString();
	c.scaleHeight = resolution_->currentData().toInt();
	c.fpsDivisor = fps_->currentData().toInt();
	c.videoKbps = video_->value();
	c.autoAdjust = auto_->isChecked();
	c.minKbps = std::min(minKbps_->value(), c.videoKbps);
	c.audioKbps = audio_->currentData().toInt();
	c.audioTrack = track_->currentData().toInt();
	c.enabled = inAll_->isChecked();
	c.syncWithObs = withObs_->isChecked();
	return c;
}

} // namespace msd
