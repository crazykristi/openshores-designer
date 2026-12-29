//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
// shipgen - building pieces (#24); see pieces.h.
//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|

#include "pieces.h"

#include <QLineF>
#include <QPointF>
#include <QHash>
#include <QMap>
#include <QSet>
#include <QVector>
#include <functional>
#include <algorithm>
#include <cmath>

#include "aether.h"
#include "interior.h"
#include "pieceparts.h"

namespace {

const double kPi = 3.14159265358979323846;

AuPoint Unit(const AuPoint& v)
{
	const double l = v.Length();
	return l > 1e-9 ? v / l : v;
}

void Tri(AuScFaceList& faces, const AuPoint& a, const AuPoint& b, const AuPoint& c)
{
	AuPoint n = (b - a).Cross(c - a);
	const double len = n.Length();
	if(len < 1e-9)
		return;
	n = n / len;
	faces.AddFace(AuScFaceTri(AuScPoint(a, 0.f, 0.f, n), AuScPoint(b, 0.f, 0.f, n), AuScPoint(c, 0.f, 0.f, n)));
}

void Quad(AuScFaceList& faces, const AuPoint& a, const AuPoint& b, const AuPoint& c, const AuPoint& d)
{
	Tri(faces, a, b, c);
	Tri(faces, a, c, d);
}

// The same few pseudo-random numbers every time for a place, so that a
// crystal cluster does not change between builds.
struct Rng
{
	quint32 s;
	explicit Rng(quint32 seed) : s(seed * 2654435761u + 12345u) {}
	double Next()
	{
		s = s * 1664525u + 1013904223u;
		return double((s >> 8) & 0xffff) / 65536.0;
	}
	double Range(double lo, double hi) { return lo + (hi - lo) * Next(); }
};

// A solid of revolution about the vertical axis through 'c' from a closed
// loop of (radius, height) points taken in order round the cut; a step along
// the axis itself makes no faces. Wound as a hull.
AuScFaceList Revolve(const QList<QPointF>& loop, const AuPoint& c, int sides)
{
	AuScFaceList faces;
	auto at = [&](int i, const QPointF& p) {
		const double a = 2 * kPi * i / sides;
		return AuPoint(c.x + p.x() * cos(a), c.y + p.x() * sin(a), c.z + p.y());
	};
	for(int k = 0; k < loop.size(); ++k)
	{
		const QPointF p = loop.at(k), q = loop.at((k + 1) % loop.size());
		if(p.x() < 1e-6 && q.x() < 1e-6)
			continue;
		for(int i = 0; i < sides; ++i)
			Quad(faces, at(i, p), at(i + 1, p), at(i + 1, q), at(i, q));
	}
	OrientAsHull(faces);
	return faces;
}

// A bar of rectangular section swept along a path: 'w' half the width along
// the section's first side (across the path and 'ref'), 'h' half the width
// along 'ref'. A closed path joins its ends; an open one is capped. Wound as
// a hull.
AuScFaceList Sweep(const QList<AuPoint>& path, double w, double h, const AuPoint& ref, bool closed)
{
	AuScFaceList faces;
	const int n = path.size();
	if(n < 2)
		return faces;
	QList<QList<AuPoint> > rings;
	for(int i = 0; i < n; ++i)
	{
		AuPoint t;
		if(closed)
			t = path.at((i + 1) % n) - path.at((i + n - 1) % n);
		else
			t = path.at(qMin(n - 1, i + 1)) - path.at(qMax(0, i - 1));
		t = Unit(t);
		AuPoint side = Unit(t.Cross(ref));
		if(side.Length() < 0.5)
			side = Unit(t.Cross(AuPoint(1, 0, 0)));
		const AuPoint vert = Unit(side.Cross(t));
		const AuPoint c = path.at(i);
		rings << (QList<AuPoint>() << c + side * w + vert * h << c - side * w + vert * h << c - side * w - vert * h
				<< c + side * w - vert * h);
	}
	const int last = closed ? n : n - 1;
	for(int i = 0; i < last; ++i)
	{
		const QList<AuPoint>& a = rings.at(i);
		const QList<AuPoint>& b = rings.at((i + 1) % n);
		for(int j = 0; j < 4; ++j)
			Quad(faces, a[j], b[j], b[(j + 1) % 4], a[(j + 1) % 4]);
	}
	if(!closed)
	{
		const QList<AuPoint>& a = rings.first();
		const QList<AuPoint>& b = rings.last();
		Quad(faces, a[0], a[1], a[2], a[3]);
		Quad(faces, b[0], b[3], b[2], b[1]);
	}
	OrientAsHull(faces);
	return faces;
}

// A convex solid from its corners and the corner loops of its faces: each
// triangle is turned to face away from the middle. Wound as a hull.
AuScFaceList Convex(const QList<AuPoint>& pts, const QList<QList<int> >& polys)
{
	AuPoint mid(0, 0, 0);
	for(const AuPoint& p : pts)
		mid += p;
	mid = mid / double(pts.size());
	AuScFaceList faces;
	for(const QList<int>& poly : polys)
		for(int i = 1; i + 1 < poly.size(); ++i)
		{
			AuPoint a = pts.at(poly.at(0)), b = pts.at(poly.at(i)), c = pts.at(poly.at(i + 1));
			if((b - a).Cross(c - a).Dot((a + b + c) / 3.0 - mid) < 0)
				std::swap(b, c);
			Tri(faces, a, b, c);
		}
	OrientAsHull(faces);
	return faces;
}

// A closed solid from rings of points (the first and last may be one point:
// a tip), capped from the middles. Wound as a hull.
AuScFaceList Loft(const QList<QList<AuPoint> >& rings)
{
	AuScFaceList faces;
	for(int r = 0; r + 1 < rings.size(); ++r)
	{
		const QList<AuPoint>& a = rings.at(r);
		const QList<AuPoint>& b = rings.at(r + 1);
		if(a.size() == 1 && b.size() == 1)
			continue;
		if(a.size() == 1)
		{
			for(int i = 0; i < b.size(); ++i)
				Tri(faces, a[0], b[(i + 1) % b.size()], b[i]);
			continue;
		}
		if(b.size() == 1)
		{
			for(int i = 0; i < a.size(); ++i)
				Tri(faces, a[i], a[(i + 1) % a.size()], b[0]);
			continue;
		}
		for(int i = 0; i < a.size(); ++i)
		{
			const int j = (i + 1) % a.size();
			Quad(faces, a[i], a[j], b[j], b[i]);
		}
	}
	auto cap = [&faces](const QList<AuPoint>& ring, bool first) {
		if(ring.size() < 3)
			return;
		AuPoint c(0, 0, 0);
		for(const AuPoint& p : ring)
			c += p;
		c = c / double(ring.size());
		for(int i = 0; i < ring.size(); ++i)
		{
			const int j = (i + 1) % ring.size();
			if(first)
				Tri(faces, c, ring[j], ring[i]);
			else
				Tri(faces, c, ring[i], ring[j]);
		}
	};
	cap(rings.first(), true);
	cap(rings.last(), false);
	OrientAsHull(faces);
	return faces;
}

// A rectangular frustum or box: the bottom rectangle (x0..x1, y0..y1) at
// z0 and the top one, inset, at z1; with 'mid' set, a rectangle between them
// ('inMid' in at 'zMid') makes it one solid with a break in its slope.
AuScFaceList RectFrustum(double x0, double y0, double x1, double y1, double z0, double inX, double inY, double z1,
		double inMidX = -1, double inMidY = -1, double zMid = 0)
{
	auto rect = [&](double ix, double iy, double z) {
		return QList<AuPoint>() << AuPoint(x0 + ix, y0 + iy, z) << AuPoint(x1 - ix, y0 + iy, z)
				<< AuPoint(x1 - ix, y1 - iy, z) << AuPoint(x0 + ix, y1 - iy, z);
	};
	QList<QList<AuPoint> > rings;
	rings << rect(0, 0, z0);
	if(inMidX >= 0)
		rings << rect(inMidX, inMidY, zMid);
	rings << rect(inX, inY, z1);
	return Loft(rings);
}

QList<AuPoint> RingAt(const AuPoint& c, double r, int sides, double phase = 0)
{
	QList<AuPoint> ring;
	if(r <= 1e-6)
		return ring << c;
	for(int i = 0; i < sides; ++i)
	{
		const double a = phase + 2 * kPi * i / sides;
		ring << AuPoint(c.x + r * cos(a), c.y + r * sin(a), c.z);
	}
	return ring;
}

// One shard: a prism with a pointed top, with a flat foot ('floating' false)
// or a point at each end, leaning 'lean' degrees towards 'turn' (radians).
AuScFaceList Shard(const AuPoint& base, double r, double body, double tip, int sides, bool floating, double lean, double turn)
{
	QList<QList<AuPoint> > rings;
	if(floating)
		rings << (QList<AuPoint>() << base) << RingAt(base + AuPoint(0, 0, tip), r, sides);
	else
		rings << RingAt(base, r * .85, sides);
	rings << RingAt(base + AuPoint(0, 0, (floating ? tip : 0) + body), r, sides)
		  << (QList<AuPoint>() << base + AuPoint(0, 0, (floating ? tip : 0) + body + tip));
	if(!floating)
		rings.insert(1, RingAt(base + AuPoint(0, 0, body * .12), r, sides));
	AuScFaceList faces = Loft(rings);
	if(lean != 0)
		KitRotate(faces, base, AuPoint(-sin(turn), cos(turn), 0), lean);
	return faces;
}

int Sides(int lod, int a, int b, int c)
{
	return lod <= 0 ? a : lod == 1 ? b : c;
}

//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
// The pieces.

// A dome (or a flat saucer) on the point 'c' at its base. Glass: a thin
// hollow shell, a lens when a saucer. The lattice: iron ribs from the rim to
// the top and round it at each ring.
void MakeDome(PieceFaces& pf, const PlanPiece& p, const AuPoint& c, double R, int lod)
{
	const int S = Sides(lod, 6, 8, 12), rings = Sides(lod, 2, 2, 3);
	const bool saucer = p.shape == "saucer";
	const double H = p.shape == "half" ? R * .5 : R;
	const double hs = R * .22;			// A saucer: the rim's height over its lowest point.
	const double glass = qMax(.3, p.thick);
	// The outer surface, from the rim to the top, pushed out by 'off'.
	auto outer = [&](int k, double off) {
		const double a = (kPi / 2) * k / rings;
		return saucer ? QPointF((R + off) * cos(a), hs + (hs + off) * sin(a)) : QPointF((R + off) * cos(a), (H + off) * sin(a));
	};
	QList<QPointF> loop;
	if(saucer)
	{
		for(int k = rings; k >= 1; --k)
		{
			const double a = (kPi / 2) * k / rings;
			loop << QPointF(R * cos(a), hs - hs * sin(a));
		}
		for(int k = 0; k <= rings; ++k)
			loop << outer(k, 0);
	}
	else
	{
		const double ih = qMax(.2, H - glass);
		loop << QPointF(R - glass, 0);
		for(int k = 0; k <= rings; ++k)
			loop << outer(k, 0);
		for(int k = rings; k >= 1; --k)
		{
			const double a = (kPi / 2) * k / rings;
			loop << QPointF((R - glass) * cos(a), ih * sin(a));
		}
	}
	pf.glass.AddFaces(Revolve(loop, c, S));
	if(p.style != "lattice")
		return;
	const double rw = glass, rt = glass * 1.3;
	for(int i = 0; i < S; i += 2)
	{
		const double a = 2 * kPi * i / S;
		QList<AuPoint> path;
		for(int k = 0; k <= rings; ++k)
		{
			const QPointF q = outer(k, rt * .5);
			path << AuPoint(c.x + q.x() * cos(a), c.y + q.x() * sin(a), c.z + q.y());
		}
		pf.structure.AddFaces(Sweep(path, rt, rw, AuPoint(-sin(a), cos(a), 0), false));
	}
	// Rings round it: at the rim, and one more with the finest detail.
	for(int k = 0; k < (lod == 0 ? 0 : lod == 1 ? 1 : 2); ++k)
	{
		const QPointF q = outer(k, rt * .5);
		pf.structure.AddFaces(Sweep(RingAt(c + AuPoint(0, 0, q.y()), q.x(), S), rt, rw, AuPoint(0, 0, 1), true));
	}
}

// A slim translucent needle on the point 'c'.
void MakeSpire(PieceFaces& pf, const AuPoint& c, double r, double height, int lod)
{
	const int sides = Sides(lod, 4, 5, 6);
	QList<QList<AuPoint> > rings;
	rings << RingAt(c, r, sides) << RingAt(c + AuPoint(0, 0, height * .45), r * .55, sides)
		  << RingAt(c + AuPoint(0, 0, height * .8), r * .22, sides) << (QList<AuPoint>() << c + AuPoint(0, 0, height));
	pf.crystal.AddFaces(Loft(rings));
}

// Shards of crystal round the point 'c', 'r' across, the tallest 'height'.
void MakeCrystal(PieceFaces& pf, const PlanPiece& p, const AuPoint& c, double r, double height, int lod)
{
	const int sides = Sides(lod, 5, 5, 6), count = Sides(lod, 3, 4, 5);
	const bool floating = p.shape == "floating";
	Rng rng(quint32(qRound(p.x * 8) * 7919 + qRound(p.y * 8) * 104729 + p.deck * 31));
	const double lift = floating ? height * .35 : 0;
	for(int i = 0; i < count; ++i)
	{
		const double turn = i == 0 ? 0 : 2 * kPi * (i - 1) / (count - 1) + rng.Range(-.4, .4);
		const double at = i == 0 ? 0 : r * rng.Range(.7, 1.0);
		const double h = i == 0 ? height : height * rng.Range(.35, .7);
		const double rad = i == 0 ? r * .32 : r * rng.Range(.16, .26);
		const double tip = h * .28, body = qMax(.5, h - (floating ? 2 : 1) * tip);
		const AuPoint base = c + AuPoint(cos(turn) * at, sin(turn) * at, lift * (i == 0 ? 1 : rng.Range(.5, 1.3)));
		pf.crystal.AddFaces(Shard(base, rad, body, tip, sides, floating, floating ? 0 : (i == 0 ? 0 : rng.Range(6, 14)), turn));
	}
}

// A column, one solid of revolution: a flared foot (with the finest detail),
// a tapering shaft, and a capital flaring out to the top. One solid, so that
// nothing inside it is hidden faces.
void MakeColumn(PieceFaces& pf, const AuPoint& c, double r, double height, int lod)
{
	const int sides = Sides(lod, 5, 6, 8);
	const double flare = qBound(.4, height * .09, 1.4);
	QList<QPointF> loop;
	loop << QPointF(0, 0);
	if(lod >= 2)
		loop << QPointF(r * 1.4, 0) << QPointF(r, flare);
	else
		loop << QPointF(r, 0);
	loop << QPointF(r * .86, height - flare) << QPointF(r * 1.4, height) << QPointF(0, height);
	pf.structure.AddFaces(Revolve(loop, c, sides));
}

// An arch from a to b (at the ground), its crown 'height' up. Round: a
// semicircle; pointed: two arcs of the span's radius. Returns the springing
// height (z) and fills the path.
double ArchPath(const AuPoint& a, const AuPoint& b, double height, bool pointed, int steps, QList<AuPoint>& path)
{
	const AuPoint d = b - a;
	const double span = d.Length();
	const AuPoint u = d / span;
	const double rise = pointed ? span * .866 : span / 2;
	const double spring = a.z + qMax(.5, height - rise);
	auto at = [&](double s, double z) { return AuPoint(a.x + u.x * s, a.y + u.y * s, spring + z); };
	if(!pointed)
	{
		for(int i = 0; i <= steps; ++i)
		{
			const double th = kPi * i / steps;
			path << at(span / 2 - span / 2 * cos(th), span / 2 * sin(th));
		}
	}
	else
	{
		const int half = qMax(2, steps / 2);
		// The left half is an arc about the right-hand springing point.
		for(int i = 0; i <= half; ++i)
		{
			const double th = kPi - (kPi / 3) * i / half;
			path << at(span + span * cos(th), span * sin(th));
		}
		for(int i = 1; i <= half; ++i)
		{
			const double th = (kPi / 3) - (kPi / 3) * i / half;
			path << at(span * cos(th), span * sin(th));
		}
	}
	return spring;
}

void MakeArch(PieceFaces& pf, const PlanPiece& p, const AuPoint& a, const AuPoint& b, double span, double height, int lod,
		double cellFeet)
{
	const bool pointed = p.style == "pointed";
	const int steps = Sides(lod, 6, 8, 10);
	int n = 1;
	if(p.shape == "row")
		n = qMax(1, qRound(span / qMax(1.0, p.spacing * cellFeet)));
	const AuPoint d = Unit(b - a), normal(-d.y, d.x, 0);
	const double band = qMax(.3, p.thick), depth = band * 1.5;
	double spring = a.z;
	for(int i = 0; i < n; ++i)
	{
		QList<AuPoint> path;
		spring = ArchPath(a + d * (span * i / n), a + d * (span * (i + 1) / n), height, pointed, steps, path);
		pf.structure.AddFaces(Sweep(path, band / 2, depth, normal, false));
	}
	// The piers: at each end of a single arch, between the arches of a row.
	for(int i = 0; i <= n; ++i)
	{
		const AuPoint foot = a + d * (span * i / n);
		pf.structure.AddFaces(Sweep(QList<AuPoint>() << foot << AuPoint(foot.x, foot.y, spring), band * .65, depth, normal, false));
	}
}

// A roof over the rectangle x0..x1, y0..y1 (feet) standing on z0: a solid
// cap, 'rise' high, with an eave of 'eave'.
void MakeRoof(PieceFaces& pf, const PlanPiece& p, double x0, double y0, double x1, double y1, double z0, double rise,
		double eave)
{
	x0 -= eave;
	y0 -= eave;
	x1 += eave;
	y1 += eave;
	const double w = x1 - x0, d = y1 - y0;
	const bool alongX = w >= d;
	const double s = alongX ? d : w;			// The short side.
	if(p.shape == "mansard")
	{
		// A steep lower slope, then a shallow one, then a flat top.
		const double h1 = rise * .72, h2 = rise - h1;
		const double in1 = qMin(s / 2 - .5, h1 * .38), in2 = qMin(s / 2 - in1 - .25, h2 * 1.9);
		pf.structure.AddFaces(RectFrustum(x0, y0, x1, y1, z0, in1 + qMax(0.0, in2), in1 + qMax(0.0, in2), z0 + rise, in1, in1, z0 + h1));
		return;
	}
	QList<AuPoint> pts;
	QList<QList<int> > f;
	pts << AuPoint(x0, y0, z0) << AuPoint(x1, y0, z0) << AuPoint(x1, y1, z0) << AuPoint(x0, y1, z0);
	const double mx = (x0 + x1) / 2, my = (y0 + y1) / 2;
	const bool hipped = p.shape == "hipped";
	const double hip = hipped ? s / 2 : 0;
	if(alongX)
	{
		pts << AuPoint(x0 + hip, my, z0 + rise) << AuPoint(x1 - hip, my, z0 + rise);
		f << (QList<int>() << 0 << 1 << 2 << 3) << (QList<int>() << 0 << 1 << 5 << 4) << (QList<int>() << 3 << 2 << 5 << 4);
		f << (QList<int>() << 0 << 3 << 4) << (QList<int>() << 1 << 2 << 5);
	}
	else
	{
		pts << AuPoint(mx, y0 + hip, z0 + rise) << AuPoint(mx, y1 - hip, z0 + rise);
		f << (QList<int>() << 0 << 1 << 2 << 3) << (QList<int>() << 0 << 3 << 5 << 4) << (QList<int>() << 1 << 2 << 5 << 4);
		f << (QList<int>() << 0 << 1 << 4) << (QList<int>() << 3 << 2 << 5);
	}
	pf.structure.AddFaces(Convex(pts, f));
}

// A glass barrel vault over the rectangle, its span across the short side:
// a thin shell, with iron ribs across it and a ridge beam.
void MakeFrame(PieceFaces& pf, const PlanPiece& p, double x0, double y0, double x1, double y1, double z0, double rise,
		double cellFeet, int lod)
{
	const bool alongX = (x1 - x0) >= (y1 - y0);
	const double span = alongX ? y1 - y0 : x1 - x0, run = alongX ? x1 - x0 : y1 - y0;
	const int N = Sides(lod, 6, 8, 10);
	const double glass = .3, hw = span / 2;
	// The section in (across, up), from the right-hand foot over the top to
	// the left-hand foot and back along the inside.
	QList<QPointF> sec;
	for(int k = 0; k <= N; ++k)
	{
		const double a = kPi * k / N;
		sec << QPointF(hw * cos(a), rise * sin(a));
	}
	for(int k = N; k >= 0; --k)
	{
		const double a = kPi * k / N;
		sec << QPointF((hw - glass) * cos(a), (rise - glass) * sin(a));
	}
	// u across, v up, w along: the axes in plan space.
	const AuPoint mid((x0 + x1) / 2, (y0 + y1) / 2, z0);
	const AuPoint eU = alongX ? AuPoint(0, 1, 0) : AuPoint(-1, 0, 0), eV(0, 0, 1), eW = eU.Cross(eV);
	auto at = [&](const QPointF& q, double w) { return mid + eU * q.x() + eV * q.y() + eW * (w - run / 2); };
	AuScFaceList g;
	const int n = sec.size();
	for(int j = 0; j < n; ++j)
		Quad(g, at(sec.at(j), 0), at(sec.at((j + 1) % n), 0), at(sec.at((j + 1) % n), run), at(sec.at(j), run));
	for(int k = 0; k < N; ++k)
	{
		const int o0 = k, o1 = k + 1, i0 = n - 1 - k, i1 = n - 2 - k;
		Quad(g, at(sec.at(o0), run), at(sec.at(o1), run), at(sec.at(i1), run), at(sec.at(i0), run));
		Quad(g, at(sec.at(o0), 0), at(sec.at(i0), 0), at(sec.at(i1), 0), at(sec.at(o1), 0));
	}
	OrientAsHull(g);
	pf.glass.AddFaces(g);
	// The ribs across, evenly from end to end.
	const double rw = qMax(.25, p.thick), rt = rw * 1.4;
	const int most = Sides(lod, 3, 5, 8);
	const int ribs = qBound(2, qRound(run / qMax(1.0, p.spacing * cellFeet)) + 1, most);
	for(int i = 0; i < ribs; ++i)
	{
		const double w = ribs > 1 ? run * i / (ribs - 1) : run / 2;
		QList<AuPoint> path;
		for(int k = 0; k <= N; ++k)
		{
			const double a = kPi * k / N;
			path << at(QPointF((hw + rt * .5) * cos(a), (rise + rt * .5) * sin(a)), w);
		}
		pf.structure.AddFaces(Sweep(path, rt, rw, eW, false));
	}
	if(lod > 0)
		pf.structure.AddFaces(Sweep(QList<AuPoint>() << at(QPointF(0, rise + rt * .5), 0) << at(QPointF(0, rise + rt * .5), run),
				rw, rt, AuPoint(0, 0, 1), false));
}

// The default of a number left at 0.
double Or(double v, double fallback)
{
	return v > 0 ? v : fallback;
}

QPointF Feet(const TriPlan& plan, double x, double y)
{
	return plan.CellPointToWorld(x, y);
}

}	// namespace

