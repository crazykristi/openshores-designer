//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
// shipgen - the parts among the building pieces; see pieceparts.h.
//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|

#include "pieceparts.h"

#include <QLineF>
#include <QPointF>
#include <QVector>
#include <algorithm>
#include <cmath>

#include "interior.h"

namespace {

const double kPi = 3.14159265358979323846;
typedef QList<AuPoint> Ring;

AuPoint Unit(const AuPoint& v)
{
	const double l = v.Length();
	return l > 1e-9 ? v / l : v;
}

void Tri(AuScFaceList& faces, const AuPoint& a, const AuPoint& b, const AuPoint& c)
{
	AuPoint n = (b - a).Cross(c - a);
	const double len = n.Length();
	if(len < 1e-7)
		return;
	n = n / len;
	faces.AddFace(AuScFaceTri(AuScPoint(a, 0.f, 0.f, n), AuScPoint(b, 0.f, 0.f, n), AuScPoint(c, 0.f, 0.f, n)));
}

int Lod(int lod, int a, int b, int c) { return lod <= 0 ? a : lod == 1 ? b : c; }

// The same numbers every time for a place, so that detail does not change
// between builds.
struct Dice
{
	quint32 s;
	Dice(const PlanPiece& p) : s(quint32(qRound(p.x * 8) * 7919 + qRound(p.y * 8) * 104729 + p.deck * 31 + 7) * 2654435761u + 12345u) {}
	double Next()
	{
		s = s * 1664525u + 1013904223u;
		return double((s >> 8) & 0xffff) / 65536.0;
	}
	double Range(double lo, double hi) { return lo + (hi - lo) * Next(); }
	int Int(int lo, int hi) { return lo + qMin(hi - lo, int(Next() * (hi - lo + 1))); }
};

// Axes of a part: along it, to its side and up. A section's points are
// (side, up).
struct Frame
{
	AuPoint o, f, s, u;
	Frame(const AuPoint& at, const AuPoint& along, const AuPoint& up = AuPoint(0, 0, 1)) : o(at), f(Unit(along))
	{
		s = up.Cross(f);
		if(s.Length() < 1e-6)
			s = AuPoint(0, 1, 0).Cross(f);
		s = Unit(s);
		u = Unit(f.Cross(s));
	}
	AuPoint At(double along, double side, double up) const { return o + f * along + s * side + u * up; }
};

// A closed solid through rings of the same number of points (or a single
// point: a tip), flat ends. The rings may turn back into themselves, as a
// nozzle's do.
void Loft(AuScFaceList& out, const QList<Ring>& rings)
{
	AuScFaceList faces;
	for(int r = 0; r + 1 < rings.size(); ++r)
	{
		const Ring& a = rings.at(r);
		const Ring& b = rings.at(r + 1);
		const int n = qMax(a.size(), b.size());
		if(n < 3)
			continue;
		for(int i = 0; i < n; ++i)
		{
			const int j = (i + 1) % n;
			const AuPoint a0 = a.size() == 1 ? a[0] : a[i], a1 = a.size() == 1 ? a[0] : a[j];
			const AuPoint b0 = b.size() == 1 ? b[0] : b[i], b1 = b.size() == 1 ? b[0] : b[j];
			Tri(faces, a0, a1, b1);
			Tri(faces, a0, b1, b0);
		}
	}
	auto cap = [&faces](const Ring& ring, bool first) {
		for(int i = 1; i + 1 < ring.size(); ++i)
			if(first)
				Tri(faces, ring[0], ring[i + 1], ring[i]);
			else
				Tri(faces, ring[0], ring[i], ring[i + 1]);
	};
	cap(rings.first(), true);
	cap(rings.last(), false);
	OrientAsHull(faces);
	out.AddFaces(faces);
}

// Sections: a polygon of 'n' sides, or a rectangle with cut corners ('cut',
// a part of its smaller half).
Ring Round(const Frame& f, double along, double w, double h, int n, double side = 0, double up = 0)
{
	Ring r;
	for(int i = 0; i < n; ++i)
	{
		const double a = 2 * kPi * (i + .5) / n;
		r << f.At(along, side + w * cos(a), up + h * sin(a));
	}
	return r;
}

Ring Cut(const Frame& f, double along, double w, double h, double cut, double side = 0, double up = 0)
{
	const double c = qMin(w, h) * cut;
	Ring r;
	r << f.At(along, side + w, up - h + c) << f.At(along, side + w, up + h - c) << f.At(along, side + w - c, up + h)
	  << f.At(along, side - w + c, up + h) << f.At(along, side - w, up + h - c) << f.At(along, side - w, up - h + c)
	  << f.At(along, side - w + c, up - h) << f.At(along, side + w - c, up - h);
	return r;
}

Ring Quad4(const Frame& f, double along, double s0, double u0, double s1, double u1)
{
	return Ring() << f.At(along, s0, u0) << f.At(along, s1, u0) << f.At(along, s1, u1) << f.At(along, s0, u1);
}

// A straight box between two points along the frame.
void Bar(AuScFaceList& out, const Frame& f, double a, double b, double s0, double u0, double s1, double u1)
{
	Loft(out, QList<Ring>() << Quad4(f, a, s0, u0, s1, u1) << Quad4(f, b, s0, u0, s1, u1));
}

// A round (or few-sided) rod between two points.
void Rod(AuScFaceList& out, const AuPoint& a, const AuPoint& b, double r0, double r1, int sides)
{
	const Frame f(a, b - a);
	const double l = (b - a).Length();
	if(l < .02)
		return;
	Loft(out, QList<Ring>() << Round(f, 0, r0, r0, sides) << Round(f, l, r1, r1, sides));
}

// A solid of revolution up from 'c': (radius, height) from the foot to the
// top (radius 0: a tip).
void Lathe(AuScFaceList& out, const AuPoint& c, const QList<QPointF>& profile, int sides)
{
	const Frame f(c, AuPoint(0, 0, 1), AuPoint(1, 0, 0));
	QList<Ring> rings;
	for(const QPointF& p : profile)
		rings << (p.x() < 1e-4 ? Ring() << f.At(p.y(), 0, 0) : Round(f, p.y(), p.x(), p.x(), sides));
	Loft(out, rings);
}

// A frustum: a rectangle at z0 and one at z1, each its own.
Ring RectAt(double x0, double y0, double x1, double y1, double z, double cut)
{
	const double c = qMin(cut, qMin(x1 - x0, y1 - y0) * .45);
	if(c <= .01)
		return Ring() << AuPoint(x0, y0, z) << AuPoint(x1, y0, z) << AuPoint(x1, y1, z) << AuPoint(x0, y1, z);
	return Ring() << AuPoint(x0 + c, y0, z) << AuPoint(x1 - c, y0, z) << AuPoint(x1, y0 + c, z) << AuPoint(x1, y1 - c, z)
			<< AuPoint(x1 - c, y1, z) << AuPoint(x0 + c, y1, z) << AuPoint(x0, y1 - c, z) << AuPoint(x0, y0 + c, z);
}

void Box(AuScFaceList& out, double x0, double y0, double z0, double x1, double y1, double z1, double in = 0)
{
	Loft(out, QList<Ring>() << RectAt(x0, y0, x1, y1, z0, 0) << RectAt(x0 + in, y0 + in, x1 - in, y1 - in, z1, 0));
}

//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
// Drives.

// A thrust bell at 'along' opening forward along the frame: a flared shell
// round a lit throat. 'w' and 'h' its lip's halves.
void Bell(PieceFaces& pf, const Frame& f, double along, double length, double w, double h, int n, bool boxy, double side = 0,
		double up = 0)
{
	auto sec = [&](double l, double k) {
		return boxy ? Cut(f, l, w * k, h * k, .35, side, up) : Round(f, l, w * k, h * k, n, side, up);
	};
	Loft(pf.trim, QList<Ring>() << sec(along, .62) << sec(along + length * .45, .86) << sec(along + length, 1)
			<< sec(along + length, .88) << sec(along + length * .3, .66));
	Loft(pf.light, QList<Ring>() << sec(along + length * .28, .6) << sec(along + length * .42, .6)
			<< (Ring() << f.At(along + length * .62, side, up)));
}

void Engine(PieceFaces& pf, const PlanPiece& p, const AuPoint& a, const AuPoint& b, double R, double cf, int lod)
{
	const Frame f(a, b - a);
	const double L = (b - a).Length();
	const int n = Lod(lod, 8, 10, 14);
	if(p.shape == "nozzle")
	{
		// A collar, then the bell.
		Loft(pf.structure, QList<Ring>() << Round(f, 0, R * .9, R * .9, n) << Round(f, L * .3, R * .82, R * .82, n));
		Bell(pf, f, L * .25, L * .75, R, R, n, false);
		return;
	}
	if(p.shape == "block")
	{
		// An armoured housing, wider than high, with thrusters side by side.
		const double H = p.height > 0 ? p.height / 2 : R * .7, bell = qMin(L * .22, R);
		Loft(pf.structure, QList<Ring>() << Cut(f, 0, R * .72, H * .6, .5) << Cut(f, L * .16, R * .95, H * .95, .45)
				<< Cut(f, L * .55, R, H, .4) << Cut(f, L - bell * .7, R, H, .4) << Cut(f, L - bell * .4, R * .9, H * .88, .4));
		Loft(pf.trim, QList<Ring>() << Cut(f, L * .3, R * 1.03, H * 1.03, .4) << Cut(f, L * .3 + qMin(1.2, L * .05), R * 1.03, H * 1.03, .4));
		const int bells = qBound(1, qRound(R / H * .9), 4);
		const double each = R * .92 / bells;
		for(int i = 0; i < bells; ++i)
			Bell(pf, f, L - bell * .5, bell * .7, each * .88, H * .8, n, true, -R * .92 + each * (2 * i + 1));
		return;
	}
	if(p.shape == "warp")
	{
		// A long slender nacelle: a lit collector at the front, a glowing
		// grille down each side, tapering aft.
		const double H = p.height > 0 ? p.height / 2 : R * .8;
		const double nose = R * 1.1;
		QList<Ring> body;
		body << Round(f, nose * .7, R * .9, H * .9, n) << Round(f, nose * 1.3, R, H, n) << Round(f, L * .5, R, H, n)
			 << Round(f, L * .85, R * .82, H * .8, n) << Round(f, L, R * .5, H * .42, n);
		Loft(pf.structure, body);
		// The collector: a half dome in the trim's colour.
		QList<Ring> dome;
		for(int k = 0; k <= 3; ++k)
		{
			const double t = k / 3.0 * kPi / 2;
			if(k == 0)
				dome << (Ring() << f.At(0, 0, 0));
			else
				dome << Round(f, nose * .8 * (1 - cos(t)), R * .84 * sin(t), H * .84 * sin(t), n);
		}
		Loft(pf.trim, dome);
		const double g0 = nose * 1.7, g1 = L * .82;
		for(int side = -1; side <= 1; side += 2)
			Loft(pf.light, QList<Ring>() << Quad4(f, g0, side * R * .55, -H * .22, side * R * 1.03, H * .22)
					<< Quad4(f, g1, side * R * .45, -H * .2, side * R * .92, H * .2));
		// A spine fin along the top.
		Loft(pf.structure, QList<Ring>() << Quad4(f, L * .3, -R * .16, H * .6, R * .16, H * 1.02)
				<< Quad4(f, L * .55, -R * .2, H * .6, R * .2, H * 1.28) << Quad4(f, L * .97, -R * .12, H * .1, R * .12, H * .95));
		return;
	}
	// A pod: an intake with a dark mouth, a body with bands, a waist and the
	// bell.
	const double bell = qMin(L * .24, R * 1.5);
	const double body = L - bell;
	Loft(pf.structure, QList<Ring>() << Round(f, body * .1, R * .6, R * .6, n) << Round(f, 0, R * .72, R * .72, n)
			<< Round(f, 0, R * .84, R * .84, n) << Round(f, body * .14, R, R, n) << Round(f, body * .62, R, R, n)
			<< Round(f, body * .78, R * .84, R * .84, n) << Round(f, body, R * .8, R * .8, n));
	Loft(pf.trim, QList<Ring>() << Round(f, body * .07, R * .62, R * .62, n) << (Ring() << f.At(-body * .05, 0, 0)));
	for(double at : { .3, .52 })
		if(lod > 0 || at < .4)
			Loft(pf.trim, QList<Ring>() << Round(f, body * at, R * 1.05, R * 1.05, n)
					<< Round(f, body * at + qMin(cf * .3, body * .05), R * 1.05, R * 1.05, n));
	if(lod > 1)
		for(int k = 0; k < 4; ++k)
		{
			// Ribs along the waist.
			const double a0 = kPi / 4 + k * kPi / 2;
			const Frame q(f.At(0, R * .8 * cos(a0), R * .8 * sin(a0)), f.f, f.s * cos(a0) + f.u * sin(a0));
			Bar(pf.trim, q, body * .66, body * .98, -R * .09, -R * .1, R * .09, R * .14);
		}
	Bell(pf, f, body * .96, bell, R * .92, R * .92, n, false);
}

//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
// Guns.

void Turret(PieceFaces& pf, const PlanPiece& p, const AuPoint& c, const AuPoint& aim, double R, int lod, bool works)
{
	const int n = Lod(lod, 8, 8, 12);
	// One that works rests looking fore, its guns level: the game turns and
	// raises it from there by the gunner's own turn (DaSc::PositionTurret).
	const Frame f(c, works ? AuPoint(1, 0, 0) : aim);
	const double tilt = works ? 0 : p.lean * kPi / 180;
	AuScFaceList& house = works ? pf.base : pf.structure;
	AuScFaceList& houseTrim = works ? pf.baseTrim : pf.trim;
	AuScFaceList& gunTrim = works ? pf.gunTrim : pf.trim;
	auto barrel = [&](double side, double up, double from, double length, double r) {
		const AuPoint a = f.At(from, side, up), dir = f.f * cos(tilt) + f.u * sin(tilt);
		const AuPoint b = a + dir * length;
		Rod(gunTrim, a, b, r, r * .78, Lod(lod, 5, 6, 8));
		if(lod > 0)
			Rod(gunTrim, a + dir * (length * .93), a + dir * (length * 1.0 + r), r * 1.25, r * 1.25, Lod(lod, 5, 6, 8));
	};
	auto rig = [&](double along, double up, double muzzle, double sightAlong, double sightUp) {
		if(!works)
			return;
		pf.turret = true;
		pf.basePivot = c;
		pf.gunPivot = f.At(along, 0, up);
		pf.gunAxis = AuPoint(0, -1, 0);		// Starboard: a turn about it raises the gun.
		pf.emitLoc = f.At(muzzle, 0, up);
		pf.emitVec = f.f;
		pf.sightLoc = f.At(sightAlong, 0, sightUp);
	};
	if(p.shape == "pdc")
	{
		// Point defence: a drum, a ball and a short twin barrel.
		Lathe(pf.structure, c, { QPointF(R, -R * .5), QPointF(R * .95, R * .45), QPointF(R * .6, R * .6) }, n);
		Lathe(houseTrim, c + AuPoint(0, 0, R * .5), { QPointF(R * .55, 0), QPointF(R * .62, R * .35), QPointF(R * .42, R * .75), QPointF(0, R * .85) }, n);
		for(int s = -1; s <= 1; s += 2)
			barrel(s * R * .2, R * .95, R * .2, R * 1.7, R * .1);
		if(works)
			// What holds the barrels, turning with them in the ball.
			Rod(pf.gun, f.At(R * .1, -R * .42, R * .95), f.At(R * .1, R * .42, R * .95), R * .3, R * .3, Lod(lod, 6, 8, 10));
		rig(R * .1, R * .95, R * 2.05, R * .75, R * 1.45);
		return;
	}
	if(p.shape == "missile" && works)
	{
		// A launcher that aims: a turntable with two cheeks, and a box of
		// cells between them, looking out of its fore end.
		const int rows = 2, cols = Lod(lod, 2, 3, 4);
		const double up = R * 1.0, w = R * .78, h = R * .42;
		Lathe(pf.structure, c, { QPointF(R * 1.05, -R * .5), QPointF(R, R * .12), QPointF(R * .9, R * .2) }, n);
		Lathe(pf.baseTrim, c, { QPointF(R * .88, R * .1), QPointF(R * .88, R * .32) }, n);
		for(int s = -1; s <= 1; s += 2)
			Bar(pf.base, f, -R * .42, R * .42, s * (w + R * .12) - R * .1, R * .25, s * (w + R * .12) + R * .1, up + R * .3);
		Bar(pf.gun, f, -R * 1.0, R * 1.15, -w, up - h, w, up + h);
		for(int i = 0; i < cols; ++i)
			for(int j = 0; j < rows; ++j)
			{
				const double cw = 2 * w / cols, ch = 2 * h / rows, s = -w + cw * (i + .5), u = up - h + ch * (j + .5);
				Bar(pf.gunTrim, f, R * 1.1, R * 1.22, s - cw * .38, u - ch * .38, s + cw * .38, u + ch * .38);
			}
		Rod(pf.gunTrim, f.At(0, -w - R * .3, up), f.At(0, w + R * .3, up), R * .12, R * .12, Lod(lod, 5, 6, 8));
		rig(0, up, R * 1.3, R * .6, up + h + R * .35);
		return;
	}
	if(p.shape == "missile")
	{
		// A box launcher with its cells' lids.
		Loft(pf.structure, QList<Ring>() << RectAt(c.x - R * 1.2, c.y - R * .8, c.x + R * 1.2, c.y + R * .8, c.z - R * .3, 0)
				<< RectAt(c.x - R * 1.2, c.y - R * .8, c.x + R * 1.2, c.y + R * .8, c.z + R * .5, 0)
				<< RectAt(c.x - R * 1.08, c.y - R * .68, c.x + R * 1.08, c.y + R * .68, c.z + R * .6, 0));
		const int cols = Lod(lod, 2, 3, 4);
		for(int i = 0; i < cols; ++i)
			for(int j = 0; j < 2; ++j)
			{
				const double w = R * 2.0 / cols, x = c.x - R + w * (i + .5), y = c.y + (j ? 1 : -1) * R * .32;
				Box(pf.trim, x - w * .38, y - R * .24, c.z + R * .5, x + w * .38, y + R * .24, c.z + R * .7, R * .04);
			}
		return;
	}
	// The barbette, the gun house with a raked face, the barrels.
	const double foot = R * .28, H = R * .62;
	Lathe(pf.trim, c, { QPointF(R * .82, -R * .5), QPointF(R * .82, foot) }, n);
	Loft(house, QList<Ring>()
			<< (Ring() << f.At(-R * 1.05, -R * .62, foot) << f.At(-R * .75, -R * .92, foot) << f.At(R * .55, -R * .92, foot)
				<< f.At(R * 1.12, -R * .5, foot) << f.At(R * 1.12, R * .5, foot) << f.At(R * .55, R * .92, foot)
				<< f.At(-R * .75, R * .92, foot) << f.At(-R * 1.05, R * .62, foot))
			<< (Ring() << f.At(-R * 1.05, -R * .6, foot + H * .55) << f.At(-R * .75, -R * .9, foot + H * .55)
				<< f.At(R * .5, -R * .9, foot + H * .55) << f.At(R * 1.0, -R * .5, foot + H * .55) << f.At(R * 1.0, R * .5, foot + H * .55)
				<< f.At(R * .5, R * .9, foot + H * .55) << f.At(-R * .75, R * .9, foot + H * .55) << f.At(-R * 1.05, R * .6, foot + H * .55))
			<< (Ring() << f.At(-R * .92, -R * .45, foot + H) << f.At(-R * .68, -R * .68, foot + H) << f.At(R * .2, -R * .68, foot + H)
				<< f.At(R * .5, -R * .42, foot + H) << f.At(R * .5, R * .42, foot + H) << f.At(R * .2, R * .68, foot + H)
				<< f.At(-R * .68, R * .68, foot + H) << f.At(-R * .92, R * .45, foot + H)));
	const int guns = p.shape == "single" ? 1 : p.shape == "triple" ? 3 : 2;
	const double long_ = p.height > 0 ? p.height : R * 2.6;
	const double r = guns == 1 ? R * .17 : R * .125;
	for(int i = 0; i < guns; ++i)
		barrel((i - (guns - 1) / 2.0) * R * (guns == 3 ? .42 : .55), foot + H * .5, R * .7, long_, r);
	if(works)
		// The mantlet the barrels come out of, turning with them in the house's face.
		Rod(pf.gun, f.At(R * .72, -R * .56, foot + H * .5), f.At(R * .72, R * .56, foot + H * .5), H * .42, H * .42, Lod(lod, 6, 8, 10));
	rig(R * .72, foot + H * .5, R * .7 + long_ + r * 2, R * .85, foot + H * 1.35);
	if(lod > 1)
	{
		// A rangefinder across the back, and a hatch.
		Bar(houseTrim, f, -R * .7, -R * .48, -R * 1.02, foot + H * .55, R * 1.02, foot + H * .85);
		Bar(house, f, -R * .3, R * .02, R * .1, foot + H * .9, R * .45, foot + H * 1.18);
	}
}

//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
// Fins, blocks, masts.

// A blade standing on the line from a (its leading end) to b: 'span' long,
// swept back 'sweep', its tip's chord 'tip' of the root's, leaning 'lean'
// degrees to the left of the line. Thin edges, thick in the middle.
void Fin(PieceFaces& pf, const PlanPiece& p, const AuPoint& a, const AuPoint& b, double span, double sweep, double thick, int lod)
{
	const AuPoint along = Unit(b - a), left(-along.y, along.x, 0);
	const double lean = p.lean * kPi / 180, L = (b - a).Length();
	const AuPoint up = AuPoint(0, 0, 1) * cos(lean) + left * sin(lean);
	const AuPoint across = Unit(along.Cross(up));
	const double tip = p.spacing > 0 ? p.spacing : .4;
	auto section = [&](double t) {
		const double chord = L * (1 + (tip - 1) * t), start = sweep * t, w = thick / 2 * (1 - .62 * t);
		const AuPoint o = a + up * (span * t) + along * start;
		return Ring() << o << o + along * (chord * .22) + across * w << o + along * (chord * .7) + across * w << o + along * chord
				<< o + along * (chord * .7) - across * w << o + along * (chord * .22) - across * w;
	};
	QList<Ring> rings;
	rings << section(-qMin(.12, 1.5 / qMax(1.0, span))) << section(p.style == "tipped" ? .84 : 1.0);
	Loft(pf.structure, rings);
	if(p.style == "tipped")
		Loft(pf.trim, QList<Ring>() << section(.84) << section(1.0));
	if(p.style == "lit")
	{
		// A light along the tip.
		const Ring t0 = section(1.0), t1 = section(1.03);
		Loft(pf.light, QList<Ring>() << t0 << t1);
	}
	if(lod > 1 && L > 6)
	{
		// The control surface's hinge line: a thin rib up each side.
		const AuPoint r0 = a + along * (L * .74), r1 = a + up * (span * .8) + along * (sweep * .8 + L * (1 + (tip - 1) * .8) * .74);
		Rod(pf.trim, r0, r1, thick * .5, thick * .24, 4);
	}
}

// A blade on end: its root up a wall, 'height' feet from its foot, standing
// out from the first point to the second. Swept: a rocket's fin, wide at the
// ground and drawn down to it; square: a radiator, with ribs and a lit edge.
void Vane(PieceFaces& pf, const PlanPiece& p, const AuPoint& a, const AuPoint& b, double H, double thick, int lod)
{
	const Frame f(a, b - a);
	const double L = (b - a).Length(), in = -1.5;
	const bool square = p.shape == "square";
	auto section = [&](double x, double z0, double z1, double w) {
		// Thin at its upper and lower edges.
		const double m = z1 - z0;
		return Ring() << f.At(x, 0, z0) << f.At(x, w, z0 + m * .2) << f.At(x, w, z0 + m * .75) << f.At(x, 0, z1)
				<< f.At(x, -w, z0 + m * .75) << f.At(x, -w, z0 + m * .2);
	};
	if(square)
	{
		Loft(pf.structure, QList<Ring>() << section(in, 0, H, thick / 2) << section(L * .95, H * .06, H * .94, thick / 3));
		if(p.style == "lit")
			Bar(pf.light, f, L * .93, L, -thick * .3, H * .08, thick * .3, H * .92);
		for(int i = 0; i < Lod(lod, 1, 3, 5); ++i)
		{
			const double z = H * (i + 1) / (Lod(lod, 1, 3, 5) + 1);
			Bar(pf.trim, f, in, L * .97, -thick * .75, z, thick * .75, z + qMin(1.0, H * .03));
		}
		return;
	}
	// The upper edge falls in a curve, the foot sweeps down to a point.
	QList<Ring> rings, tip;
	const int k = Lod(lod, 2, 4, 6);
	auto at = [&](double t) {
		return section(t <= 0 ? in : L * t, H * .12 * (1 - t), H * (1 - .72 * std::pow(t, .72)), thick / 2 * (1 - .6 * t));
	};
	for(int i = 0; i <= k; ++i)
		rings << at(.86 * i / k);
	tip << at(.86) << at(1);
	Loft(pf.structure, rings);
	Loft(p.style == "tipped" ? pf.trim : pf.structure, tip);
}

// A block of superstructure over a rectangle: bevelled, raked at its front
// (+x) when a wedge, in two tiers when stepped. Style "lit": rows of lit
// windows round it, which give a big ship its scale.
void Block(PieceFaces& pf, const PlanPiece& p, double x0, double y0, double x1, double y1, double z, double H, double bevel, int lod)
{
	const double w = x1 - x0, d = y1 - y0;
	const double c = qMin(bevel, qMin(w, d) * .3);
	// Into the hull, which may slope; a pier on a wall has none under it.
	const double deep = H > 8 * qMin(w, d) ? 3.0 : qMax(3.0, H * .5);
	auto tier = [&](AuScFaceList& to, double ax0, double ay0, double ax1, double ay1, double z0, double z1, double foot, double rake) {
		const double h = z1 - z0, b = qMin(c, h * .45);
		QList<Ring> rings;
		if(foot > 0)
			rings << RectAt(ax0, ay0, ax1, ay1, z0 - foot, c);
		rings << RectAt(ax0, ay0, ax1, ay1, z0, c) << RectAt(ax0 + b * .25, ay0 + b * .25, ax1 - rake * .62, ay1 - b * .25, z1 - b, c)
			  << RectAt(ax0 + b, ay0 + b, ax1 - rake - b, ay1 - b, z1, c);
		Loft(to, rings);
	};
	auto windows = [&](double ax0, double ay0, double ax1, double ay1, double at, double rake) {
		if(p.style != "lit")
			return;
		const double hh = qBound(.35, H * .045, 1.1), out = .12;
		const double e = c + .6;
		if(ax1 - rake * .95 - ax0 - 2 * e < 2)
			return;
		// Broken into runs, not one bar.
		const int runs = Lod(lod, 1, 2, 3);
		const double len = (ax1 - rake * .95 - ax0 - 2 * e) / runs;
		for(int i = 0; i < runs; ++i)
		{
			const double r0 = ax0 + e + len * i + len * .06, r1 = ax0 + e + len * (i + 1) - len * .06;
			Box(pf.light, r0, ay0 - out, at, r1, ay0 + .7, at + hh);
			Box(pf.light, r0, ay1 - .7, at, r1, ay1 + out, at + hh);
		}
		if(ay1 - ay0 - 2 * e > 1.5)
			Box(pf.light, ax0 - out, ay0 + e, at, ax0 + .7, ay1 - e, at + hh);
	};
	if(p.shape == "stepped")
	{
		const double h1 = H * .55, in = qMin(w, d) * .16;
		tier(pf.structure, x0, y0, x1, y1, z, z + h1, deep, w * .1);
		tier(pf.structure, x0 + in, y0 + in, x1 - in * 1.7, y1 - in, z + h1 - .3, z + H, 0, w * .08);
		windows(x0, y0, x1, y1, z + h1 * .42, w * .1);
		windows(x0 + in, y0 + in, x1 - in * 1.7, y1 - in, z + h1 + (H - h1) * .35, w * .08);
		return;
	}
	const double rake = p.shape == "wedge" ? qMin(w * .55, H * 1.7) : 0;
	tier(pf.structure, x0, y0, x1, y1, z, z + H, deep, rake);
	windows(x0, y0, x1, y1, z + H * .4, rake);
	if(p.shape == "bridge")
	{
		// A lit band of windows across its front and round the corners.
		const double hh = qBound(.8, H * .2, 2.6), at = z + H * .52;
		Box(pf.light, x1 - w * .35, y0 - .1, at, x1 + .12, y1 + .1, at + hh, .1);
		Box(pf.structure, x1 - w * .38, y0 - .45, at + hh - .05, x1 + .7, y1 + .45, at + hh + .5, .15);
	}
}

void Mast(PieceFaces& pf, const PlanPiece& p, const AuPoint& c, const AuPoint& facing, double R, double H, int lod)
{
	const int n = Lod(lod, 4, 6, 8);
	const Frame f(c, facing);
	const AuPoint up(0, 0, 1);
	Dice dice(p);
	auto beacon = [&](const AuPoint& at, double r) {
		Loft(pf.light, QList<Ring>() << (Ring() << at) << Round(Frame(at, up, AuPoint(1, 0, 0)), r, r, r, 4) << (Ring() << at + up * (2 * r)));
	};
	if(p.shape == "dish")
	{
		// A pedestal and a dish tilted up along the way it faces.
		const double t = (p.lean != 0 ? p.lean : 35) * kPi / 180;
		Lathe(pf.structure, c, { QPointF(R * .4, -1.5), QPointF(R * .28, H * .5), QPointF(R * .2, H) }, n);
		const AuPoint o = c + up * H, dir = f.f * cos(t) + up * sin(t);
		const Frame d(o, dir);
		const int m = Lod(lod, 8, 10, 14);
		Loft(pf.structure, QList<Ring>() << Round(d, -R * .12, R * .2, R * .2, m) << Round(d, R * .08, R * .66, R * .66, m)
				<< Round(d, R * .34, R, R, m) << Round(d, R * .38, R * .96, R * .96, m) << Round(d, R * .17, R * .62, R * .62, m)
				<< Round(d, R * .02, R * .16, R * .16, m));
		Rod(pf.trim, d.At(0, 0, 0), d.At(R * .7, 0, 0), R * .05, R * .04, 4);
		beacon(d.At(R * .66, 0, 0) - up * (R * .08), R * .08);
		return;
	}
	if(p.shape == "radome")
	{
		Lathe(pf.trim, c, { QPointF(R * .72, -1.5), QPointF(R * .62, H * .3), QPointF(R * .7, H * .34) }, Lod(lod, 8, 10, 12));
		QList<QPointF> ball;
		const int k = Lod(lod, 4, 5, 7);
		for(int i = 0; i <= k; ++i)
		{
			const double a = -kPi * .32 + (kPi * .82) * i / k;
			ball << QPointF(i == k ? 0 : R * cos(a), H * .3 + R * (sin(a) + sin(kPi * .32)));
		}
		Lathe(pf.structure, c, ball, Lod(lod, 8, 10, 12));
		return;
	}
	if(p.shape == "array")
	{
		// A bristle of aerials of different lengths.
		const int k = Lod(lod, 3, 4, 6);
		for(int i = 0; i < k; ++i)
		{
			const double x = (i - (k - 1) / 2.0) * R * .6, h = H * dice.Range(.45, 1.0), side = dice.Range(-.4, .4) * R;
			const AuPoint foot = f.At(x, side, -1.5);
			Rod(pf.trim, foot, foot + up * (h * .4 + 1.5), qMax(.14, H * .014), qMax(.12, H * .012), 4);
			Rod(pf.structure, foot + up * (h * .4 + 1.4), foot + up * (h + 1.5), qMax(.09, H * .007), qMax(.05, H * .003), 4);
		}
		return;
	}
	// A mast: a tapered pole, a platform, cross arms, a beacon.
	Lathe(pf.structure, c, { QPointF(R, -1.5), QPointF(R * .8, H * .3), QPointF(R * .5, H * .62), QPointF(R * .22, H * .9), QPointF(R * .1, H) }, n);
	Lathe(pf.trim, c + up * (H * .32), { QPointF(R * 1.1, 0), QPointF(R * 1.6, R * .4), QPointF(R * 1.6, R * .7), QPointF(R * .8, R * .75) }, n);
	for(double at : { .5, .68, .8 })
		if(lod > 0 || at > .7)
		{
			const double half = H * .16 * (1.35 - at);
			Bar(pf.trim, Frame(c + up * (H * at), f.s), -half, half, -R * .16, -R * .13, R * .16, R * .13);
			if(lod > 1)
				for(int s = -1; s <= 1; s += 2)
					Rod(pf.trim, c + up * (H * at) + f.s * (s * half * .95), c + up * (H * (at + .09)) + f.s * (s * half * .95), R * .08, R * .04, 4);
		}
	beacon(c + up * (H - .1), qMax(.22, R * .24));
}

// Detail over a rectangle: what tells the eye how big a hull is. "plates":
// thin armour plates, flush and orderly; "machinery": boxes, ducts and
// pipes of all sizes; "vents": a row of louvres.
void Detail(PieceFaces& pf, const PlanPiece& p, double x0, double y0, double x1, double y1, double z, double H, int lod)
{
	Dice dice(p);
	const double w = x1 - x0, d = y1 - y0, deep = 2.0;
	const bool alongX = w >= d;
	if(p.shape == "vents")
	{
		const double run = alongX ? w : d;
		const int n = qBound(3, int(run / qMax(1.2, H * 1.6)), Lod(lod, 4, 7, 12));
		Box(pf.structure, x0, y0, z - deep, x1, y1, z + H * .35, H * .1);
		for(int i = 0; i < n; ++i)
		{
			const double a = run * (i + .2) / n, b = run * (i + .72) / n, m = qMin(w, d) * .12;
			if(alongX)
				Box(pf.trim, x0 + a, y0 + m, z, x0 + b, y1 - m, z + H, H * .15);
			else
				Box(pf.trim, x0 + m, y0 + a, z, x1 - m, y0 + b, z + H, H * .15);
		}
		return;
	}
	if(p.shape == "plates")
	{
		// Rows of plates with gaps between, some darker, some left out.
		const int rows = qBound(1, qRound(d / qMax(4.0, qMin(w, d) * .4)), Lod(lod, 1, 2, 3));
		const int cols = qBound(1, qRound(w / qMax(6.0, qMin(w, d) * .7)), Lod(lod, 3, 5, 8));
		for(int j = 0; j < rows; ++j)
			for(int i = 0; i < cols; ++i)
			{
				if(dice.Next() < .14)
					continue;
				const double g = .35, a0 = x0 + w * i / cols + g, a1 = x0 + w * (i + 1) / cols - g;
				const double b0 = y0 + d * j / rows + g, b1 = y0 + d * (j + 1) / rows - g;
				Box(dice.Next() < .22 ? pf.trim : pf.structure, a0, b0, z - deep, a1, b1, z + H * dice.Range(.55, 1), H * .5);
			}
		return;
	}
	// Machinery: a few big boxes first, then small ones, then pipes over them.
	const double area = w * d;
	const int big = Lod(lod, 2, 3, 4), few = qBound(2, int(area / 60), Lod(lod, 3, 7, 13));
	for(int i = 0; i < big + few; ++i)
	{
		const bool b = i < big;
		const double bw = w * (b ? dice.Range(.18, .34) : dice.Range(.06, .15)), bd = d * (b ? dice.Range(.3, .55) : dice.Range(.1, .26));
		const double bx = x0 + dice.Range(0, w - bw), by = y0 + dice.Range(0, d - bd), h = H * (b ? dice.Range(.45, .8) : dice.Range(.3, 1.0));
		Box(!b && dice.Next() < .45 ? pf.trim : pf.structure, bx, by, z - deep, bx + bw, by + bd, z + h, qMin(.5, h * .2));
	}
	const int pipes = Lod(lod, 1, 2, 3);
	for(int i = 0; i < pipes; ++i)
	{
		const double r = H * dice.Range(.09, .16), at = dice.Range(.12, .88), zz = z + H * dice.Range(.15, .5);
		if(alongX)
			Rod(pf.trim, AuPoint(x0 + w * .03, y0 + d * at, zz), AuPoint(x1 - w * .03, y0 + d * at, zz), r, r, Lod(lod, 4, 5, 6));
		else
			Rod(pf.trim, AuPoint(x0 + w * at, y0 + d * .03, zz), AuPoint(x0 + w * at, y1 - d * .03, zz), r, r, Lod(lod, 4, 5, 6));
	}
}

//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
// Upright round things.

void Stack(PieceFaces& pf, const PlanPiece& p, const AuPoint& c, double R, double H, int lod)
{
	const int n = Lod(lod, 10, 12, 18);
	const double foot = -2;
	auto hoop = [&](double z, double r, double h) {
		// A big one with corners well inside what it goes round: hull parts
		// hold together only where a corner of one is in the other.
		if(r > 40)
			Lathe(pf.trim, c, { QPointF(r * .85, z), QPointF(r, z), QPointF(r, z + h), QPointF(r * .85, z + h) }, n);
		else
			Lathe(pf.trim, c, { QPointF(r, z), QPointF(r, z + h) }, n);
	};
	if(p.shape == "cooling")
	{
		// A hyperboloid shell, open at the top, with steam-dark inside.
		const int k = Lod(lod, 5, 7, 10);
		QList<QPointF> prof;
		auto rad = [&](double t) {
			const double throat = .74, q = (t - throat) / (t < throat ? throat : 1 - throat);
			return R * (t < throat ? std::sqrt(.33 + .67 * q * q) : .575 * (1 + .13 * q * q));
		};
		prof << QPointF(rad(0), foot);
		for(int i = 0; i <= k; ++i)
			prof << QPointF(rad(double(i) / k), H * i / k);
		const double t = qMax(.6, R * .035);
		for(int i = k; i >= k / 2; --i)
			prof << QPointF(rad(double(i) / k) - t, i == k ? H : H * i / k);
		Lathe(pf.structure, c, prof, Lod(lod, 14, 18, 26));
		hoop(H - R * .06, rad(1) + .25, R * .06 + .05);
		hoop(-.5, rad(0) + .5, R * .1 + .5);
		return;
	}
	if(p.shape == "silo")
	{
		Lathe(pf.structure, c, { QPointF(R, foot), QPointF(R, H * .82), QPointF(R * .3, H * .96), QPointF(R * .3, H), QPointF(0, H + R * .06) }, n);
		for(double at : { .22, .5, .79 })
			hoop(H * at, R * 1.035, qMax(.5, H * .02));
		if(lod > 0)
			Bar(pf.trim, Frame(c + AuPoint(R * 1.0, 0, 0), AuPoint(0, 0, 1), AuPoint(1, 0, 0)), foot, H * .84, -.7, -.2, .7, .5);
		return;
	}
	if(p.shape == "tank")
	{
		// A ball on legs with a walkway round it.
		QList<QPointF> ball;
		const int k = Lod(lod, 6, 8, 11);
		const double z0 = qMax(0.0, H - 2 * R) + R;
		for(int i = 0; i <= k; ++i)
		{
			const double a = -kPi / 2 + kPi * i / k;
			ball << QPointF(i == 0 || i == k ? 0 : R * cos(a), z0 + R * sin(a));
		}
		Lathe(pf.structure, c, ball, n);
		hoop(z0 - R * .04, R * 1.07, R * .08);
		for(int i = 0; i < Lod(lod, 4, 6, 8); ++i)
		{
			const double a = 2 * kPi * i / Lod(lod, 4, 6, 8);
			const AuPoint q(c.x + R * .92 * cos(a), c.y + R * .92 * sin(a), c.z);
			Rod(pf.trim, q + AuPoint(0, 0, foot), q + AuPoint(0, 0, z0), R * .06, R * .06, 5);
		}
		return;
	}
	if(p.shape == "ogive")
	{
		// A rocket's nose: a smooth curve to a point, with a collar.
		QList<QPointF> prof;
		prof << QPointF(R, foot);
		const int k = Lod(lod, 4, 6, 9);
		for(int i = 0; i <= k; ++i)
		{
			const double t = double(i) / k;
			prof << QPointF(i == k ? 0 : R * std::pow(1 - t * t, .85), H * t);
		}
		const int m = p.style == "eight" ? 8 : Lod(lod, 8, 12, 16);
		Lathe(pf.structure, c, prof, m);
		if(m > 8)
			hoop(-.6, R * 1.04, qMax(.8, R * .09));
		Lathe(pf.trim, c, { QPointF(qMax(.18, R * .05), H * .93), QPointF(qMax(.1, R * .02), H * 1.12), QPointF(0, H * 1.14) }, 6);
		return;
	}
	if(p.shape == "drum")
	{
		Lathe(pf.structure, c, { QPointF(R, foot), QPointF(R, H * .9), QPointF(R * .94, H), QPointF(R * .2, H * 1.04), QPointF(0, H * 1.05) }, n);
		hoop(H * .3, R * 1.02, H * .06);
		hoop(H * .68, R * 1.02, H * .06);
		return;
	}
	if(p.shape == "reactor")
	{
		// A containment: a cylinder with buttress ribs under a dome.
		QList<QPointF> prof;
		prof << QPointF(R, foot) << QPointF(R, H - R * .72);
		const int k = Lod(lod, 3, 4, 6);
		for(int i = 1; i <= k; ++i)
		{
			const double a = kPi / 2 * i / k;
			prof << QPointF(i == k ? 0 : R * cos(a), H - R * .72 + R * .72 * sin(a));
		}
		Lathe(pf.structure, c, prof, Lod(lod, 12, 16, 24));
		hoop(H - R * .8, R * 1.05, R * .12);
		for(int i = 0; i < Lod(lod, 0, 6, 8); ++i)
		{
			const double a = 2 * kPi * (i + .5) / Lod(lod, 1, 6, 8);
			Bar(pf.trim, Frame(c, AuPoint(0, 0, 1), AuPoint(cos(a), sin(a), 0)), foot, H - R * .78, -R * .05, R * .9, R * .05, R * 1.06);
		}
		return;
	}
	if(p.shape == "dome")
	{
		// An opaque dome on a drum, with ribs and a lantern.
		const double drum = qMax(0.0, H - R);
		QList<QPointF> prof;
		prof << QPointF(R * .97, foot) << QPointF(R * .97, drum);
		const int k = Lod(lod, 3, 5, 7);
		for(int i = 1; i <= k; ++i)
		{
			const double a = kPi / 2 * i / k;
			prof << QPointF(i == k ? R * .1 : R * .97 * cos(a) + R * .1 * (double(i) / k), drum + (H - drum) * sin(a));
		}
		Lathe(pf.structure, c, prof, Lod(lod, 12, 16, 24));
		hoop(drum - R * .1, R * 1.05, R * .13);
		if(lod > 0)
			for(int i = 0; i < 8; ++i)
			{
				const double a = 2 * kPi * i / 8;
				const AuPoint out(cos(a), sin(a), 0);
				QList<Ring> rib;
				for(int j = 0; j <= 4; ++j)
				{
					const double t = kPi / 2 * j / 4.6;
					const AuPoint q = c + out * (R * .99 * cos(t)) + AuPoint(0, 0, drum + (H - drum) * 1.01 * sin(t));
					const AuPoint side(-out.y, out.x, 0), nrm = Unit(out * cos(t) + AuPoint(0, 0, sin(t)));
					rib << (Ring() << q + side * (R * .025) - nrm * (R * .04) << q + side * (R * .025) + nrm * (R * .025)
							<< q - side * (R * .025) + nrm * (R * .025) << q - side * (R * .025) - nrm * (R * .04));
				}
				Loft(pf.trim, rib);
			}
		Lathe(pf.light, c, { QPointF(R * .11, H - .2), QPointF(R * .11, H + R * .16) }, 8);
		Lathe(pf.trim, c, { QPointF(R * .16, H + R * .16), QPointF(R * .1, H + R * .24), QPointF(R * .02, H + R * .5), QPointF(0, H + R * .52) }, 8);
		return;
	}
	if(p.shape == "needle")
	{
		// A stepped spire: setbacks with fins, then a long point.
		const int m = Lod(lod, 4, 8, 8);
		Lathe(pf.structure, c, { QPointF(R, foot), QPointF(R * .94, H * .2), QPointF(R * .7, H * .22), QPointF(R * .64, H * .4),
				QPointF(R * .42, H * .42), QPointF(R * .34, H * .58), QPointF(R * .16, H * .6), QPointF(R * .05, H * .96), QPointF(0, H) }, m);
		for(double at : { .19, .39, .57 })
			Lathe(pf.trim, c, { QPointF(R * (1.14 - at * 1.05), H * at), QPointF(R * (1.1 - at * 1.05), H * (at + .025)) }, m);
		if(lod > 0)
			for(int i = 0; i < 4; ++i)
			{
				const double a = kPi / 2 * i;
				const AuPoint out(cos(a), sin(a), 0), side(-sin(a), cos(a), 0);
				auto at = [&](double r, double z) {
					return Ring() << c + out * (R * .2) + side * (R * .07) + AuPoint(0, 0, z) << c + out * r + side * (R * .07) + AuPoint(0, 0, z)
							<< c + out * r - side * (R * .07) + AuPoint(0, 0, z) << c + out * (R * .2) - side * (R * .07) + AuPoint(0, 0, z);
				};
				Loft(pf.trim, QList<Ring>() << at(R * 1.18, foot) << at(R * 1.1, H * .24) << at(R * .5, H * .48) << at(R * .24, H * .56));
			}
		Lathe(pf.light, c, { QPointF(R * .2, H * .595), QPointF(R * .2, H * .625) }, m);
		return;
	}
	// A chimney: tapering, hollow at the top, with bands and a lip.
	const double t = qMax(.35, R * .16);
	Lathe(pf.structure, c, { QPointF(R * 1.12, foot), QPointF(R * 1.05, H * .04), QPointF(R * .72, H * .97), QPointF(R * .82, H * .975),
			QPointF(R * .82, H), QPointF(R * .72 - t, H), QPointF(R * .72 - t, H * .93) }, n);
	for(double at : { .9, .78 })
		hoop(H * at, R * (1.05 - .33 * at) + .15, H * .055);
	if(lod > 0)
		hoop(H * .5, R * (1.05 - .165) + .3, qMax(.4, H * .008));
}

// A wind turbine: a slim tapered tower, the nacelle, three twisted blades.
void Rotor(PieceFaces& pf, const PlanPiece& p, const AuPoint& c, const AuPoint& facing, double B, double H, int lod)
{
	const int n = Lod(lod, 8, 10, 14);
	const double r = qMax(1.2, H * .018);
	Lathe(pf.structure, c, { QPointF(r * 1.6, -2), QPointF(r * 1.5, 0), QPointF(r * .85, H - r) }, n);
	const Frame f(c + AuPoint(0, 0, H), facing);
	Loft(pf.structure, QList<Ring>() << Cut(f, -r * 3.6, r * .7, r * .7, .4) << Cut(f, -r * 3, r * 1.05, r * 1.1, .4)
			<< Cut(f, r * 1.3, r * 1.05, r * 1.1, .4) << Cut(f, r * 1.7, r * .8, r * .8, .4));
	const double hub = r * 2.3;
	Loft(pf.trim, QList<Ring>() << Round(f, r * 1.6, r * .85, r * .85, 8) << Round(f, hub + r * .6, r * .8, r * .8, 8)
			<< Round(f, hub + r * 1.4, r * .4, r * .4, 8) << (Ring() << f.At(hub + r * 1.7, 0, 0)));
	Dice dice(p);
	const double phase = dice.Range(0, 2 * kPi / 3);
	const int steps = Lod(lod, 2, 3, 5);
	for(int k = 0; k < 3; ++k)
	{
		const double a = phase + 2 * kPi * k / 3;
		const AuPoint out = f.s * cos(a) + f.u * sin(a), side = f.s * -sin(a) + f.u * cos(a);
		auto sec = [&](double t) {
			// Broad near the root, thin and flat at the tip, turned into the wind.
			const double chord = B * (t < .18 ? .045 + .035 * t / .18 : .08 * (1 - .8 * (t - .18) / .82)), th = B * (.032 * (1 - t) + .005);
			const double tw = (1 - t) * .5;
			const AuPoint x = side * cos(tw) + f.f * sin(tw), y = f.f * cos(tw) - side * sin(tw);
			const AuPoint o = f.At(hub, 0, 0) + out * (r * .3 + B * t);
			return Ring() << o - x * (chord * .35) << o + y * (th * .5) << o + x * (chord * .65) << o - y * (th * .5);
		};
		QList<Ring> blade;
		for(int i = 0; i <= steps; ++i)
			blade << sec(.88 * i / steps);
		Loft(pf.structure, blade);
		Loft(pf.trim, QList<Ring>() << sec(.88) << sec(1.0));
	}
}

// A mirror or a panel on a post, tilted 'lean' degrees from level towards
// the way it faces.
void Panel(PieceFaces& pf, const PlanPiece& p, const AuPoint& c, const AuPoint& facing, double half, double H, int lod)
{
	const double t = (p.lean != 0 ? p.lean : 40) * kPi / 180;
	const Frame g(c, facing);
	const AuPoint nrm = g.u * cos(t) + g.f * sin(t), up = g.u * sin(t) - g.f * cos(t);
	const AuPoint o = c + g.u * H;
	auto ring = [&](double off, double k) {
		return Ring() << o + nrm * off + g.s * (half * k) + up * (half * .62 * k) << o + nrm * off - g.s * (half * k) + up * (half * .62 * k)
				<< o + nrm * off - g.s * (half * k) - up * (half * .62 * k) << o + nrm * off + g.s * (half * k) - up * (half * .62 * k);
	};
	Loft(pf.structure, QList<Ring>() << ring(-.12, .97) << ring(.18, 1));
	Rod(pf.trim, c + AuPoint(0, 0, -1.5), o - nrm * .1, .35, .28, Lod(lod, 4, 4, 6));
}

// A pipe, a gun barrel or a lattice truss from a to b.
void Tube(PieceFaces& pf, const PlanPiece& p, const AuPoint& a, const AuPoint& b, double R, int lod)
{
	const Frame f(a, b - a);
	const double L = (b - a).Length();
	const int n = Lod(lod, 6, 8, 12);
	if(p.shape == "truss")
	{
		const double r = R * .11;
		const int bays = qBound(1, qRound(L / (R * 2.1)), Lod(lod, 4, 8, 14));
		for(int i = 0; i < 4; ++i)
		{
			const double s = (i == 0 || i == 3) ? 1 : -1, u = i < 2 ? 1 : -1;
			Bar(pf.structure, f, 0, L, s * R - r, u * R - r, s * R + r, u * R + r);
		}
		auto corner = [&](double l, int i) { return f.At(l, (i % 4 == 0 || i % 4 == 3) ? R : -R, i % 4 < 2 ? R : -R); };
		for(int k = 0; k < bays; ++k)
			for(int i = 0; i < 4; ++i)
				Rod(pf.trim, corner(L * k / bays, i + (k % 2)), corner(L * (k + 1) / bays, i + 1 - (k % 2)), r * .8, r * .8, 4);
		return;
	}
	if(p.shape == "barrel")
	{
		// A spinal gun: rings along it, a lit muzzle.
		Loft(pf.trim, QList<Ring>() << Round(f, 0, R, R, n) << Round(f, L * .93, R * .82, R * .82, n) << Round(f, L * .94, R, R, n)
				<< Round(f, L, R, R, n) << Round(f, L, R * .62, R * .62, n) << Round(f, L * .95, R * .6, R * .6, n));
		Loft(pf.light, QList<Ring>() << Round(f, L * .945, R * .55, R * .55, n) << Round(f, L * .965, R * .55, R * .55, n));
		const int rings = Lod(lod, 2, 4, 6);
		for(int i = 0; i < rings; ++i)
		{
			const double at = L * (.12 + .74 * i / qMax(1, rings - 1));
			Loft(pf.structure, QList<Ring>() << Cut(f, at, R * 1.25, R * 1.25, .5) << Cut(f, at + qMin(R * .9, L * .05), R * 1.25, R * 1.25, .5));
		}
		return;
	}
	Loft(pf.structure, QList<Ring>() << Round(f, 0, R, R, n) << Round(f, L, R, R, n));
	const int flanges = qBound(2, qRound(L / (R * 7)) + 1, Lod(lod, 2, 4, 7));
	for(int i = 0; i < flanges; ++i)
	{
		const double at = (L - R * .4) * i / (flanges - 1);
		Loft(pf.trim, QList<Ring>() << Round(f, at, R * 1.18, R * 1.18, n) << Round(f, at + R * .4, R * 1.18, R * 1.18, n));
	}
}

// A ring lying flat: a torus of 'R' to the middle of its tube, 'r' the
// tube's radius, with collars round it ("magnets") or a lit band outside
// ("lit") when asked for.
void Hoop(PieceFaces& pf, const PlanPiece& p, const AuPoint& c, double R, double r, int lod)
{
	const int N = Lod(lod, 16, 22, 32), m = p.shape == "flat" ? 8 : Lod(lod, 6, 8, 10);
	const double w = r, h = p.shape == "flat" ? r * .45 : r;
	auto closed = [&](AuScFaceList& to, const std::function<QList<QPointF>(double)>& sec) {
		AuScFaceList faces;
		QList<Ring> rings;
		for(int i = 0; i < N; ++i)
		{
			const double a = 2 * kPi * i / N;
			Ring q;
			for(const QPointF& s : sec(a))
				q << AuPoint(c.x + (R + s.x()) * cos(a), c.y + (R + s.x()) * sin(a), c.z + s.y());
			rings << q;
		}
		for(int i = 0; i < N; ++i)
		{
			const Ring& a = rings.at(i);
			const Ring& b = rings.at((i + 1) % N);
			for(int j = 0; j < a.size(); ++j)
			{
				const int k = (j + 1) % a.size();
				Tri(faces, a[j], a[k], b[k]);
				Tri(faces, a[j], b[k], b[j]);
			}
		}
		OrientAsHull(faces);
		to.AddFaces(faces);
	};
	closed(pf.structure, [&](double) {
		QList<QPointF> s;
		for(int j = 0; j < m; ++j)
		{
			const double a = 2 * kPi * (j + .5) / m;
			s << QPointF(w * cos(a), h * sin(a));
		}
		return s;
	});
	if(p.style == "lit" || p.style == "magnets")
		closed(pf.light, [&](double) {
			return QList<QPointF>() << QPointF(w * .6, -h * .16) << QPointF(w * 1.03, -h * .16) << QPointF(w * 1.03, h * .16) << QPointF(w * .6, h * .16);
		});
	if(p.style == "magnets")
	{
		const int k = Lod(lod, 6, 8, 12);
		for(int i = 0; i < k; ++i)
		{
			const double a = 2 * kPi * (i + .5) / k;
			const AuPoint out(cos(a), sin(a), 0), side(-sin(a), cos(a), 0);
			const Frame f(c + out * R - side * (r * .28), side);
			Loft(pf.trim, QList<Ring>() << Cut(f, 0, r * 1.22, r * 1.22, .5) << Cut(f, r * .56, r * 1.22, r * 1.22, .5));
		}
	}
}

// What a wall wears, along its line, standing out to the line's left: ribs
// (frames, pilasters), an armour belt of plates, a trench (a dark channel full
// of small machinery between two lips), rows of small lit windows, a cornice.
void Flank(PieceFaces& pf, const PlanPiece& p, const AuPoint& a, const AuPoint& b, double H, double out, double pitch, int lod)
{
	const Frame f(a, b - a);
	const double L = (b - a).Length(), in = -1.0;		// Into the wall.
	// The frame's side is up x along: the line's left.
	Dice dice(p);
	auto slab = [&](AuScFaceList& to, double x0, double x1, double z0, double z1, double depth, double bevel) {
		const double e = qMin(bevel, qMin(x1 - x0, z1 - z0) * .3);
		Loft(to, QList<Ring>()
				<< (Ring() << f.At(x0, in, z0) << f.At(x1, in, z0) << f.At(x1, in, z1) << f.At(x0, in, z1))
				<< (Ring() << f.At(x0, depth - e, z0) << f.At(x1, depth - e, z0) << f.At(x1, depth - e, z1) << f.At(x0, depth - e, z1))
				<< (Ring() << f.At(x0 + e, depth, z0 + e) << f.At(x1 - e, depth, z0 + e) << f.At(x1 - e, depth, z1 - e) << f.At(x0 + e, depth, z1 - e)));
	};
	const int n = qBound(1, qRound(L / pitch), Lod(lod, 5, 10, 24));
	if(p.shape == "ribs")
	{
		const double w = qMin(out * 1.1, L / n * .3);
		for(int i = 0; i <= n; ++i)
		{
			const double x = qBound(w / 2, L * i / n, L - w / 2);
			slab(pf.structure, x - w / 2, x + w / 2, 0, H, out, out * .35);
		}
		return;
	}
	if(p.shape == "plates")
	{
		for(int i = 0; i < n; ++i)
		{
			const double x0 = L * i / n + .3, x1 = L * (i + 1) / n - .3;
			const double k = dice.Next();
			slab(k < .16 ? pf.trim : pf.structure, x0, x1, k > .8 ? H * .22 : 0, H, out * (k < .3 ? .6 : 1), out * .7);
		}
		return;
	}
	if(p.shape == "trench")
	{
		const double lip = H * .16;
		slab(pf.structure, 0, L, 0, lip, out, out * .3);
		slab(pf.structure, 0, L, H - lip, H, out, out * .3);
		slab(pf.trim, .2, L - .2, lip * .8, H - lip * .8, out * .3, .05);
		const int k = qBound(2, qRound(L / (pitch * .45)), Lod(lod, 4, 14, 34));
		for(int i = 0; i < k; ++i)
		{
			const double w = L / k, x0 = w * i + w * dice.Range(.05, .3), x1 = x0 + w * dice.Range(.3, .65);
			const double z0 = lip + (H - 2 * lip) * dice.Range(0, .35), z1 = z0 + (H - lip - z0) * dice.Range(.45, 1);
			if(dice.Next() < .22)
				slab(pf.light, x0, qMin(L, x0 + w * .3), z0, z0 + qMin(.7, (H - 2 * lip) * .22), out * .45, .02);
			else
				slab(pf.structure, x0, qMin(L, x1), z0, z1, out * dice.Range(.45, .85), .12);
		}
		return;
	}
	if(p.shape == "windows")
	{
		// Rows of small lights, some dark, in groups.
		const int rows = qBound(1, qRound(H / 4.5), 3), k = qBound(2, qRound(L / 3.2), Lod(lod, 6, 14, 30));
		for(int j = 0; j < rows; ++j)
			for(int i = 0; i < k; ++i)
			{
				if(dice.Next() < .3)
					continue;
				const double w = L / k, x0 = w * (i + .2), z0 = H * (j + .35) / rows;
				slab(pf.light, x0, x0 + qMin(1.9, w * .6), z0, z0 + qMin(1.0, H / rows * .3), out, .02);
			}
		return;
	}
	// A cornice: three courses stepping out.
	slab(pf.structure, 0, L, 0, H * .34, out * .45, .05);
	slab(pf.trim, 0, L, H * .34, H * .6, out * .7, .05);
	slab(pf.structure, 0, L, H * .6, H, out, H * .1);
	if(p.style == "dentils")
		for(int i = 0; i < n; ++i)
			slab(pf.structure, L * (i + .3) / n, L * (i + .7) / n, -H * .3, H * .3, out * .62, .05);
}

// Battlements along a line: a parapet with merlons.
void Merlons(PieceFaces& pf, const PlanPiece& p, const AuPoint& a, const AuPoint& b, double H, double thick, double pitch, int lod)
{
	const Frame f(a, b - a);
	const double L = (b - a).Length();
	Bar(pf.structure, f, 0, L, -thick / 2, -1.5, thick / 2, H * .45);
	const int n = qBound(1, qRound(L / pitch), Lod(lod, 10, 24, 60));
	for(int i = 0; i < n; ++i)
	{
		const double x0 = L * (i + .22) / n, x1 = L * (i + .78) / n;
		if(p.shape == "swallow")
		{
			const double m = (x0 + x1) / 2;
			for(int s = -1; s <= 1; s += 2)
			{
				const double e = s < 0 ? x0 : x1;
				Loft(pf.structure, QList<Ring>() << Quad4(f, qMin(e, m), -thick / 2, H * .4, thick / 2, s < 0 ? H : H * .72)
						<< Quad4(f, qMax(e, m), -thick / 2, H * .4, thick / 2, s < 0 ? H * .72 : H));
			}
		}
		else
			Bar(pf.structure, f, x0, x1, -thick / 2, H * .4, thick / 2, H);
	}
	// A corbel course under it, outside.
	if(p.style == "corbelled")
		Bar(pf.trim, f, 0, L, -thick * .9, -1.2, thick * .9, 0);
}

}	// namespace

