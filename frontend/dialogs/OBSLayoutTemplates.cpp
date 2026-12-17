#include "OBSLayoutTemplates.hpp"

#include <OBSApp.hpp>
#include <widgets/OBSBasic.hpp>

#include <qt-wrappers.hpp>

#include <QComboBox>
#include <QFile>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>

#include "moc_OBSLayoutTemplates.cpp"

static constexpr int emptySlot = -1;

/* Draws the canvas with the live picture of each assigned source inside its rect, and the slot
 * number and source name on top. The sources are rendered to a small texture, read back, and
 * painted as a QImage so Qt can draw the labels over it. */
class LayoutPreview : public QWidget {
	static constexpr uint32_t textureWidth = 640;
	static constexpr int refreshMs = 100;

	std::vector<QRectF> rects;
	std::vector<OBSSource> sources;
	std::vector<QString> labels;

	double aspect = 16.0 / 9.0;
	uint32_t textureHeight = 360;

	gs_texrender_t *texrender = nullptr;
	gs_stagesurf_t *stage = nullptr;
	QImage image;

	void Render()
	{
		if (!isVisible())
			return;

		obs_enter_graphics();

		if (!texrender)
			texrender = gs_texrender_create(GS_BGRA, GS_ZS_NONE);
		if (!stage)
			stage = gs_stagesurface_create(textureWidth, textureHeight, GS_BGRA);

		gs_texrender_reset(texrender);
		if (gs_texrender_begin(texrender, textureWidth, textureHeight)) {
			vec4 background;
			vec4_set(&background, 0.08f, 0.08f, 0.08f, 1.0f);
			gs_clear(GS_CLEAR_COLOR, &background, 0.0f, 0);
			gs_ortho(0.0f, float(textureWidth), 0.0f, float(textureHeight), -100.0f, 100.0f);

			/* slot 1 is the topmost layer, so draw it last */
			for (size_t i = rects.size(); i-- > 0;) {
				if (!sources[i])
					continue;

				const uint32_t sw = obs_source_get_width(sources[i]);
				const uint32_t sh = obs_source_get_height(sources[i]);
				if (!sw || !sh)
					continue;

				const float x = float(rects[i].x() * textureWidth);
				const float y = float(rects[i].y() * textureHeight);
				const float w = float(rects[i].width() * textureWidth);
				const float h = float(rects[i].height() * textureHeight);

				/* same fit as the real layout: scale inside the rect, centered */
				const float scale = std::min(w / float(sw), h / float(sh));
				const float offsetX = x + (w - float(sw) * scale) / 2.0f;
				const float offsetY = y + (h - float(sh) * scale) / 2.0f;

				gs_matrix_push();
				gs_matrix_translate3f(offsetX, offsetY, 0.0f);
				gs_matrix_scale3f(scale, scale, 1.0f);
				obs_source_video_render(sources[i]);
				gs_matrix_pop();
			}

			gs_texrender_end(texrender);

			gs_stage_texture(stage, gs_texrender_get_texture(texrender));

			uint8_t *data = nullptr;
			uint32_t linesize = 0;
			if (gs_stagesurface_map(stage, &data, &linesize)) {
				image = QImage(data, int(textureWidth), int(textureHeight), int(linesize),
					       QImage::Format_RGB32)
						.copy();
				gs_stagesurface_unmap(stage);
			}
		}

		obs_leave_graphics();
		update();
	}

protected:
	void paintEvent(QPaintEvent *) override
	{
		QPainter p(this);
		p.setRenderHint(QPainter::Antialiasing);
		p.setRenderHint(QPainter::SmoothPixmapTransform);

		/* fit the canvas inside the widget */
		QRectF canvas(rect().adjusted(4, 4, -4, -4));
		if (canvas.width() / canvas.height() > aspect) {
			const qreal w = canvas.height() * aspect;
			canvas = QRectF(canvas.center().x() - w / 2, canvas.top(), w, canvas.height());
		} else {
			const qreal h = canvas.width() / aspect;
			canvas = QRectF(canvas.left(), canvas.center().y() - h / 2, canvas.width(), h);
		}

		p.fillRect(canvas, palette().color(QPalette::Base));
		if (!image.isNull())
			p.drawImage(canvas, image);
		p.setPen(palette().color(QPalette::Mid));
		p.setBrush(Qt::NoBrush);
		p.drawRect(canvas);

		const QColor accent = palette().color(QPalette::Highlight);
		for (size_t i = 0; i < rects.size(); i++) {
			const QRectF &s = rects[i];
			QRectF r(canvas.left() + s.x() * canvas.width(), canvas.top() + s.y() * canvas.height(),
				 s.width() * canvas.width(), s.height() * canvas.height());
			r.adjust(1, 1, -1, -1);

			/* the frame stays visible, the fill only hints at empty slots */
			QColor fill = accent;
			fill.setAlpha(labels[i].isEmpty() ? 40 : 0);
			p.setBrush(fill);
			p.setPen(accent);
			p.drawRect(r);

			/* number and name in a small tag in the corner so the picture stays visible */
			const QString text = QString::number(i + 1) + (labels[i].isEmpty() ? "" : "  " + labels[i]);
			const QFontMetrics fm(font());
			QRectF tag(r.left(), r.top(), std::min(r.width(), qreal(fm.horizontalAdvance(text) + 10)),
				   std::min(r.height(), qreal(fm.height() + 4)));
			QColor tagFill = accent;
			tagFill.setAlpha(200);
			p.fillRect(tag, tagFill);
			p.setPen(palette().color(QPalette::HighlightedText));
			p.drawText(tag, Qt::AlignCenter, fm.elidedText(text, Qt::ElideRight, int(tag.width()) - 6));
		}
	}

public:
	LayoutPreview(QWidget *parent) : QWidget(parent)
	{
		setMinimumSize(320, 180);

		obs_video_info ovi;
		if (obs_get_video_info(&ovi) && ovi.base_width && ovi.base_height) {
			aspect = double(ovi.base_width) / double(ovi.base_height);
			textureHeight = std::max<uint32_t>(1, uint32_t(textureWidth / aspect));
		}

		QTimer *timer = new QTimer(this);
		connect(timer, &QTimer::timeout, this, &LayoutPreview::Render);
		timer->start(refreshMs);
	}

