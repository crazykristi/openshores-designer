/*
 * plangen.cpp
 *
 * See plangen.h. Laid out in the order it runs:
 *   - the seed's random numbers (Rng);
 *   - what a style says (Canvas): outlines, corridors, stair or ladder
 *     cores, where the way in is;
 *   - the styles, for buildings (#11) and ships (#12);
 *   - turning a canvas into a plan: the hull, corridors, rooms off the
 *     corridors, doors, windows, the decks joined, paint;
 *   - scoring, and trying several seeds.
 */
#include "plangen.h"

#include <algorithm>

#include <QHash>
#include <QJsonObject>
#include <QMap>
#include <QPolygonF>
#include <QRect>
#include <QSet>
#include <cmath>

#include "building.h"
#include "names.h"
#include "planbuild.h"
#include "plantools.h"
#include "shipgen.h"
#include "styleguide.h"
#include "stylepaint.h"

// Qt 5 has no hash for points; cells go in sets.
inline uint qHash(const QPoint& p, uint seed = 0)
{
	return ::qHash((quint64(quint32(p.x())) << 32) | quint32(p.y()), seed);
}

namespace {

//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
// The seed's random numbers: the only randomness, so a seed always gives the
// same plan (xorshift64*, the same on every machine).

struct Rng
{
	quint64	s;
	explicit Rng(quint32 seed) : s(quint64(seed) * 0x9E3779B97F4A7C15ULL + 0x632BE59BD9B4E019ULL)
	{
		if(!s)
			s = 1;
	}
	quint32 Next32()
	{
		s ^= s >> 12;
		s ^= s << 25;
		s ^= s >> 27;
		return quint32((s * 0x2545F4914F6CDD1DULL) >> 32);
	}
	double Next() { return (Next32() >> 8) / 16777216.0; }		// 0 to below 1.
	double Range(double lo, double hi) { return lo + (hi - lo) * Next(); }
	int Int(int lo, int hi) { return hi <= lo ? lo : lo + int(Next() * (hi - lo + 1)) % (hi - lo + 1); }
	bool Chance(double p) { return Next() < p; }
};

//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
// What a style says. Its numbers are in cells of the footprint: x along the
// length (fore, +x, for a ship), y across, from the footprint's corner.

// Stairs or ladders that join decks lo to hi. Stairs: two lanes beside a
// corridor, a flight up in one lane, the next flight back in the other
// (lane B next to the corridor, lane A beyond it), with a free cell at each
// end to step on; their cells are part of the corridor on every deck.
// Ladders: two cells beside the corridor, used in turn.
struct Core
{
	int		deckLo = 0, deckHi = 0;
	int		x = 0, y = 0;		// The first cell of lane B (stairs) or the first cell (ladders).
	bool	alongX = true;		// Which way the lanes run.
	int		away = 1;			// From lane B to lane A: +1 or -1 across the lanes.
	bool	stairs = true;
};

struct DeckSpec
{
	QList<QPolygonF>	hull;			// In footprint cells.
	QList<QPolygonF>	solid;			// Hull with no rooms (pods, pylons).
	QList<QRect>		corridors;		// Cells, inclusive.
	bool				rooms = true;	// Rooms on this deck (a spire or a pod: hull only).
};

struct Canvas
{
	int					W = 20, D = 20;		// The footprint, cells.
	QVector<DeckSpec>	decks;
	QList<Core>			cores;
	QPointF				entrance;			// Deck 1: the way in goes on the outside nearest this point.
	// Passages a cell wide from a corridor cell straight out until the hull
	// ends (the builder runs them out once the hull is drawn): deck, the
	// first cell and the way.
	struct Passage { int deck; QPoint from; QPoint step; };
	QList<Passage>		passages;
	void PassageOut(int deck, int x, int y, int dx, int dy)
	{
		passages << Passage{ deck, QPoint(x, y), QPoint(dx, dy) };
		if(deck == 0)
			entrance = QPointF(x + .5 + dx * 1000.0, y + .5 + dy * 1000.0);
	}
	bool				hasEntrance = true;
	QString				windows = "alternate";	// "all", "alternate" or "none"; ships: the bridge always.
	int					doorEvery[2] = { 4, 6 };	// Cells between doors along a corridor, from the seed.
	int					smallest = 5;		// Rooms smaller than this many cells join a neighbour.
	// Paint: decks painted as bands (tiers' tops), and areas for an accent
	// colour (pods, a stripe).
	QSet<int>			bandDecks;
	QList<QPair<int, QPolygonF> >	accent;		// Deck and outline (footprint cells).

