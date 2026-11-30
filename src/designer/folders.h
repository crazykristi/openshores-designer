//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
// shipgen designer - where the file dialogs start.
//
// Each kind of file remembers the folder it was last opened from or saved
// to. The plan library and the blueprint library (File > Library folders)
// are where a dialog starts when nothing is remembered yet; a new plan is
// first saved in the plan library. The blueprint library is optional:
// without it blueprints share the plan library.
//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|

#ifndef SHIPGEN_FOLDERS_H
#define SHIPGEN_FOLDERS_H

#include <QString>

class QWidget;

enum FolderKind
{
	Folder_Plan,
	Folder_Blueprint,
	Folder_Image,
	Folder_Model
};

// The folder a dialog for this kind starts in: the last one used, else the
// library for it, else the home folder.
QString StartFolder(FolderKind kind);

// The library folder for plans or blueprints (blueprints fall back to the
// plan library), or empty when none is set or it no longer exists.
QString LibraryFolder(FolderKind kind);

// Keeps the folder of this file as the last one used for its kind.
void RememberFolder(FolderKind kind, const QString& fileName);

// The dialog that sets the two library folders.
void EditLibraryFolders(QWidget* parent);

#endif
