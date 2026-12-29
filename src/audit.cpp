//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
// shipgen - exact containment checks against the hull triangles.
//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|

#include "audit.h"

#include <functional>

#include <QHash>
#include <QPair>
#include <QSet>
#include <algorithm>
#include <cmath>

#include "auscparts.h"

namespace {

//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
// A vertex rounded to 0.0001 feet, so that the same corner coming from two
// triangles is recognised as one point.

struct VertexKey
{
	qint64	x = 0;
	qint64	y = 0;
	qint64	z = 0;
};

inline bool operator==(const VertexKey& a, const VertexKey& b)
{
	return a.x == b.x && a.y == b.y && a.z == b.z;
}

inline uint qHash(const VertexKey& k, uint seed = 0)
{
	return ::qHash(k.x, seed) ^ (::qHash(k.y, seed + 1) << 1) ^ (::qHash(k.z, seed + 2) << 2);
}

VertexKey KeyOf(const AuPoint& p)
{
	VertexKey k;
	k.x = qint64(qRound64(p.x * 1000000.));
	k.y = qint64(qRound64(p.y * 1000000.));
	k.z = qint64(qRound64(p.z * 1000000.));
	return k;
}

double Axis(const AuPoint& p, int axis)
{
	return axis == 0 ? p.x : axis == 1 ? p.y : p.z;
}

//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
// Ray / triangle intersection. The triangle is hit when the ray passes
// through its inside; a hit exactly at the origin is reported separately so
// that the caller can avoid trusting a parity count there.

bool RayHitsTriangle(const AuPoint& origin, const AuPoint& direction,
		const AuPoint& a, const AuPoint& b, const AuPoint& c,
		bool& onSurface)
{
	const AuPoint edge1 = b - a;
	const AuPoint edge2 = c - a;
	const AuPoint pvec = direction.Cross(edge2);
	const double det = edge1.Dot(pvec);
	if(std::fabs(det) < 1e-12)
		return false;						// Parallel.

	const double inv = 1. / det;
	const AuPoint tvec = origin - a;
	const double u = tvec.Dot(pvec) * inv;
	if(u < 0. || u > 1.)
		return false;

	const AuPoint qvec = tvec.Cross(edge1);
	const double v = direction.Dot(qvec) * inv;
	if(v < 0. || u + v > 1.)
		return false;

	const double t = edge2.Dot(qvec) * inv;
	if(std::fabs(t) < 1e-9)
	{
		onSurface = true;					// The origin is on the triangle.
		return false;
	}
	return t > 0.;							// Behind the ray does not count.
}

// A handful of directions with no axis or half-axis in common, so that a ray
// is very unlikely to run exactly along an edge of the model.
const double kDirections[7][3] =
{
	{ 0.3420201433, 0.8660254038, 0.3665012260 },
	{ -0.6427876097, 0.4226182617, 0.6502878402 },
	{ 0.7071067812, 0.3, 0.6390096504 },
	{ -0.3, 0.8, 0.5196152423 },
	{ 0.5, -0.5, 0.7071067812 },
	{ 0.123456789, 0.987654321, 0.098765432 },
	{ -0.7654321, 0.1234567, 0.6324555 }
};

// Separating axis test between a triangle and an axis aligned box. This is
// the test from Akenine-Moller, "Fast 3D Triangle-Box Overlap Testing". When
// no separating axis exists the two overlap.
bool TriangleHitsBox(const AuPoint& a, const AuPoint& b, const AuPoint& c,
		const AuPoint& mn, const AuPoint& mx)
{
	const AuPoint centre((mn.x + mx.x) / 2, (mn.y + mx.y) / 2, (mn.z + mx.z) / 2);
	const AuPoint half((mx.x - mn.x) / 2, (mx.y - mn.y) / 2, (mx.z - mn.z) / 2);
	if(half.x <= 0 || half.y <= 0 || half.z <= 0)
		return false;

	const AuPoint v[3] = { a - centre, b - centre, c - centre };

	// The three box axes.
	for(int axis = 0; axis < 3; ++axis)
	{
		const double lo = qMin(Axis(v[0], axis), qMin(Axis(v[1], axis), Axis(v[2], axis)));
		const double hi = qMax(Axis(v[0], axis), qMax(Axis(v[1], axis), Axis(v[2], axis)));
		if(lo > Axis(half, axis) || hi < -Axis(half, axis))
			return false;
	}

	// The triangle's own plane.
	const AuPoint e0 = v[1] - v[0];
	const AuPoint e1 = v[2] - v[0];
	const AuPoint normal = e0.Cross(e1);
	const double d = normal.Dot(v[0]);
	const double r = half.x * std::fabs(normal.x) + half.y * std::fabs(normal.y) +
			half.z * std::fabs(normal.z);
	if(std::fabs(d) > r)
		return false;

	// Nine cross products of a triangle edge and a box axis.
	const AuPoint edges[3] = { e0, v[2] - v[1], v[0] - v[2] };
	const AuPoint axes[3] = { AuPoint(1, 0, 0), AuPoint(0, 1, 0), AuPoint(0, 0, 1) };
	for(int e = 0; e < 3; ++e)
	{
		for(int axis = 0; axis < 3; ++axis)
		{
			const AuPoint sep = edges[e].Cross(axes[axis]);
			double lo = sep.Dot(v[0]);
			double hi = lo;
			for(int i = 1; i < 3; ++i)
			{
				const double p = sep.Dot(v[i]);
				lo = qMin(lo, p);
				hi = qMax(hi, p);
			}
			const double rad = half.x * std::fabs(sep.x) + half.y * std::fabs(sep.y) +
					half.z * std::fabs(sep.z);
			if(lo > rad || hi < -rad)
				return false;
		}
	}
	return true;
}

// Does a ray touch an axis aligned box?
bool RayHitsBox(const AuPoint& origin, const AuPoint& direction,
		const AuPoint& mn, const AuPoint& mx)
{
	double tmin = 0.;
	double tmax = 1e30;
	for(int axis = 0; axis < 3; ++axis)
	{
		const double o = Axis(origin, axis);
		const double d = Axis(direction, axis);
		const double lo = Axis(mn, axis);
		const double hi = Axis(mx, axis);
		if(std::fabs(d) < 1e-12)
		{
			if(o < lo || o > hi)
				return false;
			continue;
		}
		double t0 = (lo - o) / d;
		double t1 = (hi - o) / d;
		if(t0 > t1)
			qSwap(t0, t1);
		tmin = qMax(tmin, t0);
		tmax = qMin(tmax, t1);
		if(tmin > tmax)
			return false;
	}
	return true;
}

// Do two axis aligned boxes touch?
bool BoxesTouch(const AuPoint& amn, const AuPoint& amx, const AuPoint& bmn, const AuPoint& bmx)
{
	return amn.x <= bmx.x && amx.x >= bmn.x
			&& amn.y <= bmx.y && amx.y >= bmn.y
			&& amn.z <= bmx.z && amx.z >= bmn.z;
}

} // namespace

