//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
// shipgen - turning a triangle plan into a blueprint.
//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|

#include "effects.h"
#include "planbuild.h"
#include "livedisplay.h"
#include "pieceparts.h"
#include "texcompress.h"
#include "wayfinding.h"
#include "stats.h"
#include "proctex.h"
#include "paint.h"
#include "pieceparts.h"
#include "pieces.h"
#include "plantools.h"
#include "decal.h"
#include "lights.h"
#include "interiortrim.h"
#include "bridgeshape.h"
#include "interiorstyle.h"
#include <QElapsedTimer>
#include <QMutexLocker>
#include "windowleak.h"
#include "cockpit.h"
#include "sohfile.h"
#include <atomic>
#include <thread>
#include <QRegularExpression>

#include <QFile>
#include <QFileInfo>
#include <QTextStream>
#include <QHash>
#include <QMutex>
#include <QLineF>
#include <QMap>
#include <QQueue>
#include <QSet>
#include <cmath>
#include <algorithm>
#include <array>
#include <functional>
#include <memory>
#include <numeric>
#include <queue>

#include "aubdreport.h"
#include "auscreport.h"
#include "audit.h"
#include "building.h"
#include "generate.h"
#include "aether.h"
#include "names.h"
#include "view.h"
#include "mesh.h"
#include <functional>
#include "auscdesign.h"
#include "auscparts.h"
#include "generate.h"
#include "interior.h"
#include "names.h"
#include "shipgen.h"
#include "meshunion.h"

#ifdef SHIPGEN_HAVE_MANIFOLD
// The Manifold library's C interface (Apache-2.0): its C++ one needs C++17.
#include <manifold/manifoldc.h>
#endif

namespace {

// A triangle mesh with shared vertices and a paint index per face.
struct IndexedMesh
{
	QVector<AuPoint>	v;
	QVector<int>		f;			// Three vertex indices per face.
	QVector<int>		paint;		// One per face.

	int		Faces() const { return f.size() / 3; }
	AuPoint	Normal(int face) const
	{
		const AuPoint& a = v[f[face*3]];
		const AuPoint& b = v[f[face*3 + 1]];
		const AuPoint& c = v[f[face*3 + 2]];
		AuPoint n = (b - a).Cross(c - a);
		const double len = n.Length();
		return len > 1e-12 ? n / len : AuPoint(0, 0, 0);
	}
};

// One closed surface round two closed meshes that overlap: their union, by
// the Manifold library (a hull drawn or walled in beside a model's own faces,
// PlanModel::hullFrom "joined"). Each must be closed and its faces turned
// outwards (counter-clockwise seen from outside). The paint is left 0 for
// the caller to paint again. False, with why, if it cannot be done.
bool JoinMeshes(const IndexedMesh& a, const IndexedMesh& b, IndexedMesh& out, QString& why)
{
#ifdef SHIPGEN_HAVE_MANIFOLD
	auto toManifold = [](const IndexedMesh& m) {
		std::vector<double> verts;
		verts.reserve(m.v.size() * 3);
		for(const AuPoint& p : m.v)
		{
			verts.push_back(p.x);
			verts.push_back(p.y);
			verts.push_back(p.z);
		}
		std::vector<uint64_t> tris(m.f.begin(), m.f.end());
		ManifoldMeshGL64* gl = manifold_meshgl64(manifold_alloc_meshgl64(), verts.data(), m.v.size(), 3,
				tris.data(), m.Faces());
		// Corners at the same place are one (the meshes may repeat them).
		ManifoldMeshGL64* merged = manifold_meshgl64_merge(manifold_alloc_meshgl64(), gl);
		ManifoldManifold* solid = manifold_of_meshgl64(manifold_alloc_manifold(), merged);
		manifold_delete_meshgl64(gl);
		manifold_delete_meshgl64(merged);
		return solid;
	};
	auto failed = [](ManifoldManifold* s) {
		switch(manifold_status(s))
		{
		case MANIFOLD_NO_ERROR: return QString();
		case MANIFOLD_NOT_MANIFOLD: return QString("it is not one closed surface");
		case MANIFOLD_NON_FINITE_VERTEX: return QString("it has a corner at no real place");
		default: return QString("Manifold error %1").arg(int(manifold_status(s)));
		}
	};
	ManifoldManifold* sa = toManifold(a);
	ManifoldManifold* sb = toManifold(b);
	QString problem = failed(sa);
	if(!problem.isEmpty())
		problem = "the model's faces: " + problem;
	else if(!(problem = failed(sb)).isEmpty())
		problem = "what stands out of it: " + problem;
	ManifoldManifold* joined = 0;
	if(problem.isEmpty())
	{
		joined = manifold_union(manifold_alloc_manifold(), sa, sb);
		problem = failed(joined);
		if(problem.isEmpty() && manifold_num_tri(joined) == 0)
			problem = "nothing was left";
	}
	if(problem.isEmpty())
	{
		ManifoldMeshGL64* gl = manifold_get_meshgl64(manifold_alloc_meshgl64(), joined);
		const size_t nProps = manifold_meshgl64_num_prop(gl);
		std::vector<double> props(manifold_meshgl64_vert_properties_length(gl));
		std::vector<uint64_t> tris(manifold_meshgl64_tri_length(gl));
		manifold_meshgl64_vert_properties(props.data(), gl);
		manifold_meshgl64_tri_verts(tris.data(), gl);
		manifold_delete_meshgl64(gl);
		out = IndexedMesh();
		for(size_t i = 0; nProps >= 3 && i + 2 < props.size(); i += nProps)
			out.v << AuPoint(props[i], props[i + 1], props[i + 2]);
		for(uint64_t t : tris)
			out.f << int(t);
		out.paint.fill(0, out.Faces());
	}
	manifold_delete_manifold(sa);
	manifold_delete_manifold(sb);
	if(joined)
		manifold_delete_manifold(joined);
	why = problem;
	return problem.isEmpty();
#else
	Q_UNUSED(a);
	Q_UNUSED(b);
	Q_UNUSED(out);
	why = "this build has no Manifold library";
	return false;
#endif
}

// The vertices of the plan: grid corners and cell middles, on levels. A
// corner (ix, iy) is at half-cell (2ix, 2iy), a middle at (2cx+1, 2cy+1).
qint64 VertexKey(int hx, int hy, int level)
{
	return (qint64(hx + 2) * 4096 + qint64(hy + 2)) * 4096 + qint64(level);
}

void HalfCellCorners(const TriRef& t, int hx[3], int hy[3])
{
	static const int cxo[4] = { 0, 1, 1, 0 };
	static const int cyo[4] = { 0, 0, 1, 1 };
	hx[0] = 2 * (t.cx + cxo[t.k]);
	hy[0] = 2 * (t.cy + cyo[t.k]);
	hx[1] = 2 * (t.cx + cxo[(t.k + 1) % 4]);
	hy[1] = 2 * (t.cy + cyo[(t.k + 1) % 4]);
	hx[2] = 2 * t.cx + 1;
	hy[2] = 2 * t.cy + 1;
}

// Builds the closed surface of a set of triangle prisms. 'inside' says which
// triangles are filled; deck d covers levels d*rows to (d+1)*rows, whose
// heights 'zOf' gives. Filled prisms on decks next to each other are joined
// when 'joinDecks' is set. With 'inward' the faces wind into the solid.
IndexedMesh BuildPrisms(const TriPlan& plan, const std::function<bool(const TriRef&)>& inside,
		const std::function<double(int)>& zOf, int rows, bool joinDecks, bool inward,
		const std::function<int(const TriRef&)>& paintOf)
{
	IndexedMesh mesh;
	QHash<qint64, int> index;
	auto vertex = [&](int hx, int hy, int level) -> int {
		const qint64 key = VertexKey(hx, hy, level);
		QHash<qint64, int>::const_iterator it = index.constFind(key);
		if(it != index.constEnd())
			return it.value();
		const double s = plan.cellFeet;
		const AuPoint p((hx / 2.0 - plan.Width() / 2.0) * s, (hy / 2.0 - plan.Depth() / 2.0) * s, zOf(level));
		const int i = mesh.v.size();
		mesh.v.append(p);
		index.insert(key, i);
		return i;
	};
	auto face = [&](int a, int b, int c, int paint) {
		if(inward)
			std::swap(b, c);
		mesh.f << a << b << c;
		mesh.paint << paint;
	};

	for(int d = 0; d < plan.Decks(); ++d)
		for(int cy = 0; cy < plan.Depth(); ++cy)
			for(int cx = 0; cx < plan.Width(); ++cx)
				for(int k = 0; k < 4; ++k)
				{
					const TriRef t(d, cx, cy, k);
					if(!inside(t))
						continue;
					const int paint = paintOf(t);
					int hx[3], hy[3];
					HalfCellCorners(t, hx, hy);
					const int top = (d + 1) * rows, bottom = d * rows;

					const TriRef above(d + 1, cx, cy, k), below(d - 1, cx, cy, k);
					if(!(joinDecks && plan.Valid(above) && inside(above)))
						face(vertex(hx[0], hy[0], top), vertex(hx[1], hy[1], top), vertex(hx[2], hy[2], top), paint);
					if(!(joinDecks && plan.Valid(below) && inside(below)))
						face(vertex(hx[0], hy[0], bottom), vertex(hx[2], hy[2], bottom), vertex(hx[1], hy[1], bottom), paint);

					// The walls, where the triangle across an edge is empty.
					for(int e = 0; e < 3; ++e)
					{
						const TriRef across = plan.Across(t, e);
						if(plan.Valid(across) && inside(across))
							continue;
						const int p = e, q = (e + 1) % 3;
						for(int r = 0; r < rows; ++r)
						{
							const int l0 = bottom + r, l1 = l0 + 1;
							const int p0 = vertex(hx[p], hy[p], l0), q0 = vertex(hx[q], hy[q], l0);
							const int p1 = vertex(hx[p], hy[p], l1), q1 = vertex(hx[q], hy[q], l1);
							face(p0, q0, q1, paint);
							face(p0, q1, p1, paint);
						}
					}
				}
	return mesh;
}

// The drawn hull triangles, with the gaps filled where two parts of the
// hull would touch only along an edge: round a point of a deck, the filled
// triangles must make one wedge, not two or more (a checkerboard corner);
// and a triangle may not meet the triangle across its edge on the deck
// above (or below) when neither the one above it nor the one across on its
// own deck is filled. Such an edge would have four faces, which the engine's
// door and window cutting tears open (the Omega: 76 edges, then 751 open
// ones, and the game hung loading it). Only fills, so every drawn triangle
// stays inside; 'added' counts the triangles filled in.
QVector<bool> ManifoldHull(const TriPlan& plan, int& added)
{
	const int W = plan.Width(), D = plan.Depth(), decks = plan.Decks();
	auto id = [W, D](const TriRef& t) { return ((t.deck * D + t.cy) * W + t.cx) * 4 + t.k; };
	QVector<bool> filled(decks * D * W * 4, false);
	for(int d = 0; d < decks; ++d)
		for(int cy = 0; cy < D; ++cy)
			for(int cx = 0; cx < W; ++cx)
				for(int k = 0; k < 4; ++k)
					filled[id(TriRef(d, cx, cy, k))] = plan.Hull(TriRef(d, cx, cy, k));
	auto isFilled = [&](const TriRef& t) { return plan.Valid(t) && filled[id(t)]; };
	added = 0;

	for(int pass = 0; pass < 20; ++pass)
	{
		int changed = 0;
		for(int d = 0; d < decks; ++d)
		{
			// Round each point of the deck: its triangles by angle, with a
			// gap that may not be filled where the fan leaves the grid.
			for(int hy = 0; hy <= 2 * D; ++hy)
				for(int hx = 0; hx <= 2 * W; ++hx)
				{
					const bool middle = (hx % 2) && (hy % 2);
					if((hx % 2) != (hy % 2))
						continue;
					struct Item { double angle; TriRef t; };
					QVector<Item> fan;
					for(int cy = (hy - 1) / 2; cy <= hy / 2; ++cy)
						for(int cx = (hx - 1) / 2; cx <= hx / 2; ++cx)
						{
							if(cx < 0 || cy < 0 || cx >= W || cy >= D)
								continue;
							for(int k = 0; k < 4; ++k)
							{
								const TriRef t(d, cx, cy, k);
								int tx[3], ty[3];
								HalfCellCorners(t, tx, ty);
								bool touches = false;
								for(int i = 0; i < 3; ++i)
									touches = touches || (tx[i] == hx && ty[i] == hy);
								if(!touches)
									continue;
								const double mx = (tx[0] + tx[1] + tx[2]) / 3.0 - hx, my = (ty[0] + ty[1] + ty[2]) / 3.0 - hy;
								fan << Item{ atan2(my, mx), t };
							}
						}
					const int full = middle ? 4 : 8;
					if(fan.size() < 2)
						continue;
					std::sort(fan.begin(), fan.end(), [](const Item& a, const Item& b) { return a.angle < b.angle; });
					// A fan cut by the grid's edge: the gap is where the angle jumps.
					int start = 0;
					if(fan.size() < full)
					{
						double widest = -1;
						for(int i = 0; i < fan.size(); ++i)
						{
							const double next = i + 1 < fan.size() ? fan[i + 1].angle : fan[0].angle + 2 * M_PI;
							if(next - fan[i].angle > widest)
							{
								widest = next - fan[i].angle;
								start = (i + 1) % fan.size();
							}
						}
					}
					// The empty gaps between filled wedges.
					const int n = fan.size();
					QVector<QPair<int, int> > gaps;	// first index (from start), length
					int filledCount = 0;
					for(int i = 0; i < n; ++i)
						filledCount += isFilled(fan[(start + i) % n].t) ? 1 : 0;
					if(filledCount == 0 || filledCount == n)
						continue;
					const bool closed = fan.size() == full;
					for(int i = 0; i < n; )
					{
						if(isFilled(fan[(start + i) % n].t)) { ++i; continue; }
						int j = i;
						while(j < n && !isFilled(fan[(start + j) % n].t))
							++j;
						gaps << qMakePair(i, j - i);
						i = j;
					}
					// In a closed fan the first and last gap may be one.
					if(closed && gaps.size() > 1 && gaps.first().first == 0 && gaps.last().first + gaps.last().second == n)
					{
						gaps.first().first = gaps.last().first;
						gaps.first().second += gaps.last().second;
						gaps.removeLast();
					}
					// Runs of filled triangles: as many as gaps in a closed fan;
					// in an open one, a gap at either end does not part two runs.
					int inner = 0;
					for(const QPair<int, int>& g : gaps)
						if(closed || (g.first > 0 && g.first + g.second < n))
							++inner;
					const int runs = closed ? gaps.size() : inner + 1;
					if(runs < 2)
						continue;
					// Keep the widest gap (or the grid's edge) and fill the rest.
					int keep = -1;
					if(closed)
					{
						for(int g = 0; g < gaps.size(); ++g)
							if(keep < 0 || gaps[g].second > gaps[keep].second)
								keep = g;
					}
					for(int g = 0; g < gaps.size(); ++g)
					{
						if(g == keep)
							continue;
						if(!closed && (gaps[g].first == 0 || gaps[g].first + gaps[g].second == n))
							continue;
						for(int i = 0; i < gaps[g].second; ++i)
						{
							const TriRef& t = fan[(start + gaps[g].first + i) % n].t;
							filled[id(t)] = true;
							++changed;
						}
					}
				}

			// Between this deck and the one above: no two triangles meeting
			// only along an edge.
			if(d + 1 >= decks)
				continue;
			for(int cy = 0; cy < D; ++cy)
				for(int cx = 0; cx < W; ++cx)
					for(int k = 0; k < 4; ++k)
					{
						const TriRef t(d, cx, cy, k), up(d + 1, cx, cy, k);
						for(int e = 0; e < 3; ++e)
						{
							const TriRef across = plan.Across(t, e);
							if(!plan.Valid(across))
								continue;
							const TriRef acrossUp(d + 1, across.cx, across.cy, across.k);
							if(isFilled(t) && isFilled(acrossUp) && !isFilled(up) && !isFilled(across))
							{
								filled[id(up)] = true;
								++changed;
							}
							else if(!isFilled(t) && !isFilled(acrossUp) && isFilled(up) && isFilled(across))
							{
								filled[id(t)] = true;
								++changed;
							}
						}
					}
		}
		added += changed;
		if(changed == 0)
			break;
	}
	return filled;
}

// The plan distance from a point to a triangle of the plan (0 inside it).
double PlanDistance(const TriPlan& plan, const QPointF& q, const TriRef& t)
{
	QPointF c[3];
	plan.TriCorners(t, c);
	auto cross = [](const QPointF& a, const QPointF& b) { return a.x() * b.y() - a.y() * b.x(); };
	const double s0 = cross(c[1] - c[0], q - c[0]), s1 = cross(c[2] - c[1], q - c[1]), s2 = cross(c[0] - c[2], q - c[2]);
	if((s0 >= -1e-9 && s1 >= -1e-9 && s2 >= -1e-9) || (s0 <= 1e-9 && s1 <= 1e-9 && s2 <= 1e-9))
		return 0;
	double best = 1e30;
	for(int i = 0; i < 3; ++i)
	{
		const QPointF a = c[i], b = c[(i + 1) % 3], ab = b - a;
		const double len2 = QPointF::dotProduct(ab, ab);
		const double u = len2 > 0 ? qBound(0.0, QPointF::dotProduct(q - a, ab) / len2, 1.0) : 0.0;
		const QPointF d = q - (a + ab * u);
		best = qMin(best, sqrt(QPointF::dotProduct(d, d)));
	}
	return best;
}

// Slopes the hull between decks instead of stepping it (TriPlan::
// slopedDecks). Where the deck above is narrower, the ledge rises from the
// lower deck's edge to the top of the deck above; where the deck above is
// wider, its underside falls to the bottom of the deck below. Points only
// move outward from the solid, so every drawn triangle stays inside the
// hull (the user: the drawn hull is the least the hull may be). Returns
// false, leaving 'mesh' as it was, if the result is not a closed surface.
bool SlopeBetweenDecks(const TriPlan& plan, IndexedMesh& mesh, const std::function<double(int)>& zOf, int rows)
{
	const double eps = 1e-6;
	IndexedMesh out = mesh;
	// The plan distance from a point to the hull of a deck, and to what is
	// not hull of it (the grid's border counts as outside).
	auto distTo = [&plan](const QPointF& q, int deck, bool hull) {
		double best = 1e30;
		if(!hull)
		{
			const QPointF lo = plan.Corner(0, 0), hi = plan.Corner(plan.Width(), plan.Depth());
			best = qMin(qMin(q.x() - lo.x(), hi.x() - q.x()), qMin(q.y() - lo.y(), hi.y() - q.y()));
		}
		// Ring by ring out from the point's cell, until no cell farther out
		// can be nearer: a triangle in ring r is at least (r - 1) cells away.
		// Looking through the whole deck for every point took most of an
		// hour on a big plan (160 x 160 cells, 47 decks: the user, 2026-11-25).
		const QPointF c0 = plan.Corner(0, 0);
		const int W = plan.Width(), D = plan.Depth();
		const int pcx = int(floor((q.x() - c0.x()) / plan.cellFeet)), pcy = int(floor((q.y() - c0.y()) / plan.cellFeet));
		const int last = qMax(qMax(qAbs(pcx), qAbs(W - 1 - pcx)), qMax(qAbs(pcy), qAbs(D - 1 - pcy)));
		for(int r = 0; r <= last; ++r)
		{
			if((r - 1) * plan.cellFeet > best)
				break;
			for(int cy = pcy - r; cy <= pcy + r; ++cy)
			{
				if(cy < 0 || cy >= D)
					continue;
				const bool edgeRow = cy == pcy - r || cy == pcy + r;
				for(int cx = pcx - r; cx <= pcx + r; cx += edgeRow ? 1 : qMax(1, 2 * r))
				{
					if(cx < 0 || cx >= W)
						continue;
					for(int k = 0; k < 4; ++k)
					{
						const TriRef t(deck, cx, cy, k);
						if(plan.Hull(t) == hull)
							best = qMin(best, PlanDistance(plan, q, t));
					}
				}
			}
		}
		return best;
	};
	for(int d = 0; d + 1 < plan.Decks(); ++d)
	{
		const double zb = zOf((d + 1) * rows), up = zOf((d + 2) * rows) - zb, down = zb - zOf(d * rows);
		for(AuPoint& v : out.v)
		{
			if(v.z < zb - down - eps || v.z > zb + up + eps)
				continue;
			const QPointF q(v.x, v.y);
			const double inLower = distTo(q, d, true), outLower = distTo(q, d, false);
			const double inUpper = distTo(q, d + 1, true), outUpper = distTo(q, d + 1, false);
			// A ledge: on the lower deck's hull, not inside the upper's.
			if(v.z >= zb - eps && inLower < eps && outUpper < eps && (outLower > eps || inUpper > eps))
				v.z = qMax(v.z, zb + up * outLower / (outLower + inUpper));
			// An overhang: on the upper deck's hull, not inside the lower's.
			if(v.z <= zb + eps && inUpper < eps && outLower < eps && (outUpper > eps || inLower > eps))
				v.z = qMin(v.z, zb - down * outUpper / (outUpper + inLower));
		}
	}

	// Walls that were raised or lowered onto the slope have collapsed: weld
	// the points that now coincide and drop the faces with no area left.
	QHash<QString, int> byPosition;
	QVector<int> remap(out.v.size());
	QVector<AuPoint> welded;
	for(int i = 0; i < out.v.size(); ++i)
	{
		const AuPoint& p = out.v[i];
		const QString key = QString("%1,%2,%3").arg(qRound64(p.x * 1e4)).arg(qRound64(p.y * 1e4)).arg(qRound64(p.z * 1e4));
		QHash<QString, int>::const_iterator it = byPosition.constFind(key);
		if(it == byPosition.constEnd())
		{
			byPosition.insert(key, welded.size());
			remap[i] = welded.size();
			welded << p;
		}
		else
			remap[i] = it.value();
	}
	IndexedMesh result;
	result.v = welded;
	for(int fi = 0; fi < out.Faces(); ++fi)
	{
		const int a = remap[out.f[fi*3]], b = remap[out.f[fi*3 + 1]], c = remap[out.f[fi*3 + 2]];
		if(a == b || b == c || a == c)
			continue;
		if((welded[b] - welded[a]).Cross(welded[c] - welded[a]).Length() < 1e-9)
			continue;
		result.f << a << b << c;
		result.paint << out.paint[fi];
	}
	// Faces that now lie on each other back to back (a wall squeezed flat
	// between two slopes) cancel out.
	{
		QHash<QString, int> seen;
		QVector<bool> drop(result.Faces(), false);
		for(int fi = 0; fi < result.Faces(); ++fi)
		{
			int k[3] = { result.f[fi*3], result.f[fi*3 + 1], result.f[fi*3 + 2] };
			std::sort(k, k + 3);
			const QString key = QString("%1,%2,%3").arg(k[0]).arg(k[1]).arg(k[2]);
			QHash<QString, int>::const_iterator it = seen.constFind(key);
			if(it != seen.constEnd() && !drop[it.value()])
			{
				drop[fi] = drop[it.value()] = true;
				continue;
			}
			seen.insert(key, fi);
		}
		IndexedMesh kept;
		kept.v = result.v;
		for(int fi = 0; fi < result.Faces(); ++fi)
			if(!drop[fi])
			{
				kept.f << result.f[fi*3] << result.f[fi*3 + 1] << result.f[fi*3 + 2];
				kept.paint << result.paint[fi];
			}
		result = kept;
	}
	AuScTriList tris;
	for(int fi = 0; fi < result.Faces(); ++fi)
	{
		const AuPoint& a = result.v[result.f[fi*3]];
		const AuPoint& b = result.v[result.f[fi*3 + 1]];
		const AuPoint& c = result.v[result.f[fi*3 + 2]];
		AuPoint n = (b - a).Cross(c - a);
		n.Unit();
		tris.append(AuScTri(AuScPoint(a, 0.f, 0.f, n), AuScPoint(b, 0.f, 0.f, n), AuScPoint(c, 0.f, 0.f, n)));
	}
	if(!AuditSolidity(tris).Closed())
		return false;
	mesh = result;
	return true;
}

// Merges the faces of flat areas of one colour, by moving vertices that lie
// inside such an area onto a neighbour. The edges of the areas, and every
// vertex where the surface bends, stay where they are, so the shape and the
// paint edges are kept exactly.
//
// With an angle above zero, areas that are nearly flat are merged as well:
// the faces round a vertex may differ by up to that angle, and the surface
// may move by up to 'maxMove' feet. This is how the hull is brought within
// its face budget without the quadric method, which does not keep a surface
// closed and does not know about paint. Every merge keeps the surface
// closed and leaves the paint edges where they are.
// 'held', when given, marks vertices that stay (the seams between pieces of a
// model that touch, which must match on both sides).
void CollapseFlat(IndexedMesh& mesh, double angleDegrees = 0.0, double maxMove = 0.0, bool creases = false,
		const QVector<bool>* held = 0)
{
	const double cosTol = angleDegrees > 0 ? cos(angleDegrees * 3.14159265358979 / 180.0) : 1.0 - 1e-9;
	const int nv = mesh.v.size();
	const int nf = mesh.Faces();
	QVector<bool> alive(nf, true);
	QVector<QVector<int> > vf(nv);
	for(int fi = 0; fi < nf; ++fi)
		for(int j = 0; j < 3; ++j)
			vf[mesh.f[fi*3 + j]] << fi;

	auto faceNormal = [&mesh](int a, int b, int c) {
		return (mesh.v[b] - mesh.v[a]).Cross(mesh.v[c] - mesh.v[a]);
	};

	for(int pass = 0; pass < 12; ++pass)
	{
		int changed = 0;
		for(int v = 0; v < nv; ++v)
		{
			if(held && v < held->size() && held->at(v))
				continue;
			QVector<int> faces;
			for(int fi : vf[v])
				if(alive[fi])
					faces << fi;
			vf[v] = faces;
			if(faces.size() < 3)
				continue;

			// All the faces round the vertex in one plane and one colour.
			const AuPoint n0 = mesh.Normal(faces.first());
			const int paint = mesh.paint[faces.first()];
			bool flat = n0.Length() > 0.5;
			for(int fi : faces)
			{
				if(mesh.paint[fi] != paint || mesh.Normal(fi).Dot(n0) < cosTol)
				{
					flat = false;
					break;
				}
			}
			// Or on a straight crease between two flat areas (the edge of a
			// floor and a wall): the vertex may slide along the crease to the
			// next vertex on it, which keeps the shape exactly. Without this a
			// long room kept a vertex at every cell along its edges, and its
			// floor, ceiling and walls fanned out to all of them: thousands of
			// faces for a plain corridor, past the game's blueprint size limit
			// on a big ship. Rooms only ('creases'): on the hull the paint
			// brush paints whole faces, and longer ones would paint coarser.
			int creaseA = -1, creaseB = -1;
			if(creases && !flat && angleDegrees <= 0 && n0.Length() > 0.5)
			{
				AuPoint n1;
				int paint1 = -1;
				bool two = true;
				for(int fi : faces)
				{
					const AuPoint n = mesh.Normal(fi);
					if(n.Length() < 0.5)
						two = false;
					else if(n.Dot(n0) >= cosTol)
						two = two && mesh.paint[fi] == paint;
					else if(paint1 < 0)
					{
						n1 = n;
						paint1 = mesh.paint[fi];
					}
					else
						two = two && n.Dot(n1) >= cosTol && mesh.paint[fi] == paint1;
					if(!two)
						break;
				}
				if(two && paint1 >= 0)
				{
					// The crease edges: those whose two faces are in different planes.
					QMap<int, QList<int> > edgeFaces;
					for(int fi : faces)
						for(int j = 0; j < 3; ++j)
						{
							const int u = mesh.f[fi*3 + j];
							if(u != v)
								edgeFaces[u] << fi;
						}
					QList<int> crease;
					for(QMap<int, QList<int> >::const_iterator it = edgeFaces.constBegin(); it != edgeFaces.constEnd(); ++it)
						if(it.value().size() == 2 && mesh.Normal(it.value().at(0)).Dot(mesh.Normal(it.value().at(1))) < cosTol)
							crease << it.key();
					if(crease.size() == 2)
					{
						const AuPoint da = mesh.v[crease.at(0)] - mesh.v[v], db = mesh.v[crease.at(1)] - mesh.v[v];
						const double la = da.Length(), lb = db.Length();
						if(la > 1e-9 && lb > 1e-9 && da.Cross(db).Length() < 1e-6 * la * lb && da.Dot(db) < 0)
						{
							creaseA = crease.at(0);
							creaseB = crease.at(1);
						}
					}
				}
			}
			if(!flat && creaseA < 0)
				continue;

			// Interior: every edge out of the vertex is shared by two faces.
			QMap<int, int> ringCount;		// Ordered, so that the result does not depend on the hash seed.
			for(int fi : faces)
				for(int j = 0; j < 3; ++j)
				{
					const int u = mesh.f[fi*3 + j];
					if(u != v)
						ringCount[u]++;
				}
			bool interior = true;
			for(QMap<int, int>::const_iterator it = ringCount.constBegin(); it != ringCount.constEnd(); ++it)
				if(it.value() != 2)
				{
					interior = false;
					break;
				}
			if(!interior)
				continue;

			for(QMap<int, int>::const_iterator it = ringCount.constBegin(); it != ringCount.constEnd(); ++it)
			{
				const int u = it.key();
				if(!flat && u != creaseA && u != creaseB)
					continue;
				// The faces of u, to check that only the two faces on the
				// edge v-u share both of their neighbours.
				QSet<int> uRing;
				for(int fi : vf[u])
				{
					if(!alive[fi])
						continue;
					for(int j = 0; j < 3; ++j)
						uRing.insert(mesh.f[fi*3 + j]);
				}
				int common = 0;
				for(QMap<int, int>::const_iterator r = ringCount.constBegin(); r != ringCount.constEnd(); ++r)
					if(r.key() != u && uRing.contains(r.key()))
						++common;
				if(common != 2)
					continue;

				// Nothing may turn over or collapse.
				bool ok = true;
				for(int fi : faces)
				{
					int idx[3] = { mesh.f[fi*3], mesh.f[fi*3 + 1], mesh.f[fi*3 + 2] };
					if(idx[0] == u || idx[1] == u || idx[2] == u)
						continue;
					for(int j = 0; j < 3; ++j)
						if(idx[j] == v)
							idx[j] = u;
					// No slivers either: the engine drops a triangle whose
					// corners are (nearly) on one line, which opens the hull.
					const AuPoint n = faceNormal(idx[0], idx[1], idx[2]);
					double longest = 0;
					for(int j = 0; j < 3; ++j)
						longest = qMax(longest, (mesh.v[idx[j]] - mesh.v[idx[(j + 1) % 3]]).Length());
					if(n.Length() < 0.02 * longest * longest || n.Dot(flat ? n0 : mesh.Normal(fi)) <= 0)
					{
						ok = false;
						break;
					}
					if(angleDegrees > 0)
					{
						// The new face must not turn far, and the vertex that
						// goes must be close to it.
						const AuPoint nu = n / n.Length();
						if(nu.Dot(mesh.Normal(fi)) < cosTol ||
								fabs((mesh.v[v] - mesh.v[idx[0]]).Dot(nu)) > maxMove)
						{
							ok = false;
							break;
						}
					}
				}
				if(!ok)
					continue;

				for(int fi : faces)
				{
					int* idx = &mesh.f[fi*3];
					if(idx[0] == u || idx[1] == u || idx[2] == u)
					{
						alive[fi] = false;
						continue;
					}
					for(int j = 0; j < 3; ++j)
						if(idx[j] == v)
							idx[j] = u;
					vf[u] << fi;
				}
				vf[v].clear();
				++changed;
				break;
			}
		}
		if(!changed)
			break;
	}

	// Compact.
	IndexedMesh out;
	QVector<int> remap(nv, -1);
	for(int fi = 0; fi < nf; ++fi)
	{
		if(!alive[fi])
			continue;
		for(int j = 0; j < 3; ++j)
		{
			const int old = mesh.f[fi*3 + j];
			if(remap[old] < 0)
			{
				remap[old] = out.v.size();
				out.v << mesh.v[old];
			}
			out.f << remap[old];
		}
		out.paint << mesh.paint[fi];
	}
	mesh = out;
}

// The thinnest triangle the simplifier may leave: twice its area at least
// this times its longest side squared (about 1 in 20). The engine drops a
// triangle whose corners are on one line, but it keeps much thinner ones
// than this (the Cyclops frigate's hull, saved and read back, stayed closed
// down to 0.0005). What thin triangles do break is the cutting of doors and
// windows (AuScFaceList::JigCut): at 0.01 the same plan came out with a
// slightly different hull from run to run; at 0.05 it is the same each time.
double SliverRatio()
{
	return 0.05;
}

// Brings a closed hull down to 'targetFaces' by collapsing edges, the
// cheapest first by the quadric error of Garland and Heckbert, onto one of
// their own ends (a half-edge collapse: no vertex moves, so the hull keeps
// points of the shaped surface). What the flat merging cannot do, this can:
// a rounded hull has few flat areas, but most of it bends so gently that far
// fewer faces describe it.
//
// It keeps what the hull needs:
//  * closed: an edge is only collapsed when exactly two faces share it and
//    its ends have exactly two neighbours in common (the link condition), and
//    no face may turn over or become a sliver (the engine drops a triangle
//    whose corners are nearly on one line, which opens the hull);
//  * the paint: a vertex on the edge between two colours may only slide
//    along that edge, and the edges between colours carry extra planes in
//    their quadrics, so they stay straight where they were;
//  * the rooms: every vertex taken away is kept as a witness on the face over
//    it. No witness may end up further outside the new surface (the surface
//    moved in) than 'inward' allows for it, nor further inside (the surface
//    moved out) or further from it than the move limit.
// The move limits are tried in turn: when no edge can go within one, the
// next (larger) one is taken, and every edge is tried again. The witnesses
// keep the original surface, so a later limit is still measured from it.
// Returns the faces left; 'usedMove' is the limit it ended on.
// 'planeN' and 'planeD', when given, are the plane each face's quadric is
// made of instead of its own (the panel's, for flat panels).
// With 'regions' above 0 the paint index holds paint * regions + panel: the
// borders between panels of one paint may straighten (the panels' planes
// lead them to where the planes meet), only paint edges are held in place.
// 'livery', when given, holds paints whose edges may not move at all: a
// vertex on one slides along it only where the edge is straight there.
// 'held', when given, marks vertices that are never taken away (the seams
// between pieces of a model that touch: taken away on one side only, the
// pieces would part there).
int DecimateHull(IndexedMesh& mesh, int targetFaces, const QVector<double>& inward, const QVector<double>& moves,
		double* usedMove = 0, const QVector<AuPoint>* planeN = 0, const QVector<double>* planeD = 0, int regions = 0,
		const QSet<int>* livery = 0, const QVector<bool>* held = 0)
{
	int stage = 0;
	double maxMove = moves.isEmpty() ? 0.0 : moves.first();
	if(usedMove)
		*usedMove = maxMove;
	const int nv = mesh.v.size();
	const int nf = mesh.Faces();
	if(nf <= targetFaces)
		return nf;

	// A symmetric 4x4 quadric in ten numbers.
	struct Quadric
	{
		double q[10] = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
		void AddPlane(const AuPoint& n, double d, double w)
		{
			const double a = n.x, b = n.y, c = n.z;
			q[0] += w*a*a; q[1] += w*a*b; q[2] += w*a*c; q[3] += w*a*d;
			q[4] += w*b*b; q[5] += w*b*c; q[6] += w*b*d;
			q[7] += w*c*c; q[8] += w*c*d; q[9] += w*d*d;
		}
		void Add(const Quadric& o) { for(int i = 0; i < 10; ++i) q[i] += o.q[i]; }
		double At(const AuPoint& p) const
		{
			const double x = p.x, y = p.y, z = p.z;
			return q[0]*x*x + 2*q[1]*x*y + 2*q[2]*x*z + 2*q[3]*x
					+ q[4]*y*y + 2*q[5]*y*z + 2*q[6]*y
					+ q[7]*z*z + 2*q[8]*z + q[9];
		}
	};

	QVector<bool> alive(nf, true);
	QVector<bool> gone(nv, false);
	QVector<int> stamp(nv, 0);
	QVector<QVector<int> > vf(nv);
	for(int fi = 0; fi < nf; ++fi)
		for(int j = 0; j < 3; ++j)
			vf[mesh.f[fi*3 + j]] << fi;
	auto facesOf = [&](int v) -> const QVector<int>& {
		QVector<int>& list = vf[v];
		QVector<int> live;
		live.reserve(list.size());
		for(int fi : list)
			if(alive[fi])
				live << fi;
		list = live;
		return list;
	};
	auto has = [&mesh](int fi, int v) {
		return mesh.f[fi*3] == v || mesh.f[fi*3 + 1] == v || mesh.f[fi*3 + 2] == v;
	};
	auto rawNormal = [&mesh](int a, int b, int c) {
		return (mesh.v[b] - mesh.v[a]).Cross(mesh.v[c] - mesh.v[a]);
	};

	// The quadrics: each face's plane, weighted by its area, and for each edge
	// between two colours a plane standing up through it, weighted heavily.
	QVector<Quadric> quadric(nv);
	for(int fi = 0; fi < nf; ++fi)
	{
		const int* idx = &mesh.f[fi*3];
		AuPoint n = rawNormal(idx[0], idx[1], idx[2]);
		const double area2 = n.Length();
		if(area2 < 1e-12)
			continue;
		n = n / area2;
		double d = -n.Dot(mesh.v[idx[0]]);
		if(planeN && planeD)
		{
			n = (*planeN)[fi];
			d = (*planeD)[fi];
		}
		for(int j = 0; j < 3; ++j)
			quadric[idx[j]].AddPlane(n, d, area2 / 2);
	}
	{
		QHash<qint64, int> firstFace;
		for(int fi = 0; fi < nf; ++fi)
			for(int j = 0; j < 3; ++j)
			{
				const int a = mesh.f[fi*3 + j], b = mesh.f[fi*3 + (j + 1) % 3];
				const qint64 key = qint64(qMin(a, b)) * nv + qMax(a, b);
				QHash<qint64, int>::const_iterator it = firstFace.constFind(key);
				if(it == firstFace.constEnd())
				{
					firstFace.insert(key, fi);
					continue;
				}
				if(mesh.paint[it.value()] == mesh.paint[fi] ||
						(regions > 0 && mesh.paint[it.value()] / regions == mesh.paint[fi] / regions))
					continue;
				AuPoint e = mesh.v[b] - mesh.v[a];
				const double len = e.Length();
				if(len < 1e-9)
					continue;
				AuPoint n = e.Cross(mesh.Normal(fi));
				if(n.Length() < 1e-9)
					continue;
				n = n / n.Length();
				const double d = -n.Dot(mesh.v[a]);
				quadric[a].AddPlane(n, d, 10 * len * len);
				quadric[b].AddPlane(n, d, 10 * len * len);
			}
	}

	// The witnesses: the vertices taken away, on the face over them.
	struct Witness { AuPoint p; double in; };
	QVector<Witness> witnesses;
	QVector<QVector<int> > onFace(nf);

	// Closest point on triangle abc to p (Ericson, Real-Time Collision Detection 5.1.5).
	auto closest = [](const AuPoint& p, const AuPoint& a, const AuPoint& b, const AuPoint& c) {
		const AuPoint ab = b - a, ac = c - a, ap = p - a;
		const double d1 = ab.Dot(ap), d2 = ac.Dot(ap);
		if(d1 <= 0 && d2 <= 0) return a;
		const AuPoint bp = p - b;
		const double d3 = ab.Dot(bp), d4 = ac.Dot(bp);
		if(d3 >= 0 && d4 <= d3) return b;
		const double vc = d1*d4 - d3*d2;
		if(vc <= 0 && d1 >= 0 && d3 <= 0) return a + ab * (d1 / (d1 - d3));
		const AuPoint cp = p - c;
		const double d5 = ab.Dot(cp), d6 = ac.Dot(cp);
		if(d6 >= 0 && d5 <= d6) return c;
		const double vb = d5*d2 - d1*d6;
		if(vb <= 0 && d2 >= 0 && d6 <= 0) return a + ac * (d2 / (d2 - d6));
		const double va = d3*d6 - d5*d4;
		if(va <= 0 && (d4 - d3) >= 0 && (d5 - d6) >= 0)
			return b + (c - b) * ((d4 - d3) / ((d4 - d3) + (d5 - d6)));
		const double denom = 1.0 / (va + vb + vc);
		return a + ab * (vb * denom) + ac * (vc * denom);
	};

	struct Candidate
	{
		double	cost;
		int		v, u, sv, su;
		bool operator<(const Candidate& o) const { return cost > o.cost; }		// Cheapest on top.
	};
	std::priority_queue<Candidate> queue;
	auto push = [&](int v, int u) {
		if(gone[v] || gone[u] || v == u)
			return;
		if(held && v < held->size() && held->at(v))
			return;
		Quadric q = quadric[v];
		q.Add(quadric[u]);
		queue.push(Candidate{ qMax(0.0, q.At(mesh.v[u])), v, u, stamp[v], stamp[u] });
	};
	// In order, so that the same hull always simplifies the same way (a
	// QSet's order changes with Qt's hash seed from run to run).
	auto neighbours = [&](int v) {
		QVector<int> ring;
		for(int fi : facesOf(v))
			for(int j = 0; j < 3; ++j)
				if(mesh.f[fi*3 + j] != v)
					ring << mesh.f[fi*3 + j];
		std::sort(ring.begin(), ring.end());
		ring.erase(std::unique(ring.begin(), ring.end()), ring.end());
		return ring;
	};
	for(int v = 0; v < nv; ++v)
		for(int u : neighbours(v))
			push(v, u);

	int faces = nf;
	int dbg[8] = { 0, 0, 0, 0, 0, 0, 0, 0 };
	struct Placement { int witness; int face; };
	for(;;)
	{
	if(queue.empty() && faces > targetFaces && stage + 1 < moves.size())
	{
		// Stuck at this limit: the next one, and every edge again.
		maxMove = moves[++stage];
		if(usedMove)
			*usedMove = maxMove;
		for(int v = 0; v < nv; ++v)
			if(!gone[v])
				for(int u : neighbours(v))
					push(v, u);
	}
	if(faces <= targetFaces || queue.empty())
		break;
	{
		const Candidate c = queue.top();
		queue.pop();
		const int v = c.v, u = c.u;
		if(gone[v] || gone[u] || c.sv != stamp[v] || c.su != stamp[u])
			continue;
		const QVector<int> star = facesOf(v);
		if(star.size() < 3)
			continue;

		// The two faces on the edge, and the link condition.
		QVector<int> onEdge;
		for(int fi : star)
			if(has(fi, u))
				onEdge << fi;
		if(onEdge.size() != 2)
			{ ++dbg[0]; continue; }
		const QVector<int> ringV = neighbours(v), ringU = neighbours(u);
		int common = 0;
		for(int w : ringV)
			if(w != u && std::binary_search(ringU.begin(), ringU.end(), w))
				++common;
		if(common != 2)
			{ ++dbg[1]; continue; }

		// The paint: within one colour anything goes; on the edge between
		// colours only along that edge, and only where it is not a corner of
		// three colours or a bend in the colour edge.
		bool oneColour = true;
		for(int fi : star)
			if(mesh.paint[fi] != mesh.paint[star.first()])
				oneColour = false;
		if(!oneColour)
		{
			if(mesh.paint[onEdge[0]] == mesh.paint[onEdge[1]])
				{ ++dbg[2]; continue; }
			QSet<int> colours;
			for(int fi : star)
				colours.insert(mesh.paint[fi]);
			if(colours.size() != 2)
				{ ++dbg[3]; continue; }
			int colourEdges = 0, other = -1;
			for(int w : ringV)
			{
				int a = -1, b = -1;
				for(int fi : star)
					if(has(fi, w))
						(a < 0 ? a : b) = fi;
				if(a >= 0 && b >= 0 && mesh.paint[a] != mesh.paint[b])
				{
					++colourEdges;
					if(w != u)
						other = w;
				}
			}
			if(colourEdges != 2)
				{ ++dbg[4]; continue; }
			bool held = false;
			if(livery)
				for(int colour : colours)
					held = held || livery->contains(regions > 0 ? colour / regions : colour);
			if(held)
			{
				// A livery edge: only where v lies on the line from u on.
				if(other < 0)
					{ ++dbg[4]; continue; }
				const AuPoint a = mesh.v[u], b = mesh.v[other], p = mesh.v[v];
				const AuPoint ab = b - a;
				const double len2 = ab.Dot(ab);
				const double t = len2 > 0 ? (p - a).Dot(ab) / len2 : -1;
				if(t <= 0 || t >= 1 || (a + ab * t - p).Length() > .02)
					{ ++dbg[4]; continue; }
			}
		}

		// The faces after: nothing turns over, nothing becomes a sliver.
		bool ok = true;
		QVector<int> after;
		for(int fi : star)
		{
			if(onEdge.contains(fi))
				continue;
			int idx[3] = { mesh.f[fi*3], mesh.f[fi*3 + 1], mesh.f[fi*3 + 2] };
			for(int j = 0; j < 3; ++j)
				if(idx[j] == v)
					idx[j] = u;
			const AuPoint n = rawNormal(idx[0], idx[1], idx[2]);
			double longest = 0;
			for(int j = 0; j < 3; ++j)
				longest = qMax(longest, (mesh.v[idx[j]] - mesh.v[idx[(j + 1) % 3]]).Length());
			if(n.Length() < SliverRatio() * longest * longest || (n / n.Length()).Dot(mesh.Normal(fi)) < 0.5 ||
					// A panel's faces face its way, or no further from it than before.
					(planeN && (n / n.Length()).Dot((*planeN)[fi]) < qMin(0.7, mesh.Normal(fi).Dot((*planeN)[fi]) - 0.05)))
			{
				ok = false;
				break;
			}
			after << fi;
		}
		if(!ok || after.isEmpty())
			{ ++dbg[5]; continue; }

		// The witnesses of the faces round v, and v itself, against the
		// faces after.
		auto newCorners = [&](int fi, AuPoint p[3]) {
			for(int j = 0; j < 3; ++j)
			{
				const int idx = mesh.f[fi*3 + j];
				p[j] = mesh.v[idx == v ? u : idx];
			}
		};
		QVector<int> toPlace;
		for(int fi : star)
			toPlace += onFace[fi];
		const int own = witnesses.size();
		witnesses << Witness{ mesh.v[v], inward[v] };
		toPlace << own;
		QVector<Placement> placed;
		for(int w : toPlace)
		{
			const Witness& wit = witnesses[w];
			double best = 1e300, signedBest = 0;
			int bestFace = -1;
			for(int fi : after)
			{
				AuPoint p[3];
				newCorners(fi, p);
				const AuPoint q = closest(wit.p, p[0], p[1], p[2]);
				const double dist = (wit.p - q).Length();
				if(dist < best)
				{
					best = dist;
					bestFace = fi;
					AuPoint n = (p[1] - p[0]).Cross(p[2] - p[0]);
					n = n / n.Length();
					signedBest = (wit.p - p[0]).Dot(n);
				}
			}
			// Outside the new surface: it moved in there; inside: it moved out.
			if(best > maxMove + 1e-9 || (signedBest > 0 && signedBest > qMin(wit.in, maxMove) + 1e-9))
			{
				ok = false;
				break;
			}
			placed << Placement{ w, bestFace };
		}
		if(!ok)
		{
			++dbg[6];
			witnesses.removeLast();
			continue;
		}

		// Collapse.
		for(int fi : onEdge)
		{
			alive[fi] = false;
			onFace[fi].clear();
			--faces;
		}
		for(int fi : after)
		{
			onFace[fi].clear();
			for(int j = 0; j < 3; ++j)
				if(mesh.f[fi*3 + j] == v)
					mesh.f[fi*3 + j] = u;
			vf[u] << fi;
		}
		for(const Placement& p : placed)
			onFace[p.face] << p.witness;
		vf[v].clear();
		gone[v] = true;
		quadric[u].Add(quadric[v]);
		++stamp[u];
		const QVector<int> ring = neighbours(u);
		for(int w : ring)
			++stamp[w];
		// Every edge of the vertices whose stamps changed goes back on the
		// queue, with its new cost (the stamps dropped the old entries).
		for(int w : ring)
		{
			push(u, w);
			for(int x : neighbours(w))
			{
				push(w, x);
				push(x, w);
			}
		}
	}
	}

	// Compact.
	IndexedMesh out;
	QVector<int> remap(nv, -1);
	for(int fi = 0; fi < nf; ++fi)
	{
		if(!alive[fi])
			continue;
		for(int j = 0; j < 3; ++j)
		{
			const int old = mesh.f[fi*3 + j];
			if(remap[old] < 0)
			{
				remap[old] = out.v.size();
				out.v << mesh.v[old];
			}
			out.f << remap[old];
		}
		out.paint << mesh.paint[fi];
	}
	mesh = out;
	if(!qgetenv("SHIPGEN_DEBUG").isEmpty())
		fprintf(stderr, "decimate: faces %d; rejected edge %d link %d paint-across %d colours %d colour-edges %d flip/sliver %d witness %d\n",
				mesh.Faces(), dbg[0], dbg[1], dbg[2], dbg[3], dbg[4], dbg[5], dbg[6]);
	return mesh.Faces();
}

// Groups the faces of a hull into about 'panels' panels that each face one
// way: variational shape approximation (Cohen-Steiner, Alliez and Desbrun,
// 2004) with its L2,1 measure, the area of a face times how far its normal
// is from the panel's. A panel grows from its seed face over neighbouring
// faces of the same paint, the best fitting first; then each panel's
// direction and middle are fitted to its faces and its seed moved to its
// best fitting face, and again. Panels are added where the fit is worst
// until there are enough. Every piece of one paint gets at least one.
// Returns the number of panels; 'region' is each face's panel, 'pn' and 'pd'
// each panel's plane (n.p + d = 0).
int PanelPartition(const IndexedMesh& mesh, int panels, QVector<int>& region, QVector<AuPoint>& pn, QVector<double>& pd)
{
	const int nf = mesh.Faces();
	QVector<double> area(nf);
	QVector<AuPoint> normal(nf), middle(nf);
	for(int fi = 0; fi < nf; ++fi)
	{
		const AuPoint& a = mesh.v[mesh.f[fi*3]];
		const AuPoint& b = mesh.v[mesh.f[fi*3 + 1]];
		const AuPoint& c = mesh.v[mesh.f[fi*3 + 2]];
		const AuPoint n = (b - a).Cross(c - a);
		area[fi] = n.Length() / 2;
		normal[fi] = mesh.Normal(fi);
		middle[fi] = (a + b + c) / 3.0;
	}
	// Neighbours across edges, within one paint.
	QVector<QVector<int> > next(nf);
	{
		QHash<qint64, int> firstFace;
		const qint64 nv = mesh.v.size();
		for(int fi = 0; fi < nf; ++fi)
			for(int j = 0; j < 3; ++j)
			{
				const int a = mesh.f[fi*3 + j], b = mesh.f[fi*3 + (j + 1) % 3];
				const qint64 key = qint64(qMin(a, b)) * nv + qMax(a, b);
				QHash<qint64, int>::iterator it = firstFace.find(key);
				if(it == firstFace.end())
					firstFace.insert(key, fi);
				else if(mesh.paint[it.value()] == mesh.paint[fi])
				{
					next[fi] << it.value();
					next[it.value()] << fi;
				}
			}
	}
	auto error = [&](int fi, const AuPoint& n) {
		const AuPoint d = normal[fi] - n;
		return area[fi] * d.Dot(d);
	};

	// A seed in every piece of one paint: its biggest face.
	QVector<int> seeds;
	{
		QVector<bool> seen(nf, false);
		for(int start = 0; start < nf; ++start)
		{
			if(seen[start])
				continue;
			int biggest = start;
			QVector<int> stack;
			stack << start;
			seen[start] = true;
			while(!stack.isEmpty())
			{
				const int fi = stack.takeLast();
				if(area[fi] > area[biggest])
					biggest = fi;
				for(int n : next[fi])
					if(!seen[n])
					{
						seen[n] = true;
						stack << n;
					}
			}
			seeds << biggest;
		}
	}
	QVector<AuPoint> dir;
	for(int s : seeds)
		dir << normal[s];

	struct Entry
	{
		double	e;
		int		face, proxy;
		bool operator<(const Entry& o) const { return e > o.e; }
	};
	auto grow = [&]() {
		region.fill(-1, nf);
		std::priority_queue<Entry> queue;
		for(int p = 0; p < seeds.size(); ++p)
		{
			region[seeds[p]] = p;
			for(int n : next[seeds[p]])
				queue.push(Entry{ error(n, dir[p]), n, p });
		}
		while(!queue.empty())
		{
			const Entry e = queue.top();
			queue.pop();
			if(region[e.face] >= 0)
				continue;
			region[e.face] = e.proxy;
			for(int n : next[e.face])
				if(region[n] < 0)
					queue.push(Entry{ error(n, dir[e.proxy]), n, e.proxy });
		}
	};
	auto fit = [&]() {
		QVector<AuPoint> sum(seeds.size(), AuPoint(0, 0, 0));
		for(int fi = 0; fi < nf; ++fi)
			if(region[fi] >= 0)
				sum[region[fi]] = sum[region[fi]] + normal[fi] * area[fi];
		for(int p = 0; p < seeds.size(); ++p)
			if(sum[p].Length() > 1e-12)
				dir[p] = sum[p] / sum[p].Length();
		// Each seed moves to the face of its panel that fits it best.
		QVector<double> best(seeds.size(), 1e300);
		for(int fi = 0; fi < nf; ++fi)
		{
			const int p = region[fi];
			if(p < 0)
				continue;
			const double e = error(fi, dir[p]) / qMax(area[fi], 1e-12);
			if(e < best[p])
			{
				best[p] = e;
				seeds[p] = fi;
			}
		}
	};
	auto lloyd = [&](int rounds) {
		for(int i = 0; i < rounds; ++i)
		{
			grow();
			fit();
		}
		grow();
	};

	lloyd(3);
	while(seeds.size() < panels)
	{
		// New panels where the fit is worst: in each of the worst panels, at
		// its worst face; up to a quarter more at a time.
		QVector<double> total(seeds.size(), 0.0);
		QVector<int> worst(seeds.size(), -1);
		for(int fi = 0; fi < nf; ++fi)
		{
			const int p = region[fi];
			if(p < 0)
				continue;
			const double e = error(fi, dir[p]);
			total[p] += e;
			if(worst[p] < 0 || e > error(worst[p], dir[p]))
				worst[p] = fi;
		}
		QVector<int> order(seeds.size());
		for(int p = 0; p < order.size(); ++p)
			order[p] = p;
		std::sort(order.begin(), order.end(), [&total](int a, int b) { return total[a] > total[b]; });
		const int add = qMin(panels - seeds.size(), qMax(1, seeds.size() / 4));
		int added = 0;
		for(int p : order)
		{
			if(added >= add || total[p] <= 1e-12 || worst[p] < 0 || worst[p] == seeds[p])
				break;
			seeds << worst[p];
			dir << normal[worst[p]];
			++added;
		}
		if(!added)
			break;		// Every panel is already flat.
		lloyd(2);
	}
	lloyd(6);

	// Each panel's plane through the area-weighted middle of its faces.
	pn = dir;
	pd.fill(0.0, seeds.size());
	QVector<AuPoint> centre(seeds.size(), AuPoint(0, 0, 0));
	QVector<double> weight(seeds.size(), 0.0);
	for(int fi = 0; fi < nf; ++fi)
	{
		if(region[fi] < 0)
			region[fi] = 0;		// Cannot happen: every piece has a seed.
		centre[region[fi]] = centre[region[fi]] + middle[fi] * area[fi];
		weight[region[fi]] += area[fi];
	}
	for(int p = 0; p < seeds.size(); ++p)
		pd[p] = weight[p] > 0 ? -pn[p].Dot(centre[p] / weight[p]) : 0.0;
	return seeds.size();
}

// Presses the panels of a hull flat: each vertex goes onto the plane of its
// panel, or where the planes of the panels round it meet (least squares,
// with a little pull back to where it was, so that two nearly parallel
// planes do not send it far). It moves at most 'maxMove', and in at most what
// 'inward' allows for it (the rooms); a move that would turn a face over or
// make a sliver is taken back. 'paint' holds paint * regions + panel.
void FlattenPanels(IndexedMesh& mesh, int regions, const QVector<AuPoint>& pn, const QVector<double>& pd,
		const QVector<double>& inward, double maxMove)
{
	const int nv = mesh.v.size(), nf = mesh.Faces();
	QVector<QSet<int> > around(nv);
	QVector<AuPoint> vnormal(nv, AuPoint(0, 0, 0));
	for(int fi = 0; fi < nf; ++fi)
	{
		const int* idx = &mesh.f[fi*3];
		const AuPoint n = (mesh.v[idx[1]] - mesh.v[idx[0]]).Cross(mesh.v[idx[2]] - mesh.v[idx[0]]);
		for(int j = 0; j < 3; ++j)
		{
			around[idx[j]].insert(mesh.paint[fi] % regions);
			vnormal[idx[j]] = vnormal[idx[j]] + n;
		}
	}
	const QVector<AuPoint> original = mesh.v;
	QVector<AuPoint> oldNormal(nf);
	for(int fi = 0; fi < nf; ++fi)
		oldNormal[fi] = mesh.Normal(fi);
	for(int i = 0; i < nv; ++i)
	{
		if(around[i].isEmpty())
			continue;
		// (sum n n^T + eps I) x = sum n (-d) + eps p; eps pulls a corner of
		// nearly parallel panels back towards where it was, instead of far
		// along the line where they (almost) meet.
		const double eps = 0.1;
		double m[3][3] = { { eps, 0, 0 }, { 0, eps, 0 }, { 0, 0, eps } };
		const AuPoint& p = original[i];
		double r[3] = { eps * p.x, eps * p.y, eps * p.z };
		QList<int> panelsHere = around[i].values();
		std::sort(panelsHere.begin(), panelsHere.end());		// The same sum every run.
		for(int g : panelsHere)
		{
			const double n[3] = { pn[g].x, pn[g].y, pn[g].z };
			for(int a = 0; a < 3; ++a)
			{
				for(int b = 0; b < 3; ++b)
					m[a][b] += n[a] * n[b];
				r[a] += n[a] * -pd[g];
			}
		}
		const double det = m[0][0]*(m[1][1]*m[2][2] - m[1][2]*m[2][1]) - m[0][1]*(m[1][0]*m[2][2] - m[1][2]*m[2][0])
				+ m[0][2]*(m[1][0]*m[2][1] - m[1][1]*m[2][0]);
		if(fabs(det) < 1e-12)
			continue;
		auto solve = [&](int col) {
			double t[3][3];
			for(int a = 0; a < 3; ++a)
				for(int b = 0; b < 3; ++b)
					t[a][b] = b == col ? r[a] : m[a][b];
			return (t[0][0]*(t[1][1]*t[2][2] - t[1][2]*t[2][1]) - t[0][1]*(t[1][0]*t[2][2] - t[1][2]*t[2][0])
					+ t[0][2]*(t[1][0]*t[2][1] - t[1][1]*t[2][0])) / det;
		};
		AuPoint move = AuPoint(solve(0), solve(1), solve(2)) - p;
		const double length = move.Length();
		if(length > maxMove)
			move = move * (maxMove / length);
		// Inwards no further than the rooms allow.
		AuPoint n = vnormal[i];
		if(n.Length() > 1e-12)
		{
			n = n / n.Length();
			const double in = -move.Dot(n);
			if(in > inward[i])
				move = move + n * (in - inward[i]);
		}
		mesh.v[i] = p + move;
	}
	// Take back what turns a face over or makes a sliver, until nothing does.
	for(int pass = 0; pass < 8; ++pass)
	{
		int undone = 0;
		for(int fi = 0; fi < nf; ++fi)
		{
			const int* idx = &mesh.f[fi*3];
			const AuPoint n = (mesh.v[idx[1]] - mesh.v[idx[0]]).Cross(mesh.v[idx[2]] - mesh.v[idx[0]]);
			double longest = 0;
			for(int j = 0; j < 3; ++j)
				longest = qMax(longest, (mesh.v[idx[j]] - mesh.v[idx[(j + 1) % 3]]).Length());
			if(n.Length() >= SliverRatio() * longest * longest && (n / n.Length()).Dot(oldNormal[fi]) > 0.3 &&
					(n / n.Length()).Dot(pn[mesh.paint[fi] % regions]) >=
						qMin(0.7, oldNormal[fi].Dot(pn[mesh.paint[fi] % regions]) - 0.05))
				continue;
			for(int j = 0; j < 3; ++j)
				if(!(mesh.v[idx[j]] == original[idx[j]]))
				{
					mesh.v[idx[j]] = original[idx[j]];
					++undone;
				}
		}
		if(!undone)
			break;
	}
	if(!qgetenv("SHIPGEN_DEBUG").isEmpty())
	{
		int moved = 0;
		for(int i = 0; i < nv; ++i)
			if(!(mesh.v[i] == original[i]))
				++moved;
		fprintf(stderr, "flatten: %d of %d vertices moved\n", moved, nv);
	}
}

// Splits every triangle into four at the middles of its edges. The surface
// stays closed, and the rounding then has vertices close enough together to
// follow a curve smaller than a cell.
void Subdivide(IndexedMesh& mesh)
{
	QHash<qint64, int> middles;
	auto middle = [&mesh, &middles](int a, int b) {
		const qint64 key = qint64(qMin(a, b)) * 0x100000000LL + qMax(a, b);
		QHash<qint64, int>::const_iterator it = middles.constFind(key);
		if(it != middles.constEnd())
			return it.value();
		const int i = mesh.v.size();
		mesh.v << (mesh.v[a] + mesh.v[b]) / 2.0;
		middles.insert(key, i);
		return i;
	};
	QVector<int> faces;
	QVector<int> paint;
	for(int fi = 0; fi < mesh.Faces(); ++fi)
	{
		const int a = mesh.f[fi*3], b = mesh.f[fi*3 + 1], c = mesh.f[fi*3 + 2];
		const int ab = middle(a, b), bc = middle(b, c), ca = middle(c, a);
		faces << a << ab << ca << ab << b << bc << ca << bc << c << ab << bc << ca;
		for(int j = 0; j < 4; ++j)
			paint << mesh.paint[fi];
	}
	mesh.f = faces;
	mesh.paint = paint;
}

// Pushes the surface out by the skin with mitred corners (the angular hull
// style): every face moves out by exactly the skin, and every vertex goes
// to where the planes of its faces meet again (least squares over its
// distinct face planes, pulled gently towards the plain push for the
// directions they leave free). A flat area stays flat and an edge stays a
// sharp edge. A vertex moves no more than three skins.
void OffsetMitred(IndexedMesh& mesh, double skin)
{
	const int nv = mesh.v.size();
	QVector<QVector<AuPoint> > normals(nv);
	for(int fi = 0; fi < mesh.Faces(); ++fi)
	{
		const AuPoint n = mesh.Normal(fi);
		if(n.Length() < 0.5)
			continue;
		for(int j = 0; j < 3; ++j)
		{
			QVector<AuPoint>& list = normals[mesh.f[fi*3 + j]];
			bool seen = false;
			for(const AuPoint& m : list)
				if(m.Dot(n) > 0.9999)
				{
					seen = true;
					break;
				}
			if(!seen)
				list << n;
		}
	}
	auto det3 = [](const double m[3][3]) {
		return m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1]) - m[0][1] * (m[1][0] * m[2][2] - m[1][2] * m[2][0])
			+ m[0][2] * (m[1][0] * m[2][1] - m[1][1] * m[2][0]);
	};
	QVector<AuPoint> out(nv);
	for(int i = 0; i < nv; ++i)
	{
		const AuPoint v = mesh.v[i];
		AuPoint avg(0, 0, 0);
		for(const AuPoint& m : normals[i])
			avg = avg + m;
		if(avg.Length() < 1e-9)
		{
			out[i] = v;
			continue;
		}
		avg = avg / avg.Length();
		double minDot = 1.0;
		for(const AuPoint& m : normals[i])
			minDot = qMin(minDot, avg.Dot(m));
		const AuPoint guess = v + avg * (skin / qMax(0.4, minDot));
		// Normal equations of: sum (n.x - (n.v + skin))^2 + w |x - guess|^2.
		const double w = 1e-4;
		double A[3][3] = { { w, 0, 0 }, { 0, w, 0 }, { 0, 0, w } };
		double b[3] = { w * guess.x, w * guess.y, w * guess.z };
		for(const AuPoint& m : normals[i])
		{
			const double nn[3] = { m.x, m.y, m.z };
			const double d = m.Dot(v) + skin;
			for(int r = 0; r < 3; ++r)
			{
				for(int c = 0; c < 3; ++c)
					A[r][c] += nn[r] * nn[c];
				b[r] += nn[r] * d;
			}
		}
		const double det = det3(A);
		AuPoint x = guess;
		if(fabs(det) > 1e-12)
		{
			double r[3];
			for(int c = 0; c < 3; ++c)
			{
				double M[3][3];
				for(int rr = 0; rr < 3; ++rr)
					for(int cc = 0; cc < 3; ++cc)
						M[rr][cc] = cc == c ? b[rr] : A[rr][cc];
				r[c] = det3(M) / det;
			}
			x = AuPoint(r[0], r[1], r[2]);
		}
		const AuPoint move = x - v;
		if(move.Length() > 3 * skin)
			x = v + move * (3 * skin / move.Length());
		out[i] = x;
	}
	mesh.v = out;
}

// Rounds the hull: the surface is pushed out by the skin and then smoothed
// (Taubin's lambda/mu, which does not shrink the way plain averaging does).
// A vertex may not move further in than 'allowance' says, measured along its
// normal from where the skin put it.
void InflateAndSmooth(IndexedMesh& mesh, double skin, int iterations, const QVector<double>& allowance)
{
	const int nv = mesh.v.size();
	QVector<QVector<AuPoint> > normals(nv);
	for(int fi = 0; fi < mesh.Faces(); ++fi)
	{
		const AuPoint n = mesh.Normal(fi);
		if(n.Length() < 0.5)
			continue;
		for(int j = 0; j < 3; ++j)
		{
			QVector<AuPoint>& list = normals[mesh.f[fi*3 + j]];
			bool seen = false;
			for(const AuPoint& m : list)
				if(m.Dot(n) > 0.999)
				{
					seen = true;
					break;
				}
			if(!seen)
				list << n;
		}
	}

	QVector<AuPoint> normal(nv);
	QVector<AuPoint> inflated(nv);
	for(int i = 0; i < nv; ++i)
	{
		AuPoint n(0, 0, 0);
		for(const AuPoint& m : normals[i])
			n = n + m;
		if(n.Length() > 1e-9)
			n = n / n.Length();
		// Far enough along the averaged normal that every face the vertex
		// is on moves out by the skin, which a corner needs.
		double minDot = 1.0;
		for(const AuPoint& m : normals[i])
			minDot = qMin(minDot, n.Dot(m));
		normal[i] = n;
		inflated[i] = mesh.v[i] + n * (skin / qMax(0.4, minDot));
	}
	mesh.v = inflated;

	if(iterations <= 0)
		return;

	QVector<QVector<int> > neighbours(nv);
	{
		QVector<QSet<int> > sets(nv);
		for(int fi = 0; fi < mesh.Faces(); ++fi)
			for(int j = 0; j < 3; ++j)
			{
				const int a = mesh.f[fi*3 + j], b = mesh.f[fi*3 + (j + 1) % 3];
				sets[a].insert(b);
				sets[b].insert(a);
			}
		// Sorted, so that the sums come out the same every time.
		for(int i = 0; i < nv; ++i)
		{
			neighbours[i] = sets[i].values().toVector();
			std::sort(neighbours[i].begin(), neighbours[i].end());
		}
	}

	for(int it = 0; it < iterations * 2; ++it)
	{
		const double factor = (it % 2 == 0) ? 0.5 : -0.53;
		QVector<AuPoint> next = mesh.v;
		for(int i = 0; i < nv; ++i)
		{
			if(neighbours[i].isEmpty())
				continue;
			// The neighbours weighted by how close they are, and the move
			// taken along the normal only. The cells' fans give the vertices
			// different numbers of neighbours, and a plain average then
			// drags them sideways unevenly, which leaves a saw-tooth along
			// every rounded edge. Along the normal, a flat area stays flat.
			AuPoint avg(0, 0, 0);
			double weights = 0;
			for(int j : neighbours[i])
			{
				const double w = 1.0 / qMax(0.01, (mesh.v[j] - mesh.v[i]).Length());
				avg = avg + mesh.v[j] * w;
				weights += w;
			}
			avg = avg / weights;
			const AuPoint p = mesh.v[i] + normal[i] * ((avg - mesh.v[i]).Dot(normal[i]) * factor);
			AuPoint q = p;

			// Hold it between the allowance inwards and the skin outwards.
			const double s = (q - inflated[i]).Dot(normal[i]);
			if(s < -allowance[i])
				q = q + normal[i] * (-allowance[i] - s);
			else if(s > skin)
				q = q - normal[i] * (s - skin);
			next[i] = q;
		}
		mesh.v = next;
	}
}

AuScTriList ToTris(const IndexedMesh& mesh)
{
	AuScTriList tris;
	for(int fi = 0; fi < mesh.Faces(); ++fi)
	{
		const AuPoint n = mesh.Normal(fi);
		tris.append(AuScTri(AuScPoint(mesh.v[mesh.f[fi*3]], 0.f, 0.f, n),
				AuScPoint(mesh.v[mesh.f[fi*3 + 1]], 0.f, 0.f, n),
				AuScPoint(mesh.v[mesh.f[fi*3 + 2]], 0.f, 0.f, n)));
	}
	return tris;
}

// The z range of the room space of a deck.
void RoomHeights(const TriPlan& plan, int deck, double& z0, double& z1)
{
	z0 = plan.DeckFloor(deck) + plan.floorFeet / 2;
	z1 = z0 + plan.ClearFeet(deck);
}

static void ApplyPaintEntry(AuScFace& face, const PlanPaint& p);

void ApplyPaint(AuScFace& face, const TriPlan& plan, int paint)
{
	if(paint < 0 || paint >= plan.palette.size())
		paint = 0;
	ApplyPaintEntry(face, plan.palette.at(paint));
}

// A palette entry's paint and finish on a face (also for entries made up, the
// glass and crystal of the building pieces).
static void ApplyPaintEntry(AuScFace& face, const PlanPaint& p)
{
	// A textured colour: the texture's slot, with as much of the colour over
	// it as 'tint' says (the paint's alpha is how much of it the game mixes in).
	const int tintAlpha = p.slot >= 0 ? qRound(qBound(0.f, p.tint, 1.f) * 255) : 255;
	if(p.slot >= 0)
		face.SetTextureIndex(quint8(p.slot));
	if(p.theme >= 0 && p.theme <= 2)
		face.SetPaint(AuScFace::COLOR_THEME(AuScFace::THEME_ExteriorPrimary + p.theme), quint8(tintAlpha));
	else
	{
		QColor c = p.colour;
		c.setAlpha(tintAlpha);
		face.SetPaint(c);
	}
	if(!p.HasFinish())
		return;
	face.SetOpacity(p.opacity);
	face.SetSelfIllumination(p.selfLit);
	// A reflective face with shininess 0 lights up evenly all over (the
	// exponent of the highlight is 0), so it gets at least 1, as the kit does.
	face.SetShine(p.reflect > 0.f ? qMax(1.f, p.shine) : p.shine);
	face.SetReflectivity(p.reflect);
	face.SetEffect(SURFACE_EFFECT(p.effect < int(EFF_Count) ? p.effect : 0));
	// Where on the face the effect's picture goes: without it every point
	// of the face showed the same corner pixel of it.
	ProjectEffect(face);
	if(face.Effect() != EFF_None && p.effectDensity < 1.f)
		for(int v = 0; v < face.VertexCount(); ++v)
			face.SetVertexEffectIntensity(v, qBound(0.f, p.effectDensity, 1.f));
	if(p.HasGlow())
		for(int v = 0; v < face.VertexCount(); ++v)
			face.SetVertexGlow(v, p.glow);
}

// A room on one deck.
struct DeckRoom
{
	int			room = -1;
	int			deck = 0;
	QString		group;
	QString		type;
	quint16		voidId = 0;
	quint16		meshId = 0;
	TriRef		anchor;			// The triangle nearest the room's middle.
	AuPoint		boxMin;			// The largest box of whole cells in it, for the stations.
	AuPoint		boxMax;
	bool		hasBox = false;
	// A turbolift (IsLiftRoomType): the car is built once, on the lowest
	// deck the lift is drawn on, and every deck of it shares that car's mesh
	// and void; 'liftDz' is how far up this deck's stop is from there.
	bool		lift = false;
	double		liftDz = 0;
};

// The largest rectangle of whole cells of a room on a deck.
bool LargestCellBox(const TriPlan& plan, int deck, int room, int& bx0, int& by0, int& bx1, int& by1)
{
	const int W = plan.Width(), D = plan.Depth();
	QVector<int> height(W, 0);
	int bestArea = 0;
	for(int cy = 0; cy < D; ++cy)
	{
		for(int cx = 0; cx < W; ++cx)
			height[cx] = plan.CellRoom(deck, cx, cy) == room ? height[cx] + 1 : 0;
		for(int cx = 0; cx < W; ++cx)
		{
			int h = height[cx];
			for(int ex = cx; ex < W && h > 0; ++ex)
			{
				h = qMin(h, height[ex]);
				const int area = h * (ex - cx + 1);
				if(area > bestArea)
				{
					bestArea = area;
					bx0 = cx;
					bx1 = ex;
					by1 = cy;
					by0 = cy - h + 1;
				}
			}
		}
	}
	return bestArea > 0;
}

// The triangles of a room, walked from 'from' to 'to' over shared edges.
// Whether a walk across a room has to keep off a triangle because of
// stairs: on the deck above, the opening over the run; on the deck below,
// the run itself, which climbs over head height, except the triangle at its
// foot, where the walk up it starts.
static bool UnderOrOverStairs(const TriPlan& plan, const TriRef& t)
{
	const int above = plan.StairAt(t.deck - 1, t.cx, t.cy);
	if(above >= 0)
		return true;
	const int below = plan.StairAt(t.deck, t.cx, t.cy);
	if(below < 0)
		return false;
	const PlanStair& stair = plan.stairs.at(below);
	if(t.k != (stair.side + 2) % 4)
		return true;
	for(int lane = 0; lane < qMax(1, stair.width); ++lane)
	{
		int x, y;
		plan.StairCell(stair, 0, x, y, lane);
		if(t.cx == x && t.cy == y)
			return false;
	}
	return true;
}

static QList<TriRef> RoomWalkFrom(const TriPlan& plan, int room, const TriRef& from, const TriRef& to, bool roundTables = true);

// The anchor of the piece of a room that 't' is in, on t's deck: the
// walkable triangle nearest the piece's middle. A room may be drawn in
// pieces on one deck that do not touch (a stairwell at one end of the ship
// and a hall at the other, joined on another deck); the walks in each piece
// meet at its own anchor. The piece is the walkable triangles only, the same
// whichever triangle of it is asked about, so every walk in it finds the
// same anchor. Returns false when there is no walkable triangle next to 't'.
static bool PieceAnchor(const TriPlan& plan, int room, const TriRef& t, TriRef& anchor)
{
	auto key = [&plan](const TriRef& r) { return (qint64(r.deck) * plan.Depth() + r.cy) * plan.Width() * 4 + r.cx * 4 + r.k; };
	auto walkable = [&](const TriRef& r) { return plan.Room(r) == room && !UnderOrOverStairs(plan, r); };
	QQueue<TriRef> queue;
	QSet<qint64> seen;
	if(walkable(t))
	{
		queue.enqueue(t);
		seen.insert(key(t));
	}
	else
		for(int e = 0; e < 3; ++e)
		{
			const TriRef n = plan.Across(t, e);
			if(walkable(n) && !seen.contains(key(n)))
			{
				queue.enqueue(n);
				seen.insert(key(n));
			}
		}
	QList<TriRef> piece;
	while(!queue.isEmpty())
	{
		const TriRef r = queue.dequeue();
		piece << r;
		for(int e = 0; e < 3; ++e)
		{
			const TriRef n = plan.Across(r, e);
			if(!walkable(n) || seen.contains(key(n)))
				continue;
			seen.insert(key(n));
			queue.enqueue(n);
		}
	}
	if(piece.isEmpty())
		return false;
	// Not at a hologram table where there is other floor.
	QList<TriRef> open;
	for(const TriRef& r : piece)
		if(!plan.HoloTableAt(r))
			open << r;
	QPointF mid(0, 0);
	for(const TriRef& r : piece)
		mid += plan.TriCentre(r);
	mid /= piece.size();
	// Nearest the middle; ties go to the lowest key, so the choice does not
	// depend on the order the piece was found in.
	double best = 1e30;
	qint64 bestKey = 0;
	for(const TriRef& r : open.isEmpty() ? piece : open)
	{
		const QPointF d = plan.TriCentre(r) - mid;
		const double dd = d.x() * d.x() + d.y() * d.y();
		const qint64 k = key(r);
		if(dd < best - 1e-9 || (dd < best + 1e-9 && k < bestKey))
		{
			best = dd;
			bestKey = k;
			anchor = r;
		}
	}
	return true;
}

QList<TriRef> RoomWalk(const TriPlan& plan, int room, const TriRef& from, const TriRef& to)
{
	const QList<TriRef> walk = RoomWalkFrom(plan, room, from, to);
	if(!walk.isEmpty() || from.deck != to.deck)
		return walk;
	// Not in the same piece as the room's anchor: from the anchor of its own.
	TriRef anchor;
	if(!PieceAnchor(plan, room, to, anchor))
		return walk;
	return RoomWalkFrom(plan, room, anchor, to);
}

// Round the hologram tables where there is a way.
static QList<TriRef> RoomWalkFrom(const TriPlan& plan, int room, const TriRef& from, const TriRef& to, bool roundTables)
{
	roundTables = roundTables && !plan.holos.isEmpty();
	QHash<qint64, qint64> cameFrom;
	auto key = [&plan](const TriRef& t) { return (qint64(t.deck) * plan.Depth() + t.cy) * plan.Width() * 4 + t.cx * 4 + t.k; };
	QQueue<TriRef> queue;
	queue.enqueue(from);
	cameFrom.insert(key(from), -1);
	QHash<qint64, TriRef> byKey;
	byKey.insert(key(from), from);
	while(!queue.isEmpty())
	{
		const TriRef t = queue.dequeue();
		if(t == to)
			break;
		for(int e = 0; e < 3; ++e)
		{
			const TriRef n = plan.Across(t, e);
			if(plan.Room(n) != room)
				continue;
			if(!(n == to) && (UnderOrOverStairs(plan, n) || (roundTables && plan.HoloTableAt(n))))
				continue;
			const qint64 k = key(n);
			if(cameFrom.contains(k))
				continue;
			cameFrom.insert(k, key(t));
			byKey.insert(k, n);
			queue.enqueue(n);
		}
	}
	QList<TriRef> path;
	qint64 k = key(to);
	if(!cameFrom.contains(k))
		return roundTables ? RoomWalkFrom(plan, room, from, to, false) : path;
	while(k != -1)
	{
		path.prepend(byKey.value(k));
		k = cameFrom.value(k);
	}
	return path;
}

// Points along a walk, with the ones on a straight line left out.
// Rooms the crew cannot walk to from the rest of the ship: the game's crew
// follow walk paths and ladders only, and never ride a turbo lift, so rooms
// reached by a lift alone (a tower's decks) are cut off from the crew. The
// walk paths and ladders are joined where their ends meet; the largest
// network is the ship, and a room with paths only in other networks is
// reported. (`shipgen path-check` lists the networks of a blueprint.)
static QStringList CutOffRooms(const AuDesign& design)
{
	auto key = [](const AuPoint& p) { return QString("%1,%2,%3").arg(p.x, 0, 'f', 1).arg(p.y, 0, 'f', 1).arg(p.z, 0, 'f', 1); };
	QHash<QString, QString> parent;
	auto root = [&parent](QString at) {
		while(parent.value(at, at) != at)
			at = parent.value(at);
		return at;
	};
	QList<QPair<AuPoint, AuPoint> > segs;
	for(AuScParts::const_iterator it = design.Parts().constBegin(); it != design.Parts().constEnd(); ++it)
	{
		if(!it.value() || (it.value()->Type() != AuScPart::Part_PathWalk && it.value()->Type() != AuScPart::Part_PathLadder))
			continue;
		const AuScPathSeg& seg = it.value()->PathSegment(0);
		segs << qMakePair(AuPoint(seg.Loc1()), AuPoint(seg.Loc2()));
		const QString ka = key(seg.Loc1()), kb = key(seg.Loc2());
		if(!parent.contains(ka))
			parent[ka] = ka;
		if(!parent.contains(kb))
			parent[kb] = kb;
		const QString a = root(ka), b = root(kb);
		if(a != b)
			parent[a] = b;
	}
	QHash<QString, int> size;
	for(const QPair<AuPoint, AuPoint>& sg : segs)
		++size[root(key(sg.first))];
	QString main;
	for(QHash<QString, int>::const_iterator it = size.constBegin(); it != size.constEnd(); ++it)
		if(main.isEmpty() || it.value() > size.value(main) || (it.value() == size.value(main) && it.key() < main))
			main = it.key();
	QStringList cutOff;
	if(size.size() < 2)
		return cutOff;
	QMap<QString, int> inMain, inOther;
	for(AuScParts::const_iterator it = design.Parts().constBegin(); it != design.Parts().constEnd(); ++it)
	{
		const AuScPart* part = it.value();
		if(!part || part->Type() != AuScPart::Part_Room)
			continue;
		AuScFaceList faces;
		part->Faces(faces);
		AuScTriList tris;
		faces.Triangles(tris);
		if(tris.isEmpty())
			continue;
		AuPoint mn(1e30, 1e30, 1e30), mx(-1e30, -1e30, -1e30);
		for(const AuScTri& t : tris)
			for(const AuPoint& q : { AuPoint(t.V0()), AuPoint(t.V1()), AuPoint(t.V2()) })
			{
				mn = mn.Min(q);
				mx = mx.Max(q);
			}
		for(const QPair<AuPoint, AuPoint>& sg : segs)
			for(const AuPoint& e : { sg.first, sg.second })
				if(e.x >= mn.x && e.y >= mn.y && e.z >= mn.z - 1 && e.x <= mx.x && e.y <= mx.y && e.z <= mx.z)
					(root(key(sg.first)) == main ? inMain : inOther)[part->GroupName()]++;
	}
	for(QMap<QString, int>::const_iterator it = inOther.constBegin(); it != inOther.constEnd(); ++it)
		if(!inMain.contains(it.key()))
			cutOff << it.key();
	return cutOff;
}

// Cuts a room's wall open over a tall hull door, and gives the piece cut out
// to the door. The door is made of the hull's piece and the lowest deck's
// wall; the hull is drawn from outside only, so without the walls of the
// decks above, the closed door could be seen through from inside there.
static bool CutIntoDoor(AuDesign& design, const AuPoint& mn, const AuPoint& mx, quint16 meshId, quint16 doorId)
{
	AuScFaceList jig = BoxFaces(mn, mx);
	OrientAsHull(jig);
	QList<quint16> added;
	if(!JigCut(design, AuScPart::Part_CuttingJig, jig, meshId, 0, &added))
		return false;
	AuScPart* door = design.Parts().value(doorId);
	AuScParts deleted;
	for(quint16 id : added)
	{
		AuScPart* piece = design.Parts().value(id);
		if(door && piece)
		{
			// A door's faces are kept per state: the piece belongs to the
			// closed door (the open door is out of the way).
			AuScFaceList faces;
			piece->Faces(faces);
			AuScDoor* d = dynamic_cast<AuScDoor*>(door);
			const quint8 was = door->State();
			if(d)
				door->SetState(AuScDoor::Closed);
			door->AddFaces(faces);
			if(d)
				door->SetState(was);
		}
		design.Parts().DeletePart(id, deleted);
	}
	return true;
}

// The triangle of a deck under a point of the plan, or an invalid one off the grid.
static TriRef TriAtPoint(const TriPlan& plan, int deck, const QPointF& q)
{
	const QPointF c0 = plan.Corner(0, 0);
	const double cell = plan.cellFeet;
	const int cx = int(floor((q.x() - c0.x()) / cell)), cy = int(floor((q.y() - c0.y()) / cell));
	if(cx < 0 || cy < 0 || cx >= plan.Width() || cy >= plan.Depth())
		return TriRef(deck, -1, -1, 0);
	const QPointF c = plan.CellCentre(cx, cy);
	const double dx = q.x() - c.x(), dy = q.y() - c.y();
	return TriRef(deck, cx, cy, fabs(dx) >= fabs(dy) ? (dx > 0 ? TRI_E : TRI_W) : (dy > 0 ? TRI_N : TRI_S));
}

// Points along a walk: from triangle middle to triangle middle, then pulled
// straight. A walk across a room goes from one triangle to the next, which
// zigzags (no two steps in a line), and a long corridor made one walk path
// for every triangle: thousands on a big ship, past the game's size limit
// for a blueprint. Each point now goes straight to the furthest one after it
// that it can see: the line between them stays on the walk's room, off the
// stairs, and a little way from its walls.
QList<AuPoint> WalkPoints(const TriPlan& plan, const QList<TriRef>& walk, double z)
{
	QList<QPointF> pts;
	for(const TriRef& t : walk)
		pts << plan.TriCentre(t);
	QList<AuPoint> out;
	if(pts.isEmpty())
		return out;
	const int room = plan.Room(walk.first());
	const int deck = walk.first().deck;
	const double margin = qMin(1.5, plan.cellFeet * .3);
	const double step = plan.cellFeet / 8;
	auto onFloor = [&](const QPointF& q, const TriRef& a, const TriRef& b) {
		const TriRef t = TriAtPoint(plan, deck, q);
		if(t.cx < 0 || plan.Room(t) != room)
			return false;
		return t == a || t == b || !UnderOrOverStairs(plan, t);
	};
	auto sees = [&](int i, int j) {
		const QPointF a = pts.at(i), b = pts.at(j), d = b - a;
		const double len = sqrt(d.x() * d.x() + d.y() * d.y());
		if(len < 1e-9)
			return true;
		const QPointF side(-d.y() / len * margin, d.x() / len * margin);
		const int n = int(ceil(len / step));
		for(int k = 1; k < n; ++k)
		{
			const double f = double(k) / n;
			const QPointF q = a + d * f;
			if(!onFloor(q, walk.at(i), walk.at(j)))
				return false;
			// Clear of the walls, except near the ends (a door is in a wall).
			const double along = f * len;
			if(along > plan.cellFeet && len - along > plan.cellFeet
					&& (!onFloor(q + side, walk.at(i), walk.at(j)) || !onFloor(q - side, walk.at(i), walk.at(j))))
				return false;
		}
		return true;
	};
	int i = 0;
	out << AuPoint(pts.at(0).x(), pts.at(0).y(), z);
	while(i + 1 < pts.size())
	{
		int j = i + 1;
		for(int k = pts.size() - 1; k > i + 1; --k)
			if(sees(i, k))
			{
				j = k;
				break;
			}
		out << AuPoint(pts.at(j).x(), pts.at(j).y(), z);
		i = j;
	}
	return out;
}

// Walk paths that are already there, so that two doors of one room do not
// lay the same path from the room's middle twice.
typedef QSet<QString> PathSet;

void AddWalkOnce(AuScDesign& design, const AuPoint& a, const AuPoint& b, quint16 doorId, PathSet& seen)
{
	auto key = [](const AuPoint& p) { return QString("%1,%2,%3").arg(p.x, 0, 'f', 2).arg(p.y, 0, 'f', 2).arg(p.z, 0, 'f', 2); };
	const QString ka = key(a), kb = key(b);
	const QString k = ka < kb ? ka + "|" + kb : kb + "|" + ka;
	if(seen.contains(k))
		return;
	seen.insert(k);
	AddWalkPath(design, a, b, doorId);
}

void AddWalk(AuScDesign& design, const QList<AuPoint>& pts, PathSet& seen)
{
	for(int i = 1; i < pts.size(); ++i)
		AddWalkOnce(design, pts[i - 1], pts[i], 0, seen);
}

bool AddPlanHullPart(AuScDesign& design, const TriPlan& plan, const PlanHull& hull)
{
	// One part per closed surface (PlanHull::shell); usually just the one.
	int shells = 1;
	for(int s : hull.shell)
		shells = qMax(shells, s + 1);
	for(int shell = 0; shell < shells; ++shell)
	{
		AuScFaceList faceList;
		for(int i = 0; i < hull.tris.size(); ++i)
		{
			if(hull.shell.value(i, 0) != shell)
				continue;
			const AuScTri& t = hull.tris.at(i);
			AuScFaceTri face(t.V0(), t.V1(), t.V2());
			ApplyPaint(face, plan, hull.paint.value(i));
			faceList.AddFace(face);
		}
		OrientAsHull(faceList);
		AuScHull part;
		part.AddFaces(faceList);
		if(!part.IsValid() || design.Parts().AddPart(part) == 0)
			return false;
	}
	// The model's flat sheets: each face both ways round, as the game shows a
	// face from one side only.
	if(!hull.sheets.isEmpty())
	{
		AuScFaceList faceList;
		for(int i = 0; i < hull.sheets.size(); ++i)
		{
			const AuScTri& t = hull.sheets.at(i);
			const AuPoint n = (AuPoint(t.V1()) - AuPoint(t.V0())).Cross(AuPoint(t.V2()) - AuPoint(t.V0()));
			if(n.Length() < 1e-9)
				continue;
			const AuPoint u = n / n.Length();
			for(int side = 0; side < 2; ++side)
			{
				const AuPoint normal = side ? u * -1.0 : u;
				const AuScPoint a(AuPoint(t.V0()), 0.f, 0.f, normal), b(AuPoint(t.V1()), 0.f, 0.f, normal),
						c(AuPoint(t.V2()), 0.f, 0.f, normal);
				// The game sees a face from the side its corners go round
				// clockwise (its normal is (V2 - V0) x (V1 - V0)).
				AuScFaceTri face = side ? AuScFaceTri(a, b, c) : AuScFaceTri(a, c, b);
				ApplyPaint(face, plan, hull.sheetPaint.value(i));
				faceList.AddFace(face);
			}
		}
		AuScMesh sheets;
		sheets.AddFaces(faceList);
		sheets.SetGroupName("Model Sheets");
		if(sheets.IsValid())
			design.Parts().AddPart(sheets);
	}
	return true;
}

// The plan is drawn with fore along +x and port along +y. The game takes
// fore as +Y (auscparts.h, "Fore = +Y") and measures the length along Y
// (auscreport.cpp), so the finished blueprint is turned a quarter turn about
// Z: fore +x becomes +Y, port +y becomes -X.
void TurnToGameAxes(AuScDesign& design)
{
	design.Parts().Transform(QuarterTurnToFore());
}

// A box turned the same way.
void TurnBox(AuPoint& mn, AuPoint& mx)
{
	const AuMatrix4x4 t = QuarterTurnToFore();
	const AuPoint a = t.Project(mn), b = t.Project(mx);
	mn = a.Min(b);
	mx = a.Max(b);
}

// How far the design has to move so that its origin lies within the hull's
// extents on every axis: the engine reports "CG outside design extents"
// otherwise (auscreport.cpp), and the game hung loading such a design (the
// Omega, whose lowest decks were empty, so its hull began 17 ft above the
// origin). Onto the nearest side, with a little room (a tenth of the size,
// at most two feet), so the origin is inside, not on the skin.
AuPoint OriginShift(const AuScDesign& design)
{
	AuPoint mn(1e30, 1e30, 1e30), mx(-1e30, -1e30, -1e30);
	for(AuScParts::const_iterator it = design.Parts().constBegin(); it != design.Parts().constEnd(); ++it)
	{
		const AuScPart* part = it.value();
		if(!part || !part->IsHullMesh())
			continue;
		QSet<quint32> ids;
		part->VertexIds(ids);
		for(QSet<quint32>::const_iterator v = ids.constBegin(); v != ids.constEnd(); ++v)
		{
			const AuPoint p = part->VertexLoc(*v);
			mn = mn.Min(p);
			mx = mx.Max(p);
		}
	}
	if(mn.x > mx.x)
		return AuPoint(0, 0, 0);
	auto shiftFor = [](double lo, double hi) {
		const double margin = qMin(2.0, (hi - lo) * 0.1);
		if(lo > 0)
			return -(lo + margin);
		if(hi < 0)
			return -(hi - margin);
		return 0.0;
	};
	return AuPoint(shiftFor(mn.x, mx.x), shiftFor(mn.y, mx.y), shiftFor(mn.z, mx.z));
}

// The game measures a hull's volume as the least of three: the box round
// it, the sum of each hull part's own outline, and the number of whole-meter
// grid points inside the hull (auscparts.cpp, AuScParts::HullVolume). The
// grid is fixed to the origin, so where the hull sits on it changes the
// count, often by a few percent. This moves the design to the best of a few
// places up to half a meter fore and aft (y) and up and down (z), never
// sideways, so that it stays on the centre line for mirroring in the game's
// designer; the origin stays inside the hull. Each place is measured as the
// game does, with the parts' outlines built afresh. Returns the move, in
// feet ((0, 0, 0) when nothing was better); 'before' and 'after' are the
// volumes.
AuPoint FitVolumeGrid(AuScDesign& design, quint32& before, quint32& after)
{
	AuScParts& parts = design.Parts();
	parts.RefreshObstructionsCache();
	before = after = parts.HullVolume();
	if(!before)
		return AuPoint(0, 0, 0);
	AuPoint mn(1e30, 1e30, 1e30), mx(-1e30, -1e30, -1e30);
	for(AuScParts::const_iterator it = parts.constBegin(); it != parts.constEnd(); ++it)
		if(it.value() && it.value()->IsHullMesh())
		{
			AuPoint a, b;
			it.value()->ModelExtents(a, b);
			mn = mn.Min(a);
			mx = mx.Max(b);
		}
	if(mn.x > mx.x)
		return AuPoint(0, 0, 0);
	// The origin kept inside, with room: a twentieth of the size, at most a foot.
	auto keepsOrigin = [&](const AuPoint& move) {
		for(int axis = 1; axis <= 2; ++axis)
		{
			const double lo = (axis == 1 ? mn.y : mn.z) + (axis == 1 ? move.y : move.z);
			const double hi = (axis == 1 ? mx.y : mx.z) + (axis == 1 ? move.y : move.z);
			const double room = qMin(1.0, (hi - lo) * .05);
			if(lo > -room || hi < room)
				return false;
		}
		return true;
	};
	AuPoint at(0, 0, 0), best(0, 0, 0);
	auto moveTo = [&](const AuPoint& to) {
		const AuPoint d = to - at;
		if(d.x == 0 && d.y == 0 && d.z == 0)
			return;
		AuMatrix4x4 move;
		move.LoadIdentity();
		move.Translate(d);
		parts.Transform(move);
		at = to;
	};
	// A quarter of a meter apart over the whole meter: the count repeats
	// every meter. One axis at a time, twice round.
	const double meter = FeetPerMeter();
	const double steps[] = { 0, .25, .5, -.25 };
	QSet<QPair<int, int> > tried;
	tried.insert(qMakePair(0, 0));
	for(int round = 0; round < 2; ++round)
		for(int axis = 1; axis <= 2; ++axis)
			for(const double step : steps)
			{
				AuPoint to = best;
				if(axis == 1)
					to.y = step * meter;
				else
					to.z = step * meter;
				const QPair<int, int> key(qRound(to.y / meter * 4), qRound(to.z / meter * 4));
				if(tried.contains(key) || !keepsOrigin(to))
					continue;
				tried.insert(key);
				moveTo(to);
				parts.RefreshObstructionsCache();
				const quint32 v = parts.HullVolume();
				if(v > after)
				{
					after = v;
					best = to;
				}
			}
	moveTo(best);
	parts.RefreshObstructionsCache();
	return best;
}

AuScDesign* NewPlanDesign(const TriPlan& plan)
{
	AuScDesign* design = new AuScDesign;
	design->SetId(1);
	design->SetArchitectId(AuId(0));
	design->SetArchitectName("shipgen");
	design->SetName(plan.name);
	design->SetStructure(plan.station ? SC_Station : SC_Spaceship);
	design->SetStreamline(HullTypeStreamline(plan.streamline));
	return design;
}

}	// namespace

static double RayHitsTriangle(const AuPoint& from, const AuPoint& dir, const AuPoint& a, const AuPoint& b, const AuPoint& c);

bool ContrailEmitterAt(const TriPlan& plan, const AuScTriList& hullTris, const PlanEmitter& e, AuPoint& at)
{
	const QPointF c = plan.TriCentre(TriRef(e.deck, e.cx, e.cy, e.k));
	const AuPoint from(c.x(), c.y(), plan.DeckFloor(e.deck) + plan.deckFeet / 2);
	const AuPoint aft(-1, 0, 0);
	double farthest = -1;
	for(const AuScTri& tri : hullTris)
		farthest = qMax(farthest, RayHitsTriangle(from, aft, AuPoint(tri.V0()), AuPoint(tri.V1()), AuPoint(tri.V2())));
	if(farthest < 0)
		return false;
	at = from + aft * (farthest + 0.2);		// A hand's breadth behind the hull.
	return true;
}

// A contrail emitter on the hull's aftmost surface straight aft of its
// triangle, facing aft.
static bool AddContrailEmitter(AuScDesign& design, const TriPlan& plan, const AuScTriList& hullTris, const PlanEmitter& e)
{
	AuPoint spot;
	if(!ContrailEmitterAt(plan, hullTris, e, spot))
		return false;
	// The icon is drawn in its own x-y plane, facing its +z: turned so that
	// +z points aft (which way the turn goes is checked, not assumed).
	AuMatrix4x4 facing;
	facing.RotateY(-PI / 2);
	if(facing.Project(AuPoint(0, 0, 1)).x - facing.Project(AuPoint(0, 0, 0)).x > 0)
	{
		facing = AuMatrix4x4();
		facing.RotateY(PI / 2);
	}
	AuMatrix4x4 at;
	at.Translate(spot);
	bool added = false;
	AuScPart* part = AuScPart::Create(AuScPart::Part_ContrailEmitter);
	AuScIcon* icon = dynamic_cast<AuScIcon*>(part);
	if(icon)
	{
		const double half = qMax(1.0, e.sizeFeet) / 2;
		icon->MakeScreen(AuPoint(-half, -half), AuPoint(half, half), AuMatrix4x4());
		icon->Transform(facing);
		icon->Transform(at);
		icon->SetFaceOpacity(.95f);
		added = icon->IsValid() && design.Parts().AddPart(*icon);
	}
	delete part;
	return added;
}

static AuPoint ClosestOnTriangle(const AuPoint& p, const AuPoint& a, const AuPoint& b, const AuPoint& c);

// The owner's empire flag or name (PlanEmitter::marking): a flat screen on
// the nearest point of the hull to the triangle it was put in from, at
// mid-deck height, a little outside the hull so it does not fight with the
// hull faces, upright where the hull is a wall. As the game's own designer
// does (MakeScreen, then FlattenVertices); the game draws the flag on it.
static bool HullMarkingAt(const TriPlan& plan, const AuScTriList& hullTris, const PlanEmitter& e,
		AuPoint& at, AuPoint& outward)
{
	const QPointF c = plan.TriCentre(TriRef(e.deck, e.cx, e.cy, e.k));
	const AuPoint from(c.x(), c.y(), plan.DeckFloor(e.deck) + plan.deckFeet / 2);
	// First the nearest hull straight out to the side at that height, so a
	// flag stands on a wall rather than on a curved belly that is nearer.
	{
		double nearest = 1e30;
		for(int i = 0; i < 72; ++i)
		{
			const double angle = i * PI / 36;
			const AuPoint dir(cos(angle), sin(angle), 0);
			for(const AuScTri& tri : hullTris)
			{
				const AuPoint a(tri.V0()), b(tri.V1()), d(tri.V2());
				const double t = RayHitsTriangle(from, dir, a, b, d);
				AuPoint normal = (b - a).Cross(d - a);
				if(t >= 0 && t < nearest && normal.Length() > 1e-9)
				{
					nearest = t;
					at = from + dir * t;
					normal.Unit();
					outward = normal.Dot(dir) < 0 ? normal * -1.0 : normal;
				}
			}
		}
		// Only the outer surface counts: a hit that is the inside of a
		// skin goes on until the last surface along that line.
		if(nearest < 1e29)
		{
			const AuPoint dir = AuPoint(at.x - from.x, at.y - from.y, 0) * (1.0 / qMax(1e-9, nearest));
			double farthest = nearest;
			for(const AuScTri& tri : hullTris)
			{
				const AuPoint a(tri.V0()), b(tri.V1()), d(tri.V2());
				const double t = RayHitsTriangle(from, dir, a, b, d);
				AuPoint normal = (b - a).Cross(d - a);
				if(t > farthest && t < nearest + 4.0 && normal.Length() > 1e-9)
				{
					farthest = t;
					normal.Unit();
					outward = normal.Dot(dir) < 0 ? normal * -1.0 : normal;
				}
			}
			at = from + dir * farthest;
			return true;
		}
	}
	double bestD = 1e30;
	AuPoint centroid(0, 0, 0);
	int n = 0;
	for(const AuScTri& tri : hullTris)
	{
		const AuPoint a(tri.V0()), b(tri.V1()), d(tri.V2());
		centroid = centroid + a + b + d;
		n += 3;
		const AuPoint q = ClosestOnTriangle(from, a, b, d);
		const double dd = (q - from).Length2();
		AuPoint normal = (b - a).Cross(d - a);
		if(dd < bestD && normal.Length() > 1e-9)
		{
			bestD = dd;
			at = q;
			normal.Unit();
			outward = normal;
		}
	}
	if(bestD > 1e29)
		return false;
	// Which side is out: away from where it was put in from, or, when that
	// is right on the hull, away from the middle of the hull.
	centroid = centroid * (1.0 / n);
	const AuPoint away = sqrt(bestD) > .25 ? at - from : at - centroid;
	if(outward.Dot(away) < 0)
		outward = outward * -1.0;
	return true;
}

static bool AddHullMarking(AuScDesign& design, const TriPlan& plan, const AuScTriList& hullTris, const PlanEmitter& e)
{
	AuPoint spot, outward;
	if(!HullMarkingAt(plan, hullTris, e, spot, outward))
		return false;
	// The screen's own x is its right, y its up, z out of the hull. Up is
	// the plan's up laid on the hull; on a roof or a belly, fore.
	AuPoint up(0, 0, 1);
	if(qAbs(outward.Dot(up)) > .9)
		up = AuPoint(1, 0, 0);
	up = up - outward * outward.Dot(up);
	up.Unit();
	AuPoint right = up.Cross(outward);
	right.Unit();
	const double w = qMax(1.0, e.sizeFeet), h = w * (e.marking >= 2 ? .25 : 2. / 3.);
	bool added = false;
	AuScPart* part = AuScPart::Create(e.marking == 2 ? AuScPart::Part_EmpireName
			: e.marking == 3 ? AuScPart::Part_ShipName : e.marking == 4 ? AuScPart::Part_CaptName : AuScPart::Part_EmpireFlag);
	AuScScreen* screen = dynamic_cast<AuScScreen*>(part);
	if(screen)
	{
		screen->MakeScreen(AuPoint(-w / 2, -h / 2, 0), AuPoint(w / 2, h / 2, 0), AuMatrix4x4());
		screen->Transform(AuMatrix4x4(spot + outward * .1, right, up));
		screen->FlattenVertices();
		added = screen->IsValid() && design.Parts().AddPart(*screen);
	}
	delete part;
	return added;
}

// The hull windows' cuts leave the big faces of a simple hull in pieces:
// each window cuts the faces in front of it at its sill, its top and its
// sides, and the faces round them are split to meet the cuts. Where the
// pieces lie flat in one plane with one look, they are merged again
// (CollapseFlat): the windows' rims, the hull's edges and its bends stay
// where they are, and a part comes out no less closed than it went in.
// Returns how many faces went.
static int RemergeHullFaces(AuScDesign& design)
{
	auto pointKey = [](const AuPoint& p) {
		return QString("%1,%2,%3").arg(qRound64(p.x * 1000)).arg(qRound64(p.y * 1000)).arg(qRound64(p.z * 1000));
	};
	auto openEdges = [](const IndexedMesh& m) {
		QHash<qint64, int> count;
		for(int fi = 0; fi < m.Faces(); ++fi)
			for(int j = 0; j < 3; ++j)
			{
				const int a = m.f[fi*3 + j], b = m.f[fi*3 + (j + 1) % 3];
				count[qint64(qMin(a, b)) * 1000000007LL + qMax(a, b)]++;
			}
		int open = 0;
		for(int c : count)
			if(c != 2)
				++open;
		return open;
	};
	int gone = 0;
	const QList<quint16> ids = design.Parts().keys();
	for(quint16 id : ids)
	{
		AuScPart* part = design.Parts().value(id);
		if(!part || !part->IsHullMesh() || part->GroupName() == "Frame")
			continue;
		AuScFaceList faces;
		part->Faces(faces);
		IndexedMesh mesh;
		QHash<QString, int> index;
		QHash<QString, AuScPoint> corner;
		QList<const AuScFace*> looks;
		auto vertexOf = [&](const AuScPoint& q) {
			const QString k = pointKey(AuPoint(q));
			auto it = index.constFind(k);
			if(it != index.constEnd())
				return it.value();
			index.insert(k, mesh.v.size());
			corner.insert(k, q);
			mesh.v << AuPoint(q);
			return int(mesh.v.size() - 1);
		};
		for(const AuScFace* f : faces)
		{
			int look = -1;
			for(int i = 0; i < looks.size() && look < 0; ++i)
				if(f->AuScFace::operator==(*looks[i]))
					look = i;
			if(look < 0)
			{
				look = looks.size();
				looks << f;
			}
			const int a = vertexOf(f->Vertex(0));
			for(int v = 1; v + 1 < f->VertexCount(); ++v)
			{
				const int b = vertexOf(f->Vertex(v)), c = vertexOf(f->Vertex(v + 1));
				if(a == b || b == c || a == c)
					continue;
				mesh.f << a << b << c;
				mesh.paint << look;
			}
		}
		const int before = mesh.Faces(), openBefore = openEdges(mesh);
		// Also along straight creases (where a cut crossed a fold of the
		// hull): the paint is on the faces already, as their look.
		CollapseFlat(mesh, 0.0, 0.0, true);
		if(mesh.Faces() >= before || openEdges(mesh) > openBefore)
			continue;
		AuScFaceList out;
		for(int fi = 0; fi < mesh.Faces(); ++fi)
		{
			// The shading belongs on the side the game shows a face from, the
			// clockwise one; IndexedMesh's normal is the other. (It was given
			// as it is, and every hull from a model was lit from inside.)
			const AuPoint n = -mesh.Normal(fi);
			if(n.Length() < .5)
				continue;
			AuScPoint q[3] = { corner.value(pointKey(mesh.v[mesh.f[fi*3]])), corner.value(pointKey(mesh.v[mesh.f[fi*3 + 1]])),
					corner.value(pointKey(mesh.v[mesh.f[fi*3 + 2]])) };
			AuScFaceTri tri(*looks[mesh.paint[fi]], q[0], q[1], q[2]);
			for(int k = 0; k < 3; ++k)
				tri.SetVertexNormal(k, n);
			out.AddFace(tri);
		}
		gone += faces.size() - out.size();
		part->SetFaces(out);
	}
	return gone;
}

// Where one face was cut and its neighbour was not, the cut's new corners
// lie on the neighbour's edge (T-junctions), and the game shows a crack
// there. Each face with such a corner on an edge is split: a fan from its
// middle through its own corners and those. 'points' are the corners to
// look for (the ones the cut made). The faces split.
static int CloseTJunctions(AuScDesign& design, const QList<quint16>& ids, const QVector<AuPoint>& points)
{
	if(points.isEmpty())
		return 0;
	const double eps = 2e-3;
	AuPoint lo = points.first(), hi = lo;
	for(const AuPoint& p : points)
	{
		lo = lo.Min(p);
		hi = hi.Max(p);
	}
	int split = 0;
	for(quint16 id : ids)
	{
		AuScPart* part = design.Parts().value(id);
		if(!part)
			continue;
		AuScFaceList faces, kept;
		part->Faces(faces);
		bool changed = false;
		for(const AuScFace* f : faces)
		{
			const int n = f->VertexCount();
			AuPoint fLo(f->Vertex(0)), fHi = fLo;
			for(int v = 1; v < n; ++v)
			{
				fLo = fLo.Min(AuPoint(f->Vertex(v)));
				fHi = fHi.Max(AuPoint(f->Vertex(v)));
			}
			if(fHi.x < lo.x - eps || fHi.y < lo.y - eps || fHi.z < lo.z - eps
					|| fLo.x > hi.x + eps || fLo.y > hi.y + eps || fLo.z > hi.z + eps)
			{
				kept.AddFace(*f);
				continue;
			}
			QVector<AuScPoint> ring;
			QVector<int> cornerAt;		// Where each of the face's own corners is in the ring.
			int edgesWith = 0, lastEdge = -1;
			bool extra = false;
			for(int v = 0; v < n; ++v)
			{
				const AuScPoint a = f->Vertex(v), b = f->Vertex((v + 1) % n);
				cornerAt << ring.size();
				ring << a;
				const AuPoint ab = AuPoint(b) - AuPoint(a);
				const double len = ab.Length();
				if(len < eps * 2)
					continue;
				QMap<double, AuPoint> on;
				for(const AuPoint& p : points)
				{
					const double t = (p - AuPoint(a)).Dot(ab) / (len * len);
					if(t * len <= eps || (1 - t) * len <= eps)
						continue;
					if((AuPoint(a) + ab * t - p).Length() < eps)
						on.insert(t, p);
				}
				if(!on.isEmpty())
				{
					++edgesWith;
					lastEdge = v;
				}
				for(auto it = on.constBegin(); it != on.constEnd(); ++it)
				{
					AuScPoint q = a.LinearInterpolate(b, it.key());
					q.x = it.value().x;
					q.y = it.value().y;
					q.z = it.value().z;
					ring << q;
					extra = true;
				}
			}
			if(!extra)
			{
				kept.AddFace(*f);
				continue;
			}
			if(n == 3 && edgesWith == 1)
			{
				// Corners on one edge only: a fan from the corner across from
				// it, the fewest triangles.
				const int from = cornerAt[(lastEdge + 2) % 3];
				for(int i = 1; i + 1 < ring.size(); ++i)
				{
					const AuScPoint& a = ring[(from + i) % ring.size()];
					const AuScPoint& b = ring[(from + i + 1) % ring.size()];
					kept.AddFace(AuScFaceTri(*f, ring[from], a, b));
				}
				changed = true;
				++split;
				continue;
			}
			AuPoint centre(0, 0, 0);
			for(const AuScPoint& q : ring)
				centre = centre + AuPoint(q);
			centre = centre * (1.0 / ring.size());
			AuScPoint mid = ring[0].LinearInterpolate(ring[ring.size() / 2], .5);
			mid.x = centre.x;
			mid.y = centre.y;
			mid.z = centre.z;
			for(int i = 0; i < ring.size(); ++i)
			{
				const AuScPoint& a = ring[i];
				const AuScPoint& b = ring[(i + 1) % ring.size()];
				if((AuPoint(a) - AuPoint(b)).Cross(AuPoint(a) - centre).Length() < 1e-9)
					continue;
				kept.AddFace(AuScFaceTri(*f, mid, a, b));
			}
			changed = true;
			++split;
		}
		if(changed)
			part->SetFaces(kept);
	}
	return split;
}

// A window that follows the hull (PlanTri::windowStyle "hull"): the hull's
// own faces the window looks out at, inside its outline, become the glass,
// whole, so the window has the hull's shape and edges. 'mid' is the middle of
// the window's wall line, 'along' and 'out' unit directions along it and out
// of the room, 'width' its width, 'sill' and 'top' its heights. False, and
// nothing changed, when whole faces cover less than half of the outline: the
// caller cuts the window as usual then.
static bool HullWindow(AuScDesign& design, quint16 roomMeshId, const QString& group, const QPointF& mid,
		const QPointF& along, const QPointF& out, double width, double sill, double top,
		const QString& glassMode = QString("faces"), QString* madeAs = 0)
{
	double tol = .5;			// How far a face may stick out of the outline.
	// "pane" and "slope": the hull in front of the window is pressed flat
	// onto one plane (TriPlan::hullWindowGlass).
	bool flat = glassMode == "pane" || glassMode == "slope";
	const double half = width / 2;
	AuScFaceList hullFaces;
	QList<quint16> hullIds;
	for(AuScParts::const_iterator it = design.Parts().constBegin(); it != design.Parts().constEnd(); ++it)
		if(it.value() && it.value()->IsHullMesh() && it.value()->GroupName() != "Frame")
		{
			AuScFaceList partFaces;
			it.value()->Faces(partFaces);
			hullFaces.AddFaces(partFaces);
			hullIds << it.key();
		}
	// Which way the window looks: straight out of the wall, unless the hull
	// in front of it runs at an angle to the wall (a stepped wall under a
	// smooth, slanting hull). Then it looks out square to the hull, so the
	// tunnels of the steps side by side do not cross each other.
	QPointF dir = out;
	// A flat pane looks straight out of its wall: turned square to the hull,
	// the tunnels of two windows at a corner of the hull crossed each other.
	if(!flat)
	{
		// The hull with the glass of the windows already made.
		AuScFaceList shell = hullFaces;
		for(AuScParts::const_iterator it = design.Parts().constBegin(); it != design.Parts().constEnd(); ++it)
			if(it.value() && it.value()->IsWindow())
			{
				AuScFaceList partFaces;
				it.value()->Faces(partFaces);
				shell.AddFaces(partFaces);
			}
		const double h = (sill + top) / 2;
		double depth[2];
		bool hit = true;
		for(int i = 0; i < 2 && hit; ++i)
		{
			const QPointF at = mid + along * (half * (i ? .6 : -.6));
			AuPoint end(at.x() + out.x() * 40, at.y() + out.y() * 40, h);
			hit = shell.Sight(AuPoint(at.x() - out.x() * .3, at.y() - out.y() * .3, h), end);
			depth[i] = QPointF::dotProduct(QPointF(end.x - at.x(), end.y - at.y()), out);
		}
		if(hit)
		{
			// The hull's line in the plan, and the square to it, out.
			const QPointF line = along * (half * 1.2) + out * (depth[1] - depth[0]);
			QPointF n(-line.y(), line.x());
			n /= sqrt(QPointF::dotProduct(n, n));
			if(QPointF::dotProduct(n, out) < 0)
				n = -n;
			const double cosine = QPointF::dotProduct(n, out);
			if(cosine < cos(10 * M_PI / 180))
			{
				// At most 60 degrees off the wall.
				const double most = 60 * M_PI / 180;
				if(cosine < cos(most))
				{
					const double s = QPointF::dotProduct(n, along) < 0 ? -1 : 1;
					n = out * cos(most) + along * (s * sin(most));
				}
				dir = n;
			}
		}
	}
	const double dirOut = QPointF::dotProduct(dir, out), dirAlong = QPointF::dotProduct(dir, along);
	// A point's place: 'a' how far out along dir, 'c' where across the window
	// (along the wall, where the line back along dir meets it).
	auto local = [&](const AuPoint& p, double& a, double& c) {
		const QPointF d(p.x - mid.x(), p.y - mid.y());
		a = QPointF::dotProduct(d, out) / dirOut;
		c = QPointF::dotProduct(d, along) - a * dirAlong;
	};
	auto world = [&](double a, double c, double z) {
		return AuPoint(mid.x() + dir.x() * a + along.x() * c, mid.y() + dir.y() * a + along.y() * c, z);
	};
	auto quad = [](const AuPoint& p0, const AuPoint& p1, const AuPoint& p2, const AuPoint& p3) {
		AuPoint n = (p1 - p0).Cross(p3 - p0);
		n.Unit();
		return AuScFaceQuad(AuScPoint(p0, 0, 0, n), AuScPoint(p1, 0, 1, n), AuScPoint(p2, 1, 1, n), AuScPoint(p3, 1, 0, n));
	};
	// A box in the window's own (slanting) frame.
	auto skewBox = [&](double a0, double a1, double c0, double c1, double z0, double z1) {
		AuScFaceList box;
		box.AddFace(quad(world(a0, c0, z0), world(a0, c1, z0), world(a0, c1, z1), world(a0, c0, z1)));
		box.AddFace(quad(world(a1, c0, z0), world(a1, c0, z1), world(a1, c1, z1), world(a1, c1, z0)));
		box.AddFace(quad(world(a0, c0, z0), world(a0, c0, z1), world(a1, c0, z1), world(a1, c0, z0)));
		box.AddFace(quad(world(a0, c1, z0), world(a1, c1, z0), world(a1, c1, z1), world(a0, c1, z1)));
		box.AddFace(quad(world(a0, c0, z0), world(a1, c0, z0), world(a1, c1, z0), world(a0, c1, z0)));
		box.AddFace(quad(world(a0, c0, z1), world(a0, c1, z1), world(a1, c1, z1), world(a1, c0, z1)));
		return box;
	};
	const AuPoint look(dir.x(), dir.y(), 0);
	// The faces: facing out, inside the outline, the first hull seen from
	// the room (nothing of the hull between them and the wall).
	QMap<quint16, QSet<int> > take;
	AuScFaceList glass;
	double covered = 0, nearest = 1e30;
	int dropFacing = 0, dropOutline = 0, dropSight = 0;
	auto select = [&]() {
		dropFacing = dropOutline = dropSight = 0;
		take.clear();
		glass.Clear();
		covered = 0;
		nearest = 1e30;
		for(quint16 id : hullIds)
		{
			AuScFaceList faces;
			design.Parts().value(id)->Faces(faces);
			for(int i = 0; i < faces.size(); ++i)
			{
				const AuScFace* f = faces.at(i);
				AuPoint n = f->FaceNormal();
				if(n.Length() < 1e-9)
					continue;
				n.Unit();
				const double facing = n.x * dir.x() + n.y * dir.y();
				bool inside = true;
				double fa = 0, fNear = 1e30;
				for(int v = 0; v < f->VertexCount() && inside; ++v)
				{
					const AuPoint p(f->Vertex(v));
					double a, c;
					local(p, a, c);
					inside = a > -.3 && a < 60 && fabs(c) <= half + tol && p.z >= sill - tol && p.z <= top + tol;
					fa += a;
					fNear = qMin(fNear, a);
				}
				if(!inside)
					continue;
				if(facing < .2)
				{
					++dropFacing;
					continue;
				}
				const AuPoint centre = f->FaceLocation();
				AuPoint toWall = centre - look * (fa / f->VertexCount() + .3);
				if(hullFaces.Sight(centre - look * .05, toWall))
				{
					++dropSight;
					continue;		// Something of the hull is nearer the room.
				}
				take[id] << i;
				glass.AddFace(*f);
				covered += f->Area() * facing;
				nearest = qMin(nearest, fNear);
			}
		}
	};
	select();
	const double area = width * (top - sill) * dirOut;
	if(flat || covered < area * .95)
	{
		// The hull's faces are too big for the window: slice the ones near it
		// along the window's outline, as a jig does, and take the pieces.
		const double farOut = 80, wide = 200;
		QList<AuScFaceQuad> cutters;
		for(double c : { -half, half })
			cutters << quad(world(-2, c, sill - wide), world(farOut, c, sill - wide), world(farOut, c, top + wide), world(-2, c, top + wide));
		for(double z : { sill, top })
			cutters << quad(world(-2, -half - wide, z), world(farOut, -half - wide, z), world(farOut, half + wide, z), world(-2, half + wide, z));
		const double m = 2.0;
		// The corners there are before the cut: the cut's new ones are
		// put into the edges of the faces round it after.
		auto pointKey = [](const AuPoint& p) {
			return QString("%1,%2,%3").arg(qRound64(p.x * 1000)).arg(qRound64(p.y * 1000)).arg(qRound64(p.z * 1000));
		};
		QList<quint16> sealIds = hullIds;
		for(AuScParts::const_iterator it = design.Parts().constBegin(); it != design.Parts().constEnd(); ++it)
			if(it.value() && it.value()->IsWindow())
				sealIds << it.key();
		QSet<QString> before;
		for(quint16 id : sealIds)
		{
			AuScFaceList faces;
			design.Parts().value(id)->Faces(faces);
			for(const AuScFace* f : faces)
				for(int v = 0; v < f->VertexCount(); ++v)
					before.insert(pointKey(AuPoint(f->Vertex(v))));
		}
		for(quint16 id : hullIds)
		{
			AuScPart* part = design.Parts().value(id);
			AuScFaceList faces, nearFaces, farFaces;
			part->Faces(faces);
			for(const AuScFace* f : faces)
			{
				// Near when its box overlaps the window's: a big face can
				// cross the window with all its corners well outside it.
				double a0 = 1e30, a1 = -1e30, c0 = 1e30, c1 = -1e30, z0 = 1e30, z1 = -1e30;
				for(int v = 0; v < f->VertexCount(); ++v)
				{
					const AuPoint p(f->Vertex(v));
					double a, c;
					local(p, a, c);
					a0 = qMin(a0, a); a1 = qMax(a1, a);
					c0 = qMin(c0, c); c1 = qMax(c1, c);
					z0 = qMin(z0, p.z); z1 = qMax(z1, p.z);
				}
				const bool isNear = a1 > -2 && a0 < farOut && c1 > -half - m && c0 < half + m && z1 > sill - m && z0 < top + m;
				(isNear ? nearFaces : farFaces).AddFace(*f);
			}
			if(nearFaces.isEmpty())
				continue;
			// The sill and the top first, then the sides only on what lies
			// between them: cut right across, a big face of a simple hull
			// was cut through the decks above and below as well, again for
			// every window, into slivers (a ship of 500 faces had 2,066).
			nearFaces.Slice(cutters[2]);
			nearFaces.Slice(cutters[3]);
			AuScFaceList band;
			for(const AuScFace* f : nearFaces)
			{
				bool between = true;
				for(int v = 0; v < f->VertexCount() && between; ++v)
					between = f->Vertex(v).z >= sill - 1e-3 && f->Vertex(v).z <= top + 1e-3;
				(between ? band : farFaces).AddFace(*f);
			}
			band.Slice(cutters[0]);
			band.Slice(cutters[1]);
			farFaces.AddFaces(band);
			part->SetFaces(farFaces);
		}
		QVector<AuPoint> made;
		QSet<QString> madeKeys;
		for(quint16 id : hullIds)
		{
			AuScFaceList faces;
			design.Parts().value(id)->Faces(faces);
			for(const AuScFace* f : faces)
				for(int v = 0; v < f->VertexCount(); ++v)
				{
					const AuPoint p(f->Vertex(v));
					const QString k = pointKey(p);
					if(!before.contains(k) && !madeKeys.contains(k))
					{
						madeKeys.insert(k);
						made << p;
					}
				}
		}
		CloseTJunctions(design, sealIds, made);
		hullFaces.Clear();
		for(quint16 id : hullIds)
		{
			AuScFaceList partFaces;
			design.Parts().value(id)->Faces(partFaces);
			hullFaces.AddFaces(partFaces);
		}
		if(!flat)
			select();
	}
	// A flat pane: where the hull is first met straight out from the wall,
	// on a grid over the window; a plane through those points (upright, or
	// along their slope), moved in to the nearest of them so that the
	// window sits in a recess rather than standing out of the hull. Every
	// hull point inside the outline, out to the furthest point met, goes
	// onto the plane; the faces round it stretch to meet it, so the hull
	// stays closed. The thinned hull of a model has big odd faces, which
	// otherwise stood in the view as shards (the user, 2026-11-14).
	const double zMid = (sill + top) / 2;
	double planeA = 0, planeB = 0, planeC = 0;
	auto planeAt = [&](double c, double z) { return planeA + planeB * c + planeC * (z - zMid); };
	if(flat)
	{
		QVector<double> hc, hz, ha;
		const int nc = qBound(3, int(width / 1.5) + 1, 15), nz = 5;
		for(int i = 0; i < nc; ++i)
			for(int j = 0; j < nz; ++j)
			{
				const double c = -half + width * (i + .5) / nc, z = sill + (top - sill) * (j + .5) / nz;
				AuPoint end = world(80, c, z);
				if(hullFaces.Sight(world(-.3, c, z), end))
				{
					double a, cc;
					local(end, a, cc);
					hc << c;
					hz << z;
					ha << a;
				}
			}
		if(ha.size() < nc * nz / 2)
			return false;
		if(glassMode == "slope")
		{
			// Least squares: a = A + B c + C (z - zMid).
			double m[3][4] = {};
			for(int k = 0; k < ha.size(); ++k)
			{
				const double row[3] = { 1, hc[k], hz[k] - zMid };
				for(int r = 0; r < 3; ++r)
				{
					for(int q = 0; q < 3; ++q)
						m[r][q] += row[r] * row[q];
					m[r][3] += row[r] * ha[k];
				}
			}
			for(int col = 0; col < 3; ++col)
			{
				int piv = col;
				for(int r = col + 1; r < 3; ++r)
					if(fabs(m[r][col]) > fabs(m[piv][col]))
						piv = r;
				for(int q = 0; q < 4; ++q)
					std::swap(m[col][q], m[piv][q]);
				if(fabs(m[col][col]) < 1e-9)
					continue;
				for(int r = 0; r < 3; ++r)
					if(r != col)
					{
						const double f = m[r][col] / m[col][col];
						for(int q = 0; q < 4; ++q)
							m[r][q] -= f * m[col][q];
					}
			}
			planeA = fabs(m[0][0]) > 1e-9 ? m[0][3] / m[0][0] : 0;
			planeB = fabs(m[1][1]) > 1e-9 ? m[1][3] / m[1][1] : 0;
			planeC = fabs(m[2][2]) > 1e-9 ? m[2][3] / m[2][2] : 0;
			// At most 50 degrees off upright and off square to the window.
			const double most = tan(50 * M_PI / 180);
			planeB = qBound(-most, planeB, most);
			planeC = qBound(-most, planeC, most);
		}
		double shift = 1e30, furthest = 0;
		for(int k = 0; k < ha.size(); ++k)
		{
			shift = qMin(shift, ha[k] - planeAt(hc[k], hz[k]));
			furthest = qMax(furthest, ha[k]);
		}
		planeA += shift;
		for(double c : { -half, half })
			for(double z : { sill, top })
				if(planeAt(c, z) < .3)
					planeA += .3 - planeAt(c, z);
		// A pane in a recess (the user, 2026-12-06): no point of the hull
		// moves. The hull in front of the window, inside its outline, is
		// taken out; the glass stands just in front of the nearest point of
		// it, and walls run from the glass back out to the edge of the hole
		// (a tunnel through the hull). Pressing the hull onto the glass, as
		// before, stretched the big faces of a simple hull round every
		// window into blades: a bridge of 126 faces came out with 2,039.
		// Every edge of the walls and the glass meets one of the hull's, the
		// way round its faces went, so the hull stays closed.
		bool recessed = false;
		double frontDepth = 1e30;		// How far the hull in front reaches out past its nearest point.
		if(glassMode == "pane")
		{
			const double eps = 2e-3;
			auto pointKey = [](const AuPoint& p) {
				return QString("%1,%2,%3").arg(qRound64(p.x * 1000)).arg(qRound64(p.y * 1000)).arg(qRound64(p.z * 1000));
			};
			auto edgeKey = [&](const AuPoint& a, const AuPoint& b) {
				const QString ka = pointKey(a), kb = pointKey(b);
				return ka < kb ? ka + "|" + kb : kb + "|" + ka;
			};
			QMap<quint16, AuScFaceList> pool;
			for(quint16 id : hullIds)
				design.Parts().value(id)->Faces(pool[id]);
			// Inside the outline (seen along the window), and how far out.
			auto span = [&](const AuScFace* f, double& a0, double& a1) {
				a0 = 1e30;
				a1 = -1e30;
				for(int v = 0; v < f->VertexCount(); ++v)
				{
					const AuPoint q(f->Vertex(v));
					double a, c;
					local(q, a, c);
					if(fabs(c) > half + eps || q.z < sill - eps || q.z > top + eps || a < -.3)
						return false;
					a0 = qMin(a0, a);
					a1 = qMax(a1, a);
				}
				return true;
			};
			double g = 1e30, reach = -1e30;
			for(auto it = pool.constBegin(); it != pool.constEnd(); ++it)
				for(const AuScFace* f : it.value())
				{
					double a0, a1;
					if(!span(f, a0, a1))
						continue;
					// Turned towards the window: not seen edge on, such as
					// the walls of the recess of a window round a corner.
					AuPoint fn = f->FaceNormal();
					if(fn.Length() < 1e-9)
						continue;
					fn.Unit();
					if(fn.x * dir.x() + fn.y * dir.y() < .2)
						continue;
					// Right against the wall: not the hull, which keeps a wall
					// round the rooms (half the skin, at least half a foot),
					// but the recess of the window round the corner, whose
					// outline reaches past it.
					if(a0 < .6)
						continue;
					const AuPoint centre = f->FaceLocation();
					AuPoint toWall = centre - look * ((a0 + a1) / 2 + .3);
					if(hullFaces.Sight(centre - look * .05, toWall))
						continue;		// Behind another face of the hull.
					g = qMin(g, a0);
					reach = qMax(reach, a1);
				}
			if(g < 1e29)
				frontDepth = reach - g;
			// A deep recess (the hull in front reaching far out, under the
			// rim of a saucer, say) would run its walls through the rest of
			// the hull: the faces glass then.
			if(g < 1e29 && reach - g < 10)
			{
				g = qMax(.3, g - .05);
				reach += .05;
				QMap<quint16, QSet<int> > gone;
				const AuScFace* lookFace = 0;
				QHash<QString, int> keptEdges, goneEdges;
				QList<QPair<AuPoint, AuPoint> > goneDirected;
				for(auto it = pool.constBegin(); it != pool.constEnd(); ++it)
					for(int i = 0; i < it.value().size(); ++i)
					{
						const AuScFace* f = it.value().at(i);
						double a0, a1;
						const bool out = span(f, a0, a1) && a0 >= g - eps && a1 <= reach;
						if(out)
						{
							gone[it.key()] << i;
							if(!lookFace)
								lookFace = f;
						}
						for(int v = 0; v < f->VertexCount(); ++v)
						{
							const AuPoint a(f->Vertex(v)), b(f->Vertex((v + 1) % f->VertexCount()));
							if(out)
							{
								goneDirected << qMakePair(a, b);
								goneEdges[edgeKey(a, b)]++;
							}
							else
								keptEdges[edgeKey(a, b)]++;
						}
					}
				// The rim of the hole: the edges between what goes and what
				// stays. Each must lie on a side of the outline, and they
				// must make one ring, or the hull is not opened this way.
				auto side = [&](const AuPoint& q) {
					double a, c;
					local(q, a, c);
					return (fabs(c - half) < eps ? 1 : 0) | (fabs(c + half) < eps ? 2 : 0)
							| (fabs(q.z - sill) < eps ? 4 : 0) | (fabs(q.z - top) < eps ? 8 : 0);
				};
				QList<QPair<AuPoint, AuPoint> > rim;
				for(const QPair<AuPoint, AuPoint>& e : goneDirected)
				{
					const QString k = edgeKey(e.first, e.second);
					if(keptEdges.value(k) == 1 && goneEdges.value(k) == 1)
						rim << e;
				}
				bool ok = lookFace && rim.size() >= 3;
				QHash<QString, int> degree;
				for(const QPair<AuPoint, AuPoint>& e : rim)
				{
					if(!(side(e.first) & side(e.second)))
						ok = false;
					degree[pointKey(e.first)]++;
					degree[pointKey(e.second)]++;
				}
				for(int d : degree)
					if(d != 2)
						ok = false;
				if(ok)
				{
					auto proj = [&](const AuPoint& q) {
						double a, c;
						local(q, a, c);
						return world(g, c, q.z);
					};
					auto tri = [&](AuScFaceList& list, const AuPoint& a, const AuPoint& b, const AuPoint& c) {
						AuPoint n = (c - a).Cross(b - a);		// The side it is seen from: clockwise.
						if(n.Length() < 1e-6)
							return;
						n.Unit();
						list.AddFace(AuScFaceTri(*lookFace, AuScPoint(a, 0.f, 0.f, n), AuScPoint(b, 0.f, 0.f, n),
								AuScPoint(c, 0.f, 0.f, n)));
					};
					AuScFaceList walls;
					glass.Clear();
					const AuPoint centre = world(g, 0, zMid);
					for(const QPair<AuPoint, AuPoint>& e : rim)
					{
						const AuPoint pp = proj(e.first), pq = proj(e.second);
						tri(walls, e.first, e.second, pq);
						tri(walls, e.first, pq, pp);
						tri(glass, centre, pp, pq);
					}
					bool wallsAdded = false;
					for(auto it = gone.constBegin(); it != gone.constEnd(); ++it)
					{
						const AuScFaceList& faces = pool[it.key()];
						AuScFaceList kept;
						for(int i = 0; i < faces.size(); ++i)
							if(!it.value().contains(i))
								kept.AddFace(*faces.at(i));
						if(!wallsAdded)
						{
							kept.AddFaces(walls);
							wallsAdded = true;
						}
						design.Parts().value(it.key())->SetFaces(kept);
					}
					planeA = g;
					planeB = planeC = 0;
					take.clear();
					covered = area;
					recessed = true;
					if(madeAs)
						*madeAs = "recess";
				}
			}
		}
		// No recess (round a corner, where the recess of the window beside
		// it is in the way, or a fold of the hull): where the hull in front
		// is nearly flat it is pressed onto the pane as before (a fighter's
		// fine, smooth hull, whose faces stretch little); where it reaches
		// further out, the hull's own faces in the outline are the glass, as
		// "faces" makes it, and nothing moves.
		if(!recessed && glassMode == "pane" && frontDepth > 1.5)
		{
			flat = false;
			select();
			if(madeAs)
				*madeAs = "faces";
		}
		else if(!recessed)
		{
			if(madeAs && glassMode == "pane")
				*madeAs = "pressed";
			// How far out to press flat: the furthest point of any hull face
			// inside the outline seen from the wall, also faces seen edge on
			// (the sample rays miss the deep corners of a glancing hull, and
			// the faces left stretched out to them became glass 44 ft long).
			// Only the front of the hull is pressed: the faces seen from the
			// wall inside the outline, also those seen edge on. Points of folds
			// behind it pressed too landed on the same spots and stitched
			// unrelated faces together.
			double reachOut = furthest + .5;
			auto key = [](const AuPoint& p) {
				return QString("%1,%2,%3").arg(qRound64(p.x * 1000)).arg(qRound64(p.y * 1000)).arg(qRound64(p.z * 1000));
			};
			QSet<QString> front;
			for(const AuScFace* f : hullFaces)
			{
				bool inside = true;
				double fa = 0, fMax = -1e30;
				for(int v = 0; v < f->VertexCount() && inside; ++v)
				{
					const AuPoint p(f->Vertex(v));
					double a, c;
					local(p, a, c);
					inside = a > -.3 && a < 80 && fabs(c) <= half + .05 && p.z >= sill - .05 && p.z <= top + .05;
					fa += a;
					fMax = qMax(fMax, a);
				}
				if(!inside)
					continue;
				const AuPoint centre = f->FaceLocation();
				AuPoint toWall = centre - look * (fa / f->VertexCount() + .3);
				if(hullFaces.Sight(centre - look * .05, toWall))
					continue;
				reachOut = qMax(reachOut, fMax + .05);
				for(int v = 0; v < f->VertexCount(); ++v)
					front.insert(key(AuPoint(f->Vertex(v))));
			}
			// The glass of windows already made moves with the hull where it
			// meets this window (windows side by side share an edge), so that
			// hull and glass still meet edge for edge.
			QList<quint16> pressIds = hullIds;
			for(AuScParts::const_iterator it = design.Parts().constBegin(); it != design.Parts().constEnd(); ++it)
				if(it.value() && it.value()->IsWindow())
					pressIds << it.key();
			for(quint16 id : pressIds)
			{
				AuScPart* part = design.Parts().value(id);
				AuScFaceList faces, kept;
				part->Faces(faces);
				bool changed = false;
				for(const AuScFace* f : faces)
				{
					QVector<AuScPoint> pts;
					bool moved = false;
					for(int v = 0; v < f->VertexCount(); ++v)
					{
						AuScPoint p = f->Vertex(v);
						double a, c;
						local(p, a, c);
						if(fabs(c) <= half + 1e-3 && p.z >= sill - 1e-3 && p.z <= top + 1e-3 && a > -.35 && a <= reachOut
								&& front.contains(key(AuPoint(p))))
						{
							const AuPoint q = world(planeAt(c, p.z), c, p.z);
							if((q - AuPoint(p)).Length() > 1e-6)
							{
								p.x = q.x;
								p.y = q.y;
								p.z = q.z;
								moved = true;
							}
						}
						pts << p;
					}
					if(!moved)
					{
						kept.AddFace(*f);
						continue;
					}
					changed = true;
					for(int v = 1; v + 1 < pts.size(); ++v)
					{
						// The side the face is seen from: clockwise.
						AuPoint n = (AuPoint(pts[v + 1]) - AuPoint(pts[0])).Cross(AuPoint(pts[v]) - AuPoint(pts[0]));
						if(n.Length() < 1e-6)
							continue;		// Pressed flat to nothing.
						n.Unit();
						AuScFaceTri tri(*f, pts[0], pts[v], pts[v + 1]);
						for(int k = 0; k < 3; ++k)
							tri.SetVertexNormal(k, n);
						kept.AddFace(tri);
					}
				}
				if(changed)
					part->SetFaces(kept);
			}
			hullFaces.Clear();
			for(quint16 id : hullIds)
			{
				AuScFaceList partFaces;
				design.Parts().value(id)->Faces(partFaces);
				hullFaces.AddFaces(partFaces);
			}
			// What now lies on the plane inside the outline (folds of the hull
			// pressed onto it too, some turned towards the room) gives way to
			// one pane: the outline itself on the plane, two triangles.
			AuScFace* look0 = 0;		// The look of the glass: a hull face it replaces.
			// Which way round the faces it replaces go (seen along dir), and
			// their normal: the pane goes the same way, or its edges fold
			// against the hull's (the hull's faces go round the other way from
			// what an outward normal would say).
			double winding = 0;
			AuPoint normalSum(0, 0, 0);
			for(quint16 id : hullIds)
			{
				AuScPart* part = design.Parts().value(id);
				AuScFaceList faces, kept;
				part->Faces(faces);
				bool changed = false;
				for(const AuScFace* f : faces)
				{
					bool onPlane = true;
					for(int v = 0; v < f->VertexCount() && onPlane; ++v)
					{
						const AuPoint p(f->Vertex(v));
						double a, c;
						local(p, a, c);
						onPlane = fabs(c) <= half + 1e-3 && p.z >= sill - 1e-3 && p.z <= top + 1e-3
								&& fabs(a - planeAt(c, p.z)) < 2e-3;
					}
					if(!onPlane)
					{
						kept.AddFace(*f);
						continue;
					}
					if(!look0)
						look0 = f->Clone();
					for(int v = 1; v + 1 < f->VertexCount(); ++v)
					{
						const AuPoint w = (AuPoint(f->Vertex(v)) - AuPoint(f->Vertex(0))).Cross(AuPoint(f->Vertex(v + 1)) - AuPoint(f->Vertex(0)));
						winding += w.x * dir.x() + w.y * dir.y();
					}
					normalSum += f->FaceNormal() * f->Area();
					changed = true;
				}
				if(changed)
					part->SetFaces(kept);
			}
			if(!look0)
				return false;
			// A fan from the pane's middle through every point of the hull on
			// its edge, so that the glass meets the hull edge for edge and the
			// hull stays a closed solid (a pane of two triangles left the
			// points the hull has along the outline unmatched).
			const AuPoint centre = world(planeAt(0, zMid), 0, zMid);
			AuPoint n = world(planeAt(half, sill), half, sill) - world(planeAt(-half, sill), -half, sill);
			n = n.Cross(world(planeAt(-half, top), -half, top) - world(planeAt(-half, sill), -half, sill));
			n.Unit();
			if(n.Dot(normalSum) < 0)
				n = -n;			// The way the hull's own normals point.
			QMap<double, AuPoint> rim;		// By the angle round the middle.
			auto addRim = [&](const AuPoint& p, double c) {
				const double angle = atan2((p.z - zMid) / qMax(.01, top - sill), c / qMax(.01, width));
				rim.insert(qRound64(angle * 1e6) / 1e6, p);
			};
			for(double c : { -half, half })
				for(double z : { sill, top })
					addRim(world(planeAt(c, z), c, z), c);
			for(quint16 id : pressIds)
			{
				AuScFaceList faces;
				design.Parts().value(id)->Faces(faces);
				for(const AuScFace* f : faces)
					for(int v = 0; v < f->VertexCount(); ++v)
					{
						const AuPoint p(f->Vertex(v));
						double a, c;
						local(p, a, c);
						const bool onEdge = (fabs(fabs(c) - half) < 2e-3 && p.z > sill - 2e-3 && p.z < top + 2e-3)
								|| ((fabs(p.z - sill) < 2e-3 || fabs(p.z - top) < 2e-3) && fabs(c) < half + 2e-3);
						if(onEdge && fabs(a - planeAt(c, p.z)) < 2e-3)
							addRim(p, c);
					}
			}
			glass.Clear();
			const QList<AuPoint> ring = rim.values();
			// Which way round: the hull's edges along the rim vote. A face next
			// to the pane runs along a shared edge one way, so the pane runs the
			// other; the faces it replaced decide only when no edge votes.
			bool reverse = false;
			{
				QSet<QString> directed;
				for(quint16 id : pressIds)
				{
					AuScFaceList faces;
					design.Parts().value(id)->Faces(faces);
					for(const AuScFace* f : faces)
						for(int v = 0; v < f->VertexCount(); ++v)
							directed.insert(key(AuPoint(f->Vertex(v))) + ">" + key(AuPoint(f->Vertex((v + 1) % f->VertexCount()))));
				}
				int keep = 0, flip = 0;
				for(int i = 0; i < ring.size(); ++i)
				{
					const QString ka = key(ring[i]), kb = key(ring[(i + 1) % ring.size()]);
					if(directed.contains(kb + ">" + ka))
						++keep;		// The hull runs b to a: the pane a to b.
					if(directed.contains(ka + ">" + kb))
						++flip;
				}
				if(keep != flip)
					reverse = flip > keep;
				else
				{
					// The ring runs round the middle one way; compare with the
					// replaced faces' way round.
					const AuPoint tn = (ring.value(0) - centre).Cross(ring.value(1 % qMax(1, ring.size())) - centre);
					reverse = (tn.x * dir.x() + tn.y * dir.y() < 0) != (winding < 0);
				}
			}
			for(int i = 0; i < ring.size(); ++i)
			{
				AuPoint a = ring[i], b = ring[(i + 1) % ring.size()];
				if((a - b).Length() < 1e-6)
					continue;
				if(reverse)
					std::swap(a, b);
				glass.AddFace(AuScFaceTri(*look0, AuScPoint(centre, .5f, .5f, n), AuScPoint(a, 0.f, 0.f, n), AuScPoint(b, 1.f, 0.f, n)));
			}
			delete look0;
			take.clear();
			covered = area;
		}
	}
	if(!qgetenv("SHIPGEN_DEBUG").isEmpty())
		fprintf(stderr, "hull window at %.1f %.1f looking %.0f deg off the wall: %d faces, %.0f of %.0f sq ft covered, nearest %.1f ft (dropped: %d facing, %d hidden)\n",
				mid.x(), mid.y(), acos(qBound(-1.0, dirOut, 1.0)) * 180 / M_PI, glass.size(), covered, area, nearest, dropFacing, dropSight);
	if(glass.isEmpty() || covered < area * .5)
		return false;

	// The opening in the room's wall: the room turned until the wall is at
	// constant x with the outside towards +x, cut, and turned back; what the
	// cut makes of the wall is not wanted.
	const double angle = atan2(out.y(), out.x());
	AuMatrix4x4 toWall, back;
	toWall.RotateZ(-angle);
	toWall.Translate(AuPoint(-mid.x(), -mid.y(), 0));
	back.Translate(AuPoint(mid.x(), mid.y(), 0));
	back.RotateZ(angle);
	AuScPart* roomPart = design.Parts().value(roomMeshId);
	if(!roomPart)
		return false;
	roomPart->Transform(toWall);
	AuScFaceList jig = BoxFaces(AuPoint(-.5, -half, sill), AuPoint(.5, half, top));
	OrientAsHull(jig);
	QList<quint16> added;
	const bool cut = JigCut(design, AuScPart::Part_WindowJig, jig, 0, roomMeshId, &added);
	if(AuScPart* part = design.Parts().value(roomMeshId))
		part->Transform(back);
	for(quint16 id : added)
	{
		AuScParts gone;
		design.Parts().DeletePart(id, gone);
	}
	if(!cut)
		return false;

	// The glass, out of the hull.
	for(auto it = take.constBegin(); it != take.constEnd(); ++it)
	{
		AuScPart* part = design.Parts().value(it.key());
		AuScFaceList faces, kept;
		part->Faces(faces);
		for(int i = 0; i < faces.size(); ++i)
			if(!it.value().contains(i))
				kept.AddFace(*faces.at(i));
		part->SetFaces(kept);
	}
	AuScPart* window = AuScPart::Create(AuScPart::Part_Window);
	bool ok = false;
	if(window)
	{
		window->AddFaces(glass);
		window->SetGroupName(group);
		ok = window->IsValid() && design.Parts().AddPart(*window);
		delete window;
	}
	// The space out to the glass, where the room's wall was, can be walked
	// into, and is lined so the inside of the hull is not seen.
	// A box from the wall out to the pane (flat) or to the nearest glass.
	auto outBox = [&](double a0, double c0, double c1, double z0, double z1, double end) {
		if(!flat)
			return skewBox(a0, end, c0, c1, z0, z1);
		auto farSide = [&](double c, double z) { return world(planeAt(c, z) - .02, c, z); };
		AuScFaceList box;
		box.AddFace(quad(world(a0, c0, z0), world(a0, c1, z0), world(a0, c1, z1), world(a0, c0, z1)));
		box.AddFace(quad(farSide(c0, z0), farSide(c0, z1), farSide(c1, z1), farSide(c1, z0)));
		box.AddFace(quad(world(a0, c0, z0), world(a0, c0, z1), farSide(c0, z1), farSide(c0, z0)));
		box.AddFace(quad(world(a0, c1, z0), farSide(c1, z0), farSide(c1, z1), world(a0, c1, z1)));
		box.AddFace(quad(world(a0, c0, z0), farSide(c0, z0), farSide(c1, z0), world(a0, c1, z0)));
		box.AddFace(quad(world(a0, c0, z1), world(a0, c1, z1), farSide(c1, z1), farSide(c0, z1)));
		return box;
	};
	if(flat)
		nearest = qMin(qMin(planeAt(-half, sill), planeAt(half, sill)), qMin(planeAt(-half, top), planeAt(half, top)));
	if(nearest > .1)
	{
		AuScFaceList space = outBox(-.5 / dirOut, -half, half, sill, top, nearest - .02);
		OrientAsHull(space);
		quint16 spaceVoid = 0;
		AddVoid(design, group, space, spaceVoid);
	}
	if(nearest > .3)
	{
		const double t = .3;
		AuScFaceList lining;
		lining.AddFaces(outBox(0, -half - t, -half, sill - t, top + t, nearest));
		lining.AddFaces(outBox(0, half, half + t, sill - t, top + t, nearest));
		lining.AddFaces(outBox(0, -half, half, top, top + t, nearest));
		lining.AddFaces(outBox(0, -half, half, sill - t, sill, nearest));
		OrientAsHull(lining);
		AuScHull liningPart;
		liningPart.AddFaces(lining);
		liningPart.SetGroupName("Frame");
		if(liningPart.IsValid())
			design.Parts().AddPart(liningPart);
	}
	return ok;
}

// How far a point is from a triangle in the plan (0 inside it).
static double TriDistance(const QVector<QPointF>& t, const QPointF& p)
{
	auto cross = [](const QPointF& a, const QPointF& b, const QPointF& c) {
		return (b.x() - a.x()) * (c.y() - a.y()) - (b.y() - a.y()) * (c.x() - a.x());
	};
	const double d0 = cross(t[0], t[1], p), d1 = cross(t[1], t[2], p), d2 = cross(t[2], t[0], p);
	if((d0 >= 0 && d1 >= 0 && d2 >= 0) || (d0 <= 0 && d1 <= 0 && d2 <= 0))
		return 0;
	double best = 1e30;
	for(int i = 0; i < 3; ++i)
	{
		const QPointF a = t[i], b = t[(i + 1) % 3], ab = b - a;
		const double len2 = QPointF::dotProduct(ab, ab);
		const double u = len2 > 0 ? qBound(0.0, QPointF::dotProduct(p - a, ab) / len2, 1.0) : 0.0;
		const QPointF q = a + ab * u - p;
		best = qMin(best, sqrt(QPointF::dotProduct(q, q)));
	}
	return best;
}

static double TrisDistance(const QList<QVector<QPointF> >& tris, const QPointF& p)
{
	double best = 1e30;
	for(const QVector<QPointF>& t : tris)
		best = qMin(best, TriDistance(t, p));
	return best;
}

// A ceiling window (sgn 1; a floor window, sgn -1) whose glass is the hull's
// own surface over a set of triangles of a room ('edges' is their outline;
// 'plane' the room's ceiling). The hull's faces are cut along the outline,
// the ones straight over it, first seen from the room, become the glass; the
// room's ceiling is cut the same way and opened; a lining stands on each
// edge of the outline up to the hull. False, with nothing taken out of the
// hull, when less than half the outline finds hull over it.
// A canopy (a fighter's, or any bubble of glass over a room): the hull over
// the outline is glass from the sill up, its sides too, wherever it is the
// first thing seen from the eye; the room's walls under it are opened above
// the sill as well as its ceiling, and there is no lining, which would stand
// in the way of the view.
struct CanopyCut
{
	bool	on = false;
	double	sill = 0;		// The z the glass starts at.
	double	wallSill = 0;	// The z the walls are opened from (the sill, or higher in a closed cockpit).
	double	eye = 0;		// The z of the eye the glass is looked at from.
	double	seatEye = 0;	// Closed cockpit: the pilot's own eye as well (0: not).
	double	reach = 0;		// How far past the outline (in the plan) the glass may be: the
							// hull is not cut along the outline, its own faces are taken
							// whole, so the glass ends where the model's canopy does.
};

static bool HullSkylight(AuScDesign& design, quint16 roomMeshId, const QString& group,
		const QList<QVector<QPointF> >& tris, const QList<QLineF>& edges, double plane, double sgn, double& nearest,
		const CanopyCut& canopy = CanopyCut())
{
	nearest = 1e30;
	QList<quint16> hullIds;
	for(AuScParts::const_iterator it = design.Parts().constBegin(); it != design.Parts().constEnd(); ++it)
		if(it.value() && it.value()->IsHullMesh() && it.value()->GroupName() != "Frame")
			hullIds << it.key();
	AuScPart* roomPart = design.Parts().value(roomMeshId);
	if(hullIds.isEmpty() || !roomPart)
		return false;
	double xa = 1e30, xb = -1e30, ya = 1e30, yb = -1e30, area = 0;
	for(const QVector<QPointF>& t : tris)
	{
		for(const QPointF& p : t)
		{
			xa = qMin(xa, p.x()); xb = qMax(xb, p.x());
			ya = qMin(ya, p.y()); yb = qMax(yb, p.y());
		}
		area += fabs((t[1].x() - t[0].x()) * (t[2].y() - t[0].y()) - (t[1].y() - t[0].y()) * (t[2].x() - t[0].x())) / 2;
	}
	// Upright cutters on the outline, from just under the ceiling (a
	// canopy's sill) far out.
	const double zLow = canopy.on ? canopy.sill - .05 : qMin(plane - sgn, plane + sgn * 400);
	const double zHigh = qMax(plane - sgn, plane + sgn * 400);
	double cxSum = 0, cySum = 0;
	for(const QVector<QPointF>& t : tris)
	{
		const double a = fabs((t[1].x() - t[0].x()) * (t[2].y() - t[0].y()) - (t[1].y() - t[0].y()) * (t[2].x() - t[0].x())) / 2;
		cxSum += (t[0].x() + t[1].x() + t[2].x()) / 3 * a;
		cySum += (t[0].y() + t[1].y() + t[2].y()) / 3 * a;
	}
	const AuPoint eyePoint(area > 0 ? cxSum / area : (xa + xb) / 2, area > 0 ? cySum / area : (ya + yb) / 2, canopy.eye);
	QList<AuScFaceQuad> cutters;
	for(const QLineF& e : edges)
	{
		const QPointF d = (e.p2() - e.p1()) / qMax(1e-9, e.length()) * .05;
		const QPointF a = e.p1() - d, b = e.p2() + d;
		AuPoint p0(a.x(), a.y(), zLow), p1(b.x(), b.y(), zLow), p2(b.x(), b.y(), zHigh), p3(a.x(), a.y(), zHigh);
		AuPoint n = (p1 - p0).Cross(p3 - p0);
		n.Unit();
		cutters << AuScFaceQuad(AuScPoint(p0, 0, 0, n), AuScPoint(p1, 0, 1, n), AuScPoint(p2, 1, 1, n), AuScPoint(p3, 1, 0, n));
	}
	auto sliceNear = [&](AuScPart* part, double z0, double z1) {
		AuScFaceList faces, nearFaces, farFaces;
		part->Faces(faces);
		for(const AuScFace* f : faces)
		{
			double fx0 = 1e30, fx1 = -1e30, fy0 = 1e30, fy1 = -1e30, fz0 = 1e30, fz1 = -1e30;
			for(int v = 0; v < f->VertexCount(); ++v)
			{
				const AuPoint p(f->Vertex(v));
				fx0 = qMin(fx0, p.x); fx1 = qMax(fx1, p.x);
				fy0 = qMin(fy0, p.y); fy1 = qMax(fy1, p.y);
				fz0 = qMin(fz0, p.z); fz1 = qMax(fz1, p.z);
			}
			const bool isNear = fx1 > xa - 1 && fx0 < xb + 1 && fy1 > ya - 1 && fy0 < yb + 1 && fz1 > z0 && fz0 < z1;
			(isNear ? nearFaces : farFaces).AddFace(*f);
		}
		if(nearFaces.isEmpty())
			return;
		for(const AuScFaceQuad& cutter : cutters)
			nearFaces.Slice(cutter);
		farFaces.AddFaces(nearFaces);
		part->SetFaces(farFaces);
	};
	// A canopy takes the hull's faces whole, so that the glass ends where the
	// model's canopy does; on a hull of a few large faces that covers too
	// little, and it is cut along the outline after all, as a ceiling window.
	if(!canopy.on)
		for(quint16 id : hullIds)
			sliceNear(design.Parts().value(id), zLow, zHigh);
	double reach = canopy.on ? canopy.reach : 0.0;
	QMap<quint16, QSet<int> > take;
	AuScFaceList glass;
	double covered = 0;
	AuScFaceList hullFaces;
	for(int pass = 0; pass < 2; ++pass)
	{
	if(pass == 1)
	{
		if(!canopy.on || (!glass.isEmpty() && covered >= area * .5))
			break;
		for(quint16 id : hullIds)
			sliceNear(design.Parts().value(id), zLow, zHigh);
		reach = 0;
		take.clear();
		glass.Clear();			// It owns its faces.
		covered = 0;
		nearest = 1e30;
		hullFaces.Clear();
	}
	for(quint16 id : hullIds)
	{
		AuScFaceList partFaces;
		design.Parts().value(id)->Faces(partFaces);
		hullFaces.AddFaces(partFaces);
	}

	// The glass.
	for(quint16 id : hullIds)
	{
		AuScFaceList faces;
		design.Parts().value(id)->Faces(faces);
		for(int i = 0; i < faces.size(); ++i)
		{
			const AuScFace* f = faces.at(i);
			AuPoint n = f->FaceNormal();
			if(n.Length() < 1e-9)
				continue;
			n.Unit();
			const double facing = n.z * sgn;
			if(facing < (canopy.on ? -.3 : .2))
				continue;
			bool inside = true;
			double fNear = 1e30;
			for(int v = 0; v < f->VertexCount() && inside; ++v)
			{
				const AuPoint p(f->Vertex(v));
				const double h = (p.z - plane) * sgn;
				inside = (canopy.on ? p.z > canopy.sill - .05 : h > -.3)
						&& TrisDistance(tris, QPointF(p.x, p.y)) < .3 + reach;
				fNear = qMin(fNear, h);
			}
			const AuPoint centre = f->FaceLocation();
			if(!inside || TrisDistance(tris, QPointF(centre.x, centre.y)) > qMax(reach, 1e-3))
				continue;
			if(canopy.on)
			{
				// Seen from the eye, with nothing of the hull before it.
				AuPoint toEye = eyePoint, toSeat(eyePoint.x, eyePoint.y, canopy.seatEye);
				if(hullFaces.Sight(centre - n * .05, toEye) &&
						(canopy.seatEye <= 0 || hullFaces.Sight(centre - n * .05, toSeat)))
					continue;
			}
			else
			{
				AuPoint down(centre.x, centre.y, plane - sgn * .1);
				if(hullFaces.Sight(centre - AuPoint(0, 0, sgn * .05), down))
					continue;		// Something of the hull is nearer the room.
			}
			take[id] << i;
			glass.AddFace(*f);
			covered += f->Area() * qMax(0.0, facing);
			nearest = qMin(nearest, fNear);
		}
	}
	}
	if(!qgetenv("SHIPGEN_DEBUG").isEmpty())
		fprintf(stderr, "hull ceiling window at %.1f %.1f: %d faces, %.0f of %.0f sq ft covered, nearest %.1f ft\n",
				(xa + xb) / 2, (ya + yb) / 2, glass.size(), covered, area, nearest);
	if(glass.isEmpty() || covered < area * .5)
		return false;

	// The opening in the room's ceiling.
	sliceNear(roomPart, plane - .2, plane + .2);
	int opened = 0;
	{
		AuScFaceList faces, kept;
		roomPart->Faces(faces);
		for(const AuScFace* f : faces)
		{
			bool level = true;
			for(int v = 0; v < f->VertexCount() && level; ++v)
				level = fabs(AuPoint(f->Vertex(v)).z - plane) < .05;
			const AuPoint centre = f->FaceLocation();
			if(level && TrisDistance(tris, QPointF(centre.x, centre.y)) < 1e-3)
				++opened;
			else
				kept.AddFace(*f);
		}
		if(!opened && !canopy.on)
			return false;
		roomPart->SetFaces(kept);
	}

	// A canopy: the walls under it open from the sill up. They may lean in,
	// where the room was fitted to the hull, so they are looked for a little
	// way out of the outline.
	if(canopy.on)
	{
		AuPoint rmn(1e30, 1e30, 1e30), rmx(-1e30, -1e30, -1e30);
		{
			AuScFaceList faces;
			roomPart->Faces(faces);
			for(const AuScFace* f : faces)
				for(int v = 0; v < f->VertexCount(); ++v)
				{
					rmn = rmn.Min(AuPoint(f->Vertex(v)));
					rmx = rmx.Max(AuPoint(f->Vertex(v)));
				}
		}
		AuScFaceList faces, kept;
		roomPart->Faces(faces);
		const AuPoint p0(rmn.x - 1, rmn.y - 1, canopy.wallSill), p1(rmx.x + 1, rmn.y - 1, canopy.wallSill),
				p2(rmx.x + 1, rmx.y + 1, canopy.wallSill), p3(rmn.x - 1, rmx.y + 1, canopy.wallSill);
		const AuPoint up(0, 0, 1);
		faces.Slice(AuScFaceQuad(AuScPoint(p0, 0, 0, up), AuScPoint(p1, 0, 1, up), AuScPoint(p2, 1, 1, up), AuScPoint(p3, 1, 0, up)));
		int walls = 0;
		for(const AuScFace* f : faces)
		{
			AuPoint n = f->FaceNormal();
			bool open = n.Length() > 1e-9;
			if(open)
			{
				n.Unit();
				open = fabs(n.z) < .5;
			}
			for(int v = 0; v < f->VertexCount() && open; ++v)
				open = AuPoint(f->Vertex(v)).z > canopy.wallSill - .01;
			const AuPoint c = f->FaceLocation();
			if(open && TrisDistance(tris, QPointF(c.x, c.y)) < .6)
				++walls;
			else
				kept.AddFace(*f);
		}
		if(!opened && !walls)
			return false;
		roomPart->SetFaces(kept);
	}

	// The glass, out of the hull.
	for(auto it = take.constBegin(); it != take.constEnd(); ++it)
	{
		AuScPart* part = design.Parts().value(it.key());
		AuScFaceList faces, kept;
		part->Faces(faces);
		for(int i = 0; i < faces.size(); ++i)
			if(!it.value().contains(i))
				kept.AddFace(*faces.at(i));
		part->SetFaces(kept);
	}
	bool ok = false;
	if(AuScPart* window = AuScPart::Create(AuScPart::Part_Window))
	{
		window->AddFaces(glass);
		window->SetGroupName(group);
		ok = window->IsValid() && design.Parts().AddPart(*window);
		delete window;
	}

	// A lining on each edge, from the ceiling up to the hull, outside the
	// opening, so the inside of the hull is not seen. Not round a canopy:
	// it would stand in the way of the view out.
	AuScFaceList lining;
	for(const QLineF& e : canopy.on ? QList<QLineF>() : edges)
	{
		const QPointF mid = (e.p1() + e.p2()) / 2;
		QPointF outward(e.dy(), -e.dx());
		outward /= qMax(1e-9, e.length());
		if(TrisDistance(tris, mid + outward * .05) < 1e-6)
			outward = -outward;
		auto rise = [&](const QPointF& at) {
			const QPointF in = at - outward * .05 + (mid - at) * .02;
			const AuPoint eye(in.x(), in.y(), plane - sgn * .05);
			AuPoint hit = eye + AuPoint(0, 0, sgn * 400);
			return hullFaces.Sight(eye, hit) ? qMax(0.0, fabs(hit.z - plane) - .05) : 0.0;
		};
		const double ha = rise(e.p1()), hb = rise(e.p2());
		if(qMax(ha, hb) < .3)
			continue;
		// Made face by face: an extrusion of the upright outline lays its
		// ends out in the plan, where the outline is a line, and they came
		// out empty, so the shaft was seen through.
		const AuPoint off(outward.x() * .3, outward.y() * .3, 0);
		const AuPoint c[4] = { AuPoint(e.p1().x(), e.p1().y(), plane), AuPoint(e.p2().x(), e.p2().y(), plane),
				AuPoint(e.p2().x(), e.p2().y(), plane + sgn * hb), AuPoint(e.p1().x(), e.p1().y(), plane + sgn * ha) };
		auto quad = [](const AuPoint& p0, const AuPoint& p1, const AuPoint& p2, const AuPoint& p3) {
			AuPoint n = (p1 - p0).Cross(p3 - p0);
			n.Unit();
			return AuScFaceQuad(AuScPoint(p0, 0, 0, n), AuScPoint(p1, 0, 1, n), AuScPoint(p2, 1, 1, n), AuScPoint(p3, 1, 0, n));
		};
		AuScFaceList slab;
		slab.AddFace(quad(c[0], c[1], c[2], c[3]));
		slab.AddFace(quad(c[0] + off, c[3] + off, c[2] + off, c[1] + off));
		for(int i = 0; i < 4; ++i)
		{
			const AuPoint& u = c[i];
			const AuPoint& v = c[(i + 1) % 4];
			slab.AddFace(quad(u, u + off, v + off, v));
		}
		OrientAsHull(slab);
		lining.AddFaces(slab);
	}
	if(!lining.isEmpty())
	{
		AuScHull liningPart;
		liningPart.AddFaces(lining);
		liningPart.SetGroupName("Frame");
		if(liningPart.IsValid())
			design.Parts().AddPart(liningPart);
	}
	return ok;
}

namespace
{
// Moller-Trumbore, both sides: how far along 'dir' the ray meets the
// triangle, or a negative number.
inline float RayTriangle(const QVector3D& from, const QVector3D& dir, const QVector3D& v0, const QVector3D& v1,
						 const QVector3D& v2)
{
	const QVector3D e1 = v1 - v0, e2 = v2 - v0;
	const QVector3D p = QVector3D::crossProduct(dir, e2);
	const float det = QVector3D::dotProduct(e1, p);
	if(qAbs(det) < 1e-12f)
		return -1.f;
	const float inv = 1.f / det;
	const QVector3D s = from - v0;
	const float u = QVector3D::dotProduct(s, p) * inv;
	if(u < -1e-5f || u > 1.f + 1e-5f)
		return -1.f;
	const QVector3D q = QVector3D::crossProduct(s, e1);
	const float v = QVector3D::dotProduct(dir, q) * inv;
	if(v < -1e-5f || u + v > 1.f + 1e-5f)
		return -1.f;
	return QVector3D::dotProduct(e2, q) * inv;
}

inline QVector3D V3(const AuPoint& p)
{
	return QVector3D(float(p.x), float(p.y), float(p.z));
}
}

int FirstTriangleHit(const AuScTriList& tris, const QVector3D& from, const QVector3D& dir, float* distance)
{
	int best = -1;
	float bestT = 1e30f;
	for(int i = 0; i < tris.size(); ++i)
	{
		const AuScTri& t = tris.at(i);
		const float d = RayTriangle(from, dir, V3(t.V0()), V3(t.V1()), V3(t.V2()));
		if(d > 1e-4f && d < bestT)
		{
			bestT = d;
			best = i;
		}
	}
	if(distance)
		*distance = bestT;
	return best;
}

int ApplyPaintStrokes(const TriPlan& plan, PlanHull& hull)
{
	if(plan.strokes.isEmpty() || hull.tris.isEmpty())
		return 0;
	const int n = hull.tris.size();
	hull.paint.resize(n);
	const QVector<int> own = hull.paint;		// What rubbing out goes back to.
	QVector<QVector3D> v(n * 3);
	for(int i = 0; i < n; ++i)
	{
		const AuScTri& t = hull.tris.at(i);
		v[i * 3] = V3(t.V0());
		v[i * 3 + 1] = V3(t.V1());
		v[i * 3 + 2] = V3(t.V2());
	}
	QVector<bool> touched(n, false);
	QVector<int> nearTris;
	for(const PlanStroke& stroke : plan.strokes)
	{
		if(stroke.paint >= plan.palette.size())
			continue;
		const float radius = float(qMax(0.05, stroke.size / 2));
		// The footprint is sampled about every twelfth of the brush (not
		// finer than a quarter foot): each sample paints one triangle.
		const float step = qMax(0.25f, radius * 2.f / 12.f);
		const int half = qMin(24, int(std::ceil(radius / step)));
		for(const PlanStamp& st : stroke.stamps)
		{
			QVector3D d = st.at - st.eye;
			const float reach = d.length();
			if(reach < 1e-3f)
				continue;
			d /= reach;
			QVector3D up = st.up - d * QVector3D::dotProduct(st.up, d);
			if(up.lengthSquared() < 1e-8f)
				up = qAbs(d.z()) < .9f ? QVector3D(0, 0, 1) - d * d.z() : QVector3D(1, 0, 0) - d * d.x();
			up.normalize();
			const QVector3D right = QVector3D::crossProduct(d, up);
			// Only the triangles whose corners, seen from the eye, come near
			// the footprint (or that reach behind the eye).
			nearTris.clear();
			const float margin = radius + step;
			for(int i = 0; i < n; ++i)
			{
				float minA = 1e30f, maxA = -1e30f, minB = 1e30f, maxB = -1e30f;
				bool behind = false, inFront = false;
				for(int c = 0; c < 3; ++c)
				{
					const QVector3D t = v.at(i * 3 + c) - st.eye;
					const float depth = QVector3D::dotProduct(t, d);
					if(depth <= 1e-3f)
					{
						behind = true;
						continue;
					}
					inFront = true;
					const float a = QVector3D::dotProduct(t, right) * reach / depth;
					const float b = QVector3D::dotProduct(t, up) * reach / depth;
					minA = qMin(minA, a);
					maxA = qMax(maxA, a);
					minB = qMin(minB, b);
					maxB = qMax(maxB, b);
				}
				if(!inFront)
					continue;
				if(behind || (maxA >= -margin && minA <= margin && maxB >= -margin && minB <= margin))
					nearTris << i;
			}
			if(nearTris.isEmpty())
				continue;
			auto paintIt = [&](int i) {
				hull.paint[i] = stroke.paint < 0 ? own.at(i) : stroke.paint;
				touched[i] = true;
			};
			// Every triangle whose middle is inside the footprint and is the
			// first thing seen there: so a big brush misses none between its
			// rays.
			for(int i : nearTris)
			{
				const QVector3D mid = (v.at(i * 3) + v.at(i * 3 + 1) + v.at(i * 3 + 2)) / 3.f;
				const QVector3D t = mid - st.eye;
				const float depth = QVector3D::dotProduct(t, d);
				if(depth <= 1e-3f)
					continue;
				const float a = QVector3D::dotProduct(t, right) * reach / depth;
				const float b = QVector3D::dotProduct(t, up) * reach / depth;
				if(stroke.square ? (qAbs(a) > radius || qAbs(b) > radius) : (a * a + b * b > radius * radius))
					continue;
				float own = RayTriangle(st.eye, t, v.at(i * 3), v.at(i * 3 + 1), v.at(i * 3 + 2));
				if(own <= 0)
					own = 1.f;
				bool hidden = false;
				for(int j : nearTris)
				{
					if(j == i)
						continue;
					const float h = RayTriangle(st.eye, t, v.at(j * 3), v.at(j * 3 + 1), v.at(j * 3 + 2));
					if(h > 1e-4f && h < own - 1e-3f)
					{
						hidden = true;
						break;
					}
				}
				if(!hidden)
					paintIt(i);
			}
			for(int ib = -half; ib <= half; ++ib)
				for(int ia = -half; ia <= half; ++ia)
				{
					float a = ia * step, b = ib * step;
					if(qAbs(a) > radius || qAbs(b) > radius)
					{
						// The edge of the brush itself, so a small brush still
						// reaches its rim.
						a = qBound(-radius, a, radius);
						b = qBound(-radius, b, radius);
					}
					if(!stroke.square && a * a + b * b > radius * radius * 1.0001f)
						continue;
					const QVector3D dir = (st.at + right * a + up * b) - st.eye;
					int hit = -1;
					float best = 1e30f;
					for(int i : nearTris)
					{
						const float t = RayTriangle(st.eye, dir, v.at(i * 3), v.at(i * 3 + 1), v.at(i * 3 + 2));
						if(t > 1e-4f && t < best)
						{
							best = t;
							hit = i;
						}
					}
					if(hit >= 0)
						paintIt(hit);
				}
		}
	}
	return int(std::count(touched.begin(), touched.end(), true));
}

AuScDesign* BuildPlanHullDesign(const TriPlan& plan, const PlanHull& hull)
{
	AuScDesign* design = NewPlanDesign(plan);
	if(!hull.tris.isEmpty())
	{
		AddPlanHullPart(*design, plan, hull);
		// So that the 3D view shows them (DesignPreview draws a marker).
		for(const PlanEmitter& e : plan.emitters)
			if(e.marking)
				AddHullMarking(*design, plan, hull.tris, e);
			else if(!e.weapon)
				AddContrailEmitter(*design, plan, hull.tris, e);
	}
	TurnToGameAxes(*design);
	return design;
}

quint32 PlanHullVolume(const TriPlan& plan, const PlanHull& hull)
{
	if(hull.tris.isEmpty())
		return 0;
	std::unique_ptr<AuScDesign> design(NewPlanDesign(plan));
	if(!AddPlanHullPart(*design, plan, hull))
		return 0;
	TurnToGameAxes(*design);
	return design->Parts().HullVolume();
}

double ShipHullLimitM3()
{
	return AuScDesign::MaxVolume();
}

HullLimitState HullLimitStateOf(double volumeM3)
{
	// The amber from 85%: measured against the built hulls (the estimate on a
	// model is within a few percent of what the build counts, see the test).
	const double limit = ShipHullLimitM3();
	return volumeM3 > limit ? HullLimitState::Over : volumeM3 >= 0.85 * limit ? HullLimitState::Close : HullLimitState::Fine;
}

double GameHullCountSeconds(double boxM3, double volumeM3)
{
	return 0.25e-6 * boxM3 + 0.35e-6 * volumeM3;
}

double HullBoxM3(const AuPoint& mn, const AuPoint& mx)
{
	return qMax(0.0, mx.x - mn.x) * qMax(0.0, mx.y - mn.y) * qMax(0.0, mx.z - mn.z) * CubicMetersPerCubicFoot();
}

QString PreviewFreezeText(double boxM3, double volumeM3)
{
	if(volumeM3 <= 0 || GameHullCountSeconds(boxM3, volumeM3) < 20)
		return QString();
	return QString("The game's Preview can freeze on a ship this big and then drop you out of the designer: it counts the "
				   "whole hull again first, and gives up on you after 30 seconds. Save in the game before trying it, "
				   "and test details on a small ship.");
}

double LongestLengthThatFits(double volumeM3, double lengthFeet)
{
	if(volumeM3 <= 0 || lengthFeet <= 0)
		return 0;
	return lengthFeet * std::cbrt(ShipHullLimitM3() / volumeM3);
}

QString HullLimitText(double volumeM3, double lengthFeet, bool metric, bool estimate)
{
	const QLocale english(QLocale::English);
	const double limit = ShipHullLimitM3();
	const int percent = qRound(volumeM3 * 100 / limit);
	QString text = QString("Hull volume %1%2 m\u00b3 \u2014 %3% of the game's limit of %4 m\u00b3.")
			.arg(estimate ? "about " : "").arg(english.toString(qint64(qRound64(volumeM3)))).arg(percent)
			.arg(english.toString(qint64(qRound64(limit))));
	const HullLimitState state = HullLimitStateOf(volumeM3);
	const double fits = LongestLengthThatFits(volumeM3, lengthFeet);
	const QString fitText = fits > 0 ? QString(" The longest that fits is about %1.")
			.arg(metric ? QString("%1 m").arg(qRound(fits * 0.3048)) : QString("%1 ft").arg(qRound(fits))) : QString();
	if(state == HullLimitState::Over)
		text += QString(" That is probably over the game's limit: the game will refuse it (\"Hull too big. Make the hull "
						"smaller.\").") + fitText;
	else if(state == HullLimitState::Close)
		text += QString(" That is close to the game's limit.") + fitText;
	return text;
}

bool LoadModelForVolume(const QString& fileName, AuScTriList& tris, QString& error)
{
	QFile file(fileName);
	if(QFileInfo(fileName).suffix().toLower() == "stl" && file.open(QFile::ReadOnly))
	{
		const QByteArray head = file.read(84);
		const quint32 count = head.size() == 84 ? quint32(quint8(head[80])) | quint32(quint8(head[81])) << 8
				| quint32(quint8(head[82])) << 16 | quint32(quint8(head[83])) << 24 : 0;
		if(count > 1000000 && file.size() == 84 + qint64(count) * 50)
		{
			// The extents first, for the grid.
			float lo[3] = { 1e30f, 1e30f, 1e30f }, hi[3] = { -1e30f, -1e30f, -1e30f };
			quint32 done = 0;
			while(done < count)
			{
				const quint32 now = qMin<quint32>(20000, count - done);
				const QByteArray buffer = file.read(qint64(now) * 50);
				if(buffer.size() != qint64(now) * 50)
					break;
				for(quint32 i = 0; i < now; ++i)
				{
					float f[12];
					memcpy(f, buffer.constData() + qint64(i) * 50, sizeof(f));
					for(int v = 1; v < 4; ++v)
						for(int a = 0; a < 3; ++a)
						{
							lo[a] = qMin(lo[a], f[v * 3 + a]);
							hi[a] = qMax(hi[a], f[v * 3 + a]);
						}
				}
				done += now;
			}
			file.close();
			const double longest = qMax(hi[0] - lo[0], qMax(hi[1] - lo[1], hi[2] - lo[2]));
			if(done == count && longest > 0)
			{
				int original = 0;
				double used = 0;
				const int streamed = ReadBinaryStlClustered(fileName, 1000000, 1200000, longest / 2000, tris, original, used, error);
				if(streamed < 0)
					return false;
				if(streamed > 0)
					return !tris.isEmpty();
			}
		}
	}
	if(!LoadMeshFile(fileName, tris, error))
		return false;
	if(tris.isEmpty())
	{
		error = QString("%1 has no triangles.").arg(fileName);
		return false;
	}
	return true;
}

quint32 ModelHullVolume(const AuScTriList& given, double scale)
{
	if(given.isEmpty() || scale <= 0)
		return 0;
	AuPoint mn, mx;
	MeshExtents(given, mn, mx);
	const AuScTriList thinned = given.size() > 1000000
			? ClusterMesh(given, qMax(mx.x - mn.x, qMax(mx.y - mn.y, mx.z - mn.z)) / 2000) : AuScTriList();
	const AuScTriList& tris = given.size() > 1000000 ? thinned : given;
	const AuPoint centre((mn.x + mx.x) / 2, (mn.y + mx.y) / 2, mn.z);
	AuScFaceList faceList;
	// One side of each triangle: the silhouette paints a face whichever way it
	// turns (both sides gave the same count to 0.02%, in twice the time).
	for(const AuScTri& t : tris)
	{
		const AuPoint a = (AuPoint(t.V0()) - centre) * scale, b = (AuPoint(t.V1()) - centre) * scale,
				c = (AuPoint(t.V2()) - centre) * scale;
		AuPoint n = (b - a).Cross(c - a);
		if(n.Length() < 1e-12)
			continue;
		n.Unit();
		faceList.AddFace(AuScFaceTri(AuScPoint(a, 0.f, 0.f, n), AuScPoint(b, 0.f, 0.f, n), AuScPoint(c, 0.f, 0.f, n)));
	}
	AuScHull part;
	part.AddFaces(faceList);
	AuScParts parts;
	if(!part.IsValid() || parts.AddPart(part) == 0)
		return 0;
	return parts.HullVolumeCounted();
}

// The inside of a model found slice by slice, which needs no closed surface.
//
// The model is cut into thin horizontal slabs. In each slab every square of
// a fine grid that a triangle of the model passes through is marked as
// surface; then the outside is flooded in from the edge of the grid, round
// the marks. What the flood cannot reach is inside. Models from the internet
// are mostly open panels laid against each other, which the closed-solid test
// throws away; here a gap only matters if the outside can flow through it
// sideways, and gaps narrower than 'seal' squares are closed off first (the
// marks are grown by that much for the flood, and the outside grown back
// after). A slab is flooded on its own, so a missing top or bottom does not
// matter at all. Every triangle is visited once, so a model of millions of
// faces needs no thinning.
class SliceSolid
{
public:
	// The grid covers mn to mx with squares of 'step' and slabs as thick.
	// Returns false when stopped.
	// 'progress' is told the phase (0 marking the faces, 1 flooding the
	// slices), how far it has got and how far it goes; false stops it.
	bool	Build(const AuScTriList& tris, const AuPoint& mn, const AuPoint& mx, double step, int seal,
			const std::function<bool(int phase, int done, int total)>& progress);
	bool	Inside(const AuPoint& p) const
	{
		const int ix = int(floor((p.x - m_origin.x) / m_step));
		const int iy = int(floor((p.y - m_origin.y) / m_step));
		const int iz = int(floor((p.z - m_origin.z) / m_step));
		if(ix < 0 || iy < 0 || iz < 0 || ix >= m_nx || iy >= m_ny || iz >= m_nz)
			return false;
		return m_cells[(qint64(iz) * m_ny + iy) * m_nx + ix] != CELL_OUT;
	}
	// Blocks that fill the model's inside, for "fill hollow models": every
	// square at least 'depth' squares in from the outside (the distance
	// counted along the grid's lines, the grid's own edge being outside),
	// grown by one square, so that they reach the model's own walls but stop
	// short of its outer surface (which lies within the outer squares). Runs
	// of squares joined into as few boxes as possible, as (low, high) corners.
	QVector<QPair<AuPoint, AuPoint> > FillBoxes(int depth) const;
	double	Step() const { return m_step; }
	// The box the grid covers.
	void	Extents(AuPoint& lo, AuPoint& hi) const
	{
		lo = m_origin;
		hi = m_origin + AuPoint(m_nx, m_ny, m_nz) * m_step;
	}
	qint64	SurfaceCells() const { return m_surface; }
	qint64	InsideCells() const { return m_inside; }

private:
	enum { CELL_OUT = 0, CELL_SURFACE = 1, CELL_IN = 2 };	// Not OUT, IN: the Windows headers define those as nothing.
	void	Mark(int iz, const QVector<QPointF>& polygon);
	void	Flood(int iz, int seal);

	AuPoint				m_origin;
	double				m_step = 1;
	int					m_nx = 0, m_ny = 0, m_nz = 0;
	QVector<quint8>		m_cells;
	qint64				m_surface = 0, m_inside = 0;
};

QVector<QPair<AuPoint, AuPoint> > SliceSolid::FillBoxes(int depth) const
{
	QVector<QPair<AuPoint, AuPoint> > boxes;
	const qint64 nx = m_nx, ny = m_ny, nz = m_nz;
	if(nx * ny * nz == 0)
		return boxes;
	auto at = [&](qint64 x, qint64 y, qint64 z) { return (z * ny + y) * nx + x; };
	// How far each square is from the outside: two passes over the grid
	// give the exact distance along its lines.
	QVector<quint8> dist(nx * ny * nz);
	for(qint64 i = 0; i < dist.size(); ++i)
		dist[i] = m_cells[i] == CELL_OUT ? 0 : 250;
	for(qint64 z = 0; z < nz; ++z)
		for(qint64 y = 0; y < ny; ++y)
			for(qint64 x = 0; x < nx; ++x)
			{
				quint8& d = dist[at(x, y, z)];
				if(x == 0 || y == 0 || z == 0)
					d = qMin<quint8>(d, 1);
				if(x > 0)
					d = qMin<quint8>(d, dist[at(x - 1, y, z)] + 1);
				if(y > 0)
					d = qMin<quint8>(d, dist[at(x, y - 1, z)] + 1);
				if(z > 0)
					d = qMin<quint8>(d, dist[at(x, y, z - 1)] + 1);
			}
	for(qint64 z = nz - 1; z >= 0; --z)
		for(qint64 y = ny - 1; y >= 0; --y)
			for(qint64 x = nx - 1; x >= 0; --x)
			{
				quint8& d = dist[at(x, y, z)];
				if(x == nx - 1 || y == ny - 1 || z == nz - 1)
					d = qMin<quint8>(d, 1);
				if(x < nx - 1)
					d = qMin<quint8>(d, dist[at(x + 1, y, z)] + 1);
				if(y < ny - 1)
					d = qMin<quint8>(d, dist[at(x, y + 1, z)] + 1);
				if(z < nz - 1)
					d = qMin<quint8>(d, dist[at(x, y, z + 1)] + 1);
			}
	auto deep = [&](qint64 x, qint64 y, qint64 z) {
		return x >= 0 && y >= 0 && z >= 0 && x < nx && y < ny && z < nz && dist[at(x, y, z)] >= depth;
	};
	auto plugged = [&](qint64 x, qint64 y, qint64 z) {
		return deep(x, y, z) || deep(x - 1, y, z) || deep(x + 1, y, z) || deep(x, y - 1, z) || deep(x, y + 1, z)
				|| deep(x, y, z - 1) || deep(x, y, z + 1);
	};
	// Runs along x, joined across y (rows with the same run), then across z.
	struct Box { int x0, x1, y0, y1, z0, z1; };
	QVector<Box> open;		// Boxes whose last layer is the previous z.
	QHash<quint64, int> openAt;
	auto keyOf = [](int x0, int x1, int y0, int y1) {
		return (quint64(quint16(x0)) << 48) | (quint64(quint16(x1)) << 32) | (quint64(quint16(y0)) << 16) | quint64(quint16(y1));
	};
	QVector<Box> done;
	QVector<Box> layer;
	for(qint64 z = 0; z < nz; ++z)
	{
		layer.clear();
		QHash<quint64, int> rowOpen;		// Run (x0, x1) -> its box in 'layer'.
		for(qint64 y = 0; y < ny; ++y)
		{
			QHash<quint64, int> now;
			for(qint64 x = 0; x < nx;)
			{
				if(!plugged(x, y, z))
				{
					++x;
					continue;
				}
				const qint64 x0 = x;
				while(x < nx && plugged(x, y, z))
					++x;
				const quint64 key = (quint64(x0) << 32) | quint64(x);
				auto it = rowOpen.constFind(key);
				if(it != rowOpen.constEnd())
				{
					layer[it.value()].y1 = int(y) + 1;
					now.insert(key, it.value());
				}
				else
				{
					layer << Box{ int(x0), int(x), int(y), int(y) + 1, int(z), int(z) + 1 };
					now.insert(key, layer.size() - 1);
				}
			}
			rowOpen = now;
		}
		// Across z: the same footprint as a box that ended at the layer below.
		QHash<quint64, int> nextOpen;
		for(const Box& b : layer)
		{
			const quint64 key = keyOf(b.x0, b.x1, b.y0, b.y1);
			auto it = openAt.constFind(key);
			if(it != openAt.constEnd() && open[it.value()].z1 == int(z))
			{
				open[it.value()].z1 = int(z) + 1;
				nextOpen.insert(key, it.value());
			}
			else
			{
				open << b;
				nextOpen.insert(key, open.size() - 1);
			}
		}
		openAt = nextOpen;
	}
	done = open;
	for(const Box& b : done)
		boxes << qMakePair(m_origin + AuPoint(b.x0, b.y0, b.z0) * m_step, m_origin + AuPoint(b.x1, b.y1, b.z1) * m_step);
	return boxes;
}

// Marks every square of slab 'iz' that the convex polygon (a triangle cut to
// the slab, seen from above; it may have collapsed to a segment or a point)
// touches. Each row of squares takes the x range of the polygon's edges
// inside the row's strip, which is exact for a convex polygon.
void SliceSolid::Mark(int iz, const QVector<QPointF>& polygon)
{
	if(polygon.isEmpty())
		return;
	double ylo = polygon[0].y(), yhi = ylo;
	for(const QPointF& p : polygon)
	{
		ylo = qMin(ylo, p.y());
		yhi = qMax(yhi, p.y());
	}
	const int r0 = qMax(0, int(floor((ylo - m_origin.y) / m_step)));
	const int r1 = qMin(m_ny - 1, int(floor((yhi - m_origin.y) / m_step)));
	quint8* slab = m_cells.data() + qint64(iz) * m_ny * m_nx;
	for(int iy = r0; iy <= r1; ++iy)
	{
		const double y0 = m_origin.y + iy * m_step, y1 = y0 + m_step;
		double xlo = 1e300, xhi = -1e300;
		auto take = [&](double x) { xlo = qMin(xlo, x); xhi = qMax(xhi, x); };
		for(int i = 0; i < polygon.size(); ++i)
		{
			const QPointF& a = polygon[i];
			const QPointF& b = polygon[(i + 1) % polygon.size()];
			if(a.y() >= y0 && a.y() <= y1)
				take(a.x());
			const double dy = b.y() - a.y();
			if(fabs(dy) < 1e-12)
				continue;
			for(double yy : { y0, y1 })
			{
				const double t = (yy - a.y()) / dy;
				if(t > 0 && t < 1)
					take(a.x() + (b.x() - a.x()) * t);
			}
		}
		if(xlo > xhi)
			continue;
		const int c0 = qMax(0, int(floor((xlo - m_origin.x) / m_step)));
		const int c1 = qMin(m_nx - 1, int(floor((xhi - m_origin.x) / m_step)));
		quint8* row = slab + qint64(iy) * m_nx;
		for(int ix = c0; ix <= c1; ++ix)
			row[ix] = CELL_SURFACE;
	}
}

// Floods the outside of slab 'iz' in from the edge of the grid; every square
// it does not reach and that is not surface becomes inside.
void SliceSolid::Flood(int iz, int seal)
{
	const int nx = m_nx, ny = m_ny;
	quint8* slab = m_cells.data() + qint64(iz) * ny * nx;
	// Grows a mask by 'r' squares (a square of 2r+1 round each), a row pass
	// and a column pass.
	auto grow = [nx, ny](QVector<quint8>& mask, int r) {
		if(r <= 0)
			return;
		QVector<quint8> rows(mask.size(), 0);
		for(int y = 0; y < ny; ++y)
		{
			const quint8* in = mask.constData() + qint64(y) * nx;
			quint8* out = rows.data() + qint64(y) * nx;
			int last = -1000000;
			for(int x = 0; x < nx; ++x)		// Distance to the last mark on the left...
			{
				if(in[x])
					last = x;
				if(x - last <= r)
					out[x] = 1;
			}
			last = 1000000;
			for(int x = nx - 1; x >= 0; --x)	// ...and on the right.
			{
				if(in[x])
					last = x;
				if(last - x <= r)
					out[x] = 1;
			}
		}
		for(int x = 0; x < nx; ++x)
		{
			int last = -1000000;
			for(int y = 0; y < ny; ++y)
			{
				if(rows[qint64(y) * nx + x])
					last = y;
				if(y - last <= r)
					mask[qint64(y) * nx + x] = 1;
			}
			last = 1000000;
			for(int y = ny - 1; y >= 0; --y)
			{
				if(rows[qint64(y) * nx + x])
					last = y;
				if(last - y <= r)
					mask[qint64(y) * nx + x] = 1;
			}
		}
	};
	QVector<quint8> wall(nx * ny);
	for(int i = 0; i < nx * ny; ++i)
		wall[i] = slab[i] == CELL_SURFACE;
	grow(wall, seal);
	// The flood, from every square on the edge of the grid (which is kept
	// clear of the model by the padding in Build).
	QVector<quint8> outside(nx * ny, 0);
	QVector<int> queue;
	queue.reserve(nx * ny / 4);
	auto push = [&](int x, int y) {
		const int i = y * nx + x;
		if(!wall[i] && !outside[i])
		{
			outside[i] = 1;
			queue << i;
		}
	};
	for(int x = 0; x < nx; ++x)
	{
		push(x, 0);
		push(x, ny - 1);
	}
	for(int y = 0; y < ny; ++y)
	{
		push(0, y);
		push(nx - 1, y);
	}
	for(int q = 0; q < queue.size(); ++q)
	{
		const int x = queue[q] % nx, y = queue[q] / nx;
		if(x > 0)		push(x - 1, y);
		if(x < nx - 1)	push(x + 1, y);
		if(y > 0)		push(x, y - 1);
		if(y < ny - 1)	push(x, y + 1);
	}
	// The outside grown back by the seal, so the sealing only closes gaps and
	// does not thicken the model.
	grow(outside, seal);
	for(int i = 0; i < nx * ny; ++i)
	{
		if(slab[i] == CELL_SURFACE)
			++m_surface;
		else if(!outside[i])
		{
			slab[i] = CELL_IN;
			++m_inside;
		}
	}
}

bool SliceSolid::Build(const AuScTriList& tris, const AuPoint& mn, const AuPoint& mx, double step, int seal,
		const std::function<bool(int phase, int done, int total)>& progress)
{
	// A margin round the model, so that the flood can go all the way round it.
	const int pad = seal + 2;
	m_step = step;
	m_origin = AuPoint(mn.x - pad * step, mn.y - pad * step, mn.z);
	m_nx = int(ceil((mx.x - mn.x) / step)) + 2 * pad;
	m_ny = int(ceil((mx.y - mn.y) / step)) + 2 * pad;
	m_nz = qMax(1, int(ceil((mx.z - mn.z) / step)));
	m_cells.fill(CELL_OUT, qint64(m_nx) * m_ny * m_nz);
	m_surface = m_inside = 0;

	// Each triangle is cut to every slab it crosses: the part of it between
	// the slab's floor and ceiling, seen from above.
	auto clip = [](const QVector<AuPoint>& in, double z, bool keepAbove) {
		QVector<AuPoint> out;
		for(int i = 0; i < in.size(); ++i)
		{
			const AuPoint& a = in[i];
			const AuPoint& b = in[(i + 1) % in.size()];
			const bool aIn = keepAbove ? a.z >= z : a.z <= z;
			const bool bIn = keepAbove ? b.z >= z : b.z <= z;
			if(aIn)
				out << a;
			if(aIn != bIn)
			{
				const double t = (z - a.z) / (b.z - a.z);
				out << a + (b - a) * t;
			}
		}
		return out;
	};
	for(int n = 0; n < tris.size(); ++n)
	{
		if(n % qMax(2000, int(tris.size() / 100)) == 0 && progress && !progress(0, n, tris.size()))
			return false;
		const AuScTri& t = tris.at(n);
		const QVector<AuPoint> corners = { AuPoint(t.V0()), AuPoint(t.V1()), AuPoint(t.V2()) };
		const double zlo = qMin(corners[0].z, qMin(corners[1].z, corners[2].z));
		const double zhi = qMax(corners[0].z, qMax(corners[1].z, corners[2].z));
		const int k0 = qMax(0, int(floor((zlo - m_origin.z) / step)));
		const int k1 = qMin(m_nz - 1, int(floor((zhi - m_origin.z) / step)));
		for(int k = k0; k <= k1; ++k)
		{
			const double z0 = m_origin.z + k * step, z1 = z0 + step;
			QVector<AuPoint> part = corners;
			if(zlo < z0)
				part = clip(part, z0, true);
			if(zhi > z1 && !part.isEmpty())
				part = clip(part, z1, false);
			QVector<QPointF> flat;
			for(const AuPoint& p : part)
				flat << QPointF(p.x, p.y);
			Mark(k, flat);
		}
	}
	for(int k = 0; k < m_nz; ++k)
	{
		if(k % 64 == 0 && progress && !progress(1, k, m_nz))
			return false;
		Flood(k, seal);
	}
	return true;
}

// Turns, moves and scales a model's triangles the way PlanFromModel placed
// it (TriPlan::model).
static void PlaceModel(AuScTriList& tris, const PlanModel& model)
{
	auto transform = [&tris](const AuMatrix4x4& m) {
		AuScTriList turned;
		turned.reserve(tris.size());
		for(const AuScTri& t : tris)
		{
			const AuPoint a = m.Project(AuPoint(t.V0())), b = m.Project(AuPoint(t.V1())), c = m.Project(AuPoint(t.V2()));
			AuPoint n = (b - a).Cross(c - a);
			n = n.Length() > 1e-12 ? n / n.Length() : AuPoint(0, 0, 1);
			turned.append(AuScTri(AuScPoint(a, 0.f, 0.f, n), AuScPoint(b, 0.f, 0.f, n), AuScPoint(c, 0.f, 0.f, n)));
		}
		tris = turned;
	};
	if(model.yUp)
	{
		AuMatrix4x4 up;
		up.RotateX(PI / 2);
		transform(up);
	}
	AuMatrix4x4 m;
	if(model.turn)
		m.RotateZ(PI / 2);
	if(model.flip)
		m.RotateZ(PI);
	transform(m);
	const AuPoint centre(model.centre[0], model.centre[1], model.centre[2]);
	AuScTriList placed;
	placed.reserve(tris.size());
	// Flipped with the plan after (TriPlan::Flip): mirrored about the grid's
	// centre, and z about half the decks' height.
	auto flip = [&model](AuPoint p) {
		if(model.mirrorX) p.x = -p.x;
		if(model.mirrorY) p.y = -p.y;
		if(model.mirrorZ) p.z = model.height - p.z;
		// Then turned with the plan (TriPlan::Rotate): clockwise seen from
		// above takes +x to -y.
		for(int q = 0; q < model.quarterTurns % 4; ++q)
			p = AuPoint(p.y, -p.x, p.z);
		return p;
	};
	for(const AuScTri& t : tris)
	{
		const AuPoint a = flip((AuPoint(t.V0()) - centre) * model.scale);
		const AuPoint b = flip((AuPoint(t.V1()) - centre) * model.scale);
		const AuPoint c = flip((AuPoint(t.V2()) - centre) * model.scale);
		AuPoint n = (b - a).Cross(c - a);
		n = n.Length() > 1e-12 ? n / n.Length() : AuPoint(0, 0, 1);
		placed.append(AuScTri(AuScPoint(a, 0.f, 0.f, n), AuScPoint(b, 0.f, 0.f, n), AuScPoint(c, 0.f, 0.f, n)));
	}
	tris = placed;
}

// The sliced solids of models, by file and placement: the import leaves its
// own here, so that the designer does not read the model again for the hull
// (a big model takes a minute to read).
static QString ModelKey(const PlanModel& model, double cellFeet)
{
	return QString("%1|%2%3%4%11%12%13:%14|%5,%6,%7|%8|%9|%10").arg(QFileInfo(model.file).absoluteFilePath())
			.arg(model.yUp).arg(model.turn).arg(model.flip)
			.arg(model.centre[0], 0, 'g', 12).arg(model.centre[1], 0, 'g', 12).arg(model.centre[2], 0, 'g', 12)
			.arg(model.scale, 0, 'g', 12).arg(model.sealFeet).arg(cellFeet)
			.arg(model.mirrorX).arg(model.mirrorY).arg(model.mirrorZ).arg(model.height, 0, 'g', 12)
			+ (model.quarterTurns ? QString("|q%1").arg(model.quarterTurns) : QString());
}
// The model caches are shared by the designer's background work and its
// own thread, so they are used one at a time.
static QMutex& ModelCacheLock()
{
	static QMutex lock(QMutex::Recursive);
	return lock;
}

static QHash<QString, std::shared_ptr<SliceSolid> >& ModelSolids()
{
	static QHash<QString, std::shared_ptr<SliceSolid> > solids;
	return solids;
}

// The grid of the slices for a model of this size: an eighth of a cell,
// coarser only for a model too big for 150 million squares.
static double SliceStep(const AuPoint& mn, const AuPoint& mx, double cellFeet)
{
	double fine = cellFeet / 8;
	const AuPoint size = mx - mn;
	const double cells = (size.x / fine + 8) * (size.y / fine + 8) * (size.z / fine + 1);
	if(cells > 1.5e8)
		fine *= pow(cells / 1.5e8, 1.0 / 3);
	return fine;
}

// SHIPGEN_DUMP_HULL=<prefix>: the hull at each stage of BuildPlanHull as
// <prefix>-<stage>.obj, for looking at it in a viewer (debugging only).
static void DumpHull(const IndexedMesh& mesh, const char* stage)
{
	const QByteArray prefix = qgetenv("SHIPGEN_DUMP_HULL");
	if(prefix.isEmpty())
		return;
	QFile file(QString::fromLocal8Bit(prefix) + "-" + stage + ".obj");
	if(!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
		return;
	QTextStream out(&file);
	for(const AuPoint& p : mesh.v)
		out << "v " << p.x << " " << p.y << " " << p.z << "\n";
	int paint = -2;
	for(int i = 0; i < mesh.f.size(); i += 3)
	{
		// The face's palette entry, as a material name.
		const int p = i / 3 < mesh.paint.size() ? mesh.paint[i / 3] : -1;
		if(p != paint)
			out << "usemtl paint" << (paint = p) << "\n";
		out << "f " << mesh.f[i] + 1 << " " << mesh.f[i + 1] + 1 << " " << mesh.f[i + 2] + 1 << "\n";
	}
}

// The sliced solid of a plan's model: from the cache, or read and sliced.
// The model's triangles where the plan puts them, by the same key.
static QHash<QString, std::shared_ptr<AuScTriList> >& ModelTris()
{
	static QHash<QString, std::shared_ptr<AuScTriList> > tris;
	return tris;
}

// A model of more than this many faces (a scan, or a model made for printing:
// the Shadow battlecrab's 9.3 million) is thinned when it is read, to about
// a million (a binary stl is clustered as it is read, never held whole): the
// slicing and the hull never see that detail, and holding the faces took 6
// GB (14 December 2026). Thinned to 400,000 the hull came out 19% fuller;
// at a million, 2%.
static const int kThinAbove = 1000000;
static const int kThinTo = 1200000;

// The faces above which a model is thinned: kThinAbove, or what the
// SHIPGEN_THIN_ABOVE environment variable says (to try it on a small model).
static int ThinTo()
{
	bool ok = false;
	const int to = qgetenv("SHIPGEN_THIN_TO").toInt(&ok);
	return ok && to > 0 ? to : kThinTo;
}
static int ThinAbove()
{
	bool ok = false;
	const int above = qgetenv("SHIPGEN_THIN_ABOVE").toInt(&ok);
	return ok && above > 0 ? above : kThinAbove;
}

// 'tris' (as read, before PlaceModel) thinned by clustering, its corners
// snapped onto a grid. The grid starts at a sixteenth of a cell, half the
// slicing's cube (so the surface moves by less than one cube), and grows
// until the faces come within kThinTo. 'usedTolerance' gets the grid.
static void ThinHugeModel(AuScTriList& tris, const PlanModel& model, double cellFeet, double& usedTolerance)
{
	const double scale = qMax(1e-9, qAbs(model.scale));
	double tolerance = cellFeet / 16 / scale;
	AuScTriList thinned = ClusterMesh(tris, tolerance);
	for(int round = 0; round < 6 && thinned.size() > ThinTo(); ++round)
	{
		tolerance *= qSqrt(double(thinned.size()) / (ThinTo() * 0.75)) * 1.02;
		thinned = ClusterMesh(tris, tolerance);
	}
	tris = thinned;
	usedTolerance = tolerance;
}

// What the build report says about a thinned model, by ModelKey.
static QHash<QString, QString>& ModelThinNotes()
{
	static QHash<QString, QString> notes;
	return notes;
}
// The faces a model had before it was thinned, by ModelKey.
static QHash<QString, int>& ModelOriginalFaces()
{
	static QHash<QString, int> faces;
	return faces;
}

// The model read and thinned if it is huge, but not yet placed. A binary
// stl is clustered as it is read, so that its faces are never all held.
static bool LoadModelForPlan(const TriPlan& plan, AuScTriList& tris, QString& error)
{
	const int above = ThinAbove();
	int original = 0;
	double used = 0;
	const double scale = qMax(1e-9, qAbs(plan.model.scale));
	const int streamed = ReadBinaryStlClustered(plan.model.file, above, ThinTo(), plan.cellFeet / 16 / scale, tris, original, used,
			error);
	if(streamed < 0)
		return false;
	if(streamed == 0)
	{
		if(!LoadMeshFile(plan.model.file, tris, error))
			return false;
		original = tris.size();
		if(original > above)
			ThinHugeModel(tris, plan.model, plan.cellFeet, used);
	}
	if(original > above)
	{
		const QString key = ModelKey(plan.model, plan.cellFeet);
		ModelOriginalFaces().insert(key, original);
		ModelThinNotes().insert(key, QString("The model %1 has %2 faces, more than %3: it was simplified to %4 faces before "
											 "the hull was built (corners snapped onto a grid of %5 ft), which the hull "
											 "does not show.")
				.arg(QFileInfo(plan.model.file).fileName()).arg(original).arg(above).arg(tris.size())
				.arg(used * scale, 0, 'f', 2));
	}
	return true;
}

static std::shared_ptr<SliceSolid> ModelSolidFor(const TriPlan& plan, QString& error,
		const PlanProgress& progress = PlanProgress())
{
	QMutexLocker locked(&ModelCacheLock());
	const QString key = ModelKey(plan.model, plan.cellFeet);
	if(ModelSolids().contains(key))
		return ModelSolids().value(key);
	const QString name = QFileInfo(plan.model.file).fileName();
	if(progress)
		progress(QString("Reading the model %1").arg(name), 0, 0);
	AuScTriList tris;
	if(!LoadModelForPlan(plan, tris, error))
		return std::shared_ptr<SliceSolid>();
	PlaceModel(tris, plan.model);
	AuPoint mn, mx;
	MeshExtents(tris, mn, mx);
	const double fine = SliceStep(mn, mx, plan.cellFeet);
	std::shared_ptr<SliceSolid> solid = std::make_shared<SliceSolid>();
	solid->Build(tris, mn, mx, fine, qMax(0, int(ceil(plan.model.sealFeet / fine / 2 - 1e-9))),
			[&](int phase, int done, int total) {
				if(progress)
					progress(phase == 0 ? QString("Slicing %1: %2 of %3 faces").arg(name).arg(done).arg(total)
							: QString("Finding the inside of the slices: %1 of %2").arg(done).arg(total), done, total);
				return true;
			});
	ModelSolids().insert(key, solid);
	ModelTris().insert(key, std::make_shared<AuScTriList>(tris));
	return solid;
}

// The model's triangles where the plan puts them (loaded again when only the
// solid was kept, as PlanFromModel keeps it).
static std::shared_ptr<AuScTriList> ModelTrisFor(const TriPlan& plan)
{
	QMutexLocker locked(&ModelCacheLock());
	const QString key = ModelKey(plan.model, plan.cellFeet);
	if(ModelTris().contains(key))
		return ModelTris().value(key);
	AuScTriList tris;
	QString error;
	if(!LoadModelForPlan(plan, tris, error))
		return std::shared_ptr<AuScTriList>();
	PlaceModel(tris, plan.model);
	std::shared_ptr<AuScTriList> shared = std::make_shared<AuScTriList>(tris);
	ModelTris().insert(key, shared);
	return shared;
}

// The hull of a plan made from a model (since 31 October 2026, smooth): the
// model's sliced solid together with the rooms grown by the skin (so a room
// drawn out past the model still has its wall), on a grid of cubes a quarter
// of a cell across. Hull triangles drawn or rubbed out do not change it;
// unticking the model as the hull goes back to the drawing.
//
// The cubes' own surface steps (the first version used it, and the shaping
// after could only round the steps into jagged facets: the user's Omega
// destroyer). Instead the grid is blurred a little ([1 2 1] each way), the
// cubes over the half level make the surface, and its corners are moved onto
// the level (surface nets), which keeps the cube surface's square faces (and
// so its closedness) without the steps. Marching tetrahedra, tried first,
// left so many slivers that the simplifying could not get far (the Cyclops
// stopped at 16,674 faces). Slopes come out smooth; edges are rounded by about a cube; parts thinner than about two
// cubes (antennas) go. Each face takes the paint of the plan triangle it
// covers.
//
// Tried and left out: drawing each point onto the nearest point of the
// model's own triangles. Point by point it followed every little detail of
// the model, smaller than the cubes, and the hull came out crumpled; with the
// moves averaged over the neighbours it was still noisier than without.
// The point nearest to all the planes (point, normal) round a corner of the
// cubes, a little drawn to their middle for the directions the planes leave
// free, and kept within 'lim' of the corner on each axis (dual contouring).
static AuPoint CornerOnPlanes(const QVector<AuPoint>& pts, const QVector<AuPoint>& normals, const AuPoint& corner, double lim)
{
	double A[3][3] = { { 0 } }, b[3] = { 0, 0, 0 };
	AuPoint mass(0, 0, 0);
	for(int i = 0; i < pts.size(); ++i)
	{
		const AuPoint& n = normals[i];
		const double nv[3] = { n.x, n.y, n.z };
		const double np = n.Dot(pts[i]);
		for(int r = 0; r < 3; ++r)
		{
			for(int q = 0; q < 3; ++q)
				A[r][q] += nv[r] * nv[q];
			b[r] += nv[r] * np;
		}
		mass = mass + pts[i];
	}
	if(pts.isEmpty())
		return corner;
	mass = mass / pts.size();
	const double lambda = 0.05, mv[3] = { mass.x, mass.y, mass.z };
	for(int r = 0; r < 3; ++r)
	{
		A[r][r] += lambda;
		b[r] += lambda * mv[r];
	}
	auto det3 = [](const double m[3][3]) {
		return m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1]) - m[0][1] * (m[1][0] * m[2][2] - m[1][2] * m[2][0])
				+ m[0][2] * (m[1][0] * m[2][1] - m[1][1] * m[2][0]);
	};
	const double det = det3(A);
	AuPoint x = mass;
	if(fabs(det) > 1e-12)
	{
		double sol[3];
		for(int col = 0; col < 3; ++col)
		{
			double m[3][3];
			for(int r = 0; r < 3; ++r)
				for(int q = 0; q < 3; ++q)
					m[r][q] = q == col ? b[r] : A[r][q];
			sol[col] = det3(m) / det;
		}
		x = AuPoint(sol[0], sol[1], sol[2]);
	}
	return AuPoint(qBound(corner.x - lim, x.x, corner.x + lim), qBound(corner.y - lim, x.y, corner.y + lim),
				   qBound(corner.z - lim, x.z, corner.z + lim));
}

// With 'tris' (the model's own triangles, where the plan puts them) the hull
// keeps the model's edges sharp and its flat faces flat: the grid is not
// blurred, and every corner is put where the planes round it meet, the
// model's own planes where the surface is the model's, the rooms' walls
// where it is theirs (dual contouring, as AngularHullMesh). Without, as
// below (smooth).
// The paint for a point of a hull surface made from a field (the model as
// the hull, or the angular hull). The surface lies round the drawn hull
// triangles, partly in triangles next to them that are not hull and cannot
// be painted (the skin, a deck's top just over the deck line, model parts the
// grid missed, the grid's edge): those take the paint of the nearest hull
// triangle, looking straight out along x, y and z first (so a colour edge
// carries straight on), then round the deck. Base coat when none is near.
static int HullPaintNear(const TriPlan& plan, const AuPoint& p, double reach)
{
	const QPointF c0 = plan.Corner(0, 0);
	const double cell = plan.cellFeet;
	auto triAt = [&](const AuPoint& q) {
		const int cx = qBound(0, int(floor((q.x - c0.x()) / cell)), plan.Width() - 1);
		const int cy = qBound(0, int(floor((q.y - c0.y()) / cell)), plan.Depth() - 1);
		const int d = qBound(0, int(floor(q.z / plan.deckFeet)), plan.Decks() - 1);
		const QPointF c = plan.CellCentre(cx, cy);
		const double dx = q.x - c.x(), dy = q.y - c.y();
		return TriRef(d, cx, cy, fabs(dx) >= fabs(dy) ? (dx > 0 ? TRI_E : TRI_W) : (dy > 0 ? TRI_N : TRI_S));
	};
	const TriRef here = triAt(p);
	if(plan.Hull(here))
		return plan.Paint(here);
	const double step = cell / 4;
	static const double dirs[6][3] = { { 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 } };
	// First only as far as the skin: the hull's own wall, so a wall standing
	// on a step keeps its deck's colour, not the step's.
	const double skin = qMax(step, reach - cell);
	double r = step;
	for(; r <= skin + 1e-9; r += step)
		for(const auto& dir : dirs)
		{
			const TriRef t = triAt(p + AuPoint(dir[0], dir[1], dir[2]) * r);
			if(plan.Hull(t))
				return plan.Paint(t);
		}
	// Then straight down when nothing is above (a roof, which on a model can
	// rise most of a deck over the deck it covers), or straight up when
	// nothing is below (a keel): the colour drawn in that column, as it is
	// seen from above or below. Looking sideways first took the colour of a
	// higher deck next to it (the outer strokes of a letter painted on a roof
	// came out in the hull colour).
	{
		int below = -1, above = -1;
		for(int d = here.deck - 1; d >= 0 && below < 0; --d)
			if(plan.Hull(TriRef(d, here.cx, here.cy, here.k)))
				below = d;
		for(int d = here.deck + 1; d < plan.Decks() && above < 0; ++d)
			if(plan.Hull(TriRef(d, here.cx, here.cy, here.k)))
				above = d;
		if(below >= 0 && above < 0)
			return plan.Paint(TriRef(below, here.cx, here.cy, here.k));
		if(above >= 0 && below < 0)
			return plan.Paint(TriRef(above, here.cx, here.cy, here.k));
	}
	for(; r <= reach + 1e-9; r += step)
		for(const auto& dir : dirs)
		{
			const TriRef t = triAt(p + AuPoint(dir[0], dir[1], dir[2]) * r);
			if(plan.Hull(t))
				return plan.Paint(t);
		}
	// Round the deck, nearest triangle centre first, up to two cells out.
	int best = 0;
	double bestDist = 1e30;
	for(int cy = here.cy - 2; cy <= here.cy + 2; ++cy)
		for(int cx = here.cx - 2; cx <= here.cx + 2; ++cx)
			for(int k = 0; k < 4; ++k)
			{
				const TriRef t(here.deck, cx, cy, k);
				if(!plan.Valid(t) || !plan.Hull(t))
					continue;
				const QPointF c = plan.TriCentre(t);
				const double dist = (c.x() - p.x) * (c.x() - p.x) + (c.y() - p.y) * (c.y() - p.y);
				if(dist < bestDist)
				{
					bestDist = dist;
					best = plan.Paint(t);
				}
			}
	return best;
}

// Cuts a closed mesh along a plane (a point and a normal), only where 'within'
// says the cut point is wanted. Each edge is cut once, the new vertex shared
// by the faces on both sides, so the mesh stays closed. The pieces keep their
// face's paint. Returns the faces made.
static int SplitMesh(IndexedMesh& mesh, const AuPoint& at, const AuPoint& normal,
		const std::function<bool(const AuPoint&)>& within)
{
	const double eps = 1e-6;
	QVector<double> side(mesh.v.size());
	for(int i = 0; i < mesh.v.size(); ++i)
		side[i] = (mesh.v[i] - at).Dot(normal);
	QHash<qint64, int> cutAt;		// Edge (lower, higher vertex) -> new vertex, or -1.
	auto cut = [&](int a, int b) -> int {
		if(!((side[a] > eps && side[b] < -eps) || (side[a] < -eps && side[b] > eps)))
			return -1;
		const qint64 key = qint64(qMin(a, b)) * 0x7fffffff + qMax(a, b);
		auto it = cutAt.find(key);
		if(it != cutAt.end())
			return it.value();
		const double u = side[a] / (side[a] - side[b]);
		const AuPoint m = mesh.v[a] + (mesh.v[b] - mesh.v[a]) * u;
		int id = -1;
		if(within(m))
		{
			id = mesh.v.size();
			mesh.v << m;
			side << 0.0;
		}
		cutAt.insert(key, id);
		return id;
	};
	QVector<int> f;
	QVector<int> paint;
	f.reserve(mesh.f.size());
	paint.reserve(mesh.paint.size());
	int made = 0;
	auto face = [&](int a, int b, int c, int pt) {
		f << a << b << c;
		paint << pt;
	};
	for(int fi = 0; fi < mesh.Faces(); ++fi)
	{
		const int v[3] = { mesh.f[fi*3], mesh.f[fi*3 + 1], mesh.f[fi*3 + 2] };
		const int pt = mesh.paint[fi];
		int m[3];
		int count = 0;
		for(int e = 0; e < 3; ++e)
		{
			m[e] = cut(v[e], v[(e + 1) % 3]);
			if(m[e] >= 0)
				++count;
		}
		if(count == 0)
			face(v[0], v[1], v[2], pt);
		else if(count == 1)
		{
			const int e = m[0] >= 0 ? 0 : m[1] >= 0 ? 1 : 2;
			const int a = v[e], b = v[(e + 1) % 3], c = v[(e + 2) % 3];
			face(a, m[e], c, pt);
			face(m[e], b, c, pt);
			++made;
		}
		else
		{
			// Two edges cut: the corner between them is cut off, the rest is a
			// quadrangle made of two faces.
			const int lone = m[0] < 0 ? 2 : m[1] < 0 ? 0 : 1;	// The vertex the two cut edges share.
			const int a = v[lone], b = v[(lone + 1) % 3], c = v[(lone + 2) % 3];
			const int mab = m[lone], mca = m[(lone + 2) % 3];
			face(a, mab, mca, pt);
			face(mab, b, c, pt);
			face(mab, c, mca, pt);
			made += 2;
		}
	}
	mesh.f = f;
	mesh.paint = paint;
	return made;
}

// Livery colours (PlanPaint::livery) on a hull from a field: the hull is cut
// along the drawn outline of each, upright on the edges between a livery
// triangle and a hull triangle of another colour on its deck, level between
// decks; then the faces near the outline take their paint from their own
// middle (HullPaintNear), so the colour edge is where it was drawn. The cuts
// reach a little past each edge, over the skin round the drawn hull, where
// the paint carries straight on. Returns the number of cuts.
// everywhere: every face is painted again so (a model's own faces are big,
// and a piece cut off one far across the cut kept the whole face's colour).
static int CutLiveries(IndexedMesh& mesh, const TriPlan& plan, double reach, bool everywhere = false)
{
	auto livery = [&](int paint) { return paint >= 0 && paint < plan.palette.size() && plan.palette.at(paint).livery; };
	bool any = false;
	for(const PlanPaint& p : plan.palette)
		any = any || p.livery;
	if(!any)
		return 0;
	struct Box { AuPoint lo, hi; };
	QList<Box> nearBoxes;
	QHash<qint64, QPair<double, double> > liveryCells;		// Cell (cy * width + cx): the heights it covers.
	int cuts = 0;
	QSet<QString> done;
	for(int d = 0; d < plan.Decks(); ++d)
	{
		const double z0 = d * plan.deckFeet, z1 = (d + 1) * plan.deckFeet;
		for(int cy = 0; cy < plan.Depth(); ++cy)
			for(int cx = 0; cx < plan.Width(); ++cx)
				for(int k = 0; k < 4; ++k)
				{
					const TriRef t(d, cx, cy, k);
					if(!plan.Hull(t))
						continue;
					const int paint = plan.Paint(t);
					QPointF c[3];
					plan.TriCorners(t, c);
					if(livery(paint))
					{
						// Every face over a livery triangle is painted again
						// below, not only those next to a cut: the sliver
						// pass before merged faces across the stroke, and a
						// piece far from the cuts kept the merged face's colour.
						double up = 1e9, down = -1e9;
						for(int dd = d + 1; dd < plan.Decks(); ++dd)
							if(plan.Hull(TriRef(dd, cx, cy, k))) { up = dd * plan.deckFeet; break; }
						for(int dd = d - 1; dd >= 0; --dd)
							if(plan.Hull(TriRef(dd, cx, cy, k))) { down = (dd + 1) * plan.deckFeet; break; }
						const qint64 key = qint64(cy) * plan.Width() + cx;
						const double lo = qMin(z0 - reach, down), hi = qMax(z1 + reach, up);
						if(!liveryCells.contains(key))
							liveryCells.insert(key, qMakePair(lo, hi));
						else
						{
							QPair<double, double>& range = liveryCells[key];
							range = qMakePair(qMin(range.first, lo), qMax(range.second, hi));
						}
					}
					for(int e = 0; e < 3; ++e)
					{
						const TriRef n = plan.Across(t, e);
						if(!plan.Valid(n) || !plan.Hull(n) || plan.Paint(n) == paint || !(livery(paint) || livery(plan.Paint(n))))
							continue;
						const QPointF a = c[e], b = c[(e + 1) % 3];
						const QString key = QString("%1:%2,%3:%4,%5").arg(d)
								.arg(qMin(a.x(), b.x())).arg(qMin(a.y(), b.y())).arg(qMax(a.x(), b.x())).arg(qMax(a.y(), b.y()));
						if(done.contains(key))
							continue;
						done.insert(key);
						const QPointF along = (b - a) / QLineF(a, b).length();
						const double len = QLineF(a, b).length();
						const AuPoint normal(along.y(), -along.x(), 0);
						// Where no deck has hull straight above (or below), the
						// hull over this deck can rise far past it (a model's
						// sloping roof), so the cut goes up to the next deck that
						// has hull there, or all the way.
						double za = z0 - reach, zb = z1 + reach;
						for(const TriRef& r : { t, n })
						{
							double up = 1e9, down = -1e9;
							for(int dd = d + 1; dd < plan.Decks(); ++dd)
								if(plan.Hull(TriRef(dd, r.cx, r.cy, r.k))) { up = dd * plan.deckFeet; break; }
							for(int dd = d - 1; dd >= 0; --dd)
								if(plan.Hull(TriRef(dd, r.cx, r.cy, r.k))) { down = (dd + 1) * plan.deckFeet; break; }
							zb = qMax(zb, up);
							za = qMin(za, down);
						}
						SplitMesh(mesh, AuPoint(a.x(), a.y(), 0), normal, [&](const AuPoint& m) {
							const double u = (m.x - a.x()) * along.x() + (m.y - a.y()) * along.y();
							return u > -reach && u < len + reach && m.z > za && m.z < zb;
						});
						++cuts;
						const QPointF ea = a - along * reach, eb = b + along * reach;
						nearBoxes << Box{ AuPoint(qMin(ea.x(), eb.x()) - 1, qMin(ea.y(), eb.y()) - 1, za),
									 AuPoint(qMax(ea.x(), eb.x()) + 1, qMax(ea.y(), eb.y()) + 1, zb) };
					}
					// Between this deck and the one above.
					const TriRef up(d + 1, cx, cy, k);
					if(d + 1 < plan.Decks() && plan.Hull(up) && plan.Paint(up) != paint && (livery(paint) || livery(plan.Paint(up))))
					{
						QVector<QPointF> tri { c[0], c[1], c[2] };
						SplitMesh(mesh, AuPoint(0, 0, z1), AuPoint(0, 0, 1), [&](const AuPoint& m) {
							return TriDistance(tri, QPointF(m.x, m.y)) < reach;
						});
						++cuts;
						double xa = 1e30, xb = -1e30, ya = 1e30, yb = -1e30;
						for(const QPointF& q : tri)
						{
							xa = qMin(xa, q.x()); xb = qMax(xb, q.x());
							ya = qMin(ya, q.y()); yb = qMax(yb, q.y());
						}
						nearBoxes << Box{ AuPoint(xa - reach - 1, ya - reach - 1, z1 - 1), AuPoint(xb + reach + 1, yb + reach + 1, z1 + 1) };
					}
				}
	}
	// The paint near the outline, from each face's own middle: the triangle
	// it stands over on the nearest deck that has hull there, so the colour
	// edge stays upright on the drawn edge (HullPaintNear looks sideways
	// first, which at the hull's narrowing ends carries a colour past it);
	// HullPaintNear where no deck has hull over it.
	const QPointF c0 = plan.Corner(0, 0);
	auto columnPaint = [&](const AuPoint& q) {
		const int cx = qBound(0, int(floor((q.x - c0.x()) / plan.cellFeet)), plan.Width() - 1);
		const int cy = qBound(0, int(floor((q.y - c0.y()) / plan.cellFeet)), plan.Depth() - 1);
		const int d = qBound(0, int(floor(q.z / plan.deckFeet)), plan.Decks() - 1);
		const QPointF c = plan.CellCentre(cx, cy);
		const double dx = q.x - c.x(), dy = q.y - c.y();
		const int k = fabs(dx) >= fabs(dy) ? (dx > 0 ? TRI_E : TRI_W) : (dy > 0 ? TRI_N : TRI_S);
		for(int step = 0; step < plan.Decks(); ++step)
			for(int dd : { d - step, d + step })
				if(dd >= 0 && dd < plan.Decks() && plan.Hull(TriRef(dd, cx, cy, k)))
					return plan.Paint(TriRef(dd, cx, cy, k));
		return HullPaintNear(plan, q, reach);
	};
	for(int fi = 0; fi < mesh.Faces(); ++fi)
	{
		const AuPoint mid = (mesh.v[mesh.f[fi*3]] + mesh.v[mesh.f[fi*3 + 1]] + mesh.v[mesh.f[fi*3 + 2]]) / 3.0;
		if(everywhere && cuts)
		{
			mesh.paint[fi] = columnPaint(mid);
			continue;
		}
		const int mcx = int(floor((mid.x - c0.x()) / plan.cellFeet)), mcy = int(floor((mid.y - c0.y()) / plan.cellFeet));
		if(mcx >= 0 && mcx < plan.Width() && mcy >= 0 && mcy < plan.Depth())
		{
			const auto it = liveryCells.constFind(qint64(mcy) * plan.Width() + mcx);
			if(it != liveryCells.constEnd() && mid.z >= it.value().first && mid.z <= it.value().second)
			{
				mesh.paint[fi] = columnPaint(mid);
				continue;
			}
		}
		for(const Box& b : nearBoxes)
			if(mid.x >= b.lo.x && mid.x <= b.hi.x && mid.y >= b.lo.y && mid.y <= b.hi.y && mid.z >= b.lo.z && mid.z <= b.hi.z)
			{
				mesh.paint[fi] = columnPaint(mid);
				break;
			}
	}
	return cuts;
}

// The model's own triangles as the hull (#15), when they can be: a sharp
// model (PlanModel::sharp) that is one closed surface once its corners are
// joined, with every room inside it and its skin, and no hull drawn by hand
// outside it. The grid route (ModelHullMesh) rebuilds the model from cubes a
// quarter of a cell across (millions of faces on a big one) and simplifies
// that back, losing detail and adding steps; a model that already fits, or
// nearly, is better simplified from its own faces. Returns false, with the
// reason, when the grid is needed.
// Flat sheets of a model (solar wings and radiators, drawn as a single
// surface of no thickness) taken out of it: no hull can hold them, and the
// rest is then closed or not on its own. A hull slab half a foot thick was
// tried first; the game counts thin hull parts by whole metres, and the
// ISS's 20 sheets (some 100 cubic metres) came to 3,900 more cubic metres of
// hull. 'sheets' gets each sheet's faces of one side (the user, 2026-12-12:
// they become a plain mesh part, PlanHull::sheets). A sheet is a piece
// (joined through corners) whose faces all lie in one plane; open (one side)
// or closed on itself with no volume (both sides). 'count' gets the sheets.
static AuScTriList TakeSheets(const AuScTriList& tris, AuScTriList& sheets, int* count)
{
	if(count)
		*count = 0;
	if(tris.isEmpty())
		return tris;
	AuPoint lo(tris.first().V0()), hi = lo;
	for(const AuScTri& t : tris)
		for(const AuPoint& p : { AuPoint(t.V0()), AuPoint(t.V1()), AuPoint(t.V2()) })
		{
			lo = lo.Min(p);
			hi = hi.Max(p);
		}
	const double weld = qMax(1e-9, (hi - lo).Length() * 1e-7);
	QVector<AuPoint> v;
	QVector<int> f;
	QHash<QString, int> ids;
	auto id = [&](const AuPoint& p) {
		const QString key = QString("%1 %2 %3").arg(qRound64(p.x / weld)).arg(qRound64(p.y / weld)).arg(qRound64(p.z / weld));
		auto it = ids.constFind(key);
		if(it != ids.constEnd())
			return it.value();
		ids.insert(key, v.size());
		v << p;
		return int(v.size() - 1);
	};
	QVector<int> faceOfTri(tris.size(), -1);		// Each triangle's face in f, or -1 (no area).
	for(int i = 0; i < tris.size(); ++i)
	{
		const AuScTri& t = tris.at(i);
		const int a = id(AuPoint(t.V0())), b = id(AuPoint(t.V1())), c = id(AuPoint(t.V2()));
		if(a == b || b == c || a == c)
			continue;
		faceOfTri[i] = f.size() / 3;
		f << a << b << c;
	}
	const int nf = f.size() / 3;
	auto normalOf = [&](int fi) { return (v[f[fi * 3 + 1]] - v[f[fi * 3]]).Cross(v[f[fi * 3 + 2]] - v[f[fi * 3]]); };
	// The pieces.
	QVector<int> parent(v.size());
	for(int i = 0; i < parent.size(); ++i)
		parent[i] = i;
	auto root = [&parent](int i) {
		while(parent[i] != i)
			i = parent[i] = parent[parent[i]];
		return i;
	};
	for(int fi = 0; fi < nf; ++fi)
		for(int j = 1; j < 3; ++j)
			parent[root(f[fi * 3 + j])] = root(f[fi * 3]);
	QMap<int, QVector<int> > pieces;
	for(int fi = 0; fi < nf; ++fi)
		pieces[root(f[fi * 3])] << fi;
	QSet<int> replaced;		// Faces of the sheets.
	for(const QVector<int>& faces : pieces)
	{
		// One plane: the biggest face's, every corner on it.
		int biggest = -1;
		double most = 0;
		for(int fi : faces)
			if(normalOf(fi).Length() > most)
			{
				most = normalOf(fi).Length();
				biggest = fi;
			}
		if(biggest < 0)
			continue;
		const AuPoint n = normalOf(biggest) / most;
		const double d = n.Dot(v[f[biggest * 3]]);
		AuPoint pmn(1e30, 1e30, 1e30), pmx(-1e30, -1e30, -1e30);
		bool flat = true;
		for(int fi : faces)
			for(int j = 0; j < 3 && flat; ++j)
			{
				const AuPoint& p = v[f[fi * 3 + j]];
				flat = fabs(n.Dot(p) - d) < qMax(weld * 10, 1e-4);
				pmn = pmn.Min(p);
				pmx = pmx.Max(p);
			}
		if(!flat)
			continue;
		// Not a speck: a sheet at least a foot across.
		const AuPoint ext = pmx - pmn;
		if(ext.Length() < 1.0)
			continue;
		// The faces of one side; the sheet, with each edge inside it once
		// each way and those round its outline once.
		QVector<int> side;
		bool mixed = false;
		for(int fi : faces)
		{
			const double along = normalOf(fi).Dot(n);
			if(along > 0)
				side << fi;
			else if(along < 0)
				mixed = true;
		}
		QHash<qint64, int> directed;
		const qint64 nv = v.size();
		for(int fi : side)
			for(int j = 0; j < 3; ++j)
				directed[qint64(f[fi * 3 + j]) * nv + f[fi * 3 + (j + 1) % 3]] += 1;
		QVector<QPair<int, int> > outline;
		bool clean = true;
		for(auto it = directed.constBegin(); it != directed.constEnd() && clean; ++it)
		{
			const int a = int(it.key() / nv), b = int(it.key() % nv);
			const int back = directed.value(qint64(b) * nv + a);
			if(it.value() != 1 || back > 1)
				clean = false;
			else if(back == 0)
				outline << qMakePair(a, b);
		}
		if(!clean || outline.isEmpty())
			continue;
		// Both sides drawn: the other side must be this one turned over (a
		// closed sheet of no volume), else it is no sheet.
		if(mixed && side.size() * 2 != faces.size())
			continue;
		for(int fi : side)
			sheets.append(AuScTri(AuScPoint(v[f[fi * 3]], 0.f, 0.f, n), AuScPoint(v[f[fi * 3 + 1]], 0.f, 0.f, n),
					AuScPoint(v[f[fi * 3 + 2]], 0.f, 0.f, n)));
		for(int fi : faces)
			replaced << fi;
		if(count)
			++*count;
	}
	if(replaced.isEmpty())
		return tris;
	AuScTriList out;
	for(int i = 0; i < tris.size(); ++i)
		if(faceOfTri[i] < 0 || !replaced.contains(faceOfTri[i]))
			out.append(tris.at(i));
	return out;
}

// 'seams' (when given) gets the corners where separate pieces of the model
// touch along an edge (each piece then has its own copy of them, so each is
// a closed surface of its own); 'holesClosed' the open edges that lids were
// put over.
static bool DirectModelMesh(const TriPlan& plan, const SliceSolid& solid, const AuScTriList& modelTris, IndexedMesh& mesh,
		QString& why, QVector<char>* standOut = 0, QVector<AuPoint>* seams = 0, int* holesClosed = 0,
		AuScTriList* sheetsOut = 0, MeshUnionReport* unionReport = 0, bool fillHollow = false, QString* fillNote = 0)
{
	// Flat sheets (solar wings) taken out first: not part of the hull.
	AuScTriList sheetTris;
	const AuScTriList tris = TakeSheets(modelTris, sheetTris, 0);
	if(sheetsOut)
		*sheetsOut = sheetTris;
	// standOut (when given): what stands out of the model is marked there per
	// plan triangle instead of refusing (1: hull drawn by hand, 2: a room
	// poking out), for ModelHullMesh to build as parts of their own.
	if(standOut)
		standOut->fill(0, plan.Decks() * plan.Width() * plan.Depth() * 4);
	auto mark = [&](const TriRef& t, char what) {
		(*standOut)[((t.deck * plan.Depth() + t.cy) * plan.Width() + t.cx) * 4 + t.k] = what;
	};
	mesh = IndexedMesh();
	if(tris.isEmpty())
	{
		why = "the model has no triangles";
		return false;
	}
	// The corners joined where they are within 'weld' of each other: first
	// nearly exactly (a closed model's corners are written the same each
	// time), then, if that leaves it open, within a ten thousandth of the
	// model's size. The looser join alone merged corners a hair apart on a
	// fine model, which doubled and crumpled faces and made it look open.
	AuPoint lo(tris.first().V0()), hi = lo;
	for(const AuScTri& t : tris)
		for(const AuPoint& p : { AuPoint(t.V0()), AuPoint(t.V1()), AuPoint(t.V2()) })
		{
			lo = lo.Min(p);
			hi = hi.Max(p);
		}
	const double size = (hi - lo).Length();
	// Closed: every edge has exactly one face each way along it. Returns the
	// edges that are not; 'balanced' whether every edge at least has as many
	// faces one way as the other (open nowhere, only pinched where pieces
	// touch along an edge).
	auto countOpen = [](const IndexedMesh& m, bool* balanced) {
		QHash<qint64, int> directed;
		auto key = [&m](int a, int b) { return qint64(a) * m.v.size() + b; };
		for(int fi = 0; fi < m.Faces(); ++fi)
			for(int j = 0; j < 3; ++j)
				directed[key(m.f[fi * 3 + j], m.f[fi * 3 + (j + 1) % 3])] += 1;
		int bad = 0;
		bool even = true;
		for(auto it = directed.constBegin(); it != directed.constEnd(); ++it)
		{
			const int a = int(it.key() / m.v.size()), b = int(it.key() % m.v.size());
			const int back = directed.value(key(b, a));
			if(it.value() != 1 || back != 1)
				++bad;
			if(it.value() != back)
				even = false;
		}
		if(balanced)
			*balanced = even;
		return bad;
	};
	// The corners joined where they are within 'weld' of each other.
	auto weldAll = [&](const AuScTriList& from, double share) {
		mesh = IndexedMesh();
		const double weld = qMax(1e-9, size * share);
		QHash<QString, int> ids;		// Not hashed by number: keys of three rounded coordinates.
		auto id = [&](const AuPoint& p) {
			const QString key = QString("%1 %2 %3").arg(qRound64(p.x / weld)).arg(qRound64(p.y / weld)).arg(qRound64(p.z / weld));
			auto it = ids.constFind(key);
			if(it != ids.constEnd())
				return it.value();
			const int n = mesh.v.size();
			mesh.v << p;
			ids.insert(key, n);
			return n;
		};
		for(const AuScTri& t : from)
		{
			const int a = id(AuPoint(t.V0())), b = id(AuPoint(t.V1())), c = id(AuPoint(t.V2()));
			if(a == b || b == c || a == c)
				continue;
			mesh.f << a << b << c;
		}
	};
	// Slits (T-junctions): an open edge from a to b with corners of the
	// surface's other open edges on it, where the face across was cut and
	// this one was not. This face is split at them, so the edges meet one
	// for one; a lid over the slit would be faces of no width, which the
	// game drops, opening the hull again. Returns the faces split.
	auto zipSlits = [&]() {
		const double tol = qMax(1e-9, size * 1e-6);
		int splits = 0;
		for(int pass = 0; pass < 64; ++pass)
		{
			const int nv = mesh.v.size();
			QSet<qint64> directed;
			for(int fi = 0; fi < mesh.Faces(); ++fi)
				for(int j = 0; j < 3; ++j)
					directed.insert(qint64(mesh.f[fi * 3 + j]) * nv + mesh.f[fi * 3 + (j + 1) % 3]);
			QSet<int> openCorners;
			for(qint64 k : directed)
			{
				const int a = int(k / nv), b = int(k % nv);
				if(!directed.contains(qint64(b) * nv + a))
					openCorners << a << b;
			}
			if(openCorners.isEmpty())
				break;
			const QList<int> corners = openCorners.values();
			int splitHere = 0;
			const int nf = mesh.Faces();
			for(int fi = 0; fi < nf; ++fi)
			{
				for(int j = 0; j < 3; ++j)
				{
					const int a = mesh.f[fi * 3 + j], b = mesh.f[fi * 3 + (j + 1) % 3], x = mesh.f[fi * 3 + (j + 2) % 3];
					if(directed.contains(qint64(b) * nv + a))
						continue;		// Closed.
					const AuPoint ab = mesh.v[b] - mesh.v[a];
					const double len2 = ab.Dot(ab);
					if(len2 < tol * tol)
						continue;
					// The corner on it nearest a.
					int best = -1;
					double bestT = 2;
					for(int c : corners)
					{
						if(c == a || c == b || c == x)
							continue;
						const double t = (mesh.v[c] - mesh.v[a]).Dot(ab) / len2;
						if(t * sqrt(len2) <= tol || (1 - t) * sqrt(len2) <= tol || t >= bestT)
							continue;
						const AuPoint off = mesh.v[a] + ab * t - mesh.v[c];
						if(off.Length() < tol)
						{
							best = c;
							bestT = t;
						}
					}
					if(best < 0)
						continue;
					// (a, b, x) becomes (a, c, x) and (c, b, x).
					mesh.f[fi * 3 + (j + 1) % 3] = best;
					mesh.f << best << b << x;
					++splitHere;
					break;		// This face changed: looked at again next pass.
				}
			}
			splits += splitHere;
			if(splitHere == 0)
				break;
		}
		return splits;
	};
	// Faces of no width (the lids over a slit, folds left by the model) taken
	// out: the game drops them, and the hull opens there. Its third corner
	// lies on its longest edge; the face across that edge is cut at it (or,
	// folded back onto this one, goes with it), so every edge still has its
	// face each way. Returns how many went; kept only if the surface is
	// still closed.
	auto dropFlatFaces = [&]() {
		const double tol = qMax(1e-9, size * 1e-7);
		int dropped = 0;
		for(int pass = 0; pass < 16; ++pass)
		{
			const int nv = mesh.v.size();
			QHash<qint64, int> faceOf;		// Directed edge -> face.
			QVector<bool> alive(mesh.Faces(), true);
			for(int fi = 0; fi < mesh.Faces(); ++fi)
				for(int j = 0; j < 3; ++j)
					faceOf.insert(qint64(mesh.f[fi * 3 + j]) * nv + mesh.f[fi * 3 + (j + 1) % 3], fi);
			QVector<int> added;
			int here = 0;
			for(int fi = 0; fi < mesh.Faces(); ++fi)
			{
				if(!alive[fi])
					continue;
				// The longest edge, a to b, and the corner c across it.
				int j = 0;
				double longest = -1;
				for(int k = 0; k < 3; ++k)
				{
					const double l = (mesh.v[mesh.f[fi * 3 + (k + 1) % 3]] - mesh.v[mesh.f[fi * 3 + k]]).Length();
					if(l > longest)
					{
						longest = l;
						j = k;
					}
				}
				const int a = mesh.f[fi * 3 + j], b = mesh.f[fi * 3 + (j + 1) % 3], c = mesh.f[fi * 3 + (j + 2) % 3];
				if(longest < tol)
					continue;
				const AuPoint ab = mesh.v[b] - mesh.v[a];
				if(ab.Cross(mesh.v[c] - mesh.v[a]).Length() / longest > tol)
					continue;		// Has some width.
				const int g = faceOf.value(qint64(b) * nv + a, -1);
				if(g < 0 || g == fi || !alive[g])
					continue;
				int y = -1;
				for(int k = 0; k < 3; ++k)
					if(mesh.f[g * 3 + k] != a && mesh.f[g * 3 + k] != b)
						y = mesh.f[g * 3 + k];
				alive[fi] = false;
				if(y == c)
					alive[g] = false;		// Folded back: both go.
				else
				{
					// g = (b, a, y) becomes (b, c, y) and (c, a, y).
					alive[g] = false;
					added << b << c << y << c << a << y;
				}
				++here;
			}
			if(here == 0)
				break;
			QVector<int> kept;
			for(int fi = 0; fi < mesh.Faces(); ++fi)
				if(alive[fi])
					kept << mesh.f[fi * 3] << mesh.f[fi * 3 + 1] << mesh.f[fi * 3 + 2];
			kept << added;
			mesh.f = kept;
			dropped += here;
		}
		return dropped;
	};
	// Pieces that touch along an edge (a solar panel against the truss: four
	// faces at one edge) pulled apart, nothing moved. At each such edge the
	// faces are paired round it, each with the next one on its inside (they
	// close the solid between them); then each corner gets a copy of its own
	// for every fan of faces joined through those pairs, so the surface is
	// closed edge by edge (the user, 2026-12-12: separate hull parts are
	// fine). Kept only if that leaves every edge closed.
	QVector<AuPoint> seamPoints;
	auto splitTouching = [&]() {
		auto giveUp = [](int why) {
			if(!qgetenv("SHIPGEN_DEBUG").isEmpty())
				fprintf(stderr, "direct model: pieces not pulled apart (reason %d)\n", why);
			return false;
		};
		const int nf = mesh.Faces();
		const int nv = mesh.v.size();
		double volume = 0;
		for(int fi = 0; fi < nf; ++fi)
			volume += mesh.v[mesh.f[fi * 3]].Dot(mesh.v[mesh.f[fi * 3 + 1]].Cross(mesh.v[mesh.f[fi * 3 + 2]]));
		const bool outward = volume >= 0;
		auto ukey = [nv](int a, int b) { return qint64(qMin(a, b)) * nv + qMax(a, b); };
		QHash<qint64, QVector<int> > byEdge;		// Undirected edge -> faces.
		for(int fi = 0; fi < nf; ++fi)
			for(int j = 0; j < 3; ++j)
				byEdge[ukey(mesh.f[fi * 3 + j], mesh.f[fi * 3 + (j + 1) % 3])] << fi;
		auto runs = [&](int fi, int a, int b) {		// Face fi goes from a to b.
			for(int j = 0; j < 3; ++j)
				if(mesh.f[fi * 3 + j] == a && mesh.f[fi * 3 + (j + 1) % 3] == b)
					return true;
			return false;
		};
		auto third = [&](int fi, int a, int b) {
			for(int j = 0; j < 3; ++j)
				if(mesh.f[fi * 3 + j] != a && mesh.f[fi * 3 + j] != b)
					return mesh.f[fi * 3 + j];
			return -1;
		};
		// The pairs: edge -> (face, face across it).
		QHash<qint64, QHash<int, int> > across;
		for(auto it = byEdge.constBegin(); it != byEdge.constEnd(); ++it)
		{
			const QVector<int>& faces = it.value();
			const int a = int(it.key() / nv), b = int(it.key() % nv);
			if(faces.size() % 2 != 0)
				return giveUp(1);
			if(faces.size() == 2)
			{
				if(runs(faces[0], a, b) == runs(faces[1], a, b))
					return giveUp(2);
				across[it.key()].insert(faces[0], faces[1]);
				across[it.key()].insert(faces[1], faces[0]);
				continue;
			}
			// Round the edge (from a to b) by angle.
			AuPoint e = mesh.v[b] - mesh.v[a];
			if(e.Length() < 1e-12)
				return giveUp(3);
			e = e / e.Length();
			AuPoint u0;
			QVector<QPair<double, int> > round;
			// Faces with no width (the lids over a slit of a hole) have no
			// angle round the edge: they pair among themselves, one each way.
			QVector<int> flatAb, flatBa;
			for(int fi : faces)
			{
				AuPoint w = mesh.v[third(fi, a, b)] - mesh.v[a];
				w = w - e * e.Dot(w);
				if(w.Length() < 1e-9)
				{
					(runs(fi, a, b) ? flatAb : flatBa) << fi;
					continue;
				}
				w = w / w.Length();
				if(round.isEmpty())
					u0 = w;
				const double angle = atan2(e.Cross(u0).Dot(w), u0.Dot(w));
				double turned = angle < 0 ? angle + 2 * M_PI : angle;
				if(turned > 2 * M_PI - 1e-7)
					turned = 0;		// In the plane of the first face.
				round << qMakePair(turned, fi);
			}
			if(flatAb.size() != flatBa.size())
				return giveUp(4);
			for(int k = 0; k < flatAb.size(); ++k)
			{
				across[it.key()].insert(flatAb[k], flatBa[k]);
				across[it.key()].insert(flatBa[k], flatAb[k]);
			}
			if(round.isEmpty())
				continue;
			std::sort(round.begin(), round.end());
			// A face from a to b with its corner at angle t has the normal
			// (b - a) x (c - a), towards the angles going up: facing out
			// ('outward': the surface may still be inside out here; it is
			// turned over further on), its inside is towards the angles going
			// down. Each such face pairs with the nearest free face going the
			// other way on its inside. Where the pieces only touch, faces go
			// round the edge each way in turn and that is the face next to
			// it; where they overlap (as models' parts often do), it still
			// pairs every face. Faces at the same angle (pieces touching face
			// to face) are put with the one whose inside is behind first, so
			// the gap of no width between them is never taken for the inside.
			const int n = round.size();
			QVector<bool> down(n);
			for(int k = 0; k < n; ++k)
				down[k] = runs(round[k].second, a, b) == outward;
			QVector<int> order(n);
			for(int k = 0; k < n; ++k)
				order[k] = k;
			std::sort(order.begin(), order.end(), [&](int x, int y) {
				const double ax = std::floor(round[x].first * 1e7), ay = std::floor(round[y].first * 1e7);
				if(ax != ay)
					return ax < ay;
				return down[x] && !down[y];
			});
			QVector<bool> taken(n, false);
			for(int at = 0; at < n; ++at)
			{
				const int k = order[at];
				if(!down[k])
					continue;
				int found = -1;
				for(int step = 1; step < n && found < 0; ++step)
				{
					const int m = order[(at - step + n) % n];
					if(!down[m] && !taken[m])
						found = m;
				}
				if(found < 0)
					return giveUp(5);
				taken[found] = true;
				across[it.key()].insert(round[k].second, round[found].second);
				across[it.key()].insert(round[found].second, round[k].second);
			}
		}
		// The fans round each corner: faces joined through a pair at an edge
		// out of that corner.
		QVector<QVector<int> > facesAt(nv);
		for(int fi = 0; fi < nf; ++fi)
			for(int j = 0; j < 3; ++j)
				facesAt[mesh.f[fi * 3 + j]] << fi;
		IndexedMesh split;
		split.f = mesh.f;
		QVector<int> fans(nv, 0);
		for(int v = 0; v < nv; ++v)
		{
			const QVector<int>& faces = facesAt[v];
			QHash<int, int> fanOf;
			for(int start : faces)
			{
				if(fanOf.contains(start))
					continue;
				const int copy = split.v.size();
				split.v << mesh.v[v];
				++fans[v];
				QVector<int> stack;
				stack << start;
				fanOf.insert(start, copy);
				while(!stack.isEmpty())
				{
					const int fi = stack.takeLast();
					for(int j = 0; j < 3; ++j)
					{
						const int x = mesh.f[fi * 3 + j];
						if(x == v)
							continue;
						const int g = across.value(ukey(v, x)).value(fi, -1);
						if(g >= 0 && !fanOf.contains(g))
						{
							fanOf.insert(g, copy);
							stack << g;
						}
					}
				}
			}
			for(int fi : faces)
				for(int j = 0; j < 3; ++j)
					if(mesh.f[fi * 3 + j] == v)
						split.f[fi * 3 + j] = fanOf.value(fi);
		}
		if(countOpen(split, 0) != 0)
			return giveUp(6);
		seamPoints.clear();
		for(int v = 0; v < nv; ++v)
			if(fans[v] > 1)
				seamPoints << mesh.v[v];
		mesh = split;
		return true;
	};
	// First nearly exactly (a closed model's corners are written the same
	// each time), then, if that leaves it open, within a ten thousandth of
	// the model's size. The looser join alone merged corners a hair apart on
	// a fine model, which doubled and crumpled faces and made it look open.
	// Still open: the model with lids over its holes (the open ends of tubes
	// and modules, as on a model of the ISS), again both ways.
	int open = 0, firstOpen = -1;
	AuScTriList filled;
	for(int round = 0; round < 2 && (round == 0 || open > 0); ++round)
	{
		if(round == 1)
		{
			// From the closest join, its slits zipped.
			weldAll(tris, 1e-7);
			zipSlits();
			const AuScTriList zipped = ToTris(mesh);
			filled = FillHoles(zipped, true);
			if(filled.size() == zipped.size())
				break;		// Nothing to close.
		}
		for(const double share : { 1e-7, 1e-4 })
		{
			weldAll(round == 0 ? tris : filled, share);
			zipSlits();
			bool balanced = false;
			open = countOpen(mesh, &balanced);
			if(firstOpen < 0)
				firstOpen = open;
			if(!qgetenv("SHIPGEN_DEBUG").isEmpty())
				fprintf(stderr, "direct model: round %d weld %g: %d faces in, %d welded, %d open, balanced %d\n", round, share,
						int((round == 0 ? tris : filled).size()), mesh.Faces(), open, int(balanced));
			if(open > 0 && balanced && splitTouching())
				open = 0;
			if(open == 0)
				break;
		}
		if(open == 0 && round == 1 && holesClosed)
			*holesClosed = firstOpen;
	}
	// Still open: a model of many pieces pushed into each other (made for
	// printing), each piece closed and all of them joined into one surface
	// (the user, 2026-12-12: a destroyer of 4,257 pieces came out crumpled
	// from the grid of cubes).
	// (Also when it is closed already, for "fill hollow models": its pieces
	// may be hollow shells that only the join, with the inside filled, makes
	// one solid. Then the closed surface is kept if the join does not close.)
	const bool wasClosed = open == 0;
	const IndexedMesh closedMesh = wasClosed && fillHollow ? mesh : IndexedMesh();
	const QVector<AuPoint> closedSeams = seamPoints;
	if((open > 0 || fillHollow) && MeshUnionAvailable())
	{
		QVector<AuPoint> points;
		QVector<int> corners;
		MeshUnionReport report;
		AuScTriList bands;		// Bands of a single surface: drawn, not part of the hull.
		// A piece closed as the whole model is: lids, slits zipped, where it
		// touches itself pulled apart. Its faces come turned outward sheet by
		// sheet (OrientSheets); the lids are turned with them again. Lids in
		// the plane of each hole first (LidHoles), then to each hole's middle
		// (FillHoles).
		auto closePiece = [&](const AuScTriList& facing, QVector<AuPoint>& pv, QVector<int>& pf) {
			const IndexedMesh keep = mesh;
			const QVector<AuPoint> keepSeams = seamPoints;
			bool closed = false;
			for(const bool flat : { true, false })
			{
				const AuScTriList lidded = OrientSheets(flat ? LidHoles(facing) : FillHoles(facing, true));
				weldAll(lidded, 1e-7);
				zipSlits();
				bool balanced = false;
				int left = countOpen(mesh, &balanced);
				if(facing.size() >= 1000 && !qgetenv("SHIPGEN_DEBUG").isEmpty())
					fprintf(stderr, "union: piece of %d faces: %d open, balanced %d\n", int(facing.size()), left, int(balanced));
				if(left > 0 && balanced && splitTouching())
					left = 0;
				if((closed = left == 0))
				{
					pv = mesh.v;
					pf = mesh.f;
					break;
				}
			}
			mesh = keep;
			seamPoints = keepSeams;
			return closed;
		};
		QVector<QPair<AuPoint, AuPoint> > plug;
		if(fillHollow)
			plug = solid.FillBoxes(3);
		if(UnionPieces(tris, points, corners, report, closePiece, &bands, fillHollow ? &plug : 0))
		{
			// Manifold's own corners: closed as they are. Places with more than
			// one corner (where joined pieces only touch) are seams, held
			// while simplifying, as between pieces pulled apart.
			mesh = IndexedMesh();
			mesh.v = points;
			mesh.f = corners;
			bool balanced = false;
			open = countOpen(mesh, &balanced);
			QHash<QString, int> at;
			int seamCount = 0;
			for(const AuPoint& p : points)
			{
				const QString key = QString("%1 %2 %3").arg(p.x, 0, 'g', 12).arg(p.y, 0, 'g', 12).arg(p.z, 0, 'g', 12);
				if(++at[key] == 2)
				{
					seamPoints << p;
					++seamCount;
				}
			}
			if(!qgetenv("SHIPGEN_DEBUG").isEmpty())
				fprintf(stderr, "direct model: joined %d pieces (%d lidded, %d left out): %d faces, %d open, %d seam places\n",
						report.pieces, report.lidded, report.dropped, mesh.Faces(), open, seamCount);
			if(open == 0 && unionReport)
				*unionReport = report;
			if(open == 0 && sheetsOut)
				sheetsOut->append(bands);
			if(open == 0 && fillHollow && fillNote)
				*fillNote = QString("Fill hollow models: the inside of the model was filled solid with %1 block(s) of the "
									"slices' grid, kept clear of its outer surface (the model's own skin stays the hull "
									"outside; inner cavities and rooms are lost).").arg(plug.size());
		}
		else if(!qgetenv("SHIPGEN_DEBUG").isEmpty())
			fprintf(stderr, "direct model: pieces not joined: %s\n", qPrintable(report.why));
		if(wasClosed && fillHollow && open > 0)
		{
			mesh = closedMesh;
			seamPoints = closedSeams;
			open = 0;
			if(fillNote)
				fillNote->clear();
		}
	}
	if(open > 0)
	{
		why = QString("the model is not one closed surface (%1 edges are open or shared by more than two faces)").arg(firstOpen);
		mesh = IndexedMesh();
		return false;
	}
	{
		const IndexedMesh before = mesh;
		const int dropped = dropFlatFaces();
		if(!qgetenv("SHIPGEN_DEBUG").isEmpty())
			fprintf(stderr, "direct model: %d faces of no width taken out\n", dropped);
		if(dropped > 0 && countOpen(mesh, 0) != 0)
			mesh = before;
	}
	if(seams)
		*seams = seamPoints;
	// Facing out: turned over when its volume comes out below nothing.
	double volume = 0;
	for(int fi = 0; fi < mesh.Faces(); ++fi)
		volume += mesh.v[mesh.f[fi * 3]].Dot(mesh.v[mesh.f[fi * 3 + 1]].Cross(mesh.v[mesh.f[fi * 3 + 2]]));
	if(volume < 0)
		for(int fi = 0; fi < mesh.Faces(); ++fi)
			std::swap(mesh.f[fi * 3 + 1], mesh.f[fi * 3 + 2]);
	// A hollow inside (a surface facing in) is filled, as the sealing does on
	// the grid: its faces go. The pieces are found through shared corners.
	{
		QVector<int> parent(mesh.v.size());
		for(int i = 0; i < parent.size(); ++i)
			parent[i] = i;
		auto root = [&parent](int i) {
			while(parent[i] != i)
				i = parent[i] = parent[parent[i]];
			return i;
		};
		for(int fi = 0; fi < mesh.Faces(); ++fi)
			for(int j = 1; j < 3; ++j)
				parent[root(mesh.f[fi * 3 + j])] = root(mesh.f[fi * 3]);
		QHash<int, double> pieceVolume;
		for(int fi = 0; fi < mesh.Faces(); ++fi)
			pieceVolume[root(mesh.f[fi * 3])] += mesh.v[mesh.f[fi * 3]].Dot(mesh.v[mesh.f[fi * 3 + 1]].Cross(mesh.v[mesh.f[fi * 3 + 2]]));
		QVector<int> kept;
		for(int fi = 0; fi < mesh.Faces(); ++fi)
			if(pieceVolume.value(root(mesh.f[fi * 3])) > 0)
				kept << mesh.f[fi * 3] << mesh.f[fi * 3 + 1] << mesh.f[fi * 3 + 2];
		mesh.f = kept;
	}
	// What is left must hold about as much as the model's sliced inside: a
	// model drawn as open panels with gaps between them (a box of five
	// panels) comes out of the lids and slabs as thin pieces round an empty
	// middle that the slicing rightly takes as solid. Then the grid is the
	// hull. Half: the slicing counts a layer of cells round the surface too.
	{
		double own = 0;
		for(int fi = 0; fi < mesh.Faces(); ++fi)
			own += mesh.v[mesh.f[fi * 3]].Dot(mesh.v[mesh.f[fi * 3 + 1]].Cross(mesh.v[mesh.f[fi * 3 + 2]]));
		own /= 6;
		const double step = solid.Step();
		const double sliced = (solid.InsideCells() + solid.SurfaceCells() * 0.5) * step * step * step;
		if(!qgetenv("SHIPGEN_DEBUG").isEmpty())
			fprintf(stderr, "direct model: own volume %.0f cu ft, sliced %.0f cu ft\n", own, sliced);
		if(mesh.Faces() == 0 || own < sliced * 0.5)
		{
			why = QString("the model's own closed pieces hold %1% of what its slices do: it is open panels round its "
						  "inside").arg(sliced > 0 ? qRound(own / sliced * 100) : 0);
			mesh = IndexedMesh();
			return false;
		}
	}
	// Every room inside (the skin round it is not added, as the grid route
	// adds it: where the model's wall is thinner, the room is named); no
	// hull drawn by hand outside (the grid route walls those in).
	const double skin = qMax(0.0, plan.skinFeet);
	QSet<int> thin;
	// Rooms are tested on the model's faces themselves, at the points the
	// build checks them at afterwards (RoomableTriangles); the sliced solid is
	// a little off them.
	const SolidMesh exact(ToTris(mesh));
	for(int d = 0; d < plan.Decks(); ++d)
	{
		double z0, z1;
		RoomHeights(plan, d, z0, z1);
		for(int cy = 0; cy < plan.Depth(); ++cy)
			for(int cx = 0; cx < plan.Width(); ++cx)
				for(int k = 0; k < 4; ++k)
				{
					const TriRef t(d, cx, cy, k);
					if(!plan.Hull(t))
						continue;
					const QPointF centre = plan.TriCentre(t);
					// The edge triangles of a plan made from the model stand a
					// little out of it: only a triangle a cell or more from the
					// model counts as drawn by hand.
					bool nearModel = false;
					const double r = plan.cellFeet;
					for(int dz = -1; dz <= 1 && !nearModel; ++dz)
						for(int dy = -1; dy <= 1 && !nearModel; ++dy)
							for(int dx = -1; dx <= 1 && !nearModel; ++dx)
								nearModel = solid.Inside(AuPoint(centre.x() + dx * r, centre.y() + dy * r,
										(d + .5 + dz * .45) * plan.deckFeet));
					if(!nearModel && standOut)
					{
						mark(t, 1);
						continue;
					}
					if(!nearModel)
					{
						why = QString("hull is drawn outside the model (deck %1, cell %2,%3)").arg(d + 1).arg(cx).arg(cy);
						mesh = IndexedMesh();
						return false;
					}
					if(plan.Room(t) < 0)
						continue;
					QPointF corner[3];
					plan.TriCorners(t, corner);
					for(const QPointF& q : { corner[0], corner[1], corner[2], centre })
					{
						// A little in from the corners, which rooms share with the wall.
						const QPointF p = q + (centre - q) * 0.02;
						for(double z : { z0 + 0.05, (z0 + z1) / 2, z1 - 0.05 })
						{
							const AuPoint at(p.x(), p.y(), z);
							static const AuPoint kOut[7] = { AuPoint(0, 0, 0), AuPoint(1, 0, 0), AuPoint(-1, 0, 0), AuPoint(0, 1, 0),
															 AuPoint(0, -1, 0), AuPoint(0, 0, 1), AuPoint(0, 0, -1) };
							const bool in = exact.IsValid() ? exact.Contains(at) : solid.Inside(at);
							if(!in && standOut)
							{
								mark(t, 2);
								continue;
							}
							if(!in)
							{
								why = QString("room %1 (deck %2) goes out of the model")
										.arg(plan.rooms.value(plan.Room(t)).label).arg(d + 1);
								mesh = IndexedMesh();
								return false;
							}
							// Thinner than the skin (a ground floor on the model's
							// base): kept, and said.
							for(const AuPoint& o : kOut)
								if(!solid.Inside(at + o * skin))
								{
									thin.insert(plan.Room(t));
									break;
								}
						}
					}
				}
	}
	// A room poking out is walled in whole on that deck: its triangles beside
	// the ones out are right at the model's surface, which simplifying may
	// then cut across.
	if(standOut)
	{
		QSet<qint64> out;		// (room, deck)
		const int W = plan.Width(), D = plan.Depth();
		for(int i = 0; i < standOut->size(); ++i)
			if(standOut->at(i) == 2)
			{
				const TriRef t(i / (W * D * 4), (i / 4) % W, (i / (4 * W)) % D, i % 4);
				out.insert(qint64(plan.Room(t)) * 1000 + t.deck);
			}
		for(int i = 0; i < standOut->size() && !out.isEmpty(); ++i)
		{
			const TriRef t(i / (W * D * 4), (i / 4) % W, (i / (4 * W)) % D, i % 4);
			if(standOut->at(i) == 0 && plan.Room(t) >= 0 && out.contains(qint64(plan.Room(t)) * 1000 + t.deck))
				(*standOut)[i] = 2;
		}
	}
	mesh.paint.resize(mesh.Faces());
	for(int fi = 0; fi < mesh.Faces(); ++fi)
	{
		const AuPoint mid = (mesh.v[mesh.f[fi * 3]] + mesh.v[mesh.f[fi * 3 + 1]] + mesh.v[mesh.f[fi * 3 + 2]]) / 3.0;
		mesh.paint[fi] = HullPaintNear(plan, mid, skin + plan.cellFeet);
	}
	QStringList names;
	for(int room : thin)
		names << plan.rooms.value(room).label;
	names.sort();
	why = names.isEmpty() ? QString() : names.join(", ");
	return true;
}

// only (when given, from DirectModelMesh): the model itself is left out, and
// the grid holds only the plan triangles marked there (1: hull drawn by hand,
// the deck's height; 2: a room's triangle, the room's height), grown by the
// skin: the parts standing out of a model whose own faces are the hull.
static IndexedMesh ModelHullMesh(const TriPlan& plan, const SliceSolid& solid, const AuScTriList* tris = 0,
		const PlanProgress& progress = PlanProgress(), const QVector<char>* only = 0)
{
	double h = plan.cellFeet / 4;
	AuPoint lo, hi;
	solid.Extents(lo, hi);
	const QPointF g0 = plan.Corner(0, 0), g1 = plan.Corner(plan.Width(), plan.Depth());
	const double skin = qMax(0.0, plan.skinFeet);
	lo = AuPoint(qMin(lo.x, qMin(g0.x(), g1.x())), qMin(lo.y, qMin(g0.y(), g1.y())), qMin(lo.z, 0.0)) - AuPoint(skin, skin, skin);
	hi = AuPoint(qMax(hi.x, qMax(g0.x(), g1.x())), qMax(hi.y, qMax(g0.y(), g1.y())),
			qMax(hi.z, plan.Decks() * plan.deckFeet)) + AuPoint(skin, skin, skin);
	if(only)
	{
		// Only round the marked triangles.
		lo = AuPoint(1e30, 1e30, 1e30);
		hi = AuPoint(-1e30, -1e30, -1e30);
		const int W = plan.Width(), D = plan.Depth();
		for(int i = 0; i < only->size(); ++i)
			if(only->at(i))
			{
				const int d = i / (W * D * 4), cy = (i / (4 * W)) % D, cx = (i / 4) % W;
				const QPointF a = plan.Corner(cx, cy), b = plan.Corner(cx + 1, cy + 1);
				lo = lo.Min(AuPoint(qMin(a.x(), b.x()), qMin(a.y(), b.y()), d * plan.deckFeet));
				hi = hi.Max(AuPoint(qMax(a.x(), b.x()), qMax(a.y(), b.y()), (d + 1) * plan.deckFeet));
			}
		if(lo.x > hi.x)
			return IndexedMesh();
		lo -= AuPoint(skin, skin, skin) + AuPoint(h, h, h);
		hi += AuPoint(skin, skin, skin) + AuPoint(h, h, h);
	}
	// A very big model (a station over a thousand feet across) gets a
	// coarser grid: the field and its blurred copy must stay within what a
	// QVector can hold and what the machine can spare (120 million cubes).
	{
		const AuPoint size = hi - lo;
		const double cubes = (size.x / h + 4) * (size.y / h + 4) * (size.z / h + 4);
		if(cubes > 1.2e8)
			h *= pow(cubes / 1.2e8, 1.0 / 3) * 1.01;
	}
	// Two empty cubes all round, so the blurred grid is empty at its edge.
	const AuPoint origin = lo - AuPoint(2 * h, 2 * h, 2 * h);
	const int nx = int(ceil((hi.x - lo.x) / h)) + 4, ny = int(ceil((hi.y - lo.y) / h)) + 4,
			nz = int(ceil((hi.z - lo.z) / h)) + 4;
	const qint64 count = qint64(nx) * ny * nz;
	auto index = [nx, ny](int i, int j, int k) { return (qint64(k) * ny + j) * nx + i; };
	auto centreOf = [&](int i, int j, int k) { return origin + AuPoint(i + .5, j + .5, k + .5) * h; };
	// The plan triangle a point is in (an invalid one off the grid).
	auto triangleAt = [&plan](const AuPoint& p) {
		const QPointF c0 = plan.Corner(0, 0);
		const int cx = int(floor((p.x - c0.x()) / plan.cellFeet)), cy = int(floor((p.y - c0.y()) / plan.cellFeet));
		const QPointF c = plan.CellCentre(cx, cy);
		const double dx = p.x - c.x(), dy = p.y - c.y();
		const int k = fabs(dx) >= fabs(dy) ? (dx > 0 ? TRI_E : TRI_W) : (dy > 0 ? TRI_N : TRI_S);
		return TriRef(int(floor(p.z / plan.deckFeet)), cx, cy, k);
	};
	// Hull drawn by hand beside the model (the user, 2026-11-25: drawn
	// geometry round a model was lost where it had no room): a drawn hull
	// triangle whose middle, half way up its deck, is outside the model. The
	// drawn triangles inside the model came from it and are left out: their
	// zigzag edges, grown by the skin, stood out of its sides as teeth.
	const int W = plan.Width(), D = plan.Depth(), decks = plan.Decks();
	QVector<char> byHand(qMax(0, decks * W * D * 4), 0);
	for(int d = 0; d < decks; ++d)
		for(int cy = 0; cy < D; ++cy)
			for(int cx = 0; cx < W; ++cx)
				for(int k = 0; k < 4; ++k)
				{
					const TriRef t(d, cx, cy, k);
					if(!plan.Hull(t))
						continue;
					const QPointF c = plan.TriCentre(t);
					if(only)
						byHand[((d * D + cy) * W + cx) * 4 + k] = only->at(((d * D + cy) * W + cx) * 4 + k) == 1;
					else
					{
						// Drawn by hand only where no part of its prism is in the
						// model: a plan made from a model has triangles where the
						// model's sloping or thin sides pass through only a part of
						// the deck, and those stood out as walls a deck high (a
						// destroyer's sides, a flat crab's every edge).
						QPointF corners[3];
						plan.TriCorners(t, corners);
						bool touches = false;
						for(int level = 0; level < 5 && !touches; ++level)
						{
							const double z = (d + (level + .5) / 5) * plan.deckFeet;
							touches = solid.Inside(AuPoint(c.x(), c.y(), z));
							for(int i = 0; i < 3 && !touches; ++i)
							{
								const QPointF q = c + (corners[i] - c) * .9;
								touches = solid.Inside(AuPoint(q.x(), q.y(), z));
							}
						}
						if(!touches)
							byHand[((d * D + cy) * W + cx) * 4 + k] = 1;
					}
				}
	// A room: the plan triangle's prism between its deck's floor and ceiling;
	// hull drawn by hand: the whole deck's height, so decks above join.
	QVector<QPair<double, double> > heights(plan.Decks());
	for(int d = 0; d < heights.size(); ++d)
		RoomHeights(plan, d, heights[d].first, heights[d].second);
	auto drawn = [&](const AuPoint& p) {
		const TriRef t = triangleAt(p);
		if(p.z < 0 || !plan.Valid(t))
			return false;
		if(byHand[((t.deck * D + t.cy) * W + t.cx) * 4 + t.k])
			return p.z >= t.deck * plan.deckFeet && p.z <= (t.deck + 1) * plan.deckFeet;
		if(plan.Room(t) < 0 || (only && only->at(((t.deck * D + t.cy) * W + t.cx) * 4 + t.k) != 2))
			return false;
		return p.z >= heights.at(t.deck).first && p.z <= heights.at(t.deck).second;
	};
	if(qEnvironmentVariableIsSet("SHIPGEN_DEBUG_HANDHULL"))
	{
		QVector<int> per(decks, 0), all(decks, 0);
		for(int i = 0; i < byHand.size(); ++i)
		{
			per[i / (W * D * 4)] += byHand[i];
			all[i / (W * D * 4)] += plan.Hull(TriRef(i / (W * D * 4), (i / 4) % W, (i / (4 * W)) % D, i % 4)) ? 1 : 0;
		}
		for(int d = 0; d < decks; ++d)
			fprintf(stderr, "deck %d: %d of %d hull triangles by hand\n", d + 1, per[d], all[d]);
	}
	// The rooms grown by the skin: their wall.
	auto drawnWithSkin = [&](const AuPoint& p) {
		if(drawn(p))
			return true;
		if(skin <= 0)
			return false;
		static const int kDirs[6][3] = { { 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 } };
		for(const auto& d : kDirs)
			if(drawn(p + AuPoint(d[0], d[1], d[2]) * skin))
				return true;
		return false;
	};

	// The grid, then blurred (not when sharp).
	QVector<float> field(count, 0.f);
	for(int k = 2; k < nz - 2; ++k)
	{
		if(progress && k % 4 == 0)
			progress(QString("Filling the model's grid: layer %1 of %2").arg(k).arg(nz), k, nz);
		for(int j = 2; j < ny - 2; ++j)
			for(int i = 2; i < nx - 2; ++i)
			{
				const AuPoint p = centreOf(i, j, k);
				if((!only && solid.Inside(p)) || drawnWithSkin(p))
					field[index(i, j, k)] = 1.f;
			}
	}
	if(!tris)
	{
		QVector<float> blurred(count, 0.f);
		const qint64 strides[3] = { 1, nx, qint64(nx) * ny };
		const int sizes[3] = { nx, ny, nz };
		for(int axis = 0; axis < 3; ++axis)
		{
			const qint64 st = strides[axis];
			for(int k = 0; k < nz; ++k)
				for(int j = 0; j < ny; ++j)
					for(int i = 0; i < nx; ++i)
					{
						const int at = axis == 0 ? i : (axis == 1 ? j : k);
						const qint64 c = index(i, j, k);
						const float before = at > 0 ? field[c - st] : 0.f;
						const float after = at < sizes[axis] - 1 ? field[c + st] : 0.f;
						blurred[c] = 0.25f * before + 0.5f * field[c] + 0.25f * after;
					}
			field.swap(blurred);
		}
	}

	// The surface of the cubes over the half level, with every corner then
	// moved onto the smooth surface (surface nets: the mean of the points
	// where the blurred grid crosses the level on the edges between the
	// eight cube centres round the corner). The level is just over a half,
	// so that no grid value (a multiple of 1/64) is ever on it.
	const float level = 0.5f + 1.f / 256;
	auto at = [&](int i, int j, int k) -> bool {
		if(i < 0 || j < 0 || k < 0 || i >= nx || j >= ny || k >= nz)
			return false;
		return field[index(i, j, k)] > level;
	};
	IndexedMesh mesh;
	QHash<qint64, int> cornerId;
	QVector<std::array<int, 3> > cornerAt;
	auto vertex = [&](int i, int j, int k) {
		const qint64 key = (qint64(k) * (ny + 1) + j) * (nx + 1) + i;
		QHash<qint64, int>::const_iterator it = cornerId.constFind(key);
		if(it != cornerId.constEnd())
			return it.value();
		const int id = mesh.v.size();
		mesh.v << origin + AuPoint(i, j, k) * h;
		cornerAt << std::array<int, 3>{ { i, j, k } };
		cornerId.insert(key, id);
		return id;
	};
	auto paintAt = [&](const AuPoint& p) { return HullPaintNear(plan, p, skin + plan.cellFeet); };
	auto quad = [&](int a, int b, int c, int d, int paint) {
		mesh.f << a << b << c << a << c << d;
		mesh.paint << paint << paint;
	};
	if(progress)
		progress("Finding the surface of the model's grid", 0, 0);
	for(int k = 0; k < nz; ++k)
		for(int j = 0; j < ny; ++j)
			for(int i = 0; i < nx; ++i)
			{
				if(!at(i, j, k))
					continue;
				if(at(i + 1, j, k) && at(i - 1, j, k) && at(i, j + 1, k) && at(i, j - 1, k) && at(i, j, k + 1)
						&& at(i, j, k - 1))
					continue;		// Inside: no face, so no paint to look up.
				const int paint = paintAt(centreOf(i, j, k));
				if(!at(i + 1, j, k)) quad(vertex(i+1, j, k), vertex(i+1, j+1, k), vertex(i+1, j+1, k+1), vertex(i+1, j, k+1), paint);
				if(!at(i - 1, j, k)) quad(vertex(i, j, k), vertex(i, j, k+1), vertex(i, j+1, k+1), vertex(i, j+1, k), paint);
				if(!at(i, j + 1, k)) quad(vertex(i, j+1, k), vertex(i, j+1, k+1), vertex(i+1, j+1, k+1), vertex(i+1, j+1, k), paint);
				if(!at(i, j - 1, k)) quad(vertex(i, j, k), vertex(i+1, j, k), vertex(i+1, j, k+1), vertex(i, j, k+1), paint);
				if(!at(i, j, k + 1)) quad(vertex(i, j, k+1), vertex(i+1, j, k+1), vertex(i+1, j+1, k+1), vertex(i, j+1, k+1), paint);
				if(!at(i, j, k - 1)) quad(vertex(i, j, k), vertex(i, j+1, k), vertex(i+1, j+1, k), vertex(i+1, j, k), paint);
			}
	// Corner (i, j, k) is surrounded by the cube centres (i-1..i, j-1..j,
	// k-1..k); every corner of the surface has a crossing among them.
	auto value = [&](int i, int j, int k) -> float {
		if(i < 0 || j < 0 || k < 0 || i >= nx || j >= ny || k >= nz)
			return 0.f;
		return field[index(i, j, k)];
	};
	if(tris)
	{
		// The model's triangles in buckets of four cubes, for finding where an
		// edge between two cube centres goes through the model.
		const double bs = 4 * h;
		const int bx = nx / 4 + 2, by = ny / 4 + 2, bz = nz / 4 + 2;
		QVector<QVector<int> > bucket(qint64(bx) * by * bz);
		auto bucketOf = [&](const AuPoint& p, int& i, int& j, int& k) {
			i = qBound(0, int(floor((p.x - origin.x) / bs)), bx - 1);
			j = qBound(0, int(floor((p.y - origin.y) / bs)), by - 1);
			k = qBound(0, int(floor((p.z - origin.z) / bs)), bz - 1);
		};
		for(int t = 0; t < tris->size(); ++t)
		{
			const AuScTri& tri = tris->at(t);
			const AuPoint a(tri.V0()), b(tri.V1()), c(tri.V2());
			int i0, j0, k0, i1, j1, k1;
			bucketOf(a.Min(b).Min(c), i0, j0, k0);
			bucketOf(a.Max(b).Max(c), i1, j1, k1);
			for(int k = k0; k <= k1; ++k)
				for(int j = j0; j <= j1; ++j)
					for(int i = i0; i <= i1; ++i)
						bucket[(qint64(k) * by + j) * bx + i] << t;
		}
		// Where the segment from 'in' to 'out' first leaves through the model,
		// and the model's normal there (out of the solid, toward 'out').
		// The sliced solid is not exactly the model (its own grid, the
		// sealing), so the model is looked for a cube and a half either way.
		const double reachOut = 1.5;
		auto hitModel = [&](const AuPoint& in, const AuPoint& out, AuPoint& at, AuPoint& normal) {
			const AuPoint dir = out - in;
			int i0, j0, k0, i1, j1, k1;
			bucketOf((in - dir * reachOut).Min(out + dir * reachOut), i0, j0, k0);
			bucketOf((in - dir * reachOut).Max(out + dir * reachOut), i1, j1, k1);
			double best = 1e9;
			for(int k = k0; k <= k1; ++k)
				for(int j = j0; j <= j1; ++j)
					for(int i = i0; i <= i1; ++i)
						for(int t : bucket[(qint64(k) * by + j) * bx + i])
						{
							const AuScTri& tri = tris->at(t);
							const AuPoint a(tri.V0()), b(tri.V1()), c(tri.V2());
							const AuPoint e1 = b - a, e2 = c - a, pv = dir.Cross(e2);
							const double det = e1.Dot(pv);
							if(fabs(det) < 1e-12)
								continue;
							const AuPoint tv = in - a;
							const double u = tv.Dot(pv) / det;
							if(u < -1e-6 || u > 1 + 1e-6)
								continue;
							const AuPoint qv = tv.Cross(e1);
							const double v = dir.Dot(qv) / det;
							if(v < -1e-6 || u + v > 1 + 1e-6)
								continue;
							const double s = e2.Dot(qv) / det;
							if(s < -reachOut || s > 1 + reachOut || fabs(s - 0.5) >= fabs(best - 0.5))
								continue;
							best = s;
							AuPoint n = e1.Cross(e2);
							n = n / qMax(n.Length(), 1e-12);
							normal = n.Dot(dir) < 0 ? n * -1.0 : n;
							at = in + dir * s;
						}
			return best < 1e8;
		};
		int fromModel = 0, fromGrid = 0;
		auto inside = [&](const AuPoint& p) { return (!only && solid.Inside(p)) || drawnWithSkin(p); };
		static const AuPoint kAxis[3] = { AuPoint(1, 0, 0), AuPoint(0, 1, 0), AuPoint(0, 0, 1) };
		for(int vi = 0; vi < mesh.v.size(); ++vi)
		{
			if(progress && vi % 20000 == 0)
				progress(QString("Placing the corners on the model's surface: %1 of %2 corners").arg(vi).arg(mesh.v.size()), vi, mesh.v.size());
			const int ci = cornerAt[vi][0], cj = cornerAt[vi][1], ck = cornerAt[vi][2];
			QVector<AuPoint> pts, normals;
			for(int c = 0; c < 8; ++c)
				for(int axis = 0; axis < 3; ++axis)
				{
					const int o = c | (1 << axis);
					if(o == c)
						continue;
					const int ic = ci - 1 + (c & 1), jc = cj - 1 + ((c >> 1) & 1), kc = ck - 1 + ((c >> 2) & 1);
					const int io = ci - 1 + (o & 1), jo = cj - 1 + ((o >> 1) & 1), ko = ck - 1 + ((o >> 2) & 1);
					const bool inC = at(ic, jc, kc), inO = at(io, jo, ko);
					if(inC == inO)
						continue;
					AuPoint pin = centreOf(ic, jc, kc), pout = centreOf(io, jo, ko);
					if(!inC)
						std::swap(pin, pout);
					AuPoint p, n;
					// The model's own surface when the solid ends there; else the
					// edge of the room's wall (along the grid), found by halving.
					if(only || !(solid.Inside(pin) && !drawnWithSkin(pin) && hitModel(pin, pout, p, n)))
					{
						AuPoint a = pin, b = pout;
						for(int it = 0; it < 10; ++it)
						{
							const AuPoint m = (a + b) * 0.5;
							if(inside(m)) a = m; else b = m;
						}
						p = (a + b) * 0.5;
						n = kAxis[axis] * ((pout - pin).Dot(kAxis[axis]) > 0 ? 1.0 : -1.0);
						++fromGrid;
					}
					else
						++fromModel;
					pts << p;
					normals << n;
				}
			if(!pts.isEmpty())
				mesh.v[vi] = CornerOnPlanes(pts, normals, origin + AuPoint(ci, cj, ck) * h, h * 1.5);
		}
		if(!qgetenv("SHIPGEN_DEBUG").isEmpty())
			fprintf(stderr, "model hull crossings: %d on the model, %d on the grid\n", fromModel, fromGrid);
		return mesh;
	}
	for(int vi = 0; vi < mesh.v.size(); ++vi)
	{
		if(progress && vi % 20000 == 0)
			progress(QString("Smoothing the surface: %1 of %2 corners").arg(vi).arg(mesh.v.size()), vi, mesh.v.size());
		const int ci = cornerAt[vi][0], cj = cornerAt[vi][1], ck = cornerAt[vi][2];
		float f[8];
		for(int c = 0; c < 8; ++c)
			f[c] = value(ci - 1 + (c & 1), cj - 1 + ((c >> 1) & 1), ck - 1 + ((c >> 2) & 1));
		AuPoint sum(0, 0, 0);
		int crossings = 0;
		for(int c = 0; c < 8; ++c)
			for(int axis = 0; axis < 3; ++axis)
			{
				const int o = c | (1 << axis);
				if(o == c)
					continue;
				if((f[c] > level) == (f[o] > level))
					continue;
				const double t = (level - f[c]) / (f[o] - f[c]);
				const AuPoint a((c & 1) - .5, ((c >> 1) & 1) - .5, ((c >> 2) & 1) - .5);
				const AuPoint b((o & 1) - .5, ((o >> 1) & 1) - .5, ((o >> 2) & 1) - .5);
				sum = sum + a + (b - a) * t;
				++crossings;
			}
		if(crossings > 0)
			mesh.v[vi] = mesh.v[vi] + sum / crossings * h;
	}
	return mesh;
}

// Runs body(0) .. body(n - 1) on all the processor's cores; each index
// once, in no particular order. The bodies may only read what they share and
// write what is theirs alone.
static void ParallelFor(int n, const std::function<void(int)>& body)
{
	std::atomic<int> next(0);
	auto worker = [&]() {
		for(int i = next++; i < n; i = next++)
			body(i);
	};
	const int threads = qBound(1, int(std::thread::hardware_concurrency()), qMax(1, n));
	std::vector<std::thread> pool;
	for(int t = 1; t < threads; ++t)
		pool.emplace_back(worker);
	worker();
	for(std::thread& t : pool)
		t.join();
}

// A face of a surface cube of the angular hull (AngularHullMesh): its four
// corners (mesh vertices, in the order that faces out), its paint, which way
// it faces (axis 0 x, 1 y, 2 z, sign +1 or -1), the grid plane it lies in
// (layer: the corners' i facing x, j facing y, k facing z) and its place in
// that plane (u, w: j and k facing x, i and k facing y, i and j facing z).
struct HullQuad
{
	int		corner[4];
	int		paint;
	qint8	axis, sign;
	int		layer, u, w;
};

// Greedy meshing of the angular hull's cube faces, as voxel games do (#14).
//
// A big flat roof or wall is hundreds of thousands of cube faces, each two
// triangles, which the later steps (slivers, livery cuts, merging the flat
// areas) then had to grind down again. Here, in each grid plane, the faces
// that lie flat in it are grown into rectangles, along u and then along w,
// while the faces go on with the same paint and the rectangle stays no more
// than 8 times as long as it is wide.
//
// Flat means: the corners, where the dual contouring put them, are all at one
// height along the axis, and none moved within the plane (a slope or an edge
// moves them; those faces stay as they are, for the later steps). So every
// corner on a rectangle's border is on its straight sides.
//
// A rectangle keeps the corners on its border that another face has as one
// of its own corners (a roof meeting a wall merged as well shares only the
// two ends of that edge), so the hull stays closed: no T-junctions. It is
// two triangles if only its own corners are left, else a fan from its middle.
// No triangle may be thinner than twice what the simplification and the
// engine take as a sliver (SliverRatio); a rectangle that would make one is
// left as its cube faces, and the others are looked at again, since its
// corners are then theirs too.
static void GreedyMergeQuads(IndexedMesh& mesh, const QVector<HullQuad>& quads, const QVector<std::array<int, 3> >& cornerAt,
		const AuPoint& origin, double h)
{
	const double tol = h * 1e-3;
	auto grid = [&](int vi) { return origin + AuPoint(cornerAt[vi][0], cornerAt[vi][1], cornerAt[vi][2]) * h; };
	auto along = [](const AuPoint& p, int axis) { return axis == 0 ? p.x : axis == 1 ? p.y : p.z; };
	// Whether a quad lies flat in its plane; its height along the axis.
	auto flat = [&](const HullQuad& q, double& height) {
		height = along(mesh.v[q.corner[0]], q.axis);
		for(int c = 0; c < 4; ++c)
		{
			const AuPoint& p = mesh.v[q.corner[c]];
			const AuPoint g = grid(q.corner[c]);
			if(fabs(along(p, q.axis) - height) > tol)
				return false;
			for(int a = 0; a < 3; ++a)
				if(a != q.axis && fabs(along(p, a) - along(g, a)) > tol)
					return false;
		}
		return true;
	};
	// The mesh vertex at a grid corner of a plane: every corner on a
	// rectangle's border belongs to one of its quads, so it is there.
	QHash<qint64, int> vertexAt;
	auto cornerKey = [](int i, int j, int k) { return (qint64(k) << 42) ^ (qint64(j) << 21) ^ qint64(i); };
	for(int vi = 0; vi < cornerAt.size(); ++vi)
		vertexAt.insert(cornerKey(cornerAt[vi][0], cornerAt[vi][1], cornerAt[vi][2]), vi);
	auto vertexIn = [&](int axis, int layer, int u, int w) {
		return axis == 0 ? vertexAt.value(cornerKey(layer, u, w), -1) : axis == 1 ? vertexAt.value(cornerKey(u, layer, w), -1)
				: vertexAt.value(cornerKey(u, w, layer), -1);
	};

	// The flat quads by plane (axis, sign, layer), each by its place (u, w).
	auto planeKey = [](int axis, int sign, int layer) { return (qint64(layer) << 3) | (qint64(axis) << 1) | (sign > 0 ? 1 : 0); };
	auto placeKey = [](int u, int w) { return (qint64(w) << 32) | quint32(u); };
	QHash<qint64, QHash<qint64, int> > planes;
	QVector<double> heightOf(quads.size(), 0);
	for(int qi = 0; qi < quads.size(); ++qi)
	{
		const HullQuad& q = quads[qi];
		if(flat(q, heightOf[qi]))
			planes[planeKey(q.axis, q.sign, q.layer)].insert(placeKey(q.u, q.w), qi);
	}

	// The rectangles. inRect: the rectangle each quad went into, -1 none.
	struct Rect
	{
		int		first;				// Its first quad (axis, layer, paint).
		int		u0, u1, w0, w1;		// The quads it covers, inclusive.
		bool	live = true;
		QVector<int>	ring;		// Its border corners kept, counter-clockwise as the faces turn.
		QVector<int>	quadIds;	// The quads it covers.
	};
	QVector<Rect> rects;
	QVector<int> inRect(quads.size(), -1);
	// Aligned squares of 2^n quads a side, the biggest first: a square's fan
	// stays clear of slivers with up to eight times as many corners on a
	// side as its own (a balanced quadtree), which rectangles do not.
	for(QHash<qint64, QHash<qint64, int> >::const_iterator pit = planes.constBegin(); pit != planes.constEnd(); ++pit)
	{
		const QHash<qint64, int>& cells = pit.value();
		QVector<qint64> order = cells.keys().toVector();
		std::sort(order.begin(), order.end());
		for(int size = 1 << 10; size >= 2; size /= 2)
		{
			QSet<qint64> tried;
			for(qint64 key : order)
			{
				const int seed = cells.value(key);
				if(inRect[seed] >= 0)
					continue;
				const HullQuad& qs = quads[seed];
				// Aligned to the size, from a fixed origin well below any index.
				const int u0 = qs.u - (((qs.u + (1 << 20)) % size)), w0 = qs.w - (((qs.w + (1 << 20)) % size));
				if(tried.contains(placeKey(u0, w0)))
					continue;
				tried.insert(placeKey(u0, w0));
				const int first = cells.value(placeKey(u0, w0), -1);
				if(first < 0 || inRect[first] >= 0)
					continue;
				bool all = true;
				for(int w = w0; w < w0 + size && all; ++w)
					for(int u = u0; u < u0 + size && all; ++u)
					{
						const int qi = cells.value(placeKey(u, w), -1);
						all = qi >= 0 && inRect[qi] < 0 && quads[qi].paint == quads[first].paint
								&& fabs(heightOf[qi] - heightOf[first]) <= tol;
					}
				if(!all)
					continue;
				Rect r;
				r.first = first;
				r.u0 = u0; r.u1 = u0 + size - 1; r.w0 = w0; r.w1 = w0 + size - 1;
				for(int w = w0; w <= r.w1; ++w)
					for(int u = u0; u <= r.u1; ++u)
					{
						const int qi = cells.value(placeKey(u, w));
						inRect[qi] = rects.size();
						r.quadIds << qi;
					}
				rects << r;
			}
		}
	}

	// Which corners some face has as its own: until no rectangle has to give up.
	const double thin = 2 * SliverRatio();
	auto fine = [&](const AuPoint& a, const AuPoint& b, const AuPoint& c) {
		const double longest = qMax((b - a).Length(), qMax((c - b).Length(), (a - c).Length()));
		return (b - a).Cross(c - a).Length() >= thin * longest * longest;
	};
	QVector<AuPoint> centres(rects.size());
	for(bool again = true; again; )
	{
		again = false;
		QVector<bool> needed(mesh.v.size(), false);
		for(int qi = 0; qi < quads.size(); ++qi)
			if(inRect[qi] < 0)
				for(int c = 0; c < 4; ++c)
					needed[quads[qi].corner[c]] = true;
		for(const Rect& r : rects)
			if(r.live)
			{
				const HullQuad& q0 = quads[r.first];
				needed[vertexIn(q0.axis, q0.layer, r.u0, r.w0)] = true;
				needed[vertexIn(q0.axis, q0.layer, r.u1 + 1, r.w0)] = true;
				needed[vertexIn(q0.axis, q0.layer, r.u1 + 1, r.w1 + 1)] = true;
				needed[vertexIn(q0.axis, q0.layer, r.u0, r.w1 + 1)] = true;
			}
		for(int ri = 0; ri < rects.size(); ++ri)
		{
			Rect& r = rects[ri];
			if(!r.live)
				continue;
			const HullQuad& q0 = quads[r.first];
			r.ring.clear();
			auto add = [&](int u, int w) {
				const int vi = vertexIn(q0.axis, q0.layer, u, w);
				if(vi >= 0 && needed[vi])
					r.ring << vi;
			};
			for(int u = r.u0; u < r.u1 + 1; ++u)
				add(u, r.w0);
			for(int w = r.w0; w < r.w1 + 1; ++w)
				add(r.u1 + 1, w);
			for(int u = r.u1 + 1; u > r.u0; --u)
				add(u, r.w1 + 1);
			for(int w = r.w1 + 1; w > r.w0; --w)
				add(r.u0, w);
			// The quads' own turn in (u, w): counter-clockwise facing +x, -y and +z.
			const bool ccw = (q0.axis == 0 && q0.sign > 0) || (q0.axis == 1 && q0.sign < 0) || (q0.axis == 2 && q0.sign > 0);
			if(!ccw)
				std::reverse(r.ring.begin(), r.ring.end());
			bool ok = r.ring.size() >= 4;
			if(ok && r.ring.size() == 4)
				ok = fine(mesh.v[r.ring[0]], mesh.v[r.ring[1]], mesh.v[r.ring[2]]) && fine(mesh.v[r.ring[0]], mesh.v[r.ring[2]], mesh.v[r.ring[3]]);
			else if(ok)
			{
				const AuPoint a = mesh.v[vertexIn(q0.axis, q0.layer, r.u0, r.w0)];
				const AuPoint b = mesh.v[vertexIn(q0.axis, q0.layer, r.u1 + 1, r.w1 + 1)];
				centres[ri] = (a + b) * 0.5;
				for(int i = 0; i < r.ring.size() && ok; ++i)
					ok = fine(centres[ri], mesh.v[r.ring[i]], mesh.v[r.ring[(i + 1) % r.ring.size()]]);
			}
			if(!ok)
			{
				// Split in four (near a border with many corners the squares get
				// small, inside they stay big).
				r.live = false;
				for(int qi : r.quadIds)
					inRect[qi] = -1;
				again = true;
				const Rect whole = r;
				const int mu = (whole.u0 + whole.u1) / 2, mw = (whole.w0 + whole.w1) / 2;
				for(int part = 0; part < 4; ++part)
				{
					Rect quarter;
					quarter.u0 = part & 1 ? mu + 1 : whole.u0;
					quarter.u1 = part & 1 ? whole.u1 : mu;
					quarter.w0 = part & 2 ? mw + 1 : whole.w0;
					quarter.w1 = part & 2 ? whole.w1 : mw;
					if(quarter.u0 == quarter.u1 && quarter.w0 == quarter.w1)
						continue;		// One quad: as it is.
					for(int qi : whole.quadIds)
					{
						const HullQuad& q = quads[qi];
						if(q.u >= quarter.u0 && q.u <= quarter.u1 && q.w >= quarter.w0 && q.w <= quarter.w1)
						{
							quarter.quadIds << qi;
							if(q.u == quarter.u0 && q.w == quarter.w0)
								quarter.first = qi;
						}
					}
					for(int qi : quarter.quadIds)
						inRect[qi] = rects.size();
					rects << quarter;
					centres << AuPoint();
				}
			}
		}
	}

	QVector<int> f;
	QVector<int> paint;
	f.reserve(quads.size() * 3);
	paint.reserve(quads.size());
	for(int ri = 0; ri < rects.size(); ++ri)
	{
		const Rect& r = rects[ri];
		if(!r.live)
			continue;
		const int p = quads[r.first].paint;
		if(r.ring.size() == 4)
		{
			f << r.ring[0] << r.ring[1] << r.ring[2] << r.ring[0] << r.ring[2] << r.ring[3];
			paint << p << p;
			continue;
		}
		const int centre = mesh.v.size();
		mesh.v << centres[ri];
		for(int i = 0; i < r.ring.size(); ++i)
		{
			f << centre << r.ring[i] << r.ring[(i + 1) % r.ring.size()];
			paint << p;
		}
	}
	for(int qi = 0; qi < quads.size(); ++qi)
	{
		if(inRect[qi] >= 0)
			continue;
		const HullQuad& q = quads[qi];
		f << q.corner[0] << q.corner[1] << q.corner[2] << q.corner[0] << q.corner[2] << q.corner[3];
		paint << q.paint << q.paint;
	}

	// The corners no face has now go.
	QVector<int> remap(mesh.v.size(), -1);
	QVector<AuPoint> v;
	v.reserve(mesh.v.size());
	for(int& vi : f)
	{
		if(remap[vi] < 0)
		{
			remap[vi] = v.size();
			v << mesh.v[vi];
		}
		vi = remap[vi];
	}
	mesh.v = v;
	mesh.f = f;
	mesh.paint = paint;
}

// The angular hull (TriPlan::hullStyle "angular"), made from a field rather
// than from the prisms of the triangles, so that a slope that does not change
// comes out as one flat panel instead of a sawtooth.
//
// Each deck that has hull gets the signed distance to its drawn outline in
// the plan (negative inside). The hull is everything within the skin of:
//   - each deck's outline, straight up from its floor to its ceiling (the
//     drawn hull is the least the hull may be), and
//   - between two decks next to each other that both have hull, the outline
//     blended from one deck's to the other's over the height of each of the
//     two decks: where the deck above is narrower the ledge rises from the
//     lower deck's edge to the top of the deck above, where it is wider its
//     underside falls to the bottom of the deck below (as SlopeBetweenDecks).
// An empty deck between two others is left a gap (the user: such gaps are
// meant). Two straight edges, one above the other, blend into a plane.
//
// The surface is taken from a grid of cubes, the faces between the cubes in
// and out of the hull, and every corner of those faces is put where the
// planes of the surface round it meet (dual contouring), so that the edges
// and corners stay sharp and the flat panels flat; then the flat areas are
// merged (DecimateHull with a small limit, in BuildPlanHull).
static IndexedMesh AngularHullMesh(const TriPlan& plan, const QVector<bool>& hullTris, QStringList* notes = 0)
{
	const int W = plan.Width(), D = plan.Depth(), decks = plan.Decks();
	const double cell = plan.cellFeet, deckH = plan.deckFeet;
	// The skin: the field less the skin. The plan distance is in the octagon
	// norm, so the corners grown by it are cut off at 45 degrees, not round;
	// above and below it is the band, so flat. (Grown afterwards instead
	// (OffsetMitred), the many nearly flat faces of the grid's surface
	// crumpled it.)
	const double skin = qMax(0.0, plan.skinFeet);
	// How far apart two edges, one on each deck, may be for the hull to
	// slope from one to the other: further apart, it steps. Without a limit
	// every part of a deck blended with every part of the next, which made
	// curved fillets between parts (a wing and the body beside it).
	const double reach = cell * 1.5;
	// The cubes are a quarter of a cell, bigger on a hull so big that they
	// would not fit in memory: the lighthouse_v3 plan (220 by 220 cells of
	// 5 ft, 96 decks) wanted 613 million cubes, 2.4 GB for their values
	// alone, past what one Qt container holds; the std::bad_alloc on the
	// designer's worker thread ended the program (4 Dec 2026). The distance
	// fields are on a grid of half a cube, so they shrink with it.
	const double kMostCubes = 250e6;
	double h = cell / 4;
	{
		const double cubes = (W * cell / h + 8) * (D * cell / h + 8) * (decks * deckH / h + 8);
		if(cubes > kMostCubes)
		{
			h *= std::cbrt(cubes / kMostCubes);
			if(notes)
				*notes << QString("The hull is so big that its angular shape was worked out in steps of %1 ft "
						"instead of %2 ft (to fit in memory): small details may come out a little rounder.")
						.arg(h, 0, 'f', 2).arg(cell / 4, 0, 'f', 2);
		}
	}
	auto isHull = [&](const TriRef& t) {
		return plan.Valid(t) && hullTris[((t.deck * D + t.cy) * W + t.cx) * 4 + t.k];
	};

	// The plan's distance fields, one per deck, on a grid of half the cube.
	const QPointF c0 = plan.Corner(0, 0), c1 = plan.Corner(W, D);
	const double s = h / 2, margin = skin + 4 * h;
	const double gx0 = qMin(c0.x(), c1.x()) - margin, gy0 = qMin(c0.y(), c1.y()) - margin;
	const int gnx = int(ceil((fabs(c1.x() - c0.x()) + 2 * margin) / s)) + 1;
	const int gny = int(ceil((fabs(c1.y() - c0.y()) + 2 * margin) / s)) + 1;
	QVector<bool> hasHull(decks, false);
	for(int d = 0; d < decks; ++d)
		for(int i = 0; i < W * D * 4 && !hasHull[d]; ++i)
			hasHull[d] = hullTris[d * W * D * 4 + i];
	// Whether a point of the plan is on a drawn triangle of deck d.
	auto onTriangle = [&](int d, const QPointF& q) {
		const int cx = int(floor((q.x() - c0.x()) / cell)), cy = int(floor((q.y() - c0.y()) / cell));
		if(cx < 0 || cy < 0 || cx >= W || cy >= D)
			return false;
		const QPointF c = plan.CellCentre(cx, cy);
		const double dx = q.x() - c.x(), dy = q.y() - c.y();
		const int k = fabs(dx) >= fabs(dy) ? (dx > 0 ? TRI_E : TRI_W) : (dy > 0 ? TRI_N : TRI_S);
		return isHull(TriRef(d, cx, cy, k));
	};
	// The plan's straight lines on one deck (PlanLine, #8) are part of that
	// deck's outline. Near a line (within a cell of it, which takes in the
	// staircase of cells drawn along a line of two cells along to one across,
	// and along its length) the deck's hull is the drawn side of the line, not
	// the drawn triangles, and the triangles' edges there give way to the
	// line: the side is then one flat face straight from the field, and the
	// slopes to the decks above and below run from the line too. (Pressing
	// the finished surface onto the line instead, as for the other styles,
	// left the small faces of the staircase crumpled, and pressed those
	// slopes upright.) A line with the drawn hull on both sides of it, or on
	// neither, has no side to follow and is left to PlanLineSnap.
	struct DeckLine { QPointF a, b, dir, out; double run; };
	QVector<QVector<DeckLine> > deckLines(decks);
	const double strip = cell;
	for(const PlanLine& line : plan.lines)
	{
		if(line.Slope() || line.deck0 < 0 || line.deck0 >= decks)
			continue;
		DeckLine l;
		l.a = plan.Corner(line.x0, line.y0);
		l.b = plan.Corner(line.x1, line.y1);
		const QPointF ab = l.b - l.a;
		l.run = sqrt(QPointF::dotProduct(ab, ab));
		if(l.run < 1e-9)
			continue;
		l.dir = ab / l.run;
		const QPointF right(l.dir.y(), -l.dir.x()), mid = (l.a + l.b) / 2;
		const bool hullRight = onTriangle(line.deck0, mid + right * (cell * 0.5));
		if(hullRight == onTriangle(line.deck0, mid - right * (cell * 0.5)))
			continue;
		l.out = hullRight ? -right : right;
		deckLines[line.deck0] << l;
	}
	// The line of deck d whose strip a point is in (the nearest), or none.
	auto lineAt = [&](int d, const QPointF& q) -> const DeckLine* {
		const DeckLine* nearest = 0;
		double best = strip;
		for(const DeckLine& l : deckLines[d])
		{
			const QPointF aq = q - l.a;
			const double along = QPointF::dotProduct(aq, l.dir);
			if(along < 0 || along > l.run)
				continue;
			const double side = fabs(QPointF::dotProduct(aq, l.out));
			if(side <= best)
			{
				best = side;
				nearest = &l;
			}
		}
		return nearest;
	};
	auto inDeck = [&](int d, const QPointF& q) {
		if(const DeckLine* l = lineAt(d, q))
			return QPointF::dotProduct(q - l->a, l->out) < 0;
		return onTriangle(d, q);
	};
	// Whether a point of the plan is in the hull of decks d0..d1.
	auto inDecks = [&](int d0, int d1, const QPointF& q) {
		for(int d = d0; d <= d1; ++d)
			if(inDeck(d, q))
				return true;
		return false;
	};
	// The outline of the hull of decks d0..d1 (one deck, or two seen from
	// above as one): the triangle edges with no hull across them, each with
	// the hull on its left; in buckets a cell wide, searched in rings outward.
	struct Outline
	{
		QVector<QLineF> edges;
		QVector<QVector<int> > bucket;
		QVector<int> ring;
		int bnx = 0, bny = 0;
	};
	const int bnx = int(ceil(gnx * s / cell)) + 1, bny = int(ceil(gny * s / cell)) + 1;
	auto outline = [&](int d0, int d1) {
		auto inRegion = [&](const TriRef& t) {
			if(!plan.Valid(t))
				return false;
			for(int d = d0; d <= d1; ++d)
				if(isHull(TriRef(d, t.cx, t.cy, t.k)))
					return true;
			return false;
		};
		Outline o;
		// The lines on the outline of these decks (not inside another of
		// them), each the hull on its left, and the triangle edges near
		// them left out.
		QVector<const DeckLine*> lines;
		for(int d = d0; d <= d1; ++d)
			for(const DeckLine& l : deckLines[d])
				if(!inDecks(d0, d1, (l.a + l.b) / 2 + l.out * (cell * 0.25)))
				{
					lines << &l;
					const bool leftIn = QPointF::dotProduct(QPointF(-l.dir.y(), l.dir.x()), l.out) < 0;
					o.edges << (leftIn ? QLineF(l.a, l.b) : QLineF(l.b, l.a));
				}
		auto nearLine = [&](const QPointF& q) {
			for(const DeckLine* l : lines)
			{
				const QPointF aq = q - l->a;
				const double along = QPointF::dotProduct(aq, l->dir);
				if(along > -1e-6 && along < l->run + 1e-6 && fabs(QPointF::dotProduct(aq, l->out)) <= strip)
					return true;
			}
			return false;
		};
		for(int cy = 0; cy < D; ++cy)
			for(int cx = 0; cx < W; ++cx)
				for(int k = 0; k < 4; ++k)
				{
					const TriRef t(d0, cx, cy, k);
					if(!inRegion(t))
						continue;
					QPointF c[3];
					plan.TriCorners(t, c);
					for(int e = 0; e < 3; ++e)
						if(!inRegion(plan.Across(t, e)) && !(nearLine(c[e]) && nearLine(c[(e + 1) % 3])))
							o.edges << QLineF(c[e], c[(e + 1) % 3]);
				}
		o.bnx = bnx;
		o.bny = bny;
		o.bucket.resize(bnx * bny);
		for(int e = 0; e < o.edges.size(); ++e)
		{
			const QLineF& l = o.edges[e];
			const int i0 = int(floor((qMin(l.x1(), l.x2()) - gx0) / cell)), i1 = int(floor((qMax(l.x1(), l.x2()) - gx0) / cell));
			const int j0 = int(floor((qMin(l.y1(), l.y2()) - gy0) / cell)), j1 = int(floor((qMax(l.y1(), l.y2()) - gy0) / cell));
			for(int j = qMax(0, j0); j <= qMin(bny - 1, j1); ++j)
				for(int i = qMax(0, i0); i <= qMin(bnx - 1, i1); ++i)
					o.bucket[j * bnx + i] << e;
		}
		// How many rings out from each bucket the first edge is, so that the
		// many points far from any (a hundred decks' insides) are done at once.
		o.ring.fill(bnx + bny, bnx * bny);
		for(int pass = 0; pass < 2; ++pass)
			for(int n = 0; n < bnx * bny; ++n)
			{
				const int at = pass ? bnx * bny - 1 - n : n, i = at % bnx, j = at / bnx, back = pass ? 1 : -1;
				int r = o.bucket.at(at).isEmpty() ? o.ring.at(at) : 0;
				if(i + back >= 0 && i + back < bnx)
					r = qMin(r, o.ring.at(at + back) + 1);
				if(j + back >= 0 && j + back < bny)
					for(int x = qMax(0, i - 1); x <= qMin(bnx - 1, i + 1); ++x)
						r = qMin(r, o.ring.at((j + back) * bnx + x) + 1);
				o.ring[at] = r;
			}
		return o;
	};
	// How far from the outline the distances are needed: the shape only
	// looks at them near the skin and within the reach of a slope; further
	// out only their sign counts. Searching all the way for every point was
	// as slow as the square of the size (a small mast deck over a long hull:
	// most of its field is hundreds of cells from its outline).
	const double farDist = reach + skin + 4 * cell;
	const int farRings = int(ceil(farDist / cell)) + 2;
	// The edges near a point, ring by ring, until 'done' says the rest are
	// further than the ring, or the rings are further than 'far'.
	auto nearEdges = [&](const Outline& o, const QPointF& q, const std::function<void(const QLineF&)>& visit,
						 const std::function<double()>& best) {
		const int bi = int(floor((q.x() - gx0) / cell)), bj = int(floor((q.y() - gy0) / cell));
		const bool on = bi >= 0 && bj >= 0 && bi < o.bnx && bj < o.bny;
		for(int r = on ? o.ring.at(bj * o.bnx + bi) : 0; r < qMin(qMax(o.bnx, o.bny), farRings); ++r)
		{
			for(int y = bj - r; y <= bj + r; ++y)
				for(int x = bi - r; x <= bi + r; ++x)
				{
					if(qMax(abs(x - bi), abs(y - bj)) != r || x < 0 || y < 0 || x >= o.bnx || y >= o.bny)
						continue;
					for(int e : o.bucket[y * o.bnx + x])
						visit(o.edges[e]);
				}
			if(best() <= r * cell)
				break;
		}
	};
	// The distance in the octagon norm, not the round one: the plan's edges
	// go only along the grid and its diagonals, so in this norm the distance
	// is flat in pieces everywhere, round corners too (they come out cut off
	// at 45 degrees), and so is every blend of two decks; with round
	// distances the corners of a slope twisted.
	auto norm = [](double x, double y) {
		x = fabs(x); y = fabs(y);
		return qMax(qMax(x, y), (x + y) * M_SQRT1_2);
	};
	auto segDist = [&norm](const QPointF& q, const QLineF& l) {
		// Convex and flat in pieces along the segment: smallest at an end or
		// where a part of the norm changes over.
		const QPointF a = l.p1(), ab = l.p2() - l.p1(), aq = q - a;
		double best = qMin(norm(aq.x(), aq.y()), norm(q.x() - l.x2(), q.y() - l.y2()));
		const double us[4] = { ab.x() != 0 ? aq.x() / ab.x() : -1, ab.y() != 0 ? aq.y() / ab.y() : -1,
							   ab.x() + ab.y() != 0 ? (aq.x() + aq.y()) / (ab.x() + ab.y()) : -1,
							   ab.x() - ab.y() != 0 ? (aq.x() - aq.y()) / (ab.x() - ab.y()) : -1 };
		for(double u : us)
			if(u > 0 && u < 1)
				best = qMin(best, norm(aq.x() - ab.x() * u, aq.y() - ab.y() * u));
		return best;
	};
	// The signed distance to the outline of decks d0..d1 (negative inside).
	//
	// With 'away' a deck: in the part of the outline that is not that deck,
	// the distance is measured straight away from that deck instead, to
	// where the outline ends. That is how wide the slope between the two is
	// there: the nearest edge may be another one (beside the end of a bar
	// that moves over each deck, it was the bar's end, and the slope came
	// out as stairs there).
	auto planField = [&](int d0, int d1, int away) {
		const Outline o = outline(d0, d1);
		Outline from;
		if(away >= 0)
			from = outline(away, away);
		QVector<float> field(gnx * gny);
		for(int j = 0; j < gny; ++j)
			for(int i = 0; i < gnx; ++i)
			{
				const QPointF q(gx0 + i * s, gy0 + j * s);
				const bool inside = inDecks(d0, d1, q);
				if(inside && away >= 0 && !inDecks(away, away, q))
				{
					// The way away from the deck: from the nearest point of its
					// outline (round distance), or out across the nearest edge
					// where the point is on it.
					double bestD = 1e30;
					QPointF dir(0, 0);
					nearEdges(from, q, [&](const QLineF& l) {
						const QPointF a = l.p1(), ab = l.p2() - l.p1();
						const double len2 = QPointF::dotProduct(ab, ab);
						const double u = len2 > 0 ? qBound(0.0, QPointF::dotProduct(q - a, ab) / len2, 1.0) : 0.0;
						const QPointF dd = q - (a + ab * u);
						const double dist = sqrt(QPointF::dotProduct(dd, dd));
						if(dist < bestD - 1e-9)
						{
							bestD = dist;
							const double len = sqrt(len2);
							// Out of the hull: the right of the edge.
							dir = dist > 1e-6 && (u <= 0 || u >= 1) ? dd / dist : QPointF(ab.y(), -ab.x()) / qMax(len, 1e-12);
						}
					}, [&]() { return bestD; });
					if(bestD <= farDist)
					{
						double run = 0;
						const double step = s / 4;
						while(run < 4 * reach && inDecks(d0, d1, q + dir * (run + step)))
							run += step;
						field[j * gnx + i] = float(-(run + step * 0.5));
						continue;
					}
				}
				double best = 1e30;
				nearEdges(o, q, [&](const QLineF& l) { best = qMin(best, segDist(q, l)); }, [&]() { return best; });
				best = qMin(best, farDist);
				field[j * gnx + i] = float(inside ? -best : best);
			}
		return field;
	};
	// Each deck's own outline (g), and each deck's together with the one
	// above, seen from each of the two (pairDown: in the part that is the
	// deck above only, measured away from the deck below; pairUp the other
	// way round). The slopes blend a deck's outline with the pair's, not with
	// the other deck's: a point of the deck above that is not over the deck
	// below is then measured to the edge the slope runs to, not to the
	// nearest edge of its own deck, which may be the one over the deck
	// below's edge (a strut that moves over by its own width each deck: the
	// two decks' distances were equal and opposite, and the slope crumpled).
	//
	// A field depends only on the drawn hull of its decks, and the decks of a
	// building are mostly the same: each different one is worked out once,
	// the different ones side by side on the processor's cores (a 120 by 120
	// cell box of 10 decks: 5 fields instead of 28, 12 s down to well under).
	QVector<QVector<float> > g(decks), pairDown(decks), pairUp(decks);
	struct FieldJob { int d0, d1, away; QVector<QVector<float>*> into; };
	QVector<FieldJob> jobs;
	QHash<QByteArray, int> jobOf;
	const int deckTris = W * D * 4;
	auto want = [&](int d0, int d1, int away, QVector<float>* into) {
		QByteArray key;
		key.reserve((d1 - d0 + 1) * deckTris + 1);
		key.append(char(away < 0 ? 0 : away - d0 + 1));
		for(int d = d0; d <= d1; ++d)
		{
			for(int i = 0; i < deckTris; ++i)
				key.append(hullTris[d * deckTris + i] ? '1' : '0');
			for(const DeckLine& l : deckLines[d])
				key.append(QString(";%1,%2,%3,%4,%5").arg(l.a.x()).arg(l.a.y()).arg(l.b.x()).arg(l.b.y())
						.arg(l.out.x()).toLatin1());
			key.append('|');
		}
		const int at = jobOf.value(key, -1);
		if(at >= 0)
		{
			jobs[at].into << into;
			return;
		}
		jobOf.insert(key, jobs.size());
		FieldJob job;
		job.d0 = d0;
		job.d1 = d1;
		job.away = away;
		job.into << into;
		jobs << job;
	};
	for(int d = 0; d < decks; ++d)
	{
		if(hasHull[d])
			want(d, d, -1, &g[d]);
		if(hasHull[d] && d + 1 < decks && hasHull[d + 1])
		{
			want(d, d + 1, d, &pairDown[d]);
			want(d, d + 1, d + 1, &pairUp[d]);
		}
	}
	jobOf.clear();
	{
		QVector<QVector<float> > results(jobs.size());
		std::atomic<int> next(0);
		auto worker = [&]() {
			for(int j = next++; j < jobs.size(); j = next++)
				results[j] = planField(jobs[j].d0, jobs[j].d1, jobs[j].away);
		};
		const int threads = qBound(1, int(std::thread::hardware_concurrency()), qMax(1, jobs.size()));
		std::vector<std::thread> pool;
		for(int t = 1; t < threads; ++t)
			pool.emplace_back(worker);
		worker();
		for(std::thread& t : pool)
			t.join();
		for(int j = 0; j < jobs.size(); ++j)
			for(QVector<float>* into : jobs[j].into)
				*into = results[j];
	}
	auto sample = [&](const QVector<float>& field, double x, double y) -> double {
		const double fx = (x - gx0) / s, fy = (y - gy0) / s;
		if(fx < 0 || fy < 0 || fx >= gnx - 1 || fy >= gny - 1)
			return 1e4;
		const int i = int(fx), j = int(fy);
		const double u = fx - i, v = fy - j;
		const float* f = field.constData() + j * gnx + i;
		return (f[0] * (1 - u) + f[1] * u) * (1 - v) + (f[gnx] * (1 - u) + f[gnx + 1] * u) * v;
	};
	auto G = [&](int d, double x, double y) { return sample(g[d], x, y); };
	// How far z is outside deck d's height (negative inside).
	auto band = [&](int d, double z) { return qMax(d * deckH - z, z - (d + 1) * deckH); };
	// The skin: on the plan distances, and above and below a deck where no
	// slope goes on from it (the slope's own skin covers it there: a deck's
	// box grown up by the skin stood out of the slope as a step at every
	// deck).
	auto sloping = [&](int d, int other, double x, double y) {
		return other >= 0 && other < decks && hasHull[other] && G(other, x, y) <= reach && G(d, x, y) <= reach;
	};
	auto F = [&](const AuPoint& p) -> double {
		const int dlo = qMax(0, int(floor((p.z - skin - 2 * h) / deckH)) - 1);
		const int dhi = qMin(decks - 1, int(floor((p.z + skin + 2 * h) / deckH)) + 1);
		double best = 1e4;
		for(int d = dlo; d <= dhi; ++d)
		{
			if(!hasHull[d])
				continue;
			const double gd = G(d, p.x, p.y);
			const double below = sloping(d, d - 1, p.x, p.y) ? 0 : skin, above = sloping(d, d + 1, p.x, p.y) ? 0 : skin;
			best = qMin(best, qMax(gd - skin, qMax(d * deckH - below - p.z, p.z - (d + 1) * deckH - above)));
			if(d + 1 >= decks || !hasHull[d + 1])
				continue;
			const double gu = G(d + 1, p.x, p.y);
			const double withinReach = qMax(gd, gu) - reach;
			// The underside of the deck above, falling over the deck below's
			// height, and the ledge of the deck below, rising over the deck
			// above's.
			const double t0 = qBound(0.0, (p.z - d * deckH) / deckH, 1.0);
			best = qMin(best, qMax(qMax((1 - t0) * gd + t0 * sample(pairDown[d], p.x, p.y) - skin, band(d, p.z)), withinReach));
			const double t1 = qBound(0.0, (p.z - (d + 1) * deckH) / deckH, 1.0);
			best = qMin(best, qMax(qMax((1 - t1) * sample(pairUp[d], p.x, p.y) + t1 * gu - skin, band(d + 1, p.z)), withinReach));
		}
		return best;
	};

	// The cubes.
	const double zTop = decks * deckH;
	const AuPoint origin(gx0 + 2 * h, gy0 + 2 * h, -skin - 3 * h);
	const int nx = int(ceil((gnx - 1) * s / h)) - 4, ny = int(ceil((gny - 1) * s / h)) - 4,
			nz = int(ceil((zTop + 2 * skin + 6 * h) / h));
	if(nx <= 0 || ny <= 0 || nz <= 0)
		return IndexedMesh();
	auto index = [nx, ny](int i, int j, int k) { return (qint64(k) * ny + j) * nx + i; };
	auto centreOf = [&](int i, int j, int k) { return origin + AuPoint(i + .5, j + .5, k + .5) * h; };
	std::vector<float> value(size_t(nx) * ny * nz);	// Past 2^31 values a QVector cannot hold them.
	float* const valueAt = value.data();
	ParallelFor(nz, [&](int k) {		// A layer of cubes each.
		for(int j = 0; j < ny; ++j)
			for(int i = 0; i < nx; ++i)
			{
				const bool border = i == 0 || j == 0 || k == 0 || i == nx - 1 || j == ny - 1 || k == nz - 1;
				valueAt[index(i, j, k)] = border ? 1.f : float(F(centreOf(i, j, k)));
			}
	});
	auto in = [&](int i, int j, int k) {
		return i >= 0 && j >= 0 && k >= 0 && i < nx && j < ny && k < nz && value[index(i, j, k)] < 0;
	};

	IndexedMesh mesh;
	QHash<qint64, int> cornerId;
	QVector<std::array<int, 3> > cornerAt;
	auto vertex = [&](int i, int j, int k) {
		const qint64 key = (qint64(k) * (ny + 1) + j) * (nx + 1) + i;
		QHash<qint64, int>::const_iterator it = cornerId.constFind(key);
		if(it != cornerId.constEnd())
			return it.value();
		const int id = mesh.v.size();
		mesh.v << origin + AuPoint(i, j, k) * h;
		cornerAt << std::array<int, 3>{ { i, j, k } };
		cornerId.insert(key, id);
		return id;
	};
	auto paintAt = [&](const AuPoint& p) { return HullPaintNear(plan, p, qMax(0.0, plan.skinFeet) + plan.cellFeet); };
	// Every face of a surface cube, as a quad: which way it faces (axis 0 x,
	// 1 y, 2 z, and the sign), the grid plane it lies in (layer) and its
	// place in that plane (u, w: j and k facing x, i and k facing y, i and j
	// facing z), for the greedy meshing after the corners are placed.
	typedef HullQuad Quad;
	QVector<Quad> quads;
	auto quad = [&](int a, int b, int c, int dd, int paint, int axis, int sign, int layer, int u, int w) {
		Quad q;
		q.corner[0] = a; q.corner[1] = b; q.corner[2] = c; q.corner[3] = dd;
		q.paint = paint;
		q.axis = qint8(axis);
		q.sign = qint8(sign);
		q.layer = layer;
		q.u = u;
		q.w = w;
		quads << q;
	};
	for(int k = 0; k < nz; ++k)
		for(int j = 0; j < ny; ++j)
			for(int i = 0; i < nx; ++i)
			{
				if(!in(i, j, k))
					continue;
				// The paint only for a cube on the surface: looking it up for
				// every cube inside took most of the time on a big building.
				if(in(i + 1, j, k) && in(i - 1, j, k) && in(i, j + 1, k) && in(i, j - 1, k) && in(i, j, k + 1)
						&& in(i, j, k - 1))
					continue;
				const int paint = paintAt(centreOf(i, j, k));
				if(!in(i + 1, j, k)) quad(vertex(i+1, j, k), vertex(i+1, j+1, k), vertex(i+1, j+1, k+1), vertex(i+1, j, k+1), paint, 0, 1, i + 1, j, k);
				if(!in(i - 1, j, k)) quad(vertex(i, j, k), vertex(i, j, k+1), vertex(i, j+1, k+1), vertex(i, j+1, k), paint, 0, -1, i, j, k);
				if(!in(i, j + 1, k)) quad(vertex(i, j+1, k), vertex(i, j+1, k+1), vertex(i+1, j+1, k+1), vertex(i+1, j+1, k), paint, 1, 1, j + 1, i, k);
				if(!in(i, j - 1, k)) quad(vertex(i, j, k), vertex(i+1, j, k), vertex(i+1, j, k+1), vertex(i, j, k+1), paint, 1, -1, j, i, k);
				if(!in(i, j, k + 1)) quad(vertex(i, j, k+1), vertex(i+1, j, k+1), vertex(i+1, j+1, k+1), vertex(i, j+1, k+1), paint, 2, 1, k + 1, i, j);
				if(!in(i, j, k - 1)) quad(vertex(i, j, k), vertex(i, j+1, k), vertex(i+1, j+1, k), vertex(i+1, j, k), paint, 2, -1, k, i, j);
			}

	// Every corner where the planes round it meet: the points where the
	// surface crosses the edges between the eight cube centres round the
	// corner, each with the surface's normal there; the point nearest to all
	// their planes (a little drawn to their middle, for the directions the
	// planes leave free), kept within the eight centres.
	const double eps = h * 0.05;
	auto normalAt = [&](const AuPoint& p) {
		AuPoint n(F(p + AuPoint(eps, 0, 0)) - F(p - AuPoint(eps, 0, 0)),
				  F(p + AuPoint(0, eps, 0)) - F(p - AuPoint(0, eps, 0)),
				  F(p + AuPoint(0, 0, eps)) - F(p - AuPoint(0, 0, eps)));
		const double len = n.Length();
		return len > 1e-12 ? n / len : AuPoint(0, 0, 0);
	};
	AuPoint* const placed = mesh.v.data();
	ParallelFor(mesh.v.size(), [&](int vi) {
		const int ci = cornerAt[vi][0], cj = cornerAt[vi][1], ck = cornerAt[vi][2];
		AuPoint cp[8];
		float f[8];
		for(int c = 0; c < 8; ++c)
		{
			const int i = ci - 1 + (c & 1), j = cj - 1 + ((c >> 1) & 1), k = ck - 1 + ((c >> 2) & 1);
			cp[c] = centreOf(i, j, k);
			f[c] = (i < 0 || j < 0 || k < 0 || i >= nx || j >= ny || k >= nz) ? 1.f : value[index(i, j, k)];
		}
		double A[3][3] = { { 0 } }, b[3] = { 0, 0, 0 };
		AuPoint mass(0, 0, 0);
		int crossings = 0;
		for(int c = 0; c < 8; ++c)
			for(int axis = 0; axis < 3; ++axis)
			{
				const int o = c | (1 << axis);
				if(o == c || (f[c] < 0) == (f[o] < 0))
					continue;
				// The crossing, found on the field itself (a few steps of the
				// false position method).
				AuPoint a = cp[c], e = cp[o];
				double fa = f[c], fe = f[o];
				AuPoint p = a + (e - a) * (fa / (fa - fe));
				for(int it = 0; it < 4; ++it)
				{
					const double fp = F(p);
					if(fabs(fp) < 1e-5)
						break;
					if((fp < 0) == (fa < 0)) { a = p; fa = fp; } else { e = p; fe = fp; }
					p = a + (e - a) * (fa / (fa - fe));
				}
				const AuPoint n = normalAt(p);
				const double nv[3] = { n.x, n.y, n.z };
				const double np = n.Dot(p);
				for(int r = 0; r < 3; ++r)
				{
					for(int q = 0; q < 3; ++q)
						A[r][q] += nv[r] * nv[q];
					b[r] += nv[r] * np;
				}
				mass = mass + p;
				++crossings;
			}
		if(crossings == 0)
			return;
		mass = mass / crossings;
		const double lambda = 0.05;
		const double mv[3] = { mass.x, mass.y, mass.z };
		for(int r = 0; r < 3; ++r)
		{
			A[r][r] += lambda;
			b[r] += lambda * mv[r];
		}
		auto det3 = [](const double m[3][3]) {
			return m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1]) - m[0][1] * (m[1][0] * m[2][2] - m[1][2] * m[2][0])
					+ m[0][2] * (m[1][0] * m[2][1] - m[1][1] * m[2][0]);
		};
		const double det = det3(A);
		AuPoint x = mass;
		if(fabs(det) > 1e-12)
		{
			double sol[3];
			for(int col = 0; col < 3; ++col)
			{
				double m[3][3];
				for(int r = 0; r < 3; ++r)
					for(int q = 0; q < 3; ++q)
						m[r][q] = q == col ? b[r] : A[r][q];
				sol[col] = det3(m) / det;
			}
			x = AuPoint(sol[0], sol[1], sol[2]);
		}
		const AuPoint corner = origin + AuPoint(ci, cj, ck) * h;
		const double lim = h * 0.5;
		x = AuPoint(qBound(corner.x - lim, x.x, corner.x + lim), qBound(corner.y - lim, x.y, corner.y + lim),
					qBound(corner.z - lim, x.z, corner.z + lim));
		placed[vi] = x;
	});
	GreedyMergeQuads(mesh, quads, cornerAt, origin, h);
	return mesh;
}

// The hull follows the plan's straight lines (PlanLine, #8). Each line is a
// plane: on one deck, upright along the line; between decks, through the
// line from the lower deck's floor to the upper deck's ceiling and level
// across it. The plane stands the skin out from the line, on the side the
// drawn hull is not on. A surface point is pressed onto it (straight across
// to it) when it is
//  - within the line's length, as seen from above (and the skin past its ends),
//  - within its decks (and their skin),
//  - near the plane (on one deck 1.5 cells and the skin, between decks a
//    deck's height as well: the steps the line replaces are that deep), and
//  - on the surface facing the plane's way, so that a roof or a floor beside
//    the line keeps its place while the edge along it and the steps under it
//    go onto the plane.
// Points only move, so the hull stays closed; a staircase comes out as a
// flat face. Returns how many lines changed the hull. With 'deckLinesDone'
// (the angular hull, whose field follows them already: AngularHullMesh) a
// line on one deck with the drawn hull on one side of it is left as it is,
// and counted.
static int PlanLineSnap(IndexedMesh& mesh, const TriPlan& plan, bool deckLinesDone)
{
	if(plan.lines.isEmpty() || mesh.Faces() == 0)
		return 0;
	const double cell = plan.cellFeet, deckH = plan.deckFeet, skin = qMax(0.0, plan.skinFeet);
	const QPointF c0 = plan.Corner(0, 0);
	// Whether the drawn hull is at a point.
	auto drawnAt = [&](const AuPoint& q) {
		const int d = qBound(0, int(floor(q.z / deckH)), plan.Decks() - 1);
		const int cx = int(floor((q.x - c0.x()) / cell)), cy = int(floor((q.y - c0.y()) / cell));
		if(cx < 0 || cy < 0 || cx >= plan.Width() || cy >= plan.Depth())
			return false;
		const QPointF c = plan.CellCentre(cx, cy);
		const double dx = q.x - c.x(), dy = q.y - c.y();
		const int k = fabs(dx) >= fabs(dy) ? (dx > 0 ? TRI_E : TRI_W) : (dy > 0 ? TRI_N : TRI_S);
		return plan.Hull(TriRef(d, cx, cy, k));
	};
	// The surface's way out at each point: each face weighted by its angle
	// there, not its area (a corner of a box is then as much its top as its
	// side, however big the merged side is).
	QVector<AuPoint> normal(mesh.v.size(), AuPoint(0, 0, 0));
	for(int fi = 0; fi < mesh.Faces(); ++fi)
	{
		const AuPoint& a = mesh.v[mesh.f[fi * 3]];
		AuPoint n = (mesh.v[mesh.f[fi * 3 + 1]] - a).Cross(mesh.v[mesh.f[fi * 3 + 2]] - a);
		const double len = n.Length();
		if(len < 1e-12)
			continue;
		n = n / len;
		for(int c = 0; c < 3; ++c)
		{
			const AuPoint& p = mesh.v[mesh.f[fi * 3 + c]];
			AuPoint e1 = mesh.v[mesh.f[fi * 3 + (c + 1) % 3]] - p, e2 = mesh.v[mesh.f[fi * 3 + (c + 2) % 3]] - p;
			const double l1 = e1.Length(), l2 = e2.Length();
			if(l1 < 1e-12 || l2 < 1e-12)
				continue;
			const double angle = acos(qBound(-1.0, e1.Dot(e2) / (l1 * l2), 1.0));
			normal[mesh.f[fi * 3 + c]] = normal[mesh.f[fi * 3 + c]] + n * angle;
		}
	}
	for(AuPoint& n : normal)
	{
		const double len = n.Length();
		n = len > 1e-12 ? n / len : AuPoint(0, 0, 0);
	}
	int changed = 0;
	for(const PlanLine& line : plan.lines)
	{
		const bool slope = line.Slope();
		const int lo = qMin(line.deck0, line.deck1), hi = qMax(line.deck0, line.deck1);
		const QPointF pa = plan.Corner(line.x0, line.y0), pb = plan.Corner(line.x1, line.y1);
		// The lower end at the lower deck's floor, the upper at the upper's ceiling.
		const bool aLow = line.deck0 <= line.deck1;
		AuPoint a(pa.x(), pa.y(), slope ? (aLow ? lo : hi + 1) * deckH : 0);
		AuPoint b(pb.x(), pb.y(), slope ? (aLow ? hi + 1 : lo) * deckH : 0);
		const AuPoint t = b - a;
		const AuPoint flat(t.x, t.y, 0);
		const double run = flat.Length();
		if(run < 1e-9)
			continue;
		const AuPoint across = slope ? AuPoint(-t.y, t.x, 0) / run : AuPoint(0, 0, 1);
		AuPoint n = t.Cross(across);
		if(n.Length() < 1e-12)
			continue;
		n = n / n.Length();
		// Out is where the drawn hull is not: tried half a cell either side of
		// the middle (on one deck, at mid-deck).
		AuPoint mid = (a + b) * 0.5;
		if(!slope)
			mid.z = (lo + 0.5) * deckH;
		const bool plus = drawnAt(mid + n * (cell * 0.5)), minus = drawnAt(mid - n * (cell * 0.5));
		if(deckLinesDone && !slope && plus != minus)
		{
			++changed;
			continue;
		}
		if(plus && !minus)
			n = n * -1.0;
		const double offset = n.Dot(a) + skin;
		const double reach = cell * 1.5 + skin + (slope ? deckH : 0);
		const double z0 = lo * deckH - skin - 0.01, z1 = (hi + 1) * deckH + skin + 0.01;
		const AuPoint dir = flat / run;
		const double margin = cell * 0.25 + skin;		// The skin round the line's ends too.
		bool any = false;
		for(int vi = 0; vi < mesh.v.size(); ++vi)
		{
			const AuPoint& p = mesh.v[vi];
			if(p.z < z0 || p.z > z1)
				continue;
			const double along = (p - a).Dot(dir);
			if(along < -margin || along > run + margin)
				continue;
			const double s = n.Dot(p) - offset;
			if(fabs(s) > reach || fabs(s) < 1e-6)
				continue;
			if(normal[vi].Dot(n) < 0.3)
				continue;
			mesh.v[vi] = p - n * s;
			any = true;
		}
		if(any)
			++changed;
	}
	return changed;
}

// A corner's place, to a ten thousandth of a foot (the seams between pieces
// of a model, PlanHull's held corners).
static QString SeamKey(const AuPoint& p)
{
	return QString("%1,%2,%3").arg(qRound64(p.x * 1e4)).arg(qRound64(p.y * 1e4)).arg(qRound64(p.z * 1e4));
}

static PlanHull BuildPlanHullFresh(const TriPlan& plan, const PlanProgress& progress)
{
	PlanHull out;
	// The building pieces (#24) are hull too and count against the budget:
	// what they take (at the detail the build uses, PieceLod) is not left for
	// the hull, though never more than two thirds of it.
	const int pieceFaces = PieceFaceBudget(plan);
	const int faceBudget = pieceFaces > 0 ? qMax(plan.maxFaces / 3, plan.maxFaces - pieceFaces) : plan.maxFaces;
	QSet<int> liveryPaints;		// Their edges are held still (PlanPaint::livery).
	for(int i = 0; i < plan.palette.size(); ++i)
		if(plan.palette.at(i).livery)
			liveryPaints.insert(i);
	auto tell = [&progress](const QString& what) {
		if(progress)
			progress(what, 0, 0);
	};
	const int rows = 2;
	auto zOf = [&plan, rows](int level) { return level * plan.deckFeet / rows; };
	// The model itself as the hull, when the plan was made from one and says
	// so (ModelHullMesh); else the drawn triangles.
	std::shared_ptr<SliceSolid> modelSolid;
	if(plan.model.IsSet() && plan.model.asHull)
	{
		QString error;
		modelSolid = ModelSolidFor(plan, error, progress);
		if(!modelSolid)
			out.notes << QString("The model %1 could not be read (%2), so the hull is made from the drawn triangles.")
					.arg(plan.model.file, error);
		else
		{
			QMutexLocker locked(&ModelCacheLock());
			out.notes << ModelThinNotes().value(ModelKey(plan.model, plan.cellFeet));
			if(out.notes.last().isEmpty())
				out.notes.removeLast();
		}
	}
	IndexedMesh mesh;
	bool directModel = false;		// The model's own faces (DirectModelMesh), not a grid copy.
	bool extraParts = false;		// And separate closed surfaces beside it (PlanHull::shell).
	bool joinedParts = false;		// Or joined to it in one surface ("joined").
	int modelFaces = 0;				// The model's own faces, when they are the hull.
	// Where pieces of the model touch along an edge (DirectModelMesh): those
	// corners are held where they are, so the pieces still meet there after
	// simplifying, and pieces that touch go into different hull parts.
	QVector<AuPoint> seamPoints;
	QSet<QString> seamKeys;
	auto heldOf = [&seamKeys](const IndexedMesh& m) {
		QVector<bool> held(m.v.size(), false);
		if(!seamKeys.isEmpty())
			for(int i = 0; i < m.v.size(); ++i)
				held[i] = seamKeys.contains(SeamKey(m.v[i]));
		return held;
	};
	// After a step that moves corners: the held ones put back.
	auto restoreHeld = [&seamKeys](IndexedMesh& m, const QVector<AuPoint>& before) {
		if(seamKeys.isEmpty())
			return;
		for(int i = 0; i < m.v.size() && i < before.size(); ++i)
			if(seamKeys.contains(SeamKey(before[i])))
				m.v[i] = before[i];
	};
	tell(modelSolid ? "Shaping the hull from the model" : "Building the hull from the drawn triangles");
	if(modelSolid)
	{
		// Sharp or smoothed, as the user chose (PlanModel::sharp).
		const std::shared_ptr<AuScTriList> tris = plan.model.sharp
				? ModelTrisFor(plan) : std::shared_ptr<AuScTriList>();
		// What it is built from (PlanModel::hullFrom): the model's own faces
		// where they can be, with what stands out as parts of their own
		// ("parts"), or the grid.
		const QString from = plan.model.hullFrom;
		const bool joining = from == "joined";
		const bool withParts = from == "parts" || joining;
		QString why;
		QVector<char> standOut;
		int holesClosed = 0;
		AuScTriList sheets;
		MeshUnionReport joinedPieces;
		QString fillNote;
		// A model of more than a million faces (a scan, or a model made for
		// printing) is not tried as it is: making so many faces one closed
		// surface took minutes and gigabytes, only for the hull to come from
		// the grid in the end, far over the face budget as it was (a model
		// of 9.3 million faces, 12 December 2026).
		const int kMostOwnFaces = 1000000;
		int ownFaces = tris ? tris->size() : 0;
		{
			// A model thinned as it was read (ThinHugeModel) counts by its faces before.
			QMutexLocker locked(&ModelCacheLock());
			ownFaces = qMax(ownFaces, ModelOriginalFaces().value(ModelKey(plan.model, plan.cellFeet)));
		}
		if(tris && from != "grid" && ownFaces > kMostOwnFaces)
			why = QString("it has %1 faces, more than the %2 that can be made into one surface in good time")
					.arg(ownFaces).arg(kMostOwnFaces);
		if(tris && from != "grid" && ownFaces <= kMostOwnFaces
				&& DirectModelMesh(plan, *modelSolid, *tris, mesh, why, withParts ? &standOut : 0,
				&seamPoints, &holesClosed, &sheets, &joinedPieces, plan.model.fillHollow, &fillNote))
		{
			if(joinedPieces.pieces > 0)
			{
				QStringList first;
				if(joinedPieces.turned)
					first << QString("%1 with faces turned the right way round").arg(joinedPieces.turned);
				if(joinedPieces.lidded)
					first << QString("%1 with lids over holes").arg(joinedPieces.lidded);
				if(joinedPieces.split)
					first << QString("%1 folded into itself, sheet by sheet").arg(joinedPieces.split);
				out.notes << QString("The model is %1 piece(s) pushed into each other (as models for printing are): they were "
									 "joined into one surface%2%3%4.").arg(joinedPieces.pieces)
								 .arg(first.isEmpty() ? QString() : QString(", closed first: %1").arg(first.join(", ")))
								 .arg(joinedPieces.thin ? QString("; %1 band(s) of a single surface with no thickness (%2 "
																  "triangle(s)) are no solid: they were kept as a plain part seen from both "
																  "sides, which adds no hull volume").arg(joinedPieces.thin)
												  .arg(joinedPieces.thinFaces) : QString())
								 .arg(joinedPieces.dropped ? QString("; %1 that could not be closed (%2 of the model's %3 faces) "
																	 "were left out").arg(joinedPieces.dropped)
															 .arg(joinedPieces.droppedFaces).arg(joinedPieces.faces) : QString());
			}
			directModel = true;
			modelFaces = mesh.Faces();
			if(!fillNote.isEmpty())
				out.notes << fillNote;
			if(!sheets.isEmpty())
			{
				out.sheets = sheets;
				for(const AuScTri& t : sheets)
					out.sheetPaint << HullPaintNear(plan, (AuPoint(t.V0()) + AuPoint(t.V1()) + AuPoint(t.V2())) / 3.0,
							qMax(0.0, plan.skinFeet) + plan.cellFeet);
				if(sheets.size() > joinedPieces.thinFaces)
					out.notes << QString("The model's flat sheets with no thickness (such as solar wings), %1 triangle(s): no hull "
										 "can hold them, so they are a plain part seen from both sides, which adds no hull volume.")
									 .arg(sheets.size() - joinedPieces.thinFaces);
			}
			if(holesClosed > 0)
				out.notes << QString("The model had holes (%1 open edges, such as the open ends of tubes): lids were put "
									 "over them.").arg(holesClosed);
			for(const AuPoint& p : seamPoints)
				seamKeys.insert(SeamKey(p));
			if(!why.isEmpty())
				out.notes << QString("The model's wall is thinner than the skin (%1 ft) by these rooms: %2.")
						.arg(plan.skinFeet, 0, 'f', 1).arg(why);
			const int hand = standOut.count(1), rooms = standOut.count(2);
			if(hand + rooms > 0)
			{
				tell("Building what stands out of the model");
				IndexedMesh extra = ModelHullMesh(plan, *modelSolid, tris.get(), progress, &standOut);
				// "joined": one surface round both (the paint is put back
				// everywhere below, as on the model's own faces); else, or if
				// that fails, beside it as parts of their own.
				IndexedMesh joined;
				QString whyNot;
				if(joining)
					tell("Joining it to the model");
				if(joining && JoinMeshes(mesh, extra, joined, whyNot))
				{
					mesh = joined;
					joinedParts = true;
					out.notes << QString("Standing out of the model, joined to it in one surface: %1 hull "
										 "triangle(s) drawn by hand and %2 room triangle(s) poking out; %3 faces before "
										 "simplifying.").arg(hand).arg(rooms).arg(mesh.Faces());
				}
				else
				{
					if(joining)
						out.notes << QString("What stands out of the model could not be joined to it (%1), so it is built "
											 "beside it as hull parts of their own.").arg(whyNot);
					const int base = mesh.v.size();
					mesh.v << extra.v;
					for(int i : extra.f)
						mesh.f << base + i;
					mesh.paint << extra.paint;
					extraParts = true;
					out.notes << QString("Standing out of the model, built as hull parts of their own: %1 hull triangle(s) drawn "
										 "by hand and %2 room triangle(s) poking out (%3 faces before simplifying).")
							.arg(hand).arg(rooms).arg(extra.Faces());
				}
			}
		}
		else
		{
			if(tris && from != "grid")
				out.notes << QString("The model's own faces could not be the hull (%1), so it was rebuilt from a grid of "
									 "small cubes, which rounds its edges a little.").arg(why);
			mesh = ModelHullMesh(plan, *modelSolid, tris.get(), progress);
		}
	}
	else
	{
		int added = 0;
		const QVector<bool> hullTris = ManifoldHull(plan, added);
		const int W = plan.Width(), D = plan.Depth();
		if(plan.hullStyle == "angular")
			mesh = AngularHullMesh(plan, hullTris, &out.notes);
		else
			mesh = BuildPrisms(plan, [&](const TriRef& t) { return hullTris[((t.deck * D + t.cy) * W + t.cx) * 4 + t.k]; },
					zOf, rows, true, false, [&plan](const TriRef& t) { return plan.Paint(t); });
		if(added > 0)
			out.notes << QString("%1 triangle(s) were added to the hull where parts of it met only along an edge "
								 "(the hull has to be one closed surface for the game).").arg(added);
	}
	if(mesh.Faces() == 0)
	{
		out.notes << "There is no hull yet: draw some triangles first.";
		return out;
	}
	if(directModel)
		out.notes << QString("The hull is the model %1, its own faces (%2)%3.")
				.arg(QFileInfo(plan.model.file).fileName()).arg(modelFaces)
				.arg(extraParts ? QString(", with what stands out of it beside it")
						: joinedParts ? QString(", joined with what stands out of it in one surface")
						: QString(": the rooms fit inside it"));
	else if(modelSolid)
		out.notes << QString("The hull is the model %1 (with a wall round the rooms): %2 faces before shaping.")
				.arg(QFileInfo(plan.model.file).fileName()).arg(mesh.Faces());
	else
	{
		const bool angular = plan.hullStyle == "angular";
		const bool classic = plan.hullStyle == "classic";
		if(plan.slopedDecks && !classic && !angular && plan.Decks() > 1 && !SlopeBetweenDecks(plan, mesh, zOf, rows))
			out.notes << "The hull could not be sloped between the decks (it would not be a closed surface), so it "
						 "steps from deck to deck.";
		if(plan.smoothing > 0 && !angular && !classic)
			Subdivide(mesh);
	}

	// How far each vertex may be rounded in: the skin, and more where there
	// is no room close by.
	const double base = qMax(0.0, plan.skinFeet - 0.25);
	const double maxExtra = plan.cellFeet * 0.75;
	struct RoomPoint { double x, y, z0, z1; };
	QVector<RoomPoint> roomPoints;
	// The room points by cell: only those within reach change a vertex's
	// allowance, and looking through all of them for every vertex took hours
	// on a big plan (160 x 160 cells, 47 decks: the user, 2026-11-25).
	const int gridW = plan.Width(), gridD = plan.Depth();
	QVector<QVector<int> > roomCells(gridW * gridD);
	for(int d = 0; d < plan.Decks(); ++d)
	{
		double z0, z1;
		RoomHeights(plan, d, z0, z1);
		for(int cy = 0; cy < plan.Depth(); ++cy)
			for(int cx = 0; cx < plan.Width(); ++cx)
				for(int k = 0; k < 4; ++k)
				{
					const TriRef t(d, cx, cy, k);
					if(plan.Room(t) < 0)
						continue;
					const QPointF c = plan.TriCentre(t);
					roomCells[cy * gridW + cx] << roomPoints.size();
					roomPoints << RoomPoint{ c.x(), c.y(), z0, z1 };
				}
	}
	// The model's own surface is the hull already (ModelHullMesh grew the
	// drawn part by the skin): not inflated or smoothed again, only its
	// slivers taken away (marching tetrahedra leave many; nothing may move
	// more than a twentieth of a cube for it).
	const bool angularField = !modelSolid && plan.hullStyle == "angular";
	if(modelSolid || angularField)
	{
		DumpHull(mesh, "raw");
		tell(QString("Taking the slivers out of %1 faces").arg(mesh.Faces()));
		{
			const QVector<bool> held = heldOf(mesh);
			DecimateHull(mesh, 0, QVector<double>(mesh.v.size(), 1e9), QVector<double>() << plan.cellFeet / 80,
					0, 0, 0, 0, 0, &held);
		}
		const int before = mesh.Faces();
		// The model's own surface may lie further from the drawn triangles than
		// the grid's (which follows them), and its faces are big: the cuts
		// reach further on it, and every face is painted again after.
		const int cuts = CutLiveries(mesh, plan, qMax(0.0, plan.skinFeet) + plan.cellFeet * (directModel ? 3 : 1), directModel);
		DumpHull(mesh, "livery-cut");
		if(cuts)
		{
			const int cut = mesh.Faces();
			const QVector<bool> held = heldOf(mesh);
			DecimateHull(mesh, 0, QVector<double>(mesh.v.size(), 1e9), QVector<double>() << plan.cellFeet / 80,
					0, 0, 0, 0, &liveryPaints, &held);
			out.notes << QString("Livery colours: the hull was cut along their outline in %1 places (%2 faces more, "
								 "before merging).").arg(cuts).arg(cut - before);
		}
		// Colours drawn on the hull but not marked as liveries take the
		// hull's own triangles, which are much bigger than a cell: a pattern
		// drawn cell by cell (a logo) comes out in blotches.
		QSet<int> drawn;
		for(int deck = 0; deck < plan.Decks(); ++deck)
			for(int cy = 0; cy < plan.Depth(); ++cy)
				for(int cx = 0; cx < plan.Width(); ++cx)
					for(int k = 0; k < 4; ++k)
					{
						const TriRef t(deck, cx, cy, k);
						const int paint = plan.Paint(t);
						if(paint > 0 && plan.Hull(t) && !liveryPaints.contains(paint))
							drawn << paint;
					}
		if(!drawn.isEmpty())
		{
			QStringList names;
			for(int paint : drawn)
				if(paint < plan.palette.size())
					names << (plan.palette.at(paint).name.isEmpty() ? plan.palette.at(paint).colour.name() : plan.palette.at(paint).name);
			names.sort();
			out.notes << QString("Painted colours on a hull shaped from a model take whole hull triangles, so a pattern "
								 "drawn cell by cell comes out blotchy: %1. Tick Livery for them on the Paint page to cut "
								 "the hull along what you drew.").arg(names.join(", "));
		}
	}
	QVector<double> allowance(modelSolid || angularField ? 0 : mesh.v.size(), base + maxExtra);
	for(int i = 0; i < allowance.size(); ++i)
	{
		const AuPoint& p = mesh.v[i];
		double best = 1e30;
		// Farther than maxExtra + 0.5 changes nothing (the allowance is then
		// its most, as with no room at all): the cells within that, and one.
		const QPointF c0 = plan.Corner(0, 0);
		const int reach = int(ceil((maxExtra + 0.5) / plan.cellFeet)) + 1;
		const int pcx = int(floor((p.x - c0.x()) / plan.cellFeet)), pcy = int(floor((p.y - c0.y()) / plan.cellFeet));
		for(int cy = qMax(0, pcy - reach); cy <= qMin(gridD - 1, pcy + reach); ++cy)
			for(int cx = qMax(0, pcx - reach); cx <= qMin(gridW - 1, pcx + reach); ++cx)
				for(int index : roomCells.at(cy * gridW + cx))
		{
			const RoomPoint& r = roomPoints.at(index);
			const double dx = r.x - p.x, dy = r.y - p.y;
			const double dz = p.z < r.z0 ? r.z0 - p.z : (p.z > r.z1 ? p.z - r.z1 : 0.0);
			const double horizontal = qMax(0.0, sqrt(dx*dx + dy*dy) - plan.cellFeet * 0.5);
			best = qMin(best, sqrt(horizontal * horizontal + dz * dz));
		}
		if(best < 1e29)
			allowance[i] = base + qBound(0.0, best - 0.5, maxExtra);
	}

	if(!modelSolid && !angularField)
	{
		tell("Smoothing the hull");
		DumpHull(mesh, "raw");
		if(plan.hullStyle == "classic")
			OffsetMitred(mesh, plan.skinFeet);
		else
			InflateAndSmooth(mesh, plan.skinFeet, plan.smoothing, allowance);
	}
	DumpHull(mesh, "smoothed");
	if(!plan.lines.isEmpty())
	{
		tell("Laying the hull along the straight lines");
		const QVector<AuPoint> unsnapped = mesh.v;
		const int followed = PlanLineSnap(mesh, plan, angularField);
		restoreHeld(mesh, unsnapped);
		if(followed < plan.lines.size())
			out.notes << QString("%1 of the %2 straight lines found no hull near them to lay along them.")
					.arg(plan.lines.size() - followed).arg(plan.lines.size());
		DumpHull(mesh, "lines");
	}
	out.rawTriangles = mesh.Faces();
	tell(QString("Merging the flat areas of %1 faces").arg(mesh.Faces()));
	{
		const QVector<bool> held = heldOf(mesh);
		CollapseFlat(mesh, 0.0, 0.0, false, &held);
	}

	// Over the budget: simplified, the cheapest change to the shape first
	// (DecimateHull), keeping the surface closed, the paint edges where they
	// are and a wall round every room: the surface may come in towards a room
	// only as far as leaves half the skin (at least half a foot), and nowhere
	// further than 40 percent of a cell.
	const double maxMove = plan.cellFeet * 0.4;
	const double wall = qMax(0.5, plan.skinFeet * 0.5);
	// How far the surface may come in at each vertex: its distance to the
	// nearest room less the wall (no room near: only the move limits).
	auto inwardFor = [&](const IndexedMesh& m) {
		QVector<double> inward(m.v.size(), 1e9);
		for(int i = 0; i < m.v.size() && !roomPoints.isEmpty(); ++i)
		{
			const AuPoint& p = m.v[i];
			double best = 1e30;
			for(const RoomPoint& r : roomPoints)
			{
				const double dx = r.x - p.x, dy = r.y - p.y;
				const double dz = p.z < r.z0 ? r.z0 - p.z : (p.z > r.z1 ? p.z - r.z1 : 0.0);
				const double horizontal = qMax(0.0, sqrt(dx*dx + dy*dy) - plan.cellFeet * 0.5);
				best = qMin(best, sqrt(horizontal * horizontal + dz * dz));
			}
			inward[i] = qMax(0.0, best - wall);
		}
		return inward;
	};

	// Flat panels: the faces are grouped into panels facing one way each
	// (PanelPartition), the panels simplified within themselves with their
	// borders kept like paint edges, then pressed flat (FlattenPanels) and
	// merged. The panel goes into the paint index until the end.
	int regions = 0;
	if(plan.panels > 0 && mesh.Faces() > 0)
	{
		QVector<int> region;
		QVector<AuPoint> pn;
		QVector<double> pd;
		regions = PanelPartition(mesh, plan.panels, region, pn, pd);
		QVector<AuPoint> faceN(mesh.Faces());
		QVector<double> faceD(mesh.Faces());
		for(int fi = 0; fi < mesh.Faces(); ++fi)
		{
			faceN[fi] = pn[region[fi]];
			faceD[fi] = pd[region[fi]];
			mesh.paint[fi] = mesh.paint[fi] * regions + region[fi];
		}
		const int before = mesh.Faces();
		// Simplified within the panels, pressed flat, and again: pressing the
		// borders onto the lines where the panels meet puts their vertices in
		// a row, which the second round then takes away at no cost.
		// A flat panel on a curved hull stands off the curve in its middle (a
		// 50 ft panel on the test ellipsoid by about 7 ft), so the panels may
		// move the surface a whole cell; the rooms keep their wall all the
		// same. Three rounds: the ellipsoid in 100 panels, 1,054 faces after
		// one, 648 after three.
		const double panelMove = plan.cellFeet;
		const int rounds = 3;
		int simplified = 0;
		for(int round = 0; round < rounds; ++round)
		{
			if(progress)
				progress(QString("Making flat panels: round %1 of %2").arg(round + 1).arg(rounds), round, rounds);
			QVector<AuPoint> fn(mesh.Faces());
			QVector<double> fd(mesh.Faces());
			for(int fi = 0; fi < mesh.Faces(); ++fi)
			{
				fn[fi] = pn[mesh.paint[fi] % regions];
				fd[fi] = pd[mesh.paint[fi] % regions];
			}
			{
				const QVector<bool> held = heldOf(mesh);
				DecimateHull(mesh, 0, inwardFor(mesh), QVector<double>() << panelMove, 0, &fn, &fd, regions, &liveryPaints, &held);
			}
			if(round == 0)
				simplified = mesh.Faces();
			const QVector<AuPoint> unpressed = mesh.v;
			FlattenPanels(mesh, regions, pn, pd, inwardFor(mesh), panelMove);
			restoreHeld(mesh, unpressed);
		}
		{
			const QVector<bool> held = heldOf(mesh);
			CollapseFlat(mesh, 1.0, 0.1, false, &held);
		}
		out.notes << QString("Flat panels: %1 panels; the hull went from %2 to %3 faces (%4 after pressing them "
							 "flat and merging).").arg(regions).arg(before).arg(simplified).arg(mesh.Faces());
	}

	DumpHull(mesh, "merged");
	const int merged = mesh.Faces();
	if(mesh.Faces() > faceBudget)
		tell(QString("Simplifying %1 faces to %2").arg(mesh.Faces()).arg(faceBudget));
	if(mesh.Faces() > faceBudget)
	{
		QVector<double> inward = inwardFor(mesh);
		// Bigger ships may move further: the limit grows in steps up to one
		// percent of the hull's longest side, as far as the budget needs.
		AuPoint lo = mesh.v.first(), hi = lo;
		for(const AuPoint& p : mesh.v)
		{
			lo = lo.Min(p);
			hi = hi.Max(p);
		}
		const double longest = qMax(hi.x - lo.x, qMax(hi.y - lo.y, hi.z - lo.z));
		const double cap = qMax(maxMove, longest * 0.01);
		QVector<double> moves;
		for(double m = maxMove; m < cap * 1.0001; m *= 1.5)
			moves << qMin(m, cap);
		if(moves.last() < cap)
			moves << cap;
		for(int i = 0; i < inward.size(); ++i)
			inward[i] = qBound(0.0, inward[i], cap);
		double used = maxMove;
		auto checksum = [](const IndexedMesh& m) {
			double sum = 0;
			for(int i = 0; i < m.v.size(); ++i)
				sum += (i % 7 + 1) * (m.v[i].x + 3 * m.v[i].y + 7 * m.v[i].z);
			return QString("%1 v %2 f %3").arg(sum, 0, 'g', 15).arg(m.v.size()).arg(m.Faces());
		};
		if(!qgetenv("SHIPGEN_DEBUG").isEmpty())
			fprintf(stderr, "before decimate: %s inward %g\n", qPrintable(checksum(mesh)),
					std::accumulate(inward.begin(), inward.end(), 0.0));
		tell(QString("Simplifying %1 faces to %2 (the longest step on a big hull)").arg(mesh.Faces()).arg(faceBudget));
		const QVector<bool> held = heldOf(mesh);
		DecimateHull(mesh, faceBudget, inward, moves, &used, 0, 0, regions, &liveryPaints, &held);
		if(!qgetenv("SHIPGEN_DEBUG").isEmpty())
			fprintf(stderr, "after decimate: %s\n", qPrintable(checksum(mesh)));
		out.notes << QString("The hull had %1 faces after the flat areas were merged, more than the budget of %2; "
							 "simplified to %3 (moving the surface at most %4 ft, and keeping %5 ft of wall round "
							 "the rooms).").arg(merged).arg(faceBudget).arg(mesh.Faces()).arg(used, 0, 'f', 1)
							 .arg(wall, 0, 'f', 1);
		out.thinned = true;
	}

	// A hull from a model, within the budget: the faces that hardly shape it
	// taken away too (within a thousandth of the hull's length, at least 0.15
	// ft), so the blueprint is no bigger than the shape needs (the user,
	// 2026-12-12: a budget of 20,000 faces, the blueprint still as small as
	// it can be). A drawn hull keeps its faces as they were.
	if(modelSolid && mesh.Faces() > 0)
	{
		AuPoint lo = mesh.v.first(), hi = lo;
		for(const AuPoint& p : mesh.v)
		{
			lo = lo.Min(p);
			hi = hi.Max(p);
		}
		const double fine = qMax(0.15, qMax(hi.x - lo.x, qMax(hi.y - lo.y, hi.z - lo.z)) * 0.001);
		const int before = mesh.Faces();
		tell(QString("Taking away faces that hardly shape the hull: %1 faces").arg(before));
		QVector<double> inward = inwardFor(mesh);
		for(double& d : inward)
			d = qBound(0.0, d, fine);
		const QVector<bool> held = heldOf(mesh);
		DecimateHull(mesh, 0, inward, QVector<double>() << fine, 0, 0, 0, regions, &liveryPaints, &held);
		if(mesh.Faces() < before)
			out.notes << QString("Faces that hardly shape the hull were taken away (moving it at most %1 ft): "
								 "%2 faces instead of %3.").arg(fine, 0, 'f', 2).arg(mesh.Faces()).arg(before);
	}

	// Still over: merge areas that are nearly flat, a little more each time,
	// until it fits.
	const int simplified = mesh.Faces();
	static const double kSteps[][2] = { { 2, 0.05 }, { 4, 0.1 }, { 7, 0.2 }, { 11, 0.3 }, { 16, 0.45 }, { 22, 0.6 }, { 30, 0.8 } };
	double usedAngle = 0;
	for(const auto& step : kSteps)
	{
		tell(QString("Merging nearly flat areas: %1 faces").arg(mesh.Faces()));
		if(mesh.Faces() <= faceBudget)
			break;
		const QVector<bool> held = heldOf(mesh);
		CollapseFlat(mesh, step[0], step[1], false, &held);
		usedAngle = step[0];
	}
	if(usedAngle > 0)
	{
		out.thinned = true;
		out.notes << QString("The hull still had %1 faces, more than the budget of %2. "
							 "Nearly flat areas were merged too (up to %3 degrees), which leaves %4.")
						 .arg(simplified).arg(faceBudget).arg(usedAngle).arg(mesh.Faces());
	}
	if(mesh.Faces() > faceBudget)
		out.notes << QString("The hull still has %1 faces, more than the budget of %2. Less smoothing, a bigger cell "
							 "or a smaller ship would bring it down.").arg(mesh.Faces()).arg(faceBudget);
	if(regions > 0)
		for(int& p : mesh.paint)
			p /= regions;		// The panel out of the paint index again.
	DumpHull(mesh, "final");
	out.tris = ToTris(mesh);
	out.paint = mesh.paint;
	if(extraParts || !seamKeys.isEmpty())
	{
		// Each closed surface its own part (the model and what stands out of
		// it), or, where only pieces of the model touch, as few parts as keep
		// every two pieces that touch apart: the pieces joined through corners.
		QVector<int> parent(mesh.v.size());
		for(int i = 0; i < parent.size(); ++i)
			parent[i] = i;
		auto root = [&parent](int i) {
			while(parent[i] != i)
				i = parent[i] = parent[parent[i]];
			return i;
		};
		for(int fi = 0; fi < mesh.Faces(); ++fi)
			for(int j = 1; j < 3; ++j)
				parent[root(mesh.f[fi * 3 + j])] = root(mesh.f[fi * 3]);
		QMap<int, int> pieceOf;		// Root -> piece, in the order of the faces.
		for(int fi = 0; fi < mesh.Faces(); ++fi)
		{
			const int r = root(mesh.f[fi * 3]);
			if(!pieceOf.contains(r))
				pieceOf.insert(r, pieceOf.size());
		}
		QVector<int> shellOfPiece(pieceOf.size());
		if(extraParts)
			for(int p = 0; p < shellOfPiece.size(); ++p)
				shellOfPiece[p] = p;
		else
		{
			// The pieces that touch: they share a seam corner's place.
			QHash<QString, QSet<int> > piecesAt;
			for(int i = 0; i < mesh.v.size(); ++i)
			{
				const QString k = SeamKey(mesh.v[i]);
				if(seamKeys.contains(k))
					piecesAt[k].insert(pieceOf.value(root(i), -1));
			}
			QVector<QSet<int> > touching(pieceOf.size());
			for(const QSet<int>& at : piecesAt)
				for(int a : at)
					for(int b : at)
						if(a != b && a >= 0 && b >= 0)
							touching[a].insert(b);
			// Each piece in the first part none of the pieces it touches is in.
			for(int p = 0; p < shellOfPiece.size(); ++p)
			{
				QSet<int> taken;
				for(int q : touching[p])
					if(q < p)
						taken.insert(shellOfPiece[q]);
				int shell = 0;
				while(taken.contains(shell))
					++shell;
				shellOfPiece[p] = shell;
			}
		}
		out.shell.resize(mesh.Faces());
		int shells = 0;
		for(int fi = 0; fi < mesh.Faces(); ++fi)
		{
			out.shell[fi] = shellOfPiece[pieceOf.value(root(mesh.f[fi * 3]))];
			shells = qMax(shells, out.shell[fi] + 1);
		}
		if(shells < 2)
			out.shell.clear();
		else if(extraParts)
			out.notes << QString("The hull is %1 parts: the model and what stands out of it.").arg(shells);
		else
			out.notes << QString("The model's pieces touch along edges in %1 places: the hull is %2 parts, so that every "
								 "piece is a closed surface of its own; those edges were held where they are.")
							 .arg(seamPoints.size()).arg(shells);
	}
	const MeshSolidity solidity = AuditSolidity(out.tris);
	out.closed = solidity.Closed();
	if(!out.closed)
		out.notes << QString("The hull surface is not closed: %1 open and %2 non-manifold edges (where two "
							 "triangles meet only at a corner). Rooms near such a place cannot be checked exactly.")
						 .arg(solidity.openEdges).arg(solidity.nonManifoldEdges);

	// The model's own faces far too fine to come within the budget (a detailed
	// model: 176,000 faces simplified only to 109,000 within the move limit,
	// past the game's blueprint size limit): the grid of cubes, which always
	// comes within it, unless it does no better. A little over the budget
	// keeps the model's own, sharper faces.
	if(directModel && out.tris.size() > 2 * plan.maxFaces && plan.model.hullFrom != "grid")
	{
		TriPlan gridPlan = plan;
		gridPlan.model.hullFrom = "grid";
		PlanHull grid = BuildPlanHull(gridPlan, progress);
		if(grid.tris.size() < out.tris.size())
		{
			grid.notes.prepend(QString("The model's own faces came to %1 faces, more than the budget of %2, so the hull was "
									   "rebuilt from a grid of small cubes instead.").arg(out.tris.size()).arg(plan.maxFaces));
			return grid;
		}
	}
	return out;
}

static QVector<QVector<bool> > RoomableTrianglesFresh(const TriPlan& plan, const PlanHull& hull)
{
	QVector<QVector<bool> > out(plan.Decks());
	const SolidMesh solid(hull.tris);
	for(int d = 0; d < plan.Decks(); ++d)
	{
		out[d].fill(false, plan.Width() * plan.Depth() * 4);
		double z0, z1;
		RoomHeights(plan, d, z0, z1);
		for(int cy = 0; cy < plan.Depth(); ++cy)
			for(int cx = 0; cx < plan.Width(); ++cx)
				for(int k = 0; k < 4; ++k)
				{
					const TriRef t(d, cx, cy, k);
					if(!plan.Hull(t))
						continue;
					bool ok = true;
					if(solid.IsValid())
					{
						QPointF c[3];
						plan.TriCorners(t, c);
						const QPointF m = (c[0] + c[1] + c[2]) / 3.0;
						for(int j = 0; j < 4 && ok; ++j)
						{
							const QPointF q = j < 3 ? c[j] + (m - c[j]) * 0.02 : m;
							for(double z : { z0 + 0.05, z1 - 0.05 })
								if(!solid.Contains(AuPoint(q.x(), q.y(), z)))
								{
									ok = false;
									break;
								}
						}
					}
					out[d][(cy * plan.Width() + cx) * 4 + k] = ok;
				}
	}
	return out;
}

// The last few hulls shaped, by what they were shaped from (the user,
// 2026-12-14: painting should not shape the hull again; on a big ship that
// takes minutes). A hull depends on the plan less its pure paint
// (TriPlan::HullFingerprint), so a new colour, finish, texture, brush stroke
// or decal finds it here and only the faces are painted again. A livery cut
// or a change of which cell has which colour changes the fingerprint (the
// merging of flat areas keeps colour edges), and shapes the hull anew.
// The rooms' fit inside it (RoomableTriangles) is kept with it.
namespace {
struct HullCacheEntry
{
	QByteArray	key;
	PlanHull	hull;
	bool		haveRoomable = false;
	QVector<QVector<bool> >	roomable;
};
QMutex g_hullCacheLock;
QList<HullCacheEntry> g_hullCache;		// Newest first.
const int kHullCacheSize = 4;
bool g_hullCacheOn = true;
bool g_hullCacheReused = false;
}

void SetHullCache(bool on)
{
	QMutexLocker lock(&g_hullCacheLock);
	g_hullCacheOn = on;
	g_hullCache.clear();
}

bool HullCacheReused()
{
	QMutexLocker lock(&g_hullCacheLock);
	return g_hullCacheReused;
}

PlanHull BuildPlanHull(const TriPlan& plan, const PlanProgress& progress)
{
	QElapsedTimer timer;
	timer.start();
	QByteArray key;
	{
		QMutexLocker lock(&g_hullCacheLock);
		if(g_hullCacheOn)
		{
			key = plan.HullFingerprint();
			for(int i = 0; i < g_hullCache.size(); ++i)
				if(g_hullCache.at(i).key == key)
				{
					g_hullCache.move(i, 0);
					g_hullCacheReused = true;
					if(!qgetenv("SHIPGEN_DEBUG").isEmpty())
						fprintf(stderr, "hull: kept from the last shaping (%lld ms)\n", timer.elapsed());
					if(progress)
						progress("Using the hull shaped before", 0, 0);
					return g_hullCache.first().hull;
				}
		}
		g_hullCacheReused = false;
	}
	PlanHull hull = BuildPlanHullFresh(plan, progress);
	if(!qgetenv("SHIPGEN_DEBUG").isEmpty())
		fprintf(stderr, "hull: shaped (%lld ms)\n", timer.elapsed());
	if(!key.isEmpty())
	{
		QMutexLocker lock(&g_hullCacheLock);
		HullCacheEntry entry;
		entry.key = key;
		entry.hull = hull;
		g_hullCache.prepend(entry);
		while(g_hullCache.size() > kHullCacheSize)
			g_hullCache.removeLast();
	}
	return hull;
}

QVector<QVector<bool> > RoomableTriangles(const TriPlan& plan, const PlanHull& hull)
{
	QElapsedTimer timer;
	timer.start();
	QByteArray key;
	{
		QMutexLocker lock(&g_hullCacheLock);
		if(g_hullCacheOn)
		{
			key = plan.HullFingerprint();
			for(const HullCacheEntry& e : g_hullCache)
				if(e.key == key && e.haveRoomable && e.hull.tris.size() == hull.tris.size())
				{
					if(!qgetenv("SHIPGEN_DEBUG").isEmpty())
						fprintf(stderr, "roomable: kept (%lld ms)\n", timer.elapsed());
					return e.roomable;
				}
		}
	}
	const QVector<QVector<bool> > out = RoomableTrianglesFresh(plan, hull);
	if(!qgetenv("SHIPGEN_DEBUG").isEmpty())
		fprintf(stderr, "roomable: found (%lld ms)\n", timer.elapsed());
	if(!key.isEmpty())
	{
		QMutexLocker lock(&g_hullCacheLock);
		for(HullCacheEntry& e : g_hullCache)
			if(e.key == key && e.hull.tris.size() == hull.tris.size())
			{
				e.roomable = out;
				e.haveRoomable = true;
			}
	}
	return out;
}


// Where a ray from 'from' along 'dir' meets triangle abc (Moller and
// Trumbore): the distance along it, or a negative number when it misses.
static double RayHitsTriangle(const AuPoint& from, const AuPoint& dir, const AuPoint& a, const AuPoint& b, const AuPoint& c)
{
	const AuPoint e1 = b - a, e2 = c - a;
	const AuPoint p = dir.Cross(e2);
	const double det = e1.Dot(p);
	if(fabs(det) < 1e-12)
		return -1;
	const AuPoint t = from - a;
	const double u = t.Dot(p) / det;
	if(u < 0 || u > 1)
		return -1;
	const AuPoint q = t.Cross(e1);
	const double v = dir.Dot(q) / det;
	if(v < 0 || u + v > 1)
		return -1;
	return e2.Dot(q) / det;
}

// The point of triangle abc closest to p (Ericson, Real-Time Collision
// Detection, 5.1.5).
static AuPoint ClosestOnTriangle(const AuPoint& p, const AuPoint& a, const AuPoint& b, const AuPoint& c)
{
	const AuPoint ab = b - a, ac = c - a, ap = p - a;
	const double d1 = ab.Dot(ap), d2 = ac.Dot(ap);
	if(d1 <= 0 && d2 <= 0)
		return a;
	const AuPoint bp = p - b;
	const double d3 = ab.Dot(bp), d4 = ac.Dot(bp);
	if(d3 >= 0 && d4 <= d3)
		return b;
	const double vc = d1 * d4 - d3 * d2;
	if(vc <= 0 && d1 >= 0 && d3 <= 0)
		return a + ab * (d1 / (d1 - d3));
	const AuPoint cp = p - c;
	const double d5 = ab.Dot(cp), d6 = ac.Dot(cp);
	if(d6 >= 0 && d5 <= d6)
		return c;
	const double vb = d5 * d2 - d1 * d6;
	if(vb <= 0 && d2 >= 0 && d6 <= 0)
		return a + ac * (d2 / (d2 - d6));
	const double va = d3 * d6 - d5 * d4;
	if(va <= 0 && (d4 - d3) >= 0 && (d5 - d6) >= 0)
		return b + (c - b) * ((d4 - d3) / ((d4 - d3) + (d5 - d6)));
	const double denom = 1.0 / (va + vb + vc);
	return a + ab * (vb * denom) + ac * (vc * denom);
}

// The commodity of a generic vehicle spot's vehicle (PlanVehicles), or 0.
static qint16 VehicleCommodity(const QString& key)
{
	static const QHash<QString, COMMODITYID> ids = {
		{ "DirtBike", CID_DirtBike }, { "SUV", CID_SUV }, { "FarmMachinery", CID_FarmMachinery },
		{ "MineMachinery", CID_MineMachinery }, { "APC", CID_APC }, { "Tank", CID_Tank },
		{ "Helicopter", CID_Helicopter }, { "SpaceFighter", CID_SpaceFighter },
		{ "AdvSpaceFighter", CID_AdvSpaceFighter }, { "SpaceTransport", CID_SpaceTransport },
		{ "CommercialShip", CID_CommercialShip }, { "NavalShip", CID_NavalShip }, { "SailBoat", CID_SailBoat },
		{ "Submarine", CID_Submarine }, { "SpaceRocket", CID_SpaceRocket } };
	const PlanVehicle* v = FindPlanVehicle(key);
	return v ? (qint16)ids.value(v->key, CID_Invalid) : 0;
}

// The part a parking spot is built as. A generic vehicle spot is built as a
// ground parking spot and saved as a vehicle spot (VehicleSpotSave).
static AuScPart::PART_TYPE ParkingPartType(const PlanParking& spot)
{
	if(!spot.vehicle.isEmpty())
		return AuScPart::Part_GroundVehicleParkingSpot;
	if(spot.launcher)
		return AuScPart::Part_SpaceVehicleLauncher;
	if(spot.recovery)
		return AuScPart::Part_SpaceVehicleLandingSystem;
	return spot.spacecraft ? AuScPart::Part_SpacecraftParkingSpot
			: spot.rocket ? AuScPart::Part_RocketParkingSpot : spot.water ? AuScPart::Part_WaterVehicleParkingSpot
			: spot.space ? AuScPart::Part_SpaceVehicleParkingSpot : AuScPart::Part_GroundVehicleParkingSpot;
}

// Puts a parking spot's icon at 'loc', turned by 'rot' on 'plane'. A generic
// vehicle spot stands in a ground parking spot until it is saved, but is
// made as the game's own Vehicle Spot tool makes one: 0.82 m to each side of
// the spot (AuScVehicleSpot::IconLeft and the rest), not the ground spot's
// 6 by 12 m. Returns the turn the game stores with the spot
// (VehicleSpotSave::rotation): the same 'rot', as the game's tool does.
static double MakeParkingIcon(AuScIcon& icon, const PlanParking& spot, const AuPoint& loc, float rot, const AuMatrix4x4& plane)
{
	if(spot.vehicle.isEmpty())
	{
		icon.MakeIcon(loc, rot, plane);
		return 0;
	}
	double r = rot;
	while(r < -PI)
		r += PI * 2;
	while(r > PI)
		r -= PI * 2;
	AuMatrix4x4 at;
	at.Translate(loc);
	at.RotateZ(r);
	at.Rotate(plane.GetRotation());
	const double half = FeetPerMeter() * 0.82;
	icon.MakeScreen(AuPoint(-half, -half), AuPoint(half, half), AuMatrix4x4());
	icon.Transform(at);
	icon.SetFaceOpacity(.95f);
	return r;
}

// The turn a parking spot's icon is made with, so that its fore (the icon's
// own +y, where the game puts the vehicle's front) points where the spot
// faces (ParkingFacing): no turn faces port (the plan's +y), a quarter turn
// aft, and so on anticlockwise.
static float ParkingTurn(const PlanParking& spot)
{
	const int facing = ParkingFacing(spot);
	return float((facing == 0 ? -1 : facing - 1) * PI / 2);
}

// A launcher's way out (PlanParking::launcher): from the middle of its pad
// the way it faces, along two lines a quarter cell to either side of the
// grid line it starts on. Returns how far from the middle of the pad the
// way leaves the hull, plus a little, where the game is to put its exit
// (AuScSpaceVehicleLauncher::m_ExitLoc: "where the launcher exits the
// hull"); 'throughDoor' tells whether it leaves its room through a door on
// one of the lines (the game opens the doors in the way; a wall stops the
// vehicle).
static double LauncherWayOut(const TriPlan& plan, const PlanParking& spot, bool& throughDoor)
{
	static const int dx[4] = { 1, 0, -1, 0 }, dy[4] = { 0, 1, 0, -1 };
	static const int sideOut[4] = { TRI_E, TRI_N, TRI_W, TRI_S };
	const int facing = ParkingFacing(spot);
	const QPointF c = plan.Corner(spot.cx, spot.cy), dir(dx[facing], dy[facing]), side(-dir.y(), dir.x());
	const QPointF origin = plan.Corner(0, 0);
	const double cell = plan.cellFeet;
	const int room = plan.CellRoom(spot.deck, qBound(0, int(floor((c.x() + dir.x() * cell * .25 + side.x() * cell * .25 - origin.x()) / cell)),
			plan.Width() - 1), qBound(0, int(floor((c.y() + dir.y() * cell * .25 + side.y() * cell * .25 - origin.y()) / cell)), plan.Depth() - 1));
	double out = plan.ParkingSize(spot).x() > plan.ParkingSize(spot).y() ? plan.ParkingSize(spot).x() / 2 : plan.ParkingSize(spot).y() / 2;
	throughDoor = false;
	for(double offset : { .25, -.25 })
	{
		int px = -1, py = -1;
		bool inRoom = true;
		for(double t = 0; t < (plan.Width() + plan.Depth()) * cell; t += cell / 8)
		{
			const QPointF q = c + dir * t + side * (cell * offset);
			const int ix = int(floor((q.x() - origin.x()) / cell)), iy = int(floor((q.y() - origin.y()) / cell));
			if(ix < 0 || iy < 0 || ix >= plan.Width() || iy >= plan.Depth())
				break;
			if(ix == px && iy == py)
				continue;
			bool inside = false;
			for(int k = 0; k < 4 && !inside; ++k)
				inside = plan.Hull(TriRef(spot.deck, ix, iy, k)) || plan.Room(TriRef(spot.deck, ix, iy, k)) >= 0;
			if(inRoom && px >= 0 && plan.CellRoom(spot.deck, ix, iy) != room)
			{
				inRoom = false;
				if(plan.DoorAt(spot.deck, px, py, sideOut[facing]) >= 0)
					throughDoor = true;
			}
			if(inside)
			{
				// To the far edge of this cell, the way out.
				const QPointF lo = plan.Corner(ix, iy), hi = plan.Corner(ix + 1, iy + 1);
				const double edge = dir.x() > 0 ? hi.x() - c.x() : dir.x() < 0 ? c.x() - lo.x()
						: dir.y() > 0 ? hi.y() - c.y() : c.y() - lo.y();
				out = qMax(out, edge);
			}
			px = ix;
			py = iy;
		}
	}
	return out + 10.0;		// Past the skin.
}

// Gives a launcher its exit, where its way out leaves the hull, level with
// its pad at 'pad'; warns when the way out is not through a door.
static void SetLauncherExit(AuScSpaceVehicleLauncher& launcher, const TriPlan& plan, const PlanParking& spot,
		const AuPoint& pad, PlanBuildReport& report)
{
	static const double dx[4] = { 1, 0, -1, 0 }, dy[4] = { 0, 1, 0, -1 };
	bool throughDoor = false;
	const double out = LauncherWayOut(plan, spot, throughDoor);
	const int facing = ParkingFacing(spot);
	launcher.SetExitLoc(pad + AuPoint(dx[facing] * out, dy[facing] * out, 0));
	const bool inRoom = plan.CellRoom(spot.deck, qMin(spot.cx, plan.Width() - 1), qMin(spot.cy, plan.Depth() - 1)) >= 0;
	if(inRoom && !throughDoor)
		report.warnings << QString("The space vehicle launcher on deck %1 launches %2, but its room has no door that "
				"way in front of it: the vehicle would hit the wall. Put a bay door there, or turn the launcher (R).")
				.arg(spot.deck + 1).arg(ParkingFacingName(facing));
}

// Whether a generic vehicle spot's vehicle is one the game takes; warns if not.
static bool VehicleKnown(const PlanParking& spot, PlanBuildReport& report)
{
	if(spot.vehicle.isEmpty() || VehicleCommodity(spot.vehicle) > 0)
		return true;
	report.warnings << QString("A vehicle spot on deck %1 is for \"%2\", which is not a vehicle the game parks; "
			"it was left out.").arg(spot.deck + 1).arg(spot.vehicle);
	return false;
}

// A building's parking spot that is not in a room: on the ground or a roof.
static bool OutdoorSpot(const TriPlan& plan, const PlanParking& spot)
{
	const int cx = qBound(0, spot.cx, plan.Width() - 1), cy = qBound(0, spot.cy, plan.Depth() - 1);
	return spot.spacecraft || plan.CellRoom(spot.deck, cx, cy) < 0;
}

// The height of the surface under a point: the highest hull face below
// 'fromZ' straight under it, or the ground (0).
static double SurfaceBelow(const AuScTriList& hullTris, double x, double y, double fromZ)
{
	const AuPoint from(x, y, fromZ), down(0, 0, -1);
	double best = -1;
	for(const AuScTri& t : hullTris)
	{
		const double d = RayHitsTriangle(from, down, AuPoint(t.V0()), AuPoint(t.V1()), AuPoint(t.V2()));
		if(d >= 0 && (best < 0 || d < best))
			best = d;
	}
	return best >= 0 && fromZ - best > 0 ? fromZ - best : 0.0;
}

// Where people stand outdoors on a deck at plan point x, y (plan space): on
// the hull's top under it, else the ground (a building's deck 1) or the deck's
// floor, as the walkways do. For the building pieces and the signs on posts.
static std::function<double(int, double, double)> OutdoorStandAt(const TriPlan& plan, const AuScTriList& hullTris)
{
	double hullBottom = 1e30;
	for(const AuScTri& t : hullTris)
		hullBottom = qMin(hullBottom, qMin(double(t.V0().z), qMin(double(t.V1().z), double(t.V2().z))));
	if(hullBottom > 1e29)
		hullBottom = 0;
	const double skin = qMax(0.0, plan.skinFeet);
	return [&plan, &hullTris, hullBottom, skin](int d, double x, double y) {
		const double fromZ = plan.DeckFloor(d) + plan.deckFeet * 0.6;
		const AuPoint from(x, y, fromZ), down(0, 0, -1);
		double best = -1;
		for(const AuScTri& t : hullTris)
		{
			const double dist = RayHitsTriangle(from, down, AuPoint(t.V0()), AuPoint(t.V1()), AuPoint(t.V2()));
			if(dist >= 0 && (best < 0 || dist < best))
				best = dist;
		}
		if(best >= 0 && fromZ - best >= plan.DeckFloor(d) - plan.deckFeet * 0.5)
			return fromZ - best;
		return (plan.IsBuilding() && d == 0) ? hullBottom : plan.DeckFloor(d) + skin;
	};
}

// Building pieces (#24, pieces.h): domes, spires, crystals, columns, arches,
// roofs, glass vaults and light strips, put on the shaped hull ('hullTris', plan
// space like the rest) or the ground. Each one stands where people would stand
// on its deck there (the hull's top under it, else the ground or the deck's
// floor, as the walkways do). All of them are hull parts, in the group
// "Piece", because the game takes no mesh part outside the hull.
// A part on a roof reaches down into the hull (a turret's barbette, the foot
// of a superstructure block), so that it stands fast where the roof slopes;
// but never through the ceiling of a room under it (the user, 2026-12-27: a
// turret hung in the hall below).
static void KeepOutOfRooms(const TriPlan& plan, PieceFaces& pf, double z, bool under = false)
{
	if(under)
	{
		// What hangs under the hull reaches up into its skin, no further.
		const double most = z + qMax(.1, plan.skinFeet * .7);
		for(AuScFaceList* list : { &pf.structure, &pf.trim })
		{
			AuScFaceList cut;
			for(AuScFace* f : *list)
			{
				AuPoint q[3];
				for(int v = 0; v < 3; ++v)
				{
					q[v] = f->Vertex(v);
					q[v].z = qMin<double>(q[v].z, most);
				}
				AuPoint n = (q[1] - q[0]).Cross(q[2] - q[0]);
				const double len = n.Length();
				if(len < 1e-7)
					continue;
				n = n / len;
				cut.AddFace(AuScFaceTri(AuScPoint(q[0], 0.f, 0.f, n), AuScPoint(q[1], 0.f, 0.f, n), AuScPoint(q[2], 0.f, 0.f, n)));
			}
			AuScFaceList turned;
			for(AuScFaceList solid : SplitSolids(cut))
			{
				OrientAsHull(solid);
				turned.AddFaces(solid);
			}
			*list = turned;
		}
		return;
	}
	AuScFaceList* lists[5] = { &pf.structure, &pf.trim, &pf.glass, &pf.crystal, &pf.light };
	double x0 = 1e30, y0 = 1e30, x1 = -1e30, y1 = -1e30, low = z;
	for(AuScFaceList* list : lists)
		for(AuScFace* f : *list)
			for(int v = 0; v < f->VertexCount(); ++v)
			{
				const AuPoint q = f->Vertex(v);
				if(q.z >= z)
					continue;
				x0 = qMin(x0, double(q.x));
				x1 = qMax(x1, double(q.x));
				y0 = qMin(y0, double(q.y));
				y1 = qMax(y1, double(q.y));
				low = qMin(low, double(q.z));
			}
	if(low >= z)
		return;
	double ceiling = -1e30;
	for(int d = 0; d < plan.Decks(); ++d)
	{
		double z0, z1;
		RoomHeights(plan, d, z0, z1);
		if(z1 <= low || z1 > z + .05)
			continue;
		for(int cy = 0; cy < plan.Depth(); ++cy)
			for(int cx = 0; cx < plan.Width(); ++cx)
			{
				const QPointF a = plan.Corner(cx, cy), b = plan.Corner(cx + 1, cy + 1);
				if(b.x() <= x0 || a.x() >= x1 || b.y() <= y0 || a.y() >= y1)
					continue;
				for(int k = 0; k < 4; ++k)
					if(plan.Room(TriRef(d, cx, cy, k)) >= 0)
						ceiling = qMax(ceiling, z1);
			}
	}
	if(ceiling < -1e29)
		return;
	const double least = qMin(z - .1, ceiling + .25);
	for(AuScFaceList* list : lists)
	{
		AuScFaceList cut;
		for(AuScFace* f : *list)
		{
			// (A part is all triangles.)
			AuPoint q[3];
			for(int v = 0; v < 3; ++v)
			{
				q[v] = f->Vertex(v);
				q[v].z = qMax<double>(q[v].z, least);
			}
			AuPoint n = (q[1] - q[0]).Cross(q[2] - q[0]);
			const double len = n.Length();
			if(len < 1e-7)
				continue;
			n = n / len;
			cut.AddFace(AuScFaceTri(AuScPoint(q[0], 0.f, 0.f, n), AuScPoint(q[1], 0.f, 0.f, n), AuScPoint(q[2], 0.f, 0.f, n)));
		}
		// Facing as a hull does, solid by solid, as they were made.
		AuScFaceList turned;
		for(AuScFaceList solid : SplitSolids(cut))
		{
			OrientAsHull(solid);
			turned.AddFaces(solid);
		}
		*list = turned;
	}
}

// Whether a detail's trim holds to the hull (which is at z or so) or to the
// detail's own boxes by a corner of one in the other.
static bool TrimTouches(const AuScFaceList& structure, const AuScFaceList& trim, double z)
{
	typedef QPair<AuPoint, AuPoint> Box;
	auto boxes = [](const AuScFaceList& list) {
		QList<Box> all;
		for(const AuScFaceList& solid : SplitSolids(list))
		{
			Box b(AuPoint(1e30, 1e30, 1e30), AuPoint(-1e30, -1e30, -1e30));
			for(const AuScFace* f : solid)
				for(int v = 0; v < f->VertexCount(); ++v)
				{
					b.first = b.first.Min(AuPoint(f->Vertex(v)));
					b.second = b.second.Max(AuPoint(f->Vertex(v)));
				}
			all << b;
		}
		return all;
	};
	auto inside = [](const AuScFaceList& list, const QList<Box>& in) {
		for(const AuScFace* f : list)
			for(int v = 0; v < f->VertexCount(); ++v)
			{
				const AuPoint q(f->Vertex(v));
				for(const Box& b : in)
					if(q.x > b.first.x && q.x < b.second.x && q.y > b.first.y && q.y < b.second.y && q.z > b.first.z && q.z < b.second.z)
						return true;
			}
		return false;
	};
	for(const AuScFace* f : trim)
		for(int v = 0; v < f->VertexCount(); ++v)
			if(f->Vertex(v).z < z + .5)
				return true;
	return inside(trim, boxes(structure)) || inside(structure, boxes(trim));
}

// How high a piece stands: the highest ground among its middle and corners.
static double PieceStandsAt(const TriPlan& plan, const PlanPiece& p, const AuScTriList& hullTris,
		const std::function<double(int, double, double)>& standAt)
{
	if(p.base == "under")
	{
		// The hull's underside, straight down from inside the deck.
		const QPointF c = plan.CellPointToWorld(p.x, p.y);
		const double from = plan.DeckFloor(p.deck) + plan.deckFeet * .6;
		double best = -1;
		for(const AuScTri& t : hullTris)
		{
			const double dist = RayHitsTriangle(AuPoint(c.x(), c.y(), from), AuPoint(0, 0, -1), AuPoint(t.V0()), AuPoint(t.V1()), AuPoint(t.V2()));
			if(dist >= 0 && (best < 0 || dist < best))
				best = dist;
		}
		return (best >= 0 ? from - best : plan.DeckFloor(p.deck)) + p.lift;
	}
	QList<QPointF> spots;
	const QPointF a = plan.CellPointToWorld(p.x, p.y), b = plan.CellPointToWorld(p.x2, p.y2);
	spots << a;
	if(PiecePickOf(p) == PickLine)
		spots << b << (a + b) / 2;
	else if(PiecePickOf(p) == PickRect)
		spots << b << QPointF(a.x(), b.y()) << QPointF(b.x(), a.y()) << (a + b) / 2;
	// (A part, pieceparts.h, the lowest: its foot reaches into the hull.)
	const bool part = IsPartKind(p.kind);
	double z = part ? 1e30 : -1e30;
	for(const QPointF& q : spots)
	{
		const double at = p.base == "deck" ? plan.DeckFloor(p.deck) : standAt(p.base == "roof" ? p.deck + 1 : p.deck, q.x(), q.y());
		z = part ? qMin(z, at) : qMax(z, at);
	}
	return z;
}

double TurretField::Share(bool above) const
{
	// By how much of the sky each step takes.
	double all = 0, free = 0;
	for(int h = 0; h < High; ++h)
	{
		const int up = h * 10 - 90;
		if(above ? up < 0 : up > 0)
			continue;
		const double w = qMax(.02, std::cos(up * M_PI / 180)) * (up == 0 ? .5 : 1);
		for(int r = 0; r < Round; ++r)
		{
			all += w;
			free += Open(h, r) ? w : 0;
		}
	}
	return all > 0 ? free / all : 0;
}

QString TurretField::Text() const
{
	int level = 0;
	for(int r = 0; r < Round; ++r)
		level += Open(High / 2, r) ? 1 : 0;
	return QString("fires at %1 % of what is above it and %2 % of what is below, level in %3 % of the ways round")
			.arg(qRound(100 * Share(true))).arg(qRound(100 * Share(false))).arg(qRound(100.0 * level / Round));
}

QList<TurretField> TurretFields(const TriPlan& plan, const AuScTriList& hullTris, int only)
{
	QList<TurretField> fields;
	if(plan.IsBuilding())
		return fields;
	bool any = false;
	for(int i = 0; i < plan.pieces.size(); ++i)
		any = any || (plan.pieces.at(i).Works() && !plan.pieces.at(i).skip && (only < 0 || only == i));
	if(!any)
		return fields;
	// Everything in the way, as triangles with the box round each lot.
	struct Lot { AuPoint lo, hi; QVector<AuPoint> tris; };
	auto add = [](Lot& lot, const AuPoint& q) {
		lot.tris << q;
		lot.lo = AuPoint(qMin(lot.lo.x, q.x), qMin(lot.lo.y, q.y), qMin(lot.lo.z, q.z));
		lot.hi = AuPoint(qMax(lot.hi.x, q.x), qMax(lot.hi.y, q.y), qMax(lot.hi.z, q.z));
	};
	const Lot none{ AuPoint(1e30, 1e30, 1e30), AuPoint(-1e30, -1e30, -1e30), QVector<AuPoint>() };
	QVector<Lot> lots;
	QVector<int> whose;
	// The hull in lots of its own, by place along it.
	double x0 = 1e30, x1 = -1e30;
	for(const AuScTri& t : hullTris)
	{
		x0 = qMin(x0, double(t.V0().x));
		x1 = qMax(x1, double(t.V0().x));
	}
	const int slices = 24;
	lots.fill(none, slices);
	whose.fill(-1, slices);
	for(const AuScTri& t : hullTris)
	{
		const double mid = (t.V0().x + t.V1().x + t.V2().x) / 3;
		Lot& lot = lots[qBound(0, int((mid - x0) / qMax(1e-6, x1 - x0) * slices), slices - 1)];
		for(const AuPoint& q : { AuPoint(t.V0()), AuPoint(t.V1()), AuPoint(t.V2()) })
			add(lot, q);
	}
	const auto standAt = OutdoorStandAt(plan, hullTris);
	struct Rig { int piece; PlanPiece p; PieceFaces pf; };
	QList<Rig> rigs;
	for(int i = 0; i < plan.pieces.size(); ++i)
	{
		const PlanPiece& raw = plan.pieces.at(i);
		if(raw.skip || raw.deck < 0 || raw.deck >= plan.Decks() || !PieceProblem(plan, raw).isEmpty())
			continue;
		const PlanPiece p = PieceFilled(plan, raw);
		PieceFaces pf = MakePiece(plan, p, PieceStandsAt(plan, p, hullTris, standAt), 0);
		if(pf.turret && (only < 0 || only == i))
			rigs << Rig{ i, p, pf };
		pf.Still();
		Lot lot = none;
		for(AuScFaceList* list : { &pf.structure, &pf.trim, &pf.glass, &pf.crystal, &pf.light })
			for(AuScFace* f : *list)
				for(int v = 2; v < f->VertexCount(); ++v)
					for(int k : { 0, v - 1, v })
						add(lot, f->Vertex(k));
		lots << lot;
		whose << i;
	}
	for(const Rig& rig : rigs)
	{
		TurretField field;
		field.piece = rig.piece;
		field.under = rig.p.base == "under";
		field.at = rig.pf.gunPivot;
		field.size = rig.p.size * plan.cellFeet;
		field.open.fill(false, TurretField::Round * TurretField::High);
		const AuPoint arm = rig.pf.gunPivot - rig.pf.basePivot;
		const double barrel = (rig.pf.emitLoc - rig.pf.gunPivot).Length();
		for(int h = 0; h < TurretField::High; ++h)
			for(int r = 0; r < TurretField::Round; ++r)
			{
				const double up = (h * 10 - 90) * M_PI / 180, round = r * 10 * M_PI / 180;
				const AuPoint way(std::cos(up) * std::cos(round), std::cos(up) * std::sin(round), std::sin(up));
				// The base turns, then the gun; the line starts 3 ft past the
				// muzzle (DaVessel::FireTurret).
				const AuPoint pivot = rig.pf.basePivot + AuPoint(arm.x * std::cos(round) - arm.y * std::sin(round),
						arm.x * std::sin(round) + arm.y * std::cos(round), arm.z);
				const AuPoint from = pivot + way * (barrel + 3.0);
				bool hit = false;
				for(int l = 0; l < lots.size() && !hit; ++l)
				{
					const Lot& lot = lots.at(l);
					if(lot.tris.isEmpty() || whose.at(l) == rig.piece)
						continue;
					// Past the box?
					double t0 = 0, t1 = 1e30;
					const double o[3] = { from.x, from.y, from.z }, w[3] = { way.x, way.y, way.z };
					const double lo[3] = { lot.lo.x, lot.lo.y, lot.lo.z }, hi[3] = { lot.hi.x, lot.hi.y, lot.hi.z };
					for(int a = 0; a < 3 && t0 <= t1; ++a)
					{
						if(std::fabs(w[a]) < 1e-9)
						{
							if(o[a] < lo[a] || o[a] > hi[a])
								t1 = -1;
							continue;
						}
						const double p = (lo[a] - o[a]) / w[a], q = (hi[a] - o[a]) / w[a];
						t0 = qMax(t0, qMin(p, q) - 1e-6);
						t1 = qMin(t1, qMax(p, q) + 1e-6);
					}
					if(t0 > t1)
						continue;
					for(int i = 0; i + 2 < lot.tris.size() && !hit; i += 3)
						hit = RayHitsTriangle(from, way, lot.tris.at(i), lot.tris.at(i + 1), lot.tris.at(i + 2)) >= 0;
				}
				field.open[h * TurretField::Round + r] = !hit;
			}
		fields << field;
	}
	return fields;
}

static void AddPieces(AuDesign& design, const TriPlan& plan, const AuScTriList& hullTris, PlanBuildReport& report)
{
	if(plan.pieces.isEmpty())
		return;
	const int lod = PieceLod(plan);
	const auto standAt = OutdoorStandAt(plan, hullTris);
	bool splitNow = false;		// PlanPiece::split: one hull part for each solid.
	auto addPart = [&](AuScFaceList& faces, const std::function<void(AuScFace&)>& finish, const QString& group) {
		if(faces.isEmpty())
			return 0;
		for(AuScFace* f : faces)
			finish(*f);
		if(splitNow)
		{
			int added = 0;
			for(const AuScFaceList& solid : SplitSolids(faces))
			{
				AuScHull part;
				part.AddFaces(solid);
				part.SetGroupName(group);
				if(part.IsValid() && design.Parts().AddPart(part))
					added += int(solid.size());
			}
			return added;
		}
		AuScHull part;
		part.AddFaces(faces);
		part.SetGroupName(group);
		return part.IsValid() && design.Parts().AddPart(part) ? int(faces.size()) : 0;
	};
	// The glass, crystal and light have a finish of their own: translucent or
	// lit, softly, with no effect on them (the user, 2026-12-14: calm, nothing
	// that flashes). A tint takes its colour from a palette entry.
	auto made = [&](const PlanPiece& p, const char* what) {
		PlanPaint c;
		c.colour = QString(what) == "crystal" ? QColor(150, 225, 255) : QString(what) == "light" ? QColor(255, 236, 190)
				: QColor(190, 225, 235);
		if(p.tint >= 0 && p.tint < plan.palette.size())
		{
			c.colour = plan.palette.at(p.tint).colour;
			c.theme = plan.palette.at(p.tint).theme;
		}
		if(QString(what) == "glass")
		{
			c.opacity = .45f;
			c.selfLit = .2f;
			c.shine = 80;
			c.reflect = .6f;
		}
		else if(QString(what) == "crystal")
		{
			c.opacity = .6f;
			c.selfLit = .5f;
			c.shine = 100;
			c.reflect = 1.f;
			c.glow = c.colour.darker(170);
		}
		else
		{
			c.selfLit = 1.f;
			c.glow = c.colour;
		}
		return c;
	};
	QMap<QString, int> kinds;
	int faces = 0, skipped = 0;
	for(const PlanPiece& raw : plan.pieces)
	{
		if(raw.skip)
			continue;
		const QString why = PieceProblem(plan, raw);
		if(!why.isEmpty() || raw.deck < 0 || raw.deck >= plan.Decks())
		{
			report.warnings << QString("A building piece was left out: %1.").arg(why.isEmpty() ? "its deck is not in the plan" : why);
			++skipped;
			continue;
		}
		const PlanPiece p = PieceFilled(plan, raw);
		if(p.kind == "screen")
			continue;		// With its picture, AddScreens.
		const double z = PieceStandsAt(plan, p, hullTris, standAt);
		PieceFaces pf = MakePiece(plan, p, z, lod);
		if(IsPartKind(p.kind) && p.base != "deck")
			KeepOutOfRooms(plan, pf, z, p.base == "under");
		splitNow = p.split;
		PlanPaint metal;
		metal.colour = QColor(62, 66, 72);
		metal.shine = 200;
		metal.reflect = .25f;
		auto trimmed = [&](AuScFace& f) {
			if(p.trim >= 0)
				ApplyPaint(f, plan, p.trim);
			else
				ApplyPaintEntry(f, metal);
		};
		// Pipes and rails clear of the hull, through what they run along with
		// no corner of either in the other: the game would call them loose, so
		// they are one part with it.
		const bool one = p.kind == "detail" && !p.split && !pf.structure.isEmpty() && !pf.trim.isEmpty()
				&& !TrimTouches(pf.structure, pf.trim, z);
		if(one)
			for(AuScFace* f : pf.trim)
				trimmed(*f);
		int n = 0;
		if(one)
		{
			for(AuScFace* f : pf.structure)
				ApplyPaint(*f, plan, p.paint);
			pf.structure.AddFaces(pf.trim);
			n = addPart(pf.structure, [](AuScFace&) {}, "Piece");
		}
		else
		{
			n = addPart(pf.structure, [&](AuScFace& f) { ApplyPaint(f, plan, p.paint); }, "Piece");
			n += addPart(pf.trim, trimmed, "Piece");
		}
		for(const char* what : { "glass", "crystal", "light" })
		{
			AuScFaceList& list = QString(what) == "glass" ? pf.glass : QString(what) == "crystal" ? pf.crystal : pf.light;
			const PlanPaint paint = made(p, what);
			n += addPart(list, [&](AuScFace& f) { ApplyPaintEntry(f, paint); }, "Piece");
		}
		if(!n)
		{
			report.warnings << QString("The engine did not take a %1 on deck %2.").arg(p.kind).arg(p.deck + 1);
			continue;
		}
		if(pf.turret)
		{
			// The game's own turret: its states are what turns and the gun; the
			// gunner's seat and screen come with the crew (SeatGunners).
			for(AuScFaceList* list : { &pf.base, &pf.gun })
				for(AuScFace* f : *list)
					ApplyPaint(*f, plan, p.paint);
			for(AuScFaceList* list : { &pf.baseTrim, &pf.gunTrim })
				for(AuScFace* f : *list)
					trimmed(*f);
			pf.base.AddFaces(pf.baseTrim);
			pf.gun.AddFaces(pf.gunTrim);
			AuScTurret turret;
			turret.SetBasePivot(pf.basePivot);
			turret.SetBaseAxis(AuPoint(0, 0, 1));
			turret.AddFaces(pf.base);
			turret.AddState(AuScTurret::Gun);
			turret.AddFaces(pf.gun);
			turret.SetState(AuScTurret::Base);
			turret.SetGunPivot(pf.gunPivot);
			turret.SetGunAxis(pf.gunAxis);
			turret.SetGunEmitLoc(pf.emitLoc);
			turret.SetGunEmitVec(pf.emitVec);
			turret.SetGunSightLoc(pf.sightLoc);
			turret.SetModule(p.weapon == "ballistic" ? CID_BallisticWeaponTurretModule : p.weapon == "launcher"
					? CID_WeaponLauncherTurretModule : CID_EnergyWeaponTurretModule);
			turret.SetGroupName("Turret");
			const quint16 id = turret.IsValid() ? design.Parts().AddPart(turret) : 0;
			if(id)
			{
				report.turretParts << id;
				n += int(pf.base.size() + pf.gun.size());
			}
			else
				report.warnings << QString("The engine did not take the turret on deck %1.").arg(p.deck + 1);
		}
		++report.pieces;
		faces += n;
		kinds[p.kind] += 1;
	}
	report.pieceFaces = faces;
	if(!report.pieces)
		return;
	QStringList list;
	for(auto it = kinds.constBegin(); it != kinds.constEnd(); ++it)
		list << QString("%1 %2").arg(it.value()).arg(it.key());
	report.notes << QString("Building pieces (experimental): %1 (%2 faces, hull parts; detail %3 of 2).")
			.arg(list.join(", ")).arg(faces).arg(lod);
	if(plan.maxFaces > 0 && faces > plan.maxFaces / 3)
		report.warnings << QString("The building pieces take %1 faces, more than a third of the face budget of %2: "
								   "fewer or smaller ones leave the hull more.").arg(faces).arg(plan.maxFaces);
}

// Hands each gunner's desk (a station of type "gunner") to a turret: its
// screen and its seat become the turret's own, which is the game's gunner
// station. A turret left without one becomes a plain shape on the hull, as the
// game would refuse it.
static void SeatGunners(AuDesign& design, const QList<quint16>& gunners, PlanBuildReport& report)
{
	int i = 0, still = 0;
	for(quint16 id : report.turretParts)
	{
		const AuScTurret* old = dynamic_cast<const AuScTurret*>(design.Parts().value(id));
		if(!old)
			continue;
		const AuScStation* desk = i < gunners.size() ? dynamic_cast<const AuScStation*>(design.Parts().value(gunners.at(i))) : 0;
		if(desk)
		{
			AuScFaceList screen;
			desk->Faces(screen);
			const AuPoint seat = desk->OperatorLoc();
			AuScTurret turret(*old);
			turret.AddState(AuScTurret::GunnerScreen);
			turret.AddFaces(screen);
			turret.SetState(AuScTurret::Base);
			// Facing the seat itself is facing the screen (AuScTurret::OperatorStation).
			turret.SetGunner(AuScTurret::Gunner_SitStationary, seat, seat);
			AuScPart*& part = design.Parts()[id];
			delete part;
			part = turret.Clone();
			AuScPart* used = design.Parts().take(gunners.at(i));
			delete used;
			++i;
			++report.turrets;
			continue;
		}
		AuScTurret turret(*old);
		for(quint8 state : { quint8(AuScTurret::Base), quint8(AuScTurret::Gun) })
		{
			turret.SetState(state);
			AuScFaceList faces;
			turret.Faces(faces);
			AuScHull shape;
			shape.AddFaces(faces);
			shape.SetGroupName("Piece");
			if(shape.IsValid())
				design.Parts().AddPart(shape);
		}
		AuScPart* gone = design.Parts().take(id);
		delete gone;
		++still;
	}
	// Desks left over.
	for(; i < gunners.size(); ++i)
	{
		AuScPart* part = design.Parts().take(gunners.at(i));
		delete part;
	}
	if(report.turrets)
		report.notes << QString("Working turrets (experimental): %1, each with a gunner's station.").arg(report.turrets);
	if(still)
		report.warnings << QString("%1 turret(s) that should work have no gunner, so they are only shapes: place a Gunner station "
				"(Crew page) for each, or make room for one.").arg(still);
}

// Walkways (#19): outdoors where people may walk. The game carries nobody
// outdoors but on a Barrier (AuScBarrier::BlockSegment is the only floor
// there), and the hull keeps everyone a margin away from itself
// (AuScParts::IsPathBlocked) unless they are in a void; so each walkway is a
// closed Barrier slab, its top where people stand, with a hull void over it
// (as the hull door ramps, AddDoorRamp). Walkways are the areas of kind
// "walkway" and "walkway_railed" outside the hull of their deck, and, with
// TriPlan::roofsWalkable, every top of the hull with no deck over it. They
// stand on the shaped hull's own top where there is one under them, else on
// the ground (a building's deck 1) or, out in the air, at the deck's floor
// with a floor to see (a balcony). "walkway_railed" puts railings
// (AddRail) along the open edges. 'hullTris' are the shaped hull, in plan
// space like the rest.
static void AddWalkways(AuDesign& design, const TriPlan& plan, const AuScTriList& hullTris, PlanBuildReport& report)
{
	const int W = plan.Width(), D = plan.Depth(), decks = plan.Decks();
	if(W <= 0 || D <= 0 || decks <= 0)
		return;
	// Level d is deck d's floor; level 'decks' is the roof of the top deck.
	const int levels = decks + 1;
	auto index = [W](int cx, int cy, int k) { return (cy * W + cx) * 4 + k; };
	auto hullAt = [&](int d, int cx, int cy, int k) { return d >= 0 && d < decks && plan.Hull(TriRef(d, cx, cy, k)); };
	QVector<QVector<char> > walk(levels, QVector<char>(W * D * 4, 0));
	int inHull = 0, painted = 0, roofs = 0;
	for(const PlanArea& a : plan.areas)
	{
		const char v = a.kind == "walkway_railed" ? 2 : a.kind == "walkway" ? 1 : 0;
		if(!v || a.skip || a.deck < 0 || a.deck >= decks)
			continue;
		for(int cy = qMax(0, a.cy0); cy < qMin(D, a.cy1); ++cy)
			for(int cx = qMax(0, a.cx0); cx < qMin(W, a.cx1); ++cx)
				for(int k = 0; k < 4; ++k)
				{
					if(hullAt(a.deck, cx, cy, k))
					{
						++inHull;
						continue;
					}
					char& w = walk[a.deck][index(cx, cy, k)];
					if(!w)
						++painted;
					w = qMax(w, v);
				}
	}
	if(plan.roofsWalkable)
		for(int d = 1; d < levels; ++d)
			for(int cy = 0; cy < D; ++cy)
				for(int cx = 0; cx < W; ++cx)
					for(int k = 0; k < 4; ++k)
						if(hullAt(d - 1, cx, cy, k) && !hullAt(d, cx, cy, k) && !walk[d][index(cx, cy, k)])
						{
							walk[d][index(cx, cy, k)] = 3;		// A roof by itself (roofsWalkable).
							++roofs;
						}
	// Not over a door out through a ceiling (#22): the engine minds barriers
	// before voids, so the walkway would close it.
	for(const PlanHatch& h : plan.hatches)
	{
		bool out = false;
		if(h.skip || h.deck < 0 || h.deck + 1 >= levels || !plan.HatchFits(h.deck, h.cx, h.cy, &out) || !out
				|| plan.CellRoom(h.deck, h.cx, h.cy) < 0)
			continue;
		for(int k = 0; k < 4; ++k)
			walk[h.deck + 1][index(h.cx, h.cy, k)] = 0;
	}
	if(inHull)
		report.warnings << QString("%1 triangle(s) of walkway areas are inside the hull of their deck and were left out: "
								   "a walkway is outdoors (on a roof, the ground or a balcony).").arg(inHull);
	int outdoorStairs = 0;
	for(const PlanStair& stair : plan.stairs)
		if(!stair.skip && plan.StairOutdoor(stair))
			++outdoorStairs;
	if(!painted && !roofs && !outdoorStairs)
		return;

	double hullBottom = 1e30;
	for(const AuScTri& t : hullTris)
		hullBottom = qMin(hullBottom, qMin(double(t.V0().z), qMin(double(t.V1().z), double(t.V2().z))));
	if(hullBottom > 1e29)
		hullBottom = 0;
	// The nearest hull face straight down (or up) from a point.
	auto hit = [&](const AuPoint& from, const AuPoint& dir, double& dist) {
		dist = -1;
		for(const AuScTri& t : hullTris)
		{
			const double d = RayHitsTriangle(from, dir, AuPoint(t.V0()), AuPoint(t.V1()), AuPoint(t.V2()));
			if(d >= 0 && (dist < 0 || d < dist))
				dist = d;
		}
		return dist >= 0;
	};
	const double skin = qMax(0.0, plan.skinFeet), headroom = 8.0;
	// Where people stand at walk level d (deck d's floor; 'decks' is the roof
	// of the top deck): the shaped hull's top under it (within half a deck of
	// that level), else the ground, or level with a roof there would be.
	auto standAt = [&](int d, double x, double y) {
		const double fromZ = d < decks ? plan.DeckFloor(d) + plan.deckFeet * 0.6 : plan.DeckFloor(d) + skin + 3.0;
		double dist;
		if(hit(AuPoint(x, y, fromZ), AuPoint(0, 0, -1), dist) && fromZ - dist >= plan.DeckFloor(d) - plan.deckFeet * 0.5)
			return fromZ - dist;
		return (plan.IsBuilding() && d == 0) ? hullBottom : plan.DeckFloor(d) + skin;
	};
	// The cells outdoor flights run over, at the walk levels of their foot and
	// top: no railing between a walkway and them.
	QSet<qint64> flightCells;
	for(const PlanStair& stair : plan.stairs)
		if(!stair.skip && plan.StairOutdoor(stair))
			for(int lane = 0; lane < qMax(1, stair.width); ++lane)
				for(int i = 0; i < plan.StairCells(stair); ++i)
				{
					int x, y;
					plan.StairCell(stair, i, x, y, lane);
					for(int level : { stair.deck, stair.deck + 1 })
						flightCells.insert((qint64(level) * D + y) * W + x);
				}
	// The ways onto a roof (the user, 2026-11-30: roofs are walkways by
	// themselves only where people can get onto them): the cells, per walk
	// level, just outside a hull door on that deck, round a door out through
	// a ceiling below that level, and where an outdoor flight starts or ends.
	// A roof nobody reaches would only cost faces (a big stepped hull has
	// a hundred of them, over the game's size limit).
	QSet<qint64> ways = flightCells;
	auto cellKey = [W, D](int level, int cx, int cy) { return (qint64(level) * D + cy) * W + cx; };
	for(const PlanDoor& door : plan.doors)
	{
		if(door.deck < 0 || door.deck >= decks || !door.Passable())
			continue;
		const int dx = door.side == TRI_E ? 1 : door.side == TRI_W ? -1 : 0;
		const int dy = door.side == TRI_N ? 1 : door.side == TRI_S ? -1 : 0;
		const int nx = door.cx + dx, ny = door.cy + dy;
		if(nx < 0 || ny < 0 || nx >= W || ny >= D || plan.CellRoom(door.deck, nx, ny) >= 0)
			continue;		// Between two rooms.
		// Out through the hull of its deck: the first cell past it, a little
		// along the wall either way too.
		int cx = nx, cy = ny;
		for(int step = 0; step < 24; ++step, cx += dx, cy += dy)
		{
			if(cx < 0 || cy < 0 || cx >= W || cy >= D)
				break;
			bool inside = false;
			for(int k = 0; k < 4; ++k)
				inside = inside || hullAt(door.deck, cx, cy, k);
			if(!inside)
				break;
		}
		for(int a = -1; a <= 1; ++a)
			for(int b = -1; b <= 1; ++b)
				ways.insert(cellKey(door.deck, cx + a, cy + b));
	}
	for(const PlanHatch& h : plan.hatches)
	{
		bool out = false;
		if(h.skip || h.deck < 0 || h.deck + 1 >= levels || !plan.HatchFits(h.deck, h.cx, h.cy, &out) || !out
				|| plan.CellRoom(h.deck, h.cx, h.cy) < 0)
			continue;
		for(int a = -1; a <= 1; ++a)
			for(int b = -1; b <= 1; ++b)
				ways.insert(cellKey(h.deck + 1, h.cx + a, h.cy + b));
	}
	int regions = 0, balconyRegions = 0, rails = 0, slantedEdges = 0, unreached = 0, unreachedRoof = 0;
	double area = 0;
	for(int d = 0; d < levels; ++d)
	{
		const int below = qMin(d, decks - 1);	// For finding neighbours on the grid.
		QVector<int> region(W * D * 4, -1);
		for(int start = 0; start < W * D * 4; ++start)
		{
			if(!walk[d][start] || region[start] >= 0)
				continue;
			// One walkway: the triangles joined edge to edge.
			QVector<int> tris;
			QQueue<int> todo;
			todo.enqueue(start);
			region[start] = regions;
			while(!todo.isEmpty())
			{
				const int i = todo.dequeue();
				tris << i;
				const TriRef t(below, (i / 4) % W, i / (4 * W), i % 4);
				for(int e = 0; e < 3; ++e)
				{
					const TriRef n = plan.Across(t, e);
					if(!plan.Valid(n))
						continue;
					const int j = index(n.cx, n.cy, n.k);
					if(walk[d][j] && region[j] < 0)
					{
						region[j] = regions;
						todo.enqueue(j);
					}
				}
			}
			++regions;
			// Only roofs by themselves (no walkway painted on it): left out
			// when nobody can get onto it.
			{
				bool reached = false;
				for(int i : tris)
				{
					const int cx = (i / 4) % W, cy = i / (4 * W);
					if(walk[d][i] != 3 || ways.contains(cellKey(d, cx, cy)))
					{
						reached = true;
						break;
					}
				}
				if(!reached)
				{
					++unreached;
					unreachedRoof += tris.size();
					continue;
				}
			}
			// The height people stand at, at each corner: the shaped hull's
			// top under it (within half a deck of this level), else the
			// ground or the deck's floor.
			QHash<QString, int> corner;
			QVector<AuPoint> top;		// Where people stand.
			QVector<double> ceiling;	// How high the void over it goes.
			auto cornerOf = [&](const QPointF& q) {
				const QString key = QString("%1 %2").arg(qRound64(q.x() * 1000)).arg(qRound64(q.y() * 1000));
				auto it = corner.constFind(key);
				if(it != corner.constEnd())
					return it.value();
				const double z = standAt(d, q.x(), q.y());
				double dist, up = headroom;
				if(hit(AuPoint(q.x(), q.y(), z + 0.1), AuPoint(0, 0, 1), dist) && dist < headroom + 0.6)
					up = qMax(1.0, dist - 0.5);
				const int n = top.size();
				top << AuPoint(q.x(), q.y(), z);
				ceiling << up;
				corner.insert(key, n);
				return n;
			};
			// A closed slab over some of the triangles: from 'lo' to 'hi' above
			// each corner's standing height.
			auto slab = [&](const QVector<int>& over, const std::function<double(int)>& lo, const std::function<double(int)>& hi) {
				IndexedMesh m;
				QSet<int> in;
				for(int i : over)
					in.insert(i);
				QHash<int, int> upper, lower;
				auto vertex = [&](int c, bool high) {
					QHash<int, int>& map = high ? upper : lower;
					auto it = map.constFind(c);
					if(it != map.constEnd())
						return it.value();
					const int n = m.v.size();
					m.v << AuPoint(top[c].x, top[c].y, top[c].z + (high ? hi(c) : lo(c)));
					map.insert(c, n);
					return n;
				};
				auto face = [&](int a, int b, int c) {
					m.f << a << b << c;
					m.paint << 0;
				};
				for(int i : over)
				{
					const TriRef t(below, (i / 4) % W, i / (4 * W), i % 4);
					QPointF q[3];
					plan.TriCorners(t, q);		// Counter-clockwise from above.
					int c[3];
					for(int j = 0; j < 3; ++j)
						c[j] = cornerOf(q[j]);
					face(vertex(c[0], true), vertex(c[1], true), vertex(c[2], true));
					face(vertex(c[0], false), vertex(c[2], false), vertex(c[1], false));
					for(int e = 0; e < 3; ++e)
					{
						const TriRef n = plan.Across(t, e);
						if(plan.Valid(n) && in.contains(index(n.cx, n.cy, n.k)))
							continue;
						// The open edge from corner e to e+1, the walkway on its left.
						const int a = c[e], b = c[(e + 1) % 3];
						face(vertex(a, true), vertex(a, false), vertex(b, false));
						face(vertex(a, true), vertex(b, false), vertex(b, true));
					}
				}
				// Merged where flat, along the straight runs of its edge too
				// (each cell's edge was a face of its own), then where nearly
				// flat (a smooth hull's roof is a little curved), moving
				// nothing more than a quarter of a foot.
				CollapseFlat(m, 0.0, 0.0, true);
				CollapseFlat(m, 8.0, 0.25);
				AuScFaceList faces;
				for(const AuScTri& t : ToTris(m))
					faces.AddFace(AuScFaceTri(t.V0(), t.V1(), t.V2()));
				OrientAsHull(faces);
				return faces;
			};
			// Standing on: a Barrier a foot thick under the standing height;
			// over it, the void, from just under that height up to the headroom
			// (less under the hull above).
			for(int i : tris)
			{
				const TriRef t(below, (i / 4) % W, i / (4 * W), i % 4);
				QPointF q[3];
				plan.TriCorners(t, q);
				area += fabs((q[1].x() - q[0].x()) * (q[2].y() - q[0].y()) - (q[2].x() - q[0].x()) * (q[1].y() - q[0].y())) / 2;
			}
			// Nearly level (a smooth hull's roof bulges a little): exactly
			// level, at the middle height, so it merges into few faces.
			for(int i : tris)
			{
				const TriRef t(below, (i / 4) % W, i / (4 * W), i % 4);
				QPointF q[3];
				plan.TriCorners(t, q);
				for(const QPointF& p : q)
					cornerOf(p);
			}
			{
				QVector<double> zs;
				for(const AuPoint& p : top)
					zs << p.z;
				std::sort(zs.begin(), zs.end());
				const double middle = zs.at(zs.size() / 2);
				for(AuPoint& p : top)
					if(fabs(p.z - middle) <= 0.5)
						p.z = middle;
			}
			AuScBarrier barrier;
			barrier.AddFaces(slab(tris, [](int) { return -1.0; }, [](int) { return 0.0; }));
			barrier.SetGroupName("Walkway");
			AuScHullVoid air;
			air.AddFaces(slab(tris, [](int) { return -0.05; }, [&](int c) { return ceiling[c]; }));
			air.SetGroupName("Walkway");
			if(!barrier.IsValid() || !air.IsValid() || !design.Parts().AddPart(barrier) || !design.Parts().AddPart(air))
			{
				report.warnings << QString("A walkway on deck %1 could not be built.").arg(qMin(d + 1, decks));
				continue;
			}
			// Out in the air (no hull under it, not on the ground): a floor to see.
			QVector<int> air2;
			for(int i : tris)
				if(!hullAt(d - 1, (i / 4) % W, i / (4 * W), i % 4) && !(plan.IsBuilding() && d == 0))
					air2 << i;
			if(!air2.isEmpty())
			{
				AuScHull floor;
				floor.AddFaces(slab(air2, [](int) { return -1.0; }, [](int) { return -0.02; }));
				floor.SetGroupName("Frame");
				if(floor.IsValid() && design.Parts().AddPart(floor))
					++balconyRegions;
			}
			// Railings along the open edges of "walkway_railed" (not along a
			// wall of the hull), joined into straight runs.
			QMap<QString, QList<QPair<double, double> > > runs;
			QMap<QString, AuPoint> runAt;
			for(int i : tris)
			{
				if(walk[d][i] != 2)
					continue;
				const TriRef t(below, (i / 4) % W, i / (4 * W), i % 4);
				QPointF q[3];
				plan.TriCorners(t, q);
				for(int e = 0; e < 3; ++e)
				{
					const TriRef n = plan.Across(t, e);
					if(plan.Valid(n) && (walk[d][index(n.cx, n.cy, n.k)] || hullAt(d, n.cx, n.cy, n.k)
							|| flightCells.contains((qint64(d) * D + n.cy) * W + n.cx)))
						continue;
					const QPointF a = q[e], b = q[(e + 1) % 3];
					const bool alongX = fabs(a.y() - b.y()) < 1e-6, alongY = fabs(a.x() - b.x()) < 1e-6;
					if(!alongX && !alongY)
					{
						++slantedEdges;
						continue;
					}
					const double z = (top[cornerOf(a)].z + top[cornerOf(b)].z) / 2;
					const QString key = QString("%1 %2 %3").arg(alongX ? "x" : "y")
							.arg(qRound64((alongX ? a.y() : a.x()) * 1000)).arg(qRound64(z * 100));
					const double s0 = alongX ? qMin(a.x(), b.x()) : qMin(a.y(), b.y());
					const double s1 = alongX ? qMax(a.x(), b.x()) : qMax(a.y(), b.y());
					runs[key] << qMakePair(s0, s1);
					runAt[key] = AuPoint(alongX ? 1 : 0, alongX ? a.y() : a.x(), z);
				}
			}
			for(auto it = runs.begin(); it != runs.end(); ++it)
			{
				QList<QPair<double, double> > spans = it.value();
				std::sort(spans.begin(), spans.end());
				const AuPoint at = runAt.value(it.key());
				const bool alongX = at.x > 0.5;
				for(int s = 0; s < spans.size(); )
				{
					double s0 = spans[s].first, s1 = spans[s].second;
					int u = s + 1;
					while(u < spans.size() && spans[u].first <= s1 + 1e-6)
						s1 = qMax(s1, spans[u++].second);
					const AuPoint from = alongX ? AuPoint(s0, at.y, at.z) : AuPoint(at.y, s0, at.z);
					const AuPoint to = alongX ? AuPoint(s1, at.y, at.z) : AuPoint(at.y, s1, at.z);
					if(AddRail(design, from, to, "Walkway"))
						++rails;
					s = u;
				}
			}
		}
	}
	// Outdoor stairs and ramps (#18): from where people stand at the foot to
	// where they stand at the top, a hull door's floor at either end (to the
	// hull's surface, a skin out from the room's wall). A sloped Barrier, the
	// steps to see as a hull part, a hull void over it all.
	int flights = 0;
	for(const PlanStair& stair : plan.stairs)
	{
		if(stair.skip || !plan.StairOutdoor(stair))
			continue;
		const QString what = stair.IsRamp() ? "ramp" : "stairs";
		QString why;
		if(!plan.StairFits(stair, &why))
		{
			report.warnings << QString("The outdoor %1 on deck %2 at cell %3, %4 was left out: %5")
					.arg(what).arg(stair.deck + 1).arg(stair.cx).arg(stair.cy).arg(why);
			continue;
		}
		const int n = plan.StairCells(stair), lanes = qMax(1, stair.width);
		const double s = plan.cellFeet;
		const QPointF dir(stair.side == TRI_E ? 1 : stair.side == TRI_W ? -1 : 0, stair.side == TRI_N ? 1 : stair.side == TRI_S ? -1 : 0);
		int xa, ya, xb, yb;
		plan.StairCell(stair, 0, xa, ya, 0);
		plan.StairCell(stair, 0, xb, yb, lanes - 1);
		QPointF back = (plan.CellCentre(xa, ya) + plan.CellCentre(xb, yb)) / 2 - dir * (s / 2);
		QPointF front = back + dir * (n * s);
		const int topDoor = plan.StairDoor(stair, true), footDoor = plan.StairDoor(stair, false);
		double footZ, topZ, z1;
		if(footDoor >= 0)
		{
			RoomHeights(plan, stair.deck, footZ, z1);
			back += dir * skin;
		}
		else
			footZ = standAt(stair.deck, back.x() - dir.x() * .5, back.y() - dir.y() * .5);
		if(topDoor >= 0)
		{
			RoomHeights(plan, stair.deck + 1, topZ, z1);
			front -= dir * skin;
		}
		else
			topZ = standAt(stair.deck + 1, front.x() + dir.x() * .5, front.y() + dir.y() * .5);
		const double run = (front.x() - back.x()) * dir.x() + (front.y() - back.y()) * dir.y(), rise = topZ - footZ;
		const double inset = qMin(0.5, s / 4), width = lanes * s - 2 * inset;
		if(rise < .5 || run < 1)
		{
			report.warnings << QString("The outdoor %1 on deck %2 at cell %3, %4 was left out: it climbs %5 ft; "
					"where it goes is level with where it starts, so a walkway does there.")
					.arg(what).arg(stair.deck + 1).arg(stair.cx).arg(stair.cy).arg(rise, 0, 'f', 1);
			continue;
		}
		const AuPoint foot(back.x(), back.y(), footZ), d3(dir.x(), dir.y(), 0);
		if(!AddStairFlight(design, foot, d3, width, run, rise, "Walkway", stair.IsRamp(), true))
		{
			report.warnings << QString("The engine did not accept the outdoor %1 on deck %2 at cell %3, %4.")
					.arg(what).arg(stair.deck + 1).arg(stair.cx).arg(stair.cy);
			continue;
		}
		if(run / rise < 1.0)
			report.notes << QString("The outdoor %1 on deck %2 at cell %3, %4 %7 steeper than 45 degrees (%5 ft up over "
					"%6 ft); a gentler slope or a lower roof makes it easier.").arg(what).arg(stair.deck + 1)
					.arg(stair.cx).arg(stair.cy).arg(rise, 0, 'f', 1).arg(run, 0, 'f', 1).arg(stair.IsRamp() ? "is" : "are");
		// The hull keeps nobody off it: a void from a little behind the foot
		// to a little onto the landing, from under the foot to headroom over the top.
		const AuPoint a = foot - d3 * .5, b = foot + d3 * (run + 1.0);
		AuPoint mn = a.Min(b), mx = a.Max(b);
		const double half = lanes * s / 2;
		if(fabs(dir.x()) > .5)
		{
			mn.y -= half;
			mx.y += half;
		}
		else
		{
			mn.x -= half;
			mx.x += half;
		}
		mn.z = footZ - 1.0;
		mx.z = topZ + headroom;
		AuScHullVoid clear;
		clear.AddFaces(BoxFaces(mn, mx));
		clear.SetGroupName("Walkway");
		if(clear.IsValid())
			design.Parts().AddPart(clear);
		++flights;
		if(topDoor >= 0 || footDoor >= 0)
			report.notes << QString("The outdoor %1 on deck %2 at cell %3, %4 %5 the way out of a hull door; that door "
					"gets no ramp or ladder of its own.").arg(what).arg(stair.deck + 1).arg(stair.cx).arg(stair.cy)
					.arg(stair.IsRamp() ? "is" : "are");
	}
	if(flights)
		report.notes << QString("Outdoor stairs and ramps (experimental): %1.").arg(flights);
	if(unreached)
		report.notes << QString("%1 roof(s) (%2 triangle(s) of the plan) are not walkways: nobody gets onto them. A hull "
								"door, a door out through a ceiling, outdoor stairs or a walkway drawn there makes one.")
				.arg(unreached).arg(unreachedRoof);
	if(regions == unreached)
		return;
	report.notes << QString("Walkways (experimental): %1, %2 m² (%3 triangle(s) of roof, %4 drawn)%5%6.")
			.arg(regions - unreached).arg(qRound(area * 0.09290304)).arg(roofs - unreachedRoof).arg(painted)
			.arg(balconyRegions ? QString(", %1 with a floor of its own out in the air").arg(balconyRegions) : QString())
			.arg(rails ? QString(", %1 railing(s)").arg(rails) : QString());
	if(slantedEdges)
		report.notes << QString("%1 slanted edge(s) of walkways with railings got none: railings go along whole cells.")
				.arg(slantedEdges);
}

// The ground things of a building drawn in the designer (building mode),
// after it stands on the ground: the outdoor parking, the areas (fields,
// paving, lawns, build zones) and the props (trees, shrubs, lamps, posts).
// 'shift' moved the plan onto the ground. Returns the box they take up.
static void AddPlanGround(AuBdDesign& design, const TriPlan& plan, const BuildingBrief& brief, const AuPoint& shift,
		int fieldCopies, bool noSite, bool platform, PlanBuildReport& report, AuPoint& mn, AuPoint& mx)
{
	AuScTriList hullTris;
	for(AuScParts::const_iterator it = design.Parts().constBegin(); it != design.Parts().constEnd(); ++it)
		if(it.value() && it.value()->IsHullMesh())
		{
			AuScTriList t;
			AuScFaceList faces;
			it.value()->Faces(faces);
			faces.Triangles(t);
			for(const AuScTri& tri : t)
				hullTris.push_back(tri);
		}
	auto grow = [&](double x, double y) {
		mn = mn.Min(AuPoint(x, y, 0));
		mx = mx.Max(AuPoint(x, y, 0));
	};
	// Where a thing on a deck stands: on the floor of the room there, or on
	// the hull or ground under it.
	auto standAt = [&](int deck, double px, double py, int cx, int cy) {
		cx = qBound(0, cx, plan.Width() - 1);
		cy = qBound(0, cy, plan.Depth() - 1);
		if(plan.CellRoom(deck, cx, cy) >= 0)
		{
			double z0, z1;
			RoomHeights(plan, deck, z0, z1);
			return z0 + shift.z;
		}
		return SurfaceBelow(hullTris, px, py, plan.DeckFloor(deck) + shift.z + 2.0);
	};
	const AuMatrix4x4 plane = AuMatrix4x4::IdentityMatrix();

	for(const PlanParking& spot : plan.parking)
	{
		if(!OutdoorSpot(plan, spot))
			continue;
		if(!plan.ParkingFits(spot))
		{
			report.warnings << QString("A parking spot on deck %1 is neither on one room's floor nor all outside the hull.")
					.arg(spot.deck + 1);
			continue;
		}
		const QPointF c = plan.Corner(spot.cx, spot.cy);
		const double x = c.x() + shift.x, y = c.y() + shift.y;
		const double z = standAt(spot.deck, x, y, spot.cx, spot.cy) + .1;
		if(!VehicleKnown(spot, report))
			continue;
		AuScPart* part = AuScPart::Create(ParkingPartType(spot));
		if(AuScIcon* icon = dynamic_cast<AuScIcon*>(part))
		{
			const double turn = MakeParkingIcon(*icon, spot, AuPoint(x, y, z), spot.spacecraft
					|| (spot.rocket && spot.vehicle.isEmpty()) ? 0.f : ParkingTurn(spot), plane);
			if(AuScSpaceVehicleLauncher* launcher = dynamic_cast<AuScSpaceVehicleLauncher*>(icon))
				SetLauncherExit(*launcher, plan, spot, AuPoint(x, y, z), report);
			const quint16 id = icon->IsValid() ? design.Parts().AddPart(*icon) : 0;
			if(id)
			{
				++report.parking;
				report.launchers += spot.launcher ? 1 : 0;
				report.recoveries += spot.recovery ? 1 : 0;
				if(!spot.vehicle.isEmpty())
				{
					VehicleSpotSave v;
					v.id = id;
					v.commodity = VehicleCommodity(spot.vehicle);
					v.rotation = turn;
					report.vehicleSpots << v;
				}
				const QPointF half = plan.ParkingSize(spot) / 2.0;
				grow(x - half.x(), y - half.y());
				grow(x + half.x(), y + half.y());
			}
		}
		delete part;
	}

	for(const PlanArea& a : plan.areas)
	{
		if(a.cx1 <= a.cx0 || a.cy1 <= a.cy0)
			continue;
		const QPointF lo = plan.Corner(a.cx0, a.cy0), hi = plan.Corner(a.cx1, a.cy1);
		const double x0 = qMin(lo.x(), hi.x()) + shift.x, x1 = qMax(lo.x(), hi.x()) + shift.x;
		const double y0 = qMin(lo.y(), hi.y()) + shift.y, y1 = qMax(lo.y(), hi.y()) + shift.y;
		if(a.kind == "site")
			continue;		// The building's own site, made at the end (SetMainSite).
		if(a.kind.startsWith("walkway"))
			continue;		// Walkways are made with the hull (AddWalkways).
		if(a.kind == "buildzone" && !platform)
		{
			report.warnings << "A build zone was left out: the game takes build zones only on platforms (Building box, "
							   "Structure).";
			continue;
		}
		if(a.kind == "buildzone")
		{
			// On top of whatever is drawn on its deck: the roof of that deck's
			// hull, or the ground.
			const double z = SurfaceBelow(hullTris, (x0 + x1) / 2, (y0 + y1) / 2,
					plan.DeckFloor(a.deck) + plan.deckFeet + plan.skinFeet + shift.z + 1.0);
			const AuPoint n(0, 0, 1);
			AuScFaceList faces;
			faces.AddFace(AuScFaceTri(AuScPoint(x0, y0, z, 0.f, 0.f, n), AuScPoint(x1, y0, z, 0.f, 0.f, n), AuScPoint(x1, y1, z, 0.f, 0.f, n)));
			faces.AddFace(AuScFaceTri(AuScPoint(x0, y0, z, 0.f, 0.f, n), AuScPoint(x1, y1, z, 0.f, 0.f, n), AuScPoint(x0, y1, z, 0.f, 0.f, n)));
			AuScBuildZone zone;
			zone.AddFaces(faces);
			if(zone.IsValid() && design.Parts().AddPart(zone))
				report.notes << QString("A build zone of %1 by %2 ft at %3 ft up.").arg(qRound(x1 - x0)).arg(qRound(y1 - y0)).arg(qRound(z));
			continue;
		}
		if(noSite)
		{
			report.warnings << QString("A %1 area was left out: sea and aerial platforms must not have a site.").arg(a.kind);
			continue;
		}
		const int copies = a.kind == "field" ? qMax(1, fieldCopies) : 1;
		for(int k = 0; k < copies; ++k)
		{
			// The engine refuses exact duplicates: each sheet a tenth of a
			// foot further on.
			AuPointArray bnd;
			bnd.append(AuPoint(x0, y0 + .1 * k, 0));
			bnd.append(AuPoint(x1, y0 + .1 * k, 0));
			bnd.append(AuPoint(x1, y1 + .1 * k, 0));
			bnd.append(AuPoint(x0, y1 + .1 * k, 0));
			AuScSite site;
			site.MakeSite(bnd, plane);
			site.SetGrade(AuScSite::Level);
			if(a.kind == "field")
				site.SetPavement(WORLDTEX_DirtCrackedSmooth);
			else if(a.kind == "grass")
			{
				site.SetPavement(WORLDTEX_DirtCrackedSmooth);
				site.SetGrass(3);
			}
			else if(a.kind == "cobbles")
				site.SetPavement(WORLDTEX_CobblestoneLight);
			else if(a.kind == "tarmac")
				site.SetPavement(WORLDTEX_Tarmac);
			else
				site.SetPavement(WORLDTEX_ConcreteHeavy);
			if(site.IsValid())
				design.Parts().AddPart(site);
		}
		if(a.kind == "field")
		{
			const double m2 = (x1 - x0) * (y1 - y0) * 0.09290304;
			report.notes << QString("A field area of %1 m² (%2 field%3 each, %4 cop%5).").arg(qRound(m2)).arg(int(m2 / 4000))
					.arg(int(m2 / 4000) == 1 ? "" : "s").arg(copies).arg(copies == 1 ? "y" : "ies");
			if(m2 < 4000)
				report.warnings << QString("A field area is %1 m²: the game counts a field per 4,000 m², so this one counts "
						"for nothing. Draw it at least about 216 by 216 ft.").arg(qRound(m2));
		}
		grow(x0, y0);
		grow(x1, y1);
	}

	const double range = brief.lightRange > 0 ? brief.lightRange : 45.;
	for(const PlanProp& pr : plan.props)
	{
		const QPointF at = plan.CellPointToWorld(pr.x, pr.y);
		const double x = at.x() + shift.x, y = at.y() + shift.y;
		const double z = standAt(pr.deck, x, y, int(pr.x), int(pr.y));
		bool added = false;
		if(pr.kind == "tree" || pr.kind == "shrub")
		{
			AuScPart* part = AuScPart::Create(pr.kind == "tree" ? AuScPart::Part_Tree : AuScPart::Part_Shrub);
			if(AuScIcon* icon = dynamic_cast<AuScIcon*>(part))
			{
				icon->MakeIcon(AuPoint(x, y, z), 0.f, plane);
				added = icon->IsValid() && design.Parts().AddPart(*icon);
			}
			delete part;
		}
		else if(pr.kind == "lamp")
		{
			AddKitMesh(design, KitFrustum(AuPoint(x, y, z), .35, .25, 12, 6), KitLookNamed("steel"), "Lamp post");
			AuScLightBulb bulb;
			bulb.SetLight(QColor(255, 214, 160), float(1. / range), float(1. / (range * range)), -1.f, -1.f);
			bulb.MakeIcon(AuPoint(x, y, z + 12.5), 0.f, plane);
			added = bulb.IsValid() && design.Parts().AddPart(bulb);
		}
		else
		{
			AuScPart* part = AuScPart::Create(pr.kind == "guard" ? AuScPart::Part_TroopPost
					: pr.kind == "livestock" ? AuScPart::Part_LivestockPost : AuScPart::Part_CitizenPost);
			if(AuScIcon* icon = dynamic_cast<AuScIcon*>(part))
			{
				icon->MakeIcon(AuPoint(x, y, z + 2), 0.f, plane);
				added = icon->IsValid() && design.Parts().AddPart(*icon);
			}
			delete part;
		}
		if(added)
			grow(x, y);
		else
			report.warnings << QString("The engine did not take a %1 on deck %2.").arg(pr.kind).arg(pr.deck + 1);
	}
}

// Makes the building's site (the site parts with no pavement; the areas
// drawn are paved) the rectangle mn..mx, keeping its grass.
static void SetMainSite(AuBdDesign& design, const AuPoint& mn, const AuPoint& mx)
{
	QList<quint16> old;
	quint8 grass = 1;
	for(AuScParts::const_iterator it = design.Parts().constBegin(); it != design.Parts().constEnd(); ++it)
	{
		const AuScSite* site = dynamic_cast<const AuScSite*>(it.value());
		if(site && site->Pavement() == WORLDTEX_TYPE(0))
		{
			if(old.isEmpty())
				grass = site->Grass();
			old << it.key();
		}
	}
	for(quint16 id : old)
	{
		AuScParts deleted;
		design.Parts().DeletePart(id, deleted);
	}
	AuPointArray bnd;
	bnd.append(AuPoint(mn.x, mn.y, 0));
	bnd.append(AuPoint(mx.x, mn.y, 0));
	bnd.append(AuPoint(mx.x, mx.y, 0));
	bnd.append(AuPoint(mn.x, mx.y, 0));
	AuScSite site;
	site.MakeSite(bnd, AuMatrix4x4::IdentityMatrix());
	site.SetGrade(AuScSite::Level);
	site.SetGrass(grass);
	if(site.IsValid())
		design.Parts().AddPart(site);
}

// The box (x and y, feet) every part but the building's own site takes up.
static void PartsBox(const AuBdDesign& design, AuPoint& mn, AuPoint& mx)
{
	for(AuScParts::const_iterator it = design.Parts().constBegin(); it != design.Parts().constEnd(); ++it)
	{
		const AuScPart* part = it.value();
		if(!part || part->IsOmitted())
			continue;
		const AuScSite* site = dynamic_cast<const AuScSite*>(part);
		if(site && site->Pavement() == WORLDTEX_TYPE(0))
			continue;
		QSet<quint32> ids;
		part->VertexIds(ids);
		for(quint32 v : ids)
		{
			const AuPoint p = part->VertexLoc(v);
			mn = mn.Min(AuPoint(p.x, p.y, 0));
			mx = mx.Max(AuPoint(p.x, p.y, 0));
		}
	}
}

// The building's site: the one drawn (everything outside it is an error), or
// else the closest rectangle round all of the building, its parking and its
// ground. 'ground' is what AddPlanGround took up, 'shift' how far the plan
// moved onto the ground.
static void PlaceSite(AuBdDesign& design, const TriPlan& plan, const AuPoint& shift, const AuPoint& groundMin,
		const AuPoint& groundMax, const QRectF& generated, PlanBuildReport& report)
{
	const QRectF drawn = plan.SiteRect();
	if(drawn.isNull())
	{
		AuPoint mn(1e30, 1e30, 0), mx(-1e30, -1e30, 0);
		PartsBox(design, mn, mx);
		if(groundMin.x <= groundMax.x)
		{
			mn = mn.Min(groundMin);
			mx = mx.Max(groundMax);
		}
		if(!generated.isNull())
		{
			mn = mn.Min(AuPoint(generated.left(), generated.top(), 0));
			mx = mx.Max(AuPoint(generated.right(), generated.bottom(), 0));
		}
		if(mn.x > mx.x)
			return;
		// The origin (the middle of the hull) is inside it.
		mn = mn.Min(AuPoint(0, 0, 0));
		mx = mx.Max(AuPoint(0, 0, 0));
		SetMainSite(design, mn, mx);
		report.notes << QString("No site was drawn: the site is the closest rectangle round the building, %1 by %2 ft.")
				.arg(qRound(mx.x - mn.x)).arg(qRound(mx.y - mn.y));
		return;
	}
	const QRectF site = drawn.translated(shift.x, shift.y);
	const QRectF inside = site.adjusted(-.05, -.05, .05, .05);
	const QStringList drawnOut = plan.OutsideSiteText();
	for(const QString& line : drawnOut)
		report.errors << QString("Site: %1. Make the site bigger (Rooms page, Areas) or move them in.").arg(line);
	bool hullReported = false;
	for(const TriPlan::SiteProblem& p : plan.OutsideSite())
		hullReported = hullReported || p.what == "hull";
	// What the build made itself: the hull as it came out, the parking, the
	// fields and the spacecraft berths.
	QMap<QString, int> made;
	for(AuScParts::const_iterator it = design.Parts().constBegin(); it != design.Parts().constEnd(); ++it)
	{
		const AuScPart* part = it.value();
		if(!part || part->IsOmitted())
			continue;
		const AuScSite* s = dynamic_cast<const AuScSite*>(part);
		if(s && s->Pavement() == WORLDTEX_TYPE(0))
			continue;
		if(part->IsHullMesh() && hullReported)
			continue;
		if(s && !drawnOut.isEmpty())
			continue;		// A drawn area, already said.
		AuPoint mn(1e30, 1e30, 0), mx(-1e30, -1e30, 0);
		QSet<quint32> ids;
		part->VertexIds(ids);
		for(quint32 v : ids)
		{
			const AuPoint q = part->VertexLoc(v);
			mn = mn.Min(AuPoint(q.x, q.y, 0));
			mx = mx.Max(AuPoint(q.x, q.y, 0));
		}
		// By hand: QRectF::contains turns down rectangles of no width, as a
		// path's often is.
		if(mn.x <= mx.x && (mn.x < inside.left() || mx.x > inside.right() || mn.y < inside.top() || mx.y > inside.bottom()))
			made[part->TypeName()] += 1;
	}
	if(!made.isEmpty())
	{
		QStringList what;
		for(auto it = made.constBegin(); it != made.constEnd(); ++it)
			what << QString("%1 x %2").arg(it.value()).arg(it.key());
		report.errors << QString("Site: parts the build made reach outside the site (%1): the hull as shaped, the ramps "
				"and ladders down from hull doors, the parking laid out by itself, the fields of the Building box. Make "
				"the site bigger.").arg(what.join(", "));
	}
	if(!generated.isNull() && !inside.contains(generated))
		report.errors << "Site: the parking the build lays out by itself (Building box counts) does not fit in the site. "
						 "Draw the parking spots inside it instead, or make the site bigger.";
	SetMainSite(design, AuPoint(site.left(), site.top(), 0), AuPoint(site.right(), site.bottom(), 0));
	report.notes << QString("The site drawn: %1 by %2 ft.").arg(qRound(site.width())).arg(qRound(site.height()));
}

// The rest of a building: stand the drawn hull on the ground, move it into
// a building blueprint, and furnish it there.
// Decals, last, so that they lie on the finished hull (a ship's or a
// building's: the aim was picked on the finished blueprint).
namespace {

// Where the wraps lay a texture: the hull's middle and its axes, and the
// facade wrap's first floor.
struct WrapFrame
{
	AuPoint	mid, along, across;
	double	floor0 = 0;
	AuPoint	shift;			// The volume grid fit's move: the facade wrap keeps its place on the hull.
};

// A face's corners in feet across and up the texture, as wrap 'wrap' lays
// it (not "face"). The round wraps give the angle round in 'lon', and the
// sphere its latitude, 0 to 1, as y. 'wall': a facade face that is a wall
// (its y is height above the first floor) and not a flat top or bottom.
void WrapFeet(const QString& wrap, const AuScFace* f, const WrapFrame& fr, QVector<QPointF>& feet,
		QVector<double>& lon, bool& wall)
{
	const int n = f->VertexCount();
	feet.resize(n);
	lon.resize(n);
	wall = false;
	AuPoint facadeAlong(1, 0, 0);
	if(wrap == "facade" && n >= 3)
	{
		AuPoint normal = (f->Vertex(1) - f->Vertex(0)).Cross(f->Vertex(2) - f->Vertex(0));
		const double len = normal.Length();
		if(len > 1e-9)
			normal = normal / len;
		wall = fabs(normal.z) <= .7;
		const double h = sqrt(normal.x * normal.x + normal.y * normal.y);
		if(h > 1e-9)
			facadeAlong = AuPoint(-normal.y / h, normal.x / h, 0);
	}
	for(int v = 0; v < n; ++v)
	{
		const AuPoint at = f->Vertex(v);
		const AuPoint q = at - fr.mid;
		lon[v] = 0;
		if(wrap == "facade")
			feet[v] = wall ? QPointF((at - fr.shift).Dot(facadeAlong), at.z - fr.floor0) : QPointF(q.Dot(fr.across), q.Dot(fr.along));
		else if(wrap == "top")
			feet[v] = QPointF(q.Dot(fr.across), q.Dot(fr.along));
		else if(wrap == "side")
			feet[v] = QPointF(q.Dot(fr.along), q.z);
		else if(wrap == "front")
			feet[v] = QPointF(q.Dot(fr.across), q.z);
		else if(wrap == "cylinder")
		{
			lon[v] = atan2(q.z, q.Dot(fr.across));
			feet[v] = QPointF(0, q.Dot(fr.along));
		}
		else		// sphere
		{
			lon[v] = atan2(q.Dot(fr.along), q.Dot(fr.across));
			const double r = sqrt(q.Dot(q));
			const double lat = r > 1e-9 ? asin(qBound(-1.0, q.z / r, 1.0)) : 0.0;
			feet[v] = QPointF(0, (lat + M_PI / 2) / M_PI);
		}
	}
}

// Whether the texture's height and "once" apply to this wrap.
bool WrapTakesHeight(const QString& wrap)
{
	return wrap != "sphere";
}

bool WrapTakesOnce(const QString& wrap)
{
	return wrap != "face" && wrap != "sphere";
}

}	// namespace

// Textured colours (PlanPaint::texLib, texFile): their images go into the
// slots TriPlan::ForBuild gave them, and every hull face in such a slot (set
// by ApplyPaint, kept through the cuts) gets texture coordinates the way the
// colour is wrapped. Last, on the finished hull, so the cuts made after the
// paint cannot spoil the wrapping.
static void ApplyPlanTexturePaint(AuDesign& design, const TriPlan& plan, double zShift, PlanBuildReport& report)
{
	QMap<int, const PlanPaint*> bySlot;
	int noRoom = 0;
	for(const PlanPaint& p : plan.palette)
		if(p.HasTexture())
		{
			if(p.slot < 0)
				++noRoom;
			else if(!bySlot.contains(p.slot))
				bySlot.insert(p.slot, &p);
		}
	if(noRoom)
		report.warnings << QString("%1 textured colour(s) found no room in the ship's palette of textures; they are "
				"plain paint.").arg(noRoom);
	if(bySlot.isEmpty())
		return;

	// The hull's extent: the middle for the round wraps, the long axis.
	AuPoint mn(1e30, 1e30, 1e30), mx(-1e30, -1e30, -1e30);
	for(AuScParts::const_iterator it = design.Parts().constBegin(); it != design.Parts().constEnd(); ++it)
		if(it.value() && it.value()->IsHullMesh())
		{
			AuPoint a, b;
			it.value()->ModelExtents(a, b);
			mn = mn.Min(a);
			mx = mx.Max(b);
		}
	const bool hull = mn.x <= mx.x;
	const int longAxis = hull && (mx.y - mn.y) >= (mx.x - mn.x) ? 1 : 0;
	WrapFrame frame;
	frame.mid = (mn + mx) * .5;
	frame.along = longAxis ? AuPoint(0, 1, 0) : AuPoint(1, 0, 0);
	frame.across = longAxis ? AuPoint(1, 0, 0) : AuPoint(0, 1, 0);
	// The facade wrap's storeys: deck 1's floor where the build put it.
	frame.floor0 = plan.DeckFloor(0) + zShift;
	frame.shift = AuPoint(report.volumeShiftX, report.volumeShiftY, report.volumeShiftZ);
	const double deckFeet = qMax(1.0, plan.deckFeet);

	// Each colour's repeat: its width, its height, and where its first
	// repeat starts up the texture. "Once": the height of the faces it is on.
	struct Repeat { double width = 8, height = 8, wallHeight = 8, start = 0; bool once = false; };
	QMap<int, Repeat> repeats;
	for(auto sit = bySlot.constBegin(); sit != bySlot.constEnd(); ++sit)
	{
		const PlanPaint& p = *sit.value();
		Repeat r;
		r.width = qMax(0.25, p.texFeet);
		r.height = WrapTakesHeight(p.wrap) && p.texHeightFeet > 0 ? qMax(0.25, p.texHeightFeet) : r.width;
		r.wallHeight = WrapTakesHeight(p.wrap) && p.texHeightFeet > 0 ? r.height : deckFeet;
		if(p.texOnce && WrapTakesOnce(p.wrap) && hull)
		{
			double low = 1e30, high = -1e30;
			for(AuScParts::const_iterator it = design.Parts().constBegin(); it != design.Parts().constEnd(); ++it)
			{
				if(!it.value() || !it.value()->IsHullMesh())
					continue;
				AuScFaceList list;
				it.value()->Faces(list);
				for(int i = 0; i < list.size(); ++i)
				{
					if(list.at(i)->TextureIndex() != sit.key())
						continue;
					QVector<QPointF> feet;
					QVector<double> lon;
					bool wall;
					WrapFeet(p.wrap, list.at(i), frame, feet, lon, wall);
					if(p.wrap == "facade" && !wall)
						continue;
					for(const QPointF& f : feet)
					{
						low = qMin(low, f.y());
						high = qMax(high, f.y());
					}
				}
			}
			if(high - low > .25)
			{
				r.once = true;
				r.start = low;
				r.height = r.wallHeight = high - low;
			}
		}
		repeats.insert(sit.key(), r);
	}

	AuDesignTex palette[SCTEXI_Count];
	design.TexturePalette(palette);
	for(auto it = bySlot.constBegin(); it != bySlot.constEnd(); ++it)
	{
		const PlanPaint& p = *it.value();
		if(p.texLib >= 0)
		{
			palette[it.key()].SetTexLibId(quint16(p.texLib));
			continue;
		}
		QImage image(p.texFile);		// Loaded here so that the build can say it was made smaller.
		QString error;
		ProcTex tex;
		const bool proc = IsProcTexSpec(p.texFile) && ParseProcTex(p.texFile, tex, error);
		if(proc && tex.kind == "neon_strip")
		{
			// The line keeps the thickness it has at a square repeat (a
			// deck's height on the facade wrap's walls).
			const Repeat& r = repeats[it.key()];
			const double usual = p.wrap == "facade" ? (p.texHeightFeet > 0 && !r.once ? r.width : deckFeet) : r.width;
			tex.thin = qMax(1.0, (p.wrap == "facade" ? r.wallHeight : r.height) / usual);
			image = MakeProcTex(tex);
		}
		const int most = TextureSideLimit(p.texMaxSide > 0 ? p.texMaxSide : plan.textureMaxSide);
		if(image.isNull() && !LoadPaintImage(p.texFile, image, error, most))
		{
			report.warnings << QString("The texture of the colour '%1' could not be read (%2); it shows the game's "
					"Wall Metal instead.").arg(p.name, error);
			palette[it.key()].SetTexLibId(96);
			continue;
		}
		if(image.width() > most || image.height() > most)
		{
			image = image.scaled(most, most, Qt::KeepAspectRatio, Qt::SmoothTransformation);
			report.notes << QString("The texture of the colour '%1' was made smaller, to %2 by %3 pixels (its largest "
					"side is set to %4).").arg(p.name).arg(image.width()).arg(image.height()).arg(most);
		}
		if(image.width() > kGameDesignerImageSide || image.height() > kGameDesignerImageSide)
			report.notes << QString("The texture of the colour '%1' is %2 by %3 pixels. The game up to 2.0.9.1 makes it "
					"256 pixels at most when it loads the design; the newest OpenShores source takes up to 2048.").arg(p.name)
					.arg(image.width()).arg(image.height());
		QString imageName = QFileInfo(p.texFile).fileName();
		if(proc)
			imageName = ProcTexImageName(tex);
		palette[it.key()].SetImage(imageName, image);
	}
	design.SetTexturePalette(palette);
	if(!hull)
		return;

	int faces = 0;
	for(AuScParts::iterator it = design.Parts().begin(); it != design.Parts().end(); ++it)
	{
		AuScPart* part = it.value();
		if(!part || !part->IsHullMesh())
			continue;
		AuScFaceList list;
		part->Faces(list);
		bool changed = false;
		for(auto sit = bySlot.constBegin(); sit != bySlot.constEnd(); ++sit)
		{
			const quint8 slot = quint8(sit.key());
			const PlanPaint& p = *sit.value();
			const Repeat& rep = repeats[sit.key()];
			const double size = rep.width;
			AuScSelectInfo sel;
			for(int i = 0; i < list.size(); ++i)
				if(list.at(i)->TextureIndex() == slot)
					sel.m_Faces.insert(i);
			if(sel.m_Faces.isEmpty())
				continue;
			changed = true;
			faces += sel.m_Faces.size();
			if(p.wrap == "face")
			{
				list.TextureUnwrap(sel, slot, size, AuScFaceList::UNWRAP_ByFace, 45.f, true, longAxis,
						AuMatrix4x4::IdentityMatrix());
				// Laid on 'size' feet a repeat both ways: the height and the
				// offset after.
				const double up = size / rep.height;
				if(up != 1 || p.texOffsetX != 0 || p.texOffsetY != 0)
					for(int fi : sel.m_Faces)
					{
						AuScFace* f = list[fi];
						for(int v = 0; v < f->VertexCount(); ++v)
						{
							const AuScPoint now = f->Vertex(v);
							const QPointF want(now.m_Tx - p.texOffsetX / size,
									now.m_Ty * up - p.texOffsetY / rep.height);
							f->TextureMove(v, QPointF(want.x() - now.m_Tx, want.y() - now.m_Ty));
						}
					}
				if(p.texRotate != 0)
					for(int fi : sel.m_Faces)
					{
						AuScFace* f = list[fi];
						for(int v = 0; v < f->VertexCount(); ++v)
							f->TextureRotate(v, QPointF(0, 0), p.texRotate * M_PI / 180);
					}
				continue;
			}
			// Round the length: as many repeats round it as keep the texture
			// about 'size' feet across; round a ball the same at its widest.
			const double round = p.wrap == "sphere" ? qMax(mx.x - mn.x, qMax(mx.y - mn.y, mx.z - mn.z))
					: (longAxis ? qMax(mx.x - mn.x, mx.z - mn.z) : qMax(mx.y - mn.y, mx.z - mn.z));
			const double reps = qMax(1.0, std::round(M_PI * qMax(1.0, round) / size));
			for(int fi : sel.m_Faces)
			{
				AuScFace* f = list[fi];
				const int n = f->VertexCount();
				QVector<QPointF> feet, uv(n);
				QVector<double> lon;
				bool wall;
				WrapFeet(p.wrap, f, frame, feet, lon, wall);
				for(int v = 0; v < n; ++v)
				{
					if(p.wrap == "sphere")
						uv[v] = QPointF(0, feet[v].y() * reps);
					else
					{
						// Facade walls: one repeat a deck from the deck floors
						// unless a height is given, so storeys line up.
						const bool facadeWall = p.wrap == "facade" && wall;
						const double height = facadeWall ? rep.wallHeight : rep.height;
						const double start = rep.once && (p.wrap != "facade" || wall) ? rep.start : 0.0;
						uv[v] = QPointF((feet[v].x() - p.texOffsetX) / size, (feet[v].y() - start - p.texOffsetY) / height);
					}
				}
				if(p.wrap == "cylinder" || p.wrap == "sphere")
				{
					// Across the seam behind, the face would run the whole
					// way round the other way: keep its corners together.
					bool high = false, low = false;
					for(double l : lon)
					{
						high = high || l > M_PI / 2;
						low = low || l < -M_PI / 2;
					}
					for(int v = 0; v < n; ++v)
					{
						const double l = (high && low && lon[v] < 0) ? lon[v] + 2 * M_PI : lon[v];
						uv[v].setX(l / (2 * M_PI) * reps);
					}
				}
				if(p.texRotate != 0)
				{
					const double a = p.texRotate * M_PI / 180, c = cos(a), sn = sin(a);
					for(QPointF& t : uv)
						t = QPointF(t.x() * c - t.y() * sn, t.x() * sn + t.y() * c);
				}
				for(int v = 0; v < n; ++v)
				{
					const AuScPoint now = f->Vertex(v);
					f->TextureMove(v, QPointF(uv[v].x() - now.m_Tx, uv[v].y() - now.m_Ty));
				}
				f->SetTextureIndex(slot);
			}
		}
		if(changed)
			part->SetFaces(list);
	}
	if(faces)
		report.notes << QString("Textured paint: %1 hull face(s) in %2 texture(s).").arg(faces).arg(bySlot.size());
	for(auto rit = repeats.constBegin(); rit != repeats.constEnd(); ++rit)
		if(rit.value().once)
			report.notes << QString("Textured paint: the colour '%1' shows once up its faces (one repeat %2 ft high).")
					.arg(bySlot.value(rit.key())->name).arg(rit.value().height, 0, 'f', 1);
}

// Panel lines (TriPlan::panelLines): thin strips a shade darker than the
// hull, just off its skin, where a plane cuts each hull face: round the hull
// at every deck line ("decks"), and with "grid" also across it every 20 ft
// along its length. As in the Rio Grande's hull, overlay strips instead of
// painted textures: they cost no image memory. Decal parts, so they add no
// volume and stop no one. Where the hull has a door or a window there is no
// face, so no strip. Returns the faces added.
static int AddPanelLines(AuDesign& design, const TriPlan& plan, double zShift, PlanBuildReport& report)
{
	if(plan.panelLines != "decks" && plan.panelLines != "grid")
		return 0;
	const double width = .2, lift = .04;
	struct Cut { AuPoint normal; double at; QString name; };
	QList<Cut> cuts;
	for(int d = 1; d < plan.Decks(); ++d)
		cuts << Cut{ AuPoint(0, 0, 1), plan.DeckFloor(d) + zShift, QString("Panel Line deck %1").arg(d + 1) };

	// The hull's faces, each with its outward normal.
	struct HullFace { AuPoint v[3]; AuPoint n; QColor paint; bool theme; };
	QVector<HullFace> faces;
	AuPoint mn(1e30, 1e30, 1e30), mx(-1e30, -1e30, -1e30);
	const SolidMesh solid = HullSolidOf(design.Parts());
	for(AuScParts::const_iterator it = design.Parts().constBegin(); it != design.Parts().constEnd(); ++it)
	{
		const AuScPart* part = it.value();
		if(!part || !part->IsHullMesh() || part->IsOmitted() || part->GroupName() == "Frame")
			continue;
		AuScFaceList list;
		part->Faces(list);
		for(int i = 0; i < list.size(); ++i)
		{
			const AuScFace* f = list.at(i);
			for(int k = 1; k + 1 < f->VertexCount(); ++k)
			{
				HullFace h;
				h.v[0] = f->Vertex(0);
				h.v[1] = f->Vertex(k);
				h.v[2] = f->Vertex(k + 1);
				AuPoint n = (h.v[1] - h.v[0]).Cross(h.v[2] - h.v[0]);
				const double len = n.Length();
				if(len < 1e-9)
					continue;
				n = n / len;
				const AuPoint mid = (h.v[0] + h.v[1] + h.v[2]) / 3.0;
				bool on = false;
				if(solid.HasInside() && solid.Contains(mid + n * .3, &on) && !on)
					n = n * -1.0;
				h.n = n;
				h.theme = f->ColorTheme() < AuScFace::THEME_Count;
				h.paint = f->Paint();
				faces << h;
				for(const AuPoint& p : h.v)
				{
					mn = mn.Min(p);
					mx = mx.Max(p);
				}
			}
		}
	}
	if(faces.isEmpty())
		return 0;
	if(plan.panelLines == "grid")
	{
		// Across the length (the game's fore is +y), from the middle out.
		const double spacing = 20, mid = (mn.y + mx.y) / 2;
		int n = 0;
		for(double y = mid; y > mn.y + spacing / 2; y -= spacing)
			cuts << Cut{ AuPoint(0, 1, 0), y, QString("Panel Line %1").arg(++n) };
		for(double y = mid + spacing; y < mx.y - spacing / 2; y += spacing)
			cuts << Cut{ AuPoint(0, 1, 0), y, QString("Panel Line %1").arg(++n) };
	}

	int added = 0;
	for(const Cut& cut : cuts)
	{
		AuScFaceList strips;
		for(const HullFace& h : faces)
		{
			// Faces lying along the plane would give no clean line.
			if(std::fabs(h.n.Dot(cut.normal)) > .9)
				continue;
			double s[3];
			for(int k = 0; k < 3; ++k)
				s[k] = h.v[k].Dot(cut.normal) - cut.at;
			QList<AuPoint> ends;
			for(int k = 0; k < 3; ++k)
			{
				const double a = s[k], b = s[(k + 1) % 3];
				if((a < 0 && b > 0) || (a > 0 && b < 0))
					ends << h.v[k] + (h.v[(k + 1) % 3] - h.v[k]) * (a / (a - b));
			}
			if(ends.size() != 2)
				continue;
			AuPoint along = ends.at(1) - ends.at(0);
			const double length = along.Length();
			if(length < .05)
				continue;
			along = along / length;
			// Across the line, in the face.
			AuPoint across = h.n.Cross(along);
			if(across.Length() < 1e-9)
				continue;
			across = across / across.Length();
			const AuPoint out = h.n * lift, half = across * (width / 2);
			const AuPoint a = ends.at(0) - half + out, b = ends.at(1) - half + out;
			const AuPoint c = ends.at(1) + half + out, d = ends.at(0) + half + out;
			const QColor colour = h.theme || h.paint.alpha() == 0 ? QColor(40, 42, 46)
					: QColor(h.paint.red(), h.paint.green(), h.paint.blue()).darker(170);
			// Facing out: the game sees a triangle from the side its corners
			// go round clockwise ((V2 - V0) x (V1 - V0)).
			const bool flip = (c - a).Cross(b - a).Dot(h.n) < 0;
			AuScFaceTri t1(AuScPoint(a, 0.f, 0.f, h.n), AuScPoint(flip ? c : b, 0.f, 0.f, h.n), AuScPoint(flip ? b : c, 0.f, 0.f, h.n));
			AuScFaceTri t2(AuScPoint(a, 0.f, 0.f, h.n), AuScPoint(flip ? d : c, 0.f, 0.f, h.n), AuScPoint(flip ? c : d, 0.f, 0.f, h.n));
			for(AuScFaceTri* t : { &t1, &t2 })
			{
				t->SetPaint(colour);
				strips.AddFace(*t);
			}
		}
		if(strips.isEmpty())
			continue;
		AuScDecal part;
		part.AddFaces(strips);
		part.SetGroupName(cut.name);
		if(part.IsValid() && design.Parts().AddPart(part))
			added += strips.size();
	}
	if(added)
	{
		report.notes << QString("Panel lines: %1 faces (%2).").arg(added)
				.arg(plan.panelLines == "grid" ? "at the deck lines and across every 20 ft" : "at the deck lines");
		if(plan.maxFaces > 0 && report.hullFaces + added > plan.maxFaces)
			report.warnings << QString("The panel lines add %1 faces; with the hull's %2 that is over the face budget of %3.")
					.arg(added).arg(report.hullFaces).arg(plan.maxFaces);
	}
	return added;
}

static void ApplyPlanDecals(AuDesign& design, const TriPlan& plan, PlanBuildReport& report)
{
	if(!plan.buildLeaveOut.contains("decals"))
	{
		const DecalsApplied applied = ApplyDecals(design, DecalsMoved(plan.decals, report.volumeShiftX,
				report.volumeShiftY, report.volumeShiftZ));
		report.decals = applied.parts;
		report.decalFaces = applied.faces;
		report.notes << applied.notes;
		report.warnings << applied.warnings;
		if(report.decalFaces && plan.maxFaces > 0 && report.hullFaces + report.decalFaces > plan.maxFaces)
			report.warnings << QString("The decals add %1 faces; with the hull's %2 that is over the face budget of %3.")
					.arg(report.decalFaces).arg(report.hullFaces).arg(plan.maxFaces);
	}
}

// The design's own texture images stored with fewer bits a pixel (#26,
// texcompress.h), as the plan or the colour asks. "auto" ones only when the
// blueprint is near the size limit (90 %), then as 256 colours. After every
// slot has its image (paint, doors, consoles, decals), so each is done once.
static void CompressPlanTextures(AuDesign& design, const TriPlan& plan, PlanBuildReport& report)
{
	AuDesignTex palette[SCTEXI_Count];
	design.TexturePalette(palette);
	QString keys[SCTEXI_Count];
	bool any = false;
	for(int i = 0; i < SCTEXI_Count; ++i)
	{
		if(palette[i].Image().isNull())
			continue;
		keys[i] = plan.textureCompression;
		for(const PlanPaint& p : plan.palette)
			if(p.slot == i && !p.texCompression.isEmpty())
				keys[i] = p.texCompression;
		any = true;
	}
	if(!any)
		return;
	auto apply = [&](bool autoOnes, const QString& autoKey, qint64& before, qint64& after) {
		for(int i = 0; i < SCTEXI_Count; ++i)
		{
			if(keys[i].isEmpty() || (keys[i] == "auto") != autoOnes)
				continue;
			const QString key = autoOnes ? autoKey : keys[i];
			if(key == "full")
				continue;
			const QImage& old = palette[i].Image();
			const QImage small = CompressTexture(old, key);
			before += old.sizeInBytes();
			after += small.sizeInBytes();
			palette[i].SetImage(palette[i].ImageName(), small);
		}
	};
	qint64 before = 0, after = 0;
	apply(false, QString(), before, after);
	design.SetTexturePalette(palette);
	if(after < before)
		report.notes << QString("Textures stored compressed: %1 KB instead of %2 KB.")
				.arg(qRound(after / 1024.0)).arg(qRound(before / 1024.0));
	const double limit = double(plan.IsBuilding() ? AuBdReport::SizeLimit() : AuScReport::SizeLimit());
	if(double(design.MemoryUsage()) < limit * 0.9)
		return;
	before = after = 0;
	apply(true, "256", before, after);
	if(after >= before)
		return;
	design.SetTexturePalette(palette);
	report.notes << QString("The blueprint is near the game's size limit, so its texture images were stored as 256 "
			"colours (%1 KB instead of %2 KB). Choose the compression on the Paint page to keep full colour.")
			.arg(qRound(after / 1024.0)).arg(qRound(before / 1024.0));
}

// Near or over the game's blueprint size limit (AuScReport::SizeLimit for
// ships and stations, AuBdReport::SizeLimit for buildings, on the
// uncompressed data): a warning saying what takes the room, so the cause is
// plain (a big stepped hull's roof walkways went over it unseen, 30 Nov 2026).
static void WarnNearSizeLimit(const AuDesign& design, const TriPlan& plan, PlanBuildReport& report)
{
	const double limit = double(plan.IsBuilding() ? AuBdReport::SizeLimit() : AuScReport::SizeLimit());
	const double used = double(design.MemoryUsage());
	if(used < limit * 0.9)
		return;
	QMap<QString, double> byWhat;
	for(AuScParts::const_iterator it = design.Parts().constBegin(); it != design.Parts().constEnd(); ++it)
	{
		const AuScPart* p = it.value();
		if(!p)
			continue;
		const QString group = p->GroupName();
		const QString what = group == "Walkway" ? "walkways"
				: group.startsWith("Decal") ? "decals"
				: (p->Type() == AuScPart::Part_Hull && group.isEmpty()) ? "the hull"
				: "the rest";
		byWhat[what] += double(p->MemoryUsage());
	}
	{
		double tex = 0.0;
		for(int i = 0; i < SCTEXI_Count; ++i)
			tex += double(design.TexturePaletteImage(i).sizeInBytes());
		if(tex > 0.0)
			byWhat["textures"] += tex;
	}
	QList<QPair<double, QString> > sorted;
	for(auto it = byWhat.constBegin(); it != byWhat.constEnd(); ++it)
		sorted << qMakePair(-it.value(), it.key());
	std::sort(sorted.begin(), sorted.end());
	QStringList parts;
	for(const QPair<double, QString>& w : sorted)
		parts << QString("%1 %2 %").arg(w.second).arg(qRound(-w.first * 100.0 / used));
	report.warnings << QString("The blueprint is at %1 % of the game's size limit (%2 of %3 MB)%4. Of that: %5.")
			.arg(qRound(used * 100.0 / limit)).arg(used / 1e6, 0, 'f', 1).arg(limit / 1e6, 0, 'f', 0)
			.arg(used > limit ? "; the game will not take it" : "").arg(parts.join(", "));
}

// The weapon emitters (already where they go in the blueprint), one to each
// fire control station and console. A station placed by hand with its own
// weapon bay keeps it (the Tarpan's six energy bays were turned ballistic by
// their emitters' older choice): an emitter goes first to a station that runs
// its bay already, then to one whose bay was not chosen by hand (which takes
// the emitter's), and only then to a hand-chosen one of another bay, which is
// a warning.
static void AssignWeaponEmitters(AuScParts& parts, const QVector<AuPoint>& emitters, const QVector<int>& modules,
		const QVector<int>& bays, const QHash<int, quint16>& bayParts, const QSet<quint16>& handChosenIds,
		PlanBuildReport& report)
{
	QList<AuScPart*> stations;
	QSet<AuScPart*> handChosen;
	for(AuScParts::iterator it = parts.begin(); it != parts.end(); ++it)
	{
		AuScPart* part = it.value();
		if(!part || (part->Type() != AuScPart::Part_StationFireControl && part->Type() != AuScPart::Part_ConsoleFireControl))
			continue;
		stations << part;
		if(handChosenIds.contains(it.key()))
			handChosen.insert(part);
	}
	auto moduleName = [](int module) {
		for(const QPair<int, QString>& choice : FireControlModules())
			if(choice.first == module)
				return choice.second;
		return QString("module %1").arg(module);
	};
	QVector<bool> used(stations.size(), false);
	int placedEmitters = 0;
	// An emitter that fires for a station placed by hand goes to that one,
	// which keeps the bay it runs.
	QVector<bool> done(emitters.size(), false);
	for(int e = 0; e < emitters.size(); ++e)
	{
		const quint16 id = bayParts.value(bays.value(e), 0);
		AuScPart* part = id ? parts.value(id) : 0;
		const int i = part ? stations.indexOf(part) : -1;
		if(i < 0 || used[i])
			continue;
		used[i] = true;
		done[e] = true;
		part->SetEmitLoc(emitters.at(e));
		++placedEmitters;
		++report.weaponEmitters;
	}
	QMap<QPair<int, int>, int> kept;		// (emitter's bay, station's hand-chosen bay): how many.
	for(int e = 0; e < emitters.size(); ++e)
	{
		if(done[e])
			continue;
		const int want = modules.value(e);
		int pick = -1;
		for(int i = 0; i < stations.size() && pick < 0; ++i)
			if(!used[i] && int(stations.at(i)->Module()) == want)
				pick = i;
		for(int i = 0; i < stations.size() && pick < 0; ++i)
			if(!used[i] && !handChosen.contains(stations.at(i)))
				pick = i;
		for(int i = 0; i < stations.size() && pick < 0; ++i)
			if(!used[i])
				pick = i;
		if(pick < 0)
			break;
		used[pick] = true;
		AuScPart* part = stations.at(pick);
		if(int(part->Module()) != want)
		{
			bool known = false;
			for(const QPair<int, QString>& choice : FireControlModules())
				known = known || choice.first == want;
			if(handChosen.contains(part))
				kept[qMakePair(want, int(part->Module()))] += 1;
			else if(known)
				part->SetModule(COMMODITYID(want));
			else
				report.warnings << QString("Weapon bay module %1 is not one a station can run; that bay keeps module %2.")
						.arg(want).arg(int(part->Module()));
		}
		part->SetEmitLoc(emitters.at(e));
		++placedEmitters;
		++report.weaponEmitters;
	}
	for(auto it = kept.constBegin(); it != kept.constEnd(); ++it)
		report.warnings << QString("%1 weapon emitter(s) ask for a %2, but the fire control station(s) they went to "
								   "were set to a %3 by hand, which they keep. Set the emitters' bay to match "
								   "(Rooms page, right click on each) to make this go away.")
								   .arg(it.value()).arg(moduleName(it.key().first), moduleName(it.key().second));
	if(placedEmitters < emitters.size())
		report.warnings << QString("%1 weapon emitter(s) left over: the game keeps one on each fire control "
								   "station, and there %2 %3.").arg(emitters.size() - placedEmitters)
								   .arg(placedEmitters == 1 ? "is" : "are").arg(placedEmitters);
}

// The texture slots no face, textured colour or image of the design uses yet.
static QList<int> FreeTextureSlots(AuDesign& design, const TriPlan& plan)
{
	AuDesignTex palette[SCTEXI_Count];
	design.TexturePalette(palette);
	QSet<int> busy;
	busy << SCTEXI_Material << 0 << 1 << 2 << 5;
	for(const PlanPaint& p : plan.palette)
		if(p.slot >= 0)
			busy << p.slot;
	// A door lists only the faces of the state it is in, so a slot with an
	// image (the door pictures) is taken whatever the faces say.
	for(int i = 0; i < SCTEXI_Count; ++i)
		if(!palette[i].Image().isNull())
			busy << i;
	for(AuScParts::const_iterator it = design.Parts().constBegin(); it != design.Parts().constEnd(); ++it)
	{
		if(!it.value())
			continue;
		AuScFaceList faces;
		it.value()->Faces(faces);
		for(const AuScFace* f : faces)
			busy << int(f->TextureIndex());
	}
	QList<int> spare;
	for(int i = 0; i < SCTEXI_Count; ++i)
		if(!busy.contains(i))
			spare << i;
	return spare;
}

// The first of them, -1 if none.
static int FreeTextureSlot(AuDesign& design, const TriPlan& plan)
{
	const QList<int> spare = FreeTextureSlots(design, plan);
	return spare.isEmpty() ? -1 : spare.first();
}

// Ceiling lights (lights.h), after the signs and displays so that the
// fittings keep clear of them.
static void AddPlanLights(AuDesign& design, const TriPlan& plan, const AuMatrix4x4& turn, const AuPoint& shift,
		PlanBuildReport& report)
{
	const CeilingLightsResult lights = AddCeilingLights(design, plan, turn, shift);
	report.notes << lights.notes;
	report.warnings << lights.warnings;
}

// The room shapes of the interior styles (#25 step 2), before the signs and
// the lights so that they keep clear of them.
static void AddPlanTrim(AuDesign& design, const TriPlan& plan, const QList<DeckRoom>& deckRooms, const AuMatrix4x4& turn,
		const AuPoint& shift, PlanBuildReport& report)
{
	QList<TrimRoom> rooms;
	for(const DeckRoom& dr : deckRooms)
	{
		if(dr.lift || dr.meshId == 0)
			continue;
		TrimRoom t;
		t.room = dr.room;
		t.deck = dr.deck;
		t.group = dr.group;
		rooms << t;
	}
	// The faces count against the plan's face budget (the user, 2026-12-14).
	const InteriorTrimResult trim = AddInteriorTrim(design, plan, rooms, turn, shift, plan.maxFaces / 2);
	report.notes << trim.notes;
	report.warnings << trim.warnings;
	const InteriorTrimResult bridge = AddBridgeShapes(design, plan, rooms, turn, shift, plan.maxFaces * 2 / 3);
	report.notes << bridge.notes;
	report.warnings << bridge.warnings;
}

// The media screens of a building (piece "screen"): dark in the game, marked
// for a hook in the client that shows the player's pictures (livedisplay.h). In
// a room a mesh, outdoors a hull part, moved out onto the shaped wall.
static void AddScreens(AuDesign& design, const TriPlan& plan, const AuScTriList& hullTris, const AuMatrix4x4& turn,
		const AuPoint& shift, PlanBuildReport& report)
{
	QList<PlanPiece> screens;
	for(const PlanPiece& p : plan.pieces)
		if(p.kind == "screen" && !p.skip && p.deck >= 0 && p.deck < plan.Decks() && PieceProblem(plan, p).isEmpty())
			screens << PieceFilled(plan, p);
	if(screens.isEmpty())
		return;
	const int slot = FreeTextureSlot(design, plan);
	if(slot < 0)
	{
		report.warnings << "Every texture slot is in use, so the media screens were left out: they need one for their dark picture.";
		return;
	}
	QImage still(64, 64, QImage::Format_RGB32);
	for(int y = 0; y < 64; ++y)
		for(int x = 0; x < 64; ++x)
			still.setPixel(x, y, x < 1 || y < 1 || x > 62 || y > 62 ? qRgb(34, 38, 46) : qRgb(9 + y / 12, 11 + y / 10, 17 + y / 7));
	AuDesignTex palette[SCTEXI_Count];
	design.TexturePalette(palette);
	palette[slot].SetImage("media-screen.png", CompressTexture(still, "256-flat"));
	design.SetTexturePalette(palette);
	const auto standAt = OutdoorStandAt(plan, hullTris);
	// What the pieces already made put on the walls (cornices, ribs): a screen
	// goes in front of it. Design space.
	QVector<AuPoint> fitted;
	for(AuScParts::const_iterator it = design.Parts().constBegin(); it != design.Parts().constEnd(); ++it)
		if(it.value() && it.value()->IsHullMesh() && it.value()->GroupName().startsWith("Piece"))
		{
			AuScFaceList faces;
			it.value()->Faces(faces);
			for(const AuScFace* f : faces)
				for(int v = 2; v < f->VertexCount(); ++v)
					fitted << AuPoint(f->Vertex(0)) << AuPoint(f->Vertex(v - 1)) << AuPoint(f->Vertex(v));
		}
	int n = 0, inside = 0;
	for(const PlanPiece& p : screens)
	{
		const bool in = p.shape == "inside";
		double z = plan.DeckFloor(p.deck) + plan.floorFeet / 2;
		if(!in && (p.shape == "posts" || p.base == "roof"))
		{
			PlanPiece q = p;
			q.lift = 0;
			z = PieceStandsAt(plan, q, hullTris, standAt);
		}
		ScreenPlace s = PlaceScreen(plan, p, z);
		double back = .1, front = .2;		// Feet out from the line.
		if(!in && p.shape == "wall")
		{
			// The wall's surface behind it, seen from out there: the hull is
			// shaped, so it may be feet out, and slope.
			double least = 1e30, most = -1e30;
			for(int i = 0; i <= 6; ++i)
				for(int j = 0; j <= 4; ++j)
				{
					const AuPoint at = s.left + (s.right - s.left) * (i / 6.0) + s.up * (s.height * j / 4);
					double hit = -1;
					for(const AuScTri& t : hullTris)
					{
						const double d = RayHitsTriangle(at + s.out * 15, s.out * -1.0, AuPoint(t.V0()), AuPoint(t.V1()), AuPoint(t.V2()));
						if(d >= 0 && (hit < 0 || d < hit))
							hit = d;
					}
					if(hit < 0 || hit > 24)
						continue;
					least = qMin(least, 15 - hit);
					most = qMax(most, 15 - hit);
				}
			// The fittings before it: every face over the screen, however thin.
			const AuPoint zero = turn.Project(AuPoint(0, 0, 0)), ll = turn.Project(s.left) + shift, out = turn.Project(s.out) - zero;
			const AuPoint along = (turn.Project(s.right) - turn.Project(s.left)) / qMax(1e-6, s.width), high = turn.Project(s.up) - zero;
			for(int f = 0; f + 2 < fitted.size(); f += 3)
			{
				double lo[3] = { 1e30, 1e30, 1e30 }, hi[3] = { -1e30, -1e30, -1e30 };
				for(int v = 0; v < 3; ++v)
				{
					const AuPoint q = fitted.at(f + v) - ll;
					const double at[3] = { q.Dot(along), q.Dot(high), q.Dot(out) };
					for(int k = 0; k < 3; ++k)
					{
						lo[k] = qMin(lo[k], at[k]);
						hi[k] = qMax(hi[k], at[k]);
					}
				}
				if(hi[0] > .05 && lo[0] < s.width - .05 && hi[1] > .05 && lo[1] < s.height - .05 && hi[2] > -3 && hi[2] < 5)
					most = qMax(most, hi[2]);
			}
			if(most > -1e30)
			{
				least = qMin(least, most);
				front = most + .35;
				back = qMax(front - 6, least - .3);
			}
		}
		const AuPoint f0 = s.left + s.out * front, f1 = s.right + s.out * front, up = s.up * s.height;
		const AuPoint b0 = s.left + s.out * back, b1 = s.right + s.out * back;
		// Tilted, its back is parallel to its front.
		const AuPoint deep = s.face * -qMax(.1, front - back);
		const bool flat = std::fabs(p.lean) < 1;
		const AuPoint q[8] = { flat ? b0 : f0 + deep, flat ? b1 : f1 + deep, (flat ? b1 : f1 + deep) + up, (flat ? b0 : f0 + deep) + up,
				f0, f1, f1 + up, f0 + up };
		auto box = [&](AuScFaceList& faces, const AuPoint* c, bool screen) {
			static const int sides[6][4] = { { 4, 5, 6, 7 }, { 0, 1, 2, 3 }, { 0, 1, 5, 4 }, { 3, 2, 6, 7 }, { 0, 3, 7, 4 }, { 1, 2, 6, 5 } };
			static const float uv[4][2] = { { 0, 1 }, { 1, 1 }, { 1, 0 }, { 0, 0 } };
			const AuPoint middle = (c[0] + c[6]) / 2.0;
			for(int side = 0; side < 6; ++side)
				for(int i = 1; i < 3; ++i)
				{
					const int* w = sides[side];
					int j = i, k = i + 1;
					AuPoint normal = (c[w[k]] - c[w[0]]).Cross(c[w[j]] - c[w[0]]);
					if(normal.Dot(c[w[0]] - middle) < 0)
					{
						std::swap(j, k);
						normal = normal * -1.0;
					}
					normal = normal / qMax(1e-9, double(normal.Length()));
					const AuPoint way = turn.Project(normal) - turn.Project(AuPoint(0, 0, 0));
					auto at = [&](int v) {
						return AuScPoint(turn.Project(c[w[v]]) + shift, uv[v][0], uv[v][1], way);
					};
					AuScFaceTri t(at(0), at(j), at(k));
					if(screen && side == 0)
					{
						t.SetTextureIndex(quint8(slot));
						t.SetPaint(QColor(0, 0, 0, 0));
						t.SetSelfIllumination(.6f);
					}
					else
						t.SetPaint(QColor(30, 33, 38));
					faces.AddFace(t);
				}
		};
		AuScFaceList faces;
		box(faces, q, true);
		const QString name = QString("Screen %1 #osd1-%2").arg(n + 1).arg(LiveMediaKind);
		bool ok = false;
		if(in)
		{
			AuScMesh mesh;
			mesh.AddFaces(faces);
			mesh.SetGroupName(name);
			ok = mesh.IsValid() && design.Parts().AddPart(mesh);
			inside += ok ? 1 : 0;
		}
		else
		{
			AuScHull hull;
			hull.AddFaces(faces);
			hull.SetGroupName(name);
			ok = hull.IsValid() && design.Parts().AddPart(hull);
		}
		if(!ok)
		{
			report.warnings << QString("The engine did not take the media screen on deck %1.").arg(p.deck + 1);
			continue;
		}
		++n;
		if(p.shape == "posts")
			for(double side : { .2, .8 })
			{
				// Behind the screen, from the ground to its middle.
				const AuPoint r = (s.right - s.left) / qMax(1e-6, s.width), foot = q[0] + (q[1] - q[0]) * side;
				const double w = qBound(.25, s.width * .02, .8), high = foot.z + s.up.z * s.height * .5;
				const AuPoint m = foot + s.up * (s.height * .5) - s.out * (w + .02);
				const AuPoint low(m.x, m.y, z - .3), top(m.x, m.y, high);
				const AuPoint c[8] = { low - r * w - s.out * w, low + r * w - s.out * w, top + r * w - s.out * w, top - r * w - s.out * w,
						low - r * w + s.out * w, low + r * w + s.out * w, top + r * w + s.out * w, top - r * w + s.out * w };
				AuScFaceList legs;
				box(legs, c, false);
				AuScHull post;
				post.AddFaces(legs);
				post.SetGroupName("Screen Post");
				if(post.IsValid())
					design.Parts().AddPart(post);
			}
	}
	report.notes << QString("Media screens (experimental): %1, %2 of them inside. They are dark in the game; the OpenShores Linux hook "
			"shows the player's own pictures and videos on them.").arg(n).arg(inside);
}

// Wayfinding (#29): signs and deck plans by the lifts, ladders and stairs,
// their pictures in a slot of their own.
static void AddPlanWayfinding(AuDesign& design, const TriPlan& plan, const AuScTriList& hullTris, const AuMatrix4x4& turn,
		const AuPoint& shift, PlanBuildReport& report)
{
	if(!plan.directionSigns && !plan.deckPlans && plan.holoDisplays != "few" && plan.holoDisplays != "many"
			&& plan.holoMap == "none" && plan.holos.isEmpty() && plan.displays.isEmpty() && plan.labels.isEmpty())
		return;
	QList<int> spare = FreeTextureSlots(design, plan);
	// The decals, which come after, need a slot for each image.
	QSet<QString> images;
	for(const DecalOptions& d : plan.decals)
		images << d.image;
	for(int i = 0; i < images.size() && spare.size() > 1; ++i)
		spare.removeLast();
	if(spare.isEmpty())
	{
		report.warnings << "Every texture slot is in use, so no direction signs or deck plans were added.";
		return;
	}
	const WayfindingResult way = AddWayfinding(design, plan, turn, shift, spare, qMin(1024, qMax(256, plan.textureMaxSide)),
			OutdoorStandAt(plan, hullTris));
	report.notes << way.notes;
	if(way.pages.isEmpty())
		return;
	AuDesignTex palette[SCTEXI_Count];
	design.TexturePalette(palette);
	// One byte a pixel whatever the colours, so 256 of them: the holographic
	// pictures' soft edges keep.
	QStringList used;
	for(int i = 0; i < way.pages.size(); ++i)
	{
		const QImage stored = CompressTexture(way.pages.at(i), "256-flat");
		palette[spare.at(i)].SetImage(QString(WayfindingImageName()).replace("-1.", QString("-%1.").arg(i + 1)), stored);
		used << QString::number(spare.at(i));
		QString save = qEnvironmentVariable("SHIPGEN_SAVE_WAYFINDING");
		if(!save.isEmpty())
			stored.save(i ? save.replace(".png", QString("-%1.png").arg(i + 1)) : save);
	}
	design.SetTexturePalette(palette);
	report.notes << QString("Wayfinding (texture slot %1): %2 direction sign(s), %3 deck plan(s) from %4 "
			"picture(s), %5 holographic display(s), %6 sign(s) of the plan's own.").arg(spare.first()).arg(way.signs).arg(way.plans)
			.arg(way.pictures).arg(way.holoPlanes).arg(way.labels);
	if(way.pages.size() > 1 || way.scale < 1)
		report.notes << QString("Wayfinding pictures: %1 page(s) of the size the game keeps sharp (texture slots %2)%3.")
				.arg(way.pages.size()).arg(used.join(", ")).arg(way.scale < 1 ? QString(", drawn at %1 % of full size: "
				"free texture slots (fewer textured colours or decals) make them sharper").arg(qRound(way.scale * 100)) : QString());
}

static AuDesign* FinishPlanBuilding(AuScDesign* design, const TriPlan& plan, const QList<DeckRoom>& deckRooms,
		const QVector<AuPoint>& weaponEmitters, const QVector<int>& weaponModules, const QVector<int>& weaponBays,
		PlanBuildReport& report,
		double* zShift = 0, AuPoint* fullShift = 0)
{
	AuPoint mn(1e30, 1e30, 1e30), mx(-1e30, -1e30, -1e30);
	for(AuScParts::const_iterator it = design->Parts().constBegin(); it != design->Parts().constEnd(); ++it)
	{
		const AuScPart* part = it.value();
		if(!part || !part->IsHullMesh())
			continue;
		QSet<quint32> ids;
		part->VertexIds(ids);
		for(quint32 v : ids)
		{
			const AuPoint p = part->VertexLoc(v);
			mn = mn.Min(p);
			mx = mx.Max(p);
		}
	}
	AuPoint shift(0, 0, 0);
	if(mn.x <= mx.x)
		shift = AuPoint(-(mn.x + mx.x) / 2, -(mn.y + mx.y) / 2, -mn.z);
	AuMatrix4x4 move;
	move.LoadIdentity();
	move.Translate(shift);
	design->Parts().Transform(move);
	if(zShift)
		*zShift = shift.z;		// For the facade wrap's storeys.
	if(fullShift)
		*fullShift = shift;
	report.moved = shift;

	QList<PlacedRoom> rooms;
	for(const DeckRoom& dr : deckRooms)
	{
		if(dr.lift || !dr.hasBox)
			continue;
		PlacedRoom pr;
		pr.type = dr.type;
		pr.label = dr.group;
		pr.min = dr.boxMin + shift;
		pr.max = dr.boxMax + shift;
		pr.voidId = dr.voidId;
		pr.meshId = dr.meshId;
		rooms << pr;
	}

	AuBdDesign* building = new AuBdDesign;
	building->SetId(1);
	building->SetArchitectId(AuId(0));
	building->SetArchitectName("shipgen");
	building->SetName(plan.name);
	building->Parts() = design->Parts();
	// The palette goes with the parts: the door pictures, the rooms'
	// textures and interior styles are in it, and their faces point at its
	// slots. Without it those slots looked free, and the signs' picture went
	// into the doors' slot (the user, 6 December 2026).
	{
		AuDesignTex palette[SCTEXI_Count];
		design->TexturePalette(palette);
		building->SetTexturePalette(palette);
	}
	delete design;

	BuildingBrief brief = plan.building;
	brief.name = plan.name;
	brief.rooms.clear();
	brief.footprintX = mx.x - mn.x;
	brief.footprintY = mx.y - mn.y;
	// What is drawn takes the place of what the generator would put in.
	int ground = 0, space = 0, spacecraft = 0, rocket = 0, fieldAreas = 0, citizens = 0, guards = 0;
	for(const PlanParking& p : plan.parking)
	{
		const PlanVehicle* v = p.vehicle.isEmpty() ? 0 : FindPlanVehicle(p.vehicle);
		const QString kind = v ? QString(v->kind) : QString();
		++(p.spacecraft ? spacecraft : (p.rocket || kind == "rocket") ? rocket : (p.space || kind == "space") ? space
				: (p.water || kind == "water") ? fieldAreas : ground);
	}
	fieldAreas = 0;
	for(const PlanArea& a : plan.areas)
		fieldAreas += a.kind == "field" ? 1 : 0;
	for(const PlanProp& pr : plan.props)
	{
		citizens += pr.kind == "citizen" ? 1 : 0;
		guards += pr.kind == "guard" ? 1 : 0;
	}
	if(ground)
		brief.groundParking = 0;
	if(space)
		brief.spaceParking = 0;
	if(spacecraft)
		brief.spacecraftParking = 0;
	if(rocket)
		brief.rocketParking = 0;
	if(citizens)
		brief.citizenPosts = 0;
	if(guards)
		brief.guardPosts = 0;
	// A platform: drawn build zones take the place of the one over the whole
	// deck; the game's own platforms have no rooms.
	{
		const int iid = IndustryIdFor(brief.industry);
		const bool platform = brief.structure.endsWith("platform") || iid == IID_SeaPlatform || iid == IID_GroundPlatform
				|| iid == IID_AerialPlatform;
		for(const PlanArea& a : plan.areas)
			if(a.kind == "buildzone")
				brief.buildZone = false;
		if(platform && !rooms.isEmpty())
			report.warnings << "The game's own platforms have no rooms; try one with rooms in the game before relying on it.";
	}
	int fieldCopies = 1;
	if(fieldAreas)
	{
		fieldCopies = brief.stackFields ? qMax(1, (brief.volumes.field + fieldAreas - 1) / fieldAreas) : 1;
		brief.volumes.field = 0;
	}
	// The generator's own parking keeps clear of the spots drawn outside.
	QList<QRectF> drawnSpots;
	for(const PlanParking& p : plan.parking)
		if(OutdoorSpot(plan, p))
		{
			const QPointF c = plan.Corner(p.cx, p.cy), half = plan.ParkingSize(p) / 2.0;
			drawnSpots << QRectF(c.x() + shift.x - half.x(), c.y() + shift.y - half.y(), 2 * half.x(), 2 * half.y());
		}
	// The stations placed by hand (Crew page): the building is not turned to
	// the game's axes, so a plan heading (from fore, +x, towards port) is 90
	// degrees less from +Y, which a console's facing is measured from.
	brief.weaponModule = plan.fireControlModule;
	for(const PlanStation& st : plan.stations)
	{
		double z0, z1;
		RoomHeights(plan, st.deck, z0, z1);
		const QPointF w = plan.CellPointToWorld(st.x, st.y);
		BuildingStation bs;
		bs.type = st.type;
		bs.x = w.x() + shift.x;
		bs.y = w.y() + shift.y;
		bs.z = z0 + shift.z + plan.RaisedFeet(st);
		bs.facing = (st.yaw - 90.0) * M_PI / 180.0;
		bs.module = st.module;
		bs.bay = st.bay;
		brief.stations << bs;
	}
	report.handStations = plan.stations.size();
	// Weapon emitters drawn on the Rooms page make weapon bays: at least one
	// fire control station for each.
	if(!weaponEmitters.isEmpty())
		brief.volumes.weaponBays = qMax(brief.volumes.weaponBays, weaponEmitters.size());
	if(plan.SiteArea() >= 0)
		brief.siteBounds = plan.SiteRect().translated(shift.x, shift.y);
	const BuildingResult result = GenerateBuilding(*building, brief, "drawn", &rooms, &drawnSpots);
	if(!weaponEmitters.isEmpty())
	{
		QVector<AuPoint> at;
		for(const AuPoint& p : weaponEmitters)
			at << p + shift;
		AssignWeaponEmitters(building->Parts(), at, weaponModules, weaponBays, result.bayParts, result.handModuleParts, report);
	}
	{
		const int iid = IndustryIdFor(brief.industry);
		const bool noSite = brief.structure == "seaplatform" || brief.structure == "aerialplatform"
				|| iid == IID_SeaPlatform || iid == IID_AerialPlatform;
		AuPoint gmn(1e30, 1e30, 0), gmx(-1e30, -1e30, 0);
		const bool platform = noSite || brief.structure == "groundplatform" || iid == IID_GroundPlatform;
		AddPlanGround(*building, plan, brief, shift, fieldCopies, noSite, platform, report, gmn, gmx);
		if(!noSite)
			PlaceSite(*building, plan, shift, gmn, gmx, result.groundUse, report);
		else if(plan.SiteArea() >= 0)
			report.warnings << "The site drawn was left out: sea and aerial platforms must not have a site.";
	}
	for(const QString& w : result.warnings)
		(w.startsWith("hull volume") ? report.notes : report.warnings) << w;
	report.stations = result.postsPlaced;
	report.hullFaces = 0;
	for(AuScParts::const_iterator it = building->Parts().constBegin(); it != building->Parts().constEnd(); ++it)
		if(it.value() && it.value()->IsHullMesh())
		{
			AuScFaceList faces;
			it.value()->Faces(faces);
			report.hullFaces += faces.size();
		}
	ValidateBuilding(*building, report.errors, report.engineWarnings);
	if(building->HullVolume() > 0)
		report.hullVolumeM3 = building->HullVolume();
	report.ok = report.errors.isEmpty();
	return building;
}

AuDesign* BuildPlanDesign(const TriPlan& drawn, const PlanBuildOptions& given, PlanBuildReport& report)
{
	// What the Build page leaves out is taken out of a copy (TriPlan::ForBuild).
	TriPlan plan_ = drawn.ForBuild();
	AddMissingGunners(plan_);
	const TriPlan plan = plan_;
	PlanBuildOptions options = given;
	if(!plan.autoPaths)
		options.walkPaths = false;
	report = PlanBuildReport();
	AuScDesign* design = NewPlanDesign(plan);
	if(plan.IsFighter())
	{
		report.notes << "Fighter mode is experimental: try the blueprint in the game before relying on it. It has no "
						"FTL drive.";
		bool cockpit = false, wayIn = false;
		for(int d = 0; d < plan.Decks() && !cockpit; ++d)
			for(int cy = 0; cy < plan.Depth() && !cockpit; ++cy)
				for(int cx = 0; cx < plan.Width() && !cockpit; ++cx)
					for(int k = 0; k < 4 && !cockpit; ++k)
					{
						const int r = plan.Room(TriRef(d, cx, cy, k));
						cockpit = r >= 0 && r < plan.rooms.size() && plan.rooms.at(r).type == "Bridge";
					}
		for(const PlanDoor& d : plan.doors)
		{
			if(!d.Passable())
				continue;
			const TriRef a(d.deck, d.cx, d.cy, d.side);
			const TriRef b = plan.AcrossCellEdge(d.deck, d.cx, d.cy, d.side);
			wayIn = wayIn || plan.Room(a) < 0 || !plan.Valid(b) || plan.Room(b) < 0;
		}
		int asCanopy = 0;
		for(const PlanSkylight& w : plan.skylights)
			asCanopy += w.shape == "canopy";
		for(const PlanSkylight& w : drawn.skylights)
			asCanopy -= w.shape == "canopy" && !w.skip;
		if(asCanopy > 0)
			report.notes << QString("The cockpit's ceiling windows that follow the hull were built as a canopy, on over the nose "
					"where there is hull, so that the pilot sees out ahead. Ceiling windows drawn flat stay as they are.");
		if(!cockpit)
			report.warnings << "Fighter mode: there is no cockpit. Draw a room of type Bridge (the Cockpit) for the pilot.";
		if(!wayIn)
			report.warnings << "Fighter mode: there is no way in. Put a hull door on the cockpit's side (Rooms step) so "
							   "the pilot can get in.";
	}

	// The hull.
	PlanHull hull = BuildPlanHull(plan);
	report.notes << hull.notes;
	if(const int brushed = ApplyPaintStrokes(plan, hull))
		report.notes << QString("Paint brushed in the 3D view: %1 hull face(s).").arg(brushed);
	if(hull.tris.isEmpty())
	{
		report.errors << "The plan has no hull.";
		return design;
	}
	if(!AddPlanHullPart(*design, plan, hull))
	{
		report.errors << "The engine did not accept the hull.";
		return design;
	}
	report.hullFaces = report.shapedFaces = hull.tris.size();
	// Where the ship stands when it lands on its belly.
	double hullBottom = 1e30;
	for(const AuScTri& t : hull.tris)
		hullBottom = qMin(hullBottom, qMin(t.V0().z, qMin(t.V1().z, t.V2().z)));

	LayoutOptions layout;
	layout.centerHull = false;				// The rooms are drawn where they are.
	layout.foreAlongLongAxis = false;		// Turned on purpose, below.
	layout.placeWalkPaths = false;
	HullAnalysis analysis;
	QString error;
	if(!AnalyseHull(*design, layout, analysis, error))
		report.warnings << QString("The hull could not be measured: %1").arg(error);
	report.hullVolumeM3 = analysis.volumeM3;

	// The rooms, one per deck they are drawn on.
	const QVector<QVector<bool> > roomable = RoomableTriangles(plan, hull);
	// The hull as built so far, to keep the rooms inside it.
	const SolidMesh hullSolid = HullSolidOf(design->Parts());
	for(const QString& problem : plan.LiftProblems())
		report.warnings << problem + " The car is built in the shape of its lowest deck.";
	QList<DeckRoom> deckRooms;
	QList<QPair<quint16, QString> > extraVoids;		// The pieces of a hall's void after its first.
	QHash<qint64, int> deckRoomIndex;		// (room, deck) -> index in deckRooms
	for(int r = 0; r < plan.rooms.size(); ++r)
	{
		const PlanRoom& room = plan.rooms.at(r);
		const bool isLift = IsLiftRoomType(room.type);
		int liftBase = -1;			// The car's deck room, for a lift.
		int firstDeck = -1;
		for(int d = 0; d < plan.Decks(); ++d)
		{
			double z0, z1;
			RoomHeights(plan, d, z0, z1);
			int count = 0, outside = 0;
			double sx = 0, sy = 0;
			for(int cy = 0; cy < plan.Depth(); ++cy)
				for(int cx = 0; cx < plan.Width(); ++cx)
					for(int k = 0; k < 4; ++k)
					{
						const TriRef t(d, cx, cy, k);
						if(plan.Room(t) != r)
							continue;
						++count;
						if(!roomable[d][(cy * plan.Width() + cx) * 4 + k])
							++outside;
						const QPointF c = plan.TriCentre(t);
						sx += c.x();
						sy += c.y();
					}
			if(!count)
				continue;
			if(firstDeck < 0)
				firstDeck = d;
			if(outside)
				report.warnings << QString("%1 triangles of '%2' on deck %3 are not inside the shaped hull. "
										   "Draw the hull wider there, or the room smaller.")
										.arg(outside).arg(room.label).arg(d + 1);

			DeckRoom dr;
			dr.room = r;
			dr.deck = d;
			dr.type = room.type;
			dr.group = (d == firstDeck) ? room.label : QString("%1 deck %2").arg(room.label).arg(d + 1);
			if(isLift && liftBase >= 0)
			{
				// A stop of the lift: no room of its own, the car comes here.
				const DeckRoom& base = deckRooms.at(liftBase);
				double bz0, bz1;
				RoomHeights(plan, base.deck, bz0, bz1);
				dr.lift = true;
				dr.liftDz = z0 - bz0;
				dr.voidId = base.voidId;
				dr.meshId = base.meshId;
				dr.anchor = base.anchor;
				dr.anchor.deck = d;
				// Stops on other cells are reported with the other lift
				// problems (TriPlan::LiftProblems).
				deckRoomIndex.insert(qint64(r) * 1000 + d, deckRooms.size());
				deckRooms << dr;
				continue;
			}
			// A lift's car may be taller than the deck, for vehicles.
			if(isLift && room.carFeet > 0)
				z1 = z0 + room.carFeet;

			// The room's mesh, or (with 'chunk') the part of it in one block of
			// cells, its corners out of the hull moved in.
			int pulled = 0;
			auto roomMesh = [&](const QRect& chunk) {
				IndexedMesh mesh = BuildPrisms(plan,
						[&plan, r, d, chunk](const TriRef& t) {
							return t.deck == d && plan.Room(t) == r && (chunk.isNull() || chunk.contains(t.cx, t.cy)); },
						[&plan, d, z0, z1](int level) { return level == d ? z0 : z1; }, 1, false, true,
						[](const TriRef&) { return 0; });
				CollapseFlat(mesh, 0.0, 0.0, true);
			// Corners out of the hull are moved in, sideways only so that the
			// floor and the ceiling stay level: where a model's hull narrows
			// (a fighter's cockpit under its canopy) the walls lean in with
			// it instead of standing out of it.
			if(hullSolid.HasInside())
			{
				const QPointF mid(sx / qMax(1, count), sy / qMax(1, count));
				for(AuPoint& p : mesh.v)
				{
					bool on = false;
					if(hullSolid.Contains(p, &on) || on)
						continue;
					AuPoint toMid(mid.x() - p.x, mid.y() - p.y, 0);
					const double len = toMid.Length();
					if(len < 1e-6)
						continue;
					toMid /= len;
					const QList<AuPoint> dirs { toMid, AuPoint(1, 0, 0), AuPoint(-1, 0, 0), AuPoint(0, 1, 0), AuPoint(0, -1, 0) };
					if(PullPointInside(hullSolid, p, dirs, qMin(4.0, len * .5), qMin(.3, plan.skinFeet)) && chunk.isNull())
						++pulled;
				}
			}
				AuScFaceList faces;
				for(int fi = 0; fi < mesh.Faces(); ++fi)
					faces.AddFace(AuScFaceTri(AuScPoint(mesh.v[mesh.f[fi*3]], 0.f, 0.f, AuPoint(0, 0, 1)),
							AuScPoint(mesh.v[mesh.f[fi*3 + 1]], 0.f, 0.f, AuPoint(0, 0, 1)),
							AuScPoint(mesh.v[mesh.f[fi*3 + 2]], 0.f, 0.f, AuPoint(0, 0, 1))));
				return faces;
			};
			const AuScFaceList faces = roomMesh(QRect());
			if(pulled)
				report.notes << QString("'%1': %2 corner(s) of the room were moved in to stay inside the hull.")
						.arg(dr.group).arg(pulled);
			// The walls in a light shade of the room's colour in the plan.
			const QColor c = room.colour;
			const QColor tint(c.red() + (255 - c.red()) * 6 / 10, c.green() + (255 - c.green()) * 6 / 10,
					c.blue() + (255 - c.blue()) * 6 / 10);
			if(!AddMeshRoom(*design, dr.group, faces, dr.voidId, dr.meshId, false, tint))
			{
				report.warnings << QString("The engine did not accept room '%1'.").arg(dr.group);
				continue;
			}
			if(isLift)
			{
				dr.lift = true;
				liftBase = deckRooms.size();
			}
			// A long or winding hall's void in pieces, one per block of cells
			// (Rio Grande, high-fidelity designs): whenever someone moves, the
			// game asks every void whether they are in it, and a void whose box
			// holds the point goes through all its faces (AuScFaceList::
			// TestInside). A ring's corridor has a box round the whole ring.
			// The pieces meet on cell edges, where the game counts a point as
			// in both, so people walk on from one to the next; the room's mesh
			// stays whole. Only halls: a room with stations is one void.
			QList<quint16> pieces;
			pieces << dr.voidId;
			const bool hall = room.type.compare("Hall", Qt::CaseInsensitive) == 0
					|| room.type.contains("Corridor", Qt::CaseInsensitive) || room.type.contains("Hallway", Qt::CaseInsensitive);
			if(hall && !isLift && faces.size() > 48)
			{
				AuPoint mn, mx;
				faces.Extents(mn, mx);
				const double boxFeet3 = (mx.x - mn.x) * (mx.y - mn.y) * (mx.z - mn.z);
				const double hallFeet3 = count * plan.cellFeet * plan.cellFeet / 4 * (z1 - z0);
				if(boxFeet3 > hallFeet3 * 3)
				{
					const int block = 8;		// Cells a side.
					QList<AuScFaceList> parts;
					for(int by = 0; by < plan.Depth(); by += block)
						for(int bx = 0; bx < plan.Width(); bx += block)
						{
							const AuScFaceList part = roomMesh(QRect(bx, by, block, block));
							if(!part.isEmpty())
								parts << part;
						}
					// All or nothing: the whole void stays if a piece is not taken.
					QList<quint16> added;
					bool all = parts.size() > 1;
					for(int i = 0; all && i < parts.size(); ++i)
					{
						AuScFaceList voidFaces = parts.at(i);
						OrientAsVoid(voidFaces);
						AuScRoomVoid piece;
						piece.AddFaces(voidFaces);
						SetUpRoomVoid(piece, dr.group, false);
						const quint16 id = piece.IsValid() ? design->Parts().AddPart(piece) : 0;
						all = id != 0;
						if(id)
							added << id;
					}
					if(all)
					{
						{
							AuScParts deleted;
							design->Parts().DeletePart(dr.voidId, deleted);
						}
						dr.voidId = added.first();
						pieces = added;
						report.voidPieces += added.size();
						++report.splitVoids;
					}
					else
						for(quint16 id : added)
						{
							AuScParts deleted;
							design->Parts().DeletePart(id, deleted);
						}
				}
			}
			// A building's rooms all reach the hold, as the generator's do and
			// the game's own buildings (natural gravity, too).
			for(const quint16 piece : pieces)
			{
				if(plan.IsBuilding())
					SetVoidGravity(*design, piece, G_Natural);
				else
					SetRoomUse(*design, piece, room.type);
				if((room.access & 15) != 15)
					SetRoomAccess(*design, piece, room.access);
				if(IsZeroGRoomType(room.type) && !SetVoidGravity(*design, piece, G_Zero))
					report.warnings << QString("'%1' could not be made zero-G.").arg(dr.group);
			}
			for(int i = 1; i < pieces.size(); ++i)
				extraVoids << qMakePair(pieces.at(i), room.type);

			// The anchor: the room triangle nearest its middle.
			const QPointF mid(sx / count, sy / count);
			double best = 1e30;
			for(int cy = 0; cy < plan.Depth(); ++cy)
				for(int cx = 0; cx < plan.Width(); ++cx)
					for(int k = 0; k < 4; ++k)
					{
						const TriRef t(d, cx, cy, k);
						if(plan.Room(t) != r || UnderOrOverStairs(plan, t))
							continue;
						const QPointF c = plan.TriCentre(t) - mid;
						// A hologram table's place only when there is no other floor.
						const double dist = c.x() * c.x() + c.y() * c.y() + (plan.HoloTableAt(t) ? 1e9 : 0);
						if(dist < best)
						{
							best = dist;
							dr.anchor = t;
						}
					}

			int bx0 = 0, by0 = 0, bx1 = 0, by1 = 0;
			if(!isLift && LargestCellBox(plan, d, r, bx0, by0, bx1, by1))
			{
				const QPointF lo = plan.Corner(bx0, by0), hi = plan.Corner(bx1 + 1, by1 + 1);
				dr.boxMin = AuPoint(lo.x(), lo.y(), z0);
				dr.boxMax = AuPoint(hi.x(), hi.y(), z1);
				dr.hasBox = true;
			}
			deckRoomIndex.insert(qint64(r) * 1000 + d, deckRooms.size());
			deckRooms << dr;
		}
	}
	report.rooms = deckRooms.size();
	if(report.splitVoids)
		report.notes << QString("%1 long or winding hall(s) have their void in %2 pieces, one per block of 8 by 8 cells, "
				"so the game tests fewer faces each time someone moves.").arg(report.splitVoids).arg(report.voidPieces);
	{
		QList<QPair<quint16, QString> > voids;
		for(const DeckRoom& dr : deckRooms)
			voids << qMakePair(dr.voidId, dr.type);
		voids << extraVoids;			// The other pieces of halls in pieces.
		if(const int given = GiveCargoAccess(*design, voids))
			report.notes << QString("No room is a hold, so the cargo is loaded and unloaded in the %1 room(s) "
					"that have no other use (halls, corridors). Add a Hold or Store room to choose where.").arg(given);
	}

	// A room, or a stop of a turbolift; deckRoomOf leaves the lifts out, as
	// nothing but doors goes into them.
	auto roomOrLiftOf = [&](const TriRef& t) -> const DeckRoom* {
		const int r = plan.Room(t);
		if(r < 0)
			return 0;
		const int i = deckRoomIndex.value(qint64(r) * 1000 + t.deck, -1);
		return i >= 0 ? &deckRooms.at(i) : 0;
	};
	auto deckRoomOf = [&](const TriRef& t) -> const DeckRoom* {
		const DeckRoom* room = roomOrLiftOf(t);
		return room && !room->lift ? room : 0;
	};
	// While a door of a lift is cut, its car stands at that door's stop, as
	// in the game's own designer.
	struct CarAtStop
	{
		AuScDesign* design;
		quint16 meshId;
		double dz;
		CarAtStop(AuScDesign* d, const DeckRoom* lift) : design(d), meshId(lift && lift->lift ? lift->meshId : 0),
				dz(lift ? lift->liftDz : 0) { Move(dz); }
		~CarAtStop() { Move(-dz); }
		void Move(double by)
		{
			AuScPart* part = meshId ? design->Parts().value(meshId) : 0;
			if(part && by != 0)
			{
				AuMatrix4x4 t;
				t.Translate(AuPoint(0, 0, by));
				part->Transform(t);
			}
		}
	};
	// Door part -> the lift's stop it opens on, and the room it opens into.
	QMap<quint16, QPair<const DeckRoom*, QString> > liftDoors;
	QMap<quint16, QList<AuPoint> > liftEnds;		// Car mesh -> where the paths through its doors end in it.

	// The doors. Doors on neighbouring edges of one wall, between the same
	// two rooms (or a room and the outside), are one wide door: a bay door,
	// as tall as the room, for vehicles.
	PathSet paths;
	QList<AuPoint> onTheGround;		// Where a path meets the ground outside the ship.
	QList<QPair<quint16, int> > texturedDoors;		// Door part, library texture.
	QList<quint16> openDoors;						// Doors that start open (PlanDoor::open, PlanHatch::open).
	// Doors built as doors and made into something else at the end
	// (PlanDoor::kind "open", "shield", "shieldDoor"): door part, kind, room.
	// paneMn/paneMx: the opening in the wall the door was drawn on, as a box
	// thin across the wall, where a shield's pane goes (the door part's own
	// extents take in its empty open state, at the ship's origin).
	struct SpecialDoor { quint16 door; QString kind; QString group; AuPoint paneMn, paneMx; };
	QList<SpecialDoor> specialDoors;
	// Tall hull doors: the opening, reaching a little into the room, and the
	// room meshes of every deck it passes, cut again once the decks are joined.
	struct TallDoorCut { AuPoint mn, mx; QList<quint16> meshes; quint16 door; };
	QList<TallDoorCut> tallDoorCuts;
	const double s = plan.cellFeet;
	struct DoorRun { PlanDoor door; int count = 1; QPointF mid; QList<QPointF> buttons; };
	QList<DoorRun> runs;
	{
		auto midOf = [&plan](const PlanDoor& d) {
			const TriRef a(d.deck, d.cx, d.cy, d.side);
			const TriRef b = plan.AcrossCellEdge(d.deck, d.cx, d.cy, d.side);
			QPointF c[3];
			plan.TriCorners(plan.Valid(a) ? a : b, c);
			return (c[0] + c[1]) / 2.0;
		};
		QList<PlanDoor> left = plan.doors;
		// A hull door an outdoor flight comes to (#18): the flight is its way
		// down, so it gets no ramp or ladder of its own (nor do the rest of its row).
		for(const PlanStair& stair : plan.stairs)
			if(plan.StairOutdoor(stair) && plan.StairFits(stair))
				for(bool top : { true, false })
				{
					const int i = plan.StairDoor(stair, top);
					if(i < 0)
						continue;
					const PlanDoor target = left.at(i);
					for(int j = 0; j < left.size(); ++j)
						if(j == i || (target.row && left.at(j).deck == target.deck && left.at(j).row == target.row))
							left[j].exit = "none";
				}
		while(!left.isEmpty())
		{
			QList<PlanDoor> run;
			run << left.takeFirst();
			const bool xWall = (run[0].side == TRI_E || run[0].side == TRI_W);
			bool grew = true;
			while(grew)
			{
				grew = false;
				for(int i = 0; i < left.size() && !grew; ++i)
					for(const PlanDoor& r : run)
						if(plan.DoorsJoin(left[i], r))
						{
							run << left.takeAt(i);
							grew = true;
							break;
						}
			}
			std::sort(run.begin(), run.end(), [xWall](const PlanDoor& p, const PlanDoor& q) {
				return xWall ? p.cy < q.cy : p.cx < q.cx;
			});
			DoorRun dr;
			dr.door = run[run.size() / 2];
			dr.count = run.size();
			dr.mid = (midOf(run.first()) + midOf(run.last())) / 2.0;
			for(const PlanDoor& d : run)
				for(const QPointF& b : d.buttons)
					if(!dr.buttons.contains(b) && dr.buttons.size() < 2)
						dr.buttons << b;
			runs << dr;
		}
	}
	// A door's buttons (PlanDoor::buttons): each on the wall of one of the
	// door's rooms; the door's switches go there. An interior door with a
	// button is no longer automatic, or it would open for anyone walking past
	// the button (the game opens automatic doors for whoever comes near a
	// switch, AuDoorStateHash::OpenAutomaticDoors).
	// For a hull door, where its outside buttons go: on the hull surface,
	// looked for outwards from the room's wall.
	struct HullSide { AuPoint outward; double roomWall = 0; bool xWall = false; const AuScFaceList* hull = 0; };
	auto addButtons = [&](const DoorRun& run, quint16 doorId, const DeckRoom* ra, const DeckRoom* rb, double z0,
			const AuPoint& doorMiddle, const HullSide* outside = 0) {
		AuScDoor* door = dynamic_cast<AuScDoor*>(design->Parts().value(doorId));
		if(!door || run.buttons.isEmpty())
			return;
		QList<AuPoint> switches, outsideSwitches;
		for(const QPointF& b : run.buttons)
		{
			const QPointF at = plan.EighthPoint(b);
			bool placed = false;
			TriRef t;
			const DeckRoom* room = plan.TriAt(run.door.deck, at, t) ? deckRoomOf(t) : 0;
			// Beyond the room's wall at a hull door (whose middle is out at the hull).
			const bool beyondWall = outside && ((outside->xWall ? at.x() : at.y()) - outside->roomWall) *
					(outside->xWall ? outside->outward.x : outside->outward.y) > 0;
			if(room && (room == ra || room == rb))
			{
				// On the wall nearest the point, where the point is along it.
				QPointF spot, in;
				AuPoint sw;
				if(plan.ButtonWallSpot(t, at, .5, spot, in) && AddDoorButton(*design, AuPoint(spot.x(), spot.y(), z0 + 4.0),
						AuPoint(in.x(), in.y(), 0), room->group, sw))
				{
					switches << sw;
					++report.doorButtons;
					placed = true;
				}
			}
			else if(beyondWall && outside->hull)
			{
				// Outside a hull door: on the hull, beside the door. The plate
				// is upright, so it goes where the hull is furthest out over
				// its height.
				// Just beside the door the ray can pass through the hole cut
				// for it and its frame and find no hull: then a little
				// further along the wall, away from the door.
				const AuPoint& out = outside->outward;
				const AuPoint alongWall = outside->xWall ? AuPoint(0, 1, 0) : AuPoint(1, 0, 0);
				const AuPoint base(outside->xWall ? outside->roomWall : at.x(), outside->xWall ? at.y() : outside->roomWall, z0 + 4.0);
				const double away = (base - doorMiddle).Dot(alongWall) < 0 ? -1.0 : 1.0;
				double furthest = -1;
				AuPoint from = base;
				for(double shift = 0; shift <= 3.0 + 1e-9 && furthest <= 0; shift += .25)
				{
					from = base + alongWall * (away * shift);
					for(double dz : { -.45, 0.0, .45 })
					{
						// From a little inside: where the room's wall lies on the
						// hull, a ray from the wall meets it at once.
						const AuPoint eye = from - out * .5 + AuPoint(0, 0, dz);
						AuPoint hit = eye + out * 80.0;
						if(outside->hull->Sight(eye, hit))
							furthest = qMax(furthest, (hit - eye).Length());
					}
				}
				AuPoint sw;
				const AuPoint onHull = from + out * (furthest - .5 + .02);
				if(furthest > 0 && AddDoorButton(*design, onHull, out, "Hull Door", sw, true))
				{
					outsideSwitches << sw;
					++report.doorButtons;
					placed = true;
				}
			}
			if(!placed)
				report.warnings << QString("A button of a door on deck %1 is not on a wall of the door's rooms%2.")
						.arg(run.door.deck + 1).arg(outside ? " or on the hull beside it" : "");
		}
		if(switches.isEmpty() && outsideSwitches.isEmpty())
			return;
		AuPoint op1, op2;
		door->DoorOpLocs(op1, op2);
		if(door->IsHullDoor())
		{
			// Inside and outside, each from a button there or where it was.
			door->SetDoorOpLocs(switches.isEmpty() ? op1 : switches.at(0), outsideSwitches.isEmpty() ? op2 : outsideSwitches.at(0));
			return;
		}
		if(!door->IsTurboLiftDoor())
		{
			door->SetDoorProperties(Qt::Unchecked, Qt::PartiallyChecked, Qt::PartiallyChecked, Qt::PartiallyChecked, Qt::PartiallyChecked);
			op2 = doorMiddle;		// The other side works the door itself.
		}
		door->SetDoorOpLocs(switches.at(0), switches.size() > 1 ? switches.at(1) : op2);
	};
	for(const DoorRun& run : runs)
	{
		const PlanDoor& door = run.door;
		const TriRef a(door.deck, door.cx, door.cy, door.side);
		const TriRef b = plan.AcrossCellEdge(door.deck, door.cx, door.cy, door.side);
		const DeckRoom* ra = roomOrLiftOf(a);
		const DeckRoom* rb = roomOrLiftOf(b);
		if(!ra && !rb)
			continue;
		if(ra && rb && ra == rb)
			continue;
		if(ra && rb && ra->lift && rb->lift)
		{
			report.warnings << QString("A door between the turbolifts '%1' and '%2' was left out.").arg(ra->group, rb->group);
			continue;
		}
		// A window or a balcony between two rooms (tracks 8 and 9): both
		// walls cut through, with a pane (a window jig) or open (a door jig,
		// and the door taken away) above a parapet a third of the room's
		// height. The rooms' voids stay apart: nobody walks through.
		if(door.kind == "window" || door.kind == "balcony")
		{
			if(!ra || !rb || ra->lift || rb->lift)
			{
				report.warnings << QString("A %1 on deck %2 is not between two rooms; it was left out.")
						.arg(door.kind).arg(door.deck + 1);
				continue;
			}
			double z0, z1;
			RoomHeights(plan, door.deck, z0, z1);
			const bool window = door.kind == "window";
			const double top = window ? qMin(z1 - .5, z0 + plan.windowTopFeet) : z1 - .3;
			const double sill = window ? qMin(z0 + qMax(0.0, plan.windowSillFeet), top - 1.0) : z0 + (z1 - z0) / 3.0;
			const double width = run.count * s - .6;
			const QPointF mid = run.mid;
			const bool xWall = (door.side == TRI_E || door.side == TRI_W);
			const AuPoint mn = xWall ? AuPoint(mid.x() - .5, mid.y() - width / 2, sill) : AuPoint(mid.x() - width / 2, mid.y() - .5, sill);
			const AuPoint mx = xWall ? AuPoint(mid.x() + .5, mid.y() + width / 2, top) : AuPoint(mid.x() + width / 2, mid.y() + .5, top);
			AuScFaceList jig = BoxFaces(mn, mx);
			OrientAsHull(jig);
			QList<quint16> added;
			if(!JigCut(*design, window ? AuScPart::Part_WindowJig : AuScPart::Part_DoorJig, jig, ra->meshId, rb->meshId, &added))
			{
				report.warnings << QString("The engine did not cut the %1 between '%2' and '%3'.").arg(door.kind, ra->group, rb->group);
				continue;
			}
			for(quint16 id : added)
			{
				AuScPart* part = design->Parts().value(id);
				if(!part)
					continue;
				if(!window && part->IsDoor())
				{
					AuScParts deleted;
					design->Parts().DeletePart(id, deleted);
				}
				else if(window && part->IsWindow())
					part->SetGroupName(ra->group);
			}
			++(window ? report.innerWindows : report.balconies);
			continue;
		}
		const DeckRoom* lift = ra && ra->lift ? ra : (rb && rb->lift ? rb : 0);
		const CarAtStop carAtStop(design, lift);
		// An opening with no door, a shield or a shield door (PlanDoor::kind):
		// built as a door, and made into that at the end.
		QString special = door.kind;
		if(!special.isEmpty() && lift)
		{
			report.warnings << QString("A lift door on deck %1 cannot be %2; it is an ordinary door.")
					.arg(door.deck + 1).arg(special == "open" ? "an opening" : special == "shield" ? "a shield" : "a shield door");
			special.clear();
		}
		// No buttons, and nothing to open, where there is no door.
		const bool noDoor = special == "open" || special == "shield";

		double z0, z1;
		RoomHeights(plan, door.deck, z0, z1);
		const bool bay = run.count > 1;
		double doorTop = bay ? z1 - 0.5 : z0 + qMin(8.0, z1 - z0 - 0.5);
		if(lift && plan.rooms.at(lift->room).carFeet > 0)
			doorTop = qMin(doorTop, z0 + plan.rooms.at(lift->room).carFeet - 0.5);
		// A door that reaches up through the decks above (PlanDoor::decksUp),
		// where "Open to Deck Below" rooms make one tall space on its sides:
		// up to the ceiling of its top deck, through the walls of every deck.
		const int decksUp = lift ? 0 : qMin(door.decksUp, plan.DoorDecksUpMost(door));
		if(door.decksUp > decksUp)
			report.warnings << QString("A door on deck %1 reaches up %2 deck%3, not %4: only as far as both its sides are "
									   "open to the deck below%5.").arg(door.deck + 1).arg(decksUp).arg(decksUp == 1 ? "" : "s")
					.arg(door.decksUp).arg(ra && rb ? "" : " (and outside for a hull door)");
		if(decksUp > 0)
		{
			double uz0, uz1;
			RoomHeights(plan, door.deck + decksUp, uz0, uz1);
			doorTop = uz1 - 0.5;
		}
		// The rooms on the door's sides on each deck above it.
		auto upperRooms = [&](int i, const DeckRoom*& ua, const DeckRoom*& ub) {
			ua = ra ? roomOrLiftOf(TriRef(door.deck + i, a.cx, a.cy, a.k)) : 0;
			ub = rb && plan.Valid(b) ? roomOrLiftOf(TriRef(door.deck + i, b.cx, b.cy, b.k)) : 0;
		};
		const double width = bay ? run.count * s - 1.0 : qMin(10.0, s - 0.5);
		const QPointF mid = run.mid;
		const bool xWall = (door.side == TRI_E || door.side == TRI_W);		// The wall is at a constant x.

		if(ra && rb)
		{
			AuPoint mn, mx;
			if(xWall)
			{
				mn = AuPoint(mid.x() - .5, mid.y() - width/2, z0);
				mx = AuPoint(mid.x() + .5, mid.y() + width/2, doorTop);
			}
			else
			{
				mn = AuPoint(mid.x() - width/2, mid.y() - .5, z0);
				mx = AuPoint(mid.x() + width/2, mid.y() + .5, doorTop);
			}
			quint16 doorId = 0;
			// A tall door: the walls of every deck cut open, and one door slab
			// over the whole height (pieces cut from the lowest walls alone
			// would leave the opening above them always open).
			bool cutTall = decksUp > 0;
			for(int i = 0; i <= decksUp && cutTall; ++i)
			{
				const DeckRoom* ua = ra;
				const DeckRoom* ub = rb;
				if(i > 0)
					upperRooms(i, ua, ub);
				AuPoint cmn = mn, cmx = mx;
				cmn.z += .01;
				cutTall = ua && ub && CutOpening(*design, BoxFaces(cmn, cmx), ua->meshId, ub->meshId);
			}
			if(decksUp > 0 && !cutTall)
				report.warnings << QString("The walls beside the tall door between '%1' and '%2' could not all be cut.")
						.arg(ra->group, rb->group);
			if(!AddInteriorDoor(*design, mn, mx, xWall ? 0 : 1, (ra->lift ? rb : ra)->group, doorId,
					decksUp > 0 ? 0 : ra->meshId, decksUp > 0 ? 0 : rb->meshId))
			{
				report.warnings << QString("The engine did not accept the door between '%1' and '%2'.").arg(ra->group, rb->group);
				continue;
			}
			++report.doors;
			// Worked from 4 ft up on each side: left unset the game takes the
			// middle of the closed door, out of reach on a tall one.
			if(decksUp > 0)
				if(AuScDoor* tall = dynamic_cast<AuScDoor*>(design->Parts().value(doorId)))
				{
					const AuPoint along = xWall ? AuPoint(1, 0, 0) : AuPoint(0, 1, 0);
					const AuPoint foot(mid.x(), mid.y(), z0 + 4.0);
					tall->SetDoorOpLocs(foot - along, foot + along);
				}
			if(!noDoor)
				addButtons(run, doorId, ra, rb, z0, (mn + mx) * .5);
			if(lift)
				liftDoors.insert(doorId, qMakePair(lift, plan.rooms.at((lift == ra ? rb : ra)->room).label));
			else if(door.open && !noDoor)
				openDoors << doorId;
			if(!special.isEmpty())
				specialDoors << SpecialDoor{ doorId, special, ra->group, mn, mx };
			else if((door.tex >= 0 ? door.tex : plan.doorTex) >= 0)
				texturedDoors << qMakePair(doorId, door.tex >= 0 ? door.tex : plan.doorTex);
			// Between two rooms with no gravity, the doorway has none either.
			if(IsZeroGRoomType(ra->type) && IsZeroGRoomType(rb->type))
				for(AuScParts::iterator it = design->Parts().begin(); it != design->Parts().end(); ++it)
					if(it.value() && it.value()->IsRoomVoid() && it.value()->AssociatedPartId() == doorId)
						it.value()->SetGravity(G_Zero, AuPoint(0, 0, 1));
			// Nobody walks into a room with no floor: that door is for what flies.
			if(options.walkPaths && !IsOpenToDeckBelowType(ra->type) && !IsOpenToDeckBelowType(rb->type))
			{
				const double pz = z0;
				QPointF ca = plan.TriCentre(a), cb = plan.TriCentre(b);
				// Through a lift's door only as far as in 5 ft cells, short of the
				// car: a path that ends in it makes the game link its stops, and
				// the crew's routes then go by the lift, not by the ladders.
				if(lift)
				{
					QPointF& in = lift == ra ? ca : cb;
					const QPointF past = in - mid;
					const double most = 5.0 / 6, away = xWall ? fabs(past.x()) : fabs(past.y());
					if(away > most + .01)
						in = mid + past * (most / away);
				}
				// Not inside a lift: its car carries nothing fixed.
				if(!ra->lift)
					AddWalk(*design, WalkPoints(plan, RoomWalk(plan, ra->room, ra->anchor, a), pz), paths);
				if(!rb->lift)
					AddWalk(*design, WalkPoints(plan, RoomWalk(plan, rb->room, rb->anchor, b), pz), paths);
				AddWalkOnce(*design, AuPoint(ca.x(), ca.y(), pz), AuPoint(cb.x(), cb.y(), pz), doorId, paths);
				if(lift)
				{
					const QPointF in = lift == ra ? ca : cb;
					liftEnds[lift->meshId] << AuPoint(in.x(), in.y(), pz);
				}
			}
			continue;
		}

		// A hull door: the room is on one side, and on the other is either
		// open space or hull with no room in it. Walk outwards until the
		// hull ends; the surface is the skin beyond that.
		const DeckRoom* room = ra ? ra : rb;
		const TriRef inner = ra ? a : b;
		const TriRef outer = ra ? b : a;
		const int outSide = outer.k == TRI_S ? TRI_N : (outer.k == TRI_N ? TRI_S : (outer.k == TRI_E ? TRI_W : TRI_E));
		AuPoint outward(0, 0, 0);
		if(outSide == TRI_E) outward = AuPoint(1, 0, 0);
		if(outSide == TRI_W) outward = AuPoint(-1, 0, 0);
		if(outSide == TRI_N) outward = AuPoint(0, 1, 0);
		if(outSide == TRI_S) outward = AuPoint(0, -1, 0);
		const double sgn = (outSide == TRI_E || outSide == TRI_N) ? 1.0 : -1.0;
		const double roomWall = xWall ? mid.x() : mid.y();

		// From the wall, through hull triangles, to the first one that is not hull.
		double boundary = roomWall;
		{
			TriRef t = outer;
			int guard = 0;
			while(plan.Hull(t) && guard++ < 400)
			{
				// Through this cell, out the far side.
				TriRef farSide(t.deck, t.cx, t.cy, outSide);
				if(!plan.Hull(farSide))
				{
					// The far triangle of the cell is outside: the hull ends at the cell's middle.
					boundary += sgn * s / 2;
					break;
				}
				boundary += sgn * s;
				t = plan.AcrossCellEdge(t.deck, t.cx, t.cy, outSide);
			}
		}
		// Where the hull surface really is: looked for from the room wall
		// outwards at the door's foot, middle and top, the furthest of them
		// (a smoothed or model hull is not where the drawn cells and the
		// skin would put it; the guess is only kept if nothing is hit).
		AuScFaceList hullFaces;
		for(AuScParts::const_iterator it = design->Parts().constBegin(); it != design->Parts().constEnd(); ++it)
			if(it.value() && it.value()->IsHullMesh() && it.value()->GroupName() != "Frame")
			{
				AuScFaceList partFaces;
				it.value()->Faces(partFaces);
				hullFaces.AddFaces(partFaces);
			}
		double surface = boundary + sgn * plan.skinFeet;
		{
			double furthest = -1;
			for(double h : { z0 + 1.0, (z0 + doorTop) / 2, doorTop - .5 })
				for(double across : { -width / 2 + .3, 0.0, width / 2 - .3 })
				{
					const AuPoint eye(xWall ? roomWall + sgn * .3 : mid.x() + across, xWall ? mid.y() + across : roomWall + sgn * .3, h);
					AuPoint hit = eye + outward * 80.0;
					if(hullFaces.Sight(eye, hit))
						furthest = qMax(furthest, xWall ? fabs(hit.x - roomWall) : fabs(hit.y - roomWall));
				}
			if(furthest > 0)
				surface = roomWall + sgn * furthest;
		}
		// The door itself sits half a skin inside the surface, as before.
		const double slab = surface - sgn * plan.skinFeet * 0.5;
		AuPoint mn, mx;
		if(xWall)
		{
			mn = AuPoint(slab - .5, mid.y() - width/2, z0);
			mx = AuPoint(slab + .5, mid.y() + width/2, doorTop);
		}
		else
		{
			mn = AuPoint(mid.x() - width/2, slab - .5, z0);
			mx = AuPoint(mid.x() + width/2, slab + .5, doorTop);
		}
		// The way down: a ramp where one fits (and is wanted), else a ladder,
		// or none at all for a docking door. Only where the hull is in the way
		// of the ladder does the clearing in front of the door reach down:
		// looked for straight below the ladder, from under the hull upwards.
		const QString doorExit = door.exit.isEmpty() ? plan.hullDoorExit : door.exit;
		// A room with no floor (open to the deck below): the door is cut, as
		// part of a tall opening drawn a deck at a time, but nobody walks
		// through it there, so no way down and no walk paths in the air.
		const bool floorless = IsOpenToDeckBelowType(room->type);
		const bool wayDown = doorExit != "none" && !floorless;
		const double rampRise = z0 - (hullBottom - SHIPGEN_RAMP_BELOW_HULL);
		const double rampLimit = doorExit == "ramp" ? SHIPGEN_RAMP_LONGEST_RISE : SHIPGEN_RAMP_MAX_RISE;
		const double rampRun = door.rampRun > 0 ? door.rampRun : SHIPGEN_RAMP_RUN_PER_RISE;
		const bool rampExpected = (doorExit == "auto" || doorExit == "ramp") && options.ramps && !floorless
				&& rampRise >= .5 && rampRise <= rampLimit;
		if(doorExit == "ramp" && options.ramps && rampRise > rampLimit)
			report.warnings << QString("The hull door of '%1' is %2 ft up, too high for a ramp (%3 ft at most); it gets a ladder.")
					.arg(room->group).arg(qRound(rampRise)).arg(qRound(rampLimit));
		double clearBelow = 1e30;
		if(wayDown && !rampExpected)
		{
			const double lineX = xWall ? surface + sgn * SHIPGEN_LADDER_OUTSIDE : mid.x();
			const double lineY = xWall ? mid.y() : surface + sgn * SHIPGEN_LADDER_OUTSIDE;
			const AuPoint low(lineX, lineY, hullBottom - SHIPGEN_LADDER_BELOW_HULL - 1.0);
			AuPoint hit(lineX, lineY, z0);
			if(hullFaces.Sight(low, hit))
				clearBelow = qMin(hit.z - 1.0, z0);
		}
		quint16 doorId = 0;
		if(!AddHullDoor(*design, mn, mx, outward, roomWall, surface, room->group, doorId, room->meshId, clearBelow))
		{
			report.warnings << QString("The engine did not accept the hull door of '%1'.").arg(room->group);
			continue;
		}
		++report.doors;
		// The way from the room's wall out to the hull: lined, like a
		// window's shaft. The hull is drawn from outside only, so without
		// it the doorway's sides were seen through.
		{
			const double along0 = xWall ? mn.y : mn.x, along1 = xWall ? mx.y : mx.x;
			const AuPoint inward = outward * -1.0;
			auto at = [&](double out, double along, double z) {
				return xWall ? AuPoint(roomWall + sgn * out, along, z) : AuPoint(along, roomWall + sgn * out, z);
			};
			// How far out the hull is along a corner line of the doorway.
			auto reach = [&](double along, double z) {
				const AuPoint eye = at(.05, along, z);
				AuPoint hit = eye + outward * 80.0;
				return hullFaces.Sight(eye, hit) ? qMax(.05, (hit - eye).Dot(outward) + .03) : fabs(surface - roomWall);
			};
			const double e = .05;
			const double a0 = along0 + e, a1 = along1 - e, zb = mn.z + e, zt = mx.z - e;
			const double r00 = reach(a0, zb), r10 = reach(a1, zb), r11 = reach(a1, zt), r01 = reach(a0, zt);
			if(qMax(qMax(r00, r10), qMax(r11, r01)) > .4)
			{
				const AuPoint centre = (at(0, along0, mn.z) + at(0, along1, mx.z)) * .5 + outward * .3;
				AuScFaceList lining;
				auto quad = [&](AuPoint p0, AuPoint p1, AuPoint p2, AuPoint p3) {
					// Seen from inside the doorway: the game draws a face from
					// the side its corners go round clockwise.
					const AuPoint mid = (p0 + p1 + p2 + p3) / 4.0;
					if((p2 - p0).Cross(p1 - p0).Dot(centre - mid) < 0)
						std::swap(p1, p3);
					AuPoint n = (p2 - p0).Cross(p1 - p0);
					n.Unit();
					lining.AddFace(AuScFaceQuad(AuScPoint(p0, 0, 0, n), AuScPoint(p1, 0, 1, n), AuScPoint(p2, 1, 1, n),
							AuScPoint(p3, 1, 0, n)));
				};
				quad(at(0, along0, mn.z), at(r00, along0, mn.z), at(r01, along0, mx.z), at(0, along0, mx.z));
				quad(at(0, along1, mn.z), at(r10, along1, mn.z), at(r11, along1, mx.z), at(0, along1, mx.z));
				quad(at(0, along0, mx.z), at(r01, along0, mx.z), at(r11, along1, mx.z), at(0, along1, mx.z));
				quad(at(0, along0, mn.z), at(r00, along0, mn.z), at(r10, along1, mn.z), at(0, along1, mn.z));
				Q_UNUSED(inward);
				AuScMesh mesh;
				mesh.AddFaces(lining);
				mesh.SetGroupName(room->group);
				if(mesh.IsValid())
					design->Parts().AddPart(mesh);
			}
		}
		// A tall hull door: the room's outer wall on each deck above is cut
		// open too (the hull and the lowest wall make the door itself).
		for(int i = 1; i <= decksUp; ++i)
		{
			const DeckRoom* ua = 0;
			const DeckRoom* ub = 0;
			upperRooms(i, ua, ub);
			const DeckRoom* upper = ra ? ua : ub;
			AuPoint cmn = mn, cmx = mx;
			cmn.z += .01;
			if(xWall)
			{
				cmn.x = qMin(roomWall - sgn * .05, surface + sgn * 3.0);
				cmx.x = qMax(roomWall - sgn * .05, surface + sgn * 3.0);
			}
			else
			{
				cmn.y = qMin(roomWall - sgn * .05, surface + sgn * 3.0);
				cmx.y = qMax(roomWall - sgn * .05, surface + sgn * 3.0);
			}
			if(!upper || !CutIntoDoor(*design, cmn, cmx, upper->meshId, doorId))
				report.warnings << QString("The wall of '%1' on deck %2, over its tall hull door, could not be cut.")
						.arg(room->group).arg(door.deck + i + 1);
		}
		if(decksUp > 0)
		{
			// The decks of an open room are joined later (the floors and
			// ceilings between them cut away, the gap lined with walls); that
			// lining crosses this door, so the opening is cut through it then.
			AuPoint cmn = mn, cmx = mx;
			cmn.z += .01;
			if(xWall)
			{
				cmn.x = qMin(roomWall - sgn * .3, surface + sgn * 3.0);
				cmx.x = qMax(roomWall - sgn * .3, surface + sgn * 3.0);
			}
			else
			{
				cmn.y = qMin(roomWall - sgn * .3, surface + sgn * 3.0);
				cmx.y = qMax(roomWall - sgn * .3, surface + sgn * 3.0);
			}
			QList<quint16> meshes;
			meshes << room->meshId;
			for(int i = 1; i <= decksUp; ++i)
			{
				const DeckRoom* ua = 0;
				const DeckRoom* ub = 0;
				upperRooms(i, ua, ub);
				if(const DeckRoom* upper = ra ? ua : ub)
					meshes << upper->meshId;
			}
			tallDoorCuts << TallDoorCut{ cmn, cmx, meshes, doorId };
		}
		if(door.open && !noDoor)
			openDoors << doorId;
		HullSide hullSide;
		hullSide.outward = outward;
		hullSide.roomWall = roomWall;
		hullSide.xWall = xWall;
		hullSide.hull = &hullFaces;
		if(!noDoor)
			addButtons(run, doorId, room, 0, z0, (mn + mx) * .5, &hullSide);
		if(lift)
			liftDoors.insert(doorId, qMakePair(lift, QString("Outside")));
		if(!special.isEmpty())
		{
			// The pane on the room's wall, over the doorway's width and height.
			AuPoint pmn = mn, pmx = mx;
			if(xWall)
				pmn.x = pmx.x = roomWall - sgn * .1;
			else
				pmn.y = pmx.y = roomWall - sgn * .1;
			specialDoors << SpecialDoor{ doorId, special, room->group, pmn, pmx };
		}
		else if((door.tex >= 0 ? door.tex : plan.doorTex) >= 0)
			texturedDoors << qMakePair(doorId, door.tex >= 0 ? door.tex : plan.doorTex);
		// A ramp down to the ground where the door is low enough, as at the
		// user's aircraft factory; otherwise a ladder (below).
		AuPoint rampTop, rampFoot;
		const bool ramp = rampExpected && AddDoorRamp(*design, mn, mx, outward, surface,
				hullBottom - SHIPGEN_RAMP_BELOW_HULL, rampTop, rampFoot, rampRun, rampLimit);
		if(ramp)
			++report.ramps;
		if(options.walkPaths && !floorless)
		{
			const double pz = z0;
			const QPointF ci = plan.TriCentre(inner);
			if(!room->lift)
				AddWalk(*design, WalkPoints(plan, RoomWalk(plan, room->room, room->anchor, inner), pz), paths);
			const AuPoint from(ci.x(), ci.y(), pz);
			if(room->lift)
				liftEnds[room->meshId] << from;
			AuPoint to = from;
			// Just outside the hull, inside the doorway's voids (which reach
			// a foot beyond it), so the top of the ladder is on the doorway's
			// floor and nobody has to jump.
			if(xWall)
				to.x = surface + sgn * SHIPGEN_LADDER_OUTSIDE;
			else
				to.y = surface + sgn * SHIPGEN_LADDER_OUTSIDE;
			const double foot = hullBottom - SHIPGEN_LADDER_BELOW_HULL;
			const bool ladderDown = wayDown && !ramp && pz - foot > .5;
			if(ramp)
			{
				// Out over the landing and down the ramp.
				rampTop.z = pz;
				AddWalkOnce(*design, from, rampTop, doorId, paths);
				AddWalkOnce(*design, rampTop, rampFoot, 0, paths);
				onTheGround << rampFoot;
			}
			else
				AddWalkOnce(*design, from, to, doorId, paths);
			// As in the working designs: straight down from outside the door to a
			// little below the bottom of the hull.
			if(ladderDown)
			{
				const AuPoint ladderFoot(to.x, to.y, foot);
				AddLadderPath(*design, ladderFoot, to, outward * -1.0);
				if(!AddOutsideLadderClearance(*design, ladderFoot, outward, surface, pz))
					report.warnings << QString("The ladder from the hull door of '%1' could not be cleared.").arg(room->group);
				// So that it can be seen: rails and rungs just off the hull,
				// up to the doorway's floor, so none cross the doorway. A hull
				// part (the game takes no mesh outside the hull) that stops at
				// the bottom of the hull, so the ship is not set down on it.
				if(pz - .2 - hullBottom > 1.0)
					AddLadderMesh(*design, AuPoint(to.x, to.y, hullBottom), AuPoint(to.x, to.y, pz - .2), outward * -1.0,
							"Frame", SHIPGEN_LADDER_OUTSIDE - SHIPGEN_THRESHOLD_OUTSIDE - .2, 0.0, true);
				onTheGround << ladderFoot;
			}
			const double depth = fabs(surface - roomWall) - plan.skinFeet;
			if(depth > s * 1.5)
				report.warnings << QString("The hull door of '%1' is %2 ft from the hull surface; the way out is a "
						"long tunnel. Put the door on a room cell at the edge of the hull.")
						.arg(room->group).arg(qRound(depth));
		}
	}

	// The windows: cut through the room wall and the hull with a window jig,
	// the way the game's designer makes them, from sill height up. With
	// joinWindows, windows side by side on one straight wall of a room are
	// one long window.
	struct WindowRun { PlanDoor window; QPointF p, q; int count = 1; const DeckRoom* room = 0; };
	QList<WindowRun> windowRuns;
	{
		struct Edge { PlanDoor window; QPointF p, q, inward; const DeckRoom* room; };
		QList<Edge> edges;
		for(const PlanDoor& window : plan.windows)
		{
			const TriRef a(window.deck, window.cx, window.cy, window.side);
			const TriRef b = window.edge ? plan.Across(a, window.edge) : plan.AcrossCellEdge(window.deck, window.cx, window.cy, window.side);
			Edge e;
			e.window = window;
			e.room = deckRoomOf(a) ? deckRoomOf(a) : deckRoomOf(b);
			if(window.edge)
				plan.EdgeEnds(a, window.edge, e.p, e.q);
			else
			{
				QPointF c[3];
				plan.TriCorners(plan.Valid(a) ? a : b, c);
				e.p = c[0];
				e.q = c[1];
			}
			e.inward = plan.TriCentre(deckRoomOf(a) ? a : b) - (e.p + e.q) / 2.0;
			if(e.room)
				edges << e;
		}
		auto close = [](const QPointF& u, const QPointF& v) { return fabs(u.x() - v.x()) < 1e-6 && fabs(u.y() - v.y()) < 1e-6; };
		auto cross = [](const QPointF& u, const QPointF& v) { return u.x() * v.y() - u.y() * v.x(); };
		while(!edges.isEmpty())
		{
			QList<Edge> run;
			run << edges.takeFirst();
			const QPointF dir = run[0].q - run[0].p;
			// With joinWindows every window joins; otherwise those dragged
			// out together (one row).
			const int row = run[0].window.row;
			bool grew = plan.joinWindows || row;
			while(grew)
			{
				grew = false;
				for(int i = 0; i < edges.size(); ++i)
				{
					const Edge& e = edges[i];
					if(e.window.deck != run[0].window.deck || e.room != run[0].room || !e.room
							|| (!plan.joinWindows && e.window.row != row)
							|| plan.WindowIsHull(e.window) != plan.WindowIsHull(run[0].window)
							|| (e.window.style == "screen") != (run[0].window.style == "screen")
							|| fabs(cross(dir, e.q - e.p)) > 1e-6
							|| (QPointF::dotProduct(e.inward, run[0].inward) <= 0))
						continue;
					bool next = false;
					for(const Edge& r : run)
						if(close(e.p, r.p) || close(e.p, r.q) || close(e.q, r.p) || close(e.q, r.q))
							next = true;
					// Collinear, not just parallel.
					if(!next || fabs(cross(dir, e.p - run[0].p)) > 1e-6)
						continue;
					run << edges.takeAt(i);
					grew = true;
					break;
				}
			}
			// The ends of the run: the furthest apart along it.
			const double len = sqrt(QPointF::dotProduct(dir, dir));
			const QPointF unit = dir / len;
			double lo = 1e30, hi = -1e30;
			for(const Edge& r : run)
				for(const QPointF& pt : { r.p, r.q })
				{
					const double t = QPointF::dotProduct(pt - run[0].p, unit);
					lo = qMin(lo, t);
					hi = qMax(hi, t);
				}
			WindowRun wr;
			wr.window = run[0].window;
			wr.p = run[0].p + unit * lo;
			wr.q = run[0].p + unit * hi;
			wr.count = run.size();
			wr.room = run[0].room;
			windowRuns << wr;
		}
	}
	// How high the windows are: the plan's sill and top above the floor,
	// kept inside the room.
	auto windowHeights = [&plan](int deck, double& sill, double& top) {
		double z0, z1;
		RoomHeights(plan, deck, z0, z1);
		top = qMin(z1 - .5, z0 + plan.windowTopFeet);
		sill = qMin(z0 + qMax(0.0, plan.windowSillFeet), top - 1.0);
	};
	// Screens (PlanDoor::style "screen", the user, 2026-12-13): the room's
	// wall alone is cut and the hull left whole, with a faint glowing pane a
	// little inside the room, facing into it. The game draws the hull from
	// outside only, so from the room the view is out, and from outside the
	// hull is whole. They are taken out of the runs here; the rest are windows.
	for(int runIndex = windowRuns.size() - 1; runIndex >= 0; --runIndex)
	{
		const WindowRun run = windowRuns[runIndex];
		if(run.window.style != "screen")
			continue;
		windowRuns.removeAt(runIndex);
		if(!run.room)
			continue;
		const PlanDoor& window = run.window;
		const TriRef a(window.deck, window.cx, window.cy, window.side);
		const TriRef b = window.edge ? plan.Across(a, window.edge) : plan.AcrossCellEdge(window.deck, window.cx, window.cy, window.side);
		const TriRef inside = deckRoomOf(a) == run.room ? a : b;
		const QPointF mid = (run.p + run.q) / 2.0;
		QPointF along = run.q - run.p;
		const double length = sqrt(QPointF::dotProduct(along, along));
		if(length < 1)
			continue;
		along /= length;
		QPointF out(-along.y(), along.x());
		if(QPointF::dotProduct(out, plan.TriCentre(inside) - mid) > 0)
			out = -out;
		double sill, top;
		windowHeights(window.deck, sill, top);
		const double width = length - .7;
		const AuPoint along3(along.x(), along.y(), 0), out3(out.x(), out.y(), 0);
		// A box across the wall, turned to lie along it.
		AuScFaceList jig = BoxFaces(AuPoint(-width / 2, sill, -.5), AuPoint(width / 2, top, .5));
		jig.Transform(AuMatrix4x4(AuPoint(mid.x(), mid.y(), 0), along3, AuPoint(0, 0, 1)));
		if(!CutOpening(*design, jig, run.room->meshId, 0))
		{
			report.warnings << QString("The wall of '%1' could not be cut for a screen.").arg(run.room->group);
			continue;
		}
		const AuPoint c(mid.x(), mid.y(), 0);
		const AuPoint in = out3 * -.15;
		const AuPoint corners[4] = { c - along3 * (width / 2) + in + AuPoint(0, 0, sill),
				c + along3 * (width / 2) + in + AuPoint(0, 0, sill), c + along3 * (width / 2) + in + AuPoint(0, 0, top),
				c - along3 * (width / 2) + in + AuPoint(0, 0, top) };
		AddShieldQuad(*design, corners, out3 * -1.0, false, plan.shieldColour, float(plan.shieldOpacity) * .4f, "Screen");
		++report.screens;
	}
	if(report.screens)
		report.notes << QString("Screens: %1. From inside the room the view goes out through the hull, which the game "
				"draws from outside only; from outside the hull is whole. Whatever lies between the room's wall and the "
				"hull and is drawn from inside (another room's floor, a part of odd shape) stands in the view.")
				.arg(report.screens);

	// Joined windows along a zigzag wall: one flat pane on a straight line
	// across the teeth. Cut tooth by tooth, the frames of the teeth stand in
	// the line of sight and the panes fold round the hull.
	QSet<int> flatRuns;
	// Windows that follow the hull: its own faces become the glass.
	int recessWindows = 0, paneAsFaces = 0, panePressed = 0;
	for(int runIndex = 0; runIndex < windowRuns.size(); ++runIndex)
		{
			const WindowRun& run = windowRuns[runIndex];
			if(!run.room || !plan.WindowIsHull(run.window))
				continue;
			const PlanDoor& window = run.window;
			const TriRef a(window.deck, window.cx, window.cy, window.side);
			const TriRef b = window.edge ? plan.Across(a, window.edge) : plan.AcrossCellEdge(window.deck, window.cx, window.cy, window.side);
			const TriRef inside = deckRoomOf(a) == run.room ? a : b;
			const QPointF mid = (run.p + run.q) / 2.0;
			QPointF along = run.q - run.p;
			const double length = sqrt(QPointF::dotProduct(along, along));
			if(length < 1)
				continue;
			along /= length;
			QPointF out(-along.y(), along.x());
			if(QPointF::dotProduct(out, plan.TriCentre(inside) - mid) > 0)
				out = -out;
			double sill, top;
			windowHeights(window.deck, sill, top);
			QString madeAs;
			if(HullWindow(*design, run.room->meshId, run.room->group, mid, along, out, length - .7, sill, top,
					plan.WindowGlass(window), &madeAs))
			{
				flatRuns << runIndex;
				++report.windows;
				++report.hullWindows;
				if(madeAs == "recess")
					++recessWindows;
				else if(madeAs == "faces" && plan.WindowGlass(window) == "pane")
					++paneAsFaces;
				else if(madeAs == "pressed")
					++panePressed;
			}
		}
	if(recessWindows || paneAsFaces || panePressed)
		report.notes << QString("Hull windows: %1 pane(s) in a recess in the hull; where no recess fits (round a corner, "
				"or the hull too far out), %2 with the hull pressed flat onto the pane and %3 with the hull's own faces as "
				"the glass.").arg(recessWindows).arg(panePressed).arg(paneAsFaces);
	if(report.hullWindows)
	{
		const int gone = RemergeHullFaces(*design);
		if(gone > 0)
			report.notes << QString("Hull windows: %1 hull face(s) their cuts left in pieces were merged again where "
					"they lie flat.").arg(gone);
	}
	if(plan.flatWindows)
	{
		QList<QList<int> > chains;
		QSet<int> placedRuns = flatRuns;
		auto meet = [](const WindowRun& u, const WindowRun& v) {
			auto close = [](const QPointF& a, const QPointF& b) { return (a - b).manhattanLength() < 1e-6; };
			return close(u.p, v.p) || close(u.p, v.q) || close(u.q, v.p) || close(u.q, v.q);
		};
		for(int i = 0; i < windowRuns.size(); ++i)
		{
			if(placedRuns.contains(i) || !windowRuns[i].room)
				continue;
			QList<int> chain;
			chain << i;
			placedRuns << i;
			for(int at = 0; at < chain.size(); ++at)
				for(int j = 0; j < windowRuns.size(); ++j)
					if(!placedRuns.contains(j) && windowRuns[j].room == windowRuns[i].room
							&& (plan.joinWindows || (windowRuns[i].window.row && windowRuns[j].window.row == windowRuns[i].window.row))
							&& windowRuns[j].window.deck == windowRuns[i].window.deck && meet(windowRuns[chain[at]], windowRuns[j]))
					{
						chain << j;
						placedRuns << j;
					}
			if(chain.size() >= 2)
				chains << chain;
		}
		for(const QList<int>& chain : chains)
		{
			const WindowRun& head = windowRuns[chain[0]];
			const DeckRoom* room = head.room;
			QList<QPointF> ends;
			for(int r : chain)
				ends << windowRuns[r].p << windowRuns[r].q;
			QPointF p = ends[0], q = ends[0];
			double widest = -1;
			for(const QPointF& u : ends)
				for(const QPointF& v : ends)
					if(QPointF::dotProduct(u - v, u - v) > widest)
					{
						widest = QPointF::dotProduct(u - v, u - v);
						p = u;
						q = v;
					}
			const double length = sqrt(widest);
			if(length < 1)
				continue;
			QPointF along = (q - p) / length;
			QPointF out(-along.y(), along.x());
			// Away from the room, judged at each window.
			double side = 0;
			double low = 0, high = 0;
			for(int r : chain)
			{
				const WindowRun& w = windowRuns[r];
				const TriRef a(w.window.deck, w.window.cx, w.window.cy, w.window.side);
				const TriRef b = w.window.edge ? plan.Across(a, w.window.edge)
						: plan.AcrossCellEdge(w.window.deck, w.window.cx, w.window.cy, w.window.side);
				const TriRef inside = deckRoomOf(a) == room ? a : b;
				side += QPointF::dotProduct(out, plan.TriCentre(inside) - (w.p + w.q) / 2.0);
			}
			if(side > 0)
				out = -out;
			for(const QPointF& e : ends)
			{
				const double off = QPointF::dotProduct(e - p, out);
				low = qMin(low, off);
				high = qMax(high, off);
			}
			// A real corner of the room is not a zigzag.
			if(high - low > s * 1.01)
				continue;
			double sill, top;
			windowHeights(head.window.deck, sill, top);
			const QPointF mid = (p + q) / 2.0 + out * low;
			AuScFaceList hullFaces;
			for(AuScParts::const_iterator it = design->Parts().constBegin(); it != design->Parts().constEnd(); ++it)
				if(it.value() && it.value()->IsHullMesh() && it.value()->GroupName() != "Frame")
				{
					AuScFaceList partFaces;
					it.value()->Faces(partFaces);
					hullFaces.AddFaces(partFaces);
				}
			// From a line just inside the deepest tooth, out to the hull, along
			// the whole width: the pane goes at the furthest of it. Only from
			// the middle of the window up: a ledge of the hull below it can reach
			// many feet further, and a pane out there would be a box on the hull.
			double gap = -1;
			AuPoint hit;
			const int looks = qMax(2, int(length / (s / 4)));
			for(int i = 0; i < looks; ++i)
				for(double h : { (sill + top) / 2, top - .2 })
				{
					const QPointF at = mid + along * (length * ((i + .5) / looks - .5));
					const AuPoint eye(at.x() - out.x() * .5, at.y() - out.y() * .5, h);
					AuPoint end = eye + AuPoint(out.x(), out.y(), 0) * 60.0;
					if(!hullFaces.Sight(eye, end))
						continue;
					if((end - eye).Length() - .5 > gap)
					{
						gap = (end - eye).Length() - .5;
						hit = end;
					}
				}
			if(gap < 0)
				continue;
			const double width = length - .7;
			const double angle = atan2(out.y(), out.x());
			AuMatrix4x4 toWall, back;
			toWall.RotateZ(-angle);
			toWall.Translate(AuPoint(-mid.x(), -mid.y(), 0));
			back.Translate(AuPoint(mid.x(), mid.y(), 0));
			back.RotateZ(angle);
			AuScPart* roomPart = design->Parts().value(room->meshId);
			if(!roomPart)
				continue;
			// The room's wall goes with the engine's cut, which manages that;
			// what the cut leaves as a window of its own is not wanted.
			roomPart->Transform(toWall);
			AuScFaceList jig = BoxFaces(AuPoint(-.5, -width / 2, sill), AuPoint(gap + 3.0, width / 2, top));
			OrientAsHull(jig);
			QList<quint16> added;
			const bool cutRoom = JigCut(*design, AuScPart::Part_WindowJig, jig, 0, room->meshId, &added);
			if(AuScPart* part = design->Parts().value(room->meshId))
				part->Transform(back);
			for(quint16 id : added)
			{
				AuScParts gone;
				design->Parts().DeletePart(id, gone);
			}
			if(!cutRoom || !CutFlatWindow(*design, toWall, back, gap, width, sill, top, room->group))
			{
				report.warnings << QString("The window of '%1' could not be cut.").arg(room->group);
				continue;
			}
			// The space out to the pane can be walked into: with no void there it
			// would be a wall nobody can see.
			{
				AuScFaceList space = BoxFaces(AuPoint(-.5, -width / 2, sill), AuPoint(gap - .02, width / 2, top));
				space.Transform(back);
				quint16 spaceVoid = 0;
				AddVoid(*design, room->group, space, spaceVoid);
			}
			for(int r : chain)
				flatRuns << r;
			++report.windows;
		}
	}
	for(int runIndex = 0; runIndex < windowRuns.size(); ++runIndex)
	{
		if(flatRuns.contains(runIndex))
			continue;
		const WindowRun& run = windowRuns[runIndex];
		const PlanDoor& window = run.window;
		if(window.edge != 0 || run.count > 1)
		{
			// On a diagonal. How far away the hull skin is comes from looking
			// out at the hull itself.
			const TriRef a(window.deck, window.cx, window.cy, window.side);
			const TriRef b = plan.Across(a, window.edge);
			const DeckRoom* ra = deckRoomOf(a);
			const DeckRoom* rb = deckRoomOf(b);
			if((ra != 0) == (rb != 0))
				continue;
			const DeckRoom* room = ra ? ra : rb;
			const QPointF p = run.p, q = run.q;
			const QPointF mid = (p + q) / 2.0;
			QPointF along = q - p;
			const double edgeLength = sqrt(QPointF::dotProduct(along, along));
			along /= edgeLength;
			QPointF out(-along.y(), along.x());
			if(QPointF::dotProduct(out, plan.TriCentre(ra ? a : b) - mid) > 0)
				out = -out;
			double sill, top;
			windowHeights(window.deck, sill, top);
			AuScFaceList hullFaces;
			for(AuScParts::const_iterator it = design->Parts().constBegin(); it != design->Parts().constEnd(); ++it)
				if(it.value() && it.value()->IsHullMesh() && it.value()->GroupName() != "Frame")
				{
					AuScFaceList partFaces;
					it.value()->Faces(partFaces);
					hullFaces.AddFaces(partFaces);
				}
			// Look out from along the window (from its middle, and every cell
			// along a long one) and cut as deep as the furthest hull.
			double gap = -1;
			AuPoint hit;
			const int looks = qMax(1, int(edgeLength / s));
			for(int i = 0; i < looks; ++i)
			{
				const QPointF at = looks == 1 ? mid : p + along * (edgeLength * (i + .5) / looks);
				const AuPoint eye(at.x() - out.x() * .5, at.y() - out.y() * .5, (sill + top) / 2);
				AuPoint h = eye + AuPoint(out.x(), out.y(), 0) * 40.0;
				if(!hullFaces.Sight(eye, h))
					continue;
				if((h - eye).Length() - .5 > gap)
				{
					gap = (h - eye).Length() - .5;
					hit = h;
				}
			}
			if(gap < 0)
			{
				report.warnings << QString("A window of '%1' looks out at no hull.").arg(room->group);
				continue;
			}
			// Less a frame's width at the ends: 0.35 ft on a diagonal, half a
			// foot on a cell edge, as for a single window.
			const double width = edgeLength - (window.edge != 0 ? .7 : 1.0);
			// The frame JigCut puts round an opening (instead of the engine's
			// lining, which overlaps itself on a curved hull) needs the wall
			// along an axis. So the hull and the room are turned until the
			// wall is at constant x with the outside towards +x, cut there,
			// and turned back with what the cut made.
			const double angle = atan2(out.y(), out.x());
			AuMatrix4x4 toWall, back;
			toWall.RotateZ(-angle);
			toWall.Translate(AuPoint(-mid.x(), -mid.y(), 0));
			back.Translate(AuPoint(mid.x(), mid.y(), 0));
			back.RotateZ(angle);
			const quint16 hullId = HullPartAt(*design, hit);
			AuScPart* hullPart = design->Parts().value(hullId);
			AuScPart* roomPart = design->Parts().value(room->meshId);
			if(!hullPart || !roomPart)
			{
				report.warnings << QString("The window of '%1' could not be cut.").arg(room->group);
				continue;
			}
			hullPart->Transform(toWall);
			roomPart->Transform(toWall);
			AuScFaceList jig = BoxFaces(AuPoint(-.5, -width / 2, sill), AuPoint(gap + 3.0, width / 2, top));
			OrientAsHull(jig);
			QList<quint16> added;
			const bool cut = JigCut(*design, AuScPart::Part_WindowJig, jig, hullId, room->meshId, &added, 0, true, 0.0);
			// The cut may have put new parts in their place.
			for(quint16 id : { hullId, room->meshId })
				if(AuScPart* part = design->Parts().value(id))
					part->Transform(back);
			for(quint16 id : added)
				if(AuScPart* part = design->Parts().value(id))
					part->Transform(back);
			if(!cut || added.isEmpty())
			{
				report.warnings << QString("The window of '%1' could not be cut.").arg(room->group);
				continue;
			}
			for(quint16 id : added)
				if(AuScPart* part = design->Parts().value(id))
					if(part->IsWindow())
						part->SetGroupName(room->group);
			++report.windows;
			continue;
		}
		const TriRef a(window.deck, window.cx, window.cy, window.side);
		const TriRef b = plan.AcrossCellEdge(window.deck, window.cx, window.cy, window.side);
		const DeckRoom* ra = deckRoomOf(a);
		const DeckRoom* rb = deckRoomOf(b);
		if((ra != 0) == (rb != 0))
			continue;
		const DeckRoom* room = ra ? ra : rb;
		const TriRef outer = ra ? b : a;
		const int outSide = outer.k == TRI_S ? TRI_N : (outer.k == TRI_N ? TRI_S : (outer.k == TRI_E ? TRI_W : TRI_E));
		const double sgn = (outSide == TRI_E || outSide == TRI_N) ? 1.0 : -1.0;
		const bool xWall = (window.side == TRI_E || window.side == TRI_W);
		QPointF c[3];
		plan.TriCorners(plan.Valid(a) ? a : b, c);
		const QPointF mid = (c[0] + c[1]) / 2.0;
		const double roomWall = xWall ? mid.x() : mid.y();
		double boundary = roomWall;
		{
			TriRef t = outer;
			int guard = 0;
			while(plan.Hull(t) && guard++ < 400)
			{
				TriRef farSide(t.deck, t.cx, t.cy, outSide);
				if(!plan.Hull(farSide))
				{
					boundary += sgn * s / 2;
					break;
				}
				boundary += sgn * s;
				t = plan.AcrossCellEdge(t.deck, t.cx, t.cy, outSide);
			}
		}
		const double surface = boundary + sgn * plan.skinFeet;
		double sill, top;
		windowHeights(window.deck, sill, top);
		const double half = (s - 1.0) / 2;
		const double inner = roomWall - sgn * .5, outerFace = surface + sgn * 3.0;
		AuPoint mn, mx;
		if(xWall)
		{
			mn = AuPoint(qMin(inner, outerFace), mid.y() - half, sill);
			mx = AuPoint(qMax(inner, outerFace), mid.y() + half, top);
		}
		else
		{
			mn = AuPoint(mid.x() - half, qMin(inner, outerFace), sill);
			mx = AuPoint(mid.x() + half, qMax(inner, outerFace), top);
		}
		AuPoint probe = (mn + mx) / 2.0;
		if(xWall)
			probe.x = surface;
		else
			probe.y = surface;
		AuScFaceList jig = BoxFaces(mn, mx);
		OrientAsHull(jig);
		QList<quint16> added;
		const quint16 hullId = HullPartAt(*design, probe);
		if(!hullId || !JigCut(*design, AuScPart::Part_WindowJig, jig, hullId, room->meshId, &added, xWall ? 0 : 1) || added.isEmpty())
		{
			report.warnings << QString("The window of '%1' could not be cut.").arg(room->group);
			continue;
		}
		for(quint16 id : added)
			if(AuScPart* part = design->Parts().value(id))
				if(part->IsWindow())
					part->SetGroupName(room->group);		// So that the room's light falls on it.
		++report.windows;
		if(fabs(surface - roomWall) - plan.skinFeet > s * 1.5)
			report.warnings << QString("A window of '%1' is %2 ft from the hull surface; it looks down a tunnel.")
					.arg(room->group).arg(qRound(fabs(surface - roomWall) - plan.skinFeet));
	}

	// Windows in a ceiling (experimental), each a whole cell or one triangle.
	// Those whose glass follows the hull: neighbouring triangles of one room
	// make one outline, of any shape (HullSkylight). The flat ones: the room
	// and the hull are turned until the ceiling is a wall at constant x with
	// the outside towards +x, cut as a wall window is, and turned back; with
	// joinWindows, neighbouring whole cells of one room make one rectangle,
	// and two triangles side by side in a cell make a half cell.
	{
		struct SkyTri { TriRef t; bool floor = false; bool hull = false; bool canopy = false; const DeckRoom* room = nullptr; bool done = false; };
		QList<SkyTri> sky;
		QHash<QString, int> skyIndex;
		auto keyOf = [](const TriRef& t) { return QString("%1,%2,%3,%4").arg(t.deck).arg(t.cx).arg(t.cy).arg(t.k); };
		auto skyAt = [&](const TriRef& t) { return skyIndex.value(keyOf(t), -1); };
		for(const PlanSkylight& w : plan.skylights)
		{
			const DeckRoom* room = deckRoomOf(TriRef(w.deck, w.cx, w.cy, w.k < 0 ? 0 : w.k));
			// A canopy over hull with no room under it joins the room of the
			// canopy next to it (below).
			const bool orphanCanopy = !room && w.shape == "canopy" && !w.floor && plan.SkylightFits(w);
			if(!orphanCanopy && (!room || !plan.SkylightFits(w)))
			{
				report.warnings << QString("A ceiling window on deck %1 was left out: it needs room (a whole cell, or the "
						"triangle) with no room beyond it.").arg(w.deck + 1);
				continue;
			}
			for(int k = 0; k < 4; ++k)
				if(w.k < 0 || k == w.k)
				{
					SkyTri st;
					st.t = TriRef(w.deck, w.cx, w.cy, k);
					if(skyAt(st.t) >= 0)
						continue;
					st.floor = w.floor;
					st.hull = plan.SkylightIsHull(w);
					st.canopy = w.shape == "canopy" && !w.floor;
					st.room = room;
					skyIndex[keyOf(st.t)] = sky.size();
					sky << st;
				}
		}
		auto neighbours = [&](const TriRef& t) {
			return std::array<TriRef, 3>{ plan.AcrossCellEdge(t.deck, t.cx, t.cy, t.k),
					TriRef(t.deck, t.cx, t.cy, (t.k + 1) % 4), TriRef(t.deck, t.cx, t.cy, (t.k + 3) % 4) };
		};
		// Canopy over hull: the room of a canopy triangle it touches, spread
		// until nothing changes.
		for(bool changed = true; changed; )
		{
			changed = false;
			for(SkyTri& st : sky)
				if(!st.room && st.canopy)
					for(const TriRef& n : neighbours(st.t))
					{
						const int m = skyAt(n);
						if(m >= 0 && sky.at(m).canopy && sky.at(m).room)
						{
							st.room = sky.at(m).room;
							changed = true;
							break;
						}
					}
		}
		int lost = 0;
		for(SkyTri& st : sky)
			if(!st.room)
			{
				st.done = true;
				++lost;
			}
		if(lost)
			report.warnings << QString("%1 canopy triangle(s) over the hull touch no canopy over a room, and were left out.").arg(lost);
		auto tunnel = [&](const DeckRoom* room, double gap) {
			if(gap - plan.skinFeet > s * 1.5)
				report.warnings << QString("A ceiling window of '%1' is %2 ft from the hull surface; it looks down a tunnel.")
						.arg(room->group).arg(qRound(gap - plan.skinFeet));
		};

		// Following the hull, one outline at a time.
		for(int i = 0; i < sky.size(); ++i)
		{
			if(sky.at(i).done || !sky.at(i).hull)
				continue;
			QList<int> group;
			QSet<int> seen { i };
			QQueue<int> todo;
			todo.enqueue(i);
			while(!todo.isEmpty())
			{
				const int j = todo.dequeue();
				group << j;
				for(const TriRef& n : neighbours(sky.at(j).t))
				{
					const int m = skyAt(n);
					if(m >= 0 && !seen.contains(m) && !sky.at(m).done && sky.at(m).hull && sky.at(m).floor == sky.at(i).floor
							&& sky.at(m).room == sky.at(i).room && sky.at(m).canopy == sky.at(i).canopy)
					{
						seen.insert(m);
						todo.enqueue(m);
					}
				}
			}
			QList<QVector<QPointF> > tris;
			QList<QLineF> edges;
			for(int j : group)
			{
				QPointF c[3];
				plan.TriCorners(sky.at(j).t, c);
				tris << QVector<QPointF>{ c[0], c[1], c[2] };
				const std::array<TriRef, 3> n = neighbours(sky.at(j).t);
				// Edge 0 is the cell edge, 1 runs to the middle, 2 back from it.
				const QLineF sides[3] = { QLineF(c[0], c[1]), QLineF(c[1], c[2]), QLineF(c[2], c[0]) };
				for(int e = 0; e < 3; ++e)
					if(!seen.contains(skyAt(n[e])))
						edges << sides[e];
			}
			const SkyTri& first = sky.at(i);
			double z0, z1, gap = 0;
			RoomHeights(plan, first.t.deck, z0, z1);
			const double sgn = first.floor ? -1.0 : 1.0, plane = first.floor ? z0 : z1;
			CanopyCut canopy;
			if(first.canopy)
			{
				canopy.on = true;
				canopy.sill = z0 + qMin(plan.windowSillFeet, (z1 - z0) / 2);
				canopy.eye = z0 + qMax(canopy.sill - z0 + .3, qMin(3.0, z1 - z0 - .3));
				canopy.reach = s * .6;
				// A closed cockpit: walls up to a little under the eye of the
				// one in the seat (a seat is about 1.7 ft high).
				canopy.wallSill = plan.canopyOpen ? canopy.sill
						: qMax(canopy.sill, z0 + 1.7 + plan.PilotEye() - .6);
				if(!plan.canopyOpen)
					canopy.seatEye = z0 + 1.7 + plan.PilotEye();
			}
			if(HullSkylight(*design, first.room->meshId, first.room->group, tris, edges, plane, sgn, gap, canopy))
			{
				for(int j : group)
					sky[j].done = true;
				++report.skylights;
				++report.hullSkylights;
				if(canopy.on && !plan.canopyOpen && !report.closedCanopies.contains(first.room->group))
					report.closedCanopies << first.room->group;
				if(canopy.on && plan.canopyOpen && !report.canopyRooms.contains(first.room->group))
					report.canopyRooms << first.room->group;
				if(first.canopy)
					++report.canopies;
				else
					tunnel(first.room, gap);
			}
			else if(first.canopy)
			{
				for(int j : group)
					sky[j].done = true;
				report.warnings << QString("The canopy of '%1' found too little hull over it to be its glass; draw it "
						"under the hull's canopy.").arg(first.room->group);
			}
			else
				for(int j : group)
					sky[j].hull = false;		// Cut flat instead.
		}

		// Flat: the pieces, as outlines in the plan.
		struct Piece { QVector<QPointF> outline; int deck; bool floor; const DeckRoom* room; };
		QList<Piece> pieces;
		auto flatAt = [&](const TriRef& t, bool floor, const DeckRoom* room) {
			const int j = skyAt(t);
			return j >= 0 && !sky.at(j).done && !sky.at(j).hull && sky.at(j).floor == floor && sky.at(j).room == room;
		};
		auto wholeCell = [&](int deck, int cx, int cy, bool floor, const DeckRoom* room) {
			if(cx < 0 || cy < 0 || cx >= plan.Width() || cy >= plan.Depth())
				return false;
			for(int k = 0; k < 4; ++k)
				if(!flatAt(TriRef(deck, cx, cy, k), floor, room))
					return false;
			return true;
		};
		// Rectangles grow up and to the right, so each has to start at its
		// lowest corner; in the order they were clicked, one starting in the
		// middle of a block leaves a seam.
		QList<int> order;
		for(int i = 0; i < sky.size(); ++i)
			if(sky.at(i).t.k == 0)
				order << i;
		std::sort(order.begin(), order.end(), [&sky](int a, int b) {
			const TriRef& p = sky.at(a).t, &q = sky.at(b).t;
			return p.deck != q.deck ? p.deck < q.deck : p.cy != q.cy ? p.cy < q.cy : p.cx < q.cx;
		});
		for(int i : order)
		{
			const SkyTri first = sky.at(i);
			const TriRef& t = first.t;
			if(!wholeCell(t.deck, t.cx, t.cy, first.floor, first.room))
				continue;
			int x1 = t.cx, y1 = t.cy;
			if(plan.joinWindows)
			{
				while(wholeCell(t.deck, x1 + 1, t.cy, first.floor, first.room))
					++x1;
				for(bool grow = true; grow; )
				{
					for(int cx = t.cx; cx <= x1 && grow; ++cx)
						grow = wholeCell(t.deck, cx, y1 + 1, first.floor, first.room);
					if(grow)
						++y1;
				}
			}
			for(int cy = t.cy; cy <= y1; ++cy)
				for(int cx = t.cx; cx <= x1; ++cx)
					for(int k = 0; k < 4; ++k)
						sky[skyAt(TriRef(t.deck, cx, cy, k))].done = true;
			const QPointF c0 = plan.Corner(t.cx, t.cy), c1 = plan.Corner(x1 + 1, y1 + 1);
			const double xa = qMin(c0.x(), c1.x()), xb = qMax(c0.x(), c1.x());
			const double ya = qMin(c0.y(), c1.y()), yb = qMax(c0.y(), c1.y());
			pieces << Piece{ { QPointF(xa, ya), QPointF(xb, ya), QPointF(xb, yb), QPointF(xa, yb) }, t.deck, first.floor, first.room };
		}
		// What is left of a cell: two triangles side by side make a half
		// cell (the triangle of three corners), and one is itself.
		for(int i = 0; i < sky.size(); ++i)
		{
			if(sky.at(i).done || sky.at(i).hull)
				continue;
			const SkyTri first = sky.at(i);
			const TriRef& t = first.t;
			const QPointF corners[4] = { plan.Corner(t.cx, t.cy), plan.Corner(t.cx + 1, t.cy),
					plan.Corner(t.cx + 1, t.cy + 1), plan.Corner(t.cx, t.cy + 1) };
			sky[i].done = true;
			bool paired = false;
			if(plan.joinWindows)
				for(int dk : { 1, 3 })
				{
					const TriRef other(t.deck, t.cx, t.cy, (t.k + dk) % 4);
					if(!flatAt(other, first.floor, first.room))
						continue;
					sky[skyAt(other)].done = true;
					const int k0 = dk == 1 ? t.k : other.k;
					pieces << Piece{ { corners[k0], corners[(k0 + 1) % 4], corners[(k0 + 2) % 4] }, t.deck, first.floor, first.room };
					paired = true;
					break;
				}
			if(!paired)
			{
				QPointF c[3];
				plan.TriCorners(t, c);
				pieces << Piece{ { c[0], c[1], c[2] }, t.deck, first.floor, first.room };
			}
		}

		// Each piece cut through, half a foot in from its outline.
		auto inset = [](const QVector<QPointF>& poly, double d) {
			double twice = 0;
			for(int i = 0; i < poly.size(); ++i)
				twice += poly[i].x() * poly[(i + 1) % poly.size()].y() - poly[(i + 1) % poly.size()].x() * poly[i].y();
			const double turn = twice > 0 ? 1 : -1;
			QVector<QPointF> out;
			const int n = poly.size();
			for(int i = 0; i < n; ++i)
			{
				const QPointF a = poly[(i + n - 1) % n], b = poly[i], c = poly[(i + 1) % n];
				auto offset = [&](const QPointF& p, const QPointF& q) {
					QPointF dir = q - p;
					dir /= sqrt(QPointF::dotProduct(dir, dir));
					return QLineF(p + QPointF(-dir.y(), dir.x()) * turn * d, q + QPointF(-dir.y(), dir.x()) * turn * d);
				};
				QPointF meet;
				if(offset(a, b).intersects(offset(b, c), &meet) == QLineF::NoIntersection)
					meet = b;
				out << meet;
			}
			return out;
		};
		for(const Piece& piece : pieces)
		{
			const DeckRoom* room = piece.room;
			const QVector<QPointF> outline = inset(piece.outline, .5);
			double z0, z1;
			RoomHeights(plan, piece.deck, z0, z1);
			const double sgn = piece.floor ? -1.0 : 1.0, plane = piece.floor ? z0 : z1;

			AuScFaceList hullFaces;
			for(AuScParts::const_iterator it = design->Parts().constBegin(); it != design->Parts().constEnd(); ++it)
				if(it.value() && it.value()->IsHullMesh() && it.value()->GroupName() != "Frame")
				{
					AuScFaceList partFaces;
					it.value()->Faces(partFaces);
					hullFaces.AddFaces(partFaces);
				}
			// Look out from the corners and the middle, and cut as deep as the
			// furthest hull. On a sloping roof the near side cuts the air above.
			double gap = -1;
			AuPoint hit;
			bool missed = false;
			QVector<QPointF> looks = outline;
			looks << std::accumulate(outline.begin(), outline.end(), QPointF()) / outline.size();
			for(const QPointF& at : looks)
			{
				const AuPoint eye(at.x(), at.y(), plane - sgn * .5);
				AuPoint h = eye + AuPoint(0, 0, sgn) * 400.0;
				if(!hullFaces.Sight(eye, h))
				{
					missed = true;
					continue;
				}
				if((h - eye).Length() - .5 > gap)
				{
					gap = (h - eye).Length() - .5;
					hit = h;
				}
			}
			if(gap < 0 || missed)
			{
				report.warnings << QString("A ceiling window of '%1' looks out at no hull.").arg(room->group);
				continue;
			}
			const quint16 hullId = HullPartAt(*design, hit);
			AuScPart* hullPart = design->Parts().value(hullId);
			AuScPart* roomPart = design->Parts().value(room->meshId);
			if(!hullPart || !roomPart)
			{
				report.warnings << QString("The ceiling window of '%1' could not be cut.").arg(room->group);
				continue;
			}
			// A quarter turn about y that takes the way out to +x.
			double angle = M_PI / 2;
			AuMatrix4x4 toWall, back;
			toWall.RotateY(angle);
			toWall.Translate(AuPoint(0, 0, -plane));
			if(toWall.Project(AuPoint(0, 0, plane + sgn)).x < 0)
			{
				angle = -angle;
				toWall = AuMatrix4x4();
				toWall.RotateY(angle);
				toWall.Translate(AuPoint(0, 0, -plane));
			}
			back.Translate(AuPoint(0, 0, plane));
			back.RotateY(-angle);
			AuPointArray base;
			for(const QPointF& p : outline)
				base.append(AuPoint(p.x(), p.y(), plane - sgn * .5));
			AuScFaceList jig;
			jig.MakeExtrusion(base, AuPoint(0, 0, sgn * (gap + 3.5)), AuMatrix4x4::IdentityMatrix(), 1, true);
			jig.Transform(toWall);
			OrientAsHull(jig);
			hullPart->Transform(toWall);
			roomPart->Transform(toWall);
			QList<quint16> added;
			const bool cut = JigCut(*design, AuScPart::Part_WindowJig, jig, hullId, room->meshId, &added, 0, true, 0.0);
			for(quint16 id : { hullId, room->meshId })
				if(AuScPart* part = design->Parts().value(id))
					part->Transform(back);
			for(quint16 id : added)
				if(AuScPart* part = design->Parts().value(id))
					part->Transform(back);
			if(!cut || added.isEmpty())
			{
				report.warnings << QString("The ceiling window of '%1' could not be cut.").arg(room->group);
				continue;
			}
			for(quint16 id : added)
				if(AuScPart* part = design->Parts().value(id))
					if(part->IsWindow())
						part->SetGroupName(room->group);
			++report.skylights;
			tunnel(room, gap);
		}
	}

	// Rooms that are one space over two decks, where a triangle of one has a
	// triangle of the other above it: zero-G shafts stacked on neighbouring
	// decks, and an "Open to Deck Below" room over any room (the room below
	// reaches up into the deck above, as in the game's old designer). The
	// ceiling below and the floor above are cut away, and a void with the
	// gravity of the room below fills the structure between them.
	auto opensDown = [](const DeckRoom& lower, const DeckRoom& upper) {
		return IsOpenToDeckBelowType(upper.type) || (IsZeroGRoomType(lower.type) && IsZeroGRoomType(upper.type));
	};
	for(int d = 0; d + 1 < plan.Decks(); ++d)
	{
		QMap<QPair<int, int>, int> pairs;		// (lower deck room, upper deck room) -> triangles
		for(int cy = 0; cy < plan.Depth(); ++cy)
			for(int cx = 0; cx < plan.Width(); ++cx)
				for(int k = 0; k < 4; ++k)
				{
					const DeckRoom* lower = deckRoomOf(TriRef(d, cx, cy, k));
					const DeckRoom* upper = deckRoomOf(TriRef(d + 1, cx, cy, k));
					if(lower && upper && lower->voidId && upper->voidId && opensDown(*lower, *upper))
						++pairs[qMakePair(deckRoomIndex.value(qint64(lower->room) * 1000 + d),
								deckRoomIndex.value(qint64(upper->room) * 1000 + d + 1))];
				}
		for(auto it = pairs.constBegin(); it != pairs.constEnd(); ++it)
		{
			const DeckRoom& lower = deckRooms.at(it.key().first);
			const DeckRoom& upper = deckRooms.at(it.key().second);
			double lz0, lz1, uz0, uz1;
			RoomHeights(plan, d, lz0, lz1);
			RoomHeights(plan, d + 1, uz0, uz1);
			const int lr = lower.room, ur = upper.room;
			auto shared = [&plan, d, lr, ur](const TriRef& t) {
				return t.deck == d && plan.Room(t) == lr && plan.Room(TriRef(d + 1, t.cx, t.cy, t.k)) == ur;
			};
			auto facesBetween = [&](double z0, double z1, double inset) {
				IndexedMesh mesh = BuildPrisms(plan, shared, [d, z0, z1](int level) { return level == d ? z0 : z1; },
						1, false, true, [](const TriRef&) { return 0; });
				// Just inside the walls. A cut flush with a wall takes that wall
				// away as far as the cut reaches into the room, and leaves a hole
				// to look through into the rest of the ship. What can be walked
				// through goes right up to the wall, though, or the rim left
				// round it is a ledge nobody can see.
				auto cornerKey = [](double x, double y) { return qMakePair(qRound(x * 500), qRound(y * 500)); };
				QMap<QPair<int, int>, QList<QPointF> > inward;
				for(int cy = 0; cy < plan.Depth(); ++cy)
					for(int cx = 0; cx < plan.Width(); ++cx)
						for(int k = 0; k < 4; ++k)
						{
							const TriRef t(d, cx, cy, k);
							if(!shared(t))
								continue;
							for(int e = 0; e < 3; ++e)
							{
								if(shared(plan.Across(t, e)))
									continue;
								QPointF p, q;
								plan.EdgeEnds(t, e, p, q);
								const QPointF along = q - p;
								QPointF n(-along.y(), along.x());
								n /= sqrt(QPointF::dotProduct(n, n));
								if(QPointF::dotProduct(n, plan.TriCentre(t) - p) < 0)
									n = -n;
								for(const QPointF& end : { p, q })
								{
									QList<QPointF>& at = inward[cornerKey(end.x(), end.y())];
									bool known = false;
									for(const QPointF& o : at)
										known = known || QPointF::dotProduct(o, n) > .999;
									if(!known)
										at << n;
								}
							}
						}
				for(AuPoint& v : mesh.v)
				{
					const QList<QPointF> at = inward.value(cornerKey(v.x, v.y));
					QPointF move(0, 0);
					if(at.size() == 1)
						move = at[0] * inset;
					else if(at.size() == 2 && QPointF::dotProduct(at[0], at[1]) > -.99)
						move = (at[0] + at[1]) * (inset / (1 + QPointF::dotProduct(at[0], at[1])));
					v.x += move.x();
					v.y += move.y();
				}
				CollapseFlat(mesh);
				AuScFaceList faces;
				for(int fi = 0; fi < mesh.Faces(); ++fi)
					faces.AddFace(AuScFaceTri(AuScPoint(mesh.v[mesh.f[fi*3]], 0.f, 0.f, AuPoint(0, 0, 1)),
							AuScPoint(mesh.v[mesh.f[fi*3 + 1]], 0.f, 0.f, AuPoint(0, 0, 1)),
							AuScPoint(mesh.v[mesh.f[fi*3 + 2]], 0.f, 0.f, AuPoint(0, 0, 1))));
				return faces;
			};
			const QString group = QString("%1 to %2").arg(lower.group, upper.group);
			// The void spans the structure, overlapping both rooms a little.
			quint16 gapVoid = 0;
			const bool zeroG = IsZeroGRoomType(lower.type);
			if(!AddVoid(*design, group, facesBetween(lz1 - 1.0, uz0 + 1.0, 0), gapVoid) ||
					(zeroG && !SetVoidGravity(*design, gapVoid, G_Zero)))
			{
				report.warnings << QString("The rooms '%1' and '%2' could not be joined.").arg(lower.group, upper.group);
				continue;
			}
			if(!CutOpening(*design, facesBetween(lz1 - 1.0, uz0 + 1.0, .05), lower.meshId, upper.meshId))
				report.warnings << QString("The floor between the rooms '%1' and '%2' could not be cut away.")
						.arg(lower.group, upper.group);
			if(IsOpenToDeckBelowType(upper.type))
				++report.openJoins;
			else
			{
				++report.zeroGJoins;
				// A ladder placed by hand in the shaft is the crew's way up;
				// without one the build makes an invisible one, but crew in
				// the game have been seen to stay on their deck in zero-G
				// shafts (the user, 2026-11-12), so say so.
				bool handLadder = false;
				for(const PlanLadder& ladder : plan.ladders)
					for(int k = 0; k < 4 && !handLadder; ++k)
						handLadder = ladder.deck == d && shared(TriRef(d, ladder.cx, ladder.cy, k));
				if(!handLadder)
				{
					report.warnings << QString("Crew may not manage the zero-G shaft from '%1' to '%2': in the game they "
							"have been seen to stay on their deck. Place a ladder in it (the crew climb that).")
							.arg(lower.group, upper.group);
					++report.zeroGNoLadder;
				}
				// So that crew can use the shaft as well: a way up it, at the
				// shared triangle nearest the lower room's middle.
				if(options.walkPaths && !handLadder)
				{
					TriRef at;
					bool found = false;
					double best = 1e30;
					const QPointF anchor = plan.TriCentre(lower.anchor);
					for(int cy = 0; cy < plan.Depth(); ++cy)
						for(int cx = 0; cx < plan.Width(); ++cx)
							for(int k = 0; k < 4; ++k)
							{
								const TriRef t(d, cx, cy, k);
								if(!shared(t))
									continue;
								const QPointF off = plan.TriCentre(t) - anchor;
								const double dist = QPointF::dotProduct(off, off);
								if(dist < best)
								{
									best = dist;
									at = t;
									found = true;
								}
							}
					if(found)
					{
						const QPointF c = plan.TriCentre(at);
						const TriRef above(d + 1, at.cx, at.cy, at.k);
						AddWalk(*design, WalkPoints(plan, RoomWalk(plan, lower.room, lower.anchor, at), lz0), paths);
						AddWalk(*design, WalkPoints(plan, RoomWalk(plan, upper.room, upper.anchor, above), uz0), paths);
						AddLadderPath(*design, AuPoint(c.x(), c.y(), lz0), AuPoint(c.x(), c.y(), uz0), AuPoint(1, 0, 0));
					}
				}
			}
		}
	}
	for(const TallDoorCut& cut : tallDoorCuts)
		for(quint16 meshId : cut.meshes)
			if(meshId)
				CutIntoDoor(*design, cut.mn, cut.mx, meshId, cut.door);
	for(const DeckRoom& dr : deckRooms)
		if(IsOpenToDeckBelowType(dr.type))
		{
			bool over = false;
			for(int cy = 0; cy < plan.Depth() && !over; ++cy)
				for(int cx = 0; cx < plan.Width() && !over; ++cx)
					for(int k = 0; k < 4 && !over; ++k)
						over = dr.deck > 0 && plan.Room(TriRef(dr.deck, cx, cy, k)) == dr.room &&
								deckRoomOf(TriRef(dr.deck - 1, cx, cy, k));
			if(!over)
				report.warnings << QString("'%1' is open to the deck below, but has no room under it: its floor stays.").arg(dr.group);
		}

	// The doors in floors and ceilings (hatches): the cells of one row, between
	// the same two rooms, in as few rectangles as they make, each one door. A
	// row with a room on one side only is a door out through the hull (#22,
	// #23), up onto the roof or down to the ground. Each may have a way up or
	// down it (PlanHatch::way): a ladder at one of eight spots in the opening,
	// or (to the outside) a ramp.
	QHash<QString, quint16> hatchDoorAt;		// "deck,cx,cy" (the lower deck) -> its door.
	auto hatchKey = [](int deck, int cx, int cy) { return QString("%1,%2,%3").arg(deck).arg(cx).arg(cy); };
	{
		struct HatchGroup
		{
			int deck = 0;
			const DeckRoom* lower = 0;
			const DeckRoom* upper = 0;
			bool open = false;
			int tex = -1;
			QString way;
			int ladderAt = -1, rampSide = -1;
			QSet<QPair<int, int> > cells;
		};
		QMap<QString, HatchGroup> groups;
		for(const PlanHatch& h : plan.hatches)
		{
			const DeckRoom* lower = h.deck >= 0 ? deckRoomOf(TriRef(h.deck, h.cx, h.cy, 0)) : 0;
			const DeckRoom* upper = h.deck + 1 < plan.Decks() ? deckRoomOf(TriRef(h.deck + 1, h.cx, h.cy, 0)) : 0;
			if(!lower && !upper)
				continue;
			if(lower && upper)
			{
				if(lower->meshId == upper->meshId || lower->lift || upper->lift)
				{
					report.warnings << QString("A door in the floor on deck %1 is inside '%2', which goes through both decks; "
							"it was left out.").arg(h.deck + 2).arg(upper->group);
					continue;
				}
				if(IsOpenToDeckBelowType(upper->type) || (IsZeroGRoomType(lower->type) && IsZeroGRoomType(upper->type)))
				{
					report.warnings << QString("A door in the floor between '%1' and '%2' was left out: the floor there is "
							"open already.").arg(lower->group, upper->group);
					continue;
				}
			}
			else
			{
				const DeckRoom* room = lower ? lower : upper;
				if(room->lift || (upper && IsOpenToDeckBelowType(upper->type)))
				{
					report.warnings << QString("A door out through the %1 of '%2' was left out: %3.")
							.arg(lower ? "ceiling" : "floor").arg(room->group)
							.arg(room->lift ? "it is a lift" : "the room has no floor");
					continue;
				}
			}
			const QString key = QString("%1/%2/%3/%4").arg(h.deck)
					.arg(h.row ? QString::number(h.row) : QString("c%1_%2").arg(h.cx).arg(h.cy))
					.arg(lower ? lower->meshId : 0).arg(upper ? upper->meshId : 0);
			HatchGroup& g = groups[key];
			if(g.cells.isEmpty())
			{
				g.deck = h.deck;
				g.lower = lower;
				g.upper = upper;
				g.open = h.open;
				g.tex = h.tex;
				g.way = h.way;
				g.ladderAt = h.ladderAt;
				g.rampSide = h.rampSide;
			}
			g.cells.insert(qMakePair(h.cx, h.cy));
		}
		// The hull's own faces, to find its surface over or under a door to
		// the outside.
		AuScFaceList hullFaces;
		for(AuScParts::const_iterator it = design->Parts().constBegin(); it != design->Parts().constEnd(); ++it)
			if(it.value() && it.value()->IsHullMesh() && it.value()->GroupName() != "Frame")
			{
				AuScFaceList partFaces;
				it.value()->Faces(partFaces);
				hullFaces.AddFaces(partFaces);
			}
		static const int spotDx[8] = { 0, 1, 1, 1, 0, -1, -1, -1 }, spotDy[8] = { -1, -1, 0, 1, 1, 1, 0, -1 };
		auto sideName = [](int k) { return k == TRI_E ? "fore" : k == TRI_W ? "aft" : k == TRI_N ? "port" : "starboard"; };
		static const char* spotName[8] = { "starboard", "starboard-fore", "fore", "port-fore", "port", "port-aft", "aft",
				"starboard-aft" };
		for(HatchGroup& g : groups)
		{
			while(!g.cells.isEmpty())
			{
				// The lowest row's first cell, as far along x as the cells go,
				// then as many whole rows of that width as follow.
				QPair<int, int> first = *g.cells.constBegin();
				for(const QPair<int, int>& c : g.cells)
					if(c.second < first.second || (c.second == first.second && c.first < first.first))
						first = c;
				const int x0 = first.first, y0 = first.second;
				int x1 = x0, y1 = y0;
				while(g.cells.contains(qMakePair(x1 + 1, y0)))
					++x1;
				for(bool more = true; more; )
				{
					for(int x = x0; x <= x1 && more; ++x)
						more = g.cells.contains(qMakePair(x, y1 + 1));
					if(more)
						++y1;
				}
				for(int y = y0; y <= y1; ++y)
					for(int x = x0; x <= x1; ++x)
						g.cells.remove(qMakePair(x, y));

				const bool outside = !g.lower || !g.upper;
				const bool up = outside && g.lower;			// Out through a ceiling, onto the roof.
				const DeckRoom* room = g.lower ? g.lower : g.upper;		// The room (the lower one between two).
				const QPointF a = plan.Corner(x0, y0), b = plan.Corner(x1 + 1, y1 + 1);
				const double inset = qMin(0.5, s / 4);
				const double ox0 = qMin(a.x(), b.x()) + inset, oy0 = qMin(a.y(), b.y()) + inset;
				const double ox1 = qMax(a.x(), b.x()) - inset, oy1 = qMax(a.y(), b.y()) - inset;
				// The floor at the bottom of the way and at its top.
				double lz0 = 0, lz1 = 0, uz0 = 0, uz1 = 0;
				if(g.lower)
					RoomHeights(plan, g.deck, lz0, lz1);
				if(g.upper)
					RoomHeights(plan, g.deck + 1, uz0, uz1);
				double surface = 0;
				quint16 doorId = 0;
				const QString where = outside ? QString("the door out through the %1 of '%2'").arg(up ? "ceiling" : "floor").arg(room->group)
						: QString("the door in the floor between '%1' and '%2'").arg(g.lower->group, g.upper->group);
				if(!outside)
				{
					const AuPoint mn(ox0, oy0, lz1 - 0.4), mx(ox1, oy1, uz0 + 0.4);
					if(!AddHatch(*design, mn, mx, 1.0, g.lower->group, doorId, g.lower->meshId, g.upper->meshId))
					{
						report.warnings << QString("The engine did not accept %1.").arg(where);
						continue;
					}
				}
				else
				{
					// Where the hull's outer surface is, straight up (or down)
					// from the room at the opening's middle; at its corners,
					// where that is further but within a cell of it (a rounded
					// edge; further than that, the ray has missed this roof and
					// met another deck's hull).
					const double roomZ = up ? lz1 : uz0, sgn = up ? 1.0 : -1.0;
					auto reach = [&](const QPointF& p) {
						const AuPoint eye(p.x(), p.y(), roomZ - sgn * .3);
						AuPoint hit = eye + AuPoint(0, 0, sgn * 200.0);
						return hullFaces.Sight(eye, hit) ? fabs(hit.z - roomZ) : -1.0;
					};
					double middle = reach(QPointF((ox0 + ox1) / 2, (oy0 + oy1) / 2));
					if(middle < 0)
						middle = plan.skinFeet;
					double furthest = middle;
					for(const QPointF& p : { QPointF(ox0 + .2, oy0 + .2), QPointF(ox1 - .2, oy0 + .2), QPointF(ox0 + .2, oy1 - .2),
							QPointF(ox1 - .2, oy1 - .2) })
					{
						const double r = reach(p);
						if(r > furthest && r < middle + s)
							furthest = r;
					}
					surface = roomZ + sgn * furthest;
					if(!AddHullHatch(*design, AuPoint(ox0, oy0, 0), AuPoint(ox1, oy1, 0), roomZ, surface, up ? lz0 : uz0, up,
							room->group, doorId, room->meshId))
					{
						report.warnings << QString("The engine did not accept %1.").arg(where);
						continue;
					}
					if(fabs(surface - roomZ) - plan.skinFeet > s * 1.5)
						report.warnings << QString("%1 is %2 ft from the hull surface; the way out is a long tunnel.")
								.arg(where.left(1).toUpper() + where.mid(1)).arg(qRound(fabs(surface - roomZ)));
				}
				++report.hatches;
				for(int y = y0; y <= y1; ++y)
					for(int x = x0; x <= x1; ++x)
						hatchDoorAt.insert(hatchKey(g.deck, x, y), doorId);
				if((g.tex >= 0 ? g.tex : plan.doorTex) >= 0)
					texturedDoors << qMakePair(doorId, g.tex >= 0 ? g.tex : plan.doorTex);
				if(g.open)
					openDoors << doorId;
				if(g.way.isEmpty())
					continue;

				// The way. Its bottom and top: the lower floor and the upper one
				// between rooms; the room's floor and the roof (the hull's top)
				// through a ceiling; the ground and the room's floor through a floor.
				const double ground = hullBottom - SHIPGEN_LADDER_BELOW_HULL;
				const double bottomZ = !outside ? lz0 : up ? lz0 : ground;
				const double topZ = !outside ? uz0 : up ? surface : uz0;
				// Whether a cell beyond the opening is somewhere to step off at
				// the top: the upper room, or the roof.
				auto floorBeyond = [&](int cx, int cy) {
					if(cx < 0 || cy < 0 || cx >= plan.Width() || cy >= plan.Depth())
						return false;
					if(up)
						return plan.WalkableAt(g.deck + 1, cx, cy);
					return plan.CellRoom(g.deck + 1, cx, cy) == (g.upper ? g.upper->room : -2);
				};
				// The cell beyond the opening's edge in a direction, at the
				// middle of that edge (at a corner, the corner's cell beyond).
				auto cellBeyond = [&](int dx, int dy, int& cx, int& cy) {
					cx = dx > 0 ? x1 + 1 : dx < 0 ? x0 - 1 : (x0 + x1) / 2;
					cy = dy > 0 ? y1 + 1 : dy < 0 ? y0 - 1 : (y0 + y1) / 2;
				};
				const double ocx = (ox0 + ox1) / 2, ocy = (oy0 + oy1) / 2;
				if(g.way == "ladder")
				{
					int at = g.ladderAt;
					if(at < 0)
						for(int c : { 4, 2, 0, 6, 3, 5, 1, 7 })
						{
							int cx, cy;
							cellBeyond(spotDy[c] ? 0 : spotDx[c], spotDy[c], cx, cy);
							if(spotDx[c] && spotDy[c])
								cx = spotDx[c] > 0 ? x1 : x0;
							if(floorBeyond(cx, cy))
							{
								at = c;
								break;
							}
						}
					if(at < 0)
						at = 4;
					// At an edge the climber faces out over it; at a corner, out
					// over the port or starboard edge, near that corner.
					const int dx = spotDx[at], dy = spotDy[at];
					const AuPoint facing = dy ? AuPoint(0, dy, 0) : AuPoint(dx, 0, 0);
					int bx, by;
					cellBeyond(dy ? 0 : dx, dy, bx, by);
					if(dx && dy)
						bx = dx > 0 ? x1 : x0;
					if(!floorBeyond(bx, by))
						report.warnings << QString("The ladder at the %1 of %2 has no %3 beyond it to step off onto.")
								.arg(spotName[at]).arg(where).arg(up ? "roof to walk on" : "floor");
					const double toEdge = SHIPGEN_LADDER_TO_EDGE;
					const double px = dx ? (dx > 0 ? ox1 - (dy ? 1.2 : toEdge) : ox0 + (dy ? 1.2 : toEdge)) : ocx;
					const double py = dy ? (dy > 0 ? oy1 - toEdge : oy0 + toEdge) : ocy;
					const AuPoint bottom(px, py, bottomZ), top(px, py, topZ);
					AddLadderPath(*design, bottom, top, facing, doorId);
					if(!outside)
						AddLadderMesh(*design, bottom, top, facing, QString("%1 %2 to %3").arg(LadderGroupPrefix(), g.lower->group,
								g.upper->group), SHIPGEN_LADDER_TO_EDGE - .15);
					else if(up)
						// Up through the hull to its top; no handhold above it,
						// which would stand out of the hull.
						AddLadderMesh(*design, bottom, AuPoint(px, py, surface - .1), facing, "Frame",
								SHIPGEN_LADDER_TO_EDGE - .15, 0.0, true);
					else
					{
						// Down outside: a hull part (the game takes no mesh outside
						// the hull) stopping at the bottom of the hull, so the ship
						// is not set down on it; and the hull's margin taken away
						// round it, from the ground to the hull.
						if(topZ - .2 - hullBottom > 1.0)
							AddLadderMesh(*design, AuPoint(px, py, hullBottom), AuPoint(px, py, topZ - .2), facing, "Frame",
									SHIPGEN_LADDER_TO_EDGE - .15, 0.0, true);
						AuScHullVoid clear;
						clear.AddFaces(BoxFaces(AuPoint(px - 2.5, py - 2.5, ground - 1.0), AuPoint(px + 2.5, py + 2.5, surface + .3)));
						clear.SetGroupName("Hull Door");
						if(clear.IsValid())
							design->Parts().AddPart(clear);
						onTheGround << bottom;
					}
					if(options.walkPaths)
					{
						// Off at the top onto the floor beyond (not onto a roof:
						// nobody walks there by path), and on at the bottom from
						// the room under a ceiling door or between rooms.
						const QPointF beside = plan.CellCentre(bx, by);
						if(!up && g.upper && floorBeyond(bx, by))
						{
							const TriRef t(g.deck + 1, bx, by, 0);
							AddWalk(*design, WalkPoints(plan, RoomWalk(plan, g.upper->room, g.upper->anchor, t), uz0), paths);
							AddWalkOnce(*design, top, AuPoint(beside.x(), beside.y(), uz0), 0, paths);
						}
						if(g.lower)
						{
							const TriRef t(g.deck, (x0 + x1) / 2, (y0 + y1) / 2, 0);
							const QPointF in = plan.TriCentre(t);
							AddWalk(*design, WalkPoints(plan, RoomWalk(plan, g.lower->room, g.lower->anchor, t), lz0), paths);
							AddWalkOnce(*design, AuPoint(in.x(), in.y(), lz0), bottom, 0, paths);
						}
					}
					++report.ladders;
				}
				else if(g.way == "ramp" && !outside)
					report.warnings << QString("A ramp through %1 was left out: between two rooms the Stairs tool makes "
							"ramps.").arg(where);
				else if(g.way == "ramp")
				{
					// It meets the deck (the roof above, the room's floor below)
					// at one edge of the opening and runs away from it, across
					// the opening and on: down into the room under a ceiling,
					// down to the ground under a floor.
					int side = g.rampSide;
					if(side < 0)
						for(int k : { int(TRI_E), int(TRI_W), int(TRI_N), int(TRI_S) })
						{
							int cx, cy;
							cellBeyond(k == TRI_E ? 1 : k == TRI_W ? -1 : 0, k == TRI_N ? 1 : k == TRI_S ? -1 : 0, cx, cy);
							if(floorBeyond(cx, cy))
							{
								side = k;
								break;
							}
						}
					if(side < 0)
						side = TRI_E;
					const AuPoint dir(side == TRI_E ? 1 : side == TRI_W ? -1 : 0, side == TRI_N ? 1 : side == TRI_S ? -1 : 0, 0);
					const bool alongX = side == TRI_E || side == TRI_W;
					const double edge = side == TRI_E ? ox1 + inset : side == TRI_W ? ox0 - inset : side == TRI_N ? oy1 + inset : oy0 - inset;
					const AuPoint topPoint = alongX ? AuPoint(edge, ocy, topZ) : AuPoint(ocx, edge, topZ);
					const double rise = topZ - (up ? lz0 : hullBottom - SHIPGEN_RAMP_BELOW_HULL);
					const double rpr = SHIPGEN_RAMP_RUN_PER_RISE, run = rise * rpr;
					const double width = (alongX ? oy1 - oy0 : ox1 - ox0);
					const AuPoint foot = topPoint - dir * run + AuPoint(0, 0, -rise);
					int cx, cy;
					cellBeyond(dir.x, dir.y, cx, cy);
					if(!floorBeyond(cx, cy))
						report.warnings << QString("The ramp of %1 meets no %2 at its %3 edge.").arg(where)
								.arg(up ? "roof to walk on" : "floor").arg(sideName(side));
					// Headroom: where it passes under the ceiling (or the hull) beyond
					// the opening, someone on it needs 6 ft over them.
					const double length = alongX ? ox1 - ox0 + 2 * inset : oy1 - oy0 + 2 * inset;
					const double thick = up ? surface - lz1 : uz0 - surface;
					if(length < (6.0 + thick) * rpr)
						report.warnings << QString("The ramp of %1 runs under the %2 beyond the opening with too little "
								"headroom: make the opening %3 cells long towards the %4.").arg(where).arg(up ? "ceiling" : "hull")
								.arg(int(ceil((6.0 + thick) * rpr / s))).arg(sideName(side));
					if(rise < .5 || !AddStairFlight(*design, foot, dir, width, run, rise, up ? room->group : QString("Walkway"),
							true, !up))
					{
						report.warnings << QString("The engine did not accept the ramp of %1.").arg(where);
						continue;
					}
					if(!up)
					{
						// Under the ship the hull's margin is taken away over it,
						// up to the hull (through the hull, the door's own opening).
						const AuPoint p0 = foot - dir * .5, p1 = topPoint;
						AuPoint vmn = p0.Min(p1), vmx = p0.Max(p1);
						if(alongX)
						{
							vmn.y = ocy - width / 2 - .5;
							vmx.y = ocy + width / 2 + .5;
						}
						else
						{
							vmn.x = ocx - width / 2 - .5;
							vmx.x = ocx + width / 2 + .5;
						}
						vmn.z = foot.z - 1.0;
						vmx.z = surface + .3;
						AuScHullVoid clear;
						clear.AddFaces(BoxFaces(vmn, vmx));
						clear.SetGroupName("Hull Door");
						if(clear.IsValid())
							design->Parts().AddPart(clear);
						onTheGround << foot;
					}
					else
					{
						// Into the room: its foot has to be on the room's floor.
						// (A little up the ramp from its very end, in cells from the grid's corner.)
						const QPointF f = (QPointF(foot.x + dir.x * .5, foot.y + dir.y * .5) - plan.Corner(0, 0)) / s;
						if(plan.RoomAtPoint(g.deck, f.x(), f.y()) != room->room)
							report.warnings << QString("The foot of the ramp of %1 is not on the room's floor.").arg(where);
					}
					if(options.walkPaths)
					{
						AddWalkOnce(*design, foot, topPoint, doorId, paths);
						const QPointF beside = plan.CellCentre(cx, cy);
						if(!up && g.upper && floorBeyond(cx, cy))
						{
							const TriRef t(g.deck + 1, cx, cy, 0);
							AddWalk(*design, WalkPoints(plan, RoomWalk(plan, g.upper->room, g.upper->anchor, t), uz0), paths);
							AddWalkOnce(*design, topPoint, AuPoint(beside.x(), beside.y(), uz0), 0, paths);
						}
					}
					++report.ramps;
				}
			}
		}
	}

	// The ladders: a shaft through the floor between the two rooms, and a
	// ladder path up it. Under a door in the floor, the shaft and the path
	// are only there while it is open, and the door is the opening.
	for(const PlanLadder& ladder : plan.ladders)
	{
		const DeckRoom* lower = deckRoomOf(TriRef(ladder.deck, ladder.cx, ladder.cy, 0));
		const DeckRoom* upper = deckRoomOf(TriRef(ladder.deck + 1, ladder.cx, ladder.cy, 0));
		if(!lower || !upper)
			continue;
		double lz0, lz1, uz0, uz1;
		RoomHeights(plan, ladder.deck, lz0, lz1);
		RoomHeights(plan, ladder.deck + 1, uz0, uz1);
		const QPointF lo = plan.Corner(ladder.cx, ladder.cy), hi = plan.Corner(ladder.cx + 1, ladder.cy + 1);
		const double inset = qMin(0.5, s / 4);
		quint16 shaftVoid = 0, shaftMesh = 0;
		const AuPoint mn(lo.x() + inset, lo.y() + inset, lz1 - 1.0), mx(hi.x() - inset, hi.y() - inset, uz0 + 1.0);
		// Under a door in the floor, the door's own doorway (there while it is
		// open) is the way through, and no shaft is needed.
		const quint16 hatchDoor = hatchDoorAt.value(hatchKey(ladder.deck, ladder.cx, ladder.cy), 0);
		if(!hatchDoor && !AddShaft(*design, QString("%1 %2 to %3").arg(LadderGroupPrefix(), lower->group, upper->group), mn, mx, shaftVoid))
		{
			report.warnings << QString("The engine did not accept the ladder from '%1'.").arg(lower->group);
			continue;
		}
		Q_UNUSED(shaftMesh);
		// In a zero-G shaft the ladder's void has no gravity either: where two
		// voids overlap, either may answer for gravity.
		if(shaftVoid && IsZeroGRoomType(lower->type) && IsZeroGRoomType(upper->type))
			SetVoidGravity(*design, shaftVoid, G_Zero);
		auto hasLadder = [&plan](int deck, int cx, int cy) {
			for(const PlanLadder& other : plan.ladders)
				if(other.deck == deck && other.cx == cx && other.cy == cy)
					return true;
			return false;
		};
		// Where to step off at the top: a triangle of the upper room beside
		// the hole.
		auto besideOf = [&](const PlanLadder& l, TriRef& t0) {
			const DeckRoom* up = deckRoomOf(TriRef(l.deck + 1, l.cx, l.cy, 0));
			for(int k = 0; k < 4; ++k)
				for(int e = 0; e < 3; ++e)
				{
					const TriRef t = plan.Across(TriRef(l.deck + 1, l.cx, l.cy, k), e);
					if((t.cx == l.cx && t.cy == l.cy) || !up || plan.Room(t) != up->room || hasLadder(l.deck, t.cx, t.cy))
						continue;
					t0 = t;
					return true;
				}
			return false;
		};
		TriRef beside(ladder.deck + 1, ladder.cx, ladder.cy, 0);
		const bool found = besideOf(ladder, beside);
		const QPointF cellMid = plan.CellCentre(ladder.cx, ladder.cy);
		// The ladder stands at the edge of the hole on that side, the climber
		// facing the floor they step onto, so that they let go within reach
		// of it: off the top, forward onto the floor. In the middle of the
		// hole, they dropped back down it (the game's crew, and crew-check).
		// Ladders stacked in one cell all stand where the lowest one does, so
		// the climb goes straight on.
		PlanLadder lowest = ladder;
		while(hasLadder(lowest.deck - 1, lowest.cx, lowest.cy))
			--lowest.deck;
		TriRef side(lowest.deck + 1, lowest.cx, lowest.cy, 0);
		AuPoint facing(1, 0, 0);
		if(besideOf(lowest, side))
		{
			const QPointF d = plan.TriCentre(side) - cellMid;
			facing = fabs(d.x()) >= fabs(d.y()) ? AuPoint(d.x() > 0 ? 1 : -1, 0, 0) : AuPoint(0, d.y() > 0 ? 1 : -1, 0);
		}
		const double toEdge = qMax(0.0, s / 2 - inset - SHIPGEN_LADDER_TO_EDGE);
		const QPointF c = cellMid + QPointF(facing.x, facing.y) * toEdge;
		AddLadderPath(*design, AuPoint(c.x(), c.y(), lz0), AuPoint(c.x(), c.y(), uz0), facing, hatchDoor);
		// So that it can be seen: the opening through the ceiling and the
		// floor (unless a door is there), and a ladder.
		const QString ladderGroup = QString("%1 %2 to %3").arg(LadderGroupPrefix(), lower->group, upper->group);
		if(!hatchDoor && !CutLadderOpening(*design, mn, mx, lower->meshId, upper->meshId))
			report.warnings << QString("The opening for the ladder from '%1' could not be cut.").arg(lower->group);
		AddLadderMesh(*design, AuPoint(c.x(), c.y(), lz0), AuPoint(c.x(), c.y(), uz0), facing, ladderGroup,
				SHIPGEN_LADDER_TO_EDGE - .15);
		if(options.walkPaths)
		{
			// Onto the ladder from the floor, unless there is a hole in the floor
			// here for the ladder from the deck below; that one's way off is
			// the way on to this one too.
			if(!hasLadder(ladder.deck - 1, ladder.cx, ladder.cy))
			{
				// From the triangle of the cell furthest from the ladder, so that
				// the last stretch is long enough to be a path at all.
				TriRef on(ladder.deck, ladder.cx, ladder.cy, 0);
				double farthest = -1;
				for(int k = 0; k < 4; ++k)
				{
					const QPointF d = plan.TriCentre(TriRef(ladder.deck, ladder.cx, ladder.cy, k)) - c;
					if(QPointF::dotProduct(d, d) > farthest)
					{
						farthest = QPointF::dotProduct(d, d);
						on = TriRef(ladder.deck, ladder.cx, ladder.cy, k);
					}
				}
				AddWalk(*design, WalkPoints(plan, RoomWalk(plan, lower->room, lower->anchor, on), lz0), paths);
				const QPointF t0 = plan.TriCentre(on);
				AddWalkOnce(*design, AuPoint(t0.x(), t0.y(), lz0), AuPoint(c.x(), c.y(), lz0), 0, paths);
			}
			// Off at the top: onto the upper floor from the top of the ladder,
			// 3.25 ft above that floor, as the game's own Scout and BasicDesign
			// do. No level ladder on over the floor: the game turns a climber's
			// "up" along the way a ladder runs, so on a level stretch the
			// player's view was thrown on its side and they fell off (the
			// user's door test, 2026-11-06). The game's own level ladders are
			// crawlways, facing up or down.
			AddWalk(*design, WalkPoints(plan, RoomWalk(plan, upper->room, upper->anchor, beside), uz0), paths);
			const QPointF off = plan.TriCentre(beside);
			AddWalkOnce(*design, AuPoint(c.x(), c.y(), uz0), AuPoint(off.x(), off.y(), uz0), 0, paths);
		}
		++report.ladders;
	}

	// The stairs: like a ladder, an opening through the ceiling below and the
	// floor above with a void through it, but over the whole run, with a
	// sloped barrier to walk on and steps to see (as in the user's aircraft
	// factory), a walk path up it (which the factory's lacks), and a rail
	// round the opening on the deck above.
	for(const PlanStair& stair : plan.stairs)
	{
		if(plan.StairOutdoor(stair))
			continue;		// Built with the walkways (AddWalkways).
		const int n = plan.StairCells(stair);
		const int lanes = qMax(1, stair.width);
		// The walk goes up the middle lane.
		int x0, y0, xl, yl;
		plan.StairCell(stair, 0, x0, y0, (lanes - 1) / 2);
		plan.StairCell(stair, n, xl, yl, (lanes - 1) / 2);
		const DeckRoom* lower = deckRoomOf(TriRef(stair.deck, x0, y0, 0));
		const DeckRoom* upper = deckRoomOf(TriRef(stair.deck + 1, xl, yl, 0));
		QString why;
		if(!plan.StairFits(stair, &why) || !lower || !upper)
		{
			report.warnings << QString("The %1 on deck %2 at cell %3, %4 was left out: %5").arg(stair.IsRamp() ? "ramp" : "stairs")
					.arg(stair.deck + 1).arg(stair.cx).arg(stair.cy).arg(why.isEmpty() ? QString("it is not in a room.") : why);
			continue;
		}
		double lz0, lz1, uz0, uz1;
		RoomHeights(plan, stair.deck, lz0, lz1);
		RoomHeights(plan, stair.deck + 1, uz0, uz1);
		const AuPoint dir(stair.side == TRI_E ? 1 : stair.side == TRI_W ? -1 : 0,
				stair.side == TRI_N ? 1 : stair.side == TRI_S ? -1 : 0, 0);
		const bool alongX = stair.side == TRI_E || stair.side == TRI_W;
		const double run = n * s, rise = uz0 - lz0, inset = qMin(0.5, s / 4), width = lanes * s;
		// The middle of the run's back edge, where it starts, between the
		// first lane and the last.
		int xa, ya, xb, yb;
		plan.StairCell(stair, 0, xa, ya, 0);
		plan.StairCell(stair, 0, xb, yb, lanes - 1);
		const QPointF c0 = (plan.CellCentre(xa, ya) + plan.CellCentre(xb, yb)) / 2;
		const AuPoint foot(c0.x() - dir.x * s / 2, c0.y() - dir.y * s / 2, lz0);
		const AuPoint top = foot + dir * run;
		// The opening: over the run, the width of the lanes less an inset,
		// from an inset in from the foot to the edge of the landing.
		AuPoint a = foot + dir * inset, b = foot + dir * run;
		if(alongX)
		{
			a.y -= width / 2 - inset;
			b.y += width / 2 - inset;
		}
		else
		{
			a.x -= width / 2 - inset;
			b.x += width / 2 - inset;
		}
		a.z = lz1 - 1.0;
		b.z = uz0 + 1.0;
		const AuPoint mn = a.Min(b), mx = a.Max(b);
		const QString what = stair.IsRamp() ? "ramp" : "stairs";
		const QString group = QString("%1 (%2) %3 to %4").arg(LadderGroupPrefix(), what, lower->group, upper->group);
		quint16 shaftVoid = 0;
		if(!AddShaft(*design, group, mn, mx, shaftVoid))
		{
			report.warnings << QString("The engine did not accept the %1 from '%2'.").arg(what, lower->group);
			continue;
		}
		if(!CutLadderOpening(*design, mn, mx, lower->meshId, upper->meshId))
			report.warnings << QString("The opening for the %1 from '%2' could not be cut.").arg(what, lower->group);
		if(!AddStairFlight(*design, foot, dir, width - 2 * inset, run, rise, group, stair.IsRamp()))
			report.warnings << QString("The engine did not accept the %1 from '%2'.")
					.arg(stair.IsRamp() ? "slope of the ramp" : "steps of the stairs", lower->group);
		// The rail round the opening on the deck above: along both sides and
		// across the foot end; the landing end is the way off.
		{
			const double r = .2;		// Just outside the opening.
			AuPoint p0(mn.x - r, mn.y - r, uz0), p1(mx.x + r, mn.y - r, uz0), p2(mx.x + r, mx.y + r, uz0), p3(mn.x - r, mx.y + r, uz0);
			QList<QPair<AuPoint, AuPoint> > sides;
			sides << qMakePair(p0, p1) << qMakePair(p1, p2) << qMakePair(p2, p3) << qMakePair(p3, p0);
			for(const QPair<AuPoint, AuPoint>& side : sides)
			{
				// Skip the side at the landing: the one whose middle is furthest along 'dir'.
				const AuPoint middle = (side.first + side.second) / 2.0;
				const AuPoint centre = (mn + mx) / 2.0;
				const double along = (middle - centre).Dot(dir);
				const double half = alongX ? (mx.x - mn.x) / 2 : (mx.y - mn.y) / 2;
				if(along > half * .5)
					continue;
				AddRail(*design, side.first, side.second, group);
			}
		}
		if(options.walkPaths)
		{
			// Up from the room below to the foot, up the slope, and on to the
			// landing and the room above.
			const int back = (stair.side + 2) % 4;
			const TriRef start(stair.deck, x0, y0, back), landing(stair.deck + 1, xl, yl, back);
			const QList<TriRef> walkDown = RoomWalk(plan, lower->room, lower->anchor, start);
			const QList<TriRef> walkUp = RoomWalk(plan, upper->room, upper->anchor, landing);
			if(walkDown.isEmpty() || walkUp.isEmpty())
				report.warnings << QString("The crew path up the %1 from '%2' to '%3' could not be joined to the room %4; "
						"the crew may not be able to use it.").arg(what, lower->group, upper->group)
						.arg(walkDown.isEmpty() ? "below" : "above");
			AddWalk(*design, WalkPoints(plan, walkDown, lz0), paths);
			AddWalk(*design, WalkPoints(plan, walkUp, uz0), paths);
			const QPointF sc = plan.TriCentre(start), lc = plan.TriCentre(landing);
			const AuPoint bottom(sc.x(), sc.y(), lz0), up(top.x, top.y, uz0), off(lc.x(), lc.y(), uz0);
			AddWalkOnce(*design, bottom, up, 0, paths);
			AddWalkOnce(*design, up, off, 0, paths);
		}
		++report.stairs;
	}
	// The crew of the game walk stairs less surely since OpenShores 2.0.9 (the
	// user, 2026-12-12: they mostly make it, but not always).
	if(report.stairs > 0)
		report.warnings << QString("%1 stair(s): the game's crew find stairs harder to walk than they did (since "
								   "OpenShores 2.0.9). They usually make it, but not always: a ladder is surer where the crew "
								   "must get through, such as between their stations, quarters and the engines.")
						   .arg(report.stairs);

	// Doors take precedence: window frames that reach into a doorway (a
	// window on the wall beside a door, its tunnel lining running past it)
	// are cut away there.
	if(const int cleared = ClearDoorways(*design))
		report.notes << QString("Window frames were cut out of %1 doorway(s), where they ran through them.").arg(cleared);

	// Frames and linings stop at the hull: where the hull curves in over a
	// door, a window or a ceiling window (a fighter's canopy), their corners
	// reached out of it (the F-22 test, 2026-11-08).
	{
		int stuck = 0;
		if(const int moved = PullFramesInside(design->Parts(), .05, &stuck))
			report.notes << QString("%1 corner(s) of frames and linings were moved back inside the hull.").arg(moved);
		if(stuck)
			report.warnings << QString("%1 corner(s) of frames and linings are outside the hull and could not be moved in.").arg(stuck);
	}

	// The looks the plan asks for. Every texture takes a slot of the ship's one
	// palette: the slot that already has it, or one nothing uses.
	{
		AuDesignTex palette[SCTEXI_Count];
		design->TexturePalette(palette);
		QSet<int> busy;
		busy << SCTEXI_Material << 0 << 1 << 2 << 5;
		// The textured colours' slots (filled last, ApplyPlanTexturePaint).
		QSet<int> paintSlots;
		for(const PlanPaint& p : plan.palette)
			if(p.slot >= 0)
				paintSlots << p.slot;
		busy += paintSlots;
		for(AuScParts::const_iterator it = design->Parts().constBegin(); it != design->Parts().constEnd(); ++it)
		{
			if(!it.value())
				continue;
			AuScFaceList faces;
			it.value()->Faces(faces);
			for(const AuScFace* f : faces)
				busy << int(f->TextureIndex());
		}
		bool changedPalette = false, full = false;
		auto slotFor = [&](int texture) {
			if(texture < 0)
				return -1;
			for(int i = 0; i < SCTEXI_Count; ++i)
				if(i != SCTEXI_Material && !paintSlots.contains(i) && int(palette[i].TexLibId()) == texture)
				{
					busy << i;
					return i;
				}
			for(int i = 0; i < SCTEXI_Count; ++i)
				if(!busy.contains(i))
				{
					palette[i].SetTexLibId(quint16(texture));
					busy << i;
					changedPalette = true;
					return i;
				}
			full = true;
			return -1;
		};
		// An interior style's image for a surface (#25): one slot per style
		// and surface, shared by every room in it.
		QHash<QString, int> styleSlots;
		QMap<QString, int> styleRooms;
		auto styleSlot = [&](const InteriorStyle& style, int surface) {
			const char* names[3] = { "wall", "floor", "ceiling" };
			const QString name = QString("interior-%1-%2.png").arg(style.key, names[surface]);
			if(styleSlots.contains(name))
				return styleSlots.value(name);
			int slot = -1;
			for(int i = 0; i < SCTEXI_Count && slot < 0; ++i)
				if(!busy.contains(i))
					slot = i;
			if(slot < 0)
			{
				full = true;
				return -1;
			}
			busy << slot;
			const ProcTex& tex = surface == 0 ? style.wall : surface == 1 ? style.floor : style.ceiling;
			palette[slot].SetImage(name, MakeProcTex(tex, 256));
			changedPalette = true;
			styleSlots.insert(name, slot);
			return slot;
		};
		for(const DeckRoom& dr : deckRooms)
		{
			const PlanRoom& room = plan.rooms.at(dr.room);
			RoomLook look;
			// The room's own texture; else its own style; else the ship's
			// texture; else the ship's style.
			InteriorStyle style;
			const bool styled = !IsLiftRoomType(room.type) && FindInteriorStyle(RoomInteriorStyle(plan, room), style);
			const bool ownStyle = styled && !room.interiorStyle.isEmpty();
			auto pick = [&](int roomTex, int shipTex, int surface, double feet, double& lookFeet) {
				if(roomTex >= 0)
					return slotFor(roomTex);
				if(styled && (ownStyle || shipTex < 0))
				{
					lookFeet = feet;
					return styleSlot(style, surface);
				}
				return slotFor(shipTex);
			};
			look.wallSlot = pick(room.wallTex, plan.wallTex, 0, style.wallFeet, look.wallFeet);
			look.floorSlot = pick(room.floorTex, plan.floorTex, 1, style.floorFeet, look.floorFeet);
			look.ceilingSlot = pick(room.ceilingTex, plan.ceilingTex, 2, style.ceilingFeet, look.ceilingFeet);
			if(styled)
				++styleRooms[style.key];
			const QColor c = room.colour;
			look.wallTint = QColor(c.red() + (255 - c.red()) * 6 / 10, c.green() + (255 - c.green()) * 6 / 10,
					c.blue() + (255 - c.blue()) * 6 / 10);
			RestyleRoom(*design, dr.meshId, look);
		}
		for(const QPair<quint16, int>& door : texturedDoors)
		{
			const int slot = slotFor(door.second);
			if(slot >= 0)
				RestyleDoor(design->Parts().value(door.first), slot);
		}
		// Every other door shows a picture of its kind (the user, 2026-11-30:
		// metal doors by default, hull doors unlike room doors, one cell unlike
		// wider, hatches by their shape), all from one image in one slot;
		// doorTexture -2 keeps the plain tinted look.
		if(plan.doorTex == -1)
		{
			QSet<quint16> own;
			for(const QPair<quint16, int>& door : texturedDoors)
				own << door.first;
			QList<quint16> doors;
			for(AuScParts::const_iterator it = design->Parts().constBegin(); it != design->Parts().constEnd(); ++it)
				if(dynamic_cast<const AuScDoor*>(it.value()) && !own.contains(it.key()))
					doors << it.key();
			if(!doors.isEmpty())
			{
				int slot = -1;
				for(int i = 0; i < SCTEXI_Count && slot < 0; ++i)
					if(!busy.contains(i))
						slot = i;
				if(slot < 0)
					full = true;
				else
				{
					busy << slot;
					// In the plan's interior style's colours, when it has one.
					InteriorStyle style;
					if(FindInteriorStyle(plan.interiorStyle, style))
						palette[slot].SetImage(QString("doors-%1.png").arg(style.key), MakeDoorPictures(style.doors));
					else
						palette[slot].SetImage(DoorPictureImageName(), MakeDoorPictures());
					changedPalette = true;
					int kinds[DOORPIC_Count] = { 0 };
					for(quint16 id : doors)
					{
						AuScPart* part = design->Parts().value(id);
						const int which = StyleDoorPicture(part, slot, part->IsHullDoor());
						if(which >= 0)
							++kinds[which];
					}
					QStringList what;
					const char* names[] = { "between rooms", "through the hull", "wide between rooms",
											"wide through the hull", "round hatches", "long hatches" };
					for(int k = 0; k < DOORPIC_Edge; ++k)
						if(kinds[k])
							what << QString("%1 %2").arg(kinds[k]).arg(names[k]);
					if(!what.isEmpty())
						report.notes << QString("Door pictures (texture slot %1): %2.").arg(slot).arg(what.join(", "));
				}
			}
		}
		for(auto it = styleRooms.constBegin(); it != styleRooms.constEnd(); ++it)
		{
			QStringList inSlots;
			for(const char* surface : { "wall", "floor", "ceiling" })
			{
				const QString name = QString("interior-%1-%2.png").arg(it.key(), surface);
				if(styleSlots.contains(name))
					inSlots << QString("%1s %2").arg(surface).arg(styleSlots.value(name));
			}
			report.notes << QString("Interior style %1: %2 room(s) on a deck%3.").arg(it.key()).arg(it.value())
					.arg(inSlots.isEmpty() ? QString(" (each with textures of its own)") : QString(", texture slots: ") + inSlots.join(", "));
		}
		if(changedPalette)
			design->SetTexturePalette(palette);
		if(full)
			report.warnings << "A ship's palette holds 15 textures, and the rooms and doors ask for more: "
					"the rest keep their usual look.";
		ClearWindowGlass(*design);
	}

	// Doors that start open: the state the blueprint is saved in is the one
	// the door has when it is built. An automatic door closes again as soon
	// as nobody is near it, so one that starts open is a standard door, which
	// stays as it is left (hull doors are never automatic).
	for(quint16 id : openDoors)
		if(AuScDoor* door = dynamic_cast<AuScDoor*>(design->Parts().value(id)))
		{
			door->SetDoorProperties(Qt::Unchecked, Qt::PartiallyChecked, Qt::PartiallyChecked, Qt::PartiallyChecked, Qt::PartiallyChecked);
			door->AddState(AuScDoor::Open);
			door->SetState(AuScDoor::Open);
		}

	// Openings with no door, shields and shield doors (PlanDoor::kind). An
	// opening: the door taken away, its doorway and the walk through it
	// there for good. A shield: the same with a pane of light in it, which
	// blocks nobody. A shield door: a door with the look of one.
	{
		int opened = 0, shields = 0, shieldDoors = 0;
		const float opacity = float(plan.shieldOpacity);
		for(const SpecialDoor& sd : specialDoors)
		{
			if(sd.kind == "shieldDoor")
			{
				if(AuScPart* door = design->Parts().value(sd.door))
				{
					StyleShieldDoor(door, plan.shieldColour, opacity);
					++shieldDoors;
				}
				continue;
			}
			AuPoint mn, mx;
			if(!OpenForGood(*design, sd.door, mn, mx))
			{
				report.warnings << QString("The door of '%1' could not be made %2; it stays a door.")
						.arg(sd.group, sd.kind == "open" ? "an opening" : "a shield");
				continue;
			}
			++opened;
			if(sd.kind == "shield" && AddShieldPane(*design, sd.paneMn, sd.paneMx, plan.shieldColour, opacity, "Shield"))
				++shields;
		}
		if(opened || shieldDoors)
			report.notes << QString("Openings with no door: %1 (%2 with a shield in them); shield doors: %3. People walk "
					"through an opening or a shield; a wide one in the hull takes vehicles, as a bay door does.")
					.arg(opened).arg(shields).arg(shieldDoors);
		report.openings = opened;
		report.shields = shields;
		report.shieldDoors = shieldDoors;
	}

	// The turbolifts: each car becomes the game's lift part (AuScLift), with
	// its car mesh and its void as states, and a stop for each deck it has a
	// door on: the car moved up to that deck. Each of those doors is named
	// for its stop, which makes it a lift door. (The game would link the stops
	// for the crew, AuScLift::Finalize, if the walk path through each door
	// ended inside the car: it stops short of it, and the crew take the ladders.)
	{
		QSet<QString> stopNames;
		QList<quint16> cars;
		for(const DeckRoom& dr : deckRooms)
			if(dr.lift && !cars.contains(dr.meshId))
				cars << dr.meshId;
		for(quint16 car : cars)
		{
			const DeckRoom* base = 0;
			for(const DeckRoom& dr : deckRooms)
				if(dr.lift && dr.meshId == car && (!base || dr.liftDz < base->liftDz))
					base = &dr;
			const QString label = plan.rooms.at(base->room).label;
			// The stops, lowest first; on a deck with several doors the first
			// names the stop, and all of them open on it.
			QMap<double, QString> stops;		// How far up -> name.
			QMap<double, QList<quint16> > stopDoors;
			for(auto it = liftDoors.constBegin(); it != liftDoors.constEnd(); ++it)
			{
				const DeckRoom* at = it.value().first;
				if(at->meshId != car)
					continue;
				if(!stops.contains(at->liftDz))
				{
					// The room the door leads to (the user, 2026-12-28).
					QString name = it.value().second;
					if(stopNames.contains(name))
						name = QString("%1, deck %2").arg(it.value().second).arg(at->deck + 1);
					if(stopNames.contains(name))
						name = QString("%1 (%2)").arg(name, label);
					for(int n = 2; stopNames.contains(name); ++n)
						name = QString("%1, deck %2 (%3)").arg(it.value().second).arg(at->deck + 1).arg(n);
					stopNames << name;
					stops.insert(at->liftDz, name);
				}
				stopDoors[at->liftDz] << it.key();
			}
			if(stops.isEmpty())
			{
				report.warnings << QString("The turbolift '%1' has no doors, so it stays an empty room.").arg(label);
				continue;
			}
			if(stops.size() < 2)
				report.warnings << QString("The turbolift '%1' has a door on one deck only; it goes nowhere.").arg(label);
			// At each stop, the car (taller than the deck, perhaps) has to be
			// inside the hull and clear of the other rooms.
			{
				double bz0, bz1;
				RoomHeights(plan, base->deck, bz0, bz1);
				const double carH = plan.rooms.at(base->room).carFeet > 0 ? plan.rooms.at(base->room).carFeet : bz1 - bz0;
				QStringList bad;
				for(auto it = stops.constBegin(); it != stops.constEnd(); ++it)
				{
					const double top = bz0 + it.key() + carH;
					const int d0 = int(floor((bz0 + it.key() - plan.DeckFloor(0)) / plan.deckFeet + .01));
					for(int e = d0; plan.DeckFloor(0) + e * plan.deckFeet < top - .6; ++e)
					{
						bool fits = e < plan.Decks();
						for(int cy = 0; cy < plan.Depth() && fits; ++cy)
							for(int cx = 0; cx < plan.Width() && fits; ++cx)
								for(int k = 0; k < 4 && fits; ++k)
								{
									if(plan.Room(TriRef(base->deck, cx, cy, k)) != base->room)
										continue;
									const TriRef t(e, cx, cy, k);
									fits = plan.Hull(t) && (plan.Room(t) < 0 || plan.Room(t) == base->room);
								}
						if(!fits)
						{
							bad << QString("at '%1' on deck %2").arg(it.value()).arg(e + 1);
							break;
						}
					}
				}
				if(!bad.isEmpty())
					report.warnings << QString("The car of turbolift '%1' (%2 ft high) leaves the hull or runs into another room %3. "
							"Draw the lift's cells (and the hull) up to the car's top.").arg(label).arg(carH, 0, 'f', 1).arg(bad.join(", "));
			}
			AuScFaceList carFaces, voidFaces;
			if(AuScPart* mesh = design->Parts().value(car))
				mesh->Faces(carFaces);
			if(AuScPart* v = design->Parts().value(base->voidId))
				v->Faces(voidFaces);
			AuScLift lift;
			lift.SetGravity(plan.IsBuilding() ? G_Natural : G_Artificial, AuPoint(0, 0, 1));
			lift.AddFaces(carFaces);			// The Car state.
			lift.SetState(AuScLift::RoomVoid);
			lift.AddFaces(voidFaces);
			lift.SetState(AuScLift::Car);
			for(auto it = stops.constBegin(); it != stops.constEnd(); ++it)
			{
				lift.AddStop(it.value());
				AuMatrix4x4 up;
				up.Translate(AuPoint(0, 0, it.key()));
				lift.m_Stops[it.value()] = up;
			}
			lift.SetStop(stops.first());
			lift.SetGroupName(label);		// For its lighting and air (the engine asks for one).
			if(carFaces.isEmpty() || voidFaces.isEmpty() || !lift.IsValid())
			{
				report.warnings << QString("The engine did not accept the turbolift '%1'.").arg(label);
				continue;
			}
			AuScParts deleted;
			design->Parts().DeletePart(car, deleted);
			design->Parts().DeletePart(base->voidId, deleted);
			if(!design->Parts().AddPart(lift))
			{
				report.warnings << QString("The engine did not accept the turbolift '%1'.").arg(label);
				continue;
			}
			for(auto it = stopDoors.constBegin(); it != stopDoors.constEnd(); ++it)
				for(quint16 doorId : it.value())
					if(AuScPart* door = design->Parts().value(doorId))
						door->SetStopName(stops.value(it.key()));
			++report.lifts;
			report.liftStops += stops.size();
		}
	}

	// Paths drawn by hand (Crew page): from triangle middle to triangle
	// middle on the room's floor, where the automatic paths meet too.
	for(const PlanPath& path : plan.paths)
	{
		double z0, z1;
		RoomHeights(plan, path.deck, z0, z1);
		const QPointF a = plan.TriCentre(TriRef(path.deck, path.ax, path.ay, path.ak));
		const QPointF b = plan.TriCentre(TriRef(path.deck, path.bx, path.by, path.bk));
		AddWalkOnce(*design, AuPoint(a.x(), a.y(), z0), AuPoint(b.x(), b.y(), z0), 0, paths);
		++report.handPaths;
	}

	// Can the crew get about? Everything that walks is one network of paths
	// that meet end to end; a piece cut off from the rest strands whoever is in it.
	if(options.walkPaths || !plan.paths.isEmpty())
	{
		QHash<QString, QString> parent;
		std::function<QString(const QString&)> root = [&](const QString& k) {
			QString at = k;
			while(parent.value(at, at) != at)
				at = parent.value(at);
			return at;
		};
		auto key = [](const AuPoint& p) { return QString("%1,%2,%3").arg(p.x, 0, 'f', 1).arg(p.y, 0, 'f', 1).arg(p.z, 0, 'f', 1); };
		for(AuScParts::const_iterator it = design->Parts().constBegin(); it != design->Parts().constEnd(); ++it)
		{
			if(!it.value() || (it.value()->Type() != AuScPart::Part_PathWalk && it.value()->Type() != AuScPart::Part_PathLadder))
				continue;
			const AuScPathSeg& seg = it.value()->PathSegment(0);
			const QString ka = key(seg.Loc1()), kb = key(seg.Loc2());
			if(!parent.contains(ka))
				parent[ka] = ka;
			if(!parent.contains(kb))
				parent[kb] = kb;
			const QString a = root(ka), b = root(kb);
			if(a != b)
				parent[a] = b;
		}
		// A lift joins the paths through all its doors.
		for(const QList<AuPoint>& ends : liftEnds)
			for(int i = 1; i < ends.size(); ++i)
			{
				const QString ka = key(ends.at(0)), kb = key(ends.at(i));
				if(!parent.contains(ka) || !parent.contains(kb))
					continue;
				const QString a = root(ka), b = root(kb);
				if(a != b)
					parent[a] = b;
			}
		QMap<QString, QStringList> pieces;
		for(const DeckRoom& dr : deckRooms)
		{
			if(IsOpenToDeckBelowType(dr.type) || dr.lift)
				continue;
			double z0, z1;
			RoomHeights(plan, dr.deck, z0, z1);
			const QPointF c = plan.TriCentre(dr.anchor);
			const QString k = key(AuPoint(c.x(), c.y(), z0));
			if(parent.contains(k))
				pieces[root(k)] << dr.group;
		}
		if(pieces.size() > 1)
		{
			QStringList parts;
			for(const QStringList& rooms : pieces)
				parts << rooms.join(", ");
			report.warnings << QString("The crew cannot walk between all the rooms: %1 separate parts (%2). "
					"Join them with a door, a ladder or stairs.").arg(pieces.size()).arg(parts.join(" / "));
		}
		report.walkAreas = pieces.size();

		// All of it at the height of someone standing on the floor, as a ladder
		// has to be (see SHIPGEN_LADDER_HOLD). The game sends people to the path
		// point nearest to where they are going: with the walks on the floor and
		// the ladders above it, that was too often the top of a ladder, where
		// they let go over the hole and fell back down it.
		for(AuScParts::iterator it = design->Parts().begin(); it != design->Parts().end(); ++it)
		{
			AuScPath* path = dynamic_cast<AuScPath*>(it.value());
			if(!path)
				continue;
			const AuScPathSeg seg = path->PathSegment(0);
			auto raised = [&onTheGround](AuPoint p) {
				for(const AuPoint& ground : onTheGround)
					if(p.FuzzyEquals(ground))
						return p;
				p.z += SHIPGEN_LADDER_HOLD;
				return p;
			};
			path->MakePath(raised(seg.Loc1()), raised(seg.Loc2()));
		}
	}

	// Vehicle parking spots: the game's flat icons on the floor of the room,
	// a little above it as in the working designs (the Atlantis' hold).
	for(const PlanParking& spot : plan.parking)
	{
		// A building's spots outside (on the ground or a roof) are put in
		// once it stands on the ground (FinishPlanBuilding).
		if(plan.IsBuilding() && OutdoorSpot(plan, spot))
			continue;
		if(!plan.ParkingFits(spot))
		{
			report.warnings << QString("A parking spot on deck %1 does not lie on the floor of one room.").arg(spot.deck + 1);
			continue;
		}
		double z0, z1;
		RoomHeights(plan, spot.deck, z0, z1);
		const QPointF c = plan.Corner(spot.cx, spot.cy);
		if(spot.spacecraft)
		{
			// A landing spot is far bigger than most ships: say so when the
			// square reaches past the hull of its deck and the deck below.
			const QPointF half = plan.ParkingSize(spot) / 2.0;
			int inside = 0, outside = 0;
			for(int cy = 0; cy < plan.Depth(); ++cy)
				for(int cx = 0; cx < plan.Width(); ++cx)
				{
					const QPointF m = plan.CellCentre(cx, cy);
					if(qAbs(m.x() - c.x()) > half.x() || qAbs(m.y() - c.y()) > half.y())
						continue;
					bool hull = false;
					for(int d = qMax(0, spot.deck - 1); d <= spot.deck && !hull; ++d)
						for(int k = 0; k < 4 && !hull; ++k)
							hull = plan.Hull(TriRef(d, cx, cy, k));
					++(hull ? inside : outside);
				}
			const double cellsAcross = 238. / plan.cellFeet;
			if(outside > 0 || inside < cellsAcross * cellsAcross * .9)
				report.warnings << QString("The spacecraft landing spot on deck %1 (238 ft square) reaches past the "
						"hull; a ship can only land on the part that has a deck under it.").arg(spot.deck + 1);
		}
		if(!VehicleKnown(spot, report))
			continue;
		AuScPart* part = AuScPart::Create(ParkingPartType(spot));
		AuScIcon* icon = dynamic_cast<AuScIcon*>(part);
		if(icon)
		{
			// The icon's long side is its own y; along the plan's x unless across.
			const double turn = MakeParkingIcon(*icon, spot, AuPoint(c.x(), c.y(), z0 + .3),
					ParkingTurn(spot), AuMatrix4x4());
			const DeckRoom* room = deckRoomOf(TriRef(spot.deck, qMin(spot.cx, plan.Width() - 1), qMin(spot.cy, plan.Depth() - 1), 0));
			if(room && !spot.spacecraft)
				icon->SetGroupName(room->group);
			if(AuScSpaceVehicleLauncher* launcher = dynamic_cast<AuScSpaceVehicleLauncher*>(icon))
				SetLauncherExit(*launcher, plan, spot, AuPoint(c.x(), c.y(), z0 + .3), report);
			const quint16 id = icon->IsValid() ? design->Parts().AddPart(*icon) : 0;
			if(id)
			{
				++report.parking;
				report.launchers += spot.launcher ? 1 : 0;
				report.recoveries += spot.recovery ? 1 : 0;
				if(!spot.vehicle.isEmpty())
				{
					VehicleSpotSave v;
					v.id = id;
					v.commodity = VehicleCommodity(spot.vehicle);
					// The ship is turned to the game's axes (fore +Y) after
					// this, a quarter turn: the game's own tool stores 0 for a
					// vehicle facing fore.
					v.rotation = turn + PI / 2;
					while(v.rotation > PI)
						v.rotation -= PI * 2;
					report.vehicleSpots << v;
				}
			}
		}
		delete part;
	}

	// A recovery runway brings space vehicles aboard onto a free space vehicle
	// spot (a rocket also onto a rocket spot): DaSc::RequestRecovery.
	{
		int runways = 0, spots = 0;
		for(const PlanParking& spot : plan.parking)
			if(!spot.skip)
			{
				runways += spot.recovery ? 1 : 0;
				spots += spot.vehicle.isEmpty() && !spot.launcher && !spot.recovery && (spot.space || spot.rocket) ? 1 : 0;
			}
		if(runways && !spots)
			report.warnings << QString("The recovery runway%1 bring%2 space fighters, transports and rockets aboard onto "
					"a free space vehicle spot, and there is none: place space vehicle parking.")
					.arg(runways == 1 ? "" : "s").arg(runways == 1 ? "s" : "");
	}

	// Emitters, from a hull triangle at mid-deck height (PlanEmitter).
	// A contrail emitter: on the hull's aftmost surface straight aft of it,
	// facing aft. A weapon emitter: the nearest point of the hull; set on the
	// fire control stations after the furnishing.
	QVector<AuPoint> weaponEmitters;
	QVector<int> weaponModules;		// The bay of each: the module its station runs.
	QVector<int> weaponBays;		// The station placed by hand each fires for (PlanEmitter::bay), or 0.
	int unlinkedWeapons = 0;		// Those with no such station: each gets a fire control station of its own.
	for(const PlanEmitter& e : plan.emitters)
	{
		const TriRef t(e.deck, e.cx, e.cy, e.k);
		const QPointF c = plan.TriCentre(t);
		const AuPoint from(c.x(), c.y(), plan.DeckFloor(e.deck) + plan.deckFeet / 2);
		if(e.marking)
		{
			if(AddHullMarking(*design, plan, hull.tris, e))
				++report.markings;
			else
				report.warnings << QString("The %1 on deck %2 found no hull to go on.")
						.arg(e.marking == 2 ? "empire name" : e.marking == 3 ? "ship name" : e.marking == 4
						? "captain's name" : "empire flag").arg(e.deck + 1);
			continue;
		}
		if(e.weapon)
		{
			AuPoint best = from;
			double bestD = 1e30;
			for(const AuScTri& tri : hull.tris)
			{
				const AuPoint q = ClosestOnTriangle(from, AuPoint(tri.V0()), AuPoint(tri.V1()), AuPoint(tri.V2()));
				const double d = (q - from).Dot(q - from);
				if(d < bestD)
				{
					bestD = d;
					best = q;
				}
			}
			weaponEmitters << best;
			const int st = plan.StationOfBay(e.bay);
			if(st >= 0 && !plan.stations.at(st).skip)
			{
				const int module = plan.stations.at(st).module;
				weaponModules << (module > 0 ? module : plan.fireControlModule);
				weaponBays << e.bay;
			}
			else
			{
				weaponModules << (e.module > 0 ? e.module : plan.fireControlModule);
				weaponBays << 0;
				++unlinkedWeapons;
			}
			continue;
		}
		if(AddContrailEmitter(*design, plan, hull.tris, e))
			++report.contrails;
		else
			report.warnings << QString("A contrail emitter on deck %1 has no hull aft of it.").arg(e.deck + 1);
	}

	// Walkways outdoors (#19), on the shaped hull.
	AddWalkways(*design, plan, hull.tris, report);
	AddPieces(*design, plan, hull.tris, report);

	// A building (building mode): it stands on the ground, centred on the
	// origin, and the building generator furnishes it from the plan's brief
	// in a building blueprint, leaving the drawn rooms as they are.
	if(plan.IsBuilding())
	{
		double buildingShift = 0;
		AuPoint buildingMove(0, 0, 0);
		AuDesign* building = FinishPlanBuilding(design, plan, deckRooms, weaponEmitters, weaponModules, weaponBays, report,
				&buildingShift, &buildingMove);
		if(building)
		{
			AuMatrix4x4 noTurn;
			noTurn.LoadIdentity();
			AddPlanTrim(*building, plan, deckRooms, noTurn, buildingMove, report);
			AddScreens(*building, plan, hull.tris, noTurn, buildingMove, report);
			AddPlanWayfinding(*building, plan, hull.tris, noTurn, buildingMove, report);
			AddPlanLights(*building, plan, noTurn, buildingMove, report);
			if(plan.windowLining)
				report.windowLining = SealWindowLeaks(*building, report.notes, report.canopyRooms);
			ApplyPlanTexturePaint(*building, plan, buildingShift, report);
			ApplyPlanDecals(*building, plan, report);
		}
		return building;
	}

	// Everything so far was laid out in plan space. Turn it to the game's
	// axes before the furnishing, because the engine's hull volume, which
	// the system volumes are worked out from, depends on the orientation.
	TurnToGameAxes(*design);
	// Moved, where needed, so that the origin is inside the hull. This comes
	// before the hull is measured: the engine measures its volume on a grid
	// from the origin (the Omega: 17,817 cubic meters, 18,320 moved), and the
	// FTL drive and the capacitor are sized by it. What is still in plan
	// space (the room boxes and the weapon emitters) gets the same move.
	AuPoint originShift = OriginShift(*design);
	const bool shifted = originShift.x != 0 || originShift.y != 0 || originShift.z != 0;
	if(shifted)
	{
		AuMatrix4x4 move;
		move.LoadIdentity();
		move.Translate(originShift);
		design->Parts().Transform(move);
		report.notes << QString("The design was moved %1 ft so that its origin is inside the hull, as the game "
								"needs (the hull did not reach it%2).")
								.arg(QString::number(originShift.Length(), 'f', 1))
								.arg(originShift.z < 0 ? ": it begins above the floor of the lowest deck, which may be empty"
									: originShift.z > 0 ? ": it is all below the origin" : " from the side");
	}
	// Then onto the best place on the game's volume grid, if the plan asks;
	// everything still in plan space gets this move too.
	report.moved = originShift;
	if(plan.volumeGrid)
	{
		quint32 before = 0, after = 0;
		const AuPoint fit = FitVolumeGrid(*design, before, after);
		if(fit.y != 0 || fit.z != 0)
		{
			originShift = originShift + fit;
			report.moved = originShift;
			report.volumeShiftY = fit.y;
			report.volumeShiftZ = fit.z;
			report.notes << QString("Volume grid: the design was moved %1 ft fore and aft and %2 ft up and down, where "
					"the game counts %3 cubic meters of hull instead of %4 (it counts whole-meter grid points inside "
					"the hull).").arg(fit.y, 0, 'f', 2).arg(fit.z, 0, 'f', 2).arg(after).arg(before);
		}
		else if(before)
			report.notes << QString("Volume grid: the hull already sits where the game counts the most of it (%1 cubic "
					"meters).").arg(before);
	}
	if(!AnalyseHull(*design, layout, analysis, error))
		report.warnings << QString("The turned hull could not be measured: %1").arg(error);
	report.hullVolumeM3 = analysis.volumeM3;

	// Stations, berths, panels and the system volumes, by the template.
	if(options.furnish)
	{
		Brief brief;
		brief.name = plan.name;
		ApplyTemplate(brief, plan.templateKey);
		brief.ftlDrive = plan.station ? QString("none") : plan.ftlDrive;
		brief.maneuverDrive = plan.maneuverDrive;
		brief.handModules = plan.handModules;
		// Stations left out, and with them what they run (the generator
		// fits no shields without a shield station and no weapon bay
		// without fire control).
		for(int i = brief.stations.size() - 1; i >= 0; --i)
			if(plan.leaveOut.contains(brief.stations.at(i).type))
				brief.stations.removeAt(i);
		if(plan.leaveOut.contains("shield"))
			brief.modules.shields = 0;
		brief.berths.troop += report.turretParts.size();		// The gunners sleep somewhere too.
		QList<PlacedRoom> placed;
		for(const DeckRoom& dr : deckRooms)
		{
			if(dr.lift)
				continue;
			if(!dr.hasBox)
			{
				report.notes << QString("'%1' has no whole cell, so nothing was put in it.").arg(dr.group);
				continue;
			}
			// No stations or berths where there is no floor to stand on.
			if(IsZeroGRoomType(dr.type) || IsOpenToDeckBelowType(dr.type))
				continue;
			PlacedRoom pr;
			pr.type = dr.type;
			pr.label = dr.group;
			pr.min = dr.boxMin;
			pr.max = dr.boxMax;
			TurnBox(pr.min, pr.max);
			pr.min = pr.min + originShift;
			pr.max = pr.max + originShift;
			pr.voidId = dr.voidId;
			pr.meshId = dr.meshId;
			pr.volumeM3 = (dr.boxMax.x - dr.boxMin.x) * (dr.boxMax.y - dr.boxMin.y) * (dr.boxMax.z - dr.boxMin.z) * 0.0283168466;
			placed << pr;
		}
		// A room that is for a station gets it, whatever the template says:
		// each sick bay its medic (surgery) station, each transporter room its
		// transporter (the user, 2026-11-06), even when the station is left
		// out of the template's list: drawing the room asks for it. The game
		// takes one transporter per room void.
		for(const QPair<QString, QString>& own : { qMakePair(QString("medic"), QString("Sick Bay")),
				qMakePair(QString("transporter"), QString("Transporter Room")) })
		{
			int rooms = 0, have = 0;
			for(const PlacedRoom& pr : placed)
				rooms += pr.type.compare(own.second, Qt::CaseInsensitive) == 0 ? 1 : 0;
			for(const StationSpec& st : brief.stations)
				if(st.type == own.first && st.roomType.compare(own.second, Qt::CaseInsensitive) == 0)
					have += st.count;
			if(rooms > have)
				brief.stations << StationSpec(own.first, rooms - have, own.second);
		}
		// A weapon bay for each weapon emitter: as many fire control stations
		// as emitters, each running its emitter's bay (the user, 2026-11-06).
		if(!plan.leaveOut.contains("firecontrol"))
		{
			int have = 0;
			QString where = "Weapon Bay";
			for(const StationSpec& st : brief.stations)
				if(st.type == "firecontrol")
				{
					have += st.count;
					if(!st.roomType.isEmpty())
						where = st.roomType;
				}
			if(unlinkedWeapons > have)
				brief.stations << StationSpec("firecontrol", unlinkedWeapons - have, where);
		}
		// Desks stay out of the way of doors, ladders and stairs.
		layout.bridgeStyle = plan.StationStyle();
		{
			bool known = false;
			for(const QPair<int, QString>& choice : FireControlModules())
				known = known || choice.first == plan.fireControlModule;
			if(known)
				layout.fireControlModule = plan.fireControlModule;
			else
				report.warnings << QString("Fire control module %1 is not one a station can run; it has an Energy Weapon Bay instead.").arg(plan.fireControlModule);
		}
		layout.deskStanding = plan.deskStanding;
		layout.consoleHolo = plan.consoleHolo;
		layout.placeStatusDisplays = plan.statusDisplays;
		layout.deskTopFeet = plan.DeskTopFeet();
		// The desks in the ship's own colours.
		if(!plan.palette.isEmpty())
		{
			layout.deskPaint = plan.palette.first().colour;
			layout.deskSeatPaint = plan.palette.last().colour;
		}
		{
			auto keepClear = [&](int deck, int x0, int y0, int x1, int y1) {
				if(deck < 0 || deck >= plan.Decks())
					return;
				double z0, z1;
				RoomHeights(plan, deck, z0, z1);
				const QPointF a = plan.Corner(x0, y0), b = plan.Corner(x1 + 1, y1 + 1);
				AuPoint mn(qMin(a.x(), b.x()) - s / 2, qMin(a.y(), b.y()) - s / 2, z0);
				AuPoint mx(qMax(a.x(), b.x()) + s / 2, qMax(a.y(), b.y()) + s / 2, z1);
				TurnBox(mn, mx);
				layout.stationKeepOut << qMakePair(mn + originShift, mx + originShift);
			};
			for(const PlanDoor& door : plan.doors)
				keepClear(door.deck, door.cx, door.cy, door.cx, door.cy);
			// The holograms, with a way round them.
			for(const PlanHolo& h : plan.holos)
			{
				double z0, z1;
				RoomHeights(plan, h.deck, z0, z1);
				const QPointF at = plan.CellPointToWorld(h.x, h.y);
				const double r = h.size / 2 + 1.0;
				AuPoint mn(at.x() - r, at.y() - r, z0), mx(at.x() + r, at.y() + r, z1);
				TurnBox(mn, mx);
				layout.stationKeepOut << qMakePair(mn + originShift, mx + originShift);
			}
			for(const PlanLadder& ladder : plan.ladders)
			{
				keepClear(ladder.deck, ladder.cx, ladder.cy, ladder.cx, ladder.cy);
				keepClear(ladder.deck + 1, ladder.cx, ladder.cy, ladder.cx, ladder.cy);
			}
			for(const PlanStair& stair : plan.stairs)
			{
				int xa, ya, xb, yb;
				plan.StairCell(stair, 0, xa, ya, 0);
				plan.StairCell(stair, plan.StairCells(stair), xb, yb, qMax(1, stair.width) - 1);
				for(int deck : { stair.deck, stair.deck + 1 })
					keepClear(deck, qMin(xa, xb), qMin(ya, yb), qMax(xa, xb), qMax(ya, yb));
			}
		}
		// What was placed by hand on the Crew page, turned and moved as the rest.
		{
			const AuMatrix4x4 turn = QuarterTurnToFore();
			auto toDesign = [&](int deck, double x, double y) {
				double z0, z1;
				RoomHeights(plan, deck, z0, z1);
				const QPointF w = plan.CellPointToWorld(x, y);
				return turn.Project(AuPoint(w.x(), w.y(), z0)) + originShift;
			};
			auto roomLabel = [&](int deck, double x, double y) {
				const int r = plan.RoomAtPoint(deck, x, y);
				const int at = deckRoomIndex.value(qint64(r) * 1000 + deck, -1);
				return at >= 0 ? deckRooms.at(at).group : QString();
			};
			// A plan heading is from fore (+x) towards port; the blueprint's
			// fore is +Y, and a chair's facing is from +Y the same way round.
			auto facing = [](double yawDegrees) { return yawDegrees * M_PI / 180.0; };
			for(const PlanStation& st : plan.stations)
			{
				LayoutOptions::FixedStation f;
				f.type = st.type;
				f.floor = toDesign(st.deck, st.x, st.y) + AuPoint(0, 0, plan.RaisedFeet(st));
				f.facing = facing(st.yaw);
				f.seat = st.seat;
				f.module = st.module;
				f.bay = st.bay;
				f.volume = st.volume;
				f.room = roomLabel(st.deck, st.x, st.y);
				layout.fixedStations << f;
			}
			for(const PlanBerth& b : plan.berths)
			{
				LayoutOptions::FixedBerth f;
				f.kind = b.kind;
				f.floor = toDesign(b.deck, b.x, b.y);
				f.facing = facing(b.yaw);
				layout.fixedBerths << f;
			}
			for(const PlanPad& pad : plan.pads)
				layout.fixedPads[roomLabel(pad.deck, pad.x, pad.y)] << toDesign(pad.deck, pad.x, pad.y);
			layout.autoStations = plan.autoStations;
			layout.placeBerths = plan.autoBerths;
			layout.autoPads = plan.autoPads;
			layout.placeSystems = !plan.buildLeaveOut.contains("systems");
			report.handStations = plan.stations.size();
			report.handBerths = plan.berths.size();
			report.handPads = plan.pads.size();
		}
		const LayoutResult furnished = FurnishRooms(*design, brief, analysis, layout, placed);
		report.stations = furnished.stationsPlaced;
		// The weapon emitters, turned to the game's axes like the rest, one
		// to each fire control station and console. A station placed by hand
		// with its own weapon bay keeps it (the Tarpan's six energy bays were
		// turned ballistic by their emitters' older choice): an emitter goes
		// first to a station that runs its bay already, then to one whose bay
		// was not chosen by hand (which takes the emitter's), and only then
		// to a hand-chosen one of another bay, which is a warning.
		if(!weaponEmitters.isEmpty())
		{
			const AuMatrix4x4 turn = QuarterTurnToFore();
			QVector<AuPoint> at;
			for(const AuPoint& p : weaponEmitters)
				at << turn.Project(p) + originShift;
			AssignWeaponEmitters(design->Parts(), at, weaponModules, weaponBays, furnished.bayParts,
					furnished.handModuleParts, report);
		}
		SeatGunners(*design, furnished.gunnerParts, report);
		report.berths = furnished.berthsPlaced;
		report.stationParts = furnished.fixedStationParts;
		report.notes << furnished.warnings;
	}

	if(!report.turrets && !report.turretParts.isEmpty())
		SeatGunners(*design, QList<quint16>(), report);			// Built without its crew.
	if(report.turrets)
	{
		report.turretFields = TurretFields(plan, hull.tris);
		int n = 0;
		for(const TurretField& f : report.turretFields)
			report.notes << QString("Turret %1 (deck %2, %3) %4.").arg(++n).arg(plan.pieces.at(f.piece).deck + 1)
					.arg(f.under ? "underneath" : "on top", f.Text());
		// A gun lower than the hull holds a landed ship up, off its ramps.
		double bottom = 1e30;
		for(const AuScTri& t : hull.tris)
			bottom = qMin(bottom, qMin(double(t.V0().z), qMin(double(t.V1().z), double(t.V2().z))));
		if(report.ramps)
			for(const TurretField& f : report.turretFields)
				if(f.under && f.at.z - f.size * .5 < bottom)
					report.warnings << QString("The turret under deck %1 hangs lower than the hull: where the ship lands, its ramps may not "
							"reach the ground.").arg(plan.pieces.at(f.piece).deck + 1);
	}

	// Console desks in a style with controls round the screen (#10): the
	// pictures of every style are one image in one slot, which no face and no
	// textured colour of the plan uses.
	auto freeSlot = [&]() { return FreeTextureSlot(*design, plan); };
	if(SetConsolePictureSlot(*design, -1))
	{
		AuDesignTex palette[SCTEXI_Count];
		design->TexturePalette(palette);
		const int slot = freeSlot();
		if(slot < 0)
			report.warnings << "Every texture slot is in use, so the console desks show the material texture where "
					"their controls would be.";
		else
		{
			palette[slot].SetImage(ConsolePictureImageName(), MakeConsolePictures(FindConsoleStyle(plan.StationStyle()).picture));
			design->SetTexturePalette(palette);
			const int desks = SetConsolePictureSlot(*design, slot);
			report.notes << QString("Console pictures (texture slot %1): %2 desk(s).").arg(slot).arg(desks);
		}
	}

	// Wayfinding (#29): signs and deck plans by the lifts, ladders and stairs.
	AddPlanTrim(*design, plan, deckRooms, QuarterTurnToFore(), originShift, report);
	AddPlanWayfinding(*design, plan, hull.tris, QuarterTurnToFore(), originShift, report);
	AddPlanLights(*design, plan, QuarterTurnToFore(), originShift, report);

	// The cuts for doors and windows add faces to the hull.
	report.hullFaces = 0;
	for(AuScParts::const_iterator it = design->Parts().constBegin(); it != design->Parts().constEnd(); ++it)
		if(it.value() && it.value()->IsHullMesh())
		{
			AuScFaceList faces;
			it.value()->Faces(faces);
			report.hullFaces += faces.size();
		}

	// A closed cockpit: nothing in the way ahead, and no look into the craft.
	if(!plan.canopyOpen)
		for(const QString& room : report.closedCanopies)
		{
			const CockpitShell shell = CloseCockpit(*design, room, plan.PilotEye());
			if(shell.glass || shell.ledge || shell.bulkhead)
				report.notes << QString("Closed cockpit '%1': %2 more hull faces ahead of the pilot are glass; a ledge from the "
						"walls out to the hull (%3 faces) and a bulkhead behind the seat (%4).").arg(room).arg(shell.glass)
						.arg(shell.ledge).arg(shell.bulkhead);
		}

	// The hull's inside, seen through the windows, covered (the game does
	// not draw it, and the sky shows through).
	if(plan.windowLining)
	{
		// In a closed cockpit also what the pilot sees from the seat, and
		// someone rather shorter or taller.
		QHash<QString, QList<AuPoint> > eyes;
		if(report.canopies && !plan.canopyOpen)
			for(double off : { -.8, 0.0, .8 })
				for(const StationView& v : CheckStationViews(design->Parts(), qMax(.8, plan.PilotEye() + off)))
					eyes[v.group] << v.eye;
		report.windowLining = SealWindowLeaks(*design, report.notes, report.canopyRooms, eyes);
	}

	// Decals, last, so that they lie on the finished hull.
	ApplyPlanTexturePaint(*design, plan, originShift.z, report);
	report.panelLineFaces = AddPanelLines(*design, plan, originShift.z, report);
	ApplyPlanDecals(*design, plan, report);

	// The game's outlines of each part (what stops people walking, the hull's
	// 2 ft bigger than it) are saved in the blueprint, and the game keeps the
	// saved ones, building only those that are missing. They are built afresh
	// here, when every part is in place and turned to the game's axes, so
	// that none is left from partway through the build.
	design->Parts().RefreshObstructionsCache();
	// Then walking room round the hull, where those outlines would stop
	// people short of it (Experimental).
	if(options.hullClearance)
	{
		int blocked = 0, cleared = 0;
		if(const int boxes = AddHullClearance(*design, 1.0, 7.0, &blocked, &cleared))
			report.notes << QString("Walking room round the hull: %1 sq ft of the %2 sq ft the game would block at ground level "
					"was opened up (%3 hull void boxes).").arg(cleared).arg(blocked).arg(boxes);
	}

	CompressPlanTextures(*design, plan, report);
	WarnNearSizeLimit(*design, plan, report);

	if(options.walkPaths)
	{
		const QStringList cut = CutOffRooms(*design);
		if(!cut.isEmpty())
			report.warnings << QString("The crew cannot walk to %1 from the rest of the ship: no door, ladder or stairs joins "
					"%2 to it, and the game's crew do not ride turbo lifts. Join each deck by ladders or stairs as well "
					"(`shipgen path-check` lists the separate parts).").arg(cut.size() > 8 ? cut.mid(0, 8).join(", ")
					+ QString(" and %1 more").arg(cut.size() - 8) : cut.join(", ")).arg(cut.size() == 1 ? "it" : "them");
	}

	// A fighter's pilot has to see out: what the helm (and a captain's
	// chair) sees from the seat (`shipgen view-check` for the whole of it).
	if(plan.IsFighter())
	{
		QStringList sees;
		for(double eye : { 1.2, 1.6, 2.0, 2.4, 2.8, 3.2, 3.6, 4.0, 4.4 })
			for(const StationView& v : CheckStationViews(design->Parts(), eye))
				if(v.type.contains("Helm") && v.SeesAhead())
				{
					sees << QString::number(eye);
					break;
				}
		if(!sees.isEmpty())
			report.notes << QString("The pilot sees out ahead with eyes from %1 to %2 ft above the seat (tried from 1.2 to "
					"4.4 ft); the plan's own eye height is %3 ft.").arg(sees.first(), sees.last()).arg(plan.PilotEye());
	}
	if(plan.IsFighter())
		for(const StationView& v : CheckStationViews(design->Parts(), plan.PilotEye()))
		{
			const ViewSector* ahead = v.Sector("ahead");
			if(!ahead || !ahead->rays)
				continue;
			if(!v.SeesAhead())
				report.warnings << QString("The %1 sees out ahead only %2 % of the way (glass %3 %); a canopy over the "
						"cockpit and on over the nose (ceiling window tool, Canopy) lets the pilot see out, and with Canopy "
						"inside: Open all round nothing of the craft is in the way.")
						.arg(v.type).arg(ahead->Percent(ahead->SeesOut())).arg(ahead->Percent(ahead->glass));
			else
				report.notes << QString("The %1 sees out ahead %2 % of the way, %3 % through glass.")
						.arg(v.type).arg(ahead->Percent(ahead->SeesOut())).arg(ahead->Percent(ahead->glass));
		}
	for(const StickOut& st : AuditStickOut(design->Parts()))
		report.warnings << QString("%1%2 reaches up to %3 ft out of the hull (%4 of its %5 corners); `shipgen audit` "
				"says where.").arg(st.type).arg(st.group.isEmpty() ? QString() : QString(" of '%1'").arg(st.group))
				.arg(st.worst, 0, 'f', 1).arg(st.outside).arg(st.corners);

	ValidateDesign(*design, report.errors, report.engineWarnings);
	// Why an FTL drive falls short, which the game does not say: at the
	// quality the Stats page shows.
	{
		QStringList fine;
		report.warnings << FtlShortfalls(*design, plan.statsQuality, &fine);
		report.notes << fine;
	}
	if(!qgetenv("SHIPGEN_DEBUG").isEmpty())
	{
		QMap<AuPoint, float> contrails;
		design->ContrailEmitters(contrails);
		for(QMap<AuPoint, float>::const_iterator it = contrails.constBegin(); it != contrails.constEnd(); ++it)
			fprintf(stderr, "contrail at %.1f %.1f %.1f, %.1f ft across\n", it.key().x, it.key().y, it.key().z, it.value());
		for(AuScParts::const_iterator it = design->Parts().constBegin(); it != design->Parts().constEnd(); ++it)
			if(it.value() && it.value()->Type() == AuScPart::Part_ConsoleFireControl)
			{
				const AuPoint e = it.value()->WeaponEmitLoc();
				fprintf(stderr, "weapon emitter at %.1f %.1f %.1f\n", e.x, e.y, e.z);
			}
	}
	if(design->HullVolume() > 0)
		report.hullVolumeM3 = design->HullVolume();		// The engine's own measure.
	// The game's limit on a ship's hull, told before the engine's own error.
	if(report.hullVolumeM3 > 0 && HullLimitStateOf(report.hullVolumeM3) != HullLimitState::Fine)
		report.warnings << HullLimitText(report.hullVolumeM3, 0, false, false);
	{
		AuPoint hullMin, hullMax;
		design->Parts().HullExtents(hullMin, hullMax);
		const QString freeze = PreviewFreezeText(HullBoxM3(hullMin, hullMax), report.hullVolumeM3);
		if(!freeze.isEmpty())
			report.warnings << freeze;
	}
	report.ok = report.errors.isEmpty();
	return design;
}

//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
// A plan from a 3D model.

// A triangle from three corners, with its face normal.
static AuScTri TriOf(const AuPoint& a, const AuPoint& b, const AuPoint& c)
{
	AuPoint n = (b - a).Cross(c - a);
	if(n.Length() > 1e-12)
		n.Unit();
	else
		n = AuPoint(0, 0, 1);
	return AuScTri(AuScPoint(a, 0.f, 0.f, n), AuScPoint(b, 0.f, 0.f, n), AuScPoint(c, 0.f, 0.f, n));
}

int RecommendedSlicesPerDeck(double deckFeet)
{
	// About one every 3 ft: three in a 10 ft deck. More only smooths the
	// judgement of a triangle; the deck itself stays one step of the hull.
	// Always an odd number: with an even one a deck the model fills half way
	// up has exactly half its heights inside, a tie with the default
	// 'threshold' of one half that tips either way.
	const int n = qMax(1, int(lround(deckFeet / 3.0)));
	return qBound(3, n % 2 ? n : n + 1, 9);
}

// A model fitted to the grid (PlanFromModelOptions::gridFit).
//
// Each deck's section of the model is drawn on a fine raster (an eighth of a
// cell), shrunk by the skin (the hull stands that far out from the drawn
// cells, so the hull's surface comes back to the model's), and its outline
// traced. Each outline is then straightened into a polygon whose corners are
// grid corners, the fewest that keep it within the tolerance of the outline
// (or as close as the grid allows where no corner is that close). The deck's
// cells become those whose middle is inside the polygons, and each side that
// the cells cannot draw exactly (not along the grid nor at 45 degrees)
// becomes a straight line (PlanLine) the hull is laid along.

// An outline, closed, in the plan's feet.
typedef QVector<QPointF> GridFitLoop;

namespace
{

// A grid corner the polygon of an outline may turn at: its distance to the
// outline and where along the outline that is closest.
struct GridFitCorner
{
	int		ix = 0, iy = 0;
	int		arc = 0;
	double	dist = 0;
};

// What fitting a deck gives.
struct GridFitDeck
{
	QVector<QVector<QPoint> >	polygons;		// Grid corners, the inside on the left (holes the other way).
	int							vanished = 0;	// Outlines too small to keep.
	double						worstGap = 0;	// Feet between a polygon and its outline at most.
};

}

// Squared distances along one row (Felzenszwalb and Huttenlocher's exact
// distance transform): 'f' is 0 where the distance is measured from and very
// big elsewhere.
static void SquaredDistanceRow(const double* f, int n, double* d, int* v, double* z)
{
	int k = 0;
	v[0] = 0;
	z[0] = -1e30;
	z[1] = 1e30;
	for(int q = 1; q < n; ++q)
	{
		double s = ((f[q] + double(q) * q) - (f[v[k]] + double(v[k]) * v[k])) / (2.0 * q - 2.0 * v[k]);
		while(s <= z[k])
		{
			--k;
			s = ((f[q] + double(q) * q) - (f[v[k]] + double(v[k]) * v[k])) / (2.0 * q - 2.0 * v[k]);
		}
		++k;
		v[k] = q;
		z[k] = s;
		z[k + 1] = 1e30;
	}
	k = 0;
	for(int q = 0; q < n; ++q)
	{
		while(z[k + 1] < q)
			++k;
		d[q] = double(q - v[k]) * (q - v[k]) + f[v[k]];
	}
}

// Shrinks a raster ('nx' by 'ny', true inside) by 'r' squares: a square
// stays inside when no outside square's middle is within r and a half of
// its own (the half: to the edge between them). The raster's own edge is
// outside.
static QVector<double> SquaredDistances(const QVector<char>& in, int nx, int ny, bool edgeCounts);

static void ErodeRaster(QVector<char>& in, int nx, int ny, double r)
{
	if(r <= 0)
		return;
	QVector<char> out(nx * ny);
	for(int i = 0; i < nx * ny; ++i)
		out[i] = !in[i];
	const QVector<double> dist = SquaredDistances(out, nx, ny, true);
	const double keep = (r + 0.5) * (r + 0.5);
	for(int i = 0; i < nx * ny; ++i)
		if(in[i] && dist[i] < keep)
			in[i] = 0;
}

// The squared distance (in squares) from each square's middle to the nearest
// square that is set; with 'edgeCounts' the raster's edge counts as set just
// beyond it.
static QVector<double> SquaredDistances(const QVector<char>& set, int nx, int ny, bool edgeCounts)
{
	const double big = 1e20;
	const int n = qMax(nx, ny) + 2;
	QVector<double> f(n), d(n), z(n + 1), dist(nx * ny);
	QVector<int> v(n);
	// Down the columns, then along the rows; the raster's edge counts as an
	// outside square just beyond it.
	for(int i = 0; i < nx; ++i)
	{
		f[0] = edgeCounts ? 0 : big;
		for(int j = 0; j < ny; ++j)
			f[j + 1] = set[j * nx + i] ? 0 : big;
		f[ny + 1] = f[0];
		SquaredDistanceRow(f.constData(), ny + 2, d.data(), v.data(), z.data());
		for(int j = 0; j < ny; ++j)
			dist[j * nx + i] = d[j + 1];
	}
	for(int j = 0; j < ny; ++j)
	{
		f[0] = edgeCounts ? 0 : big;
		for(int i = 0; i < nx; ++i)
			f[i + 1] = dist[j * nx + i];
		f[nx + 1] = f[0];
		SquaredDistanceRow(f.constData(), nx + 2, d.data(), v.data(), z.data());
		for(int i = 0; i < nx; ++i)
			dist[j * nx + i] = d[i + 1];
	}
	return dist;
}

// The outlines of the inside of a raster ('nx' by 'ny' squares of 'step'
// from 'origin'), each closed, the inside on the left: outer outlines turn
// anticlockwise, holes clockwise. Squares touching only at a corner are one
// piece. The squares' staircase is smoothed (the middles of its steps,
// averaged over a few), so that the outline is the shape the raster was
// taken from, within a fraction of a square.
static QVector<GridFitLoop> TraceRaster(const QVector<char>& in, int nx, int ny, const QPointF& origin, double step)
{
	auto inside = [&](int i, int j) { return i >= 0 && j >= 0 && i < nx && j < ny && in[j * nx + i]; };
	// Every edge between a square inside and one outside, from a corner
	// (vertex index) in one of four ways (0 +x, 1 +y, 2 -x, 3 -y).
	const int vx = nx + 1;
	struct Edge { int from; int way; };
	QVector<Edge> edges;
	QHash<int, QVector<int> > leaving;
	auto add = [&](int i, int j, int way) {
		leaving[j * vx + i] << edges.size();
		edges << Edge{ j * vx + i, way };
	};
	for(int j = 0; j < ny; ++j)
		for(int i = 0; i < nx; ++i)
		{
			if(!in[j * nx + i])
				continue;
			if(!inside(i, j - 1))
				add(i, j, 0);
			if(!inside(i + 1, j))
				add(i + 1, j, 1);
			if(!inside(i, j + 1))
				add(i + 1, j + 1, 2);
			if(!inside(i - 1, j))
				add(i, j + 1, 3);
		}
	static const int dx[4] = { 1, 0, -1, 0 }, dy[4] = { 0, 1, 0, -1 };
	QVector<char> used(edges.size(), 0);
	QVector<GridFitLoop> loops;
	for(int first = 0; first < edges.size(); ++first)
	{
		if(used[first])
			continue;
		QVector<QPoint> corners;
		int e = first;
		while(e >= 0 && !used[e])
		{
			used[e] = 1;
			const int i = edges[e].from % vx, j = edges[e].from / vx, way = edges[e].way;
			corners << QPoint(i, j);
			const int to = (j + dy[way]) * vx + i + dx[way];
			// Where two squares meet only at this corner, the right turn
			// keeps them one piece.
			int next = -1;
			for(int turn : { 3, 0, 1 })
			{
				for(int c : leaving.value(to))
					if(!used[c] && edges[c].way == (way + turn) % 4)
					{
						next = c;
						break;
					}
				if(next >= 0)
					break;
			}
			e = next;
		}
		if(corners.size() < 4)
			continue;
		// The middles of the steps, then each averaged with two either side.
		const int n = corners.size();
		QVector<QPointF> mid(n);
		for(int k = 0; k < n; ++k)
		{
			const QPoint& a = corners[k];
			const QPoint& b = corners[(k + 1) % n];
			mid[k] = QPointF(origin.x() + (a.x() + b.x()) * 0.5 * step, origin.y() + (a.y() + b.y()) * 0.5 * step);
		}
		GridFitLoop loop(n);
		const int w = n >= 12 ? 2 : 0;
		for(int k = 0; k < n; ++k)
		{
			QPointF sum(0, 0);
			for(int o = -w; o <= w; ++o)
				sum += mid[(k + o + n) % n];
			loop[k] = sum / (2 * w + 1);
		}
		loops << loop;
	}
	return loops;
}

static double SignedArea(const GridFitLoop& loop)
{
	double a = 0;
	for(int k = 0; k < loop.size(); ++k)
	{
		const QPointF& p = loop[k];
		const QPointF& q = loop[(k + 1) % loop.size()];
		a += p.x() * q.y() - q.x() * p.y();
	}
	return a / 2;
}

static double PointSegmentDistance(const QPointF& p, const QPointF& a, const QPointF& b)
{
	const QPointF ab = b - a, ap = p - a;
	const double len2 = QPointF::dotProduct(ab, ab);
	const double t = len2 > 1e-12 ? qBound(0.0, QPointF::dotProduct(ap, ab) / len2, 1.0) : 0.0;
	const QPointF off = ap - ab * t;
	return sqrt(QPointF::dotProduct(off, off));
}

// Straightens one outline into a polygon of grid corners ('corner' gives a
// corner's place in feet; 'cell' is its spacing). The corners it may turn at
// are those within 'reach' of the outline, in order along it; of the ways
// round through them, the one with the fewest sides is taken (and of those
// the closest), each side keeping within 'tolerance' of the outline between
// its ends, or as close as the nearest grid corner where the grid has
// nothing closer. 'gap' gets the furthest the polygon strays.
static QVector<QPoint> FitOutline(const GridFitLoop& loop, const std::function<QPointF(int, int)>& corner,
		const QPointF& origin, double cell, double tolerance, double reach, double& gap)
{
	gap = 0;
	const int n = loop.size();
	// The corners near the outline.
	QHash<qint64, int> index;
	QVector<GridFitCorner> cands;
	for(int k = 0; k < n; ++k)
	{
		const QPointF& p = loop[k];
		const int i0 = int(floor((p.x() - reach - origin.x()) / cell)), i1 = int(ceil((p.x() + reach - origin.x()) / cell));
		const int j0 = int(floor((p.y() - reach - origin.y()) / cell)), j1 = int(ceil((p.y() + reach - origin.y()) / cell));
		for(int j = j0; j <= j1; ++j)
			for(int i = i0; i <= i1; ++i)
			{
				const QPointF c = corner(i, j) - p;
				const double d = sqrt(QPointF::dotProduct(c, c));
				if(d > reach)
					continue;
				const qint64 key = (qint64(j) << 32) ^ quint32(i);
				auto it = index.find(key);
				if(it == index.end())
				{
					index.insert(key, cands.size());
					GridFitCorner gc;
					gc.ix = i;
					gc.iy = j;
					gc.arc = k;
					gc.dist = d;
					cands << gc;
				}
				else if(d < cands[it.value()].dist)
				{
					cands[it.value()].dist = d;
					cands[it.value()].arc = k;
				}
			}
	}
	// How far a side may stray at each point of the outline: the tolerance,
	// or where no grid corner is that close within a cell along the outline,
	// as close as the nearest there. (Letting a side stray as far as its
	// ends did turned a box's sides, which lie between grid lines, into long
	// slants from a corner on one side of them to one on the other.)
	QVector<double> nearest(n), allowed(n);
	for(int k = 0; k < n; ++k)
	{
		const QPointF& p = loop[k];
		const QPointF c = corner(int(floor((p.x() - origin.x()) / cell + 0.5)), int(floor((p.y() - origin.y()) / cell + 0.5))) - p;
		nearest[k] = sqrt(QPointF::dotProduct(c, c));
	}
	double length = 0;
	for(int k = 1; k < n; ++k)
	{
		const QPointF d = loop[k] - loop[k - 1];
		length += sqrt(QPointF::dotProduct(d, d));
	}
	const int window = qMax(1, int(ceil(cell / qMax(1e-6, length / n))));
	for(int k = 0; k < n; ++k)
	{
		double best = nearest[k];
		for(int o = -window; o <= window; ++o)
			best = qMin(best, nearest[((k + o) % n + n) % n]);
		allowed[k] = qMax(tolerance, best) + cell * 0.02;
	}
	// Only corners as close as a side may be there can be its ends.
	{
		QVector<GridFitCorner> close;
		for(const GridFitCorner& c : cands)
			if(c.dist <= allowed[c.arc])
				close << c;
		cands = close;
	}
	const int m = cands.size();
	if(m < 3)
		return QVector<QPoint>();
	std::sort(cands.begin(), cands.end(), [](const GridFitCorner& a, const GridFitCorner& b) {
		return a.arc != b.arc ? a.arc < b.arc : a.dist < b.dist;
	});
	QVector<QPointF> at(m);
	for(int c = 0; c < m; ++c)
		at[c] = corner(cands[c].ix, cands[c].iy);

	const double mostAllowed = *std::max_element(allowed.constBegin(), allowed.constEnd());
	// From a start, the cheapest way round: dp over the corners in order.
	struct Way { double cost = 1e300; int from = -1; double gap = 0; };
	auto round = [&](int s, QVector<QPoint>& polygon, double& wayGap) {
		// The corners in order from s, and how far along the outline each is
		// (the start again at the end, a whole round on).
		QVector<int> node(m + 1);
		QVector<int> along(m + 1);
		for(int t = 0; t < m; ++t)
		{
			node[t] = (s + t) % m;
			along[t] = (cands[node[t]].arc - cands[s].arc + n) % n;
			if(t > 0 && along[t] < along[t - 1])
				along[t] = n;
		}
		node[m] = s;
		along[m] = n;
		QVector<Way> best(m + 1);
		best[0].cost = 0;
		for(int t = 0; t < m; ++t)
		{
			if(best[t].cost >= 1e299)
				continue;
			const QPointF a = at[node[t]];
			// Every point of the outline a side from here passes has to be
			// within the most a side may stray of the ray along it: a narrowing
			// range of directions. When none is left, no corner further on
			// can be reached.
			const double most = mostAllowed + 0.05;
			double lo = -1e9, hi = 1e9;
			bool any = false;
			int k = along[t];
			bool open = true;
			for(int u = t + 1; u <= m; ++u)
			{
				for(; k <= along[u] && open; ++k)
				{
					const QPointF d = loop[(cands[s].arc + k) % n] - a;
					const double len = sqrt(QPointF::dotProduct(d, d));
					if(len <= most)
						continue;
					double phi = atan2(d.y(), d.x());
					const double w = asin(most / len);
					if(any)
					{
						const double centre = (lo + hi) / 2;
						while(phi - centre > M_PI)
							phi -= 2 * M_PI;
						while(phi - centre < -M_PI)
							phi += 2 * M_PI;
						lo = qMax(lo, phi - w);
						hi = qMin(hi, phi + w);
					}
					else
					{
						lo = phi - w;
						hi = phi + w;
						any = true;
					}
					open = lo <= hi;
				}
				if(!open && u != t + 1)		// The next corner is always a way on (below).
					break;
				k = along[u];		// The next side's points start where this one's end.
				const QPointF b = at[node[u]];
				double worst = 0, squares = 0;
				bool fits = !(cands[node[u]].ix == cands[node[t]].ix && cands[node[u]].iy == cands[node[t]].iy) || u == m;
				for(int q = along[t]; q <= along[u] && fits; ++q)
				{
					const int k = (cands[s].arc + q) % n;
					const double dev = PointSegmentDistance(loop[k], a, b);
					worst = qMax(worst, dev);
					squares += dev * dev;
					fits = dev <= allowed[k] + 0.05;
				}
				// The next corner along is always a way on, however far the
				// outline strays from it, so that there is a way round.
				if(!fits && u != t + 1)
					continue;
				// A side costs one, and a little for how far it strays (an
				// eighth of a cell's worth of points at the tolerance costs
				// a twentieth).
				const double cost = best[t].cost + (fits ? 1.0 : 100.0) + 0.05 * squares / (tolerance * tolerance) / 8.0;
				if(cost < best[u].cost)
				{
					best[u].cost = cost;
					best[u].from = t;
					best[u].gap = qMax(best[t].gap, worst);
				}
			}
		}
		polygon.clear();
		for(int t = best[m].from; t > 0; t = best[t].from)
			polygon.prepend(QPoint(cands[node[t]].ix, cands[node[t]].iy));
		polygon.prepend(QPoint(cands[s].ix, cands[s].iy));
		wayGap = best[m].gap;
		return best[m].cost;
	};
	// A few starts round the outline, each at the corner closest to it there.
	QVector<int> starts;
	for(int q = 0; q < 4; ++q)
	{
		int pick = -1;
		for(int c = 0; c < m; ++c)
		{
			const int from = q * n / 4, to = (q + 1) * n / 4;
			if(cands[c].arc >= from && cands[c].arc < to && (pick < 0 || cands[c].dist < cands[pick].dist))
				pick = c;
		}
		if(pick >= 0)
			starts << pick;
	}
	QVector<QPoint> best;
	double bestCost = 1e300;
	for(int s : starts)
	{
		QVector<QPoint> polygon;
		double wayGap = 0;
		const double cost = round(s, polygon, wayGap);
		if(cost < bestCost)
		{
			bestCost = cost;
			best = polygon;
			gap = wayGap;
		}
	}
	// No corner twice in a row, and none in the middle of a straight side.
	for(bool changed = true; changed && best.size() >= 3; )
	{
		changed = false;
		for(int c = 0; c < best.size() && best.size() >= 3; ++c)
		{
			const QPoint p = best[(c + best.size() - 1) % best.size()], q = best[c], r = best[(c + 1) % best.size()];
			const qint64 cross = qint64(q.x() - p.x()) * (r.y() - q.y()) - qint64(q.y() - p.y()) * (r.x() - q.x());
			if(q == p || cross == 0)
			{
				best.remove(c);
				changed = true;
				--c;
			}
		}
	}
	if(best.size() < 3)
		best.clear();
	return best;
}

// Whether a point (in cells from the grid's corner 0, 0) is inside the
// polygons, counting crossings: holes are inside an even number.
static bool InsidePolygons(const QVector<QVector<QPoint> >& polygons, double x, double y)
{
	bool in = false;
	for(const QVector<QPoint>& poly : polygons)
		for(int c = 0, n = poly.size(); c < n; ++c)
		{
			const QPoint& a = poly[c];
			const QPoint& b = poly[(c + 1) % n];
			if((a.y() > y) != (b.y() > y) && x < a.x() + (b.x() - a.x()) * (y - a.y()) / double(b.y() - a.y()))
				in = !in;
		}
	return in;
}

// Fits the plan's hull to the model on the grid (see above): the cells of
// every deck are drawn again from the fitted polygons, and the plan's lines
// set. 'heights' are the heights in a deck (0 to 1) the model is looked at,
// and a point of a deck is in the section when the model is there at
// 'threshold' of them, as the importer judges a triangle. Returns false
// when stopped.
static bool GridFitPlan(TriPlan& plan, const std::function<bool(const AuPoint&)>& inModel,
		const QVector<double>& heights, double threshold, double tolerance,
		const std::function<bool(const QString&, int, int)>& step, QStringList& notes)
{
	const int W = plan.Width(), D = plan.Depth(), decks = plan.Decks();
	const double cell = plan.cellFeet;
	// The raster: an eighth of a cell, or a quarter on a big grid.
	const int per = qint64(W) * D * 64 > 4000000 ? 4 : 8;
	const double res = cell / per;
	const int nx = W * per, ny = D * per;
	const QPointF origin = plan.Corner(0, 0);
	// The section is shrunk by half the skin: the hull then stands out from
	// the model by about half the skin. Shrunk by the whole skin, parts a
	// little thicker than a cell were lost (the space elevator's struts: a
	// fifth of the surface more than a cell off), for a hull a foot closer
	// elsewhere.
	const double erode = qMax(0.0, plan.skinFeet) * 0.5;
	auto corner = [&plan](int i, int j) { return plan.Corner(i, j); };
	QVector<GridFitDeck> fitted(decks);
	for(int d = 0; d < decks; ++d)
	{
		if(!step(QString("Fitting deck %1 of %2 to the grid").arg(d + 1).arg(decks), d, decks))
			return false;
		// The section: where the model is at every height of the deck. The
		// angular hull slopes from a deck's outline to the next one's over the
		// narrower deck's height, so the outline belongs where the deck is
		// narrowest (its top where the model narrows upward, its bottom where
		// it widens); judged by the importer's vote instead, the hull stood
		// out at every deck's top and bottom (the ellipsoid: a third of a
		// cell further from the model on average). What the vote has beyond
		// that is kept where it is a part of the model of its own (below).
		QVector<char> in(nx * ny, 0), vote(nx * ny, 0);
		for(int j = 0; j < ny; ++j)
			for(int i = 0; i < nx; ++i)
			{
				const double x = origin.x() + (i + 0.5) * res, y = origin.y() + (j + 0.5) * res;
				int votes = 0;
				for(double h : heights)
					if(inModel(AuPoint(x, y, plan.DeckFloor(d) + plan.deckFeet * h)))
						++votes;
				vote[j * nx + i] = votes > 0 && votes >= threshold * heights.size();
				in[j * nx + i] = votes == heights.size();
			}
		{
			// The rest of the vote, piece by piece. A piece that lies along
			// the section, as wide as it is all round, is where the model
			// slopes within the deck, which the slopes between the decks
			// make up: it goes. A piece deeper than two cells for the length
			// it touches the section by (a spire, a strut, a plate, or one
			// that does not touch it at all) is part of the model the section
			// misses, and is kept whole. (Keeping every piece that reached
			// further than a slope does kept the rings round an ellipsoid's
			// top decks, and its hull stood out there as with the vote.)
			const double deep = cell * 2 / res;
			QVector<char> seen(nx * ny, 0);
			QVector<int> queue;
			// First, a piece of the vote less than half of which is in the
			// section at every height (a strut slanting through the deck,
			// whose own section moves across it) is taken as the vote has it.
			for(int start = 0; start < nx * ny; ++start)
			{
				if(!vote[start] || seen[start])
					continue;
				queue.clear();
				queue << start;
				seen[start] = 1;
				int held = 0;
				for(int q = 0; q < queue.size(); ++q)
				{
					const int at = queue[q], i = at % nx, j = at / nx;
					if(in[at])
						++held;
					const int next[4] = { i > 0 ? at - 1 : -1, i + 1 < nx ? at + 1 : -1, j > 0 ? at - nx : -1, j + 1 < ny ? at + nx : -1 };
					for(int n : next)
						if(n >= 0 && vote[n] && !seen[n])
						{
							seen[n] = 1;
							queue << n;
						}
				}
				if(held * 2 < queue.size())
					for(int at : queue)
						in[at] = 1;
			}
			seen.fill(0);
			for(int start = 0; start < nx * ny; ++start)
			{
				if(!vote[start] || in[start] || seen[start])
					continue;
				queue.clear();
				queue << start;
				seen[start] = 1;
				int touching = 0;
				for(int q = 0; q < queue.size(); ++q)
				{
					const int at = queue[q], i = at % nx, j = at / nx;
					const int next[4] = { i > 0 ? at - 1 : -1, i + 1 < nx ? at + 1 : -1, j > 0 ? at - nx : -1, j + 1 < ny ? at + nx : -1 };
					bool touches = false;
					for(int n : next)
					{
						if(n < 0)
							continue;
						touches = touches || in[n];
						if(vote[n] && !in[n] && !seen[n])
						{
							seen[n] = 1;
							queue << n;
						}
					}
					if(touches)
						++touching;
				}
				if(queue.size() > deep * touching)
					for(int at : queue)
						in[at] = 1;
			}
		}
		ErodeRaster(in, nx, ny, erode / res);
		GridFitDeck& deck = fitted[d];
		for(const GridFitLoop& loop : TraceRaster(in, nx, ny, origin, res))
		{
			// Smaller than a cell: a fin or an antenna, which the cells cannot hold.
			if(fabs(SignedArea(loop)) < cell * cell)
			{
				++deck.vanished;
				continue;
			}
			double gap = 0;
			const QVector<QPoint> polygon = FitOutline(loop, corner, origin, cell, tolerance * cell, cell * 0.75, gap);
			if(polygon.isEmpty())
			{
				++deck.vanished;
				continue;
			}
			deck.polygons << polygon;
			deck.worstGap = qMax(deck.worstGap, gap);
		}
	}

	// The cells: those whose middle is inside the polygons.
	int vertices = 0, inDeck = 0, vanished = 0;
	double worstGap = 0;
	for(int d = 0; d < decks; ++d)
	{
		const GridFitDeck& deck = fitted[d];
		vanished += deck.vanished;
		worstGap = qMax(worstGap, deck.worstGap);
		for(const QVector<QPoint>& poly : deck.polygons)
			vertices += poly.size();
		for(int cy = 0; cy < D; ++cy)
			for(int cx = 0; cx < W; ++cx)
				for(int k = 0; k < 4; ++k)
				{
					const TriRef t(d, cx, cy, k);
					const QPointF c = (plan.TriCentre(t) - origin) / cell;
					plan.SetHull(t, InsidePolygons(deck.polygons, c.x(), c.y()));
				}
		// The sides the cells cannot draw as they are become lines.
		for(const QVector<QPoint>& poly : deck.polygons)
			for(int c = 0, n = poly.size(); c < n; ++c)
			{
				const QPoint& a = poly[c];
				const QPoint& b = poly[(c + 1) % n];
				const int dx = b.x() - a.x(), dy = b.y() - a.y();
				if(dx == 0 || dy == 0 || abs(dx) == abs(dy))
					continue;
				PlanLine line;
				line.deck0 = line.deck1 = d;
				line.x0 = a.x();
				line.y0 = a.y();
				line.x1 = b.x();
				line.y1 = b.y();
				plan.lines << line;
				++inDeck;
			}
	}
	notes << QString("Fitted to the grid: %1 straight lines on the decks, %2 corners in the outlines; "
					 "the outlines keep within %3 ft of the model's sections (less half the skin) at most. The hull "
					 "is angular, sloping from deck to deck where the outlines are close enough.")
			.arg(inDeck).arg(vertices).arg(worstGap, 0, 'f', 1);
	if(vanished)
		notes << QString("Fitted to the grid: %1 part(s) of the model's sections smaller than a cell (fins, antennas "
						 "and the like) were left out.").arg(vanished);
	return true;
}

bool PlanFromModel(const QString& modelFile, const PlanFromModelOptions& optionsAsked, TriPlan& plan,
		QStringList& notes, QString& error, PlanFromModelReport* report)
{
	// The cell and deck sizes may grow below, to fit a very long ship.
	PlanFromModelOptions options = optionsAsked;
	const bool slices = options.method == ModelInside::Slices;
	auto step = [&](const QString& what, int done = 0, int total = 0) {
		if(options.progress && !options.progress(what, done, total))
		{
			error = "Stopped.";
			return false;
		}
		return true;
	};
	if(!step("Reading the model"))
		return false;
	AuScTriList tris;
	if(!LoadMeshFile(modelFile, tris, error))
		return false;
	if(tris.isEmpty())
	{
		error = QString("%1 has no triangles.").arg(modelFile);
		return false;
	}
	// The closed-solid method needs a closed surface, so the model is repaired
	// and thinned first. Slicing needs neither (SliceSolid).
	if(!slices)
	{
		// Tidied up first, the way the mesh tool does it (and shipgen reduce):
		// models from the internet have triangles with no area, doubles, faces
		// the wrong way round and holes, and an inside cannot be told without
		// a closed surface.
		if(!step("Repairing the model (as the mesh tool does)"))
			return false;
		// A repair is kept only when it leaves fewer broken edges: on some models
		// (the Moogle, after thinning) closing the holes makes things worse.
		auto brokenEdges = [](const AuScTriList& t) {
			const MeshSolidity m = AuditSolidity(t);
			return m.openEdges + m.foldedEdges + m.thickEdges - m.pinchedEdges;
		};
		auto repair = [&](const QString& when) {
			QStringList done;
			const AuScTriList repaired = RepairMesh(tris, &done);
			if(done.isEmpty())
				return;
			if(brokenEdges(repaired) <= brokenEdges(tris))
			{
				tris = repaired;
				notes << when + done.join("; ") + ".";
			}
			else
				notes << when + "the mesh tool's repair (" + done.join("; ") + ") left more broken edges than "
						"before, so the model was kept as it was.";
		};
		repair("Repaired the model: ");
		// A big model is thinned out next, the way shipgen reduce does it, and
		// tidied up again after (thinning opens holes).
		if(options.maxFaces > 0 && tris.size() > options.maxFaces)
		{
			const int before = tris.size();
			if(!step(QString("Thinning %1 faces to %2 (the longest step)").arg(before).arg(options.maxFaces)))
				return false;
			// The careful method takes a minute and a half on half a million
			// faces; a quick clustering pass down to five times the target first
			// leaves it little to do, and the clustering's blockiness is
			// smoothed over by the careful pass.
			if(tris.size() > options.maxFaces * 5)
			{
				const AuScTriList quick = SimplifyMesh(tris, options.maxFaces * 5, SimplifyMethod::Cluster);
				if(quick.size() > options.maxFaces)
					tris = quick;
			}
			tris = SimplifyMesh(tris, options.maxFaces, SimplifyMethod::Quadric);
			notes << QString("The model was thinned from %1 to %2 faces.").arg(before).arg(tris.size());
			repair("After thinning: ");
		}

		// Repair it only when it needs it, and keep the repair only when it helps:
		// on some closed models the repair does more harm than good.
		auto problems = [](const MeshSolidity& m) { return m.openEdges + m.foldedEdges + m.thickEdges - m.pinchedEdges; };
		if(!step("Checking the surface is closed"))
			return false;
		{
			const AuScTriList windings = FixWindings(CleanMesh(tris));
			if(problems(AuditSolidity(windings)) <= problems(AuditSolidity(tris)))
				tris = windings;
			if(!AuditSolidity(tris).Closed())
			{
				const AuScTriList repaired = SolidifyMesh(tris);
				if(problems(AuditSolidity(repaired)) < problems(AuditSolidity(tris)))
					tris = repaired;
			}
		}
		const MeshSolidity solidity = AuditSolidity(tris);
		if(!solidity.Closed() && !solidity.ClosedButForOpenings())
			notes << QString("The model is not closed even after repair (%1 open, %2 thick, %3 folded edges), so its "
					"inside cannot be told everywhere: only its closed pieces count as hull. The mesh tool "
					"(shipgen-mesh) can show where.")
					.arg(solidity.openEdges).arg(solidity.thickEdges).arg(solidity.foldedEdges);
		else if(!solidity.Closed())
			notes << QString("The model is not quite closed (%1 open edges after repair); the inside is found by a "
					"vote of rays, so look the grid over.").arg(solidity.openEdges);
	}
	else if(!step(QString("Read %1 faces; slicing needs no repair or thinning").arg(tris.size())))
		return false;

	// Turn it so that the longest horizontal side is x, and scale it.
	auto transform = [&tris](const AuMatrix4x4& m) {
		AuScTriList turned;
		for(const AuScTri& t : tris)
			turned.append(TriOf(m.Project(AuPoint(t.V0())), m.Project(AuPoint(t.V1())), m.Project(AuPoint(t.V2()))));
		tris = turned;
	};
	if(options.yUp)
	{
		AuMatrix4x4 up;
		up.RotateX(PI / 2);		// y becomes z.
		transform(up);
	}
	AuPoint mn, mx;
	MeshExtents(tris, mn, mx);
	AuMatrix4x4 m;
	// A blueprint (asIs) has fore at +Y; the plan is drawn with fore at +x
	// (TurnToGameAxes turns it back when it is built).
	bool turned = mx.y - mn.y > mx.x - mn.x, flipped = options.flip;
	if(options.asIs)
	{
		AuMatrix4x4 q;
		q.RotateZ(PI / 2);
		turned = true;
		flipped = q.Project(AuPoint(0, 1, 0)).x < .5;
	}
	if(turned)
		m.RotateZ(PI / 2);
	if(flipped)
		m.RotateZ(PI);
	transform(m);
	MeshExtents(tris, mn, mx);
	const double length = mx.x - mn.x;
	if(length <= 0)
	{
		error = QString("%1 has no length.").arg(modelFile);
		return false;
	}
	// The length, or the number of decks asked for: the length that makes
	// the model that many decks high (each deck is one slice of it).
	double lengthFeet = options.asIs ? length : options.lengthFeet;
	if(!options.asIs && options.decks > 0 && mx.z - mn.z > 1e-9)
		lengthFeet = qMin(20000.0, options.decks * options.deckFeet * length / (mx.z - mn.z));
	const double scale = lengthFeet / length;
	// A very long ship (the user, 2026-12-14: 1.6 km and more) gets bigger
	// cells and decks instead of its ends being cut off the grid and
	// hundreds of decks: the cells grow from what was asked until the whole
	// ship fits kMaxCells each way, the decks until there are at most
	// kMostDecksBeforeGrowing. A ship that fits is left exactly as it was.
	// Doors take the cell's width up to 10 ft and rooms are made of whole
	// cells (a room is as wide as its cells, so none gets smaller), so the
	// rules of rooms and doors hold at any cell size.
	{
		const double acrossFeet = (mx.y - mn.y) * scale, alongFeet = (mx.x - mn.x) * scale;
		const double cell = TriPlan::CellFeetToFit(qMax(alongFeet, acrossFeet), options.cellFeet);
		// A blueprint's decks are lined up with its lowest floor, which can
		// take one more deck.
		const double deck = TriPlan::DeckFeetToFit((mx.z - mn.z) * scale + (options.asIs ? options.deckFeet : 0), options.deckFeet);
		if(cell > options.cellFeet + 1e-9 || deck > options.deckFeet + 1e-9)
		{
			QStringList what;
			if(cell > options.cellFeet + 1e-9)
				what << QString("the cells from %1 to %2 ft (the grid holds %3 cells each way, and the ship is %4 ft, %5 m, long)")
						.arg(options.cellFeet).arg(cell).arg(int(TriPlan::kMaxCells)).arg(qRound(qMax(alongFeet, acrossFeet)))
						.arg(qRound(qMax(alongFeet, acrossFeet) * 0.3048));
			if(deck > options.deckFeet + 1e-9)
				what << QString("the decks from %1 to %2 ft (at most %3 decks)").arg(options.deckFeet).arg(deck)
						.arg(int(TriPlan::kMostDecksBeforeGrowing));
			notes << QString("A very long ship: %1 are made bigger so that the whole ship fits. Change them on the Ship page "
							 "(Cell size, Deck height) if other sizes suit it better; bigger cells make rooms and "
							 "hulls coarser.").arg(what.join(" and "));
			options.cellFeet = cell;
			options.deckFeet = deck;
		}
	}
	AuPoint centre((mn.x + mx.x) / 2, (mn.y + mx.y) / 2, mn.z);
	if(options.asIs && std::isfinite(options.floorAt))
	{
		// The decks start low enough that floorAt is a deck's floor (with
		// the floor's thickness under the room).
		const double floor = options.floorAt - TriPlan().floorFeet;
		centre.z = floor - ceil((floor - mn.z) / options.deckFeet - 1e-9) * options.deckFeet;
	}
	{
		AuScTriList placed;
		for(const AuScTri& t : tris)
		{
			const AuPoint p[3] = { AuPoint(t.V0()), AuPoint(t.V1()), AuPoint(t.V2()) };
			placed.append(TriOf((p[0] - centre) * scale, (p[1] - centre) * scale, (p[2] - centre) * scale));
		}
		tris = placed;
	}
	MeshExtents(tris, mn, mx);
	// The game's own count of the hull on the model itself, to tell the user
	// when it will be over the game's limit (told with the notes below).
	const double modelVolume = options.asIs ? 0.0 : double(ModelHullVolume(tris, 1.0));
	const double modelBox = HullBoxM3(mn, mx);
	// A model made of several pieces that overlap (a crystal and the rings
	// round it) has no single inside: counting crossings goes wrong where
	// they overlap. Each piece is tested on its own, and a point is inside
	// the model when it is inside any of them.
	QList<SolidMesh> pieces;
	if(!slices)
	{
		if(!step("Finding its pieces"))
			return false;
		QHash<QString, int> vertexIds;
		auto vid = [&vertexIds](const AuPoint& p) {
			const QString key = QString("%1,%2,%3").arg(p.x, 0, 'f', 4).arg(p.y, 0, 'f', 4).arg(p.z, 0, 'f', 4);
			auto it = vertexIds.find(key);
			if(it == vertexIds.end())
				it = vertexIds.insert(key, vertexIds.size());
			return it.value();
		};
		QVector<int> parent;
		std::function<int(int)> root = [&parent, &root](int i) { return parent[i] == i ? i : (parent[i] = root(parent[i])); };
		QVector<std::array<int, 3> > corners;
		for(const AuScTri& t : tris)
		{
			const std::array<int, 3> c = { vid(AuPoint(t.V0())), vid(AuPoint(t.V1())), vid(AuPoint(t.V2())) };
			while(parent.size() < vertexIds.size())
				parent << parent.size();
			parent[root(c[1])] = root(c[0]);
			parent[root(c[2])] = root(c[0]);
			corners << c;
		}
		QMap<int, AuScTriList> byPiece;
		for(int i = 0; i < tris.size(); ++i)
			byPiece[root(corners[i][0])].append(tris.at(i));
		for(const AuScTriList& piece : byPiece)
		{
			SolidMesh solid(piece);
			if(solid.HasInside())
				pieces << solid;
		}
		if(byPiece.size() > 1)
			notes << QString("The model has %1 separate pieces; %2 of them are closed and count as hull.")
					.arg(byPiece.size()).arg(pieces.size());
	}
	// Slicing: the grid of the slices is an eighth of a cell (so that the
	// recommendation below can judge cells down to a quarter of this size),
	// coarser only for a model too big for 150 million squares.
	std::shared_ptr<SliceSolid> solidShared = std::make_shared<SliceSolid>();
	SliceSolid& solid = *solidShared;
	if(slices)
	{
		const AuPoint size = mx - mn;
		const double fine = SliceStep(mn, mx, options.cellFeet);
		const int seal = qMax(0, int(ceil(options.sealFeet / fine / 2 - 1e-9)));
		const int faces = tris.size();
		if(!solid.Build(tris, mn, mx, fine, seal, [&](int phase, int done, int total) {
				return step(phase == 0 ? QString("Slicing: %1 of %2 faces").arg(done).arg(total)
						: QString("Finding the inside of the slices: %1 of %2").arg(done).arg(total), done, total);
			}))
			return false;
		tris.clear();		// Not needed any more, and a big model holds a lot of memory.
		notes << QString("Sliced %1 faces into %2 slices of %3 ft, on squares of %3 ft, closing gaps narrower "
				"than about %4 ft (%5 squares of surface, %6 inside).")
				.arg(faces).arg(int(ceil(size.z / fine))).arg(fine, 0, 'f', 2).arg(2 * seal * fine, 0, 'f', 1)
				.arg(solid.SurfaceCells()).arg(solid.InsideCells());
	}
	const std::function<bool(const AuPoint&)> inModel = [&](const AuPoint& p) {
		if(slices)
			return solid.Inside(p);
		for(const SolidMesh& piece : pieces)
			if(piece.Contains(p))
				return true;
		return false;
	};
	// The heights in a deck at which the model is looked at: the slices of
	// it each plan triangle is judged by.
	const int perDeck = options.slicesPerDeck > 0 ? options.slicesPerDeck
			: RecommendedSlicesPerDeck(options.deckFeet);
	QVector<double> heights;
	for(int s = 0; s < perDeck; ++s)
		heights << (s + .5) / perDeck;

	// The grid: a cell of room round the model, and enough decks.
	plan = TriPlan();
	plan.name = QFileInfo(modelFile).completeBaseName();
	plan.cellFeet = options.cellFeet;
	plan.deckFeet = options.deckFeet;
	// Where the model came from and how it was placed, so that the hull can
	// be the model itself (ModelHullMesh); the sliced solid is kept for it.
	plan.model.file = QFileInfo(modelFile).absoluteFilePath();
	// A hull from a model: the budget of the game since OpenShores 2.0.9 (a
	// ship blueprint of 120 MB); the fine simplification keeps it as small as
	// the shape allows (the user, 2026-12-12).
	plan.maxFaces = 20000;
	plan.model.yUp = options.yUp;
	plan.model.turn = turned;
	plan.model.flip = flipped;
	plan.model.centre[0] = centre.x;
	plan.model.centre[1] = centre.y;
	plan.model.centre[2] = centre.z;
	plan.model.scale = scale;
	plan.model.sealFeet = options.sealFeet;
	plan.model.asHull = slices && options.modelAsHull && !options.gridFit;
	plan.model.sharp = true;		// New plans: the hull looks like the model (a choice on the hull page).
	if(slices)
	{
		QMutexLocker locked(&ModelCacheLock());
		ModelSolids().insert(ModelKey(plan.model, plan.cellFeet), solidShared);
	}
	const int width = int(ceil((mx.x - mn.x) / options.cellFeet)) + 2;
	int depth = int(ceil(qMax(fabs(mn.y), fabs(mx.y)) * 2 / options.cellFeet)) + 2;
	depth += depth % 2;		// Even, so that the mirror line is a cell edge.
	if(width > TriPlan::kMaxCells || depth > TriPlan::kMaxCells)
	{
		// The grid stops at kMaxCells: the ends of the model fall off it.
		const double need = qMax(mx.x - mn.x, qMax(fabs(mn.y), fabs(mx.y)) * 2);
		const double cell = ceil(need / (TriPlan::kMaxCells - 2) * 2) / 2;
		notes << QString("Too big for the grid: it is at most %1 cells each way (%2 ft, %3 m at %4 ft cells), and "
						 "this needs %5 by %6, so the ends are cut off. Make the cells %7 ft or more, or the ship "
						 "shorter.").arg(int(TriPlan::kMaxCells)).arg(qRound(TriPlan::kMaxCells * options.cellFeet))
				.arg(qRound(TriPlan::kMaxCells * options.cellFeet * 0.3048)).arg(options.cellFeet)
				.arg(width).arg(depth).arg(cell);
	}
	plan.Resize(width, depth);
	const int decks = qMax(1, int(ceil(mx.z / options.deckFeet - .2)));
	while(plan.Decks() < decks)
		plan.AddDeck();

	int hull = 0;
	for(int d = 0; d < plan.Decks(); ++d)
	{
		if(!step(QString("Filling in deck %1 of %2").arg(d + 1).arg(plan.Decks()), d, plan.Decks()))
			return false;
		for(int cy = 0; cy < plan.Depth(); ++cy)
			for(int cx = 0; cx < plan.Width(); ++cx)
				for(int k = 0; k < 4; ++k)
				{
					const TriRef t(d, cx, cy, k);
					QPointF c[3];
					plan.TriCorners(t, c);
					const QPointF middle = (c[0] + c[1] + c[2]) / 3.0;
					QPointF at[4] = { middle, middle, middle, middle };
					for(int i = 0; i < 3; ++i)
						at[i + 1] = middle + (c[i] - middle) * .6;
					int inside = 0, samples = 0;
					for(const QPointF& q : at)
						for(double h : heights)
						{
							++samples;
							if(inModel(AuPoint(q.x(), q.y(), plan.DeckFloor(d) + plan.deckFeet * h)))
								++inside;
						}
					if(inside >= options.threshold * samples && inside > 0)
					{
						plan.SetHull(t, true);
						++hull;
					}
				}
	}
	// Tidying: pieces of hull that touch nothing else and are smaller than
	// 'minPiece' triangles (fragments of fins, antennas and greebles, each of
	// which costs the hull faces and holds no room) are taken away, and a
	// single missing triangle with hull on all three sides is filled in.
	if(options.minPiece > 0 || options.fillPinholes)
	{
		if(!step("Tidying the grid"))
			return false;
		int filled = 0;
		if(options.fillPinholes)
			for(int d = 0; d < plan.Decks(); ++d)
				for(int cy = 0; cy < plan.Depth(); ++cy)
					for(int cx = 0; cx < plan.Width(); ++cx)
						for(int k = 0; k < 4; ++k)
						{
							const TriRef t(d, cx, cy, k);
							if(plan.Hull(t))
								continue;
							bool closed = true;
							for(int e = 0; e < 3 && closed; ++e)
							{
								const TriRef n = plan.Across(t, e);
								closed = plan.Valid(n) && plan.Hull(n);
							}
							if(closed)
							{
								plan.SetHull(t, true);
								++filled;
								++hull;
							}
						}
		int removedPieces = 0, removedTris = 0;
		if(options.minPiece > 0)
		{
			auto key = [&plan](const TriRef& t) {
				return ((t.deck * plan.Depth() + t.cy) * plan.Width() + t.cx) * 4 + t.k;
			};
			QVector<bool> seen(plan.Decks() * plan.Depth() * plan.Width() * 4, false);
			for(int d = 0; d < plan.Decks(); ++d)
				for(int cy = 0; cy < plan.Depth(); ++cy)
					for(int cx = 0; cx < plan.Width(); ++cx)
						for(int k = 0; k < 4; ++k)
						{
							const TriRef start(d, cx, cy, k);
							if(!plan.Hull(start) || seen[key(start)])
								continue;
							QVector<TriRef> piece;
							piece << start;
							seen[key(start)] = true;
							for(int q = 0; q < piece.size(); ++q)
							{
								const TriRef t = piece[q];
								QVector<TriRef> next;
								for(int e = 0; e < 3; ++e)
									next << plan.Across(t, e);
								next << TriRef(t.deck - 1, t.cx, t.cy, t.k) << TriRef(t.deck + 1, t.cx, t.cy, t.k);
								for(const TriRef& n : next)
									if(plan.Valid(n) && plan.Hull(n) && !seen[key(n)])
									{
										seen[key(n)] = true;
										piece << n;
									}
							}
							if(piece.size() < options.minPiece)
							{
								for(const TriRef& t : piece)
									plan.SetHull(t, false);
								++removedPieces;
								removedTris += piece.size();
								hull -= piece.size();
							}
						}
		}
		if(filled || removedPieces)
			notes << QString("Tidied the grid: %1 loose piece(s) of fewer than %2 triangles taken away (%3 "
					"triangles), %4 pinhole(s) filled.").arg(removedPieces).arg(options.minPiece).arg(removedTris)
					.arg(filled);
	}

	// Fitted to the grid: the cells drawn again from straightened outlines,
	// with lines where they slant, and the hull shaped from them alone.
	if(options.gridFit)
	{
		plan.hullStyle = "angular";
		plan.slopedDecks = true;
		if(!GridFitPlan(plan, inModel, heights, options.threshold, qBound(0.1, options.fitTolerance, 1.0), step, notes))
			return false;
		hull = 0;
		for(int d = 0; d < plan.Decks(); ++d)
			for(int cy = 0; cy < plan.Depth(); ++cy)
				for(int cx = 0; cx < plan.Width(); ++cx)
					for(int k = 0; k < 4; ++k)
						if(plan.Hull(TriRef(d, cx, cy, k)))
							++hull;
	}
	if(!hull)
	{
		error = QString("No part of %1 is thick enough for a %2 ft cell. Make it longer, or the cells smaller.")
				.arg(QFileInfo(modelFile).fileName()).arg(options.cellFeet);
		return false;
	}
	// How much of the model came through: the share of points spread through
	// the inside of the model that land on hull triangles. A slender model,
	// or one with fine parts, keeps little of itself on a grid of cells and
	// decks.
	QVector<AuPoint> samples;
	{
		const AuPoint size = mx - mn;
		const double step3 = qMax(.25, pow(size.x * size.y * qMax(size.z, 1.0) / 30000.0, 1.0 / 3));
		for(double x = mn.x + step3 / 2; x < mx.x; x += step3)
			for(double y = mn.y + step3 / 2; y < mx.y; y += step3)
				for(double z = mn.z + step3 / 2; z < mx.z; z += step3)
					if(inModel(AuPoint(x, y, z)))
						samples << AuPoint(x, y, z);
	}
	// Which triangle of a grid of 'cell' and 'deck' a point is in.
	auto triangleOf = [](const TriPlan& grid, double deck, const AuPoint& p) {
		const QPointF lo = grid.Corner(0, 0);
		const int cx = int(floor((p.x - lo.x()) / grid.cellFeet)), cy = int(floor((p.y - lo.y()) / grid.cellFeet));
		const QPointF c = grid.CellCentre(cx, cy);
		const double dx = p.x - c.x(), dy = p.y - c.y();
		const int k = fabs(dx) >= fabs(dy) ? (dx > 0 ? TRI_E : TRI_W) : (dy > 0 ? TRI_N : TRI_S);
		return TriRef(int(floor(p.z / deck)), cx, cy, k);
	};
	auto keptOnPlan = [&]() {
		int in = 0;
		for(const AuPoint& p : samples)
		{
			const TriRef t = triangleOf(plan, plan.deckFeet, p);
			if(plan.Valid(t) && plan.Hull(t))
				++in;
		}
		return samples.isEmpty() ? 1.0 : double(in) / samples.size();
	};
	const double kept = keptOnPlan();
	notes << QString("%1 by %2 cells of %3 ft, %4 decks; %5 hull triangles, holding about %6% of the model.")
			.arg(plan.Width()).arg(plan.Depth()).arg(options.cellFeet).arg(plan.Decks()).arg(hull)
			.arg(qRound(kept * 100));
	if(options.decks > 0)
		notes << QString("%1 decks asked for: the model is %2 ft long.").arg(options.decks).arg(qRound(lengthFeet));
	notes << QString("Each deck was judged at %1 heights (slices) through it.").arg(perDeck);
	if(report)
	{
		report->keptShare = kept;
		report->lengthFeet = lengthFeet;
		report->decks = plan.Decks();
	}

	// When much is lost, find the length that keeps more: a longer ship with
	// the same cells and decks is the same as smaller cells and decks on
	// this one. The triangles the sample points fall in are judged the way
	// the grid above was, from a little longer to four times, up to 2000 ft.
	if(!samples.isEmpty() && kept < .85)
	{
		auto keptAt = [&](double k) {
			TriPlan grid;
			grid.cellFeet = options.cellFeet / k;
			const double deck = options.deckFeet / k;
			grid.Resize(int(ceil((mx.x - mn.x) / grid.cellFeet)) + 2,
					int(ceil(qMax(fabs(mn.y), fabs(mx.y)) * 2 / grid.cellFeet)) + 2);
			QHash<qint64, bool> judged;
			int in = 0;
			for(const AuPoint& p : samples)
			{
				const TriRef t = triangleOf(grid, deck, p);
				const qint64 key = ((qint64(t.deck) * 100000 + t.cy) * 100000 + t.cx) * 4 + t.k;
				QHash<qint64, bool>::const_iterator it = judged.constFind(key);
				bool hullHere;
				if(it != judged.constEnd())
					hullHere = it.value();
				else
				{
					QPointF c[3];
					grid.TriCorners(TriRef(0, t.cx, t.cy, t.k), c);
					const QPointF middle = (c[0] + c[1] + c[2]) / 3.0;
					QPointF at[4] = { middle, middle, middle, middle };
					for(int i = 0; i < 3; ++i)
						at[i + 1] = middle + (c[i] - middle) * .6;
					int inside = 0, tests = 0;
					for(const QPointF& q : at)
						for(double h : heights)
						{
							++tests;
							if(inModel(AuPoint(q.x(), q.y(), deck * (t.deck + h))))
								++inside;
						}
					hullHere = inside >= options.threshold * tests && inside > 0;
					judged.insert(key, hullHere);
				}
				if(hullHere)
					++in;
			}
			return double(in) / samples.size();
		};
		double bestLength = 0, bestKept = kept;
		for(double k : { 1.5, 2.0, 3.0, 4.0 })
		{
			const double length = lengthFeet * k;
			if(length > 2000.0)
				break;
			if(!step(QString("Looking for a length that keeps more of the model: %1 ft").arg(qRound(length))))
				return false;
			// Only worth it for at least ten points more: the shortest length
			// that keeps enough, or else the best one tried.
			const double here = keptAt(k);
			if(here >= .85 && here >= kept + .1)
			{
				bestKept = here;
				bestLength = length;
				break;
			}
			if(here >= bestKept + .1 || (bestLength > 0 && here > bestKept + .05))
			{
				bestKept = here;
				bestLength = length;
			}
		}
		if(bestLength > 0)
		{
			const double k = bestLength / lengthFeet;
			const int w = int(ceil((mx.x - mn.x) * k / options.cellFeet)) + 2;
			int dpt = int(ceil(qMax(fabs(mn.y), fabs(mx.y)) * 2 * k / options.cellFeet)) + 2;
			dpt += dpt % 2;
			const int dk = qMax(1, int(ceil(mx.z * k / options.deckFeet - .2)));
			notes << QString("Recommended: about %1 ft long holds about %2% of the model (a grid of %3 by %4 cells, "
					"%5 decks), against %6% at %7 ft. The cells and decks stay %8 and %9 ft, which doors and "
					"headroom need; a longer ship makes the thin parts of the model thick enough for them.")
					.arg(qRound(bestLength)).arg(qRound(bestKept * 100)).arg(w).arg(dpt).arg(dk)
					.arg(qRound(kept * 100)).arg(qRound(lengthFeet)).arg(options.cellFeet).arg(options.deckFeet);
			if(report)
			{
				report->suggestedLength = bestLength;
				report->suggestedShare = bestKept;
				report->suggestedDecks = dk;
			}
		}
	}
	if(kept < .5)
		notes << QString("Only a little of the model came through (about %1%): most of it is thinner than a %2 ft "
				"cell or a %3 ft deck at %4 ft long. Make it longer, or lower 'Inside at least' (now %5).")
				.arg(qRound(kept * 100)).arg(options.cellFeet).arg(options.deckFeet).arg(lengthFeet)
				.arg(options.threshold);
	if(modelVolume > 0)
	{
		notes << HullLimitText(modelVolume, lengthFeet);
		const QString freeze = PreviewFreezeText(modelBox, modelVolume);
		if(!freeze.isEmpty())
			notes << freeze;
		if(report)
			report->hullVolumeM3 = modelVolume;
	}
	return true;
}

//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|

// The room type a blueprint's room name stands for: the name without its
// number when that is a type, else the longest type in it, else a hall.
static QString RoomTypeFromName(const QString& name, const QStringList& types)
{
	QString base = name.trimmed();
	base.remove(QRegularExpression("\\s*\\d+$"));
	for(const QString& t : types)
		if(t.compare(base, Qt::CaseInsensitive) == 0)
			return t;
	QString best;
	for(const QString& t : types)
		if(base.contains(t, Qt::CaseInsensitive) && t.size() > best.size())
			best = t;
	return best.isEmpty() ? QString("Hall") : best;
}

bool PlanFromBlueprint(const QString& file, const PlanFromModelOptions& optionsIn, TriPlan& plan,
		QStringList& notes, QString& error)
{
	AuDesign* loaded = LoadDesign(file);
	if(!loaded)
	{
		error = QString("could not read the blueprint %1").arg(file);
		return false;
	}
	std::unique_ptr<AuDesign> design(loaded);
	const bool building = dynamic_cast<AuBdDesign*>(loaded) != 0;
	PlanFromModelOptions options = optionsIn;
	options.asIs = true;
	// The decks line up with the lowest room floor.
	for(AuScParts::const_iterator it = loaded->Parts().constBegin(); it != loaded->Parts().constEnd(); ++it)
		if(it.value() && it.value()->Type() == AuScPart::Part_RoomVoid)
		{
			AuScFaceList faces;
			it.value()->Faces(faces);
			AuScTriList tris;
			faces.Triangles(tris);
			for(const AuScTri& t : tris)
				for(const AuPoint& p : { AuPoint(t.V0()), AuPoint(t.V1()), AuPoint(t.V2()) })
					if(!std::isfinite(options.floorAt) || p.z < options.floorAt)
						options.floorAt = p.z;
		}
	options.method = ModelInside::Slices;
	options.modelAsHull = true;
	options.yUp = false;
	options.flip = false;
	if(!PlanFromModel(file, options, plan, notes, error))
		return false;
	plan.name = design->Name().isEmpty() ? QFileInfo(file).completeBaseName() : design->Name();
	if(building)
	{
		const double cell = plan.cellFeet, deck = plan.deckFeet;
		plan.MakeBuilding(QString(), false);
		plan.cellFeet = cell;
		plan.deckFeet = deck;
		notes << "A building blueprint: the plan is in building mode. Set its kind of building in the Building box.";
	}
	else if(const AuScDesign* sc = dynamic_cast<const AuScDesign*>(loaded))
	{
		plan.station = sc->Structure() == SC_Station;
		if(plan.station)
			plan.ftlDrive = "none";
		plan.maneuverDrive = sc->ManeuverDriveModule() == CID_RocketDriveModule ? "rocket" : "gravity";
		plan.streamline = HullTypeKey(sc->Streamline());
		// The plan's FTL drive and weapon bay: those of its first stations with one.
		bool drive = plan.station, bay = false;
		for(AuScParts::const_iterator it = sc->Parts().constBegin(); it != sc->Parts().constEnd(); ++it)
		{
			const AuScPart* part = it.value();
			if(!part || part->Module() == CID_Invalid)
				continue;
			if(!drive && part->ModuleSystem() == SYS_FTLDrive)
				for(const QPair<QString, QString>& c : FtlDriveChoices())
					if(FtlDriveModule(c.first) == part->Module())
					{
						plan.ftlDrive = c.first;
						drive = true;
					}
			if(!bay && part->ModuleSystem() == SYS_Weapon)
				for(const QPair<int, QString>& c : FireControlModules())
					if(c.first == int(part->Module()))
					{
						plan.fireControlModule = c.first;
						bay = true;
					}
		}
	}

	// Each part's triangles where the plan has put the hull.
	auto placedTris = [&plan](const AuScPart* part) {
		AuScFaceList faces;
		part->Faces(faces);
		AuScTriList tris;
		faces.Triangles(tris);
		if(tris.isEmpty())
		{
			// A part with no faces of its own (a door): its points, as
			// triangles of no size, are enough for where it is.
			AuPointArray points;
			part->EdgeSegments(points);
			QSet<quint32> ids;
			part->VertexIds(ids);
			for(quint32 id : ids)
				points.append(part->VertexLoc(id));
			for(const AuPoint& q : points)
			{
				const AuScPoint p(q, 0.f, 0.f, AuPoint(0, 0, 1));
				tris.append(AuScTri(p, p, p));
			}
		}
		PlaceModel(tris, plan.model);
		return tris;
	};
	auto extents = [](const AuScTriList& tris, AuPoint& mn, AuPoint& mx) {
		mn = AuPoint(1e30, 1e30, 1e30);
		mx = AuPoint(-1e30, -1e30, -1e30);
		for(const AuScTri& t : tris)
			for(const AuPoint& p : { AuPoint(t.V0()), AuPoint(t.V1()), AuPoint(t.V2()) })
			{
				mn = mn.Min(p);
				mx = mx.Max(p);
			}
	};

	// The rooms: each hull triangle goes to the room its middle is in, at a
	// person's height above the deck's floor.
	struct ImportRoom { SolidMesh solid; AuPoint mn, mx; int room = 0; };
	QList<ImportRoom> solids;
	const QStringList types = building ? BuildingRoomTypes() : SpacecraftRoomTypes();
	static const QColor colours[] = {
		QColor(90, 140, 220), QColor(220, 130, 70), QColor(120, 190, 110), QColor(200, 90, 160),
		QColor(80, 190, 190), QColor(210, 190, 80), QColor(150, 110, 210), QColor(200, 100, 100),
	};
	plan.rooms.clear();
	// A room over several decks is one void per deck, the higher ones named
	// "<room> deck <n>"; they are one room of the plan again.
	auto roomName = [](const QString& group) {
		QString name = group.trimmed();
		name.remove(QRegularExpression("\\s+deck\\s+\\d+$"));
		return name;
	};
	// The voids that join two rooms ("<room> to <room>", a ladder's or a
	// stair's opening) are not rooms of their own.
	QSet<QString> roomNames;
	for(AuScParts::const_iterator it = design->Parts().constBegin(); it != design->Parts().constEnd(); ++it)
		if(it.value() && it.value()->Type() == AuScPart::Part_RoomVoid)
			roomNames.insert(roomName(it.value()->GroupName()));
	auto isConnector = [&](const QString& name) {
		if(name.startsWith(QString(LadderGroupPrefix()) + " "))
			return true;
		for(int i = name.indexOf(" to "); i > 0; i = name.indexOf(" to ", i + 1))
			if(roomNames.contains(roomName(name.left(i))) && roomNames.contains(roomName(name.mid(i + 4))))
				return true;
		return false;
	};
	for(AuScParts::const_iterator it = design->Parts().constBegin(); it != design->Parts().constEnd(); ++it)
	{
		const AuScRoomVoid* room = dynamic_cast<const AuScRoomVoid*>(it.value());
		// A doorway's void (tied to its door) is not room space: it goes
		// through the wall, which has to stay where it is for the door.
		if(!room || room->Type() != AuScPart::Part_RoomVoid || room->AssociatedPartId()
				|| isConnector(roomName(room->GroupName())))
			continue;
		ImportRoom r;
		const AuScTriList tris = placedTris(room);
		if(tris.isEmpty())
			continue;
		r.solid = SolidMesh(tris);
		extents(tris, r.mn, r.mx);
		// Voids with one name are one room (a doorway's void is named after
		// its room).
		const QString label = room->GroupName().isEmpty() ? QString("Room %1").arg(plan.rooms.size() + 1)
				: roomName(room->GroupName());
		r.room = -1;
		for(int i = 0; i < plan.rooms.size(); ++i)
			if(plan.rooms[i].label == label)
				r.room = i;
		if(r.room < 0)
		{
			PlanRoom pr;
			pr.label = label;
			pr.type = RoomTypeFromName(pr.label, types);
			pr.colour = colours[plan.rooms.size() % 8];
			r.room = plan.rooms.size();
			plan.rooms << pr;
		}
		solids << r;
	}
	int cells = 0;
	const double eye = qMax(plan.floorFeet + 1.0, plan.deckFeet * .4);
	for(int d = 0; d < plan.Decks(); ++d)
	{
		const double z = plan.DeckFloor(d) + eye;
		for(int cy = 0; cy < plan.Depth(); ++cy)
			for(int cx = 0; cx < plan.Width(); ++cx)
				for(int k = 0; k < 4; ++k)
				{
					const TriRef t(d, cx, cy, k);
					if(!plan.Hull(t))
						continue;
					// The cell's middle decides for all its triangles, so that
					// the walls between rooms, and between a room and the
					// outside, lie on cell edges, where the doors go.
					const QPointF cc = plan.CellCentre(cx, cy);
					const AuPoint p(cc.x(), cc.y(), z);
					for(int r = 0; r < solids.size(); ++r)
					{
						const ImportRoom& s = solids[r];
						if(p.x < s.mn.x || p.x > s.mx.x || p.y < s.mn.y || p.y > s.mx.y || p.z < s.mn.z || p.z > s.mx.z)
							continue;
						if(s.solid.Contains(p))
						{
							plan.SetRoom(t, s.room);
							++cells;
							break;
						}
					}
				}
	}

	// The turbolifts: a lift room in the cells under the car, on every deck
	// from its lowest stop to its highest.
	int lifts = 0;
	for(AuScParts::const_iterator it = design->Parts().constBegin(); it != design->Parts().constEnd(); ++it)
	{
		const AuScLift* lift = dynamic_cast<const AuScLift*>(it.value());
		if(!lift)
			continue;
		AuScFaceList faces;
		lift->Faces(faces);
		AuScTriList car;
		faces.Triangles(car);
		if(car.isEmpty())
			continue;
		// The car at each stop (the stops are moves of the car from where
		// it was designed).
		AuScTriList all = car;
		for(const QString& stop : lift->DeletableStops())
		{
			const AuMatrix4x4& m = lift->StopMatrixAt(stop);
			for(const AuScTri& t : car)
			{
				const AuPoint a = m.Project(AuPoint(t.V0())), b = m.Project(AuPoint(t.V1())), c = m.Project(AuPoint(t.V2()));
				all.append(AuScTri(AuScPoint(a, 0.f, 0.f, AuPoint(0, 0, 1)), AuScPoint(b, 0.f, 0.f, AuPoint(0, 0, 1)),
						AuScPoint(c, 0.f, 0.f, AuPoint(0, 0, 1))));
			}
		}
		AuScTriList carPlaced = car;
		PlaceModel(carPlaced, plan.model);
		PlaceModel(all, plan.model);
		AuPoint cmn, cmx, mn, mx;
		extents(carPlaced, cmn, cmx);
		extents(all, mn, mx);
		const int d0 = qBound(0, int(floor((mn.z + 1.0) / plan.deckFeet)), plan.Decks() - 1);
		const int d1 = qBound(d0, int(floor((mx.z - 1.0) / plan.deckFeet)), plan.Decks() - 1);
		const QString label = lift->GroupName().isEmpty() ? QString("Lift %1").arg(lifts + 1) : roomName(lift->GroupName());
		int index = -1;
		for(int i = 0; i < plan.rooms.size(); ++i)
			if(plan.rooms[i].label == label)
				index = i;
		if(index < 0)
		{
			PlanRoom pr;
			pr.label = label;
			pr.type = building && types.contains("Public Lift") && !types.contains("Turbo Lift") ? "Public Lift" : "Turbo Lift";
			pr.colour = colours[plan.rooms.size() % 8];
			// A car taller than a deck's room (a vehicle lift).
			if(cmx.z - cmn.z > plan.deckFeet - plan.floorFeet + .5)
				pr.carFeet = cmx.z - cmn.z;
			index = plan.rooms.size();
			plan.rooms << pr;
		}
		int filled = 0;
		for(int d = d0; d <= d1; ++d)
			for(int cy = 0; cy < plan.Depth(); ++cy)
				for(int cx = 0; cx < plan.Width(); ++cx)
				{
					const QPointF c = plan.CellCentre(cx, cy);
					if(c.x() < cmn.x || c.x() > cmx.x || c.y() < cmn.y || c.y() > cmx.y)
						continue;
					for(int k = 0; k < 4; ++k)
					{
						const TriRef t(d, cx, cy, k);
						plan.SetHull(t, true);
						plan.SetRoom(t, index);
						++filled;
					}
				}
		if(filled)
			++lifts;
	}

	// Rooms too small for a cell (lift shafts, doorways) are left out.
	{
		QVector<int> used(plan.rooms.size(), 0);
		for(int d = 0; d < plan.Decks(); ++d)
			for(int cy = 0; cy < plan.Depth(); ++cy)
				for(int cx = 0; cx < plan.Width(); ++cx)
					for(int k = 0; k < 4; ++k)
					{
						const int r = plan.Room(TriRef(d, cx, cy, k));
						if(r >= 0)
							used[r] = 1;
					}
		QVector<int> newIndex(plan.rooms.size(), -1);
		QList<PlanRoom> kept;
		QStringList dropped;
		for(int r = 0; r < plan.rooms.size(); ++r)
			if(used[r])
			{
				newIndex[r] = kept.size();
				kept << plan.rooms[r];
			}
			else
				dropped << plan.rooms[r].label;
		if(!dropped.isEmpty())
		{
			for(int d = 0; d < plan.Decks(); ++d)
				for(int cy = 0; cy < plan.Depth(); ++cy)
					for(int cx = 0; cx < plan.Width(); ++cx)
						for(int k = 0; k < 4; ++k)
						{
							const TriRef t(d, cx, cy, k);
							const int r = plan.Room(t);
							if(r >= 0)
								plan.SetRoom(t, newIndex[r]);
						}
			plan.rooms = kept;
			notes << QString("%1 rooms are smaller than the plan's cells and were left out (draw them again where "
					"they belong): %2.").arg(dropped.size()).arg(dropped.join(", "));
		}
	}

	// The doors. Each door of the blueprint has a doorway void tied to it,
	// a box through the wall: thin across the wall, as wide as the door
	// along it. The door goes on the cell edges along that wall nearest the
	// box's middle, between two rooms or a room and the outside, as one row.
	// A door with no such void is placed by its own points.
	static const int dx[4] = { 0, 1, 0, -1 }, dy[4] = { -1, 0, 1, 0 };
	QHash<quint16, QPair<AuPoint, AuPoint> > doorways;
	for(AuScParts::const_iterator it = design->Parts().constBegin(); it != design->Parts().constEnd(); ++it)
		if(it.value() && it.value()->Type() == AuScPart::Part_RoomVoid && it.value()->AssociatedPartId())
		{
			AuPoint mn, mx;
			extents(placedTris(it.value()), mn, mx);
			const quint16 door = it.value()->AssociatedPartId();
			if(doorways.contains(door))
			{
				mn = mn.Min(doorways[door].first);
				mx = mx.Max(doorways[door].second);
			}
			doorways[door] = qMakePair(mn, mx);
		}
	int doors = 0, lost = 0;
	plan.doors.clear();
	for(AuScParts::const_iterator it = design->Parts().constBegin(); it != design->Parts().constEnd(); ++it)
	{
		if(!it.value() || !it.value()->IsDoor())
			continue;
		AuPoint mn, mx;
		const bool hasVoid = doorways.contains(it.key());
		if(hasVoid)
		{
			mn = doorways[it.key()].first;
			mx = doorways[it.key()].second;
		}
		else
		{
			const AuScTriList tris = placedTris(it.value());
			if(tris.isEmpty())
				continue;
			extents(tris, mn, mx);
		}
		const int deck = qBound(0, int(floor((mn.z + 1.0) / plan.deckFeet)), plan.Decks() - 1);
		QPointF c((mn.x + mx.x) / 2, (mn.y + mx.y) / 2);
		// The wall runs along y when the box is thin in x (the door's edges
		// are then E/W cell edges); with no void, both are tried.
		bool thinX = mx.x - mn.x < mx.y - mn.y;
		// A hull door's void reaches out past the hull, so its box says
		// little: its two buttons (inside and outside) point across the
		// wall, and the door's own points say where the wall is.
		if(const AuScDoor* door = dynamic_cast<const AuScDoor*>(it.value()))
		{
			AuPoint op1, op2;
			door->DoorOpLocs(op1, op2);
			const AuScPoint q1(op1, 0.f, 0.f, AuPoint(0, 0, 1)), q2(op2, 0.f, 0.f, AuPoint(0, 0, 1));
			AuScTriList ops;
			ops.append(AuScTri(q1, q1, q1));
			ops.append(AuScTri(q2, q2, q2));
			PlaceModel(ops, plan.model);
			const AuPoint a(ops[0].V0()), b(ops[1].V0());
			if(hasVoid && hypot(a.x - b.x, a.y - b.y) > 1.0)
			{
				thinX = qAbs(a.x - b.x) > qAbs(a.y - b.y);
				const AuScTriList own = placedTris(it.value());
				if(!own.isEmpty())
				{
					AuPoint omn, omx;
					extents(own, omn, omx);
					if(thinX)
						c.setX((omn.x + omx.x) / 2);
					else
						c.setY((omn.y + omx.y) / 2);
				}
			}
		}
		const double slack = plan.cellFeet;
		const int cx0 = qMax(0, int(floor((mn.x - slack) / plan.cellFeet + plan.Width() / 2.0)) - 1);
		const int cx1 = qMin(plan.Width() - 1, int(ceil((mx.x + slack) / plan.cellFeet + plan.Width() / 2.0)) + 1);
		const int cy0 = qMax(0, int(floor((mn.y - slack) / plan.cellFeet + plan.Depth() / 2.0)) - 1);
		const int cy1 = qMin(plan.Depth() - 1, int(ceil((mx.y + slack) / plan.cellFeet + plan.Depth() / 2.0)) + 1);
		struct Edge { PlanDoor door; double across; double outside; };
		QList<Edge> found;
		for(int cy = cy0; cy <= cy1; ++cy)
			for(int cx = cx0; cx <= cx1; ++cx)
				for(int k : { 1, 2 })		// Each edge once: the +x and +y edges of a cell.
				{
					if(hasVoid && (k == 1) != thinX)
						continue;
					const QPointF lo = plan.Corner(cx, cy), hi = plan.Corner(cx + 1, cy + 1);
					// Where the edge is across the wall, and its middle along it.
					const double across = k == 1 ? hi.x() : hi.y();
					const double along = k == 1 ? (lo.y() + hi.y()) / 2 : (lo.x() + hi.x()) / 2;
					const double spanLo = k == 1 ? mn.y : mn.x, spanHi = k == 1 ? mx.y : mx.x;
					if(along < spanLo - plan.cellFeet * .25 || along > spanHi + plan.cellFeet * .25)
						continue;
					const double centreAcross = k == 1 ? c.x() : c.y();
					if(qAbs(across - centreAcross) > slack)
						continue;
					const int nx = cx + dx[k], ny = cy + dy[k];
					const int here = plan.Room(TriRef(deck, cx, cy, k));
					const int there = nx < plan.Width() && ny < plan.Depth() ? plan.Room(TriRef(deck, nx, ny, (k + 2) % 4)) : -1;
					if(here == there)
						continue;
					PlanDoor door;
					door.deck = deck;
					if(here >= 0)
					{
						door.cx = cx;
						door.cy = cy;
						door.side = k;
					}
					else
					{
						door.cx = nx;
						door.cy = ny;
						door.side = (k + 2) % 4;
					}
					// How far its middle is beyond the door's width (0 within it).
					const double outside = qMax(0.0, qMax(spanLo - along, along - spanHi));
					found << Edge{ door, qAbs(across - centreAcross), outside };
				}
		if(found.isEmpty())
		{
			++lost;
			continue;
		}
		// The wall nearest the box's middle; with no void, the one line of
		// edges nearest the door.
		double best = 1e30;
		for(const Edge& e : found)
			best = qMin(best, e.across);
		// Of that wall, the edges within the door's width, or else the one
		// nearest it.
		double nearest = 1e30;
		for(const Edge& e : found)
			if(e.across <= best + .1)
				nearest = qMin(nearest, e.outside);
		const int row = plan.NewDoorRow();
		int sideKept = -1;
		for(const Edge& e : found)
		{
			if(e.across > best + .1 || e.outside > nearest + .01)
				continue;
			const int orientation = e.door.side % 2;
			if(sideKept >= 0 && orientation != sideKept)
				continue;
			sideKept = orientation;
			if(plan.DoorAt(e.door.deck, e.door.cx, e.door.cy, e.door.side) >= 0)
				continue;
			PlanDoor door = e.door;
			door.row = row;
			plan.doors << door;
		}
		++doors;
	}

	// The ladders: a ladder of the plan on each deck a ladder path of the
	// blueprint climbs from, in its cell (or the next one with a room on
	// both decks). Paths from below the lowest room floor are the ladders
	// down to the ground outside, which the plan makes by itself.
	int ladders = 0, ladderLost = 0;
	{
		double lowestFloor = 1e30;
		for(const ImportRoom& r : solids)
			lowestFloor = qMin(lowestFloor, r.mn.z);
		plan.ladders.clear();
		for(AuScParts::const_iterator it = design->Parts().constBegin(); it != design->Parts().constEnd(); ++it)
		{
			if(!it.value() || it.value()->Type() != AuScPart::Part_PathLadder)
				continue;
			const AuScTriList pts = placedTris(it.value());
			if(pts.isEmpty())
				continue;
			AuPoint mn, mx;
			extents(pts, mn, mx);
			if(mn.z < lowestFloor - 2.0)
				continue;
			const int d0 = qBound(0, int(floor((mn.z + 1.0) / plan.deckFeet)), plan.Decks() - 1);
			const int d1 = qBound(0, int(floor((mx.z + 1.0) / plan.deckFeet)), plan.Decks() - 1);
			const double x = (mn.x + mx.x) / 2, y = (mn.y + mx.y) / 2;
			const int cx = int(floor(x / plan.cellFeet + plan.Width() / 2.0)), cy = int(floor(y / plan.cellFeet + plan.Depth() / 2.0));
			for(int d = d0; d < d1; ++d)
			{
				bool placed = false;
				for(int r = 0; r <= 1 && !placed; ++r)
					for(int oy = -r; oy <= r && !placed; ++oy)
						for(int ox = -r; ox <= r && !placed; ++ox)
						{
							const int lx = cx + ox, ly = cy + oy;
							if(lx < 0 || ly < 0 || lx >= plan.Width() || ly >= plan.Depth())
								continue;
							const int lower = plan.CellRoom(d, lx, ly), upper = plan.CellRoom(d + 1, lx, ly);
							if(lower < 0 || upper < 0)
								continue;
							// A zero-G shaft is climbed without a ladder of the
							// plan (the build makes its own way up it).
							if(IsZeroGRoomType(plan.rooms[lower].type) || IsZeroGRoomType(plan.rooms[upper].type))
							{
								placed = true;
								continue;
							}
							if(plan.LadderAt(d, lx, ly) >= 0)
							{
								placed = true;		// The same ladder, from another path.
								continue;
							}
							PlanLadder ladder;
							ladder.deck = d;
							ladder.cx = lx;
							ladder.cy = ly;
							plan.ladders << ladder;
							placed = true;
							++ladders;
						}
				if(!placed)
					++ladderLost;
			}
		}
	}
	notes << QString("From the blueprint: %1 rooms over %2 triangles, %3 doors, %4 ladders, %5 lifts.").arg(plan.rooms.size())
			.arg(cells).arg(doors).arg(ladders).arg(lifts);
	if(ladderLost)
		notes << QString("%1 ladder legs of the blueprint have no room above and below in the plan and were left out.")
				.arg(ladderLost);
	if(lost)
		notes << QString("%1 doors of the blueprint are not between two rooms of the plan (or a room and the outside) "
				"and were left out.").arg(lost);
	notes << "Stations, berths and the systems are not taken over: the template furnishes the plan when it is built. "
			"Neither are stairs, windows and paint.";
	return true;
}