//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
// The kinds.

const QList<PieceKindInfo>& PieceKinds()
{
	static const QList<PieceKindInfo> kinds = QList<PieceKindInfo>{
		{ "dome", "Dome (glass)", "full,half,saucer", "solid,lattice",
				"Glass over the point: a hemisphere (full), half as high (half) or a flat disc (saucer); solid glass or "
				"glass with iron ribs (lattice). A shell: hollow, so it can stand over a walkway or a plaza. Drag for "
				"the radius." },
		{ "spire", "Spire (translucent)", "", "",
				"A slim, translucent, softly lit needle on the point. Drag for the width of its foot." },
		{ "crystal", "Crystal shards", "cluster,floating", "",
				"Translucent, softly lit crystal shards leaning out from the point: standing on the ground (cluster) or "
				"hung over it (floating). Calm: nothing flashes. Drag for how far across." },
		{ "column", "Column", "", "", "One column on the point." },
		{ "colonnade", "Colonnade", "row,ring", "",
				"Columns with a beam on top: in a row from one point to another, or in a ring (drag for its radius)." },
		{ "arch", "Arch", "single,row", "round,pointed",
				"An arch from one point to another (over a doorway, or freestanding), or a row of arches along the "
				"line, an arcade." },
		{ "roof", "Roof shape", "pitched,hipped,mansard", "",
				"A roof over a rectangle: pitched (a gable), hipped, or mansard (a steep slope under a shallow one)." },
		{ "frame", "Glass vault with iron ribs", "", "",
				"A barrel vault of glass over a rectangle, with iron ribs across it and a ridge beam." },
		{ "strip", "Light strip", "", "",
				"A thin strip of soft light from one point to another, on the ground (or higher up, with a height)." },
	} + PartKinds();
	return kinds;
}

