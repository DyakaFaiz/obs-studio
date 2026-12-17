#pragma once

#include <obs.hpp>

#include <QObject>
#include <QString>
#include <QStringList>

class PowerPointExporter;
class PowerPointLive;

struct PowerPointCleanup {
	int folders = 0;
	qint64 bytes = 0;
	/* set when nothing was deleted because it could not be done safely */
	bool skipped = false;
};

/* Registers the "PowerPoint" source type. Call once after the modules are loaded, before any
 * scene collection is loaded. */
void RegisterPowerPointSource();

/* Exports the presentation of a "PowerPoint" source and stores the slide pictures and speaker notes
 * in that source's settings. Everything here runs on the UI thread. */
class PowerPointService : public QObject {
	Q_OBJECT

private:
	PowerPointExporter *exporter;
	OBSWeakSource job;
	QString jobFile;

	PowerPointLive *live;
	OBSWeakSource liveSource;
	bool liveActive = false;

	PowerPointService();

	static QString CacheDirectoryFor(const QString &pptxPath);

private slots:
	void ExportFinished(const QStringList &images, const QStringList &notes);
	void ExportFailed(const QString &message);

	void LiveStarted(const QString &captureWindow, int total);
	void LiveMoved(int index, int total, int clickIndex, int clickCount);
	void LiveStopped(const QString &error);

public:
	static PowerPointService &Instance();

	bool IsBusy() const;
	void Reload(obs_source_t *source);

	/* Live mode runs PowerPoint's own slide show, so animations and videos play, and the source
	 * shows a capture of its window. Only one live show can run at a time. */
	void StartLive(obs_source_t *source, int startSlide);
	void StopLive();
	bool IsLive() const { return liveActive; }

	/* safe to call from any thread */
	void LiveNext();
	void LivePrevious();
	void LiveGoto(int index);

	/* one entry per slide, in slide order */
	static QStringList Slides(obs_source_t *source);
	static QStringList Notes(obs_source_t *source);

	/* Deletes the exported slide folders that no PowerPoint source refers to, in the open scene
	 * collection or in any saved one. Folders changed within the last graceSeconds are kept. */
	static PowerPointCleanup RemoveUnusedSlides(int graceSeconds);

signals:
	void Started(obs_source_t *source);
	void Progress(int done, int total);
	void Finished(obs_source_t *source);
	void Failed(const QString &message);

	void LiveStarting(obs_source_t *source);
	void LiveRunning(obs_source_t *source, int total);
	void LivePositionChanged(obs_source_t *source, int index, int total, int clickIndex, int clickCount);
	void LiveEnded(obs_source_t *source, const QString &error);
};
