// Copyright (c) 2026 OpenShores

#include "auoldplanmodel.h"
#include "auglobal.h"
#include "auscparts.h"
#include "auscreporthelpers.h"
#include <algorithm>
#include <cmath>

std::shared_ptr<const AuOldPlanModel> AuOldPlanModel::Build(const OldShip::Design& design, const AuPoint& offset,
		const QHash<qint32, quint16>& doorParts)
{
	std::shared_ptr<AuOldPlanModel> m(new AuOldPlanModel);
	OldPath::AnalyzeOpenings(design, m->openings);
	m->path.CreateSpacecraft(design, m->openings);
	m->rooms.FromDesign(design);
	OldPath::AnalyzeFrame(design, m->frame);
	m->frame.cg = OldPath::Point(offset.x, offset.y, offset.z);
	m->doorPart.resize(m->openings.doors.size(), 0);
	for(size_t i=0; i<m->openings.doors.size(); i++)
		m->doorPart[i] = doorParts.value(m->openings.doors[i].id, 0);
	m->doorAutomatic.resize(m->openings.doors.size(), 0);
	for(std::map<uint32_t, OldPath::PathableCell>::const_iterator ci = m->path.pathable.begin(); ci != m->path.pathable.end(); ci++)
		if(ci->second.door >= 0 && ci->second.door < (int)m->doorAutomatic.size() && (ci->second.flags & 1))
			m->doorAutomatic[ci->second.door] = 1;
	m->allShut.SetDoorCount((unsigned)m->openings.doors.size());
	m->walk.reset(new OldPath::ShipWalk(m->path, m->rooms, m->openings, m->frame, m->allShut));

	m->roomCells.resize(m->frame.rooms.size());
	for(std::map<uint32_t, OldPath::PathableCell>::const_iterator ci = m->path.pathable.begin(); ci != m->path.pathable.end(); ci++)
	{
		const OldPath::PathableCell& c = ci->second;
		if(c.door >= 0 || (c.flags & (0x08 | 0xff00)))
			continue;
		OldPath::Point p = OldPath::CellCenter(OldPath::KeyX(ci->first), OldPath::KeyY(ci->first), OldPath::KeyDeck(ci->first));
		p.z += 1.0;
		uint16_t room = 0;
		if(!m->walk->InsideRoom(OldPath::Point(p.x - offset.x, p.y - offset.y, p.z - offset.z), room))
			continue;
		int i = m->RoomIndex(room);
		if(i >= 0)
			m->roomCells[i].push_back(ci->first);
	}
	return m;
}

int AuOldPlanModel::RoomIndex(quint16 oldRoomId) const
{
	if(!oldRoomId)
		return -1;
	for(size_t i=0; i<frame.rooms.size(); i++)
	{
		if(frame.rooms[i].id == oldRoomId)
			return (int)i;
	}
	return -1;
}

quint16 AuOldPlanModel::RoomIdAt(const AuPoint& loc) const
{
	uint16_t room = 0;
	if(!walk->InsideRoom(ToPath(loc), room))
		return 0;
	int i = RoomIndex(room);
	return i >= 0 ? RoomIdBase + i : 0;
}

int AuOldPlanModel::RoomDeck(int index) const
{
	return index >= 0 && index < (int)frame.rooms.size() ? frame.rooms[index].deck : 0;
}

bool AuOldPlanModel::RandomFloorLocation(int index, AuPoint& loc) const
{
	if(index < 0 || index >= (int)roomCells.size() || roomCells[index].empty())
		return false;
	const std::vector<uint32_t>& cells = roomCells[index];
	uint32_t k = cells[g_Au.Dice().Roll(1, (int)cells.size(), -1)];
	const OldPath::Point c = OldPath::CellCenter(OldPath::KeyX(k), OldPath::KeyY(k), OldPath::KeyDeck(k));
	loc = AuPoint(c.x - frame.cg.x, c.y - frame.cg.y, c.z + 0.1 - frame.cg.z);
	return true;
}

void AuOldPlanModel::DoorStates(const AuDoorStateHash& states, OldPath::DoorStates& out) const
{
	out.SetDoorCount((unsigned)doorPart.size());
	for(size_t i=0; i<doorPart.size(); i++)
	{
		if(!doorPart[i] || states.IsDoorOpen(doorPart[i]))
			out.OpenDoor((unsigned)i);
	}
}

static bool InRoomOutline(const OldShip::Room& room, double x, double y)
{
	bool inside = false;
	size_t n = room.points.size();
	for(size_t i = 0, j = n - 1; i < n; j = i++)
	{
		double xi = room.points[i].x * OldPath::GridUnit, yi = room.points[i].y * OldPath::GridUnit;
		double xj = room.points[j].x * OldPath::GridUnit, yj = room.points[j].y * OldPath::GridUnit;
		if((yi > y) != (yj > y) && x < (xj - xi) * (y - yi) / (yj - yi) + xi)
			inside = !inside;
	}
	return inside;
}

static bool IsOpenBelowAt(const OldShip::Design& design, int deck, double x, double y)
{
	for(size_t r = 0; r < design.rooms.size(); r++)
	{
		const OldShip::Room& room = design.rooms[r];
		if(room.deck == deck && room.type == 15 && room.points.size() >= 3 && InRoomOutline(room, x, y))
			return true;
	}
	return false;
}

