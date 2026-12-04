//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
// shipgen - texture compression (see texcompress.h).
//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|

#include "texcompress.h"

#include <QBuffer>
#include <QDataStream>
#include <QHash>
#include <QVector>

#include <algorithm>
#include <cmath>

namespace
{

int PaletteSize(const QString& base)
{
	if(base == "256")
		return 256;
	if(base == "64")
		return 64;
	if(base == "16")
		return 16;
	if(base == "2")
		return 2;
	if(base == "grey")
		return 256;
	return 0;
}

// One colour of the histogram, with how many pixels have it.
struct Entry
{
	int		c[4];		// r, g, b, a
	int		count;
};

// A box of the median cut: entries [begin, end) of the histogram.
struct Box
{
	int		begin, end;
	int		lo[4], hi[4];
	qint64	pixels;

	void Measure(const QVector<Entry>& e)
	{
		for(int k = 0; k < 4; ++k)
		{
			lo[k] = 255;
			hi[k] = 0;
		}
		pixels = 0;
		for(int i = begin; i < end; ++i)
		{
			for(int k = 0; k < 4; ++k)
			{
				lo[k] = qMin(lo[k], e[i].c[k]);
				hi[k] = qMax(hi[k], e[i].c[k]);
			}
			pixels += e[i].count;
		}
	}
	// The widest channel; alpha counts double, so edges keep their shape.
	int Widest(int* range) const
	{
		int best = 0, width = -1;
		for(int k = 0; k < 4; ++k)
		{
			const int w = (hi[k] - lo[k]) * (k == 3 ? 2 : 1);
			if(w > width)
			{
				width = w;
				best = k;
			}
		}
		*range = width;
		return best;
	}
};

// Median cut: at most n colours for the histogram.
QVector<QRgb> MedianCut(QVector<Entry> entries, int n)
{
	QVector<Box> boxes;
	Box first;
	first.begin = 0;
	first.end = entries.size();
	first.Measure(entries);
	boxes << first;
	while(boxes.size() < n)
	{
		// Split the box with the most pixels times width (so big, varied
		// areas get the colours, not a few stray pixels).
		int pick = -1;
		double score = 0.0;
		for(int i = 0; i < boxes.size(); ++i)
		{
			int range;
			boxes[i].Widest(&range);
			if(boxes[i].end - boxes[i].begin < 2 || range <= 0)
				continue;
			const double s = double(range) * std::sqrt(double(boxes[i].pixels));
			if(s > score)
			{
				score = s;
				pick = i;
			}
		}
		if(pick < 0)
			break;
		Box& b = boxes[pick];
		int range;
		const int k = b.Widest(&range);
		std::sort(entries.begin() + b.begin, entries.begin() + b.end,
				[k](const Entry& x, const Entry& y) { return x.c[k] < y.c[k]; });
		// The split where half the pixels are on each side.
		qint64 half = b.pixels / 2, sum = 0;
		int mid = b.begin;
		while(mid < b.end - 1 && sum + entries[mid].count <= half)
			sum += entries[mid++].count;
		if(mid == b.begin)
			++mid;
		Box other;
		other.begin = mid;
		other.end = b.end;
		b.end = mid;
		b.Measure(entries);
		other.Measure(entries);
		boxes << other;
	}
	QVector<QRgb> palette;
	for(const Box& b : boxes)
	{
		double s[4] = { 0, 0, 0, 0 };
		qint64 total = 0;
		for(int i = b.begin; i < b.end; ++i)
		{
			for(int k = 0; k < 4; ++k)
				s[k] += double(entries[i].c[k]) * entries[i].count;
			total += entries[i].count;
		}
		if(!total)
			continue;
		palette << qRgba(qRound(s[0] / total), qRound(s[1] / total), qRound(s[2] / total), qRound(s[3] / total));
	}
	return palette;
}

// The nearest palette colour; alpha weighs more, and colour counts less on
// nearly see-through pixels.
int Nearest(const QVector<QRgb>& palette, int r, int g, int b, int a)
{
	int best = 0;
	qint64 bestD = -1;
	for(int i = 0; i < palette.size(); ++i)
	{
		const QRgb p = palette[i];
		const int dr = qRed(p) - r, dg = qGreen(p) - g, db = qBlue(p) - b, da = qAlpha(p) - a;
		const int w = qMax(a, qAlpha(p)) + 1;
		const qint64 d = qint64(2 * dr * dr + 4 * dg * dg + db * db) * w / 256 + qint64(da) * da * 8;
		if(bestD < 0 || d < bestD)
		{
			bestD = d;
			best = i;
		}
	}
	return best;
}

// The image's pixels as indices into the palette, dithered or not.
QVector<int> MapPixels(const QImage& src, const QVector<QRgb>& palette, bool dither)
{
	const int w = src.width(), h = src.height();
	QVector<int> out(w * h);
	QHash<QRgb, int> cache;
	if(!dither)
	{
		for(int y = 0; y < h; ++y)
		{
			const QRgb* line = reinterpret_cast<const QRgb*>(src.constScanLine(y));
			for(int x = 0; x < w; ++x)
			{
				const QRgb c = line[x];
				auto it = cache.constFind(c);
				int i;
				if(it != cache.constEnd())
					i = it.value();
				else
				{
					i = Nearest(palette, qRed(c), qGreen(c), qBlue(c), qAlpha(c));
					cache.insert(c, i);
				}
				out[y * w + x] = i;
			}
		}
		return out;
	}
	// Floyd-Steinberg on the colour; alpha is not dithered (edges would
	// fray), it picks the nearest.
	QVector<float> err0(3 * (w + 2), 0.f), err1(3 * (w + 2), 0.f);
	for(int y = 0; y < h; ++y)
	{
		const QRgb* line = reinterpret_cast<const QRgb*>(src.constScanLine(y));
		std::fill(err1.begin(), err1.end(), 0.f);
		// Serpentine, so the error does not drift one way.
		const bool back = y & 1;
		for(int step = 0; step < w; ++step)
		{
			const int x = back ? w - 1 - step : step;
			const QRgb c = line[x];
			const int a = qAlpha(c);
			float v[3] = { qRed(c) + err0[3 * (x + 1)], qGreen(c) + err0[3 * (x + 1) + 1],
					qBlue(c) + err0[3 * (x + 1) + 2] };
			int q[3];
			for(int k = 0; k < 3; ++k)
				q[k] = qBound(0, int(std::lround(v[k])), 255);
			const QRgb key = qRgba(q[0], q[1], q[2], a);
			auto it = cache.constFind(key);
			int i;
			if(it != cache.constEnd())
				i = it.value();
			else
			{
				i = Nearest(palette, q[0], q[1], q[2], a);
				cache.insert(key, i);
			}
			out[y * w + x] = i;
			if(a < 8)
				continue;			// Nothing seen, nothing to carry.
			const QRgb p = palette[i];
			const float e[3] = { v[0] - qRed(p), v[1] - qGreen(p), v[2] - qBlue(p) };
			const int ahead = back ? -1 : 1;
			for(int k = 0; k < 3; ++k)
			{
				const float ek = qBound(-64.f, e[k], 64.f);	// Keeps hard edges from smearing.
				err0[3 * (x + 1 + ahead) + k] += ek * 7.f / 16.f;
				err1[3 * (x + 1 - ahead) + k] += ek * 3.f / 16.f;
				err1[3 * (x + 1) + k] += ek * 5.f / 16.f;
				err1[3 * (x + 1 + ahead) + k] += ek * 1.f / 16.f;
			}
		}
		std::swap(err0, err1);
	}
	return out;
}

QImage ToGrey(const QImage& src)
{
	QImage g = src;
	for(int y = 0; y < g.height(); ++y)
	{
		QRgb* line = reinterpret_cast<QRgb*>(g.scanLine(y));
		for(int x = 0; x < g.width(); ++x)
		{
			const int l = qGray(line[x]);
			line[x] = qRgba(l, l, l, qAlpha(line[x]));
		}
	}
	return g;
}

} // namespace

