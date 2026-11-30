/*
 * consolestyle.cpp
 */
#include "consolestyle.h"

#include <QPainter>
#include <QPainterPath>

const QList<ConsoleStyle>& ConsoleStyles()
{
	static QList<ConsoleStyle> styles;
	if(styles.isEmpty())
	{
		ConsoleStyle desks;
		desks.key = "desks";
		desks.label = "Integrated desks (experimental)";
		styles << desks;

		// Rounded and calm: a warm grey body, dark glass round the screen
		// with muted lit strips.
		ConsoleStyle curved;
		curved.key = "curved";
		curved.label = "Curved consoles (Federation-inspired, experimental)";
		curved.shape = CONSOLE_Curved;
		curved.ownColours = true;
		curved.body = QColor(150, 146, 138);
		curved.trim = QColor(78, 78, 84);
		curved.seat = QColor(70, 78, 98);
		curved.screenWidth = 3.0;
		curved.screenMargin = .22;
		curved.picture = 0;
		styles << curved;

		// Dark, deep and angular, small hard lights in rows.
		ConsoleStyle angular;
		angular.key = "angular";
		angular.label = "Angular dark consoles (Imperial-inspired, experimental)";
		angular.shape = CONSOLE_Angular;
		angular.ownColours = true;
		angular.body = QColor(72, 74, 78);
		angular.trim = QColor(40, 41, 44);
		angular.seat = QColor(52, 52, 56);
		angular.screenWidth = 3.0;
		angular.screenMargin = .2;
		angular.picture = 1;
		styles << angular;

		// Worn gunmetal, a thin panel on a post, little decoration.
		ConsoleStyle slab;
		slab.key = "slab";
		slab.label = "Utilitarian slab consoles (Expanse-inspired, experimental)";
		slab.shape = CONSOLE_Slab;
		slab.ownColours = true;
		slab.body = QColor(96, 100, 104);
		slab.trim = QColor(60, 62, 66);
		slab.seat = QColor(44, 46, 50);
		slab.screenWidth = 3.2;
		slab.screenMargin = .12;
		slab.picture = 2;
		styles << slab;

		// Long, sleek desks in rows, the screen standing at the back.
		ConsoleStyle upright;
		upright.key = "upright";
		upright.label = "Upright-screen desks (Free Planets-inspired, experimental)";
		upright.shape = CONSOLE_Upright;
		upright.ownColours = true;
		upright.body = QColor(58, 66, 84);
		upright.trim = QColor(170, 140, 80);
		upright.seat = QColor(40, 44, 56);
		upright.screenWidth = 3.2;
		upright.screenMargin = .14;
		upright.picture = 3;
		styles << upright;
	}
	return styles;
}

bool IsDeskBridgeStyle(const QString& key)
{
	return !key.isEmpty() && key != "hazeron";
}

const ConsoleStyle& FindConsoleStyle(const QString& key)
{
	for(const ConsoleStyle& s : ConsoleStyles())
		if(s.key == key)
			return s;
	return ConsoleStyles().first();
}

const char* ConsolePictureImageName()
{
	return "consoles-1.png";
}

// Each style has a block of 128 by 128 pixels: its panel above, its deck below.
static QRect PictureRect(int picture, ConsolePicture which)
{
	const int x = (picture % 2) * 128, y = (picture / 2) * 128 + (which == CONSOLEPIC_Deck ? 64 : 0);
	return QRect(x, y, 128, 64);
}

void ConsolePictureArea(int picture, ConsolePicture which, double& u0, double& v0, double& u1, double& v1)
{
	// Half a pixel in from each edge, so the neighbours never bleed in.
	const QRect r = PictureRect(qBound(0, picture, 3), which);
	u0 = (r.left() + .5) / 256.0;
	u1 = (r.right() + .5) / 256.0;
	v1 = 1.0 - (r.top() + .5) / 256.0;
	v0 = 1.0 - (r.bottom() + .5) / 256.0;
}