	static QPolygonF BoxOutline(double x0, double y0, double x1, double y1, double chamfer)
	{
		QPolygonF p;
		const double c = qMin(chamfer, qMin(x1 - x0, y1 - y0) / 2);
		if(c <= 0)
			p << QPointF(x0, y0) << QPointF(x1, y0) << QPointF(x1, y1) << QPointF(x0, y1);
		else
			p << QPointF(x0 + c, y0) << QPointF(x1 - c, y0) << QPointF(x1, y0 + c) << QPointF(x1, y1 - c)
			  << QPointF(x1 - c, y1) << QPointF(x0 + c, y1) << QPointF(x0, y1 - c) << QPointF(x0, y0 + c);
		return p;
	}
	// The boxes drawn, so that a look can reshape them (LookShape): deck,
	// corners, corner cut, and where its outline is in the deck's hull.
	struct BoxRec { int deck; double x0, y0, x1, y1, chamfer; int index; };
	QList<BoxRec>		boxes;
	void Box(int deck, double x0, double y0, double x1, double y1, double chamfer = 0)
	{
		boxes << BoxRec{ deck, x0, y0, x1, y1, chamfer, int(decks[deck].hull.size()) };
		decks[deck].hull << BoxOutline(x0, y0, x1, y1, chamfer);
	}
	void Poly(int deck, const QPolygonF& p) { decks[deck].hull << p; }
	// Hull with no rooms in it (chimneys, masts, a dam), on decks lo to hi.
	void Solid(int lo, int hi, const QPolygonF& p)
	{
		for(int d = qMax(0, lo); d <= hi && d < decks.size(); ++d)
		{
			decks[d].hull << p;
			decks[d].solid << p;
		}
	}
	// The game's industry for a building (names.cpp), when the style
	// decides it (the kind of power plant); empty: the template's.
	QString				industry;
	// Paints of the style's own (a chimney's red bands, mirrors, a glow),
	// each with the areas it goes on: deck and outline.
	// A paint {"role": "bands"} is the look's paint of that role ("neon2":
	// its second neon), not a new one.
	struct Extra { QJsonObject paint; QList<QPair<int, QPolygonF> > areas; };
	QList<Extra>		extras;
	void ExtraPaint(const QJsonObject& paint, int deck, const QPolygonF& area)
	{
		for(Extra& e : extras)
			if(e.paint == paint)
			{
				e.areas << qMakePair(deck, area);
				return;
			}
		Extra e;
		e.paint = paint;
		e.areas << qMakePair(deck, area);
		extras << e;
	}
	void Corridor(int deck, int x0, int y0, int x1, int y1)
	{
		decks[deck].corridors << QRect(QPoint(qMin(x0, x1), qMin(y0, y1)), QPoint(qMax(x0, x1), qMax(y0, y1)));
	}
	// A corridor round a ring, about two cells wide: the cells whose
	// middles are between r - 1 and r + 1 from (cx, cy).
	void RingCorridor(int deck, double cx, double cy, double r)
	{
		for(int y = int(std::floor(cy - r - 2)); y <= int(cy + r + 2); ++y)
			for(int x = int(std::floor(cx - r - 2)); x <= int(cx + r + 2); ++x)
			{
				const double d = std::hypot(x + .5 - cx, y + .5 - cy);
				if(d >= r - 1 && d < r + 1)
					Corridor(deck, x, y, x, y);
			}
	}
	// A round hall: the cells whose middles are within r of (cx, cy).
	void RoundHall(int deck, double cx, double cy, double r)
	{
		for(int y = int(std::floor(cy - r - 1)); y <= int(cy + r + 1); ++y)
			for(int x = int(std::floor(cx - r - 1)); x <= int(cx + r + 1); ++x)
				if(std::hypot(x + .5 - cx, y + .5 - cy) < r)
					Corridor(deck, x, y, x, y);
	}
	// A room of its own, kept out of the rooms cut off the corridors: a
	// hangar or a vehicle bay. It gets a door onto the corridor beside it, a
	// bay door (doors side by side in one row) in its outside wall on
	// 'outSide' (TRI_S...), and a vehicle spot in its middle facing out of
	// that door: a space vehicle's, or a ground vehicle's.
	struct Bay
	{
		int		deck = 0;
		QRect	cells;				// Footprint cells, inclusive.
		QString	type = "Vehicle Bay";
		int		outSide = TRI_S;
		bool	space = true;
		QString	exit = "none";		// The bay door's way down (PlanDoor::exit).
		bool	launcher = false;	// A space vehicle launcher beside the spot, a recovery runway out of the door.
		bool	along = false;		// The vehicle stands along the outside wall, not facing out of it (a shallow bay).
	};
	QList<Bay>			bays;
	void AddBay(int deck, int x0, int y0, int x1, int y1, int outSide, bool space, const QString& exit)
	{
		Bay b;
		b.deck = deck;
		b.cells = QRect(QPoint(x0, y0), QPoint(x1, y1));
		b.outSide = outSide;
		b.space = space;
		b.exit = exit;
		bays << b;
	}
	QString				entranceExit;	// The way in's way down (PlanDoor::exit); empty: the usual.
	// The look's neon along the edge of each top floor and up one corner.
	bool				neonEdge = false;
};

// A corridor two cells wide along x through the middle of a box, with room
// for rooms at each end ('ends' cells), and a stair core beside it on the +y
// side (filled into 'core' if given). Returns the corridor's rows.
int SpineRow(int y0, int y1)
{
	return (y0 + y1) / 2 - 1;		// The lower of its two rows.
}

void AddSpine(Canvas& cv, int deck, int x0, int x1, int y0, int y1, int ends)
{
	const int r = SpineRow(y0, y1);
	const int a = x0 + ends, b = x1 - 1 - ends;
	if(b >= a)
		cv.Corridor(deck, a, r, b, r + 1);
}

// A box deep enough for rooms on each side of one corridor; deeper ones get
// two more corridors and cross corridors at the ends joining them.
void AddCorridors(Canvas& cv, int deck, int x0, int x1, int y0, int y1, int ends)
{
	AddSpine(cv, deck, x0, x1, y0, y1, ends);
	const int depth = y1 - y0;
	if((depth - 2) / 2 <= 9)
		return;
	const int r = SpineRow(y0, y1);
	const int q1 = y0 + depth / 4 - 1, q3 = y0 + (3 * depth) / 4 - 1;
	const int a = x0 + ends, b = x1 - 1 - ends;
	if(b - a < 4)
		return;
	cv.Corridor(deck, a, q1, b, q1 + 1);
	cv.Corridor(deck, a, q3, b, q3 + 1);
	cv.Corridor(deck, a, qMin(q1, r), a + 1, qMax(q3, r) + 1);
	cv.Corridor(deck, b - 1, qMin(q1, r), b, qMax(q3, r) + 1);
}

// The way in on deck 1: a passage two cells wide from the corridor at
// column 'x' out to the front (towards y0).
void AddEntrance(Canvas& cv, int x, int spineRow)
{
	cv.PassageOut(0, x - 1, spineRow - 1, 0, -1);
	cv.PassageOut(0, x, spineRow - 1, 0, -1);
}

//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
// The styles. Each fills a canvas from the settings and the seed.

struct StyleInput
{
	const PlanGenSettings*	s;
	Rng*					rng;
	int						stairCells;		// How many cells a flight of stairs runs over.
	double					cellFeet;
};

int Cells(double feet, double cellFeet, int least)
{
	return qMax(least, int(std::round(feet / cellFeet)));
}

// Buildings ------------------------------------------------------------------

// A base over the whole footprint, one or more towers rising from it.
void StyleModern(Canvas& cv, const StyleInput& in)
{
	Rng& rng = *in.rng;
	const int n = in.stairCells;
	const int F = in.s->decks > 0 ? in.s->decks : rng.Int(6, 10);
	cv.W = Cells(in.s->lengthFeet > 0 ? in.s->lengthFeet : 170, in.cellFeet, 16);
	cv.D = Cells(in.s->widthFeet > 0 ? in.s->widthFeet : 110, in.cellFeet, 14);
	cv.decks.resize(F);
	cv.windows = "all";
	cv.doorEvery[0] = 4;
	cv.doorEvery[1] = 7;
	const int base = F >= 5 ? rng.Int(1, 2) : F >= 3 ? 1 : F;
	const double baseChamfer = rng.Chance(.4) ? 2 : 0;
	const int spine = SpineRow(0, cv.D);
	int towers = in.s->towers >= 0 ? in.s->towers : (cv.W >= 1.5 * cv.D ? 2 : 1);
	towers = qBound(base < F ? 1 : 0, towers, 3);
	// The towers: centred across, spread along; as deep as half to most of
	// the base, the same parity as it so the corridor stays on its rows.
	int td = qBound(qMin(12, cv.D), int(std::round(cv.D * rng.Range(.55, .8))), cv.D - 2);
	if((cv.D - td) % 2)
		--td;
	const int ty0 = (cv.D - td) / 2;
	const int tw = qBound(n + 6, int(std::round(cv.W * rng.Range(.35, .55) / qMax(1, towers))), cv.W / qMax(1, towers) - 2);
	const double towerChamfer = rng.Int(0, 2);
	const bool crown = rng.Chance(.5) && F - base >= 3;
	cv.bandDecks << 0;
	for(int d = 0; d < F; ++d)
	{
		if(d < base || towers == 0)
		{
			cv.Box(d, 0, 0, cv.W, cv.D, baseChamfer);
			AddCorridors(cv, d, 0, cv.W, 0, cv.D, qMin(6, cv.W / 6));
			if(d == base - 1 && towers > 0)
				cv.bandDecks << d;
			continue;
		}
		for(int t = 0; t < towers; ++t)
		{
			const int mid = int(std::round(cv.W * (t + .5) / towers));
			int x0 = mid - tw / 2, x1 = x0 + tw, y0 = ty0, y1 = ty0 + td;
			if(crown && d == F - 1)
			{
				++x0; --x1; ++y0; --y1;
			}
			cv.Box(d, x0, y0, x1, y1, towerChamfer);
			const int ends = qBound(0, (x1 - x0 - (n + 2)) / 2 - 1, 5);
			cv.Corridor(d, x0 + ends, spine, x1 - 1 - ends, spine + 1);
		}
	}
	cv.bandDecks << F - 1;
	// A stair core beside the corridor in each tower, up to its top; with
	// no towers, one in the middle of the base.
	for(int t = 0; t < qMax(1, towers); ++t)
	{
		Core c;
		c.deckLo = 0;
		c.deckHi = F - 1;
		c.x = int(std::round(cv.W * (t + .5) / qMax(1, towers))) - (n + 2) / 2;
		c.y = spine + 2;
		c.away = 1;
		cv.cores << c;
	}
	AddEntrance(cv, cv.W / 2, spine);
}

// Stepped tiers that grow smaller every few floors, ending in a spire.
void StyleStepped(Canvas& cv, const StyleInput& in)
{
	Rng& rng = *in.rng;
	const int n = in.stairCells;
	const int F = in.s->decks > 0 ? in.s->decks : rng.Int(8, 12);
	cv.W = Cells(in.s->lengthFeet > 0 ? in.s->lengthFeet : 140, in.cellFeet, 16);
	cv.D = Cells(in.s->widthFeet > 0 ? in.s->widthFeet : 140, in.cellFeet, 14);
	const int every = rng.Int(2, 3);
	const int step = rng.Int(1, 2);
	const int spire = rng.Int(1, 3);
	cv.decks.resize(F + spire);
	cv.windows = "alternate";
	const int spine = SpineRow(0, cv.D);
	// The smallest a tier with rooms may be: the stairs, a corridor and a
	// room each side.
	const int leastW = n + 6, leastD = 12;
	int last = 0;
	cv.bandDecks << 0;
	for(int d = 0; d < F; ++d)
	{
		const int inset = (d / every) * step;
		const int x0 = inset, x1 = cv.W - inset, y0 = inset, y1 = cv.D - inset;
		if(x1 - x0 < leastW || y1 - y0 < leastD)
			break;
		const double chamfer = qMin(1 + d / every, 3);
		cv.Box(d, x0, y0, x1, y1, chamfer);
		AddCorridors(cv, d, x0, x1, y0, y1, qBound(0, (x1 - x0 - (n + 2)) / 2 - 1, 5));
		if((d + 1) % every == 0)
			cv.bandDecks << d;
		last = d;
	}
	cv.bandDecks << last;
	// The spire: hull only, smaller each deck.
	const int top = last + 1;
	cv.decks.resize(top + spire);
	for(int i = 0; i < spire; ++i)
	{
		const double half = qMax(1.0, 3.0 - i);
		cv.Box(top + i, cv.W / 2.0 - half, cv.D / 2.0 - half, cv.W / 2.0 + half, cv.D / 2.0 + half, half > 1 ? 1 : 0);
		cv.decks[top + i].rooms = false;
	}
	Core c;
	c.deckLo = 0;
	c.deckHi = last;
	c.x = cv.W / 2 - (n + 2) / 2;
	c.y = spine + 2;
	cv.cores << c;
	AddEntrance(cv, cv.W / 2, spine);
}

// Wings round a courtyard: closed (4 wings), a U (3) or an L (2).
void StyleCourtyard(Canvas& cv, const StyleInput& in)
{
	Rng& rng = *in.rng;
	const int n = in.stairCells;
	const int F = in.s->decks > 0 ? in.s->decks : rng.Int(2, 4);
	cv.W = Cells(in.s->lengthFeet > 0 ? in.s->lengthFeet : 200, in.cellFeet, 26);
	cv.D = Cells(in.s->widthFeet > 0 ? in.s->widthFeet : 160, in.cellFeet, 22);
	const int wd = rng.Int(7, 9);
	const int wings = qBound(2, in.s->wings >= 2 ? in.s->wings : rng.Int(3, 4), 4);
	const bool pavilions = F >= 2 && rng.Chance(.6);
	cv.decks.resize(F + (pavilions ? 1 : 0));
	cv.windows = "alternate";
	const int r = wd / 2 - 1;				// The corridor's lower row in a wing along x.
	const bool north = wings == 4, east = wings >= 3;
	for(int d = 0; d < F; ++d)
	{
		cv.Box(d, 0, 0, cv.W, wd);									// South, the front.
		cv.Box(d, 0, 0, wd, cv.D);									// West.
		if(east)
			cv.Box(d, cv.W - wd, 0, cv.W, cv.D);
		if(north)
			cv.Box(d, 0, cv.D - wd, cv.W, cv.D);
		// A corridor down the middle of each wing, meeting at the corners.
		const int eastRow = cv.W - wd + r;
		cv.Corridor(d, r, r, east ? eastRow + 1 : cv.W - 4, r + 1);
		cv.Corridor(d, r, r, r + 1, north ? cv.D - wd + r + 1 : cv.D - 4);
		if(east)
			cv.Corridor(d, eastRow, r, eastRow + 1, north ? cv.D - wd + r + 1 : cv.D - 4);
		if(north)
			cv.Corridor(d, r, cv.D - wd + r, eastRow + 1, cv.D - wd + r + 1);
	}
	cv.bandDecks << 0 << F - 1;
	if(pavilions)
	{
		// Corner pavilions a deck higher, hull only.
		QList<QPointF> corners;
		corners << QPointF(0, 0) << QPointF(cv.W - wd, 0);
		if(north || !east)
			corners << QPointF(0, cv.D - wd);
		if(north)
			corners << QPointF(cv.W - wd, cv.D - wd);
		if(east && !north)
			corners << QPointF(cv.W - wd, cv.D - wd);
		for(const QPointF& c : corners)
			cv.Box(F, c.x(), c.y(), c.x() + wd, c.y() + wd, 1);
		cv.decks[F].rooms = false;
	}
	// The stairs in the front wing, beside its corridor on the courtyard side.
	Core c;
	c.deckLo = 0;
	c.deckHi = F - 1;
	c.x = cv.W / 2 + 3;
	c.y = r + 2;
	c.away = 1;
	if(c.y + 1 < wd)
		cv.cores << c;
	AddEntrance(cv, cv.W / 2, r);
	Q_UNUSED(n);
}

// Buildings: shared pieces ----------------------------------------------------

QPolygonF Rect(double x0, double y0, double x1, double y1)
{
	return QPolygonF(QRectF(QPointF(x0, y0), QPointF(x1, y1)));
}

// An octagon round (cx, cy), 'r' cells to each side, its corners cut at 45
// degrees on whole cells; below 2 cells a square.
QPolygonF Oct(double cx, double cy, double r)
{
	if(r < 2)
		return Rect(cx - r, cy - r, cx + r, cy + r);
	const double c = std::round(r * .59);
	QPolygonF p;
	p << QPointF(cx - r + c, cy - r) << QPointF(cx + r - c, cy - r) << QPointF(cx + r, cy - r + c) << QPointF(cx + r, cy + r - c)
	  << QPointF(cx + r - c, cy + r) << QPointF(cx - r + c, cy + r) << QPointF(cx - r, cy + r - c) << QPointF(cx - r, cy - r + c);
	return p;
}

// An oval outline of 16 sides on whole cells, 'rx' and 'ry' cells from
// (cx, cy) to the middle of the sides at the ends of the axes, which are
// straight (a bridge's front wall, a door); Disc is the round one.
QPolygonF Oval(double cx, double cy, double rx, double ry)
{
	QPolygonF p;
	const double k16 = 1 / std::cos(M_PI / 16);
	for(int k = 0; k < 16; ++k)
	{
		const double a = (k + .5) * M_PI / 8;
		const QPointF q(std::round(cx + rx * k16 * std::cos(a)), std::round(cy + ry * k16 * std::sin(a)));
		if(p.isEmpty() || p.last() != q)
			p << q;
	}
	if(p.size() > 1 && p.first() == p.last())
		p.removeLast();
	return p;
}

QPolygonF Disc(double cx, double cy, double r)
{
	return Oval(cx, cy, r, r);
}

QJsonObject PaintArgs(const char* name, const char* colour, double shine = 20, double reflect = .05, double selfLit = 0)
{
	QJsonObject o;
	o["name"] = name;
	o["colour"] = colour;
	o["shine"] = shine;
	o["reflect"] = reflect;
	if(selfLit > 0)
	{
		o["selfLit"] = selfLit;
		o["glow"] = colour;
	}
	return o;
}

// A block with rooms on floors 0 to floors - 1: a corridor along x through
// its middle, stairs beside it (on the far side from the front) when there
// is more than one floor, and the way in on its front (y0). Returns the
// corridor's lower row.
int RoomedBlock(Canvas& cv, int n, int x0, int y0, int x1, int y1, int floors, bool entrance)
{
	const int r = SpineRow(y0, y1);
	const int ends = qBound(1, (x1 - x0) / 8, 4);
	for(int d = 0; d < floors; ++d)
	{
		cv.Box(d, x0, y0, x1, y1);
		cv.Corridor(d, x0 + ends, r, x1 - 1 - ends, r + 1);
	}
	if(floors > 1)
	{
		Core c;
		c.deckLo = 0;
		c.deckHi = floors - 1;
		c.x = x0 + ends;
		c.y = r + 2;
		c.away = 1;
		cv.cores << c;
	}
	if(entrance)
		AddEntrance(cv, (x0 + x1) / 2, r);
	return r;
}

// A box whose long sides (along x) have a notch a cell deep and wide every
// 'every' cells: recessed balconies. They also break a long facade into
// faces of its own, which keeps the hull's faces (and the window linings
// that copy them) small.
QPolygonF NotchedBox(int x0, int y0, int x1, int y1, int every)
{
	QPolygonF p;
	QList<int> at;
	for(int x = x0 + every; x + 1 <= x1 - every / 2; x += every)
		at << x;
	p << QPointF(x0, y0);
	for(int x : at)
		p << QPointF(x, y0) << QPointF(x, y0 + 1) << QPointF(x + 1, y0 + 1) << QPointF(x + 1, y0);
	p << QPointF(x1, y0) << QPointF(x1, y1);
	for(int i = at.size() - 1; i >= 0; --i)
		p << QPointF(at.at(i) + 1, y1) << QPointF(at.at(i) + 1, y1 - 1) << QPointF(at.at(i), y1 - 1) << QPointF(at.at(i), y1);
	p << QPointF(x0, y1);
	return p;
}

// Apartment slabs, narrow enough for daylight in every flat, side by side
// on a podium with the lobby; small roof houses over the stairs.
void StyleResidential(Canvas& cv, const StyleInput& in)
{
	Rng& rng = *in.rng;
	const int n = in.stairCells;
	const int F = in.s->decks > 0 ? in.s->decks : rng.Int(5, 10);
	const int sd = rng.Chance(.5) ? 14 : 16;		// A slab's depth: the corridor and a flat each side.
	const int gap = rng.Int(8, 11);
	int slabs = in.s->towers > 0 ? in.s->towers : rng.Int(1, 2);
	cv.W = Cells(in.s->lengthFeet > 0 ? in.s->lengthFeet : 180, in.cellFeet, n + 16);
	if(in.s->widthFeet > 0)
	{
		cv.D = Cells(in.s->widthFeet, in.cellFeet, sd);
		slabs = qMin(slabs, qMax(1, (cv.D + gap) / (sd + gap)));
	}
	slabs = qBound(1, slabs, 3);
	const int used = slabs * sd + (slabs - 1) * gap;
	if(in.s->widthFeet <= 0)
		cv.D = used;
	const bool podium = slabs > 1 || rng.Chance(.5);
	const bool roof = rng.Chance(.7);
	cv.decks.resize(F + (roof ? 1 : 0));
	cv.windows = "all";
	cv.doorEvery[0] = 5;
	cv.doorEvery[1] = 7;
	cv.smallest = 12;
	const int ends = 3;
	const int ystart = (cv.D - used) / 2;
	QList<int> spines, starts;
	for(int i = 0; i < slabs; ++i)
	{
		starts << ystart + i * (sd + gap);
		spines << SpineRow(starts.last(), starts.last() + sd);
	}
	for(int d = 0; d < F; ++d)
	{
		if(d == 0 && podium)
		{
			cv.Box(0, 0, 0, cv.W, cv.D);
			for(int r : spines)
				cv.Corridor(0, ends, r, cv.W - 1 - ends, r + 1);
			if(slabs > 1)
				cv.Corridor(0, ends, spines.first(), ends + 1, spines.last() + 1);
			continue;
		}
		for(int i = 0; i < slabs; ++i)
		{
			cv.Poly(d, NotchedBox(0, starts.at(i), cv.W, starts.at(i) + sd, 8));
			cv.Corridor(d, ends, spines.at(i), cv.W - 1 - ends, spines.at(i) + 1);
		}
	}
	const int coreX = cv.W / 2 + 2;
	for(int i = 0; i < slabs; ++i)
	{
		Core c;
		c.deckLo = 0;
		c.deckHi = F - 1;
		c.x = coreX;
		c.y = spines.at(i) + 2;
		cv.cores << c;
		if(roof)
			cv.Box(F, coreX - 1, spines.at(i), coreX + n + 3, spines.at(i) + 4);
	}
	if(roof)
		cv.decks[F].rooms = false;
	cv.bandDecks << 0 << F - 1;
	AddEntrance(cv, cv.W / 2, spines.first());
}

// A factory: a big production hall with roof lights in rows (a sawtooth
// look), an office block at the front, chimneys at the back.
void StyleFactory(Canvas& cv, const StyleInput& in)
{
	Rng& rng = *in.rng;
	const int n = in.stairCells;
	cv.W = Cells(in.s->lengthFeet > 0 ? in.s->lengthFeet : 230, in.cellFeet, n + 26);
	cv.D = Cells(in.s->widthFeet > 0 ? in.s->widthFeet : 160, in.cellFeet, 30);
	const int officeF = in.s->decks > 0 ? qMax(2, in.s->decks) : rng.Int(3, 4);
	const int hallF = qMin(officeF - 1, rng.Int(1, 2));
	const int officeD = 13;
	const int officeW = qBound(n + 12, int(std::round(cv.W * rng.Range(.3, .42))), cv.W - 4);
	const int ox0 = rng.Chance(.5) ? (cv.W - officeW) / 2 : rng.Int(2, 6);
	const int ox1 = ox0 + officeW;
	const int hy0 = officeD, hy1 = cv.D;
	const int stacks = in.s->towers >= 0 ? qBound(0, in.s->towers, 3) : rng.Int(1, 2);
	const int stackTop = officeF + rng.Int(3, 6);
	const bool monitors = rng.Chance(.85);
	int top = qMax(officeF, hallF + (monitors ? 1 : 0));
	if(stacks)
		top = qMax(top, stackTop);
	cv.decks.resize(top);
	cv.windows = "alternate";
	cv.doorEvery[0] = 7;
	cv.doorEvery[1] = 11;
	cv.smallest = 14;
	const int hr = SpineRow(hy0, hy1);
	for(int d = 0; d < hallF; ++d)
	{
		cv.Box(d, 0, hy0, cv.W, hy1);
		AddCorridors(cv, d, 0, cv.W, hy0, hy1, 5);
	}
	const int orow = SpineRow(0, officeD);
	for(int d = 0; d < officeF; ++d)
	{
		cv.Box(d, ox0, 0, ox1, officeD);
		cv.Corridor(d, ox0 + 2, orow, ox1 - 3, orow + 1);
		if(d < hallF)
			cv.Corridor(d, ox1 - 5, orow, ox1 - 4, hr + 1);		// Into the hall.
	}
	Core c;
	c.deckLo = 0;
	c.deckHi = officeF - 1;
	c.x = ox0 + 2;
	c.y = orow + 2;
	cv.cores << c;
	if(monitors && hallF < top)
		for(int y = hy0 + 3; y + 2 <= hy1 - 2; y += 6)
		{
			const QPolygonF strip = Rect(3, y, cv.W - 3, y + 2);
			cv.Solid(hallF, hallF, strip);
			cv.ExtraPaint(PaintArgs("Roof glazing", "#2b3a44", 400, .45), hallF, strip);
		}
	for(int i = 0; i < stacks; ++i)
	{
		const QPolygonF stack = Oct(int(cv.W * (i + 1.0) / (stacks + 1)), hy1 - 3, 2);
		cv.Solid(0, stackTop - 1, stack);
		for(int d = stackTop - 1; d >= stackTop - 3; d -= 2)
			cv.ExtraPaint(PaintArgs("Chimney red", "#9e2b25"), d, stack);
	}
	cv.bandDecks << 0 << hallF - 1 << officeF - 1;
	AddEntrance(cv, (ox0 + ox1) / 2, orow);
}

// Power plants ----------------------------------------------------------------

// Coal or gas: a turbine hall, a tall boiler house behind it, chimneys, and
// coal silos or round gas tanks.
void StyleCombustion(Canvas& cv, const StyleInput& in)
{
	Rng& rng = *in.rng;
	const int n = in.stairCells;
	const bool gas = rng.Chance(.4);
	cv.industry = gas ? "natural gas power plant" : "coal power plant";
	const int hallW = Cells(in.s->lengthFeet > 0 ? in.s->lengthFeet : 160, in.cellFeet, n + 20);
	const int hallD = 14;
	const int bw = qBound(10, int(hallW * rng.Range(.3, .42)), hallW - 4);
	const int bd = rng.Int(10, 13);
	const int boilerTop = rng.Int(4, 6);
	const int stacks = in.s->towers > 0 ? qBound(1, in.s->towers, 3) : rng.Int(1, 3);
	const int stackTop = in.s->decks > 0 ? qMax(boilerTop + 2, in.s->decks) : rng.Int(11, 16);
	const int bx0 = rng.Chance(.5) ? 2 : hallW - bw - 2;
	cv.W = hallW;
	cv.D = hallD + bd + 5;
	cv.decks.resize(stackTop);
	RoomedBlock(cv, n, 0, 0, hallW, hallD, 2, true);
	cv.Solid(0, boilerTop - 1, Rect(bx0, hallD, bx0 + bw, hallD + bd));
	for(int i = 0; i < stacks; ++i)
	{
		const QPolygonF stack = Oct(bx0 + int(bw * (i + 1.0) / (stacks + 1)), hallD + bd + 2, 2);
		cv.Solid(0, stackTop - 1, stack);
		for(int d = stackTop - 1; d >= stackTop - 3; d -= 2)
			cv.ExtraPaint(PaintArgs("Chimney red", "#9e2b25"), d, stack);
	}
	// Silos or tanks on the free side of the boiler house, behind the hall.
	const int count = rng.Int(2, 3);
	const bool right = bx0 == 2;
	for(int i = 0; i < count; ++i)
	{
		const int cx = right ? bx0 + bw + 3 + i * 6 : bx0 - 3 - i * 6;
		if(cx - 3 < 0 || cx + 3 > hallW)
			break;
		if(gas)
		{
			const int radii[4] = { 2, 3, 3, 2 };
			for(int d = 0; d < 4; ++d)
				cv.Solid(d, d, Oct(cx, hallD + 3, radii[d]));
		}
		else
			cv.Solid(0, 3, Oct(cx, hallD + 3, 3));
	}
	cv.bandDecks << 0 << 1;
}

// Fission: a turbine hall, the reactor's containment (a cylinder with a
// dome) behind it, and cooling towers.
void StyleFission(Canvas& cv, const StyleInput& in)
{
	Rng& rng = *in.rng;
	const int n = in.stairCells;
	cv.industry = "nuclear power plant";
	const int hallW = qMax(n + 16, rng.Int(26, 32)), hallD = 14;
	const int R = rng.Int(6, 7);
	const int towers = in.s->towers >= 0 ? qBound(0, in.s->towers, 3) : rng.Int(1, 2);
	const int TR = rng.Int(8, 10);
	const int TH = in.s->decks > 0 ? qMax(4, in.s->decks) : rng.Int(8, 11);
	cv.W = hallW + towers * (2 * TR + 4) + 2;
	cv.D = qMax(hallD + 2 * R + 1, 2 * TR + 2);
	cv.decks.resize(qMax(7, TH));
	RoomedBlock(cv, n, 0, 0, hallW, hallD, 2, true);
	const int rcx = rng.Int(R + 1, hallW - R - 1), rcy = hallD + R;
	cv.Solid(0, 3, Oct(rcx, rcy, R));
	const int dome[3] = { R - 1, R - 3, qMax(2, R - 5) };
	for(int i = 0; i < 3; ++i)
		cv.Solid(4 + i, 4 + i, Oct(rcx, rcy, dome[i]));
	// The towers: wide at the foot, narrowest about two thirds up, a little
	// wider again at the top.
	for(int i = 0; i < towers; ++i)
	{
		const int cx = hallW + 4 + TR + i * (2 * TR + 4), cy = cv.D / 2;
		for(int d = 0; d < TH; ++d)
		{
			const double t = TH > 1 ? double(d) / (TH - 1) : 0;
			const double f = t < .7 ? 1 - .35 * (1 - (1 - t / .7) * (1 - t / .7)) : .65 + (t - .7) / .3 * .1;
			cv.Solid(d, d, Oct(cx, cy, qMax(2.0, std::round(TR * f))));
		}
	}
	cv.bandDecks << 0 << 1;
}

// Fusion: a control building, the reactor's ring beside it with a steady
// glow round it, the central column, and rows of radiator fins.
void StyleFusion(Canvas& cv, const StyleInput& in)
{
	Rng& rng = *in.rng;
	const int n = in.stairCells;
	cv.industry = "nuclear power plant";
	const int cW = qMax(n + 16, rng.Int(26, 32)), cD = 14;
	const int Ro = rng.Int(9, 11), Ri = Ro - rng.Int(3, 4);
	const int cx = cW / 2, cy = cD + Ro;
	const int fins = in.s->towers > 0 ? qBound(2, in.s->towers, 10) : rng.Int(4, 6);
	const int finLen = rng.Int(10, 14), finTop = rng.Int(3, 5);
	const int fx0 = qMax(cW, cx + Ro) + 3;
	cv.W = fx0 + fins * 3 + 1;
	cv.D = qMax(cD + 2 * Ro + 1, finLen + 3);
	cv.decks.resize(qMax(5, finTop));
	RoomedBlock(cv, n, 0, 0, cW, cD, 2, true);
	const QPolygonF outer = Oct(cx, cy, Ro), inner = Oct(cx, cy, Ri);
	for(int i = 0; i < 8; ++i)
	{
		QPolygonF q;
		q << outer.at(i) << outer.at((i + 1) % 8) << inner.at((i + 1) % 8) << inner.at(i);
		cv.Solid(0, 2, q);
		cv.ExtraPaint(PaintArgs("Plasma glow", "#7fd6ff", 200, .2, 1), 1, q);
	}
	cv.Solid(0, 4, Oct(cx, cy, 2));
	// The fins on a low base joined to the control building.
	cv.Solid(0, 0, Rect(cW, 2, fx0 + fins * 3 - 2, 4));
	for(int i = 0; i < fins; ++i)
	{
		const QPolygonF fin = Rect(fx0 + i * 3, 2, fx0 + i * 3 + 1, 2 + finLen);
		cv.Solid(0, finTop - 1, fin);
	}
	cv.bandDecks << 0 << 1;
}

// Wind: a small control building and a row of turbines: a mast, the
// nacelle on top, and the rotor's blades across the wind.
void StyleWind(Canvas& cv, const StyleInput& in)
{
	Rng& rng = *in.rng;
	const int n = in.stairCells;
	cv.industry = "wind power plant";
	const int bW = rng.Int(26, 32), bD = 14;
	const int masts = in.s->towers > 0 ? qBound(1, in.s->towers, 8) : rng.Int(3, 5);
	// Long blades (the user found them stubby, 2026-12-02): about 45 ft,
	// a cell thick (the hull takes nothing thinner).
	const int B = qMax(6, int(std::round(rng.Range(40, 50) / in.cellFeet)));	// Blade length, cells.
	const int Bv = qMax(2, int(std::round(B * in.cellFeet / 12.0)));		// The same in decks.
	const int H = in.s->decks > 0 ? qMax(Bv + 3, in.s->decks) : qMax(Bv + 3, rng.Int(10, 13));
	const int S = 2 * B + 4;
	const int my = qMax(bD / 2, B + 1);
	// The battery hall behind it: the battery for what the turbines make
	// takes about 1,100 cells by 3 decks besides the building.
	const int hd = (1100 + 3 * bW - 1) / (3 * bW);
	cv.W = bW + 6 + B + (masts - 1) * S + 4;
	cv.D = qMax(my + B + 2, bD + hd);
	cv.decks.resize(H + Bv);
	RoomedBlock(cv, n, 0, 0, bW, bD, 2, true);
	cv.Solid(0, 2, Rect(1, bD, bW - 1, bD + hd));
	const QJsonObject tips = PaintArgs("Blade tips", "#b3302a");
	for(int i = 0; i < masts; ++i)
	{
		const int mx = bW + 6 + B + i * S;
		cv.Solid(0, H - 1, Rect(mx, my, mx + 1, my + 1));
		cv.Solid(H - 1, H - 1, Rect(mx - 2, my, mx + 2, my + 1));			// The nacelle.
		const int bx = mx + 2;
		cv.Solid(H - 1, H - 1, Rect(bx, my - B, bx + 1, my + 1 + B));		// Blades across,
		cv.Solid(H, H + Bv - 1, Rect(bx, my, bx + 1, my + 1));				// up,
		cv.Solid(H - 1 - Bv, H - 2, Rect(bx, my, bx + 1, my + 1));			// and down.
		cv.ExtraPaint(tips, H - 1, Rect(bx, my - B, bx + 1, my - B + 1));
		cv.ExtraPaint(tips, H - 1, Rect(bx, my + B, bx + 1, my + B + 1));
		cv.ExtraPaint(tips, H + Bv - 1, Rect(bx, my, bx + 1, my + 1));
		cv.ExtraPaint(tips, H - 1 - Bv, Rect(bx, my, bx + 1, my + 1));
	}
	cv.bandDecks << 0;
}

// Solar: a control building and a solar tower: a field of mirrors in rings
// round a tall tower with a glowing receiver at the top.
void StyleSolar(Canvas& cv, const StyleInput& in)
{
	Rng& rng = *in.rng;
	const int n = in.stairCells;
	cv.industry = "solar power plant";
	const int bW = rng.Int(28, 30), bD = 12;
	const int rings = in.s->towers > 0 ? qBound(1, in.s->towers, 6) : rng.Int(3, 4);
	const int R0 = 5, step = 3;
	const int Rmax = R0 + step * (rings - 1) + 2;
	const int H = in.s->decks > 0 ? qMax(4, in.s->decks) : rng.Int(10, 14);
	const int fx = bW + 3 + Rmax, fy = qMax(bD / 2, Rmax);
	cv.W = fx + Rmax + 2;
	cv.D = qMax(fy + Rmax + 2, bD + 15);
	cv.decks.resize(H);
	RoomedBlock(cv, n, 0, 0, bW, bD, 2, true);
	// Two storage tanks behind the building (hot and cold salt, which keep
	// the heat for the night): room for the battery.
	cv.Solid(0, 3, Oct(7, bD + 7, 7));
	cv.Solid(0, 3, Oct(bW - 7, bD + 7, 7));
	cv.Solid(0, H - 1, Oct(fx, fy, 2));
	cv.Solid(H - 2, H - 1, Oct(fx, fy, 3));
	for(int d = H - 2; d < H; ++d)
		cv.ExtraPaint(PaintArgs("Receiver glow", "#ffc861", 200, .2, 1), d, Oct(fx, fy, 3));
	// Dark blue glass, as a field of heliostats looks from above; the
	// tower in the building's own trim, so that the plant is one piece.
	for(int d = 0; d < H - 2; ++d)
		cv.ExtraPaint(QJsonObject{ { "role", "bands" } }, d, Oct(fx, fy, 2));
	const QJsonObject mirror = PaintArgs("Mirror glass", "#2c4a6e", 900, .8);
	for(int k = 0; k < rings; ++k)
	{
		const double Rk = R0 + step * k;
		const int count = int(2 * M_PI * Rk / 3.4);
		for(int j = 0; j < count; ++j)
		{
			const double a = 2 * M_PI * (j + (k % 2) * .5) / count;
			const int px = int(std::floor(fx + Rk * std::cos(a))), py = int(std::floor(fy + Rk * std::sin(a)));
			// Panels face the tower: long across the line to it.
			const bool alongY = std::fabs(std::cos(a)) > .7;
			const QPolygonF panel = alongY ? Rect(px, py, px + 1, py + 2) : Rect(px, py, px + 2, py + 1);
			const QRectF box = panel.boundingRect();
			if(box.left() < bW + 1 && box.top() < bD + 1)
				continue;
			if(box.left() < 0 || box.top() < 0 || box.right() > cv.W || box.bottom() > cv.D)
				continue;
			cv.Solid(0, 0, panel);
			cv.ExtraPaint(mirror, 0, panel);
		}
	}
	cv.bandDecks << 0;
}

// Water: a dam across the valley, thinner towards the top, a spillway in
// the middle, the powerhouse with its penstocks at the foot.
void StyleHydro(Canvas& cv, const StyleInput& in)
{
	Rng& rng = *in.rng;
	const int n = in.stairCells;
	cv.industry = "hydroelectric plant";
	cv.W = Cells(in.s->lengthFeet > 0 ? in.s->lengthFeet : 300, in.cellFeet, 44);
	const int H = in.s->decks > 0 ? qMax(4, in.s->decks) : rng.Int(6, 9);
	const int T0 = rng.Int(8, 11), Tt = 3;
	const int pW = qBound(n + 16, int(cv.W * rng.Range(.3, .42)), cv.W - 6), pD = 13;
	const int px0 = qBound(2, (cv.W - pW) / 2 + rng.Int(-6, 6), cv.W - pW - 2);
	const int yb = pD + T0;
	cv.D = yb;
	cv.decks.resize(H);
	RoomedBlock(cv, n, px0, 0, px0 + pW, pD, 2, true);
	const int sw = rng.Int(3, 5), mid = cv.W / 2;
	auto thick = [&](int d) { return T0 - int(std::round(d * double(T0 - Tt) / qMax(1, H - 1))); };
	for(int d = 0; d < H; ++d)
	{
		const int y0 = yb - thick(d);
		if(d >= H - 2)
		{
			cv.Solid(d, d, Rect(0, y0, mid - sw, yb));
			cv.Solid(d, d, Rect(mid + sw, y0, cv.W, yb));
		}
		else
			cv.Solid(d, d, Rect(0, y0, cv.W, yb));
	}
	const int pens = rng.Int(2, 3);
	const QJsonObject steel = PaintArgs("Penstock steel", "#5d6266", 300, .3);
	for(int i = 0; i < pens; ++i)
	{
		const int px = px0 + int(pW * (i + 1.0) / (pens + 1)) - 1;
		for(int d = 2; d <= H - 2; ++d)
		{
			const int y0 = yb - thick(d);
			const QPolygonF pipe = Rect(px, y0 - 1, px + 2, y0);
			cv.Solid(d, d, pipe);
			cv.ExtraPaint(steel, d, pipe);
		}
	}
	cv.bandDecks << 0 << 1;
}

// Ships ----------------------------------------------------------------------

// A long hull tapering to the bow, with engine pods on pylons aft.
void StyleCruiser(Canvas& cv, const StyleInput& in)
{
	Rng& rng = *in.rng;
	const int decks = in.s->decks > 0 ? in.s->decks : 3;
	cv.W = Cells(in.s->lengthFeet > 0 ? in.s->lengthFeet : 210, in.cellFeet, 24);
	cv.D = Cells(in.s->widthFeet > 0 ? in.s->widthFeet : 110, in.cellFeet, 14);
	cv.decks.resize(decks);
	cv.doorEvery[0] = 3;
	cv.doorEvery[1] = 5;
	const int pairs = in.s->wings >= 0 ? qBound(0, in.s->wings / 2, 2) : rng.Int(1, 1);
	// The pods take the outer part of the width.
	const double podW = pairs ? qBound(3.0, std::round(cv.D * rng.Range(.12, .16)), 6.0) : 0;
	const double gap = pairs ? rng.Int(1, 2) : 0;
	const double h0 = std::floor(pairs ? cv.D / 2.0 - podW - gap : cv.D / 2.0);
	const double yc = cv.D / 2.0;
	const double taper = cv.W * rng.Range(.62, .74);
	for(int d = 0; d < decks; ++d)
	{
		const double h = qMax(3.0, h0 - d);
		const double xa = d * rng.Int(1, 2), xb = cv.W - d * rng.Int(2, 4);
		// The top deck ends in a flat nose, a straight wall for the
		// bridge's windows (they need a straight cell edge to the outside).
		const double tip = d == decks - 1 ? qMin(h, 3.0) : 1;
		QPolygonF p;
		p << QPointF(xa + 1, yc - h) << QPointF(taper, yc - h) << QPointF(xb, yc - tip) << QPointF(xb, yc + tip)
		  << QPointF(taper, yc + h) << QPointF(xa + 1, yc + h) << QPointF(xa, yc + h - 1) << QPointF(xa, yc - h + 1);
		cv.Poly(d, p);
		const int r = int(yc) - 1;
		cv.Corridor(d, int(xa) + (d == 0 ? 7 : 3), r, int(taper) - (d == decks - 1 ? 5 : 2), r + 1);
	}
	for(int i = 0; i < pairs; ++i)
	{
		const double len = cv.W * rng.Range(.32, .42) - i * 4;
		const double x0 = i * 3;
		const double inner = yc + h0 + gap + i * (podW + 1);
		for(int side = -1; side <= 1; side += 2)
		{
			const double y0 = side > 0 ? inner : cv.D - inner - podW;
			QPolygonF pod;
			pod << QPointF(x0, y0) << QPointF(x0 + len - 2, y0) << QPointF(x0 + len, y0 + 1)
				<< QPointF(x0 + len, y0 + podW - 1) << QPointF(x0 + len - 2, y0 + podW) << QPointF(x0, y0 + podW);
			cv.Poly(0, pod);
			cv.decks[0].solid << pod;
			cv.accent << qMakePair(0, pod);
			// The pylon to the hull.
			const double px0 = x0 + len * .25, px1 = px0 + 3;
			QPolygonF pylon;
			if(side > 0)
				pylon << QPointF(px0, yc + h0 - 1) << QPointF(px1, yc + h0 - 1) << QPointF(px1, y0 + 1) << QPointF(px0, y0 + 1);
			else
				pylon << QPointF(px0, y0 + podW - 1) << QPointF(px1, y0 + podW - 1) << QPointF(px1, yc - h0 + 1) << QPointF(px0, yc - h0 + 1);
			cv.Poly(0, pylon);
			cv.decks[0].solid << pylon;
			cv.accent << qMakePair(0, pylon);
		}
	}
	Core c;
	c.deckLo = 0;
	c.deckHi = decks - 1;
	c.stairs = false;
	c.x = int(cv.W * .45);
	c.y = int(yc) + 1;
	cv.cores << c;
	// The way in: a passage from the corridor out to the starboard side.
	cv.PassageOut(0, int(cv.W * .55), int(yc) - 2, 0, -1);
}

// A wedge narrowing to the bow, with a tower aft for the bridge.
void StyleWedge(Canvas& cv, const StyleInput& in)
{
	Rng& rng = *in.rng;
	const int decks = qMax(2, in.s->decks > 0 ? in.s->decks : 4);
	cv.W = Cells(in.s->lengthFeet > 0 ? in.s->lengthFeet : 220, in.cellFeet, 28);
	cv.D = Cells(in.s->widthFeet > 0 ? in.s->widthFeet : 110, in.cellFeet, 16);
	const bool head = decks >= 4;			// The tower: a neck and a bridge head.
	cv.decks.resize(decks + (head ? 1 : 0));
	if(head)
		cv.decks[decks].rooms = false;		// The sensor domes.
	const double yc = cv.D / 2.0, h0 = std::floor(cv.D / 2.0);
	const int layers = decks - (head ? 2 : 1);
	for(int d = 0; d < layers; ++d)
	{
		// Each layer smaller: in from the sides and back from the bow.
		const double in2 = d * 2.0;
		const double xa = d * 2.0, xb = cv.W - d * cv.W * .14;
		auto half = [&](double x) { return h0 * (1 - x / cv.W) + 1 - in2; };
		const double ha = half(xa);
		double xe = xb;
		while(xe > xa + 4 && half(xe) < 2)
			xe -= 1;
		QPolygonF p;
		p << QPointF(xa, yc - ha + 2) << QPointF(xa + 2, yc - ha) << QPointF(xe, yc - qMax(1.0, half(xe)))
		  << QPointF(xe, yc + qMax(1.0, half(xe))) << QPointF(xa + 2, yc + ha) << QPointF(xa, yc + ha - 2);
		cv.Poly(d, p);
		const int r = int(yc) - 1;
		cv.Corridor(d, int(xa) + (d == 0 ? 7 : 3), r, int(xa + (xe - xa) * .7), r + 1);
		if(d > 0)
			cv.bandDecks << d;
	}
	// The tower over the aft part: the bridge on top. On whole cells, so
	// that its walls are straight cell edges the bridge's windows can go
	// in. With four decks or more it is a neck and a wider bridge head over
	// it, with two sensor domes on top.
	const int tw = 2 * int(qBound(3.0, std::round(cv.D * rng.Range(.15, .2)), h0 - 3));
	const double tx0 = std::round(cv.W * rng.Range(.05, .09)) + (layers - 1) * 2;
	const double tx1 = tx0 + std::round(qMax(14.0, cv.W * rng.Range(.18, .24)));
	const double ty0 = std::floor(yc) - tw / 2;
	const int r = int(yc) - 1;
	cv.Box(layers, tx0, ty0, tx1, ty0 + tw, 1);
	cv.Corridor(layers, int(tx0) + 1, r, int(tx1) - (head ? 2 : 6), r + 1);
	int top = layers;
	if(head)
	{
		top = layers + 1;
		const double hx0 = tx0 - 1, hx1 = tx1 + 3, hy0 = qMax(0.0, ty0 - 3), hy1 = qMin(double(cv.D), ty0 + tw + 3);
		cv.Box(top, hx0, hy0, hx1, hy1, 2);
		cv.Corridor(top, int(hx0) + 2, r, int(hx1) - 6, r + 1);
		cv.accent << qMakePair(top, Rect(hx0, hy0, hx1, hy1));
		for(const double y : { hy0 + 1, hy1 - 4 })
		{
			const QPolygonF dome = Canvas::BoxOutline(hx0 + 2, y, hx0 + 5, y + 3, 1);
			cv.Solid(top + 1, top + 1, dome);
			cv.accent << qMakePair(top + 1, dome);
		}
	}
	else
		cv.accent << qMakePair(layers, QPolygonF(QRectF(tx0, ty0, tx1 - tx0, tw)));
	Core c;
	c.deckLo = 0;
	c.deckHi = top;
	c.stairs = false;
	c.x = int(tx0) + 3;
	c.y = int(yc) + 1;
	cv.cores << c;
	// The way in at the stern: the sides are diagonal, with no straight wall
	// for a door.
	cv.PassageOut(0, 6, int(yc) - 1, -1, 0);
}

// A boxy freighter: big holds, a bridge block on top at the bow.
void StyleFreighter(Canvas& cv, const StyleInput& in)
{
	Rng& rng = *in.rng;
	const int decks = qMax(2, in.s->decks > 0 ? in.s->decks : 3);
	cv.W = Cells(in.s->lengthFeet > 0 ? in.s->lengthFeet : 200, in.cellFeet, 24);
	cv.D = Cells(in.s->widthFeet > 0 ? in.s->widthFeet : 70, in.cellFeet, 12);
	cv.decks.resize(decks);
	cv.doorEvery[0] = 5;
	cv.doorEvery[1] = 9;
	cv.smallest = 8;
	const double yc = cv.D / 2.0, h = std::floor(cv.D / 2.0);
	const double aft = rng.Int(1, 2), bow = qMin(h - 1, double(rng.Int(3, 6)));
	for(int d = 0; d + 1 < decks; ++d)
	{
		QPolygonF p;
		p << QPointF(aft, yc - h) << QPointF(cv.W - bow, yc - h) << QPointF(cv.W, yc - h + bow) << QPointF(cv.W, yc + h - bow)
		  << QPointF(cv.W - bow, yc + h) << QPointF(aft, yc + h) << QPointF(0, yc + h - aft) << QPointF(0, yc - h + aft);
		cv.Poly(d, p);
		const int r = int(yc) - 1;
		cv.Corridor(d, (d == 0 ? 8 : 4), r, int(cv.W - bow) - 3, r + 1);
	}
	// The bridge block at the bow, on top.
	const double bw = qMin(h * 2 - 2, qMax(8.0, std::round(h * rng.Range(1.0, 1.4))));
	const double bx1 = cv.W - bow - 1, bx0 = bx1 - qMax(14.0, cv.W * rng.Range(.18, .25));
	cv.Box(decks - 1, bx0, yc - bw / 2, bx1, yc + bw / 2, 1);
	const int r = int(yc) - 1;
	cv.Corridor(decks - 1, int(bx0) + 1, r, int(bx1) - 6, r + 1);
	cv.accent << qMakePair(decks - 1, QPolygonF(QRectF(bx0, yc - bw / 2, bx1 - bx0, bw)));
	cv.bandDecks << decks - 1;
	Core c;
	c.deckLo = 0;
	c.deckHi = decks - 1;
	c.stairs = false;
	c.x = int(bx0) + 2;
	c.y = int(yc) + 1;
	cv.cores << c;
	cv.PassageOut(0, int(cv.W * .5), int(yc) - 2, 0, -1);
}

// Ladders joining decks lo to hi: two cells along x from (x, y).
void AddLadders(Canvas& cv, int lo, int hi, int x, int y)
{
	Core c;
	c.deckLo = lo;
	c.deckHi = hi;
	c.stairs = false;
	c.x = x;
	c.y = y;
	cv.cores << c;
}

const QJsonObject& EngineGlow()
{
	static const QJsonObject o = PaintArgs("Drive glow", "#7fc4ff", 40, .1, .9);
	return o;
}

// A saucer and an engineering hull, in the proportions of two kinds of
// starship, picked by the seed: a big round saucer some seven tenths of the
// ship's length over a shorter engineering hull (as the Galaxy and the
// Enterprise-D), or a smaller ship with a longer, oval saucer (as Voyager).
// The saucer has a ring corridor round its middle with rooms in and out of
// it, on two decks (three from six decks up); more decks make the
// engineering hull deeper. Two nacelles on pylons, well out to the sides
// and clear of the saucer.
void StyleSaucer(Canvas& cv, const StyleInput& in)
{
	// After the user's references (hullsheets/saucer-engineering, the STL
	// models measured 1 December 2026), L the whole length: a saucer at the
	// bow 0.4 to 0.5 L long, round (the original, NX), wider than long
	// (Galaxy, about 1.45 times) or a little narrower (Sovereign, Intrepid);
	// a slim engineering hull 0.12 to 0.2 L wide from under the saucer's aft
	// half to short of the stern; the nacelles 0.4 to 0.55 L long making the
	// stern, 0.14 to 0.19 L out from the middle, level with the saucer or
	// above it on pylons from the engineering hull.
	Rng& rng = *in.rng;
	const int decks = qMax(3, in.s->decks > 0 ? in.s->decks : 4);
	const int saucerDecks = decks == 3 ? 1 : decks <= 5 ? 2 : 3;
	const int eng = decks - saucerDecks;		// The engineering hull: decks 0 to eng - 1.
	const int kind = rng.Int(0, 2);				// 0 round, 1 wide (Galaxy), 2 long (Sovereign, Intrepid).
	cv.W = Cells(in.s->lengthFeet > 0 ? in.s->lengthFeet : kind == 1 ? 240 : kind == 2 ? 200 : 180, in.cellFeet, 30);
	// The saucer's half length and half width.
	const int rx = qMax(6, int(std::round(cv.W * (kind == 2 ? rng.Range(.24, .27) : rng.Range(.2, .245)))));
	int ry = int(std::round(rx * (kind == 1 ? rng.Range(1.3, 1.45) : kind == 2 ? rng.Range(.8, .9) : 1.0)));
	const int ny0 = int(std::round(cv.W * rng.Range(.14, .19)));	// The nacelles' middle line, out from the middle.
	cv.D = in.s->widthFeet > 0 ? Cells(in.s->widthFeet, in.cellFeet, 20) : 2 * qMax(ry, ny0 + 3) + 4;
	ry = qMin(ry, cv.D / 2 - 1);
	cv.decks.resize(decks);
	cv.doorEvery[0] = 3;
	cv.doorEvery[1] = 5;
	const int yc = cv.D / 2;
	const int sx = cv.W - rx - 1;			// The saucer's middle.
	const int coreX = sx - rx + 5;			// The ladders, in the saucer's aft part.
	// The engineering hull: its bow under the saucer's aft half (with the
	// ladders over it), its stern short of the nacelles'.
	const int ew = qBound(3, int(std::round(cv.W * rng.Range(.06, .1))), yc - 5);
	const int ex1 = qBound(coreX + 7, sx - int(std::round(rx * rng.Range(0, .45))), cv.W - 3);
	const int ex0 = qBound(2, int(std::round(cv.W * rng.Range(.08, .18))), ex1 - 16);
	for(int d = 0; d < eng; ++d)
	{
		// Narrower and shorter towards the keel.
		const int below = eng - 1 - d;
		const int half = qMax(2, ew - (below >= 2 ? 1 : 0));
		cv.Box(d, ex0 + qMin(below, 3), yc - half, ex1 + (below == 0 ? 1 : 0) - qMin(below, 2), yc + half, 2);
		cv.Corridor(d, ex0 + 5, yc - 1, qMax(coreX + 1, ex1 - 4 - qMin(below, 2)), yc);	// On past the ladders.
	}
	// The navigational deflector at its bow.
	cv.ExtraPaint(PaintArgs("Deflector", "#ffb347", 50, .1, .8), qMax(0, eng - 2), Rect(ex1 - 4, yc - 2, ex1 - 2, yc + 2));
	for(int d = eng; d < decks; ++d)
	{
		const int in2 = 2 * (d - eng);
		const int rxd = qMax(7, rx - in2), ryd = qMax(6, ry - in2);
		cv.Poly(d, Oval(sx, yc, rxd, ryd));
		const int rr = qMax(3, int(std::round(qMin(rxd, ryd) * .5)));
		if(d == decks - 1 && saucerDecks >= 2)
			cv.Corridor(d, coreX - 1, yc - 1, sx, yc);	// The top deck: the bridge round a hall from the ladders.
		else
		{
			cv.RingCorridor(d, sx, yc, rr);
			cv.Corridor(d, coreX - 1, yc - 1, sx - rr + 1, yc);		// From the ladders to the ring.
		}
		if(d == decks - 1)
			cv.bandDecks << d;
	}
	AddLadders(cv, 0, decks - 1, coreX, yc + 1);
	// The nacelles: level with the saucer's lowest deck and the one under it
	// (Galaxy), or the saucer's decks (the original, Sovereign), from the
	// stern, ending clear of the saucer's rim where they pass it; pylons
	// from the engineering hull's top deck.
	const bool high = saucerDecks >= 2 && rng.Chance(.5);
	const int lo = high ? eng : qMax(0, eng - 1), hi = high ? eng + 1 : eng;
	const int ny = qBound(ew + 3, ny0, yc - 4);
	const double across = qMin(1.0, double(ny + 3) / qMax(1, ry));
	const int rim = sx - int(std::floor(rx * std::sqrt(qMax(0.0, 1 - across * across))));	// The saucer's aft edge out there.
	const int nlen = qMax(8, qMin(int(std::round(cv.W * rng.Range(.4, .55))), rim - 3));
	const QJsonObject warp = PaintArgs("Nacelle glow", "#4aa8ff", 50, .1, .9);
	const QJsonObject collector = PaintArgs("Collector", "#d23a2a", 50, .1, .8);
	const int pd = qMax(0, eng - 1);		// The pylons' deck.
	const int px = qBound(ex0 + 1, ex0 + 3, qMax(ex0 + 1, nlen - 4));
	for(int side = -1; side <= 1; side += 2)
	{
		const int y0 = side > 0 ? yc + ny - 1 : yc - ny - 2;
		QPolygonF nac;
		nac << QPointF(0, y0) << QPointF(nlen - 1, y0) << QPointF(nlen, y0 + 1) << QPointF(nlen, y0 + 2)
			<< QPointF(nlen - 1, y0 + 3) << QPointF(0, y0 + 3);
		cv.Solid(lo, hi, nac);
		cv.accent << qMakePair(lo, nac) << qMakePair(hi, nac);
		const QPolygonF pylon = side > 0 ? Rect(px, yc + ew - 2, px + 3, y0 + 1) : Rect(px, y0 + 2, px + 3, yc - ew + 2);
		cv.Solid(pd, pd, pylon);
		cv.accent << qMakePair(pd, pylon);
		cv.ExtraPaint(warp, hi, Rect(1, y0 + 1, nlen - 3, y0 + 2));
		cv.ExtraPaint(collector, hi, Rect(nlen - 2, y0, nlen, y0 + 3));
	}
	cv.PassageOut(0, ex0 + 8, yc - 2, 0, -1);
}

// A classic rocket standing on its tail: a slim round body 10 to 14 times
// as tall as it is wide (picked by the seed), a pointed nose, four swept
// fins at the foot, the drive under the lowest deck. A ladder and a
// turbolift run up the middle; most of it is volume.
void StyleTailSitter(Canvas& cv, const StyleInput& in)
{
	Rng& rng = *in.rng;
	const double deckFeet = 10, ratio = rng.Range(10, 14);
	// 40 ft across: narrower, the cells beside its slanted sides leave no
	// floor for rooms.
	double widthFeet = in.s->widthFeet > 0 ? in.s->widthFeet : 40;
	int decks = in.s->decks > 0 ? in.s->decks : int(std::round(widthFeet * ratio / deckFeet));
	if(in.s->decks > 0 && in.s->widthFeet <= 0)
		widthFeet = qMax(40.0, decks * deckFeet / ratio);
	decks = qBound(12, decks, 48);
	const int r = qBound(4, Cells(widthFeet, in.cellFeet, 8) / 2, 8);
	const int span = r + 3;						// How far the fins reach out at the foot.
	cv.W = cv.D = 2 * (r + span) + 4;
	cv.decks.resize(decks);
	cv.doorEvery[0] = 2;
	cv.doorEvery[1] = 3;
	cv.smallest = 4;
	const double c = cv.W / 2;
	const int nose = qMax(3, int(std::round(decks * rng.Range(.12, .18))));
	const int body = decks - nose;				// Decks 0 to body - 1 are the round body.
	int top = body - 1;							// The highest deck with rooms.
	for(int d = 0; d < decks; ++d)
	{
		double rd = r;
		if(d >= body)
		{
			// The nose: narrower each deck to a point.
			const double k = double(d - body + 1) / (nose + 1);
			rd = qMax(.75, r * std::sqrt(1 - k * k * 1.1 + .1) - (d == decks - 1 ? .5 : 0));
			rd = qMin<double>(rd, r);
		}
		cv.Poly(d, Oct(c, c, rd));
		if(rd >= 2.5)
		{
			cv.Corridor(d, int(c) - 1, int(c) - 1, int(c), int(c));
			top = qMax(top, d);
		}
		else
			cv.decks[d].rooms = false;
	}
	AddLadders(cv, 0, top, int(c) - 1, int(c));
	// Bands round the body, a third and two thirds of the way up, and under
	// the nose.
	cv.bandDecks << body / 3 << 2 * body / 3 << body - 1;
	// Four fins, swept back: at the foot they reach 'span' out, less each
	// deck up to the top of the fins.
	const int finTop = qMax(3, int(std::round(decks * rng.Range(.16, .24))));
	const bool diagonal = rng.Chance(.5);
	for(int k = 0; k < 4; ++k)
	{
		const double ang = (diagonal ? M_PI / 4 : 0) + k * M_PI / 2;
		const QPointF u(std::cos(ang), std::sin(ang)), n(-u.y(), u.x());
		for(int d = 0; d < finTop; ++d)
		{
			const double reach = r - .5 + (span + .5) * (1 - double(d) / finTop);
			if(reach < r + .6)
				break;
			const double w = diagonal ? .8 : .5;
			const QPointF base(c + u.x() * (r - 1), c + u.y() * (r - 1)), tip(c + u.x() * reach, c + u.y() * reach);
			QPolygonF fin;
			fin << base + n * w << tip + n * w << tip - n * w << base - n * w;
			if(!diagonal)
			{
				// On whole cells: one cell thick beside the middle line.
				const double x0 = qMin(base.x(), tip.x()), x1 = qMax(base.x(), tip.x());
				const double y0 = qMin(base.y(), tip.y()), y1 = qMax(base.y(), tip.y());
				fin = std::abs(u.x()) > .5 ? Rect(std::round(x0), c, std::round(x1), c + 1) : Rect(c - 1, std::round(y0), c, std::round(y1));
			}
			cv.Solid(d, d, fin);
			cv.accent << qMakePair(d, fin);
		}
	}
	// The drive under the lowest deck; the way in on it, between the fins.
	cv.ExtraPaint(EngineGlow(), 0, Oct(c, c, qMax(1.0, r - 1.0)));
	cv.PassageOut(0, int(c), int(c) - 2, 0, -1);		// Beside the fin under the hall, not in it.
}

// After the ships of The Expanse (the user's references and STL models in
// hullsheets/expanse, measured 1 December 2026): a tower of decks across
// the thrust about three times as tall as it is wide, the drive at the
// foot. By the seed (or the width) a corvette (the Rocinante: an octagon,
// its upper third narrower, a keel gun up one side, pods on the
// diagonals), a light cruiser (the Morrigan: three-sided, pods on the
// corners) or a battleship (the Donnager: a wide aft block with four big
// drive pods on its corners, a narrower middle and a long slim bow).
void StyleExpanse(Canvas& cv, const StyleInput& in)
{
	Rng& rng = *in.rng;
	const int kind = in.s->widthFeet > 0 ? (in.s->widthFeet < 60 ? 0 : in.s->widthFeet < 90 ? 1 : 2) : rng.Int(0, 2);
	static const int widths[3] = { 50, 70, 100 }, deckCount[3] = { 15, 20, 26 };
	const int decks = qMax(6, in.s->decks > 0 ? in.s->decks : deckCount[kind]);
	const int r = qBound(4, Cells(in.s->widthFeet > 0 ? in.s->widthFeet : widths[kind], in.cellFeet, 10) / 2, 11);
	cv.W = cv.D = 2 * r + 12;
	cv.decks.resize(decks + 1);
	cv.decks[decks].rooms = false;			// The nose cap.
	cv.doorEvery[0] = 2;
	cv.doorEvery[1] = 3;
	cv.smallest = 5;
	cv.windows = "none";
	const int c = cv.W / 2;
	const int drive = kind == 2 ? 4 : 3;		// Decks of the drive section.
	// The three-sided hull: corners cut, 'rr' to the middle of its long sides.
	auto tri = [c](double rr) {
		QPolygonF p;
		for(int k = 0; k < 3; ++k)
			for(int side = -1; side <= 1; side += 2)
			{
				const double a = (k * 120 + side * 16) * M_PI / 180;
				p << QPointF(c + 1.38 * rr * std::cos(a), c + 1.38 * rr * std::sin(a));
			}
		return p;
	};
	const int upper = qMax(2, int(std::round((decks - drive) * .3)));		// The corvette's narrower top.
	const int aft = drive + qMax(2, int(std::round((decks - drive) * .25)));	// The battleship's wide block, to here,
	const int mid = aft + qMax(2, int(std::round((decks - drive) * .25)));	// its middle to here, then the bow.
	QVector<double> rd(decks, r);			// Each deck's half width.
	for(int d = 0; d < decks; ++d)
	{
		const int fromTop = decks - 1 - d;
		double rr = r;
		if(kind == 2)
			rr = d < aft ? r : d < mid ? qMax(4.0, std::round(r * .62)) : qMax(4.0, std::round(r * .44));
		else if(d < drive)
			rr = r + 1;
		else if(d == drive)
			rr = r - 1;						// The waist.
		else if(kind == 0 && fromTop < upper)
			rr = r - 2;
		if(fromTop <= 1)
			rr = qMax(3.0, rr - 2 + fromTop);	// The crown.
		rd[d] = rr;
		if(kind == 1)
			cv.Poly(d, tri(rr));
		else if(kind == 2 && d < aft && fromTop > 1)
			cv.Box(d, c - r, c - r, c + r, c + r, 2);			// Flat sided.
		else
			cv.Poly(d, Oct(c, c, rr));
		cv.RoundHall(d, c, c, 1.6);
		if(d == drive || (kind == 2 && (d == aft || d == mid)) || (kind == 0 && fromTop == upper) || fromTop == 0)
			cv.bandDecks << d;
	}
	const double cap = qMax(1.0, rd[decks - 1] - 1);
	cv.Poly(decks, Oct(c, c, cap));
	cv.decks[decks].solid << Oct(c, c, cap);
	AddLadders(cv, 0, decks - 1, c - 1, c);
	// Landing struts on the drive section, fore, aft and to the sides.
	if(kind != 2)
		for(int k = 0; k < 4; ++k)
		{
			const QPolygonF strut = k == 0 ? Rect(c + r + 1, c, c + r + 4, c + 1) : k == 1 ? Rect(c - r - 4, c, c - r - 1, c + 1)
					: k == 2 ? Rect(c + 2, c + r + 1, c + 3, c + r + 4) : Rect(c + 2, c - r - 4, c + 3, c - r - 1);
			cv.Solid(0, drive - 1, strut);
			for(int d = 0; d < drive; ++d)
				cv.accent << qMakePair(d, strut);
		}
	auto pod = [&cv](int d0, int d1, const QPolygonF& p) {
		cv.Solid(d0, d1, p);
		for(int d = d0; d <= d1; ++d)
			cv.accent << qMakePair(d, p);
	};
	if(kind == 0)
	{
		// The keel gun up the starboard side, its muzzle under the crown;
		// thruster and point defence pods on the four diagonals, low and
		// high.
		pod(drive, decks - 3, Rect(c - 1, c + r, c + 1, c + r + 2));
		for(int d : { drive + 1, decks - upper - 2 })
		{
			if(d < drive || d + 1 >= decks - 1)
				continue;
			const double q = rd[d] - std::round(rd[d] * .59) / 2 + 1;
			for(int sx = -1; sx <= 1; sx += 2)
				for(int sy = -1; sy <= 1; sy += 2)
					pod(d, d + 1, Rect(c + sx * q - 1, c + sy * q - 1, c + sx * q + 1, c + sy * q + 1));
		}
	}
	else if(kind == 1)
	{
		// Pods on the three corners, low and high.
		for(int d : { drive, decks - 4 })
			if(d >= drive && d + 1 < decks - 1)
				for(int k = 0; k < 3; ++k)
				{
					const double a = k * 120 * M_PI / 180, q = 1.45 * rd[d];
					const double x = c + q * std::cos(a), y = c + q * std::sin(a);
					pod(d, d + 1, Rect(std::round(x) - 1, std::round(y) - 1, std::round(x) + 1, std::round(y) + 1));
				}
	}
	else
	{
		// The four big drive pods on the corners of the aft block, from the
		// foot to its top.
		const double q = r - 1;
		for(int sx = -1; sx <= 1; sx += 2)
			for(int sy = -1; sy <= 1; sy += 2)
				pod(0, aft - 1, Rect(c + sx * q - 2, c + sy * q - 2, c + sx * q + 2, c + sy * q + 2));
	}
	// Point defence turrets on the body: a pair here and there, rings of
	// four on the battleship, each on its deck's side.
	const int every = kind == 2 ? 4 : qMax(4, decks / 3);
	for(int d = drive + 2; d < decks - 3; d += every)
	{
		const double q = kind == 1 ? std::round(rd[d] * .95) : rd[d];
		QList<QPolygonF> turrets;
		turrets << Rect(c + q, c - 1, c + q + 1, c) << Rect(c - q - 1, c, c - q, c + 1);
		if(kind == 2)
			turrets << Rect(c - 1, c + q, c, c + q + 1) << Rect(c, c - q - 1, c + 1, c - q);
		if(kind == 1)
			turrets.removeFirst();			// That one is on a corner, where the pods are.
		for(const QPolygonF& t : turrets)
			pod(d, d, t);
	}
	// The drive under the lowest deck, its bell wider on the battleship.
	cv.ExtraPaint(EngineGlow(), 0, Oct(c, c, kind == 2 ? 3 : 2));
	cv.PassageOut(0, c - 1, c - 2, 0, -1);		// Clear of the strut.
}

// A carrier: a tall block aft with the hangars in its front face, opening
// forward onto two or three long flight decks running out to the bow; on
// the block a superstructure with the bridge and a mast, engine pods on its
// sides and the drives at the stern.
void StyleCarrier(Canvas& cv, const StyleInput& in)
{
	Rng& rng = *in.rng;
	const int decks = 4;
	const int n = qBound(1, in.s->towers > 0 ? in.s->towers : rng.Chance(.3) ? 3 : 2, 3);	// Flight decks.
	// A hangar's width (with launchers, room for one beside the vehicle
	// spot), between the decks, an engine pod's.
	const int bw = in.s->launchers ? 18 : 10, gap = 3, pod = 3;
	cv.W = Cells(in.s->lengthFeet > 0 ? in.s->lengthFeet : 300, in.cellFeet, 44);
	cv.D = n * bw + (n - 1) * gap + 2 * (pod + 1);
	cv.decks.resize(decks + 1);
	cv.decks[decks].rooms = false;				// The mast.
	cv.doorEvery[0] = 4;
	cv.doorEvery[1] = 5;
	const int yc = cv.D / 2;
	const int A = qMax(28, int(std::round(cv.W * rng.Range(.46, .52))));		// The block from the stern to here.
	const int y0 = pod + 1, y1 = cv.D - pod - 1;					// The block across.
	const int hb = 12;												// A hangar's depth.
	// The block: decks 1 to 3, the top one set back.
	cv.Box(0, 1, y0, A, y1, 1);
	cv.Box(1, 0, y0, A, y1, 1);
	cv.Box(2, 2, y0 + 1, A - 3, y1 - 1, 1);
	// The flight decks: long and low, from the block to the bow, with a
	// hangar behind each opening onto it.
	const QJsonObject marks = PaintArgs("Deck markings", "#e3c23c", 10, .02);
	for(int i = 0; i < n; ++i)
	{
		const int fy = y0 + i * (bw + gap);
		const int tip = cv.W - (n == 3 && i == 1 ? 0 : rng.Int(0, 3));
		QPolygonF deck;
		deck << QPointF(A - 1, fy) << QPointF(tip - 4, fy) << QPointF(tip, fy + 3) << QPointF(tip, fy + bw - 3)
			 << QPointF(tip - 4, fy + bw) << QPointF(A - 1, fy + bw);
		cv.Solid(0, 0, deck);
		for(int x = A + 2; x + 3 < tip - 4; x += 6)
			cv.ExtraPaint(marks, 0, Rect(x, fy + bw / 2 - .4, x + 3, fy + bw / 2 + .4));
		cv.AddBay(1, A - hb, fy, A - 1, fy + bw - 1, TRI_E, true, "none");
	}
	// Corridors: down the middle of each deck of the block, and across
	// behind the hangars.
	cv.Corridor(0, 2, yc - 1, A - 4, yc);
	cv.Corridor(1, 3, yc - 1, A - hb - 1, yc);
	cv.Corridor(1, A - hb - 2, y0 + 1, A - hb - 1, y1 - 2);
	cv.Corridor(2, 4, yc - 1, A - 6, yc);
	// The superstructure with the bridge, and the mast on it.
	const int sx0 = int(std::round(A * rng.Range(.25, .35))), sx1 = qMin(A - 5, sx0 + 13);
	cv.Box(3, sx0, yc - 4, sx1, yc + 4, 1);
	cv.Corridor(3, sx0 + 1, yc - 1, sx1 - 6, yc);
	cv.accent << qMakePair(3, Rect(sx0, yc - 4, sx1, yc + 4));
	cv.Solid(4, 4, Rect(sx0 + 2, yc - 1, sx0 + 4, yc + 1));
	cv.bandDecks << 3;
	AddLadders(cv, 0, 3, sx0 + 2, yc + 1);
	// The engine pods on the block's sides, the drives at the stern.
	for(int side = -1; side <= 1; side += 2)
	{
		const QPolygonF p = side < 0 ? Rect(0, 0, A - 6, pod + 1) : Rect(0, cv.D - pod - 1, A - 6, cv.D);
		cv.Solid(0, 2, p);
		cv.accent << qMakePair(0, p) << qMakePair(1, p) << qMakePair(2, p);
		for(int d = 0; d <= 2; ++d)
			cv.ExtraPaint(EngineGlow(), d, side < 0 ? Rect(0, 0, 1, pod + 1) : Rect(0, cv.D - pod - 1, 1, cv.D));
	}
	cv.ExtraPaint(EngineGlow(), 1, Rect(0, yc - 3, 1, yc + 3));
	// The way in: at the stern, under the drives.
	cv.PassageOut(0, 2, yc - 1, -1, 0);
}

// A long-gun hull: a long midsection between a wide, flat bow block and a
// broad drive block with a cluster of nozzles at the stern, a spinal gun
// down the middle of deck 2 out to the bow, and a ridge on top with the
// bridge.
void StyleLance(Canvas& cv, const StyleInput& in)
{
	Rng& rng = *in.rng;
	const int decks = qMax(3, in.s->decks > 0 ? in.s->decks : 4);
	cv.W = Cells(in.s->lengthFeet > 0 ? in.s->lengthFeet : 225, in.cellFeet, 36);
	cv.D = Cells(in.s->widthFeet > 0 ? in.s->widthFeet : 100, in.cellFeet, 16);
	cv.decks.resize(decks);
	cv.doorEvery[0] = 3;
	cv.doorEvery[1] = 5;
	const int yc = cv.D / 2;
	const int ex = 10;							// The drive block from x 3 to here.
	const int bx = cv.W - rng.Int(9, 11);		// The bow block from here.
	const int mid = qMax(4, yc - 3);			// The midsection's half width.
	for(int d = 0; d + 1 < decks; ++d)
	{
		cv.Box(d, ex - 1, yc - mid, bx + 1, yc + mid, 1);
		cv.Box(d, bx, yc - (d == 0 ? mid : yc), cv.W, yc + (d == 0 ? mid : yc), 2);
		cv.Box(d, 3, 1, ex + 1, cv.D - 1, 1);
		// The nozzles.
		for(int k = -1; k <= 1; ++k)
		{
			const int y = yc - 1 + k * 4;
			cv.Solid(d, d, Rect(0, y, 3, y + 2));
			cv.ExtraPaint(EngineGlow(), d, Rect(0, y, 1, y + 2));
		}
		if(d != 1)
			cv.Corridor(d, 4, yc - 1, cv.W - 5, yc);
	}
	// The ridge with the bridge at its front.
	cv.Box(decks - 1, ex + 2, yc - 3, bx - 1, yc + 3, 1);
	cv.Corridor(decks - 1, ex + 3, yc - 1, bx - 7, yc);
	cv.bandDecks << decks - 1;
	// The gun down the middle of deck 2, corridors either side of it.
	const int gx = ex + 7;
	cv.Solid(1, 1, Rect(gx, yc - 1, cv.W, yc + 1));
	cv.accent << qMakePair(1, Rect(gx, yc - 1, cv.W, yc + 1));
	cv.ExtraPaint(PaintArgs("Muzzle", "#6ff3ff", 60, .1, .9), 1, Rect(cv.W - 1, yc - 1, cv.W, yc + 1));
	cv.Corridor(1, 4, yc - 1, ex + 2, yc);
	cv.Corridor(1, ex + 1, yc - 3, cv.W - 5, yc - 2);
	cv.Corridor(1, ex + 1, yc + 1, cv.W - 5, yc + 2);
	cv.Corridor(1, ex + 1, yc - 3, ex + 2, yc + 2);
	// Gun ports on the bow's face.
	const QJsonObject ports = PaintArgs("Gun ports", "#ff6a3a", 40, .1, .7);
	for(int d = 1; d + 1 < decks; ++d)
	{
		cv.ExtraPaint(ports, d, Rect(cv.W - 1, 2, cv.W, 4));
		cv.ExtraPaint(ports, d, Rect(cv.W - 1, cv.D - 4, cv.W, cv.D - 2));
	}
	AddLadders(cv, 0, decks - 1, ex + 4, yc + 1);
	cv.PassageOut(0, cv.W / 2, yc - 2, 0, -1);
}

// Earth Alliance-style (the user's references, 2026-12-02): a long spine
// on decks 1 to 3 with a keel under it on deck 0, a command section at the
// bow with the bridge on top, and the drives aft with engine pods in a cross
// (port, starboard, above, below). Kind 0 has a gravity drum amidships, as
// wide as the ship (Omega-inspired); kind 1 a sleek pointed hull with the
// outrigger pods amidships instead (Warlock-inspired).
void StyleEarthAlliance(Canvas& cv, const StyleInput& in)
{
	Rng& rng = *in.rng;
	const int kind = rng.Int(0, 1);
	cv.W = Cells(in.s->lengthFeet > 0 ? in.s->lengthFeet : (kind ? 340 : 320), in.cellFeet, 48);
	cv.D = Cells(in.s->widthFeet > 0 ? in.s->widthFeet : 130, in.cellFeet, 20);
	const int decks = 5;
	cv.decks.resize(decks);
	cv.decks[4].rooms = false;				// The top engine pod only.
	cv.doorEvery[0] = 3;
	cv.doorEvery[1] = 5;
	const int yc = cv.D / 2;
	const int sw = 3;						// The spine's half width.
	const int ex = int(cv.W * .2);			// The drive block from x 3 to here.
	const int bx = int(cv.W * rng.Range(.76, .8));	// The command section from here.
	const int cw = qMin(yc - 2, sw + 3);	// Its half width.
	for(int d = 1; d <= 3; ++d)
	{
		cv.Box(d, ex - 1, yc - sw, bx + 1, yc + sw);
		cv.Box(d, 3, yc - cw, ex + 1, yc + cw, 1);
		if(kind == 0)
			cv.Box(d, bx, yc - cw, cv.W - (d == 3 ? 3 : 1), yc + cw, 2);
		else if(d == 3)
			cv.Box(d, bx, yc - cw, cv.W - int(cv.W * .08), yc + cw, 2);	// The command deck, its bridge forward.
		else
		{
			// A long wedge to a point under the command deck.
			QPolygonF p;
			p << QPointF(bx, yc - cw) << QPointF(cv.W, yc - 1) << QPointF(cv.W, yc + 1) << QPointF(bx, yc + cw);
			cv.Poly(d, p);
		}
		cv.Corridor(d, 4, yc - 1, cv.W - (d == 3 ? 9 : 6), yc);
	}
	// The keel under the middle, with the way in.
	const int kx0 = ex + 2, kx1 = bx - 2, kw = 2;
	cv.Box(0, kx0, yc - kw - 1, kx1, yc + kw + 1, 1);
	cv.Corridor(0, kx0 + 1, yc - 1, kx1 - 2, yc);
	if(kind == 0)
	{
		// The drum, as wide as the ship, on every deck with rooms.
		const int dx0 = int(cv.W * .4), dx1 = dx0 + qMax(10, int(cv.W * .17));
		for(int d = 0; d <= 3; ++d)
		{
			cv.Box(d, dx0, 1, dx1, cv.D - 1, 3);
			cv.Corridor(d, dx0 + 2, yc - 1, dx1 - 3, yc);
			cv.Corridor(d, (dx0 + dx1) / 2 - 1, 4, (dx0 + dx1) / 2, cv.D - 5);
		}
		cv.accent << qMakePair(3, Rect(dx0, 1, dx1, cv.D - 1));
		AddLadders(cv, 0, 3, (dx0 + dx1) / 2 + 1, yc + 1);
	}
	else
		AddLadders(cv, 0, 3, (kx0 + kx1) / 2, yc + 1);
	// The engine pods in a cross: port and starboard on outriggers (aft,
	// or amidships on kind 1), one above on deck 4, one below on deck 0.
	const int px0 = kind ? int(cv.W * .42) : 0, px1 = kind ? int(cv.W * .6) : int(cv.W * .22);
	const int off = cw + 3;
	for(int side = -1; side <= 1; side += 2)
	{
		const int y0 = side > 0 ? yc + off : yc - off - 3;
		if(y0 < 0 || y0 + 3 > cv.D)
			continue;
		const QPolygonF pod = Rect(px0, y0, px1, y0 + 3);
		cv.Solid(2, 2, pod);
		cv.accent << qMakePair(2, pod);
		const int py = side > 0 ? yc + (kind ? sw : cw) : y0 + 3;
		const int pylonX = (px0 + px1) / 2 - 1;
		cv.Solid(2, 2, Rect(pylonX, side > 0 ? py : py, pylonX + 2, side > 0 ? y0 : yc - (kind ? sw : cw)));
		cv.ExtraPaint(EngineGlow(), 2, Rect(px0, y0, px0 + 1, y0 + 3));
	}
	cv.Solid(4, 4, Rect(3, yc - 1, ex - 2, yc + 1));
	cv.ExtraPaint(EngineGlow(), 4, Rect(3, yc - 1, 4, yc + 1));
	cv.Solid(0, 0, Rect(3, yc - 1, ex - 2, yc + 1));
	cv.ExtraPaint(EngineGlow(), 0, Rect(3, yc - 1, 4, yc + 1));
	// The main drive nozzles.
	for(int d = 1; d <= 3; ++d)
	{
		cv.Solid(d, d, Rect(0, yc - 2, 3, yc + 2));
		cv.ExtraPaint(EngineGlow(), d, Rect(0, yc - 2, 1, yc + 2));
	}
	cv.bandDecks << 3;
	cv.PassageOut(0, (kx0 + kx1) / 2 + 3, yc - 2, 0, -1);
}

// A land battleship (the user's references, 2026-12-02): a long, wide hull
// on four rows of tracks, a garage between them on deck 0 with the way in at
// the bow, two decks of hull, a stepped superstructure down the middle with
// turrets fore and aft and the bridge tower on top.
void StyleLandship(Canvas& cv, const StyleInput& in)
{
	Rng& rng = *in.rng;
	cv.W = Cells(in.s->lengthFeet > 0 ? in.s->lengthFeet : 400, in.cellFeet, 50);
	cv.D = Cells(in.s->widthFeet > 0 ? in.s->widthFeet : 120, in.cellFeet, 20);
	const int decks = 5;
	cv.decks.resize(decks);
	cv.doorEvery[0] = 4;
	cv.doorEvery[1] = 6;
	const int yc = cv.D / 2;
	// The tracks: two rows each side, in units with a gap between.
	const int tw = qMax(2, cv.D / 8);
	const QJsonObject track = PaintArgs("Tracks", "#3a3a36", 20, .05);
	const int unit = qMax(6, cv.W / 7);
	for(int x = 2; x + unit <= cv.W - 2; x += unit + 1)
		for(int row : { 0, 1 })
			for(int side = -1; side <= 1; side += 2)
			{
				const int y0 = side < 0 ? 1 + row * (tw + 1) : cv.D - 1 - tw - row * (tw + 1);
				const QPolygonF t = Rect(x, y0, x + unit, y0 + tw);
				cv.Solid(0, 0, t);
				cv.ExtraPaint(track, 0, t);
			}
	// The garage between the inner rows.
	const int gy0 = 1 + 2 * (tw + 1), gy1 = cv.D - 1 - 2 * (tw + 1);
	cv.Box(0, 4, gy0, cv.W - 3, gy1, 1);
	cv.Corridor(0, 5, yc - 1, cv.W - 6, yc);
	// The hull over the tracks, its bow raked.
	for(int d = 1; d <= 2; ++d)
	{
		QPolygonF p;
		p << QPointF(1, 1) << QPointF(cv.W - 6 + d * 2, 1) << QPointF(cv.W, yc - 3) << QPointF(cv.W, yc + 3)
		  << QPointF(cv.W - 6 + d * 2, cv.D - 1) << QPointF(1, cv.D - 1);
		cv.Poly(d, p);
		cv.Corridor(d, 3, yc - 1, cv.W - 8, yc);
	}
	// The superstructure down the middle, and the bridge tower on it.
	const int sx0 = int(cv.W * .3), sx1 = int(cv.W * .72), sh = qMax(3, cv.D / 5);
	cv.Box(3, sx0, yc - sh, sx1, yc + sh, 2);
	cv.Corridor(3, sx0 + 2, yc - 1, sx1 - 4, yc);
	const int tx0 = int(cv.W * .52), tx1 = qMin(sx1 - 1, tx0 + qMax(10, cv.W / 7)), th = qMax(3, sh - 1);
	cv.Box(4, tx0, yc - th, tx1, yc + th, 1);
	cv.Corridor(4, tx0 + 1, yc - 1, tx0 + 2, yc);
	cv.bandDecks << 2 << 4;
	// The turrets on the hull's top, fore and aft of the superstructure, a
	// barrel each, and smaller ones at the sides.
	const QJsonObject barrel = PaintArgs("Gun metal", "#4a4d50", 200, .2);
	const int big = qMax(3, cv.D / 7);
	for(int i = 0; i < 2; ++i)
	{
		const int fore = i == 0;
		const int cx = fore ? sx1 + big + 3 : sx0 - big - 3;
		if(cx - big < 1 || cx + big > cv.W - 4)
			continue;
		cv.Solid(3, 3, Oct(cx, yc, big));
		cv.accent << qMakePair(3, Oct(cx, yc, big));
		const QPolygonF gun = fore ? Rect(cx + big, yc - 1, qMin(cv.W - 3, cx + big + 2 * big), yc + 1)
				: Rect(qMax(1, cx - big - 2 * big), yc - 1, cx - big, yc + 1);
		cv.Solid(3, 3, gun);
		cv.ExtraPaint(barrel, 3, gun);
	}
	for(int k = 0; k < 2; ++k)
		for(int side = -1; side <= 1; side += 2)
		{
			const int cx = sx0 + (sx1 - sx0) * (k ? 3 : 1) / 4;
			const int cy = side < 0 ? yc - sh - 3 : yc + sh + 3;
			if(cy - 2 < 1 || cy + 2 > cv.D - 1)
				continue;
			cv.Solid(3, 3, Oct(cx, cy, 2));
			cv.accent << qMakePair(3, Oct(cx, cy, 2));
		}
	AddLadders(cv, 0, 4, tx0 + 3, yc + 1);
	cv.PassageOut(0, cv.W - 6, yc - 1, 1, 0);
	Q_UNUSED(rng);
}

// Two hulls side by side, a bridge deck across them on top.
void StyleTwinHull(Canvas& cv, const StyleInput& in)
{
	Rng& rng = *in.rng;
	const int decks = 3;
	cv.W = Cells(in.s->lengthFeet > 0 ? in.s->lengthFeet : 220, in.cellFeet, 32);
	cv.D = Cells(in.s->widthFeet > 0 ? in.s->widthFeet : 130, in.cellFeet, 22);
	cv.decks.resize(decks);
	cv.doorEvery[0] = 3;
	cv.doorEvery[1] = 5;
	const int hw = qMin(rng.Int(8, 9), (cv.D - 4) / 2);
	const int cx = cv.W / 2 - 1;			// The bridge deck's corridor across, columns cx and cx + 1.
	for(int h = 0; h < 2; ++h)
	{
		const int y0 = h == 0 ? 0 : cv.D - hw;
		const int mid = y0 + hw / 2;		// The hull's corridor: rows mid - 1 and mid.
		for(int d = 0; d < 2; ++d)
		{
			const int xb = cv.W - d * 2;
			QPolygonF p;
			p << QPointF(2, y0) << QPointF(xb - 9, y0) << QPointF(xb, mid - 1) << QPointF(xb, mid + 1)
			  << QPointF(xb - 9, y0 + hw) << QPointF(2, y0 + hw) << QPointF(0, y0 + hw - 2) << QPointF(0, y0 + 2);
			cv.Poly(d, p);
			cv.Corridor(d, 5, mid - 1, xb - 10, mid);
			cv.ExtraPaint(EngineGlow(), d, Rect(0, y0 + 3, 1, y0 + hw - 3));
		}
		AddLadders(cv, 0, 2, cx + 2, h == 0 ? mid + 1 : mid - 2);
	}
	const int bx0 = int(cv.W * .25), bx1 = int(cv.W * rng.Range(.72, .78));
	cv.Box(2, bx0, 1, bx1, cv.D - 1, 2);
	cv.Corridor(2, cx, 2, cx + 1, cv.D - 3);
	cv.Corridor(2, bx0 + 2, cv.D / 2 - 1, bx1 - 6, cv.D / 2);
	cv.accent << qMakePair(2, Rect(bx0, 1, bx1, cv.D - 1));
	cv.bandDecks << 2;
	cv.PassageOut(0, cv.W / 2 - 6, hw / 2 - 2, 0, -1);
}

// A container hauler: a crew module at the bow, the drive module at the
// stern, and between them a spine with containers stacked along it: the
// ones beside the walkway on deck 2 are holds, the rest solid.
void StyleHauler(Canvas& cv, const StyleInput& in)
{
	Rng& rng = *in.rng;
	const int decks = 3;
	cv.W = Cells(in.s->lengthFeet > 0 ? in.s->lengthFeet : 230, in.cellFeet, 34);
	cv.D = Cells(in.s->widthFeet > 0 ? in.s->widthFeet : 70, in.cellFeet, 14);
	cv.decks.resize(decks);
	cv.doorEvery[0] = 6;
	cv.doorEvery[1] = 7;
	cv.smallest = 10;
	const int yc = cv.D / 2;
	const int fx = cv.W - 12;				// The crew module from here.
	const int ax = 10;						// The drive module up to here.
	for(int d = 0; d < 3; ++d)
	{
		if(d < 2)
			cv.Box(d, fx, yc - 5, cv.W, yc + 5, 2);
		else
			cv.Box(d, fx + 1, yc - 4, cv.W - 1, yc + 4, 1);
		cv.Corridor(d, fx + 1, yc - 1, cv.W - (d == 2 ? 6 : 5), yc);
	}
	for(int d = 0; d < 2; ++d)
	{
		cv.Box(d, 1, yc - 5, ax, yc + 5, 1);
		cv.ExtraPaint(EngineGlow(), d, Rect(1, yc - 3, 2, yc + 3));
	}
	cv.Corridor(0, 3, yc - 1, ax - 2, yc);
	cv.Box(1, ax, yc - 1, fx, yc + 1);
	cv.Solid(0, 0, Rect(ax, yc - 1, fx, yc + 1));
	cv.Solid(2, 2, Rect(ax, yc - 1, fx, yc + 1));
	cv.Corridor(1, 3, yc - 1, cv.W - 5, yc);
	cv.bandDecks << 2;
	AddLadders(cv, 0, 2, fx + 2, yc + 1);
	AddLadders(cv, 0, 1, 3, yc + 1);
	// The containers.
	const char* colours[] = { "#9b3a2a", "#2f5a8a", "#4a7a3a", "#c9a227", "#7a7f86", "#c46a2a" };
	const int L = 6, span = fx - ax - 1, n = qMax(1, (span + 1) / (L + 1));
	const int start = ax + 1 + (span - (n * (L + 1) - 1)) / 2;
	for(int i = 0; i < n; ++i)
		for(int side = -1; side <= 1; side += 2)
		{
			const int x = start + i * (L + 1);
			const QPolygonF box = side < 0 ? Rect(x, yc - 6, x + L, yc - 1) : Rect(x, yc + 1, x + L, yc + 6);
			cv.Poly(1, box);
			cv.Solid(0, 0, box);
			if(rng.Chance(.75))
				cv.Solid(2, 2, box);
			const int ci = rng.Int(0, 5);
			const QJsonObject paint = PaintArgs(QString("Container %1").arg(ci + 1).toUtf8().constData(), colours[ci], 15, .03);
			for(int d = 0; d < 3; ++d)
				cv.ExtraPaint(paint, d, box);
		}
	cv.PassageOut(0, cv.W - 7, yc - 2, 0, -1);
}

// A ring station: a wheel on the two lowest decks with a ring corridor,
// spokes to the hub, and the hub rising above it with the bridge on top.
void StyleRing(Canvas& cv, const StyleInput& in)
{
	Rng& rng = *in.rng;
	const int decks = qMax(3, in.s->decks > 0 ? in.s->decks : 4);
	cv.W = cv.D = 2 * (Cells(in.s->lengthFeet > 0 ? in.s->lengthFeet : 230, in.cellFeet, 34) / 2);
	cv.decks.resize(decks);
	cv.doorEvery[0] = 4;
	cv.doorEvery[1] = 5;
	const int c = cv.W / 2;
	const int Ro = c - 1, Ri = Ro - rng.Int(10, 11), Rm = (Ro + Ri) / 2, Rh = 6;
	const int ringDecks = qMin(2, decks - 1);
	for(int d = 0; d < decks; ++d)
	{
		cv.Poly(d, Disc(c, c, d == decks - 1 ? Rh - 1 : Rh));
		cv.RoundHall(d, c, c, 2.6);
		if(d >= ringDecks)
			continue;
		// The ring: sixteen pieces between the 16-sided outlines.
		const QPolygonF outer = Disc(c, c, Ro), inner = Disc(c, c, Ri);
		if(outer.size() == 16 && inner.size() == 16)
			for(int k = 0; k < 16; ++k)
			{
				QPolygonF seg;
				seg << inner.at(k) << outer.at(k) << outer.at((k + 1) % 16) << inner.at((k + 1) % 16);
				cv.Poly(d, seg);
			}
		cv.RingCorridor(d, c, c, Rm);
		// The spokes, a corridor each.
		cv.Poly(d, Rect(c + Rh - 1, c - 1, c + Ri + 1, c + 1));
		cv.Poly(d, Rect(c - Ri - 1, c - 1, c - Rh + 1, c + 1));
		cv.Poly(d, Rect(c - 1, c + Rh - 1, c + 1, c + Ri + 1));
		cv.Poly(d, Rect(c - 1, c - Ri - 1, c + 1, c - Rh + 1));
		cv.Corridor(d, c + 2, c - 1, c + Rm, c);
		cv.Corridor(d, c - Rm - 1, c - 1, c - 3, c);
		cv.Corridor(d, c - 1, c + 2, c, c + Rm);
		cv.Corridor(d, c - 1, c - Rm - 1, c, c - 3);
		cv.accent << qMakePair(d, Rect(c + Rh, c - 1, c + Ri, c + 1)) << qMakePair(d, Rect(c - Ri, c - 1, c - Rh, c + 1))
				  << qMakePair(d, Rect(c - 1, c + Rh, c + 1, c + Ri)) << qMakePair(d, Rect(c - 1, c - Ri, c + 1, c - Rh));
	}
	cv.bandDecks << decks - 1;
	AddLadders(cv, 0, decks - 1, c - 1, c);
	cv.ExtraPaint(PaintArgs("Docking lights", "#9fe8ff", 40, .1, .8), decks - 1, Disc(c, c, 2));
	cv.PassageOut(0, c + 3, c - Rm, 0, -1);
}

// A small dropship: a vehicle bay at the stern with a ramp down, the
// cockpit raised at the bow, engine pods either side.
void StyleDropship(Canvas& cv, const StyleInput& in)
{
	cv.W = Cells(in.s->lengthFeet > 0 ? in.s->lengthFeet : 110, in.cellFeet, 20);
	cv.D = Cells(in.s->widthFeet > 0 ? in.s->widthFeet : 70, in.cellFeet, 14);
	cv.decks.resize(2);
	cv.doorEvery[0] = 3;
	cv.doorEvery[1] = 4;
	const int yc = cv.D / 2;
	const int y0 = 2, y1 = cv.D - 2;		// The hull between the pods.
	QPolygonF hull;
	hull << QPointF(0, y0) << QPointF(cv.W - 6, y0) << QPointF(cv.W, yc - 2) << QPointF(cv.W, yc + 2)
		 << QPointF(cv.W - 6, y1) << QPointF(0, y1);
	cv.Poly(0, hull);
	const int bx = 9;						// The bay: columns 0 to bx - 1.
	cv.AddBay(0, 0, yc - 3, bx - 1, yc + 2, TRI_W, false, "ramp");
	cv.Corridor(0, bx, yc - 1, cv.W - 7, yc);
	const int kx0 = cv.W - 10, kx1 = cv.W - 1;
	cv.Box(1, kx0, yc - 3, kx1, yc + 3, 1);
	cv.Corridor(1, kx0 + 1, yc - 1, kx1 - 4, yc);
	cv.accent << qMakePair(1, Rect(kx0, yc - 3, kx1, yc + 3));
	AddLadders(cv, 0, 1, kx0 + 2, yc + 1);
	for(int side = -1; side <= 1; side += 2)
	{
		const QPolygonF pod = side < 0 ? Rect(1, 0, 9, y0) : Rect(1, y1, 9, cv.D);
		cv.Solid(0, 1, pod);
		cv.accent << qMakePair(0, pod) << qMakePair(1, pod);
		cv.ExtraPaint(EngineGlow(), 0, side < 0 ? Rect(1, 0, 2, y0) : Rect(1, y1, 2, cv.D));
		cv.ExtraPaint(EngineGlow(), 1, side < 0 ? Rect(1, 0, 2, y0) : Rect(1, y1, 2, cv.D));
	}
	cv.PassageOut(0, bx + 3, yc - 2, 0, -1);
}

// A spaceplane: a slim fuselage with a pointed nose, the cockpit raised at
// the front, delta wings, twin tail fins and the drive at the stern.
void StyleSpaceplane(Canvas& cv, const StyleInput& in)
{
	Rng& rng = *in.rng;
	cv.W = Cells(in.s->lengthFeet > 0 ? in.s->lengthFeet : 130, in.cellFeet, 22);
	cv.D = Cells(in.s->widthFeet > 0 ? in.s->widthFeet : 110, in.cellFeet, 16);
	cv.decks.resize(3);
	cv.decks[2].rooms = false;				// The tail fins' tops.
	cv.doorEvery[0] = 3;
	cv.doorEvery[1] = 4;
	cv.windows = "none";
	const int yc = cv.D / 2;
	const int nose = rng.Int(7, 9);
	QPolygonF body;
	body << QPointF(0, yc - 4) << QPointF(cv.W - nose, yc - 4) << QPointF(cv.W, yc - 1) << QPointF(cv.W, yc + 1)
		 << QPointF(cv.W - nose, yc + 4) << QPointF(0, yc + 4);
	cv.Poly(0, body);
	cv.Corridor(0, 4, yc - 1, cv.W - nose - 1, yc);
	// The spine, and the cockpit at its front: a block with a flat front
	// and straight sides over the nose, so that the bridge fills it and has
	// windows across the front and down both sides.
	cv.Poly(1, Rect(3, yc - 3, cv.W - nose, yc + 3));
	cv.Poly(1, Rect(cv.W - nose - 1, yc - 2, cv.W - 3, yc + 2));
	cv.Corridor(1, 5, yc - 1, cv.W - nose - 2, yc);
	cv.ExtraPaint(PaintArgs("Canopy", "#1d3a5a", 600, .8), 1, Rect(cv.W - nose - 1, yc - 2, cv.W - 3, yc + 2));
	cv.bandDecks << 1;
	// Delta wings, from the stern to past the middle.
	const int root = qMax(10, int(cv.W * rng.Range(.55, .65)));
	for(int side = -1; side <= 1; side += 2)
	{
		QPolygonF wing;
		if(side > 0)
			wing << QPointF(2, yc + 4) << QPointF(root, yc + 4) << QPointF(4, cv.D) << QPointF(2, cv.D);
		else
			wing << QPointF(2, 0) << QPointF(4, 0) << QPointF(root, yc - 4) << QPointF(2, yc - 4);
		cv.Solid(0, 0, wing);
		cv.accent << qMakePair(0, side > 0 ? Rect(2, cv.D - 1, 5, cv.D) : Rect(2, 0, 5, 1));
		// A tail fin on each wing root.
		const QPolygonF fin = side > 0 ? Rect(1, yc + 4, 7, yc + 5) : Rect(1, yc - 5, 7, yc - 4);
		cv.Solid(1, 2, fin);
		cv.accent << qMakePair(1, fin) << qMakePair(2, fin);
	}
	// The drive: two nozzles at the stern, a hatch between them.
	for(int side = -1; side <= 1; side += 2)
	{
		const QPolygonF nozzle = side > 0 ? Rect(0, yc + 2, 2, yc + 4) : Rect(0, yc - 4, 2, yc - 2);
		cv.Solid(0, 0, nozzle);
		cv.ExtraPaint(EngineGlow(), 0, side > 0 ? Rect(0, yc + 2, 1, yc + 4) : Rect(0, yc - 4, 1, yc - 2));
	}
	AddLadders(cv, 0, 1, 6, yc + 1);
	cv.PassageOut(0, 3, yc - 1, -1, 0);
	cv.PassageOut(0, 3, yc, -1, 0);
}

//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
// What a look of the style guide does to a building's shape besides its
// paint: its silhouette (styleguide.cpp) in the generator's terms. It works
// on what any style drew: the boxes step in, the corners are cut or kept
// square, and things stand on the roofs.

bool Inside(const QPolygonF& poly, const QPointF& p);
bool InsideAny(const QList<QPolygonF>& polys, const QPointF& p);

struct LookShape
{
	const char*	look;
	int			setback;		// Every n floors the boxes a cell smaller all round; 0: none.
	int			terrace;		// Every n floors the front a cell further back, with a garden on the step; 0: none.
	int			chamfer;		// The boxes' corners cut this much; -1: as the style drew them.
	const char*	windows;		// "all" or "alternate"; 0: the style's.
	// What stands on the roofs: "spire", "pinnacles", "turrets", "masts",
	// "chimneys", "garden", "vents", "plant" (a plant room block), "sign"; 0: nothing.
	const char*	roof;
	bool		neonEdge;		// Neon along the top floors' edges and up one corner.
	bool		patches;		// Patches of the band and accent paints at uneven places.
};

const LookShape kLookShapes[] = {
	{ "Cozy_neon",                      4, 0, -1, 0,           "sign",      true,  false },
	{ "Cyberpunk_Neon-noir",            0, 0,  0, 0,           "masts",     true,  false },
	{ "Brutalist_Neo-brutalist",        0, 0,  0, "alternate", "plant",     false, false },
	{ "Chrome_High-tech",               0, 0,  1, "all",       "masts",     false, false },
	{ "Art_Deco_Streamline",            3, 0,  1, 0,           "spire",     false, false },
	{ "Gothic_Vertical",                0, 0,  0, "all",       "pinnacles", false, false },
	{ "Steampunk_Victorian-industrial", 0, 0, -1, 0,           "chimneys",  false, false },
	{ "Solarpunk_Eco-futurist",         0, 2,  2, "all",       "garden",    false, false },
	{ "Minimalist_Modernist",           0, 0,  0, "all",       0,           false, false },
	{ "Industrial_decay_Rust",          0, 0, -1, 0,           "vents",     false, true  },
	{ "Gritty_street-level",            0, 0, -1, 0,           "vents",     true,  true  },
	{ "Corporate_Brutal_corporate",     0, 0,  0, "all",       "plant",     false, false },
	{ "Fantasy_Medieval",               0, 0,  0, "alternate", "turrets",   false, false },
	{ "Sci-fi_utilitarian_Military",    0, 0,  0, "alternate", "vents",     false, false },
	{ "Martian_Navy_MCRN-inspired",     0, 0,  0, "alternate", "vents",     false, false },
};

const LookShape* FindLookShape(const QString& look)
{
	for(const LookShape& l : kLookShapes)
		if(look == QLatin1String(l.look))
			return &l;
	return 0;
}

QJsonObject RolePaint(const char* role)
{
	QJsonObject o;
	o["role"] = role;
	return o;
}

bool RoomedDeck(const Canvas& cv, int d)
{
	return d >= 0 && d < cv.decks.size() && cv.decks.at(d).rooms && !cv.decks.at(d).corridors.isEmpty();
}

// Whether all of a box of cells is in a hull outline.
bool CellsInside(const QPolygonF& poly, int x0, int y0, int x1, int y1)
{
	for(int y = y0; y <= y1; ++y)
		for(int x = x0; x <= x1; ++x)
			for(const QPointF& c : { QPointF(x, y), QPointF(x + 1, y), QPointF(x, y + 1), QPointF(x + 1, y + 1) })
				if(!Inside(poly, c))
					return false;
	return true;
}

// A box made smaller ('in' cells all round, 'front' more at its front, y0)
// and its corners cut 'chamfer', if its corridors keep rooms three cells
// deep beside them and its stairs stay in it. Returns whether it did.
bool ShrinkBox(Canvas& cv, Canvas::BoxRec& b, int in, int front, double chamfer, int stairCells)
{
	const double x0 = b.x0 + in, x1 = b.x1 - in, y0 = b.y0 + in + front, y1 = b.y1 - in;
	if(x1 - x0 < stairCells + 4 || y1 - y0 < 10)
		return false;
	const QRectF old(QPointF(b.x0, b.y0), QPointF(b.x1, b.y1));
	const QPolygonF outline = Canvas::BoxOutline(x0, y0, x1, y1, chamfer);
	QList<QRect>& corridors = cv.decks[b.deck].corridors;
	QList<QRect> clipped;
	for(const QRect& r : corridors)
	{
		if(!old.intersects(QRectF(r.left(), r.top(), r.width(), r.height())))
		{
			clipped << r;
			continue;
		}
		// A corridor running on into another box: left as it is.
		if(!old.contains(QRectF(r.left(), r.top(), r.width(), r.height())))
			return false;
		const QRect c = r & QRect(QPoint(int(x0), int(y0)), QPoint(int(x1) - 1, int(y1) - 1));
		if(c.isEmpty())
			return false;
		if(r.width() >= r.height() ? (c.top() < y0 + 3 || c.bottom() > y1 - 4) : (c.left() < x0 + 3 || c.right() > x1 - 4))
			return false;
		clipped << c;
	}
	for(const Core& core : cv.cores)
	{
		if(b.deck < core.deckLo || b.deck > core.deckHi)
			continue;
		const int len = core.stairs ? stairCells + 2 : 2, lanes = core.stairs ? 2 : 1;
		const int cx0 = core.alongX ? core.x : qMin(core.x, core.x + (lanes - 1) * core.away);
		const int cy0 = core.alongX ? qMin(core.y, core.y + (lanes - 1) * core.away) : core.y;
		const int cx1 = core.alongX ? cx0 + len - 1 : cx0 + lanes - 1;
		const int cy1 = core.alongX ? cy0 + lanes - 1 : cy0 + len - 1;
		if(!old.contains(QPointF(cx0 + .5, cy0 + .5)))
			continue;
		if(!CellsInside(outline, cx0, cy0, cx1, cy1))
			return false;
	}
	corridors = clipped;
	cv.decks[b.deck].hull[b.index] = outline;
	b.x0 = x0;
	b.x1 = x1;
	b.y0 = y0;
	b.y1 = y1;
	b.chamfer = chamfer;
	return true;
}

// Things standing on the roof: hull with no rooms on the decks above, each
// kept to where nothing stands above the roof already.
struct Roof { int deck; double x0, y0, x1, y1, chamfer; };

// Everything moved (dx, dy) cells, the footprint that much bigger on each
// side: room round a building for what stands against its walls.
void GrowCanvas(Canvas& cv, int m)
{
	const QPointF off(m, m);
	auto poly = [&](QPolygonF p) { p.translate(off); return p; };
	for(DeckSpec& ds : cv.decks)
	{
		for(QPolygonF& p : ds.hull)
			p.translate(off);
		for(QPolygonF& p : ds.solid)
			p.translate(off);
		for(QRect& r : ds.corridors)
			r.translate(m, m);
	}
	for(Core& c : cv.cores)
	{
		c.x += m;
		c.y += m;
	}
	for(Canvas::Passage& g : cv.passages)
		g.from += QPoint(m, m);
	cv.entrance += off;
	for(Canvas::Bay& b : cv.bays)
		b.cells.translate(m, m);
	for(Canvas::BoxRec& b : cv.boxes)
	{
		b.x0 += m;
		b.x1 += m;
		b.y0 += m;
		b.y1 += m;
	}
	for(QPair<int, QPolygonF>& a : cv.accent)
		a.second = poly(a.second);
	for(Canvas::Extra& e : cv.extras)
		for(QPair<int, QPolygonF>& a : e.areas)
			a.second = poly(a.second);
	cv.W += 2 * m;
	cv.D += 2 * m;
}

// Gothic (the user wanted its arches, 2026-12-02): flying buttresses along
// the long walls of the ground boxes, a pier two cells out every few cells,
// joined to the wall high up, so that an arch stands open under each, a
// pinnacle on each pier.
int GothicButtresses(Canvas& cv)
{
	QList<Canvas::BoxRec> walls;
	for(const Canvas::BoxRec& b : cv.boxes)
		if(RoomedDeck(cv, b.deck) && b.x1 - b.x0 >= 8)
			walls << b;
	if(walls.isEmpty())
		return 0;
	GrowCanvas(cv, 3);
	for(Canvas::BoxRec& b : walls)
	{
		b.x0 += 3;
		b.x1 += 3;
		b.y0 += 3;
		b.y1 += 3;
	}
	auto in = [&](int d, const QPointF& p) { return d >= 0 && d < cv.decks.size() && InsideAny(cv.decks.at(d).hull, p); };
	int piers = 0;
	QSet<QPair<int, QPoint> > used;
	for(const Canvas::BoxRec& b : walls)
		for(int side = 0; side < 2; ++side)
		{
			const double wallY = side ? b.y1 - .5 : b.y0 + .5;
			const double py0 = side ? b.y1 + 1 : b.y0 - 2;		// The pier's cell row.
			const double by0 = side ? b.y1 : b.y0 - 1;			// The arch's, between it and the wall.
			for(double x = b.x0 + 2; x + 1 <= b.x1 - 2; x += 4)
			{
				const QPointF pier(x + .5, py0 + .5), arch(x + .5, by0 + .5), wall(x + .5, wallY);
				// It stands on the ground, or on a lower roof, at the foot of
				// this wall: the wall starts on this deck.
				const int d = b.deck;
				if(in(d, pier) || in(d, arch) || (d > 0 && (in(d - 1, wall) && !in(d - 1, pier))))
					continue;
				if(d > 0 && !(in(d - 1, pier) && in(d - 1, arch)))
					continue;
				int h = 0;
				while(in(d + h, wall) && !in(d + h, pier))
					++h;
				if(h < 3 || used.contains(qMakePair(d, QPoint(int(x), int(py0)))))
					continue;
				bool clear = true;
				for(const Canvas::Passage& g : cv.passages)
					clear = clear && (d > 0 || std::abs(g.from.x() - x) > 2);
				if(!clear)
					continue;
				used.insert(qMakePair(d, QPoint(int(x), int(py0))));
				const int top = d + h - 1;
				const int joinLo = h >= 4 ? top - 1 : top;
				cv.Solid(d, top, Rect(x, py0, x + 1, py0 + 1));
				cv.Solid(joinLo, top, Rect(x, by0, x + 1, by0 + 1));
				if(top + 1 >= cv.decks.size())
				{
					cv.decks.resize(top + 2);
					cv.decks.last().rooms = false;
				}
				if(!in(top + 1, pier))
				{
					cv.Solid(top + 1, top + 1, Rect(x, py0, x + 1, py0 + 1));
					cv.ExtraPaint(RolePaint("bands"), top + 1, Rect(x, py0, x + 1, py0 + 1));
				}
				++piers;
			}
		}
	return piers;
}

void DressForLook(Canvas& cv, const LookShape& look, Rng& rng, int stairCells, QStringList& log)
{
	if(look.windows)
		cv.windows = look.windows;
	cv.neonEdge = look.neonEdge;
	// Setbacks and terraces: each box on a floor with rooms, from the
	// bottom up, no bigger than the one below it in the same place.
	QHash<int, QPair<int, int> > done;		// Box -> (in, front) it got.
	int stepped = 0;
	for(int i = 0; i < cv.boxes.size(); ++i)
	{
		Canvas::BoxRec& b = cv.boxes[i];
		if(!RoomedDeck(cv, b.deck))
			continue;
		int in = look.setback > 0 ? b.deck / look.setback : 0;
		int front = look.terrace > 0 ? b.deck / look.terrace : 0;
		const double chamfer = look.chamfer >= 0 ? look.chamfer : b.chamfer;
		// No more than the box below in the same place got, and one more.
		for(auto it = done.constBegin(); it != done.constEnd(); ++it)
		{
			const Canvas::BoxRec& u = cv.boxes.at(it.key());
			if(u.deck == b.deck - 1 && QRectF(QPointF(u.x0, u.y0), QPointF(u.x1, u.y1)).contains(QPointF((b.x0 + b.x1) / 2, (b.y0 + b.y1) / 2)))
			{
				in = qMin(in, it.value().first + 1);
				front = qMin(front, it.value().second + 1);
			}
		}
		while(in > 0 || front > 0)
		{
			if(ShrinkBox(cv, b, in, front, chamfer, stairCells))
				break;
			if(front > 0)
				--front;
			else
				--in;
		}
		if(in == 0 && front == 0 && chamfer != b.chamfer)
			ShrinkBox(cv, b, 0, 0, chamfer, stairCells);
		done.insert(i, qMakePair(in, front));
		if(in > 0 || front > 0)
			++stepped;
		// A garden on the step a terrace leaves.
		if(front > 0)
			for(auto it = done.constBegin(); it != done.constEnd(); ++it)
			{
				const Canvas::BoxRec& u = cv.boxes.at(it.key());
				if(u.deck == b.deck - 1 && u.y0 < b.y0 && u.x0 <= b.x1 && b.x0 <= u.x1)
					cv.ExtraPaint(PaintArgs("Grass", "#5f9e45", 5, 0), u.deck,
							Rect(qMax(u.x0, b.x0) + 1, u.y0 + 1, qMin(u.x1, b.x1) - 1, b.y0));
			}
	}
	if(stepped)
		log << QString("The look steps %1 floor outline(s) in.").arg(stepped);
	if(look.patches)
		for(const Canvas::BoxRec& b : cv.boxes)
			if(RoomedDeck(cv, b.deck) && rng.Chance(.5))
			{
				const int w = rng.Int(2, 5);
				const double x = b.x0 + 1 + rng.Int(0, qMax(0, int(b.x1 - b.x0) - w - 2));
				const bool back = rng.Chance(.5);
				cv.ExtraPaint(RolePaint(rng.Chance(.5) ? "bands" : "accent"), b.deck,
						back ? Rect(x, b.y1 - 1, x + w, b.y1) : Rect(x, b.y0, x + w, b.y0 + 1));
			}
	if(look.roof && QLatin1String(look.roof) == QLatin1String("pinnacles"))
		if(const int piers = GothicButtresses(cv))
			log << QString("Flying buttresses along the walls, an arch under each: %1.").arg(piers);
	if(!look.roof)
		return;
	// The roofs: boxes on floors with rooms with nothing on the deck above
	// over their middle.
	const QString kind = look.roof;
	QList<Roof> roofs;
	int highest = -1;
	// Any outline: a box's corner cut is known, others are kept a cell
	// clear of their corners.
	for(int d = 0; d < cv.decks.size(); ++d)
	{
		if(!RoomedDeck(cv, d))
			continue;
		const QList<QPolygonF>& hull = cv.decks.at(d).hull;
		for(int i = 0; i < hull.size(); ++i)
		{
			if(cv.decks.at(d).solid.contains(hull.at(i)))
				continue;
			const QRectF r = hull.at(i).boundingRect();
			if(r.width() < 6 || r.height() < 6)
				continue;
			if(d + 1 < cv.decks.size() && InsideAny(cv.decks.at(d + 1).hull, r.center()))
				continue;
			double chamfer = 2;
			for(const Canvas::BoxRec& b : cv.boxes)
				if(b.deck == d && b.index == i)
					chamfer = b.chamfer;
			roofs << Roof{ d, r.left(), r.top(), r.right(), r.bottom(), chamfer };
			highest = qMax(highest, d);
		}
	}
	if(roofs.isEmpty())
		return;
	// Room above for what stands on the roofs.
	auto ensure = [&](int deck) {
		while(cv.decks.size() <= deck)
		{
			cv.decks.resize(cv.decks.size() + 1);
			cv.decks.last().rooms = false;
		}
	};
	auto freeAbove = [&](int deck, const QPolygonF& p) {
		if(deck + 1 >= cv.decks.size())
			return true;
		for(const QPointF& q : p)
			if(InsideAny(cv.decks.at(deck + 1).hull, q))
				return false;
		const QPointF mid = p.boundingRect().center();
		return !InsideAny(cv.decks.at(deck + 1).hull, mid);
	};
	auto stand = [&](int deck, int up, const QPolygonF& p, const QJsonObject& topPaint) {
		if(!freeAbove(deck, p))
			return false;
		ensure(deck + up);
		cv.Solid(deck + 1, deck + up, p);
		if(!topPaint.isEmpty())
			cv.ExtraPaint(topPaint, deck + up, p);
		return true;
	};
	int placed = 0;
	for(const Roof& r : roofs)
	{
		const bool top = r.deck == highest;
		const double k = std::ceil(r.chamfer / 2);		// Corners in from a cut corner.
		const double cx = std::round((r.x0 + r.x1) / 2), cy = std::round((r.y0 + r.y1) / 2);
		if(kind == "spire" && top)
		{
			// Tapering from three cells each side to a needle.
			const int steps = 3 + rng.Int(0, 1);
			bool ok = freeAbove(r.deck, Rect(cx - 3, cy - 3, cx + 3, cy + 3));
			for(int i = 0; ok && i < steps; ++i)
			{
				const double h = qMax(1.0, 3.0 - i);
				ensure(r.deck + 1 + i);
				cv.Solid(r.deck + 1 + i, r.deck + 1 + i, Canvas::BoxOutline(cx - h, cy - h, cx + h, cy + h, h > 1 ? 1 : 0));
				cv.ExtraPaint(RolePaint("bands"), r.deck + 1 + i, Rect(cx - h, cy - h, cx + h, cy + h));
			}
			if(ok)
				++placed;
		}
		else if(kind == "pinnacles")
		{
			const int up = top ? 3 : 2;
			for(const QPointF& c : { QPointF(r.x0 + 1 + k, r.y0 + 1 + k), QPointF(r.x1 - 2 - k, r.y0 + 1 + k),
					QPointF(r.x0 + 1 + k, r.y1 - 2 - k), QPointF(r.x1 - 2 - k, r.y1 - 2 - k) })
				placed += stand(r.deck, up, Rect(c.x(), c.y(), c.x() + 1, c.y() + 1), RolePaint("bands")) ? 1 : 0;
			if(top && r.x1 - r.x0 >= 10 && r.y1 - r.y0 >= 10)
			{
				// The central spire: a stone tower, then a needle.
				if(freeAbove(r.deck, Rect(cx - 2, cy - 2, cx + 2, cy + 2)))
				{
					ensure(r.deck + 6);
					cv.Solid(r.deck + 1, r.deck + 3, Oct(cx, cy, 2));
					cv.Solid(r.deck + 4, r.deck + 6, Rect(cx - .5, cy - .5, cx + .5, cy + .5));
					cv.ExtraPaint(RolePaint("bands"), r.deck + 3, Oct(cx, cy, 2));
					++placed;
				}
			}
		}
		else if(kind == "turrets")
		{
			for(const QPointF& c : { QPointF(r.x0 + 1.5 + k, r.y0 + 1.5 + k), QPointF(r.x1 - 1.5 - k, r.y0 + 1.5 + k),
					QPointF(r.x0 + 1.5 + k, r.y1 - 1.5 - k), QPointF(r.x1 - 1.5 - k, r.y1 - 1.5 - k) })
				placed += stand(r.deck, 1, Rect(c.x() - 1.5, c.y() - 1.5, c.x() + 1.5, c.y() + 1.5), RolePaint("roof")) ? 1 : 0;
		}
		else if(kind == "masts" && top)
		{
			const int n = rng.Int(1, 2);
			for(int i = 0; i < n; ++i)
			{
				const double x = std::round(r.x0 + 2 + (r.x1 - r.x0 - 5) * (n == 1 ? rng.Range(.3, .7) : (i ? .8 : .2)));
				const double y = std::round(r.y0 + 2 + (r.y1 - r.y0 - 5) * rng.Range(.3, .7));
				const int up = rng.Int(3, 5);
				if(stand(r.deck, up, Rect(x, y, x + 1, y + 1), QJsonObject()))
				{
					cv.ExtraPaint(PaintArgs("Aircraft light", "#ff3a2a", 40, .1, .9), r.deck + up, Rect(x, y, x + 1, y + 1));
					++placed;
				}
			}
		}
		else if(kind == "chimneys")
		{
			// Victorian industry (the user found it too plain, 2026-12-02):
			// tall round brick stacks with bands and a cap, brass pipes
			// along the roof between them, and on the highest roof a clock
			// tower with a lit face and a stepped cap.
			const int n = r.x1 - r.x0 >= 14 ? 2 : 1;
			const QJsonObject brass = PaintArgs("Brass", "#b5892e", 600, .35);
			double first = -1, last = -1;
			const double sy = r.y1 - 3;
			for(int i = 0; i < n; ++i)
			{
				const double x = std::round(r.x0 + 3 + (r.x1 - r.x0 - 7) * (n == 1 ? .5 : (i ? .85 : .15)));
				const int up = top ? 5 : 4;
				const QPolygonF stack = Oct(x + .5, sy + .5, 1.5);
				if(!stand(r.deck, up, stack, RolePaint("accent")))
					continue;
				cv.ExtraPaint(RolePaint("bands"), r.deck + up - 2, stack);
				++placed;
				first = first < 0 ? x : first;
				last = x;
			}
			if(first >= 0 && last - first >= 4)
			{
				const QPolygonF pipe = Rect(first + 1, std::floor(sy), last - 1, std::floor(sy) + 1);
				if(stand(r.deck, 1, pipe, brass))
					++placed;
			}
			if(top && r.x1 - r.x0 >= 10 && r.y1 - r.y0 >= 8)
			{
				const double tx = std::round(r.x0 + (r.x1 - r.x0) * .5), ty = std::round(r.y0 + 2.5);
				const QPolygonF tower = Rect(tx - 1, ty - 1, tx + 2, ty + 2);
				if(freeAbove(r.deck, tower))
				{
					ensure(r.deck + 7);
					cv.Solid(r.deck + 1, r.deck + 5, tower);
					cv.ExtraPaint(PaintArgs("Clock face", "#efe3c2", 100, .1, .5), r.deck + 4, tower);
					cv.ExtraPaint(RolePaint("roof"), r.deck + 5, tower);
					cv.Solid(r.deck + 6, r.deck + 7, Rect(tx, ty, tx + 1, ty + 1));
					cv.ExtraPaint(brass, r.deck + 7, Rect(tx, ty, tx + 1, ty + 1));
					++placed;
				}
			}
		}
		else if(kind == "garden")
		{
			cv.ExtraPaint(PaintArgs("Grass", "#5f9e45", 5, 0), r.deck, Rect(r.x0 + 1, r.y0 + 1, r.x1 - 1, r.y1 - 1));
			++placed;
		}
		else if(kind == "vents")
		{
			const int n = rng.Int(1, 3);
			for(int i = 0; i < n; ++i)
			{
				const int w = rng.Int(2, 3);
				const double x = r.x0 + 2 + rng.Int(0, qMax(0, int(r.x1 - r.x0) - w - 4));
				const double y = r.y0 + 2 + rng.Int(0, qMax(0, int(r.y1 - r.y0) - 6));
				placed += stand(r.deck, 1, Rect(x, y, x + w, y + 2), RolePaint("bands")) ? 1 : 0;
			}
		}
		else if(kind == "plant" && r.x1 - r.x0 >= 10 && r.y1 - r.y0 >= 10)
		{
			const double in = r.x1 - r.x0 >= 16 ? 3 : 2;
			placed += stand(r.deck, 1, Rect(r.x0 + in, r.y0 + in, r.x1 - in, r.y1 - in), RolePaint("bands")) ? 1 : 0;
		}
		else if(kind == "sign")
		{
			const double w = qMin(6.0, r.x1 - r.x0 - 4);
			placed += stand(r.deck, 1, Rect(cx - w / 2, r.y0 + 1, cx + w / 2, r.y0 + 2), RolePaint("neon")) ? 1 : 0;
		}
	}
	if(placed)
		log << QString("On the roofs, for the look: %1 (%2).").arg(kind).arg(placed);
}

// The style drawn at its own size, scaled to the size asked for (the user,
// 2026-12-02): kx along x, ky along y, its decks to 'deckCount' (each new
// deck a copy of the one it comes from). The hull, pods, hangars and paint
// grow with it; the halls keep their width and the ladders and stairs their
// size, each kept as far from its hall as it was, so that they still meet.
void ScaleCanvas(Canvas& cv, double kx, double ky, int deckCount)
{
	const int n = qMax(1, cv.decks.size());
	const int T = qMax(1, deckCount);
	auto src = [&](int t) { return qMin(n - 1, t * n / T); };
	auto sx = [&](double x) { return x * kx; };
	auto sy = [&](double y) { return y * ky; };
	auto poly = [&](const QPolygonF& p) {
		QPolygonF q;
		for(const QPointF& pt : p)
			q << QPointF(sx(pt.x()), sy(pt.y()));
		return q;
	};
	// A hall: along its length scaled, across it its width kept, about its
	// scaled middle. A one-cell piece (of a ring, a round hall) covers the
	// cells it scales to, so that the pieces still touch.
	auto hall = [&](const QRect& r) {
		const bool alongX = r.width() > r.height(), alongY = r.height() > r.width();
		const int x0 = int(std::floor(sx(r.left()))), x1 = int(std::ceil(sx(r.right() + 1))) - 1;
		const int y0 = int(std::floor(sy(r.top()))), y1 = int(std::ceil(sy(r.bottom() + 1))) - 1;
		if(!alongX && !alongY && r.width() > 1)
		{
			const int cx = int(std::floor(sx(r.center().x() + .5))) - r.width() / 2;
			const int cy = int(std::floor(sy(r.center().y() + .5))) - r.height() / 2;
			return QRect(cx, cy, r.width(), r.height());
		}
		if(alongX)
		{
			const int cy = int(std::floor(sy(r.top() + r.height() / 2.0))) - r.height() / 2;
			return QRect(QPoint(x0, cy), QPoint(x1, cy + r.height() - 1));
		}
		if(alongY)
		{
			const int cx = int(std::floor(sx(r.left() + r.width() / 2.0))) - r.width() / 2;
			return QRect(QPoint(cx, y0), QPoint(cx + r.width() - 1, y1));
		}
		return QRect(QPoint(x0, y0), QPoint(qMax(x0, x1), qMax(y0, y1)));
	};
	// A cell near a hall keeps its distance from the hall's side (the
	// nearest hall on that deck); else it is scaled.
	auto keepBy = [&](int deck, const QPoint& c) {
		const DeckSpec& ds = cv.decks.at(qBound(0, deck, n - 1));
		int best = -1, bestD = 4;
		for(int i = 0; i < ds.corridors.size(); ++i)
		{
			const QRect& r = ds.corridors.at(i);
			const int dx = c.x() < r.left() ? r.left() - c.x() : c.x() > r.right() ? c.x() - r.right() : 0;
			const int dy = c.y() < r.top() ? r.top() - c.y() : c.y() > r.bottom() ? c.y() - r.bottom() : 0;
			if(dx + dy < bestD)
			{
				bestD = dx + dy;
				best = i;
			}
		}
		QPoint out(int(std::floor(sx(c.x() + .5))), int(std::floor(sy(c.y() + .5))));
		if(best < 0)
			return out;
		const QRect& r = ds.corridors.at(best);
		const QRect h = hall(r);
		// Across the hall (or both ways for a short piece): the same offset
		// from its side.
		if(r.width() <= r.height() || c.x() < r.left() || c.x() > r.right())
			out.setX(c.x() < r.left() ? h.left() - (r.left() - c.x()) : c.x() > r.right() ? h.right() + (c.x() - r.right())
					: qBound(h.left(), h.left() + (c.x() - r.left()), h.right()));
		if(r.height() <= r.width() || c.y() < r.top() || c.y() > r.bottom())
			out.setY(c.y() < r.top() ? h.top() - (r.top() - c.y()) : c.y() > r.bottom() ? h.bottom() + (c.y() - r.bottom())
					: qBound(h.top(), h.top() + (c.y() - r.top()), h.bottom()));
		return out;
	};

	Canvas out = cv;
	out.W = qMax(4, int(std::round(cv.W * kx)));
	out.D = qMax(4, int(std::round(cv.D * ky)));
	out.decks.clear();
	out.decks.resize(T);
	for(int t = 0; t < T; ++t)
	{
		const DeckSpec& from = cv.decks.at(src(t));
		DeckSpec& to = out.decks[t];
		to.rooms = from.rooms;
		for(const QPolygonF& p : from.hull)
			to.hull << poly(p);
		for(const QPolygonF& p : from.solid)
			to.solid << poly(p);
		for(const QRect& r : from.corridors)
			to.corridors << hall(r);
	}
	auto firstOf = [&](int d) { for(int t = 0; t < T; ++t) if(src(t) >= d) return t; return T - 1; };
	auto lastOf = [&](int d) { for(int t = T - 1; t >= 0; --t) if(src(t) <= d) return t; return 0; };
	out.cores.clear();
	for(const Core& c : cv.cores)
	{
		Core k = c;
		const QPoint at = keepBy(c.deckLo, QPoint(c.x, c.y));
		k.x = at.x();
		k.y = at.y();
		k.deckLo = firstOf(c.deckLo);
		k.deckHi = qMax(k.deckLo, lastOf(c.deckHi));
		out.cores << k;
	}
	out.passages.clear();
	for(const Canvas::Passage& g : cv.passages)
		for(int t = 0; t < T; ++t)
			if(src(t) == g.deck && (t == firstOf(g.deck)))
				out.passages << Canvas::Passage{ t, keepBy(g.deck, g.from), g.step };
	out.entrance = QPointF(sx(cv.entrance.x()), sy(cv.entrance.y()));
	out.bays.clear();
	for(const Canvas::Bay& b : cv.bays)
	{
		// Its size scaled, its side by the hall kept by the hall.
		Canvas::Bay k = b;
		const QPoint a = keepBy(b.deck, b.cells.topLeft()), z = keepBy(b.deck, b.cells.bottomRight());
		const int w = qMax(b.cells.width(), int(std::round(b.cells.width() * kx)));
		const int h = qMax(b.cells.height(), int(std::round(b.cells.height() * ky)));
		QRect r(a, QSize(w, h));
		if(b.outSide == TRI_S || b.outSide == TRI_W)
			r.moveBottomRight(QPoint(b.outSide == TRI_W ? a.x() + b.cells.width() - 1 : z.x(), z.y()));
		k.cells = r;
		k.deck = firstOf(b.deck);
		out.bays << k;
	}
	out.boxes.clear();
	for(const Canvas::BoxRec& b : cv.boxes)
		for(int t = 0; t < T; ++t)
			if(src(t) == b.deck)
				out.boxes << Canvas::BoxRec{ t, sx(b.x0), sy(b.y0), sx(b.x1), sy(b.y1), b.chamfer * qMin(kx, ky), b.index };
	out.accent.clear();
	for(const QPair<int, QPolygonF>& a : cv.accent)
		for(int t = 0; t < T; ++t)
			if(src(t) == a.first)
				out.accent << qMakePair(t, poly(a.second));
	for(Canvas::Extra& e : out.extras)
	{
		QList<QPair<int, QPolygonF> > areas;
		for(const QPair<int, QPolygonF>& a : e.areas)
			for(int t = 0; t < T; ++t)
				if(src(t) == a.first)
					areas << qMakePair(t, poly(a.second));
		e.areas = areas;
	}
	out.bandDecks.clear();
	for(int d : cv.bandDecks)
		out.bandDecks << lastOf(d);
	cv = out;
}

struct StyleDef
{
	PlanGenStyle	info;
	void			(*fill)(Canvas&, const StyleInput&);
};

const QList<StyleDef>& Styles()
{
	static QList<StyleDef> list;
	if(list.isEmpty())
	{
		auto add = [](const char* kind, const char* key, const char* label, const char* description, const char* purpose,
				const char* look, void (*fill)(Canvas&, const StyleInput&)) {
			StyleDef d;
			d.info.kind = kind;
			d.info.key = key;
			d.info.label = label;
			d.info.description = description;
			d.info.purpose = purpose;
			d.info.look = look;
			d.fill = fill;
			list << d;
		};
		add("building", "modern", "Modern towers", "A base over the whole site, one or more towers rising from it; "
				"ribbon windows.", "office_block", "Minimalist_Modernist", StyleModern);
		add("building", "stepped", "Stepped tiers", "Tiers that step in every few floors, ending in a spire; "
				"symmetrical.", "office_block", "Art_Deco_Streamline", StyleStepped);
		add("building", "courtyard", "Courtyard wings", "Wings round a courtyard: closed, a U or an L; corner "
				"pavilions.", "barracks", "Brutalist_Neo-brutalist", StyleCourtyard);
		add("building", "residential", "Apartment slabs", "Narrow slabs of flats with daylight in every one, side by "
				"side on a podium with the lobby.", "residential", "Cozy_neon", StyleResidential);
		add("building", "factory", "Factory hall", "A big production hall with rows of roof lights, an office block "
				"at the front, chimneys at the back.", "factory", "Industrial_decay_Rust", StyleFactory);
		add("building", "combustion", "Coal or gas power plant", "A turbine hall, a tall boiler house, chimneys with "
				"red bands, coal silos or round gas tanks.", "power_plant", "Industrial_decay_Rust", StyleCombustion);
		add("building", "fission", "Fission power plant", "A turbine hall, the reactor's domed containment, cooling "
				"towers.", "power_plant", "Brutalist_Neo-brutalist", StyleFission);
		add("building", "fusion", "Fusion power plant", "A control building, the reactor's ring with a steady glow, "
				"rows of radiator fins.", "power_plant", "Chrome_High-tech", StyleFusion);
		add("building", "wind", "Wind farm", "A small control building and a row of wind turbines.", "power_plant",
				"Minimalist_Modernist", StyleWind);
		add("building", "solar", "Solar tower", "A control building and a field of mirrors in rings round a tower "
				"with a glowing receiver.", "power_plant", "Solarpunk_Eco-futurist", StyleSolar);
		add("building", "hydro", "Hydroelectric dam", "A dam with a spillway, the powerhouse and its penstocks at "
				"the foot.", "power_plant", "Brutalist_Neo-brutalist", StyleHydro);
		add("ship", "cruiser", "Cruiser with pods", "A long hull tapering to the bow, the decks narrower upwards, "
				"engine pods on pylons aft.", "military_frigate", "", StyleCruiser);
		add("ship", "wedge", "Wedge with a tower", "A wedge narrowing to a point, each deck smaller, a tower aft "
				"with the bridge.", "military_frigate", "", StyleWedge);
		add("ship", "freighter", "Freighter", "A boxy hull with big holds and a bridge block on top at the bow.",
				"cargo_hauler", "", StyleFreighter);
		add("ship", "saucer", "Saucer and engineering hull", "A round saucer forward with a ring corridor, the "
				"engineering hull under it and aft, two nacelles on pylons.", "science_lab", "", StyleSaucer);
		add("ship", "tailsitter", "Rocket", "A classic rocket on its tail: a slim round body 10 to 14 times as tall "
				"as wide, a pointed nose, four swept fins, the drive at the foot.", "patrol_cutter", "", StyleTailSitter);
		add("ship", "expanse", "Expanse-style tower", "Decks across the thrust in a slim, flat-sided tower: a corvette, "
				"a light cruiser or a battleship (Rocinante, Morrigan, Donnager-inspired), in Martian navy paint.",
				"military_frigate", "Martian_Navy_MCRN-inspired",
				StyleExpanse);
		add("ship", "carrier", "Carrier", "Hangars with space vehicle spots and bay doors under a flight deck, an "
				"island with the bridge.", "military_frigate", "", StyleCarrier);
		add("ship", "earthalliance", "Earth Alliance destroyer", "A long spine with a keel, a command section "
				"at the bow and engine pods in a cross: a gravity drum amidships (Omega-inspired) or a sleek pointed "
				"hull with outrigger pods (Warlock-inspired).", "military_frigate", "Sci-fi_utilitarian_Military",
				StyleEarthAlliance);
		add("ship", "landship", "Land battleship", "A long, wide hull on four rows of tracks with a garage between "
				"them, a superstructure down the middle, turrets fore and aft and the bridge tower on top "
				"(Tarpan-inspired).", "military_frigate", "Sci-fi_utilitarian_Military", StyleLandship);
		add("ship", "lance", "Long-gun hull", "A long, slim hull with a spinal gun down its middle, a flat bow and "
				"the drives clustered at the stern.", "military_frigate", "", StyleLance);
		add("ship", "twin", "Twin hull", "Two hulls side by side with a bridge deck across them.", "colony_transport",
				"", StyleTwinHull);
		add("ship", "hauler", "Container hauler", "A crew module, a drive module and a spine between them with "
				"containers stacked along it.", "cargo_hauler", "", StyleHauler);
		add("ship", "ring", "Ring station", "A wheel with a ring corridor, spokes to the hub and the bridge on top "
				"of the hub.", "science_lab", "", StyleRing);
		add("ship", "spaceplane", "Spaceplane", "A slim fuselage with a pointed nose, a raised cockpit, delta wings, "
				"twin tail fins and the drive at the stern.", "shuttle", "", StyleSpaceplane);
		add("ship", "dropship", "Dropship", "A small ship with a vehicle bay and a ramp at the stern, the cockpit "
				"raised at the bow.", "shuttle", "", StyleDropship);
		// The ships' consoles: the integrated desk style that suits each.
		const QHash<QString, QString> consoles = {
			{ "cruiser", "angular" }, { "wedge", "angular" }, { "freighter", "slab" }, { "saucer", "lcars" },
			{ "tailsitter", "slab" }, { "expanse", "slab" }, { "carrier", "stargate" }, { "lance", "upright" }, { "twin", "desks" },
			{ "hauler", "slab" }, { "ring", "curved" }, { "dropship", "slab" }, { "spaceplane", "starwars" } };
		for(StyleDef& d : list)
			if(d.info.kind == "ship")
				d.info.console = consoles.value(d.info.key);
	}
	return list;
}

const StyleDef* FindStyle(const QString& kind, const QString& key)
{
	for(const StyleDef& d : Styles())
		if(d.info.kind == kind && (key.isEmpty() || d.info.key == key))
			return &d;
	return 0;
}

// A ship's stations: the consoles asked for; else those that suit the look
// asked for; else the style's own.
QString ShipConsoles(const PlanGenSettings& s, const StyleDef& style)
{
	if(!s.console.isEmpty())
		return s.console;
	static const char* byLook[][2] = {
		{ "Cozy_neon", "desks" }, { "Cyberpunk_Neon-noir", "angular" }, { "Brutalist_Neo-brutalist", "angular" },
		{ "Chrome_High-tech", "holographic" }, { "Art_Deco_Streamline", "upright" }, { "Gothic_Vertical", "upright" },
		{ "Steampunk_Victorian-industrial", "upright" }, { "Solarpunk_Eco-futurist", "curved" },
		{ "Minimalist_Modernist", "curved" }, { "Industrial_decay_Rust", "slab" }, { "Gritty_street-level", "slab" },
		{ "Corporate_Brutal_corporate", "angular" }, { "Fantasy_Medieval", "upright" },
		{ "Sci-fi_utilitarian_Military", "slab" }, { "Martian_Navy_MCRN-inspired", "slab" } };
	for(const auto& l : byLook)
		if(s.look == QLatin1String(l[0]))
			return l[1];
	return style.info.console.isEmpty() ? QString("hazeron") : style.info.console;
}

//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
// From a canvas to a plan.

const int kMargin = 2;		// Empty cells round the footprint.

bool OnSegment(const QPointF& p, const QPointF& a, const QPointF& b)
{
	const QPointF ab = b - a, ap = p - a;
	const double len2 = ab.x() * ab.x() + ab.y() * ab.y();
	const double cross = ab.x() * ap.y() - ab.y() * ap.x();
	if(len2 < 1e-12)
		return std::hypot(ap.x(), ap.y()) < 1e-6;
	if(std::fabs(cross) / std::sqrt(len2) > 1e-6)
		return false;
	const double t = (ap.x() * ab.x() + ap.y() * ab.y()) / len2;
	return t > -1e-9 && t < 1 + 1e-9;
}

// Inside or on the edge.
bool Inside(const QPolygonF& poly, const QPointF& p)
{
	const int n = poly.size();
	for(int i = 0; i < n; ++i)
		if(OnSegment(p, poly.at(i), poly.at((i + 1) % n)))
			return true;
	bool in = false;
	for(int i = 0, j = n - 1; i < n; j = i++)
	{
		const QPointF& a = poly.at(i);
		const QPointF& b = poly.at(j);
		if((a.y() > p.y()) != (b.y() > p.y()) && p.x() < (b.x() - a.x()) * (p.y() - a.y()) / (b.y() - a.y()) + a.x())
			in = !in;
	}
	return in;
}

bool InsideAny(const QList<QPolygonF>& polys, const QPointF& p)
{
	for(const QPolygonF& poly : polys)
		if(Inside(poly, p))
			return true;
	return false;
}

QColor RoomColour(const QString& type)
{
	const uint h = qHash(type);
	return QColor::fromHsv(int(h % 360), 90 + int((h >> 9) % 60), 170 + int((h >> 15) % 50));
}

struct Region
{
	QList<QPoint>	cells;
	QPoint			door;			// The room's cell the door is in,
	int				doorSide = 0;	// and the edge it is on.
	int				room = -1;
	bool			alive = true;
	QPointF Centre() const
	{
		QPointF c;
		for(const QPoint& p : cells)
			c += QPointF(p);
		return cells.isEmpty() ? c : c / cells.size();
	}
};

int SideTowards(const QPoint& from, const QPoint& to)
{
	const QPoint d = to - from;
	if(d.x() > 0) return TRI_E;
	if(d.x() < 0) return TRI_W;
	if(d.y() > 0) return TRI_N;
	return TRI_S;
}

const QPoint kSteps[4] = { QPoint(0, -1), QPoint(1, 0), QPoint(0, 1), QPoint(-1, 0) };	// TRI_S, E, N, W.

struct Builder
{
	TriPlan&			plan;
	const Canvas&		cv;
	Rng&				rng;
	bool				building;
	QStringList&		log;
	int					stairCells = 4;
	// Per deck.
	QVector<QSet<QPoint> >	corridor, core, solid, bay, lift;
	// Ships: rooms only where the ship needs them, the rest of the hull left
	// as volume for its systems (the halls cut back to what joins the rooms).
	bool				volume = false;
	int					hullCells = 0, usedCells = 0;
	QVector<QList<QPoint> >	liftDoor;		// Per deck: the lift's cell with its door, and the hall cell it opens onto.
	QVector<int>			hallRoom;
	QVector<QList<Region> >	regions;
	int					doorRow = 1, windowRow = 1;
	// The bays: the style's, then those asked for (AutoBays).
	QList<Canvas::Bay>	bays;
	QString				wantBays;			// PlanGenSettings::bays.
	bool				launchers = false;
	int					transporter = -1;	// Ships: -1 as the template has it, 0 none, 1 one.
	int					sickBay = -1;		// The same for a sick bay,
	int					weaponBay = -1;		// and a weapon bay.
	int					baysMissing = 0;	// Bays asked for that found no room.
	// For the score.
	int					floorCells = 0, roomCells = 0, lostCells = 0, stairFailures = 0, noEntrance = 0;