QList<int> TextureSideChoices()
{
	return QList<int>() << 256 << 512 << 1024 << 2048;
}

int TextureSideLimit(int requested)
{
	if(requested <= 0)
		return kGameDesignerImageSide;
	return qBound(kGameDesignerImageSide, requested, kMostImageSide);
}

QImage FitTextureSide(const QImage& image, int side)
{
	side = TextureSideLimit(side);
	if(image.isNull() || (image.width() <= side && image.height() <= side))
		return image;
	return image.scaled(side, side, Qt::KeepAspectRatio, Qt::SmoothTransformation);
}

QStringList TexCompressionKeys()
{
	return QStringList() << "full" << "256" << "64" << "16" << "grey" << "2";
}

QString TexCompressionBase(const QString& key)
{
	return key.endsWith("-flat") ? key.left(key.size() - 5) : key;
}

bool TexCompressionDithers(const QString& key)
{
	return !key.endsWith("-flat");
}

bool TexCompressionHasPalette(const QString& key)
{
	const QString base = TexCompressionBase(key);
	return base == "256" || base == "64" || base == "16" || base == "2";
}

bool IsTexCompressionKey(const QString& key, bool allowAuto)
{
	if(allowAuto && key == "auto")
		return true;
	const QString base = TexCompressionBase(key);
	if(!TexCompressionKeys().contains(base))
		return false;
	return base == key || TexCompressionHasPalette(base);
}

