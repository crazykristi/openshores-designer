// Copyright (c) 2026 OpenShores

#include "model.h"

#include <cmath>
#include <map>
#include <utility>

namespace OldShip
{

namespace
{

struct CapGroup
{
	bool					up;
	int						level;
	StyleCap				cap;
	std::vector<size_t>		tris;
	std::vector<double>		edges;
	std::map<std::pair<int, int>, std::vector<size_t> >	cells;
};

bool Flat(const Tri& t)
{
	return fabs(t.v[1].pos.z - t.v[0].pos.z) < .000001 && fabs(t.v[2].pos.z - t.v[0].pos.z) < .000001;
}

const Room* RoomAt(const Design& m, int deck, double x, double y)
{
	for(size_t r = 0; r < m.rooms.size(); r++)
	{
		const Room& room = m.rooms[r];
		size_t n = room.points.size();
		if(room.deck != deck || n < 3 || room.type > 21)
			continue;
		bool inside = false;
		for(size_t i = 0, j = n - 1; i < n; j = i++)
		{
			double xi = room.points[i].x * GridUnit, yi = room.points[i].y * GridUnit;
			double xj = room.points[j].x * GridUnit, yj = room.points[j].y * GridUnit;
			if((yi > y) != (yj > y) && x < (xj - xi) * (y - yi) / (yj - yi) + xi)
				inside = !inside;
		}
		if(inside)
			return &room;
	}
	return 0;
}

long Q(double v)
{
	return lround(v * 20);
}

bool InTri2D(const Tri& t, double x, double y)
{
	double x0 = t.v[0].pos.x, y0 = t.v[0].pos.y, x1 = t.v[1].pos.x, y1 = t.v[1].pos.y, x2 = t.v[2].pos.x, y2 = t.v[2].pos.y;
	double d0 = (x1 - x0) * (y - y0) - (y1 - y0) * (x - x0);
	double d1 = (x2 - x1) * (y - y1) - (y2 - y1) * (x - x1);
	double d2 = (x0 - x2) * (y - y2) - (y0 - y2) * (x - x2);
	double e = .000001;
	return (d0 >= -e && d1 >= -e && d2 >= -e) || (d0 <= e && d1 <= e && d2 <= e);
}

std::pair<int, int> GridCell(double x, double y)
{
	return std::make_pair((int)floor(x / GridUnit), (int)floor(y / GridUnit));
}

bool Inside(const CapGroup& g, const TriList& tris, double x, double y)
{
	const std::pair<int, int> c = GridCell(x, y);
	for(int dx = -1; dx <= 1; dx++)
		for(int dy = -1; dy <= 1; dy++)
		{
			std::map<std::pair<int, int>, std::vector<size_t> >::const_iterator ci = g.cells.find(
					std::make_pair(c.first + dx, c.second + dy));
			if(ci == g.cells.end())
				continue;
			for(size_t i = 0; i < ci->second.size(); i++)
				if(InTri2D(tris[ci->second[i]], x, y))
					return true;
		}
	return false;
}

double EdgeDistance(const CapGroup& g, double x, double y)
{
	double best = 1e30;
	for(size_t i = 0; i + 3 < g.edges.size(); i += 4)
	{
		double ax = g.edges[i], ay = g.edges[i + 1], ex = g.edges[i + 2] - ax, ey = g.edges[i + 3] - ay;
		double len2 = ex * ex + ey * ey;
		double u = len2 > .000000000001 ? ((x - ax) * ex + (y - ay) * ey) / len2 : 0;
		u = u < 0 ? 0 : u > 1 ? 1 : u;
		double dx = ax + ex * u - x, dy = ay + ey * u - y;
		double d = dx * dx + dy * dy;
		if(d < best)
			best = d;
	}
	return best < 1e29 ? sqrt(best) : 0;
}

double Lift(const CapGroup& g, const TriList& tris, double x, double y)
{
	if(!Inside(g, tris, x, y))
		return 0;
	return CapHeightAt(g.cap, EdgeDistance(g, x, y));
}

void Renormal(Tri& t)
{
	const Vec3 n = Unit(Cross(t.v[1].pos - t.v[0].pos, t.v[2].pos - t.v[0].pos));
	const Vec3& was = t.v[0].normal;
	double dot = n.x * was.x + n.y * was.y + n.z * was.z;
	const Vec3 use = dot < 0 ? n * -1.0 : n;
	for(int k = 0; k < 3; k++)
		t.v[k].normal = use;
}

}

bool InTile(const Tri& t, ShipTex tile)
{
	float s, tt, u, v;
	ShipTexture(tile, s, tt, u, v);
	float lowU = (s < u ? s : u) - 0.0005f, highU = (s < u ? u : s) + 0.0005f;
	float lowV = (tt < v ? tt : v) - 0.0005f, highV = (tt < v ? v : tt) + 0.0005f;
	for(int k = 0; k < 3; k++)
		if(t.v[k].u < lowU || t.v[k].u > highU || t.v[k].v < lowV || t.v[k].v > highV)
			return false;
	return true;
}

void ShapeCaps(const Design& m, TriList& tris, size_t from)
{
	if(!m.style.Has(STYLE_Roof) && !m.style.Has(STYLE_Keel))
		return;
	std::vector<CapGroup> groups;
	for(size_t i = from; i < tris.size(); i++)
	{
		const Tri& t = tris[i];
		if(!Flat(t) || fabs(t.v[0].normal.z) < 0.999)
			continue;
		bool up = t.v[0].normal.z > 0;
		int level = ClosestDeck(t.v[0].pos.z);
		if(fabs(t.v[0].pos.z - level * DeckHeight) > 0.01)
			continue;
		int deck = up ? level - 1 : level;
		double cx = (t.v[0].pos.x + t.v[1].pos.x + t.v[2].pos.x) / 3, cy = (t.v[0].pos.y + t.v[1].pos.y + t.v[2].pos.y) / 3;
		const Room* room = RoomAt(m, deck, cx, cy);
		if(!room)
			continue;
		StyleCap cap;
		if(!m.style.CapOf(up ? STYLE_Roof : STYLE_Keel, deck, room->type, room->style & 255, cap))
			continue;
		size_t g = 0;
		for(; g < groups.size(); g++)
			if(groups[g].up == up && groups[g].level == level && groups[g].cap.kind == cap.kind
					&& fabs(groups[g].cap.height - cap.height) < 0.01 && fabs(groups[g].cap.reach - cap.reach) < 0.01)
				break;
		if(g == groups.size())
		{
			CapGroup made;
			made.up = up;
			made.level = level;
			made.cap = cap;
			groups.push_back(made);
		}
		groups[g].tris.push_back(i);
	}

	for(size_t g = 0; g < groups.size(); g++)
	{
		CapGroup& group = groups[g];
		typedef std::pair<std::pair<long, long>, std::pair<long, long> > EdgeKey;
		std::map<EdgeKey, int> count;
		std::map<EdgeKey, std::vector<double> > ends;
		for(size_t i = 0; i < group.tris.size(); i++)
		{
			const Tri& t = tris[group.tris[i]];
			for(int k = 0; k < 3; k++)
			{
				const Vec3& a = t.v[k].pos;
				const Vec3& b = t.v[(k + 1) % 3].pos;
				std::pair<long, long> ka(Q(a.x), Q(a.y)), kb(Q(b.x), Q(b.y));
				const EdgeKey key = ka < kb ? EdgeKey(ka, kb) : EdgeKey(kb, ka);
				count[key]++;
				std::vector<double>& e = ends[key];
				if(e.empty())
				{
					e.push_back(a.x);
					e.push_back(a.y);
					e.push_back(b.x);
					e.push_back(b.y);
				}
				group.cells[GridCell((a.x + b.x) / 2, (a.y + b.y) / 2)].push_back(group.tris[i]);
			}
			group.cells[GridCell((t.v[0].pos.x + t.v[1].pos.x + t.v[2].pos.x) / 3, (t.v[0].pos.y + t.v[1].pos.y + t.v[2].pos.y) / 3)]
					.push_back(group.tris[i]);
		}
		for(std::map<EdgeKey, int>::const_iterator ci = count.begin(); ci != count.end(); ci++)
			if(ci->second == 1)
				group.edges.insert(group.edges.end(), ends[ci->first].begin(), ends[ci->first].end());
	}

	for(size_t g = 0; g < groups.size(); g++)
	{
		const CapGroup& group = groups[g];
		double levelZ = group.level * DeckHeight;
		double sign = group.up ? 1.0 : -1.0;
		int tag = CapShapedTag | ((group.up ? group.level - 1 : group.level) + 64);
		std::vector<char> inGroup(tris.size(), 0);
		for(size_t i = 0; i < group.tris.size(); i++)
			inGroup[group.tris[i]] = 1;
		for(size_t i = from; i < tris.size(); i++)
		{
			Tri& t = tris[i];
			if(inGroup[i])
			{
				for(int k = 0; k < 3; k++)
				{
					t.v[k].pos.z += sign * CapHeightAt(group.cap, EdgeDistance(group, t.v[k].pos.x, t.v[k].pos.y));
					t.v[k].ints[1] = tag;
				}
				Renormal(t);
			}
		}

		std::vector<size_t> fittings;
		for(size_t i = from; i < tris.size(); i++)
		{
			const Tri& t = tris[i];
			if(inGroup[i] || (t.v[0].ints[1] & CapShapedTag))
				continue;
			if(!InTile(t, ST_Turret) && !InTile(t, ST_HullHatchClosed) && !InTile(t, ST_HullHatchHalfOpen)
					&& !InTile(t, ST_HullHatchOpen))
				continue;
			bool near = true;
			for(int k = 0; k < 3 && near; k++)
			{
				double dz = (t.v[k].pos.z - levelZ) * sign;
				near = dz > -0.6 && dz < 5.0;
			}
			if(near)
				fittings.push_back(i);
		}
		std::vector<int> cluster(fittings.size());
		for(size_t i = 0; i < fittings.size(); i++)
			cluster[i] = (int)i;
		std::map<std::pair<std::pair<long, long>, long>, int> owner;
		for(size_t i = 0; i < fittings.size(); i++)
			for(int k = 0; k < 3; k++)
			{
				const Vec3& p = tris[fittings[i]].v[k].pos;
				const std::pair<std::pair<long, long>, long> key(std::make_pair(Q(p.x), Q(p.y)), Q(p.z));
				std::map<std::pair<std::pair<long, long>, long>, int>::const_iterator oi = owner.find(key);
				if(oi == owner.end())
				{
					owner[key] = (int)i;
					continue;
				}
				int a = (int)i, c = oi->second;
				while(cluster[a] != a)
					a = cluster[a];
				while(cluster[c] != c)
					c = cluster[c];
				if(a != c)
					cluster[a] = c;
			}
		std::map<int, std::pair<double, std::pair<double, int> > > middle;
		for(size_t i = 0; i < fittings.size(); i++)
		{
			int root = (int)i;
			while(cluster[root] != root)
				root = cluster[root];
			const Tri& t = tris[fittings[i]];
			std::pair<double, std::pair<double, int> >& sum = middle[root];
			sum.first += (t.v[0].pos.x + t.v[1].pos.x + t.v[2].pos.x) / 3;
			sum.second.first += (t.v[0].pos.y + t.v[1].pos.y + t.v[2].pos.y) / 3;
			sum.second.second++;
		}
		for(size_t i = 0; i < fittings.size(); i++)
		{
			int root = (int)i;
			while(cluster[root] != root)
				root = cluster[root];
			const std::pair<double, std::pair<double, int> >& sum = middle[root];
			double lift = Lift(group, tris, sum.first / sum.second.second, sum.second.first / sum.second.second);
			if(lift <= 0)
				continue;
			Tri& t = tris[fittings[i]];
			for(int k = 0; k < 3; k++)
			{
				t.v[k].pos.z += sign * lift;
				t.v[k].ints[1] = tag;
			}
		}
	}
}

}
