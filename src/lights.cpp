//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
// shipgen - ceiling lights: see lights.h.
//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|

#include "lights.h"
#include "interiorstyle.h"
#include "triplan.h"
#include "names.h"
#include "audit.h"
#include "audesign.h"
#include "auscparts.h"
#include <QHash>
#include <QMap>
#include <QPointF>
#include <QSet>
#include <algorithm>
#include <cmath>

namespace {

// What already stands in the rooms, to keep the fittings off it: each part
// with its box, and its triangles once they are wanted.
struct Obstacle
{
	const AuScPart*	part = nullptr;
	AuPoint			mn, mx;
	bool			meshed = false;
	SolidMesh		mesh;
};

QList<Obstacle> Obstacles(const AuDesign& design)
{
	QList<Obstacle> list;
	for(AuScParts::const_iterator it = design.Parts().constBegin(); it != design.Parts().constEnd(); ++it)
	{
		const AuScPart* part = it.value();
		if(!part || part->IsOmitted() || part->IsHullMesh() || part->IsRoomVoid() || part->IsHullVoid() || part->IsPath()
				|| part->IsBarrier() || part->IsRoomMesh() || part->Type() == AuScPart::Part_Room || part->IsDecal())
			continue;
		QSet<quint32> ids;
		part->VertexIds(ids);
		if(ids.isEmpty())
			continue;
		Obstacle o;
		o.part = part;
		o.mn = AuPoint(1e30, 1e30, 1e30);
		o.mx = AuPoint(-1e30, -1e30, -1e30);
		for(quint32 id : ids)
		{
			const AuPoint p = part->VertexLoc(id);
			o.mn = o.mn.Min(p);
			o.mx = o.mx.Max(p);
		}
		list << o;
	}
	return list;
}

// True when something is in the box: a part's surface passes through it, or
// a small part (a few feet across: a lamp, a machine) holds it.
bool Taken(QList<Obstacle>& obstacles, const AuPoint& mn, const AuPoint& mx)
{
	for(Obstacle& o : obstacles)
	{
		if(mn.x > o.mx.x || mx.x < o.mn.x || mn.y > o.mx.y || mx.y < o.mn.y || mn.z > o.mx.z || mx.z < o.mn.z)
			continue;
		const AuPoint size = o.mx - o.mn;
		if(size.x < 12 && size.y < 12 && size.z < 12)
			return true;
		if(!o.meshed)
		{
			AuScFaceList faces;
			o.part->Faces(faces);
			AuScTriList tris;
			faces.Triangles(tris);
			o.mesh = SolidMesh(tris);
			o.meshed = true;
		}
		if(o.mesh.IsValid() && o.mesh.BoxHitsSurface(mn, mx))
			return true;
	}
	return false;
}

// A closed prism, the ring 'ring' (in order round it) and the same moved by
// 'depth', as triangles wound for the game (it sees a triangle from the side
// its corners go round clockwise), each facing out from 'middle'.
void AddPrism(AuScFaceList& faces, const QList<AuPoint>& ring, const AuPoint& depth, const QColor& colour)
{
	AuPoint middle(0, 0, 0);
	for(const AuPoint& p : ring)
		middle += p;
	middle = middle / double(ring.size()) + depth / 2.0;
	auto tri = [&](const AuPoint& a, const AuPoint& b, const AuPoint& c) {
		AuPoint n = (b - a).Cross(c - a);
		const double len = n.Length();
		if(len < 1e-12)
			return;
		n = n / len;
		if(n.Dot((a + b + c) / 3.0 - middle) < 0)
			n = n * -1.0;
		// Clockwise round n: (c - a) x (b - a) along n.
		const bool turn = (c - a).Cross(b - a).Dot(n) < 0;
		AuScFaceTri t(AuScPoint(a, 0.f, 0.f, n), AuScPoint(turn ? c : b, 0.f, 0.f, n), AuScPoint(turn ? b : c, 0.f, 0.f, n));
		t.SetPaint(colour);
		t.SetSelfIllumination(1.f);
		faces.AddFace(t);
	};
	const int n = ring.size();
	for(int i = 0; i < n; ++i)
	{
		const AuPoint& a = ring.at(i);
		const AuPoint& b = ring.at((i + 1) % n);
		tri(a, b, b + depth);
		tri(a, b + depth, a + depth);
	}
	for(int i = 1; i + 1 < n; ++i)
	{
		tri(ring.at(0), ring.at(i), ring.at(i + 1));
		tri(ring.at(0) + depth, ring.at(i) + depth, ring.at(i + 1) + depth);
	}
}

struct Spot
{
	int		cx = 0, cy = 0;
	bool	alongX = true;		// Strips: which way it runs.
	double	ceiling = 0;		// Feet over the deck's floor.
	int		top = 0;			// The deck whose ceiling it is on.
};

}	// namespace