//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|

MeshSolidity AuditSolidity(const AuScTriList& triangles)
{
	MeshSolidity report;
	report.triangles = triangles.size();
	if(triangles.isEmpty())
		return report;

	QHash<VertexKey, int> ids;
	QHash<QPair<int, int>, int> undirected;
	QHash<QPair<int, int>, int> directed;

	for(const AuScTri& t : triangles)
	{
		int index[3];
		for(int i = 0; i < 3; ++i)
		{
			const AuScPoint& v = t.Vertex(i);
			const VertexKey key = KeyOf(AuPoint(v.x, v.y, v.z));
			QHash<VertexKey, int>::const_iterator it = ids.constFind(key);
			if(it == ids.constEnd())
			{
				const int id = ids.size();
				ids.insert(key, id);
				index[i] = id;
			}
			else
				index[i] = it.value();
		}
		for(int i = 0; i < 3; ++i)
		{
			const int a = index[i];
			const int b = index[(i + 1) % 3];
			if(a == b)
				continue;
			++directed[qMakePair(a, b)];
			++undirected[qMakePair(qMin(a, b), qMax(a, b))];
		}
	}
	report.vertices = ids.size();

	for(QHash<QPair<int, int>, int>::const_iterator it = undirected.constBegin();
			it != undirected.constEnd(); ++it)
	{
		if(it.value() == 1)
			++report.openEdges;
		else if(it.value() > 2)
		{
			++report.thickEdges;
			const int a = it.key().first;
			const int b = it.key().second;
			if(it.value() % 2 == 0 && directed.value(qMakePair(a, b)) == directed.value(qMakePair(b, a)))
				++report.pinchedEdges;
		}
		else
		{
			// Exactly two triangles share it. They have to go round in
			// opposite directions, otherwise the surface is folded.
			const int a = it.key().first;
			const int b = it.key().second;
			if(directed.value(qMakePair(a, b)) != 1 || directed.value(qMakePair(b, a)) != 1)
				++report.foldedEdges;
		}
	}
	report.nonManifoldEdges = report.thickEdges + report.foldedEdges;
	return report;
}

//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|

SolidMesh::SolidMesh(const AuScTriList& triangles)
{
	m_triangles.reserve(triangles.size());
	for(const AuScTri& t : triangles)
	{
		const AuScPoint& v0 = t.Vertex(0);
		const AuScPoint& v1 = t.Vertex(1);
		const AuScPoint& v2 = t.Vertex(2);
		Triangle tri;
		tri.a = AuPoint(v0.x, v0.y, v0.z);
		tri.b = AuPoint(v1.x, v1.y, v1.z);
		tri.c = AuPoint(v2.x, v2.y, v2.z);
		tri.centroid = (tri.a + tri.b + tri.c) / 3.;
		m_triangles << tri;
	}
	m_solidity = AuditSolidity(triangles);
	if(!m_triangles.isEmpty())
		BuildNode(0, m_triangles.size());
	if(!m_triangles.isEmpty())
		FindShells();
}