//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|

const QList<PieceKindInfo>& PartKinds()
{
	static const QList<PieceKindInfo> kinds = {
		{ "engine", "Engine", "pod,nozzle,block,warp", "",
				"A drive from its front end to its exhaust: a round pod with an intake (pod), a bare thrust bell (nozzle), an "
				"armoured housing with thrusters side by side (block) or a long nacelle with a lit collector and glowing sides "
				"(warp). Its size is its radius; lift raises its middle line." },
		{ "turret", "Turret", "twin,single,triple,pdc,missile", "",
				"A gun turret facing the second point (fore if none): one to three barrels, point defence (pdc) or a missile "
				"launcher. Its size is its radius, its height the barrels' length, lean raises them. With a weapon it is the game's own "
				"turret: it turns and fires, rests looking fore, and needs a gunner's station and a troop berth." },
		{ "fin", "Fin or wing", "", "plain,tipped,lit",
				"A blade standing on the line from its leading end to its trailing one: 'height' long, swept back 'size' cells, "
				"its tip 'spacing' of its root (0.4), leaning 'lean' degrees to the line's left (90: a wing)." },
		{ "vane", "Upright fin", "swept,square", "plain,tipped,lit",
				"A blade on end against a wall, from its first point out to its second, 'height' high: a rocket's swept fin, or a "
				"radiator (square)." },
		{ "block", "Superstructure", "plain,wedge,stepped,bridge", "plain,lit",
				"A bevelled block over a rectangle: plain, raked at its front (wedge), in two tiers (stepped) or with a lit "
				"band of bridge windows (bridge); lit: rows of small lit windows, which give a big ship its scale." },
		{ "mast", "Mast or dish", "mast,dish,radome,array", "",
				"A mast with cross arms and a beacon, a dish facing the second point, a radome or a bristle of aerials." },
		{ "detail", "Surface detail", "machinery,plates,vents", "",
				"Detail over a rectangle: machinery (boxes, ducts and pipes), armour plates or a row of vents." },
		{ "stack", "Stack or tower", "chimney,cooling,silo,tank,drum,reactor,dome,needle,ogive", "plain,eight",
				"Something round standing up: a chimney, a cooling tower, a silo, a ball tank on legs, a drum, a reactor's "
				"containment, a ribbed dome with a lantern, a stepped needle of a spire or a rocket's nose (ogive; eight: eight-sided, for an octagonal body)." },
		{ "rotor", "Wind turbine", "", "",
				"A wind turbine facing the second point; its size is a blade's length." },
		{ "panel", "Mirror or solar panel", "", "",
				"A flat panel on a post facing the second point, tilted 'lean' degrees from level." },
		{ "tube", "Pipe, barrel or truss", "pipe,barrel,truss", "",
				"From one point to another, 'height' feet higher at the far end: a pipe with flanges, a spinal gun with a lit "
				"muzzle, or a lattice truss." },
		{ "hoop", "Ring", "round,flat", "plain,lit,magnets",
				"A ring lying flat, 'size' cells to the middle of its tube, the tube 'thick' feet in radius; with a lit band "
				"round it (lit), and with magnet collars (magnets)." },
		{ "flank", "Wall detail", "ribs,plates,trench,windows,cornice", "plain,dentils",
				"What a wall wears, along a line on it, standing out to the line's left: ribs, armour plates, a trench of small "
				"machinery, rows of small lit windows or a cornice. 'height' high, 'thick' feet out, 'spacing' cells apart; "
				"lift says how high it starts." },
		{ "merlons", "Battlements", "square,swallow", "plain,corbelled",
				"A battlemented parapet along a line, square or swallow-tailed, 'spacing' cells from merlon to merlon." },
		{ "screen", "Media screen (buildings)", "wall,posts,inside", "16:9,9:16,4:3,1:1",
				"A screen as wide as its line: on an outside wall (wall), free-standing on two posts (posts) or in a room (inside). "
				"In the game it is dark; with the OpenShores Linux hook it shows the player's own pictures and videos. The style is its "
				"proportions, 'height' another height, 'lift' how high its lower edge is, 'lean' tilts its top to the reader (-90: flat, "
				"facing up). It faces away from the hull or into the room, else to the line's left." },
	};
	return kinds;
}

