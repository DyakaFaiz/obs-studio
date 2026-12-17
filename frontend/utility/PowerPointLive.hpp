#pragma once

#include <QObject>
#include <QString>

#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>

/* Runs a real PowerPoint slide show, so animations, transitions and videos play, and drives it
 * from OBS. The show runs in its own window (no Presenter View) that OBS captures. All PowerPoint
 * objects live on one worker thread; the commands below can be called from any thread. */
class PowerPointLive : public QObject {
	Q_OBJECT

private:
	enum class Command { Next, Previous, Goto, Stop };

	struct Request {
		Command command;
		int argument = 0;
	};

	std::thread worker;
	std::atomic<bool> running = false;
	std::mutex mutex;
	std::condition_variable wake;
	std::deque<Request> requests;

	void Post(Request request);
	void Run(QString pptxPath, int startSlide);

public:
	explicit PowerPointLive(QObject *parent = nullptr);
	~PowerPointLive();

	bool IsRunning() const { return running; }

	/* startSlide is zero-based */
	void Start(const QString &pptxPath, int startSlide);
	void Stop() { Post({Command::Stop}); }
	/* Next advances one animation step, or one slide when the slide has no steps left */
	void Next() { Post({Command::Next}); }
	void Previous() { Post({Command::Previous}); }
	void GotoSlide(int index) { Post({Command::Goto, index}); }

signals:
	/* captureWindow is in the "title:class:exe" form that the window capture source expects */
	void Started(const QString &captureWindow, int total);
	/* index is zero-based; clickIndex counts the animation steps already played on this slide */
	void Position(int index, int total, int clickIndex, int clickCount);
	/* empty error when the show ended normally, for example Esc in the PowerPoint window */
	void Stopped(const QString &error);
};
