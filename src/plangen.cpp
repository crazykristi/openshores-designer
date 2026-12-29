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
#include "bridgeshape.h"

#include <algorithm>

#include <QHash>
#include <QJsonObject>
#include <QMap>
#include <QPolygonF>
#include <QRect>
#include <QSet>
#include <cmath>

#include "building.h"
#include "generate.h"
#include "names.h"
#include "pieces.h"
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
// Ladders: two cells beside the corridor, the ladder and its landing.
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
	int					windowBudget = 120;	// Builder::Windows.
	bool				lift = false;		// Buildings: a turbolift beside each core.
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
		int		high = 1;			// Decks high: a hangar for whole ships.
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
	// What the design is fitted with (pieceparts.h): a piece in footprint
	// cells, and its paints: "hull", "trim", "accent", "glow", "lights", a
	// role of the look, or a colour ("#rrggbb"; "#rrggbb*" lit by itself).
	struct Fit
	{
		PlanPiece	piece;
		QString		paint = "hull", trim = "trim", tint;
		bool		keep = false;		// Put in even where a window or a door is near.
	};
	QList<Fit>			fits;
	Fit& Put(const char* kind, const char* shape, int deck, const char* base, double x, double y, double x2 = 0, double y2 = 0)
	{
		Fit f;
		f.piece.kind = kind;
		f.piece.shape = shape;
		f.piece.deck = deck;
		f.piece.base = base;
		f.piece.x = x;
		f.piece.y = y;
		f.piece.x2 = x2;
		f.piece.y2 = y2;
		f.tint = f.piece.kind == "engine" || f.piece.shape == "barrel" ? "glow" : "lights";
		fits << f;
		return fits.last();
	}
	// A drive: from its front (x0) to its exhaust (x1) along x, its middle
	// line in the middle of deck 'deck' plus 'up' feet.
	Fit& Engine(const char* shape, int deck, double x0, double x1, double y, double size, double up = 0)
	{
		Fit& f = Put("engine", shape, deck, "deck", x0, y, x1, y);
		f.piece.size = size;
		f.piece.lift = 5 + up;
		return f;
	}
	// A wing or pylon out from the hull's side at y (side: 1 port, -1
	// starboard), its root from x0 (fore) to x1 (aft), 'span' cells long.
	Fit& Wing(int deck, double x0, double x1, double y, int side, double span, double sweep, double thick, double cellFeet,
			double rise = 0)
	{
		Fit& f = Put("fin", "", deck, "deck", x0, y, x1, y);
		f.piece.height = span * cellFeet;
		f.piece.size = sweep;
		f.piece.thick = thick;
		f.piece.lift = 5;
		f.piece.lean = side > 0 ? -(90 - rise) : 90 - rise;
		return f;
	}
	// A round thing standing up: on the ground (deck 0's floor), or on the
	// roof of 'deck'.
	Fit& Stack(const char* shape, int deck, double x, double y, double size, double height, const char* paint_ = "hull")
	{
		Fit& f = Put("stack", shape, qMax(0, deck), deck < 0 ? "deck" : "roof", x, y);
		f.piece.size = size;
		f.piece.height = height;
		f.paint = paint_;
		f.keep = true;
		return f;
	}
	// Thrust bells at the stern (x), 'long_' cells, on middle lines ys.
	void Bells(int deck, double x, const QList<double>& ys, double size, double long_, double up = 0)
	{
		for(double y : ys)
			Engine("nozzle", deck, x + 1.2, x - long_, y, size, up);
	}
	// How a ship is dressed after its style (DressShip).
	enum Role { RolePlain, RoleWar, RoleCargo, RoleScience };
	Role				role = RolePlain;
	bool				masts = true;		// The mast group on the middle line.
	QList<QPair<int, QRectF> > keepClear;	// Tops left bare (a flight deck).
	double				detail = 1;			// How much of the automatic detail.
	QString				flanks = "plates";	// What its sides wear: "plates", "ribs", "trench", "windows" or "".
	QString				scheme;				// Its livery (kLiveries); empty: by the seed.
	QString				entranceExit;	// The way in's way down (PlanDoor::exit); empty: the usual.
	// The look's neon along the edge of each top floor and up one corner.
	bool				neonEdge = false;
	// How a tier of the style is shaped when a bigger ship makes it many
	// decks thick (ScaleCanvas): a keel and shoulders sloping in ("hull"),
	// only its edges ("slab"), round hulls towards their rim ("round"),
	// or left upright ("").
	QString				sculpt = "hull";
	double				tall = 1;			// How readily it grows upwards.
	double				grown = 1;			// How many times its own size it is.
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
	// The spire: stepped and finned, drawn out to a needle.
	cv.decks.resize(last + 1);
	const double tier = qMin(cv.W, cv.D) - 2 * (last / every) * step;
	const double sr = qBound(2.0, tier * .16, 4.2);
	cv.Stack("needle", last, cv.W / 2.0, cv.D / 2.0, sr, sr * 24 + spire * 8).trim = "accent";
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

// City buildings for media screens (the user, 2026-12-29) ----------------------

// Something thin and tall against a tower's wall, over many floors: a pier
// between the windows, or a lit edge.
static Canvas::Fit& Pier(Canvas& cv, double x0, double y0, double x1, double y1, int lo, int floors, double deckFeet, const char* paint)
{
	Canvas::Fit& f = cv.Put("block", "plain", lo, "deck", x0, y0, x1, y1);
	f.piece.height = floors * deckFeet - .6;
	f.piece.lift = .3;
	f.piece.thick = .15;
	f.paint = paint;
	f.trim = paint;
	return f;
}

// Skyscrapers: one or two shafts of 18 floors and more on a base, stepped in,
// of a tall core between lower slabs, or cut at the corners; piers up the
// walls, a crown on top, a lift the whole way.
void StyleSkyscraper(Canvas& cv, const StyleInput& in)
{
	Rng& rng = *in.rng;
	const int n = in.stairCells;
	const int F = qBound(6, in.s->decks > 0 ? in.s->decks : rng.Int(20, 28), 60);
	const int tw = 2 * qMax(9, (n + 13) / 2), td = 18;		// A shaft: a hall down its middle, a room each side.
	cv.W = in.s->lengthFeet > 0 ? Cells(in.s->lengthFeet, in.cellFeet, tw + 2) : 0;
	int towers = in.s->towers > 0 ? in.s->towers : cv.W > 0 ? (cv.W >= 2 * tw + 10 ? 2 : 1) : rng.Chance(.3) ? 2 : 1;
	if(cv.W > 0 && cv.W < 2 * tw + 6)
		towers = 1;
	towers = qBound(1, towers, 2);
	if(cv.W <= 0)
		cv.W = towers == 2 ? 2 * tw + 12 : tw + 2 * rng.Int(2, 4);
	cv.D = in.s->widthFeet > 0 ? Cells(in.s->widthFeet, in.cellFeet, td + 2) : td + 2 * rng.Int(1, 3);
	if(cv.D % 2)
		++cv.D;
	cv.decks.resize(F);
	cv.windows = "all";
	cv.windowBudget = 220;
	cv.lift = true;
	cv.doorEvery[0] = 9;
	cv.doorEvery[1] = 12;
	cv.smallest = 20;
	const int base = F >= 14 ? rng.Int(2, 3) : 1;
	const int spine = SpineRow(0, cv.D);
	const int kind = rng.Int(0, 2);
	const double deckFeet = 12;
	for(int d = 0; d < base; ++d)
	{
		cv.Box(d, 0, 0, cv.W, cv.D, kind == 2 ? 2 : 0);
		cv.Corridor(d, 3, spine, cv.W - 4, spine + 1);
	}
	cv.bandDecks << 0 << base - 1;
	const int y0 = (cv.D - td) / 2, y1 = y0 + td;
	for(int t = 0; t < towers; ++t)
	{
		const int mid = towers == 1 ? cv.W / 2 : t ? cv.W - tw / 2 - 2 : tw / 2 + 2;
		const int x0 = mid - tw / 2, x1 = x0 + tw;
		const int top = towers == 2 && t == 1 ? qMax(base + 4, int(F * rng.Range(.68, .86))) : F;
		// Where it steps in: twice on the way up.
		const int s1 = base + int((top - base) * rng.Range(.5, .62)), s2 = base + int((top - base) * rng.Range(.8, .88));
		const int cut = kind == 2 ? rng.Int(2, 3) : 0;
		// (Its lower slabs, for a core between two of them.)
		const int left = kind == 1 ? s1 : top, right = kind == 1 ? s2 : top;
		const int coreIn = qMax(1, (tw - (n + 9)) / 2);
		int was = base, a = x0, b = x1, c = y0, e = y1;
		for(int d = base; d <= top; ++d)
		{
			int na = x0, nb = x1, nc = y0, ne = y1;
			if(kind == 0 && d < top)
			{
				const int step = (d >= s1 ? 1 : 0) + (d >= s2 ? 1 : 0);
				na += step; nb -= step; nc += step * 2; ne -= step * 2;
			}
			else if(kind == 1 && d < top)
			{
				na += d >= left ? coreIn : 0;
				nb -= d >= right ? coreIn : 0;
				nc += d >= right ? 1 : 0;
				ne -= d >= right ? 1 : 0;
			}
			if(d == top || na != a || nb != b || nc != c || ne != e)
			{
				// The stage below: its piers and its lit or painted edges.
				const int floors = d - was;
				if(floors >= 2)
				{
					const double k = cut, r = .22;
					for(double x = a + k + 3; x <= (a + b) / 2.0 - 1; x += 3)
						for(double q : { x, a + b - x })
						{
							Pier(cv, q - r, c - .55, q + r, c - .15, was, floors, deckFeet, "trim");
							Pier(cv, q - r, e + .15, q + r, e + .55, was, floors, deckFeet, "trim");
						}
					for(double y = c + k + 3; y <= (c + e) / 2.0 - 1; y += 3)
						for(double q : { y, c + e - y })
						{
							Pier(cv, a - .55, q - r, a - .15, q + r, was, floors, deckFeet, "trim");
							Pier(cv, b + .15, q - r, b + .55, q + r, was, floors, deckFeet, "trim");
						}
					if(cut == 0)
						for(double x : { double(a), double(b) })
							for(double y : { double(c), double(e) })
								Pier(cv, x - .3, y - .3, x + .3, y + .3, was, floors, deckFeet, "edge");
				}
				if(d > base)
					cv.bandDecks << d - 1;
				was = d;
			}
			if(d == top)
				break;
			a = na; b = nb; c = nc; e = ne;
			cv.Box(d, a, c, b, e, cut);
			const int ends = 3;
			if(b - a - 2 * ends > n)
				cv.Corridor(d, qMin(a + ends, mid - (n + 2) / 2), spine, qMax(b - 1 - ends, mid + (n + 2) / 2), spine + 1);
			else
				cv.Corridor(d, mid - (n + 2) / 2, spine, mid + (n + 2) / 2, spine + 1);
		}
		// The crown: a stepped block, a needle or a mast on it.
		const double mx = (a + b) / 2.0, my = (c + e) / 2.0;
		if(rng.Chance(.6))
		{
			Canvas::Fit& cap = cv.Put("block", "stepped", top - 1, "roof", a + 3, c + 4, b - 3, e - 4);
			cap.piece.height = 14;
			cap.paint = "bands";
			cap.keep = true;
			Canvas::Fit& mast = cv.Put("mast", "mast", top - 1, "roof", mx, my);
			mast.piece.lift = 13;
			mast.piece.height = 55;
			mast.piece.size = .3;
			mast.tint = "#ff3a2a*";
			mast.keep = true;
		}
		else
			cv.Stack("needle", top - 1, mx, my, 2.2, 95).trim = "accent";
		Core s;
		s.deckLo = 0;
		s.deckHi = top - 1;
		s.x = mid - (n + 2) / 2;
		s.y = spine + 2;
		cv.cores << s;
	}
	AddEntrance(cv, cv.W / 2, spine);
}

// A retail block of three to five floors: shop windows under an arcade or an
// awning on the ground, a corner tower or a raised middle for the big screen.
void StyleRetail(Canvas& cv, const StyleInput& in)
{
	Rng& rng = *in.rng;
	const int n = in.stairCells;
	const int F = in.s->decks > 0 ? in.s->decks : rng.Int(3, 4);
	cv.W = Cells(in.s->lengthFeet > 0 ? in.s->lengthFeet : 5 * rng.Int(28, 34), in.cellFeet, n + 14);
	cv.D = Cells(in.s->widthFeet > 0 ? in.s->widthFeet : 5 * rng.Int(18, 21), in.cellFeet, 16);
	const bool tower = rng.Chance(.6), left = rng.Chance(.5);
	const bool arcade = F >= 2 && rng.Chance(.55);
	const int back = F >= 3 && rng.Chance(.5) ? 4 : 0;		// The top floor back behind a terrace.
	cv.decks.resize(F + (tower ? 1 : 0));
	cv.windows = "all";
	cv.doorEvery[0] = 6;
	cv.doorEvery[1] = 9;
	cv.smallest = 14;
	const int spine = SpineRow(0, cv.D);
	const int tx = left ? 0 : cv.W - 8;
	for(int d = 0; d < F; ++d)
	{
		const int y0 = d == 0 && arcade ? 2 : d == F - 1 ? back : 0;
		cv.Box(d, 0, y0, cv.W, cv.D);
		if(d == F - 1 && back && tower)
			cv.Box(d, tx, 0, tx + 8, back + 1);
		cv.Corridor(d, 3, spine, cv.W - 4, spine + 1);
	}
	if(tower)
	{
		cv.Box(F, tx, 0, tx + 8, 8);
		cv.decks[F].rooms = false;
	}
	cv.bandDecks << 0 << F - 1;
	const double door = cv.W / 2;
	if(arcade)
	{
		// The upper floors stand on columns before the shops.
		for(double x = .8; x < cv.W; x += (cv.W - 1.6) / qMax(2, cv.W / 6))
		{
			if(std::fabs(x - door) < 1.6)
				continue;
			Canvas::Fit& c = cv.Put("block", "plain", 0, "deck", x - .3, .25, x + .3, .85);
			c.piece.height = 11.5;
			c.piece.lift = -.5;
			c.piece.thick = .2;
			c.paint = c.trim = "bands";
		}
	}
	else
		for(int side = -1; side <= 1; side += 2)
		{
			// Awnings, a shop front each.
			const double from = side < 0 ? .6 : door + 1.6, to = side < 0 ? door - 1.6 : cv.W - .6;
			const int count = qMax(1, int((to - from) / 5));
			for(int i = 0; i < count; ++i)
			{
				const double w = (to - from) / count;
				Canvas::Fit& a = cv.Put("block", "plain", 0, "deck", from + i * w + .15, -1.1, from + (i + 1) * w - .15, -.12);
				a.piece.height = .8;
				a.piece.lift = 8.6;
				a.piece.thick = .2;
				a.paint = i % 2 ? "bands" : "accent";
				a.trim = a.paint;
			}
		}
	Core c;
	c.deckLo = 0;
	c.deckHi = F - 1;
	c.x = cv.W / 2 - (n + 2) / 2;
	c.y = spine + 2;
	if(F > 1)
		cv.cores << c;
	cv.lift = F >= 3;
	AddEntrance(cv, cv.W / 2, spine);
}

// A small business: a shop on a small plot, one to three floors, an awning
// over its windows and a sign board on its roof or its front.
void StyleShop(Canvas& cv, const StyleInput& in)
{
	Rng& rng = *in.rng;
	const int n = in.stairCells;
	const int F = in.s->decks > 0 ? in.s->decks : rng.Chance(.3) ? 1 : rng.Chance(.7) ? 2 : 3;
	cv.W = Cells(in.s->lengthFeet > 0 ? in.s->lengthFeet : 5 * rng.Int(11, 14), in.cellFeet, n + 6);
	cv.D = Cells(in.s->widthFeet > 0 ? in.s->widthFeet : 50, in.cellFeet, 10);
	cv.decks.resize(F);
	cv.windows = "all";
	cv.doorEvery[0] = 5;
	cv.doorEvery[1] = 7;
	cv.smallest = 9;
	const int spine = SpineRow(0, cv.D);
	// Upper floors: the same, or back behind a terrace over the shop.
	const int back = F >= 2 && rng.Chance(.4) ? 2 : 0;
	const int cut = rng.Chance(.25) ? 1 : 0;
	const int ends = qBound(1, (cv.W - (n + 2)) / 2, 3);
	for(int d = 0; d < F; ++d)
	{
		cv.Box(d, 0, d ? back : 0, cv.W, cv.D, cut);
		cv.Corridor(d, qMin(ends, cv.W / 2 - (n + 2) / 2), spine, qMax(cv.W - 1 - ends, cv.W / 2 + (n + 2) / 2 - 1), spine + 1);
	}
	cv.bandDecks << 0;
	const double door = cv.W / 2;
	const bool stripes = rng.Chance(.6);
	for(int side = -1; side <= 1; side += 2)
	{
		const double from = side < 0 ? .7 + cut : door + 1.5, to = side < 0 ? door - 1.5 : cv.W - .7 - cut;
		const int count = stripes ? qMax(2, int((to - from) / .8)) : 1;
		for(int i = 0; i < count; ++i)
		{
			const double w = (to - from) / count;
			Canvas::Fit& a = cv.Put("block", "plain", 0, "deck", from + i * w, -1, from + (i + 1) * w - (stripes ? .02 : 0), -.12);
			a.piece.height = .6;
			a.piece.lift = 8.5;
			a.piece.thick = .15;
			a.paint = i % 2 ? "bands" : "accent";
			a.trim = a.paint;
		}
	}
	if(F > 1)
	{
		Core c;
		c.deckLo = 0;
		c.deckHi = F - 1;
		c.x = cv.W / 2 - (n + 2) / 2;
		c.y = spine + 2;
		cv.cores << c;
	}
	AddEntrance(cv, cv.W / 2, spine);
}

