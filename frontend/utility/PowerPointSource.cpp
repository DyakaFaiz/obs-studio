#include "PowerPointSource.hpp"
#include "PowerPointExporter.hpp"
#include "PowerPointLive.hpp"

#include <OBSApp.hpp>
#include <dialogs/OBSPowerPointPresenter.hpp>

#include <qt-wrappers.hpp>

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSet>
#include <QTimer>

#include <algorithm>
#include <mutex>

#include "moc_PowerPointSource.cpp"

/* The PowerPoint source is a thin wrapper around a private slideshow source. The slides are
 * pictures exported by PowerPoint, so the wrapper only has to keep the slideshow in step with
 * the settings and expose the controls the presenter window needs. */

namespace {

constexpr const char *settingFile = "file";
constexpr const char *settingSlides = "slides";
constexpr const char *settingNotes = "notes";
constexpr const char *settingExportedFile = "exported_file";

struct PowerPointSourceData {
	obs_source_t *source = nullptr;
	/* the slides as pictures */
	obs_source_t *inner = nullptr;
	/* a capture of PowerPoint's own slide show window while a live show runs, otherwise null */
	obs_source_t *live = nullptr;
	std::mutex mutex;
	OBSSignal innerSlideChanged;
	int currentIndex = 0;
};

void GotoSlide(PowerPointSourceData *d, int index)
{
	calldata_t params;
	calldata_init(&params);
	calldata_set_int(&params, "index", index);
	proc_handler_call(obs_source_get_proc_handler(d->inner), "goto_slide", &params);
	calldata_free(&params);
}

/* What is shown right now: the live capture if there is one, otherwise the slide pictures. */
OBSSource Active(PowerPointSourceData *d)
{
	std::lock_guard<std::mutex> lock(d->mutex);
	return OBSSource(d->live ? d->live : d->inner);
}

bool IsLive(PowerPointSourceData *d)
{
	std::lock_guard<std::mutex> lock(d->mutex);
	return d->live != nullptr;
}

/* An empty window switches back to the slide pictures. */
void SetLive(PowerPointSourceData *d, const char *window)
{
	obs_source_t *created = nullptr;

	if (window && *window) {
		OBSDataAutoRelease settings = obs_data_create();
		obs_data_set_string(settings, "window", window);
		obs_data_set_int(settings, "priority", 0); /* match by window class */
		obs_data_set_int(settings, "method", 2);   /* Windows Graphics Capture */
		obs_data_set_bool(settings, "cursor", false);
		obs_data_set_bool(settings, "client_area", true);

		created = obs_source_create_private("window_capture", "powerpoint-live", settings);
		if (created)
			obs_source_add_active_child(d->source, created);
	}

	obs_source_t *previous = nullptr;
	{
		std::lock_guard<std::mutex> lock(d->mutex);
		previous = d->live;
		d->live = created;
	}

	if (previous) {
		obs_source_remove_active_child(d->source, previous);
		obs_source_release(previous);
	}
}

const char *GetName(void *)
{
	return Str("PowerPoint.SourceType");
}

/* Passes the slideshow's own signal on, so the presenter window only has to watch this source. */
void OnInnerSlideChanged(void *data, calldata_t *params)
{
	PowerPointSourceData *d = static_cast<PowerPointSourceData *>(data);
	d->currentIndex = int(calldata_int(params, "index"));

	signal_handler_signal(obs_source_get_signal_handler(d->source), "slide_changed", params);
}

void GotoProc(void *data, calldata_t *params)
{
	GotoSlide(static_cast<PowerPointSourceData *>(data), int(calldata_int(params, "index")));
}

void CurrentIndexProc(void *data, calldata_t *params)
{
	calldata_set_int(params, "current_index", static_cast<PowerPointSourceData *>(data)->currentIndex);
}

void SetLiveProc(void *data, calldata_t *params)
{
	SetLive(static_cast<PowerPointSourceData *>(data), calldata_string(params, "window"));
}

/* During a live show the hotkeys move PowerPoint itself, one animation step at a time. */
void NextHotkey(void *data, obs_hotkey_id, obs_hotkey_t *, bool pressed)
{
	PowerPointSourceData *d = static_cast<PowerPointSourceData *>(data);
	if (!pressed)
		return;

	if (IsLive(d))
		PowerPointService::Instance().LiveNext();
	else
		GotoSlide(d, d->currentIndex + 1);
}

void PreviousHotkey(void *data, obs_hotkey_id, obs_hotkey_t *, bool pressed)
{
	PowerPointSourceData *d = static_cast<PowerPointSourceData *>(data);
	if (!pressed)
		return;

	if (IsLive(d))
		PowerPointService::Instance().LivePrevious();
	else
		GotoSlide(d, d->currentIndex - 1);
}

void Update(void *data, obs_data_t *settings)
{
	PowerPointSourceData *d = static_cast<PowerPointSourceData *>(data);

	OBSDataArrayAutoRelease slides = obs_data_get_array(settings, settingSlides);
	if (!slides)
		slides = obs_data_array_create();

	/* manual slideshow that keeps its place when hidden and shown again */
	OBSDataAutoRelease inner = obs_data_create();
	obs_data_set_array(inner, "files", slides);
	obs_data_set_string(inner, "slide_mode", "mode_manual");
	obs_data_set_string(inner, "playback_behavior", "always_play");
	obs_data_set_string(inner, "transition", "cut");
	obs_data_set_bool(inner, "loop", false);
	obs_data_set_bool(inner, "hide", false);

	/* updating the slideshow starts it over at the first slide */
	const int restore = d->currentIndex;
	obs_source_update(d->inner, inner);
	if (restore > 0)
		GotoSlide(d, restore);

	/* a new file chosen in the properties is exported right away */
	const QString file = QString::fromUtf8(obs_data_get_string(settings, settingFile));
	const QString exported = QString::fromUtf8(obs_data_get_string(settings, settingExportedFile));
	if (!file.isEmpty() && file != exported && QFileInfo::exists(file)) {
		OBSWeakSource weak = OBSGetWeakRef(d->source);
		QMetaObject::invokeMethod(
			qApp,
			[weak]() {
				OBSSourceAutoRelease source = obs_weak_source_get_source(weak);
				if (source)
					PowerPointService::Instance().Reload(source);
			},
			Qt::QueuedConnection);
	}
}

void *Create(obs_data_t *settings, obs_source_t *source)
{
	PowerPointSourceData *d = new PowerPointSourceData;
	d->source = source;
	d->inner = obs_source_create_private("slideshow", "powerpoint-slides", nullptr);
	obs_source_add_active_child(source, d->inner);

	signal_handler_add(obs_source_get_signal_handler(source), "void slide_changed(int index, string path)");
	d->innerSlideChanged.Connect(obs_source_get_signal_handler(d->inner), "slide_changed", OnInnerSlideChanged, d);

	proc_handler_t *ph = obs_source_get_proc_handler(source);
	proc_handler_add(ph, "void goto_slide(int index)", GotoProc, d);
	proc_handler_add(ph, "void current_index(out int current_index)", CurrentIndexProc, d);
	proc_handler_add(ph, "void set_live(string window)", SetLiveProc, d);

	obs_hotkey_register_source(source, "PowerPoint.NextSlide", Str("PowerPoint.NextSlide"), NextHotkey, d);
	obs_hotkey_register_source(source, "PowerPoint.PreviousSlide", Str("PowerPoint.PreviousSlide"),
				   PreviousHotkey, d);

	Update(d, settings);
	return d;
}

void Destroy(void *data)
{
	PowerPointSourceData *d = static_cast<PowerPointSourceData *>(data);

	d->innerSlideChanged.Disconnect();
	SetLive(d, nullptr);
	obs_source_remove_active_child(d->source, d->inner);
	obs_source_release(d->inner);
	delete d;
}

void VideoRender(void *data, gs_effect_t *)
{
	OBSSource active = Active(static_cast<PowerPointSourceData *>(data));
	obs_source_video_render(active);
}

uint32_t Width(void *data)
{
	OBSSource active = Active(static_cast<PowerPointSourceData *>(data));
	return obs_source_get_width(active);
}

uint32_t Height(void *data)
{
	OBSSource active = Active(static_cast<PowerPointSourceData *>(data));
	return obs_source_get_height(active);
}

void EnumActiveSources(void *data, obs_source_enum_proc_t enumCallback, void *param)
{
	PowerPointSourceData *d = static_cast<PowerPointSourceData *>(data);

	enumCallback(d->source, d->inner, param);

	OBSSource live;
	{
		std::lock_guard<std::mutex> lock(d->mutex);
		if (d->live)
			live = d->live;
	}
	if (live)
		enumCallback(d->source, live, param);
}

bool ReloadClicked(obs_properties_t *, obs_property_t *, void *data)
{
	PowerPointSourceData *d = static_cast<PowerPointSourceData *>(data);
	if (d)
		PowerPointService::Instance().Reload(d->source);
	return false;
}

bool PresenterClicked(obs_properties_t *, obs_property_t *, void *data)
{
	PowerPointSourceData *d = static_cast<PowerPointSourceData *>(data);
	if (d)
		OpenPowerPointPresenter(d->source);
	return false;
}

bool LiveStartClicked(obs_properties_t *, obs_property_t *, void *data)
{
	PowerPointSourceData *d = static_cast<PowerPointSourceData *>(data);
	if (d)
		PowerPointService::Instance().StartLive(d->source, d->currentIndex);
	return false;
}

bool LiveStopClicked(obs_properties_t *, obs_property_t *, void *)
{
	PowerPointService::Instance().StopLive();
	return false;
}

obs_properties_t *GetProperties(void *data)
{
	obs_properties_t *props = obs_properties_create();

	obs_properties_add_path(props, settingFile, Str("PowerPoint.File"), OBS_PATH_FILE,
				"PowerPoint (*.pptx *.pptm *.ppt *.ppsx);;All Files (*.*)", nullptr);
	obs_properties_add_button2(props, "reload", Str("PowerPoint.ReloadSlides"), ReloadClicked, data);
	obs_properties_add_button2(props, "presenter", Str("PowerPoint.OpenPresenter"), PresenterClicked, data);
	obs_properties_add_button2(props, "live_start", Str("PowerPoint.LiveStart"), LiveStartClicked, data);
	obs_properties_add_button2(props, "live_stop", Str("PowerPoint.LiveStop"), LiveStopClicked, data);
	return props;
}

QStringList ArrayValues(obs_source_t *source, const char *name)
{
	QStringList values;

	OBSDataAutoRelease settings = obs_source_get_settings(source);
	OBSDataArrayAutoRelease array = obs_data_get_array(settings, name);
	for (size_t i = 0, count = obs_data_array_count(array); i < count; i++) {
		OBSDataAutoRelease item = obs_data_array_item(array, i);
		values << QString::fromUtf8(obs_data_get_string(item, "value"));
	}

	return values;
}

QString NormalizedPath(const QString &path)
{
	return QDir::cleanPath(QDir::fromNativeSeparators(path)).toLower();
}

/* The folder of every slide picture a PowerPoint source's settings point at. */
void CollectSlideFolders(obs_data_t *settings, QSet<QString> &folders)
{
	OBSDataArrayAutoRelease slides = obs_data_get_array(settings, settingSlides);
	for (size_t i = 0, count = obs_data_array_count(slides); i < count; i++) {
		OBSDataAutoRelease item = obs_data_array_item(slides, i);
		const QString path = QString::fromUtf8(obs_data_get_string(item, "value"));
		if (!path.isEmpty())
			folders.insert(NormalizedPath(QFileInfo(path).absolutePath()));
	}
}

bool CollectOpenSource(void *param, obs_source_t *source)
{
	if (strcmp(obs_source_get_id(source), "powerpoint_source") != 0)
		return true;

	OBSDataAutoRelease settings = obs_source_get_settings(source);
	CollectSlideFolders(settings, *static_cast<QSet<QString> *>(param));
	return true;
}

qint64 FolderSize(const QString &folder)
{
	qint64 bytes = 0;
	for (const QFileInfo &file : QDir(folder).entryInfoList(QDir::Files))
		bytes += file.size();
	return bytes;
}

void SetArray(obs_data_t *settings, const char *name, const QStringList &values)
{
	OBSDataArrayAutoRelease array = obs_data_array_create();
	for (const QString &value : values) {
		OBSDataAutoRelease item = obs_data_create();
		obs_data_set_string(item, "value", QT_TO_UTF8(value));
		obs_data_array_push_back(array, item);
	}

	obs_data_set_array(settings, name, array);
}

} // namespace