const PieceKindInfo* FindPieceKind(const QString& kind)
{
	for(const PieceKindInfo& k : PieceKinds())
		if(kind == QLatin1String(k.kind))
			return &k;
	return 0;
}

QStringList PieceShapes(const QString& kind)
{
	const PieceKindInfo* k = FindPieceKind(kind);
	return k && *k->shapes ? QString(k->shapes).split(',') : QStringList();
}

QStringList PieceStyles(const QString& kind)
{
	const PieceKindInfo* k = FindPieceKind(kind);
	return k && *k->styles ? QString(k->styles).split(',') : QStringList();
}

PiecePick PiecePickOf(const PlanPiece& piece)
{
	if(IsPartKind(piece.kind))
		return PartPick(piece);
	if(piece.kind == "dome" || piece.kind == "spire" || piece.kind == "crystal")
		return PickRadius;
	if(piece.kind == "colonnade")
		return piece.shape == "ring" ? PickRadius : PickLine;
	if(piece.kind == "arch" || piece.kind == "strip")
		return PickLine;
	if(piece.kind == "roof" || piece.kind == "frame")
		return PickRect;
	return PickPoint;
}

PlanPiece PieceFilled(const TriPlan& plan, PlanPiece p)
{
	const double cf = plan.cellFeet, df = plan.deckFeet;
	const QStringList shapes = PieceShapes(p.kind), styles = PieceStyles(p.kind);
	if(!shapes.isEmpty() && !shapes.contains(p.shape))
		p.shape = shapes.first();
	if(!styles.isEmpty() && !styles.contains(p.style))
		p.style = styles.first();
	if(shapes.isEmpty())
		p.shape.clear();
	if(styles.isEmpty())
		p.style.clear();
	const double lenCells = QLineF(p.x, p.y, p.x2, p.y2).length();
	if(IsPartKind(p.kind))
		FillPart(plan, p);
	else if(p.kind == "dome")
	{
		p.size = Or(p.size, 4);
		p.thick = Or(p.thick, .35);
	}
	else if(p.kind == "spire")
	{
		p.size = Or(p.size, .9);
		p.height = Or(p.height, 12 * cf);
	}
	else if(p.kind == "crystal")
	{
		p.size = Or(p.size, 1.6);
		p.height = Or(p.height, 5.5 * cf);
	}
	else if(p.kind == "column" || p.kind == "colonnade")
	{
		p.thick = Or(p.thick, qMax(.8, cf * .28));
		p.height = Or(p.height, df * 1.2);
		p.spacing = Or(p.spacing, 2.5);
		if(p.kind == "colonnade" && p.shape == "ring")
			p.size = Or(p.size, 4);
	}
	else if(p.kind == "arch")
	{
		p.thick = Or(p.thick, .7);
		p.spacing = Or(p.spacing, 2);
		const double span = lenCells * cf;
		const double rise = p.style == "pointed" ? span * .866 : span / 2;
		p.height = Or(p.height, qMax(df * .9, rise + df * .4));
	}
	else if(p.kind == "roof")
	{
		p.thick = Or(p.thick, 1.5);
		const double s = qMin(qAbs(p.x2 - p.x), qAbs(p.y2 - p.y)) * cf;
		p.height = Or(p.height, p.shape == "mansard" ? qBound(6.0, s * .4, 16.0) : qBound(3.0, s * .3, 30.0));
	}
	else if(p.kind == "frame")
	{
		p.thick = Or(p.thick, .35);
		p.spacing = Or(p.spacing, 2);
		p.height = Or(p.height, qMax(4.0, qMin(qAbs(p.x2 - p.x), qAbs(p.y2 - p.y)) * cf * .35));
	}
	else if(p.kind == "strip")
	{
		p.thick = Or(p.thick, .3);
		p.height = p.height > 0 ? p.height : .15;
	}
	if(p.kind == "roof" || p.kind == "frame")
	{
		if(p.x2 < p.x)
			std::swap(p.x, p.x2);
		if(p.y2 < p.y)
			std::swap(p.y, p.y2);
	}
	return p;
}

