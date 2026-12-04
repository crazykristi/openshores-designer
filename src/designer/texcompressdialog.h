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
// picks a compression and the largest side. Returns false when cancelled;
// otherwise 'key' is the compression (texcompress.h) and 'side' the side in
// pixels. 'image' is the image at its own size. 'allowDefault': both lists
// start with "As the plan" (key comes back empty, side 0), for one colour;
// 'planKey' and 'planSide' are what that is. 'allowAuto' offers "auto",
// for the plan's own setting.
bool PickTextureCompression(QWidget* parent, const QImage& image, const QString& title, QString& key, int& side,
		bool allowDefault, const QString& planKey, int planSide, bool allowAuto);

#endif