void RegisterPowerPointSource()
{
	obs_source_info info = {};
	info.id = "powerpoint_source";
	info.type = OBS_SOURCE_TYPE_INPUT;
	/* no OBS_SOURCE_COMPOSITE: that flag requires an audio_render, and slides have no audio */
	info.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_CUSTOM_DRAW;
	info.icon_type = OBS_ICON_TYPE_SLIDESHOW;
	info.get_name = GetName;
	info.create = Create;
	info.destroy = Destroy;
	info.update = Update;
	info.video_render = VideoRender;
	info.get_width = Width;
	info.get_height = Height;
	info.enum_active_sources = EnumActiveSources;
	info.get_properties = GetProperties;

	obs_register_source(&info);

	/* Once, a while after start-up when the scene collection is loaded: remove the slide folders
	 * that nothing uses any more. The grace period keeps anything that was just exported. */
	QTimer::singleShot(45 * 1000, qApp, []() {
		PowerPointService &service = PowerPointService::Instance();
		if (service.IsBusy())
			return;

		const PowerPointCleanup cleanup = PowerPointService::RemoveUnusedSlides(60 * 60);
		if (cleanup.folders > 0)
			blog(LOG_INFO, "PowerPoint: removed %d unused slide folder(s), freed %.1f MB", cleanup.folders,
			     double(cleanup.bytes) / (1024.0 * 1024.0));
	});
}