	Builder(TriPlan& p, const Canvas& c, Rng& r, bool b, QStringList& l) : plan(p), cv(c), rng(r), building(b), log(l), bays(c.bays) {}

	QPoint G(int x, int y) const { return QPoint(x + kMargin, y + kMargin); }	// Footprint to grid cell.

	bool Whole(int deck, const QPoint& c) const
	{
		if(c.x() < 0 || c.y() < 0 || c.x() >= plan.Width() || c.y() >= plan.Depth())
			return false;
		for(int k = 0; k < 4; ++k)
			if(!plan.Hull(TriRef(deck, c.x(), c.y(), k)))
				return false;
		return true;
	}

	void Hull()
	{
		const QPointF origin = plan.Corner(0, 0);
		for(int d = 0; d < cv.decks.size(); ++d)
		{
			QList<QPolygonF> polys;
			for(const QPolygonF& p : cv.decks.at(d).hull)
				polys << p.translated(kMargin, kMargin);
			for(int cy = 0; cy < plan.Depth(); ++cy)
				for(int cx = 0; cx < plan.Width(); ++cx)
					for(int k = 0; k < 4; ++k)
					{
						const TriRef t(d, cx, cy, k);
						QPointF c[3];
						plan.TriCorners(t, c);
						QPointF mid;
						bool in = true;
						for(QPointF& q : c)
						{
							q = (q - origin) / plan.cellFeet;
							mid += q / 3.0;
							in = in && InsideAny(polys, q);
						}
						plan.SetHull(t, in && InsideAny(polys, mid));
					}
			// Slanted sides that are not 45 degrees: a straight line each
			// (PlanLine), so the hull is one flat side there and not steps.
			// A side two outlines share (the pieces of a ring) is inside the
			// hull, not a side of it.
			QSet<QPair<QPoint, QPoint> > sides;
			for(const QPolygonF& poly : polys)
				for(int i = 0; i < poly.size(); ++i)
					sides.insert(qMakePair(poly.at(i).toPoint(), poly.at((i + 1) % poly.size()).toPoint()));
			for(const QPolygonF& poly : polys)
				for(int i = 0; i < poly.size(); ++i)
				{
					const QPoint a = poly.at(i).toPoint(), b = poly.at((i + 1) % poly.size()).toPoint();
					const int dx = std::abs(b.x() - a.x()), dy = std::abs(b.y() - a.y());
					if(dx == 0 || dy == 0 || dx == dy || sides.contains(qMakePair(b, a)))
						continue;
					PlanLine line;
					line.deck0 = line.deck1 = d;
					line.x0 = a.x();
					line.y0 = a.y();
					line.x1 = b.x();
					line.y1 = b.y();
					plan.lines << line;
				}
		}
	}