QString TexCompressionLabel(const QString& key)
{
	const QString base = TexCompressionBase(key);
	QString label;
	if(key == "auto")
		return "Automatic (256 colours near the size limit)";
	if(base == "full")
		label = "Full colour (32-bit)";
	else if(base == "256")
		label = "256 colours (8-bit)";
	else if(base == "64")
		label = "64 colours (8-bit)";
	else if(base == "16")
		label = "16 colours (8-bit)";
	else if(base == "grey")
		label = "Greyscale (8-bit)";
	else if(base == "2")
		label = "2 colours (1-bit)";
	else
		label = key;
	if(TexCompressionHasPalette(base) && !TexCompressionDithers(key))
		label += ", not dithered";
	return label;
}

QString TexCompressionHelp(const QString& key)
{
	const QString base = TexCompressionBase(key);
	if(key == "auto")
		return "Full colour, unless the blueprint comes near the game's size limit: then 256 colours, which take a "
				"quarter of the room. The build notes say when that happened.";
	if(base == "full")
		return "The image as it is: 4 bytes a pixel against the game's blueprint size limit (256 KB for 256 x 256).";
	if(base == "256")
		return "A palette of the image's own 256 colours: 1 byte a pixel, a quarter of full colour. Transparency is "
				"kept. Most textures look the same.";
	if(base == "64" || base == "16")
		return QString("A palette of %1 colours. In the game it takes the same room as 256 colours (1 byte a pixel); "
				"the blueprint file is smaller, and the look is flatter.").arg(base);
	if(base == "grey")
		return "Shades of grey: 1 byte a pixel. The hull's paint colour can tint it in the game (the colour's Tint).";
	if(base == "2")
		return "Two colours: 1 bit a pixel, a thirty-second of full colour. For patterns, lines and stencils. "
				"Transparency is kept.";
	return QString();
}