void SolidMesh::FindShells()
{
	// The triangles joined through shared corners (the same place).
	const int n = m_triangles.size();
	QVector<int> parent(n);
	for(int i = 0; i < n; ++i)
		parent[i] = i;
	std::function<int(int)> root = [&](int i) {
		while(parent[i] != i)
		{
			parent[i] = parent[parent[i]];
			i = parent[i];
		}
		return i;
	};
	QHash<QString, int> firstAt;
	auto key = [](const AuPoint& p) {
		return QString("%1 %2 %3").arg(qRound64(p.x * 1e5)).arg(qRound64(p.y * 1e5)).arg(qRound64(p.z * 1e5));
	};
	for(int i = 0; i < n; ++i)
		for(const AuPoint* p : { &m_triangles[i].a, &m_triangles[i].b, &m_triangles[i].c })
		{
			const QString k = key(*p);
			auto it = firstAt.constFind(k);
			if(it == firstAt.constEnd())
				firstAt.insert(k, i);
			else
				parent[root(i)] = root(it.value());
		}
	QHash<int, int> shellOf;
	for(int i = 0; i < n; ++i)
	{
		const int r = root(i);
		if(!shellOf.contains(r))
			shellOf.insert(r, shellOf.size());
		m_triangles[i].shell = shellOf.value(r);
	}
	if(shellOf.size() < 2)
		return;			// One surface: counted as it always was.
	if(!m_solidity.Closed())
	{
		// A hull with doors and windows cut into it, and closed parts that
		// stand on it (engines, turrets, blocks), sunk into it a little: each
		// closed one counts by itself. Counted together, everything under a
		// block came out as outside the hull (2026-12-27). What is open is one
		// surface, number 0: a window's glass belongs to the hull round it.
		QHash<QString, int> edges;
		for(const Triangle& t : m_triangles)
		{
			const QString k[3] = { key(t.a), key(t.b), key(t.c) };
			for(int e = 0; e < 3; ++e)
			{
				const QString& a = k[e];
				const QString& b = k[(e + 1) % 3];
				++edges[a < b ? a + "|" + b : b + "|" + a];
			}
		}
		QVector<bool> open(shellOf.size(), false);
		for(const Triangle& t : m_triangles)
		{
			const QString k[3] = { key(t.a), key(t.b), key(t.c) };
			for(int e = 0; e < 3 && !open[t.shell]; ++e)
			{
				const QString& a = k[e];
				const QString& b = k[(e + 1) % 3];
				open[t.shell] = edges.value(a < b ? a + "|" + b : b + "|" + a) % 2 != 0;
			}
		}
		QVector<int> number(shellOf.size(), 0);
		int count = 1;
		for(int s = 0; s < open.size(); ++s)
			if(!open[s])
				number[s] = count++;
		if(count < 2)
			return;
		QVector<double> volume(count, 0.0);
		for(Triangle& t : m_triangles)
		{
			t.shell = number[t.shell];
			volume[t.shell] += t.a.Dot(t.b.Cross(t.c));
		}
		// The biggest is no hollow: the others are if they face the other way.
		int biggest = 0;
		for(int s = 1; s < count; ++s)
			if(qAbs(volume[s]) > qAbs(volume[biggest]))
				biggest = s;
		const bool outward = volume[biggest] >= 0;
		m_facing = outward ? 1 : -1;
		m_shellSign.resize(count);
		for(int s = 0; s < count; ++s)
			m_shellSign[s] = s == 0 || (volume[s] >= 0) == outward ? 1 : -1;
		return;
	}
	// Which way each faces: out (its volume above nothing) or in (a hollow).
	QVector<double> volume(shellOf.size(), 0.0);
	for(const Triangle& t : m_triangles)
		volume[t.shell] += t.a.Dot(t.b.Cross(t.c));
	// The biggest is never the hollow, whichever way round its faces go.
	int biggest = 0;
	for(int s = 1; s < volume.size(); ++s)
		if(qAbs(volume[s]) > qAbs(volume[biggest]))
			biggest = s;
	const bool outward = volume[biggest] >= 0;
	m_shellSign.resize(shellOf.size());
	for(int s = 0; s < volume.size(); ++s)
		m_shellSign[s] = (volume[s] >= 0) == outward ? 1 : -1;
	// A triangle inside another surface is not on the outside of the whole:
	// a room may reach through it (a part added round a room that pokes out
	// of the model). Tested a little off it, on its outer side.
	for(Triangle& t : m_triangles)
	{
		AuPoint normal = (t.b - t.a).Cross(t.c - t.a);
		const double len = normal.Length();
		if(len <= 0)
			continue;
		normal /= len;
		bool surface = false;
		t.buried = ShellsContain(t.centroid + normal * (1e-3 * m_shellSign[t.shell] * (outward ? 1 : -1)), t.shell, surface) && !surface;
	}
}

bool SolidMesh::ShellsContain(const AuPoint& point, int except, bool& surface) const
{
	surface = false;
	int insideVotes = 0, outsideVotes = 0;
	QVector<int> perShell(m_shellSign.size());
	for(int d = 0; d < 7; ++d)
	{
		AuPoint direction(kDirections[d][0], kDirections[d][1], kDirections[d][2]);
		const double length = direction.Length();
		if(length <= 0)
			continue;
		direction /= length;
		perShell.fill(0);
		bool touched = false;
		CountCrossings(point, direction, touched, perShell.data());
		surface = surface || touched;
		int winding = 0;
		for(int s = 0; s < perShell.size(); ++s)
			if(s != except && perShell[s] % 2)
				winding += m_shellSign[s];
		if(winding > 0)
			++insideVotes;
		else
			++outsideVotes;
		if(d >= 2 && (insideVotes == 3 || outsideVotes == 3))
			break;
	}
	return insideVotes > outsideVotes;
}

int SolidMesh::BuildNode(int start, int count)
{
	AuPoint mn(1e30, 1e30, 1e30);
	AuPoint mx(-1e30, -1e30, -1e30);
	AuPoint cmin = mn, cmax = mx;
	for(int i = start; i < start + count; ++i)
	{
		const Triangle& t = m_triangles.at(i);
		for(int v = 0; v < 3; ++v)
		{
			const AuPoint& p = v == 0 ? t.a : v == 1 ? t.b : t.c;
			mn = mn.Min(p);
			mx = mx.Max(p);
		}
		cmin = cmin.Min(t.centroid);
		cmax = cmax.Max(t.centroid);
	}

	const int index = m_nodes.size();
	Node node;
	node.mn = mn;
	node.mx = mx;
	node.start = start;
	node.count = count;
	m_nodes << node;

	if(count <= 8)
		return index;

	// Split down the middle of the widest spread of the triangle centres.
	const AuPoint spread = cmax - cmin;
	int axis = 0;
	if(spread.y > spread.x) axis = 1;
	if(spread.z > (axis == 0 ? spread.x : spread.y)) axis = 2;

	const int mid = start + count / 2;
	std::nth_element(m_triangles.begin() + start, m_triangles.begin() + mid,
			m_triangles.begin() + start + count,
			[axis](const Triangle& a, const Triangle& b)
			{
				return Axis(a.centroid, axis) < Axis(b.centroid, axis);
			});

	const int left = BuildNode(start, mid - start);
	const int right = BuildNode(mid, start + count - mid);
	m_nodes[index].left = left;
	m_nodes[index].right = right;
	m_nodes[index].count = 0;
	return index;
}

int SolidMesh::CountCrossings(const AuPoint& origin, const AuPoint& direction, bool& surface, int* perShell) const
{
	if(m_nodes.isEmpty())
		return 0;

	int crossings = 0;
	int stack[64];
	int top = 0;
	stack[top++] = 0;
	while(top > 0)
	{
		const Node& node = m_nodes.at(stack[--top]);
		const double pad = 1e-6;
		const AuPoint mn(node.mn.x - pad, node.mn.y - pad, node.mn.z - pad);
		const AuPoint mx(node.mx.x + pad, node.mx.y + pad, node.mx.z + pad);
		if(!RayHitsBox(origin, direction, mn, mx))
			continue;

		if(node.left < 0 && node.right < 0)
		{
			for(int i = node.start; i < node.start + node.count; ++i)
			{
				const Triangle& t = m_triangles.at(i);
				if(RayHitsTriangle(origin, direction, t.a, t.b, t.c, surface))
				{
					++crossings;
					if(perShell)
						++perShell[t.shell];
				}
			}
			continue;
		}
		if(top + 2 > 64)
			continue;						// Cannot happen with a sane tree.
		stack[top++] = node.left;
		stack[top++] = node.right;
	}
	return crossings;
}