	~LayoutPreview()
	{
		obs_enter_graphics();
		gs_texrender_destroy(texrender);
		gs_stagesurface_destroy(stage);
		obs_leave_graphics();
	}

	void SetSlots(const std::vector<QRectF> &newRects, const std::vector<OBSSource> &newSources,
		      const std::vector<QString> &newLabels)
	{
		rects = newRects;
		sources = newSources;
		labels = newLabels;
		sources.resize(rects.size());
		labels.resize(rects.size());
		Render();
	}
};

OBSLayoutTemplates::OBSLayoutTemplates(OBSBasic *main) : QDialog(main), main(main)
{
	setWindowTitle(QTStr("LayoutTemplates.Title"));
	setAttribute(Qt::WA_DeleteOnClose);

	items = main->GetLayoutSceneItems(false);

	list = new QListWidget(this);
	list->setMinimumWidth(200);
	preview = new LayoutPreview(this);

	/* one row per slot, rebuilt whenever the template changes */
	slotContainer = new QWidget;
	slotLayout = new QGridLayout(slotContainer);
	slotLayout->setColumnStretch(1, 1);

	QScrollArea *slotScroll = new QScrollArea(this);
	slotScroll->setWidget(slotContainer);
	slotScroll->setWidgetResizable(true);
	slotScroll->setFrameShape(QFrame::NoFrame);
	slotScroll->setMinimumHeight(110);
	slotScroll->setMaximumHeight(170);

	QLabel *hint = new QLabel(QTStr("LayoutTemplates.Hint"), this);
	hint->setWordWrap(true);

	status = new QLabel(this);
	status->setWordWrap(true);

	autoFillButton = new QPushButton(QTStr("LayoutTemplates.AutoFill"), this);
	applyButton = new QPushButton(QTStr("LayoutTemplates.Apply"), this);
	applyButton->setDefault(true);
	QPushButton *saveButton = new QPushButton(QTStr("LayoutTemplates.SaveCurrent"), this);
	deleteButton = new QPushButton(QTStr("LayoutTemplates.Delete"), this);
	QPushButton *closeButton = new QPushButton(QTStr("Close"), this);

	QHBoxLayout *assignHeader = new QHBoxLayout;
	assignHeader->addWidget(new QLabel(QTStr("LayoutTemplates.Assign"), this));
	assignHeader->addStretch();
	assignHeader->addWidget(autoFillButton);

	QVBoxLayout *right = new QVBoxLayout;
	right->addWidget(preview, 1);
	right->addLayout(assignHeader);
	right->addWidget(slotScroll);
	right->addWidget(hint);
	right->addWidget(status);

	QHBoxLayout *content = new QHBoxLayout;
	content->addWidget(list);
	content->addLayout(right, 1);

	QHBoxLayout *buttons = new QHBoxLayout;
	buttons->addWidget(saveButton);
	buttons->addWidget(deleteButton);
	buttons->addStretch();
	buttons->addWidget(applyButton);
	buttons->addWidget(closeButton);

	QVBoxLayout *layout = new QVBoxLayout(this);
	layout->addLayout(content, 1);
	layout->addLayout(buttons);

	connect(list, &QListWidget::currentRowChanged, this, &OBSLayoutTemplates::SelectionChanged);
	connect(autoFillButton, &QPushButton::clicked, this, &OBSLayoutTemplates::AutoFill);
	connect(applyButton, &QPushButton::clicked, this, &OBSLayoutTemplates::Apply);
	connect(saveButton, &QPushButton::clicked, this, &OBSLayoutTemplates::SaveCurrent);
	connect(deleteButton, &QPushButton::clicked, this, &OBSLayoutTemplates::DeleteSelected);
	connect(closeButton, &QPushButton::clicked, this, &QDialog::close);

	LoadTemplates();
	RefreshList(0);
	resize(720, 560);
}

