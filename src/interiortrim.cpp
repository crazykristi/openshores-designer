//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
// shipgen - room shapes of the interior styles: see interiortrim.h.
//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|

#include "interiortrim.h"
#include "interiorstyle.h"
#include "lights.h"
#include "triplan.h"
#include "audesign.h"
#include "auscparts.h"
#include <QHash>
#include <QPointF>
#include <QSet>
#include <QVector>
#include "names.h"
#include <algorithm>
#include <cmath>
#include <functional>

namespace {

const double kPi = 3.14159265358979323846;

//-- What a style has ---------------------------------------------------------------------------------------------------------

// A long thin slab along a wall: its depth from the wall, and its height range.
struct Slab
{
	double	depth = 0;
	double	z0 = 0, z1 = 0;			// From the floor; a negative z1 is that far under the ceiling.
	QColor	colour;
	bool	lamp = false;			// A light lens: it glows in the room's light colour.
};

// A pipe along the wall, a few inches round, with brackets to the wall.
struct Pipe
{
	double	out = .3;				// Its middle's distance from the wall.
	double	zUnderCeiling = .6;		// ... and below the ceiling.
	double	radius = .14;
	QColor	colour;
};

enum Spot { SPOT_None, SPOT_Handle, SPOT_Stencil, SPOT_Rib, SPOT_Wedge, SPOT_Screen };

struct Look
{
	double		bevel = 0;			// Corner fillers: length of their legs along the walls.
	bool		round = false;		// ... rounded rather than bevelled.
	QColor		corner;
	QList<Slab>	slabs;
	QList<Pipe>	pipes;
	Spot		spot = SPOT_None;
	double		spotEvery = 10;		// Feet between the spots, along a wall of at least that length.
	QColor		spotColour, spotColour2;
};

Slab MakeSlab(double depth, double z0, double z1, const QColor& colour, bool lamp = false)
{
	Slab s;
	s.depth = depth;
	s.z0 = z0;
	s.z1 = z1;
	s.colour = colour;
	s.lamp = lamp;
	return s;
}

// The shapes of each style, from its own colours. Inspired by the looks, drawn
// here from scratch.
bool LookOf(const InteriorStyle& style, Look& look)
{
	look = Look();
	look.corner = style.trim;
	if(style.key == "alliance")
	{
		// Clean and tall: a low skirting, a pale line under the ceiling, bevelled
		// corners and tall round view screens along the long walls.
		look.bevel = .7;
		look.slabs << MakeSlab(.08, 0, .45, style.trim) << MakeSlab(.05, .45, .5, style.accent)
				<< MakeSlab(.06, -.3, 0, style.ceiling.colour.lighter(110));
		look.spot = SPOT_Screen;
		look.spotEvery = 15;
		look.spotColour = style.trim.darker(130);
		look.spotColour2 = style.doors.glass;
	}
	else if(style.key == "imperial")
	{
		// Cold and hard: bevelled dark corners, a black skirting, a lit strip low
		// on the wall and wedge pilasters.
		look.bevel = 1.0;
		look.slabs << MakeSlab(.1, 0, .6, style.trim) << MakeSlab(.04, 1.0, 1.12, style.light, true)
				<< MakeSlab(.12, -.5, 0, QColor("#1f2124"));
		look.spot = SPOT_Wedge;
		look.spotEvery = 10;
		look.spotColour = QColor("#26282b");
	}
	else if(style.key == "rebel")
	{
		// Worn and bolted together: small bevels, a conduit along the wall's foot,
		// a ceiling duct and ribs.
		look.bevel = .5;
		look.slabs << MakeSlab(.16, 0, .5, style.trim) << MakeSlab(.04, .5, .6, style.accent);
		Pipe duct;
		duct.out = .22;
		duct.zUnderCeiling = .4;
		duct.radius = .2;
		duct.colour = style.trim.lighter(120);
		look.pipes << duct;
		look.spot = SPOT_Rib;
		look.spotEvery = 7.5;
		look.spotColour = style.trim.lighter(110);
	}
	else if(style.key == "federation")
	{
		// Soft and curved: rounded corners, a rounded skirting and a lit cove under
		// the ceiling that shines up and out, as indirect light.
		look.bevel = 1.3;
		look.round = true;
		look.slabs << MakeSlab(.1, 0, .35, style.trim) << MakeSlab(.04, .35, .42, style.accent)
				<< MakeSlab(.3, -.4, -.1, style.light, true);
	}
	else if(style.key == "expanse")
	{
		// Pipes, grab handles and stencils: bevelled corners, a heavy skirting with
		// a yellow line, two pipes along the ceiling, handles and stencilled marks.
		look.bevel = .6;
		look.slabs << MakeSlab(.12, 0, .6, style.trim) << MakeSlab(.03, .62, .78, style.accent);
		Pipe high, low;
		high.out = .28;
		high.zUnderCeiling = .5;
		high.radius = .14;
		high.colour = QColor("#5b6168");
		low.out = .28;
		low.zUnderCeiling = 1.0;
		low.radius = .1;
		low.colour = QColor("#6a5a42");
		look.pipes << high << low;
		look.spot = SPOT_Handle;
		look.spotEvery = 8;
		look.spotColour = QColor("#8a9096");
		look.spotColour2 = style.accent;
	}
	else
		return false;
	return true;
}

//-- Faces ----------------------------------------------------------------------------------------------------------------------

struct Mesh
{
	AuScFaceList	faces;
	int				tris = 0;
};

// One triangle, wound for the game: it sees a triangle from the side where
// (V2 - V0) x (V1 - V0) points, and that is away from 'ref'.
void Tri(Mesh& mesh, const AuPoint& a, const AuPoint& b, const AuPoint& c, const AuPoint& ref, const QColor& colour, float glow)
{
	AuPoint n = (b - a).Cross(c - a);
	const double len = n.Length();
	if(len < 1e-9)
		return;
	n = n / len;
	if(n.Dot((a + b + c) / 3.0 - ref) < 0)
		n = n * -1.0;
	const bool turn = (c - a).Cross(b - a).Dot(n) < 0;
	AuScFaceTri t(AuScPoint(a, 0.f, 0.f, n), AuScPoint(turn ? c : b, 0.f, 0.f, n), AuScPoint(turn ? b : c, 0.f, 0.f, n));
	t.SetPaint(colour);
	if(glow > 0)
		t.SetSelfIllumination(glow);
	mesh.faces.AddFace(t);
	++mesh.tris;
}

void Quad(Mesh& mesh, const AuPoint& a, const AuPoint& b, const AuPoint& c, const AuPoint& d, const AuPoint& ref,
		const QColor& colour, float glow)
{
	Tri(mesh, a, b, c, ref, colour, glow);
	Tri(mesh, a, c, d, ref, colour, glow);
}

const unsigned kNoCapFirst = 1u << 30, kNoCapLast = 1u << 29;

// A convex profile (a, b) pushed from c0 to c1, 'at' giving the design point of
// (a, b, c). A bit of 'skip' leaves out the side on that profile edge; the two
// ends can be left out too.
void Prism(Mesh& mesh, const std::function<AuPoint(double, double, double)>& at, const QList<QPointF>& profile, double c0,
		double c1, unsigned skip, const QColor& colour, float glow = 0)
{
	const int n = profile.size();
	QList<AuPoint> r0, r1;
	AuPoint middle(0, 0, 0);
	for(const QPointF& p : profile)
	{
		r0 << at(p.x(), p.y(), c0);
		r1 << at(p.x(), p.y(), c1);
		middle += r0.last() + r1.last();
	}
	middle = middle / double(2 * n);
	for(int i = 0; i < n; ++i)
		if(!(skip & (1u << i)))
			Quad(mesh, r0.at(i), r0.at((i + 1) % n), r1.at((i + 1) % n), r1.at(i), middle, colour, glow);
	for(int i = 1; i + 1 < n; ++i)
	{
		if(!(skip & kNoCapFirst))
			Tri(mesh, r0.at(0), r0.at(i), r0.at(i + 1), middle, colour, glow);
		if(!(skip & kNoCapLast))
			Tri(mesh, r1.at(0), r1.at(i), r1.at(i + 1), middle, colour, glow);
	}
}

QList<QPointF> Rect(double a0, double b0, double a1, double b1)
{
	return QList<QPointF>() << QPointF(a0, b0) << QPointF(a1, b0) << QPointF(a1, b1) << QPointF(a0, b1);
}

QList<QPointF> Disc(double ca, double cb, double radius, int sides)
{
	QList<QPointF> ring;
	for(int i = 0; i < sides; ++i)
	{
		const double a = (i + .5) * 2 * kPi / sides;
		ring << QPointF(ca + std::cos(a) * radius, cb + std::sin(a) * radius);
	}
	return ring;
}

//-- The walls ------------------------------------------------------------------------------------------------------------------

// A straight stretch of a room's wall, seen from inside: from a to b with the
// room on the left.
struct Run
{
	QPointF	a, d, n;				// Start, direction (unit), into the room (unit).
	double	length = 0;
	double	cutA = 0, cutB = 0;		// Taken by corner fillers at each end.
	bool	diagonal = false;
};

struct Wall
{
	QPointF	a, b;
};

QPoint Key(const QPointF& p)
{
	return QPoint(qRound(p.x() * 32), qRound(p.y() * 32));
}

// The room's walls on a deck as runs: every edge of its triangles that has no
// room of the same name across it, except where there is a door or window.
QList<Run> RunsOf(const TriPlan& plan, int room, int deck)
{
	QList<Wall> walls;
	for(int cy = 0; cy < plan.Depth(); ++cy)
		for(int cx = 0; cx < plan.Width(); ++cx)
			for(int k = 0; k < 4; ++k)
			{
				const TriRef t(deck, cx, cy, k);
				if(plan.Room(t) != room)
					continue;
				for(int e = 0; e < 3; ++e)
				{
					const TriRef across = plan.Across(t, e);
					if(plan.Valid(across) && plan.Room(across) == room)
						continue;
					// A door or a window in the edge: no trim along it.
					const int back = e == 1 ? 2 : e == 2 ? 1 : 0;
					bool opening = false;
					if(e == 0)
						opening = plan.DoorAt(deck, cx, cy, k) >= 0
								|| (plan.Valid(across) && plan.DoorAt(across.deck, across.cx, across.cy, across.k) >= 0);
					opening = opening || plan.WindowAt(deck, cx, cy, k, e) >= 0
							|| (plan.Valid(across) && plan.WindowAt(across.deck, across.cx, across.cy, across.k, back) >= 0);
					if(opening)
						continue;
					Wall w;
					plan.EdgeEnds(t, e, w.a, w.b);
					// The room on the left: swap if the triangle's centre is on the right.
					const QPointF d = w.b - w.a, inside = plan.TriCentre(t) - w.a;
					if(d.x() * inside.y() - d.y() * inside.x() < 0)
						std::swap(w.a, w.b);
					walls << w;
				}
			}
	// Join the collinear walls that meet end to start.
	QHash<QPair<int, int>, QList<int> > starts;
	for(int i = 0; i < walls.size(); ++i)
	{
		const QPoint k = Key(walls.at(i).a);
		starts[qMakePair(k.x(), k.y())] << i;
	}
	auto dirOf = [](const Wall& w) {
		const QPointF d = w.b - w.a;
		const double len = std::hypot(d.x(), d.y());
		return len > 1e-9 ? d / len : QPointF();
	};
	QVector<int> next(walls.size(), -1);
	QVector<bool> hasPrev(walls.size(), false);
	for(int i = 0; i < walls.size(); ++i)
	{
		const QPoint k = Key(walls.at(i).b);
		for(int j : starts.value(qMakePair(k.x(), k.y())))
		{
			const QPointF di = dirOf(walls.at(i)), dj = dirOf(walls.at(j));
			if(j != i && std::fabs(di.x() * dj.y() - di.y() * dj.x()) < 1e-3 && di.x() * dj.x() + di.y() * dj.y() > 0
					&& !hasPrev.at(j) && next.at(i) < 0)
			{
				next[i] = j;
				hasPrev[j] = true;
			}
		}
	}
	QList<Run> runs;
	for(int i = 0; i < walls.size(); ++i)
	{
		if(hasPrev.at(i))
			continue;
		int last = i;
		for(int guard = 0; next.at(last) >= 0 && guard < walls.size(); ++guard)
			last = next.at(last);
		Run r;
		r.a = walls.at(i).a;
		const QPointF d = walls.at(last).b - r.a;
		r.length = std::hypot(d.x(), d.y());
		if(r.length < .5)
			continue;
		r.d = d / r.length;
		r.n = QPointF(-r.d.y(), r.d.x());
		r.diagonal = std::fabs(r.d.x()) > .01 && std::fabs(r.d.y()) > .01;
		runs << r;
	}
	return runs;
}

// What AddInteriorTrim carries about the room it is in.
struct Context
{
	AuDesign*				design;
	const TriPlan*			plan;
	AuMatrix4x4				turn;
	AuPoint					shift;
	QList<Obstacle>			obstacles;
	int						faceLimit = 0;
	InteriorTrimResult*		result;
	bool					capped = false;
};

struct RoomCtx
{
	int						deck = 0;
	double					clear = 9;			// The room's height.
	QString					group;
	QColor					lamp;				// The light fittings' colour, turned down to the strength.
	QColor					lampPaint;
};

AuPoint ToDesign(const Context& c, const RoomCtx& r, const QPointF& p, double up)
{
	return c.turn.Project(AuPoint(p.x(), p.y(), c.plan->DeckFloor(r.deck) + c.plan->floorFeet / 2 + up)) + c.shift;
}

// Whether something stands in the box: of the run from u0 to u1, w0 to w1
// out from the wall, z0 to z1 up, with 'pad' round it.
bool Taken(Context& c, const RoomCtx& r, const Run& run, double u0, double u1, double w0, double w1, double z0, double z1,
		double pad = .05)
{
	AuPoint mn(1e30, 1e30, 1e30), mx(-1e30, -1e30, -1e30);
	for(double u : { u0, u1 })
		for(double w : { w0, w1 })
			for(double z : { z0, z1 })
			{
				const AuPoint p = ToDesign(c, r, run.a + run.d * u + run.n * w, z);
				mn = mn.Min(p);
				mx = mx.Max(p);
			}
	return ObstacleHit(c.obstacles, mn - AuPoint(pad, pad, pad), mx + AuPoint(pad, pad, pad));
}

// Puts the mesh in the design as a part of its own.
bool AddMesh(Context& c, const RoomCtx& r, Mesh& mesh, bool lamp)
{
	if(mesh.faces.isEmpty())
		return false;
	if(c.faceLimit > 0 && c.result->faces + mesh.tris > c.faceLimit)
	{
		c.capped = true;
		return false;
	}
	bool added = false;
	if(lamp)
	{
		AuScLightLens lens;
		lens.AddFaces(mesh.faces);
		lens.SetLightColor(r.lamp);
		lens.SetGroupName(r.group);
		added = lens.IsValid() && c.design->Parts().AddPart(lens) != 0;
	}
	else
	{
		AuScMesh part;
		part.AddFaces(mesh.faces);
		part.SetGroupName(r.group);
		added = part.IsValid() && c.design->Parts().AddPart(part) != 0;
	}
	if(added)
	{
		++c.result->parts;
		c.result->faces += mesh.tris;
	}
	return added;
}

// A corner of the room (a left turn from one run into the next) filled with a
// bevel or a rounded quarter, from the floor up to the ceiling.
bool AddCorner(Context& c, const RoomCtx& r, const Look& look, const Run& in, const Run& out, const QPointF& at, double leg)
{
	const QPointF p0 = at - in.d * leg, p2 = at + out.d * leg;
	QList<QPointF> curve;
	const int segments = look.round ? 4 : 1;
	for(int i = 0; i <= segments; ++i)
	{
		const double t = double(i) / segments, s = 1 - t;
		curve << p0 * (s * s) + at * (2 * s * t) + p2 * (t * t);
	}
	// A bevel is the straight cut across; a rounded corner bends towards the corner.
	if(!look.round)
		curve = QList<QPointF>() << p0 << p2;
	AuPoint mn(1e30, 1e30, 1e30), mx(-1e30, -1e30, -1e30);
	for(const QPointF& q : { at, p0, p2 })
		for(double z : { 0.0, r.clear })
		{
			const AuPoint p = ToDesign(c, r, q, z);
			mn = mn.Min(p);
			mx = mx.Max(p);
		}
	if(ObstacleHit(c.obstacles, mn - AuPoint(.08, .08, .0), mx + AuPoint(.08, .08, .0)))
		return false;
	Mesh mesh;
	const AuPoint ref = ToDesign(c, r, at, r.clear / 2);
	for(int i = 0; i + 1 < curve.size(); ++i)
		Quad(mesh, ToDesign(c, r, curve.at(i), 0), ToDesign(c, r, curve.at(i + 1), 0), ToDesign(c, r, curve.at(i + 1), r.clear),
				ToDesign(c, r, curve.at(i), r.clear), ref, look.corner, 0);
	return AddMesh(c, r, mesh, false);
}

// The free pieces of a run for a strip of depth w over heights z0 to z1: from
// u0 to u1 in pieces of at most 'most' feet, keeping a foot-long sample free.
struct Piece
{
	double	u0 = 0, u1 = 0;
	bool	capFirst = false, capLast = false;		// A free end, where the shape would be open.
};

QList<Piece> FreePieces(Context& c, const RoomCtx& r, const Run& run, double w, double z0, double z1, double most)
{
	QList<Piece> pieces;
	const double from = run.cutA + .02, to = run.length - run.cutB - .02;
	if(to - from < 1)
		return pieces;
	const int steps = qMax(1, int(std::ceil((to - from) / 1.0)));
	const double step = (to - from) / steps;
	double start = -1;
	auto close = [&](double end) {
		if(start < 0)
			return;
		double u = start;
		const int count = qMax(1, int(std::ceil((end - start) / most)));
		for(int i = 0; i < count; ++i)
		{
			const double u1 = start + (end - start) * (i + 1) / count;
			if(u1 - u >= .8)
			{
				Piece p;
				p.u0 = u;
				p.u1 = u1;
				p.capFirst = i == 0;
				p.capLast = i == count - 1;
				pieces << p;
			}
			u = u1;
		}
		start = -1;
	};
	for(int i = 0; i < steps; ++i)
	{
		const double u0 = from + i * step, u1 = u0 + step;
		if(Taken(c, r, run, u0, u1, 0, w, z0, z1))
			close(u0);
		else if(start < 0)
			start = u0;
	}
	close(to);
	return pieces;
}

void AddSlabsAndPipes(Context& c, const RoomCtx& r, const Look& look, const Run& run)
{
	// Each slab at its height: low on the wall, high under the ceiling.
	// A piece is one part for the low slabs, one for the high ones and one for
	// the lamps, so its box stays small.
	auto zOf = [&](const Slab& s, double& z0, double& z1) {
		z0 = s.z0 < 0 ? r.clear + s.z0 : s.z0;
		z1 = s.z1 <= 0 && s.z1 != s.z0 ? r.clear + s.z1 : s.z1;
		if(s.z0 < 0 && s.z1 == 0)
			z1 = r.clear;
	};
	const double most = run.diagonal ? 5 : 16;
	for(int group = 0; group < 3; ++group)
	{
		// 0: low, 1: high, 2: lamps.
		QList<Slab> some;
		double zLow = 1e30, zHigh = -1e30, deepest = 0;
		for(const Slab& s : look.slabs)
		{
			double z0, z1;
			zOf(s, z0, z1);
			const int g = s.lamp ? 2 : (z0 + z1) / 2 < r.clear / 2 ? 0 : 1;
			if(g != group)
				continue;
			some << s;
			zLow = qMin(zLow, z0);
			zHigh = qMax(zHigh, z1);
			deepest = qMax(deepest, s.depth);
		}
		if(group == 1)
			for(const Pipe& p : look.pipes)
			{
				zLow = qMin(zLow, r.clear - p.zUnderCeiling - p.radius);
				zHigh = qMax(zHigh, r.clear - p.zUnderCeiling + p.radius);
				deepest = qMax(deepest, p.out + p.radius);
			}
		if(some.isEmpty() && (group != 1 || look.pipes.isEmpty()))
			continue;
		const auto pieces = FreePieces(c, r, run, deepest, zLow, zHigh, most);
		for(const Piece& piece : pieces)
		{
			// A pipe is a long thing: a stub of it between two windows looks like a mistake.
			if(group == 1 && !look.pipes.isEmpty() && piece.u1 - piece.u0 < 4)
				continue;
			Mesh mesh;
			auto at = [&](double w, double z, double u) { return ToDesign(c, r, run.a + run.d * u + run.n * w, z); };
			for(const Slab& s : some)
			{
				double z0, z1;
				zOf(s, z0, z1);
				// The back is on the wall; the bottom on the floor and the top
				// on the ceiling are not seen.
				// Nor the ends, which meet the next piece, a corner or a door frame.
				unsigned skip = (1u << 3) | kNoCapFirst | kNoCapLast;
				if(z0 < .01)
					skip |= 1u << 0;
				if(z1 > r.clear - .01)
					skip |= 1u << 2;
				Prism(mesh, at, Rect(0, z0, s.depth, z1), piece.u0, piece.u1, skip, s.lamp ? r.lampPaint : s.colour,
						s.lamp ? 1.f : 0.f);
			}
			if(group == 1)
				for(const Pipe& p : look.pipes)
				{
					const double zc = r.clear - p.zUnderCeiling;
					Prism(mesh, at, Disc(p.out, zc, p.radius, 5), piece.u0, piece.u1,
							(piece.capFirst ? 0u : kNoCapFirst) | (piece.capLast ? 0u : kNoCapLast), p.colour);
					// A bracket to the wall about every ten feet, on the pipe nearest the
					// ceiling only, as a block seen from the front and below.
					if(&p == &look.pipes.first())
					{
						const int brackets = qMax(2, int(std::ceil((piece.u1 - piece.u0) / 10.0)) + 1);
						for(int i = 0; i < brackets; ++i)
						{
							const double u = piece.u0 + .1 + (piece.u1 - piece.u0 - .2) * i / (brackets - 1);
							Prism(mesh, at, Rect(0, zc - .05, p.out - p.radius * .6, zc + .05), u - .05, u + .05,
									(1u << 3) | (1u << 2) | kNoCapFirst | kNoCapLast, p.colour.darker(120));
						}
					}
				}
			AddMesh(c, r, mesh, group == 2);
		}
	}
}

// What stands on the wall here and there: handles, stencils, ribs, wedges,
// round view screens.
void AddSpots(Context& c, const RoomCtx& r, const Look& look, const Run& run, int& placedOnRoom, int& left)
{
	if(look.spot == SPOT_None)
		return;
	const double room = run.length - run.cutA - run.cutB;
	const double margin = look.spot == SPOT_Screen ? 1.6 : 1.0;
	if(room < 2 * margin + .5 || run.length < look.spotEvery * .6)
		return;
	const int count = qMax(1, int(std::floor((room - 2 * margin) / look.spotEvery)) + 1);
	for(int i = 0; i < count && left > 0; ++i)
	{
		const double u = run.cutA + (count == 1 ? room / 2 : margin + (room - 2 * margin) * i / (count - 1));
		auto alongWall = [&](double w, double z, double uu) { return ToDesign(c, r, run.a + run.d * uu + run.n * w, z); };
		auto acrossWall = [&](double uu, double z, double w) { return alongWall(w, z, uu); };
		Mesh mesh;
		switch(look.spot)
		{
		case SPOT_Handle:
		{
			// A grab handle at hand height: a bar on two posts, then three painted
			// bars of a stencilled mark above it on every other one.
			if(Taken(c, r, run, u - .8, u + .8, 0, .4, 3.8, 4.2))
				continue;
			const double zc = 4.0, h = .05;
			Prism(mesh, alongWall, Rect(.22, zc - h, .22 + 2 * h, zc + h), u - .6, u + .6, 0, look.spotColour);
			for(double post : { u - .6, u + .5 })
				Prism(mesh, alongWall, Rect(0, zc - h, .22, zc + h), post, post + .1, 1u << 3, look.spotColour);
			if(i % 2 == 0 && !Taken(c, r, run, u - .5, u + .5, 0, .1, 5.5, 6.2))
				for(int bar = 0; bar < 3; ++bar)
				{
					const double uu = u - .3 + bar * .3;
					Prism(mesh, alongWall, Rect(0, 5.6, .015, 6.1), uu - .06, uu + .06, 1u << 3, look.spotColour2);
				}
			break;
		}
		case SPOT_Rib:
		{
			if(Taken(c, r, run, u - .25, u + .25, 0, .3, .4, r.clear - .3))
				continue;
			Prism(mesh, alongWall, Rect(0, .5, .22, r.clear - .5), u - .2, u + .2, 1u << 3, look.spotColour);
			break;
		}
		case SPOT_Wedge:
		{
			// A wedge pilaster, three faces high: floor to ceiling.
			if(Taken(c, r, run, u - .7, u + .7, 0, .45, .05, r.clear - .05))
				continue;
			const QPointF p[4] = { QPointF(u - .7, 0), QPointF(u - .3, .4), QPointF(u + .3, .4), QPointF(u + .7, 0) };
			const AuPoint ref = alongWall(0, r.clear / 2, u);
			for(int e = 0; e < 3; ++e)
				Quad(mesh, acrossWall(p[e].x(), 0, p[e].y()), acrossWall(p[e + 1].x(), 0, p[e + 1].y()),
						acrossWall(p[e + 1].x(), r.clear, p[e + 1].y()), acrossWall(p[e].x(), r.clear, p[e].y()), ref,
						look.spotColour, 0);
			break;
		}
		case SPOT_Screen:
		{
			// A tall round view screen: a frame ring and a dark glass disc in it.
			const double zc = qMin(4.7, r.clear - 1.5), radius = 1.0;
			if(Taken(c, r, run, u - radius - .1, u + radius + .1, 0, .2, zc - radius - .1, zc + radius + .1))
				continue;
			Prism(mesh, acrossWall, Disc(u, zc, radius + .12, 8), 0, .08, kNoCapFirst, look.spotColour);
			Prism(mesh, acrossWall, Disc(u, zc, radius - .02, 8), .08, .11, kNoCapFirst, look.spotColour2, .45f);
			break;
		}
		default:
			break;
		}
		if(AddMesh(c, r, mesh, false))
		{
			++placedOnRoom;
			--left;
		}
	}
}

} // namespace

