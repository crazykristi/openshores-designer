#include "meshunion.h"
#include "mesh.h"
#include "auscdesign.h"
#include <QHash>
#include <QMap>
#include <QPointF>
#include <QSet>
#include <QStringList>
#include <QVector>
#include <algorithm>
#include <cmath>
#include <vector>
#include <functional>
#include <cstdio>

#ifdef SHIPGEN_HAVE_MANIFOLD
// The C interface (Apache-2.0): the C++ one needs C++17.
#include <manifold/manifoldc.h>
#endif

bool MeshUnionAvailable()
{
#ifdef SHIPGEN_HAVE_MANIFOLD
	return true;
#else
	return false;
#endif
}

namespace
{
inline double Coord(const AuPoint& p, int axis) { return axis == 0 ? p.x : axis == 1 ? p.y : p.z; }

// Faces with corners shared by place (within 'weld').
struct Indexed
{
	QVector<AuPoint>	v;
	QVector<int>		f;		// Three per face.
	QVector<int>		from;	// Each face's triangle in the list it was made from.

	int Faces() const { return f.size() / 3; }
	AuPoint Normal(int fi) const { return (v[f[fi * 3 + 1]] - v[f[fi * 3]]).Cross(v[f[fi * 3 + 2]] - v[f[fi * 3]]); }
};

Indexed MakeIndexed(const AuScTriList& tris, double weld)
{
	Indexed m;
	QHash<QString, int> ids;
	auto id = [&](const AuPoint& p) {
		const QString key = QString("%1 %2 %3").arg(qRound64(p.x / weld)).arg(qRound64(p.y / weld)).arg(qRound64(p.z / weld));
		auto it = ids.constFind(key);
		if(it != ids.constEnd())
			return it.value();
		ids.insert(key, m.v.size());
		m.v << p;
		return int(m.v.size() - 1);
	};
	for(int i = 0; i < tris.size(); ++i)
	{
		const AuScTri& t = tris.at(i);
		const int a = id(AuPoint(t.V0())), b = id(AuPoint(t.V1())), c = id(AuPoint(t.V2()));
		if(a == b || b == c || a == c)
			continue;
		m.f << a << b << c;
		m.from << i;
	}
	return m;
}

// Counts how often a ray along an axis crosses the faces: the faces put in
// a grid of columns along each axis, so a ray only looks at those in its own.
struct AxisRays
{
	const Indexed&		m;
	AuPoint				lo, hi;
	int					cells = 1;
	QVector<QVector<int> > columns[3];