// A second opinion for a hull with openings: from inside, the nearest surface
// in nearly every direction is seen from its back. Counting crossings alone
// goes wrong in a small ship, where many of the rays leave by the windows
// (2026-12-27: whole cabins came out as outside the hull).
bool SolidMesh::FacesOut(const AuPoint& point) const
{
	const int count = 48, least = 32;
	int back = 0, seen = 0;
	for(int d = 0; d < count; ++d)
	{
		// Evenly round the sphere, along no axis.
		const double z = 1 - (2 * d + 1.0) / count, r = std::sqrt(1 - z * z), a = d * 2.399963 + .37;
		const AuPoint direction(r * std::cos(a), r * std::sin(a), z);
		double nearest = 1e30, side = 0;
		int shell = 0;
		int stack[64];
		int top = 0;
		stack[top++] = 0;
		while(top > 0)
		{
			const Node& node = m_nodes.at(stack[--top]);
			if(!RayHitsBox(point, direction, node.mn - AuPoint(1e-6, 1e-6, 1e-6), node.mx + AuPoint(1e-6, 1e-6, 1e-6)))
				continue;
			if(node.left >= 0 || node.right >= 0)
			{
				if(top + 2 <= 64)
				{
					stack[top++] = node.left;
					stack[top++] = node.right;
				}
				continue;
			}
			for(int i = node.start; i < node.start + node.count; ++i)
			{
				const Triangle& t = m_triangles.at(i);
				const AuPoint e1 = t.b - t.a, e2 = t.c - t.a, h = direction.Cross(e2);
				const double det = e1.Dot(h);
				if(std::fabs(det) < 1e-12)
					continue;
				const AuPoint from = point - t.a, q = from.Cross(e1);
				const double u = from.Dot(h) / det, v = direction.Dot(q) / det, along = e2.Dot(q) / det;
				if(u < 0 || v < 0 || u + v > 1 || along < 1e-6 || along >= nearest)
					continue;
				nearest = along;
				side = e1.Cross(e2).Dot(direction);
				shell = t.shell;
			}
		}
		if(nearest < 1e29)
		{
			// The front of a part that stands on the hull (an engine, a gun),
			// seen through a window, tells nothing.
			const bool out = side * m_facing > 0;
			seen += out || shell == 0 ? 1 : 0;
			back += out ? 1 : 0;
		}
		if(back + count - d - 1 < least)
			return false;
	}
	return back >= least && back >= .8 * seen;
}

bool SolidMesh::Contains(const AuPoint& point, bool* onSurface) const
{
	if(onSurface)
		*onSurface = false;
	if(!HasInside())
		return false;
	const bool closed = IsClosed();
	if(!m_shellSign.isEmpty() && !closed)
	{
		// The hull and the closed parts on it; through the hull's openings a
		// ray may leave, so all seven vote.
		int votes = 0;
		bool touched = false;
		QVector<int> perShell(m_shellSign.size());
		for(int d = 0; d < 7; ++d)
		{
			AuPoint direction(kDirections[d][0], kDirections[d][1], kDirections[d][2]);
			direction /= direction.Length();
			perShell.fill(0);
			bool surface = false;
			CountCrossings(point, direction, surface, perShell.data());
			touched = touched || surface;
			int winding = 0;
			for(int s = 0; s < perShell.size(); ++s)
				if(perShell[s] % 2)
					winding += m_shellSign[s];
			votes += winding > 0 ? 1 : 0;
		}
		return !touched && (votes >= 5 || FacesOut(point));
	}
	if(!m_shellSign.isEmpty())
	{
		// Several surfaces (overlapping parts): inside any of them, and not in
		// a hollow.
		bool surface = false;
		const bool inside = ShellsContain(point, -1, surface);
		if(surface && onSurface)
			*onSurface = true;
		return inside && !surface;
	}

	int insideVotes = 0;
	int outsideVotes = 0;
	bool touchedSurface = false;

	for(int d = 0; d < 7; ++d)
	{
		AuPoint direction(kDirections[d][0], kDirections[d][1], kDirections[d][2]);
		const double length = direction.Length();
		if(length <= 0)
			continue;
		direction /= length;

		bool surface = false;
		const int crossings = CountCrossings(point, direction, surface);
		touchedSurface = touchedSurface || surface;

		if(crossings % 2)
			++insideVotes;
		else
			++outsideVotes;

		// Three directions that agree are enough; a direction that runs
		// along an edge is outvoted by the others. With openings in the
		// hull, a ray may leave through one, so all seven vote.
		if(closed && d >= 2 && (insideVotes == 3 || outsideVotes == 3))
			break;
	}
	if(!closed)
		return !touchedSurface && insideVotes >= 5;

	// A point exactly on the surface is neither in nor out.
	if(touchedSurface && qAbs(insideVotes - outsideVotes) <= 1)
	{
		if(onSurface)
			*onSurface = true;
		return false;
	}
	return insideVotes > outsideVotes;
}

void SolidMesh::CollectTriangles(int node, const AuPoint& mn, const AuPoint& mx, QVector<int>& out) const
{
	const Node& n = m_nodes.at(node);
	if(!BoxesTouch(n.mn, n.mx, mn, mx))
		return;
	if(n.left < 0 && n.right < 0)
	{
		for(int i = n.start; i < n.start + n.count; ++i)
			out << i;
		return;
	}
	CollectTriangles(n.left, mn, mx, out);
	CollectTriangles(n.right, mn, mx, out);
}

bool SolidMesh::BoxHitsSurface(const AuPoint& mn, const AuPoint& mx) const
{
	if(m_nodes.isEmpty())
		return false;
	QVector<int> candidates;
	CollectTriangles(0, mn, mx, candidates);
	for(int index : candidates)
	{
		const Triangle& t = m_triangles.at(index);
		if(!t.buried && TriangleHitsBox(t.a, t.b, t.c, mn, mx))
			return true;
	}
	return false;
}