bool SnapArchToDoor(const TriPlan& plan, PlanPiece& arch, double nearX, double nearY, int doorIndex, bool keepHeight,
		QString* why, int* usedDoor)
{
	auto fail = [&](const QString& text) {
		if(why)
			*why = text;
		return false;
	};
	if(arch.kind != "arch")
		return fail("only an arch snaps to a door");
	const int deck = doorIndex >= 0 && doorIndex < plan.doors.size() ? plan.doors.at(doorIndex).deck : arch.deck;
	const QPointF here = plan.CellPointToWorld(nearX, nearY);
	// The runs of joined doors on the deck (as the build cuts them), each by
	// its first door's index, with its ends and middle.
	struct Run { int first; QList<int> doors; QPointF a, b, mid; };
	QList<Run> runs;
	QSet<int> seen;
	for(int i = 0; i < plan.doors.size(); ++i)
	{
		const PlanDoor& d = plan.doors.at(i);
		if(seen.contains(i) || d.deck != deck || d.skip || !d.Passable())
			continue;
		Run run;
		run.first = i;
		QList<int> todo;
		todo << i;
		seen << i;
		while(!todo.isEmpty())
		{
			const int j = todo.takeFirst();
			run.doors << j;
			for(int k = 0; k < plan.doors.size(); ++k)
				if(!seen.contains(k) && !plan.doors.at(k).skip && plan.DoorsJoin(plan.doors.at(j), plan.doors.at(k)))
				{
					seen << k;
					todo << k;
				}
		}
		// The two ends furthest apart over every door's edge.
		QList<QPointF> ends;
		for(int j : run.doors)
		{
			QPointF e0, e1;
			const PlanDoor& dj = plan.doors.at(j);
			plan.EdgeEnds(TriRef(dj.deck, dj.cx, dj.cy, dj.side), 0, e0, e1);
			ends << e0 << e1;
		}
		double best = -1;
		for(const QPointF& p : ends)
			for(const QPointF& q : ends)
			{
				const QPointF dd = p - q;
				const double len = QPointF::dotProduct(dd, dd);
				if(len > best)
				{
					best = len;
					run.a = p;
					run.b = q;
				}
			}
		run.mid = (run.a + run.b) / 2;
		runs << run;
	}
	int pick = -1;
	double bestDist = 1e30;
	for(int r = 0; r < runs.size(); ++r)
	{
		const Run& run = runs.at(r);
		if(doorIndex >= 0 ? run.doors.contains(doorIndex) : true)
		{
			const QPointF dd = run.mid - here;
			const double dist = std::sqrt(QPointF::dotProduct(dd, dd));
			if(doorIndex >= 0 || (dist < bestDist && dist <= QLineF(run.a, run.b).length() / 2 + plan.cellFeet * 1.5))
			{
				bestDist = dist;
				pick = r;
				if(doorIndex >= 0)
					break;
			}
		}
	}
	if(pick < 0)
		return fail(doorIndex >= 0 ? QString("door %1 cannot be spanned (it is a window or a balcony, or left out)").arg(doorIndex)
				: QString("there is no door near %1,%2 on deck %3").arg(nearX).arg(nearY).arg(deck + 1));
	const Run& run = runs.at(pick);
	// The opening as the build cuts it (planbuild.cpp): a run of one is a cell
	// less half a foot (at most 10 feet) wide, a wider one the run less a foot;
	// up to 8 feet over the floor, or the ceiling less half a foot for a wide one.
	const double s = plan.cellFeet;
	const bool bay = run.doors.size() > 1;
	const double width = bay ? run.doors.size() * s - 1.0 : qMin(10.0, s - 0.5);
	const double z0 = plan.floorFeet / 2, z1 = plan.deckFeet - plan.floorFeet / 2;
	// The ground the arch stands on is a skin's thickness lower than the floor.
	const double top = (bay ? z1 - 0.5 : z0 + qMin(8.0, z1 - z0 - 0.5)) + qMax(0.0, plan.skinFeet) + .1;
	PlanPiece f = PieceFilled(plan, arch);
	const bool pointed = f.style == "pointed";
	const double pier = qMax(.3, f.thick) * .65;
	const double span = width + 2 * pier + .1;
	const double rise = pointed ? span * .866 : span / 2;
	QPointF dir = run.b - run.a;
	const double len = std::sqrt(QPointF::dotProduct(dir, dir));
	if(len < 1e-6)
		return fail("the door has no width");
	dir /= len;
	const QPointF e0 = run.mid - dir * (span / 2), e1 = run.mid + dir * (span / 2);
	const QPointF c0 = (e0 - plan.CellPointToWorld(0, 0)) / s, c1 = (e1 - plan.CellPointToWorld(0, 0)) / s;
	auto round3 = [](double v) { return qRound(v * 1000) / 1000.0; };
	arch.deck = deck;
	arch.shape = "single";
	arch.x = round3(c0.x());
	arch.y = round3(c0.y());
	arch.x2 = round3(c1.x());
	arch.y2 = round3(c1.y());
	if(!keepHeight || arch.height <= 0)
		arch.height = round3(top + .1 + rise);
	if(usedDoor)
		*usedDoor = run.first;
	return true;
}