	explicit AxisRays(const Indexed& mesh) : m(mesh)
	{
		lo = hi = m.v.isEmpty() ? AuPoint(0, 0, 0) : m.v.first();
		for(const AuPoint& p : m.v)
		{
			lo = lo.Min(p);
			hi = hi.Max(p);
		}
		cells = qBound(1, int(std::sqrt(m.Faces() / 4.0)), 256);
		for(int axis = 0; axis < 3; ++axis)
		{
			columns[axis].resize(cells * cells);
			for(int fi = 0; fi < m.Faces(); ++fi)
			{
				int c0[2] = { cells, cells }, c1[2] = { -1, -1 };
				for(int j = 0; j < 3; ++j)
					for(int d = 0; d < 2; ++d)
					{
						const int c = Cell(m.v[m.f[fi * 3 + j]], (axis + 1 + d) % 3);
						c0[d] = qMin(c0[d], c);
						c1[d] = qMax(c1[d], c);
					}
				for(int u = c0[0]; u <= c1[0]; ++u)
					for(int w = c0[1]; w <= c1[1]; ++w)
						columns[axis][w * cells + u] << fi;
			}
		}
	}
	int Cell(const AuPoint& p, int axis) const
	{
		const double span = Coord(hi, axis) - Coord(lo, axis);
		if(span <= 0)
			return 0;
		return qBound(0, int((Coord(p, axis) - Coord(lo, axis)) / span * cells), cells - 1);
	}
	// The faces crossed going from 'o' along 'axis', up or down ('sign'),
	// not counting face 'skip'.
	int Crossings(const AuPoint& o, int axis, int sign, int skip, double tol) const
	{
		const int ua = (axis + 1) % 3, wa = (axis + 2) % 3;
		const double ou = Coord(o, ua), ow = Coord(o, wa);
		int count = 0;
		for(int fi : columns[axis][Cell(o, wa) * cells + Cell(o, ua)])
		{
			if(fi == skip)
				continue;
			const AuPoint& a = m.v[m.f[fi * 3]];
			const AuPoint& b = m.v[m.f[fi * 3 + 1]];
			const AuPoint& c = m.v[m.f[fi * 3 + 2]];
			auto side = [&](const AuPoint& p, const AuPoint& q) {
				return (Coord(q, ua) - Coord(p, ua)) * (ow - Coord(p, wa)) - (Coord(q, wa) - Coord(p, wa)) * (ou - Coord(p, ua));
			};
			const double s0 = side(a, b), s1 = side(b, c), s2 = side(c, a);
			if(!((s0 >= 0 && s1 >= 0 && s2 >= 0) || (s0 <= 0 && s1 <= 0 && s2 <= 0)))
				continue;
			const AuPoint n = (b - a).Cross(c - a);
			const double nk = Coord(n, axis);
			if(std::fabs(nk) < 1e-15)
				continue;		// Along the ray.
			const double t = (n.Dot(a) - (n.x * o.x + n.y * o.y + n.z * o.z)) / nk;
			if(t * sign > tol)
				++count;
		}
		return count;
	}
};

// The sheets: faces joined through edges that exactly two faces share,
// each sheet's faces turned to go one way round. 'sheet' gets each face's
// sheet, 'turn' whether it is to be turned over; returns the sheets.
int FindSheets(const Indexed& m, QVector<int>& sheet, QVector<char>& turn)
{
	const int nf = m.Faces();
	const qint64 nv = m.v.size();
	QHash<qint64, QVector<int> > byEdge;
	for(int fi = 0; fi < nf; ++fi)
		for(int j = 0; j < 3; ++j)
		{
			const int a = m.f[fi * 3 + j], b = m.f[fi * 3 + (j + 1) % 3];
			byEdge[qint64(qMin(a, b)) * nv + qMax(a, b)] << fi;
		}
	auto runs = [&m](int fi, int a, int b) {
		for(int j = 0; j < 3; ++j)
			if(m.f[fi * 3 + j] == a && m.f[fi * 3 + (j + 1) % 3] == b)
				return true;
		return false;
	};
	sheet.fill(-1, nf);
	turn.fill(0, nf);
	int sheets = 0;
	QVector<int> stack;
	for(int start = 0; start < nf; ++start)
	{
		if(sheet[start] >= 0)
			continue;
		sheet[start] = sheets;
		stack << start;
		while(!stack.isEmpty())
		{
			const int fi = stack.takeLast();
			for(int j = 0; j < 3; ++j)
			{
				const int a = m.f[fi * 3 + j], b = m.f[fi * 3 + (j + 1) % 3];
				const QVector<int>& faces = byEdge.value(qint64(qMin(a, b)) * nv + qMax(a, b));
				if(faces.size() != 2)
					continue;
				const int g = faces[0] == fi ? faces[1] : faces[0];
				if(g == fi || sheet[g] >= 0)
					continue;
				// This face goes a to b (turned or not); the other has to go b to a.
				const bool thisAb = !turn[fi];
				turn[g] = runs(g, a, b) == thisAb ? 1 : 0;
				sheet[g] = sheets;
				stack << g;
			}
		}
		++sheets;
	}
	return sheets;
}

// Each sheet turned to face out: from a few of its biggest faces, a ray
// from a point on the face goes the way the face looks (along the axis
// nearest to it); crossing the rest an even number of times, it started
// outside, and the face looks out. The faces vote by their size.
void FaceSheetsOut(const Indexed& m, const QVector<int>& sheet, QVector<char>& turn, int sheets)
{
	if(sheets == 0)
		return;
	AuPoint lo = m.v.first(), hi = lo;
	for(const AuPoint& p : m.v)
	{
		lo = lo.Min(p);
		hi = hi.Max(p);
	}
	const double tol = qMax(1e-12, (hi - lo).Length() * 1e-9);
	QVector<QVector<QPair<double, int> > > biggest(sheets);
	for(int fi = 0; fi < m.Faces(); ++fi)
		biggest[sheet[fi]] << qMakePair(m.Normal(fi).Length(), fi);
	const AxisRays rays(m);
	for(int s = 0; s < sheets; ++s)
	{
		QVector<QPair<double, int> >& faces = biggest[s];
		const int samples = qMin(9, int(faces.size()));
		std::partial_sort(faces.begin(), faces.begin() + samples, faces.end(),
				[](const QPair<double, int>& x, const QPair<double, int>& y) { return x.first > y.first; });
		double vote = 0;
		for(int k = 0; k < samples; ++k)
		{
			const int fi = faces[k].second;
			if(faces[k].first <= 0)
				break;
			AuPoint n = m.Normal(fi);
			if(turn[fi])
				n = n * -1.0;
			// Not the middle: a ray from there runs along the faces' edges more often.
			const AuPoint p = m.v[m.f[fi * 3]] * 0.3141 + m.v[m.f[fi * 3 + 1]] * 0.2718 + m.v[m.f[fi * 3 + 2]] * 0.4141;
			int axis = 0;
			for(int d = 1; d < 3; ++d)
				if(std::fabs(Coord(n, d)) > std::fabs(Coord(n, axis)))
					axis = d;
			const int crossings = rays.Crossings(p, axis, Coord(n, axis) > 0 ? 1 : -1, fi, tol);
			vote += crossings % 2 == 0 ? faces[k].first : -faces[k].first;
		}
		if(vote < 0)
			for(int fi = 0; fi < m.Faces(); ++fi)
				if(sheet[fi] == s)
					turn[fi] = !turn[fi];
	}
}

AuScTriList Turned(const AuScTriList& tris, const Indexed& m, const QVector<char>& turn)
{
	AuScTriList out = tris;
	for(int fi = 0; fi < m.Faces(); ++fi)
		if(turn[fi])
		{
			const AuScTri& t = tris.at(m.from[fi]);
			out[m.from[fi]] = AuScTri(t.V0(), t.V2(), t.V1());
		}
	return out;
}

double ModelSize(const AuScTriList& tris)
{
	AuPoint lo, hi;
	MeshExtents(tris, lo, hi);
	return (hi - lo).Length();
}

// Whether a closed shell, turned outward, faces out everywhere: from a few
// of its biggest faces, rays the way they look cross the rest an even number
// of times. Where its surface cuts through itself (a lid across a hole that
// is not flat, a piece folded through itself), faces look into it, and the
// join keeps them so: the game, which shows a face from one side only, then
// shows a hole there. A ray along an edge may count wrong, so one in four
// may disagree.
bool FacesOut(const Indexed& m)
{
	if(m.Faces() < 4)
		return true;
	AuPoint lo = m.v.first(), hi = lo;
	for(const AuPoint& p : m.v)
	{
		lo = lo.Min(p);
		hi = hi.Max(p);
	}
	const double tol = qMax(1e-12, (hi - lo).Length() * 1e-9);
	// The biggest faces, and some spread over the rest.
	QVector<QPair<double, int> > faces;
	for(int fi = 0; fi < m.Faces(); ++fi)
		faces << qMakePair(m.Normal(fi).Length(), fi);
	const int biggest = qMin(8, int(faces.size()));
	std::partial_sort(faces.begin(), faces.begin() + biggest, faces.end(),
			[](const QPair<double, int>& x, const QPair<double, int>& y) { return x.first > y.first; });
	QVector<int> chosen;
	for(int k = 0; k < biggest; ++k)
		chosen << faces[k].second;
	for(int k = 1; k <= 8 && m.Faces() > biggest; ++k)
		chosen << faces[biggest + (m.Faces() - biggest - 1) * k / 8].second;
	const AxisRays rays(m);
	int inward = 0, cast = 0;
	for(int fi : chosen)
	{
		if(m.Normal(fi).Length() <= 0)
			continue;
		const AuPoint n = m.Normal(fi);
		const AuPoint p = m.v[m.f[fi * 3]] * 0.3141 + m.v[m.f[fi * 3 + 1]] * 0.2718 + m.v[m.f[fi * 3 + 2]] * 0.4141;
		int axis = 0;
		for(int d = 1; d < 3; ++d)
			if(std::fabs(Coord(n, d)) > std::fabs(Coord(n, axis)))
				axis = d;
		++cast;
		if(rays.Crossings(p, axis, Coord(n, axis) > 0 ? 1 : -1, fi, tol) % 2 != 0)
			++inward;
	}
	return inward * 4 <= cast;
}
}	// namespace

