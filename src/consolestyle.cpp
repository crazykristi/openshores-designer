/*
 * consolestyle.cpp
 */
#include "consolestyle.h"

#include <QPainter>
#include <QPainterPath>

#include <cmath>
#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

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

		// Black glass with rounded blocks of orange, lilac, blue and peach, an
		// elbow bar framing the screen, on the rounded desk.
		ConsoleStyle lcars;
		lcars.key = "lcars";
		lcars.label = "Panel-block consoles (LCARS-inspired, experimental)";
		lcars.shape = CONSOLE_Curved;
		lcars.ownColours = true;
		lcars.body = QColor(170, 160, 146);
		lcars.trim = QColor(60, 56, 64);
		lcars.seat = QColor(120, 40, 46);
		lcars.screenWidth = 3.0;
		lcars.screenMargin = .22;
		lcars.picture = 4;
		styles << lcars;

		// Light grey blocks with white-blue backlit grilles.
		ConsoleStyle gate;
		gate.key = "stargate";
		gate.label = "Grey block consoles (Stargate-inspired, experimental)";
		gate.shape = CONSOLE_Angular;
		gate.ownColours = true;
		gate.body = QColor(118, 120, 124);
		gate.trim = QColor(66, 68, 72);
		gate.seat = QColor(40, 42, 46);
		gate.screenWidth = 3.0;
		gate.screenMargin = .2;
		gate.picture = 5;
		styles << gate;

		// A cockpit panel thick with switches, square lamps and a round gauge.
		ConsoleStyle wars;
		wars.key = "starwars";
		wars.label = "Switch-panel consoles (Star Wars-inspired, experimental)";
		wars.shape = CONSOLE_Slope;
		wars.ownColours = true;
		wars.body = QColor(128, 126, 120);
		wars.trim = QColor(54, 54, 56);
		wars.seat = QColor(150, 128, 100);
		wars.screenWidth = 2.6;
		wars.screenMargin = .14;
		wars.picture = 6;
		styles << wars;

		// A thin dark panel with glowing frame lines, as a holographic display.
		ConsoleStyle holo;
		holo.key = "holographic";
		holo.label = "Holographic-look consoles (experimental)";
		holo.shape = CONSOLE_Slab;
		holo.ownColours = true;
		holo.body = QColor(30, 34, 44);
		holo.trim = QColor(20, 22, 28);
		holo.seat = QColor(36, 38, 46);
		holo.screenWidth = 2.6;				// Room either side for its readouts.
		holo.screenMargin = .16;
		holo.picture = 7;
		holo.holo = true;
		holo.glass = QColor(60, 170, 230);
		styles << holo;
	}
	return styles;
}

ConsoleStyle HoloConsoleStyle(const ConsoleStyle& style)
{
	ConsoleStyle h = style;
	if(!h.holo)
	{
		h.holo = true;
		// The body's hue, brighter, as light rather than paint.
		const QColor b = style.ownColours ? style.body : QColor(80, 160, 220);
		h.glass = QColor::fromHsv(b.hsvHue() < 0 ? 200 : b.hsvHue(), qBound(90, b.hsvSaturation() + 60, 200), 230);
	}
	return h;
}

bool IsDeskBridgeStyle(const QString& key)
{
	return !key.isEmpty() && key != "hazeron" && key != "auto";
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
	return "consoles-2.png";
}

// Each style has a block of 128 by 128 pixels: its panel above, its deck
// below; two blocks across, four down.
// A design has one console style, so it holds only the image with that one's
// pictures: 256 by 256, the most client 2.0.9.1 keeps as it is.
static const int kConsolePictures = 8, kConsolePicturesHigh = 256;

static QRect PictureRect(int picture, ConsolePicture which)
{
	const int x = (picture % 2) * 128, y = (picture / 2 % 2) * 128 + (which == CONSOLEPIC_Deck ? 64 : 0);
	return QRect(x, y, 128, 64);
}