// A factory: a big production hall with roof lights in rows (a sawtooth
// look), an office block at the front, chimneys at the back.
void DressWalls(Canvas& cv, const QString& shape, const QList<int>& decks, double least, double lift, double height, double out,
		double spacing, const char* style, const char* paint, double cellFeet, double skin);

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
			// A roof light: a ridge of glass on a low upstand, a vent along it.
			const QRectF b = strip.boundingRect();
			Canvas::Fit& kerb = cv.Put("block", "plain", hallF - 1, "roof", b.left(), b.top() - .3, b.right(), b.bottom() + .3);
			kerb.piece.height = 1.6;
			kerb.piece.thick = .3;
			kerb.paint = "bands";
			Canvas::Fit& ridge = cv.Put("roof", "pitched", hallF - 1, "roof", b.left() + .2, b.top() - .1, b.right() - .2, b.bottom() + .1);
			ridge.piece.height = 6.5;
			ridge.paint = "#2b3a44";
		}
	for(int i = 0; i < stacks; ++i)
	{
		cv.Stack("chimney", hallF - 1, int(cv.W * (i + 1.0) / (stacks + 1)), hy1 - 3, 1.6, (stackTop - hallF) * 10 + 14).trim = "#9e2b25";
	}
	// Silos and a ball tank beside the hall, pipes along its wall.
	for(int i = 0; i < 3; ++i)
		cv.Stack(i < 2 ? "silo" : "tank", -1, cv.W + 3.6, hy0 + 4 + i * 6.6, 2.6, i < 2 ? 34 : 27).trim = "bands";
	for(int i = 0; i < 2; ++i)
	{
		Canvas::Fit& pipe = cv.Put("tube", "pipe", 0, "deck", cv.W + 1.0 + i * .9, hy0 + 2, cv.W + 1.0 + i * .9, hy1 - 2);
		pipe.piece.size = .28;
		pipe.piece.lift = 7 + i * 3;
	}
	cv.W += 7;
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
	cv.decks.resize(boilerTop);
	RoomedBlock(cv, n, 0, 0, hallW, hallD, 2, true);
	cv.Solid(0, boilerTop - 1, Rect(bx0, hallD, bx0 + bw, hallD + bd));
	for(int i = 0; i < stacks; ++i)
	{
		const double sx = bx0 + int(bw * (i + 1.0) / (stacks + 1)), sy = hallD + bd + 2.6;
		Canvas::Fit& st = cv.Stack("chimney", -1, sx, sy, 2, stackTop * 10);
		st.paint = "#b9b2a6";
		st.trim = "#9e2b25";
		// The flue from the boiler house.
		Canvas::Fit& flue = cv.Put("tube", "pipe", 0, "deck", sx, hallD + bd - 1, sx, sy);
		flue.piece.size = .8;
		flue.piece.lift = 18;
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
			cv.Stack("tank", -1, cx, hallD + 4, 2.7, 32, "#c9c6bc");
		}
		else
			cv.Stack("silo", -1, cx, hallD + 4, 2.6, 44, "#a8a39a").trim = "bands";
	}
	// The boiler house: a frame of ribs with ducts and walks on its roof;
	// the conveyor (coal) or a pipe bridge (gas) up to it.
	DressWalls(cv, "ribs", [&] { QList<int> l; for(int d = 2; d < boilerTop; ++d) l << d; return l; }(), 6, .2, 9.8, 1.5, 2.4, "", "bands",
			in.cellFeet, 2);
	Canvas::Fit& duct = cv.Put("detail", "machinery", boilerTop - 1, "roof", bx0 + 1, hallD + 1, bx0 + bw - 1, hallD + bd - 1);
	duct.piece.height = 7;
	duct.trim = "bands";
	const double from = right ? qMin(hallW - 1.0, bx0 + bw + 3.0 + count * 6) : qMax(1.0, bx0 - 3.0 - count * 6);
	Canvas::Fit& belt = cv.Put("tube", gas ? "pipe" : "truss", 0, "deck", from, hallD + 9, right ? bx0 + bw - .5 : bx0 + .5, hallD + 9);
	belt.piece.size = gas ? .5 : .75;
	belt.piece.lift = gas ? 6 : 1;
	belt.piece.height = gas ? 0 : boilerTop * 10 - 8;
	belt.paint = gas ? "#c9a23a" : "bands";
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
	cv.decks.resize(2);
	RoomedBlock(cv, n, 0, 0, hallW, hallD, 2, true);
	const int rcx = rng.Int(R + 1, hallW - R - 1), rcy = hallD + R;
	cv.Stack("reactor", -1, rcx, rcy, R, R * in.cellFeet * 2.1, "#c4c1b8").trim = "bands";
	// The auxiliary building against it, its vent stack, the steam lines.
	const double ax = rcx + R + 5 < hallW ? rcx + R - .6 : rcx - R - 4.4;
	Canvas::Fit& aux = cv.Put("block", "stepped", 0, "deck", ax, hallD + 1, ax + 5, hallD + 9);
	aux.piece.height = 27;
	aux.keep = true;
	cv.Stack("chimney", -1, ax + 2.5, hallD + 10.6, .8, 88, "#d6d3ca").trim = "#9e2b25";
	for(int side = -1; side <= 1; side += 2)
	{
		Canvas::Fit& steam = cv.Put("tube", "pipe", 1, "deck", rcx + side * 1.6, hallD - 1, rcx + side * 1.6, hallD + 2);
		steam.piece.size = .55;
		steam.piece.lift = 4;
	}
	// The towers: wide at the foot, narrowest about two thirds up, a little
	// wider again at the top.
	for(int i = 0; i < towers; ++i)
	{
		const int cx = hallW + 4 + TR + i * (2 * TR + 4), cy = cv.D / 2;
		cv.Stack("cooling", -1, cx, cy, TR, TH * 13, "#cbc8bf").trim = "#a7a49b";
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
	cv.decks.resize(2);
	RoomedBlock(cv, n, 0, 0, cW, cD, 2, true);
	// The torus on its cradle, magnets round it, the plasma's light between
	// them; the central solenoid; neutral-beam lines running in.
	const double tube = (Ro - Ri) / 2.0 + .6, Rm = Ro - tube, mid = tube * in.cellFeet + 5;
	Canvas::Fit& torus = cv.Put("hoop", "round", 0, "deck", cx, cy);
	torus.piece.size = Rm;
	torus.piece.thick = tube * in.cellFeet;
	torus.piece.lift = mid;
	torus.piece.style = "magnets";
	torus.tint = "#7fd6ff*";
	torus.keep = true;
	cv.Stack("drum", -1, cx, cy, Rm + tube * .5, 4.5, "bands");
	cv.Stack("needle", -1, cx, cy, 2.2, 68).tint = "#7fd6ff*";
	for(int k = 0; k < 3; ++k)
	{
		const double a = (25 + k * 65) * M_PI / 180;
		const QPointF u(std::cos(a), std::sin(a));
		Canvas::Fit& beam = cv.Put("tube", "barrel", 0, "deck", cx + u.x() * (Ro + 3.4), cy + u.y() * (Ro + 3.4), cx + u.x() * (Ro - .5), cy + u.y() * (Ro - .5));
		beam.piece.size = .9;
		beam.piece.lift = mid;
		beam.tint = "#7fd6ff*";
	}
	// The fins on a low base joined to the control building.
	cv.Solid(0, 0, Rect(cW, 2, fx0 + fins * 3 - 2, 4));
	for(int i = 0; i < fins; ++i)
	{
		Canvas::Fit& fin = cv.Put("vane", "square", 0, "deck", fx0 + i * 3 + .5, 2, fx0 + i * 3 + .5, 2 + finLen);
		fin.piece.height = finTop * 10;
		fin.piece.thick = 1.6;
		fin.piece.style = "lit";
		fin.tint = "#e0702f*";
		fin.keep = true;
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
	cv.decks.resize(3);
	RoomedBlock(cv, n, 0, 0, bW, bD, 2, true);
	cv.Solid(0, 2, Rect(1, bD, bW - 1, bD + hd));
	for(int i = 0; i < masts; ++i)
	{
		// All into the same wind, each at its own turn (pieceparts.cpp).
		const int mx = bW + 6 + B + i * S;
		Canvas::Fit& t = cv.Put("rotor", "", 0, "deck", mx + .5, my + .5, mx - 6, my - 14);
		t.piece.size = B * 1.12;
		t.piece.height = (H + 1) * 10;
		t.paint = "#e4e6e6";
		t.trim = "#b3302a";
		t.keep = true;
		cv.Stack("drum", -1, mx + .5, my + .5, 1.6, 2.4, "#a9a79f");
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
	cv.decks.resize(2);
	RoomedBlock(cv, n, 0, 0, bW, bD, 2, true);
	// Two storage tanks behind the building (hot and cold salt, which keep
	// the heat for the night): room for the battery.
	cv.Stack("drum", -1, 7, bD + 7.6, 6.4, 38, "#dcd8cc").trim = "#c8662e";
	cv.Stack("drum", -1, bW - 7, bD + 7.6, 6.4, 38, "#dcd8cc").trim = "#3d78a8";
	for(int i = 0; i < 2; ++i)
	{
		Canvas::Fit& pipe = cv.Put("tube", "pipe", 0, "deck", 7 + i * 1.2, bD + 7.6, fx, fy + i * 1.2 - .6);
		pipe.piece.size = .3;
		pipe.piece.lift = 3 + i * 3;
	}
	// The tower: slim concrete with a lit receiver between two collars.
	const double tall = H * 13;
	Canvas::Fit& shaft = cv.Stack("chimney", -1, fx, fy, 1.7, tall, "#d2cdc0");
	shaft.trim = "#a8a294";
	Canvas::Fit& glow = cv.Stack("drum", -1, fx, fy, 1.75, 20, "#ffd27a*");
	glow.piece.lift = tall - 2;
	glow.trim = "#ffe9b8*";
	for(int i = 0; i < 2; ++i)
	{
		Canvas::Fit& collar = cv.Stack("drum", -1, fx, fy, 2.3, 4, "#5b5f63");
		collar.piece.lift = tall - 3 + i * 20;
	}
	// Dark blue glass, as a field of heliostats looks from above; the
	// tower in the building's own trim, so that the plant is one piece.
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
			// Each on its post, tilted between the sun and the receiver.
			Canvas::Fit& m = cv.Put("panel", "", 0, "deck", fx + Rk * std::cos(a), fy + Rk * std::sin(a), fx, fy);
			m.piece.size = 1.15;
			m.piece.height = 6;
			m.piece.lean = 38 - k * 3;
			m.paint = "#7fa4c4";
			m.keep = true;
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
	for(int i = 0; i < pens; ++i)
	{
		const int px = px0 + int(pW * (i + 1.0) / (pens + 1)) - 1;
		// Down the dam's face into the powerhouse.
		Canvas::Fit& pipe = cv.Put("tube", "pipe", 1, "deck", px + 1, pD - 1.5, px + 1, yb - thick(H - 2) + 1);
		pipe.piece.size = .9;
		pipe.piece.lift = 5;
		pipe.piece.height = (H - 3) * 10;
		pipe.paint = "#6f767c";
		pipe.keep = true;
	}
	// Buttresses down the face, gate towers and piers over the spillway, a
	// parapet and lamps along the road on top, the switchyard's masts.
	for(int x = 3; x < cv.W - 1; x += 5)
	{
		if(std::abs(x - mid) <= sw || (x > px0 - 2 && x < px0 + pW + 2))
			continue;
		Canvas::Fit& b = cv.Put("vane", "swept", 0, "deck", x, yb - Tt - .5, x, yb - T0 - 2.5);
		b.piece.height = H * 10 - 6;
		b.piece.thick = 5;
		b.keep = true;
	}
	for(int side = -1; side <= 1; side += 2)
	{
		Canvas::Fit& t = cv.Put("block", "stepped", H - 1, "roof", mid + side * (sw + 2.2) - 1.8, yb - Tt + .1, mid + side * (sw + 2.2) + 1.8, yb - .1);
		t.piece.height = 19;
		t.piece.style = "lit";
		t.paint = "bands";
		t.keep = true;
		const double x0 = side < 0 ? 0 : mid + sw + 4.4, x1 = side < 0 ? mid - sw - 4.4 : cv.W;
		for(int e = 0; e < 2; ++e)
		{
			Canvas::Fit& wall = cv.Put("merlons", "square", H - 1, "roof", x0, e ? yb - .25 : yb - Tt + .25, x1, e ? yb - .25 : yb - Tt + .25);
			wall.piece.height = 3.6;
			wall.piece.thick = 1.1;
			wall.piece.spacing = 1.6;
			wall.keep = true;
		}
	}
	for(int k = 0; k < 3; ++k)
	{
		Canvas::Fit& gate = cv.Put("block", "plain", H - 3, "roof", mid - sw + (2 * sw - .8) * k / 2.0, yb - Tt, mid - sw + (2 * sw - .8) * k / 2.0 + .8, yb);
		gate.piece.height = 24;
		gate.piece.thick = .4;
		gate.keep = true;
	}
	Canvas::Fit& deck = cv.Put("block", "plain", H - 3, "roof", mid - sw - .5, yb - Tt + .2, mid + sw + .5, yb - .2);
	deck.piece.lift = 20;
	deck.piece.height = 2.4;
	deck.piece.thick = .4;
	deck.keep = true;
	cv.bandDecks << 0 << 1;
}

// Ships ----------------------------------------------------------------------

int TopDeckAt(const Canvas& cv, double x, double y);

// A long hull tapering to the bow, with engine pods on pylons aft.
void StyleCruiser(Canvas& cv, const StyleInput& in)
{
	Rng& rng = *in.rng;
	const int decks = in.s->decks > 0 ? in.s->decks : 3;
	cv.W = Cells(in.s->lengthFeet > 0 ? in.s->lengthFeet : 270, in.cellFeet, 24);
	cv.D = Cells(in.s->widthFeet > 0 ? in.s->widthFeet : 110, in.cellFeet, 14);
	cv.D += cv.D % 2;			// The middle on a cell line: straight sides.
	cv.scheme = rng.Chance(.5) ? "fleet" : "slate";
	cv.role = Canvas::RoleWar;
	cv.decks.resize(decks);
	cv.doorEvery[0] = 3;
	cv.doorEvery[1] = 5;
	const int pairs = in.s->wings >= 0 ? qBound(0, in.s->wings / 2, 2) : rng.Int(1, 1);
	// The pods take the outer part of the width.
	const double podW = pairs ? qBound(3.0, std::round(cv.D * rng.Range(.12, .16)), 6.0) : 0;
	const double gap = pairs ? rng.Int(1, 2) : 0;
	const double h0 = std::floor(pairs ? cv.D / 2.0 - podW - gap : cv.D / 2.0);
	const double yc = cv.D / 2.0;
	// The bow's sides parallel from deck to deck, each deck's a step in from
	// the one below, with every corner on whole cells: the sloped hull
	// between them stays smooth.
	const double want = cv.W * (1 - rng.Range(.62, .74));
	const double run = qBound(1.0, std::round(want / qMax(1.0, h0 - 1)), 6.0);		// Cells along for each cell in.
	const double taper = qMax(std::round(cv.W * .4), cv.W - run * (h0 - 1));
	const double slant = 1 / run;
	for(int d = 0; d < decks; ++d)
	{
		const double h = qMax(3.0, h0 - d);
		const double xa = d * rng.Int(1, 2);
		// The top deck ends in a flat nose, a straight wall for the
		// bridge's windows (they need a straight cell edge to the outside).
		const double tip = d == decks - 1 ? qMin(h, 3.0) : 1;
		const double xb = std::floor(qMin<double>(cv.W, qMax(taper + 1, taper + (h - tip) / slant)));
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
			const double pyc = y0 + podW / 2;
			cv.Engine("pod", 0, x0 + len, x0 - 2, pyc, podW * .5, 3);
			// The pylon to the hull.
			const double px0 = x0 + len * .25, px1 = px0 + 3;
			QPolygonF pylon;
			if(side > 0)
				pylon << QPointF(px0, yc + h0 - 1) << QPointF(px1, yc + h0 - 1) << QPointF(px1, y0 + 1) << QPointF(px0, y0 + 1);
			else
				pylon << QPointF(px0, y0 + podW - 1) << QPointF(px1, y0 + podW - 1) << QPointF(px1, yc - h0 + 1) << QPointF(px0, yc - h0 + 1);
			Q_UNUSED(pylon);
			cv.Wing(0, x0 + len * .7, x0 + len * .22, side > 0 ? yc + h0 - .5 : yc - h0 + .5, side, gap + podW * .4 + .5, len * .08, 3, in.cellFeet)
					.piece.lift = 7;
		}
	}
	// The drives at the stern, a raked house with a tail fin behind the
	// bridge.
	cv.Bells(qMin(1, decks - 1), qMin(1, decks - 1) * 1.0, { yc - 2.2, yc + 2.2 }, 1.7, 2.2);
	const double hx = cv.W * .2;
	Canvas::Fit& house = cv.Put("block", "wedge", decks - 1, "roof", hx, yc - 2.4, hx + cv.W * .2, yc + 2.4);
	house.piece.height = 9;
	house.piece.style = "lit";
	Canvas::Fit& fin = cv.Put("fin", "", decks - 1, "roof", hx + cv.W * .06, yc, hx - 1, yc);
	fin.piece.height = 24;
	fin.piece.size = 2.4;
	fin.piece.style = "tipped";
	fin.trim = "accent";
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
	cv.W = Cells(in.s->lengthFeet > 0 ? in.s->lengthFeet : 260, in.cellFeet, 28);
	cv.D = Cells(in.s->widthFeet > 0 ? in.s->widthFeet : 110, in.cellFeet, 16);
	cv.D += cv.D % 2;			// The middle on a cell line: straight sides.
	const bool head = decks >= 4;			// The tower: a neck and a bridge head.
	cv.decks.resize(decks);
	cv.scheme = "destroyer";
	cv.role = Canvas::RoleWar;
	cv.flanks = "trench";
	cv.masts = false;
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
			Canvas::Fit& dome = cv.Put("mast", "radome", top, "roof", hx0 + 3.5, y + 1.5);
			dome.piece.size = 1.5;
			dome.piece.height = 7;
		}
	}
	else
		cv.accent << qMakePair(layers, QPolygonF(QRectF(tx0, ty0, tx1 - tx0, tw)));
	// Three great drives and small ones between them; terraces with lit
	// windows before the tower; a battery along each side of it.
	const double sx = 2.0 * qMin(1, layers - 1);
	cv.Bells(qMin(1, layers - 1), sx, { yc - 6, yc, yc + 6 }, 2.1, 2.6);
	cv.Bells(qMin(1, layers - 1), sx, { yc - 3, yc + 3 }, .9, 1.6);
	const double fx = tx1 + (head ? 3.5 : 1.5), room = cv.W * (1 - (layers - 1) * .14) - fx;
	if(room > 8)
	{
		Canvas::Fit& t = cv.Put("block", "stepped", layers - 1, "roof", fx, yc - 1.8, fx + room * .42, yc + 1.8);
		t.piece.height = 6;
		t.piece.style = "lit";
	}
	for(int i = 0; i < 3; ++i)
		for(int side = -1; side <= 1; side += 2)
		{
			const double x = tx0 + 1 + i * 3.4, y = yc + side * (tw / 2.0 + 2.6);
			if(TopDeckAt(cv, x, y) != layers - 1 || TopDeckAt(cv, x + 1, y + side) != layers - 1)
				continue;
			Canvas::Fit& g = cv.Put("turret", "twin", layers - 1, "roof", x, y, x + 4, y + side * 9);
			g.piece.size = .95;
			g.piece.lean = 8;
			g.keep = true;
		}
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
	cv.D += cv.D % 2;			// The middle on a cell line: straight sides.
	cv.scheme = rng.Chance(.6) ? "hauler" : "ivory";
	cv.role = Canvas::RoleCargo;
	cv.flanks = "ribs";
	cv.sculpt = "slab";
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
	// Round tanks in a row on the hold's roof with pipes along them, drive
	// housings on the stern's quarters and bells between.
	const double rt = qMin(h - 1.6, 3.2), tx = 3 + rt;
	const int tanks = qBound(1, int((bx0 - 2 - 3) / (2 * rt + 1)), 4);
	for(int i = 0; i < tanks; ++i)
	{
		Canvas::Fit& t = cv.Put("stack", "dome", decks - 2, "roof", tx + i * (2 * rt + 1), yc);
		t.piece.size = rt;
		t.piece.height = rt * in.cellFeet * 1.1;
		t.paint = i % 2 ? "bands" : "hull";
		t.keep = true;
	}
	for(int side = -1; side <= 1; side += 2)
	{
		Canvas::Fit& pipe = cv.Put("tube", "pipe", decks - 2, "roof", 2, yc + side * (h - .7), bx0 - 1, yc + side * (h - .7));
		pipe.piece.size = .3;
		pipe.piece.lift = 2;
		pipe.keep = true;
		cv.Engine("block", 0, cv.W * .26, -2.5, yc + side * (h + .8), 1.9, 4);
	}
	cv.Bells(qMin(1, decks - 2), 0, { yc - 2.4, yc + 2.4 }, 1.8, 2.2);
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
	cv.scheme = rng.Chance(.65) ? "pearl" : "ivory";
	cv.role = Canvas::RoleScience;
	cv.flanks = "windows";
	cv.masts = false;
	cv.detail = .7;
	cv.sculpt = "round";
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
	// The bridge's dome in the middle of the saucer, a bevelled rim with a
	// lit band round a round one, the deflector's dish, the impulse drives.
	Canvas::Fit& deckhouse = cv.Put("stack", "drum", decks - 1, "roof", sx, yc);
	deckhouse.piece.size = qMin(3.4, rx * .32);
	deckhouse.piece.height = 3;
	Canvas::Fit& dome = cv.Put("stack", "dome", decks - 1, "roof", sx, yc);
	dome.piece.size = qMin(1.9, rx * .2);
	dome.piece.height = 7;
	dome.piece.lift = 2.6;
	if(rx == ry)
	{
		Canvas::Fit& rim = cv.Put("hoop", "flat", eng, "deck", sx, yc);
		rim.piece.size = rx + .1;
		rim.piece.thick = 6;
		rim.piece.style = "lit";
		rim.piece.lift = 5;
	}
	Canvas::Fit& dish = cv.Engine("nozzle", qMax(0, eng - 1), ex1 - .4, ex1 + 1.6, yc, qMin(2.0, ew * .6), -1);
	dish.trim = "#b8862f";
	dish.tint = "#58b8ff*";
	for(int side = -1; side <= 1; side += 2)
		cv.Engine("nozzle", eng, sx - rx + 1.6, sx - rx - .6, yc + side * 2.2, .7, 1).tint = "#ff5a35*";
	cv.Bells(qMax(0, eng - 1), ex0, { double(yc) }, 1.2, 1.2);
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
	const int pd = qMax(0, eng - 1);		// The pylons' deck.
	const int px = qBound(ex0 + 1, ex0 + 3, qMax(ex0 + 1, nlen - 4));
	for(int side = -1; side <= 1; side += 2)
	{
		const int y0 = side > 0 ? yc + ny - 1 : yc - ny - 2;
		QPolygonF nac;
		nac << QPointF(0, y0) << QPointF(nlen - 1, y0) << QPointF(nlen, y0 + 1) << QPointF(nlen, y0 + 2)
			<< QPointF(nlen - 1, y0 + 3) << QPointF(0, y0 + 3);
		Q_UNUSED(nac);
		Canvas::Fit& n = cv.Engine("warp", lo, nlen, 0, y0 + 1.5, 1.45, 5 + (high ? 3 : 0));
		n.trim = "#c8321e*";
		n.tint = "#4aa8ff*";
		const QPolygonF pylon = side > 0 ? Rect(px, yc + ew - 2, px + 3, y0 + 1) : Rect(px, y0 + 2, px + 3, yc - ew + 2);
		Q_UNUSED(pylon);
		Q_UNUSED(hi);
		// To the nacelle's middle line: ending at its lower edge, a big ship's
		// nacelles hung free of it (the user's starwreck3, 2026-12-29).
		const double out = ny - ew + 1, rise = (lo - pd) * 10 + n.piece.lift;
		cv.Wing(pd, px + 7, px + 1, side > 0 ? yc + ew - .5 : yc - ew + .5, side, std::hypot(out, rise / in.cellFeet), 3, 3, in.cellFeet,
				std::atan2(rise, out * in.cellFeet) * 180 / M_PI).piece.spacing = .7;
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
	cv.scheme = "rocket";
	cv.detail = 0;
	cv.flanks.clear();
	cv.decks.resize(decks);
	cv.doorEvery[0] = 2;
	cv.doorEvery[1] = 3;
	cv.smallest = 4;
	const double c = cv.W / 2;
	const int nose = qMax(3, int(std::round(decks * rng.Range(.12, .18))));
	const int body = decks - nose;				// Decks 0 to body - 1 are the round body.
	// The nose above them: one smooth curve to a point.
	decks = body;
	cv.decks.resize(decks);
	Canvas::Fit& cone = cv.Put("stack", "ogive", body - 1, "roof", c, c);
	cone.piece.style = "eight";
	cone.piece.size = (r + .4) * 1.082;
	cone.piece.height = nose * deckFeet * 1.15;
	cone.piece.lift = -.3;
	cone.paint = "bands";
	cone.keep = true;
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
	// Four swept fins at the foot, standing out from the body: blades on
	// end, their roots up the body, wider than it at the ground.
	const int finTop = qMax(3, int(std::round(decks * rng.Range(.2, .28))));
	const bool diagonal = rng.Chance(.5);
	for(int k = 0; k < 4; ++k)
	{
		const double ang = (diagonal ? M_PI / 4 : 0) + k * M_PI / 2;
		const QPointF u(std::cos(ang), std::sin(ang));
		Canvas::Fit& f = cv.Put("vane", "", 0, "deck", c + u.x() * (r + .1), c + u.y() * (r + .1), c + u.x() * (r + span), c + u.y() * (r + span));
		f.piece.height = finTop * deckFeet;
		f.piece.thick = 4;
		f.piece.style = "tipped";
		f.paint = "bands";
		f.keep = true;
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
	cv.detail = 0;
	cv.flanks.clear();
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
	// The crown's aerials and dish; radiators standing out amidships; tanks
	// and pipes up the flank of the small ones.
	Canvas::Fit& aerial = cv.Put("mast", "array", decks, "roof", c + .4, c);
	aerial.piece.height = 22;
	aerial.keep = true;
	Canvas::Fit& sensor = cv.Put("mast", "dish", decks, "roof", c - .6, c - .4, c - 6, c - 6);
	sensor.piece.size = .8;
	sensor.piece.height = 5;
	sensor.keep = true;
	const int vd = drive + 1, tall = qMax(3, (kind == 2 ? aft : decks - drive) * 2 / 5);
	for(int side = -1; side <= 1; side += 2)
	{
		const double q = (kind == 1 ? r * .95 : r) + .1;
		if(kind == 1 && side > 0)
			continue;
		Canvas::Fit& v = cv.Put("vane", "square", vd, "deck", c + side * q, c - side * 1.6, c + side * (q + (kind == 2 ? 6 : 3.6)), c - side * 1.6);
		v.piece.height = tall * 10;
		v.piece.thick = 1.4;
		v.piece.style = "lit";
		v.paint = "bands";
		v.tint = "#d8582a*";
		v.keep = true;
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
	cv.scheme = rng.Chance(.5) ? "navy" : "fleet";
	cv.role = Canvas::RoleWar;
	cv.sculpt = "slab";
	cv.tall = .8;
	cv.decks.resize(decks);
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
	for(int i = 0; i < n; ++i)
	{
		const int fy = y0 + i * (bw + gap);
		const int tip = cv.W - (n == 3 && i == 1 ? 0 : rng.Int(0, 3));
		QPolygonF deck;
		deck << QPointF(A - 1, fy) << QPointF(tip - 4, fy) << QPointF(tip, fy + 3) << QPointF(tip, fy + bw - 3)
			 << QPointF(tip - 4, fy + bw) << QPointF(A - 1, fy + bw);
		cv.Solid(0, 0, deck);
		cv.keepClear << qMakePair(0, QRectF(A - 1, fy, cv.W, bw));
		for(int x = A + 2; x + 3 < tip - 4; x += 6)
		{
			Canvas::Fit& m = cv.Put("block", "plain", 0, "roof", x, fy + bw / 2 - .25, x + 3, fy + bw / 2 + .25);
			m.piece.height = .16;
			m.piece.thick = .05;
			m.paint = "#d8c25a";
			m.keep = true;
		}
		for(int side = 0; side < 2; ++side)
		{
			Canvas::Fit& l = cv.Put("block", "plain", 0, "roof", A + .5, side ? fy + bw - .75 : fy + .55, tip - 5, side ? fy + bw - .55 : fy + .75);
			l.piece.height = .3;
			l.piece.thick = .05;
			l.paint = "lights";
			l.keep = true;
		}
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
	Canvas::Fit& isle = cv.Put("block", "stepped", 3, "roof", sx0 + 1, yc - 2, sx0 + 7, yc + 2);
	isle.piece.height = 9;
	isle.piece.style = "lit";
	Canvas::Fit& mast = cv.Put("mast", "mast", 3, "roof", sx0 + 3, yc);
	mast.piece.lift = 8;
	mast.piece.height = 26;
	mast.piece.size = .28;
	cv.masts = false;
	cv.bandDecks << 3;
	AddLadders(cv, 0, 3, sx0 + 2, yc + 1);
	// The engine pods on the block's sides, the drives at the stern.
	for(int side = -1; side <= 1; side += 2)
	{
		const QPolygonF p = side < 0 ? Rect(0, 0, A - 6, pod + 1) : Rect(0, cv.D - pod - 1, A - 6, cv.D);
		Q_UNUSED(p);
		Canvas::Fit& e = cv.Engine("block", 1, A - 4, -3, side < 0 ? 1.8 : cv.D - 1.8, 2.5);
		e.piece.height = 24;
	}
	cv.Bells(1, 0, { yc - 4.4, double(yc), yc + 4.4 }, 1.9, 2.4);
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
	cv.W = Cells(in.s->lengthFeet > 0 ? in.s->lengthFeet : 290, in.cellFeet, 36);
	cv.D = Cells(in.s->widthFeet > 0 ? in.s->widthFeet : 100, in.cellFeet, 16);
	cv.D += cv.D % 2;			// The middle on a cell line: straight sides.
	cv.scheme = rng.Chance(.5) ? "slate" : "navy";
	cv.role = Canvas::RoleWar;
	cv.flanks = "ribs";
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
		cv.Box(d, bx, yc - (d == 0 ? mid : yc - 2), cv.W, yc + (d == 0 ? mid : yc - 2), 2);
		cv.Box(d, 3, 1, ex + 1, cv.D - 1, 1);
		// The nozzles.
		for(int k = -1; k <= 1; ++k)
		{
			const int y = yc - 1 + k * 4;
			Q_UNUSED(y);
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
	// The gun's muzzle out of the bow between two armoured prongs; drive
	// housings either side of the stern, bells between them.
	Canvas::Fit& gun = cv.Put("tube", "barrel", 1, "deck", cv.W - 3, yc, cv.W + 7, yc);
	gun.piece.size = 1.25;
	gun.piece.lift = 5;
	for(int side = -1; side <= 1; side += 2)
	{
		Canvas::Fit& prong = cv.Put("block", "wedge", 1, "deck", cv.W - 4, yc + side * 3.2 - 1.1, cv.W + 5, yc + side * 3.2 + 1.1);
		prong.piece.lift = -2;
		prong.piece.height = 14;
		cv.Engine("block", 1, ex + 5, -2, yc + side * (cv.D / 2.0 - 1.4), 1.9, 0).piece.height = 20;
	}
	cv.Bells(1, 3, { yc - 3.2, double(yc), yc + 3.2 }, 1.55, 2.4, 2);
	// Gun ports on the bow's face.
	const QJsonObject ports = PaintArgs("Gun ports", "#ff6a3a", 40, .1, .7);
	for(int d = 1; d + 1 < decks; ++d)
	{
		cv.ExtraPaint(ports, d, Rect(cv.W - 1, 4, cv.W, 5));
		cv.ExtraPaint(ports, d, Rect(cv.W - 1, cv.D - 5, cv.W, cv.D - 4));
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
	cv.D += cv.D % 2;			// The middle on a cell line: straight sides.
	const int decks = 4;
	cv.decks.resize(decks);
	cv.role = Canvas::RoleWar;
	cv.flanks = "trench";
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
		Q_UNUSED(pod);
		cv.Engine("block", 2, px1 + 1, px0 - 2, y0 + 1.5, 2, 0).piece.height = 17;
		const int py = side > 0 ? yc + (kind ? sw : cw) : y0 + 3;
		const int pylonX = (px0 + px1) / 2 - 1;
		cv.Solid(2, 2, Rect(pylonX, side > 0 ? py : py, pylonX + 2, side > 0 ? y0 : yc - (kind ? sw : cw)));
	}
	cv.Engine("block", 3, ex, -1, yc, 1.9, 11).piece.height = 15;
	cv.Engine("block", 0, ex, -1, yc, 1.9, 0).piece.height = 12;
	// Heavy guns out of the command section's face.
	for(int side = -1; side <= 1; side += 2)
	{
		Canvas::Fit& gun = cv.Put("tube", "barrel", 1, "deck", cv.W - 5, yc + side * (kind ? 3.2 : 4.2), cv.W + (kind ? -1 : 4), yc + side * (kind ? 3.2 : 4.2));
		gun.piece.size = .75;
		gun.piece.lift = 5;
	}
	// The main drive nozzles.
	for(int d = 1; d <= 3; ++d)
	{
		cv.Bells(d, 3, { yc - 3.4, yc + 3.4 }, .95, 2.6);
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
	cv.D += cv.D % 2;			// The middle on a cell line: straight sides.
	const int decks = 5;
	cv.role = Canvas::RoleWar;
	cv.masts = false;
	cv.detail = 1.3;
	cv.decks.resize(decks);
	cv.doorEvery[0] = 4;
	cv.doorEvery[1] = 6;
	const int yc = cv.D / 2;
	// The tracks: two rows each side, in units with a gap between.
	const int tw = qMax(2, cv.D / 8);
	const QJsonObject track = PaintArgs("Tracks", "#3a3a36", 20, .05);
	const int unit = qMax(6, cv.W / 7);
	for(int x = 2; x + unit <= cv.W - cv.D / 3; x += unit + 1)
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
		const int bow = cv.D / 2 + 2 - d;			// A ship's bow, not a slab's.
		p << QPointF(1, 3) << QPointF(3, 1) << QPointF(cv.W - bow, 1) << QPointF(cv.W, yc - 3) << QPointF(cv.W, yc + 3)
		  << QPointF(cv.W - bow, cv.D - 1) << QPointF(3, cv.D - 1) << QPointF(1, cv.D - 3);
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
	const int big = qMax(3, cv.D / 7);
	for(int i = 0; i < 2; ++i)
	{
		const int fore = i == 0;
		const int cx = fore ? sx1 + big + 3 : sx0 - big - 3;
		if(cx - big < 1 || cx + big > cv.W - 4)
			continue;
		// The main battery: a triple turret, and a second one behind it.
		Canvas::Fit& t = cv.Put("turret", "triple", 2, "roof", cx, yc, cx + (fore ? 20 : -20), yc);
		t.piece.size = big;
		t.piece.height = big * in.cellFeet * 2.7;
		t.piece.lean = 4;
		t.keep = true;
		Canvas::Fit& t2 = cv.Put("turret", "triple", 3, "roof", fore ? sx1 - big * .9 : sx0 + big * .9, yc, fore ? cv.W : -20, yc);
		t2.piece.size = big * .72;
		t2.piece.height = big * in.cellFeet * 2.2;
		t2.piece.lean = 7;
		t2.keep = true;
		const QPolygonF gun = fore ? Rect(cx + big, yc - 1, qMin(cv.W - 3, cx + big + 2 * big), yc + 1)
				: Rect(qMax(1, cx - big - 2 * big), yc - 1, cx - big, yc + 1);
		Q_UNUSED(gun);
	}
	for(int k = 0; k < 2; ++k)
		for(int side = -1; side <= 1; side += 2)
		{
			const int cx = sx0 + (sx1 - sx0) * (k ? 3 : 1) / 4;
			const int cy = side < 0 ? yc - sh - 3 : yc + sh + 3;
			if(cy - 2 < 1 || cy + 2 > cv.D - 1)
				continue;
			Canvas::Fit& t = cv.Put("turret", "twin", 2, "roof", cx, cy, cx + 6, cy + side * 12);
			t.piece.size = 1.5;
			t.piece.lean = 8;
			t.keep = true;
		}
	// The fighting top: a tiered house, a mast and a rangefinder over the
	// bridge, the funnel behind it.
	Canvas::Fit& top = cv.Put("block", "stepped", 4, "roof", tx0 + 1, yc - 2, tx0 + 7, yc + 2);
	top.piece.height = 14;
	top.piece.style = "lit";
	Canvas::Fit& mast = cv.Put("mast", "mast", 4, "roof", tx0 + 3, yc);
	mast.piece.lift = 13;
	mast.piece.height = 34;
	mast.piece.size = .34;
	for(int i = 0; i < 2; ++i)
	{
		Canvas::Fit& f = cv.Put("stack", "chimney", 3, "roof", tx0 - 3 - i * 4, yc);
		f.piece.size = 1.5;
		f.piece.height = 26;
		f.keep = true;
	}
	AddLadders(cv, 0, 4, tx0 + 3, yc + 1);
	cv.PassageOut(0, cv.W - 6, yc - 1, 1, 0);
	Q_UNUSED(rng);
}

// An assault corvette (after the user's Arness-class ship, 2026-12-28): a
// long, flat-topped hull with a blunt prow, armour skirts drooping from its
// sides fore and amidships, a narrower hull hung under it with the vehicle
// bay in its belly, the bridge house amidships with a spine running aft of
// it, and at the stern a hood over two drives with a pair of drooping fins.
void StyleCorvette(Canvas& cv, const StyleInput& in)
{
	Rng& rng = *in.rng;
	const int decks = 5;
	cv.W = Cells(in.s->lengthFeet > 0 ? in.s->lengthFeet : 360, in.cellFeet, 60);
	cv.D = Cells(in.s->widthFeet > 0 ? in.s->widthFeet : 110, in.cellFeet, 16);
	cv.D += cv.D % 2;			// The middle on a cell line: straight sides.
	cv.scheme = rng.Chance(.65) ? "ember" : "cobalt";
	cv.role = Canvas::RoleWar;
	cv.masts = false;
	cv.detail = .8;
	cv.flanks = "plates";
	cv.decks.resize(decks);
	cv.doorEvery[0] = 3;
	cv.doorEvery[1] = 5;
	const int yc = cv.D / 2;
	const int hw = qBound(5, int(std::round(cv.D * .28)), yc - 2);	// The main hull's half width; the skirts take the rest.
	const double out = yc - hw;
	// Where the prow starts: fore of here the hull is a deck lower and narrows.
	const int px = int(cv.W * rng.Range(.6, .65));
	auto prow = [&](int d, double x0, double h, double x1) {
		// Its sides parallel from deck to deck.
		QPolygonF p;
		p << QPointF(x0 + 1, yc - h) << QPointF(px, yc - h) << QPointF(x1, yc - h + 2) << QPointF(x1, yc + h - 2)
		  << QPointF(px, yc + h) << QPointF(x0 + 1, yc + h) << QPointF(x0, yc + h - 1) << QPointF(x0, yc - h + 1);
		cv.Poly(d, p);
	};
	// The belly: the vehicle bay with its ramp aft, the way in beside it.
	const int gx0 = int(cv.W * .34), gx1 = gx0 + qMax(19, int(cv.W * .27)), bay = 9;
	cv.Box(0, gx0, yc - 4, gx1, yc + 4, 1);
	cv.AddBay(0, gx0, yc - 3, gx0 + bay - 1, yc + 2, TRI_W, false, "ramp");
	cv.Corridor(0, gx0 + bay, yc - 1, gx1 - 3, yc);
	// The hull hung under the main one, short of the prow's tip.
	prow(1, 2, hw - 1, cv.W - rng.Int(5, 9));
	cv.Corridor(1, 4, yc - 1, cv.W - 15, yc);
	prow(2, 1, hw, cv.W);
	cv.Corridor(2, 4, yc - 1, cv.W - 6, yc);
	// The upper hull, from the hood to the prow.
	cv.Box(3, 2, yc - hw + 1, px, yc + hw - 1, 1);
	cv.Corridor(3, 5, yc - 1, px - 3, yc);
	// The bridge house.
	const int bx0 = gx0 + bay - 1, bx1 = qMin(px - 1, bx0 + 15);	// (Its hall round the ladder, with room to step off it.)
	cv.Box(4, bx0, yc - 4, bx1, yc + 4, 1);
	cv.Corridor(4, bx0 + 1, yc - 1, bx1 - 7, yc);
	cv.bandDecks << 0 << 1 << 4;
	// Its raked roof, and the spine aft of it.
	cv.keepClear << qMakePair(4, QRectF(bx0, yc - 4, bx1 - bx0, 8));
	Canvas::Fit& cap = cv.Put("block", "wedge", 4, "roof", bx0 + 1.5, yc - 1.8, bx0 + 9, yc + 1.8);
	cap.piece.height = 4.5;
	cap.piece.style = "lit";
	cap.paint = "bands";
	Canvas::Fit& aerials = cv.Put("mast", "array", 4, "roof", bx0 + 3, yc);
	aerials.piece.lift = 4;
	aerials.piece.height = 13;
	Canvas::Fit& spine = cv.Put("block", "wedge", 3, "roof", 5, yc - 1.4, bx0 - 1.2, yc + 1.4);
	spine.piece.height = 5;
	spine.paint = "bands";
	// (Orange skirts on a dark ship; blue as the hull is, its yellow only on the fins.)
	const QString skirts = cv.scheme == "ember" ? "accent" : "hull";
	for(int side = -1; side <= 1; side += 2)
	{
		// The skirts: the fore one widest at its after end and drawn out to
		// nothing at the tip of the prow, the after one a plain plate.
		const double y = yc + side * (hw - .5);
		const double droop = -rng.Range(30, 38), across = (out + .5) / std::cos(droop * M_PI / 180);
		const double f0 = cv.W - 1.5, f1 = px - 3, fl = f0 - f1;
		Canvas::Fit& fore = cv.Wing(2, f0, f1, y - side * .8, side, across, fl * .74, 4.5, in.cellFeet, droop);
		fore.piece.spacing = .2;
		fore.piece.lift = 9;
		fore.paint = skirts;
		const double a0 = gx0 - 1, a1 = qMax(9.0, a0 - cv.W * .16);
		Canvas::Fit& aft = cv.Wing(2, a0, a1, y, side, across * .92, .5, 4, in.cellFeet, droop);
		aft.piece.spacing = .9;
		aft.piece.lift = 9;
		aft.paint = skirts;
		// The fins at the stern, swept back and down.
		Canvas::Fit& fin = cv.Wing(1, 8, 3, yc + side * (hw - 1.5), side, out + 2.6, 2.6, 3.2, in.cellFeet, -28);
		fin.piece.spacing = .62;
		fin.piece.style = "tipped";
		fin.trim = "accent";
		// The hood's cheeks, down either side of the drives.
		Canvas::Fit& cheek = cv.Put("block", "", 2, "deck", -4, yc + side * (hw - .3) - .7, 3, yc + side * (hw - .3) + .7);
		cheek.piece.lift = 3;
		cheek.piece.height = 19;
		cheek.paint = "bands";
	}
	Canvas::Fit& hood = cv.Put("block", "", 3, "deck", -4.6, yc - hw - .2, 4, yc + hw + .2);
	hood.piece.lift = 4;		// Down over the cheeks, on a small ship too.
	hood.piece.height = 10;
	hood.piece.thick = 4;
	hood.paint = "bands";
	cv.Bells(2, 2, { yc - hw * .42, yc + hw * .42 }, hw * .3, 3.6, 1);
	AddLadders(cv, 0, 4, gx0 + bay + 1, yc + 1);
	// (Between the skirts, which hang down past the belly's top.)
	cv.PassageOut(0, gx0 + bay + 4, yc - 2, 0, -1);
}

// Two hulls side by side, a bridge deck across them on top.
void StyleTwinHull(Canvas& cv, const StyleInput& in)
{
	Rng& rng = *in.rng;
	const int decks = 3;
	cv.W = Cells(in.s->lengthFeet > 0 ? in.s->lengthFeet : 220, in.cellFeet, 32);
	cv.D = Cells(in.s->widthFeet > 0 ? in.s->widthFeet : 130, in.cellFeet, 22);
	cv.D += cv.D % 2;			// The middle on a cell line: straight sides.
	cv.scheme = rng.Chance(.6) ? "colony" : "pearl";
	cv.role = Canvas::RoleScience;
	cv.flanks = "windows";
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
			if(d == 1)
				cv.Bells(d, 0, { mid - 2.0, mid + 2.0 }, 1.5, 2.2, -4);
		}
		AddLadders(cv, 0, 2, cx + 2, h == 0 ? mid + 1 : mid - 2);
	}
	const int bx0 = int(cv.W * .25), bx1 = int(cv.W * rng.Range(.72, .78));
	cv.Box(2, bx0, 1, bx1, cv.D - 1, 2);
	cv.Corridor(2, cx, 2, cx + 1, cv.D - 3);
	cv.Corridor(2, bx0 + 2, cv.D / 2 - 1, bx1 - 6, cv.D / 2);
	cv.accent << qMakePair(2, Rect(bx0, 1, bx1, cv.D - 1));
	cv.bandDecks << 2;
	// A stepped house on the bridge deck, a swept fin on each hull's
	// quarter.
	Canvas::Fit& house = cv.Put("block", "wedge", 2, "roof", bx0 + 3, cv.D / 2 - 3.2, bx0 + (bx1 - bx0) * .62, cv.D / 2 + 3.2);
	house.piece.height = 9;
	house.piece.style = "lit";
	for(int side = -1; side <= 1; side += 2)
	{
		const double y = side < 0 ? hw / 2 : cv.D - hw / 2;
		Canvas::Fit& fin = cv.Put("fin", "", 1, "roof", bx0 - 1.5, y, 1.5, y);
		fin.piece.height = 26;
		fin.piece.size = 3;
		fin.piece.lean = -side * 14;
		fin.piece.style = "tipped";
		fin.trim = "accent";
	}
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
	cv.D += cv.D % 2;			// The middle on a cell line: straight sides.
	cv.scheme = "hauler";
	cv.role = Canvas::RoleCargo;
	cv.flanks = "ribs";
	cv.sculpt = "slab";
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
		cv.Bells(d, 1, { yc - 2.6, yc + 2.6 }, 1.7, 2.8);
	}
	cv.Corridor(0, 3, yc - 1, ax - 2, yc);
	cv.Box(1, ax, yc - 1, fx, yc + 1);
	cv.Solid(0, 0, Rect(ax, yc - 1, fx, yc + 1));
	cv.Solid(2, 2, Rect(ax, yc - 1, fx, yc + 1));
	cv.Corridor(1, 3, yc - 1, cv.W - 5, yc);
	cv.bandDecks << 2;
	AddLadders(cv, 0, 2, fx + 2, yc + 1);
	AddLadders(cv, 0, 1, 3, yc + 1);
	// Radiators, glowing dully at their tips, on the drive module.
	for(int side = -1; side <= 1; side += 2)
		for(int i = 0; i < 2; ++i)
		{
			Canvas::Fit& f = cv.Put("fin", "", 1, "roof", ax - .5 - i * 4.4, yc + side * 3.4, ax - 4 - i * 4.4, yc + side * 3.4);
			f.piece.height = 24;
			f.piece.size = .6;
			f.piece.spacing = .85;
			f.piece.lean = -side * 38;
			f.piece.style = "lit";
			f.piece.thick = 1.1;
			f.paint = "bands";
			f.tint = "#e0602a*";
		}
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
	cv.scheme = rng.Chance(.5) ? "slate" : "ivory";
	cv.role = Canvas::RoleScience;
	cv.flanks = "windows";
	cv.masts = false;
	cv.sculpt = "round";
	cv.tall = .8;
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
	// Docking pylons standing on the ring and curving in over it, a lit rim,
	// and the hub's spire.
	const double Rp = Ro - 1.6;
	for(int k = 0; k < 4; ++k)
	{
		const double a = M_PI / 4 + k * M_PI / 2;
		const QPointF u(std::cos(a), std::sin(a)), t(-u.y(), u.x()), at(c + u.x() * Rp, c + u.y() * Rp);
		Canvas::Fit& f = cv.Put("fin", "", ringDecks - 1, "roof", at.x() - t.x() * 3, at.y() - t.y() * 3, at.x() + t.x() * 3, at.y() + t.y() * 3);
		f.piece.height = 46;
		f.piece.size = 1.8;
		f.piece.thick = 5;
		f.piece.spacing = .4;
		f.piece.lean = 24;			// Inwards: the line runs anticlockwise.
		f.piece.style = "lit";
	}
	Canvas::Fit& rim = cv.Put("hoop", "flat", 0, "deck", c, c);
	rim.piece.size = Ro + .7;
	rim.piece.thick = 5;
	rim.piece.style = "lit";
	rim.piece.lift = 10;
	Canvas::Fit& spire = cv.Put("stack", "needle", decks - 1, "roof", c, c);
	spire.piece.size = 2.4;
	spire.piece.height = 56;
	spire.keep = true;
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
	cv.D += cv.D % 2;			// The middle on a cell line: straight sides.
	cv.scheme = "olive";
	cv.role = Canvas::RoleWar;
	cv.masts = false;
	cv.detail = .7;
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
		Q_UNUSED(pod);
		// Lift engines high on stub wings aft, smaller ones forward, and a
		// tail fin leaning out.
		const double y = side < 0 ? .4 : cv.D - .4;
		cv.Engine("pod", 0, 10, 0, y, 1.55, 7);
		cv.Wing(0, 8, 3.5, side < 0 ? y0 + .6 : y1 - .6, side, 2.2, .3, 3, in.cellFeet).piece.lift = 11;
		Canvas::Fit& fin = cv.Put("fin", "", 0, "roof", 5, side < 0 ? y0 + .9 : y1 - .9, 1, side < 0 ? y0 + .9 : y1 - .9);
		fin.piece.height = 17;
		fin.piece.size = 2.2;
		fin.piece.lean = -side * 22;
		fin.piece.style = "tipped";
		fin.trim = "accent";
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
	cv.D += cv.D % 2;			// The middle on a cell line: straight sides.
	cv.scheme = rng.Chance(.6) ? "ivory" : "pearl";
	cv.role = Canvas::RoleScience;
	cv.masts = false;
	cv.detail = 0;
	cv.flanks.clear();
	cv.tall = .9;
	cv.decks.resize(2);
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
		Q_UNUSED(wing);
		// A thin delta with a coloured tip and a strake along the nose.
		const double span = yc - 4 + .6, side_ = side > 0 ? yc + 3.6 : yc - 3.6;
		Canvas::Fit& w = cv.Wing(0, root, 1, side_, side, span, root - 5.5, 4, in.cellFeet, 3);
		w.piece.spacing = 4.0 / (root - 1);
		w.piece.style = "tipped";
		w.piece.lift = 3.2;
		w.trim = "accent";
		Canvas::Fit& strake = cv.Wing(0, cv.W - nose - 1, root - 5, side_, side, 1.8, 4, 1.6, in.cellFeet, 3);
		strake.piece.lift = 3.2;
		strake.piece.spacing = .3;
		// A tail fin on each wing root.
		const QPolygonF fin = side > 0 ? Rect(1, yc + 4, 7, yc + 5) : Rect(1, yc - 5, 7, yc - 4);
		Q_UNUSED(fin);
		Canvas::Fit& tail = cv.Put("fin", "", 0, "roof", 7, side > 0 ? yc + 3.4 : yc - 3.4, 1, side > 0 ? yc + 3.4 : yc - 3.4);
		tail.piece.height = 24;
		tail.piece.size = 3.6;
		tail.piece.lean = -side * 18;
		tail.piece.style = "tipped";
		tail.trim = "accent";
	}
	// The drive: two nozzles at the stern, a hatch between them.
	for(int side = -1; side <= 1; side += 2)
	{
		const QPolygonF nozzle = side > 0 ? Rect(0, yc + 2, 2, yc + 4) : Rect(0, yc - 4, 2, yc - 2);
		Q_UNUSED(nozzle);
		cv.Bells(0, 0, { yc + side * 2.7 }, 1.15, 2);
		cv.Bells(1, 3, { yc + side * 1.5 }, 1.1, 2);
	}
	AddLadders(cv, 0, 1, 6, yc + 1);
	// The nose drawn out to a point under the cockpit.
	Canvas::Fit& tip = cv.Put("block", "wedge", 0, "deck", cv.W - 1.2, yc - 1.35, cv.W + 3.6, yc + 1.35);
	tip.piece.height = 9;
	tip.piece.lift = .5;
	tip.piece.thick = 1.6;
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
	for(QPair<int, QRectF>& k : cv.keepClear)
		k.second.translate(m, m);
	for(Canvas::Fit& f : cv.fits)
	{
		f.piece.x += m;
		f.piece.y += m;
		if(f.piece.x2 != 0 || f.piece.y2 != 0)
		{
			f.piece.x2 += m;
			f.piece.y2 += m;
		}
	}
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
		// Nor where the style put something itself.
		const QRectF box = p.boundingRect();
		for(const Canvas::Fit& f : cv.fits)
			if(f.piece.base == "roof" && f.piece.deck == deck
					&& (box.contains(QPointF(f.piece.x, f.piece.y)) || (f.piece.kind == "block" && box.intersects(QRectF(QPointF(f.piece.x, f.piece.y), QPointF(f.piece.x2, f.piece.y2))))))
				return false;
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
			if(freeAbove(r.deck, Rect(cx - 3, cy - 3, cx + 3, cy + 3)))
			{
				const double R = qMin(3.6, qMin(r.x1 - r.x0, r.y1 - r.y0) * .3);
				cv.Stack("needle", r.deck, cx, cy, R, R * 30 + steps * 4).trim = "bands";
				++placed;
			}
		}
		else if(kind == "pinnacles")
		{
			const int up = top ? 3 : 2;
			for(const QPointF& c : { QPointF(r.x0 + 1 + k, r.y0 + 1 + k), QPointF(r.x1 - 2 - k, r.y0 + 1 + k),
					QPointF(r.x0 + 1 + k, r.y1 - 2 - k), QPointF(r.x1 - 2 - k, r.y1 - 2 - k) })
			{
				if(!freeAbove(r.deck, Rect(c.x(), c.y(), c.x() + 1, c.y() + 1)))
					continue;
				cv.Stack("needle", r.deck, c.x() + .5, c.y() + .5, .75, up * 9).trim = "bands";
				++placed;
			}
			if(top && r.x1 - r.x0 >= 10 && r.y1 - r.y0 >= 10)
			{
				// The central spire: a stone tower, then a needle.
				if(freeAbove(r.deck, Rect(cx - 2, cy - 2, cx + 2, cy + 2)))
				{
					cv.Stack("needle", r.deck, cx, cy, 2.4, 95).trim = "bands";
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
				if(freeAbove(r.deck, Rect(x, y, x + 1, y + 1)))
				{
					Canvas::Fit& m = cv.Put("mast", "mast", r.deck, "roof", x + .5, y + .5);
					m.piece.height = up * 11;
					m.piece.size = .3;
					m.tint = "#ff3a2a*";
					m.keep = true;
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
				if(!freeAbove(r.deck, stack))
					continue;
				Canvas::Fit& flue = cv.Stack("chimney", r.deck, x + .5, sy + .5, 1.3, up * 11, "accent");
				flue.trim = "bands";
				++placed;
				first = first < 0 ? x : first;
				last = x;
			}
			if(first >= 0 && last - first >= 4)
			{
				for(int i = 0; i < 3; ++i)
				{
					Canvas::Fit& pipe = cv.Put("tube", "pipe", r.deck, "roof", first + .5, std::floor(sy) + i * .7 - .2, last + .5, std::floor(sy) + i * .7 - .2);
					pipe.piece.size = .24;
					pipe.piece.lift = 2.4 + i * 1.6;
					pipe.paint = "#b5892e";
					pipe.trim = "#8a6420";
				}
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
				if(!freeAbove(r.deck, Rect(x, y, x + w, y + 2)))
					continue;
				Canvas::Fit& v = cv.Put("detail", "vents", r.deck, "roof", x, y, x + w, y + 2);
				v.piece.height = 4;
				v.paint = "bands";
				++placed;
			}
		}
		else if(kind == "plant" && r.x1 - r.x0 >= 10 && r.y1 - r.y0 >= 10)
		{
			const double in = r.x1 - r.x0 >= 16 ? 3 : 2;
			if(freeAbove(r.deck, Rect(r.x0 + in, r.y0 + in, r.x1 - in, r.y1 - in)))
			{
				Canvas::Fit& b = cv.Put("block", "plain", r.deck, "roof", r.x0 + in, r.y0 + in, r.x1 - in, r.y1 - in);
				b.piece.height = 8;
				b.piece.thick = .6;
				b.paint = "bands";
				Canvas::Fit& v = cv.Put("detail", "machinery", r.deck, "roof", r.x0 + in + 1, r.y0 + in + 1, r.x1 - in - 1, r.y1 - in - 1);
				v.piece.lift = 7.6;
				v.piece.height = 4;
				++placed;
			}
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

// An outline 'm' cells smaller: in from the sides, and with 'ends' from the
// bow and the stern too. Every side stays parallel to what it was, which the
// sloped hull between two decks needs to stay smooth. Empty when nothing
// wide enough is left.
QPolygonF InsetOutline(const QPolygonF& p, double m, bool ends)
{
	if(m <= 0)
		return p;
	QPolygonF q = p.translated(0, m).intersected(p.translated(0, -m));
	if(ends)
		q = q.intersected(p.translated(m, 0)).intersected(p.translated(-m, 0));
	if(q.isEmpty())
		return q;
	// A bow that comes to a point is cut off where it is two cells wide.
	const QRectF box = q.boundingRect();
	const double yc = p.boundingRect().center().y();
	auto half = [&](double x) {
		double h = 0;
		for(int i = 0; i < q.size(); ++i)
		{
			const QPointF a = q.at(i), b = q.at((i + 1) % q.size());
			if(qMin(a.x(), b.x()) > x || qMax(a.x(), b.x()) < x || a.x() == b.x())
				continue;
			h = qMax(h, std::fabs(a.y() + (b.y() - a.y()) * (x - a.x()) / (b.x() - a.x()) - yc));
		}
		return h;
	};
	double x0 = std::ceil(box.left() - .01), x1 = std::floor(box.right() + .01);
	while(x1 > x0 && half(x1) < 1)
		x1 -= 1;
	while(x1 > x0 && half(x0) < 1)
		x0 += 1;
	if(x1 - x0 < 4)
		return QPolygonF();
	q = q.intersected(QPolygonF(QRectF(x0, box.top() - 1, x1 - x0, box.height() + 2)));
	QPolygonF out;
	for(const QPointF& pt : q)
	{
		const QPointF c(std::round(pt.x()), yc + (pt.y() < yc ? -1 : 1) * std::round(std::fabs(pt.y() - yc)));
		if(out.isEmpty() || (out.last() - c).manhattanLength() > .5)
			out << c;
	}
	while(out.size() > 1 && (out.first() - out.last()).manhattanLength() < .5)
		out.removeLast();
	return out.size() >= 3 ? out : QPolygonF();
}

// A round outline (or a piece of a ring round 'c') 'm' cells smaller all round.
QPolygonF InsetRound(const QPolygonF& p, double m, const QPointF& middle)
{
	const QRectF box = p.boundingRect();
	const bool ring = !Inside(p, middle) && p.size() < 9;		// A piece of a ring; else round its own middle.
	const QPointF c = ring ? middle : box.center();
	double least = 1e30, most = 0;
	for(const QPointF& q : p)
	{
		const double r = std::hypot(q.x() - c.x(), q.y() - c.y());
		least = qMin(least, r);
		most = qMax(most, r);
	}
	QPolygonF out;
	for(const QPointF& q : p)
	{
		const QPointF v = q - c;
		const double r = std::hypot(v.x(), v.y());
		const double to = ring && r < (least + most) / 2 ? r + m : r - m;
		out << (r < 1e-6 ? q : c + v * (qMax(1.0, to) / r));
	}
	return out;
}

// How much of its width a ship 'k' times as long as its style's own keeps:
// the same, but a small one is wider, as its decks do not get lower.
double SmallWidth(double k)
{
	return k < .85 ? .85 * std::pow(k / .85, .7) : k;
}

// How many decks a ship 'grown' times its own size (the root of its length
// and width) gets from its own 'n': as much taller as it is longer, and more
// so the bigger it is (the user, 2026-12-27: a long ship of three decks is a
// plank). Never fewer than its own: the bridge is on the top one.
int GrownDecks(int n, double grown, double tall, double cellFeet, double deckFeet)
{
	const double cells = (cellFeet / 5) / (deckFeet / 10);
	const double feet = grown * cells;		// Against its own height.
	const double lift = feet > 1 ? qMin(1.3, std::pow(feet, .12)) * tall : 1;
	return qBound(n, int(std::round(n * feet * qMax(1.0, lift))), int(TriPlan::kMostDecksBeforeGrowing));
}

// The style drawn at its own size, scaled to the size asked for (the user,
// 2026-12-02): kx along x, ky along y, its decks to 'deckCount' (each new
// deck a copy of the one it comes from). The hull, pods, hangars and paint
// grow with it; the halls keep their width and the ladders and stairs their
// size, each kept as far from its hall as it was, so that they still meet.
void ScaleCanvas(Canvas& cv, double kx, double ky, int deckCount, bool ship, double deckRatio = 1, double cellRatio = 1)
{
	const int n = qMax(1, cv.decks.size());
	// To whole cells, the middle on a cell line.
	const int newW = qMax(4, int(std::round(cv.W * kx))), newD = ship ? qMax(4, 2 * int(std::round(cv.D * ky / 2))) : qMax(4, int(std::round(cv.D * ky)));
	if(ship)
	{
		kx = double(newW) / cv.W;
		ky = double(newD) / cv.D;
	}
	const int T = qMax(1, deckCount);
	auto src = [&](int t) { return qMin(n - 1, t * n / T); };
	auto firstAbove = [&](int d) { for(int t = 0; t < T; ++t) if(src(t) > d) return t; return T - 1; };
	auto sx = [&](double x) { return x * kx; };
	auto sy = [&](double y) { return y * ky; };
	auto poly = [&](const QPolygonF& p) {
		QPolygonF q;
		for(const QPointF& pt : p)
		{
			QPointF v(sx(pt.x()), sy(pt.y()));
			if(ship)
			{
				// On whole cells, the same on both sides of the middle: the
				// hull's edges lie where its cells end.
				const double yc = newD / 2.0;
				v = QPointF(std::round(v.x()), yc + (v.y() < yc ? -1 : 1) * std::round(std::fabs(v.y() - yc)));
			}
			if(q.isEmpty() || q.last() != v)
				q << v;
		}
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
	out.W = newW;
	out.D = newD;
	out.grown = std::sqrt(kx * ky) * cellRatio;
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
	// A tier many decks thick gets a shape of its own, not a slab's: a keel
	// sloping out from the bottom, upright sides, shoulders sloping in to the
	// tier above, with a ledge where they start.
	for(int d = 0; ship && d < n && !cv.sculpt.isEmpty(); ++d)
	{
		QList<int> of;
		for(int t = 0; t < T; ++t)
			if(src(t) == d)
				of << t;
		const int m = of.size();
		if(m < 3)
			continue;
		bool bay = false;
		for(const Canvas::Bay& b : cv.bays)
			bay = bay || b.deck == d;
		const bool round = cv.sculpt == "round", slab = cv.sculpt == "slab";
		const int keel = d == 0 || round ? qMax(1, int(std::round(m * (slab ? .15 : .34)))) : 0;
		const int crown = qMax(1, int(std::round(m * (slab ? .2 : .45))));
		const QList<QPolygonF> whole = out.decks.at(of.first()).hull;
		for(int i = 0; i < m; ++i)
		{
			DeckSpec& to = out.decks[of.at(i)];
			const int below = keel - i, above = i - (m - crown) + 1;
			if((below <= 0 && above <= 0) || (bay && i < 3))
				continue;
			for(int h = 0; h < whole.size(); ++h)
			{
				const QPolygonF& p = whole.at(h);
				if(to.solid.contains(p))
					continue;
				const QRectF box = p.boundingRect();
				const double half = qMin(box.width(), box.height()) / 2;
				// What the tier above leaves of this one's sides.
				double room = half * (slab ? .14 : round ? .3 : .36);
				if(above > 0 && d + 1 < n)
					for(const QPolygonF& u : out.decks.at(firstAbove(d)).hull)
						if(u.boundingRect().intersects(box))
							room = qMin(room, qMax(0.0, (box.height() - u.boundingRect().height()) / 2 - 1));
				const double cellsUp = cv.sculpt == "hull" ? 1 : slab ? 1 : 1.5;
				// The ledge: the shoulders start a step in.
				const double want = below > 0 ? below * cellsUp : above * cellsUp + (m >= 6 && !slab ? 1 : 0);
				const double in = std::floor(qMin(want, room));
				if(in < 1)
					continue;
				bool plain = true;		// Upright and 45 degree sides only: its ends come in too.
				for(int e = 0; e < p.size(); ++e)
				{
					const QPointF v = p.at((e + 1) % p.size()) - p.at(e);
					plain = plain && (v.x() == 0 || v.y() == 0 || std::fabs(v.x()) == std::fabs(v.y()));
				}
				const QPolygonF q = round ? InsetRound(p, in, QPointF(newW / 2.0, newD / 2.0))
						: InsetOutline(p, in, plain && whole.size() == 1 && above > 0);
				if(!q.isEmpty() && h < to.hull.size())
					to.hull[h] = q;
			}
		}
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
	// A ring round a round hull does not fit it drawn out to an oval.
	if(std::fabs(kx - ky) > .06 * qMax(kx, ky))
		for(int i = out.fits.size() - 1; i >= 0; --i)
			if(out.fits.at(i).piece.kind == "hoop")
				out.fits.removeAt(i);
	for(Canvas::Fit& f : out.fits)
	{
		const double k = qMin(kx, ky);
		PlanPiece& pc = f.piece;
		const PlanPiece was = pc;
		pc.x = sx(pc.x);
		pc.y = sy(pc.y);
		pc.x2 = sx(pc.x2);
		pc.y2 = sy(pc.y2);
		pc.size *= pc.kind == "fin" ? kx : k;
		const double high = deckRatio * T / n;		// How much taller the ship is, in feet.
		const bool wing = ship && pc.kind == "fin" && std::fabs(pc.lean) > 45;
		if(wing)
		{
			// Out as the ship is wider, up as it is taller, so that a pylon
			// still ends where its pod is.
			const double out_ = pc.height * std::sin(pc.lean * M_PI / 180) * ky * cellRatio;
			const double up = pc.height * std::cos(pc.lean * M_PI / 180) * high;
			pc.height = std::hypot(out_, up);
			pc.lean = std::atan2(out_, up) * 180 / M_PI;
		}
		else
			pc.height *= k * cellRatio;		// Feet.
		pc.thick *= k * cellRatio;
		if(ship && pc.base == "deck" && pc.kind != "hoop")
		{
			// Exactly as high as it was, in the ship's taller decks.
			const double deckH = 10 * deckRatio, z = (pc.deck * 10 + pc.lift) * high;
			pc.deck = qBound(0, int(std::floor(z / deckH)), T - 1);
			pc.lift = z - pc.deck * deckH;
			// A wing or an engine stays fast to the hull where its keel or
			// shoulders came in: its root goes in after it.
			auto inHull = [&](double x, double y) { return InsideAny(out.decks.at(pc.deck).hull, QPointF(x, y)); };
			const double mid = (pc.x + pc.x2) / 2, yc = newD / 2.0;
			if(wing && !inHull(mid, pc.y))
			{
				const double side = pc.y < yc ? 1 : -1, slope = 1 / std::tan(std::fabs(pc.lean) * M_PI / 180);
				for(int i = 1; i <= 24; ++i)
					if(inHull(mid, pc.y + side * i))
					{
						const double in = (i + .5), feet = in * 5 * cellRatio;
						pc.y += side * in;
						pc.y2 = pc.y;
						pc.lift -= feet * slope;
						pc.height += std::hypot(feet, feet * slope);
						break;
					}
			}
			// An engine block against the hull's side stays against it.
			if(pc.kind == "engine" && pc.shape != "nozzle" && std::fabs(pc.y - yc) > pc.size)
			{
				const double side = pc.y < yc ? 1 : -1, wasMid = (was.x + was.x2) / 2;
				const int wasDeck = qBound(0, was.deck + int(was.lift / 10), cv.decks.size() - 1);
				if(InsideAny(cv.decks.at(wasDeck).hull, QPointF(wasMid, was.y + side * (was.size + .25)))
						&& !inHull(mid, pc.y + side * (pc.size - .15)))
					for(double in = .25; in <= 12; in += .25)
						if(inHull(mid, pc.y + side * (pc.size - .15 + in)))
						{
							pc.y += side * in;
							pc.y2 = pc.y;
							break;
						}
			}
			if(pc.kind == "engine" && pc.shape == "nozzle" && !inHull(pc.x, pc.y))
			{
				const double way = pc.x > pc.x2 ? 1 : -1;
				for(int i = 1; i <= 16; ++i)
					if(inHull(pc.x + way * i, pc.y))
					{
						pc.x += way * (i + .5);
						break;
					}
			}
		}
		else
		{
			pc.deck = pc.base == "roof" ? lastOf(pc.deck) : firstOf(pc.deck);
			pc.lift *= pc.base == "deck" ? high : k * cellRatio;
		}
		// On the hull that is under it, where the shoulders came in.
		if(ship && pc.base == "roof")
		{
			const double mx = pc.x2 != 0 || pc.y2 != 0 ? (pc.kind == "turret" || pc.kind == "mast" ? pc.x : (pc.x + pc.x2) / 2) : pc.x;
			const double my = pc.x2 != 0 || pc.y2 != 0 ? (pc.kind == "turret" || pc.kind == "mast" ? pc.y : (pc.y + pc.y2) / 2) : pc.y;
			int at = pc.deck;
			while(at > 0 && !InsideAny(out.decks.at(at).hull, QPointF(mx, my)))
				--at;
			if(InsideAny(out.decks.at(at).hull, QPointF(mx, my)))
				pc.deck = at;
		}
	}
	for(QPair<int, QRectF>& c : out.keepClear)
		c = qMakePair(lastOf(c.first), QRectF(sx(c.second.left()), sy(c.second.top()), c.second.width() * kx, c.second.height() * ky));
	out.bandDecks.clear();
	for(int d : cv.bandDecks)
		out.bandDecks << lastOf(d);
	cv = out;
}

//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
// Dressing a design: what its style leaves plain gets surface detail, big
// forms first, then medium, then small, the same on both sides of a ship.

// The highest deck whose hull is over a point, -1 none.
int TopDeckAt(const Canvas& cv, double x, double y)
{
	for(int d = cv.decks.size() - 1; d >= 0; --d)
		if(InsideAny(cv.decks.at(d).hull, QPointF(x, y)))
			return d;
	return -1;
}

// The flat tops: per cell the highest deck, -1 off the hull, -2 taken (by a
// fitting the style put there, or a bay's flight deck).
struct RoofMap
{
	int W, D;
	QVector<int> top;
	int At(int x, int y) const { return x < 0 || y < 0 || x >= W || y >= D ? -1 : top.at(y * W + x); }
	void Take(int x0, int y0, int x1, int y1)
	{
		for(int y = qMax(0, y0); y <= qMin(D - 1, y1); ++y)
			for(int x = qMax(0, x0); x <= qMin(W - 1, x1); ++x)
				top[y * W + x] = -2;
	}
	explicit RoofMap(const Canvas& cv) : W(cv.W), D(cv.D), top(cv.W * cv.D, -1)
	{
		for(int y = 0; y < D; ++y)
			for(int x = 0; x < W; ++x)
			{
				// The whole cell on one deck: a cell at an edge is not flat.
				int t = TopDeckAt(cv, x + .5, y + .5);
				for(const QPointF& q : { QPointF(.06, .06), QPointF(.94, .06), QPointF(.06, .94), QPointF(.94, .94) })
					if(TopDeckAt(cv, x + q.x(), y + q.y()) != t)
						t = -2;
				top[y * W + x] = t;
			}
		for(const QPair<int, QRectF>& k : cv.keepClear)
			for(int y = qMax(0, int(k.second.top())); y < qMin<double>(D, k.second.bottom()); ++y)
				for(int x = qMax(0, int(k.second.left())); x < qMin<double>(W, k.second.right()); ++x)
					if(top[y * W + x] == k.first)
						top[y * W + x] = -2;
		for(const Canvas::Fit& f : cv.fits)
		{
			const PlanPiece& p = f.piece;
			if(p.base == "deck" && p.kind != "engine")
				continue;
			const double r = p.kind == "block" || p.kind == "detail" || p.kind == "flank" ? 0 : qMax(.5, p.size);
			const bool two = (p.x2 != 0 || p.y2 != 0) && p.kind != "turret" && p.kind != "mast";
			const double x2 = two ? p.x2 : p.x, y2 = two ? p.y2 : p.y;
			Take(int(std::floor(qMin(p.x, x2) - r)), int(std::floor(qMin(p.y, y2) - r)), int(std::ceil(qMax(p.x, x2) + r)) - 1,
					int(std::ceil(qMax(p.y, y2) + r)) - 1);
		}
	}
	// The biggest free rectangle on one deck within rows y0 to y1, no longer
	// than 'longest'; for a ship's middle, the same rows both sides of 'mid'.
	QRect Best(int y0, int y1, int longest, int widest, bool middle, int& deck) const
	{
		QRect best;
		double most = 0;
		for(int a = qMax(0, y0); a <= y1; ++a)
			for(int b = a; b <= qMin(y1, a + widest - 1); ++b)
			{
				if(middle && a - y0 != y1 - b)
					continue;
				int run = 0, was = -3;
				for(int x = 0; x <= W; ++x)
				{
					int t = x < W ? At(x, a) : -1;
					for(int y = a; y <= b && t >= 0; ++y)
						if(At(x, y) != t)
							t = -1;
					if(t < 0 || t != was || run >= longest)
						run = 0;
					was = t;
					if(t < 0)
						continue;
					++run;
					const int h = b - a + 1;
					const double area = run * h * (qMin(run, h) < 2 ? .4 : 1.0) + .001 * x;
					if(area > most)
					{
						most = area;
						best = QRect(QPoint(x - run + 1, a), QPoint(x, b));
						deck = t;
					}
				}
			}
		return best;
	}
};

// What the outside walls wear: every straight side of the hull at least
// 'least' cells long, on the decks asked for.
void DressWalls(Canvas& cv, const QString& shape, const QList<int>& decks, double least, double lift, double height, double out,
		double spacing, const char* style, const char* paint, double cellFeet, double skin)
{
	for(int d : decks)
	{
		if(d < 0 || d >= cv.decks.size())
			continue;
		const DeckSpec& ds = cv.decks.at(d);
		QSet<QPair<QPoint, QPoint> > done;
		// Of a deck with rooms, not what stands beside it (a dam).
		const bool beside = ds.rooms && !ds.corridors.isEmpty();
		for(const QPolygonF& poly : ds.hull)
			for(int i = 0; i < poly.size() && !(beside && ds.solid.contains(poly)); ++i)
			{
				QPointF a = poly.at(i), b = poly.at((i + 1) % poly.size());
				const QPointF v = b - a;
				const double len = std::hypot(v.x(), v.y());
				if(len < least)
					continue;
				const QPointF u = v / len;
				QPointF n(-u.y(), u.x());
				const QPointF mid = (a + b) / 2;
				if(InsideAny(QList<QPolygonF>() << poly, mid + n * .3))
				{
					// The outside to the line's left.
					std::swap(a, b);
					n = -n;
				}
				const QPointF t = (b - a) / len;
				// The stretches that are open to the outside.
				double from = -1;
				auto put = [&](double p0, double p1) {
					if(p1 - p0 < least)
						return;
					const QPointF off = n * (skin / cellFeet - .05);
					const QPointF q0 = a + t * (p0 + .6) + off, q1 = a + t * (p1 - .6) + off;
					const QPair<QPoint, QPoint> key((q0 * 4).toPoint(), (q1 * 4).toPoint());
					if(done.contains(key))
						return;
					done.insert(key);
					Canvas::Fit& f = cv.Put("flank", shape.toUtf8().constData(), d, "deck", q0.x(), q0.y(), q1.x(), q1.y());
					f.piece.lift = lift;
					f.piece.height = height;
					f.piece.thick = out;
					f.piece.spacing = spacing;
					f.piece.style = style;
					f.paint = paint;
				};
				for(double s = .5; s < len; s += .5)
				{
					// (Not at a bow's tip, where the hull behind is too thin to be drawn.)
					const bool open = !InsideAny(ds.hull, a + t * s + n * .5) && InsideAny(ds.hull, a + t * s - n * 1.6);
					if(open && from < 0)
						from = s - .5;
					if(!open && from >= 0)
					{
						put(from, s - .5);
						from = -1;
					}
				}
				if(from >= 0)
					put(from, len);
			}
	}
}

// A big ship's superstructure: tiered blocks along the middle line of its
// tops, the highest aft of the middle, and lower ones in pairs beside them:
// height where a small ship needs none.
void Citadel(Canvas& cv, Rng& rng, double cellFeet, double big)
{
	RoofMap map(cv);
	const int rows = qBound(2, int(std::round(1.4 * std::sqrt(big))), 5);
	const double feet = cv.D * cellFeet;
	for(int i = 0; i < rows + 2; ++i)
	{
		const bool middle = i < rows;
		int deck = -1;
		const int low = middle ? 0 : int(std::ceil(cv.D / 2.0 + .5));
		const int longest = qMax(8, int(cv.W * (middle ? .13 : .1))), widest = qMax(4, 2 * int(cv.D * (middle ? .1 : .05)));
		const QRect r = map.Best(low, cv.D - 1, longest, widest, middle, deck);
		if(deck < 0 || r.width() < 5 || r.height() < (middle ? 4 : 3))
			continue;
		// Room is left round it, for the detail.
		map.Take(r.left() - 1, r.top(), r.right() + 1, r.bottom());
		const double x0 = r.left() + .8, x1 = r.right() + .2, y0 = r.top() + .8, y1 = r.bottom() + .2;
		const double aft = 1 - std::fabs((x0 + x1) / 2 / cv.W - .4);		// The highest a little aft.
		const double height = qBound(8.0, qMin(feet * (middle ? .11 : .06), (y1 - y0) * cellFeet * 1.1) * aft * rng.Range(.8, 1.15), 160.0);
		auto put = [&](double a, double b) {
			Canvas::Fit& f = cv.Put("block", rng.Chance(.7) || !middle ? "stepped" : "wedge", deck, "roof", x0, a, x1, b);
			f.piece.height = height;
			f.piece.style = "lit";
			if(!middle)
				f.paint = "bands";
		};
		put(y0, y1);
		if(!middle)
		{
			map.Take(r.left() - 1, cv.D - 1 - r.bottom(), r.right() + 1, cv.D - 1 - r.top());
			cv.fits.last().piece.shape = "stepped";
			put(cv.D - y1, cv.D - y0);
			cv.fits.last().piece.shape = "stepped";
		}
	}
}

// A ship: its sides, then its tops from the biggest free place down, the
// middle line first and then each side with its twin.
void DressShip(Canvas& cv, Rng& rng, double cellFeet, double skin, QStringList& log)
{
	const int before = cv.fits.size();
	const int decks = cv.decks.size();
	const double yc = cv.D / 2.0;
	// How big it is against its style's own size: a big ship gets more of
	// everything, and bigger, but not as much bigger as it is: small things
	// on it are what tells its size.
	const double big = qMax(1.0, cv.grown), up = std::pow(big, .55);
	if(big > 1.7 && cv.detail > 0)
		Citadel(cv, rng, cellFeet, big);
	if(!cv.flanks.isEmpty())
	{
		QList<int> on;
		for(int d = 0; d < decks; ++d)
			if(decks <= 5)
				on << d;
			// Upright sides only: on a sloping one they would sink in.
			else if(d % qMax(3, decks / 7) == 1 && d + 1 < decks && cv.decks.at(d).hull == cv.decks.at(d + 1).hull)
				on << d;
		if(cv.flanks == "trench" && decks > 1)
		{
			// A trench on the deck under the widest, plates on the others.
			DressWalls(cv, "trench", { decks > 2 ? 1 : 0 }, 5, 2.6, 5, 1.6, 2, "", "hull", cellFeet, skin);
			on.removeAll(decks > 2 ? 1 : 0);
			DressWalls(cv, "plates", on, 6, 1.5, 6.4, .8, 3.4, "", "hull", cellFeet, skin);
		}
		else
			DressWalls(cv, cv.flanks, on, 4, cv.flanks == "windows" ? 3.5 : cv.flanks == "ribs" ? .4 : 1.6,
					cv.flanks == "windows" ? 4.5 : cv.flanks == "ribs" ? 9 : 6.2, cv.flanks == "ribs" ? 1.9 : cv.flanks == "windows" ? .22 : .8,
					cv.flanks == "ribs" ? 2.4 : 3.2, "", "hull", cellFeet, skin);
	}
	RoofMap map(cv);
	const int places = qRound(7 * cv.detail * qMin(4.5, std::pow(big, .9)));
	const int mostGuns = 4 + qRound(2 * (up - 1));
	int guns = 0, masts = 0;
	for(int i = 0; i < places; ++i)
	{
		const bool middle = i % 2 == 0;
		int deck = -1;
		const int low = middle ? 0 : int(std::ceil(yc + .5));
		QRect r = map.Best(low, cv.D - 1, qRound((middle ? 9 : 8) * up), qRound((middle ? 8 : 5) * up), middle, deck);
		if(r.isEmpty() || deck < 0 || r.width() < 2 || r.height() < (middle ? 2 : 1))
			continue;
		map.Take(r.left(), r.top(), r.right(), r.bottom());
		if(!middle)
			map.Take(r.left(), cv.D - 1 - r.bottom(), r.right(), cv.D - 1 - r.top());
		const double x0 = r.left() + .35, x1 = r.right() + .65, y0 = r.top() + .3, y1 = r.bottom() + .7;
		const double w = x1 - x0, h = y1 - y0, mx = (x0 + x1) / 2, my = (y0 + y1) / 2;
		const bool fore = mx > cv.W * .5;
		const double pick = rng.Next();
		// One thing on this place, and its twin.
		auto both = [&](const std::function<void(double, int)>& make) {
			make(my, 1);
			if(!middle)
				make(cv.D - my, -1);
		};
		if(cv.role == Canvas::RoleWar && qMin(w, h) >= 1.6 && guns < mostGuns && (pick < .62 || guns == 0))
		{
			++guns;
			const double size = qMin(qMin(w * .3, h * .46), qMin(cv.W * .035, (middle ? 2.1 : 1.3) * up));
			const char* shape = size > 1.3 ? (rng.Chance(.5) ? "triple" : "twin") : size > .8 ? "twin" : "pdc";
			both([&](double y, int) {
				Canvas::Fit& f = cv.Put("turret", shape, deck, "roof", mx - (fore ? 1 : -1) * size * .5, y, mx + (fore ? 9 : -9), y);
				f.piece.size = size;
				f.piece.lift = -.2;
				f.piece.lean = 5;
			});
			continue;
		}
		if(cv.masts && middle && masts < 1 && w >= 3 && !fore)
		{
			// The mast group: a mast, or a dish, on a small house.
			++masts;
			Canvas::Fit& b = cv.Put("block", "stepped", deck, "roof", mx - qMin(2.2, w / 2), my - qMin(1.5, h / 2), mx + qMin(2.2, w / 2), my + qMin(1.5, h / 2));
			b.piece.height = 7 * up;
			b.piece.style = "lit";
			const char* shape = cv.role == Canvas::RoleScience ? "dish" : rng.Chance(.6) ? "mast" : "radome";
			Canvas::Fit& m = cv.Put("mast", shape, deck, "roof", mx - .3, my);
			m.piece.lift = 7 * up - .4;
			m.piece.size = (QLatin1String(shape) == QLatin1String("mast") ? .2 : 1.0) * up;
			m.piece.height = (QLatin1String(shape) == QLatin1String("mast") ? 17 : 5) * up;
			Canvas::Fit& a = cv.Put("mast", "array", deck, "roof", mx + 1.3, my);
			a.piece.lift = 3.6 * up;
			a.piece.height = 12 * up;
			continue;
		}
		const char* shape = pick < .42 || (pick < .8 && r.width() < 4) ? "machinery" : pick < .86 ? "plates" : "vents";
		both([&](double y, int) {
			Canvas::Fit& f = cv.Put("detail", shape, deck, "roof", x0, y - h / 2, x1, y + h / 2);
			f.piece.height = (QLatin1String(shape) == QLatin1String("machinery") ? 2.6 : QLatin1String(shape) == QLatin1String("plates") ? .7 : 1.1) * up;
		});
	}
	log << QString("Fitted with %1 parts, %2 of them surface detail.").arg(cv.fits.size()).arg(cv.fits.size() - before);
}

// A building: a parapet round every roof (battlements on a castle, a cornice
// with dentils on the older looks), pilasters or fins between the windows,
// neon as thin tubes along the edges, plant and aerials on the roofs.
void DressBuilding(Canvas& cv, Rng& rng, const QString& look, double cellFeet, double skin, QStringList& log)
{
	const int before = cv.fits.size();
	const bool castle = look.startsWith("Fantasy"), garden = look.startsWith("Solarpunk");
	const bool old = look.startsWith("Art_Deco") || look.startsWith("Gothic") || look.startsWith("Steampunk");
	const bool clean = look.startsWith("Minimalist") || garden;
	QList<int> roomed;
	for(int d = 0; d < cv.decks.size(); ++d)
		if(cv.decks.at(d).rooms && !cv.decks.at(d).corridors.isEmpty())
			roomed << d;
	// The walls whose top is a roof's edge: a parapet on each.
	Canvas edge = cv;
	edge.fits.clear();
	DressWalls(edge, castle ? "ribs" : "cornice", roomed, 2, 8.2, castle ? 6 : 3.4, old ? 1.7 : 1.1, old ? .7 : 1.4, old && !castle ? "dentils" : "",
			"bands", cellFeet, skin);
	for(Canvas::Fit& f : edge.fits)
	{
		const QPointF a(f.piece.x, f.piece.y), b(f.piece.x2, f.piece.y2), t = (b - a) / qMax(1e-6, std::hypot(b.x() - a.x(), b.y() - a.y()));
		const QPointF in(t.y(), -t.x()), m = (a + b) / 2 + in * 1.0;		// The line's right: into the building.
		if(f.piece.deck + 1 < cv.decks.size() && InsideAny(cv.decks.at(f.piece.deck + 1).hull, m))
			continue;
		// Out to the corners, where the next one meets it.
		const QPointF a2 = a - t * .85, b2 = b + t * .85;
		if(castle)
		{
			const QPointF off = in * .45;
			Canvas::Fit& w = cv.Put("merlons", "square", f.piece.deck, "roof", a2.x() + off.x(), a2.y() + off.y(), b2.x() + off.x(), b2.y() + off.y());
			w.piece.height = 6;
			w.piece.style = "corbelled";
			w.piece.spacing = 1.3;
			w.keep = true;
			continue;
		}
		f.piece.x = a2.x();
		f.piece.y = a2.y();
		f.piece.x2 = b2.x();
		f.piece.y2 = b2.y();
		f.keep = true;
		f.trim = old ? "accent" : "bands";
		if(clean)
			f.piece.height = 2.8;
		cv.fits << f;
		if(cv.neonEdge)
		{
			Canvas::Fit n = f;
			n.piece.lift = 7.2;
			n.piece.height = .55;
			n.piece.thick = 1.3;
			n.piece.shape = "plates";
			n.piece.spacing = 400;
			n.paint = rng.Chance(.5) ? "neon" : "neon2";
			n.trim = n.paint;
			cv.fits << n;
		}
	}
	// Between the windows.
	if(old || look.startsWith("Brutalist") || look.startsWith("Corporate") || look.startsWith("Industrial"))
		DressWalls(cv, "ribs", roomed, 4, old ? .1 : .4, old ? 9.8 : 7.6, old ? 1.1 : 1.6, 3, "", old ? "bands" : "hull", cellFeet, skin);
	if(!garden && !castle)
	{
		// The roofs' plant: what the look has not put there.
		RoofMap map(cv);
		for(int i = 0; i < 4; ++i)
		{
			int deck = -1;
			const QRect q = map.Best(0, cv.D - 1, 6, 5, false, deck);
			if(q.width() < 3 || q.height() < 3 || deck < 0)
				break;
			map.Take(q.left() - 1, q.top() - 1, q.right() + 1, q.bottom() + 1);
			const bool aerial = i == 0 && !old;
			Canvas::Fit& f = cv.Put("detail", clean ? "vents" : rng.Chance(.65) ? "machinery" : "vents", deck, "roof", q.left() + .8, q.top() + .8,
					q.right() + .2, q.bottom() + .2);
			f.piece.height = clean ? 2.4 : 5;
			if(aerial)
			{
				Canvas::Fit& a = cv.Put("mast", rng.Chance(.5) ? "dish" : "array", deck, "roof", q.right() + .6, q.bottom() + .6, q.right() + 5, q.bottom() - 4);
				a.piece.size = .8;
			}
		}
	}
	log << QString("Fitted with %1 parts, %2 of them surface detail.").arg(cv.fits.size()).arg(cv.fits.size() - before);
}

// A ship's paints: a quiet hull, a second tone of it, dark metal, one strong
// colour used sparingly, and the light of its drives.
struct Livery { const char* key; const char* hull; const char* second; const char* trim; const char* accent; const char* glow; const char* lights; };
const Livery kLiveries[] = {
	{ "fleet",     "#8d949c", "#6f7781", "#3c4148", "#c4622d", "#7fc4ff", "#ffe9b8" },
	{ "ivory",     "#c9c6bc", "#a5a298", "#4a4a4c", "#8e2b2b", "#8fd0ff", "#ffe2a6" },
	{ "slate",     "#5f6b78", "#48525d", "#2b3038", "#d9a441", "#9fdcff", "#ffe9c4" },
	{ "destroyer", "#a9adb0", "#8f9498", "#55595d", "#6d7276", "#a8d8ff", "#fff1cf" },
	{ "pearl",     "#b9c2c9", "#9aa6b0", "#56616b", "#3f6ea5", "#58aaff", "#fff0c8" },
	{ "hauler",    "#8a7f6d", "#6b6355", "#3d3a35", "#d08a2a", "#ffb56a", "#ffe2a0" },
	{ "colony",    "#b7b2a4", "#8f9a86", "#4b4e49", "#4f7f5b", "#8fe0ff", "#ffe6b0" },
	{ "navy",      "#51606b", "#6f8291", "#2c343b", "#b8c4cc", "#7fd0ff", "#ffe9c4" },
	{ "rocket",    "#c8c9c6", "#b23a2c", "#4b4e52", "#b23a2c", "#ffb27a", "#ffe9b8" },
	{ "ember",     "#2b2d30", "#3f4246", "#17191b", "#c54e09", "#8fe6ff", "#c4f2e4" },
	{ "cobalt",    "#46608c", "#777b80", "#33363a", "#d6c832", "#9fdcff", "#ffe9c4" },
	{ "olive",     "#6a6f5c", "#54594a", "#33362f", "#c9a53a", "#9fd6ff", "#ffe9b8" },
};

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
		add("building", "skyscraper", "Skyscraper", "A tower of 20 floors and more, or two, on a base: stepped in, a tall core "
				"between lower slabs, or cut at the corners. A lift, piers up its walls and big media screens.", "office_block",
				"Cyberpunk_Neon-noir", StyleSkyscraper);
		add("building", "retail", "Retail block", "Three or four floors of shops: shop windows under an arcade or awnings, "
				"a corner tower or a roof terrace, media screens over the street.", "shop", "Cozy_neon", StyleRetail);
		add("building", "shop", "Small business", "A shop, a bar or a bank on a small plot, one to three floors, with an "
				"awning over its windows and a media screen for a sign.", "shop", "Cozy_neon", StyleShop);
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
		add("ship", "corvette", "Assault corvette", "A long, flat-topped hull with a blunt prow and drooping armour "
				"skirts, a vehicle bay in its belly, the bridge amidships and a hood over the drives.", "military_frigate", "",
				StyleCorvette);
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
			{ "tailsitter", "slab" }, { "expanse", "slab" }, { "corvette", "slab" }, { "carrier", "stargate" }, { "lance", "upright" }, { "twin", "desks" },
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
	bool			open = false;	// Open to the bridge below: no door.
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
	int					weaponBays = -1;	// How many (PlanGenSettings::weaponBays).
	int					ftlDrives = -1;		// How many (PlanGenSettings::ftlDrives).
	QString				bridge;				// Its layout (PlanGenSettings::bridge).
	bool				bridgeTall = false;	// PlanGenSettings::bridgeTall.
	int					openRooms = 0;		// "Open to Deck Below" rooms made.
	int					unarmed = 0;		// Weapon bays and drives asked for that found no room.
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
			// Only the outlines a cell is near are asked about it.
			QList<QRectF> boxes;
			for(const QPolygonF& p : polys)
				boxes << p.boundingRect().adjusted(-.1, -.1, .1, .1);
			const QList<QPolygonF> all = polys;
			for(int cy = 0; cy < plan.Depth(); ++cy)
				for(int cx = 0; cx < plan.Width(); ++cx)
				{
					QList<QPolygonF> polys;
					for(int i = 0; i < all.size(); ++i)
						if(boxes.at(i).left() <= cx + 1 && boxes.at(i).right() >= cx && boxes.at(i).top() <= cy + 1 && boxes.at(i).bottom() >= cy)
							polys << all.at(i);
					if(polys.isEmpty())
						continue;		// (No hull is what a new plan has.)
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
	// The cells, deck by deck, that a part's body reaches into the rooms'
	// height of (an engine's root, a sponson, a block against a tower).
	QVector<QSet<QPoint> > PieceCells(const PlanPiece& p) const
	{
		QVector<QSet<QPoint> > cells(plan.Decks());
		// (A hoop goes round the outside: its box would be the whole ship.)
		if((p.base != "deck" && p.base != "roof") || p.kind == "hoop")
			return cells;
		if(p.kind == "flank")
		{
			// What a wall wears is thin and lies along it: only the cells that
			// its line runs through the middle of (scaling can leave it inside).
			const QPointF a(p.x, p.y), b(p.x2, p.y2);
			const int n = qMax(1, int(std::hypot(b.x() - a.x(), b.y() - a.y()) * 4));
			for(int i = 0; i <= n && p.deck >= 0 && p.deck < plan.Decks(); ++i)
			{
				const QPointF q = a + (b - a) * (double(i) / n);
				const QPoint c(int(std::floor(q.x())), int(std::floor(q.y())));
				const double fx = q.x() - c.x(), fy = q.y() - c.y();
				if(qMin(fx, 1 - fx) > .2 && qMin(fy, 1 - fy) > .2 && Whole(p.deck, c))
					cells[p.deck].insert(c);
			}
			return cells;
		}
		const double stand = plan.DeckFloor(p.base == "roof" ? p.deck + 1 : p.deck);
		PieceFaces pf = MakePiece(plan, p, stand, 2);
		pf.Still();
		const QPointF o = plan.Corner(0, 0);
		const double some = .6;
		for(AuScFaceList* list : { &pf.structure, &pf.trim, &pf.glass, &pf.crystal, &pf.light })
			for(const AuScFaceList& solid : SplitSolids(*list))
			{
				AuPoint lo(1e30, 1e30, 1e30), hi(-1e30, -1e30, -1e30);
				for(const AuScFace* face : solid)
					for(int v = 0; v < face->VertexCount(); ++v)
					{
						const AuPoint q = face->Vertex(v);
						lo = AuPoint(qMin(lo.x, q.x), qMin(lo.y, q.y), qMin(lo.z, q.z));
						hi = AuPoint(qMax(hi.x, q.x), qMax(hi.y, q.y), qMax(hi.z, q.z));
					}
				// (What a part on a roof has under it stops above the rooms:
				// KeepOutOfRooms in planbuild.cpp.)
				const double low = p.base == "roof" ? qMax<double>(lo.z, stand) : lo.z;
				const int cx0 = qMax(0, int(std::floor((lo.x + some - o.x()) / plan.cellFeet)));
				const int cx1 = qMin(plan.Width() - 1, int(std::floor((hi.x - some - o.x()) / plan.cellFeet)));
				const int cy0 = qMax(0, int(std::floor((lo.y + some - o.y()) / plan.cellFeet)));
				const int cy1 = qMin(plan.Depth() - 1, int(std::floor((hi.y - some - o.y()) / plan.cellFeet)));
				for(int d = 0; d < plan.Decks(); ++d)
				{
					if(plan.DeckFloor(d) + plan.deckFeet - plan.floorFeet / 2 < low + some || plan.DeckFloor(d) + plan.floorFeet / 2 > hi.z - some)
						continue;
					for(int cy = cy0; cy <= cy1; ++cy)
						for(int cx = cx0; cx <= cx1; ++cx)
							cells[d].insert(QPoint(cx, cy));
				}
			}
		return cells;
	}

	// The cells the style's fittings reach into: no rooms there. After Hull.
	QVector<QSet<QPoint> > fitted, engines;
	void FittedCells()
	{
		fitted.resize(plan.Decks());
		engines.resize(plan.Decks());
		if(building)
			return;
		for(const Canvas::Fit& f : cv.fits)
		{
			PlanPiece p = f.piece;
			if(p.x2 != 0 || p.y2 != 0)
			{
				p.x2 += kMargin;
				p.y2 += kMargin;
			}
			p.x += kMargin;
			p.y += kMargin;
			p.paint = p.trim = 0;
			p.tint = -1;
			const QVector<QSet<QPoint> > in = PieceCells(p);
			for(int d = 0; d < in.size(); ++d)
			{
				fitted[d] |= in.at(d);
				if(p.kind == "engine" || (p.kind == "fin" && p.base == "deck"))		// (A wing holds an engine.)
					engines[d] |= in.at(d);
			}
		}
	}

	// Every set of ladders on halls joined to the others, and a hall beside
	// every bay, whatever scaling did to the style's corridors: where the
	// halls there are do not join them, a new one takes the shortest way
	// through the hull. 'joints' are the cells that must stay (PruneHalls).
	QVector<QSet<QPoint> > joints;
	void JoinHalls()
	{
		const int decks = plan.Decks();
		joints.resize(decks);
		if(building)
			return;
		// The shortest way from one set of cells to another over cells that
		// 'may' take; empty when there is none.
		auto way = [&](const QSet<QPoint>& from, const QSet<QPoint>& to, const std::function<bool(const QPoint&)>& may) {
			QHash<QPoint, QPoint> back;
			QList<QPoint> todo = from.values();
			std::sort(todo.begin(), todo.end(), [](const QPoint& a, const QPoint& b) { return a.y() != b.y() ? a.y() < b.y() : a.x() < b.x(); });
			for(const QPoint& q : todo)
				back.insert(q, q);
			for(int i = 0; i < todo.size(); ++i)
			{
				if(to.contains(todo.at(i)))
				{
					QList<QPoint> path;
					for(QPoint q = todo.at(i);; q = back.value(q))
					{
						path << q;
						if(back.value(q) == q)
							return path;
					}
				}
				for(const QPoint& st : kSteps)
				{
					const QPoint q = todo.at(i) + st;
					if(!back.contains(q) && (to.contains(q) || may(q)))
					{
						back.insert(q, todo.at(i));
						todo << q;
					}
				}
			}
			return QList<QPoint>();
		};
		auto lay = [&](int d, const QList<QPoint>& path) {
			for(const QPoint& q : path)
			{
				joints[d].insert(q);
				corridor[d].insert(q);
			}
		};
		QVector<int> group(cv.cores.size());
		for(int i = 0; i < group.size(); ++i)
			group[i] = i;
		int made = 0;
		for(int pass = 0; pass < 2; ++pass)		// The halls there are, then new ones.
			for(int d = 0; d < decks; ++d)
			{
				if(!cv.decks.at(d).rooms)
					continue;
				for(bool again = true; again;)
				{
					again = false;
					QMap<int, QSet<QPoint> > at;
					for(int i = 0; i < group.size(); ++i)
						if(d >= cv.cores.at(i).deckLo && d <= cv.cores.at(i).deckHi)
							for(const QPoint& q : CoreCells(cv.cores.at(i)))
								if(core.at(d).contains(q))
									at[group.at(i)].insert(q);
					if(at.size() < 2)
						break;
					const int a = at.firstKey();
					for(auto it = std::next(at.constBegin()); it != at.constEnd() && !again; ++it)
					{
						const QList<QPoint> path = way(at.value(a), it.value(), [&](const QPoint& q) {
							return corridor.at(d).contains(q) || (pass == 1 && Whole(d, q) && !solid.at(d).contains(q) && !bay.at(d).contains(q)
									&& !BySlope(d, q));
						});
						if(path.isEmpty())
							continue;
						lay(d, path);
						made += pass;
						const int b = it.key();
						for(int& g : group)
							g = g == b ? a : g;
						again = true;
					}
				}
			}
		for(const Canvas::Bay& by : bays)
		{
			const int d = by.deck;
			if(d >= decks)
				continue;
			QSet<QPoint> beside, halls;
			bool has = false;
			for(int y = by.cells.top(); y <= by.cells.bottom(); ++y)
				for(int x = by.cells.left(); x <= by.cells.right(); ++x)
					for(const QPoint& st : kSteps)
					{
						const QPoint q = G(x, y) + st;
						if(bay.at(d).contains(q))
							continue;
						has = has || (corridor.at(d).contains(q) && !core.at(d).contains(q));
						if(Whole(d, q) && !solid.at(d).contains(q) && !BySlope(d, q) && !core.at(d).contains(q))
							beside.insert(q);
					}
			if(has)
				continue;
			halls = corridor.at(d) - bay.at(d);
			const QList<QPoint> path = way(beside, halls, [&](const QPoint& q) {
				return Whole(d, q) && !solid.at(d).contains(q) && !bay.at(d).contains(q) && !BySlope(d, q);
			});
			lay(d, path);
			made += path.isEmpty() ? 0 : 1;
		}
		if(made)
			log << QString("%1 hall(s) added to join the ladders and the vehicle bays.").arg(made);
	}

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
			for(int d = by.deck; d < qMin(decks, by.deck + by.high); ++d)
				for(int y = by.cells.top(); y <= by.cells.bottom(); ++y)
					for(int x = by.cells.left(); x <= by.cells.right(); ++x)
						bay[d].insert(G(x, y));
		for(int d = 0; d < decks; ++d)
		{
			corridor[d] -= solid.at(d);
			corridor[d] -= bay.at(d);
			corridor[d] -= engines.at(d);		// (JoinHalls mends what that cuts.)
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
		JoinHalls();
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
	// the same cells of every deck it passes, with a door onto the hall of
	// each, as near the ladders as it can be. The game runs the car straight
	// up and down. Where it stops is settled once the rooms are placed
	// (LiftStops). Of the places it can be, the one that reaches the most
	// halls; 'lo' to 'hi' come back as the decks it runs between.
	struct Shaft { int room, lo, hi; };
	QList<Shaft> shafts;
	int liftCore = 0;		// The core the lift goes beside.
	bool PlaceLift(int& lo, int& hi, int number)
	{
		QPointF aim(plan.Width() / 2.0, plan.Depth() / 2.0);
		if(!cv.cores.isEmpty())
			aim = QPointF(G(cv.cores.at(liftCore).x, cv.cores.at(liftCore).y)) + QPointF(.5, .5);
		const QPoint quad[4] = { QPoint(0, 0), QPoint(1, 0), QPoint(0, 1), QPoint(1, 1) };
		// The door from one of its cells onto a hall (not the ladders).
		auto doorAt = [&](int d, const QPoint& at, QPoint& from, QPoint& onto) {
			for(int i = 0; i < 4; ++i)
				for(int sd = 0; sd < 4; ++sd)
				{
					const QPoint p = at + quad[i], h = p + kSteps[sd];
					if(QRect(at, QSize(2, 2)).contains(h) || !corridor.at(d).contains(h) || core.at(d).contains(h))
						continue;
					from = p;
					onto = h;
					return true;
				}
			return false;
		};
		QVector<char> halls(plan.Decks(), 0);
		for(int d = lo; d <= hi; ++d)
			halls[d] = corridor.at(d).size() > core.at(d).size();
		QPoint best(-1, -1);
		int most = 2, bestLo = 0, bestHi = 0;
		double bestDist = 1e30;
		for(int cy = 0; cy + 1 < plan.Depth(); ++cy)
			for(int cx = 0; cx + 1 < plan.Width(); ++cx)
			{
				const QPoint at(cx, cy);
				const double dist = std::hypot(cx + 1 - aim.x(), cy + 1 - aim.y());
				if(building && dist > 12)
					continue;		// Another tower's.
				int from = -1, last = -1, served = 0;
				for(int d = lo; d <= hi + 1; ++d)
				{
					bool fits = d <= hi, door = false;
					for(int i = 0; i < 4 && fits; ++i)
					{
						const QPoint p = at + quad[i];
						fits = Whole(d, p) && !corridor.at(d).contains(p) && !solid.at(d).contains(p)
								&& !bay.at(d).contains(p) && !lift.at(d).contains(p) && !BySlope(d, p);
					}
					QPoint a, b;
					if(fits && halls.at(d))
						fits = door = doorAt(d, at, a, b);
					if(fits)
					{
						if(door)
						{
							from = from < 0 ? d : from;
							last = d;
							++served;
						}
						continue;
					}
					if(served > most || (served == most && best.x() >= 0 && dist < bestDist))
					{
						most = served;
						best = at;
						bestDist = dist;
						bestLo = from;
						bestHi = last;
					}
					from = last = -1;
					served = 0;
				}
			}
		if(best.x() < 0)
			return false;
		lo = bestLo;
		hi = bestHi;
		PlanRoom shaft;
		shaft.type = "Turbo Lift";
		shaft.label = QString("Turbo Lift %1").arg(number);
		shaft.colour = RoomColour("Turbo Lift");
		if(plan.ceilingFeet > 0)
			shaft.carFeet = plan.ceilingFeet;		// (Its lowest stop may be in a bay's full height.)
		const int room = plan.rooms.size();
		plan.rooms << shaft;
		shafts << Shaft{ room, lo, hi };
		for(int d = lo; d <= hi; ++d)
		{
			for(const QPoint& q : quad)
			{
				lift[d].insert(best + q);
				for(int k = 0; k < 4; ++k)
					plan.SetRoom(TriRef(d, best.x() + q.x(), best.y() + q.y(), k), room);
			}
			QPoint a, b;
			if(!halls.at(d) || !doorAt(d, best, a, b))
				continue;
			liftDoor[d] << a << b;
			PlanDoor door;
			door.deck = d;
			door.cx = a.x();
			door.cy = a.y();
			door.side = SideTowards(a, b);
			door.row = doorRow++;
			plan.doors << door;
		}
		return true;
	}

	void Lifts()
	{
		const int decks = cv.decks.size();
		lift.resize(decks);
		liftDoor.resize(decks);
		QList<int> roomed;
		for(int d = 0; d < decks; ++d)
			if(cv.decks.at(d).rooms && !corridor.at(d).isEmpty())
				roomed << d;
		if(roomed.size() < 3)
			return;
		int lo = roomed.first(), hi = roomed.last();
		if(!PlaceLift(lo, hi, 1))
		{
			log << "No place for a turbolift on the same cells of three decks or more, beside the halls.";
			return;
		}
		if(building)
		{
			// Each tower its own.
			for(liftCore = 1; liftCore < cv.cores.size(); ++liftCore)
			{
				int from = roomed.first(), to = roomed.last();
				PlaceLift(from, to, shafts.size() + 1);
			}
			liftCore = 0;
			return;
		}
		// The decks it does not reach: another, from where it ends.
		int above = hi, top = roomed.last(), below = lo, bottom = roomed.first();
		if(top - above >= 2)
			PlaceLift(above, top, shafts.size() + 1);
		if(below - bottom >= 2)
			PlaceLift(bottom, below, shafts.size() + 1);
	}

	// Decks with something to visit: a room off the halls, a bay, a way out.
	bool Visited(int d) const
	{
		for(const Region& r : regions.value(d))
			if(r.alive && r.room >= 0)
				return true;
		for(const Canvas::Bay& by : bays)
			if(by.deck == d)
				return true;
		for(const Canvas::Passage& pa : cv.passages)
			if(pa.deck == d)
				return true;
		return d == 0 && cv.hasEntrance;
	}

	// A lift stops only where there is something to visit (the user,
	// 2026-12-28), and where one lift hands over to the next. A stop less is
	// a door less; the shaft goes no further than its last stops. A blueprint
	// with a lift of 30 stops or more does not read back.
	void LiftStops()
	{
		const int decks = corridor.size(), most = 29;
		stopHere.fill(0, decks);
		QVector<char> want(decks, 0);
		for(int d = 0; d < decks; ++d)
			want[d] = Visited(d);
		for(int i = 1; i < shafts.size(); ++i)
			for(int d = shafts.at(i).lo; d <= shafts.at(i).hi; ++d)
				if(want.at(d) && !(d >= shafts.first().lo && d <= shafts.first().hi))
				{
					// Where it meets the first one.
					want[shafts.at(i).lo > shafts.first().lo ? shafts.at(i).lo : shafts.at(i).hi] = 1;
					break;
				}
		for(const Shaft& sh : shafts)
		{
			auto doorOf = [&](int d) {
				for(int i = 0; i < plan.doors.size(); ++i)
				{
					const PlanDoor& p = plan.doors.at(i);
					if(p.deck == d && plan.Room(TriRef(d, p.cx, p.cy, p.side)) == sh.room)
						return i;
				}
				return -1;
			};
			QList<int> stops;
			for(int d = sh.lo; d <= sh.hi; ++d)
				if(want.at(d) && doorOf(d) >= 0)
					stops << d;
			while(stops.size() > most)
			{
				// (Not the ends, nor a bay.) The deck with the fewest rooms.
				int least = 1, rooms = 1 << 20;
				for(int i = 1; i + 1 < stops.size(); ++i)
				{
					int n = 0;
					for(const Region& r : regions.value(stops.at(i)))
						n += r.alive && r.room >= 0 ? 1 : 0;
					for(const Canvas::Bay& by : bays)
						n += by.deck == stops.at(i) ? 100 : 0;
					if(n < rooms)
					{
						rooms = n;
						least = i;
					}
				}
				stops.removeAt(least);
			}
			if(stops.size() < 2)
				stops.clear();
			for(int d = sh.lo; d <= sh.hi; ++d)
			{
				if(stops.contains(d))
				{
					stopHere[d] = 1;
					continue;
				}
				const int i = doorOf(d);
				if(i >= 0)
				{
					const QPoint cell(plan.doors.at(i).cx, plan.doors.at(i).cy);
					plan.doors.removeAt(i);
					const int at = liftDoor.at(d).indexOf(cell);
					if(at >= 0)
					{
						liftDoor[d].removeAt(at + 1);
						liftDoor[d].removeAt(at);
					}
				}
				if(!stops.isEmpty() && d > stops.first() && d < stops.last())
					continue;
				for(const QPoint& p : QList<QPoint>(lift.at(d).values()))
					if(plan.CellRoom(d, p.x(), p.y()) == sh.room)
					{
						lift[d].remove(p);
						for(int k = 0; k < 4; ++k)
							plan.SetRoom(TriRef(d, p.x(), p.y(), k), -1);
					}
			}
			if(!stops.isEmpty())
				log << QString("A turbolift from deck %1 to deck %2, with %3 stop(s): the decks with something to visit.")
						.arg(stops.first() + 1).arg(stops.last() + 1).arg(stops.size());
		}
	}
	QVector<char> stopHere;

	// The decks a core's ladders climb between: a ship's one shaft goes no
	// further than the rooms do.
	int CoreLo(const Core& c) const
	{
		if(building || cv.cores.size() != 1)
			return c.deckLo;
		int d = c.deckLo;
		while(d < c.deckHi && !Visited(d))
			++d;
		return d;
	}
	int CoreHi(const Core& c) const
	{
		const int top = qMin(c.deckHi, cv.decks.size() - 1);
		if(building || cv.cores.size() != 1)
			return top;
		int d = top;
		while(d > c.deckLo && !Visited(d))
			--d;
		return d;
	}

	// The cell of a core's ladder: the same on every deck, of its two the one
	// that is a room on all of them.
	QPoint LadderCell(const Core& c) const
	{
		const QPoint a = G(c.x, c.y), b = c.alongX ? G(c.x + 1, c.y) : G(c.x, c.y + 1);
		const int lo = CoreLo(c), hi = CoreHi(c);
		for(const QPoint& p : { a, b })
		{
			bool all = true;
			for(int d = lo; d <= hi && all; ++d)
				all = plan.CellRoom(d, p.x(), p.y()) >= 0;
			if(all)
				return p;
		}
		return a;
	}

	// The halls of a ship named for what is on their deck, which is what a
	// lift stop and the signs then say (the user, 2026-12-28).
	void NameHalls()
	{
		static const QList<QPair<QString, QStringList> > zones = {
			{ "Bridge", { "Bridge" } }, { "Engineering", { "Engine Room" } }, { "Hangar", { "Vehicle Bay" } },
			{ "Crew", { "Stateroom", "Officer Cabin", "Crew Cabin" } }, { "Troop", { "Barracks" } }, { "Weapons", { "Weapon Bay" } },
			{ "Medical", { "Sick Bay" } }, { "Transporter", { "Transporter Room" } }, { "Cargo", { "Hold" } }, { "Galley", { "Galley" } } };
		QMap<int, QSet<int> > has;		// Hall -> zones, 100 for a way out.
		QMap<int, int> deckOf;
		for(int d = 0; d < plan.Decks(); ++d)
			for(const QPoint& p : corridor.at(d))
			{
				const int r = plan.CellRoom(d, p.x(), p.y());
				if(r >= 0 && plan.rooms.at(r).type == "Hall" && !plan.rooms.at(r).label.startsWith("Ladder Shaft"))
					deckOf.insert(r, d);
			}
		for(const PlanDoor& door : plan.doors)
		{
			const TriRef a(door.deck, door.cx, door.cy, door.side);
			const int ra = plan.Room(a), rb = plan.Room(plan.Across(a, 0));
			for(int side = 0; side < 2; ++side)
			{
				const int hall = side ? rb : ra, other = side ? ra : rb;
				if(!deckOf.contains(hall))
					continue;
				if(other < 0)
					has[hall].insert(100);
				else
					for(int z = 0; z < zones.size(); ++z)
						if(zones.at(z).second.contains(plan.rooms.at(other).type))
							has[hall].insert(z);
			}
		}
		QMap<int, QString> name;
		QHash<QString, int> count, used;
		for(auto it = deckOf.constBegin(); it != deckOf.constEnd(); ++it)
		{
			QList<int> z = has.value(it.key()).values();
			std::sort(z.begin(), z.end());
			QString n = "Passage";
			if(z.size() == 1 && z.first() == 100)
				n = "Airlock Deck";
			else if(!z.isEmpty())
				n = (z.size() > 1 && z.at(1) < 100 ? QString("%1 and %2 Deck").arg(zones.at(z.at(0)).first, zones.at(z.at(1)).first)
						: QString("%1 Deck").arg(zones.at(z.at(0)).first));
			name.insert(it.key(), n);
			++count[n];
		}
		// Of several alike, number one is the lowest.
		QList<int> halls = deckOf.keys();
		std::sort(halls.begin(), halls.end(), [&](int a, int b) { return deckOf.value(a) != deckOf.value(b) ? deckOf.value(a) < deckOf.value(b) : a < b; });
		for(int r : halls)
		{
			const QString n = name.value(r);
			plan.rooms[r].label = count.value(n) > 1 ? QString("%1 %2").arg(n).arg(++used[n]) : n;
		}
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
			// (The same as 'floor', quick to look along: a big ship has a
			// hundred decks of a hundred thousand cells.)
			const int W = plan.Width(), D = plan.Depth();
			QVector<char> open(W * D, 0);
			for(const QPoint& p : floor)
				open[p.y() * W + p.x()] = 1;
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
					while(q.x() >= 0 && q.y() >= 0 && q.x() < W && q.y() < D && open.at(q.y() * W + q.x()))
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
							|| plan.CellRoom(d, q.x(), q.y()) >= 0 || NearCutSide(d, q) || fitted.value(d).contains(q)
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

	// The cells joined to 'from' over shared edges, within 'in'.
	static QSet<QPoint> Joined(const QSet<QPoint>& from, const QSet<QPoint>& in)
	{
		QSet<QPoint> seen;
		QList<QPoint> todo;
		for(const QPoint& p : from)
			if(in.contains(p))
			{
				seen.insert(p);
				todo << p;
			}
		while(!todo.isEmpty())
		{
			const QPoint p = todo.takeLast();
			for(const QPoint& st : kSteps)
				if(in.contains(p + st) && !seen.contains(p + st))
				{
					seen.insert(p + st);
					todo << p + st;
				}
		}
		return seen;
	}

	// The cells of the biggest box in a room, one at least three cells wide and
	// long: a strip has no room for desks and tables.
	static int BoxIn(const QList<QPoint>& cells)
	{
		const QSet<QPoint> in(cells.begin(), cells.end());
		int best = 0;
		for(const QPoint& p : cells)
		{
			int w = 1 << 20;
			for(int h = 1; w >= 3 && in.contains(p + QPoint(0, h - 1)); ++h)
			{
				int row = 0;
				while(row < w && in.contains(p + QPoint(row, h - 1)))
					++row;
				w = row;
				if(w >= 3 && h >= 3)
					best = qMax(best, w * h);
			}
		}
		return best;
	}

	// A place for the bridge on a deck: one solid block of about 'want' cells,
	// forward and in the middle, out of the floor for rooms and the hall
	// between it. Bridges that took only the floor went round the hall as a
	// ring, their stations in a strip of it (the user found them cramped,
	// 2026-12-28). The hall keeps what the ladders, the lift, the bays and the
	// passages need. Returns the block's cells, none for no place.
	// The floor of a deck that a room could take: free, or hall that may go;
	// 'hold' is the hall that has to stay reached.
	QSet<QPoint> OpenFloor(int d, QSet<QPoint>& hold) const
	{
		hold = core.value(d) | joints.value(d);
		for(int i = 1; i < liftDoor.value(d).size(); i += 2)
			hold.insert(liftDoor.at(d).at(i));
		const QSet<QPoint>& hall = corridor.at(d);
		for(const QPoint& p : hall)
			for(const QPoint& st : kSteps)
				if(bay.at(d).contains(p + st))
					hold.insert(p);
		for(const Canvas::Passage& pa : cv.passages)
			if(pa.deck == d)
				for(QPoint c = G(pa.from.x(), pa.from.y()); hall.contains(c); c += pa.step)
					hold.insert(c);
		QSet<QPoint> open;
		for(const Region& r : regions.at(d))
			if(r.alive && r.room < 0)
				for(const QPoint& p : r.cells)
					open.insert(p);
		for(const QPoint& p : hall)
			if(!hold.contains(p))
				open.insert(p);
		return open;
	}

	// How many cells wide the view fore is from a block: rows that reach the
	// hull's side over free floor (ReachOut takes that too).
	int ViewFore(int d, const QRect& block) const
	{
		QSet<QPoint> hold;
		const QSet<QPoint> open = OpenFloor(d, hold);
		int rows = 0;
		for(int y = block.top(); y <= block.bottom(); ++y)
		{
			int x = block.right();
			while(x < block.right() + 2)
			{
				const QPoint q(x + 1, y);
				if(!open.contains(q) || !Whole(d, q) || corridor.at(d).contains(q) || solid.at(d).contains(q) || NearCutSide(d, q) || fitted.value(d).contains(q)
						|| (d + 1 < plan.Decks() && HasHull(d + 1) && !Whole(d + 1, q) && (cv.decks.at(d + 1).rooms || 2 * HullCells(d + 1) < HullCells(d))))
					break;
				++x;
			}
			rows += OuterWall(d, QPoint(x, y), TRI_E) ? 1 : 0;
		}
		return rows;
	}

	// 'up': the decks above it that have to be free there too.
	QRect BridgeBlock(int d, int want, int up = 0) const
	{
		QList<QSet<QPoint> > holds;
		QSet<QPoint> open;
		for(int u = 0; u <= up; ++u)
		{
			if(d + u >= regions.size() || corridor.value(d + u).isEmpty())
				return QRect();
			QSet<QPoint> hold;
			const QSet<QPoint> here = OpenFloor(d + u, hold);
			open = u ? open & here : here;
			holds << hold;
		}
		const QSet<QPoint>& hall = corridor.at(d);
		if(open.isEmpty())
			return QRect();
		const int W = plan.Width(), D = plan.Depth();
		QVector<int> sum((W + 1) * (D + 1), 0), halls((W + 1) * (D + 1), 0);
		for(int y = 0; y < D; ++y)
			for(int x = 0; x < W; ++x)
			{
				const QPoint p(x, y);
				const int i = (y + 1) * (W + 1) + x + 1;
				sum[i] = sum.at(i - 1) + sum.at(i - W - 1) - sum.at(i - W - 2) + (open.contains(p) ? 1 : 0);
				halls[i] = halls.at(i - 1) + halls.at(i - W - 1) - halls.at(i - W - 2) + (hall.contains(p) ? 1 : 0);
			}
		auto in = [W](const QVector<int>& s, int x, int y, int w, int h) {
			return s.at((y + h) * (W + 1) + x + w) - s.at(y * (W + 1) + x + w) - s.at((y + h) * (W + 1) + x) + s.at(y * (W + 1) + x);
		};
		double middle = 0;
		for(const QPoint& p : open)
			middle += p.y() + .5;
		middle /= open.size();
		// A great ship's large one deeper: the rows and rings are as deep as wide.
		const bool grand = HullLength() > 600;
		struct Try { double score; QRect rect; };
		QList<Try> tries;
		for(double part = 1; part > .2 && tries.isEmpty(); part *= .85)
		{
			const double area = want * part;
			// Wider than long, for the curve of desks, but not a strip.
			for(int h = qMax(2, int(std::sqrt(area / 1.5))); h <= int(std::ceil(std::sqrt(area * 2.2))); ++h)
			{
				const int w = qMax(2, int(std::ceil(area / h)));
				for(int y = 0; y + h <= D; ++y)
					for(int x = 0; x + w <= W; ++x)
						if(in(sum, x, y, w, h) == w * h)
							tries << Try{ (x + w) * 4.0 - std::fabs(y + h / 2.0 - middle) * 7 - in(halls, x, y, w, h) * .5
									- (grand ? qMax(0.0, double(h) / w - 1.6) * 12 : 0),
									QRect(x, y, w, h) };
			}
		}
		std::sort(tries.begin(), tries.end(), [](const Try& a, const Try& b) {
			return a.score != b.score ? a.score > b.score : a.rect.x() != b.rect.x() ? a.rect.x() > b.rect.x()
					: a.rect.y() != b.rect.y() ? a.rect.y() < b.rect.y() : a.rect.height() < b.rect.height();
		});
		// Of the best, the one that cuts the least off from the ladders, and
		// that a hall can reach.
		QRect best;
		double top = -1e30;
		for(int i = 0; i < qMin(60, tries.size()); ++i)
		{
			const QRect& rc = tries.at(i).rect;
			bool all = true;
			int lost = 0;
			for(int u = 0; u <= up; ++u)
			{
				QSet<QPoint> rest = corridor.at(d + u);
				for(int y = rc.top(); y <= rc.bottom(); ++y)
					for(int x = rc.left(); x <= rc.right(); ++x)
						rest.remove(QPoint(x, y));
				const QSet<QPoint> reached = core.at(d + u).isEmpty() ? rest : Joined(core.at(d + u), rest);
				for(const QPoint& p : holds.at(u))
					all = all && (!corridor.at(d + u).contains(p) || reached.contains(p));
				lost += rest.size() - reached.size();
			}
			const double score = tries.at(i).score - lost * .7 - (all ? 0 : 1e6);
			if(score > top)
			{
				top = score;
				best = rc;
			}
		}
		return top < -5e5 ? QRect() : best;
	}

	// Gives the block to a region (the bridge's), and mends the rest of the
	// deck: the hall runs on to the block where they do not touch, hall cut off
	// from the ladders goes, and the other rooms get a door on what is left.
	// Which region it is; -1 when it cannot be reached.
	int TakeBlock(int d, const QRect& block)
	{
		QSet<QPoint> mine;
		for(int y = block.top(); y <= block.bottom(); ++y)
			for(int x = block.left(); x <= block.right(); ++x)
				mine.insert(QPoint(x, y));
		QSet<QPoint> rest = corridor.at(d);
		rest.subtract(mine);
		const QSet<QPoint> hall = core.at(d).isEmpty() ? rest : Joined(core.at(d), rest);
		if(hall.isEmpty() || hallRoom.at(d) < 0)
			return -1;
		QSet<QPoint> open = rest;
		int index = -1;
		for(int i = 0; i < regions.at(d).size(); ++i)
		{
			const Region& r = regions.at(d).at(i);
			if(!r.alive || r.room >= 0)
				continue;
			if(index < 0)
				index = i;
			for(const QPoint& p : r.cells)
				if(!mine.contains(p))
					open.insert(p);
		}
		if(index < 0)
			return -1;
		// The shortest way from the hall to the block (none where they touch).
		QHash<QPoint, QPoint> from;
		QList<QPoint> todo = hall.values();
		std::sort(todo.begin(), todo.end(), [&](const QPoint& a, const QPoint& b) {
			const int da = std::abs(2 * a.y() - 2 * block.center().y()), db = std::abs(2 * b.y() - 2 * block.center().y());
			return da != db ? da < db : a.y() != b.y() ? a.y() < b.y() : a.x() > b.x();
		});
		for(const QPoint& p : todo)
			from.insert(p, p);
		// (Not from a ladder's own cells, where there is other hall.)
		QPoint end(-1, -1);
		int side = 0;
		for(int pass = 0; pass < 2 && end.x() < 0; ++pass)
			for(int i = 0; i < todo.size() && end.x() < 0; ++i)
			{
				const QPoint p = todo.at(i);
				if(pass == 0 && core.at(d).contains(p))
					continue;
				for(int k = 0; k < 4 && end.x() < 0; ++k)
				{
					const QPoint q = p + kSteps[k];
					if(mine.contains(q))
					{
						end = p;
						side = k;
					}
					else if(open.contains(q) && !from.contains(q))
					{
						from.insert(q, p);
						todo << q;
					}
				}
			}
		if(end.x() < 0)
			return -1;
		QSet<QPoint> now = hall;
		for(QPoint p = end; !now.contains(p); p = from.value(p))
			now.insert(p);
		for(const QPoint& p : corridor.at(d))
			if(!now.contains(p))
				for(int k = 0; k < 4; ++k)
					plan.SetRoom(TriRef(d, p.x(), p.y(), k), -1);
		for(const QPoint& p : now)
			if(!corridor.at(d).contains(p))
				for(int k = 0; k < 4; ++k)
					plan.SetRoom(TriRef(d, p.x(), p.y(), k), hallRoom.at(d));
		corridor[d] = now;
		Region& r = regions[d][index];
		// What the region had beside the block stays floor for the others.
		QSet<QPoint> loose;
		for(const QPoint& p : r.cells)
			if(!mine.contains(p) && !now.contains(p))
				loose.insert(p);
		r.cells = mine.values();
		std::sort(r.cells.begin(), r.cells.end(), [](const QPoint& a, const QPoint& b) {
			return a.y() != b.y() ? a.y() < b.y() : a.x() < b.x();
		});
		r.door = end + kSteps[side];
		r.doorSide = (side + 2) % 4;
		QList<Region> more;
		auto mend = [&](Region& o, const QSet<QPoint>& cells) {
			QList<QPoint> sorted = cells.values();
			std::sort(sorted.begin(), sorted.end(), [&](const QPoint& a, const QPoint& b) {
				const int da = (a - o.door).manhattanLength(), db = (b - o.door).manhattanLength();
				return da != db ? da < db : a.y() != b.y() ? a.y() < b.y() : a.x() < b.x();
			});
			for(const QPoint& p : sorted)
				for(int k = 0; k < 4; ++k)
					if(now.contains(p + kSteps[k]) && !core.at(d).contains(p + kSteps[k]))
					{
						o.door = p;
						o.doorSide = k;
						o.cells.clear();
						const QSet<QPoint> joined = Joined(QSet<QPoint>() << p, cells);
						for(const QPoint& q : sorted)
							if(joined.contains(q))
								o.cells << q;
						return true;
					}
			return false;
		};
		for(int i = 0; i < regions.at(d).size(); ++i)
		{
			Region& o = regions[d][i];
			if(i == index || !o.alive || o.room >= 0)
				continue;
			QSet<QPoint> cells;
			for(const QPoint& p : o.cells)
				if(!mine.contains(p) && !now.contains(p))
					cells.insert(p);
			if(cells.size() < 4 || !mend(o, cells))
			{
				o.alive = false;
				o.cells.clear();
			}
		}
		if(loose.size() >= 6)
		{
			Region o;
			o.door = *loose.constBegin();
			if(mend(o, loose))
				regions[d] << o;
		}
		return index;
	}

	// Ships, volume first: the rooms the crew and the template need, each
	// of about the size it needs, in the regions that suit it; the other
	// regions stay empty hull, volume for the ship's systems.
	QStringList NameShipRoomsForVolume(const QString& purpose)
	{
		const ShipTemplate* t = FindTemplate(purpose);
		const double cellArea = plan.cellFeet * plan.cellFeet;
		auto cells = [&](double sqft) { return qMax(4, int(std::ceil(sqft / cellArea))); };
		int barracks = 0;
		bool sick = false, transporter = false, galley = false;
		BerthSpec berths;
		if(t)
		{
			berths = t->berths;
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
		struct Need { QString type; int cells; int place; };	// place: 0 top deck forward, 1 low aft, 2 low, 3 high, 4 any.
		QList<Need> needs;
		// A small craft: under 600 whole cells of hull.
		int whole = 0;
		for(int d = 0; d < plan.Decks(); ++d)
			for(int cy = 0; cy < plan.Depth(); ++cy)
				for(int cx = 0; cx < plan.Width(); ++cx)
					whole += Whole(d, QPoint(cx, cy)) ? 1 : 0;
		const bool small = whole < 600;
		// Every station but the transporter's and the medic's is on it, in one
		// curve round the captain with the hologram tables inside it (the user
		// found the bridges cramped, 2026-12-28): the tables and the walks take
		// about 700 sq ft, each station 130. A small craft's is from 350 sq ft.
		const int gunners = TurretsWanted(), seats = BridgeStations(purpose, sick).size() + (small ? 0 : gunners);
		// A great ship's is larger: from 600 ft on with its length, up to 1.3
		// times (the user, 2026-12-29: a corvette of 1600 ft had a small ship's).
		const double grand = small ? 1 : qBound(1.0, .75 + HullLength() / 2400, 1.3);
		needs << Need{ "Bridge", small ? qBound(cells(350), cells(290 + 70.0 * seats), cells(1000))
				: qBound(cells(1000), cells((700 + 130.0 * seats) * grand), cells(3400 * grand)), 0 };
		needs << Need{ "Engine Room", cells(225), 1 };
		// The berths before the rooms that are nice to have: the crew must
		// sleep somewhere.
		needs << Need{ "Stateroom", cells(225), 3 };
		// The transporter's console and about six pads; a small craft's its
		// console and two. Before the cabins: it is how the crew comes aboard.
		if(transporter)
			needs << Need{ "Transporter Room", cells(small ? 160 : 400), 4 };
		// Berths: a cabin for two officers, one for four of the crew or
		// passengers, a barracks for eight troops (the berths need about 4 ft
		// by 4 ft each and a walk round them).
		for(int i = 0; i < (berths.officer + 1) / 2; ++i)
			needs << Need{ "Officer Cabin", cells(150), 3 };
		// (The gunners' beds after the rooms below: a cabin more where there is
		// still a place, else one more in a cabin, FurnishRooms.)
		const bool withTroops = berths.troop > 0;
		for(int i = 0; i < (berths.crew + berths.passenger + 3) / 4; ++i)
			needs << Need{ "Crew Cabin", cells(225), 4 };
		const int troopRooms = withTroops ? (berths.troop + 7) / 8 : barracks;
		for(int i = 0; i < troopRooms; ++i)
			needs << Need{ "Barracks", cells(375), 2 };
		if(sick)
			needs << Need{ "Sick Bay", cells(small ? 160 : 300), 4 };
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
		// The crew's rooms together by the bridge (the user, 2026-12-27), one
		// deck down where there is one, on the halls that lead to the ladders
		// and the turbolift; only the engine room and the troops are elsewhere.
		int crewDeck = -1;
		QPointF crewAt;
		// The beds a cabin holds, as the build lays them out (4 ft apart, in
		// its biggest box of whole cells: FurnishDesign in generate.cpp).
		auto beds = [&](const Region& r) {
			const QSet<QPoint> in(r.cells.begin(), r.cells.end());
			int most = 0;
			for(const QPoint& a : r.cells)
			{
				int w = 1 << 20;
				for(int h = 1; in.contains(a + QPoint(0, h - 1)); ++h)
				{
					int row = 0;
					while(row < w && in.contains(a + QPoint(row, h - 1)))
						++row;
					w = row;
					most = qMax(most, qMax(1, int((w * plan.cellFeet - 6.2) / 4)) * qMax(1, int((h * plan.cellFeet - 6.2) / 4)));
				}
			}
			return most;
		};
		int crewBeds = 0, moreCabins = 0;
		// More cabins at the end while the crew has too few beds.
		auto next = [&](int i) {
			if(i + 1 == needs.size() && crewBeds < berths.crew + berths.passenger + (withTroops ? 0 : gunners) && !spare.isEmpty() && moreCabins < 30)
			{
				++moreCabins;
				needs << Need{ "Crew Cabin", cells(225), 4 };
			}
			return i + 1;
		};
		for(int at = 0; at < needs.size(); at = next(at))
		{
			const Need n = needs.at(at);
			int best = -1;
			double top = -1e30;
			if(n.type == "Bridge")
			{
				// The highest deck with room for most of it, else where it is
				// biggest of the top three.
				int deck = -1;
				QRect block;
				int tall = 0;		// Decks above it that are open to it.
				// The clear view comes first: taller only where it keeps one,
				// unless a tall one was asked for whatever it sees.
				int view = -1;
				const int most = building ? 0 : qMin(BridgeLayoutDecks(bridge) - 1, topDeck);
				for(int d = topDeck; most > 0 && d >= qMax(0, topDeck - 2) && view < 0; --d)
				{
					const QRect b = d < regions.size() && !corridor.value(d).isEmpty() ? BridgeBlock(d, n.cells) : QRect();
					if(b.width() * b.height() >= n.cells * .5)
						view = ViewFore(d, b);
				}
				for(int up = most; up >= 0 && deck < 0; --up)
				{
					for(int d = topDeck - up; d >= qMax(0, topDeck - up - 2); --d)
					{
						if(d >= regions.size() || corridor.value(d).isEmpty())
							continue;
						const QRect b = BridgeBlock(d, n.cells, up);
						if(b.width() * b.height() > block.width() * block.height())
						{
							block = b;
							deck = d;
						}
						if(block.width() * block.height() >= n.cells * .5)
							break;
					}
					tall = up;
					// A tall one has to have the room for its layout, and the
					// width: a ring of seats takes more than two rows do.
					const double across = bridge == "throne" ? 23 : bridge == "oval" || bridge == "lookout" ? 21 : 0;
					if(up > 0 && deck >= 0 && (block.height() * plan.cellFeet < across || block.width() * block.height() < qMin<double>(n.cells * .6, cells(850)) || (!bridgeTall && ViewFore(deck, block) < qMin(4, view))))
					{
						block = QRect();
						deck = -1;
					}
				}
				// Not where a room beside the hall has as much in one piece.
				int asIs = 0, whole = 0;
				for(const Free& f : spare)
					if(f.deck >= topDeck - 2)
					{
						const QList<QPoint>& cells = regions.at(f.deck).at(f.index).cells;
						asIs = qMax(asIs, qMin(n.cells, BoxIn(cells)));
						whole = qMax(whole, qMin(n.cells, cells.size()));
					}
				const int area = block.width() * block.height();
				const int index = deck < 0 || area < 4 || (area < n.cells * .7 && asIs >= area)
						|| (area < n.cells * .4 && whole >= 2 * area) ? -1 : TakeBlock(deck, block);
				if(index >= 0)
				{
					for(int up = 1; up <= tall; ++up)
					{
						const int above = TakeBlock(deck + up, block);
						if(above < 0)
							break;
						Region& r = regions[deck + up][above];
						r.open = true;
						PaintRegion(deck + up, r, AddRoom("Open to Deck Below", ++openRooms));
						log << QString("The bridge is %1 decks high.").arg(up + 1);
						if(up > 1)
							log.removeAt(log.size() - 2);
					}
					spare.clear();
					for(int d = 0; d < regions.size(); ++d)
						for(int i = 0; i < regions.at(d).size(); ++i)
							if(regions.at(d).at(i).alive && regions.at(d).at(i).room < 0 && !(d == deck && i == index))
								spare << Free{ d, i };
					ReachOut(deck, regions[deck][index]);
					PaintRegion(deck, regions[deck][index], AddRoom(n.type, ++counts[n.type]));
					crewDeck = deck;
					for(const Free& f : spare)
						if(f.deck < deck && (crewDeck == deck || f.deck > crewDeck))
							crewDeck = f.deck;
					crewAt = regions.at(deck).at(index).Centre();
					continue;
				}
			}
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
				if(crewDeck >= 0 && n.place >= 3)
				{
					const QPointF off = c - crewAt;
					v = (r.cells.size() >= n.cells ? 1000 : 1000.0 * r.cells.size() / n.cells)
							- std::hypot(off.x(), off.y()) * plan.cellFeet * .8 - std::abs(d - crewDeck) * 220;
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
				if(n.type == "Sick Bay" || n.type == "Transporter Room" || n.type == "Galley")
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
			if(n.type == "Crew Cabin")
				crewBeds += beds(r);
			if(n.type == "Bridge")
			{
				crewDeck = fr.deck;
				for(const Free& f : spare)
					if(f.deck < fr.deck && (crewDeck == fr.deck || f.deck > crewDeck))
						crewDeck = f.deck;
				crewAt = r.Centre();
			}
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

	// Stations placed by hand, as the add_station tool does: in the rooms of
	// that type, else in the biggest other rooms. How many found a place.
	int Seat(const QString& type, const QStringList& roomTypes, int count, int perRoom)
	{
		int placed = 0;
		for(const QString& want : roomTypes)
			for(int i = 0; i < plan.rooms.size() && placed < count; ++i)
			{
				if(plan.rooms.at(i).type != want)
					continue;
				QJsonObject o;
				o["type"] = type;
				o["room"] = plan.rooms.at(i).label;
				o["count"] = qMin(perRoom, count - placed);
				const int before = plan.stations.size();
				RunPlanTool(plan, "add_station", o);
				placed += plan.stations.size() - before;
			}
		return placed;
	}

	// The stations of a ship's bridge, in the order they get their places from
	// the middle outwards: all the template's but the transporter's (its room
	// has the pads) and a sick bay's medic (its station is the surgery unit),
	// with a fire control station for each weapon bay and an engineer for each
	// FTL drive asked for (the user, 2026-12-27 and 28).
	QStringList BridgeStations(const QString& purpose, bool sick) const
	{
		const ShipTemplate* t = FindTemplate(purpose);
		QMap<QString, int> count;
		if(t)
			for(const StationSpec& st : t->stations)
				count[st.type] += qMax(1, st.count);
		count["helm"] = qMax(1, count.value("helm"));
		count.remove("transporter");
		if(sick)
			count.remove("medic");
		count["engineer"] = qMax(1, ftlDrives);
		if(weaponBay != 1)
			count.remove("firecontrol");
		else if(weaponBays >= 0)
			count["firecontrol"] = weaponBays;
		// Weapons need sensors to aim them.
		if(count.value("firecontrol") > 0)
			count["sensor"] = qMax(1, count.value("sensor"));
		for(const QString& out : plan.leaveOut)
			count.remove(out);
		QStringList list;
		for(const char* type : { "command", "helm", "navigator", "sensor", "shield", "firecontrol", "engineer", "medic", "powerrelay" })
			for(int i = 0; i < count.value(type); ++i)
				list << type;
		return list;
	}

	// The biggest box of whole cells of a room, and its deck.
	QRect RoomBox(int room, int& deck) const
	{
		QRect best;
		for(int d = 0; d < plan.Decks(); ++d)
			for(int y = 0; y < plan.Depth(); ++y)
				for(int x = 0; x < plan.Width(); ++x)
				{
					int w = 1 << 20;
					for(int h = 1; plan.CellRoom(d, x, y + h - 1) == room && w > 0; ++h)
					{
						int row = 0;
						while(row < w && plan.CellRoom(d, x + row, y + h - 1) == room)
							++row;
						w = row;
						if(w * h > best.width() * best.height())
						{
							best = QRect(x, y, w, h);
							deck = d;
						}
					}
				}
		return best;
	}

	// The bridge: its stations as the build lays desks out, and the hologram
	// tables (star map and sensors) inside their curve, as big as leaves a way
	// round them, all placed as by hand so that each can be moved, changed or
	// taken away. The stations it has no room for go in the engine room.
	static QString BridgeLayoutText(const QString& key)
	{
		return key == "round" ? "in the round" : key == "platform" ? "with the captain on a platform" : key == "walkway" ? "along a command walkway"
				: key == "oval" ? "in an oval with a viewscreen" : key == "throne" ? "round a throne on a dais" : key == "tiers" ? "in rising rows"
				: "round a table, looking out";
	}
	void FurnishBridge(const QString& purpose)
	{
		int room = -1, deck = 0;
		bool sick = false;
		for(int i = 0; i < plan.rooms.size(); ++i)
		{
			if(plan.rooms.at(i).type == "Bridge" && room < 0)
				room = i;
			sick = sick || plan.rooms.at(i).type == "Sick Bay";
		}
		const QRect cells = room < 0 ? QRect() : RoomBox(room, deck);
		if(cells.isEmpty())
			return;
		QStringList types = BridgeStations(purpose, sick);
		// Its numbers for the weapon bays, in order, whether or not they fit.
		QList<PlanStation> stations;
		int bay = plan.NextWeaponBay();
		for(const QString& type : types)
		{
			PlanStation st;
			st.type = type;
			st.bay = type == "firecontrol" ? bay++ : 0;
			stations << st;
		}
		const int asked = stations.size();
		int tables = 0;
		double size = 0;
		bool shaped = false;
		if(!bridge.isEmpty())
		{
			QString why;
			shaped = ArrangeBridge(plan, room, bridge, stations, &why);
			if(!shaped)
				log << QString("The bridge is in rows: for the layout asked for, %1.").arg(why);
		}
		if(!shaped)
			RowBridge(plan, room, stations, &tables, &size);
		QMap<QString, int> elsewhere;
		for(const PlanStation& st : stations)
			if(st.type != "command")
				++elsewhere[st.type];
		int out = 0;
		for(QMap<QString, int>::const_iterator it = elsewhere.constBegin(); it != elsewhere.constEnd(); ++it)
			out += Seat(it.key(), QStringList() << "Bridge" << "Engine Room", it.value(), it.value());
		log << QString("The bridge: %1 of %2 stations%3.").arg(asked - stations.size()).arg(asked)
				.arg(shaped ? QString(", %1").arg(BridgeLayoutText(bridge))
				: tables == 2 ? QString(", tables for the star map and the sensors (%1 ft)").arg(size)
				: tables == 1 ? QString(", a table for the star map (%1 ft)").arg(size) : QString());
		// No table in the middle: one where the room has a free place.
		const double most = qMin(5.0, plan.HoloMostFeet(deck, "table"));
		if(tables == 0)
			for(double sz = 5; sz >= 3 && plan.holos.isEmpty(); sz -= .5)
			{
				QJsonObject o;
				o["room"] = plan.rooms.at(room).label;
				o["kind"] = "nav";
				o["size"] = sz;
				if(sz <= most && RunPlanTool(plan, "add_hologram", o).ok)
					log << QString("A table for the star map (%1 ft) stands to the side.").arg(sz);
			}
		if(out)
			log << QString("%1 station(s) are in the engine room, as the bridge is too small for them.").arg(out);
	}

	// The bridge's stations and tables, the kinds of the FTL drives, and an
	// emitter on the hull for each weapon bay asked for (the user, 2026-12-27).
	void Arm(const QString& purpose)
	{
		FurnishBridge(purpose);
		QList<int> engineers, numbers;
		for(int i = 0; i < plan.stations.size(); ++i)
			if(plan.stations.at(i).type == "engineer")
				engineers << i;
			else if(plan.stations.at(i).type == "firecontrol")
				numbers << plan.stations.at(i).bay;
		if(ftlDrives >= 2)
		{
			// The game takes one wormhole drive and one warp drive, not two of
			// a kind: the second is of the other kind.
			if(engineers.size() == 2)
				plan.stations[engineers.at(1)].module = int(FtlDriveModule(plan.ftlDrive.startsWith("warp") ? "wormhole-p" : "warp9"));
			unarmed += qMax(0, ftlDrives - engineers.size());
			log << (engineers.size() < ftlDrives ? QString("Only %1 of the %2 FTL drives found room for its engineer.").arg(engineers.size()).arg(ftlDrives)
					: QString("Two FTL drives, each with an engineer of its own: a wormhole drive and a warp drive (the game takes one of each)."));
		}
		if(weaponBay == 1 && weaponBays > numbers.size())
		{
			unarmed += weaponBays - numbers.size();
			log << QString("Only %1 of the %2 weapon bays found room for a fire control station.").arg(numbers.size()).arg(weaponBays);
		}
		Emitters(numbers);
	}

	// The hull's cells and what is fitted on it, in layers of a deck's height:
	// for looking along rays from a place on the hull.
	struct Sky
	{
		int W = 0, D = 0, N = 0, over = 0, L = 0;
		QVector<char> full, hull;
		QSet<int> covered;		// Hull with something standing on it.
		QSet<int> kept;			// Of it, what is more than surface detail.
		int At(int x, int y, int z) const { return x >= 0 && y >= 0 && z >= 0 && x < W && y < D && z < L ? (z * D + y) * W + x : -1; }
		bool Solid(int x, int y, int z) const { const int i = At(x, y, z); return i >= 0 && full.at(i); }
	};

	void FillSky(Sky& sky) const
	{
		const int W = sky.W = plan.Width(), D = sky.D = plan.Depth(), N = sky.N = plan.Decks();
		const double cell = plan.cellFeet, deck = plan.deckFeet;
		// Layers of a deck's height, some above and below for what stands out.
		const int over = sky.over = 2 + qMin(30, int(std::ceil(N * .6)));
		const int L = sky.L = N + 2 * over;
		QVector<char>& full = sky.full;
		full.fill(0, W * D * L);
		auto at = [&](int x, int y, int z) { return sky.At(x, y, z); };
		for(int d = 0; d < N; ++d)
			for(int cy = 0; cy < D; ++cy)
				for(int cx = 0; cx < W; ++cx)
					for(int k = 0; k < 4; ++k)
						if(plan.Hull(TriRef(d, cx, cy, k)))
							full[at(cx, cy, d + over)] = 1;
		sky.hull = full;
		QSet<int>& covered = sky.covered;
		bool detail = false;
		auto fillBox = [&](double x0, double y0, double z0, double x1, double y1, double z1) {
			for(int z = int(std::floor(z0 / deck)) + over; z <= int(std::ceil(z1 / deck)) - 1 + over; ++z)
				for(int y = int(std::floor(y0)); y <= int(std::ceil(y1)) - 1; ++y)
					for(int x = int(std::floor(x0)); x <= int(std::ceil(x1)) - 1; ++x)
					{
						const int i = at(x, y, z);
						if(i < 0)
							continue;
						covered.insert(i);
						if(!detail)
							sky.kept.insert(i);
						if(z1 - z0 > deck * .35)
							full[i] = 1;
					}
		};
		for(const PlanPiece& p : plan.pieces)
		{
			const double base = (p.base == "roof" ? p.deck + 1 : p.deck) * deck + p.lift;
			const bool two = (p.x2 != 0 || p.y2 != 0) && p.kind != "turret" && p.kind != "mast";
			const double x2 = two ? p.x2 : p.x, y2 = two ? p.y2 : p.y;
			const double r = p.kind == "block" || p.kind == "detail" || p.kind == "flank" ? 0 : qMax(.3, p.size);
			if(p.kind == "flank")
				continue;		// Flat on the wall.
			detail = p.kind == "detail";
			if(p.kind == "fin")
			{
				const double reach = p.height * std::sin(p.lean * M_PI / 180) / cell, up = p.height * std::cos(p.lean * M_PI / 180);
				// Out from its root, a step at a time.
				for(int i = 0; i <= 12; ++i)
					fillBox(qMin(p.x, x2), p.y - reach * i / 12 - .2, base + up * i / 12 - deck * .2, qMax(p.x, x2), p.y - reach * i / 12 + .2,
							base + up * i / 12 + deck * .2);
				continue;
			}
			if(p.kind == "engine" || p.kind == "tube")
				fillBox(qMin(p.x, x2) - .1, qMin(p.y, y2) - r, base - r * cell, qMax(p.x, x2) + .1, qMax(p.y, y2) + r, base + r * cell);
			else if(p.base == "under")
				fillBox(p.x - r, p.y - r, p.deck * deck - r * cell * 1.6, p.x + r, p.y + r, p.deck * deck);
			else
				fillBox(qMin(p.x, x2) - r, qMin(p.y, y2) - r, base, qMax(p.x, x2) + r, qMax(p.y, y2) + r,
						base + qMax(1.0, p.height > 0 ? p.height : r * cell));
		}
	}

	// Turrets that work in the game (the user, 2026-12-29), a few by the ship's
	// size: of the ones the style has, those that together see the most of the
	// sky, and small ones of its own where the hull hides the least, on top and
	// underneath. The gunners' stations come after the rooms (Arm).
	double HullLength() const
	{
		int left = plan.Width(), right = 0;
		for(int d = 0; d < plan.Decks(); ++d)
			for(int cy = 0; cy < plan.Depth(); ++cy)
				for(int cx = 0; cx < plan.Width(); ++cx)
					if(Whole(d, QPoint(cx, cy)))
					{
						left = qMin(left, cx);
						right = qMax(right, cx + 1);
					}
		return qMax(0, right - left) * plan.cellFeet;
	}
	bool		workingTurrets = false;		// PlanGenSettings::turrets.
	// How many, by the ship's size; Rooms plans for their gunners.
	int TurretsWanted() const
	{
		if(!workingTurrets)
			return 0;
		int whole = 0, left = plan.Width(), right = 0;
		for(int d = 0; d < plan.Decks(); ++d)
			for(int cy = 0; cy < plan.Depth(); ++cy)
				for(int cx = 0; cx < plan.Width(); ++cx)
					if(Whole(d, QPoint(cx, cy)))
					{
						++whole;
						left = qMin(left, cx);
						right = qMax(right, cx + 1);
					}
		return whole < 600 ? 2 : qBound(3, 2 + int((right - left) * plan.cellFeet / 250), 8);
	}

	void WorkingTurrets()
	{
		Sky sky;
		FillSky(sky);
		const int W = sky.W, D = sky.D, N = sky.N, over = sky.over;
		const double cell = plan.cellFeet, deck = plan.deckFeet;
		double left = W, right = 0, low = D, high = 0;
		int whole = 0;
		QRectF bridgeAt;
		int bridgeDeck = -1;
		for(int d = 0; d < N; ++d)
			for(int cy = 0; cy < D; ++cy)
				for(int cx = 0; cx < W; ++cx)
				{
					if(!Whole(d, QPoint(cx, cy)))
						continue;
					++whole;
					left = qMin<double>(left, cx);
					right = qMax<double>(right, cx + 1);
					low = qMin<double>(low, cy);
					high = qMax<double>(high, cy + 1);
					const int r = plan.CellRoom(d, cx, cy);
					if(r >= 0 && plan.rooms.at(r).type == "Bridge")
					{
						bridgeAt |= QRectF(cx, cy, 1, 1);
						bridgeDeck = d;
					}
				}
		if(!whole)
			return;
		const double middle = (low + high) / 2;
		const int want = TurretsWanted();
		double R = qBound(3.0, (high - low) * cell * .03, 7.0), size = R / cell;
		const int rays = 200;
		QVector<AuPoint> way(rays);
		for(int i = 0; i < rays; ++i)
		{
			const double z = 1 - (2 * i + 1.0) / rays, a = i * 2.39996323;
			way[i] = AuPoint(std::sqrt(1 - z * z) * std::cos(a), std::sqrt(1 - z * z) * std::sin(a), z);
		}
		// One, or a pair port and starboard.
		struct Gun { int piece; PlanPiece p; };		// Its index in the plan, or -1.
		struct Group { QList<Gun> guns; QVector<char> open; bool under = false; };
		auto look = [&](const PlanPiece& p, QVector<char>& open) {
			const bool under = p.base == "under";
			const double r = qMax(.3, p.size);
			const AuPoint from(p.x, p.y, over + (under ? p.deck - r * cell / deck : p.deck + 1 + r * cell / deck));
			for(int i = 0; i < rays; ++i)
			{
				const AuPoint& w = way.at(i);
				const AuPoint v(w.x * .5, w.y * .5, w.z * .5 * cell / deck);
				// From past its own muzzle.
				AuPoint q = from + v * ((r * 2 + 3 / cell) * 2);
				bool free = true;
				while(free && q.x >= 0 && q.y >= 0 && q.z >= 0 && q.x < W && q.y < D && q.z < sky.L)
				{
					free = !sky.Solid(int(q.x), int(q.y), int(q.z));
					q = q + v;
				}
				if(free)
					open[i] = 1;
			}
		};
		// Behind the bridge and as high, it would rest looking into it: the
		// game's own turrets rest looking fore.
		auto facesBridge = [&](double x, double y, int d, double r, bool under) {
			return !under && bridgeDeck >= 0 && x < bridgeAt.left() && y > bridgeAt.top() - r - 1 && y < bridgeAt.bottom() + r + 1
					&& d + 1 <= bridgeDeck + 1 && d + 1 >= bridgeDeck;
		};
		QList<Group> groups;
		QSet<int> taken;
		int paint = 0, trim = -1;
		for(int i = 0; i < plan.pieces.size(); ++i)
		{
			const PlanPiece& p = plan.pieces.at(i);
			if(p.kind != "turret" || taken.contains(i))
				continue;
			paint = p.paint;
			trim = p.trim;
			if(facesBridge(p.x, p.y, p.deck, p.size, false))
				continue;
			Group g;
			g.guns << Gun{ i, p };
			for(int j = i + 1; j < plan.pieces.size(); ++j)
			{
				const PlanPiece& o = plan.pieces.at(j);
				if(o.kind == "turret" && o.deck == p.deck && std::fabs(o.x - p.x) < .3 && std::fabs(o.y - p.y) > .6
						&& std::fabs(o.y + p.y - 2 * middle) < .6)
				{
					g.guns << Gun{ j, o };
					taken.insert(j);
					break;
				}
			}
			groups << g;
		}
		// Places for its own. Underneath, not so low that a ship on the ground
		// would stand on it and its ramps not reach: under a deck that hangs
		// over, and small enough for it.
		int lowest = 0;
		while(lowest < N - 1 && !HasHull(lowest))
			++lowest;
		const bool lands = !plan.station;
		QList<Group> places[2];
		// Small ones where there is no roof for the usual size.
		for(int go = 0; go < 2 && places[0].isEmpty() && places[1].isEmpty(); ++go)
		{
		if(go)
			R = 2.4;
		for(int d = 0; d < N; ++d)
			for(int cy = 0; cy < D && cy + .5 <= middle + .51; ++cy)
				for(int cx = 0; cx < W; ++cx)
					for(int face = 0; face < 2; ++face)
					{
						const double r0 = face && lands ? qMin(R, deck * .45) : R, hangs = r0 * 2.1;
						size = r0 / cell;
						const int in = go ? (size > .5 ? 1 : 0) : qMax(1, int(std::ceil(size + .4)));
						if(face == 1 && lands && (d - lowest) * deck < hangs)
							continue;
						const int beyond = d + over + (face ? -1 : 1);
						const bool centre = std::fabs(cy + .5 - middle) <= .51;
						const double y = centre ? middle : cy + .5;
						bool ok = true;
						for(int dy = -in; dy <= in && ok; ++dy)
							for(int dx = -in; dx <= in && ok; ++dx)
							{
								const int i = sky.At(cx + dx, cy + dy, beyond);
								ok = Whole(d, QPoint(cx + dx, cy + dy)) && (i < 0 || (!sky.hull.at(i) && !sky.kept.contains(i)));
							}
						if(!ok || (!face && facesBridge(cx + .5, y, d, size, false)))
							continue;
						// Not before a window or a way out.
						for(const PlanDoor& o : plan.windows)
							ok = ok && (o.deck != d + (face ? -1 : 1) || qMax(std::fabs(o.cx - cx), std::fabs(o.cy - cy)) > in + 2);
						for(const PlanDoor& o : plan.doors)
							ok = ok && (o.deck != d + (face ? -1 : 1) || qMax(std::fabs(o.cx - cx), std::fabs(o.cy - cy)) > in + 3
									|| !Outside(o.deck, QPoint(o.cx, o.cy), o.side));
						if(!ok)
							continue;
						PlanPiece p;
						p.kind = "turret";
						p.shape = "pdc";
						p.deck = d;
						p.base = face ? "under" : "roof";
						p.x = cx + .5;
						p.y = y;
						p.x2 = p.x + 6;
						p.y2 = p.y;
						p.size = qRound(size * 100) / 100.0;
						Group g;
						g.under = face == 1;
						g.guns << Gun{ -1, p };
						if(!centre)
						{
							p.y = p.y2 = 2 * middle - y;
							bool same = Whole(d, QPoint(cx, int(std::floor(p.y))));
							for(int dy = -in; dy <= in && same; ++dy)
								for(int dx = -in; dx <= in && same; ++dx)
								{
									const int i = sky.At(cx + dx, int(std::floor(p.y)) + dy, beyond);
									same = Whole(d, QPoint(cx + dx, int(std::floor(p.y)) + dy)) && (i < 0 || (!sky.hull.at(i) && !sky.kept.contains(i)));
								}
							if(!same || std::fabs(p.y - y) < 2 * size + 2)
								continue;
							g.guns << Gun{ -1, p };
						}
						places[face] << g;
					}
		}
		for(QList<Group>& f : places)
		{
			const int every = qMax(1, f.size() / 160);
			for(int i = every / 2; i < f.size(); i += every)
				groups << f.at(i);
		}
		for(Group& g : groups)
		{
			g.open.fill(0, rays);
			for(const Gun& gun : g.guns)
				look(gun.p, g.open);
		}
		QVector<int> cover(rays, 0);
		QList<Gun> chosen;
		int under = 0;
		const bool canHang = !places[1].isEmpty();
		bool canStand = false;
		for(const Group& g : groups)
			canStand = canStand || !g.under;
		while(chosen.size() < want)
		{
			const int room = want - chosen.size();
			int best = -1;
			double most = .02 * rays;
			for(int i = 0; i < groups.size(); ++i)
			{
				const Group& g = groups.at(i);
				// The last one is kept for underneath, or for on top, where there
				// is a place and none yet.
				const bool noneOnTop = canStand && chosen.size() == under;
				if(g.guns.size() > room || (canHang && !under && !g.under && g.guns.size() == room)
						|| (noneOnTop && g.under && g.guns.size() == room))
					continue;
				double gain = 0;
				for(int r = 0; r < rays; ++r)
					if(g.open.at(r))
						gain += 1.0 / (1 + 3 * cover.at(r));
				gain /= g.guns.size() > 1 ? 1.5 : 1;
				if(g.guns.first().piece >= 0)
					gain *= 1.3;		// The style's own first.
				bool clear = true;
				for(const Gun& c : chosen)
					for(const Gun& o : g.guns)
						clear = clear && ((c.p.base == "under") != g.under || QLineF(c.p.x, c.p.y, o.p.x, o.p.y).length() > c.p.size + o.p.size + 3);
				if(clear && gain > most)
				{
					most = gain;
					best = i;
				}
			}
			if(best < 0)
				break;
			const Group g = groups.takeAt(best);
			chosen << g.guns;
			under += g.under ? g.guns.size() : 0;
			for(int r = 0; r < rays; ++r)
				cover[r] += g.open.at(r) ? 1 : 0;
		}
		QSet<int> away;
		QList<PlanPiece> added;
		for(const Gun& c : chosen)
			if(c.piece >= 0)
				plan.pieces[c.piece].weapon = c.p.shape == "missile" ? "launcher" : "energy";
			else
			{
				PlanPiece p = c.p;
				p.weapon = "energy";
				p.paint = paint;
				p.trim = trim;
				// Surface detail under it makes way.
				for(int i = plan.pieces.size() - 1; i >= 0; --i)
				{
					const PlanPiece& o = plan.pieces.at(i);
					const double r = p.size + .2;
					if(o.kind == "detail" && o.deck == p.deck && qMin(o.x, o.x2) < p.x + r && qMax(o.x, o.x2) > p.x - r
							&& qMin(o.y, o.y2) < p.y + r && qMax(o.y, o.y2) > p.y - r)
						away.insert(i);
				}
				added << p;
			}
		QList<PlanPiece> kept;
		for(int i = 0; i < plan.pieces.size(); ++i)
			if(!away.contains(i))
				kept << plan.pieces.at(i);
		plan.pieces = kept + added;
		if(chosen.isEmpty())
		{
			log << "No clear place on the hull for a turret that works.";
			return;
		}
		int seen = 0;
		for(int c : cover)
			seen += c > 0 ? 1 : 0;
		log << QString("%1 working turret(s): %2 on top, %3 underneath%4. Together they can fire at about %5 % of the sky.").arg(chosen.size())
				.arg(chosen.size() - under).arg(under).arg(under ? "" : lands ? " (the ship lands on its belly)" : "").arg(qRound(100.0 * seen / rays));
	}

	// An emitter for each weapon bay, where it sees the most of the sky that
	// the others do not: a weapon fires every way from its emitter, so what
	// matters is how little of the ship stands in its way. The view is
	// measured with rays through the hull's cells and what is fitted on it.
	void Emitters(const QList<int>& bays)
	{
		if(bays.isEmpty())
			return;
		Sky sky;
		FillSky(sky);
		const int W = sky.W, D = sky.D, N = sky.N, over = sky.over, L = sky.L;
		const double cell = plan.cellFeet, deck = plan.deckFeet;
		QVector<char>& full = sky.full;
		const QVector<char>& hull = sky.hull;
		QSet<int>& covered = sky.covered;		// Hull with something standing on it.
		auto at = [&](int x, int y, int z) { return sky.At(x, y, z); };
		auto solidAt = [&](int x, int y, int z) { return sky.Solid(x, y, z); };
		// The ways it can look, spread evenly over the sky.
		const int rays = 160;
		QVector<AuPoint> way(rays);
		for(int i = 0; i < rays; ++i)
		{
			const double z = 1 - (2 * i + 1.0) / rays, a = i * 2.39996323;
			way[i] = AuPoint(std::sqrt(1 - z * z) * std::cos(a), std::sqrt(1 - z * z) * std::sin(a), z);
		}
		struct Spot { PlanEmitter e; QPointF at; QVector<char> open; double seen = 0; int face = 0; };	// Face: 0 top, 1 underside, 2 a side.
		QList<Spot> spots;
		double left = W, right = 0, low = D, high = 0;
		for(int d = 0; d < N; ++d)
			for(int cy = 0; cy < D; ++cy)
				for(int cx = 0; cx < W; ++cx)
					if(hull.at(at(cx, cy, d + over)))
					{
						left = qMin<double>(left, cx);
						right = qMax<double>(right, cx + 1);
						low = qMin<double>(low, cy);
						high = qMax<double>(high, cy + 1);
					}
		const double middle = (low + high) / 2, length = qMax(1.0, right - left);
		// The build puts an emitter on the hull nearest the triangle: a top's
		// or an underside's far enough from the sides.
		const int in = int(std::ceil(deck / 2 / cell));
		QList<Spot> found[3];
		for(int d = 0; d < N; ++d)
			for(int cy = 0; cy < D && cy + .5 <= middle + .01; ++cy)
				for(int cx = 0; cx < W; ++cx)
				{
					const QPoint c(cx, cy);
					if(!Whole(d, c))
						continue;
					bool clear = true;
					for(const PlanDoor& o : plan.windows)
						clear = clear && (o.deck != d || qMax(std::abs(o.cx - cx), std::abs(o.cy - cy)) > 1);
					for(const PlanDoor& o : plan.doors)
						clear = clear && (o.deck != d || qMax(std::abs(o.cx - cx), std::abs(o.cy - cy)) > 2 || !Outside(o.deck, QPoint(o.cx, o.cy), o.side));
					if(!clear)
						continue;
					Spot spot;
					spot.e.deck = d;
					spot.e.cx = cx;
					spot.e.cy = cy;
					spot.e.k = TRI_E;
					spot.e.weapon = true;
					spot.at = QPointF(cx + .5, cy + .5);
					for(int face = 0; face < 2; ++face)
					{
						const int beyond = d + over + (face == 0 ? 1 : -1), behind = d + (face == 0 ? -1 : 1);
						bool ok = N == 1 || (behind >= 0 && behind < N && Whole(behind, c));
						for(int y = -in; y <= in && ok; ++y)
							for(int x = -in; x <= in && ok; ++x)
								ok = Whole(d, c + QPoint(x, y)) && !hull.at(at(cx + x, cy + y, beyond));
						if(!ok || full.at(at(cx, cy, beyond)) || covered.contains(at(cx, cy, beyond)))
							continue;
						spot.face = face;
						found[face] << spot;
					}
					for(int k = 0; k < 4; ++k)
					{
						const QPoint o = c + kSteps[k];
						const int i = at(o.x(), o.y(), d + over);
						if(i < 0 || full.at(i) || covered.contains(i))
							continue;
						Spot side = spot;
						side.e.k = k;
						side.face = 2;
						found[2] << side;
					}
				}
		// A few hundred of each, evenly.
		for(QList<Spot>& f : found)
		{
			// (Those on the middle line apart: few, and wanted.)
			QList<Spot> some[2];
			for(const Spot& s : f)
				some[std::fabs(s.at.y() - middle) <= 1.01 ? 0 : 1] << s;
			for(const QList<Spot>& g : some)
			{
				const int every = qMax(1, g.size() / 150);
				for(int i = every / 2; i < g.size(); i += every)
					spots << g.at(i);
			}
		}
		if(spots.isEmpty())
		{
			log << "No clear place on the hull for the weapons' emitters.";
			return;
		}
		// (Triangle sides and kSteps go round the same way: S, E, N, W.)
		const double step = .6;
		for(Spot& sp : spots)
		{
			AuPoint from(sp.at.x(), sp.at.y(), sp.e.deck + over + .5);
			if(sp.face == 0)
				from.z += .55;
			else if(sp.face == 1)
				from.z -= .55;
			else
			{
				from.x += kSteps[sp.e.k].x() * .55;
				from.y += kSteps[sp.e.k].y() * .55;
			}
			sp.open.fill(0, rays);
			for(int i = 0; i < rays; ++i)
			{
				const double zs = step * cell / deck;
				const AuPoint v(way.at(i).x * step, way.at(i).y * step, way.at(i).z * zs);
				AuPoint q = from;
				bool open = true;
				while(open)
				{
					q = q + v;
					if(q.x < 0 || q.y < 0 || q.z < 0 || q.x >= W || q.y >= D || q.z >= L)
						break;
					open = !solidAt(int(q.x), int(q.y), int(q.z));
				}
				sp.open[i] = open;
				sp.seen += open ? 1.0 / rays : 0;
			}
		}
		// The best first; then what adds the most to what is covered, away
		// from the others. Off the middle line in pairs, port and starboard.
		QVector<int> cover(rays, 0);
		QList<Spot> chosen;
		auto mirrored = [&](const Spot& s, Spot& m) {
			m = s;
			m.at.setY(2 * middle - s.at.y());
			m.e.cy = int(std::floor(m.at.y()));
			if(m.e.k == TRI_S || m.e.k == TRI_N)
				m.e.k = m.e.k == TRI_S ? TRI_N : TRI_S;
			for(int i = 0; i < rays; ++i)
			{
				// The nearest way to this one's mirror image.
				int best = 0;
				double most = -2;
				for(int j = 0; j < rays; ++j)
				{
					const double dot = way.at(i).x * way.at(j).x - way.at(i).y * way.at(j).y + way.at(i).z * way.at(j).z;
					if(dot > most)
					{
						most = dot;
						best = j;
					}
				}
				m.open[i] = s.open.at(best);
			}
			return Whole(m.e.deck, QPoint(m.e.cx, m.e.cy)) && std::fabs(m.at.y() - s.at.y()) > 2;
		};
		while(chosen.size() < bays.size())
		{
			const int left_ = bays.size() - chosen.size();
			int best = -1;
			double most = -1;
			// Three or fewer: all on the middle line (a pair sees the same half
			// of the sky), if it has any place for them.
			bool central = false;
			if(bays.size() <= 3)
				for(const Spot& s : spots)
					central = central || std::fabs(s.at.y() - middle) <= 1.01;
			for(int i = 0; i < spots.size(); ++i)
			{
				const Spot& s = spots.at(i);
				const bool centre = std::fabs(s.at.y() - middle) <= 1.01;
				if(central && !centre)
					continue;
				double gain = 0;
				for(int r = 0; r < rays; ++r)
					if(s.open.at(r))
						// Ahead counts a little more: the ship turns to its target.
						gain += (1 + .4 * qMax(0.0, double(way.at(r).x))) / (1 + 2 * cover.at(r));
				for(const Spot& o : chosen)
					gain *= qMin(1.0, .3 + std::hypot(o.at.x() - s.at.x(), o.at.y() - s.at.y()) / (.25 * length)
							+ (o.face != s.face ? .4 : 0));
				// One left: on the middle line, unless a side is much better.
				if(left_ == 1 && !centre)
					gain *= .8;
				if(gain > most)
				{
					most = gain;
					best = i;
				}
			}
			const Spot s = spots.takeAt(best);
			QList<Spot> now;
			now << s;
			Spot m;
			if(left_ > 1 && std::fabs(s.at.y() - middle) > 1.01 && mirrored(s, m))
				now << m;
			for(const Spot& o : now)
			{
				chosen << o;
				for(int r = 0; r < rays; ++r)
					cover[r] += o.open.at(r) ? 1 : 0;
			}
			if(spots.isEmpty())
				break;
		}
		int seen = 0;
		for(int c : cover)
			seen += c > 0 ? 1 : 0;
		static const char* const faces[3] = { "on top", "underneath", "on the side" };
		QStringList where;
		for(int i = 0; i < chosen.size() && i < bays.size(); ++i)
		{
			PlanEmitter e = chosen.at(i).e;
			e.bay = bays.at(i);
			plan.emitters << e;
			where << QString("bay %1 %2 of deck %3, %4 % of the way aft (sees %5 % of the sky)").arg(e.bay).arg(faces[chosen.at(i).face])
					.arg(e.deck + 1).arg(qRound(100 * (right - chosen.at(i).at.x()) / length)).arg(qRound(100 * chosen.at(i).seen));
		}
		log << QString("Weapon emitters, placed where the hull hides the least: %1. Together they cover %2 % of the sky.")
				.arg(where.join("; ")).arg(qRound(100.0 * seen / rays));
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
		LiftStops();
		// Decks with nothing to visit: the ladder's shaft and its landing,
		// one room through them all, and past the last rooms nothing.
		QVector<int> shaftRoom(cv.cores.size(), -1);
		for(int i = 0; i < cv.cores.size(); ++i)
		{
			const Core& c = cv.cores.at(i);
			for(int d = c.deckLo; d <= c.deckHi && d < corridor.size() && !c.stairs; ++d)
			{
				if(Visited(d) || stopHere.at(d) || !joints.at(d).isEmpty())
					continue;
				const bool out = d < CoreLo(c) || d > CoreHi(c);
				if(!out && shaftRoom.at(i) < 0)
				{
					PlanRoom shaft;
					shaft.type = "Hall";
					shaft.label = cv.cores.size() == 1 ? QString("Ladder Shaft") : QString("Ladder Shaft %1").arg(i + 1);
					shaft.colour = QColor(165, 165, 165);
					shaftRoom[i] = plan.rooms.size();
					plan.rooms << shaft;
				}
				for(const QPoint& p : CoreCells(c))
					if(core.at(d).contains(p))
					{
						for(int k = 0; k < 4; ++k)
							plan.SetRoom(TriRef(d, p.x(), p.y(), k), out ? -1 : shaftRoom.at(i));
						if(out)
							core[d].remove(p);
					}
				for(const QPoint& p : corridor.at(d))
					if(!core.at(d).contains(p))
						for(int k = 0; k < 4; ++k)
							plan.SetRoom(TriRef(d, p.x(), p.y(), k), -1);
				corridor[d] = core.at(d);
			}
		}
		for(int d = 0; d < corridor.size(); ++d)
		{
			const QSet<QPoint>& hall = corridor.at(d);
			if(hall.isEmpty() || core.at(d).isEmpty())
				continue;
			QSet<QPoint> ends = joints.value(d);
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
				if(!r.alive || r.room < 0 || r.open)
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
			for(int up = 1; up < by.high && d + up < plan.Decks(); ++up)
			{
				const int open = AddRoom("Open to Deck Below", ++openRooms);
				for(const QPoint& p : cells)
					for(int k = 0; k < 4; ++k)
						plan.SetRoom(TriRef(d + up, p.x(), p.y(), k), open);
			}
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
				if(by.high > 1)
					door.decksUp = qMin(by.high - 1, plan.DoorDecksUpMost(door));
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

	// Turrets do not aim at their own bridge (the user, 2026-12-28): one
	// before it looks ahead, one behind it, in line with it, astern.
	void AimTurrets()
	{
		double x0 = 1e30, x1 = -1e30, y0 = 1e30, y1 = -1e30;
		for(int d = 0; d < plan.Decks(); ++d)
			for(int cy = 0; cy < plan.Depth(); ++cy)
				for(int cx = 0; cx < plan.Width(); ++cx)
				{
					const int r = plan.CellRoom(d, cx, cy);
					if(r < 0 || plan.rooms.at(r).type != "Bridge")
						continue;
					x0 = qMin<double>(x0, cx);
					x1 = qMax<double>(x1, cx + 1);
					y0 = qMin<double>(y0, cy);
					y1 = qMax<double>(y1, cy + 1);
				}
		if(x1 < x0)
			return;
		int turned = 0;
		for(PlanPiece& p : plan.pieces)
		{
			const double dx = p.x2 - p.x, dy = p.y2 - p.y;
			if(p.kind != "turret" || (p.x2 == 0 && p.y2 == 0) || std::fabs(dx) < std::fabs(dy))
				continue;
			const bool inLine = p.y > y0 - p.size - 2 && p.y < y1 + p.size + 2;
			if((p.x > (x0 + x1) / 2 && dx < 0) || (p.x < x0 && dx > 0 && inLine))
			{
				p.x2 = p.x - dx;
				++turned;
			}
		}
		if(turned)
			log << QString("%1 turret(s) turned to look away from the bridge.").arg(turned);
	}

	// Rooms with no cells left (halls cut back to nothing) out of the list.
	void DropEmptyRooms()
	{
		QSet<int> used;
		for(int d = 0; d < plan.Decks(); ++d)
			for(int cy = 0; cy < plan.Depth(); ++cy)
				for(int cx = 0; cx < plan.Width(); ++cx)
					for(int k = 0; k < 4; ++k)
						used.insert(plan.Room(TriRef(d, cx, cy, k)));
		QVector<int> to(plan.rooms.size(), -1);
		QList<PlanRoom> kept;
		for(int r = 0; r < plan.rooms.size(); ++r)
			if(used.contains(r))
			{
				to[r] = kept.size();
				kept << plan.rooms.at(r);
			}
		if(kept.size() == plan.rooms.size())
			return;
		for(int d = 0; d < plan.Decks(); ++d)
			for(int cy = 0; cy < plan.Depth(); ++cy)
				for(int cx = 0; cx < plan.Width(); ++cx)
					for(int k = 0; k < 4; ++k)
					{
						const TriRef t(d, cx, cy, k);
						const int r = plan.Room(t);
						if(r >= 0 && to.at(r) != r)
							plan.SetRoom(t, to.at(r));
					}
		plan.rooms = kept;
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
	// The hull's side of a deck in a column of cells: the last whole cell on
	// that side with nothing of the hull beyond it; -1 where it is slanted, or
	// there is none.
	int SideCell(int d, int x, int side) const
	{
		if(d < 0 || d >= plan.Decks() || x < 0 || x >= plan.Width())
			return -1;
		const int D = plan.Depth();
		for(int i = 0; i < D; ++i)
		{
			const int y = side == TRI_N ? D - 1 - i : i;
			bool any = false;
			for(int k = 0; k < 4; ++k)
				any = any || plan.Hull(TriRef(d, x, y, k));
			if(any)
				return Whole(d, QPoint(x, y)) ? y : -1;
		}
		return -1;
	}

	struct Straight { int d0, d1, x0, x1, side, wall; };
	QList<Straight> straight;
	// The hull's side made straight from deck d0 to d1 over columns x0 to x1,
	// out to row 'wall', its ends cut at 45 degrees: a block for a bay's door
	// to lie flush in.
	void Straighten(int d0, int d1, int x0, int x1, int side, int wall)
	{
		const int out = side == TRI_N ? 1 : -1;
		straight << Straight{ d0, d1, x0, x1, side, wall };
		for(int d = qMax(0, d0); d <= qMin(d1, plan.Decks() - 1); ++d)
		{
			const int a = SideCell(d, x0, side), b = SideCell(d, x1, side);
			auto fill = [&](int x, int edge, int to, int cut) {
				// cut 0: whole cells to the end; else the last one is half, away
				// from that side (TRI_E or TRI_W).
				for(int y = edge + out; (to - y) * out >= 0; y += out)
					for(int k = 0; k < 4; ++k)
					{
						const bool half = cut && y == to;
						if(!half || (k != side && k != (cut == 1 ? TRI_E : TRI_W)))
							plan.SetHull(TriRef(d, x, y, k), true);
					}
			};
			for(int x = x0; x <= x1; ++x)
			{
				const int edge = SideCell(d, x, side);
				if(edge >= 0)
					fill(x, edge, wall, 0);
			}
			for(int t = 0; a >= 0 && t < (wall - a) * out; ++t)
			{
				const int edge = SideCell(d, x0 - 1 - t, side), to = wall - t * out;
				if(edge < 0 || (to - edge) * out <= 0)
					break;
				fill(x0 - 1 - t, edge, to, 2);
			}
			for(int t = 0; b >= 0 && t < (wall - b) * out; ++t)
			{
				const int edge = SideCell(d, x1 + 1 + t, side), to = wall - t * out;
				if(edge < 0 || (to - edge) * out <= 0)
					break;
				fill(x1 + 1 + t, edge, to, 1);
			}
		}
	}

	int hangar = 0;			// 1: asked for, -1: on a ship big enough for it.
	// A hangar for whole ships that can be built on a planet (the user,
	// 2026-12-27): a vehicle bay several decks high (the decks over its floor
	// open to it), with a door as high as it is, low in the ship at a
	// side, which is made straight there (Straighten), on both sides alike.
	// The biggest that fits.
	void Hangar(const QVector<QSet<QPoint> >& keep, const std::function<int(int, const QSet<QPoint>&, const QSet<QPoint>&)>& joined)
	{
		const int W = plan.Width(), D = plan.Depth(), N = plan.Decks();
		const double cf = plan.cellFeet;
		if(hangar < 0 && W * cf < 550)
			return;
		// No room for it there: sums, for whole boxes. (What is no hull at all
		// is looked at apart.)
		QVector<QVector<int> > bad(N, QVector<int>((W + 1) * (D + 1), 0));
		for(int d = 0; d < N; ++d)
			for(int y = 0; y < D; ++y)
				for(int x = 0; x < W; ++x)
				{
					const QPoint p(x, y);
					bool no = !Whole(d, p) || solid.at(d).contains(p) || keep.at(d).contains(p) || engines.at(d).contains(p) || !cv.decks.at(d).rooms;
					for(const Canvas::Bay& by : bays)
						no = no || (by.deck == d && by.cells.translated(kMargin, kMargin).contains(p));
					bad[d][(y + 1) * (W + 1) + x + 1] = (no ? 1 : 0) + bad[d][y * (W + 1) + x + 1] + bad[d][(y + 1) * (W + 1) + x] - bad[d][y * (W + 1) + x];
				}
		QVector<QVector<int> > edge[4];
		for(int side : { TRI_S, TRI_N })
		{
			edge[side].fill(QVector<int>(W, -1), N);
			for(int d = 0; d < N; ++d)
				for(int x = 0; x < W; ++x)
					edge[side][d][x] = SideCell(d, x, side);
		}
		const int most = qMax(1, int(25 / cf));		// The furthest a deck's side is built out.
		// Feet: along the wall, into the ship, high.
		static const int sizes[][3] = { { 250, 180, 70 }, { 240, 140, 60 }, { 200, 120, 50 }, { 160, 100, 40 }, { 130, 80, 40 }, { 110, 65, 30 }, { 90, 55, 30 } };
		for(const auto& size : sizes)
		{
			const int w = int(std::ceil(size[0] / cf)), in = int(std::ceil(size[1] / cf)), high = qMax(2, int(std::ceil(size[2] / plan.deckFeet)));
			// Not the most of a small ship.
			if(in * cf > D * cf * .62 || w > W * .4)
				continue;
			struct Place { double score; int d, x, side, wall; };
			QList<Place> places;
			for(int d = 0; d + high <= N; ++d)
				for(int side : { TRI_S, TRI_N })
					for(int x = 0; x + w <= W; ++x)
					{
						const int out = side == TRI_N ? 1 : -1;
						int hi = -1 << 20, lo = 1 << 20;		// The outermost and innermost side, outwards.
						for(int u = d; u < d + high; ++u)
							for(int i = 0; i < w; ++i)
							{
								const int e = edge[side].at(u).at(x + i);
								hi = qMax(hi, e < 0 ? 1 << 20 : e * out);
								lo = qMin(lo, e < 0 ? -(1 << 20) : e * out);
							}
						if(hi - lo > most)
							continue;
						// No engine or wing in the way out.
						bool way = true;
						for(int u = d; u < d + high && way; ++u)
							for(const QPoint& p : engines.at(u))
								if(p.x() >= x && p.x() < x + w && p.y() * out >= hi)
								{
									way = false;
									break;
								}
						if(!way)
							continue;
						// Sound inwards from the innermost side, all decks.
						const int wall = hi * out, inner = (hi - in + 1) * out, end = lo * out;
						const int y0 = qMin(inner, end), y1 = qMax(inner, end) + 1;
						if((end - inner) * out < 0 || y0 < 0 || y1 > D)
							continue;
						bool ok = true;
						for(int u = d; u < d + high && ok; ++u)
						{
							const QVector<int>& b = bad.at(u);
							ok = b.at(y1 * (W + 1) + x + w) - b.at(y0 * (W + 1) + x + w) - b.at(y1 * (W + 1) + x) + b.at(y0 * (W + 1) + x) == 0;
						}
						if(ok)
							places << Place{ d * 6 + std::fabs(x + w / 2.0 - W * .42) + (hi - lo) * 5 + (side == TRI_N ? .5 : 0), d, x, side, wall };
					}
			std::sort(places.begin(), places.end(), [](const Place& a, const Place& b) { return a.score < b.score; });
			for(int n = 0; n < places.size() && n < 60; ++n)
			{
				const Place& at = places.at(n);
				const int out = at.side == TRI_N ? 1 : -1;
				QSet<QPoint> gone;
				for(int j = 0; j < in; ++j)
					for(int i = 0; i < w; ++i)
						gone.insert(QPoint(at.x + i, at.wall - j * out));
				// No deck's halls cut off from the ladders (its own hall:
				// JoinHalls).
				bool ok = true;
				for(int u = at.d; u < at.d + high && ok; ++u)
				{
					int lost = 0;
					for(const QPoint& p : gone)
						lost += corridor.at(u).contains(p) ? 1 : 0;
					ok = lost == 0 || joined(u, gone, QSet<QPoint>()) >= joined(u, QSet<QPoint>(), QSet<QPoint>()) - lost;
				}
				if(!ok)
					continue;
				// The deck below and the one above too, where the hull has one:
				// it would slope away from the door else.
				Straighten(at.d - 1, at.d + high, at.x, at.x + w - 1, at.side, at.wall);
				Straighten(at.d - 1, at.d + high, at.x, at.x + w - 1, at.side == TRI_N ? TRI_S : TRI_N, D - 1 - at.wall);
				Canvas::Bay best;
				best.deck = at.d;
				best.high = high;
				best.cells = QRect(at.x - kMargin, qMin(at.wall, at.wall - (in - 1) * out) - kMargin, w, in);
				best.outSide = at.side;
				best.space = true;
				bays << best;
				log << QString("A hangar on deck %1, %2 by %3 ft and %4 ft high, with a door as high: room for ships built on a planet.")
						.arg(best.deck + 1).arg(qRound(w * cf)).arg(qRound(in * cf)).arg(qRound(high * plan.deckFeet));
				return;
			}
		}
		log << "No side big enough for a hangar.";
	}

	void AutoBays()
	{
		if(building)
			return;
		const bool fighterLaunch = launchers;
		for(Canvas::Bay& by : bays)
			if(by.space && fighterLaunch)
				by.launcher = true;
		// A style's bay out to the hull's side, where scaling left it short.
		for(Canvas::Bay& by : bays)
			for(int step = 0; step < 8 && by.deck < plan.Decks(); ++step)
			{
				const QPoint n = kSteps[by.outSide];
				QRect r = by.cells;
				r.adjust(qMin(0, n.x()), qMin(0, n.y()), qMax(0, n.x()), qMax(0, n.y()));
				// (A corner of the hull cut off is no matter: most of it.)
				int more = 0, whole = 0;
				bool free = true;
				for(int y = r.top(); y <= r.bottom(); ++y)
					for(int x = r.left(); x <= r.right(); ++x)
						if(!by.cells.contains(x, y))
						{
							++more;
							whole += Whole(by.deck, G(x, y)) ? 1 : 0;
							free = free && !solid.at(by.deck).contains(G(x, y));
						}
				if(!free || whole * 10 < more * 7)
					break;
				by.cells = r;
			}
		// Clear of the engines at the hull's side.
		for(Canvas::Bay& by : bays)
		{
			if(by.deck >= plan.Decks())
				continue;
			auto busy = [&](const QRect& r) {
				for(int y = r.top(); y <= r.bottom(); ++y)
					for(int x = r.left(); x <= r.right(); ++x)
						if(engines.at(by.deck).contains(G(x, y)))
							return true;
				return false;
			};
			const bool alongX = by.outSide == TRI_S || by.outSide == TRI_N;
			QRect& r = by.cells;
			for(int i = 0; i < 3 && (alongX ? r.width() : r.height()) > 8; ++i)
			{
				if(busy(alongX ? QRect(r.left(), r.top(), 1, r.height()) : QRect(r.left(), r.top(), r.width(), 1)))
					r.adjust(alongX ? 1 : 0, alongX ? 0 : 1, 0, 0);
				if(busy(alongX ? QRect(r.right(), r.top(), 1, r.height()) : QRect(r.left(), r.bottom(), r.width(), 1)))
					r.adjust(0, 0, alongX ? -1 : 0, alongX ? 0 : -1);
			}
		}
		// And its side straight up and down, so that the hull does not slope
		// away before its door.
		for(Canvas::Bay& by : bays)
		{
			if((by.outSide != TRI_S && by.outSide != TRI_N) || by.deck >= plan.Decks())
				continue;
			const int out = by.outSide == TRI_N ? 1 : -1, x0 = G(by.cells.left(), 0).x(), x1 = G(by.cells.right(), 0).x();
			int hi = -1 << 20, lo = 1 << 20;
			for(int d = qMax(0, by.deck - 1); d <= qMin(by.deck + 1, plan.Decks() - 1); ++d)
				for(int x = x0; x <= x1; ++x)
				{
					const int e = SideCell(d, x, by.outSide);
					if(e < 0)
						continue;
					hi = qMax(hi, e * out);
					lo = qMin(lo, e * out);
				}
			const int now = G(0, by.outSide == TRI_N ? by.cells.bottom() : by.cells.top()).y() * out;
			if(hi < now || hi - lo < 1 || hi - lo > qMax(1, int(25 / plan.cellFeet)))
				continue;
			bool flat = true;		// The bay's own deck straight there now.
			for(int x = x0; x <= x1; ++x)
				flat = flat && SideCell(by.deck, x, by.outSide) == now * out;
			if(!flat)
				continue;
			Straighten(by.deck - 1, by.deck + 1, x0, x1, by.outSide, hi * out);
			if(out > 0)
				by.cells.setBottom(by.cells.bottom() + hi - now);
			else
				by.cells.setTop(by.cells.top() - (hi - now));
		}
		if(wantBays.isEmpty() && hangar == 0)
			return;
		const bool ground = wantBays == "ground" || wantBays == "both";
		const bool fighters = wantBays == "fighters" || wantBays == "both";
		for(int i = bays.size() - 1; i >= 0 && !wantBays.isEmpty(); --i)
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
		if(hangar != 0)
			Hangar(keep, joined);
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
		if(fitted.value(deck).contains(c))
			return true;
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
					mode = type == "Bridge" || r.open ? "all" : (type == "Crew Quarters" || type == "Galley") ? "alternate" : "none";
				if(building && (type == "Utility" || type == "Store" || type == "Cargo Hold"))
					mode = "none";
				if(mode == "none")
					continue;
				Group ribbon;
				ribbon.must = type == "Bridge" || r.open;
				QSet<int> sides;
				for(const QPoint& p : r.cells)
					for(int s = 0; s < 4; ++s)
					{
						if(!OuterWall(d, p, s))
							continue;
						if(mode == "alternate" && (p.x() + p.y()) % 2)
							continue;
						if(p == r.door && s == r.doorSide && !r.open)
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
		const int budget = cv.windowBudget;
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
					// One ladder straight up, the core's other cell the landing
					// beside it (the user, 2026-12-28: they went to and fro).
					const QPoint cell = LadderCell(c);
					if(d < CoreLo(c) || d >= CoreHi(c))
						continue;		// No rooms beyond there to climb to.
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
	// The livery the ship was painted in; none with a look's paints.
	const Livery*		livery = 0;

	// The fittings, painted and put in the plan. What would stand before a
	// window or a door is left out; a wall's detail stops short of it.
	void Fittings(QHash<QString, int> role)
	{
		if(cv.fits.isEmpty())
			return;
		QHash<QString, int> made;
		auto index = [&](const QString& what, int fallback) {
			if(what.isEmpty())
				return fallback;
			if(what == "hull")
				return 0;
			if(role.contains(what))
				return role.value(what);
			// A tower's corners: lit with a look that has neon.
			if(what == "edge")
				return cv.neonEdge && role.contains("neon") ? role.value("neon") : role.value("accent", role.value("bands", fallback));
			if(made.contains(what))
				return made.value(what);
			QJsonObject o;
			if(what == "trim")
				o = PaintArgs("Dark metal", livery ? livery->trim : building ? "#4c4f52" : "#3c4148", 200, .25);
			else if(what == "glow")
				o = PaintArgs("Drive glow", livery ? livery->glow : "#7fc4ff", 40, .1, 1);
			else if(what == "lights")
				o = PaintArgs("Lights", livery ? livery->lights : "#ffe2a6", 20, .05, 1);
			else if(what.startsWith('#'))
				o = PaintArgs(what.endsWith('*') ? "Light" : "Fitting", what.left(7).toUtf8().constData(), 80, .15, what.endsWith('*') ? .9 : 0);
			else
				return fallback;
			const PlanToolResult res = RunPlanTool(plan, "set_paint", o);
			const int at = res.ok ? plan.palette.size() - 1 : fallback;
			made.insert(what, at);
			return at;
		};
		// Where nothing may stand: before windows and doors, on their deck.
		struct Clear { int deck; QPointF at; double r; };
		QList<Clear> clear;
		for(const PlanDoor& w : plan.windows)
			clear << Clear{ w.deck, QPointF(w.cx + .5, w.cy + .5), 1.1 };
		for(const PlanDoor& w : plan.doors)
			if(Outside(w.deck, QPoint(w.cx, w.cy), w.side))
				clear << Clear{ w.deck, QPointF(w.cx + .5, w.cy + .5), 2.2 };
		auto blocked = [&](int deck, const QPointF& q, double r) {
			for(const Clear& c : clear)
				if(c.deck == deck && std::hypot(q.x() - c.at.x(), q.y() - c.at.y()) < c.r + r)
					return true;
			return false;
		};
		int left = 0;
		for(const Canvas::Fit& f : cv.fits)
		{
			PlanPiece p = f.piece;
			const bool two = p.x2 != 0 || p.y2 != 0;
			p.x += kMargin;
			p.y += kMargin;
			if(two)
			{
				p.x2 += kMargin;
				p.y2 += kMargin;
			}
			p.paint = index(f.paint, 0);
			p.trim = index(f.trim, 0);
			p.tint = f.tint.isEmpty() ? -1 : index(f.tint, -1);
			if(p.kind == "flank" && !f.keep)
			{
				const QPointF a(p.x, p.y), b(p.x2, p.y2);
				const double len = std::hypot(b.x() - a.x(), b.y() - a.y());
				const QPointF t = (b - a) / qMax(1e-6, len);
				double from = -1;
				auto put = [&](double p0, double p1) {
					if(p1 - p0 < 1.6)
						return;
					PlanPiece q = p;
					q.x = a.x() + t.x() * p0;
					q.y = a.y() + t.y() * p0;
					q.x2 = a.x() + t.x() * p1;
					q.y2 = a.y() + t.y() * p1;
					plan.pieces << q;
				};
				for(double s = 0; s <= len; s += .25)
				{
					bool no = blocked(p.deck, a + t * s, .1);
					// Where the side was built out for a bay it would be inside.
					const QPointF q = a + t * s;
					for(const Straight& st : straight)
					{
						if(p.deck >= st.d0 && p.deck <= st.d1 && q.x() > st.x0 - 5 && q.x() < st.x1 + 6 && (q.y() > plan.Depth() / 2.0) == (st.side == TRI_N))
							no = true;
					}
					if(!no && from < 0)
						from = s;
					if(no && from >= 0)
					{
						put(from, s - .25);
						from = -1;
					}
				}
				if(from >= 0)
					put(from, len);
				continue;
			}
			// A thing on a roof before the windows of the deck above it.
			if(!f.keep && p.base == "roof" && p.kind != "fin")
			{
				const bool area = p.kind == "block" || p.kind == "detail";
				const QPointF mid = area ? QPointF((p.x + p.x2) / 2, (p.y + p.y2) / 2) : QPointF(p.x, p.y);
				const double r = area ? qMin(std::fabs(p.x2 - p.x), std::fabs(p.y2 - p.y)) / 2 : p.size;
				const bool low = p.kind == "detail";
				if(!low && blocked(p.deck + 1, mid, r))
				{
					++left;
					continue;
				}
			}
			// Nor through a hall (the way in runs out to the hull's side).
			if(!building && p.kind != "engine" && !(p.kind == "fin" && p.base == "deck"))
			{
				bool across = false;
				const QVector<QSet<QPoint> > in = PieceCells(p);
				for(int d = 0; d < in.size() && !across; ++d)
					across = in.at(d).intersects(corridor.at(d)) || in.at(d).intersects(bay.at(d));
				if(across)
				{
					++left;
					continue;
				}
			}
			plan.pieces << p;
		}
		if(left)
			log << QString("%1 fitting(s) left out: they would stand before a window or a door, or in a hall.").arg(left);
		// None twice: where two outlines share a wall both ask for its detail
		// (the game refuses two parts alike).
		QSet<QString> seen;
		for(int i = plan.pieces.size() - 1; i >= 0; --i)
		{
			const PlanPiece& p = plan.pieces.at(i);
			QString key = p.kind + p.shape;
			for(double v : { double(p.deck), p.x, p.y, p.x2, p.y2, p.lift, p.lean, p.size, p.height })
				key += QString(" %1").arg(qRound(v * 5));
			if(seen.contains(key))
				plan.pieces.removeAt(i);
			seen.insert(key);
		}
		// The parts are the detail: a face budget with room for them.
		plan.maxFaces = qMax(plan.maxFaces, (cv.grown > 1.5 && !building) || cv.windowBudget > 120 ? 24000 : 14000);
	}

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
			// The painter's bands and neon are whole cells deep. Here the
			// cornices and the tubes along the edges carry those colours, so
			// the floors above the ground go back to walls and roofs.
			if(sp.ok && !cv.fits.isEmpty())
			{
				const int wall = role.value("windows", 0), roofPaint = role.value("roof", 0);
				QSet<int> loud;
				for(const char* k : { "bands", "neon", "neon2" })
					if(role.contains(k))
						loud << role.value(k);
				loud.remove(0);
				for(int d = 0; d < plan.Decks(); ++d)
					for(int cy = 0; cy < plan.Depth(); ++cy)
						for(int cx = 0; cx < plan.Width(); ++cx)
							for(int k = 0; k < 4; ++k)
							{
								const TriRef t(d, cx, cy, k);
								if(!plan.Hull(t) || !loud.contains(plan.Paint(t)) || solid.value(d).contains(QPoint(cx, cy)))
									continue;
								const bool neon = plan.Paint(t) != role.value("bands", -1);
								if(d == 0 && !neon)
									continue;
								const bool open = d + 1 >= plan.Decks() || !plan.Hull(TriRef(d + 1, cx, cy, k));
								plan.SetPaint(t, open ? roofPaint : wall);
							}
			}
		}
		else if(paints.isEmpty())
		{
			const Livery* l = &kLiveries[0];
			for(const Livery& v : kLiveries)
				if(cv.scheme == QLatin1String(v.key))
					l = &v;
			livery = l;
			auto paint = [&paints](const char* r, const char* name, const char* colour, double shine, double reflect) {
				QJsonObject o = PaintArgs(name, colour, shine, reflect);
				o["role"] = r;
				paints << o;
			};
			paint("base", "Hull", l->hull, 60, .12);
			paint("bands", "Hull, second tone", l->second, 60, .12);
			paint("accent", "Markings", l->accent, 60, .12);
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
				if(bands >= 0 && d == 0 && cv.bandDecks.contains(d))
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
			// The second tone on the decks the style names: whole forms in
			// it, not a stripe across them. A look keeps its band.
			if(bands >= 0 && livery)
				for(int d = 0; d < decks; ++d)
					if(cv.bandDecks.contains(d))
						paintDeck(d, bands);
			if(bands >= 0 && !livery)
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
								plan.SetPaint(t, livery ? bands : accent);
						}
			}
		}
		// The look's neon: round the edge of each top floor (where no floor
		// with rooms is above), and up the corner nearest the front right.
		const int neon = role.value("neon", -1), neon2 = role.contains("neon2") ? role.value("neon2") : neon;
		if(building && !shared && cv.neonEdge && neon >= 0 && cv.fits.isEmpty())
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
		Fittings(role);
	}

	// Media screens (the user, 2026-12-29): on the biggest free stretches of
	// the outside walls, the front first; a board on a roof's front edge; one
	// in the entrance hall. The windows behind one go.
	struct Wall { int side, lo, hi, line, from, to; double width, height, score; };
	void Screens(const QString& many)
	{
		const bool lots = many == "many";
		// How many of each kind, the building's size deciding.
		int cells = 0, floors = 0;
		for(int d = 0; d < corridor.size(); ++d)
			if(!corridor.at(d).isEmpty())
				floors = d + 1;
		for(int cy = 0; cy < plan.Depth(); ++cy)
			for(int cx = 0; cx < plan.Width(); ++cx)
				cells += Whole(0, QPoint(cx, cy)) ? 1 : 0;
		const bool little = cells < 220 && floors <= 3;
		int walls = little ? (lots ? 2 : 1) : lots ? (floors >= 12 ? 6 : 4) : 2;
		const int onRoof = little ? (floors == 1 || lots ? 1 : 0) : 1;
		// Of one floor: on the roof, not over the shop window.
		if(cv.decks.size() == 1)
			walls = 0;
		auto add = [&](PlanPiece p) {
			p.kind = "screen";
			plan.pieces << p;
		};
		// The way out of each side, and the cell of a line along it.
		auto cellAt = [](int side, int line, int i) { return side == TRI_S || side == TRI_N ? QPoint(i, line) : QPoint(line, i); };
		// 'open': outside, free before it, and no way in there.
		auto open = [&](int d, const QPoint& p, int side) {
			if(!Whole(d, p) || !OuterWall(d, p, side))
				return false;
			for(int k = 1; k <= 3; ++k)
			{
				const QPoint q = p + kSteps[side] * k;
				if(q.x() >= 0 && q.y() >= 0 && q.x() < plan.Width() && q.y() < plan.Depth())
					for(int i = 0; i < 4; ++i)
						if(plan.Hull(TriRef(d, q.x(), q.y(), i)))
							return false;
			}
			for(const PlanDoor& w : plan.doors)
				if(w.deck == d && w.side == side && QPoint(w.cx, w.cy) == p)
					return false;
			return true;
		};
		const double cf = plan.cellFeet, df = plan.deckFeet;
		const int storeys = cv.decks.size();		// With a tower or a spire that has no rooms.
		QList<Wall> taken;
		int placed = 0, onWalls = 0;
		QList<int> usedSides;
		for(int turn = 0; turn < walls; ++turn)
		{
			// Wide and upright ones by turns.
			const bool upright = turn % 2 == 1;
			Wall best = { 0, 0, 0, 0, 0, 0, 0, 0, -1 };
			for(int side = 0; side < 4; ++side)
			{
				const bool alongX = side == TRI_S || side == TRI_N;
				const int lines = alongX ? plan.Depth() : plan.Width(), run = alongX ? plan.Width() : plan.Depth();
				for(int line = 0; line < lines; ++line)
				{
					QVector<QVector<char> > free(storeys, QVector<char>(run, 0));
					bool any = false;
					for(int d = storeys > 1 ? 1 : 0; d < storeys; ++d)
						for(int i = 0; i < run; ++i)
							any |= (free[d][i] = open(d, cellAt(side, line, i), side));
					if(!any)
						continue;
					for(int lo = 0; lo < storeys; ++lo)
						for(int hi = lo; hi < storeys && hi < lo + 6; ++hi)
						{
							const double room = (hi - lo + 1) * df - 1.6;
							const double high = room, wide = upright ? high * 9 / 16 : high * 16 / 9;
							const int need = int(std::ceil(wide / cf + .4));
							double w = wide, h = high;
							int span = need;
							// (On one floor of a low wall: narrower than its height would allow.)
							if(need > run)
								continue;
							if(w > 62 || h > 66)
								continue;
							for(int from = 0; from + span <= run; ++from)
							{
								bool ok = true;
								for(int d = lo; d <= hi && ok; ++d)
									for(int i = from; i < from + span && ok; ++i)
										ok = free.at(d).at(i);
								if(!ok)
									continue;
								for(const Wall& t : taken)
									if(t.side == side && t.lo <= hi + 1 && t.hi >= lo - 1 && t.from <= from + span && t.to >= from - 1 && std::abs(t.line - line) < 4)
										ok = false;
								if(!ok)
									continue;
								int left = 0, right = 0;
								while(from - left - 1 >= 0 && free.at(lo).at(from - left - 1))
									++left;
								while(from + span + right < run && free.at(lo).at(from + span + right))
									++right;
								// Big, on the front, in the middle of its wall, low enough to be read
								// from the street, a new side before a used one.
								double score = std::sqrt(w * h) * (side == TRI_S ? 1.7 : side == TRI_N ? .75 : 1.0);
								score *= usedSides.contains(side) ? .55 : 1;
								score -= std::abs(left - right) * .35 + lo * df * .11;
								if(score > best.score)
									best = Wall{ side, lo, hi, line, from, from + span - 1, w, h, score };
							}
						}
				}
			}
			if(best.score <= 0)
				continue;
			taken << best;
			usedSides << best.side;
			// On the wall's face, the outside to the line's left.
			const double at = best.line + (best.side == TRI_N || best.side == TRI_E ? 1 : 0);
			const double mid = (best.from + best.to + 1) / 2.0, half = best.width / cf / 2;
			PlanPiece p;
			p.deck = best.lo;
			p.shape = "wall";
			p.style = upright ? "9:16" : "16:9";
			p.lift = ((best.hi - best.lo + 1) * df - best.height) / 2;
			const bool alongX = best.side == TRI_S || best.side == TRI_N;
			const bool back = best.side == TRI_S || best.side == TRI_E;
			const double a = back ? mid + half : mid - half, b = back ? mid - half : mid + half;
			p.x = alongX ? a : at;
			p.y = alongX ? at : a;
			p.x2 = alongX ? b : at;
			p.y2 = alongX ? at : b;
			add(p);
			++placed;
			++onWalls;
			// The windows behind it; what is left of a ribbon is two.
			QHash<int, int> beyond;
			for(int i = plan.windows.size() - 1; i >= 0; --i)
			{
				PlanDoor& w = plan.windows[i];
				const int along = alongX ? w.cx : w.cy, line = alongX ? w.cy : w.cx;
				if(w.side != best.side || w.deck < best.lo || w.deck > best.hi || line != best.line)
					continue;
				if(along >= best.from && along <= best.to)
					plan.windows.removeAt(i);
				else if(along > best.to)
				{
					if(!beyond.contains(w.row))
						beyond.insert(w.row, windowRow++);
					w.row = beyond.value(w.row);
				}
			}
		}
		// Boards on the roofs' front edges, the highest first for a tower's
		// base and a small shop alike: where nothing else stands.
		int boards = 0;
		QList<QPair<double, PlanPiece> > spots;
		for(int d = 0; d < floors; ++d)
			for(int line = 0; line + 1 < plan.Depth(); ++line)
				for(int from = 0; from < plan.Width(); ++from)
				{
					int run = 0;
					while(from + run < plan.Width() && run < 9)
					{
						bool ok = true;
						for(int k = 0; k < 2 && ok; ++k)
						{
							const QPoint q(from + run, line + k);
							ok = Whole(d, q);
							for(int i = 0; i < 4 && ok; ++i)
								ok = d + 1 >= plan.Decks() || !plan.Hull(TriRef(d + 1, q.x(), q.y(), i));
						}
						const QPoint q(from + run, line);
						if(!ok || !OuterWall(d, q, TRI_S))
							break;
						++run;
						const double x0 = from, x1 = from + run;
						const double wide = (run - .8) * cf, high = wide * 9 / 16;
						if(run < 4 || high > 30)
							continue;
						// Not before the windows of a floor behind it, nor where a piece stands.
						const QRectF area(QPointF(x0, line + .4), QPointF(x1, line + 2.2));
						bool clear = true;
						for(const PlanPiece& p : plan.pieces)
						{
							if(p.base != "roof" || p.deck != d || p.kind == "merlons" || p.kind == "flank")
								continue;
							const bool two = p.kind == "block" || p.kind == "detail" || p.kind == "tube" || p.kind == "screen";
							const double r = two ? 0 : qMax(.5, p.size);
							const QRectF box = QRectF(QPointF(p.x - r, p.y - r), two ? QPointF(p.x2, p.y2) : QPointF(p.x + r, p.y + r)).normalized();
							// (The roof's machinery gives way.)
							if(p.kind == "detail" || (p.kind == "mast" && p.shape != "mast"))
								continue;
							clear = clear && !box.adjusted(-.2, -.2, .2, .2).intersects(area);
						}
						for(const Wall& t : taken)
							clear = clear && !(t.side == TRI_S && t.lo > d && t.line > line && t.from < x1 && t.to >= x0);
						if(!clear)
							continue;
						PlanPiece p;
						p.deck = d;
						p.shape = "posts";
						p.style = "16:9";
						p.base = "roof";
						p.lift = 3;
						p.x = x1 - .4;
						p.x2 = x0 + .4;
						p.y = p.y2 = line + 1.1;
						int behind = 0;
						for(int q = line + 2; d + 1 < plan.Decks() && q < plan.Depth(); ++q)
							behind = behind || plan.Hull(TriRef(d + 1, int((x0 + x1) / 2), q, 0)) ? 1 : 0;
						spots << qMakePair(run * 2.0 - std::fabs((x0 + x1) / 2 - plan.Width() / 2.0) * .15 - behind * 7 + (d + 1 == floors ? 3 : 0), p);
					}
				}
		std::stable_sort(spots.begin(), spots.end(), [](const QPair<double, PlanPiece>& a, const QPair<double, PlanPiece>& b) { return a.first > b.first; });
		if(onRoof && !spots.isEmpty())
		{
			const PlanPiece board = spots.first().second;
			const QRectF area(QPointF(board.x2, board.y - .7), QPointF(board.x, board.y + 1.1));
			for(int i = plan.pieces.size() - 1; i >= 0; --i)
			{
				const PlanPiece& p = plan.pieces.at(i);
				const bool detail = p.kind == "detail";
				if(p.base != "roof" || p.deck != board.deck || !(detail || (p.kind == "mast" && p.shape != "mast")))
					continue;
				const QRectF box = detail ? QRectF(QPointF(p.x, p.y), QPointF(p.x2, p.y2)).normalized() : QRectF(p.x - 1, p.y - 1, 2, 2);
				if(box.intersects(area))
					plan.pieces.removeAt(i);
			}
			add(board);
			++placed;
			++boards;
		}
		// Inside: on a long free wall of the ground floor's hall.
		int within = 0;
		const double clear = qMin(plan.ClearFeet(0), df - 1.5);
		struct Inner { double score; PlanPiece p; };
		QList<Inner> inner;
		QSet<QPair<QPoint, int> > doorway;
		for(const PlanDoor& w : plan.doors)
			if(w.deck == 0)
			{
				doorway << qMakePair(QPoint(w.cx, w.cy), w.side);
				doorway << qMakePair(QPoint(w.cx, w.cy) + kSteps[w.side], (w.side + 2) % 4);
			}
		const double wide = qMin((clear - 3) * 16 / 9, 2.8 * cf);
		for(const QPoint& p : corridor.at(0))
			for(int side = 0; side < 4 && wide > 6; ++side)
			{
				const QPoint along = side == TRI_S || side == TRI_N ? QPoint(1, 0) : QPoint(0, 1);
				bool ok = true;
				for(int i = 0; i < 3 && ok; ++i)
				{
					const QPoint q = p + along * i, o = q + kSteps[side];
					ok = corridor.at(0).contains(q) && !core.at(0).contains(q) && !corridor.at(0).contains(o) && !core.at(0).contains(o)
							&& !lift.value(0).contains(o) && !doorway.contains(qMakePair(q, side)) && !OuterWall(0, q, side);
				}
				if(!ok)
					continue;
				const QPointF m = QPointF(p) + QPointF(along) * 1.5 + (along.x() ? QPointF(0, side == TRI_N ? 1 : 0) : QPointF(side == TRI_E ? 1 : 0, 0));
				const QPointF in = -QPointF(kSteps[side]), mid = m + in * .12;
				const double half = wide / cf / 2;
				Inner s;
				// The hall to the line's left.
				const QPointF dir(in.y(), -in.x());
				s.p.deck = 0;
				s.p.shape = "inside";
				s.p.style = "16:9";
				s.p.lift = 2.6;
				s.p.x = mid.x() - dir.x() * half;
				s.p.y = mid.y() - dir.y() * half;
				s.p.x2 = mid.x() + dir.x() * half;
				s.p.y2 = mid.y() + dir.y() * half;
				// Facing the way in, near it.
				const QPointF door = cv.entrance + QPointF(kMargin, kMargin);
				s.score = (side == TRI_N ? 3 : 0) - std::fabs(m.x() - door.x()) * .3;
				inner << s;
			}
		std::stable_sort(inner.begin(), inner.end(), [](const Inner& a, const Inner& b) { return a.score > b.score; });
		for(const Inner& s : inner)
		{
			if(within >= (lots && !little ? 2 : 1))
				break;
			bool apart = true;
			for(const PlanPiece& p : plan.pieces)
				if(p.kind == "screen" && p.shape == "inside" && std::hypot(p.x + p.x2 - s.p.x - s.p.x2, p.y + p.y2 - s.p.y - s.p.y2) < 12)
					apart = false;
			if(!apart)
				continue;
			add(s.p);
			++placed;
			++within;
		}
		log << QString("Media screens: %1 on the walls, %2 on a roof, %3 inside.").arg(onWalls).arg(boards).arg(within);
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

// The game takes a hull of 255 x 255 x 1600 m of volume at most, and builds
// on the ground what is within 119 ft of the design's middle.
const double kMostHullVolume = 104040000;
const double kGroundLimitFeet = 119;

// A plan's hull in cubic meters, from its cells.
double PlanHullVolume(const TriPlan& plan)
{
	double tris = 0;
	for(int d = 0; d < plan.Decks(); ++d)
		for(int cy = 0; cy < plan.Depth(); ++cy)
			for(int cx = 0; cx < plan.Width(); ++cx)
				for(int k = 0; k < 4; ++k)
					tris += plan.Hull(TriRef(d, cx, cy, k)) ? 1 : 0;
	return tris / 4 * plan.cellFeet * plan.cellFeet * plan.deckFeet * .0283168466;
}

// The styles whose ships stand on their tail.
bool Standing(const QString& style)
{
	return style == "tailsitter" || style == "expanse";
}

// How tall a style that stands on its tail is, its nose and all.
double StandingFeet(const Canvas& cv, double deckFeet)
{
	double top = cv.decks.size() * deckFeet;
	for(const Canvas::Fit& f : cv.fits)
		if(f.piece.kind == "stack" && f.piece.base == "roof")
			top = qMax(top, (f.piece.deck + 1) * deckFeet + f.piece.lift + f.piece.height);
	return top;
}

Try MakeTry(const PlanGenSettings& s, const StyleDef& style, const QString& purpose, quint32 seed, double leastCell = 0)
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
		if(!s.weapons || s.weaponBays == 0)
			plan.leaveOut << "firecontrol";
		if(!s.ftlDrive.isEmpty())
			plan.ftlDrive = s.ftlDrive;
		if(s.ftlDrives == 0)
			plan.ftlDrive = "none";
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
		// (A ship on its tail is as long as it is high: only its width counts.)
		const bool standing = Standing(style.info.key);
		const double longest = standing ? s.widthFeet : qMax(s.lengthFeet, s.widthFeet);
		double cell = longest > 0 ? TriPlan::CellFeetToFit(longest * (building ? 1 : 1.08), plan.cellFeet, 2 * kMargin) : plan.cellFeet;
		const double deck = s.decks > 0 ? TriPlan::DeckFeetToFit(s.decks * plan.deckFeet, plan.deckFeet) : plan.deckFeet;
		if(leastCell > cell)
			cell = qMin(leastCell, double(TriPlan::kBiggestCellFeet));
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
		static const QStringList widen = { "cruiser", "wedge", "freighter", "corvette", "lance", "twin", "hauler", "dropship",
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
	const bool ownScale = Standing(style.info.key);
	if(ownScale && (s.lengthFeet > 0 || s.widthFeet > 0))
	{
		// It stands on its tail: its length is its height.
		PlanGenSettings natural = s;
		natural.lengthFeet = natural.widthFeet = 0;
		natural.decks = 0;
		StyleInput nin = in;
		nin.s = &natural;
		nin.cellFeet = 5;
		style.fill(cv, nin);
		const double tallFeet = StandingFeet(cv, 10), wideFeet = cv.W * 5.0;
		const double kz = s.lengthFeet > 0 ? s.lengthFeet / tallFeet : s.widthFeet / wideFeet;
		const double kw = s.widthFeet > 0 && s.lengthFeet <= 0 ? s.widthFeet / wideFeet : s.widthFeet > 0 ? s.widthFeet / wideFeet : kz;
		const int n = cv.decks.size();
		double feet = n * 10 * kz;
		plan.cellFeet = qMax(plan.cellFeet, TriPlan::CellFeetToFit(wideFeet * kw * 1.08, 5, 2 * kMargin));
		// A tower of a hundred decks: bigger cells, or it takes minutes to lay out.
		if(kz > 3)
			plan.cellFeet = qBound(plan.cellFeet, std::ceil(wideFeet * kw / 200), double(TriPlan::kBiggestCellFeet));
		const double cells = 5 / plan.cellFeet;
		int T = s.decks > 0 ? s.decks : qMax(5, int(std::round(feet / plan.deckFeet)));
		if(T > TriPlan::kMostDecksBeforeGrowing)
		{
			plan.deckFeet = qMin(double(TriPlan::kBiggestDeckFeet), std::ceil(feet / TriPlan::kMostDecksBeforeGrowing));
			T = qMin(int(TriPlan::kMostDecksBeforeGrowing), int(std::round(feet / plan.deckFeet)));
		}
		// No narrower than its hall, ladders and a room need.
		cv.sculpt.clear();
		ScaleCanvas(cv, qMax(kw, .92) * cells, qMax(kw, .92) * cells, T, true, plan.deckFeet / 10, 1 / cells);
		dressLog << QString("The style scaled to the size asked for: %1 times as tall, %2 times as wide, %3 decks.")
				.arg(kz, 0, 'f', 2).arg(qMax(kw, .92), 0, 'f', 2).arg(T);
	}
	else if(s.scaleParts && !ownScale && (s.lengthFeet > 0 || s.widthFeet > 0))
	{
		PlanGenSettings natural = *in.s;
		natural.lengthFeet = natural.widthFeet = 0;
		natural.decks = 0;
		StyleInput nin = in;
		nin.s = &natural;
		// At its own size in the usual cells, whatever the ship's are.
		if(!building)
			nin.cellFeet = 5;
		style.fill(cv, nin);
		const double wantW = s.lengthFeet > 0 ? s.lengthFeet / plan.cellFeet : 0;
		const double wantD = s.widthFeet > 0 ? s.widthFeet / plan.cellFeet : 0;
		// What stands out past the hull (drives, a gun, wings) is part of the
		// ship's size.
		double x0 = 0, x1 = cv.W, y0 = 0, y1 = cv.D;
		for(const Canvas::Fit& f : cv.fits)
		{
			const PlanPiece& p = f.piece;
			const bool line = p.kind == "engine" || p.kind == "tube" || p.kind == "block";
			if(building || !line)
				continue;
			const double r = p.kind == "block" ? 0 : p.size;
			x0 = qMin(x0, qMin(p.x, p.x2));
			x1 = qMax(x1, qMax(p.x, p.x2));
			y0 = qMin(y0, qMin(p.y, p.y2) - r);
			y1 = qMax(y1, qMax(p.y, p.y2) + r);
		}
		double kx = wantW > 0 ? wantW / qMax(1.0, x1 - x0) : 0, ky = wantD > 0 ? wantD / qMax(1.0, y1 - y0) : 0;
		if(kx <= 0)
			kx = ky;
		if(ky <= 0)
			ky = building ? kx : SmallWidth(kx * plan.cellFeet / 5) * 5 / plan.cellFeet;
		int deckCount = s.decks > 0 ? s.decks : building ? qMax(1, int(std::round(cv.decks.size() * std::sqrt(kx * ky))))
				: GrownDecks(cv.decks.size(), std::sqrt(kx * ky), cv.tall, plan.cellFeet, plan.deckFeet);
		if(std::fabs(kx - 1) > .02 || std::fabs(ky - 1) > .02 || deckCount != cv.decks.size())
		{
			ScaleCanvas(cv, kx, ky, deckCount, !building, building ? 1 : plan.deckFeet / 10, building ? 1 : plan.cellFeet / 5);
			dressLog << QString("The style scaled to the size asked for: %1 times along, %2 across, %3 decks.")
					.arg(kx, 0, 'f', 2).arg(ky, 0, 'f', 2).arg(deckCount);
		}
	}
	else
	{
		// The parts keep their size, but not the decks: a hull stretched to
		// three times the length with its few decks is a plank.
		if(!building && !ownScale && s.decks <= 0 && (s.lengthFeet > 0 || s.widthFeet > 0))
		{
			double l = 0, w = 0;
			int n = 0;
			if(PlanGenStyleSize(s.kind, style.info.key, seed, l, w, n))
				varied.decks = GrownDecks(n, std::sqrt((s.lengthFeet > 0 ? s.lengthFeet / l : 1) * (s.widthFeet > 0 ? s.widthFeet / w : 1)),
						1, 5, 10);
		}
		style.fill(cv, in);
	}
	const QString look = s.look.isEmpty() ? style.info.look : s.look;
	if(building)
		if(const LookShape* shape = FindLookShape(look))
		{
			// Its own numbers, so that the layout of a seed stays the same.
			// A style with tiers of its own keeps them and its corners.
			LookShape ls = *shape;
			// Media screens in the place of the look's sign box.
			const bool city = style.info.key == "skyscraper" || style.info.key == "retail" || style.info.key == "shop";
			if((s.screens.isEmpty() ? city : s.screens != "none") && ls.roof && QLatin1String(ls.roof) == QLatin1String("sign"))
				ls.roof = 0;
			// A cathedral's spires would dwarf a shop.
			if((style.info.key == "retail" || style.info.key == "shop") && ls.roof && (QLatin1String(ls.roof) == QLatin1String("spire")
					|| (style.info.key == "shop" && QLatin1String(ls.roof) == QLatin1String("pinnacles"))))
				ls.roof = 0;
			if(style.info.key == "stepped" || style.info.key == "skyscraper")
			{
				ls.setback = ls.terrace = 0;
				ls.chamfer = -1;
			}
			Rng dress(seed * 2654435761u + 977);
			DressForLook(cv, ls, dress, in.stairCells, dressLog);
		}
	if(building)
	{
		Rng dress(seed * 2654435761u + 1977);
		DressBuilding(cv, dress, look, plan.cellFeet, plan.skinFeet, dressLog);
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
		// A rocket no taller than asked for: a short one has its least decks,
		// so its nose gives way (and the needle on it, 14 % of its height).
		if(style.info.key == "tailsitter" && s.lengthFeet > 0)
			for(Canvas::Fit& f : cv.fits)
				if(f.piece.kind == "stack" && f.piece.shape == "ogive")
					f.piece.height = qMin(f.piece.height, qMax(25.0, (s.lengthFeet - (f.piece.deck + 1) * plan.deckFeet) / 1.16));
		// Its fittings and surface detail, from numbers of their own, so
		// that a seed's layout stays the same.
		double over = 0;
		for(const Canvas::Fit& f : cv.fits)
			// (A turret's or a dish's second point is only where it looks.)
			for(double q : { f.piece.x, f.piece.y, cv.W - f.piece.x, cv.D - f.piece.y,
					(f.piece.x2 != 0 || f.piece.y2 != 0) && f.piece.kind != "turret" && f.piece.kind != "mast" ? qMin(f.piece.x2, qMin(f.piece.y2, qMin(cv.W - f.piece.x2, cv.D - f.piece.y2))) : 0.0 })
				over = qMax(over, -q);
		if(over > 1)
			GrowCanvas(cv, int(std::ceil(over)));
		// What stands out took it past the grid: again, with bigger cells.
		const int most = qMax(cv.W, cv.D) + 2 * kMargin;
		if(most > TriPlan::kMaxCells && plan.cellFeet < TriPlan::kBiggestCellFeet)
			return MakeTry(s, style, purpose, seed, std::ceil(plan.cellFeet * most / TriPlan::kMaxCells * 2 + .01) / 2);
		Rng dress(seed * 2654435761u + 977);
		DressShip(cv, dress, plan.cellFeet, plan.skinFeet, dressLog);
	}
	if(building && !cv.industry.isEmpty())
		plan.building.industry = cv.industry;
	if(building && cv.windowBudget > 120 && cv.decks.size() > 12)
	{
		// Up to a minute of a tower's build, for a sliver of sky above a window.
		plan.windowLining = false;
		dressLog << "The windows' linings are off: they would take most of the build's time for a tower.";
	}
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

		// Decks further apart than a room is high (a ship over a hundred decks
		// tall): rooms with a ceiling of their own.
		if(!building && plan.deckFeet > 12)
			plan.ceilingFeet = 9;
		Builder b(plan, c, rng, building, log);
		b.stairCells = in.stairCells;
		b.wantBays = s.bays;
		b.hangar = building || s.bays == "none" ? 0 : s.hangar;
		b.launchers = s.launchers;
		b.transporter = s.transporter ? 1 : 0;
		b.sickBay = s.sickBay ? 1 : 0;
		b.weaponBay = s.weapons && s.weaponBays != 0 ? 1 : 0;
		b.weaponBays = s.weapons ? s.weaponBays : 0;
		b.ftlDrives = plan.ftlDrive == "none" ? 0 : s.ftlDrives;
		b.bridge = s.bridge;
		b.bridgeTall = s.bridgeTall;
		b.volume = !building;
		b.Hull();
		b.FittedCells();
		b.CentreShaft(c);
		b.Corridors();
		if(s.shapeOnly)
		{
			b.Paint(look);
			t.log = dressLog + log;
			return t;
		}
		if(!building || c.lift)
			b.Lifts();
		b.workingTurrets = s.turrets && !building;
		b.Rooms();
		missing.clear();
		if(building)
		{
			b.NameBuildingRooms(purpose);
			if(c.lift)
				b.LiftStops();
		}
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
		if(!building)
		{
			b.NameHalls();
			b.AimTurrets();
		}
		if(building)
		{
			// "": the styles made for them.
			const bool city = style.info.key == "skyscraper" || style.info.key == "retail" || style.info.key == "shop";
			const QString screens = s.screens.isEmpty() ? QString(city ? "few" : "none") : s.screens;
			if(screens != "none" && !b.corridor.isEmpty() && !b.corridor.at(0).isEmpty())
				b.Screens(screens);
		}
		plan.Tidy();
		if(!building)
		{
			if(b.workingTurrets)
				b.WorkingTurrets();
			b.Arm(purpose);
			if(s.turrets)
			{
				const QString gunners = AddMissingGunners(plan);
				if(!gunners.isEmpty())
					log << gunners;
			}
			b.DropEmptyRooms();
		}
		floorCells = b.floorCells;
		roomCells = b.roomCells;
		stairFailures = b.stairFailures;
		noEntrance = b.noEntrance;
		baysMissing = b.baysMissing + b.unarmed;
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

	if(!building)
	{
		const double volume = PlanHullVolume(plan);
		if(volume > kMostHullVolume)
			t.log << QString("About %1 million cubic meters of hull: more than the game takes (104). Make it shorter or lower.")
					.arg(volume / 1e6, 0, 'f', 0);
	}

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
			if(Standing(style))
				lengthFeet = StandingFeet(cv, plan.deckFeet);
			return true;
		}
	return false;
}

bool PlanGenProportions(const QString& kind, const QString& style, quint32 seed, int from, double& lengthFeet, double& widthFeet,
		int& decks)
{
	double l = 0, w = 0;
	int n = 0;
	if(!PlanGenStyleSize(kind, style, seed, l, w, n) || l <= 0 || w <= 0)
		return false;
	double tall = 1;
	if(kind == "ship" && !Standing(style))
	{
		PlanGenSettings natural;
		natural.kind = kind;
		natural.style = style;
		Rng rng(seed);
		TriPlan plan;
		StyleInput in;
		in.s = &natural;
		in.rng = &rng;
		in.cellFeet = plan.cellFeet;
		in.stairCells = plan.StairCells(QString(), QString());
		Canvas cv;
		FindStyle(kind, style)->fill(cv, in);
		tall = cv.tall;
	}
	const bool plain = kind != "ship" || Standing(style);
	auto across = [&](double k) { return plain ? k : SmallWidth(k); };
	auto high = [&](double k) {
		if(plain)
			return qMax(1, int(std::round(n * k)));
		return GrownDecks(n, std::sqrt(k * across(k)), tall, 5, 10);
	};
	double k = from == 0 ? lengthFeet / l : 0;
	if(from != 0)
		// The size that gives the width or the decks asked for.
		for(k = .05; k < 200; k *= 1.01)
			if(from == 1 ? w * across(k) >= widthFeet : high(k) >= decks)
				break;
	if(from != 0)
		lengthFeet = l * k;
	if(from != 1)
		widthFeet = w * across(k);
	if(from != 2)
	{
		decks = high(k);
	}
	return true;
}

double PlanGenGroundLength(const QString& style, quint32 seed)
{
	// Every side within 119 ft of the origin: the middle of the grid, and the
	// lowest deck's floor (a ship on its tail is no taller than that).
	const double most = kGroundLimitFeet - 3;		// The skin.
	PlanGenSettings s;
	s.kind = "ship";
	s.style = style;
	s.seed = seed;
	s.shapeOnly = true;
	s.tries = 1;
	s.builds = 0;
	s.lengthFeet = Standing(style) ? most : 2 * most;
	for(int i = 0; i < 4; ++i)
	{
		const PlanGenResult res = GeneratePlan(s);
		if(!res.ok)
			break;
		const TriPlan& plan = res.plan;
		double out = 0;
		const double cx = plan.Width() / 2.0, cy = plan.Depth() / 2.0;
		for(int d = 0; d < plan.Decks(); ++d)
			for(int y = 0; y < plan.Depth(); ++y)
				for(int x = 0; x < plan.Width(); ++x)
					for(int k = 0; k < 4; ++k)
						if(plan.Hull(TriRef(d, x, y, k)))
						{
							out = qMax(out, qMax(std::fabs(x + .5 - cx), std::fabs(y + .5 - cy)) * plan.cellFeet + plan.cellFeet / 2);
							out = qMax(out, (d + 1) * plan.deckFeet);
						}
		for(const PlanPiece& p : plan.pieces)
		{
			const double r = p.kind == "engine" || p.kind == "tube" || p.kind == "stack" ? p.size : 0;
			for(const QPointF& q : { QPointF(p.x, p.y), p.x2 != 0 || p.y2 != 0 ? QPointF(p.x2, p.y2) : QPointF(p.x, p.y) })
				out = qMax(out, qMax(std::fabs(q.x() - cx), std::fabs(q.y() - cy) + r) * plan.cellFeet);
			if(p.kind == "fin")
				out = qMax(out, std::fabs(p.y - cy) * plan.cellFeet + std::fabs(p.height * std::sin(p.lean * M_PI / 180)));
			out = qMax(out, (p.base == "roof" ? p.deck + 1 : p.deck) * plan.deckFeet + p.lift
					+ (p.kind == "engine" || p.kind == "tube" ? r * plan.cellFeet
						: p.height * (p.kind == "stack" ? 1.16 : 1) * std::fabs(std::cos(p.lean * M_PI / 180))));		// (A nose cone has a needle on it.)
		}
		if(out <= most)
			break;
		s.lengthFeet *= qMax(.6, most / out * .99);
	}
	return std::floor(s.lengthFeet);
}

bool PlanGenSetSize(PlanGenSettings& s, const QString& size)
{
	if(s.kind != "ship")
		return false;
	const QString style = s.style.isEmpty() ? PlanGenStyles("ship").first().key : s.style;
	if(size == "planet")
		s.lengthFeet = PlanGenGroundLength(style, s.seed);
	else if(size == "medium")
		s.lengthFeet = 200 / .3048;
	else if(size == "biggest")
		s.lengthFeet = PlanGenBiggestLength(s);
	else
		return false;
	s.widthFeet = 0;
	s.decks = 0;
	return true;
}

double PlanGenBiggestLength(const PlanGenSettings& settings)
{
	PlanGenSettings s = settings;
	s.kind = "ship";
	s.shapeOnly = s.scaleParts = true;
	s.tries = 1;
	s.builds = s.decks = 0;
	s.widthFeet = 0;
	s.lengthFeet = 5100;		// The game's 1.6 km, and room for the skin.
	for(int i = 0; i < 4; ++i)
	{
		const PlanGenResult res = GeneratePlan(s);
		if(!res.ok)
			break;
		const double volume = PlanHullVolume(res.plan);
		// The game's 1.6 km are 800 m each way from the design's middle, and a
		// ship need not be in the middle of its grid (engines out astern).
		double reach = 0;
		for(int cx = 0; cx < res.plan.Width(); ++cx)
			for(int d = 0; d < res.plan.Decks(); ++d)
				for(int cy = 0; cy < res.plan.Depth(); ++cy)
					if(res.plan.Hull(TriRef(d, cx, cy, 0)))
						reach = qMax(reach, qMax(std::fabs(res.plan.Corner(cx, 0).x()), std::fabs(res.plan.Corner(cx + 1, 0).x())));
		for(const PlanPiece& p : res.plan.pieces)
			for(double x : { p.x, p.kind == "engine" || p.kind == "tube" || p.kind == "fin" ? p.x2 : p.x })
				reach = qMax(reach, std::fabs(x - res.plan.Width() / 2.0) * res.plan.cellFeet);
		// One that stands on its tail goes up from the ground plane: those
		// 800 m are its whole height, its nose and needle with it.
		if(Standing(s.style))
		{
			reach = res.plan.Decks() * res.plan.deckFeet;
			for(const PlanPiece& p : res.plan.pieces)
				if(p.kind == "stack" || p.kind == "mast" || p.kind == "block" || p.kind == "fin")
					reach = qMax(reach, res.plan.DeckFloor(p.base == "roof" ? p.deck + 1 : p.deck) + p.lift + p.height * (p.kind == "stack" ? 1.16 : 1));
		}
		if(reach > 2590)
		{
			s.lengthFeet *= 2570 / reach;
			continue;
		}
		if(volume < kMostHullVolume * .95)
			break;
		s.lengthFeet *= std::pow(kMostHullVolume * .9 / volume, 1 / 3.0);
	}
	return std::floor(s.lengthFeet / 10) * 10;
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
	if(!s.screens.isEmpty() && s.screens != "none" && s.screens != "few" && s.screens != "many")
	{
		result.error = "Media screens are none, few or many.";
		return result;
	}
	if(s.kind == "ship" && (s.weaponBays > 10 || s.ftlDrives > 2))
	{
		result.error = "A generated ship has at most 10 weapon bays (the game's limit of fire control stations) and 2 FTL drives.";
		return result;
	}
	if(!s.ftlDrive.isEmpty())
	{
		bool known = false;
		for(const QPair<QString, QString>& c : FtlDriveChoices())
			known = known || c.first == s.ftlDrive;
		if(!known)
		{
			result.error = QString("There is no FTL drive \"%1\".").arg(s.ftlDrive);
			return result;
		}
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