AuScTriList OrientSheets(const AuScTriList& tris)
{
	if(tris.isEmpty())
		return tris;
	const Indexed m = MakeIndexed(tris, qMax(1e-9, ModelSize(tris) * 1e-7));
	if(m.Faces() == 0)
		return tris;
	QVector<int> sheet;
	QVector<char> turn;
	const int sheets = FindSheets(m, sheet, turn);
	FaceSheetsOut(m, sheet, turn, sheets);
	return Turned(tris, m, turn);
}

AuScTriList LidHoles(const AuScTriList& tris)
{
	if(tris.isEmpty())
		return tris;
	const Indexed m = MakeIndexed(tris, qMax(1e-9, ModelSize(tris) * 1e-7));
	const qint64 nv = m.v.size();
	QHash<qint64, int> uses;		// Undirected edge -> faces.
	for(int fi = 0; fi < m.Faces(); ++fi)
		for(int j = 0; j < 3; ++j)
		{
			const int a = m.f[fi * 3 + j], b = m.f[fi * 3 + (j + 1) % 3];
			++uses[qint64(qMin(a, b)) * nv + qMax(a, b)];
		}
	// The edges of the holes, each the way its face goes round.
	QMap<int, QVector<int> > out;
	for(int fi = 0; fi < m.Faces(); ++fi)
		for(int j = 0; j < 3; ++j)
		{
			const int a = m.f[fi * 3 + j], b = m.f[fi * 3 + (j + 1) % 3];
			if(uses.value(qint64(qMin(a, b)) * nv + qMax(a, b)) == 1)
				out[a] << b;
		}
	if(out.isEmpty())
		return tris;
	AuScTriList lidded = tris;
	auto add = [&](int a, int b, int c) {
		const AuPoint n = (m.v[b] - m.v[a]).Cross(m.v[c] - m.v[a]);
		lidded.append(AuScTri(AuScPoint(m.v[a], 0.f, 0.f, n), AuScPoint(m.v[b], 0.f, 0.f, n), AuScPoint(m.v[c], 0.f, 0.f, n)));
	};
	// Round each hole, then a lid over it the other way round, cut into
	// triangles in its own plane (ears cut off one by one), so a hole that is
	// not round (an L, a slot) gets a lid that stays inside its edge. A lid
	// from the edge to the middle crosses itself there, and the piece then
	// cuts through itself.
	while(!out.isEmpty())
	{
		auto first = out.begin();
		QVector<int> loop;
		int at = first.key();
		const int start = at;
		while(true)
		{
			auto it = out.find(at);
			if(it == out.end() || it.value().isEmpty())
				break;
			const int next = it.value().takeFirst();
			if(it.value().isEmpty())
				out.erase(it);
			loop << at;
			at = next;
			if(at == start)
				break;
		}
		if(loop.size() < 3 || at != start)
			continue;		// Not round: left open.
		std::reverse(loop.begin(), loop.end());
		// The lid's plane: its normal by Newell's rule.
		AuPoint normal(0, 0, 0);
		for(int i = 0; i < loop.size(); ++i)
		{
			const AuPoint& p = m.v[loop[i]];
			const AuPoint& q = m.v[loop[(i + 1) % loop.size()]];
			normal = normal + AuPoint((p.y - q.y) * (p.z + q.z), (p.z - q.z) * (p.x + q.x), (p.x - q.x) * (p.y + q.y));
		}
		const double length = normal.Length();
		QVector<int> left = loop;
		if(length > 1e-15)
		{
			const AuPoint n = normal / length;
			const AuPoint u = (std::fabs(n.x) < 0.9 ? AuPoint(1, 0, 0) : AuPoint(0, 1, 0)).Cross(n);
			const AuPoint ue = u / u.Length();
			const AuPoint ve = n.Cross(ue);
			auto flat = [&](int i) { return QPointF(m.v[i].Dot(ue), m.v[i].Dot(ve)); };
			auto turn = [](const QPointF& a, const QPointF& b, const QPointF& c) {
				return (b.x() - a.x()) * (c.y() - a.y()) - (b.y() - a.y()) * (c.x() - a.x());
			};
			int guard = 0;
			while(left.size() > 3 && guard < left.size())
			{
				bool cut = false;
				for(int i = 0; i < left.size() && !cut; ++i)
				{
					const int ia = left[(i + left.size() - 1) % left.size()], ib = left[i], ic = left[(i + 1) % left.size()];
					const QPointF a = flat(ia), b = flat(ib), c = flat(ic);
					if(turn(a, b, c) <= 0)
						continue;		// Not convex here.
					bool inside = false;
					for(int j : left)
					{
						if(j == ia || j == ib || j == ic)
							continue;
						const QPointF p = flat(j);
						if(turn(a, b, p) >= 0 && turn(b, c, p) >= 0 && turn(c, a, p) >= 0)
						{
							inside = true;
							break;
						}
					}
					if(inside)
						continue;
					add(ia, ib, ic);
					left.removeAt(i);
					cut = true;
				}
				guard = cut ? 0 : guard + 1;
				if(!cut)
					break;
			}
		}
		if(left.size() == 3)
			add(left[0], left[1], left[2]);
		else if(left.size() > 3)
		{
			// No ear (the edge crosses itself seen flat): to its middle.
			AuPoint middle(0, 0, 0);
			for(int i : left)
				middle = middle + m.v[i];
			middle = middle / double(left.size());
			const AuScPoint c(middle, 0.f, 0.f, normal);
			for(int i = 0; i < left.size(); ++i)
			{
				const AuPoint& a = m.v[left[i]];
				const AuPoint& b = m.v[left[(i + 1) % left.size()]];
				lidded.append(AuScTri(AuScPoint(a, 0.f, 0.f, normal), AuScPoint(b, 0.f, 0.f, normal), c));
			}
		}
	}
	return lidded;
}