std::vector<LayoutTemplate> OBSLayoutTemplates::BuiltinTemplates()
{
	/* Slot 1 is the topmost layer when sources are auto-filled in Sources list
	 * order, so a rect that overlaps another one (picture-in-picture) comes first. */
	std::vector<LayoutTemplate> result;

	auto add = [&](const char *key, std::vector<QRectF> rects) {
		LayoutTemplate t;
		t.name = QTStr(key);
		t.rects = std::move(rects);
		result.push_back(std::move(t));
	};

	add("LayoutTemplates.FullScreen", {{0.0, 0.0, 1.0, 1.0}});
	add("LayoutTemplates.SideBySide",{{0.0, 0.0, 0.5, 1.0}, {0.5, 0.0, 0.5, 1.0}});
	add("LayoutTemplates.Stacked", {{0.0, 0.0, 1.0, 0.5}, {0.0, 0.5, 1.0, 0.5}});
	add("LayoutTemplates.PictureInPicture", {{0.70, 0.68, 0.27, 0.28}, {0.0, 0.0, 1.0, 1.0}});
	add("LayoutTemplates.MainSidebar", {{0.0, 0.0, 0.75, 1.0}, {0.75, 0.0, 0.25, 0.5}, {0.75, 0.5, 0.25, 0.5}});
	add("LayoutTemplates.ThreeColumns",
	    {{0.0, 0.0, 1.0 / 3, 1.0}, {1.0 / 3, 0.0, 1.0 / 3, 1.0}, {2.0 / 3, 0.0, 1.0 / 3, 1.0}});
	add("LayoutTemplates.MainBottomStrip",
	    {{0.0, 0.0, 1.0, 0.75},
	     {0.0, 0.75, 1.0 / 3, 0.25},
	     {1.0 / 3, 0.75, 1.0 / 3, 0.25},
	     {2.0 / 3, 0.75, 1.0 / 3, 0.25}});
	add("LayoutTemplates.Grid2x2", {{0.0, 0.0, 0.5, 0.5}, {0.5, 0.0, 0.5, 0.5}, {0.0, 0.5, 0.5, 0.5}, {0.5, 0.5, 0.5, 0.5}});

	std::vector<QRectF> grid3;
	for (int row = 0; row < 3; row++)
		for (int col = 0; col < 3; col++)
			grid3.push_back(QRectF(col / 3.0, row / 3.0, 1.0 / 3, 1.0 / 3));
	add("LayoutTemplates.Grid3x3", std::move(grid3));

	return result;
}