	// A central shaft (the user, 2026-12-01): a ship's one set of ladders
	// moved to where it is nearest the middle of the hull of its decks, as
	// long as it stands on whole cells of every deck it joins (no solid, no
	// bay) beside a corridor on each; the turbolift goes beside it
	// (PlaceLift), so the two make one shaft. 'mine' is the canvas this
	// builder reads (cv), to change. After Hull.
	void CentreShaft(Canvas& mine)
	{
		if(&mine != &cv || building || mine.cores.size() != 1 || mine.cores.first().stairs)
			return;
		Core& c = mine.cores.first();
		const int lo = c.deckLo, hi = qMin(c.deckHi, plan.Decks() - 1);
		QVector<QSet<QPoint> > hall(plan.Decks()), solidCells(plan.Decks());
		for(int d = lo; d <= hi; ++d)
		{
			for(const QRect& r : cv.decks.at(d).corridors)
				for(int y = r.top(); y <= r.bottom(); ++y)
					for(int x = r.left(); x <= r.right(); ++x)
						hall[d].insert(G(x, y));
			const QPointF origin = plan.Corner(0, 0);
			for(const QPolygonF& poly : cv.decks.at(d).solid)
			{
				const QPolygonF p = poly.translated(kMargin, kMargin);
				for(int cy = 0; cy < plan.Depth(); ++cy)
					for(int cx = 0; cx < plan.Width(); ++cx)
						for(int k = 0; k < 4; ++k)
							if(Inside(p, (plan.TriCentre(TriRef(d, cx, cy, k)) - origin) / plan.cellFeet))
								solidCells[d].insert(QPoint(cx, cy));
			}
		}
		// The middle: of the cells whole on every deck it joins, else of all
		// its decks' cells.
		QPointF mid;
		int n = 0;
		for(int cy = 0; cy < plan.Depth(); ++cy)
			for(int cx = 0; cx < plan.Width(); ++cx)
			{
				bool all = true;
				for(int d = lo; d <= hi && all; ++d)
					all = Whole(d, QPoint(cx, cy));
				if(all)
				{
					mid += QPointF(cx + .5, cy + .5);
					++n;
				}
			}
		if(n == 0)
			return;
		mid /= n;
		auto fits = [&](int x, int y) {
			for(int d = lo; d <= hi; ++d)
			{
				bool byHall = false;
				for(int i = 0; i < 2; ++i)
				{
					const QPoint p = G(x + i, y);
					if(!Whole(d, p) || solidCells.at(d).contains(p))
						return false;
					for(const Canvas::Bay& by : bays)
						if(by.deck == d && by.cells.contains(QPoint(x + i, y)))
							return false;
					byHall = byHall || hall.at(d).contains(p);
					for(const QPoint& st : kSteps)
						byHall = byHall || hall.at(d).contains(p + st);
				}
				if(!byHall)
					return false;
			}
			return true;
		};
		int bx = c.x, by = c.y;
		double best = std::hypot(G(c.x, c.y).x() + 1 - mid.x(), G(c.x, c.y).y() + .5 - mid.y());
		for(int y = -kMargin; y < plan.Depth() - kMargin; ++y)
			for(int x = -kMargin; x < plan.Width() - kMargin - 1; ++x)
			{
				const double dist = std::hypot(G(x, y).x() + 1 - mid.x(), G(x, y).y() + .5 - mid.y());
				if(dist < best - 1e-9 && fits(x, y))
				{
					best = dist;
					bx = x;
					by = y;
				}
			}
		if(bx != c.x || by != c.y)
		{
			c.x = bx;
			c.y = by;
			log << "The ladders moved to the middle of the hull, a shaft with the turbolift beside them.";
		}
	}