static double DistanceToSpan(const double a[3], const double b[3], double x, double y)
{
	double ex = b[0] - a[0], ey = b[1] - a[1];
	double len2 = ex * ex + ey * ey;
	double u = len2 > .000000000001 ? ((x - a[0]) * ex + (y - a[1]) * ey) / len2 : 0;
	u = u < 0 ? 0 : u > 1 ? 1 : u;
	double dx = a[0] + ex * u - x, dy = a[1] + ey * u - y;
	return sqrt(dx * dx + dy * dy);
}

bool AuOldPlanModel::IsOpenWayAt(int deck, double x, double y, const AuDoorStateHash& states) const
{
	for(size_t i = 0; i < openings.doors.size(); i++)
	{
		const OldPath::Opening& door = openings.doors[i];
		if(door.deck != deck && door.deck2 != deck)
			continue;
		if(DistanceToSpan(door.a, door.b, x, y) > 0.6)
			continue;
		quint16 part = i < doorPart.size() ? doorPart[i] : 0;
		if(!part || states.IsDoorOpen(part))
			return true;
	}
	for(size_t i = 0; i < openings.holes.size(); i++)
	{
		const OldPath::Opening& hole = openings.holes[i];
		if((hole.deck == deck || hole.deck2 == deck) && DistanceToSpan(hole.a, hole.b, x, y) <= 0.6)
			return true;
	}
	return false;
}

bool AuOldPlanModel::Sight(const OldShip::Design& design, const AuPoint& eyeLoc, AuPoint& sightLoc, const AuDoorStateHash& states,
		AuPoint& sightNormal) const
{
	const AuPoint a(eyeLoc.x + frame.cg.x, eyeLoc.y + frame.cg.y, eyeLoc.z + frame.cg.z);
	const AuPoint b(sightLoc.x + frame.cg.x, sightLoc.y + frame.cg.y, sightLoc.z + frame.cg.z);
	const AuPoint d(b.x - a.x, b.y - a.y, b.z - a.z);
	double best = 1.0;
	AuPoint bestN;
	bool hit = false;
	for(size_t r = 0; r < design.rooms.size(); r++)
	{
		const OldShip::Room& room = design.rooms[r];
		size_t n = room.points.size();
		if(n < 3 || room.type > 21)
			continue;
		double z0 = room.deck * OldPath::DeckHeight, z1 = z0 + OldPath::DeckHeight;
		double t0 = 0, t1 = best;
		if(fabs(d.z) < .000000001)
		{
			if(a.z < z0 || a.z > z1)
				continue;
		}
		else
		{
			double ta = (z0 - a.z) / d.z, tb = (z1 - a.z) / d.z;
			bool rising = d.z > 0;
			if(ta > tb)
				std::swap(ta, tb);
			if(ta > .000000001 && ta < best)
			{
				double x = a.x + d.x * ta, y = a.y + d.y * ta;
				bool open = rising ? room.type == 15 : IsOpenBelowAt(design, room.deck + 1, x, y);
				if(!open && InRoomOutline(room, x, y))
				{
					best = ta;
					bestN = AuPoint(0, 0, rising ? -1 : 1);
					hit = true;
					continue;
				}
			}
			if(tb > .000000001 && tb < best)
			{
				double x = a.x + d.x * tb, y = a.y + d.y * tb;
				bool open = !rising ? room.type == 15 : IsOpenBelowAt(design, room.deck + 1, x, y);
				if(!open && InRoomOutline(room, x, y))
				{
					best = tb;
					bestN = AuPoint(0, 0, rising ? -1 : 1);
					hit = true;
				}
			}
			t0 = ta > 0 ? ta : 0;
			t1 = tb < best ? tb : best;
			if(t0 >= t1)
				continue;
		}
		for(size_t i = 0; i < n; i++)
		{
			double px = room.points[i].x * OldPath::GridUnit, py = room.points[i].y * OldPath::GridUnit;
			double qx = room.points[(i + 1) % n].x * OldPath::GridUnit, qy = room.points[(i + 1) % n].y * OldPath::GridUnit;
			double ex = qx - px, ey = qy - py;
			double den = d.x * ey - d.y * ex;
			if(fabs(den) < .000000000001)
				continue;
			double t = ((px - a.x) * ey - (py - a.y) * ex) / den;
			double u = ((px - a.x) * d.y - (py - a.y) * d.x) / den;
			if(t <= t0 + .000000001 || t >= t1 || t >= best || u < 0 || u > 1)
				continue;
			double x = a.x + d.x * t, y = a.y + d.y * t;
			if(IsOpenWayAt(room.deck, x, y, states))
				continue;
			AuPoint normal(ey, -ex, 0);
			normal.Unit();
			if(normal.x * d.x + normal.y * d.y > 0)
				normal = AuPoint(-normal.x, -normal.y, 0);
			best = t;
			bestN = normal;
			hit = true;
		}
	}
	if(!hit)
		return false;
	sightLoc = AuPoint(eyeLoc.x + d.x * best, eyeLoc.y + d.y * best, eyeLoc.z + d.z * best);
	sightNormal = bestN;
	return true;
}