void ConsolePictureArea(int picture, ConsolePicture which, double& u0, double& v0, double& u1, double& v1)
{
	// Half a pixel in from each edge, so the neighbours never bleed in.
	const QRect r = PictureRect(qBound(0, picture, kConsolePictures - 1), which);
	u0 = (r.left() + .5) / 256.0;
	u1 = (r.right() + .5) / 256.0;
	v1 = 1.0 - (r.top() + .5) / double(kConsolePicturesHigh);
	v0 = 1.0 - (r.bottom() + .5) / double(kConsolePicturesHigh);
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
	// Worn: faint scuffs; a cold blue light strip along the top and bottom
	// edges, as the lit frames of the bridge round it.
	p.fillRect(QRectF(f.all.left(), f.all.top(), f.all.width(), 2), QColor(90, 170, 230));
	p.fillRect(QRectF(f.all.left(), f.all.bottom() - 2, f.all.width(), 2), QColor(90, 170, 230));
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


void DrawLcars(QPainter& p, const QRect& r, ConsolePicture which)
{
	Q_UNUSED(which);
	const Face f = FaceFor(r, 3.0, -1, .12);
	p.fillRect(f.all, QColor(4, 4, 6));
	const QColor orange(255, 153, 0), lilac(204, 153, 204), blue(153, 153, 255), peach(255, 204, 153), red(204, 102, 102);
	const QColor colours[] = { orange, lilac, blue, peach, red, orange };
	p.setPen(Qt::NoPen);
	// The elbow: a thick bar down the left of the screen, turning along the
	// top, its inner corner rounded.
	const double bar = 5, x0 = f.screen.left() - 9;
	QPainterPath elbow;
	elbow.addRoundedRect(QRectF(x0, f.all.top() + 2, 8, f.all.height() - 4), 4, 4);
	elbow.addRect(QRectF(x0 + 4, f.all.top() + 2, f.screen.width() * .6, bar));
	p.setBrush(lilac);
	p.drawPath(elbow.simplified());
	p.setBrush(orange);
	p.drawRoundedRect(QRectF(x0 + 6 + f.screen.width() * .6, f.all.top() + 2, f.screen.width() * .35, bar), 2.5, 2.5);
	// Rows of rounded blocks either side, each a pill of one colour.
	Lcg rng(23);
	auto blocks = [&](const QRectF& area) {
		for(double y = area.top() + 2; y + 4 <= area.bottom() - 1; y += 6.5)
		{
			double x = area.left() + 1;
			while(x + 5 < area.right())
			{
				const double w = qMin(5 + rng.Next() * 10, area.right() - x);
				if(rng.Next() < .8)
				{
					p.setBrush(colours[int(rng.Next() * 6) % 6]);
					p.drawRoundedRect(QRectF(x, y, w, 4.5), 2.2, 2.2);
				}
				x += w + 1.5;
			}
		}
	};
	blocks(QRectF(f.all.left() + 1, f.all.top() + 1, x0 - f.all.left() - 3, f.all.height() - 2));
	blocks(QRectF(f.screen.right() + 3, f.all.top() + 1, f.all.right() - f.screen.right() - 4, f.all.height() - 2));
	blocks(QRectF(f.screen.left(), f.screen.bottom() + 2, f.screen.width(), f.all.bottom() - f.screen.bottom() - 3));
	p.setBrush(QColor(0, 0, 0));
	p.drawRect(f.screen);
}

void DrawStargate(QPainter& p, const QRect& r, ConsolePicture which)
{
	const Face f = FaceFor(r, 3.0, -1, .16);
	p.fillRect(f.all, QColor(108, 110, 114));
	// Panel seams and a dark recess round the screen.
	p.setPen(QPen(QColor(80, 82, 86), 1));
	p.drawRect(f.all.adjusted(1.5, 1.5, -1.5, -1.5));
	p.setBrush(QColor(10, 12, 16));
	p.drawRect(f.screen.adjusted(-2, -2, 2, 2));
	// Backlit grilles: short white-blue bars in blocks either side, a long
	// one under the screen.
	p.setPen(Qt::NoPen);
	Lcg rng(which == CONSOLEPIC_Deck ? 31 : 29);
	auto grille = [&](const QRectF& area) {
		p.setBrush(QColor(40, 44, 52));
		p.drawRect(area);
		for(double y = area.top() + 1.5; y + 1.5 <= area.bottom() - 1; y += 3)
		{
			const double t = rng.Next();
			p.setBrush(t < .75 ? QColor(200, 225, 255) : QColor(110, 160, 230));
			p.drawRect(QRectF(area.left() + 1.5, y, area.width() - 3, 1.5));
		}
	};
	const double sideW = f.screen.left() - f.all.left() - 8;
	grille(QRectF(f.all.left() + 4, f.all.top() + 6, sideW, f.all.height() * .45));
	grille(QRectF(f.screen.right() + 4, f.all.top() + 6, sideW, f.all.height() * .45));
	grille(QRectF(f.screen.left() + 6, f.screen.bottom() + 3, f.screen.width() - 12, f.all.bottom() - f.screen.bottom() - 5));
	// A few dark keys below the grilles.
	p.setBrush(QColor(70, 72, 76));
	for(double y = f.all.top() + f.all.height() * .55 + 6; y + 4 < f.all.bottom() - 3; y += 6)
		for(const double x0 : { f.all.left() + 4, f.screen.right() + 4 })
			for(double x = x0; x + 4 <= x0 + sideW; x += 6)
				p.drawRect(QRectF(x, y, 4, 4));
}

void DrawStarWars(QPainter& p, const QRect& r, ConsolePicture which)
{
	const Face f = FaceFor(r, 2.6, -1, .1);
	p.fillRect(f.all, QColor(112, 110, 106));
	// Panels with thin red lines round them.
	p.setPen(QPen(QColor(170, 50, 44), 1));
	p.setBrush(QColor(44, 44, 46));
	const QRectF left(f.all.left() + 3, f.all.top() + 3, f.screen.left() - f.all.left() - 7, f.all.height() - 6);
	const QRectF right(f.screen.right() + 4, f.all.top() + 3, f.all.right() - f.screen.right() - 7, f.all.height() - 6);
	p.drawRect(left);
	p.drawRect(right);
	p.setPen(QPen(QColor(150, 148, 140), 1));
	p.setBrush(QColor(6, 8, 10));
	p.drawRect(f.screen.adjusted(-2, -2, 2, 2));
	Lcg rng(which == CONSOLEPIC_Deck ? 41 : 37);
	// Square lamps, mostly white and blue, some red, and rows of toggles.
	auto lamps = [&](const QRectF& area) {
		p.setPen(Qt::NoPen);
		for(double y = area.top() + 2; y + 3 <= area.top() + area.height() * .55; y += 4.5)
			for(double x = area.left() + 2; x + 3 <= area.right() - 1; x += 4.5)
			{
				const double t = rng.Next();
				if(t < .3)
					continue;
				p.setBrush(t < .6 ? QColor(235, 235, 230) : t < .82 ? QColor(60, 110, 230) : QColor(230, 50, 40));
				p.drawRect(QRectF(x, y, 3, 3));
			}
		p.setPen(QPen(QColor(200, 200, 196), 1));
		for(double y = area.top() + area.height() * .6; y + 4 <= area.bottom() - 1; y += 6)
			for(double x = area.left() + 3; x <= area.right() - 2; x += 3.5)
				p.drawLine(QPointF(x, y + 4), QPointF(x + (rng.Next() < .5 ? -1 : 1), y));
	};
	lamps(left);
	lamps(right);
	// A round gauge below the screen, red-ringed.
	const double d = qMin(f.all.bottom() - f.screen.bottom() - 3, 9.0);
	if(d > 3)
	{
		p.setPen(QPen(QColor(200, 60, 50), 1));
		p.setBrush(QColor(20, 24, 22));
		p.drawEllipse(QRectF(f.screen.center().x() - d / 2, f.screen.bottom() + 2.5, d, d));
	}
}

void DrawHolographic(QPainter& p, const QRect& r, ConsolePicture which)
{
	Q_UNUSED(which);
	const Face f = FaceFor(r, 2.6, -1, .16);
	p.fillRect(f.all, QColor(14, 18, 28));
	// Glowing frame lines round the edge and the screen, a faint grid
	// between, magenta marks at the corners.
	const QColor cyan(90, 220, 255), faint(40, 90, 120), magenta(240, 70, 200);
	p.setBrush(Qt::NoBrush);
	p.setPen(QPen(faint, 1));
	for(double x = f.all.left() + 4; x < f.all.right(); x += 6)
		p.drawLine(QPointF(x, f.all.top() + 2), QPointF(x, f.all.bottom() - 2));
	for(double y = f.all.top() + 4; y < f.all.bottom(); y += 6)
		p.drawLine(QPointF(f.all.left() + 2, y), QPointF(f.all.right() - 2, y));
	p.setPen(QPen(cyan, 1.5));
	p.drawRect(f.all.adjusted(1.5, 1.5, -1.5, -1.5));
	p.setBrush(QColor(4, 8, 14));
	p.drawRect(f.screen.adjusted(-2, -2, 2, 2));
	// Generic readouts either side of the screen: a ring dial with arcs and
	// ticks on the left, bar levels on the right, a trace along the bottom.
	const QRectF left(f.all.left() + 4, f.all.top() + 4, f.screen.left() - f.all.left() - 8, f.all.height() - 8);
	const QRectF rightSide(f.screen.right() + 4, f.all.top() + 4, f.all.right() - f.screen.right() - 8, f.all.height() - 8);
	if(left.width() > 6 && left.height() > 6)
	{
		const double rad = qMin(left.width(), left.height()) * .42;
		const QPointF c = left.center();
		p.setBrush(Qt::NoBrush);
		p.setPen(QPen(cyan, 1.2));
		p.drawEllipse(c, rad, rad);
		p.setPen(QPen(magenta, 2));
		p.drawArc(QRectF(c.x() - rad * .7, c.y() - rad * .7, rad * 1.4, rad * 1.4), 30 * 16, 120 * 16);
		p.setPen(QPen(cyan, 1));
		for(int t = 0; t < 12; ++t)
		{
			const double a = t * M_PI / 6;
			p.drawLine(c + QPointF(std::cos(a), std::sin(a)) * rad * .82, c + QPointF(std::cos(a), std::sin(a)) * rad);
		}
	}
	if(rightSide.width() > 6 && rightSide.height() > 6)
	{
		const int bars = 5;
		const double w = rightSide.width() / (bars * 1.6);
		const double level[] = { .8, .45, .65, .3, .9 };
		for(int b = 0; b < bars; ++b)
		{
			const double h = rightSide.height() * level[b];
			const QRectF bar(rightSide.left() + b * w * 1.6, rightSide.bottom() - h, w, h);
			p.setPen(Qt::NoPen);
			p.setBrush(QColor(cyan.red(), cyan.green(), cyan.blue(), 140));
			p.drawRect(bar);
		}
	}
	if(f.all.bottom() - f.screen.bottom() > 6)
	{
		QPainterPath trace;
		const double y0 = (f.screen.bottom() + f.all.bottom()) / 2, amp = (f.all.bottom() - f.screen.bottom()) * .25;
		for(double x = f.screen.left(); x <= f.screen.right(); x += 2)
		{
			const QPointF q(x, y0 + amp * std::sin((x - f.screen.left()) * .35) * std::sin((x - f.screen.left()) * .05));
			if(x == f.screen.left())
				trace.moveTo(q);
			else
				trace.lineTo(q);
		}
		p.setBrush(Qt::NoBrush);
		p.setPen(QPen(cyan, 1));
		p.drawPath(trace);
	}
	p.setPen(QPen(magenta, 1.5));
	const double k = 5;
	for(const QPointF& c : { f.all.topLeft() + QPointF(3, 3), f.all.topRight() + QPointF(-3, 3),
							 f.all.bottomLeft() + QPointF(3, -3), f.all.bottomRight() + QPointF(-3, -3) })
	{
		const double sx = c.x() < f.all.center().x() ? 1 : -1, sy = c.y() < f.all.center().y() ? 1 : -1;
		p.drawLine(c, c + QPointF(sx * k, 0));
		p.drawLine(c, c + QPointF(0, sy * k));
	}
}

}

QImage MakeConsolePictures(int of)
{
	QImage image(256, kConsolePicturesHigh, QImage::Format_ARGB32);
	image.fill(QColor(90, 92, 96));
	QPainter p(&image);
	p.setRenderHint(QPainter::Antialiasing, true);
	const int first = qBound(0, of, kConsolePictures - 1) / 4 * 4;
	for(int picture = first; picture < first + 4; ++picture)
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
			case 3: DrawUpright(p, r, which); break;
			case 4: DrawLcars(p, r, which); break;
			case 5: DrawStargate(p, r, which); break;
			case 6: DrawStarWars(p, r, which); break;
			default: DrawHolographic(p, r, which); break;
			}
			p.restore();
		}
	p.end();
	return image;
}
