#include "OBSPowerPointPresenter.hpp"

#include <OBSApp.hpp>
#include <utility/PowerPointSource.hpp>
#include <widgets/OBSBasic.hpp>

#include <qt-wrappers.hpp>

#include <QFont>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>

#include "moc_OBSPowerPointPresenter.cpp"

void OpenPowerPointPresenter(obs_source_t *source)
{
	/* one window; opening it again just points it at the chosen source */
	static QPointer<OBSPowerPointPresenter> presenter;

	if (!presenter)
		presenter = new OBSPowerPointPresenter(OBSBasic::Get());

	if (presenter->Source() != source)
		presenter->SetSource(source);

	presenter->show();
	presenter->raise();
	presenter->activateWindow();
}

OBSPowerPointPresenter::OBSPowerPointPresenter(QWidget *parent) : QDialog(parent)
{
	setWindowTitle(QTStr("PowerPoint.Title"));
	setAttribute(Qt::WA_DeleteOnClose);
	setWindowFlag(Qt::WindowMaximizeButtonHint);

	/* the keyboard drives the slides, so nothing here may keep the focus */
	sourceName = new QLabel(this);
	QFont nameFont = sourceName->font();
	nameFont.setBold(true);
	sourceName->setFont(nameFont);

	reloadButton = new QPushButton(QTStr("PowerPoint.ReloadSlides"), this);
	liveButton = new QPushButton(QTStr("PowerPoint.LiveStart"), this);
	cleanButton = new QPushButton(QTStr("PowerPoint.CleanUp"), this);
	cleanButton->setToolTip(QTStr("PowerPoint.CleanUpTooltip"));

	progress = new QProgressBar(this);
	progress->setVisible(false);
	status = new QLabel(QTStr("PowerPoint.Hint"), this);
	status->setWordWrap(true);

	thumbnails = new QListWidget(this);
	thumbnails->setFixedWidth(210);
	thumbnails->setFocusPolicy(Qt::NoFocus);
	thumbnails->setIconSize(QSize(160, 90));

	currentSlide = new QLabel(this);
	currentSlide->setAlignment(Qt::AlignCenter);
	currentSlide->setMinimumSize(480, 270);
	currentSlide->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
	currentSlide->setFrameShape(QFrame::StyledPanel);

	nextSlide = new QLabel(this);
	nextSlide->setAlignment(Qt::AlignCenter);
	nextSlide->setMinimumSize(240, 135);
	nextSlide->setMaximumWidth(280);
	nextSlide->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
	nextSlide->setFrameShape(QFrame::StyledPanel);

	notesView = new QPlainTextEdit(this);
	notesView->setReadOnly(true);
	notesView->setFocusPolicy(Qt::NoFocus);
	notesView->setPlaceholderText(QTStr("PowerPoint.NoNotes"));
	QFont notesFont = notesView->font();
	notesFont.setPointSize(notesFont.pointSize() + 4);
	notesView->setFont(notesFont);

	firstButton = new QPushButton(QTStr("PowerPoint.First"), this);
	previousButton = new QPushButton(QTStr("PowerPoint.Previous"), this);
	nextButton = new QPushButton(QTStr("PowerPoint.Next"), this);
	lastButton = new QPushButton(QTStr("PowerPoint.Last"), this);
	QPushButton *resetClockButton = new QPushButton(QTStr("PowerPoint.ResetTimer"), this);

	counter = new QLabel("0 / 0", this);
	QFont bigFont = counter->font();
	bigFont.setPointSize(bigFont.pointSize() + 6);
	bigFont.setBold(true);
	counter->setFont(bigFont);
	clock = new QLabel("00:00:00", this);
	clock->setFont(bigFont);

	for (QPushButton *button :
	     {reloadButton, liveButton, cleanButton, firstButton, previousButton, nextButton, lastButton,
	      resetClockButton})
		button->setFocusPolicy(Qt::NoFocus);

	QHBoxLayout *headerRow = new QHBoxLayout;
	headerRow->addWidget(sourceName, 1);
	headerRow->addWidget(liveButton);
	headerRow->addWidget(reloadButton);
	headerRow->addWidget(cleanButton);

	QHBoxLayout *lowerRow = new QHBoxLayout;
	lowerRow->addWidget(nextSlide);
	lowerRow->addWidget(notesView, 1);

	QVBoxLayout *right = new QVBoxLayout;
	right->addWidget(currentSlide, 3);
	right->addLayout(lowerRow, 2);

	QHBoxLayout *content = new QHBoxLayout;
	content->addWidget(thumbnails);
	content->addLayout(right, 1);

	QHBoxLayout *navRow = new QHBoxLayout;
	navRow->addWidget(firstButton);
	navRow->addWidget(previousButton);
	navRow->addWidget(counter);
	navRow->addWidget(nextButton);
	navRow->addWidget(lastButton);
	navRow->addStretch();
	navRow->addWidget(clock);
	navRow->addWidget(resetClockButton);

	QVBoxLayout *layout = new QVBoxLayout(this);
	layout->addLayout(headerRow);
	layout->addWidget(progress);
	layout->addWidget(status);
	layout->addLayout(content, 1);
	layout->addLayout(navRow);

	PowerPointService &service = PowerPointService::Instance();
	connect(&service, &PowerPointService::Started, this, [this](obs_source_t *started) {
		if (started != source)
			return;
		progress->setVisible(true);
		progress->setValue(0);
		reloadButton->setEnabled(false);
		status->setText(QTStr("PowerPoint.Exporting"));
	});
	connect(&service, &PowerPointService::Progress, this, [this](int done, int total) {
		progress->setMaximum(total);
		progress->setValue(done);
	});
	connect(&service, &PowerPointService::Finished, this, [this](obs_source_t *finished) {
		if (finished != source)
			return;
		progress->setVisible(false);
		reloadButton->setEnabled(true);
		LoadFromSource();
		ResetClock();
		status->setText(QTStr("PowerPoint.Loaded").arg(images.size()));
	});
	connect(&service, &PowerPointService::Failed, this, [this](const QString &message) {
		progress->setVisible(false);
		reloadButton->setEnabled(true);
		status->setText(message);
	});

	connect(&service, &PowerPointService::LiveStarting, this, [this](obs_source_t *starting) {
		if (starting != source)
			return;
		liveButton->setEnabled(false);
		status->setText(QTStr("PowerPoint.LiveStarting"));
	});
	connect(&service, &PowerPointService::LiveRunning, this, [this](obs_source_t *running, int) {
		if (running != source)
			return;
		SetLive(true);
		status->setText(QTStr("PowerPoint.LiveHint"));
	});
	connect(&service, &PowerPointService::LivePositionChanged, this,
		[this](obs_source_t *moved, int index, int total, int clickIndex, int clickCount) {
			if (moved != source)
				return;
			liveClickIndex = clickIndex;
			liveClickCount = clickCount;
			status->setText(QTStr("PowerPoint.LivePosition").arg(index + 1).arg(total).arg(clickIndex).arg(clickCount));
			SelectSlide(index, false);
		});
	connect(&service, &PowerPointService::LiveEnded, this, [this](obs_source_t *ended, const QString &error) {
		if (ended && ended != source)
			return;
		SetLive(false);
		status->setText(error.isEmpty() ? QTStr("PowerPoint.LiveEnded") : error);
		/* the slide pictures take over again, at the slide the show stopped on */
		SelectSlide(current, true);
	});

	connect(reloadButton, &QPushButton::clicked, this, &OBSPowerPointPresenter::Reload);
	connect(liveButton, &QPushButton::clicked, this, &OBSPowerPointPresenter::ToggleLive);
	connect(cleanButton, &QPushButton::clicked, this, &OBSPowerPointPresenter::CleanUp);
	connect(resetClockButton, &QPushButton::clicked, this, &OBSPowerPointPresenter::ResetClock);
	connect(firstButton, &QPushButton::clicked, this, [this]() { Jump(0); });
	connect(previousButton, &QPushButton::clicked, this, [this]() { Step(-1); });
	connect(nextButton, &QPushButton::clicked, this, [this]() { Step(1); });
	connect(lastButton, &QPushButton::clicked, this, [this]() { Jump(int(images.size()) - 1); });
	connect(thumbnails, &QListWidget::currentRowChanged, this, [this](int row) {
		if (row >= 0)
			Jump(row);
	});

	clockTimer = new QTimer(this);
	connect(clockTimer, &QTimer::timeout, this, &OBSPowerPointPresenter::UpdateClock);
	clockTimer->start(1000);

	UpdateControls();
	resize(1100, 720);
}