	// The cells of a core on its decks: stairs two lanes of stairCells + 2,
	// ladders two cells.
	QList<QPoint> CoreCells(const Core& c) const
	{
		QList<QPoint> cells;
		const int len = c.stairs ? stairCells + 2 : 2;
		const int lanes = c.stairs ? 2 : 1;
		for(int lane = 0; lane < lanes; ++lane)
			for(int i = 0; i < len; ++i)
				cells << (c.alongX ? G(c.x + i, c.y + lane * c.away) : G(c.x + lane * c.away, c.y + i));
		return cells;
	}

	void Corridors()
	{
		const int decks = cv.decks.size();
		corridor.resize(decks);
		core.resize(decks);
		hallRoom.fill(-1, decks);
		for(int d = 0; d < decks; ++d)
		{
			if(!cv.decks.at(d).rooms)
				continue;
			for(const QRect& r : cv.decks.at(d).corridors)
				for(int y = r.top(); y <= r.bottom(); ++y)
					for(int x = r.left(); x <= r.right(); ++x)
						if(Whole(d, G(x, y)))
							corridor[d].insert(G(x, y));
		}
		// Solid hull: cells with any part in a solid outline.
		solid.resize(decks);
		const QPointF origin = plan.Corner(0, 0);
		for(int d = 0; d < decks; ++d)
			for(const QPolygonF& poly : cv.decks.at(d).solid)
			{
				const QPolygonF p = poly.translated(kMargin, kMargin);
				for(int cy = 0; cy < plan.Depth(); ++cy)
					for(int cx = 0; cx < plan.Width(); ++cx)
						for(int k = 0; k < 4; ++k)
							if(Inside(p, (plan.TriCentre(TriRef(d, cx, cy, k)) - origin) / plan.cellFeet))
								solid[d].insert(QPoint(cx, cy));
			}
		// Bays: rooms of their own.
		AutoBays();
		bay.resize(decks);
		for(const Canvas::Bay& by : bays)
			if(by.deck < decks)
				for(int y = by.cells.top(); y <= by.cells.bottom(); ++y)
					for(int x = by.cells.left(); x <= by.cells.right(); ++x)
						bay[by.deck].insert(G(x, y));
		for(int d = 0; d < decks; ++d)
		{
			corridor[d] -= solid.at(d);
			corridor[d] -= bay.at(d);
		}
		// Passages: out from their cell until the hull ends.
		for(const Canvas::Passage& pa : cv.passages)
		{
			if(pa.deck >= decks)
				continue;
			QPoint c = G(pa.from.x(), pa.from.y());
			while(Whole(pa.deck, c) && !solid.at(pa.deck).contains(c) && !bay.at(pa.deck).contains(c))
			{
				corridor[pa.deck].insert(c);
				c += pa.step;
			}
		}
		for(const Core& c : cv.cores)
			for(int d = c.deckLo; d <= c.deckHi && d < decks; ++d)
				for(const QPoint& p : CoreCells(c))
					if(Whole(d, p) && !bay.at(d).contains(p))
					{
						corridor[d].insert(p);
						core[d].insert(p);
					}
		// The corridor pieces with stairs or ladders stay, each a hall of
		// its own (towers apart); with none, the biggest piece. The rest is
		// floor for rooms.
		for(int d = 0; d < decks; ++d)
		{
			QSet<QPoint> left = corridor.at(d);
			QList<QSet<QPoint> > pieces;
			while(!left.isEmpty())
			{
				QSet<QPoint> piece;
				QList<QPoint> todo;
				todo << *left.begin();
				left.remove(todo.first());
				while(!todo.isEmpty())
				{
					const QPoint p = todo.takeLast();
					piece.insert(p);
					for(const QPoint& s : kSteps)
						if(left.remove(p + s))
							todo << p + s;
				}
				pieces << piece;
			}
			QList<QSet<QPoint> > keep;
			for(const QSet<QPoint>& piece : pieces)
				if(piece.intersects(core.at(d)))
					keep << piece;
			if(keep.isEmpty() && !pieces.isEmpty())
			{
				int big = 0;
				for(int i = 1; i < pieces.size(); ++i)
					if(pieces.at(i).size() > pieces.at(big).size())
						big = i;
				keep << pieces.at(big);
			}
			QSet<QPoint> all;
			for(const QSet<QPoint>& piece : keep)
				all |= piece;
			if(all.size() < corridor.at(d).size())
				log << QString("Deck %1: %2 corridor cell(s) not joined to the stairs became floor for rooms.")
						.arg(d + 1).arg(corridor.at(d).size() - all.size());
			corridor[d] = all;
			core[d] &= all;
			for(int i = 0; i < keep.size(); ++i)
			{
				PlanRoom hall;
				hall.type = building && d == 0 ? "Lobby" : "Hall";
				hall.label = keep.size() == 1 ? QString("%1 %2").arg(hall.type).arg(d + 1)
						: QString("%1 %2%3").arg(hall.type).arg(d + 1).arg(QChar('a' + i));
				hall.colour = QColor(165, 165, 165);
				const int room = plan.rooms.size();
				plan.rooms << hall;
				if(i == 0)
					hallRoom[d] = room;
				for(const QPoint& p : keep.at(i))
					for(int k = 0; k < 4; ++k)
						plan.SetRoom(TriRef(d, p.x(), p.y(), k), room);
			}
		}
	}