PowerPointService::PowerPointService() : QObject(nullptr)
{
	moveToThread(QCoreApplication::instance()->thread());

	exporter = new PowerPointExporter(this);
	connect(exporter, &PowerPointExporter::Progress, this, &PowerPointService::Progress);
	connect(exporter, &PowerPointExporter::Finished, this, &PowerPointService::ExportFinished);
	connect(exporter, &PowerPointExporter::Failed, this, &PowerPointService::ExportFailed);

	live = new PowerPointLive(this);
	connect(live, &PowerPointLive::Started, this, &PowerPointService::LiveStarted);
	connect(live, &PowerPointLive::Position, this, &PowerPointService::LiveMoved);
	connect(live, &PowerPointLive::Stopped, this, &PowerPointService::LiveStopped);
}

PowerPointService &PowerPointService::Instance()
{
	static PowerPointService *service = [] {
		PowerPointService *created = new PowerPointService;
		created->setParent(QCoreApplication::instance());
		return created;
	}();
	return *service;
}

bool PowerPointService::IsBusy() const
{
	return exporter->IsRunning();
}

QString PowerPointService::CacheDirectoryFor(const QString &pptxPath)
{
	BPtr<char> base = GetAppConfigPathPtr("obs-studio/powerpoint");
	const QByteArray hash =
		QCryptographicHash::hash(QFileInfo(pptxPath).absoluteFilePath().toUtf8(), QCryptographicHash::Md5)
			.toHex();
	return QDir(QString::fromUtf8(base.Get())).filePath(QString::fromLatin1(hash));
}

