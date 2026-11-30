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

	void Box(int deck, double x0, double y0, double x1, double y1, double chamfer = 0)
	{
		QPolygonF p;
		const double c = qMin(chamfer, qMin(x1 - x0, y1 - y0) / 2);
		if(c <= 0)
			p << QPointF(x0, y0) << QPointF(x1, y0) << QPointF(x1, y1) << QPointF(x0, y1);
		else
			p << QPointF(x0 + c, y0) << QPointF(x1 - c, y0) << QPointF(x1, y0 + c) << QPointF(x1, y1 - c)
			  << QPointF(x1 - c, y1) << QPointF(x0 + c, y1) << QPointF(x0, y1 - c) << QPointF(x0, y0 + c);
		decks[deck].hull << p;
	}
	void Poly(int deck, const QPolygonF& p) { decks[deck].hull << p; }
	void Corridor(int deck, int x0, int y0, int x1, int y1)
	{
		decks[deck].corridors << QRect(QPoint(qMin(x0, x1), qMin(y0, y1)), QPoint(qMax(x0, x1), qMax(y0, y1)));
	}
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
		const int far = cv.W - wd + r;
		cv.Corridor(d, r, r, east ? far + 1 : cv.W - 4, r + 1);
		cv.Corridor(d, r, r, r + 1, north ? cv.D - wd + r + 1 : cv.D - 4);
		if(east)
			cv.Corridor(d, far, r, far + 1, north ? cv.D - wd + r + 1 : cv.D - 4);
		if(north)
			cv.Corridor(d, r, cv.D - wd + r, far + 1, cv.D - wd + r + 1);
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
	const int decks = qMax(2, in.s->decks > 0 ? in.s->decks : 3);
	cv.W = Cells(in.s->lengthFeet > 0 ? in.s->lengthFeet : 220, in.cellFeet, 28);
	cv.D = Cells(in.s->widthFeet > 0 ? in.s->widthFeet : 110, in.cellFeet, 16);
	cv.decks.resize(decks);
	const double yc = cv.D / 2.0, h0 = std::floor(cv.D / 2.0);
	const int layers = decks - 1;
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
	// The tower over the aft part: the bridge on top.
	// On whole cells, so that its walls are straight cell edges the bridge's
	// windows can go in.
	const int tw = 2 * int(qBound(3.0, std::round(cv.D * rng.Range(.15, .2)), h0 - 3));
	const double tx0 = std::round(cv.W * rng.Range(.05, .09)) + (layers - 1) * 2;
	const double tx1 = tx0 + std::round(qMax(14.0, cv.W * rng.Range(.18, .24)));
	const double ty0 = std::floor(yc) - tw / 2;
	cv.Box(layers, tx0, ty0, tx1, ty0 + tw, 1);
	const int r = int(yc) - 1;
	cv.Corridor(layers, int(tx0) + 1, r, int(tx1) - 6, r + 1);
	cv.accent << qMakePair(layers, QPolygonF(QRectF(tx0, ty0, tx1 - tx0, tw)));
	Core c;
	c.deckLo = 0;
	c.deckHi = layers;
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
		add("ship", "cruiser", "Cruiser with pods", "A long hull tapering to the bow, the decks narrower upwards, "
				"engine pods on pylons aft.", "military_frigate", "", StyleCruiser);
		add("ship", "wedge", "Wedge with a tower", "A wedge narrowing to a point, each deck smaller, a tower aft "
				"with the bridge.", "military_frigate", "", StyleWedge);
		add("ship", "freighter", "Freighter", "A boxy hull with big holds and a bridge block on top at the bow.",
				"cargo_hauler", "", StyleFreighter);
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
	QVector<QSet<QPoint> >	corridor, core, solid;
	QVector<int>			hallRoom;
	QVector<QList<Region> >	regions;
	int					doorRow = 1, windowRow = 1;
	// For the score.
	int					floorCells = 0, roomCells = 0, lostCells = 0, stairFailures = 0, noEntrance = 0;

	Builder(TriPlan& p, const Canvas& c, Rng& r, bool b, QStringList& l) : plan(p), cv(c), rng(r), building(b), log(l) {}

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
			for(const QPolygonF& poly : polys)
				for(int i = 0; i < poly.size(); ++i)
				{
					const QPoint a = poly.at(i).toPoint(), b = poly.at((i + 1) % poly.size()).toPoint();
					const int dx = std::abs(b.x() - a.x()), dy = std::abs(b.y() - a.y());
					if(dx == 0 || dy == 0 || dx == dy)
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
		for(int d = 0; d < decks; ++d)
			corridor[d] -= solid.at(d);
		// Passages: out from their cell until the hull ends.
		for(const Canvas::Passage& pa : cv.passages)
		{
			if(pa.deck >= decks)
				continue;
			QPoint c = G(pa.from.x(), pa.from.y());
			while(Whole(pa.deck, c) && !solid.at(pa.deck).contains(c))
			{
				corridor[pa.deck].insert(c);
				c += pa.step;
			}
		}
		for(const Core& c : cv.cores)
			for(int d = c.deckLo; d <= c.deckHi && d < decks; ++d)
				for(const QPoint& p : CoreCells(c))
					if(Whole(d, p))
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
					if(Whole(d, p) && !corridor.at(d).contains(p) && !solid.at(d).contains(p) && !BySlope(d, p))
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

	// Ships: the template's rooms, the bridge forward on the top deck, the
	// engine rooms aft on the lowest, the rest by size; floor left over
	// becomes quarters and stores. Returns the template's rooms not placed.
	QStringList NameShipRooms(const QString& purpose)
	{
		const ShipTemplate* t = FindTemplate(purpose);
		QList<RoomSpec> specs;
		if(t)
			for(const RoomSpec& r : t->rooms)
				for(int i = 0; i < qMax(1, r.count); ++i)
					specs << r;
		struct Free { int deck; int index; };
		QList<Free> spare;
		for(int d = 0; d < regions.size(); ++d)
			for(int i = 0; i < regions.at(d).size(); ++i)
				if(regions.at(d).at(i).alive)
					spare << Free{ d, i };
		QHash<QString, int> counts;
		auto take = [&](int f, const RoomSpec& spec) {
			const Free fr = spare.takeAt(f);
			PaintRegion(fr.deck, regions[fr.deck][fr.index], AddRoom(spec.type, ++counts[spec.type]));
		};
		int topDeck = -1;
		for(const Free& f : spare)
			topDeck = qMax(topDeck, f.deck);
		// The bridge: the most forward room on the top deck.
		for(int s = 0; s < specs.size(); ++s)
			if(specs.at(s).type == "Bridge")
			{
				int best = -1;
				for(int f = 0; f < spare.size(); ++f)
					if(spare.at(f).deck == topDeck && (best < 0 || regions.at(topDeck).at(spare.at(f).index).Centre().x()
							> regions.at(topDeck).at(spare.at(best).index).Centre().x()))
						best = f;
				if(best >= 0)
				{
					take(best, specs.at(s));
					specs.removeAt(s);
				}
				break;
			}
		// The engine rooms: the most aft on deck 1.
		for(int s = 0; s < specs.size();)
		{
			if(specs.at(s).type != "Engine Room")
			{
				++s;
				continue;
			}
			int best = -1;
			for(int f = 0; f < spare.size(); ++f)
				if(spare.at(f).deck == 0 && (best < 0 || regions.at(0).at(spare.at(f).index).Centre().x()
						< regions.at(0).at(spare.at(best).index).Centre().x()))
					best = f;
			if(best < 0)
				break;
			take(best, specs.at(s));
			specs.removeAt(s);
		}
		// The rest: the most important first, each in the room nearest its size.
		std::stable_sort(specs.begin(), specs.end(), [](const RoomSpec& a, const RoomSpec& b) {
			return a.priority < b.priority;
		});
		const double cellArea = plan.cellFeet * plan.cellFeet;
		QStringList missing;
		for(const RoomSpec& spec : specs)
		{
			const double want = qMax(4.0, spec.sizeX * spec.sizeY / cellArea);
			int best = -1;
			double bestDiff = 1e30;
			for(int f = 0; f < spare.size(); ++f)
			{
				const double diff = std::fabs(regions.at(spare.at(f).deck).at(spare.at(f).index).cells.size() - want);
				if(diff < bestDiff)
				{
					bestDiff = diff;
					best = f;
				}
			}
			if(best < 0)
			{
				missing << spec.label;
				continue;
			}
			take(best, spec);
		}
		const char* fill[] = { "Crew Quarters", "Store", "Crew Quarters", "Galley", "Hold" };
		int i = 0;
		while(!spare.isEmpty())
		{
			RoomSpec spec;
			spec.type = fill[i++ % 5];
			take(0, spec);
		}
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
				if(Outside(0, c, s))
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
		plan.doors << door;
		// Its neighbour along the wall, if that is corridor with outside too.
		const QPoint along = (bestSide == TRI_S || bestSide == TRI_N) ? QPoint(1, 0) : QPoint(0, 1);
		for(const QPoint& n : { best + along, best - along })
			if(corridor.at(0).contains(n) && !core.at(0).contains(n) && Outside(0, n, bestSide))
			{
				door.cx = n.x();
				door.cy = n.y();
				plan.doors << door;
				break;
			}
	}

	void Windows()
	{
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
				const int row = windowRow++;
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
						w.row = mode == "all" ? row : windowRow++;
						plan.windows << w;
					}
			}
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
		QHash<QString, int> role;
		if(paints.isEmpty())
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
			role.insert(r.isEmpty() ? QString::number(i) : r, i == 0 ? 0 : plan.palette.size() - 1);
		}
		const int bands = role.value("bands", -1), accent = role.value("accent", -1);
		const int windows = role.contains("windows") ? role.value("windows") : -1;
		const int decks = cv.decks.size();
		auto paintDeck = [&](int d, int index) {
			for(int cy = 0; cy < plan.Depth(); ++cy)
				for(int cx = 0; cx < plan.Width(); ++cx)
					for(int k = 0; k < 4; ++k)
						if(plan.Hull(TriRef(d, cx, cy, k)))
							plan.SetPaint(TriRef(d, cx, cy, k), index);
		};
		if(building)
		{
			for(int d = 0; d < decks; ++d)
			{
				if(bands >= 0 && cv.bandDecks.contains(d))
					paintDeck(d, bands);
				else if(windows >= 0 && cv.decks.at(d).rooms)
					paintDeck(d, windows);
			}
			// The accent on the corner cells of every deck.
			if(accent >= 0)
				for(int d = 0; d < decks; ++d)
					for(int cy = 0; cy < plan.Depth(); ++cy)
						for(int cx = 0; cx < plan.Width(); ++cx)
						{
							const QPoint p(cx, cy);
							if(!Whole(d, p))
								continue;
							int out = 0;
							for(int s = 0; s < 4; ++s)
								out += Outside(d, p, s) ? 1 : 0;
							if(out >= 2)
								for(int k = 0; k < 4; ++k)
									plan.SetPaint(TriRef(d, cx, cy, k), accent);
						}
		}
		else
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
};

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
	}
	plan.name = QString("%1 %2").arg(style.info.label).arg(seed);
	StyleInput in;
	in.s = &s;
	in.rng = &rng;
	in.cellFeet = plan.cellFeet;
	in.stairCells = plan.StairCells(QString(), QString());
	Canvas cv;
	style.fill(cv, in);
	const int decks = qMax(1, cv.decks.size());
	plan.Resize(cv.W + 2 * kMargin, cv.D + 2 * kMargin);
	while(plan.Decks() < decks)
		plan.AddDeck();
	while(plan.Decks() > decks)
		plan.RemoveDeck(plan.Decks() - 1);

	Builder b(plan, cv, rng, building, t.log);
	b.stairCells = in.stairCells;
	b.Hull();
	b.Corridors();
	b.Rooms();
	QStringList missing;
	if(building)
		b.NameBuildingRooms(purpose);
	else
		missing = b.NameShipRooms(purpose);
	b.Doors();
	b.Entrance();
	b.Windows();
	b.JoinDecks();
	b.Paint(s.look.isEmpty() ? style.info.look : s.look);
	plan.Tidy();
	if(!missing.isEmpty())
		t.log << "Not placed (no room left for them): " + missing.join(", ") + ".";

	// The plan's own score: floor not in rooms, rooms the template wanted,
	// decks not joined, no way in.
	const double cover = b.floorCells > 0 ? double(b.roomCells) / b.floorCells : 0;
	int rooms = 0;
	for(const QList<Region>& regs : b.regions)
		for(const Region& r : regs)
			if(r.alive && r.room >= 0)
				++rooms;
	t.score = 100 * (1 - cover) + 60 * missing.size() + 300 * b.stairFailures + 500 * b.noEntrance + (rooms == 0 ? 1000 : 0);
	t.summary = QString("%1 decks, %2 rooms, %3 % of the floor in rooms").arg(decks).arg(rooms).arg(qRound(cover * 100));
	return t;
}

void BuildTry(Try& t)
{
	PlanBuildReport report;
	AuDesign* design = BuildPlanDesign(t.plan, PlanBuildOptions(), report);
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
		BuildTry(all[i]);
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
	if(progress)
		progress(steps, steps, "Done");
	return result;
}