QString PieceProblem(const TriPlan& plan, const PlanPiece& raw)
{
	const PieceKindInfo* info = FindPieceKind(raw.kind);
	if(!info)
		return QString("'%1' is not a kind of piece (%2)").arg(raw.kind).arg([] {
			QStringList names;
			for(const PieceKindInfo& k : PieceKinds())
				names << k.kind;
			return names.join(", ");
		}());
	if(!raw.shape.isEmpty() && !PieceShapes(raw.kind).contains(raw.shape))
		return QString("a %1 has no shape '%2' (%3)").arg(raw.kind).arg(raw.shape).arg(PieceShapes(raw.kind).join(", "));
	if(!raw.style.isEmpty() && !PieceStyles(raw.kind).contains(raw.style))
		return QString("a %1 has no style '%2' (%3)").arg(raw.kind).arg(raw.style).arg(PieceStyles(raw.kind).join(", "));
	if(raw.kind == "screen" && !plan.IsBuilding())
		return "a media screen is for buildings";
	const PlanPiece p = PieceFilled(plan, raw);
	const double len = QLineF(p.x, p.y, p.x2, p.y2).length();
	switch(PiecePickOf(p))
	{
	case PickLine:
		if(len < .4)
			return QString("a %1 needs a line of at least half a cell (x,y to x2,y2)").arg(p.kind);
		break;
	case PickRect:
		if(qMin(qAbs(p.x2 - p.x), qAbs(p.y2 - p.y)) < (IsPartKind(p.kind) ? .1 : 1))
			return QString("a %1 needs a rectangle at least a cell each way (x,y to x2,y2)").arg(p.kind);
		break;
	default:
		break;
	}
	return QString();
}