	// A turbolift (ships of three decks or more): a shaft of 2 by 2 cells on
	// the same cells of every deck from the lowest with halls to the
	// highest, each stop beside a hall with a door onto it, as near the
	// ladders as it can be. The game runs the car straight up and down. A
	// blueprint with a lift of 30 stops or more does not read back, so a
	// taller ship has a lift for each 29 decks, the next starting where the
	// last ends.
	bool PlaceLift(int d0, int d1, int number)
	{
		QPointF aim(plan.Width() / 2.0, plan.Depth() / 2.0);
		for(const Core& c : cv.cores)
		{
			aim = QPointF(G(c.x, c.y)) + QPointF(.5, .5);
			break;
		}
		const QPoint quad[4] = { QPoint(0, 0), QPoint(1, 0), QPoint(0, 1), QPoint(1, 1) };
		QPoint best(-1, -1);
		double bestDist = 1e30;
		QList<QPoint> bestDoors;
		for(int cy = 0; cy + 1 < plan.Depth(); ++cy)
			for(int cx = 0; cx + 1 < plan.Width(); ++cx)
			{
				const QPoint at(cx, cy);
				const double dist = std::hypot(cx + 1 - aim.x(), cy + 1 - aim.y());
				if(dist >= bestDist)
					continue;
				bool fits = true;
				QList<QPoint> doors;
				for(int d = d0; d <= d1 && fits; ++d)
				{
					for(const QPoint& q : quad)
					{
						const QPoint p = at + q;
						fits = fits && Whole(d, p) && !corridor.at(d).contains(p) && !solid.at(d).contains(p)
								&& !bay.at(d).contains(p) && !lift.at(d).contains(p) && !BySlope(d, p);
					}
					// A door from one of its cells onto a hall (not the
					// ladders) on this deck.
					bool door = false;
					for(int i = 0; i < 4 && fits && !door; ++i)
						for(int sd = 0; sd < 4 && !door; ++sd)
						{
							const QPoint p = at + quad[i], h = p + kSteps[sd];
							if(h.x() >= at.x() && h.x() <= at.x() + 1 && h.y() >= at.y() && h.y() <= at.y() + 1)
								continue;
							if(corridor.at(d).contains(h) && !core.at(d).contains(h))
							{
								doors << p << h;
								door = true;
							}
						}
					fits = fits && door;
				}
				if(fits)
				{
					best = at;
					bestDist = dist;
					bestDoors = doors;
				}
			}
		if(best.x() < 0)
			return false;
		PlanRoom shaft;
		shaft.type = "Turbo Lift";
		shaft.label = QString("Turbo Lift %1").arg(number);
		shaft.colour = RoomColour("Turbo Lift");
		const int room = plan.rooms.size();
		plan.rooms << shaft;
		for(int d = d0; d <= d1; ++d)
		{
			for(const QPoint& q : quad)
			{
				lift[d].insert(best + q);
				for(int k = 0; k < 4; ++k)
					plan.SetRoom(TriRef(d, best.x() + q.x(), best.y() + q.y(), k), room);
			}
			const int i = 2 * (d - d0);
			liftDoor[d] << bestDoors.at(i) << bestDoors.at(i + 1);
			PlanDoor door;
			door.deck = d;
			door.cx = bestDoors.at(i).x();
			door.cy = bestDoors.at(i).y();
			door.side = SideTowards(bestDoors.at(i), bestDoors.at(i + 1));
			door.row = doorRow++;
			plan.doors << door;
		}
		log << QString("A turbolift from deck %1 to deck %2.").arg(d0 + 1).arg(d1 + 1);
		return true;
	}

	void Lifts()
	{
		const int decks = cv.decks.size(), most = 29;
		lift.resize(decks);
		liftDoor.resize(decks);
		QList<int> roomed;
		for(int d = 0; d < decks; ++d)
			if(cv.decks.at(d).rooms && !corridor.at(d).isEmpty())
				roomed << d;
		if(roomed.size() < 3)
			return;
		if(roomed.last() - roomed.first() + 1 > most)
		{
			int number = 0;
			for(int d0 = roomed.first(); d0 < roomed.last(); d0 += most - 1)
			{
				// As high as it goes, the top decks (the narrow nose) left
				// out if need be.
				const int d1 = qMin(roomed.last(), d0 + most - 1);
				bool placed = false;
				for(int e = d1; e >= d0 + 2 && !placed; --e)
					placed = PlaceLift(d0, e, number + 1);
				if(!placed)
					log << QString("No place for a turbolift from deck %1 to deck %2.").arg(d0 + 1).arg(d1 + 1);
				else
					++number;
			}
			return;
		}
		// The longest run of decks first, then one deck fewer at either end.
		for(int drop = 0; drop + 3 <= roomed.size(); ++drop)
			for(int lo = 0; lo <= drop; ++lo)
				if(PlaceLift(roomed.at(lo), roomed.at(roomed.size() - 1 - (drop - lo)), 1))
					return;
		log << "No place for a turbolift on the same cells of three decks or more, beside the halls.";
	}

	// Rooms off the corridors: a door every few cells along each corridor,
	// and each door's room the floor nearest to it.
	void Rooms()
	{
		const int decks = cv.decks.size();
		regions.resize(decks);
		for(int d = 0; d < decks; ++d)
		{
			if(!cv.decks.at(d).rooms || corridor.at(d).isEmpty())
				continue;
			QSet<QPoint> floor;
			for(int cy = 0; cy < plan.Depth(); ++cy)
				for(int cx = 0; cx < plan.Width(); ++cx)
				{
					const QPoint p(cx, cy);
					if(Whole(d, p) && !corridor.at(d).contains(p) && !solid.at(d).contains(p) && !bay.at(d).contains(p)
							&& !lift.value(d).contains(p) && !BySlope(d, p))
						floor.insert(p);
				}
			floorCells += floor.size();
			// Door places: floor cells beside a corridor cell (not the
			// stairs), one per run of 'every' cells along each line.
			struct Spot { QPoint cell; int side; int line; int along; };
			QList<Spot> spots;
			QList<QPoint> sortedCorridor = corridor.at(d).values();
			std::sort(sortedCorridor.begin(), sortedCorridor.end(), [](const QPoint& a, const QPoint& b) {
				return a.y() != b.y() ? a.y() < b.y() : a.x() < b.x();
			});
			QSet<QPoint> taken;
			for(int s = 0; s < 4; ++s)
				for(const QPoint& c : sortedCorridor)
				{
					if(core.at(d).contains(c))
						continue;
					const QPoint f = c + kSteps[s];
					if(!floor.contains(f) || taken.contains(f))
						continue;
					taken.insert(f);
					const bool horizontal = s == TRI_S || s == TRI_N;
					spots << Spot{ f, SideTowards(f, c), s * 100000 + (horizontal ? f.y() : f.x()),
							horizontal ? f.x() : f.y() };
				}
			std::sort(spots.begin(), spots.end(), [](const Spot& a, const Spot& b) {
				return a.line != b.line ? a.line < b.line : a.along < b.along;
			});
			QList<Region>& regs = regions[d];
			int lastLine = -1, lastAlong = 0, gap = 0;
			for(const Spot& sp : spots)
			{
				if(sp.line != lastLine || sp.along - lastAlong >= gap || sp.along < lastAlong)
				{
					Region r;
					r.door = sp.cell;
					r.doorSide = sp.side;
					regs << r;
					lastLine = sp.line;
					lastAlong = sp.along;
					gap = rng.Int(cv.doorEvery[0], cv.doorEvery[1]);
				}
			}
			// The floor shared out: a cell that looks straight across the
			// floor to a corridor goes to the door whose stretch of that
			// corridor faces it (so rooms are rectangles, and a strip
			// between two corridors goes whole to one of them); what is
			// left goes to its nearest neighbour.
			QHash<int, QList<int> > byLine;		// Line: the regions on it, in order along it.
			QHash<int, int> lineOf;				// Region: its line.
			for(int i = 0; i < regs.size(); ++i)
			{
				for(const Spot& sp : spots)
					if(sp.cell == regs.at(i).door)
					{
						byLine[sp.line] << i;
						lineOf.insert(i, sp.line);
						break;
					}
			}
			QHash<QPoint, int> owner;
			for(const QPoint& p : floor)
			{
				// Each way it looks: the corridor line it sees and how far.
				struct Seen { int line; int along; int dist; int way; };
				QList<Seen> seen;
				for(int s = 0; s < 4; ++s)
				{
					QPoint q = p;
					QPoint last = p;
					int dist = 0;
					while(floor.contains(q))
					{
						last = q;
						q += kSteps[s];
						++dist;
					}
					if(!corridor.at(d).contains(q) || core.at(d).contains(q))
						continue;
					// The spot beside the corridor in this column or row: the
					// line is the side of the corridor it is on.
					const int side = (s + 2) % 4;		// From the corridor towards the cell.
					const bool horizontal = side == TRI_S || side == TRI_N;
					const int line = side * 100000 + (horizontal ? last.y() : last.x());
					if(byLine.contains(line))
						seen << Seen{ line, horizontal ? p.x() : p.y(), dist, s };
				}
				int bestLine = -1, bestAlong = 0;
				if(!seen.isEmpty())
				{
					// The nearest; but in a narrow strip between two corridors
					// facing each other, the whole strip goes to one of them.
					int n = 0;
					for(int i = 1; i < seen.size(); ++i)
						if(seen.at(i).dist < seen.at(n).dist || (seen.at(i).dist == seen.at(n).dist && seen.at(i).line < seen.at(n).line))
							n = i;
					Seen pick = seen.at(n);
					for(const Seen& o : seen)
						if(o.way == (pick.way + 2) % 4 && o.dist + pick.dist - 1 <= 6 && o.line < pick.line)
							pick = o;
					bestLine = pick.line;
					bestAlong = pick.along;
				}
				if(bestLine < 0)
					continue;
				const QList<int>& onLine = byLine.value(bestLine);
				int pick = onLine.first();
				for(int i : onLine)
				{
					const QPoint door = regs.at(i).door;
					const int along = (bestLine / 100000 == TRI_S || bestLine / 100000 == TRI_N) ? door.x() : door.y();
					if(along <= bestAlong)
						pick = i;
				}
				owner.insert(p, pick);
			}
			// Each door's own cell is its room's.
			for(int i = 0; i < regs.size(); ++i)
				if(regs.at(i).alive && lineOf.contains(i))
					owner.insert(regs.at(i).door, i);
				else
					regs[i].alive = false;
			// The rest: from the cells already shared out, nearest first.
			QList<QPoint> front = owner.keys();
			std::sort(front.begin(), front.end(), [](const QPoint& a, const QPoint& b) {
				return a.y() != b.y() ? a.y() < b.y() : a.x() < b.x();
			});
			while(!front.isEmpty())
			{
				QList<QPoint> next;
				for(const QPoint& p : front)
					for(const QPoint& s : kSteps)
					{
						const QPoint q = p + s;
						if(floor.contains(q) && !owner.contains(q))
						{
							owner.insert(q, owner.value(p));
							next << q;
						}
					}
				front = next;
			}
			// A room's cells away from its door (cut off by another room)
			// go to a neighbour, a few rounds until none are left over.
			for(int round = 0; round < 4; ++round)
			{
				QSet<QPoint> joined;
				for(int i = 0; i < regs.size(); ++i)
				{
					if(!regs.at(i).alive || owner.value(regs.at(i).door, -1) != i)
						continue;
					QList<QPoint> todo;
					todo << regs.at(i).door;
					joined.insert(regs.at(i).door);
					while(!todo.isEmpty())
					{
						const QPoint p = todo.takeLast();
						for(const QPoint& st : kSteps)
						{
							const QPoint q = p + st;
							if(!joined.contains(q) && owner.value(q, -1) == i)
							{
								joined.insert(q);
								todo << q;
							}
						}
					}
				}
				QList<QPoint> stray;
				for(auto it = owner.constBegin(); it != owner.constEnd(); ++it)
					if(!joined.contains(it.key()))
						stray << it.key();
				if(stray.isEmpty())
					break;
				std::sort(stray.begin(), stray.end(), [](const QPoint& a, const QPoint& b) {
					return a.y() != b.y() ? a.y() < b.y() : a.x() < b.x();
				});
				bool moved = true;
				while(moved)
				{
					moved = false;
					for(int j = 0; j < stray.size(); ++j)
					{
						const QPoint p = stray.at(j);
						for(const QPoint& st : kSteps)
							if(joined.contains(p + st))
							{
								owner.insert(p, owner.value(p + st));
								joined.insert(p);
								stray.removeAt(j--);
								moved = true;
								break;
							}
					}
				}
			}
			for(auto it = owner.constBegin(); it != owner.constEnd(); ++it)
				regs[it.value()].cells << it.key();
			lostCells += floor.size() - owner.size();
			// Small rooms join the neighbour they share the longest wall with.
			for(int i = 0; i < regs.size(); ++i)
			{
				Region& r = regs[i];
				if(!r.alive || r.cells.size() >= cv.smallest)
					continue;
				QHash<int, int> shared;
				for(const QPoint& p : r.cells)
					for(const QPoint& s : kSteps)
					{
						const int o = owner.value(p + s, -1);
						if(o >= 0 && o != i && regs.at(o).alive)
							++shared[o];
					}
				int best = -1, most = 0;
				for(auto it = shared.constBegin(); it != shared.constEnd(); ++it)
					if(it.value() > most || (it.value() == most && it.key() < best))
					{
						best = it.key();
						most = it.value();
					}
				if(best < 0)
				{
					// Boxed in by the corridor: it becomes corridor.
					for(const QPoint& p : r.cells)
					{
						owner.remove(p);
						corridor[d].insert(p);
						for(int k = 0; k < 4; ++k)
							plan.SetRoom(TriRef(d, p.x(), p.y(), k), plan.Room(TriRef(d, r.door.x() + kSteps[r.doorSide].x(),
									r.door.y() + kSteps[r.doorSide].y(), 0)));
					}
					r.cells.clear();
					r.alive = false;
					continue;
				}
				for(const QPoint& p : r.cells)
					owner.insert(p, best);
				regs[best].cells << r.cells;
				r.cells.clear();
				r.alive = false;
			}
			for(const Region& r : regs)
				if(r.alive)
					roomCells += r.cells.size();
		}
	}

	int AddRoom(const QString& type, int count)
	{
		PlanRoom room;
		room.type = type;
		room.label = QString("%1 %2").arg(type).arg(count);
		room.colour = RoomColour(type);
		plan.rooms << room;
		return plan.rooms.size() - 1;
	}

	void PaintRegion(int deck, Region& r, int room)
	{
		r.room = room;
		for(const QPoint& p : r.cells)
			for(int k = 0; k < 4; ++k)
				plan.SetRoom(TriRef(deck, p.x(), p.y(), k), room);
	}

	// Buildings: the rooms the purpose wants, the biggest first, each kind
	// in turn so that there is some of each; a utility room on each floor.
	void NameBuildingRooms(const QString& purpose)
	{
		QStringList pool = BuildingRoomTypesFor(purpose);
		for(const char* drop : { "Hall", "Lobby", "Turbo Lift", "Public Lift", "Reception", "Utility" })
			pool.removeAll(drop);
		if(pool.isEmpty())
			pool << "Office" << "Store";
		QHash<QString, int> counts;
		int turn = rng.Int(0, pool.size() - 1);
		for(int d = 0; d < regions.size(); ++d)
		{
			QList<int> order;
			for(int i = 0; i < regions.at(d).size(); ++i)
				if(regions.at(d).at(i).alive)
					order << i;
			std::sort(order.begin(), order.end(), [&](int a, int b) {
				return regions.at(d).at(a).cells.size() > regions.at(d).at(b).cells.size();
			});
			for(int j = 0; j < order.size(); ++j)
			{
				const bool utility = j == order.size() - 1 && order.size() >= 3;
				// The purpose's main room (the first) three times as often.
				const int slot = turn++ % (pool.size() + 2);
				const QString type = utility ? QString("Utility") : pool.at(slot < 3 ? 0 : slot - 2);
				PaintRegion(d, regions[d][order.at(j)], AddRoom(type, ++counts[type]));
			}
		}
	}

	// Ships: only rooms the game does something with (interior.cpp,
	// ShipRoomHoldAccess, and the stations): the bridge forward on the top
	// deck, one engine room aft on the lowest (refuelling), a sick bay, a
	// transporter room, a galley, the template's barracks and cargo holds,
	// and berths in all the rest: a stateroom, officers' cabins on the upper
	// decks, crew cabins. Stations with no room of their own go on the
	// bridge (integrated desks). Returns the rooms that found no place.
	// A room cut down to about 'want' cells, grown out from its door: the
	// nearest cells first (a squarish room), or for the bridge the most
	// forward ones first (so that it reaches the bow and its windows).
	void Trim(Region& r, int want, bool forward)
	{
		if(r.cells.size() <= want)
			return;
		const QSet<QPoint> all(r.cells.begin(), r.cells.end());
		QSet<QPoint> kept;
		kept.insert(r.door);
		QSet<QPoint> front;
		auto key = [&](const QPoint& p) {
			const QPoint d = p - r.door;
			const double cheb = qMax(std::abs(d.x()), std::abs(d.y()));
			return forward ? -p.x() * 100.0 + cheb : cheb * 100.0 + std::abs(d.x()) + std::abs(d.y());
		};
		auto grow = [&](const QPoint& p) {
			for(const QPoint& st : kSteps)
				if(all.contains(p + st) && !kept.contains(p + st))
					front.insert(p + st);
		};
		grow(r.door);
		while(kept.size() < want && !front.isEmpty())
		{
			QPoint pick = *front.begin();
			for(const QPoint& q : front)
				if(key(q) < key(pick) || (key(q) == key(pick) && (q.y() < pick.y() || (q.y() == pick.y() && q.x() < pick.x()))))
					pick = q;
			front.remove(pick);
			kept.insert(pick);
			grow(pick);
		}
		QList<QPoint> cells;
		for(const QPoint& p : r.cells)
			if(kept.contains(p))
				cells << p;
		r.cells = cells;
	}

	// The bridge cut to its size: a compact block at the front of its space
	// (against the bow, for its windows), not a strip along it; when that
	// leaves it away from its door, the hall runs on to it (a big ship's
	// bridge, the user, 2026-12-02).
	void BridgeTrim(int d, Region& r, int want)
	{
		if(r.cells.size() <= want)
			return;
		const QSet<QPoint> all(r.cells.begin(), r.cells.end());
		QPoint tip = r.cells.first();
		for(const QPoint& p : r.cells)
			if(p.x() > tip.x() || (p.x() == tip.x() && std::abs(p.y() - r.door.y()) < std::abs(tip.y() - r.door.y())))
				tip = p;
		const double rad = std::sqrt(double(want)) / 2;
		const QPointF c(tip.x() - rad, tip.y());
		auto key = [&](const QPoint& q) { return qMax(std::fabs(q.x() - c.x()), std::fabs(q.y() - c.y())) * 100 - q.x(); };
		QSet<QPoint> kept, front;
		kept.insert(tip);
		auto grow = [&](const QPoint& p) {
			for(const QPoint& st : kSteps)
				if(all.contains(p + st) && !kept.contains(p + st))
					front.insert(p + st);
		};
		grow(tip);
		while(kept.size() < want && !front.isEmpty())
		{
			QPoint pick = *front.begin();
			for(const QPoint& q : front)
				if(key(q) < key(pick) || (key(q) == key(pick) && (q.y() < pick.y() || (q.y() == pick.y() && q.x() < pick.x()))))
					pick = q;
			front.remove(pick);
			kept.insert(pick);
			grow(pick);
		}
		if(!kept.contains(r.door))
		{
			// The way from the door to the block, through the space.
			QHash<QPoint, QPoint> from;
			QList<QPoint> queue;
			queue << r.door;
			from.insert(r.door, r.door);
			QPoint end(-1, -1), into(-1, -1);
			for(int i = 0; i < queue.size() && end.x() < 0; ++i)
				for(const QPoint& st : kSteps)
				{
					const QPoint q = queue.at(i) + st;
					if(kept.contains(q))
					{
						end = queue.at(i);
						into = q;
						break;
					}
					if(all.contains(q) && !from.contains(q))
					{
						from.insert(q, queue.at(i));
						queue << q;
					}
				}
			if(end.x() < 0 || d >= hallRoom.size() || hallRoom.at(d) < 0)
			{
				Trim(r, want, true);
				return;
			}
			for(QPoint p = end;; p = from.value(p))
			{
				for(int k = 0; k < 4; ++k)
					plan.SetRoom(TriRef(d, p.x(), p.y(), k), hallRoom.at(d));
				corridor[d].insert(p);
				if(p == r.door)
					break;
			}
			r.door = into;
			for(int k = 0; k < 4; ++k)
				if(into + kSteps[k] == end)
					r.doorSide = k;
		}
		QList<QPoint> cells;
		for(const QPoint& p : r.cells)
			if(kept.contains(p))
				cells << p;
		r.cells = cells;
	}

	// Any hull on the deck.
	bool HasHull(int d) const
	{
		return d >= 0 && d < cv.decks.size() && !cv.decks.at(d).hull.isEmpty();
	}

	// The deck's cells with any hull.
	int HullCells(int d) const
	{
		int n = 0;
		for(int cy = 0; cy < plan.Depth(); ++cy)
			for(int cx = 0; cx < plan.Width(); ++cx)
				for(int k = 0; k < 4; ++k)
					if(plan.Hull(TriRef(d, cx, cy, k)))
					{
						++n;
						break;
					}
		return n;
	}

	// A cell that a slanted side drawn as one straight line (not 45
	// degrees) passes through a corner of: a room there would reach out of
	// the hull.
	bool NearCutSide(int d, const QPoint& q) const
	{
		const QPointF c(q.x() + .5, q.y() + .5);
		for(const PlanLine& l : plan.lines)
		{
			if(d < qMin(l.deck0, l.deck1) || d > qMax(l.deck0, l.deck1))
				continue;
			const QPointF a(l.x0, l.y0), b(l.x1, l.y1), ab = b - a;
			const double len2 = QPointF::dotProduct(ab, ab);
			const double t = len2 > 0 ? qBound(0.0, QPointF::dotProduct(c - a, ab) / len2, 1.0) : 0;
			const QPointF p = a + ab * t;
			if(std::hypot(c.x() - p.x(), c.y() - p.y()) < .72)
				return true;
		}
		return false;
	}

	// The bridge sees out: rooms keep a cell back from a slanted side of
	// the hull, so the bridge takes the free cells between it and the hull
	// wall (two rounds), and has windows there; not where a cut side passes
	// through a cell's corner, nor under a deck above that does not cover
	// the cell (the hull slopes in there), but under a broad cap with no
	// rooms (a crown) for the view.
	void ReachOut(int d, Region& r)
	{
		QSet<QPoint> mine(r.cells.begin(), r.cells.end());
		// Rooms already given keep their cells; the others (not given yet)
		// keep their doors, and lose to the bridge what it takes.
		QSet<QPoint> taken;
		for(const Region& o : regions.at(d))
			if(&o != &r && o.alive)
			{
				if(o.room >= 0)
					for(const QPoint& p : o.cells)
						taken.insert(p);
				taken.insert(o.door);
			}
		for(int round = 0; round < 2; ++round)
		{
			QList<QPoint> add;
			for(const QPoint& p : mine)
				for(const QPoint& st : kSteps)
				{
					const QPoint q = p + st;
					if(mine.contains(q) || taken.contains(q) || !Whole(d, q) || corridor.at(d).contains(q)
							|| solid.at(d).contains(q) || bay.at(d).contains(q) || lift.value(d).contains(q)
							|| plan.CellRoom(d, q.x(), q.y()) >= 0 || NearCutSide(d, q)
							|| (d + 1 < plan.Decks() && HasHull(d + 1) && !Whole(d + 1, q)
								&& (cv.decks.at(d + 1).rooms || 2 * HullCells(d + 1) < HullCells(d))))
						continue;
					// Towards the hull: a cell beside the outside or a cut cell,
					// or one more on the way to such a cell.
					bool byHull = false;
					for(int sd = 0; sd < 4 && !byHull; ++sd)
						byHull = OuterWall(d, q, sd) || (round == 0 && !Whole(d, q + kSteps[sd]) && !mine.contains(q + kSteps[sd]));
					for(int sd = 0; sd < 4 && !byHull && round == 0; ++sd)
						for(int sd2 = 0; sd2 < 4 && !byHull; ++sd2)
							byHull = OuterWall(d, q + kSteps[sd], sd2) && Whole(d, q + kSteps[sd]) && !taken.contains(q + kSteps[sd]);
					if(byHull)
						add << q;
				}
			if(add.isEmpty())
				break;
			for(const QPoint& q : add)
				if(!mine.contains(q))
				{
					mine.insert(q);
					r.cells << q;
				}
		}
		// The rooms not given yet: without what the bridge took, and only the
		// part still joined to their doors.
		for(Region& o : regions[d])
		{
			if(&o == &r || !o.alive || o.room >= 0)
				continue;
			QSet<QPoint> left;
			for(const QPoint& p : o.cells)
				if(!mine.contains(p))
					left.insert(p);
			QSet<QPoint> joined;
			QList<QPoint> todo;
			if(left.contains(o.door))
			{
				todo << o.door;
				joined.insert(o.door);
			}
			while(!todo.isEmpty())
			{
				const QPoint p = todo.takeLast();
				for(const QPoint& st : kSteps)
					if(left.contains(p + st) && !joined.contains(p + st))
					{
						joined.insert(p + st);
						todo << p + st;
					}
			}
			QList<QPoint> cells;
			for(const QPoint& p : o.cells)
				if(joined.contains(p))
					cells << p;
			o.cells = cells;
		}
	}

	// Ships, volume first: the rooms the crew and the template need, each
	// of about the size it needs, in the regions that suit it; the other
	// regions stay empty hull, volume for the ship's systems.
	QStringList NameShipRoomsForVolume(const QString& purpose)
	{
		const ShipTemplate* t = FindTemplate(purpose);
		const double cellArea = plan.cellFeet * plan.cellFeet;
		auto cells = [&](double sqft) { return qMax(4, int(std::ceil(sqft / cellArea))); };
		int stations = 0, barracks = 0;
		bool sick = false, transporter = false, galley = false;
		BerthSpec berths;
		if(t)
		{
			berths = t->berths;
			stations = t->stations.size();
			for(const RoomSpec& r : t->rooms)
			{
				if(r.type == "Barracks")
					barracks += qMax(1, r.count);
				sick = sick || r.type == "Sick Bay";
				transporter = transporter || r.type == "Transporter Room";
				galley = galley || r.type == "Galley";
			}
		}
		if(this->transporter >= 0)
			transporter = this->transporter == 1;		// Every ship, or none (the transporter option).
		if(sickBay >= 0)
			sick = sickBay == 1;
		const bool weapons = weaponBay == 1;
		struct Need { QString type; int cells; int place; };	// place: 0 top deck forward, 1 low aft, 2 low, 3 high, 4 any.
		QList<Need> needs;
		// A small craft: under 600 whole cells of hull.
		int whole = 0;
		for(int d = 0; d < plan.Decks(); ++d)
			for(int cy = 0; cy < plan.Depth(); ++cy)
				for(int cx = 0; cx < plan.Width(); ++cx)
					whole += Whole(d, QPoint(cx, cy)) ? 1 : 0;
		const bool small = whole < 600;
		// Roomy: about 450 sq ft and 100 more for each station (the user found
		// them too small, 2026-12-01); a small craft's from 300 sq ft.
		needs << Need{ "Bridge", qBound(cells(small ? 300 : 700), cells(450 + 100.0 * stations), cells(small ? 900 : 2400)), 0 };
		needs << Need{ "Engine Room", cells(225), 1 };
		// The berths before the rooms that are nice to have: the crew must
		// sleep somewhere.
		needs << Need{ "Stateroom", cells(225), 3 };
		// Berths: a cabin for two officers, one for four of the crew or
		// passengers, a barracks for eight troops (the berths need about 4 ft
		// by 4 ft each and a walk round them).
		for(int i = 0; i < (berths.officer + 1) / 2; ++i)
			needs << Need{ "Officer Cabin", cells(150), 3 };
		for(int i = 0; i < (berths.crew + berths.passenger + 3) / 4; ++i)
			needs << Need{ "Crew Cabin", cells(225), 4 };
		const int troopRooms = berths.troop > 0 ? (berths.troop + 7) / 8 : barracks;
		for(int i = 0; i < troopRooms; ++i)
			needs << Need{ "Barracks", cells(375), 2 };
		if(sick)
			needs << Need{ "Sick Bay", cells(small ? 160 : 300), 4 };
		if(weapons)
			needs << Need{ "Weapon Bay", cells(small ? 160 : 300), 4 };		// Its fire control stations.
		// The transporter's console and about six pads; a small craft's its
		// console and two.
		if(transporter)
			needs << Need{ "Transporter Room", cells(small ? 160 : 400), 4 };
		if(galley)
			needs << Need{ "Galley", cells(225), 4 };
		struct Free { int deck; int index; };
		QList<Free> spare;
		int topDeck = -1;
		for(int d = 0; d < regions.size(); ++d)
			for(int i = 0; i < regions.at(d).size(); ++i)
				if(regions.at(d).at(i).alive)
				{
					spare << Free{ d, i };
					topDeck = qMax(topDeck, d);
				}
		QHash<QString, int> counts;
		QStringList missing;
		for(const Need& n : needs)
		{
			int best = -1;
			double top = -1e30;
			for(int f = 0; f < spare.size(); ++f)
			{
				const Region& r = regions.at(spare.at(f).deck).at(spare.at(f).index);
				const int d = spare.at(f).deck;
				const QPointF c = r.Centre();
				// Big enough first, then as little left over as can be, then
				// where it belongs.
				double v = r.cells.size() >= n.cells ? 1000 - (r.cells.size() - n.cells) * .5 : r.cells.size() * 2.0;
				switch(n.place)
				{
				case 0: v = (d == topDeck ? 1e6 : 0) + c.x() * 10 + qMin<double>(r.cells.size(), n.cells); break;
				case 1: v += -c.x() * 4 - d * 40; break;
				case 2: v += -d * 30; break;
				case 3: v += d * 30; break;
				default: break;
				}
				if(v > top)
				{
					top = v;
					best = f;
				}
			}
			if(best < 0)
			{
				// The rooms that are nice to have are left out of a craft too
				// small for them; the rest are missing.
				if(n.type == "Sick Bay" || n.type == "Weapon Bay" || n.type == "Transporter Room" || n.type == "Galley")
					log << QString("No room left for a %1 on so small a ship: left out.").arg(n.type.toLower());
				else
					missing << n.type;
				continue;
			}
			const Free fr = spare.takeAt(best);
			Region& r = regions[fr.deck][fr.index];
			if(n.type == "Bridge")
			{
				// Too small: the free spaces beside it on its deck (no hall
				// between) join it, the most forward first, up to its size.
				while(r.cells.size() < n.cells)
				{
					const QSet<QPoint> mine(r.cells.begin(), r.cells.end());
					int pick = -1;
					double front = -1e30;
					for(int f = 0; f < spare.size(); ++f)
					{
						if(spare.at(f).deck != fr.deck)
							continue;
						const Region& o = regions.at(fr.deck).at(spare.at(f).index);
						bool touches = false;
						for(const QPoint& p : o.cells)
						{
							for(const QPoint& st : kSteps)
								touches = touches || mine.contains(p + st);
							if(touches)
								break;
						}
						if(touches && o.Centre().x() > front)
						{
							front = o.Centre().x();
							pick = f;
						}
					}
					if(pick < 0)
						break;
					Region& o = regions[fr.deck][spare.takeAt(pick).index];
					r.cells << o.cells;
					o.cells.clear();
					o.alive = false;
				}
			}
			if(n.type == "Bridge")
				BridgeTrim(fr.deck, r, n.cells);
			else
				Trim(r, n.cells, n.place == 0);
			if(n.type == "Bridge")
				ReachOut(fr.deck, r);
			PaintRegion(fr.deck, r, AddRoom(n.type, ++counts[n.type]));
		}
		// The rest is volume.
		for(const Free& f : spare)
		{
			Region& r = regions[f.deck][f.index];
			r.alive = false;
			r.cells.clear();
		}
		return missing;
	}

