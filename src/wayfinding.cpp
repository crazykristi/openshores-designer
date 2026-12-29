//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
// shipgen - wayfinding (#29); see wayfinding.h.
//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|

#include "wayfinding.h"
#include "livedisplay.h"
#include "triplan.h"
#include "names.h"
#include "audesign.h"
#include "auscparts.h"
#include <QHash>
#include <QMap>
#include <QPainter>
#include <QRegularExpression>
#include <QPolygonF>
#include <QSet>
#include <cmath>
#include <functional>
#include <queue>
#include <vector>

const char* WayfindingImageName()
{
	return "wayfinding-1.png";
}

namespace {

//-- The look --------------------------------------------------------------------------------------------------------------

struct SignLook
{
	QColor	panel;			// The sign's face behind the lettering.
	QColor	ink;			// Lettering and walls on the plan.
	QColor	accent;			// Arrows, the deck heading, lifts and ladders on the plan.
	QColor	body;			// The panel's edges and back.
	bool	pills = false;	// LCARS: each row a rounded block of colour, dark lettering.
	bool	holo = false;	// See-through and glowing.
};

SignLook LookFor(const TriPlan& plan)
{
	const QString key = plan.StationStyle();
	SignLook l;
	l.panel = QColor(24, 26, 30);
	l.ink = QColor(232, 234, 238);
	l.accent = QColor(96, 176, 236);
	l.body = QColor(54, 56, 60);
	if(key == "lcars")
	{
		l.panel = QColor(0, 0, 0);
		l.ink = QColor(0, 0, 0);
		l.accent = QColor(255, 153, 0);
		l.body = QColor(30, 28, 34);
		l.pills = true;
	}
	else if(key == "upright")
	{
		l.panel = QColor(30, 34, 46);
		l.ink = QColor(236, 224, 192);
		l.accent = QColor(196, 160, 88);
		l.body = QColor(58, 66, 84);
	}
	else if(key == "stargate")
	{
		l.panel = QColor(64, 66, 70);
		l.ink = QColor(214, 232, 255);
		l.accent = QColor(120, 172, 255);
		l.body = QColor(104, 106, 110);
	}
	else if(key == "starwars")
	{
		l.panel = QColor(42, 42, 44);
		l.ink = QColor(242, 240, 230);
		l.accent = QColor(226, 70, 44);
		l.body = QColor(128, 126, 120);
	}
	if(key == "holographic" || plan.consoleHolo)
	{
		l.panel = QColor(8, 40, 60);
		l.ink = QColor(156, 232, 255);
		l.accent = QColor(96, 206, 255);
		l.body = QColor(20, 70, 96);
		l.pills = false;
		l.holo = true;
	}
	return l;
}

QColor Mix(const QColor& a, const QColor& b, double t)
{
	return QColor(qRound(a.red() + (b.red() - a.red()) * t), qRound(a.green() + (b.green() - a.green()) * t),
			qRound(a.blue() + (b.blue() - a.blue()) * t));
}

//-- Lettering -------------------------------------------------------------------------------------------------------------

// A stroke font: each letter is lines and arcs on a grid 6 high (the capital
// height; y down from the top) and its own width, drawn with a round pen and
// soft edges at any size. Our own, so the command line and the Windows build
// letter the same without system fonts. Commands: M x y (move), L x y (line),
// A cx cy rx ry from sweep (an arc, joined on: degrees, y down, so 90 is the
// bottom), B as A but lifting the pen first.
struct StrokeGlyph
{
	char		c;
	double		width;
	const char*	strokes;
};

const StrokeGlyph kGlyphs[] = {
	{ 'A', 4.4, "M0 6 L2.2 0 L4.4 6 M0.8 4 L3.6 4" },
	{ 'B', 4, "M0 6 L0 0 L2.5 0 A2.5 1.5 1.4 1.5 -90 180 L0 3 M2.5 3 A2.5 4.5 1.5 1.5 -90 180 L0 6" },
	{ 'C', 4, "B2.1 3 2.1 3 -40 -280" },
	{ 'D', 4, "M0 0 L0 6 L1.6 6 A1.6 3 2.4 3 90 -180 L0 0" },
	{ 'E', 3.6, "M3.6 0 L0 0 L0 6 L3.6 6 M0 3 L3 3" },
	{ 'F', 3.6, "M3.6 0 L0 0 L0 6 M0 3 L3 3" },
	{ 'G', 4.2, "B2.1 3 2.1 3 -40 -280 L4.2 3.3 L2.4 3.3" },
	{ 'H', 4, "M0 0 L0 6 M4 0 L4 6 M0 3 L4 3" },
	{ 'I', 0, "M0 0 L0 6" },
	{ 'J', 3.4, "M3.4 0 L3.4 4.3 A1.7 4.3 1.7 1.7 0 180" },
	{ 'K', 4, "M0 0 L0 6 M4 0 L0 3.8 M1.4 2.7 L4 6" },
	{ 'L', 3.4, "M0 0 L0 6 L3.4 6" },
	{ 'M', 5, "M0 6 L0 0 L2.5 4.2 L5 0 L5 6" },
	{ 'N', 4, "M0 6 L0 0 L4 6 L4 0" },
	{ 'O', 4.4, "B2.2 3 2.2 3 0 360" },
	{ 'P', 4, "M0 6 L0 0 L2.4 0 A2.4 1.6 1.6 1.6 -90 180 L0 3.2" },
	{ 'Q', 4.4, "B2.2 3 2.2 3 0 360 M2.7 4.4 L4.4 6.2" },
	{ 'R', 4, "M0 6 L0 0 L2.4 0 A2.4 1.6 1.6 1.6 -90 180 L0 3.2 M2.2 3.2 L4 6" },
	{ 'S', 4, "B2 1.5 1.9 1.5 -20 -250 A2 4.5 2 1.5 -90 250" },
	{ 'T', 4, "M0 0 L4 0 M2 0 L2 6" },
	{ 'U', 4, "M0 0 L0 4 A2 4 2 2 180 -180 L4 0" },
	{ 'V', 4.4, "M0 0 L2.2 6 L4.4 0" },
	{ 'W', 5.6, "M0 0 L1.3 6 L2.8 1.6 L4.3 6 L5.6 0" },
	{ 'X', 4, "M0 0 L4 6 M4 0 L0 6" },
	{ 'Y', 4.4, "M0 0 L2.2 3.2 L4.4 0 M2.2 3.2 L2.2 6" },
	{ 'Z', 4, "M0 0 L4 0 L0 6 L4 6" },
	{ '0', 4, "B2 3 2 3 0 360" },
	{ '1', 2.4, "M0 1.2 L1.6 0 L1.6 6" },
	{ '2', 4, "B2 1.8 1.9 1.8 -160 200 L0 6 L4 6" },
	{ '3', 4, "B2 1.5 1.8 1.5 -150 240 A2 4.5 2 1.5 -90 240" },
	{ '4', 4, "M3 6 L3 0 L0 4.2 L4 4.2" },
	{ '5', 4, "M3.8 0 L0.5 0 L0.3 2.9 A2 4.1 2 1.9 -125 275" },
	{ '6', 4, "B2 4.1 2 1.9 0 360 M0 4.1 L0 3 A2.6 3 2.6 3 180 115" },
	{ '7', 4, "M0 0 L4 0 L1.4 6" },
	{ '8', 4, "B2 1.45 1.7 1.45 0 360 B2 4.4 2 1.6 0 360" },
	{ '9', 4, "B2 1.9 2 1.9 0 360 M4 1.9 L4 3 A1.4 3 2.6 3 0 115" },
	{ '-', 3, "M0 3.2 L3 3.2" },
	{ '.', 0, "M0 5.9 L0 6" },
	{ '/', 3, "M0 6 L3 0" },
	{ ':', 0, "M0 1.9 L0 2 M0 5.9 L0 6" },
	{ ' ', 1.6, "" } };
const double kGlyphGap = 1.5;			// Between letters, in grid units.
const double kPenShare = .16;			// The pen's width, as a share of the capital height.

const StrokeGlyph* FindGlyph(QChar c)
{
	const QChar u = c.toUpper();
	for(const StrokeGlyph& g : kGlyphs)
		if(u == QChar(g.c))
			return &g;
	return 0;
}

QPainterPath GlyphPath(const StrokeGlyph& g)
{
	QPainterPath path;
	const QStringList t = QString(g.strokes).split(' ', QString::SkipEmptyParts);
	auto num = [&](int i) { return i < t.size() ? t.at(i).toDouble() : 0.0; };
	for(int i = 0; i < t.size();)
	{
		const QChar cmd = t.at(i).at(0);
		const double x = t.at(i).mid(1).toDouble();
		if(cmd == 'M' || cmd == 'L')
		{
			const QPointF to(x, num(i + 1));
			if(cmd == 'M')
				path.moveTo(to);
			else
				path.lineTo(to);
			i += 2;
		}
		else if(cmd == 'A' || cmd == 'B')
		{
			const double cx = x, cy = num(i + 1), rx = num(i + 2), ry = num(i + 3), from = num(i + 4), sweep = num(i + 5);
			const int steps = qMax(4, int(std::fabs(sweep) / 8));
			for(int k = 0; k <= steps; ++k)
			{
				const double a = (from + sweep * k / steps) * M_PI / 180;
				const QPointF q(cx + rx * std::cos(a), cy + ry * std::sin(a));
				if(k == 0 && (cmd == 'B' || path.elementCount() == 0))
					path.moveTo(q);
				else
					path.lineTo(q);
			}
			i += 6;
		}
		else
			++i;
	}
	return path;
}

// The width of the lettering at capital height 'cap', in pixels.
double TextWidth(const QString& text, double cap)
{
	const double unit = cap / 6;
	double w = 0;
	int n = 0;
	for(const QChar c : text)
		if(const StrokeGlyph* g = FindGlyph(c))
		{
			w += g->width;
			++n;
		}
	return n ? (w + kGlyphGap * (n - 1)) * unit + cap * kPenShare : 0;
}

// Letters 'text' with the top of its capitals at y, squeezed sideways to at
// most 'most' pixels wide (0: as wide as it comes).
void DrawText(QImage& image, double x, double y, const QString& text, const QColor& colour, double cap, double most = 0)
{
	const double unit = cap / 6, pen = cap * kPenShare;
	const double natural = TextWidth(text, cap);
	const double squeeze = most > 0 && natural > most ? most / natural : 1;
	QPainter p(&image);
	p.setRenderHint(QPainter::Antialiasing);
	p.setPen(QPen(colour, pen, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
	p.setBrush(Qt::NoBrush);
	double at = x + pen / 2 * squeeze;
	for(const QChar c : text)
	{
		const StrokeGlyph* g = FindGlyph(c);
		if(!g)
			continue;
		QTransform t;
		t.translate(at, y);
		t.scale(unit * squeeze, unit);
		p.drawPath(t.map(GlyphPath(*g)));
		at += (g->width + kGlyphGap) * unit * squeeze;
	}
}

const int kRowH = 36;					// A sign row's picture height.
const int kRowW = 340;					// Room for an arrow and 15 letters ("ENGINEERING D12"), in tiles on the atlas.
const double kRowCap = 22;				// The capitals' height in a row.
const int kPlanPx = 126;				// A deck plan picture's side: four to a page of the atlas.
const int kMarkerPx = 16;

//-- Pictures --------------------------------------------------------------------------------------------------------------

// Which way to walk; or, right at the lift or the ladder, up or down with it.
enum Arrow { ARROW_Left, ARROW_Right, ARROW_Ahead, ARROW_Back, ARROW_LevelUp, ARROW_LevelDown };

const QColor kPillColours[] = { QColor(255, 153, 0), QColor(204, 153, 204), QColor(153, 153, 255), QColor(255, 204, 102) };

// Two chevrons one over the other: another level, up or down. Never the sign
// for a way to walk, which is an arrow with a stem.
void DrawChevrons(QPainter& p, double x, double y, double r, bool up, const QColor& colour)
{
	p.setBrush(Qt::NoBrush);
	p.setPen(QPen(colour, r * .42, Qt::SolidLine, Qt::RoundCap, Qt::MiterJoin));
	const double s = up ? 1 : -1;
	for(double at : { -.75, .15 })
		p.drawPolyline(QPolygonF() << QPointF(x - r * .85, y + s * r * (at + .75)) << QPointF(x, y + s * r * at)
				<< QPointF(x + r * .85, y + s * r * (at + .75)));
	p.setPen(Qt::NoPen);
}

// An arrow and a name; for a place on another deck a badge at the right end,
// chevrons up or down and the deck's number ('level' 1 or -1, 'deck' from 1).
QImage RowPicture(const SignLook& look, const QString& label, Arrow arrow, int colourIndex, int level, int deck)
{
	QImage image(kRowW, kRowH, QImage::Format_ARGB32);
	image.fill(look.holo ? QColor(look.panel.red(), look.panel.green(), look.panel.blue(), 110) : look.panel);
	QPainter p(&image);
	p.setRenderHint(QPainter::Antialiasing);
	p.setPen(Qt::NoPen);
	QColor arrowColour = look.accent;
	if(look.pills)
	{
		const QColor pill = kPillColours[colourIndex % 4];
		p.setBrush(pill);
		p.drawRoundedRect(QRectF(1, 3, kRowW - 2, kRowH - 6), (kRowH - 6) / 2.0, (kRowH - 6) / 2.0);
		arrowColour = QColor(0, 0, 0);
	}
	// The arrow in a square at the left.
	const double c = kRowH / 2.0, r = kRowH * .34, stem = kRowH * .2;
	const double ax = 7 + c;
	p.setBrush(arrowColour);
	if(arrow == ARROW_LevelUp || arrow == ARROW_LevelDown)
		DrawChevrons(p, ax, c, r * .95, arrow == ARROW_LevelUp, arrowColour);
	else if(arrow == ARROW_Back)
	{
		// Behind the reader: up, round and back down.
		QPainterPath turn;
		turn.moveTo(ax + r * .6, c + r);
		turn.lineTo(ax + r * .6, c - r * .2);
		turn.arcTo(QRectF(ax - r * .6, c - r * .8, r * 1.2, r * 1.2), 0, 180);
		turn.lineTo(ax - r * .6, c + r * .3);
		p.setBrush(Qt::NoBrush);
		p.setPen(QPen(arrowColour, stem * .8, Qt::SolidLine, Qt::FlatCap));
		p.drawPath(turn);
		p.setPen(Qt::NoPen);
		p.setBrush(arrowColour);
		p.drawPolygon(QPolygonF() << QPointF(ax - r * .6, c + r) << QPointF(ax - r * 1.25, c + r * .1) << QPointF(ax + r * .05, c + r * .1));
	}
	else
	{
		QPolygonF head;
		if(arrow == ARROW_Ahead)
			head << QPointF(ax, c - r) << QPointF(ax - r, c + r * .1) << QPointF(ax + r, c + r * .1);
		else
		{
			const double s = arrow == ARROW_Left ? -1 : 1;
			head << QPointF(ax + s * r, c) << QPointF(ax - s * r * .1, c - r) << QPointF(ax - s * r * .1, c + r);
		}
		p.drawPolygon(head);
		p.drawRect(arrow == ARROW_Ahead ? QRectF(ax - stem / 2, c, stem, r) : QRectF(arrow == ARROW_Left ? ax : ax - r, c - stem / 2, r, stem));
	}
	double end = kRowW - 8;
	if(level != 0)
	{
		const QString number = QString::number(deck);
		const double w = TextWidth(number, kRowCap), left = kRowW - 12 - w - kRowH * .8;
		const QColor ink = look.pills ? QColor(0, 0, 0) : look.accent;
		p.setBrush(ink);
		p.drawRect(QRectF(left - 5, 7, 2, kRowH - 14));
		DrawChevrons(p, left + kRowH * .36, c, r * .8, level > 0, ink);
		end = left - 16;
		p.end();
		DrawText(image, left + kRowH * .8, (kRowH - kRowCap) / 2, number, ink, kRowCap);
	}
	else
		p.end();
	const double x = 7 + kRowH + 7;
	DrawText(image, x, (kRowH - kRowCap) / 2, label.left(15), look.ink, kRowCap, end - x);
	return image;
}

QImage HeadingPicture(const SignLook& look, const QString& text)
{
	QImage image(kRowW, kRowH, QImage::Format_ARGB32);
	image.fill(look.holo ? QColor(look.panel.red(), look.panel.green(), look.panel.blue(), 110) : look.panel);
	QPainter p(&image);
	p.setRenderHint(QPainter::Antialiasing);
	p.setPen(Qt::NoPen);
	p.setBrush(look.accent);
	if(look.pills)
		p.drawRoundedRect(QRectF(1, 1, kRowW - 2, kRowH - 2), (kRowH - 2) / 2.0, (kRowH - 2) / 2.0);
	else
		p.drawRect(QRectF(0, kRowH - 3, kRowW, 3));
	p.end();
	const double w = qMin(TextWidth(text, kRowCap), kRowW - 16.0);
	DrawText(image, (kRowW - w) / 2, (kRowH - kRowCap) / 2 - (look.pills ? 0 : 1.5), text,
			look.pills ? QColor(0, 0, 0) : look.accent, kRowCap, kRowW - 16);
	return image;
}

QImage MarkerPicture()
{
	QImage image(kMarkerPx, kMarkerPx, QImage::Format_ARGB32);
	image.fill(Qt::transparent);
	QPainter p(&image);
	p.setPen(Qt::NoPen);
	p.setBrush(QColor(255, 255, 255));
	p.drawEllipse(QRectF(1, 1, kMarkerPx - 2, kMarkerPx - 2));
	p.setBrush(QColor(255, 48, 32));
	p.drawEllipse(QRectF(3.5, 3.5, kMarkerPx - 7, kMarkerPx - 7));
	return image;
}

//-- Destinations ----------------------------------------------------------------------------------------------------------

struct Destination
{
	QString		label;
	QStringList	types;		// Room types, any case.
};

const QList<Destination>& Destinations()
{
	static QList<Destination> list;
	if(list.isEmpty())
	{
		list << Destination{ "BRIDGE", { "Bridge", "Command Center", "Control Room" } };
		list << Destination{ "ENGINEERING", { "Engine Room", "Engineering", "Power Plant", "Generator Room", "Reactor Room" } };
		list << Destination{ "SICK BAY", { "Sick Bay", "Medical Bay", "Infirmary", "Hospital" } };
		list << Destination{ "TRANSPORTER", { "Transporter Room" } };
		list << Destination{ "HANGAR", { "Hangar", "Hangar Bay", "Vehicle Bay", "Shuttle Bay", "Main Terminal" } };
		list << Destination{ "GALLEY", { "Galley", "Mess Hall", "Mess", "Lounge" } };
		list << Destination{ "QUARTERS", { "Crew Quarters", "Quarters", "Officer Quarters", "Crew Cabin", "Officer Cabin", "Stateroom", "Barracks", "Dormitory", "Apartment", "Home" } };
		list << Destination{ "LIFT", {} };
		list << Destination{ "LADDER", {} };
		list << Destination{ "STAIRS", {} };
		list << Destination{ "LOBBY", { "Lobby", "Reception", "Main Terminal" } };
		list << Destination{ "CONFERENCE", { "Conference Room", "Council Chamber" } };
		list << Destination{ "SHOPS", { "Shop", "Store", "Market" } };
		list << Destination{ "EXIT", {} };
		list << Destination{ "WEAPONS", { "Weapon Bay" } };
	}
	return list;
}
const int kLift = 7, kLadder = 8, kStairs = 9, kExit = 13;

int DestinationOfType(const QString& type)
{
	if(IsLiftRoomType(type))
		return kLift;
	const QList<Destination>& d = Destinations();
	for(int i = 0; i < d.size(); ++i)
		for(const QString& t : d.at(i).types)
			if(t.compare(type, Qt::CaseInsensitive) == 0)
				return i;
	return -1;
}

//-- The ship's walk -------------------------------------------------------------------------------------------------------

// Every triangle one can stand in, on every deck, and the steps between
// them: across edges in a room, through doors, and up and down ladders,
// stairs and lift shafts.
struct ShipWalk
{
	const TriPlan& plan;
	int W, D;
	QVector<TriRef> nodes;
	QHash<qint64, int> index;
	std::vector<std::vector<std::pair<int, float> > > links;

	explicit ShipWalk(const TriPlan& p) : plan(p), W(p.Width()), D(p.Depth())
	{
		for(int deck = 0; deck < plan.Decks(); ++deck)
			for(int cy = 0; cy < D; ++cy)
				for(int cx = 0; cx < W; ++cx)
					for(int k = 0; k < 4; ++k)
					{
						const TriRef t(deck, cx, cy, k);
						if(Walkable(t))
						{
							index.insert(Key(t), nodes.size());
							nodes << t;
						}
					}
		links.resize(size_t(nodes.size()));
		for(int i = 0; i < nodes.size(); ++i)
		{
			const TriRef& t = nodes.at(i);
			const QPointF c = plan.TriCentre(t);
			for(int e = 0; e < 3; ++e)
			{
				TriRef to;
				if(!Step(t, e, to))
					continue;
				const QPointF d = plan.TriCentre(to) - c;
				links[size_t(i)].push_back(std::make_pair(index.value(Key(to)), float(std::sqrt(QPointF::dotProduct(d, d)))));
			}
			// A lift shaft: the car goes on up through its own cells.
			if(IsLiftRoomType(plan.rooms.at(plan.Room(t)).type))
			{
				const TriRef above(t.deck + 1, t.cx, t.cy, t.k);
				const int j = Node(above);
				if(j >= 0 && IsLiftRoomType(plan.rooms.at(plan.Room(above)).type))
					Link(i, j, float(plan.deckFeet * .4));
			}
		}
		auto linkCells = [&](int deck0, int cx0, int cy0, int deck1, int cx1, int cy1, float cost) {
			int a = -1, b = -1;
			for(int k = 0; k < 4 && (a < 0 || b < 0); ++k)
			{
				if(a < 0)
					a = Node(TriRef(deck0, cx0, cy0, k));
				if(b < 0)
					b = Node(TriRef(deck1, cx1, cy1, k));
			}
			if(a >= 0 && b >= 0)
				Link(a, b, cost);
		};
		for(const PlanLadder& ladder : plan.ladders)
			if(!ladder.skip)
				linkCells(ladder.deck, ladder.cx, ladder.cy, ladder.deck + 1, ladder.cx, ladder.cy, float(plan.deckFeet * 1.5));
		for(const PlanStair& stair : plan.stairs)
			if(!stair.skip)
			{
				int x0, y0, x1, y1;
				plan.StairCell(stair, 0, x0, y0, 0);
				plan.StairCell(stair, plan.StairCells(stair), x1, y1, 0);
				linkCells(stair.deck, x0, y0, stair.deck + 1, x1, y1, float(plan.StairCells(stair) * plan.cellFeet + plan.deckFeet));
			}
	}

	qint64 Key(const TriRef& t) const { return ((qint64(t.deck) * D + t.cy) * W + t.cx) * 4 + t.k; }
	int Node(const TriRef& t) const { return plan.Valid(t) ? index.value(Key(t), -1) : -1; }
	void Link(int a, int b, float cost)
	{
		links[size_t(a)].push_back(std::make_pair(b, cost));
		links[size_t(b)].push_back(std::make_pair(a, cost));
	}

	bool Walkable(const TriRef& t) const
	{
		if(!plan.Valid(t))
			return false;
		const int r = plan.Room(t);
		return r >= 0 && !IsOpenToDeckBelowType(plan.rooms.at(r).type);
	}
	bool DoorBetween(const TriRef& t, const TriRef& across) const
	{
		return plan.DoorAt(t.deck, t.cx, t.cy, t.k) >= 0 || plan.DoorAt(across.deck, across.cx, across.cy, across.k) >= 0;
	}
	bool Step(const TriRef& t, int e, TriRef& to) const
	{
		to = plan.Across(t, e);
		if(!Walkable(to))
			return false;
		if(plan.Room(to) == plan.Room(t))
			return true;
		return e == 0 && DoorBetween(t, to);
	}
	// Walking distance in feet to the nearest of 'targets' from every node.
	std::vector<float> Field(const QList<int>& targets) const
	{
		std::vector<float> dist(size_t(nodes.size()), 1e30f);
		typedef std::pair<float, int> Item;
		std::priority_queue<Item, std::vector<Item>, std::greater<Item> > queue;
		for(int i : targets)
		{
			dist[size_t(i)] = 0;
			queue.push(Item(0.f, i));
		}
		while(!queue.empty())
		{
			const Item top = queue.top();
			queue.pop();
			if(top.first > dist[size_t(top.second)])
				continue;
			for(const auto& l : links[size_t(top.second)])
			{
				const float nd = top.first + l.second;
				if(nd < dist[size_t(l.first)])
				{
					dist[size_t(l.first)] = nd;
					queue.push(Item(nd, l.first));
				}
			}
		}
		return dist;
	}
	// Down the shortest walk from node i: the point 'feet' along it, or where
	// it leaves the deck (the lift door, ladder or stair to take), and the
	// deck it ends on.
	QPointF Towards(const std::vector<float>& field, int i, double feet, int& endDeck) const
	{
		const int deck = nodes.at(i).deck;
		const QPointF start = plan.TriCentre(nodes.at(i));
		QPointF at = start;
		bool fixed = false;
		for(int guard = 0; guard < 100000; ++guard)
		{
			const float here = field[size_t(i)];
			int best = -1;
			float bestDist = here;
			for(const auto& l : links[size_t(i)])
				if(field[size_t(l.first)] < bestDist)
				{
					bestDist = field[size_t(l.first)];
					best = l.first;
				}
			if(best < 0)
				break;
			if(nodes.at(best).deck != deck)
				fixed = true;
			i = best;
			if(!fixed)
			{
				at = plan.TriCentre(nodes.at(i));
				const QPointF d = at - start;
				fixed = QPointF::dotProduct(d, d) >= feet * feet;
			}
		}
		endDeck = nodes.at(i).deck;
		return at;
	}
};

//-- Where panels go -------------------------------------------------------------------------------------------------------

struct Anchor
{
	TriRef	tri;			// Where the reader stands, in the room they are in.
	QPointF	at;				// The lift door, ladder or stair it is for.
	int		kind;			// kLift, kLadder or kStairs.
};

struct Spot
{
	int		deck;
	QPointF	mid;			// On the wall.
	QPointF	inward;			// Into the room.
	double	width;
};

// The free walls of the reader's room within 'reach' feet of 'near' (every
// wall of the room for a reach of 0), long enough for a panel 'width' feet
// wide, clear of the panels placed; ordered by 'score' (lower first,
// distance from 'near' when none is given).
QList<Spot> FindWalls(const TriPlan& plan, const ShipWalk& walk, const TriRef& start, const QPointF& towards, double width,
		const QList<Spot>& taken, double reach, const std::function<double(const Spot&)>& score = nullptr)
{
	const int room = plan.Room(start);
	QSet<qint64> seen;
	QList<TriRef> todo;
	todo << start;
	seen << walk.Key(start);
	QList<QPair<double, Spot> > found;
	while(!todo.isEmpty())
	{
		const TriRef t = todo.takeFirst();
		for(int e = 0; e < 3; ++e)
		{
			const TriRef across = plan.Across(t, e);
			const bool wall = !plan.Valid(across) || plan.Room(across) != room;
			if(!wall)
			{
				const QPointF d = plan.TriCentre(across) - towards;
				if(!seen.contains(walk.Key(across)) && (reach <= 0 || QPointF::dotProduct(d, d) <= reach * reach))
				{
					seen << walk.Key(across);
					todo << across;
				}
				continue;
			}
			if(e == 0 && plan.Valid(across) && walk.DoorBetween(t, across))
				continue;
			if(plan.WindowAt(t.deck, t.cx, t.cy, t.k, e) >= 0)
				continue;
			if(plan.Valid(across) && plan.WindowAt(across.deck, across.cx, across.cy, across.k, e) >= 0)
				continue;
			QPointF a, b;
			plan.EdgeEnds(t, e, a, b);
			const QPointF ab = b - a;
			const double len = std::sqrt(QPointF::dotProduct(ab, ab));
			if(len < width + .3)
				continue;
			const QPointF mid = (a + b) / 2, dir = ab / len;
			QPointF in(-dir.y(), dir.x());
			if(QPointF::dotProduct(in, plan.TriCentre(t) - mid) < 0)
				in = -in;
			bool clear = true;
			for(const Spot& s : taken)
			{
				const QPointF d = s.mid - mid;
				clear = clear && !(s.deck == t.deck && std::sqrt(QPointF::dotProduct(d, d)) < (s.width + width) / 2 + .3);
			}
			if(!clear)
				continue;
			const Spot spot{ t.deck, mid, in, width };
			const QPointF d = mid - towards;
			found << qMakePair(score ? score(spot) : QPointF::dotProduct(d, d), spot);
		}
	}
	std::stable_sort(found.begin(), found.end(), [](const QPair<double, Spot>& x, const QPair<double, Spot>& y) {
		return x.first < y.first; });
	QList<Spot> spots;
	for(const auto& f : found)
		spots << f.second;
	return spots;
}

//-- Holographic displays (#28) ------------------------------------------------------------------------------------------

// (Six tiles of 126 pixels: four of those fill a page of the atlas.)
const int kHoloW = 378, kHoloH = 252;

struct Lcg
{
	quint32 s;
	explicit Lcg(quint32 seed) : s(seed * 2654435761u + 12345) {}
	double Next() { s = s * 1664525u + 1013904223u; return (s >> 8) / double(1 << 24); }
};

// Made-up star names for the charts.
const char* const kStarNames[] = { "KESTREL", "ORDAN", "VEYL", "TAMSIN", "HALCYON", "BRAE", "CORVID", "ISOLDE",
		"MERIDA", "PYRE", "SABLE", "THALO", "ASHEN", "QUILL", "RENNA", "DORUM" };

// The ship's name in letters the font has, else "OWN SHIP".
QString DisplayName(const QString& name)
{
	QString out;
	for(const QChar c : name.toUpper())
		out += FindGlyph(c) ? c : QChar(' ');
	out = out.simplified();
	return out.isEmpty() ? QString("OWN SHIP") : out.left(22);
}

// One of six kinds of static picture, laid out as a console screen is: a
// title band, labelled readouts, names and numbers (high-fidelity designs'
// screens are pictures of real-looking data, not abstract shapes). In the
// look's colours, bright on a faint ground: the game multiplies glow by the
// texture, so dark content would not show on a see-through plane.
const int kPlaneKinds = 6;		// As LiveDisplayKinds.

QImage HoloPicture(const SignLook& look, const TriPlan& plan, int kind, int seed)
{
	QImage image(kHoloW, kHoloH, QImage::Format_ARGB32);
	image.fill(QColor(look.holo ? look.panel.red() : 6, look.holo ? look.panel.green() : 24, look.holo ? look.panel.blue() : 36, 70));
	const QColor line = look.pills ? kPillColours[kind % 4] : look.accent.lighter(130);
	const QColor bright = look.pills ? QColor(255, 220, 180) : look.ink;
	const QColor dim(line.red(), line.green(), line.blue(), 150);
	const QColor faint(line.red(), line.green(), line.blue(), 70);
	const QColor alert(255, 110, 70);
	Lcg rng(quint32(seed * 7 + kind));
	auto text = [&](double x, double y, const QString& t, double cap, const QColor& c, double most = 0) {
		DrawText(image, x, y, t, c, cap, most);
	};
	auto number = [&](double lo, double hi, int places) {
		return QString::number(lo + rng.Next() * (hi - lo), 'f', places);
	};
	QPainter p(&image);
	p.setRenderHint(QPainter::Antialiasing, true);
	// The frame: corner ticks, and a title band across the top.
	p.setPen(QPen(line, 2.5));
	for(const QPointF& c : { QPointF(3, 3), QPointF(kHoloW - 3, 3), QPointF(3, kHoloH - 3), QPointF(kHoloW - 3, kHoloH - 3) })
	{
		const double sx = c.x() < kHoloW / 2 ? 1 : -1, sy = c.y() < kHoloH / 2 ? 1 : -1;
		p.drawLine(c, c + QPointF(22 * sx, 0));
		p.drawLine(c, c + QPointF(0, 22 * sy));
	}
	p.setPen(Qt::NoPen);
	p.setBrush(faint);
	p.drawRect(QRectF(10, 10, kHoloW - 20, 24));
	p.setBrush(line);
	p.drawRect(QRectF(10, 33, kHoloW - 20, 1.5));
	const QString titles[] = { "STELLAR CARTOGRAPHY", DisplayName(plan.name), "SENSOR PLOT", "SYSTEMS STATUS",
			"SUBSPACE TELEMETRY", "DAMAGE CONTROL" };
	p.end();
	text(18, 15, titles[kind % kPlaneKinds], 13, bright, kHoloW - 140);
	text(kHoloW - 18 - TextWidth(QString("%1 / %2").arg(kind % kPlaneKinds + 1, 2, 10, QChar('0')).arg(kPlaneKinds, 2, 10, QChar('0')), 10), 17,
			QString("%1 / %2").arg(kind % kPlaneKinds + 1, 2, 10, QChar('0')).arg(kPlaneKinds, 2, 10, QChar('0')), 10, dim);
	p.begin(&image);
	p.setRenderHint(QPainter::Antialiasing, true);
	const QRectF body(14, 44, kHoloW - 28, kHoloH - 58);
	QList<QPair<QPointF, QString> > labels;		// Lettered after the painting, at these points.
	switch(kind % kPlaneKinds)
	{
	case 0:		// A star chart: named systems on orbit rings, the routes between them.
	{
		const QPointF heart(body.center().x() - 24, body.center().y() - 6);		// Clear of the footer.
		p.setBrush(Qt::NoBrush);
		p.setPen(QPen(faint, 1));
		for(int r = 1; r <= 4; ++r)
			p.drawEllipse(heart, r * 36.0, r * 21.0);
		p.setPen(Qt::NoPen);
		for(int i = 0; i < 90; ++i)
		{
			p.setBrush(i % 3 ? faint : dim);
			const double r = .6 + rng.Next() * .9;
			p.drawEllipse(QPointF(body.left() + rng.Next() * body.width(), body.top() + rng.Next() * body.height()), r, r);
		}
		QList<QPointF> stars;
		const int first = int(rng.Next() * 16);
		for(int i = 0; i < 8; ++i)
		{
			const double a = (i + rng.Next() * .6) * 2 * M_PI / 8, r = .35 + rng.Next() * .62;
			stars << heart + QPointF(std::cos(a) * r * 136, std::sin(a) * r * 64);
		}
		stars.prepend(heart);
		p.setPen(QPen(line, 1.6));
		for(int i = 1; i < stars.size(); ++i)
			if(i % 2 == 1)
				p.drawLine(stars.first(), stars.at(i));
			else
				p.drawLine(stars.at(i - 1), stars.at(i));
		p.setPen(QPen(bright, 1.4, Qt::DashLine));
		p.drawLine(stars.at(1), stars.at(stars.size() - 1));
		p.setPen(Qt::NoPen);
		for(int i = 0; i < stars.size(); ++i)
		{
			p.setBrush(i ? bright : alert);
			p.drawEllipse(stars.at(i), i ? 3.2 : 5.0, i ? 3.2 : 5.0);
			labels << qMakePair(stars.at(i) + QPointF(6, 3), QString(kStarNames[(first + i) % 16]));
		}
		// A key at the right.
		const double kx = body.right() - 74;
		for(int i = 0; i < 3; ++i)
		{
			p.setBrush(i == 0 ? alert : i == 1 ? bright : line);
			p.drawRect(QRectF(kx, body.top() + 8 + i * 16, 10, 3));
		}
		labels << qMakePair(QPointF(kx + 15, body.top() + 5), QString("HOME"))
				<< qMakePair(QPointF(kx + 15, body.top() + 21), QString("COURSE"))
				<< qMakePair(QPointF(kx + 15, body.top() + 37), QString("LANES"))
				<< qMakePair(QPointF(body.left() + 4, body.bottom() - 10), QString("SECTOR %1 / LONG RANGE").arg(int(2 + rng.Next() * 40), 2, 10, QChar('0')));
		break;
	}
	case 1:		// The ship itself from above: its hull's cells over all decks, with readouts.
	{
		QSet<qint64> cells;
		int x0 = 1 << 30, y0 = 1 << 30, x1 = -1, y1 = -1;
		for(int deck = 0; deck < plan.Decks(); ++deck)
			for(int cy = 0; cy < plan.Depth(); ++cy)
				for(int cx = 0; cx < plan.Width(); ++cx)
					for(int k = 0; k < 4; ++k)
						if(plan.Hull(TriRef(deck, cx, cy, k)))
						{
							cells << (qint64(cy) << 32 | cx);
							x0 = qMin(x0, cx); y0 = qMin(y0, cy); x1 = qMax(x1, cx); y1 = qMax(y1, cy);
							break;
						}
		const QRectF area(body.left() + 4, body.top() + 6, body.width() - 120, body.height() - 12);
		if(x1 >= 0)
		{
			const double sc = qMin(area.width() / (x1 - x0 + 1), area.height() / (y1 - y0 + 1));
			const double ox = area.center().x() - (x1 - x0 + 1) * sc / 2, oy = area.center().y() + (y1 - y0 + 1) * sc / 2;
			// Solid, cell edges touching (no soft seams between them), and an
			// outline where hull meets space.
			p.setRenderHint(QPainter::Antialiasing, false);
			p.setPen(Qt::NoPen);
			p.setBrush(dim);
			auto cellRect = [&](int cx, int cy) {
				const int l = int(std::floor(ox + (cx - x0) * sc)), r = int(std::floor(ox + (cx - x0 + 1) * sc));
				const int t = int(std::floor(oy - (cy - y0 + 1) * sc)), b = int(std::floor(oy - (cy - y0) * sc));
				return QRect(l, t, qMax(1, r - l), qMax(1, b - t));
			};
			for(qint64 c : cells)
				p.drawRect(cellRect(int(c & 0xffffffff), int(c >> 32)));
			p.setPen(QPen(bright, 1.5));
			for(qint64 c : cells)
			{
				const int cx = int(c & 0xffffffff), cy = int(c >> 32);
				const QRect r = cellRect(cx, cy);
				if(!cells.contains(qint64(cy) << 32 | (cx + 1)))
					p.drawLine(r.right(), r.top(), r.right(), r.bottom());
				if(!cells.contains(qint64(cy) << 32 | (cx - 1)))
					p.drawLine(r.left(), r.top(), r.left(), r.bottom());
				if(!cells.contains(qint64(cy + 1) << 32 | cx))
					p.drawLine(r.left(), r.top(), r.right(), r.top());
				if(!cells.contains(qint64(cy - 1) << 32 | cx))
					p.drawLine(r.left(), r.bottom(), r.right(), r.bottom());
			}
			p.setRenderHint(QPainter::Antialiasing, true);
		}
		// Readouts at the right: the ship's own sizes, then bars.
		const double rx = body.right() - 108;
		const int length = qRound((x1 - x0 + 1) * plan.cellFeet), beam = qRound((y1 - y0 + 1) * plan.cellFeet);
		const QString rows[] = { QString("DECKS %1").arg(plan.Decks()), QString("LENGTH %1").arg(qMax(length, beam)),
				QString("BEAM %1").arg(qMin(length, beam)) };
		for(int i = 0; i < 3; ++i)
			labels << qMakePair(QPointF(rx, body.top() + 6 + i * 20), rows[i]);
		const char* const bars[] = { "HULL", "SHIELDS", "POWER" };
		p.setPen(Qt::NoPen);
		for(int i = 0; i < 3; ++i)
		{
			const double y = body.top() + 86 + i * 34, fill = .55 + rng.Next() * .45;
			labels << qMakePair(QPointF(rx, y), QString(bars[i]));
			p.setBrush(faint);
			p.drawRect(QRectF(rx, y + 15, 96, 6));
			p.setBrush(i == 0 ? bright : line);
			p.drawRect(QRectF(rx, y + 15, 96 * fill, 6));
		}
		break;
	}
	case 2:		// A sensor plot: a grid, range rings, a sweep, labelled contacts.
	{
		const QPointF c(body.left() + 96, body.center().y());
		const double R = qMin(96.0, body.height() / 2 - 2);
		p.setPen(QPen(faint, 1));
		for(double x = body.left(); x <= body.left() + 192; x += 16)
			p.drawLine(QPointF(x, body.top()), QPointF(x, body.bottom()));
		for(double y = body.top(); y <= body.bottom(); y += 16)
			p.drawLine(QPointF(body.left(), y), QPointF(body.left() + 192, y));
		p.setBrush(Qt::NoBrush);
		p.setPen(QPen(line, 1.4));
		for(int r = 1; r <= 4; ++r)
			p.drawEllipse(c, R * r / 4, R * r / 4);
		p.drawLine(c - QPointF(R, 0), c + QPointF(R, 0));
		p.drawLine(c - QPointF(0, R), c + QPointF(0, R));
		// The sweep: a fan fading behind its edge (still, not turning).
		const double sweepAt = -20 - rng.Next() * 50;
		for(int i = 0; i < 12; ++i)
		{
			p.setPen(Qt::NoPen);
			p.setBrush(QColor(line.red(), line.green(), line.blue(), 10 + i * 6));
			p.drawPie(QRectF(c - QPointF(R, R), QSizeF(2 * R, 2 * R)), int((sweepAt - 36 + i * 3) * 16), 3 * 16);
		}
		p.setPen(Qt::NoPen);
		QList<QPointF> contacts;
		for(int i = 0; i < 6; ++i)
		{
			// Apart enough that their names do not run together.
			QPointF at;
			for(int attempt = 0; attempt < 40; ++attempt)
			{
				const double a = rng.Next() * 2 * M_PI, r = (.25 + rng.Next() * .7) * R;
				at = c + QPointF(std::cos(a) * r, std::sin(a) * r);
				bool clear = true;
				for(const QPointF& o : contacts)
					clear = clear && (std::fabs(o.x() - at.x()) > 46 || std::fabs(o.y() - at.y()) > 18);
				if(clear)
					break;
			}
			contacts << at;
			p.setBrush(i < 1 ? alert : bright);
			p.drawConvexPolygon(QPolygonF() << at + QPointF(0, -5) << at + QPointF(5, 4) << at + QPointF(-5, 4));
			labels << qMakePair(at + QPointF(7, -9), QString("C%1").arg(i + 1, 2, 10, QChar('0')));
		}
		const double rx = body.left() + 214;
		const QString rows[] = { QString("RANGE %1").arg(number(40, 400, 0)), QString("BEARING %1").arg(number(0, 359, 0)),
				QString("CONTACTS 06"), QString("HOSTILE 01"), QString("MODE PASSIVE") };
		for(int i = 0; i < 5; ++i)
			labels << qMakePair(QPointF(rx, body.top() + 8 + i * 30), rows[i]);
		break;
	}
	case 3:		// Systems: ring dials with their names and readings, a status list.
	{
		const char* const names[] = { "POWER", "LIFE SUP", "SHIELDS" };
		for(int i = 0; i < 3; ++i)
		{
			const QPointF c(body.left() + 56 + i * 118, body.top() + 64);
			const double v = .45 + rng.Next() * .55;
			p.setBrush(Qt::NoBrush);
			p.setPen(QPen(faint, 9, Qt::SolidLine, Qt::FlatCap));
			p.drawArc(QRectF(c - QPointF(42, 42), QSizeF(84, 84)), -30 * 16, 240 * 16);
			p.setPen(QPen(i == 2 ? bright : line, 9, Qt::SolidLine, Qt::FlatCap));
			p.drawArc(QRectF(c - QPointF(42, 42), QSizeF(84, 84)), 210 * 16, -int(240 * v * 16));
			const QString pc = QString::number(qRound(v * 100));
			labels << qMakePair(c - QPointF(TextWidth(pc, 18) / 2, 9), pc + "|18")
					<< qMakePair(QPointF(c.x() - TextWidth(names[i], 10) / 2, c.y() + 46), QString(names[i]));
		}
		const char* const systems[] = { "FTL DRIVE", "MANEUVER", "SENSORS", "COMMS" };
		p.setPen(Qt::NoPen);
		for(int i = 0; i < 4; ++i)
		{
			const double x = body.left() + 6 + (i % 2) * 180, y = body.top() + 140 + (i / 2) * 22;
			p.setBrush(i == 3 && rng.Next() < .5 ? alert : line);
			p.drawEllipse(QPointF(x + 4, y + 5), 4, 4);
			labels << qMakePair(QPointF(x + 14, y), QString("%1  %2").arg(systems[i]).arg(i == 3 ? "STANDBY" : "ONLINE"));
		}
		break;
	}
	case 5:		// Damage control: the ship from its side, deck by deck, and its systems, all sound.
	{
		int x0 = 1 << 30, x1 = -1, d0 = 1 << 30, d1 = -1;
		QVector<QSet<int> > hull(plan.Decks());
		for(int deck = 0; deck < plan.Decks(); ++deck)
			for(int cx = 0; cx < plan.Width(); ++cx)
			{
				bool any = false;
				for(int cy = 0; cy < plan.Depth() && !any; ++cy)
					for(int k = 0; k < 4 && !any; ++k)
						any = plan.Hull(TriRef(deck, cx, cy, k));
				if(!any)
					continue;
				hull[deck] << cx;
				x0 = qMin(x0, cx); x1 = qMax(x1, cx); d0 = qMin(d0, deck); d1 = qMax(d1, deck);
			}
		const QRectF area(body.left() + 4, body.top() + 6, body.width() - 130, body.height() - 40);
		if(x1 >= 0)
		{
			const double sc = qMin(area.width() / ((x1 - x0 + 1) * plan.cellFeet), area.height() / ((d1 - d0 + 1) * plan.deckFeet));
			const double w = plan.cellFeet * sc, h = plan.deckFeet * sc;
			const double ox = area.center().x() - (x1 - x0 + 1) * w / 2, oy = area.center().y() + (d1 - d0 + 1) * h / 2;
			p.setRenderHint(QPainter::Antialiasing, false);
			for(int deck = d0; deck <= d1; ++deck)
				for(int cx : hull.at(deck))
				{
					const int l = int(std::floor(ox + (cx - x0) * w)), r = int(std::floor(ox + (cx - x0 + 1) * w));
					const int t = int(std::floor(oy - (deck - d0 + 1) * h)), b = int(std::floor(oy - (deck - d0) * h));
					p.fillRect(QRect(l, t, qMax(1, r - l), qMax(1, b - t)), dim);
					p.setPen(QPen(faint, 1));
					p.drawLine(l, t, r, t);				// The decks,
					p.setPen(QPen(bright, 1.5));		// and the outline.
					if(!hull.at(deck).contains(cx + 1))
						p.drawLine(r, t, r, b);
					if(!hull.at(deck).contains(cx - 1))
						p.drawLine(l, t, l, b);
					if(deck == d1 || !hull.at(deck + 1).contains(cx))
						p.drawLine(l, t, r, t);
					if(deck == d0 || !hull.at(deck - 1).contains(cx))
						p.drawLine(l, b, r, b);
				}
			p.setRenderHint(QPainter::Antialiasing, true);
		}
		const double rx = body.right() - 112;
		const char* const systems[] = { "HULL", "DRIVES", "WEAPONS", "SENSORS", "SHIELDS", "LIFE SUP" };
		p.setPen(Qt::NoPen);
		p.setBrush(line);
		for(int i = 0; i < 6; ++i)
		{
			const double y = body.top() + 10 + i * 26;
			p.drawEllipse(QPointF(rx + 4, y + 5), 4, 4);
			labels << qMakePair(QPointF(rx + 14, y), QString(systems[i]));
		}
		labels << qMakePair(QPointF(body.left() + 4, body.bottom() - 14), QString("NO DAMAGE REPORTED"));
		break;
	}
	default:	// Telemetry: named channels with values and traces; channel levels.
	{
		const char* const channels[] = { "FLUX", "SUBSPACE", "THERMAL" };
		for(int i = 0; i < 3; ++i)
		{
			const double y = body.top() + 4 + i * 64;
			p.setPen(QPen(dim, 1));
			p.drawLine(QPointF(body.left(), y + 58), QPointF(body.left() + 226, y + 58));
			labels << qMakePair(QPointF(body.left() + 2, y + 4), QString(channels[i]))
					<< qMakePair(QPointF(body.left() + 2, y + 24), number(20, 480, 1) + "|18");
			QPolygonF trace;
			double v = rng.Next();
			for(int k = 0; k <= 24; ++k)
			{
				v = qBound(0.0, v + (rng.Next() - .5) * .55, 1.0);
				trace << QPointF(body.left() + 96 + k * 5.2, y + 50 - v * 38);
			}
			p.setPen(QPen(i == 1 ? bright : line, 1.8));
			p.drawPolyline(trace);
		}
		// Channel levels at the right, in blocks.
		const double rx = body.left() + 244;
		p.setPen(Qt::NoPen);
		for(int ch = 0; ch < 8; ++ch)
		{
			const double y = body.top() + 6 + ch * 23;
			labels << qMakePair(QPointF(rx, y), QString("CH%1").arg(ch + 1, 2, 10, QChar('0')));
			const int lit = 3 + int(rng.Next() * 6);
			for(int b = 0; b < 8; ++b)
			{
				p.setBrush(b < lit ? (b == 7 ? alert : line) : faint);
				p.drawRect(QRectF(rx + 38 + b * 10, y + 1, 7, 9));
			}
		}
		break;
	}
	}
	p.end();
	// Lettering: a "|n" at the end of a label sets its capital height.
	for(const auto& l : labels)
	{
		QString t = l.second;
		double cap = 10;
		const int bar = t.lastIndexOf('|');
		if(bar > 0)
		{
			cap = t.mid(bar + 1).toDouble();
			t = t.left(bar);
		}
		text(l.first.x(), l.first.y(), t, cap, bright, kHoloW - 8 - l.first.x());
	}
	return image;
}

// The boxes of the parts already in the design (furniture, screens, doors,
// lights), in design space, to keep panels clear of them.
QList<QPair<AuPoint, AuPoint> > PartBoxes(const AuDesign& design)
{
	QList<QPair<AuPoint, AuPoint> > boxes;
	for(AuScParts::const_iterator it = design.Parts().constBegin(); it != design.Parts().constEnd(); ++it)
	{
		const AuScPart* part = it.value();
		if(!part || part->IsHullMesh() || part->IsRoomVoid() || part->IsHullVoid() || part->IsPath() || part->IsBarrier()
				|| part->Type() == AuScPart::Part_Room)
			continue;
		QSet<quint32> ids;
		part->VertexIds(ids);
		if(ids.isEmpty())
			continue;
		AuPoint mn(1e30, 1e30, 1e30), mx(-1e30, -1e30, -1e30);
		for(quint32 id : ids)
		{
			const AuPoint p = part->VertexLoc(id);
			mn = mn.Min(p);
			mx = mx.Max(p);
		}
		// Flat parts (the game's screens, decals) given some depth: the
		// clearance test keeps a small margin on every side, and a box with
		// no depth slipped through it, so holographic displays and signs
		// went up in front of the bridge's status displays.
		for(double AuPoint::* axis : { &AuPoint::x, &AuPoint::y, &AuPoint::z })
			if(mx.*axis - mn.*axis < .1)
			{
				const double mid = (mx.*axis + mn.*axis) / 2;
				mn.*axis = mid - .08;
				mx.*axis = mid + .08;
			}
		boxes << qMakePair(mn, mx);
	}
	return boxes;
}

//-- The atlas -------------------------------------------------------------------------------------------------------------

// The pictures on pages, one texture slot each. The game (client 2.0.9.1)
// shrinks a texture bigger than 256 pixels when it loads the design, so one big
// sheet came out blurred (the user, 2026-12-27): a page is no bigger than that.
// A picture wider than a page is cut into tiles, plain stretches of a sign
// row become one column drawn out, and tiles that are alike (an arrow, a
// name, a row's end) are kept once. Each has a pixel round it of what is
// beside it in its picture, so that no seam shows.
struct Atlas
{
	struct Piece
	{
		QRectF	at;				// Its place in the picture, 0 to 1, y down.
		int		tile;
	};
	struct Tile
	{
		QImage	image;			// With the pixel round it.
		int		page = 0;
		QPoint	pos;
	};
	QList<QImage>	pictures;
	QHash<QString, int> byKey;
	QList<QList<Piece> > pieces;		// Of each picture.
	QList<Tile>		tiles;
	QList<QImage>	pages;
	double			scale = 1;			// Less than 1: made smaller, for want of slots.

	int Add(const QString& key, const std::function<QImage()>& make)
	{
		const auto it = byKey.constFind(key);
		if(it != byKey.constEnd())
			return *it;
		pictures << make();
		byKey.insert(key, pictures.size() - 1);
		return pictures.size() - 1;
	}

	void Cut(const QImage& p, int side, QHash<QByteArray, int>& known)
	{
		QList<Piece> list;
		const int w = p.width(), h = p.height();
		auto add = [&](int x, int y, int tw, int th, int drawnW) {
			QImage t(tw + 2, th + 2, QImage::Format_ARGB32);
			for(int ty = 0; ty < th + 2; ++ty)
			{
				const QRgb* from = reinterpret_cast<const QRgb*>(p.constScanLine(qBound(0, y + ty - 1, h - 1)));
				QRgb* to = reinterpret_cast<QRgb*>(t.scanLine(ty));
				for(int tx = 0; tx < tw + 2; ++tx)
					to[tx] = from[drawnW > tw ? x : qBound(0, x + tx - 1, w - 1)];
			}
			QByteArray bits = QByteArray::number(tw) + ':';
			bits.append(reinterpret_cast<const char*>(t.constBits()), int(t.sizeInBytes()));
			int tile = known.value(bits, -1);
			if(tile < 0)
			{
				tile = tiles.size();
				Tile made;
				made.image = t;
				tiles << made;
				known.insert(bits, tile);
			}
			list << Piece{ QRectF(double(x) / w, double(y) / h, double(drawnW) / w, double(th) / h), tile };
		};
		// Across a sign row: where its columns are all alike for a while, one of them.
		QList<QPair<int, int> > plain;
		if(h <= 64 && w > 64)
			for(int x = 0; x < w;)
			{
				int x1 = x + 1;
				auto same = [&](int c) {
					for(int y = 0; y < h; ++y)
						if(p.pixel(c, y) != p.pixel(x, y))
							return false;
					return true;
				};
				while(x1 < w && same(x1))
					++x1;
				// (And the gap after the arrow, so that each name is kept once
				// and not once for each way it can lie.)
				if(x1 - x >= 24 || (x1 - x >= w / 50 && x > w / 12 && x < w / 6 && plain.isEmpty()))
					plain << qMakePair(x, x1);
				x = x1;
			}
		plain << qMakePair(w, w);
		const int most = side - 2, tile = w > most || h > most ? (h > 64 ? side / 2 - 2 : most) : most;
		int x = 0;
		for(const QPair<int, int>& run : plain)
		{
			for(; x < run.first; x += qMin(tile, run.first - x))
				for(int y = 0; y < h; y += tile)
					add(x, y, qMin(tile, run.first - x), qMin(tile, h - y), qMin(tile, run.first - x));
			if(run.second > run.first)
				add(run.first, 0, 1, h, run.second - run.first);
			x = run.second;
		}
		pieces << list;
	}

	// On shelves, the tallest first. How many pages that takes.
	int Place(int side)
	{
		struct Shelf { int page, y, h, x; };
		QList<Shelf> shelves;
		QList<int> used, order;
		for(int i = 0; i < tiles.size(); ++i)
			order << i;
		std::stable_sort(order.begin(), order.end(), [&](int a, int b) {
			const QSize x = tiles.at(a).image.size(), y = tiles.at(b).image.size();
			return x.height() != y.height() ? x.height() > y.height() : x.width() > y.width(); });
		for(int i : order)
		{
			const QSize z = tiles.at(i).image.size();
			int on = -1;
			for(int k = 0; k < shelves.size() && on < 0; ++k)
				if(z.height() <= shelves.at(k).h && shelves.at(k).x + z.width() <= side)
					on = k;
			if(on < 0)
			{
				int page = 0;
				while(page < used.size() && used.at(page) + z.height() > side)
					++page;
				if(page == used.size())
					used << 0;
				shelves << Shelf{ page, used.at(page), z.height(), 0 };
				used[page] += z.height();
				on = shelves.size() - 1;
			}
			tiles[i].page = shelves.at(on).page;
			tiles[i].pos = QPoint(shelves.at(on).x, shelves.at(on).y);
			shelves[on].x += z.width();
		}
		return used.size();
	}

	// Onto at most 'most' pages of 'side' pixels; smaller where they do not fit.
	void Pack(int side, int most)
	{
		int count = 0;
		for(double s : { 1.0, .9, .8, .7, .6, .5, .42, .35, .28, .22, .16 })
		{
			scale = s;
			tiles.clear();
			pieces.clear();
			QHash<QByteArray, int> known;
			for(const QImage& p : pictures)
				Cut(s < 1 ? p.scaled(qMax(4, qRound(p.width() * s)), qMax(4, qRound(p.height() * s)), Qt::IgnoreAspectRatio,
						Qt::SmoothTransformation).convertToFormat(QImage::Format_ARGB32) : p, side, known);
			count = Place(side);
			if(count <= most)
				break;
		}
		pages.clear();
		for(int i = 0; i < count; ++i)
		{
			QImage page(side, side, QImage::Format_ARGB32);
			page.fill(Qt::transparent);
			QPainter p(&page);
			p.setCompositionMode(QPainter::CompositionMode_Source);
			for(const Tile& t : tiles)
				if(t.page == i)
					p.drawImage(t.pos, t.image);
			p.end();
			// No taller than what is on it.
			int bottom = 4;
			for(const Tile& t : tiles)
				if(t.page == i)
					bottom = qMax(bottom, t.pos.y() + t.image.height());
			pages << page.copy(0, 0, side, qMin(side, (bottom + 3) / 4 * 4));
		}
	}
	// Texture coordinates in a tile, fx and fy 0 to 1 across it, y down (v up from the bottom).
	QPointF Uv(const Piece& piece, double fx, double fy) const
	{
		const Tile& t = tiles.at(piece.tile);
		const QImage& page = pages.at(t.page);
		return QPointF((t.pos.x() + 1 + fx * (t.image.width() - 2)) / page.width(),
				1.0 - (t.pos.y() + 1 + fy * (t.image.height() - 2)) / page.height());
	}
	int Page(const Piece& piece) const { return tiles.at(piece.tile).page; }
};

//-- Geometry --------------------------------------------------------------------------------------------------------------

struct Panel
{
	Spot	spot;
	double	bottom;				// Feet over the floor.
	double	height;
	double	off = .04;			// Feet out from the wall (0: hanging, back to back with its twin).
	double	ceiling = 0;		// Hanging: a rod from the panel's top up to this, over the floor.
	// The pictures down the panel, top first, each a band of the panel's
	// height in proportion to its pixels; or one square deck plan.
	QList<int> rows;
	int		plan = -1;
	// Deck plans: the plan point at the panel's middle, the plan axes along
	// the panel's right and up, and feet of plan to half the panel.
	QPointF	planCentre, planRight, planUp;
	double	planHalf = 1;
	QPointF	marker;				// Where the reader stands, in plan space.
	bool	holoPlane = false;	// A holographic display (#28): see-through, over an emitter on the wall.
	bool	free = false;		// Placed by hand, on a surface of any slope: 'bottom' is from 'middle', in the design's own axes.
	AuPoint	middle, along, above, out;
	bool	view = false;		// A viewscreen: solid, without an emitter.
	bool	post = false;		// Outdoors: a hull part on a post, 'bottom' over the ground at 'groundZ' (plan space).
	double	groundZ = 0;
	int		picture = -1;		// Its picture.
	int		live = 0;			// What a hook in the client may draw there (livedisplay.h), as the picture's kind.
};

// A hologram pad on the floor (TriPlan::holoMap): square, its middle in plan space.
struct HoloPad
{
	int		deck;
	QPointF	at;
	double	size;			// Feet, the picture's side; the rim is outside it.
	int		kind;			// Of LiveHologramKinds.
	int		picture;
	double	stand;			// Feet: how high the table's top it is on is; 0: on the floor.
	double	lift;			// Feet: a floating hologram's middle over the pad; 0: it stands on it.
};
const double kTableHigh = TriPlan::kHoloTableFeet, kTableTop = .3;
const double kPadRim = .15, kPadHigh = .1;

// What a pad shows without a hook: rings and a cross, solid and dark.
QImage PadPicture(const SignLook& look, int kind)
{
	const int n = 126;
	QImage image(n, n, QImage::Format_ARGB32);
	image.fill(QColor(8, 14, 22));
	QPainter p(&image);
	p.setRenderHint(QPainter::Antialiasing, true);
	const QPointF c(n / 2.0, n / 2.0);
	p.setPen(QPen(look.accent, 2.5));
	p.drawEllipse(c, 56, 56);
	p.setPen(QPen(Mix(look.accent, QColor(8, 14, 22), .5), 1.5));
	p.drawEllipse(c, 40, 40);
	p.drawEllipse(c, 22, 22);
	if(kind == 0)			// The star map: a cross along the ship's axes.
	{
		p.drawLine(c - QPointF(56, 0), c + QPointF(56, 0));
		p.drawLine(c - QPointF(0, 56), c + QPointF(0, 56));
	}
	else if(kind == 2)		// Damage: a ship's outline, its nose fore.
	{
		p.setPen(QPen(look.ink, 2));
		p.drawConvexPolygon(QPolygonF() << c + QPointF(0, -34) << c + QPointF(11, -12) << c + QPointF(11, 20)
				<< c + QPointF(20, 32) << c + QPointF(-20, 32) << c + QPointF(-11, 20) << c + QPointF(-11, -12));
	}
	else					// Sensors: ticks all round.
		for(int i = 0; i < 24; ++i)
		{
			const QPointF d(std::cos(i * M_PI / 12), std::sin(i * M_PI / 12));
			p.drawLine(c + d * 46, c + d * 56);
		}
	p.setPen(Qt::NoPen);
	p.setBrush(look.ink);
	p.drawEllipse(c, 4, 4);
	return image;
}

bool IsHallType(const QString& type)
{
	return type.compare("Hall", Qt::CaseInsensitive) == 0 || type.contains("Corridor", Qt::CaseInsensitive)
			|| type.contains("Hallway", Qt::CaseInsensitive);
}

}	// namespace

QImage ViewscreenPicture(double aspect)
{
	const int w = aspect > 1.5 ? 252 : 504, h = qBound(63, qRound(w * aspect), 504);
	QImage image(w, h, QImage::Format_ARGB32);
	image.fill(QColor(4, 6, 14));
	QPainter p(&image);
	p.setRenderHint(QPainter::Antialiasing, true);
	quint32 seed = 7;
	auto next = [&seed]() { seed = seed * 1664525u + 1013904223u; return (seed >> 8) / double(1 << 24); };
	for(int i = 0; i < w * h / 700; ++i)
	{
		const double x = next() * w, y = next() * h, bright = next(), r = .5 + bright * bright * 1.1;
		p.setPen(Qt::NoPen);
		p.setBrush(QColor::fromHsvF(next() < .5 ? .6 : .1, .25 * next(), .45 + .55 * bright));
		p.drawEllipse(QPointF(x, y), r, r);
	}
	return image;
}

QImage LiveDisplayPicture(const TriPlan& plan, int kind)
{
	return HoloPicture(LookFor(plan), plan, kind, kind);
}

WayfindingResult AddWayfinding(AuDesign& design, const TriPlan& plan, const AuMatrix4x4& turn, const AuPoint& shift,
		const QList<int>& slotsFree, int side,
		const std::function<double(int, double, double)>& standAt)
{
	WayfindingResult result;
	const bool holo = plan.holoDisplays == "few" || plan.holoDisplays == "many";
	const bool own = !plan.displays.isEmpty();		// Placed by hand.
	const bool pads = plan.holoMap != "none" || !plan.holos.isEmpty();
	if(!plan.directionSigns && !plan.deckPlans && !holo && !pads && !own && plan.labels.isEmpty())
		return result;
	const SignLook look = LookFor(plan);
	auto toDesign = [&](int deck, const QPointF& w, double up) {
		return turn.Project(AuPoint(w.x(), w.y(), plan.DeckFloor(deck) + plan.floorFeet / 2 + up)) + shift;
	};
	auto dirToDesign = [&](const QPointF& d) { return turn.Project(AuPoint(d.x(), d.y(), 0)) - turn.Project(AuPoint(0, 0, 0)); };
	// Clear of what is on the walls already: the box from the wall out past
	// the panel's face must not run into another part.
	QList<QPair<AuPoint, AuPoint> > partBoxes = PartBoxes(design);
	// The displays placed by hand, where they were put: the rest keeps clear of them.
	QList<Panel> ownDisplays;
	for(const PlanDisplay& d : plan.displays)
	{
		const int kind = PlacedDisplayKinds().indexOf(d.kind);
		if(d.skip || kind < 0)
			continue;
		if(plan.DisplayRoom(d) < 0)
		{
			result.notes << QString("Holographic display on deck %1: there is no room where it was placed any more, so it was left out.").arg(d.deck + 1);
			continue;
		}
		const DisplayPlane plane = plan.PlaneOf(d);
		Panel panel;
		panel.view = d.kind == LiveViewKind;
		panel.spot.deck = plane.deck;
		panel.spot.width = plane.width;
		panel.holoPlane = true;
		panel.free = true;
		panel.off = plane.off;
		panel.height = plane.height;
		panel.bottom = -panel.height / 2;
		panel.live = kind;
		panel.middle = toDesign(plane.deck, plan.CellPointToWorld(plane.x, plane.y), plane.z);
		panel.out = turn.ProjectVector(AuPoint(d.nx, d.ny, d.nz));
		// Its up as a client takes it (livedisplay.h): the design's, of a level one the fore.
		const AuPoint z = std::fabs(panel.out.z) > .99 ? AuPoint(0, 1, 0) : AuPoint(0, 0, 1);
		panel.above = z - panel.out * z.Dot(panel.out);
		panel.above = panel.above * (1 / std::sqrt(panel.above.Dot(panel.above)));
		panel.along = panel.above.Cross(panel.out);
		AuPoint mn(1e30, 1e30, 1e30), mx(-1e30, -1e30, -1e30);
		for(double x : { -plane.width / 2, plane.width / 2 })
			for(double y : { panel.bottom - (panel.view ? 0 : .35), panel.height / 2 })
				for(double o : { .02, panel.off + .05 })
				{
					const AuPoint p = panel.middle + panel.along * x + panel.above * y + panel.out * o;
					mn = mn.Min(p);
					mx = mx.Max(p);
				}
		partBoxes << qMakePair(mn, mx);
		ownDisplays << panel;
	}
	auto blocked = [&](const Spot& s, double bottom, double height, double out) {
		const QPointF along(-s.inward.y(), s.inward.x());
		AuPoint mn(1e30, 1e30, 1e30), mx(-1e30, -1e30, -1e30);
		for(double x : { -s.width / 2, s.width / 2 })
			for(double o : { .02, out })
				for(double z : { bottom, bottom + height })
				{
					const AuPoint p = toDesign(s.deck, s.mid + along * x + s.inward * o, z);
					mn = mn.Min(p);
					mx = mx.Max(p);
				}
		const double m = .03;
		for(const auto& b : partBoxes)
			if(mn.x + m < b.second.x && mx.x - m > b.first.x && mn.y + m < b.second.y && mx.y - m > b.first.y
					&& mn.z + m < b.second.z && mx.z - m > b.first.z)
				return true;
		return false;
	};
	auto firstClear = [&](const QList<Spot>& spots, double bottom, double height, double out, Spot& chosen) {
		for(const Spot& sp : spots)
			if(!blocked(sp, bottom, height, out))
			{
				chosen = sp;
				return true;
			}
		return false;
	};
	const QList<Destination>& destinations = Destinations();
	const ShipWalk walk(plan);

	// The places, deck by deck.
	QMap<int, QList<Anchor> > anchors;
	auto addAnchor = [&](const TriRef& t, const QPointF& at, int kind) {
		if(walk.Node(t) < 0 || IsLiftRoomType(plan.rooms.at(plan.Room(t)).type))
			return;
		for(const Anchor& a : anchors[t.deck])
		{
			const QPointF d = a.at - at;
			if(QPointF::dotProduct(d, d) < plan.cellFeet * plan.cellFeet * 2.5)
				return;		// A wide door, or a ladder by a lift: one place.
		}
		anchors[t.deck] << Anchor{ t, at, kind };
	};
	// (Not where a ladder only passes through: two cells and no door.)
	QSet<qint64> doored;
	for(const PlanDoor& door : plan.doors)
	{
		const TriRef a(door.deck, door.cx, door.cy, door.side);
		for(const TriRef& t : { a, plan.Across(a, 0) })
			if(plan.Valid(t) && plan.Room(t) >= 0)
				doored << qint64(plan.Room(t)) * 1000 + t.deck;
	}
	QHash<qint64, int> roomSize;
	for(const TriRef& t : walk.nodes)
		++roomSize[qint64(plan.Room(t)) * 1000 + t.deck];
	auto passing = [&](int deck, int cx, int cy) {
		const qint64 key = qint64(plan.CellRoom(deck, cx, cy)) * 1000 + deck;
		return !doored.contains(key) && roomSize.value(key) <= 8;
	};
	auto cellAnchor = [&](int deck, int cx, int cy, int kind) {
		if(kind == kLadder && passing(deck, cx, cy))
			return;
		for(int k = 0; k < 4; ++k)
			if(walk.Node(TriRef(deck, cx, cy, k)) >= 0)
			{
				addAnchor(TriRef(deck, cx, cy, k), plan.CellCentre(cx, cy), kind);
				return;
			}
	};
	for(const PlanDoor& door : plan.doors)
	{
		const TriRef a(door.deck, door.cx, door.cy, door.side);
		const TriRef b = plan.Across(a, 0);
		if(walk.Node(a) < 0 || walk.Node(b) < 0)
			continue;
		const bool liftA = IsLiftRoomType(plan.rooms.at(plan.Room(a)).type);
		const bool liftB = IsLiftRoomType(plan.rooms.at(plan.Room(b)).type);
		if(liftA == liftB)
			continue;
		QPointF e0, e1;
		plan.EdgeEnds(a, 0, e0, e1);
		addAnchor(liftA ? b : a, (e0 + e1) / 2, kLift);
	}
	for(const PlanLadder& ladder : plan.ladders)
		if(!ladder.skip)
		{
			cellAnchor(ladder.deck, ladder.cx, ladder.cy, kLadder);
			cellAnchor(ladder.deck + 1, ladder.cx, ladder.cy, kLadder);
		}
	for(const PlanStair& stair : plan.stairs)
		if(!stair.skip)
		{
			int cx, cy;
			plan.StairCell(stair, 0, cx, cy, 0);
			cellAnchor(stair.deck, cx, cy, kStairs);
			plan.StairCell(stair, plan.StairCells(stair), cx, cy, 0);
			cellAnchor(stair.deck + 1, cx, cy, kStairs);
		}

	// Where the halls branch: a hall cell with hall on three or four sides
	// and hardly any on its corners (a narrow hall's T or crossing), not by
	// a place that has a sign already, nor by another branch.
	struct Junction { TriRef tri; QPointF at; bool alongX; };
	QMap<int, QList<Junction> > junctions;
	if(plan.directionSigns)
		for(int deck = 0; deck < plan.Decks(); ++deck)
			for(int cy = 0; cy < plan.Depth(); ++cy)
				for(int cx = 0; cx < plan.Width(); ++cx)
				{
					const int room = plan.CellRoom(deck, cx, cy);
					if(room < 0 || !IsHallType(plan.rooms.at(room).type))
						continue;
					auto in = [&](int x, int y) {
						return x >= 0 && y >= 0 && x < plan.Width() && y < plan.Depth() && plan.CellRoom(deck, x, y) == room;
					};
					const bool e = in(cx + 1, cy), w = in(cx - 1, cy), n = in(cx, cy + 1), so = in(cx, cy - 1);
					const int sides = int(e) + int(w) + int(n) + int(so);
					const int corners = int(in(cx + 1, cy + 1)) + int(in(cx - 1, cy + 1)) + int(in(cx + 1, cy - 1)) + int(in(cx - 1, cy - 1));
					if(sides < 3 || corners > 1)
						continue;
					const QPointF at = plan.CellCentre(cx, cy);
					bool crowded = false;
					const double apart = plan.cellFeet * 3;
					for(const Anchor& a : anchors.value(deck))
						crowded = crowded || QPointF::dotProduct(a.at - at, a.at - at) < apart * apart;
					for(const Junction& j : junctions.value(deck))
						crowded = crowded || QPointF::dotProduct(j.at - at, j.at - at) < apart * apart;
					if(crowded)
						continue;
					TriRef tri;
					for(int k = 0; k < 4; ++k)
						if(walk.Node(TriRef(deck, cx, cy, k)) >= 0)
						{
							tri = TriRef(deck, cx, cy, k);
							break;
						}
					if(walk.Node(tri) < 0)
						continue;
					junctions[deck] << Junction{ tri, at, e && w };
				}
	if(anchors.isEmpty() && junctions.isEmpty())
	{
		if(!holo && !pads && plan.labels.isEmpty())
		{
			result.notes << "Wayfinding: no lift doors, ladders, stairs or branching halls to put signs by.";
			return result;
		}
	}

	// Each destination's walking distances over the whole ship.
	QMap<int, std::vector<float> > fields;
	if(plan.directionSigns)
	{
		QHash<int, QList<int> > targets;
		for(int i = 0; i < walk.nodes.size(); ++i)
		{
			const int d = DestinationOfType(plan.rooms.at(plan.Room(walk.nodes.at(i))).type);
			if(d >= 0)
				targets[d] << i;
		}
		auto cellTargets = [&](int deck, int cx, int cy, int d) {
			for(int k = 0; k < 4; ++k)
			{
				const int n = walk.Node(TriRef(deck, cx, cy, k));
				if(n >= 0)
					targets[d] << n;
			}
		};
		// The ways out: a door from a room to the outside.
		for(const PlanDoor& door : plan.doors)
		{
			const TriRef a(door.deck, door.cx, door.cy, door.side);
			const TriRef b = plan.Across(a, 0);
			const int na = walk.Node(a), nb = walk.Node(b);
			if((na >= 0) != (nb >= 0) && (!plan.Valid(b) || plan.Room(b) < 0 || na < 0))
				targets[kExit] << (na >= 0 ? na : nb);
		}
		for(const PlanLadder& ladder : plan.ladders)
			if(!ladder.skip)
			{
				cellTargets(ladder.deck, ladder.cx, ladder.cy, kLadder);
				cellTargets(ladder.deck + 1, ladder.cx, ladder.cy, kLadder);
			}
		for(const PlanStair& stair : plan.stairs)
			if(!stair.skip)
			{
				int cx, cy;
				plan.StairCell(stair, 0, cx, cy, 0);
				cellTargets(stair.deck, cx, cy, kStairs);
				plan.StairCell(stair, plan.StairCells(stair), cx, cy, 0);
				cellTargets(stair.deck + 1, cx, cy, kStairs);
			}
		for(auto ti = targets.constBegin(); ti != targets.constEnd(); ++ti)
			fields.insert(ti.key(), walk.Field(ti.value()));
	}

	// The rows of a sign at node 'from', read by someone facing 'facing' from
	// 'eye': this deck's places, nearest first, then those on other decks, the
	// highest first, each with its deck and whether that is up or down.
	// 'wall': on a wall by the lift or the ladder at 'by', so nobody can walk
	// straight on; there a way that starts with that very lift or ladder is
	// the way up or down and no arrow to walk along.
	auto signRows = [&](Atlas& atlas, int from, const QPointF& eye, const QPointF& facing, int skipKind, int most, bool wall, const QPointF& by) {
		const int deck = walk.nodes.at(from).deck;
		const QPointF right(facing.y(), -facing.x());
		const int own = DestinationOfType(plan.rooms.at(plan.Room(walk.nodes.at(from))).type);
		struct Row { double dist; int d; int arrow; int endDeck; };
		QList<Row> here, other;
		for(auto fi = fields.constBegin(); fi != fields.constEnd(); ++fi)
		{
			const int d = fi.key();
			if(d == skipKind || d == own)
				continue;
			const float there = fi.value()[size_t(from)];
			if(there > 1e29f || there < plan.cellFeet)
				continue;
			int endDeck = deck;
			const QPointF to = walk.Towards(fi.value(), from, plan.cellFeet * 2.5, endDeck), way = to - eye;
			if(endDeck != deck && (d == kLift || d == kLadder || d == kStairs))
				continue;		// Those only on their own deck.
			const double len = std::sqrt(QPointF::dotProduct(way, way));
			Arrow arrow = ARROW_Ahead;
			const QPointF off = to - by;
			if(wall && endDeck != deck && QPointF::dotProduct(off, off) < plan.cellFeet * plan.cellFeet * 2.6)
				arrow = endDeck > deck ? ARROW_LevelUp : ARROW_LevelDown;
			else if(len > 1e-6)
			{
				const double r = QPointF::dotProduct(way, right) / len, back = -QPointF::dotProduct(way, facing) / len;
				if(std::fabs(r) >= (wall ? .25 : .4))
					arrow = r > 0 ? ARROW_Right : ARROW_Left;
				else
					arrow = back > 0 || wall ? ARROW_Back : ARROW_Ahead;
			}
			(endDeck != deck ? other : here) << Row{ double(there), d, int(arrow), endDeck };
		}
		auto nearer = [](const Row& a, const Row& b) { return a.dist < b.dist; };
		std::sort(here.begin(), here.end(), nearer);
		// The bridge and engineering are never the ones left out.
		std::sort(other.begin(), other.end(), [](const Row& a, const Row& b) {
			return (a.d < 2) != (b.d < 2) ? a.d < 2 : a.dist < b.dist; });
		// Some of each where there are more than fit.
		const int others = qMin(other.size(), qMax(most - here.size(), (most + 1) / 2));
		here = here.mid(0, most - others);
		other = other.mid(0, others);
		std::stable_sort(other.begin(), other.end(), [](const Row& a, const Row& b) { return a.endDeck > b.endDeck; });
		QList<int> rows;
		for(const Row& f : here + other)
		{
			const QString label = f.d == kExit && !plan.IsBuilding() ? QString("AIRLOCK") : destinations.at(f.d).label;
			const int level = f.endDeck > deck ? 1 : f.endDeck < deck ? -1 : 0;
			if(wall && level != 0 && rows.size() == here.size())
				rows << atlas.Add("other", [&] {
					return HeadingPicture(look, plan.IsBuilding() ? "OTHER FLOORS" : "OTHER DECKS"); });
			rows << atlas.Add(QString("row:%1:%2:%3").arg(label).arg(f.arrow).arg(level * (f.endDeck + 1)), [&] {
				return RowPicture(look, label, Arrow(f.arrow), f.d, level, f.endDeck + 1); });
		}
		return rows;
	};

	Atlas atlas;
	const int marker = atlas.Add("marker", [] { return MarkerPicture(); });
	QList<Panel> panels;
	QList<Spot> taken;
	// Wall signs are read up close, by the lift or the ladder; hall signs from
	// down the hall, so they are as wide as the hall leaves room for and their
	// letters bigger (high-fidelity designs letter their signs far bigger
	// than a small wall plate).
	const double signWidth = 3.4, planSide = 1.9, rowFeet = signWidth * kRowH / kRowW;
	const double hallSignWidth = qMin(4.6, plan.cellFeet - 1.2);		// Clear of the hall's walls.
	int hanging = 0;
	QSet<int> decks;
	for(auto it = anchors.constBegin(); it != anchors.constEnd(); ++it)
		decks << it.key();
	for(auto it = junctions.constBegin(); it != junctions.constEnd(); ++it)
		decks << it.key();
	// The bridges, for the holographic displays.
	QMap<int, QList<TriRef> > bridges;		// A triangle of each bridge room on a deck.
	if(holo || pads)
	{
		QSet<qint64> seenRooms;
		for(const TriRef& t : walk.nodes)
		{
			const int r = plan.Room(t);
			if(plan.rooms.at(r).type.compare("Bridge", Qt::CaseInsensitive) != 0 || seenRooms.contains(qint64(r) * 1000 + t.deck))
				continue;
			seenRooms << qint64(r) * 1000 + t.deck;
			bridges[t.deck] << t;
			decks << t.deck;
		}
	}
	QList<int> deckList = decks.values();
	std::sort(deckList.begin(), deckList.end());
	for(const int deck : deckList)
	{
		// Signs and displays hang where people read them, whatever the ceiling
		// (the user, 2026-12-28: in 20 ft decks they were far overhead).
		const double ceiling = plan.ClearFeet(deck), clear = qMin(ceiling, 10.5);

		// The deck's plan picture, the same for every place on the deck.
		QRectF box;
		int planPicture = -1;
		if(plan.deckPlans && anchors.contains(deck))
		{
			bool any = false;
			for(const TriRef& t : walk.nodes)
			{
				if(t.deck != deck)
					continue;
				QPointF c[3];
				plan.TriCorners(t, c);
				for(const QPointF& p : c)
				{
					if(!any)
						box = QRectF(p, QSizeF(0, 0));
					box |= QRectF(p, QSizeF(.001, .001));
					any = true;
				}
			}
			if(any)
			{
				const double side = qMax(box.width(), box.height()) + plan.cellFeet;
				box = QRectF(box.center() - QPointF(side / 2, side / 2), QSizeF(side, side));
				const double scale = kPlanPx / side;
				auto px = [&](const QPointF& w) { return QPointF((w.x() - box.left()) * scale, (box.bottom() - w.y()) * scale); };
				QImage image(kPlanPx, kPlanPx, QImage::Format_ARGB32);
				image.fill(look.holo ? QColor(look.panel.red(), look.panel.green(), look.panel.blue(), 110) : look.panel);
				QPainter p(&image);
				p.setPen(Qt::NoPen);
				const QColor roomFill = Mix(look.panel, look.accent, look.pills ? .55 : .3);
				const QColor hallFill = Mix(look.panel, look.pills ? kPillColours[1] : look.ink, .25);
				for(const TriRef& t : walk.nodes)
				{
					if(t.deck != deck)
						continue;
					const QString& type = plan.rooms.at(plan.Room(t)).type;
					QPointF c[3];
					plan.TriCorners(t, c);
					QPolygonF poly;
					for(const QPointF& q : c)
						poly << px(q);
					p.setBrush(IsLiftRoomType(type) ? look.accent : IsHallType(type)
							|| type.compare("Lobby", Qt::CaseInsensitive) == 0 ? hallFill : roomFill);
					p.drawPolygon(poly);
				}
				p.setBrush(look.pills ? kPillColours[2] : look.accent);
				for(const PlanLadder& ladder : plan.ladders)
					if(!ladder.skip && (ladder.deck == deck || ladder.deck + 1 == deck))
					{
						const QPointF c = px(plan.CellCentre(ladder.cx, ladder.cy));
						p.drawRect(QRectF(c - QPointF(2, 2), QSizeF(4, 4)));
					}
				p.setPen(QPen(look.pills ? QColor(255, 204, 153) : look.ink, 1));
				for(const TriRef& t : walk.nodes)
				{
					if(t.deck != deck)
						continue;
					for(int e = 0; e < 3; ++e)
					{
						const TriRef across = plan.Across(t, e);
						if(plan.Valid(across) && plan.Room(across) == plan.Room(t))
							continue;
						if(e == 0 && walk.Node(across) >= 0 && walk.DoorBetween(t, across))
							continue;
						QPointF a, b;
						plan.EdgeEnds(t, e, a, b);
						p.drawLine(px(a), px(b));
					}
				}
				p.end();
				// The same deck drawn twice (the lighthouse's 90 alike) is one picture.
				const QByteArray bits(reinterpret_cast<const char*>(image.constBits()), int(image.sizeInBytes()));
				planPicture = atlas.Add(QString("plan:%1:%2").arg(qHash(bits)).arg(bits.size()), [image] { return image; });
			}
		}

		for(const Anchor& anchor : anchors.value(deck))
		{
			Spot signSpot;
			bool haveSign = false;
			const double reach = plan.cellFeet * 3.5;
			if(plan.directionSigns && firstClear(FindWalls(plan, walk, anchor.tri, anchor.at, signWidth, taken, reach),
					qMax(3.4, qMin(4.6, clear - .4 - rowFeet * 11)), rowFeet * 11, .14, signSpot))
			{
				Panel panel;
				panel.rows << atlas.Add(QString("deck:%1").arg(deck + 1), [&] {
					return HeadingPicture(look, QString("%1 %2").arg(plan.IsBuilding() ? "FLOOR" : "DECK").arg(deck + 1)); });
				// The hall's own name, as the lift's stop there has it.
				const PlanRoom& hall = plan.rooms.at(plan.Room(anchor.tri));
				static const QRegularExpression plain("^(Hall|Lobby|Corridor|Hallway)( ?[0-9]+[a-z]?)?$", QRegularExpression::CaseInsensitiveOption);
				if(IsHallType(hall.type) && !plain.match(hall.label).hasMatch())
					panel.rows << atlas.Add("hall:" + hall.label, [&] { return HeadingPicture(look, hall.label.toUpper()); });
				panel.rows << signRows(atlas, walk.Node(anchor.tri), signSpot.mid + signSpot.inward * 1.5, -signSpot.inward,
						anchor.kind, 8, true, anchor.at);
				panel.spot = signSpot;
				panel.height = rowFeet * panel.rows.size();
				panel.bottom = qMax(3.4, qMin(4.6, clear - .4 - panel.height));
				panels << panel;
				taken << signSpot;
				haveSign = true;
				++result.signs;
			}

			// The deck plan, turned so that the way the reader faces is up.
			Spot planSpot;
			if(planPicture >= 0 && firstClear(FindWalls(plan, walk, anchor.tri, haveSign ? signSpot.mid : anchor.at, planSide,
					taken, reach), qMax(3.6, qMin(4.4, clear - .4 - planSide)), planSide, .14, planSpot))
			{
				Panel panel;
				panel.spot = planSpot;
				panel.plan = planPicture;
				panel.height = planSide;
				panel.bottom = qMax(3.6, qMin(4.4, clear - .4 - planSide));
				const QPointF facing = -planSpot.inward;
				const QPointF up = std::fabs(facing.x()) >= std::fabs(facing.y()) ? QPointF(facing.x() > 0 ? 1 : -1, 0)
						: QPointF(0, facing.y() > 0 ? 1 : -1);
				panel.planUp = up;
				panel.planRight = QPointF(up.y(), -up.x());
				panel.planCentre = box.center();
				panel.planHalf = box.width() / 2 * (kPlanPx - 1.0) / kPlanPx;
				panel.marker = planSpot.mid + planSpot.inward * 1.5;
				panels << panel;
				taken << planSpot;
				++result.plans;
			}
		}

		// Hanging signs where the halls branch, back to back, one face to each
		// way along the hall that goes on through; high enough to walk under.
		for(const Junction& j : junctions.value(deck))
		{
			// As wide as the hall leaves room for, narrower when the headroom
			// has room for less than one row that size; none in a hall too
			// narrow or too low for a readable one.
			const double headroom = clear - .5 - 6.8;
			const double width = qMin(hallSignWidth, headroom * kRowW / kRowH);
			if(width < 2.4)
				continue;
			const double hallRow = width * kRowH / kRowW;
			const int most = int(headroom / hallRow + 1e-9);
			if(most < 1)
				continue;
			const QPointF axis = j.alongX ? QPointF(1, 0) : QPointF(0, 1);
			QList<Panel> pair;
			for(const QPointF& towardsReader : { axis, -axis })
			{
				Panel panel;
				panel.rows = signRows(atlas, walk.Node(j.tri), j.at, -towardsReader, -1, qMin(4, most), false, j.at);
				if(panel.rows.isEmpty())
					continue;
				panel.spot = Spot{ deck, j.at, towardsReader, width };
				panel.off = 0;
				panel.height = hallRow * panel.rows.size();
				panel.bottom = clear - .5 - panel.height;
				panel.ceiling = ceiling;
				pair << panel;
			}
			if(pair.isEmpty())
				continue;
			// Both faces the same size, so they make one sign.
			const double h = qMax(pair.first().height, pair.last().height);
			for(Panel& panel : pair)
			{
				panel.height = h;
				panel.bottom = clear - .5 - h;
			}
			pair.first().ceiling = ceiling;
			if(pair.size() > 1)
				pair.last().ceiling = 0;
			panels << pair;
			++hanging;
		}

		// Holographic displays high on the bridge's walls, the fore wall first
		// (over the forward stations), clear of the game's status displays and
		// everything else on the walls.
		const double holoW = 4.0, holoH = holoW * kHoloH / kHoloW, holoOut = .45;
		const double holoBottom = qMax(5.4, clear - .35 - holoH);
		for(const TriRef& start : bridges.value(deck))
		{
			if(holoBottom + holoH > clear - .1)
				break;
			const int most = !holo ? 0 : plan.holoDisplays == "many" ? kPlaneKinds : 2;
			QPointF centre(0, 0);
			int count = 0;
			for(const TriRef& t : walk.nodes)
				if(t.deck == deck && plan.Room(t) == plan.Room(start))
				{
					centre += plan.TriCentre(t);
					++count;
				}
			centre /= qMax(1, count);
			int placed = 0;
			while(placed < most)
			{
				const QList<Spot> spots = FindWalls(plan, walk, start, centre, holoW, taken, 0, [&](const Spot& sp) {
					return sp.inward.x() * 10 + std::fabs(sp.mid.y() - centre.y()) * .05; });
				Spot spot;
				if(!firstClear(spots, holoBottom - .35, holoH + .35, holoOut + .1, spot))
					break;
				Panel panel;
				panel.spot = spot;
				panel.holoPlane = true;
				panel.off = holoOut;
				panel.height = holoH;
				panel.bottom = holoBottom;
				const int kind = (placed + result.holoPlanes) % kPlaneKinds;
				panel.live = kind;
				panel.picture = atlas.Add(QString("holo:%1").arg(kind), [&] { return HoloPicture(look, plan, kind, kind); });
				panels << panel;
				taken << spot;
				++placed;
			}
			result.holoPlanes += placed;
		}
	}
	result.signs += hanging;
	for(Panel panel : ownDisplays)
	{
		const int kind = panel.live;
		const double aspect = panel.height / panel.spot.width;
		panel.picture = panel.view ? atlas.Add(QString("view:%1").arg(aspect, 0, 'f', 2), [&] { return ViewscreenPicture(aspect); })
				: atlas.Add(QString("holo:%1").arg(kind), [&] { return HoloPicture(look, plan, kind, kind); });
		panels << panel;
		++result.ownDisplays;
	}

	// Signs with words of the plan's own (TriPlan::labels): a heading row for
	// each line, on the free wall of the room nearest the cell's middle.
	for(const PlanLabel& label : plan.labels)
	{
		// Lines of at most 18 letters, broken at spaces, at most five.
		QStringList lines;
		for(const QString& part : label.text.toUpper().split('|'))
		{
			QString line;
			for(const QString& word : part.simplified().split(' ', Qt::SkipEmptyParts))
			{
				if(!line.isEmpty() && line.size() + 1 + word.size() > 18)
				{
					lines << line;
					line.clear();
				}
				line += (line.isEmpty() ? "" : " ") + word;
			}
			if(!line.isEmpty())
				lines << line;
		}
		lines = lines.mid(0, 5);
		if(lines.isEmpty())
			continue;
		TriRef start;
		bool found = false;
		for(int k = 0; k < 4 && !found; ++k)
		{
			const TriRef t(label.deck, label.cx, label.cy, k);
			if(plan.Valid(t) && plan.Room(t) >= 0 && walk.Node(t) >= 0)
			{
				start = t;
				found = true;
			}
		}
		if(!found)
		{
			// Outdoors: a sign on a post of its own in the cell. It looks the way
			// the label says (north when it does not), a third larger than a wall
			// sign since it is read from further off.
			bool anyRoom = false;
			for(int k = 0; k < 4; ++k)
			{
				const TriRef t(label.deck, label.cx, label.cy, k);
				anyRoom = anyRoom || (plan.Valid(t) && plan.Room(t) >= 0);
			}
			if(anyRoom || label.deck < 0 || label.deck >= plan.Decks() || label.cx < 0 || label.cy < 0 || label.cx >= plan.Width()
					|| label.cy >= plan.Depth())
			{
				result.notes << QString("Sign \"%1\": cell %2,%3 of deck %4 is not a place a sign can stand; it was left out.")
						.arg(label.text).arg(label.cx).arg(label.cy).arg(label.deck + 1);
				continue;
			}
			const double scale = 2.2, w = signWidth * scale, rowH = rowFeet * scale;
			static const QPointF faces[4] = { QPointF(0, -1), QPointF(1, 0), QPointF(0, 1), QPointF(-1, 0) };
			Panel panel;
			for(const QString& line : lines)
				panel.rows << atlas.Add(QString("label:%1").arg(line), [&] { return HeadingPicture(look, line); });
			panel.spot.deck = label.deck;
			panel.spot.mid = plan.CellCentre(label.cx, label.cy);
			panel.spot.inward = faces[label.face >= 0 ? label.face : TRI_N];
			panel.spot.width = w;
			panel.post = true;
			panel.groundZ = standAt ? standAt(label.deck, panel.spot.mid.x(), panel.spot.mid.y())
					: plan.DeckFloor(label.deck) + plan.floorFeet / 2;
			panel.height = rowH * lines.size();
			panel.bottom = 3.2;
			panel.off = 0;
			panels << panel;
			++result.labels;
			continue;
		}
		const double clear = plan.ClearFeet(label.deck);
		const double height = rowFeet * lines.size();
		const double bottom = qMax(3.6, qMin(5.0, clear - .4 - height));
		const QPointF centre = plan.CellCentre(label.cx, label.cy);
		Spot spot;
		if(!firstClear(FindWalls(plan, walk, start, centre, signWidth, taken, 0), bottom, height, .14, spot))
		{
			result.notes << QString("Sign \"%1\": no free wall in its room.").arg(label.text);
			continue;
		}
		Panel panel;
		for(const QString& line : lines)
			panel.rows << atlas.Add(QString("label:%1").arg(line), [&] { return HeadingPicture(look, line); });
		panel.spot = spot;
		panel.height = height;
		panel.bottom = bottom;
		panels << panel;
		taken << spot;
		++result.labels;
	}

	// Hologram pads: on free floor of each bridge, as near its middle as they
	// fit, with room for the hologram above them.
	QList<HoloPad> holoPads;
	QList<int> padKinds;
	// Those placed by hand, where they were put; of their kinds no others.
	bool byHand[3] = { false, false, false };
	for(const PlanHolo& h : plan.holos)
	{
		if(h.skip)
			continue;
		const int kind = h.Kind();
		const double most = plan.HoloMostFeet(h.deck, h.place, h.x, h.y), size = qMin(h.size, most);
		byHand[kind] = true;
		if(size < TriPlan::kHoloLeastFeet)
		{
			result.notes << QString("Hologram on deck %1: the ceiling is too low for one %2, so it was left out.").arg(h.deck + 1)
					.arg(h.place == "table" ? "on a table" : h.place == "floating" ? "floating" : "on the floor");
			continue;
		}
		if(size < h.size)
			result.notes << QString("Hologram on deck %1: made %2 ft instead of %3, to stay under the ceiling.").arg(h.deck + 1)
					.arg(size, 0, 'f', 1).arg(h.size, 0, 'f', 1);
		HoloPad pad{ h.deck, plan.CellPointToWorld(h.x, h.y), size, kind, -1, h.place == "table" ? kTableHigh : 0,
				plan.HoloLiftFeet(h, size) };
		if(h.place == "floating" && h.height > 0 && fabs(pad.lift - h.height) > .1)
			result.notes << QString("Hologram on deck %1: its middle is %2 ft over its pad instead of %3, to stay clear of the pad and the ceiling.")
					.arg(h.deck + 1).arg(pad.lift, 0, 'f', 1).arg(h.height, 0, 'f', 1);
		pad.picture = atlas.Add(QString("pad:%1").arg(kind), [&] { return PadPicture(look, kind); });
		holoPads << pad;
	}
	if(!byHand[0] && (plan.holoMap == "nav" || plan.holoMap == "both"))
		padKinds << 0;
	if(!byHand[1] && (plan.holoMap == "sensors" || plan.holoMap == "both"))
		padKinds << 1;
	// The crew's walk paths: a table is not put in their way (a mesh stops
	// nobody: they would walk through it).
	QList<QPair<AuPoint, AuPoint> > walks;
	for(AuScParts::const_iterator it = design.Parts().constBegin(); pads && it != design.Parts().constEnd(); ++it)
		if(it.value() && it.value()->IsPath())
			walks << qMakePair(it.value()->PathSegment(0).Loc1(), it.value()->PathSegment(0).Loc2());
	auto onWalk = [&](const AuPoint& mn, const AuPoint& mx) {
		for(const auto& w : walks)
		{
			// The part of the walk that is inside the box.
			double from = 0, to = 1;
			for(double AuPoint::* axis : { &AuPoint::x, &AuPoint::y, &AuPoint::z })
			{
				const double a = w.first.*axis, d = w.second.*axis - a;
				if(std::fabs(d) < 1e-9)
				{
					if(a < mn.*axis || a > mx.*axis)
						to = -1;
					continue;
				}
				const double t0 = (mn.*axis - a) / d, t1 = (mx.*axis - a) / d;
				from = qMax(from, qMin(t0, t1));
				to = qMin(to, qMax(t0, t1));
			}
			if(from <= to)
				return true;
		}
		return false;
	};
	for(auto b = bridges.constBegin(); pads && b != bridges.constEnd(); ++b)
		for(const TriRef& start : b.value())
			for(const int kind : padKinds)
			{
				QPointF centre(0, 0);
				QList<QPointF> spots;
				for(const TriRef& t : walk.nodes)
					if(t.deck == b.key() && plan.Room(t) == plan.Room(start))
						spots << plan.TriCentre(t);
				for(const QPointF& p : spots)
					centre += p / spots.size();
				QPointF lo = centre, hi = centre;
				for(const QPointF& p : spots)
				{
					lo = QPointF(qMin(lo.x(), p.x()), qMin(lo.y(), p.y()));
					hi = QPointF(qMax(hi.x(), p.x()), qMax(hi.y(), p.y()));
				}
				double best = 1e30;
				HoloPad pad;
				const QString place = kind == 0 ? plan.holoNavPlace : plan.holoSensorPlace;
				const double clear = plan.ClearFeet(b.key()), stand = place == "table" ? kTableHigh : 0;
				const double lift = place == "floating" ? (clear - kPadHigh) / 2 : 0;
				for(double size : { 4.0, 3.5, 3.0 })
				{
					// How high the hologram's top is over the floor.
					const double top = lift > 0 ? kPadHigh + lift + size / 2 : stand + kPadHigh + HoloPadGap + size;
					if(best < 1e30 || top > clear - .3 || (lift > 0 && lift < size / 2 + HoloPadGap))
						continue;
					const double half = size / 2 + kPadRim, keep = half + .2;
					for(double x = lo.x(); x <= hi.x(); x += .5)
						for(double y = lo.y(); y <= hi.y(); y += .5)
						{
							const QPointF at(x, y), d = at - centre;
							const double far2 = QPointF::dotProduct(d, d);
							if(far2 >= best)
								continue;
							bool fits = true;
							for(int i = 0; i <= 4 && fits; ++i)
								for(int k = 0; k <= 4 && fits; ++k)
								{
									TriRef in;
									fits = plan.TriAt(b.key(), at + QPointF((i - 2) * keep / 2, (k - 2) * keep / 2), in)
											&& walk.Node(in) >= 0 && plan.Room(in) == plan.Room(start);
								}
							for(const HoloPad& o : holoPads)
								fits = fits && (o.deck != b.key() || std::fabs(o.at.x() - x) > (o.size + size) / 2 + .6
										|| std::fabs(o.at.y() - y) > (o.size + size) / 2 + .6);
							if(!fits)
								continue;
							const AuPoint p0 = toDesign(b.key(), at - QPointF(half, half), .02);
							const AuPoint p1 = toDesign(b.key(), at + QPointF(half, half), top);
							const AuPoint mn = p0.Min(p1), mx = p0.Max(p1);
							for(const auto& box : partBoxes)
								if(mn.x < box.second.x && mx.x > box.first.x && mn.y < box.second.y && mx.y > box.first.y
										&& mn.z < box.second.z && mx.z > box.first.z)
								{
									fits = false;
									break;
								}
							// A foot and a half from the middle of a walk to the table's edge.
							if(fits && stand > 0)
								fits = !onWalk(AuPoint(mn.x - 1.5, mn.y - 1.5, mn.z - 1), AuPoint(mx.x + 1.5, mx.y + 1.5, mx.z));
							if(!fits)
								continue;
							best = far2;
							pad = HoloPad{ b.key(), at, size, kind, -1, stand, lift };
						}
				}
				if(best == 1e30)
				{
					result.notes << QString("Hologram pad (%1): no free floor of 3 ft on the bridge of deck %2%3.")
							.arg(LiveHologramKinds().at(kind)).arg(b.key() + 1)
							.arg(stand > 0 ? " for a table clear of the crew's walk paths" : "");
					continue;
				}
				pad.picture = atlas.Add(QString("pad:%1").arg(kind), [&] { return PadPicture(look, kind); });
				holoPads << pad;
			}
	result.holoPads = holoPads.size();

	if(panels.isEmpty() && holoPads.isEmpty())
	{
		result.notes << "Wayfinding: no free wall by the lift doors, ladders and stairs for a sign.";
		return result;
	}
	atlas.Pack(side, slotsFree.size());
	if(atlas.pages.size() > slotsFree.size())
	{
		result.notes << "Wayfinding: more pictures than the free texture slots take; no signs were added.";
		return result;
	}
	int slot = slotsFree.first();

	// The meshes: a thin panel standing off the wall, its face pictured.
	const QColor noPaint(0, 0, 0, 0);
	int built = 0;
	for(const Panel& panel : panels)
	{
		const Spot& s = panel.spot;
		const QPointF facing = -s.inward, right(facing.y(), -facing.x());
		const double off = panel.off, depth = panel.holoPlane ? .03 : .08, hw = s.width / 2;
		const bool seeThrough = look.holo || panel.holoPlane;
		const AuPoint n = panel.free ? panel.out : dirToDesign(s.inward), r3 = panel.free ? panel.along : dirToDesign(right);
		const AuPoint up = panel.free ? panel.above : AuPoint(0, 0, 1);
		auto corner = [&](double x, double z, double out) {
			if(panel.free)
				return panel.middle + r3 * x + up * z + n * out;
			if(panel.post)
				return turn.Project(AuPoint(s.mid.x() + right.x() * x + s.inward.x() * out,
						s.mid.y() + right.y() * x + s.inward.y() * out, panel.groundZ + z)) + shift;
			return toDesign(s.deck, s.mid + right * x + s.inward * out, z);
		};
		AuScFaceList faces;
		AuScFaceList* target = &faces;
		auto quad = [&](const AuPoint& a, const AuPoint& b, const AuPoint& c, const AuPoint& d, const AuPoint& normal,
				const QPointF& ua, const QPointF& ub, const QPointF& uc, const QPointF& ud, bool pictured, float opacity,
				float glow) {
			// The game sees a triangle from the side its corners go round
			// clockwise (its normal is (V2 - V0) x (V1 - V0)): wound so that
			// side is 'normal', whichever way round the corners came.
			const bool turn = (c - a).Cross(b - a).Dot(normal) < 0;
			AuScFaceTri t1(AuScPoint(a, ua, normal), AuScPoint(turn ? c : b, turn ? uc : ub, normal), AuScPoint(turn ? b : c, turn ? ub : uc, normal));
			AuScFaceTri t2(AuScPoint(a, ua, normal), AuScPoint(turn ? d : c, turn ? ud : uc, normal), AuScPoint(turn ? c : d, turn ? uc : ud, normal));
			for(AuScFaceTri* t : { &t1, &t2 })
			{
				if(pictured)
				{
					t->SetTextureIndex(quint8(slot));
					t->SetPaint(noPaint);
				}
				else
					t->SetPaint(panel.view ? QColor(24, 28, 34) : panel.holoPlane ? look.accent : look.body);
				t->SetSelfIllumination(seeThrough ? 1.f : glow);
				if(seeThrough && target == &faces && !panel.view)
					t->SetOpacity(panel.holoPlane ? (pictured ? .5f : .15f) : opacity);
				target->AddFace(*t);
			}
		};
		const double z0 = panel.bottom, z1 = panel.bottom + panel.height;
		const double front = off + depth;
		// A picture over part of the face, tile by tile.
		auto picture = [&](int pic, double x0, double x1, double low, double high, double out, float opacity, float glow) {
			for(const Atlas::Piece& piece : atlas.pieces.at(pic))
			{
				slot = slotsFree.at(atlas.Page(piece));
				const double a = x0 + piece.at.left() * (x1 - x0), b = x0 + piece.at.right() * (x1 - x0);
				const double t = high - piece.at.top() * (high - low), u = high - piece.at.bottom() * (high - low);
				quad(corner(a, u, out), corner(b, u, out), corner(b, t, out), corner(a, t, out), n,
						atlas.Uv(piece, 0, 1), atlas.Uv(piece, 1, 1), atlas.Uv(piece, 1, 0), atlas.Uv(piece, 0, 0), true, opacity, glow);
			}
		};
		const QPointF zero(0, 0);
		// The back and the four edges, plain.
		quad(corner(hw, z0, off), corner(-hw, z0, off), corner(-hw, z1, off), corner(hw, z1, off), n * -1, zero, zero, zero, zero, false, .25f, 0.f);
		quad(corner(-hw, z0, off), corner(hw, z0, off), corner(hw, z0, front), corner(-hw, z0, front), up * -1, zero, zero, zero, zero, false, .25f, 0.f);
		quad(corner(-hw, z1, front), corner(hw, z1, front), corner(hw, z1, off), corner(-hw, z1, off), up, zero, zero, zero, zero, false, .25f, 0.f);
		quad(corner(-hw, z0, off), corner(-hw, z0, front), corner(-hw, z1, front), corner(-hw, z1, off), r3 * -1, zero, zero, zero, zero, false, .25f, 0.f);
		quad(corner(hw, z0, front), corner(hw, z0, off), corner(hw, z1, off), corner(hw, z1, front), r3, zero, zero, zero, zero, false, .25f, 0.f);
		if(panel.ceiling > z1)
		{
			// The rod it hangs from, at the joint of the two faces.
			const double rw = .06;
			auto rod = [&](double x, double out, double z) { return toDesign(s.deck, s.mid + right * x + s.inward * out, z); };
			const double c = panel.ceiling;
			quad(rod(-rw, -rw, z1), rod(rw, -rw, z1), rod(rw, -rw, c), rod(-rw, -rw, c), n * -1, zero, zero, zero, zero, false, .25f, 0.f);
			quad(rod(rw, rw, z1), rod(-rw, rw, z1), rod(-rw, rw, c), rod(rw, rw, c), n, zero, zero, zero, zero, false, .25f, 0.f);
			quad(rod(rw, -rw, z1), rod(rw, rw, z1), rod(rw, rw, c), rod(rw, -rw, c), r3, zero, zero, zero, zero, false, .25f, 0.f);
			quad(rod(-rw, rw, z1), rod(-rw, -rw, z1), rod(-rw, -rw, c), rod(-rw, rw, c), r3 * -1, zero, zero, zero, zero, false, .25f, 0.f);
		}
		if(panel.view)
			picture(panel.picture, -hw, hw, z0, z1, front, 1.f, 1.f);
		else if(panel.holoPlane)
		{
			picture(panel.picture, -hw, hw, z0, z1, front, .5f, 1.f);
			// The emitter on the wall below it: a solid glowing bar.
			AuScFaceList bar;
			target = &bar;
			const double ew = hw * .7, e0 = z0 - .32, e1 = z0 - .17, eo = .14, wall = .02;
			const QPointF zero(0, 0);
			quad(corner(-ew, e0, eo), corner(ew, e0, eo), corner(ew, e1, eo), corner(-ew, e1, eo), n, zero, zero, zero, zero, false, 1, 1);
			quad(corner(-ew, e0, wall), corner(ew, e0, wall), corner(ew, e0, eo), corner(-ew, e0, eo), up * -1, zero, zero, zero, zero, false, 1, 1);
			quad(corner(-ew, e1, eo), corner(ew, e1, eo), corner(ew, e1, wall), corner(-ew, e1, wall), up, zero, zero, zero, zero, false, 1, 1);
			quad(corner(-ew, e0, wall), corner(-ew, e0, eo), corner(-ew, e1, eo), corner(-ew, e1, wall), r3 * -1, zero, zero, zero, zero, false, 1, 1);
			quad(corner(ew, e0, eo), corner(ew, e0, wall), corner(ew, e1, wall), corner(ew, e1, eo), r3, zero, zero, zero, zero, false, 1, 1);
			quad(corner(ew, e0, wall), corner(-ew, e0, wall), corner(-ew, e1, wall), corner(ew, e1, wall), n * -1, zero, zero, zero, zero, false, 1, 1);
			AuScMesh emitter;
			emitter.AddFaces(bar);
			emitter.SetGroupName(QString("Holo Emitter %1").arg(s.deck + 1));
			if(emitter.IsValid())
				design.Parts().AddPart(emitter);
			target = &faces;
		}
		else if(panel.plan >= 0)
		{
			// Plan point of a panel corner: the middle plus right and up, as far as half the picture.
			const double scale = (kPlanPx - 1.0) / (panel.planHalf * 2);
			const Atlas::Piece& whole = atlas.pieces.at(panel.plan).first();		// One tile: it fits a page.
			slot = slotsFree.at(atlas.Page(whole));
			auto uvAt = [&](double sx, double sy) {
				const QPointF w = (panel.planRight * sx + panel.planUp * sy) * panel.planHalf;
				return atlas.Uv(whole, .5 + w.x() * scale / kPlanPx, .5 - w.y() * scale / kPlanPx);
			};
			quad(corner(-hw, z0, front), corner(hw, z0, front), corner(hw, z1, front), corner(-hw, z1, front), n,
					uvAt(-1, -1), uvAt(1, -1), uvAt(1, 1), uvAt(-1, 1), true, .6f, .5f);
			// The marker, a little in front.
			const QPointF m = panel.marker - panel.planCentre;
			const double sx = qBound(-.92, QPointF::dotProduct(m, panel.planRight) / panel.planHalf, .92);
			const double sy = qBound(-.92, QPointF::dotProduct(m, panel.planUp) / panel.planHalf, .92);
			const double mx = sx * hw, mz = (z0 + z1) / 2 + sy * panel.height / 2, mh = .09;
			const double mf = front + .015;
			picture(marker, mx - mh, mx + mh, mz - mh, mz + mh, mf, 1.f, 1.f);
		}
		else
		{
			// The rows, top first, each its share of the height.
			const double each = panel.height / panel.rows.size();
			for(int i = 0; i < panel.rows.size(); ++i)
			{
				const double top = z1 - i * each;
				picture(panel.rows.at(i), -hw, hw, top - each, top, front, .6f, .5f);
			}
		}
		if(panel.post)
		{
			// Hull parts, the game takes no mesh part outside the hull: the sign
			// (a closed box) and its post (another, behind it, from the ground up
			// to the sign's top).
			AuScHull sign;
			sign.AddFaces(faces);
			sign.SetGroupName("Sign Post");
			AuScFaceList stand;
			target = &stand;
			const double pw = .11, pb = -.2, pf = -.01;
			quad(corner(-pw, 0, pb), corner(pw, 0, pb), corner(pw, z1, pb), corner(-pw, z1, pb), n * -1, zero, zero, zero, zero, false, 1.f, 0.f);
			quad(corner(-pw, 0, pf), corner(pw, 0, pf), corner(pw, z1, pf), corner(-pw, z1, pf), n, zero, zero, zero, zero, false, 1.f, 0.f);
			quad(corner(-pw, 0, pb), corner(pw, 0, pb), corner(pw, 0, pf), corner(-pw, 0, pf), up * -1, zero, zero, zero, zero, false, 1.f, 0.f);
			quad(corner(-pw, z1, pf), corner(pw, z1, pf), corner(pw, z1, pb), corner(-pw, z1, pb), up, zero, zero, zero, zero, false, 1.f, 0.f);
			quad(corner(-pw, 0, pb), corner(-pw, 0, pf), corner(-pw, z1, pf), corner(-pw, z1, pb), r3 * -1, zero, zero, zero, zero, false, 1.f, 0.f);
			quad(corner(pw, 0, pf), corner(pw, 0, pb), corner(pw, z1, pb), corner(pw, z1, pf), r3, zero, zero, zero, zero, false, 1.f, 0.f);
			AuScHull postPart;
			postPart.AddFaces(stand);
			postPart.SetGroupName("Sign Post");
			target = &faces;
			design.Parts().AddPart(postPart);
			if(sign.IsValid() && design.Parts().AddPart(sign))
				++built;
			continue;
		}
		AuScMesh mesh;
		mesh.AddFaces(faces);
		mesh.SetGroupName(panel.holoPlane ? QString("Holo %1").arg(s.deck + 1) + LiveDisplayMark(PlacedDisplayKinds().at(panel.live), plan) : panel.plan >= 0
				? QString("Deck Plan %1").arg(s.deck + 1) : panel.off == 0
				? QString("Hall Sign %1").arg(s.deck + 1) : QString("Deck Sign %1").arg(s.deck + 1));
		if(mesh.IsValid() && design.Parts().AddPart(mesh))
			++built;
	}
	for(const HoloPad& pad : holoPads)
	{
		AuScFaceList faces;
		bool body = false;		// The table, not the pad.
		auto quad = [&](const QPointF& a, double za, const QPointF& b, double zb, const QPointF& c, double zc, const QPointF& d,
				double zd, const AuPoint& normal, const QPointF* uv) {
			const double up = pad.stand;
			const AuPoint p[4] = { toDesign(pad.deck, pad.at + a, up + za), toDesign(pad.deck, pad.at + b, up + zb),
					toDesign(pad.deck, pad.at + c, up + zc), toDesign(pad.deck, pad.at + d, up + zd) };
			const QPointF none(0, 0);
			for(int i = 1; i < 3; ++i)
			{
				// Wound clockwise from the side it is seen from, as the signs are.
				const bool swap = (p[i + 1] - p[0]).Cross(p[i] - p[0]).Dot(normal) < 0;
				const int v1 = swap ? i + 1 : i, v2 = swap ? i : i + 1;
				AuScFaceTri t(AuScPoint(p[0], uv ? uv[0] : none, normal), AuScPoint(p[v1], uv ? uv[v1] : none, normal),
						AuScPoint(p[v2], uv ? uv[v2] : none, normal));
				if(uv)
				{
					t.SetTextureIndex(quint8(slot));
					t.SetPaint(noPaint);
					t.SetSelfIllumination(.6f);
				}
				else
				{
					t.SetPaint(body ? QColor(46, 52, 60) : look.accent);
					t.SetSelfIllumination(body ? .1f : .8f);
				}
				faces.AddFace(t);
			}
		};
		const double h = pad.size / 2, r = h + kPadRim, z = kPadHigh;
		for(const Atlas::Piece& piece : atlas.pieces.at(pad.picture))
		{
			slot = slotsFree.at(atlas.Page(piece));
			const double x0 = -h + piece.at.left() * pad.size, x1 = -h + piece.at.right() * pad.size;
			const double y1 = h - piece.at.top() * pad.size, y0 = h - piece.at.bottom() * pad.size;
			const QPointF uv[4] = { atlas.Uv(piece, 0, 1), atlas.Uv(piece, 1, 1), atlas.Uv(piece, 1, 0), atlas.Uv(piece, 0, 0) };
			quad(QPointF(x0, y0), z, QPointF(x1, y0), z, QPointF(x1, y1), z, QPointF(x0, y1), z, AuPoint(0, 0, 1), uv);
		}
		// The rim round it, sloping to the floor, and the underside.
		const QPointF in[4] = { QPointF(-h, -h), QPointF(h, -h), QPointF(h, h), QPointF(-h, h) };
		const QPointF out[4] = { QPointF(-r, -r), QPointF(r, -r), QPointF(r, r), QPointF(-r, r) };
		for(int i = 0; i < 4; ++i)
		{
			const int j = (i + 1) % 4;
			const AuPoint side = dirToDesign((out[i] + out[j]) / (2 * r));
			const double length = std::sqrt(z * z + kPadRim * kPadRim);
			quad(out[i], .01, out[j], .01, in[j], z, in[i], z, AuPoint(side.x * z / length, side.y * z / length, kPadRim / length), 0);
		}
		if(pad.stand <= 0)
			quad(out[0], .01, out[1], .01, out[2], .01, out[3], .01, AuPoint(0, 0, -1), 0);
		else
		{
			// The table: the top's edge and underside, and a foot that widens
			// to the floor.
			body = true;
			const double under = -kTableTop, floor = .01 - pad.stand, neck = r * .34, foot = r * .5;
			quad(out[0], under, out[1], under, out[2], under, out[3], under, AuPoint(0, 0, -1), 0);
			for(int i = 0; i < 4; ++i)
			{
				const int j = (i + 1) % 4;
				const AuPoint side = dirToDesign((out[i] + out[j]) / (2 * r));
				quad(out[i], under, out[j], under, out[j], .01, out[i], .01, side, 0);
				const QPointF a = out[i] / r, b = out[j] / r;
				const double high = under - floor, in = foot - neck, length = std::sqrt(high * high + in * in);
				quad(a * foot, floor, b * foot, floor, b * neck, under, a * neck, under,
						AuPoint(side.x * high / length, side.y * high / length, in / length), 0);
			}
		}
		AuScMesh mesh;
		mesh.AddFaces(faces);
		mesh.SetGroupName(QString("Holo %1").arg(pad.deck + 1) + LiveDisplayMark(LiveHologramKinds().at(pad.kind), plan, pad.lift));
		if(!mesh.IsValid() || !design.Parts().AddPart(mesh))
			result.notes << "A hologram pad could not be added.";
	}
	result.pictures = 0;
	for(auto it = atlas.byKey.constBegin(); it != atlas.byKey.constEnd(); ++it)
		if(it.key().startsWith("plan:"))
			++result.pictures;
	if(result.holoPads)
	{
		int tables = 0, floating = 0;
		for(const HoloPad& pad : holoPads)
		{
			tables += pad.stand > 0;
			floating += pad.lift > 0;
		}
		result.notes << QString("Hologram pads: %1%4%2%3.").arg(result.holoPads)
				.arg(tables ? QString(", %1 on a table").arg(tables) : QString())
				.arg(floating ? QString(", %1 with its hologram floating").arg(floating) : QString())
				.arg(plan.holos.isEmpty() ? " on the bridge" : "");
	}
	if(result.holoPlanes)
		result.notes << QString("Holographic displays: %1 on the bridge.").arg(result.holoPlanes);
	if(result.ownDisplays)
		result.notes << QString("Holographic displays placed by hand: %1.").arg(result.ownDisplays);
	if(hanging)
		result.notes << QString("Wayfinding: %1 hanging sign(s) where halls branch.").arg(hanging);
	if(built < panels.size())
		result.notes << QString("Wayfinding: %1 of %2 panels could not be added.").arg(panels.size() - built).arg(panels.size());
	result.pages = atlas.pages;
	result.scale = atlas.scale;
	return result;
}
