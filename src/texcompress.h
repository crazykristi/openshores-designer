//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
// shipgen - texture compression: fewer bits a pixel for the design's own
// texture images, so they take less of the game's blueprint size limit.
//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
//
// The game counts a design texture as QImage::sizeInBytes() (AuDesignTex::
// MemoryUsage). The blueprint stream writes the image as PNG and reads back
// the same format for three of Qt's formats only (checked 4 Dec 2026):
//   Indexed8     1 byte a pixel, up to 256 colours, transparency kept
//   Grayscale8   1 byte a pixel, no transparency
//   Mono         1 bit a pixel, two colours, transparency kept
// 16-bit formats (RGB16, ARGB4444) come back as 32-bit, so they save
// nothing. The game uploads through QImage::pixel(), so all three draw.
//
// A compression is a key, as saved in plans:
//   "full"   32-bit colour (the image as it is)
//   "256", "64", "16"   that many colours at most (Indexed8)
//   "grey"   shades of grey (Grayscale8; Indexed8 when it has transparency)
//   "2"      two colours (Mono)
// Palette keys take "-flat" for no dithering ("256-flat"); dithered is the
// default, so gradients do not band. Plans also have "auto": full colour,
// unless the blueprint is near the size limit, then "256".

#ifndef SHIPGEN_TEXCOMPRESS_H
#define SHIPGEN_TEXCOMPRESS_H

#include <QImage>
#include <QList>
#include <QString>
#include <QStringList>

// The compressions one can pick, without the "-flat" forms and without
// "auto" (the plan's own default).
QStringList TexCompressionKeys();

// Whether a key is known: one of the above, with or without "-flat", or
// "auto" when allowAuto.
bool IsTexCompressionKey(const QString& key, bool allowAuto = false);

// The key without "-flat", and whether it was flat.
QString TexCompressionBase(const QString& key);
bool TexCompressionDithers(const QString& key);
// Whether the key makes a palette (so dithering means something).
bool TexCompressionHasPalette(const QString& key);

// A short name for menus: "256 colours (8-bit)".
QString TexCompressionLabel(const QString& key);
// What it does and what it saves, a sentence or two for tool tips.
QString TexCompressionHelp(const QString& key);

// Image sides. The game's own designer shrinks any image past 256 pixels a
// side when its palette is changed there (AuDesignTex::RepairPalette), but
// a blueprint loaded as it is keeps bigger ones: ShadowVolt's Rio Grande
// flies with 1024 x 1024 and 256 x 2048 palette images (checked against the
// OpenShores source, 4 Dec 2026). 2048 is the most offered here.
const int kGameDesignerImageSide = 256;
const int kMostImageSide = 2048;
// The sides one can pick: 256, 512, 1024, 2048.
QList<int> TextureSideChoices();
// A side as asked (0: the default, 256), kept to 256..2048.
int TextureSideLimit(int requested);
// The image made to fit within side x side (never larger than it was).
QImage FitTextureSide(const QImage& image, int side);

// The image in that compression. "full" and "auto" give it back as it is.
// An image that is already small enough (fewer colours than asked for, or
// already in the format) keeps its colours exactly.
QImage CompressTexture(const QImage& image, const QString& key);

// Bits a pixel as the game counts the image (32, 8 or 1).
int TextureBitsPerPixel(const QImage& image);

// "Indexed, 214 colours, 8 bits a pixel, 64 KB counted".
QString DescribeTexture(const QImage& image);

// The bytes the image takes in the blueprint file (its PNG in the stream).
qint64 TextureStreamBytes(const QImage& image);

#endif