CeilingLightsResult AddCeilingLights(AuDesign& design, const TriPlan& plan, const AuMatrix4x4& turn, const AuPoint& shift)
{
	CeilingLightsResult result;
	const bool strips = plan.ceilingLights == "strips";
	if(!strips && plan.ceilingLights != "bulbs")
		return result;
	auto toDesign = [&](int deck, double x, double y, double up) {
		return turn.Project(AuPoint(x, y, plan.DeckFloor(deck) + plan.floorFeet / 2 + up)) + shift;
	};
	const double clear = plan.deckFeet - plan.floorFeet;
	QList<Obstacle> obstacles = Obstacles(design);
	// The cells whose ceiling opens (a hatch, a ladder up, a flight's opening
	// in the floor above, a ceiling window), deck by deck: a fitting there
	// would be on the hatch or in the hole (the user saw a strip on a hatch,
	// 6 December 2026). Doors in the ceiling are parts too, but a closed hatch
	// sits above the fitting's box, so the plan says where they are.
	QSet<qint64> opening;
	auto cellKey = [](int deck, int cx, int cy) { return (qint64(deck) << 40) | (qint64(cx) << 20) | qint64(cy); };
	for(const PlanHatch& h : plan.hatches)
		if(!h.skip)
			opening << cellKey(h.deck, h.cx, h.cy);
	for(const PlanLadder& l : plan.ladders)
		if(!l.skip)
			opening << cellKey(l.deck, l.cx, l.cy);
	for(const PlanSkylight& w : plan.skylights)
		if(!w.skip && !w.floor)
			opening << cellKey(w.deck, w.cx, w.cy);
	for(int d = 0; d + 1 < plan.Decks(); ++d)
		for(int cy = 0; cy < plan.Depth(); ++cy)
			for(int cx = 0; cx < plan.Width(); ++cx)
			{
				const int f = plan.StairAt(d, cx, cy);
				if(f >= 0 && !plan.stairs.at(f).skip)
					opening << cellKey(d, cx, cy);
			}
	const int kMostBulbs = 160;
	bool cappedBulbs = false;

	for(int room = 0; room < plan.rooms.size(); ++room)
	{
		const PlanRoom& r = plan.rooms.at(room);
		if(IsLiftRoomType(r.type))
			continue;
		// The room's own colour; else the plan's, unless it is still the
		// usual one and the room is in an interior style: then the style's.
		QColor colour = r.lightColour.isValid() ? r.lightColour : plan.lightColour;
		InteriorStyle style;
		if(!r.lightColour.isValid() && plan.lightColour == QColor(255, 244, 228)
				&& FindInteriorStyle(RoomInteriorStyle(plan, r), style))
			colour = style.light;
		// What the game lights with: the colour turned down to the strength.
		// A light at its full colour adds the whole colour to what the room
		// has already, and a few of them together wash the room out white
		// (the user's test of the first samples, 5 December 2026).
		const double strength = qBound(.05, plan.lightStrength, 1.0);
		const QColor shine(qRound(colour.red() * strength), qRound(colour.green() * strength), qRound(colour.blue() * strength));
		bool any = false;
		for(int deck = 0; deck < plan.Decks(); ++deck)
		{
			// The room's whole cells on this deck. Where it goes on down
			// through the deck below, that deck's cell has the fitting, up at
			// the room's ceiling (spotAt), so not this one.
			QSet<QPair<int, int> > cells;
			for(int cy = 0; cy < plan.Depth(); ++cy)
				for(int cx = 0; cx < plan.Width(); ++cx)
					if(plan.CellRoom(deck, cx, cy) == room && (deck == 0 || plan.CellRoom(deck - 1, cx, cy) != room))
						cells.insert(qMakePair(cx, cy));
			if(cells.isEmpty())
				continue;
			auto in = [&](int cx, int cy) { return cells.contains(qMakePair(cx, cy)); };
			// Every other cell both ways, from where that hits most of the room.
			int best = -1, ox = 0, oy = 0;
			for(int sx = 0; sx < 2; ++sx)
				for(int sy = 0; sy < 2; ++sy)
				{
					int hits = 0;
					for(const auto& c : cells)
						if(c.first % 2 == sx && c.second % 2 == sy)
							++hits;
					if(hits > best)
					{
						best = hits;
						ox = sx;
						oy = sy;
					}
				}
			QList<Spot> spots;
			int minX = 1 << 30, maxX = -1, minY = 1 << 30, maxY = -1;
			for(const auto& c : cells)
			{
				minX = qMin(minX, c.first);
				maxX = qMax(maxX, c.first);
				minY = qMin(minY, c.second);
				maxY = qMax(maxY, c.second);
			}
			auto spotAt = [&](int cx, int cy) {
				Spot s;
				s.cx = cx;
				s.cy = cy;
				int up = 0;
				while(deck + up + 1 < plan.Decks() && plan.CellRoom(deck + up + 1, cx, cy) == room)
					++up;
				s.ceiling = clear + up * plan.deckFeet;
				s.top = deck + up;
				const int alongX = int(in(cx - 1, cy)) + int(in(cx + 1, cy));
				const int alongY = int(in(cx, cy - 1)) + int(in(cx, cy + 1));
				s.alongX = alongX != alongY ? alongX > alongY : (maxX - minX) >= (maxY - minY);
				return s;
			};
			for(const auto& c : cells)
				if(c.first % 2 == ox && c.second % 2 == oy)
					spots << spotAt(c.first, c.second);
			if(spots.isEmpty())
			{
				// A small or odd room: the cell nearest its middle.
				const QPointF mid((minX + maxX) / 2.0, (minY + maxY) / 2.0);
				QPair<int, int> nearest = *cells.constBegin();
				double d = 1e30;
				for(const auto& c : cells)
				{
					const double e = std::hypot(c.first - mid.x(), c.second - mid.y());
					if(e < d)
					{
						d = e;
						nearest = c;
					}
				}
				spots << spotAt(nearest.first, nearest.second);
			}
			std::sort(spots.begin(), spots.end(), [](const Spot& a, const Spot& b) {
				return a.cy != b.cy ? a.cy < b.cy : a.cx < b.cx;
			});

			// The fittings.
			QList<AuPoint> placed;
			for(const Spot& s : spots)
			{
				if(opening.contains(cellKey(s.top, s.cx, s.cy)))
				{
					++result.skipped;
					continue;
				}
				const QPointF c = plan.CellCentre(s.cx, s.cy);
				const double depth = strips ? .08 : .12, top = s.ceiling - .01, bottom = top - depth;
				QList<QPointF> outline;
				if(strips)
				{
					const double half = plan.cellFeet * .36, w = .16;
					const QPointF along = s.alongX ? QPointF(half, 0) : QPointF(0, half);
					const QPointF across = s.alongX ? QPointF(0, w) : QPointF(w, 0);
					outline << c - along - across << c + along - across << c + along + across << c - along + across;
				}
				else
					for(int i = 0; i < 8; ++i)
					{
						const double a = (i + .5) * 0.78539816339744831;		// Eighths of a turn.
						outline << c + QPointF(std::cos(a), std::sin(a)) * .4;
					}
				// Clear of what is up there already, with a little room round it.
				AuPoint mn(1e30, 1e30, 1e30), mx(-1e30, -1e30, -1e30);
				for(const QPointF& q : outline)
					for(double z : { bottom - .15, top - .02 })
					{
						const AuPoint p = toDesign(deck, q.x(), q.y(), z);
						mn = mn.Min(p);
						mx = mx.Max(p);
					}
				const AuPoint pad(.15, .15, 0);
				if(Taken(obstacles, mn - pad, mx + pad))
				{
					++result.skipped;
					continue;
				}
				QList<AuPoint> ring;
				for(const QPointF& q : outline)
					ring << toDesign(deck, q.x(), q.y(), bottom);
				const AuPoint rise = toDesign(deck, c.x(), c.y(), top) - toDesign(deck, c.x(), c.y(), bottom);
				AuScFaceList faces;
				AddPrism(faces, ring, rise, colour.lighter(115));
				AuScLightLens lens;
				lens.AddFaces(faces);
				lens.SetLightColor(shine);
				lens.SetGroupName(r.label);
				if(lens.IsValid() && design.Parts().AddPart(lens))
				{
					++result.fittings;
					placed << toDesign(deck, c.x(), c.y(), bottom - .3);
					any = true;
				}
			}
			if(placed.isEmpty())
				continue;

			// The game's lights: one for every eight fittings or so, spread out,
			// at most three on a deck of the room, fading out over its size.
			const int bulbs = qBound(1, int(std::lround(placed.size() / 8.0)), 3);
			const double area = cells.size() * plan.cellFeet * plan.cellFeet / bulbs;
			const double range = qBound(12.0, std::sqrt(area) * 1.2, 40.0);
			for(int i = 0; i < bulbs; ++i)
			{
				if(result.bulbs >= kMostBulbs)
				{
					cappedBulbs = true;
					break;
				}
				const AuPoint at = placed.at(int((i + .5) * placed.size() / bulbs));
				AuScLightBulb bulb;
				bulb.SetLight(shine, float(1. / range), float(1. / (range * range)), -1.f, -1.f);
				bulb.MakeIcon(at, 0.f, AuMatrix4x4::IdentityMatrix());
				bulb.SetGroupName(r.label);
				if(bulb.IsValid() && design.Parts().AddPart(bulb))
					++result.bulbs;
			}
		}
		if(any)
		{
			++result.rooms;
			// The room's own light starts dimmed, for the fittings to light it.
			// Still sunlit: rooms that were not came out very dark.
			if(plan.lightRoomsDim)
				for(AuScParts::iterator it = design.Parts().begin(); it != design.Parts().end(); ++it)
					if(it.value() && it.value()->IsRoomMesh() && it.value()->GroupName() == r.label)
					{
						it.value()->SetInteriorLighting(it.value()->InteriorIsSunlit(), INTLIGHT_Dim);
						++result.dimmed;
					}
		}
	}
	if(result.fittings)
		result.notes << QString("Ceiling lights: %1 %2 in %3 room(s), with %4 of the game's lights among them.")
				.arg(result.fittings).arg(strips ? "light strip(s)" : "lamp(s)").arg(result.rooms).arg(result.bulbs)
			+ QString(" Strength %1.").arg(qBound(.05, plan.lightStrength, 1.0), 0, 'f', 2);
	if(result.dimmed)
		result.notes << QString("Ceiling lights: %1 room(s) start with their own light dimmed.").arg(result.dimmed);
	if(result.skipped)
		result.notes << QString("Ceiling lights: %1 spot(s) left out, where something reaches the ceiling.").arg(result.skipped);
	if(cappedBulbs)
		result.warnings << QString("Ceiling lights: the game's lights stop at %1; the fittings after that only glow.")
				.arg(kMostBulbs);
	return result;
}
