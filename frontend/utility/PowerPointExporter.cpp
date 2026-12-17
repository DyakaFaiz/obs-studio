#include "PowerPointExporter.hpp"
#include "PowerPointCom.hpp"

#include <QDir>
#include <QFileInfo>


#include <algorithm>
#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <utility>

#include "moc_PowerPointExporter.cpp"

using namespace PowerPointCom;

namespace {

/* The notes are optional: a slide without a notes placeholder just has no notes. */
QString ReadNotes(IDispatch *slide)
{
	try {
		ComPtr<IDispatch> page = GetChild(slide, L"NotesPage");
		ComPtr<IDispatch> shapes = GetChild(page.Get(), L"Shapes");
		ComPtr<IDispatch> placeholders = GetChild(shapes.Get(), L"Placeholders");
		/* placeholder 1 is the slide image, 2 is the notes text */
		ComPtr<IDispatch> body = GetChild(placeholders.Get(), L"Item", 2);
		ComPtr<IDispatch> frame = GetChild(body.Get(), L"TextFrame");
		ComPtr<IDispatch> range = GetChild(frame.Get(), L"TextRange");
		return QString::fromStdWString(Invoke(range.Get(), L"Text").ToString()).replace('\r', '\n').trimmed();
	} catch (const ComError &) {
		return QString();
	}
}

} // namespace

PowerPointExporter::PowerPointExporter(QObject *parent) : QObject(parent) {}

PowerPointExporter::~PowerPointExporter()
{
	if (worker.joinable())
		worker.join();
}

void PowerPointExporter::Start(const QString &pptxPath, const QString &outputDir, int exportWidth)
{
	if (running)
		return;

	if (worker.joinable())
		worker.join();

	running = true;
	worker = std::thread([this, pptxPath, outputDir, exportWidth]() { Run(pptxPath, outputDir, exportWidth); });
}

void PowerPointExporter::Run(QString pptxPath, QString outputDir, int exportWidth)
{
	const HRESULT initResult = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
	const bool initialized = SUCCEEDED(initResult);

	QStringList images;
	QStringList notes;
	QString error;

	try {
		CLSID clsid;
		HRESULT hr = CLSIDFromProgID(L"PowerPoint.Application", &clsid);
		if (FAILED(hr))
			throw ComError("PowerPoint is not installed on this computer");

		QDir().mkpath(outputDir);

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

		/* read-only, untitled, without a window: nothing appears on screen */
		const std::wstring path = QDir::toNativeSeparators(pptxPath).toStdWString();
		ComPtr<IDispatch> presentation =
			GetChild(presentations.Get(), L"Open", path, msoTrue, msoTrue, msoFalse);
		const bool openedByUs = (int)Invoke(presentations.Get(), L"Count").ToNumber() > countBefore;

		try {
			ComPtr<IDispatch> setup = GetChild(presentation.Get(), L"PageSetup");
			const double slideWidth = Invoke(setup.Get(), L"SlideWidth").ToNumber();
			const double slideHeight = Invoke(setup.Get(), L"SlideHeight").ToNumber();
			if (slideWidth <= 0.0 || slideHeight <= 0.0)
				throw ComError("The presentation has no slide size");

			const int exportHeight = std::max(1, (int)std::lround(exportWidth * slideHeight / slideWidth));

			ComPtr<IDispatch> slides = GetChild(presentation.Get(), L"Slides");
			const int total = (int)Invoke(slides.Get(), L"Count").ToNumber();
			if (total <= 0)
				throw ComError("The presentation has no slides");

			for (int i = 1; i <= total; i++) {
				ComPtr<IDispatch> slide = GetChild(slides.Get(), L"Item", i);

				const QString file = QDir(outputDir).filePath(QString("slide_%1.png").arg(i, 3, 10, QChar('0')));
				const std::wstring nativeFile = QDir::toNativeSeparators(file).toStdWString();
				Invoke(slide.Get(), L"Export", nativeFile, std::wstring(L"PNG"), exportWidth, exportHeight);

				images << file;
				notes << ReadNotes(slide.Get());
				emit Progress(i, total);
			}
		} catch (...) {
			if (openedByUs) {
				try {
					Invoke(presentation.Get(), L"Close");
				} catch (const ComError &) {
				}
			}
			throw;
		}

		if (openedByUs)
			Invoke(presentation.Get(), L"Close");

		/* leave PowerPoint alone if the user already had it open */
		if (!wasRunning && (int)Invoke(presentations.Get(), L"Count").ToNumber() == 0)
			Invoke(app.Get(), L"Quit");
	} catch (const ComError &e) {
		error = QString::fromStdString(e.what());
	} catch (const std::exception &e) {
		error = QString::fromStdString(e.what());
	}

	if (initialized)
		CoUninitialize();

	running = false;

	if (error.isEmpty())
		emit Finished(images, notes);
	else
		emit Failed(error);
}