//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
// Making one.

PieceFaces MakePiece(const TriPlan& plan, const PlanPiece& raw, double zBase, int lod)
{
	PieceFaces pf;
	if(!PieceProblem(plan, raw).isEmpty())
		return pf;
	const PlanPiece p = PieceFilled(plan, raw);
	const double cf = plan.cellFeet;
	const QPointF a = Feet(plan, p.x, p.y), b = Feet(plan, p.x2, p.y2);
	const AuPoint c(a.x(), a.y(), zBase);
	if(IsPartKind(p.kind))
		MakePart(pf, plan, p, zBase, lod);
	else if(p.kind == "dome")
		MakeDome(pf, p, c, p.size * cf, lod);
	else if(p.kind == "spire")
		MakeSpire(pf, c, p.size * cf, p.height, lod);
	else if(p.kind == "crystal")
		MakeCrystal(pf, p, c, p.size * cf, p.height, lod);
	else if(p.kind == "column")
		MakeColumn(pf, c, p.thick, p.height, lod);
	else if(p.kind == "colonnade")
	{
		const double beamW = p.thick * 1.35, beamH = qBound(.4, p.height * .07, 1.2);
		if(p.shape == "ring")
		{
			const double R = p.size * cf;
			const int n = qMax(4, qRound(2 * kPi * R / qMax(1.0, p.spacing * cf)));
			QList<AuPoint> top;
			for(int i = 0; i < n; ++i)
			{
				const double th = 2 * kPi * i / n;
				MakeColumn(pf, AuPoint(c.x + R * cos(th), c.y + R * sin(th), zBase), p.thick, p.height, lod);
				top << AuPoint(c.x + R * cos(th), c.y + R * sin(th), zBase + p.height + beamH);
			}
			pf.structure.AddFaces(Sweep(top, beamW, beamH, AuPoint(0, 0, 1), true));
		}
		else
		{
			const double len = QLineF(a, b).length();
			const int n = qMax(2, qRound(len / qMax(1.0, p.spacing * cf)) + 1);
			for(int i = 0; i < n; ++i)
			{
				const double t = double(i) / (n - 1);
				MakeColumn(pf, AuPoint(a.x() + (b.x() - a.x()) * t, a.y() + (b.y() - a.y()) * t, zBase), p.thick, p.height, lod);
			}
			// The beam overhangs the end columns a little.
			const AuPoint d = Unit(AuPoint(b.x() - a.x(), b.y() - a.y(), 0)) * (beamW * .6);
			pf.structure.AddFaces(Sweep(QList<AuPoint>() << AuPoint(a.x(), a.y(), zBase + p.height + beamH) - d
					<< AuPoint(b.x(), b.y(), zBase + p.height + beamH) + d, beamW, beamH, AuPoint(0, 0, 1), false));
		}
	}
	else if(p.kind == "arch")
		MakeArch(pf, p, c, AuPoint(b.x(), b.y(), zBase), QLineF(a, b).length(), p.height, lod, cf);
	else if(p.kind == "roof")
		MakeRoof(pf, p, qMin(a.x(), b.x()), qMin(a.y(), b.y()), qMax(a.x(), b.x()), qMax(a.y(), b.y()), zBase, p.height, p.thick);
	else if(p.kind == "frame")
		MakeFrame(pf, p, qMin(a.x(), b.x()), qMin(a.y(), b.y()), qMax(a.x(), b.x()), qMax(a.y(), b.y()), zBase, p.height, cf, lod);
	else if(p.kind == "strip")
	{
		const double h = .1;
		pf.light.AddFaces(Sweep(QList<AuPoint>() << AuPoint(a.x(), a.y(), zBase + p.height + h) << AuPoint(b.x(), b.y(), zBase + p.height + h),
				p.thick, h, AuPoint(0, 0, 1), false));
	}
	return pf;
}