bool SolidMesh::BoxInside(const AuPoint& mn, const AuPoint& mx) const
{
	if(!HasInside() || mn.x > mx.x || mn.y > mx.y || mn.z > mx.z)
		return false;
	if(!IsClosed())
	{
		// A door or window opening ends at the room's wall, so a point right
		// on the wall can be in the opening. Test the room a little inside
		// its walls.
		AuPoint inMn = mn, inMx = mx;
		const double m[3] = { qMin(.25, (mx.x - mn.x) * .05), qMin(.25, (mx.y - mn.y) * .05), qMin(.25, (mx.z - mn.z) * .05) };
		inMn += AuPoint(m[0], m[1], m[2]);
		inMx -= AuPoint(m[0], m[1], m[2]);
		return BoxInsideSampled(inMn, inMx);
	}
	return BoxInsideSampled(mn, mx);
}

bool SolidMesh::BoxInsideSampled(const AuPoint& mn, const AuPoint& mx) const
{
	// Every point of the sample grid has to be inside. A box is convex, but
	// the hull is not, so the interior is sampled as well as the boundary.
	// In a hull with door and window openings, a point by an opening may be
	// called outside because the rays leave through it; up to three of the
	// 27 points may fail there. A room that really is outside fails at most
	// of them.
	const int allowed = IsClosed() ? 0 : 3;
	int failed = 0;
	for(int ix = 0; ix <= 2; ++ix)
		for(int iy = 0; iy <= 2; ++iy)
			for(int iz = 0; iz <= 2; ++iz)
			{
				const AuPoint p(mn.x + (mx.x - mn.x) * ix / 2.,
						mn.y + (mx.y - mn.y) * iy / 2.,
						mn.z + (mx.z - mn.z) * iz / 2.);
				bool surface = false;
				if(!Contains(p, &surface) || surface)
					if(++failed > allowed)
						return false;
			}

	// No part of the surface may pass through the box. The box is shrunk a
	// little so that a wall the room is built against does not count.
	const double e = 1e-3;
	const AuPoint lo(mn.x + e, mn.y + e, mn.z + e);
	const AuPoint hi(mx.x - e, mx.y - e, mx.z - e);
	if(lo.x >= hi.x || lo.y >= hi.y || lo.z >= hi.z)
		return false;
	return !BoxHitsSurface(lo, hi);
}

//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|

namespace {

// A room that is a box: eight corners. Its bounds are the room.
bool BoxRoom(const AuScPart* part)
{
	QSet<quint32> ids;
	part->VertexIds(ids);
	return ids.size() <= 8;
}

// Any other room (one drawn on triangles, with slanted walls) is inside
// when the air in it is: points on a grid through its bounds that are inside
// the room must be inside the hull. Its bounding box may reach outside a
// tapering hull while the room does not, and its surface touches the cuts of
// its doors and windows, where inside and outside cannot be told.
bool MeshInside(const SolidMesh& hull, const AuScPart* part, const AuPoint& mn, const AuPoint& mx)
{
	AuScFaceList faces;
	part->Faces(faces);
	AuScTriList tris;
	faces.Triangles(tris);
	SolidMesh room(tris);
	room.SetOpenings(64);		// Its doors and windows are cut through it too.
	if(!room.HasInside())
		return hull.BoxInside(mn, mx);
	const AuPoint size = mx - mn;
	const double step = qMax(1.5, qMax(size.x, qMax(size.y, size.z)) / 24);
	// Through a hull with openings the rays that decide a point's side can
	// leave by a window, so a point by a window may come out wrong; a few
	// of those are allowed (without windows none of the Wedge bridge's
	// points failed; with 33 windows 1 to 2 percent did).
	int samples = 0, outside = 0;
	for(double x = mn.x + step / 2; x < mx.x; x += step)
		for(double y = mn.y + step / 2; y < mx.y; y += step)
			for(double z = mn.z + step / 2; z < mx.z; z += step)
			{
				const AuPoint p(x, y, z);
				bool on = false;
				if(!room.Contains(p, &on) || on)
					continue;
				++samples;
				if(!hull.Contains(p, &on) && !on)
				{
					if(hull.IsClosed())
						return false;
					++outside;
				}
			}
	return samples > 0 && outside <= qMax(2, samples * 3 / 100);
}

bool PartBounds(const AuScPart* part, AuPoint& mn, AuPoint& mx)
{
	if(!part)
		return false;
	QSet<quint32> ids;
	part->VertexIds(ids);
	if(ids.isEmpty())
		return false;
	mn = AuPoint(1e30, 1e30, 1e30);
	mx = AuPoint(-1e30, -1e30, -1e30);
	for(QSet<quint32>::const_iterator it = ids.constBegin(); it != ids.constEnd(); ++it)
	{
		const AuPoint p = part->VertexLoc(*it);
		mn = mn.Min(p);
		mx = mx.Max(p);
	}
	return true;
}

struct HullSolid
{
	quint16		id = 0;
	SolidMesh	mesh;
};

}