void OBSPowerPointPresenter::SetSource(obs_source_t *newSource)
{
	slideChangedSignal.Disconnect();
	removedSignal.Disconnect();

	source = newSource;
	if (!source)
		return;

	signal_handler_t *handler = obs_source_get_signal_handler(source);
	slideChangedSignal.Connect(handler, "slide_changed", OnSlideChanged, this);
	removedSignal.Connect(handler, "remove", OnSourceRemoved, this);

	sourceName->setText(QTStr("PowerPoint.Source").arg(QString::fromUtf8(obs_source_get_name(source))));
	status->setText(QTStr("PowerPoint.Hint"));
	SetLive(PowerPointService::Instance().IsLive());

	LoadFromSource();
	ResetClock();
}

/* Reads the slides and notes the source holds and starts at the slide it is showing. */
void OBSPowerPointPresenter::LoadFromSource()
{
	images = source ? PowerPointService::Slides(source) : QStringList();
	notes = source ? PowerPointService::Notes(source) : QStringList();

	int index = 0;
	if (source) {
		calldata_t params;
		calldata_init(&params);
		if (proc_handler_call(obs_source_get_proc_handler(source), "current_index", &params))
			index = int(calldata_int(&params, "current_index"));
		calldata_free(&params);
	}

	thumbnails->blockSignals(true);
	thumbnails->clear();
	for (int i = 0; i < images.size(); i++) {
		const QPixmap picture(images[i]);
		if (i == 0 && !picture.isNull())
			thumbnails->setIconSize(QSize(160, std::max(1, 160 * picture.height() / picture.width())));

		new QListWidgetItem(QIcon(picture.scaledToWidth(160, Qt::SmoothTransformation)), QString::number(i + 1),
				    thumbnails);
	}
	thumbnails->blockSignals(false);

	if (images.isEmpty()) {
		currentFull = QPixmap();
		nextFull = QPixmap();
		notesView->clear();
		counter->setText("0 / 0");
		RefreshPictures();
		UpdateControls();
		status->setText(QTStr("PowerPoint.NoSlides"));
		return;
	}

	SelectSlide(index, false);
}