bool IsPartKind(const QString& kind)
{
	for(const PieceKindInfo& k : PartKinds())
		if(kind == QLatin1String(k.kind))
			return true;
	return false;
}

PiecePick PartPick(const PlanPiece& p)
{
	if(p.kind == "engine" || p.kind == "vane" || p.kind == "fin" || p.kind == "tube" || p.kind == "merlons" || p.kind == "flank" || p.kind == "screen")
		return PickLine;
	if(p.kind == "block" || p.kind == "detail")
		return PickRect;
	return PickRadius;
}

void FillPart(const TriPlan& plan, PlanPiece& p)
{
	const double cf = plan.cellFeet, df = plan.deckFeet;
	auto def = [](double& v, double d) { if(v <= 0) v = d; };
	const double len = QLineF(p.x, p.y, p.x2, p.y2).length(), side = qMin(qAbs(p.x2 - p.x), qAbs(p.y2 - p.y));
	if(p.kind == "engine")
		def(p.size, qBound(.6, len * .18, 4.0));
	else if(p.kind == "turret")
		def(p.size, 1.2);
	else if(p.kind == "fin")
	{
		def(p.height, len * cf * .8);
		def(p.thick, qBound(.8, len * cf * .07, 4.0));
		def(p.spacing, .4);
	}
	else if(p.kind == "vane")
	{
		def(p.height, p.shape == "square" ? df * 3 : len * cf * 2);
		def(p.thick, p.shape == "square" ? 1.4 : 2.5);
	}
	else if(p.kind == "block")
	{
		def(p.height, qBound(4.0, side * cf * .5, df * 2));
		def(p.thick, qBound(.8, side * cf * .12, 4.0));
	}
	else if(p.kind == "mast")
	{
		const bool ball = p.shape == "radome", dish = p.shape == "dish";
		def(p.size, ball || dish ? 1.2 : p.shape == "array" ? .8 : .22);
		def(p.height, ball ? p.size * cf : dish ? p.size * cf * .9 : df * 1.8);
	}
	else if(p.kind == "detail")
		def(p.height, p.shape == "plates" ? .7 : 2.5);
	else if(p.kind == "stack")
	{
		def(p.size, p.shape == "cooling" ? 8 : p.shape == "chimney" ? 1.3 : 3);
		def(p.height, p.shape == "cooling" ? p.size * cf * 2.6 : p.shape == "chimney" ? df * 9 : p.shape == "needle" ? p.size * cf * 6
				: p.shape == "dome" ? p.size * cf * 1.15 : p.shape == "tank" ? p.size * cf * 2.3 : p.size * cf * 1.6);
	}
	else if(p.kind == "rotor")
	{
		def(p.size, 9);
		def(p.height, p.size * cf * 1.9);
	}
	else if(p.kind == "panel")
	{
		def(p.size, 1);
		def(p.height, p.size * cf * .75);
	}
	else if(p.kind == "tube")
		def(p.size, .4);
	else if(p.kind == "hoop")
	{
		def(p.size, 5);
		def(p.thick, p.size * cf * .22);
	}
	else if(p.kind == "flank")
	{
		def(p.height, p.shape == "cornice" ? 2.5 : df * .7);
		def(p.thick, p.shape == "windows" ? .25 : 1.2);
		def(p.spacing, p.shape == "cornice" ? .6 : 2);
	}
	else if(p.kind == "screen")
	{
		def(p.height, len * cf * (p.style == "9:16" ? 16 / 9. : p.style == "4:3" ? .75 : p.style == "1:1" ? 1 : 9 / 16.));
		def(p.lift, p.base == "roof" ? 1 : p.shape == "posts" ? 8 : 3);
	}
	else if(p.kind == "merlons")
	{
		def(p.height, 5);
		def(p.thick, 1.6);
		def(p.spacing, 1);
	}
	if(PartPick(p) == PickRect)
	{
		if(p.x2 < p.x)
			std::swap(p.x, p.x2);
		if(p.y2 < p.y)
			std::swap(p.y, p.y2);
	}
}

