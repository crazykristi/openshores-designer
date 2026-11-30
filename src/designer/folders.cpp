//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
// shipgen designer - where the file dialogs start.
//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|

#include "folders.h"

#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSettings>

static QString LastKey(FolderKind kind)
{
	switch(kind)
	{
	case Folder_Plan: return "folders/lastPlan";
	case Folder_Blueprint: return "folders/lastBlueprint";
	case Folder_Image: return "folders/lastImage";
	case Folder_Model: return "folders/lastModel";
	}
	return "folders/lastPlan";
}

static QString Existing(const QString& folder)
{
	return !folder.isEmpty() && QFileInfo(folder).isDir() ? folder : QString();
}

QString LibraryFolder(FolderKind kind)
{
	QSettings settings;
	const QString plans = Existing(settings.value("folders/planLibrary").toString());
	if(kind == Folder_Blueprint)
	{
		const QString blueprints = Existing(settings.value("folders/blueprintLibrary").toString());
		return blueprints.isEmpty() ? plans : blueprints;
	}
	return kind == Folder_Plan ? plans : QString();
}

QString StartFolder(FolderKind kind)
{
	QString folder = Existing(QSettings().value(LastKey(kind)).toString());
	if(folder.isEmpty())
		folder = LibraryFolder(kind);
	if(folder.isEmpty() && (kind == Folder_Image || kind == Folder_Model))
		folder = Existing(QSettings().value(LastKey(Folder_Plan)).toString());
	return folder.isEmpty() ? QDir::homePath() : folder;
}

void RememberFolder(FolderKind kind, const QString& fileName)
{
	if(fileName.isEmpty())
		return;
	const QString folder = QFileInfo(fileName).absolutePath();
	if(QFileInfo(folder).isDir())
		QSettings().setValue(LastKey(kind), folder);
}

void EditLibraryFolders(QWidget* parent)
{
	QDialog dialog(parent);
	dialog.setWindowTitle("Library folders");
	QFormLayout* form = new QFormLayout(&dialog);
	QLabel* about = new QLabel("The file dialogs start in the folder you last used for that kind of file. Until "
			"then they start in these folders, and a new plan is first saved in the plan library. "
			"Leave the blueprint library empty to keep blueprints with the plans.");
	about->setWordWrap(true);
	form->addRow(about);
	QSettings settings;
	auto row = [&](const QString& label, const QString& key, const QString& placeholder) {
		QLineEdit* edit = new QLineEdit(settings.value(key).toString());
		edit->setPlaceholderText(placeholder);
		edit->setMinimumWidth(360);
		QPushButton* browse = new QPushButton("Choose...");
		QObject::connect(browse, &QPushButton::clicked, &dialog, [&dialog, edit, label]() {
			const QString folder = QFileDialog::getExistingDirectory(&dialog, label,
					edit->text().isEmpty() ? QDir::homePath() : edit->text());
			if(!folder.isEmpty())
				edit->setText(QDir::toNativeSeparators(folder));
		});
		QHBoxLayout* line = new QHBoxLayout;
		line->addWidget(edit, 1);
		line->addWidget(browse);
		form->addRow(label, line);
		return edit;
	};
	QLineEdit* plans = row("Plan library", "folders/planLibrary", "none: the home folder");
	QLineEdit* blueprints = row("Blueprint library (.SoH)", "folders/blueprintLibrary", "the plan library");
	QDialogButtonBox* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
	QPushButton* forget = buttons->addButton("Forget the last folders", QDialogButtonBox::ResetRole);
	forget->setToolTip("The dialogs start in the library folders again, until you open or save a file elsewhere.");
	QObject::connect(forget, &QPushButton::clicked, &dialog, [forget]() {
		QSettings settings;
		for(FolderKind kind : { Folder_Plan, Folder_Blueprint, Folder_Image, Folder_Model })
			settings.remove(LastKey(kind));
		forget->setEnabled(false);
	});
	QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
	QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
	form->addRow(buttons);
	if(dialog.exec() != QDialog::Accepted)
		return;
	settings.setValue("folders/planLibrary", QDir::fromNativeSeparators(plans->text().trimmed()));
	settings.setValue("folders/blueprintLibrary", QDir::fromNativeSeparators(blueprints->text().trimmed()));
}
