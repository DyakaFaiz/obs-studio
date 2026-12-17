#pragma once

#include <QObject>
#include <QString>
#include <QStringList>

#include <atomic>
#include <thread>

/* Opens a .pptx through PowerPoint's COM automation (PowerPoint must be installed),
 * exports every slide to a PNG and reads the speaker notes. Runs on its own thread. */
class PowerPointExporter : public QObject {
	Q_OBJECT

private:
	std::thread worker;
	std::atomic<bool> running = false;

	void Run(QString pptxPath, QString outputDir, int exportWidth);

public:
	explicit PowerPointExporter(QObject *parent = nullptr);
	~PowerPointExporter();

	bool IsRunning() const { return running; }
	void Start(const QString &pptxPath, const QString &outputDir, int exportWidth);

signals:
	void Progress(int done, int total);
	/* image paths and notes have one entry per slide, in slide order */
	void Finished(const QStringList &images, const QStringList &notes);
	void Failed(const QString &message);
};