QImage CompressTexture(const QImage& image, const QString& key)
{
	const QString base = TexCompressionBase(key);
	if(image.isNull() || base == "full" || base == "auto" || !IsTexCompressionKey(key))
		return image;
	const int n = PaletteSize(base);
	const bool dither = TexCompressionDithers(key);

	// Already there: keep it as it is.
	if(base == "2" && image.format() == QImage::Format_Mono)
		return image;
	if(base == "grey" && image.format() == QImage::Format_Grayscale8)
		return image;
	if(base != "2" && base != "grey" && image.format() == QImage::Format_Indexed8 && image.colorCount() <= n)
		return image;

	QImage src = image.convertToFormat(QImage::Format_ARGB32);
	if(base == "grey")
	{
		src = ToGrey(src);
		if(!src.hasAlphaChannel() || [&]() {
				for(int y = 0; y < src.height(); ++y)
				{
					const QRgb* line = reinterpret_cast<const QRgb*>(src.constScanLine(y));
					for(int x = 0; x < src.width(); ++x)
						if(qAlpha(line[x]) != 255)
							return false;
				}
				return true; }())
			return src.convertToFormat(QImage::Format_Grayscale8);
	}

	// The histogram.
	QHash<QRgb, int> counts;
	for(int y = 0; y < src.height(); ++y)
	{
		const QRgb* line = reinterpret_cast<const QRgb*>(src.constScanLine(y));
		for(int x = 0; x < src.width(); ++x)
			++counts[line[x]];
	}
	QVector<Entry> entries;
	entries.reserve(counts.size());
	for(auto it = counts.constBegin(); it != counts.constEnd(); ++it)
	{
		const QRgb c = it.key();
		entries << Entry{ { qRed(c), qGreen(c), qBlue(c), qAlpha(c) }, it.value() };
	}
	const bool exact = entries.size() <= n;
	QVector<QRgb> palette;
	if(exact)
		for(const Entry& e : entries)
			palette << qRgba(e.c[0], e.c[1], e.c[2], e.c[3]);
	else
		palette = MedianCut(entries, n);
	if(palette.isEmpty())
		return image;
	const QVector<int> idx = MapPixels(src, palette, dither && !exact);

	const int w = src.width(), h = src.height();
	QImage out(w, h, base == "2" ? QImage::Format_Mono : QImage::Format_Indexed8);
	while(base == "2" && palette.size() < 2)
		palette << palette.first();
	out.setColorTable(palette);
	if(base == "2")
	{
		for(int y = 0; y < h; ++y)
			for(int x = 0; x < w; ++x)
				out.setPixel(x, y, uint(idx[y * w + x]));
	}
	else
	{
		for(int y = 0; y < h; ++y)
		{
			uchar* line = out.scanLine(y);
			for(int x = 0; x < w; ++x)
				line[x] = uchar(idx[y * w + x]);
		}
	}
	return out;
}

int TextureBitsPerPixel(const QImage& image)
{
	if(image.isNull())
		return 0;
	return image.depth();
}

QString DescribeTexture(const QImage& image)
{
	if(image.isNull())
		return "no image";
	QString kind;
	switch(image.format())
	{
	case QImage::Format_Mono:
	case QImage::Format_MonoLSB:
		kind = "2 colours";
		break;
	case QImage::Format_Indexed8:
		kind = QString("palette of %1 colours").arg(image.colorCount());
		break;
	case QImage::Format_Grayscale8:
		kind = "greyscale";
		break;
	default:
		kind = image.hasAlphaChannel() ? "full colour with transparency" : "full colour";
		break;
	}
	const double kb = double(image.sizeInBytes()) / 1024.0;
	return QString("%1 x %2, %3, %4 bit%5 a pixel, %6 KB counted against the size limit")
			.arg(image.width()).arg(image.height()).arg(kind).arg(image.depth()).arg(image.depth() == 1 ? "" : "s")
			.arg(kb < 10 ? QString::number(kb, 'f', 1) : QString::number(qRound(kb)));
}

qint64 TextureStreamBytes(const QImage& image)
{
	if(image.isNull())
		return 0;
	QByteArray ba;
	QDataStream out(&ba, QIODevice::WriteOnly);
	out.setVersion(QDataStream::Qt_4_1);
	out << image;
	return ba.size();
}