// A turret upside down, hanging from what it would stand on at height z.
static void HangUnder(PieceFaces& pf, double z)
{
	auto down = [z](const AuPoint& q) { return AuPoint(q.x, q.y, 2 * z - q.z); };
	for(AuScFaceList* list : { &pf.structure, &pf.trim, &pf.glass, &pf.crystal, &pf.light, &pf.base, &pf.baseTrim, &pf.gun, &pf.gunTrim })
	{
		AuScFaceList turned;
		for(AuScFace* f : *list)
			for(int v = 2; v < f->VertexCount(); ++v)
			{
				// Mirrored, so wound the other way round.
				const AuPoint a = down(f->Vertex(0)), b = down(f->Vertex(v)), c = down(f->Vertex(v - 1));
				AuPoint n = (b - a).Cross(c - a);
				const double len = n.Length();
				if(len < 1e-9)
					continue;
				n = n / len;
				turned.AddFace(AuScFaceTri(AuScPoint(a, 0.f, 0.f, n), AuScPoint(b, 0.f, 0.f, n), AuScPoint(c, 0.f, 0.f, n)));
			}
		*list = turned;
	}
	for(AuPoint* q : { &pf.basePivot, &pf.gunPivot, &pf.emitLoc, &pf.sightLoc })
		*q = down(*q);
}