void AuditDesign(const AuScParts& parts, QList<HullSolidity>& hulls,
		QList<RoomContainment>& rooms, QStringList& notes)
{
	hulls.clear();
	rooms.clear();
	notes.clear();

	int openings = 0;
	for(AuScParts::const_iterator it = parts.constBegin(); it != parts.constEnd(); ++it)
		if(it.value() && (it.value()->IsDoor() || it.value()->IsWindow()))
			++openings;

	// Window glass closes the hull where it stands: a window that follows
	// the hull is the hull's own surface taken out of it, so without its
	// glass the hull is full of holes the rays would leave through.
	struct Glass { AuPoint mn, mx; AuScFaceList faces; };
	QList<Glass> glass;
	for(AuScParts::const_iterator it = parts.constBegin(); it != parts.constEnd(); ++it)
	{
		const AuScPart* part = it.value();
		if(!part || part->IsOmitted() || !part->IsWindow())
			continue;
		Glass g;
		if(!PartBounds(part, g.mn, g.mx))
			continue;
		part->Faces(g.faces);
		glass << g;
	}

	QList<HullSolid> solids;
	for(AuScParts::const_iterator it = parts.constBegin(); it != parts.constEnd(); ++it)
	{
		const AuScPart* part = it.value();
		if(!part || part->IsOmitted() || !part->IsHullMesh())
			continue;
		AuScFaceList faces;
		part->Faces(faces);
		AuScTriList triangles;
		faces.Triangles(triangles);

		HullSolid solid;
		solid.id = it.key();
		solid.mesh = SolidMesh(triangles);
		solid.mesh.SetOpenings(openings);

		HullSolidity entry;
		entry.id = solid.id;
		entry.mesh = solid.mesh.Solidity();
		hulls << entry;

		AuPoint mn, mx;
		if(!glass.isEmpty() && PartBounds(part, mn, mx))
		{
			const AuPoint margin(1, 1, 1);
			bool added = false;
			for(const Glass& g : glass)
				if(BoxesTouch(mn - margin, mx + margin, g.mn, g.mx))
				{
					faces.AddFaces(g.faces);
					added = true;
				}
			if(added)
			{
				AuScTriList closed;
				faces.Triangles(closed);
				solid.mesh = SolidMesh(closed);
				solid.mesh.SetOpenings(openings);
			}
		}
		solids << solid;
	}

	for(AuScParts::const_iterator it = parts.constBegin(); it != parts.constEnd(); ++it)
	{
		const AuScPart* part = it.value();
		if(!part || part->IsOmitted())
			continue;
		if(!(part->IsRoomVoid() || part->IsRoomMesh()))
			continue;
		if(part->AssociatedPartId())
			continue;		// A doorway: it reaches through the wall, or out through the hull, on purpose.

		RoomContainment room;
		room.partId = it.key();
		room.type = part->TypeName();

		AuPoint mn, mx;
		if(!PartBounds(part, mn, mx))
		{
			room.note = "the room has no vertices";
			rooms << room;
			continue;
		}

		// A closed hull part is the only kind whose inside can be decided.
		// Try every closed part; a room in a model that was made in pieces
		// can be held by any one of them.
		bool sawOpenHull = false;
		for(const HullSolid& hull : solids)
		{
			if(!hull.mesh.HasInside())
			{
				sawOpenHull = true;
				continue;
			}
			room.checked = true;
			if(hull.mesh.BoxInside(mn, mx) || (!BoxRoom(part) && MeshInside(hull.mesh, part, mn, mx)))
			{
				room.inside = true;
				room.hullId = hull.id;
				room.throughOpenings = !hull.mesh.IsClosed();
				break;
			}
		}
		if(!room.checked)
			room.note = sawOpenHull ? "the hull is not a closed solid"
					: "there is no hull mesh";
		else if(!room.inside)
			room.note = "outside every closed hull part";
		rooms << room;
	}

	for(const HullSolid& hull : solids)
	{
		if(hull.mesh.HasInside())
			continue;
		const MeshSolidity& s = hull.mesh.Solidity();
		notes << QString("hull part %1 is not closed: %2 open edge(s), "
				"%3 non-manifold edge(s); this hull cannot be checked exactly.")
				.arg(hull.id).arg(s.openEdges).arg(s.nonManifoldEdges);
	}
}

//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
// Parts sticking out of the hull.

namespace {

bool ShouldBeInside(const AuScPart* part)
{
	if(!part || part->IsOmitted())
		return false;
	if(part->GroupName() == "Walkway")
		return false;		// Outdoors on purpose (walkways and their railings, #19).
	if(part->GroupName() == "Model Sheets" && !part->IsHullMesh())
		return false;		// A model's flat sheets (solar wings), outside the hull on purpose.
	if(part->GroupName() == "Window Lining")
		return false;		// Copies of the hull's own faces, 0.03 ft in from them: at most a sliver at a thin edge.
	if(part->IsHullMesh())
		return part->GroupName() == "Frame";
	if(part->IsRoomVoid())
		return !part->AssociatedPartId();		// A doorway reaches through on purpose.
	if(part->IsRoomMesh() || part->IsTurboLiftMesh())
		return true;
	const int t = part->Type();
	return t == AuScPart::Part_Mesh || t == AuScPart::Part_Lift || t == AuScPart::Part_GameTable ||
			t == AuScPart::Part_TroopPost ||
			(t >= AuScPart::Part_StatusAlert && t <= AuScPart::Part_ConsoleTransporter) ||
			(t >= AuScPart::Part_BerthCapt && t <= AuScPart::Part_BerthTroop);
}

}

static QList<QPair<AuPoint, AuPoint> > HullDoorBoxes(const AuScParts& parts, double margin);
static bool InAnyBox(const QList<QPair<AuPoint, AuPoint> >& boxes, const AuPoint& p);

QList<StickOut> AuditStickOut(const AuScParts& parts, double tolerance)
{
	QList<StickOut> result;
	const QList<QPair<AuPoint, AuPoint> > doors = HullDoorBoxes(parts, .25);

	const SolidMesh hull = HullSolidOf(parts);
	if(!hull.HasInside())
		return result;

	auto inside = [&](const AuPoint& p) {
		bool on = false;
		return hull.Contains(p, &on) || on;
	};
	for(AuScParts::const_iterator it = parts.constBegin(); it != parts.constEnd(); ++it)
	{
		const AuScPart* part = it.value();
		if(!ShouldBeInside(part) || OutsideOnPurpose(parts, part))
			continue;
		QSet<quint32> ids;
		part->VertexIds(ids);
		if(ids.isEmpty())
			continue;
		AuPoint middle(0, 0, 0);
		for(quint32 id : ids)
			middle += part->VertexLoc(id);
		middle /= double(ids.size());

		StickOut s;
		s.partId = it.key();
		s.type = part->TypeName();
		s.group = part->GroupName();
		s.corners = ids.size();
		s.mn = AuPoint(1e30, 1e30, 1e30);
		s.mx = AuPoint(-1e30, -1e30, -1e30);
		for(quint32 id : ids)
		{
			const AuPoint p = part->VertexLoc(id);
			AuPoint toMiddle = middle - p;
			const double len = toMiddle.Length();
			if(len > 1e-9)
				toMiddle /= len;
			// A corner on the surface, or just past it, is in; so is one at a
			// hull door's opening.
			if(InAnyBox(doors, p) || inside(p) || (len > 1e-9 && inside(p + toMiddle * qMin(tolerance, len))))
				continue;
			// Within the tolerance of the hull any way round: a corner at the
			// rim of a window's recess sits a hair inside its mouth, and the
			// walk to the part's middle ran the length of the tunnel.
			bool atSurface = false;
			for(const AuPoint& d : { AuPoint(1, 0, 0), AuPoint(-1, 0, 0), AuPoint(0, 1, 0), AuPoint(0, -1, 0),
					AuPoint(0, 0, 1), AuPoint(0, 0, -1) })
				if(!atSurface && inside(p + d * tolerance))
					atSurface = true;
			if(atSurface)
				continue;
			// How far: walk towards the middle until it is inside.
			double past = len;
			for(double d = tolerance; d < len; d += .25)
				if(inside(p + toMiddle * d))
				{
					past = d;
					break;
				}
			++s.outside;
			s.worst = qMax(s.worst, past);
			s.mn = s.mn.Min(p);
			s.mx = s.mx.Max(p);
		}
		if(s.outside)
			result << s;
	}
	return result;
}

