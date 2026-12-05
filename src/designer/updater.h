//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
// The designer's updates: asks GitHub for the project's releases, says when
// one is newer than this copy, and downloads and installs it where that can
// be done by the program itself:
//   Linux AppImage: the new AppImage takes this one's place under the same
//                   name, this one kept beside it as <name>.<version>.bak
//                   (the latest only), and is started;
//   Windows zip:    a small PowerShell script waits for the designer to
//                   close, copies the folder into previous-version inside
//                   it, unpacks the new zip over the folder and starts it;
//   macOS:          the disk image is downloaded and opened (drag the app
//                   into Applications);
//   built from source: the release page is opened.
//
// Preview builds (GitHub pre-releases, tagged "preview-0.4.1" or
// "preview-0.4.1-2") are offered only with the previews setting on; it
// starts on in a preview copy, off otherwise. The tag is not "v...", so
// copies before 0.4.1, which know nothing of previews, read it as older
// than themselves and never offer it.
//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|

#ifndef SHIPGEN_UPDATER_H
#define SHIPGEN_UPDATER_H

#include <QObject>
#include <QString>
#include <functional>

class QNetworkAccessManager;
class QWidget;

// -1, 0 or 1 as version a is older than, the same as or newer than b
// ("0.3.7-beta-rc3": the numbers, then the label; alpha < beta < rc, and a
// version without a label is newer than any with one).
int CompareVersions(const QString& a, const QString& b);

class QJsonArray;

class Updater : public QObject
{
	Q_OBJECT
public:
	// 'saveFirst' is asked before the program closes to install; false stops it.
	Updater(QWidget* window, std::function<bool()> saveFirst);

	// 'quiet': at start; says nothing unless there is a newer version (and
	// not one the user said to skip), and at most once a day.
	void	Check(bool quiet);

	static bool	CheckAtStart();
	static void	SetCheckAtStart(bool on);
	// Preview builds offered too.
	static bool	Previews();
	static void	SetPreviews(bool on);

	// A tag as a version: "v0.4.0" -> "0.4.0", "preview-0.4.1" ->
	// "0.4.1-preview", "preview-0.4.1-2" -> "0.4.1-preview-2".
	static QString	TagVersion(const QString& tag);
	// A version with a label ("0.4.1-preview", "0.5.0-rc1") is a preview.
	static bool		IsPreview(const QString& version);

	struct Release
	{
		QString	version;		// The tag without its "v".
		QString	name;
		QString	notes;			// Markdown.
		QString	page;
		QString	assetName;
		QString	assetUrl;
		qint64	assetSize = 0;
		QString	sha256;			// From GitHub's digest of the asset, when it gives one.
	};

	// The newest release in GitHub's list newer than 'current' (drafts never,
	// previews only with 'previews'), its asset the one ending in 'suffix';
	// false when there is none.
	static bool	PickRelease(const QJsonArray& releases, const QString& current, bool previews, const QString& suffix,
			Release& pick);

	// Puts 'download' in the place of 'current' under current's name, current
	// kept as <current>.<oldVersion>.bak beside it (older such backups
	// removed). On failure everything is left as it was and 'error' says why.
	static bool	ReplaceKeepingName(const QString& current, const QString& download, const QString& oldVersion,
			QString& backup, QString& error);

private:
	void	Offer(const Release& release, bool quiet);
	void	DownloadAndInstall(const Release& release);
	bool	Install(const Release& release, const QString& file);
	bool	InstallInPlace(const QString& download, const QString& current);
	static QString	AssetSuffix();

	QWidget*				m_window;
	std::function<bool()>	m_saveFirst;
	QNetworkAccessManager*	m_net;
	bool					m_busy = false;
};

#endif