ScreenPlace PlaceScreen(const TriPlan& plan, const PlanPiece& p, double zBase)
{
	const QPointF a = plan.CellPointToWorld(p.x, p.y), b = plan.CellPointToWorld(p.x2, p.y2), mid = (a + b) / 2;
	ScreenPlace s;
	s.width = QLineF(a, b).length();
	s.height = p.height;
	const QPointF d = (b - a) / qMax(1e-6, s.width);
	QPointF out(-d.y(), d.x());
	// The side of the wall it is on.
	const bool inside = p.shape == "inside";
	auto solid = [&](const QPointF& way) {
		const QPointF q = mid + way * (plan.cellFeet * .4);
		if(inside)
			return plan.RoomAtPoint(p.deck, (q.x() - plan.CellPointToWorld(0, 0).x()) / plan.cellFeet,
					(q.y() - plan.CellPointToWorld(0, 0).y()) / plan.cellFeet) < 0;
		const QPointF c = (q - plan.CellPointToWorld(0, 0)) / plan.cellFeet;
		const int cx = int(std::floor(c.x())), cy = int(std::floor(c.y()));
		for(int k = 0; k < 4; ++k)
			if(plan.Valid(TriRef(p.deck, cx, cy, k)) && plan.Hull(TriRef(p.deck, cx, cy, k)))
				return true;
		return false;
	};
	if(p.base != "roof" && solid(out) && !solid(-out))
		out = -out;
	// The reader's right: they look against 'out'.
	const QPointF right(-out.y(), out.x());
	const double lean = p.lean * kPi / 180;
	s.out = AuPoint(out.x(), out.y(), 0);
	s.up = AuPoint(0, 0, 1) * std::cos(lean) + s.out * std::sin(lean);
	s.face = s.out * std::cos(lean) - AuPoint(0, 0, 1) * std::sin(lean);
	const AuPoint m(mid.x(), mid.y(), zBase + p.lift), r(right.x(), right.y(), 0);
	s.left = m - r * (s.width / 2);
	s.right = m + r * (s.width / 2);
	return s;
}