void PowerPointService::Reload(obs_source_t *source)
{
	if (!source || exporter->IsRunning())
		return;

	OBSDataAutoRelease settings = obs_source_get_settings(source);
	const QString file = QString::fromUtf8(obs_data_get_string(settings, settingFile));
	if (file.isEmpty() || !QFileInfo::exists(file)) {
		emit Failed(QTStr("PowerPoint.FileMissing"));
		return;
	}

	obs_video_info ovi;
	int width = 1920;
	if (obs_get_video_info(&ovi) && ovi.base_width)
		width = std::clamp(int(ovi.base_width), 1280, 1920);

	job = OBSGetWeakRef(source);
	jobFile = file;

	emit Started(source);
	exporter->Start(file, CacheDirectoryFor(file), width);
}

void PowerPointService::ExportFinished(const QStringList &images, const QStringList &notes)
{
	OBSSourceAutoRelease source = obs_weak_source_get_source(job);
	if (!source)
		return;

	OBSDataAutoRelease settings = obs_data_create();
	SetArray(settings, settingSlides, images);
	SetArray(settings, settingNotes, notes);
	obs_data_set_string(settings, settingExportedFile, QT_TO_UTF8(jobFile));

	obs_source_update(source, settings);

	/* a deck that got shorter leaves its old last slides behind; the source no longer lists them */
	if (!images.isEmpty()) {
		QDir folder = QFileInfo(images.first()).absoluteDir();
		const QString kept = NormalizedPath(QFileInfo(images.first()).absolutePath());

		for (const QFileInfo &file : folder.entryInfoList({"slide_*.png"}, QDir::Files)) {
			bool listed = false;
			for (const QString &image : images)
				listed = listed || NormalizedPath(image) == NormalizedPath(file.absoluteFilePath());

			if (!listed && NormalizedPath(file.absolutePath()) == kept)
				QFile::remove(file.absoluteFilePath());
		}
	}

	emit Finished(source);
}

