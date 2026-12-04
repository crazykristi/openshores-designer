//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
// shipgen designer - texture compression picker with a preview (#26).
//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|

#ifndef SHIPGEN_TEXCOMPRESSDIALOG_H
#define SHIPGEN_TEXCOMPRESSDIALOG_H

#include <QImage>
#include <QString>

class QWidget;

// Shows the image as it is and as it would be stored, side by side and
// enlarged, with what each takes against the game's size limit; the user
// picks a compression. Returns false when cancelled; otherwise 'key' is the
// choice (texcompress.h). 'allowDefault': the list starts with "As the
// plan" (key comes back empty), for one colour; 'planKey' is what that is.
// 'allowAuto' offers "auto", for the plan's own setting.
bool PickTextureCompression(QWidget* parent, const QImage& image, const QString& title, QString& key,
		bool allowDefault, const QString& planKey, bool allowAuto);

#endif