QList<AuScFaceList> SplitSolids(const AuScFaceList& faces)
{
	auto key = [](const AuPoint& p) {
		return QString("%1,%2,%3").arg(qRound64(p.x * 1000)).arg(qRound64(p.y * 1000)).arg(qRound64(p.z * 1000));
	};
	QList<const AuScFace*> list;
	for(const AuScFace* f : faces)
		list << f;
	QVector<int> parent(list.size());
	for(int i = 0; i < parent.size(); ++i)
		parent[i] = i;
	std::function<int(int)> root = [&](int i) {
		while(parent[i] != i)
			i = parent[i] = parent[parent[i]];
		return i;
	};
	QHash<QString, int> first;
	for(int i = 0; i < list.size(); ++i)
		for(int v = 0; v < list.at(i)->VertexCount(); ++v)
		{
			const QString k = key(list.at(i)->Vertex(v));
			auto it = first.find(k);
			if(it == first.end())
				first.insert(k, i);
			else
				parent[root(i)] = root(it.value());
		}
	QMap<int, AuScFaceList> byRoot;
	for(int i = 0; i < list.size(); ++i)
		byRoot[root(i)].AddFace(*list.at(i));
	return byRoot.values();
}

int PieceFaceTotal(const TriPlan& plan, int lod)
{
	int total = 0;
	for(const PlanPiece& p : plan.pieces)
		if(!p.skip)
			total += MakePiece(plan, p, 0, lod).Count();
	return total;
}

int PieceLod(const TriPlan& plan)
{
	if(plan.pieces.isEmpty())
		return 2;
	const int allowance = qMax(300, plan.maxFaces / 3);
	for(int lod = 2; lod > 0; --lod)
		if(PieceFaceTotal(plan, lod) <= allowance)
			return lod;
	return 0;
}

int PieceFaceBudget(const TriPlan& plan)
{
	return plan.pieces.isEmpty() ? 0 : PieceFaceTotal(plan, PieceLod(plan));
}