PowerPointCleanup PowerPointService::RemoveUnusedSlides(int graceSeconds)
{
	PowerPointCleanup result;

	BPtr<char> cachePath = GetAppConfigPathPtr("obs-studio/powerpoint");
	const QDir cache(QString::fromUtf8(cachePath.Get()));
	if (!cache.exists())
		return result;

	QSet<QString> referenced;

	/* the sources that are open right now */
	obs_enum_sources(CollectOpenSource, &referenced);

	/* and every saved scene collection, since another collection may use slides this one does not.
	 * If any of them cannot be read the answer is unknown, so nothing is deleted. */
	BPtr<char> scenesPath = GetAppConfigPathPtr("obs-studio/basic/scenes");
	for (const QFileInfo &file : QDir(QString::fromUtf8(scenesPath.Get())).entryInfoList(QDir::Files)) {
		OBSDataAutoRelease collection = obs_data_create_from_json_file(QT_TO_UTF8(file.absoluteFilePath()));
		if (!collection) {
			blog(LOG_WARNING, "PowerPoint cleanup skipped: could not read '%s'",
			     QT_TO_UTF8(file.absoluteFilePath()));
			result.skipped = true;
			return result;
		}

		OBSDataArrayAutoRelease sources = obs_data_get_array(collection, "sources");
		for (size_t i = 0, count = obs_data_array_count(sources); i < count; i++) {
			OBSDataAutoRelease item = obs_data_array_item(sources, i);
			if (strcmp(obs_data_get_string(item, "id"), "powerpoint_source") != 0)
				continue;

			OBSDataAutoRelease settings = obs_data_get_obj(item, "settings");
			CollectSlideFolders(settings, referenced);
		}
	}

	const QDateTime newest = QDateTime::currentDateTime().addSecs(-graceSeconds);

	for (const QFileInfo &folder : cache.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot)) {
		if (referenced.contains(NormalizedPath(folder.absoluteFilePath())))
			continue;
		if (folder.lastModified() > newest)
			continue;

		const qint64 bytes = FolderSize(folder.absoluteFilePath());
		if (QDir(folder.absoluteFilePath()).removeRecursively()) {
			result.folders++;
			result.bytes += bytes;
		}
	}

	return result;
}

void PowerPointService::ExportFailed(const QString &message)
{
	emit Failed(QTStr("PowerPoint.Failed").arg(message));
}

void PowerPointService::StartLive(obs_source_t *source, int startSlide)
{
	if (!source || live->IsRunning())
		return;

	OBSDataAutoRelease settings = obs_source_get_settings(source);
	const QString file = QString::fromUtf8(obs_data_get_string(settings, settingFile));
	if (file.isEmpty() || !QFileInfo::exists(file)) {
		emit Failed(QTStr("PowerPoint.FileMissing"));
		return;
	}

	liveSource = OBSGetWeakRef(source);

	emit LiveStarting(source);
	live->Start(file, startSlide);
}

void PowerPointService::StopLive()
{
	live->Stop();
}

void PowerPointService::LiveNext()
{
	live->Next();
}

void PowerPointService::LivePrevious()
{
	live->Previous();
}

void PowerPointService::LiveGoto(int index)
{
	live->GotoSlide(index);
}

static void SetLiveWindow(obs_source_t *source, const QString &window)
{
	calldata_t params;
	calldata_init(&params);
	calldata_set_string(&params, "window", QT_TO_UTF8(window));
	proc_handler_call(obs_source_get_proc_handler(source), "set_live", &params);
	calldata_free(&params);
}

/* The slide show window exists now: point the source at it. */
void PowerPointService::LiveStarted(const QString &captureWindow, int total)
{
	OBSSourceAutoRelease source = obs_weak_source_get_source(liveSource);
	if (!source) {
		live->Stop();
		return;
	}

	SetLiveWindow(source, captureWindow);
	liveActive = true;
	emit LiveRunning(source, total);
}

void PowerPointService::LiveMoved(int index, int total, int clickIndex, int clickCount)
{
	OBSSourceAutoRelease source = obs_weak_source_get_source(liveSource);
	if (source)
		emit LivePositionChanged(source, index, total, clickIndex, clickCount);
}

/* The show ended, from OBS or from PowerPoint itself: back to the slide pictures. */
void PowerPointService::LiveStopped(const QString &error)
{
	liveActive = false;

	OBSSourceAutoRelease source = obs_weak_source_get_source(liveSource);
	if (source)
		SetLiveWindow(source, QString());

	emit LiveEnded(source, error.isEmpty() ? QString() : QTStr("PowerPoint.LiveFailed").arg(error));
}

QStringList PowerPointService::Slides(obs_source_t *source)
{
	return ArrayValues(source, settingSlides);
}

QStringList PowerPointService::Notes(obs_source_t *source)
{
	return ArrayValues(source, settingNotes);
}