void OBSPowerPointPresenter::Reload()
{
	if (source)
		PowerPointService::Instance().Reload(source);
}

void OBSPowerPointPresenter::ToggleLive()
{
	if (!source)
		return;

	if (live)
		PowerPointService::Instance().StopLive();
	else
		PowerPointService::Instance().StartLive(source, current);
}

void OBSPowerPointPresenter::CleanUp()
{
	/* the button is a deliberate request, so no grace period for recently exported folders */
	const PowerPointCleanup result = PowerPointService::RemoveUnusedSlides(0);

	if (result.skipped)
		status->setText(QTStr("PowerPoint.CleanUpSkipped"));
	else if (result.folders == 0)
		status->setText(QTStr("PowerPoint.CleanUpNothing"));
	else
		status->setText(QTStr("PowerPoint.CleanedUp")
					.arg(result.folders)
					.arg(double(result.bytes) / (1024.0 * 1024.0), 0, 'f', 1));
}

void OBSPowerPointPresenter::SetLive(bool running)
{
	live = running;
	liveClickIndex = 0;
	liveClickCount = 0;

	liveButton->setText(QTStr(running ? "PowerPoint.LiveStop" : "PowerPoint.LiveStart"));
	liveButton->setEnabled(true);
	UpdateControls();
}

/* A button or key press: during a live show it moves PowerPoint one animation step (or one slide
 * when the slide has no steps left); the picture here then follows what PowerPoint reports. */
void OBSPowerPointPresenter::Step(int delta)
{
	if (!live) {
		SelectSlide(current + delta, true);
		return;
	}

	if (delta > 0)
		PowerPointService::Instance().LiveNext();
	else
		PowerPointService::Instance().LivePrevious();
}

void OBSPowerPointPresenter::Jump(int index)
{
	if (live)
		PowerPointService::Instance().LiveGoto(std::clamp(index, 0, std::max(0, int(images.size()) - 1)));
	else
		SelectSlide(index, true);
}