#ifdef SHIPGEN_HAVE_MANIFOLD
namespace
{
struct Key
{
	double x, y, z;
	bool operator==(const Key& o) const { return x == o.x && y == o.y && z == o.z; }
};
inline uint qHash(const Key& k, uint seed = 0)
{
	return ::qHash(QByteArray::fromRawData(reinterpret_cast<const char*>(&k), sizeof(k)), seed);
}
inline Key KeyOf(const AuScPoint& p) { return Key{ p.x, p.y, p.z }; }

// Every edge has one face each way along it.
bool Closed(const AuScTriList& tris)
{
	QHash<QPair<int, int>, int> edges;	// Directed edge -> count.
	QHash<Key, int> ids;
	auto id = [&ids](const AuScPoint& p) { return ids.insert(KeyOf(p), ids.value(KeyOf(p), ids.size())).value(); };
	for(const AuScTri& t : tris)
	{
		const int v[3] = { id(t.V0()), id(t.V1()), id(t.V2()) };
		if(v[0] == v[1] || v[1] == v[2] || v[0] == v[2])
			continue;
		for(int i = 0; i < 3; ++i)
			++edges[qMakePair(v[i], v[(i + 1) % 3])];
	}
	for(auto it = edges.constBegin(); it != edges.constEnd(); ++it)
		if(it.value() != 1 || edges.value(qMakePair(it.key().second, it.key().first)) != 1)
			return false;
	return !edges.isEmpty();
}

// An indexed closed piece as a Manifold, its corners taken as they are (not
// joined by place); 0 if Manifold does not take it. Each shell (faces joined
// through corners: a piece pulled apart where it touches itself is several)
// is turned outward and made a solid on its own, and the shells are joined:
// where one goes into another (the parts of a piece folded into itself), a
// single solid of both would keep the faces inside, which the game then
// shows from the wrong side. A shell thinner on average than 'thinnest' (a
// band of a single surface closed by its lid onto itself) is no solid and is
// left out; a shell whose faces do not face out (a lid cutting through it)
// refuses the piece. 'thin' counts the shells left out.
ManifoldManifold* IndexedToManifold(const QVector<AuPoint>& points, const QVector<int>& corners, double thinnest,
		int* thin = 0)
{
	QVector<int> parent(points.size());
	for(int i = 0; i < parent.size(); ++i)
		parent[i] = i;
	auto find = [&parent](int a) {
		while(parent[a] != a)
			a = parent[a] = parent[parent[a]];
		return a;
	};
	for(int f = 0; f + 2 < corners.size(); f += 3)
		for(int j = 1; j < 3; ++j)
			parent[find(corners[f + j])] = find(corners[f]);
	QHash<int, QVector<int> > shells;
	QHash<int, double> volume, area;
	for(int f = 0; f + 2 < corners.size(); f += 3)
	{
		const int root = find(corners[f]);
		const AuPoint &a = points[corners[f]], &b = points[corners[f + 1]], &c = points[corners[f + 2]];
		shells[root] << corners[f] << corners[f + 1] << corners[f + 2];
		volume[root] += a.Dot(b.Cross(c)) / 6;
		area[root] += (b - a).Cross(c - a).Length() / 2;
	}
	ManifoldManifoldVec* solids = manifold_manifold_empty_vec(manifold_alloc_manifold_vec());
	bool refused = false;
	for(auto it = shells.begin(); it != shells.end() && !refused; ++it)
	{
		QVector<int>& shell = it.value();
		const double held = volume.value(it.key());
		if(std::fabs(held) < area.value(it.key()) / 2 * thinnest)
		{
			if(thin)
				++*thin;
			continue;
		}
		if(held < 0)
			for(int f = 0; f + 2 < shell.size(); f += 3)
				std::swap(shell[f + 1], shell[f + 2]);
		// The shell's own corners, numbered from 0.
		QHash<int, int> own;
		Indexed one;
		for(int c : shell)
		{
			auto at = own.constFind(c);
			if(at == own.constEnd())
			{
				at = own.insert(c, own.size());
				one.v << points[c];
			}
			one.f << at.value();
		}
		if(!FacesOut(one))
		{
			refused = true;
			break;
		}
		std::vector<double> verts;
		for(const AuPoint& p : one.v)
			verts.insert(verts.end(), { p.x, p.y, p.z });
		std::vector<uint64_t> tris(one.f.begin(), one.f.end());
		ManifoldMeshGL64* gl = manifold_meshgl64(manifold_alloc_meshgl64(), verts.data(), one.v.size(), 3, tris.data(),
				tris.size() / 3);
		ManifoldManifold* m = manifold_of_meshgl64(manifold_alloc_manifold(), gl);
		manifold_delete_meshgl64(gl);
		refused = manifold_status(m) != MANIFOLD_NO_ERROR;
		if(!refused && !manifold_is_empty(m))
			manifold_manifold_vec_push_back(solids, m);
		manifold_delete_manifold(m);
	}
	ManifoldManifold* m = 0;
	if(!refused && manifold_manifold_vec_length(solids) > 0)
		m = manifold_batch_boolean(manifold_alloc_manifold(), solids, MANIFOLD_ADD);
	manifold_delete_manifold_vec(solids);
	if(m && (manifold_status(m) != MANIFOLD_NO_ERROR || manifold_is_empty(m) || manifold_volume(m) <= 0))
	{
		manifold_delete_manifold(m);
		m = 0;
	}
	return m;
}

// A closed piece as a Manifold, turned outward; 0 if it is not a solid
// Manifold takes. The caller deletes it.
ManifoldManifold* ToManifold(const AuScTriList& piece, double thinnest, int* thin = 0)
{
	QVector<AuPoint> points;
	QVector<int> corners;
	QHash<Key, int> ids;
	for(const AuScTri& t : piece)
	{
		int v[3];
		int j = 0;
		for(const AuScPoint* p : { &t.V0(), &t.V1(), &t.V2() })
		{
			auto it = ids.constFind(KeyOf(*p));
			if(it == ids.constEnd())
			{
				it = ids.insert(KeyOf(*p), points.size());
				points << AuPoint(*p);
			}
			v[j++] = it.value();
		}
		if(v[0] != v[1] && v[1] != v[2] && v[0] != v[2])
			corners << v[0] << v[1] << v[2];
	}
	return IndexedToManifold(points, corners, thinnest, thin);
}
}	// namespace
#endif

