#pragma once

#include <obs.hpp>

#include <QDialog>
#include <QRectF>
#include <QString>

#include <vector>

class OBSBasic;
class LayoutPreview;
class QComboBox;
class QGridLayout;
class QLabel;
class QListWidget;
class QPushButton;
class QWidget;

/* Rects are normalized to the canvas (0..1) so templates work at any resolution. */
struct LayoutTemplate {
	QString name;
	std::vector<QRectF> rects;
	bool custom = false;
};

class OBSLayoutTemplates : public QDialog {
	Q_OBJECT

private:
	OBSBasic *main;

	std::vector<LayoutTemplate> templates;

	/* visible, unlocked sources of the current scene, in Sources list order */
	std::vector<OBSSceneItem> items;
	std::vector<QComboBox *> slotCombos;

	QListWidget *list;
	LayoutPreview *preview;
	QWidget *slotContainer;
	QGridLayout *slotLayout;
	QLabel *status;
	QPushButton *applyButton;
	QPushButton *autoFillButton;
	QPushButton *deleteButton;

	static std::vector<LayoutTemplate> BuiltinTemplates();
	static QString CustomTemplatesPath();

	void LoadTemplates();
	void SaveCustomTemplates() const;
	void RefreshList(int select);

	void RebuildSlotRows();
	void SlotChanged(size_t slot);
	void UpdatePreview();

private slots:
	void SelectionChanged();
	void AutoFill();
	void Apply();
	void SaveCurrent();
	void DeleteSelected();

public:
	OBSLayoutTemplates(OBSBasic *main);
};