QString OBSLayoutTemplates::CustomTemplatesPath()
{
	BPtr<char> path = GetAppConfigPathPtr("obs-studio/layout_templates.json");
	return QString::fromUtf8(path.Get());
}

void OBSLayoutTemplates::LoadTemplates()
{
	templates = BuiltinTemplates();

	QFile file(CustomTemplatesPath());
	if (!file.open(QIODevice::ReadOnly))
		return;

	const QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
	const QJsonArray array = doc.object().value("templates").toArray();

	for (const QJsonValue &value : array) {
		const QJsonObject obj = value.toObject();

		LayoutTemplate t;
		t.name = obj.value("name").toString();
		t.custom = true;

		for (const QJsonValue &rect : obj.value("rects").toArray()) {
			const QJsonArray r = rect.toArray();
			if (r.size() != 4)
				continue;
			t.rects.push_back(QRectF(r[0].toDouble(), r[1].toDouble(), r[2].toDouble(), r[3].toDouble()));
		}

		if (!t.name.isEmpty() && !t.rects.empty())
			templates.push_back(std::move(t));
	}
}

void OBSLayoutTemplates::SaveCustomTemplates() const
{
	QJsonArray array;

	for (const LayoutTemplate &t : templates) {
		if (!t.custom)
			continue;

		QJsonArray rects;
		for (const QRectF &r : t.rects)
			rects.append(QJsonArray{r.x(), r.y(), r.width(), r.height()});

		QJsonObject obj;
		obj["name"] = t.name;
		obj["rects"] = rects;
		array.append(obj);
	}

	QFile file(CustomTemplatesPath());
	if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
		blog(LOG_WARNING, "Could not write layout templates to '%s'", QT_TO_UTF8(file.fileName()));
		return;
	}

	QJsonObject root;
	root["templates"] = array;
	file.write(QJsonDocument(root).toJson());
}

void OBSLayoutTemplates::RefreshList(int select)
{
	list->blockSignals(true);
	list->clear();

	for (const LayoutTemplate &t : templates) {
		QString label = t.name + QString(" (%1)").arg(t.rects.size());
		if (t.custom)
			label += " ★";

		new QListWidgetItem(label, list);
	}

	list->blockSignals(false);
	list->setCurrentRow(std::clamp(select, 0, (int)templates.size() - 1));
	SelectionChanged();
}

void OBSLayoutTemplates::RebuildSlotRows()
{
	slotCombos.clear();
	while (QLayoutItem *child = slotLayout->takeAt(0)) {
		delete child->widget();
		delete child;
	}

	const int row = list->currentRow();
	if (row < 0 || row >= (int)templates.size())
		return;

	for (size_t i = 0; i < templates[row].rects.size(); i++) {
		QComboBox *combo = new QComboBox(slotContainer);
		combo->addItem(QTStr("LayoutTemplates.Empty"), emptySlot);
		for (size_t j = 0; j < items.size(); j++) {
			const char *name = obs_source_get_name(obs_sceneitem_get_source(items[j]));
			combo->addItem(QT_UTF8(name), (int)j);
		}

		connect(combo, &QComboBox::currentIndexChanged, this, [this, i]() { SlotChanged(i); });

		slotLayout->addWidget(new QLabel(QTStr("LayoutTemplates.SlotLabel").arg(i + 1), slotContainer), (int)i,
				      0);
		slotLayout->addWidget(combo, (int)i, 1);
		slotCombos.push_back(combo);
	}
}

/* A source can only fill one slot: picking it here empties any other slot that had it. */
void OBSLayoutTemplates::SlotChanged(size_t slot)
{
	const int chosen = slotCombos[slot]->currentData().toInt();

	if (chosen != emptySlot) {
		for (size_t i = 0; i < slotCombos.size(); i++) {
			if (i == slot || slotCombos[i]->currentData().toInt() != chosen)
				continue;

			QSignalBlocker blocker(slotCombos[i]);
			slotCombos[i]->setCurrentIndex(0);
		}
	}

	UpdatePreview();
}

