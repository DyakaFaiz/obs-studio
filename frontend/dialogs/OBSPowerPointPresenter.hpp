#pragma once

#include <obs.hpp>

#include <QDialog>
#include <QElapsedTimer>
#include <QPixmap>
#include <QStringList>

class QKeyEvent;
class QLabel;
class QListWidget;
class QPlainTextEdit;
class QProgressBar;
class QPushButton;
class QResizeEvent;
class QTimer;

/* Opens (or brings forward) the presenter window for a "PowerPoint" source. */
void OpenPowerPointPresenter(obs_source_t *source);

/* Presenter side of a "PowerPoint" source: the current and next slide, the speaker notes and a
 * timer, with the slides driven from the keyboard. Meant to be dragged to the operator's screen
 * while the audience only sees the source in the scene. */
class OBSPowerPointPresenter : public QDialog {
	Q_OBJECT

private:
	OBSSource source;
	OBSSignal slideChangedSignal;
	OBSSignal removedSignal;

	QStringList images;
	QStringList notes;
	int current = 0;

	/* live mode: PowerPoint's own slide show runs, so Next plays animation steps */
	bool live = false;
	int liveClickIndex = 0;
	int liveClickCount = 0;

	/* full-size pictures are cached so resizing only has to rescale them */
	QPixmap currentFull;
	QPixmap nextFull;

	QElapsedTimer elapsed;
	QTimer *clockTimer;

	QLabel *sourceName;
	QPushButton *reloadButton;
	QPushButton *liveButton;
	QPushButton *cleanButton;
	QProgressBar *progress;
	QLabel *status;
	QListWidget *thumbnails;
	QLabel *currentSlide;
	QLabel *nextSlide;
	QPlainTextEdit *notesView;
	QLabel *counter;
	QLabel *clock;
	QPushButton *firstButton;
	QPushButton *previousButton;
	QPushButton *nextButton;
	QPushButton *lastButton;

	void UpdateControls();
	void RefreshPictures();
	void LoadFromSource();
	void SelectSlide(int index, bool notifySource);

	/* what the buttons and keys do: in live mode they drive PowerPoint, otherwise the slide pictures */
	void Step(int delta);
	void Jump(int index);
	void SetLive(bool running);

	static void OnSlideChanged(void *data, calldata_t *params);
	static void OnSourceRemoved(void *data, calldata_t *params);

protected:
	void keyPressEvent(QKeyEvent *event) override;
	void resizeEvent(QResizeEvent *event) override;

private slots:
	void Reload();
	void ToggleLive();
	void CleanUp();
	void ResetClock();
	void UpdateClock();

public:
	OBSPowerPointPresenter(QWidget *parent);

	void SetSource(obs_source_t *newSource);
	obs_source_t *Source() const { return source; }
};