// The boxes of the hull doors, a little larger: a corner at a door's opening
// is where the hull has a hole, and the rays of the inside test go through it.
static QList<QPair<AuPoint, AuPoint> > HullDoorBoxes(const AuScParts& parts, double margin)
{
	QList<QPair<AuPoint, AuPoint> > boxes;
	for(AuScParts::const_iterator it = parts.constBegin(); it != parts.constEnd(); ++it)
	{
		const AuScPart* part = it.value();
		if(!part || part->IsOmitted() || !part->IsHullDoor())
			continue;
		// All its states: a door read from a file has no current one.
		AuScFaceList faces;
		part->Faces(faces);
		if(const AuScStatePart* sp = dynamic_cast<const AuScStatePart*>(part))
		{
			AuScStatePart* copy = dynamic_cast<AuScStatePart*>(sp->Clone());
			for(int state = 0; copy && state < 256; ++state)
				if(copy->HasState(quint8(state)))
				{
					AuScFaceList more;
					copy->SetState(quint8(state));
					copy->Faces(more);
					faces.AddFaces(more);
				}
			delete copy;
		}
		AuPoint mn(1e30, 1e30, 1e30), mx(-1e30, -1e30, -1e30);
		for(const AuScFace* f : faces)
			for(int v = 0; v < f->VertexCount(); ++v)
			{
				mn = mn.Min(AuPoint(f->Vertex(v)));
				mx = mx.Max(AuPoint(f->Vertex(v)));
			}
		if(mn.x <= mx.x)
			boxes << qMakePair(mn - AuPoint(margin, margin, margin), mx + AuPoint(margin, margin, margin));
	}
	return boxes;
}

static bool InAnyBox(const QList<QPair<AuPoint, AuPoint> >& boxes, const AuPoint& p)
{
	for(const QPair<AuPoint, AuPoint>& b : boxes)
		if(p.x >= b.first.x && p.x <= b.second.x && p.y >= b.first.y && p.y <= b.second.y && p.z >= b.first.z && p.z <= b.second.z)
			return true;
	return false;
}

// A window's pane as one surface: a pane with a thickness has two, and a ray
// out through both counted as if it had left by a hole (a small ship with
// broad windows had every room "out of the hull", 2026-12-27).
static void PaneSurface(const AuScPart* window, AuScTriList& out)
{
	AuScFaceList faces;
	window->Faces(faces);
	AuScTriList all;
	faces.Triangles(all);
	auto at = [](const AuScTri& t, int i) { const AuScPoint& v = t.Vertex(i); return AuPoint(v.x, v.y, v.z); };
	if(!AuditSolidity(all).Closed())
	{
		for(const AuScTri& t : all)
			out.append(t);
		return;
	}
	AuPoint across;
	double most = 0;
	for(const AuScTri& t : all)
	{
		const AuPoint n = (at(t, 1) - at(t, 0)).Cross(at(t, 2) - at(t, 0));
		if(n.Length() > most)
		{
			most = n.Length();
			across = n / most;
		}
	}
	for(const AuScTri& t : all)
	{
		const AuPoint n = (at(t, 1) - at(t, 0)).Cross(at(t, 2) - at(t, 0));
		if(n.Length() > 1e-9 && n.Dot(across) > .5 * n.Length())
			out.append(t);
	}
}

SolidMesh HullSolidOf(const AuScParts& parts)
{
	AuScFaceList hullFaces;
	AuScTriList panes, wholePanes;
	int openings = 0;
	for(AuScParts::const_iterator it = parts.constBegin(); it != parts.constEnd(); ++it)
	{
		const AuScPart* part = it.value();
		if(!part || part->IsOmitted())
			continue;
		if(part->IsDoor() || part->IsWindow())
			++openings;
		if(part->IsWindow())
		{
			PaneSurface(part, panes);
			AuScFaceList faces;
			part->Faces(faces);
			AuScTriList pane;
			faces.Triangles(pane);
			for(const AuScTri& t : pane)
				wholePanes.append(t);
		}
		else if(part->IsHullMesh() && part->GroupName() != "Frame")
		{
			AuScFaceList faces;
			part->Faces(faces);
			hullFaces.AddFaces(faces);
		}
	}
	AuScTriList triangles;
	hullFaces.Triangles(triangles);
	// Closed or not goes by the whole panes: a single surface has an edge all
	// round, and by those every point came out as outside (screens then found
	// no wall on the bridge, 2026-12-27).
	AuScTriList whole(triangles);
	for(const AuScTri& t : wholePanes)
		whole.append(t);
	for(const AuScTri& t : panes)
		triangles.append(t);
	// A great door (a hangar's) shut: most rays from the room behind it would
	// leave by it, and the room counted as outside the hull. A small door's
	// are outvoted by the others.
	for(const QPair<AuPoint, AuPoint>& box : HullDoorBoxes(parts, 0))
	{
		const AuPoint lo = box.first, hi = box.second;
		const bool acrossX = hi.x - lo.x < hi.y - lo.y;
		const double wide = acrossX ? hi.y - lo.y : hi.x - lo.x, high = hi.z - lo.z;
		if(wide * high < 600 || high < 5)
			continue;
		const double mx = (lo.x + hi.x) / 2, my = (lo.y + hi.y) / 2;
		const AuPoint a = acrossX ? AuPoint(mx, lo.y, lo.z) : AuPoint(lo.x, my, lo.z), b = acrossX ? AuPoint(mx, hi.y, lo.z) : AuPoint(hi.x, my, lo.z);
		const AuPoint c(b.x, b.y, hi.z), d(a.x, a.y, hi.z), n = acrossX ? AuPoint(1, 0, 0) : AuPoint(0, 1, 0);
		triangles.append(AuScTri(AuScPoint(a, 0.f, 0.f, n), AuScPoint(b, 0.f, 0.f, n), AuScPoint(c, 0.f, 0.f, n)));
		triangles.append(AuScTri(AuScPoint(a, 0.f, 0.f, n), AuScPoint(c, 0.f, 0.f, n), AuScPoint(d, 0.f, 0.f, n)));
	}
	SolidMesh hull(triangles);
	hull.SetSolidity(AuditSolidity(whole));
	hull.SetOpenings(openings);
	return hull;
}