void MakePart(PieceFaces& pf, const TriPlan& plan, const PlanPiece& p, double zBase, int lod)
{
	if(p.kind == "screen")
	{
		// (For the sketch and the face count; the build makes its own, AddScreens.)
		const ScreenPlace s = PlaceScreen(plan, p, zBase);
		const AuPoint u = s.up * s.height, f = s.face * .3;
		const AuPoint q[8] = { s.left, s.right, s.right + u, s.left + u, s.left + f, s.right + f, s.right + u + f, s.left + u + f };
		static const int sides[6][4] = { { 0, 1, 2, 3 }, { 4, 5, 6, 7 }, { 0, 1, 5, 4 }, { 3, 2, 6, 7 }, { 0, 3, 7, 4 }, { 1, 2, 6, 5 } };
		const AuPoint c = (q[0] + q[6]) / 2.0;
		for(const int* w : sides)
			for(int i = 1; i < 3; ++i)
			{
				AuPoint x = q[w[0]], y = q[w[i]], z = q[w[i + 1]];
				AuPoint n = (z - x).Cross(y - x);
				if(n.Dot(x - c) < 0)
				{
					std::swap(y, z);
					n = n * -1.0;
				}
				n = n / qMax(1e-9, double(n.Length()));
				pf.structure.AddFace(AuScFaceTri(AuScPoint(x, 0.f, 0.f, n), AuScPoint(y, 0.f, 0.f, n), AuScPoint(z, 0.f, 0.f, n)));
			}
		return;
	}
	const double cf = plan.cellFeet;
	const QPointF qa = plan.CellPointToWorld(p.x, p.y), qb = plan.CellPointToWorld(p.x2, p.y2);
	const AuPoint a(qa.x(), qa.y(), zBase + p.lift), b(qb.x(), qb.y(), zBase + p.lift);
	// The way a part on a point faces: its second point, else fore.
	const bool aimed = (p.x2 != 0 || p.y2 != 0) && QLineF(qa, qb).length() > .05;
	const AuPoint facing = aimed ? AuPoint(b.x - a.x, b.y - a.y, 0) : AuPoint(1, 0, 0);
	const double R = p.size * cf;
	const double x0 = qMin(a.x, b.x), x1 = qMax(a.x, b.x), y0 = qMin(a.y, b.y), y1 = qMax(a.y, b.y);
	if(p.kind == "engine")
		Engine(pf, p, a, b, R, cf, lod);
	else if(p.kind == "turret")
	{
		Turret(pf, p, a, facing, R, lod, p.Works() && !plan.IsBuilding());
		if(p.base == "under")
			HangUnder(pf, a.z);
	}
	else if(p.kind == "fin")
		Fin(pf, p, a, b, p.height, p.size * cf, p.thick, lod);
	else if(p.kind == "vane")
		Vane(pf, p, a, b, p.height, p.thick, lod);
	else if(p.kind == "block")
		Block(pf, p, x0, y0, x1, y1, a.z, p.height, p.thick, lod);
	else if(p.kind == "mast")
		Mast(pf, p, a, facing, R, p.height, lod);
	else if(p.kind == "detail")
		Detail(pf, p, x0, y0, x1, y1, a.z, p.height, lod);
	else if(p.kind == "stack")
		Stack(pf, p, a, R, p.height, lod);
	else if(p.kind == "rotor")
		Rotor(pf, p, a, facing, R, p.height, lod);
	else if(p.kind == "panel")
		Panel(pf, p, a, facing, R, p.height, lod);
	else if(p.kind == "tube")
		Tube(pf, p, a, AuPoint(b.x, b.y, b.z + p.height), R, lod);
	else if(p.kind == "hoop")
		Hoop(pf, p, a, R, p.thick, lod);
	else if(p.kind == "flank")
		Flank(pf, p, a, b, p.height, p.thick, p.spacing * cf, lod);
	else if(p.kind == "merlons")
		Merlons(pf, p, a, b, p.height, p.thick, p.spacing * cf, lod);
}
