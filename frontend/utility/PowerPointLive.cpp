#include "PowerPointLive.hpp"
#include "PowerPointCom.hpp"

#include <QFileInfo>
#include <QDir>

#include <algorithm>
#include <chrono>
#include <functional>
#include <set>

#include "moc_PowerPointLive.cpp"

using namespace PowerPointCom;

namespace {

/* PpSlideShowType and PpSlideShowState values */
constexpr int ppShowTypeWindow = 2;
constexpr int ppSlideShowDone = 5;

/* A show in a window lives in PowerPoint's main frame window, which is hidden until the show starts;
 * a full screen show gets its own "screenClass" window. */
constexpr const wchar_t *slideShowClasses[] = {L"PPTFrameClass", L"screenClass"};
constexpr const char *slideShowExe = "POWERPNT.EXE";

constexpr auto pollInterval = std::chrono::milliseconds(250);

/* Runs a function when it goes out of scope, also while an exception unwinds. */
class Cleanup {
	std::function<void()> action;

public:
	explicit Cleanup(std::function<void()> action) : action(std::move(action)) {}
	~Cleanup()
	{
		try {
			action();
		} catch (...) {
		}
	}
};

std::set<HWND> VisibleSlideShowWindows()
{
	std::set<HWND> windows;

	EnumWindows(
		[](HWND window, LPARAM param) -> BOOL {
			wchar_t windowClass[64] = {};
			GetClassNameW(window, windowClass, 64);

			if (!IsWindowVisible(window))
				return TRUE;

			for (const wchar_t *candidate : slideShowClasses) {
				if (wcscmp(windowClass, candidate) == 0)
					reinterpret_cast<std::set<HWND> *>(param)->insert(window);
			}
			return TRUE;
		},
		reinterpret_cast<LPARAM>(&windows));

	return windows;
}

/* The "title:class:exe" string of the window capture source; ':' and '#' are escaped like OBS does. */
QString CaptureWindowString(HWND window)
{
	wchar_t title[256] = {};
	GetWindowTextW(window, title, 256);

	wchar_t windowClass[64] = {};
	GetClassNameW(window, windowClass, 64);

	QString escaped = QString::fromWCharArray(title);
	escaped.replace("#", "#22");
	escaped.replace(":", "#3A");

	return escaped + ":" + QString::fromWCharArray(windowClass) + ":" + slideShowExe;
}

/* The slide show window is a normal window with a frame. Resize it so the area inside the frame
 * has the shape of the slide; otherwise the capture would show black bars. */
void FitWindowToSlide(IDispatch *show, HWND window, double slideWidth, double slideHeight)
{
	Put(show, L"Left", 40.0);
	Put(show, L"Top", 40.0);
	Put(show, L"Width", slideWidth);
	Put(show, L"Height", slideHeight);
	Sleep(300);

	RECT outer = {};
	RECT inner = {};
	if (!GetWindowRect(window, &outer) || !GetClientRect(window, &inner))
		return;

	const double widthPoints = Invoke(show, L"Width").ToNumber();
	const double heightPoints = Invoke(show, L"Height").ToNumber();
	if (widthPoints <= 0.0 || heightPoints <= 0.0)
		return;

	const double outerWidth = double(outer.right - outer.left);
	const double outerHeight = double(outer.bottom - outer.top);
	const double scaleX = outerWidth / widthPoints;
	const double scaleY = outerHeight / heightPoints;
	const double frameWidth = outerWidth - double(inner.right);
	const double frameHeight = outerHeight - double(inner.bottom);

	Put(show, L"Width", (slideWidth * scaleX + frameWidth) / scaleX);
	Put(show, L"Height", (slideHeight * scaleY + frameHeight) / scaleY);
}

struct Snapshot {
	int position = 0;
	int state = 0;
	int clickIndex = 0;
	int clickCount = 0;

	bool operator==(const Snapshot &other) const
	{
		return position == other.position && clickIndex == other.clickIndex && clickCount == other.clickCount;
	}
};

Snapshot ReadView(IDispatch *view)
{
	Snapshot snapshot;
	snapshot.position = (int)Invoke(view, L"CurrentShowPosition").ToNumber();
	snapshot.state = (int)Invoke(view, L"State").ToNumber();

	/* the click counters are not available in every state */
	try {
		snapshot.clickIndex = (int)Invoke(view, L"GetClickIndex").ToNumber();
		snapshot.clickCount = (int)Invoke(view, L"GetClickCount").ToNumber();
	} catch (const ComError &) {
	}

	return snapshot;
}

} // namespace

PowerPointLive::PowerPointLive(QObject *parent) : QObject(parent) {}

PowerPointLive::~PowerPointLive()
{
	Post({Command::Stop});
	if (worker.joinable())
		worker.join();
}

void PowerPointLive::Post(Request request)
{
	{
		std::lock_guard<std::mutex> lock(mutex);
		requests.push_back(request);
	}
	wake.notify_one();
}

void PowerPointLive::Start(const QString &pptxPath, int startSlide)
{
	if (running)
		return;

	if (worker.joinable())
		worker.join();

	{
		std::lock_guard<std::mutex> lock(mutex);
		requests.clear();
	}

	running = true;
	worker = std::thread([this, pptxPath, startSlide]() { Run(pptxPath, startSlide); });
}