namespace {

// A small deterministic generator, so a picture is the same on every build.
struct Lcg
{
	quint32 s;
	explicit Lcg(quint32 seed) : s(seed * 2654435761u + 1) {}
	double Next()
	{
		s = s * 1664525u + 1013904223u;
		return double(s >> 8) / double(1 << 24);
	}
};

// The picture as the desk's face: the screen's place in the middle, the
// controls round it. 'side' is the share of the width left of the screen,
// 'end' the share of the height above and below it.
struct Face
{
	QRectF	all;
	QRectF	screen;
};

Face FaceFor(const QRect& r, double screenWidth, double side = -1, double end = .14)
{
	Face f;
	f.all = QRectF(r);
	if(side < 0)
		side = (4.0 - screenWidth) / 8.0;
	f.screen = QRectF(r.left() + r.width() * side, r.top() + r.height() * end, r.width() * (1 - 2 * side),
			r.height() * (1 - 2 * end));
	return f;
}

void DrawCurved(QPainter& p, const QRect& r, ConsolePicture which)
{
	// Dark glass over the body, the controls lit from under it: thin flat
	// strips in a few muted colours with plenty of black between them.
	const Face f = FaceFor(r, 3.0);
	p.fillRect(f.all, QColor(16, 17, 20));
	p.setPen(QPen(QColor(150, 146, 138), 1));
	p.drawRect(f.all.adjusted(.5, .5, -.5, -.5));
	p.setPen(QPen(QColor(48, 50, 56), 1));
	p.setBrush(QColor(6, 6, 8));
	p.drawRect(f.screen.adjusted(-2, -2, 2, 2));
	const QColor lit[] = { QColor(176, 128, 70), QColor(92, 112, 150), QColor(124, 104, 128), QColor(150, 140, 120) };
	Lcg rng(which == CONSOLEPIC_Deck ? 11 : 7);
	p.setPen(Qt::NoPen);
	// Rows of strips of mixed lengths; a row's colour mostly holds.
	auto strips = [&](const QRectF& area) {
		for(double y = area.top() + 3; y + 3 <= area.bottom() - 2; y += 6)
		{
			const QColor colour = lit[int(rng.Next() * 4) % 4];
			double x = area.left() + 2;
			while(x + 4 < area.right() - 2)
			{
				const double w = qMin(4 + rng.Next() * 14, area.right() - 2 - x);
				if(rng.Next() < .6)
				{
					p.setBrush(rng.Next() < .85 ? colour : lit[int(rng.Next() * 4) % 4]);
					p.drawRect(QRectF(x, y, w, 2.5));
				}
				x += w + 2;
			}
		}
	};
	strips(QRectF(f.all.left() + 1, f.all.top() + 1, f.screen.left() - f.all.left() - 5, f.all.height() - 2));
	strips(QRectF(f.screen.right() + 4, f.all.top() + 1, f.all.right() - f.screen.right() - 5, f.all.height() - 2));
	strips(QRectF(f.screen.left(), f.screen.bottom() + 2, f.screen.width(), f.all.bottom() - f.screen.bottom() - 3));
}

void DrawAngular(QPainter& p, const QRect& r, ConsolePicture which)
{
	const Face f = FaceFor(r, 3.0);
	p.fillRect(f.all, QColor(58, 60, 63));
	// Grille lines and panel seams.
	p.setPen(QPen(QColor(44, 45, 48), 1));
	for(double y = f.all.top() + 3; y < f.all.bottom(); y += 4)
		p.drawLine(QPointF(f.all.left(), y), QPointF(f.screen.left() - 3, y));
	for(double y = f.all.top() + 3; y < f.all.bottom(); y += 4)
		p.drawLine(QPointF(f.screen.right() + 3, y), QPointF(f.all.right(), y));
	p.setPen(QPen(QColor(30, 31, 33), 2));
	p.drawRect(f.all.adjusted(1, 1, -1, -1));
	// The screen sunk in a black recess with a hard edge.
	p.setPen(QPen(QColor(90, 92, 96), 1));
	p.setBrush(QColor(8, 8, 10));
	p.drawRect(f.screen.adjusted(-2, -2, 2, 2));
	// Small hard lights in rows: mostly white and red, a few green.
	Lcg rng(which == CONSOLEPIC_Deck ? 5 : 3);
	p.setPen(Qt::NoPen);
	auto lights = [&](const QRectF& area) {
		for(double y = area.top() + 2; y + 2 < area.bottom(); y += 5)
			for(double x = area.left() + 2; x + 3 < area.right(); x += 5)
			{
				const double t = rng.Next();
				if(t < .45)
					continue;
				p.setBrush(t < .7 ? QColor(220, 60, 50) : t < .9 ? QColor(230, 230, 225) : QColor(80, 220, 110));
				p.drawRect(QRectF(x, y, 3, 2));
			}
	};
	lights(QRectF(f.all.left() + 2, f.all.top() + 2, f.screen.left() - f.all.left() - 6, f.all.height() - 4));
	lights(QRectF(f.screen.right() + 4, f.all.top() + 2, f.all.right() - f.screen.right() - 6, f.all.height() - 4));
	lights(QRectF(f.screen.left(), f.screen.bottom() + 3, f.screen.width(), f.all.bottom() - f.screen.bottom() - 4));
}

void DrawSlab(QPainter& p, const QRect& r, ConsolePicture which)
{
	Q_UNUSED(which);
	const Face f = FaceFor(r, 3.2, -1, .08);
	p.fillRect(f.all, QColor(86, 90, 94));
	// Worn: faint scuffs.
	Lcg rng(13);
	for(int i = 0; i < 40; ++i)
	{
		const double x = f.all.left() + rng.Next() * f.all.width(), y = f.all.top() + rng.Next() * f.all.height();
		p.setPen(QPen(QColor(100, 104, 108, 120), 1));
		p.drawLine(QPointF(x, y), QPointF(x + rng.Next() * 6 - 3, y + rng.Next() * 2 - 1));
	}
	// The screen's place, a thin amber outline round it, bolts at the corners.
	p.setPen(QPen(QColor(210, 150, 60), 1));
	p.setBrush(QColor(16, 18, 20));
	p.drawRect(f.screen.adjusted(-2, -2, 2, 2));
	p.setPen(Qt::NoPen);
	p.setBrush(QColor(60, 62, 66));
	for(const QPointF& c : { f.all.topLeft() + QPointF(3, 3), f.all.topRight() + QPointF(-5, 3),
							 f.all.bottomLeft() + QPointF(3, -5), f.all.bottomRight() + QPointF(-5, -5) })
		p.drawEllipse(QRectF(c, QSizeF(3, 3)));
	// A few cyan status marks in the side margins.
	p.setBrush(QColor(80, 200, 210));
	for(double y = f.all.top() + 10; y + 3 < f.all.bottom() - 8; y += 9)
	{
		p.drawRect(QRectF(f.all.left() + 4, y, 2, 3));
		p.drawRect(QRectF(f.all.right() - 6, y, 2, 3));
	}
}

void DrawUpright(QPainter& p, const QRect& r, ConsolePicture which)
{
	if(which == CONSOLEPIC_Deck)
	{
		// The desk before the screen: a keyboard of small keys, a few lit.
		p.fillRect(r, QColor(50, 58, 76));
		p.setPen(QPen(QColor(170, 140, 80), 1));
		p.drawRect(QRectF(r).adjusted(1, 1, -2, -2));
		Lcg rng(17);
		p.setPen(Qt::NoPen);
		for(double y = r.top() + 6; y + 5 < r.bottom() - 4; y += 7)
			for(double x = r.left() + 8; x + 5 < r.right() - 8; x += 7)
			{
				const double t = rng.Next();
				p.setBrush(t < .08 ? QColor(240, 170, 70) : t < .12 ? QColor(120, 200, 240) : QColor(84, 94, 116));
				p.drawRect(QRectF(x, y, 5, 5));
			}
		return;
	}
	const Face f = FaceFor(r, 3.2, -1, .1);
	p.fillRect(f.all, QColor(46, 54, 72));
	// A gold line round the screen's frame, and a band of small lamps under it.
	p.setPen(QPen(QColor(170, 140, 80), 1));
	p.setBrush(QColor(14, 16, 22));
	p.drawRect(f.screen.adjusted(-3, -3, 3, 3));
	p.setPen(Qt::NoPen);
	Lcg rng(19);
	for(double x = f.screen.left(); x + 3 < f.screen.right(); x += 6)
	{
		const double t = rng.Next();
		p.setBrush(t < .3 ? QColor(240, 170, 70) : QColor(70, 80, 100));
		p.drawRect(QRectF(x, f.screen.bottom() + 4, 3, 2));
	}
}

}

QImage MakeConsolePictures()
{
	QImage image(256, 256, QImage::Format_ARGB32);
	image.fill(QColor(90, 92, 96));
	QPainter p(&image);
	p.setRenderHint(QPainter::Antialiasing, true);
	for(int picture = 0; picture < 4; ++picture)
		for(ConsolePicture which : { CONSOLEPIC_Panel, CONSOLEPIC_Deck })
		{
			const QRect r = PictureRect(picture, which);
			p.save();
			p.setClipRect(r);
			switch(picture)
			{
			case 0: DrawCurved(p, r, which); break;
			case 1: DrawAngular(p, r, which); break;
			case 2: DrawSlab(p, r, which); break;
			default: DrawUpright(p, r, which); break;
			}
			p.restore();
		}
	p.end();
	return image;
}