	// The halls cut back to what joins the rooms, the lift, the bays and the
	// way in to the ladders or stairs: on each deck the shortest ways from
	// the ladders to each of those. Each straight corridor the style drew
	// keeps its whole width between the furthest cells of those ways in it,
	// so that the halls stay straight (the user found them erratic,
	// 2026-12-01); elsewhere (rings, detours) the ways a cell wider where
	// the hall was wider. The rest becomes volume.
	void PruneHalls()
	{
		for(int d = 0; d < corridor.size(); ++d)
		{
			const QSet<QPoint>& hall = corridor.at(d);
			if(hall.isEmpty() || core.at(d).isEmpty())
				continue;
			QSet<QPoint> ends;
			for(const Region& r : regions.value(d))
				if(r.alive && r.room >= 0)
					ends.insert(r.door + kSteps[r.doorSide]);
			for(int i = 1; i < liftDoor.value(d).size(); i += 2)
				ends.insert(liftDoor.at(d).at(i));
			for(const QPoint& p : hall)
				for(const QPoint& st : kSteps)
					if(bay.at(d).contains(p + st))
						ends.insert(p);
			for(const Canvas::Passage& pa : cv.passages)
				if(pa.deck == d)
				{
					QPoint c = G(pa.from.x(), pa.from.y());
					while(hall.contains(c))
					{
						ends.insert(c);
						c += pa.step;
					}
				}
			// Out from the ladders, each cell's way back.
			QHash<QPoint, QPoint> from;
			QList<QPoint> todo = core.at(d).values();
			std::sort(todo.begin(), todo.end(), [](const QPoint& a, const QPoint& b) {
				return a.y() != b.y() ? a.y() < b.y() : a.x() < b.x();
			});
			for(const QPoint& p : todo)
				from.insert(p, p);
			for(int i = 0; i < todo.size(); ++i)
				for(const QPoint& st : kSteps)
				{
					const QPoint q = todo.at(i) + st;
					if(hall.contains(q) && !from.contains(q))
					{
						from.insert(q, todo.at(i));
						todo << q;
					}
				}
			QSet<QPoint> keep = core.at(d);
			for(QPoint p : ends)
			{
				if(!from.contains(p))
					continue;
				while(!keep.contains(p))
				{
					keep.insert(p);
					p = from.value(p);
				}
			}
			// The straight corridors (two cells or more each way: not the
			// one-cell pieces of a ring), each from end to end of what is
			// kept in it, its whole width.
			QSet<QPoint> inRect, wide = core.at(d);
			for(const QRect& r0 : cv.decks.at(d).corridors)
			{
				if(r0.width() < 2 || r0.height() < 2)
					continue;
				const QRect r = r0.translated(kMargin, kMargin);
				const bool alongX = r.width() >= r.height();
				int a = 1 << 20, b = -(1 << 20);
				for(int y = r.top(); y <= r.bottom(); ++y)
					for(int x = r.left(); x <= r.right(); ++x)
					{
						const QPoint p(x, y);
						inRect.insert(p);
						if(keep.contains(p))
						{
							a = qMin(a, alongX ? x : y);
							b = qMax(b, alongX ? x : y);
						}
					}
				for(int y = r.top(); y <= r.bottom(); ++y)
					for(int x = r.left(); x <= r.right(); ++x)
					{
						const int t = alongX ? x : y;
						if(t >= a && t <= b && hall.contains(QPoint(x, y)))
							wide.insert(QPoint(x, y));
					}
			}
			// Elsewhere a cell wider where the hall was.
			for(const QPoint& p : keep)
			{
				if(inRect.contains(p))
					continue;
				wide.insert(p);
				for(const QPoint& st : kSteps)
					if(hall.contains(p + st) && !inRect.contains(p + st))
						wide.insert(p + st);
			}
			int cut = 0;
			for(const QPoint& p : hall)
				if(!wide.contains(p))
				{
					for(int k = 0; k < 4; ++k)
						plan.SetRoom(TriRef(d, p.x(), p.y(), k), -1);
					++cut;
				}
			corridor[d] = wide;
			if(cut > 0)
				log << QString("Deck %1: the halls cut back by %2 cell(s) to what joins the rooms; the rest is volume.")
						.arg(d + 1).arg(cut);
		}
		// What the rooms and halls take of the hull.
		hullCells = usedCells = 0;
		for(int d = 0; d < cv.decks.size(); ++d)
			for(int cy = 0; cy < plan.Depth(); ++cy)
				for(int cx = 0; cx < plan.Width(); ++cx)
					if(Whole(d, QPoint(cx, cy)) && !solid.at(d).contains(QPoint(cx, cy)))
					{
						++hullCells;
						if(plan.CellRoom(d, cx, cy) >= 0)
							++usedCells;
					}
	}

	QStringList NameShipRooms(const QString& purpose)
	{
		if(volume)
			return NameShipRoomsForVolume(purpose);
		const ShipTemplate* t = FindTemplate(purpose);
		int holds = 0, barracks = 0;
		bool sick = false, transporter = false, galley = false;
		if(t)
			for(const RoomSpec& r : t->rooms)
			{
				if(r.type == "Hold" && r.label.contains("Cargo"))
					holds += qMax(1, r.count);
				else if(r.type == "Barracks")
					barracks += qMax(1, r.count);
				sick = sick || r.type == "Sick Bay";
				transporter = transporter || r.type == "Transporter Room";
				galley = galley || r.type == "Galley";
			}
		const int officers = t ? t->berths.officer : 0;
		struct Free { int deck; int index; };
		QList<Free> spare;
		for(int d = 0; d < regions.size(); ++d)
			for(int i = 0; i < regions.at(d).size(); ++i)
				if(regions.at(d).at(i).alive)
					spare << Free{ d, i };
		QHash<QString, int> counts;
		auto region = [&](int f) -> const Region& { return regions.at(spare.at(f).deck).at(spare.at(f).index); };
		auto take = [&](int f, const QString& type) {
			const Free fr = spare.takeAt(f);
			PaintRegion(fr.deck, regions[fr.deck][fr.index], AddRoom(type, ++counts[type]));
		};
		// The spare room that scores highest.
		auto best = [&](const std::function<double(const Region&, int deck)>& score) {
			int b = -1;
			double top = -1e30;
			for(int f = 0; f < spare.size(); ++f)
			{
				const double v = score(region(f), spare.at(f).deck);
				if(v > top)
				{
					top = v;
					b = f;
				}
			}
			return b;
		};
		QStringList missing;
		int topDeck = -1;
		for(const Free& f : spare)
			topDeck = qMax(topDeck, f.deck);
		// The bridge: the most forward room on the top deck.
		int f = best([&](const Region& r, int d) { return d == topDeck ? r.Centre().x() : -1e9; });
		if(f >= 0)
			take(f, "Bridge");
		else
			missing << "Bridge";
		// One engine room, the most aft on the lowest deck.
		f = best([&](const Region& r, int d) { return d == 0 ? -r.Centre().x() : -1e9 - d; });
		if(f >= 0)
			take(f, "Engine Room");
		// Cargo holds and barracks: the biggest rooms on the lower decks.
		for(int i = 0; i < holds + barracks; ++i)
		{
			f = best([&](const Region& r, int d) { return r.cells.size() - 4.0 * d; });
			if(f < 0)
			{
				missing << (i < holds ? "Cargo Hold" : "Barracks");
				continue;
			}
			take(f, i < holds ? "Hold" : "Barracks");
		}
		// A sick bay and a transporter room of a good size, a galley.
		const double cellArea = plan.cellFeet * plan.cellFeet;
		const double fair = 700 / cellArea;		// About 700 square feet.
		for(const QString& type : { QString("Sick Bay"), QString("Transporter Room"), QString("Galley") })
		{
			if((type == "Sick Bay" && !sick) || (type == "Transporter Room" && !transporter) || (type == "Galley" && !galley))
				continue;
			f = best([&](const Region& r, int) { return -std::fabs(r.cells.size() - fair); });
			if(f < 0)
			{
				missing << type;
				continue;
			}
			take(f, type);
		}
		// Berths: the captain's stateroom, the biggest on the top deck;
		// officers' cabins on the upper decks (two officers each); crew
		// cabins in the rest.
		f = best([&](const Region& r, int d) { return r.cells.size() + 1000.0 * d; });
		if(f >= 0)
			take(f, "Stateroom");
		for(int i = 0; i < (officers + 1) / 2 && !spare.isEmpty(); ++i)
		{
			f = best([&](const Region& r, int d) { return 1000.0 * d - r.cells.size(); });
			take(f, "Officer Cabin");
		}
		while(!spare.isEmpty())
			take(0, "Crew Cabin");
		return missing;
	}

	void Doors()
	{
		for(int d = 0; d < regions.size(); ++d)
			for(const Region& r : regions.at(d))
			{
				if(!r.alive || r.room < 0)
					continue;
				PlanDoor door;
				door.deck = d;
				door.cx = r.door.x();
				door.cy = r.door.y();
				door.side = r.doorSide;
				door.row = doorRow++;
				plan.doors << door;
			}
	}

	// The bays: each a room, a door onto the corridor beside it, a bay door
	// out, and its vehicle spot.
	void Bays()
	{
		QHash<QString, int> counts;
		for(const Canvas::Bay& by : bays)
		{
			const int d = by.deck;
			if(d >= plan.Decks())
				continue;
			QList<QPoint> cells;
			for(int y = by.cells.top(); y <= by.cells.bottom(); ++y)
				for(int x = by.cells.left(); x <= by.cells.right(); ++x)
					if(Whole(d, G(x, y)) && !solid.at(d).contains(G(x, y)))
						cells << G(x, y);
			if(cells.isEmpty())
				continue;
			const int room = AddRoom(by.type, ++counts[by.type]);
			for(const QPoint& p : cells)
				for(int k = 0; k < 4; ++k)
					plan.SetRoom(TriRef(d, p.x(), p.y(), k), room);
			const QPointF mid = QPointF(G(by.cells.left(), by.cells.top())) + QPointF(by.cells.width(), by.cells.height()) / 2.0;
			// The door onto the corridor: nearest the middle of the bay.
			QPoint best(-1, -1);
			int bestSide = 0;
			double bestDist = 1e30;
			for(const QPoint& c : cells)
				for(int s = 0; s < 4; ++s)
				{
					const QPoint n = c + kSteps[s];
					if(!corridor.at(d).contains(n) || core.at(d).contains(n))
						continue;
					const double dist = std::hypot(c.x() + .5 - mid.x(), c.y() + .5 - mid.y());
					if(dist < bestDist - 1e-9)
					{
						bestDist = dist;
						best = c;
						bestSide = s;
					}
				}
			if(best.x() < 0)
			{
				log << QString("Deck %1: %2 has no corridor beside it for a door.").arg(d + 1).arg(plan.rooms.at(room).label);
				++stairFailures;
			}
			else
			{
				PlanDoor door;
				door.deck = d;
				door.cx = best.x();
				door.cy = best.y();
				door.side = bestSide;
				door.row = doorRow++;
				plan.doors << door;
			}
			// The bay door: the cells along the outside wall, but the end ones.
			QList<QPoint> wall;
			for(const QPoint& c : cells)
				if(OuterWall(d, c, by.outSide))
					wall << c;
			const bool alongX = by.outSide == TRI_S || by.outSide == TRI_N;
			std::sort(wall.begin(), wall.end(), [alongX](const QPoint& a, const QPoint& b) {
				return alongX ? a.x() < b.x() : a.y() < b.y();
			});
			if(wall.size() > 4)
			{
				wall.removeFirst();
				wall.removeLast();
			}
			if(wall.isEmpty())
				log << QString("Deck %1: %2 has no outside wall for its bay door.").arg(d + 1).arg(plan.rooms.at(room).label);
			const int row = doorRow++;
			for(const QPoint& c : wall)
			{
				PlanDoor door;
				door.deck = d;
				door.cx = c.x();
				door.cy = c.y();
				door.side = by.outSide;
				door.row = row;
				door.exit = by.exit;
				plan.doors << door;
			}
			// The vehicle spot, on the cell corner nearest the middle,
			// facing out of the bay door.
			PlanParking spot;
			spot.deck = d;
			spot.cx = int(std::round(mid.x()));
			spot.cy = int(std::round(mid.y()));
			spot.space = by.space;
			const bool alongWallX = by.outSide == TRI_S || by.outSide == TRI_N;
			const int out = by.outSide == TRI_E ? 0 : by.outSide == TRI_N ? 1 : by.outSide == TRI_W ? 2 : 3;
			const int facing = by.along ? (alongWallX ? 0 : 1) : out;		// Fore, or to port, along the wall.
			const double wide = alongWallX ? by.cells.width() : by.cells.height();
			// A spot moved a cell or two where it does not lie in the bay
			// (a cell at its edge cut by the hull); false when none fits.
			auto fit = [this](PlanParking& p) {
				const int x = p.cx, y = p.cy;
				for(int r = 0; r <= 2; ++r)
					for(int dy = -r; dy <= r; ++dy)
						for(int dx = -r; dx <= r; ++dx)
						{
							if(qMax(qAbs(dx), qAbs(dy)) != r)
								continue;
							p.cx = x + dx;
							p.cy = y + dy;
							if(plan.ParkingFits(p) && plan.ParkingAt(p.deck, p.cx, p.cy) < 0)
								return true;
						}
				p.cx = x;
				p.cy = y;
				return false;
			};
			if(by.space && by.launcher && wide * plan.cellFeet >= 84)
			{
				// The launcher in one half along the bay door, the vehicle
				// spot in the other, both facing out; the recovery runway
				// from the middle of the door's outside, out the same way.
				const double q = wide / 4;
				PlanParking launcher = spot;
				(alongWallX ? spot.cx : spot.cy) = int(std::round((alongWallX ? mid.x() : mid.y()) - q));
				(alongWallX ? launcher.cx : launcher.cy) = int(std::round((alongWallX ? mid.x() : mid.y()) + q));
				launcher.launcher = true;
				SetParkingFacing(launcher, out);
				if(!fit(launcher))
				{
					log << QString("Deck %1: no room in %2 for its launcher; it has its bay door.").arg(d + 1).arg(plan.rooms.at(room).label);
					SetParkingFacing(spot, facing);
					fit(spot);
					plan.parking << spot;
					continue;
				}
				plan.parking << launcher;
				PlanParking recovery;
				recovery.deck = d;
				recovery.recovery = true;
				recovery.space = true;
				recovery.cx = by.outSide == TRI_E ? G(by.cells.right(), 0).x() + 1 : by.outSide == TRI_W ? G(by.cells.left(), 0).x()
						: int(std::round(mid.x()));
				recovery.cy = by.outSide == TRI_N ? G(0, by.cells.bottom()).y() + 1 : by.outSide == TRI_S ? G(0, by.cells.top()).y()
						: int(std::round(mid.y()));
				SetParkingFacing(recovery, out);
				plan.parking << recovery;
			}
			SetParkingFacing(spot, facing);
			fit(spot);
			plan.parking << spot;
		}
	}

	// Whether a cell of deck 'd' is a stair or ladder cell.
	bool CoreHas(int d, const QPoint& p) const
	{
		for(const Core& c : cv.cores)
			if(d >= c.deckLo && d <= c.deckHi && CoreCells(c).contains(p))
				return true;
		return false;
	}

	// The bays asked for (PlanGenSettings::bays), on top of or instead of
	// the style's: the style's of a kind not wanted go; a ground bay on the
	// lowest deck at the stern or a side, a fighter bay (and its mirror
	// image where that fits) on the lowest deck it fits on, at a side. Each
	// a box of whole cells against a straight outside wall, beside a
	// corridor, clear of the stairs, the way in and the slopes. Called with
	// the corridors and solids drawn, before the bays are taken out of the
	// corridors.
	void AutoBays()
	{
		if(building)
			return;
		const bool fighterLaunch = launchers;
		for(Canvas::Bay& by : bays)
			if(by.space && fighterLaunch)
				by.launcher = true;
		if(wantBays.isEmpty())
			return;
		const bool ground = wantBays == "ground" || wantBays == "both";
		const bool fighters = wantBays == "fighters" || wantBays == "both";
		for(int i = bays.size() - 1; i >= 0; --i)
			if(bays.at(i).space ? !fighters : !ground)
				bays.removeAt(i);
		const int decks = plan.Decks();
		// Cells to keep clear of: the stairs, the way in, the bays there are.
		QVector<QSet<QPoint> > keep(decks);
		for(const Core& c : cv.cores)
			for(int d = c.deckLo; d <= c.deckHi && d < decks; ++d)
				for(const QPoint& p : CoreCells(c))
					for(int dy = -1; dy <= 1; ++dy)
						for(int dx = -1; dx <= 1; ++dx)
							keep[d].insert(p + QPoint(dx, dy));
		for(const Canvas::Passage& pa : cv.passages)
			if(pa.deck < decks)
				for(QPoint c = G(pa.from.x(), pa.from.y()); Whole(pa.deck, c); c += pa.step)
					keep[pa.deck].insert(c);
		auto taken = [&](int d, const QPoint& c) {
			for(const Canvas::Bay& by : bays)
				if(by.deck == d && QRect(G(by.cells.left(), by.cells.top()), G(by.cells.right(), by.cells.bottom())).contains(c))
					return true;
			return false;
		};
		const double cf = plan.cellFeet;
		auto cellsFor = [cf](double feet) { return int(std::ceil(feet / cf)); };
		// The corridor cells joined to the stairs on deck 'd', without 'gone'
		// and with 'extra'.
		// Less 100000 for each group of stairs not joined to the others (the
		// twin hull's two hulls are joined by corridors: a bay must not cut
		// them apart).
		auto joined = [&](int d, const QSet<QPoint>& gone, const QSet<QPoint>& extra) {
			QSet<QPoint> seen;
			int groups = 0;
			for(const Core& c : cv.cores)
				if(d >= c.deckLo && d <= c.deckHi)
					for(const QPoint& seed : CoreCells(c))
					{
						if(seen.contains(seed))
							continue;
						++groups;
						QList<QPoint> todo;
						seen.insert(seed);
						todo << seed;
						while(!todo.isEmpty())
						{
							const QPoint p = todo.takeLast();
							for(int k = 0; k < 4; ++k)
							{
								const QPoint q = p + kSteps[k];
								if(!seen.contains(q) && !gone.contains(q)
										&& (corridor.at(d).contains(q) || extra.contains(q) || CoreHas(d, q)))
								{
									seen.insert(q);
									todo << q;
								}
							}
						}
					}
			int n = 0;
			for(const QPoint& p : seen)
				n += corridor.at(d).contains(p) ? 1 : 0;
			return n - 100000 * groups;
		};
		// A way round a bay that cuts a corridor: two rows along its inner
		// side, two cells past each end. Empty when it does not fit.
		auto detour = [&](int d, int side, const QList<QPoint>& cells, int width, int depth) {
			QSet<QPoint> way;
			if(cells.isEmpty())
				return way;
			const QPoint n = kSteps[side], t = kSteps[(side + 1) % 4], c0 = cells.first();
			const QSet<QPoint> in(cells.begin(), cells.end());
			for(int j = depth; j < depth + 2; ++j)
				for(int i = -2; i < width + 2; ++i)
				{
					const QPoint c = c0 + t * i - n * j;
					if(in.contains(c) || corridor.at(d).contains(c))
						continue;
					if(!Whole(d, c) || solid.at(d).contains(c) || BySlope(d, c) || taken(d, c))
						return QSet<QPoint>();
					way.insert(c);
				}
			return way;
		};
		QVector<QSet<QPoint> > ways(decks);		// The detours taken, added to the corridors with the bays.
		// The box of 'width' cells along the wall on 'side' and 'depth' in
		// from it, from wall cell 'c0' on: its cells, or none when it does
		// not fit; 'hall' the corridor cells it takes.
		auto box = [&](int d, int side, const QPoint& c0, int width, int depth, int& hall) {
			QList<QPoint> cells;
			const QPoint n = kSteps[side], t = kSteps[(side + 1) % 4];
			hall = 0;
			for(int j = 0; j < depth; ++j)
				for(int i = 0; i < width; ++i)
				{
					const QPoint c = c0 + t * i - n * j;
					// The wall row against the outside, or a cell of a slanted
					// side only partly hull (OuterWall); the rest clear of
					// those.
					if(!Whole(d, c) || solid.at(d).contains(c) || keep.at(d).contains(c) || (j > 0 && BySlope(d, c))
							|| taken(d, c) || (j == 0 && !OuterWall(d, c, side)))
						return QList<QPoint>();
					hall += corridor.at(d).contains(c) ? 1 : 0;
					cells << c;
				}
			// A corridor beside it for its door.
			const QSet<QPoint> in = QSet<QPoint>(cells.begin(), cells.end());
			for(const QPoint& c : cells)
				for(int k = 0; k < 4; ++k)
					if(corridor.at(d).contains(c + kSteps[k]) && !in.contains(c + kSteps[k]))
						return cells;
			return QList<QPoint>();
		};
		// The best box on deck 'd': sides in the order given, nearest the
		// middle of the hull along that wall, taking as few corridor cells
		// as it can and only where the rest of the corridors stay joined to
		// the stairs.
		auto best = [&](int d, const QList<int>& sides, int width, int depth, int& side, QSet<QPoint>& way) {
			struct Cand { double score; int side; QList<QPoint> cells; int hall; };
			QList<Cand> cands;
			for(int si = 0; si < sides.size(); ++si)
			{
				const int sd = sides.at(si);
				for(int cy = 0; cy < plan.Depth(); ++cy)
					for(int cx = 0; cx < plan.Width(); ++cx)
					{
						const QPoint c0(cx, cy);
						if(!Whole(d, c0) || !OuterWall(d, c0, sd))
							continue;
						int hall = 0;
						const QList<QPoint> cells = box(d, sd, c0, width, depth, hall);
						if(cells.isEmpty())
							continue;
						QPointF mid;
						for(const QPoint& c : cells)
							mid += QPointF(c);
						mid /= cells.size();
						const bool alongX = sd == TRI_S || sd == TRI_N;
						const double off = alongX ? std::fabs(mid.x() - plan.Width() * .4) : std::fabs(mid.y() - plan.Depth() / 2.0);
						cands << Cand{ si * 1000 + hall * 4 + off, sd, cells, hall };
					}
			}
			std::sort(cands.begin(), cands.end(), [](const Cand& x, const Cand& y) { return x.score < y.score; });
			const int before = joined(d, QSet<QPoint>(), ways.at(d));
			for(int i = 0; i < cands.size() && i < 40; ++i)
			{
				const Cand& cd = cands.at(i);
				way.clear();
				if(cd.hall > 0)
				{
					const QSet<QPoint> gone(cd.cells.begin(), cd.cells.end());
					int lost = 0;
					for(const QPoint& c : cd.cells)
						lost += corridor.at(d).contains(c) ? 1 : 0;
					if(joined(d, gone, ways.at(d)) < before - lost)
					{
						// It cuts corridors off the stairs: a way round it?
						way = detour(d, cd.side, cd.cells, width, depth);
						if(way.isEmpty() || joined(d, gone, ways.at(d) + way) < before - lost)
							continue;
					}
				}
				side = cd.side;
				return cd.cells;
			}
			return QList<QPoint>();
		};
		auto add = [&](int d, int side, const QList<QPoint>& cells, bool space, bool along) {
			int x0 = 1 << 20, y0 = 1 << 20, x1 = -1, y1 = -1;
			for(const QPoint& c : cells)
			{
				x0 = qMin(x0, c.x());
				y0 = qMin(y0, c.y());
				x1 = qMax(x1, c.x());
				y1 = qMax(y1, c.y());
			}
			Canvas::Bay by;
			by.deck = d;
			by.cells = QRect(QPoint(x0 - kMargin, y0 - kMargin), QPoint(x1 - kMargin, y1 - kMargin));
			by.outSide = side;
			by.space = space;
			by.exit = space ? "none" : "ramp";
			by.launcher = space && fighterLaunch && !along;
			by.along = along;
			bays << by;
		};
		bool haveGround = false, haveFighters = false;
		for(const Canvas::Bay& by : bays)
			(by.space ? haveFighters : haveGround) = true;
		if(ground && !haveGround)
		{
			// A ground vehicle spot is 12 by 6 m (an APC, an SUV, a bike).
			// Facing out of the bay door, or else standing along it.
			int side = 0;
			bool along = false;
			QSet<QPoint> way;
			QList<QPoint> cells = best(0, { TRI_W, TRI_S, TRI_N }, cellsFor(26), cellsFor(45), side, way);
			if(cells.isEmpty())
			{
				cells = best(0, { TRI_W, TRI_S, TRI_N }, cellsFor(45), cellsFor(26), side, way);
				along = true;
			}
			if(cells.isEmpty())
			{
				log << "No room on the lowest deck for a ground vehicle bay with a ramp.";
				++baysMissing;
			}
			else
			{
				add(0, side, cells, false, along);
				ways[0] += way;
			}
		}
		if(fighters && !haveFighters)
		{
			// A space vehicle spot (and a launcher) is 17 by 12 m.
			const int width = cellsFor(fighterLaunch ? 88 : 44), depth = cellsFor(62);
			bool placed = false;
			for(int d = 0; d < decks && !placed; ++d)
			{
				if(!cv.decks.at(d).rooms)
					continue;
				// Facing out of the bay door (a launcher must), or else
				// standing along it.
				int side = 0;
				bool along = false;
				QSet<QPoint> way;
				QList<QPoint> cells = best(d, { TRI_S, TRI_N, TRI_W }, width, depth, side, way);
				if(cells.isEmpty())
				{
					cells = best(d, { TRI_S, TRI_N, TRI_W }, cellsFor(62), cellsFor(44), side, way);	// No launcher: it must face out.
					along = true;
				}
				if(cells.isEmpty())
					continue;
				add(d, side, cells, true, along);
				ways[d] += way;
				placed = true;
				// Its mirror image on the other side, where it fits.
				if(side == TRI_S || side == TRI_N)
				{
					const int other = side == TRI_S ? TRI_N : TRI_S;
					QList<QPoint> mirrored;
					bool fits = true;
					for(const QPoint& c : cells)
					{
						const QPoint m(c.x(), plan.Depth() - 1 - c.y());
						fits = fits && Whole(d, m) && !solid.at(d).contains(m) && !keep.at(d).contains(m)
								&& (OuterWall(d, m, other) || !BySlope(d, m)) && !taken(d, m);
						mirrored << m;
					}
					bool wall = false;
					for(const QPoint& m : mirrored)
						wall = wall || OuterWall(d, m, other);
					if(fits && wall)
					{
						// Its corridors stay joined to the stairs, the first
						// bay's cells gone too.
						QSet<QPoint> gone(mirrored.begin(), mirrored.end());
						int lost = 0;
						for(const QPoint& m : mirrored)
							lost += corridor.at(d).contains(m) ? 1 : 0;
						for(const QPoint& c : cells)
						{
							gone.insert(c);
							lost += corridor.at(d).contains(c) ? 1 : 0;
						}
						QSet<QPoint> first(cells.begin(), cells.end());
						int lostFirst = 0;
						for(const QPoint& c : cells)
							lostFirst += corridor.at(d).contains(c) ? 1 : 0;
						const int need = joined(d, first, ways.at(d)) - (lost - lostFirst);
						QSet<QPoint> way2;
						bool ok = joined(d, gone, ways.at(d)) >= need;
						if(!ok)
						{
							// Its own way round, as the first's mirror image.
							for(const QPoint& w : ways.at(d))
								way2.insert(QPoint(w.x(), plan.Depth() - 1 - w.y()));
							way2 -= gone;
							ok = joined(d, gone, ways.at(d) + way2) >= need;
							for(const QPoint& w : way2)
								ok = ok && Whole(d, w) && !solid.at(d).contains(w) && !taken(d, w);
						}
						if(ok)
						{
							add(d, other, mirrored, true, along);
							ways[d] += way2;
						}
					}
				}
			}
			if(!placed)
			{
				log << "No room for a fighter bay on any deck.";
				++baysMissing;
			}
		}
		for(int d = 0; d < decks; ++d)
			corridor[d] += ways.at(d);
	}

	bool Outside(int deck, const QPoint& c, int side) const
	{
		const TriRef across = plan.AcrossCellEdge(deck, c.x(), c.y(), side);
		return !plan.Valid(across) || !plan.Hull(across);
	}

	// Whether a cell has a cell only partly hull (a slope of the outline)
	// round it, the corners too: rooms keep a cell from those, as the hull
	// is cut back there when it is shaped.
	bool BySlope(int deck, const QPoint& c) const
	{
		for(int dy = -1; dy <= 1; ++dy)
			for(int dx = -1; dx <= 1; ++dx)
			{
				const QPoint q = c + QPoint(dx, dy);
				if(q.x() < 0 || q.y() < 0 || q.x() >= plan.Width() || q.y() >= plan.Depth())
					continue;
				int hull = 0;
				for(int k = 0; k < 4; ++k)
					hull += plan.Hull(TriRef(deck, q.x(), q.y(), k)) ? 1 : 0;
				if(hull > 0 && hull < 4)
					return true;
			}
		return false;
	}

	// A wall a window can go in: the outside, or the hull of the outline
	// (a cell only partly hull, cut by a slope), with no room beyond.
	bool OuterWall(int deck, const QPoint& c, int side) const
	{
		const TriRef across = plan.AcrossCellEdge(deck, c.x(), c.y(), side);
		if(!plan.Valid(across) || !plan.Hull(across))
			return true;
		return plan.Room(across) < 0 && !Whole(deck, QPoint(across.cx, across.cy));
	}

	// The way in: a hull door (two wide where it can be) on the corridor of
	// deck 1, on the outside nearest the style's entrance.
	void Entrance()
	{
		if(!cv.hasEntrance || corridor.isEmpty() || corridor.at(0).isEmpty())
		{
			noEntrance = cv.hasEntrance ? 1 : 0;
			return;
		}
		const QPointF want = cv.entrance + QPointF(kMargin, kMargin);
		QPoint best(-1, -1);
		int bestSide = 0;
		double bestDist = 1e30;
		for(const QPoint& c : corridor.at(0))
		{
			if(core.at(0).contains(c))
				continue;
			for(int s = 0; s < 4; ++s)
				if(OuterWall(0, c, s))
				{
					const double dist = std::hypot(c.x() + .5 - want.x(), c.y() + .5 - want.y());
					if(dist < bestDist - 1e-9)
					{
						bestDist = dist;
						best = c;
						bestSide = s;
					}
				}
		}
		if(best.x() < 0)
		{
			noEntrance = 1;
			log << "There is no corridor on deck 1 that reaches the outside: no way in.";
			return;
		}
		const int row = doorRow++;
		PlanDoor door;
		door.deck = 0;
		door.cx = best.x();
		door.cy = best.y();
		door.side = bestSide;
		door.row = row;
		door.exit = cv.entranceExit;
		plan.doors << door;
		// Its neighbour along the wall, if that is corridor with outside too.
		const QPoint along = (bestSide == TRI_S || bestSide == TRI_N) ? QPoint(1, 0) : QPoint(0, 1);
		for(const QPoint& n : { best + along, best - along })
			if(corridor.at(0).contains(n) && !core.at(0).contains(n) && OuterWall(0, n, bestSide))
			{
				door.cx = n.x();
				door.cy = n.y();
				plan.doors << door;
				break;
			}
	}