bool OutsideOnPurpose(const AuScParts& parts, const AuScPart* part)
{
	if(!part || !part->IsHullMesh() || part->GroupName() != "Frame")
		return false;
	AuPoint mn, mx;
	if(!PartBounds(part, mn, mx))
		return false;
	for(const QPair<AuPoint, AuPoint>& door : HullDoorBoxes(parts, 0))
		if(mx.z <= door.first.z + .1 && BoxesTouch(mn, mx, door.first - AuPoint(1, 1, 1), door.second + AuPoint(1, 1, 1)))
			return true;
	// The floor of a walkway out in the air (#19): under a walkway's Barrier.
	for(AuScParts::const_iterator it = parts.constBegin(); it != parts.constEnd(); ++it)
	{
		const AuScPart* other = it.value();
		AuPoint wmn, wmx;
		if(other && other->IsBarrier() && other->GroupName() == "Walkway" && PartBounds(other, wmn, wmx)
				&& mn.x >= wmn.x - .1 && mn.y >= wmn.y - .1 && mx.x <= wmx.x + .1 && mx.y <= wmx.y + .1
				&& mn.z >= wmn.z - .1 && mx.z <= wmx.z + .1)
			return true;
	}
	return false;
}

bool PullPointInside(const SolidMesh& hull, AuPoint& p, const QList<AuPoint>& directions, double reach, double margin)
{
	auto inside = [&](const AuPoint& q) {
		bool on = false;
		return hull.Contains(q, &on) || on;
	};
	if(inside(p))
		return true;
	double best = 1e30;
	AuPoint bestDir;
	for(const AuPoint& d : directions)
		for(double step = .05; step <= reach && step < best; step += .05)
			if(inside(p + d * step))
			{
				best = step;
				bestDir = d;
				break;
			}
	if(best > reach)
		return false;
	const AuPoint in = p + bestDir * best;
	p = inside(in + bestDir * margin) ? in + bestDir * margin : in;
	return true;
}

int PullFramesInside(AuScParts& parts, double margin, int* stuck)
{
	if(stuck)
		*stuck = 0;
	const SolidMesh hull = HullSolidOf(parts);
	if(!hull.HasInside())
		return 0;
	QList<quint16> frames;
	for(AuScParts::const_iterator it = parts.constBegin(); it != parts.constEnd(); ++it)
		if(it.value() && !it.value()->IsOmitted() && it.value()->IsHullMesh() && it.value()->GroupName() == "Frame"
				&& !OutsideOnPurpose(parts, it.value()))
			frames << it.key();
	const QList<QPair<AuPoint, AuPoint> > doors = HullDoorBoxes(parts, .25);
	int moved = 0;
	auto key = [](const AuPoint& p) {
		return QString("%1,%2,%3").arg(qRound64(p.x * 1e4)).arg(qRound64(p.y * 1e4)).arg(qRound64(p.z * 1e4));
	};
	for(quint16 id : frames)
	{
		AuScPart* part = parts.value(id);
		AuScFaceList faces;
		part->Faces(faces);
		AuPoint middle(0, 0, 0);
		int n = 0;
		for(const AuScFace* f : faces)
			for(int v = 0; v < f->VertexCount(); ++v)
			{
				middle += AuPoint(f->Vertex(v));
				++n;
			}
		if(!n)
			continue;
		middle /= double(n);
		// Each corner once, wherever it is shared, so the part stays closed.
		QHash<QString, AuPoint> shift;
		QSet<QString> seen;
		for(const AuScFace* f : faces)
			for(int v = 0; v < f->VertexCount(); ++v)
			{
				const AuPoint p(f->Vertex(v));
				const QString k = key(p);
				if(seen.contains(k))
					continue;
				seen.insert(k);
				QList<AuPoint> dirs { AuPoint(1, 0, 0), AuPoint(-1, 0, 0), AuPoint(0, 1, 0), AuPoint(0, -1, 0),
						AuPoint(0, 0, 1), AuPoint(0, 0, -1) };
				AuPoint toMiddle = middle - p;
				if(toMiddle.Length() > 1e-9)
				{
					toMiddle.Unit();
					dirs << toMiddle;
				}
				AuPoint q = p;
				bool on = false;
				if(InAnyBox(doors, p) || hull.Contains(q, &on) || on)
					continue;
				if(PullPointInside(hull, q, dirs, 12.0, margin))
				{
					shift.insert(k, q - p);
					++moved;
				}
				else if(stuck)
					++*stuck;
			}
		if(shift.isEmpty())
			continue;
		for(AuScFace* f : faces)
			for(int v = 0; v < f->VertexCount(); ++v)
			{
				const auto it = shift.constFind(key(AuPoint(f->Vertex(v))));
				if(it == shift.constEnd())
					continue;
				AuMatrix4x4 t;
				t.Translate(it.value());
				f->Transform(t, 0, QSet<quint32> { quint32(v) }, 0, QSet<quint32>(), false);
			}
		part->SetFaces(faces);
	}
	return moved;
}