void OBSPowerPointPresenter::UpdateControls()
{
	const bool hasSlides = !images.isEmpty();
	const bool atLastSlide = current + 1 >= images.size();

	/* in a live show the last slide may still have animation steps left to play */
	const bool canGoForward = live ? (!atLastSlide || liveClickIndex < liveClickCount) : !atLastSlide;

	firstButton->setEnabled(hasSlides && current > 0);
	previousButton->setEnabled(hasSlides && current > 0);
	nextButton->setEnabled(hasSlides && canGoForward);
	lastButton->setEnabled(hasSlides && !atLastSlide);
}

void OBSPowerPointPresenter::SelectSlide(int index, bool notifySource)
{
	if (images.isEmpty())
		return;

	current = std::clamp(index, 0, int(images.size()) - 1);

	currentFull = QPixmap(images[current]);
	nextFull = current + 1 < images.size() ? QPixmap(images[current + 1]) : QPixmap();
	RefreshPictures();

	notesView->setPlainText(notes.value(current));
	counter->setText(QString("%1 / %2").arg(current + 1).arg(images.size()));

	thumbnails->blockSignals(true);
	thumbnails->setCurrentRow(current);
	thumbnails->blockSignals(false);

	UpdateControls();

	if (notifySource && source) {
		calldata_t params;
		calldata_init(&params);
		calldata_set_int(&params, "index", current);
		proc_handler_call(obs_source_get_proc_handler(source), "goto_slide", &params);
		calldata_free(&params);
	}
}

void OBSPowerPointPresenter::RefreshPictures()
{
	if (currentFull.isNull())
		currentSlide->clear();
	else
		currentSlide->setPixmap(
			currentFull.scaled(currentSlide->size(), Qt::KeepAspectRatio, Qt::SmoothTransformation));

	if (nextFull.isNull()) {
		nextSlide->clear();
		if (!images.isEmpty())
			nextSlide->setText(QTStr("PowerPoint.EndOfSlides"));
	} else {
		nextSlide->setPixmap(nextFull.scaled(nextSlide->size(), Qt::KeepAspectRatio, Qt::SmoothTransformation));
	}
}

/* These run on whatever thread changed the source, so hand over to the UI thread. */
void OBSPowerPointPresenter::OnSlideChanged(void *data, calldata_t *params)
{
	OBSPowerPointPresenter *self = static_cast<OBSPowerPointPresenter *>(data);
	const int index = int(calldata_int(params, "index"));

	QMetaObject::invokeMethod(self, [self, index]() { self->SelectSlide(index, false); }, Qt::QueuedConnection);
}

void OBSPowerPointPresenter::OnSourceRemoved(void *data, calldata_t *)
{
	OBSPowerPointPresenter *self = static_cast<OBSPowerPointPresenter *>(data);
	QMetaObject::invokeMethod(self, [self]() { self->close(); }, Qt::QueuedConnection);
}

void OBSPowerPointPresenter::ResetClock()
{
	elapsed.start();
	UpdateClock();
}

void OBSPowerPointPresenter::UpdateClock()
{
	const qint64 seconds = elapsed.isValid() ? elapsed.elapsed() / 1000 : 0;
	clock->setText(QString("%1:%2:%3")
			       .arg(seconds / 3600, 2, 10, QChar('0'))
			       .arg(seconds / 60 % 60, 2, 10, QChar('0'))
			       .arg(seconds % 60, 2, 10, QChar('0')));
}

void OBSPowerPointPresenter::keyPressEvent(QKeyEvent *event)
{
	switch (event->key()) {
	case Qt::Key_Right:
	case Qt::Key_Down:
	case Qt::Key_PageDown:
	case Qt::Key_Space:
	case Qt::Key_Return:
		Step(1);
		break;
	case Qt::Key_Left:
	case Qt::Key_Up:
	case Qt::Key_PageUp:
	case Qt::Key_Backspace:
		Step(-1);
		break;
	case Qt::Key_Home:
		Jump(0);
		break;
	case Qt::Key_End:
		Jump(int(images.size()) - 1);
		break;
	default:
		QDialog::keyPressEvent(event);
	}
}

void OBSPowerPointPresenter::resizeEvent(QResizeEvent *event)
{
	QDialog::resizeEvent(event);
	RefreshPictures();
}