bool RoomHasShapes(const TriPlan& plan, const PlanRoom& room)
{
	InteriorStyle style;
	if(IsLiftRoomType(room.type) || !FindInteriorStyle(RoomInteriorStyle(plan, room), style))
		return false;
	Look look;
	if(!LookOf(style, look))
		return false;
	return room.shapes == "on" || (room.shapes.isEmpty() && plan.interiorShapes);
}

InteriorTrimResult AddInteriorTrim(AuDesign& design, const TriPlan& plan, const QList<TrimRoom>& rooms,
		const AuMatrix4x4& turn, const AuPoint& shift, int faceLimit)
{
	InteriorTrimResult result;
	Context c;
	c.design = &design;
	c.plan = &plan;
	c.turn = turn;
	c.shift = shift;
	c.faceLimit = faceLimit;
	c.result = &result;
	bool any = false;
	for(const TrimRoom& tr : rooms)
		if(tr.room >= 0 && tr.room < plan.rooms.size() && RoomHasShapes(plan, plan.rooms.at(tr.room)))
			any = true;
	if(!any)
		return result;
	c.obstacles = RoomObstacles(design);
	QSet<int> roomsDone;
	int corners = 0, spots = 0;
	for(const TrimRoom& tr : rooms)
	{
		if(tr.room < 0 || tr.room >= plan.rooms.size())
			continue;
		const PlanRoom& room = plan.rooms.at(tr.room);
		if(!RoomHasShapes(plan, room))
			continue;
		InteriorStyle style;
		Look look;
		if(!FindInteriorStyle(RoomInteriorStyle(plan, room), style) || !LookOf(style, look))
			continue;
		RoomCtx r;
		r.deck = tr.deck;
		r.clear = plan.deckFeet - plan.floorFeet;
		r.group = tr.group;
		// The lamps' colour as the ceiling lights have it, turned down to the strength.
		QColor colour = room.lightColour.isValid() ? room.lightColour : plan.lightColour;
		if(!room.lightColour.isValid() && plan.lightColour == QColor(255, 244, 228))
			colour = style.light;
		const double strength = qBound(.05, plan.lightStrength, 1.0);
		r.lamp = QColor(qRound(colour.red() * strength), qRound(colour.green() * strength), qRound(colour.blue() * strength));
		r.lampPaint = colour.lighter(115);
		QList<Run> runs = RunsOf(plan, tr.room, tr.deck);
		const int before = result.parts;
		// The corners first: the strips then start after them.
		if(look.bevel > 0)
		{
			QHash<QPair<int, int>, QList<int> > starts;
			for(int i = 0; i < runs.size(); ++i)
			{
				const QPoint k = Key(runs.at(i).a);
				starts[qMakePair(k.x(), k.y())] << i;
			}
			for(int i = 0; i < runs.size(); ++i)
			{
				const QPointF end = runs.at(i).a + runs.at(i).d * runs.at(i).length;
				const QPoint k = Key(end);
				const QList<int> following = starts.value(qMakePair(k.x(), k.y()));
				if(following.size() != 1)
					continue;
				const int j = following.first();
				if(j == i)
					continue;
				const Run& in = runs.at(i);
				const Run& out = runs.at(j);
				const double cross = in.d.x() * out.d.y() - in.d.y() * out.d.x();
				const double dot = in.d.x() * out.d.x() + in.d.y() * out.d.y();
				// A left turn between 30 and 120 degrees: a corner of the room.
				if(cross < .5 || dot < -.5)
					continue;
				const double leg = qMin(look.bevel, qMin(in.length, out.length) * .4);
				if(leg < .3)
					continue;
				if(AddCorner(c, r, look, in, out, end, leg))
				{
					runs[i].cutB = leg;
					runs[j].cutA = leg;
					++corners;
				}
			}
		}
		// Only a few of the larger things in a room: they cost the most faces.
		int left = look.spot == SPOT_Screen ? 2 : look.spot == SPOT_Handle ? 5 : 8;
		for(const Run& run : runs)
		{
			AddSlabsAndPipes(c, r, look, run);
			AddSpots(c, r, look, run, spots, left);
		}
		if(result.parts > before)
			roomsDone << tr.room;
	}
	result.rooms = roomsDone.size();
	if(result.parts)
		result.notes << QString("Room shapes: %1 part(s) and %2 faces in %3 room(s) (%4 corner(s), %5 on the walls); they are for "
				"the eye only: the rooms' voids and walk paths are as they were.")
				.arg(result.parts).arg(result.faces).arg(result.rooms).arg(corners).arg(spots);
	if(c.capped)
		result.warnings << QString("Room shapes stop at %1 faces, the face budget; the rooms after that have none.")
				.arg(faceLimit);
	return result;
}