void PowerPointLive::Run(QString pptxPath, int startSlide)
{
	const HRESULT initResult = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
	const bool initialized = SUCCEEDED(initResult);

	QString error;

	try {
		CLSID clsid;
		HRESULT hr = CLSIDFromProgID(L"PowerPoint.Application", &clsid);
		if (FAILED(hr))
			throw ComError("PowerPoint is not installed on this computer");

		/* attach to a running PowerPoint if there is one, otherwise start our own */
		ComPtr<IUnknown> existing;
		const bool wasRunning = SUCCEEDED(GetActiveObject(clsid, nullptr, &existing));

		ComPtr<IDispatch> app;
		if (wasRunning) {
			hr = existing.As(&app);
		} else {
			hr = CoCreateInstance(clsid, nullptr, CLSCTX_LOCAL_SERVER, IID_PPV_ARGS(&app));
		}
		if (FAILED(hr) || !app)
			throw ComError("Could not start PowerPoint (" + HResultText(hr) + ")");

		ComPtr<IDispatch> presentations = GetChild(app.Get(), L"Presentations");
		const int countBefore = (int)Invoke(presentations.Get(), L"Count").ToNumber();

		/* read-only, untitled and without an editing window; only the slide show window appears */
		const std::wstring path = QDir::toNativeSeparators(pptxPath).toStdWString();
		ComPtr<IDispatch> presentation =
			GetChild(presentations.Get(), L"Open", path, msoTrue, msoTrue, msoFalse);
		const bool openedByUs = (int)Invoke(presentations.Get(), L"Count").ToNumber() > countBefore;

		ComPtr<IDispatch> show;

		/* runs in every case, so PowerPoint is left as it was found */
		Cleanup cleanup([&]() {
			if (show) {
				try {
					Invoke(GetChild(show.Get(), L"View").Get(), L"Exit");
				} catch (const ComError &) {
					/* the show was already closed */
				}
			}

			if (openedByUs) {
				try {
					Put(presentation.Get(), L"Saved", msoTrue);
					Invoke(presentation.Get(), L"Close");
				} catch (const ComError &) {
				}
			}

			if (!wasRunning && (int)Invoke(presentations.Get(), L"Count").ToNumber() == 0)
				Invoke(app.Get(), L"Quit");
		});

		ComPtr<IDispatch> setup = GetChild(presentation.Get(), L"PageSetup");
		const double slideWidth = Invoke(setup.Get(), L"SlideWidth").ToNumber();
		const double slideHeight = Invoke(setup.Get(), L"SlideHeight").ToNumber();
		ComPtr<IDispatch> slides = GetChild(presentation.Get(), L"Slides");
		const int total = (int)Invoke(slides.Get(), L"Count").ToNumber();
		if (total <= 0 || slideWidth <= 0.0 || slideHeight <= 0.0)
			throw ComError("The presentation has no slides");

		/* a window, not full screen, so OBS and the operator's screen stay usable; no Presenter View,
		 * because the presenter window in OBS replaces it */
		ComPtr<IDispatch> settings = GetChild(presentation.Get(), L"SlideShowSettings");
		Put(settings.Get(), L"ShowType", ppShowTypeWindow);
		Put(settings.Get(), L"ShowPresenterView", msoFalse);

		const std::set<HWND> before = VisibleSlideShowWindows();
		show = GetChild(settings.Get(), L"Run");

		/* the slide show window has no HWND property, so find the one that just became visible */
		HWND window = nullptr;
		for (int attempt = 0; attempt < 50 && !window; attempt++) {
			for (HWND candidate : VisibleSlideShowWindows()) {
				if (!before.count(candidate))
					window = candidate;
			}
			if (!window)
				Sleep(100);
		}
		if (!window)
			throw ComError("The slide show window did not appear");

		FitWindowToSlide(show.Get(), window, slideWidth, slideHeight);

		if (startSlide > 0)
			Invoke(GetChild(show.Get(), L"View").Get(), L"GotoSlide", std::clamp(startSlide + 1, 1, total));

		emit Started(CaptureWindowString(window), total);

		Snapshot last;
		last.position = -1;
		bool stopRequested = false;

		while (!stopRequested) {
			std::deque<Request> pending;
			{
				std::unique_lock<std::mutex> lock(mutex);
				wake.wait_for(lock, pollInterval, [this]() { return !requests.empty(); });
				pending.swap(requests);
			}

			try {
				ComPtr<IDispatch> view = GetChild(show.Get(), L"View");

				for (const Request &request : pending) {
					switch (request.command) {
					case Command::Next: {
						/* past the last step of the last slide PowerPoint shows a black
						 * "End of slide show" screen, which the audience must not see */
						const Snapshot now = ReadView(view.Get());
						if (now.position < total || now.clickIndex < now.clickCount)
							Invoke(view.Get(), L"Next");
						break;
					}
					case Command::Previous:
						Invoke(view.Get(), L"Previous");
						break;
					case Command::Goto:
						Invoke(view.Get(), L"GotoSlide", std::clamp(request.argument + 1, 1, total));
						break;
					case Command::Stop:
						stopRequested = true;
						break;
					}
				}

				if (stopRequested)
					break;

				Snapshot now = ReadView(view.Get());

				/* someone clicked through to the end screen inside the PowerPoint window */
				if (now.state == ppSlideShowDone) {
					Invoke(view.Get(), L"GotoSlide", total);
					now = ReadView(view.Get());
				}

				if (!(now == last)) {
					last = now;
					emit Position(now.position - 1, total, now.clickIndex, now.clickCount);
				}
			} catch (const ComError &) {
				/* the show window was closed in PowerPoint (Esc), which is a normal end */
				break;
			}
		}
	} catch (const ComError &e) {
		error = QString::fromStdString(e.what());
	} catch (const std::exception &e) {
		error = QString::fromStdString(e.what());
	}

	if (initialized)
		CoUninitialize();

	running = false;
	emit Stopped(error);
}