bool UnionPieces(const AuScTriList& tris, QVector<AuPoint>& points, QVector<int>& corners, MeshUnionReport& report,
		const PieceCloser& closer, AuScTriList* thinOut, const QVector<QPair<AuPoint, AuPoint> >* plug)
{
	points.clear();
	corners.clear();
	report = MeshUnionReport();
#ifndef SHIPGEN_HAVE_MANIFOLD
	Q_UNUSED(tris);
	Q_UNUSED(closer);
	Q_UNUSED(thinOut);
	Q_UNUSED(plug);
	report.why = "shipgen was built without the Manifold library";
	return false;
#else
	if(tris.isEmpty())
	{
		report.why = "the model has no faces";
		return false;
	}
	report.faces = tris.size();
	const bool debug = !qgetenv("SHIPGEN_DEBUG").isEmpty();
	// Corners a ten millionth of the model's size apart are one, as the
	// model's own faces are joined first (DirectModelMesh).
	const double size = ModelSize(tris);
	const Indexed all = MakeIndexed(tris, qMax(1e-9, size * 1e-7));

	// The pieces: faces joined by shared corners, their corners put on one
	// place each, so a piece's faces meet exactly.
	QVector<int> parent(all.v.size());
	for(int i = 0; i < parent.size(); ++i)
		parent[i] = i;
	auto find = [&parent](int a) {
		while(parent[a] != a)
			a = parent[a] = parent[parent[a]];
		return a;
	};
	for(int fi = 0; fi < all.Faces(); ++fi)
		for(int j = 1; j < 3; ++j)
			parent[find(all.f[fi * 3 + j])] = find(all.f[fi * 3]);
	QHash<int, int> pieceOf;
	QVector<AuScTriList> pieces;
	for(int fi = 0; fi < all.Faces(); ++fi)
	{
		const int root = find(all.f[fi * 3]);
		auto it = pieceOf.constFind(root);
		if(it == pieceOf.constEnd())
		{
			it = pieceOf.insert(root, pieces.size());
			pieces << AuScTriList();
		}
		const AuScTri& t = tris.at(all.from[fi]);
		const AuPoint* p[3] = { &all.v[all.f[fi * 3]], &all.v[all.f[fi * 3 + 1]], &all.v[all.f[fi * 3 + 2]] };
		pieces[it.value()].append(AuScTri(AuScPoint(*p[0], 0.f, 0.f, t.V0().m_N), AuScPoint(*p[1], 0.f, 0.f, t.V1().m_N),
				AuScPoint(*p[2], 0.f, 0.f, t.V2().m_N)));
	}
	report.pieces = pieces.size();

	// A shell thinner on average than three ten-thousandths of the model's
	// size (a tenth of a foot on a ship 300 ft long) is a band of a single
	// surface, which a lid only closes onto itself: no solid, and the join
	// goes wrong round it. A thousandth took out most of a destroyer's
	// detail; a ten-thousandth left twice the faces looking inward.
	const double thinnest = size * 3e-4;
	int thinShells = 0;		// Left out of the piece being closed.
	// A piece not closed as it is: its sheets turned outward, then closed by
	// the caller (lids, slits zipped, where it touches itself pulled apart),
	// or with lids here.
	bool onlyTurned = false;
	auto close = [&](const AuScTriList& piece) -> ManifoldManifold* {
		const AuScTriList facing = OrientSheets(piece);
		onlyTurned = Closed(facing);
		if(onlyTurned)
			if(ManifoldManifold* m = ToManifold(facing, thinnest, &thinShells))
				return m;
		onlyTurned = false;
		if(closer)
		{
			QVector<AuPoint> pv;
			QVector<int> pf;
			if(closer(facing, pv, pf))
				if(ManifoldManifold* m = IndexedToManifold(pv, pf, thinnest, &thinShells))
					return m;
		}
		const AuScTriList lidded = OrientSheets(LidHoles(facing));
		return Closed(lidded) ? ToManifold(lidded, thinnest, &thinShells) : 0;
	};

	ManifoldManifoldVec* solids = manifold_manifold_empty_vec(manifold_alloc_manifold_vec());
	int pieceFaces = 0;
	auto keep = [&](ManifoldManifold* m) {
		if(debug && pieceFaces >= 5000)
			fprintf(stderr, "union: piece of %d faces holds %.0f\n", pieceFaces, manifold_volume(m));
		manifold_manifold_vec_push_back(solids, m);
		manifold_delete_manifold(m);
	};
	for(const AuScTriList& piece : pieces)
	{
		pieceFaces = piece.size();
		thinShells = 0;
		onlyTurned = false;
		if(Closed(piece))
			if(ManifoldManifold* m = ToManifold(piece, thinnest, &thinShells))
			{
				keep(m);
				continue;
			}
		if(ManifoldManifold* m = close(piece))
		{
			++(onlyTurned ? report.turned : report.lidded);
			keep(m);
			continue;
		}
		// Still not closed: a piece folded into itself where no pairing of
		// its faces round an edge closes it (edges of four faces that cross).
		// Each of its sheets is closed on its own, and they are joined with
		// the rest: where sheets only touched, the join puts them together
		// again.
		const Indexed m = MakeIndexed(piece, qMax(1e-9, size * 1e-7));
		QVector<int> sheet;
		QVector<char> turn;
		const int sheets = m.Faces() > 0 ? FindSheets(m, sheet, turn) : 0;
		QVector<AuScTriList> parts(sheets);
		for(int fi = 0; fi < m.Faces(); ++fi)
			parts[sheet[fi]].append(piece.at(m.from[fi]));
		int closedFaces = 0, partsLeft = 0;
		QVector<ManifoldManifold*> made;
		for(const AuScTriList& part : parts)
		{
			ManifoldManifold* s = sheets > 1 && part.size() >= 4 ? close(part) : 0;
			if(s)
			{
				made << s;
				closedFaces += part.size();
			}
			else
				++partsLeft;
		}
		// Most of it, or it is left out: a piece closed in bits that are not
		// most of it would be a different shape.
		if(!made.isEmpty() && closedFaces >= piece.size() * 0.9)
		{
			++report.split;
			for(ManifoldManifold* s : made)
				keep(s);
			if(debug && piece.size() >= 200)
				fprintf(stderr, "union: piece of %d faces closed sheet by sheet (%d sheets, %d left out)\n", int(piece.size()),
						sheets, partsLeft);
			continue;
		}
		for(ManifoldManifold* s : made)
			manifold_delete_manifold(s);
		// A band with no thickness: no part of the hull, as the flat sheets
		// are not (TakeSheets).
		if(thinShells > 0)
		{
			++report.thin;
			// Kept for the caller to draw (a plain part, as the sheets are),
			// each face once: a closed band has every face twice, one
			// turned over.
			if(thinOut)
			{
				QSet<QString> seen;
				for(const AuScTri& t : piece)
				{
					QStringList corners3;
					for(const AuPoint& p : { AuPoint(t.V0()), AuPoint(t.V1()), AuPoint(t.V2()) })
						corners3 << QString("%1 %2 %3").arg(p.x, 0, 'g', 12).arg(p.y, 0, 'g', 12).arg(p.z, 0, 'g', 12);
					corners3.sort();
					if(seen.contains(corners3.join('|')))
						continue;
					seen.insert(corners3.join('|'));
					thinOut->append(t);
					++report.thinFaces;
				}
			}
			continue;
		}
		++report.dropped;
		report.droppedFaces += piece.size();
		if(debug && piece.size() >= 200)
			fprintf(stderr, "union: piece of %d faces left out (%d sheets, %d of their faces closed)\n", int(piece.size()),
					sheets, closedFaces);
		if(piece.size() >= 1000 && !qgetenv("SHIPGEN_UNION_DUMP").isEmpty())
		{
			QString error;
			SaveMeshFile(QString("%1/piece-%2.stl").arg(QString::fromLocal8Bit(qgetenv("SHIPGEN_UNION_DUMP"))).arg(piece.size()),
					piece, error);
		}
	}
	if(manifold_manifold_vec_length(solids) == 0)
	{
		manifold_delete_manifold_vec(solids);
		report.why = "none of its pieces could be closed";
		return false;
	}
	// Blocks filling the inside (the caller's "fill hollow models").
	if(plug)
		for(const QPair<AuPoint, AuPoint>& box : *plug)
		{
			ManifoldManifold* cube = manifold_cube(manifold_alloc_manifold(), box.second.x - box.first.x,
					box.second.y - box.first.y, box.second.z - box.first.z, 0);
			ManifoldManifold* put = manifold_translate(manifold_alloc_manifold(), cube, box.first.x, box.first.y, box.first.z);
			manifold_delete_manifold(cube);
			manifold_manifold_vec_push_back(solids, put);
			manifold_delete_manifold(put);
		}
	ManifoldManifold* joined = manifold_batch_boolean(manifold_alloc_manifold(), solids, MANIFOLD_ADD);
	manifold_delete_manifold_vec(solids);
	if(manifold_status(joined) != MANIFOLD_NO_ERROR || manifold_is_empty(joined))
	{
		manifold_delete_manifold(joined);
		report.why = "joining its pieces failed";
		return false;
	}
	ManifoldMeshGL64* gl = manifold_get_meshgl64(manifold_alloc_meshgl64(), joined);
	manifold_delete_manifold(joined);
	const size_t numProp = manifold_meshgl64_num_prop(gl);
	std::vector<double> props(manifold_meshgl64_vert_properties_length(gl));
	std::vector<uint64_t> triVerts(manifold_meshgl64_tri_length(gl));
	manifold_meshgl64_vert_properties(props.data(), gl);
	manifold_meshgl64_tri_verts(triVerts.data(), gl);
	manifold_delete_meshgl64(gl);
	for(size_t i = 0; numProp >= 3 && i + 2 < props.size(); i += numProp)
		points << AuPoint(props[i], props[i + 1], props[i + 2]);
	for(uint64_t v : triVerts)
		corners << int(v);
	if(!qgetenv("SHIPGEN_UNION_DUMP").isEmpty())
	{
		AuScTriList joinedTris;
		for(int f = 0; f + 2 < corners.size(); f += 3)
		{
			const AuPoint n = (points[corners[f + 1]] - points[corners[f]]).Cross(points[corners[f + 2]] - points[corners[f]]);
			joinedTris.append(AuScTri(AuScPoint(points[corners[f]], 0.f, 0.f, n), AuScPoint(points[corners[f + 1]], 0.f, 0.f, n),
					AuScPoint(points[corners[f + 2]], 0.f, 0.f, n)));
		}
		QString error;
		SaveMeshFile(QString("%1/joined.stl").arg(QString::fromLocal8Bit(qgetenv("SHIPGEN_UNION_DUMP"))), joinedTris, error);
	}
	return !corners.isEmpty();
#endif
}