	// Windows on the outside walls. Each room's windows are a group (one
	// shared row in a ribbon, or one each); the groups are kept to a budget,
	// spread evenly, as every window costs faces (the cut, the frame, the
	// lining of what is seen through it): the game takes a building of 60 MB
	// at most (7 MB compressed), and the engine's cut grows slow with very many windows. A
	// bridge keeps its windows.
	void Windows()
	{
		struct Group { QList<PlanDoor> cells; int cost = 0; bool must = false; };
		QList<Group> groups;
		for(int d = 0; d < regions.size(); ++d)
			for(const Region& r : regions.at(d))
			{
				if(!r.alive || r.room < 0)
					continue;
				const QString type = plan.rooms.at(r.room).type;
				QString mode = cv.windows;
				if(!building)
					mode = type == "Bridge" ? "all" : (type == "Crew Quarters" || type == "Galley") ? "alternate" : "none";
				if(building && (type == "Utility" || type == "Store" || type == "Cargo Hold"))
					mode = "none";
				if(mode == "none")
					continue;
				Group ribbon;
				ribbon.must = type == "Bridge";
				QSet<int> sides;
				for(const QPoint& p : r.cells)
					for(int s = 0; s < 4; ++s)
					{
						if(!OuterWall(d, p, s))
							continue;
						if(mode == "alternate" && (p.x() + p.y()) % 2)
							continue;
						if(p == r.door && s == r.doorSide)
							continue;
						PlanDoor w;
						w.deck = d;
						w.cx = p.x();
						w.cy = p.y();
						w.side = s;
						if(mode == "all")
						{
							ribbon.cells << w;
							sides.insert(s);
						}
						else
						{
							Group one;
							one.cells << w;
							one.cost = 1;
							one.must = ribbon.must;
							groups << one;
						}
					}
				if(!ribbon.cells.isEmpty())
				{
					ribbon.cost = sides.size();
					groups << ribbon;
				}
			}
		const int budget = 120;
		int total = 0, must = 0;
		for(const Group& g : groups)
			(g.must ? must : total) += g.cost;
		// Over the budget: a ribbon becomes the one window in its middle
		// first, so that every room keeps some daylight.
		if(total + must > budget)
		{
			total = 0;
			for(Group& g : groups)
			{
				if(!g.must && g.cells.size() > 1)
				{
					const PlanDoor middle = g.cells.at(g.cells.size() / 2);
					g.cells.clear();
					g.cells << middle;
					g.cost = 1;
				}
				if(!g.must)
					total += g.cost;
			}
		}
		const double share = total > 0 ? qBound(0.0, double(budget - must) / total, 1.0) : 1;
		double owed = 0;
		int kept = 0, all = 0;
		for(const Group& g : groups)
		{
			all += g.cost;
			bool keep = g.must;
			if(!keep)
			{
				owed += share * g.cost;
				if(owed >= g.cost - 1e-9)
				{
					owed -= g.cost;
					keep = true;
				}
			}
			if(!keep)
				continue;
			kept += g.cost;
			const int row = windowRow++;
			for(PlanDoor w : g.cells)
			{
				w.row = row;
				plan.windows << w;
			}
		}
		if(kept < all)
			log << QString("Windows: %1 of %2 window runs kept, spread evenly (every window costs faces, and the "
					"game takes a blueprint of a limited size).").arg(kept).arg(all);
	}

	void JoinDecks()
	{
		for(const Core& c : cv.cores)
			for(int d = c.deckLo; d < c.deckHi && d + 1 < cv.decks.size(); ++d)
			{
				const int i = d - c.deckLo;
				if(c.stairs)
				{
					// Up in lane A, back in lane B, by turns.
					PlanStair st;
					st.deck = d;
					const bool up = i % 2 == 0;
					const int lane = up ? c.away : 0;
					const int first = up ? 1 : stairCells;
					const QPoint start = c.alongX ? G(c.x + first, c.y + lane) : G(c.x + lane, c.y + first);
					st.cx = start.x();
					st.cy = start.y();
					st.side = c.alongX ? (up ? TRI_E : TRI_W) : (up ? TRI_N : TRI_S);
					QString why;
					if(plan.StairFits(st, &why))
						plan.stairs << st;
					else
					{
						++stairFailures;
						log << QString("Stairs from deck %1 do not fit: %2").arg(d + 1).arg(why);
					}
				}
				else
				{
					const QPoint cell = c.alongX ? G(c.x + i % 2, c.y) : G(c.x, c.y + i % 2);
					if(plan.CellRoom(d, cell.x(), cell.y()) >= 0 && plan.CellRoom(d + 1, cell.x(), cell.y()) >= 0)
					{
						PlanLadder l;
						l.deck = d;
						l.cx = cell.x();
						l.cy = cell.y();
						plan.ladders << l;
					}
					else
					{
						++stairFailures;
						log << QString("No ladder from deck %1: the cell is not a room on both decks.").arg(d + 1);
					}
				}
			}
	}

	// Paint: the look's base everywhere, its bands on deck 1 and the tiers'
	// tops, its window paint on the floors between, its accent on the
	// corners (buildings) or the pods and the bridge block (ships).
	void Paint(const QString& look)
	{
		QString layOn;
		QList<QJsonObject> paints = look.isEmpty() ? QList<QJsonObject>() : StyleGuidePalette(look, &layOn);
		// The look's paints carry no role of their own: what each goes on
		// (its bands, its accent) comes from the style guide. Without it no
		// look's bands or accent were ever painted (the user missed the
		// Martian red, 2026-12-02).
		// Ships only for now: buildings were tried in the game with every
		// paint of their look on its base, as before.
		const QStringList lookRoles = look.isEmpty() || building ? QStringList() : StyleGuidePaintRoles(look);
		for(int i = 0; i < paints.size() && i < lookRoles.size(); ++i)
			if(!paints.at(i).contains("role") && !lookRoles.at(i).isEmpty())
				paints[i]["role"] = lookRoles.at(i);
		QHash<QString, int> role;
		// A building with a look is painted by the shared painter (stylepaint.h),
		// which reads the plan: the same rules as the designer's "Apply a style".
		const bool shared = building && !look.isEmpty() && !paints.isEmpty();
		if(shared)
		{
			const int start = plan.palette.size();
			const StylePaintResult sp = PaintPlanWithStyle(plan, look, STYLEPAINT_ALL, [&](int d, int cx, int cy) {
				return solid.value(d).contains(QPoint(cx, cy));
			});
			if(!sp.ok)
				log << "Paint: " + sp.error;
			const QStringList names = StyleGuidePaintRoles(look);
			for(int i = 0; sp.ok && i < names.size(); ++i)
			{
				const QString& r = names.at(i);
				if(r.isEmpty())
					continue;
				role.insert(role.contains(r) ? r + "2" : r, i == 0 ? 0 : start + i - 1);
			}
			paints.clear();
		}
		else if(paints.isEmpty())
		{
			QJsonObject hull, stripe, empire;
			hull["role"] = "base"; hull["name"] = "Hull"; hull["colour"] = "#969ba5";
			stripe["role"] = "bands"; stripe["name"] = "Stripe"; stripe["colour"] = "#aa2828";
			empire["role"] = "accent"; empire["name"] = "Empire colour"; empire["empire"] = "primary";
			paints << hull << stripe << empire;
		}
		for(int i = 0; i < paints.size(); ++i)
		{
			QJsonObject args = paints.at(i);
			const QString r = args.take("role").toString();
			if(i == 0)
				args["index"] = 0;
			const PlanToolResult res = RunPlanTool(plan, "set_paint", args);
			if(!res.ok)
			{
				log << "Paint: " + res.text;
				continue;
			}
			const QString key = r.isEmpty() ? QString::number(i) : role.contains(r) ? r + "2" : r;
			role.insert(key, i == 0 ? 0 : plan.palette.size() - 1);
		}
		const int bands = role.value("bands", -1), accent = role.value("accent", -1);
		const int windows = role.contains("windows") ? role.value("windows") : -1;
		const int decks = cv.decks.size();
		// The building's own paint goes on its rooms' decks, not on the
		// solid structures (chimneys, masts, a dam): those keep the base
		// coat and the style's own paints.
		auto paintDeck = [&](int d, int index) {
			for(int cy = 0; cy < plan.Depth(); ++cy)
				for(int cx = 0; cx < plan.Width(); ++cx)
				{
					if(solid.value(d).contains(QPoint(cx, cy)))
						continue;
					for(int k = 0; k < 4; ++k)
						if(plan.Hull(TriRef(d, cx, cy, k)))
							plan.SetPaint(TriRef(d, cx, cy, k), index);
				}
		};
		auto roomed = [&](int d) {
			return cv.decks.at(d).rooms && d < corridor.size() && !corridor.at(d).isEmpty();
		};
		if(building && !shared)
		{
			for(int d = 0; d < decks; ++d)
			{
				if(!roomed(d))
					continue;
				if(bands >= 0 && cv.bandDecks.contains(d))
					paintDeck(d, bands);
				else if(windows >= 0)
					paintDeck(d, windows);
			}
			// The accent on the corner cells of every deck.
			if(accent >= 0)
				for(int d = 0; d < decks; ++d)
					for(int cy = 0; cy < plan.Depth(); ++cy)
						for(int cx = 0; cx < plan.Width(); ++cx)
						{
							const QPoint p(cx, cy);
							if(!Whole(d, p) || !roomed(d) || solid.value(d).contains(p))
								continue;
							int out = 0;
							for(int s = 0; s < 4; ++s)
								out += Outside(d, p, s) ? 1 : 0;
							if(out >= 2)
								for(int k = 0; k < 4; ++k)
									plan.SetPaint(TriRef(d, cx, cy, k), accent);
						}
		}
		else if(!building)
		{
			// A stripe round the hull two thirds of the way forward.
			if(bands >= 0)
			{
				const int x0 = kMargin + int(cv.W * .64);
				for(int d = 0; d < decks; ++d)
					for(int cx = x0; cx < x0 + 2 && cx < plan.Width(); ++cx)
						for(int cy = 0; cy < plan.Depth(); ++cy)
							for(int k = 0; k < 4; ++k)
								if(plan.Hull(TriRef(d, cx, cy, k)))
									plan.SetPaint(TriRef(d, cx, cy, k), bands);
			}
		}
		if(accent >= 0)
		{
			const QPointF origin = plan.Corner(0, 0);
			for(const QPair<int, QPolygonF>& a : cv.accent)
			{
				const QPolygonF poly = a.second.translated(kMargin, kMargin);
				for(int cy = 0; cy < plan.Depth(); ++cy)
					for(int cx = 0; cx < plan.Width(); ++cx)
						for(int k = 0; k < 4; ++k)
						{
							const TriRef t(a.first, cx, cy, k);
							if(!plan.Hull(t))
								continue;
							if(Inside(poly, (plan.TriCentre(t) - origin) / plan.cellFeet))
								plan.SetPaint(t, accent);
						}
			}
		}
		// The look's neon: round the edge of each top floor (where no floor
		// with rooms is above), and up the corner nearest the front right.
		const int neon = role.value("neon", -1), neon2 = role.contains("neon2") ? role.value("neon2") : neon;
		if(building && !shared && cv.neonEdge && neon >= 0)
		{
			QPoint corner(-1, -1);
			double best = 1e30;
			for(int d = 0; d < decks; ++d)
			{
				if(!roomed(d))
					continue;
				for(int cy = 0; cy < plan.Depth(); ++cy)
					for(int cx = 0; cx < plan.Width(); ++cx)
					{
						const QPoint p(cx, cy);
						if(!Whole(d, p) || solid.value(d).contains(p))
							continue;
						int out = 0;
						for(int s = 0; s < 4; ++s)
							out += Outside(d, p, s) ? 1 : 0;
						if(out == 0)
							continue;
						const bool topFloor = d + 1 >= decks || !roomed(d + 1) || !Whole(d + 1, p);
						if(topFloor)
							for(int k = 0; k < 4; ++k)
								plan.SetPaint(TriRef(d, cx, cy, k), neon);
						const double dist = std::hypot(cx - (kMargin + cv.W), cy - kMargin);
						if(d == 0 && out >= 2 && dist < best)
						{
							best = dist;
							corner = p;
						}
					}
			}
			for(int d = 0; corner.x() >= 0 && d < decks && roomed(d) && Whole(d, corner); ++d)
				for(int k = 0; k < 4; ++k)
					plan.SetPaint(TriRef(d, corner.x(), corner.y(), k), neon2);
		}
		// The style's own paints.
		const QPointF origin = plan.Corner(0, 0);
		for(const Canvas::Extra& e : cv.extras)
		{
			int index = -1;
			if(e.paint.contains("role"))
			{
				const QString r = e.paint.value("role").toString();
				index = role.contains(r) ? role.value(r) : r == "neon2" ? neon : r == "roof" ? role.value("bands", 0) : -1;
				if(index < 0)
					index = 0;
			}
			else
			{
				const PlanToolResult res = RunPlanTool(plan, "set_paint", e.paint);
				if(!res.ok)
				{
					log << "Paint: " + res.text;
					continue;
				}
				index = plan.palette.size() - 1;
			}
			for(const QPair<int, QPolygonF>& a : e.areas)
			{
				if(a.first >= decks)
					continue;
				const QPolygonF poly = a.second.translated(kMargin, kMargin);
				for(int cy = 0; cy < plan.Depth(); ++cy)
					for(int cx = 0; cx < plan.Width(); ++cx)
						for(int k = 0; k < 4; ++k)
						{
							const TriRef t(a.first, cx, cy, k);
							if(plan.Hull(t) && Inside(poly, (plan.TriCentre(t) - origin) / plan.cellFeet))
								plan.SetPaint(t, index);
						}
			}
		}
	}
};

//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
// One try, and the score.

struct Try
{
	quint32		seed = 0;
	TriPlan		plan;
	double		score = 0;		// The plan's own.
	QString		summary;
	QStringList	log;
	bool		built = false;
	double		buildScore = 0;
	QStringList	warnings;
	int			errors = 0;
	QSharedPointer<AuDesign>	design;		// The blueprint built, when kept.
};

// A power plant's generator and battery for its kind: the game wants the
// battery to hold what the generators make (aubdreport.cpp: per generator
// 400 coal, 600 gas, 800 water, 1000 nuclear, up to 1200 sun or wind, plus a
// tenth and 100). The template's 2400 generator and 4000 battery are a coal
// plant's, which the game took; the rest follow from them with a margin.
// The first generator takes 2265 m3 (aubddesign.cpp), so all get 2400; sun
// and wind need the most battery (about 11,600 m3), which their styles make
// room for with a battery hall or storage tanks.
void SizePowerPlant(BuildingBrief& b)
{
	static const struct { const char* industry; double need; int generator; } kinds[] = {
		{ "coal power plant", 540, 2400 }, { "gasoline power plant", 540, 2400 },
		{ "natural gas power plant", 760, 2400 }, { "hydrogen power plant", 760, 2400 },
		{ "hydroelectric plant", 980, 2400 }, { "nuclear power plant", 1200, 2400 },
		{ "solar power plant", 1420, 2400 }, { "wind power plant", 1420, 2400 },
	};
	for(const auto& k : kinds)
		if(b.industry == k.industry)
		{
			b.volumes.powerPlant = k.generator;
			const double margin = k.need > 540 ? 1.1 : 1;
			b.volumes.capacitor = quint32(std::ceil(4000 * k.need / 540 * k.generator / 2400 * margin));
		}
}

Try MakeTry(const PlanGenSettings& s, const StyleDef& style, const QString& purpose, quint32 seed)
{
	Try t;
	t.seed = seed;
	Rng rng(seed);
	const bool building = s.kind == "building";
	TriPlan& plan = t.plan;
	if(building)
		plan.MakeBuilding(purpose, true);
	else
	{
		plan.templateKey = purpose;
		plan.hullStyle = "angular";
		plan.slopedDecks = style.info.key != "freighter";
		plan.autoBerths = true;
		plan.autoStations = true;
		if(!s.transporter)
			plan.leaveOut << "transporter";
		if(!s.sickBay)
			plan.leaveOut << "medic";
		if(!s.weapons)
			plan.leaveOut << "firecontrol";
		if(!s.shields)
			plan.leaveOut << "shield";
	}
	plan.name = QString("%1 %2").arg(style.info.label).arg(seed);
	plan.directionSigns = plan.deckPlans = s.signs;
	plan.volumeGrid = true;			// Ships only; a building ignores it.
	StyleInput in;
	in.s = &s;
	in.rng = &rng;
	// A ship asked for at 1.6 km or more (the user, 2026-12-14): the cells
	// (and the decks, for many of them) grow so that it fits the grid, instead
	// of the grid cutting it off. A size that fits keeps the cells as they were.
	QString grewNote;
	{
		const double longest = qMax(s.lengthFeet, s.widthFeet);
		const double cell = longest > 0 ? TriPlan::CellFeetToFit(longest, plan.cellFeet, 2 * kMargin) : plan.cellFeet;
		const double deck = s.decks > 0 ? TriPlan::DeckFeetToFit(s.decks * plan.deckFeet, plan.deckFeet) : plan.deckFeet;
		if(cell > plan.cellFeet || deck > plan.deckFeet)
		{
			grewNote = "A very long ship, so that it fits the grid:";
			if(cell > plan.cellFeet)
				grewNote += QString(" cells %1 ft (from %2)").arg(cell).arg(plan.cellFeet);
			if(deck > plan.deckFeet)
				grewNote += QString(" decks %1 ft (from %2)").arg(deck).arg(plan.deckFeet);
			grewNote += ".";
			plan.cellFeet = cell;
			plan.deckFeet = deck;
		}
	}
	in.cellFeet = plan.cellFeet;
	in.stairCells = plan.StairCells(QString(), QString());
	// Ships vary more from seed to seed: a length and a width left to the
	// style are stretched or narrowed a little (a fifth either way), so that
	// the tries differ in proportion as well as in their details.
	PlanGenSettings varied = s;
	if(!building)
	{
		static const QStringList widen = { "cruiser", "wedge", "freighter", "lance", "twin", "hauler", "dropship",
				"spaceplane" };
		const bool stretch = widen.contains(style.info.key) || style.info.key == "carrier" || style.info.key == "saucer";
		if((stretch && s.lengthFeet <= 0) || (widen.contains(style.info.key) && s.widthFeet <= 0))
		{
			Canvas probe;
			Rng probeRng(seed);
			StyleInput pin = in;
			pin.rng = &probeRng;
			style.fill(probe, pin);
			Rng vary(seed * 7919u + 13);
			const double kl = vary.Range(.82, 1.2), kw = vary.Range(.84, 1.18);
			if(stretch && s.lengthFeet <= 0)
				varied.lengthFeet = probe.W * plan.cellFeet * kl;
			if(widen.contains(style.info.key) && s.widthFeet <= 0)
				varied.widthFeet = probe.D * plan.cellFeet * kw;
		}
		in.s = &varied;
	}
	Canvas cv;
	QStringList dressLog;
	if(!grewNote.isEmpty())
		dressLog << grewNote;
	// A size asked for: the style at its own size, scaled to it (its parts
	// grow with it), unless that is turned off (the parts keep their size,
	// the hull is stretched round them). The rockets and the Expanse towers
	// scale with their width already.
	const bool ownScale = style.info.key == "tailsitter" || style.info.key == "expanse";
	if(s.scaleParts && !ownScale && (s.lengthFeet > 0 || s.widthFeet > 0))
	{
		PlanGenSettings natural = *in.s;
		natural.lengthFeet = natural.widthFeet = 0;
		natural.decks = 0;
		StyleInput nin = in;
		nin.s = &natural;
		style.fill(cv, nin);
		const double wantW = s.lengthFeet > 0 ? s.lengthFeet / plan.cellFeet : 0;
		const double wantD = s.widthFeet > 0 ? s.widthFeet / plan.cellFeet : 0;
		double kx = wantW > 0 ? wantW / qMax(1, cv.W) : 0, ky = wantD > 0 ? wantD / qMax(1, cv.D) : 0;
		if(kx <= 0)
			kx = ky;
		if(ky <= 0)
			ky = kx;
		const int deckCount = s.decks > 0 ? s.decks : qMax(1, int(std::round(cv.decks.size() * std::sqrt(kx * ky))));
		if(std::fabs(kx - 1) > .02 || std::fabs(ky - 1) > .02 || deckCount != cv.decks.size())
		{
			ScaleCanvas(cv, kx, ky, deckCount);
			dressLog << QString("The style scaled to the size asked for: %1 times along, %2 across, %3 decks.")
					.arg(kx, 0, 'f', 2).arg(ky, 0, 'f', 2).arg(deckCount);
		}
	}
	else
		style.fill(cv, in);
	const QString look = s.look.isEmpty() ? style.info.look : s.look;
	if(building)
		if(const LookShape* shape = FindLookShape(look))
		{
			// Its own numbers, so that the layout of a seed stays the same.
			// A style with tiers of its own keeps them and its corners.
			LookShape ls = *shape;
			if(style.info.key == "stepped")
			{
				ls.setback = ls.terrace = 0;
				ls.chamfer = -1;
			}
			Rng dress(seed * 2654435761u + 977);
			DressForLook(cv, ls, dress, in.stairCells, dressLog);
		}
	if(!building)
	{
		plan.bridgeStyle = ShipConsoles(s, style);
		// A holographic bridge gets holographic displays too (#28).
		if(plan.bridgeStyle == "holographic" || plan.consoleHolo)
			plan.holoDisplays = "few";
		// Rooms only where the ship needs them (NameShipRooms), each cut to
		// its size; the rest of the hull is volume for the systems.
		cv.smallest = qMax(6, cv.smallest);
	}
	if(building && !cv.industry.isEmpty())
		plan.building.industry = cv.industry;
	if(building)
		SizePowerPlant(plan.building);
	const int decks = qMax(1, cv.decks.size());
	// Every room costs about 33 KB of the blueprint (the room and its void),
	// and the game takes a building of 60 MB at most (7 MB compressed): with too many rooms
	// the plan is laid out again with bigger ones (doors further apart).
	const int roomBudget = 160;
	const TriPlan base = plan;
	const Rng start = rng;
	int floorCells = 0, roomCells = 0, stairFailures = 0, noEntrance = 0, rooms = 0, hullCells = 0, usedCells = 0, hallCells = 0;
	int baysMissing = 0;
	QStringList missing;
	int attempt = 0;
	for(;; ++attempt)
	{
		plan = base;
		rng = start;
		QStringList log;
		Canvas c = cv;
		const double grow = 1 + .6 * attempt;
		c.doorEvery[0] = int(std::round(cv.doorEvery[0] * grow));
		c.doorEvery[1] = int(std::round(cv.doorEvery[1] * grow));
		c.smallest = int(std::round(cv.smallest * grow * grow));
		plan.Resize(c.W + 2 * kMargin, c.D + 2 * kMargin);
		while(plan.Decks() < decks)
			plan.AddDeck();
		while(plan.Decks() > decks)
			plan.RemoveDeck(plan.Decks() - 1);

		Builder b(plan, c, rng, building, log);
		b.stairCells = in.stairCells;
		b.wantBays = s.bays;
		b.launchers = s.launchers;
		b.transporter = s.transporter ? 1 : 0;
		b.sickBay = s.sickBay ? 1 : 0;
		b.weaponBay = s.weapons ? 1 : 0;
		b.volume = !building;
		b.Hull();
		b.CentreShaft(c);
		b.Corridors();
		if(!building)
			b.Lifts();
		b.Rooms();
		missing.clear();
		if(building)
			b.NameBuildingRooms(purpose);
		else
		{
			missing = b.NameShipRooms(purpose);
			b.PruneHalls();
		}
		b.Doors();
		b.Bays();
		b.Entrance();
		b.Windows();
		b.JoinDecks();
		b.Paint(look);
		plan.Tidy();
		floorCells = b.floorCells;
		roomCells = b.roomCells;
		stairFailures = b.stairFailures;
		noEntrance = b.noEntrance;
		baysMissing = b.baysMissing;
		hullCells = b.hullCells;
		usedCells = b.usedCells;
		hallCells = 0;
		for(const QSet<QPoint>& h : b.corridor)
			hallCells += h.size();
		rooms = 0;
		for(const QList<Region>& regs : b.regions)
			for(const Region& r : regs)
				if(r.alive && r.room >= 0)
					++rooms;
		if(plan.rooms.size() <= roomBudget || attempt == 3)
		{
			t.log = dressLog + log;
			break;
		}
	}
	if(attempt > 0)
		t.log << QString("Rooms made bigger (doors %1 times as far apart) so that the blueprint stays within the "
				"game's size limit: %2 rooms.").arg(1 + .6 * attempt, 0, 'f', 1).arg(plan.rooms.size());
	if(plan.rooms.size() > roomBudget)
		t.log << QString("%1 rooms: the blueprint may be bigger than the game takes (60 MB for a building, 7 MB compressed); a smaller "
				"or lower design is safer.").arg(plan.rooms.size());
	if(!missing.isEmpty())
		t.log << "Not placed (no room left for them): " + missing.join(", ") + ".";

	// The plan's own score: floor not in rooms, rooms the template wanted,
	// decks not joined, no way in, more rooms than the game's size limit
	// comfortably takes.
	const double cover = floorCells > 0 ? double(roomCells) / floorCells : 0;
	if(building)
	{
		t.score = 100 * (1 - cover) + 60 * missing.size() + 300 * stairFailures + 500 * noEntrance + (rooms == 0 ? 1000 : 0)
				+ 5 * qMax(0, plan.rooms.size() - roomBudget);
		t.summary = QString("%1 decks, %2 rooms, %3 % of the floor in rooms").arg(decks).arg(rooms).arg(qRound(cover * 100));
	}
	else
	{
		// Ships: every room the crew needs, short halls, the most volume.
		const double used = hullCells > 0 ? double(usedCells) / hullCells : 1;
		t.score = 60 * missing.size() + 300 * stairFailures + 500 * noEntrance + (rooms == 0 ? 1000 : 0) + 40 * used
				+ 150 * baysMissing
				+ .02 * hallCells;
		t.summary = QString("%1 decks, %2 rooms, %3 % of the hull in rooms and halls, %4 % volume").arg(decks).arg(rooms)
				.arg(qRound(used * 100)).arg(100 - qRound(used * 100));
	}
	return t;
}

void BuildTry(Try& t, bool keep)
{
	PlanBuildReport report;
	AuDesign* design = BuildPlanDesign(t.plan, PlanBuildOptions(), report);
	if(keep && design)
		t.design = QSharedPointer<AuDesign>(design);
	else
		delete design;
	t.built = true;
	t.errors = report.errors.size() + (design ? 0 : 1);
	t.warnings = report.warnings + report.engineWarnings;
	for(const QString& e : report.errors)
		t.warnings.prepend("Error: " + e);
	// Errors stop the game taking it; warnings (cut-off rooms, short
	// berths, stick-outs) count less.
	t.buildScore = t.score + 1000 * t.errors + 15 * (report.warnings.size() + report.engineWarnings.size());
}

}	// namespace

QList<PlanGenStyle> PlanGenStyles(const QString& kind)
{
	QList<PlanGenStyle> out;
	for(const StyleDef& d : Styles())
		if(kind.isEmpty() || d.info.kind == kind)
			out << d.info;
	return out;
}

bool PlanGenStyleSize(const QString& kind, const QString& style, quint32 seed, double& lengthFeet, double& widthFeet, int& decks)
{
	for(const StyleDef& d : Styles())
		if(d.info.kind == kind && d.info.key == style)
		{
			TriPlan plan;
			PlanGenSettings natural;
			natural.kind = kind;
			natural.style = style;
			natural.seed = seed;
			Rng rng(seed);
			StyleInput in;
			in.s = &natural;
			in.rng = &rng;
			in.cellFeet = plan.cellFeet;
			in.stairCells = plan.StairCells(QString(), QString());
			Canvas cv;
			d.fill(cv, in);
			lengthFeet = cv.W * plan.cellFeet;
			widthFeet = cv.D * plan.cellFeet;
			decks = qMax(1, cv.decks.size());
			return true;
		}
	return false;
}

PlanGenResult GeneratePlan(const PlanGenSettings& s, const std::function<bool(int, int, const QString&)>& progress)
{
	PlanGenResult result;
	if(s.kind != "building" && s.kind != "ship")
	{
		result.error = "The kind is building or ship.";
		return result;
	}
	const StyleDef* style = FindStyle(s.kind, s.style);
	if(!style)
	{
		QStringList keys;
		for(const PlanGenStyle& st : PlanGenStyles(s.kind))
			keys << st.key;
		result.error = QString("There is no %1 style \"%2\"; the styles are %3.").arg(s.kind, s.style, keys.join(", "));
		return result;
	}
	const QString purpose = s.purpose.isEmpty() ? style->info.purpose : s.purpose;
	if(s.kind == "building" ? !FindBuildingTemplate(purpose) : !FindTemplate(purpose))
	{
		result.error = QString("There is no %1 template \"%2\".").arg(s.kind, purpose);
		return result;
	}
	if(!s.look.isEmpty() && StyleGuidePalette(s.look).isEmpty())
	{
		result.error = QString("There is no look \"%1\"; the looks are %2.").arg(s.look, StyleGuideStyles().join(", "));
		return result;
	}
	if(!s.console.isEmpty())
	{
		QStringList keys;
		for(const QPair<QString, QString>& b : BridgeStyles())
			keys << b.first;
		if(!keys.contains(s.console))
		{
			result.error = QString("There are no consoles \"%1\"; they are %2.").arg(s.console, keys.join(", "));
			return result;
		}
	}
	const int tries = qBound(1, s.tries, 50);
	const int builds = qBound(0, s.builds, tries);
	const int steps = tries + builds;
	int step = 0;
	QList<Try> all;
	for(int i = 0; i < tries; ++i)
	{
		const quint32 seed = s.seed + quint32(i);
		if(progress && !progress(step, steps, QString("Laying out seed %1").arg(seed)))
			break;
		all << MakeTry(s, *style, purpose, seed);
		++step;
	}
	if(all.isEmpty())
	{
		result.error = "Stopped before the first try.";
		return result;
	}
	std::stable_sort(all.begin(), all.end(), [](const Try& a, const Try& b) { return a.score < b.score; });
	for(int i = 0; i < builds && i < all.size(); ++i)
	{
		if(progress && !progress(step, steps, QString("Building and checking seed %1").arg(all.at(i).seed)))
			break;
		BuildTry(all[i], s.keepDesigns);
		++step;
	}
	int best = 0;
	for(int i = 1; i < all.size(); ++i)
	{
		const double a = all.at(i).built ? all.at(i).buildScore : all.at(i).score + 1e6;
		const double b = all.at(best).built ? all.at(best).buildScore : all.at(best).score + 1e6;
		if(a < b)
			best = i;
	}
	const Try& chosen = all.at(best);
	result.ok = true;
	result.plan = chosen.plan;
	result.seed = chosen.seed;
	result.score = chosen.built ? chosen.buildScore : chosen.score;
	result.notes << QString("%1, %2 (%3), seed %4: %5.").arg(style->info.label, s.kind == "building" ? "building" : "ship",
			purpose).arg(chosen.seed).arg(chosen.summary);
	if(s.kind == "ship")
		result.notes << "  Consoles: " + chosen.plan.bridgeStyle + ".";
	for(const Try& t : all)
	{
		QString line = QString("  seed %1: %2, score %3").arg(t.seed).arg(t.summary).arg(t.score, 0, 'f', 1);
		if(t.built)
			line += QString("; built: %1 error(s), %2 warning(s), score %3").arg(t.errors).arg(t.warnings.size() - t.errors)
					.arg(t.buildScore, 0, 'f', 1);
		if(&t == &chosen)
			line += "  <- chosen";
		result.notes << line;
	}
	for(const QString& l : chosen.log)
		result.notes << "  " + l;
	result.warnings = chosen.warnings;
	// The plans built, the chosen one first, then by their score.
	QList<const Try*> built;
	for(const Try& t : all)
		if(t.built)
			built << &t;
	std::stable_sort(built.begin(), built.end(), [&chosen](const Try* a, const Try* b) {
		if((a == &chosen) != (b == &chosen))
			return a == &chosen;
		return a->buildScore < b->buildScore;
	});
	for(const Try* t : built)
	{
		PlanGenResult::Option o;
		o.plan = t->plan;
		o.seed = t->seed;
		o.score = t->buildScore;
		o.errors = t->errors;
		o.summary = t->summary;
		o.warnings = t->warnings;
		o.design = t->design;
		result.options << o;
	}
	if(progress)
		progress(steps, steps, "Done");
	return result;
}