void OBSLayoutTemplates::UpdatePreview()
{
	const int row = list->currentRow();
	if (row < 0 || row >= (int)templates.size()) {
		preview->SetSlots({}, {}, {});
		return;
	}

	std::vector<OBSSource> sources;
	std::vector<QString> labels;
	for (QComboBox *combo : slotCombos) {
		const int item = combo->currentData().toInt();
		if (item == emptySlot) {
			sources.push_back(OBSSource());
			labels.push_back(QString());
		} else {
			sources.push_back(OBSSource(obs_sceneitem_get_source(items[item])));
			labels.push_back(combo->currentText());
		}
	}

	preview->SetSlots(templates[row].rects, sources, labels);
}

/* Selected sources first; with no selection, every source in Sources list order. */
void OBSLayoutTemplates::AutoFill()
{
	std::vector<int> pool;
	for (size_t i = 0; i < items.size(); i++) {
		if (obs_sceneitem_selected(items[i]))
			pool.push_back((int)i);
	}

	if (pool.empty()) {
		for (size_t i = 0; i < items.size(); i++)
			pool.push_back((int)i);
	}

	for (size_t i = 0; i < slotCombos.size(); i++) {
		QSignalBlocker blocker(slotCombos[i]);
		/* index 0 is "(Empty)", so source n sits at index n + 1 */
		slotCombos[i]->setCurrentIndex(i < pool.size() ? pool[i] + 1 : 0);
	}

	UpdatePreview();
}

void OBSLayoutTemplates::SelectionChanged()
{
	const int row = list->currentRow();
	const bool valid = row >= 0 && row < (int)templates.size();

	applyButton->setEnabled(valid);
	autoFillButton->setEnabled(valid);
	deleteButton->setEnabled(valid && templates[row].custom);

	RebuildSlotRows();
	AutoFill();
}

void OBSLayoutTemplates::Apply()
{
	const int row = list->currentRow();
	if (row < 0 || row >= (int)templates.size())
		return;

	std::vector<OBSSceneItem> assigned;
	for (QComboBox *combo : slotCombos) {
		const int item = combo->currentData().toInt();
		assigned.push_back(item == emptySlot ? OBSSceneItem() : items[item]);
	}

	const LayoutTemplate &t = templates[row];
	const OBSBasic::LayoutApplyResult result = main->ApplyLayoutRects(t.rects, assigned, t.name);

	if (result.applied == 0) {
		status->setText(QTStr("LayoutTemplates.NothingToApply"));
		return;
	}

	QString text = QTStr("LayoutTemplates.Applied").arg(result.applied).arg(t.name);
	if (result.leftover > 0)
		text += " " + QTStr("LayoutTemplates.Leftover").arg(result.leftover);
	status->setText(text);
}

void OBSLayoutTemplates::SaveCurrent()
{
	const std::vector<QRectF> rects = main->GetCurrentLayoutRects();
	if (rects.empty()) {
		QMessageBox::information(this, windowTitle(), QTStr("LayoutTemplates.NoSources"));
		return;
	}

	bool ok = false;
	const QString name = QInputDialog::getText(this, windowTitle(), QTStr("LayoutTemplates.NamePrompt"),
						   QLineEdit::Normal, QString(), &ok)
				     .trimmed();
	if (!ok || name.isEmpty())
		return;

	for (LayoutTemplate &t : templates) {
		if (t.name != name)
			continue;

		if (!t.custom) {
			QMessageBox::warning(this, windowTitle(), QTStr("LayoutTemplates.NameTaken"));
			return;
		}

		/* saving over a custom template with the same name replaces it */
		t.rects = rects;
		SaveCustomTemplates();
		RefreshList(int(&t - templates.data()));
		return;
	}

	LayoutTemplate t;
	t.name = name;
	t.rects = rects;
	t.custom = true;
	templates.push_back(std::move(t));

	SaveCustomTemplates();
	RefreshList((int)templates.size() - 1);
}

void OBSLayoutTemplates::DeleteSelected()
{
	const int row = list->currentRow();
	if (row < 0 || row >= (int)templates.size() || !templates[row].custom)
		return;

	const QMessageBox::StandardButton answer = QMessageBox::question(
		this, windowTitle(), QTStr("LayoutTemplates.ConfirmDelete").arg(templates[row].name));
	if (answer != QMessageBox::Yes)
		return;

	templates.erase(templates.begin() + row);
	SaveCustomTemplates();
	RefreshList(row);
}
