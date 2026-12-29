#include "bridgeshape.h"
#include "audesign.h"
#include "auscparts.h"
#include "generate.h"
#include "interior.h"
#include "interiorstyle.h"
#include "lights.h"
#include <QHash>
#include <QLineF>
#include <QPolygonF>
#include <QSet>
#include <algorithm>
#include <cmath>
#include <functional>

namespace {

const double kPi = 3.14159265358979323846;
const double kSteps = 3.0;				// Feet: how far the platform's steps reach aft.

QPointF Along(double yaw)	{ return QPointF(std::cos(yaw), std::sin(yaw)); }

// The platform under the captain's desk, from their seat: aft, fore, half across.
double PlatformAft()		{ return kDeskBehind + .5; }
double PlatformFore()		{ return kDeskReach + .4; }
double PlatformHalf()		{ return kDeskWidth / 2 + .9; }

// A desk with its operator, from above.
QPolygonF Footprint(const QPointF& at, double yaw, double grow)
{
	const QPointF f = Along(yaw), s(-f.y(), f.x());
	const double w = kDeskWidth / 2 + grow;
	return QPolygonF() << at - f * kDeskBehind - s * w << at + f * (kDeskReach + grow) - s * w
			<< at + f * (kDeskReach + grow) + s * w << at - f * kDeskBehind + s * w;
}

bool Overlap(const QPolygonF& a, const QPolygonF& b)
{
	for(const QPolygonF* p : { &a, &b })
		for(int i = 0; i < p->size(); ++i)
		{
			const QPointF e = p->at((i + 1) % p->size()) - p->at(i), axis(-e.y(), e.x());
			double a0 = 1e30, a1 = -1e30, b0 = 1e30, b1 = -1e30;
			for(const QPointF& q : a)
			{
				const double u = QPointF::dotProduct(q, axis);
				a0 = qMin(a0, u);
				a1 = qMax(a1, u);
			}
			for(const QPointF& q : b)
			{
				const double u = QPointF::dotProduct(q, axis);
				b0 = qMin(b0, u);
				b1 = qMax(b1, u);
			}
			if(a1 <= b0 + 1e-9 || b1 <= a0 + 1e-9)
				return false;
		}
	return true;
}

QPolygonF Box(const QPointF& a, const QPointF& b)
{
	return QPolygonF() << a << QPointF(b.x(), a.y()) << b << QPointF(a.x(), b.y());
}

// What the seats of a room keep clear of, in feet from above.
QList<QPolygonF> KeepClear(const TriPlan& plan, int deck)
{
	QList<QPolygonF> keep;
	auto cells = [&](int x0, int y0, int x1, int y1) {
		const QPointF a = plan.Corner(x0, y0), b = plan.Corner(x1, y1);
		keep << Box(QPointF(qMin(a.x(), b.x()) - .5, qMin(a.y(), b.y()) - .5), QPointF(qMax(a.x(), b.x()) + .5, qMax(a.y(), b.y()) + .5));
	};
	for(const PlanDoor& d : plan.doors)
		if(d.deck == deck)
			cells(d.cx - (d.side == TRI_W ? 1 : 0), d.cy - (d.side == TRI_S ? 1 : 0), d.cx + 1 + (d.side == TRI_E ? 1 : 0),
					d.cy + 1 + (d.side == TRI_N ? 1 : 0));
	for(const PlanLadder& l : plan.ladders)
		if(l.deck == deck || l.deck + 1 == deck)
			cells(l.cx, l.cy, l.cx + 1, l.cy + 1);
	for(const PlanHatch& h : plan.hatches)
		if(h.deck == deck || h.deck + 1 == deck)
			cells(h.cx, h.cy, h.cx + 1, h.cy + 1);
	for(const PlanStair& st : plan.stairs)
		if(st.deck == deck || st.deck + 1 == deck)
			for(int lane = 0; lane < qMax(1, st.width); ++lane)
				for(int i = 0; i <= plan.StairCells(st); ++i)
				{
					int x, y;
					plan.StairCell(st, i, x, y, lane);
					cells(x, y, x + 1, y + 1);
				}
	return keep;
}

// The biggest box of whole cells of a room, and its deck.
QRect RoomCells(const TriPlan& plan, int room, int& deck)
{
	QRect best;
	for(int d = 0; d < plan.Decks(); ++d)
		for(int y = 0; y < plan.Depth(); ++y)
			for(int x = 0; x < plan.Width(); ++x)
			{
				int w = 1 << 20;
				for(int h = 1; plan.CellRoom(d, x, y + h - 1) == room && w > 0; ++h)
				{
					int row = 0;
					while(row < w && plan.CellRoom(d, x + row, y + h - 1) == room)
						++row;
					w = row;
					if(w * h > best.width() * best.height())
					{
						best = QRect(x, y, w, h);
						deck = d;
					}
				}
			}
	return best;
}

struct Seat { QPointF at; double yaw = 0; double up = 0; };

struct Layout
{
	bool		ok = false;
	double		score = -1e30;
	QPointF		centre;
	double		rx = 0, ry = 0;			// The crew's ellipse: where they sit.
	QPointF		holo;
	double		holoSize = 0;		// 0: none.
	Seat		captain;
	QList<Seat>	crew;
};

// What the captain sits on, from their seat: feet aft (steps and all), fore
// and to either side; and how far round the crew sits, radians from fore.
struct Stand { double aft, fore, half, reach; };

// The throne's round dais: its top, its foot, and its middle fore of the seat.
const double kDaisTop = 3.6, kDaisFoot = 5.6, kDaisFore = 1.05;

// A lower dais, for a small bridge, is a narrower one too.
double DaisFoot(double high) { return high < 1.5 ? 4.6 : kDaisFoot; }
double DaisTop(double high) { return high < 1.5 ? 3.2 : kDaisTop; }

Stand StandOf(const QString& layout, double high)
{
	if(layout == "throne")
		return Stand{ DaisFoot(high) - kDaisFore, DaisFoot(high) + kDaisFore, DaisFoot(high), kPi - .5 };
	return Stand{ PlatformAft() + kSteps, PlatformFore(), PlatformHalf(), kPi - .25 };
}

// The shape for a centre and a size: the captain and the hologram first, then
// the crew on the ellipse round them, from the front outwards on both sides,
// as far apart as lets them all sit.
Layout Try(const std::function<bool(const QPolygonF&)>& free, bool round, const Stand& stage, const QPointF& centre, double rx, double ry,
		double holoSize, int crew, bool captain)
{
	Layout l;
	l.centre = centre;
	l.rx = rx;
	l.ry = ry;
	l.holoSize = holoSize;
	QList<QPolygonF> taken;
	const double half = holoSize / 2;
	if(round)
	{
		l.holo = centre;
		const QPolygonF table = Box(centre - QPointF(half + 1.8, half + 1.8), centre + QPointF(half + 1.8, half + 1.8));
		if(!free(Box(centre - QPointF(half, half), centre + QPointF(half, half))))
			return l;
		// Aft of the table, facing it.
		l.captain.at = centre - QPointF(half + 1.6 + kDeskReach, 0);
		const QPolygonF seat = Footprint(l.captain.at, 0, .2);
		if(captain && !free(seat))
			return l;
		if(captain)
			taken << seat;
		taken << table;
	}
	else
	{
		// The captain aft, the hologram before them, the whole in the middle.
		const double aft = stage.aft, all = aft + stage.fore + .8 + holoSize;
		l.captain.at = centre + QPointF(-all / 2 + aft, 0);
		l.holo = centre + QPointF(all / 2 - half, 0);
		const QPolygonF stand = Box(l.captain.at - QPointF(aft, stage.half), l.captain.at + QPointF(stage.fore, stage.half));
		const QPolygonF pad = Box(l.holo - QPointF(half, half), l.holo + QPointF(half, half));
		if(!free(stand) || !free(pad))
			return l;
		// With a way round both.
		for(const QPolygonF& p : { stand, pad })
		{
			const QRectF b = p.boundingRect().adjusted(-2.2, -2.2, 2.2, 2.2);
			taken << Box(b.topLeft(), b.bottomRight());
		}
	}
	const double least = (kDeskWidth + .8) / qMax(3.0, qMin(rx, ry) - kDeskBehind);
	// The aft of a round bridge is the captain's.
	const double reach = stage.reach;
	for(double apart = qMax(least, 2 * reach / qMax(1, crew)); ; apart = qMax(least * .6, apart * .85))
	{
		QList<Seat> seats;
		QList<QPolygonF> used = taken;
		for(double a = crew % 2 ? 0 : apart / 2; a <= reach && seats.size() < crew; a += .06)
			for(int side : { 1, -1 })
			{
				if(seats.size() >= crew || (a == 0 && side < 0))
					continue;
				const double t = a * side;
				Seat s;
				s.at = centre + QPointF(rx * std::cos(t), ry * std::sin(t));
				s.yaw = std::atan2(std::sin(t) / ry, std::cos(t) / rx);
				bool apartEnough = true;
				for(const Seat& o : seats)
					apartEnough = apartEnough && QLineF(o.at, s.at).length() >= apart * qMin(rx, ry) * .97;
				if(!apartEnough)
					continue;
				const QPolygonF p = Footprint(s.at, s.yaw, .3);
				if(!free(p))
					continue;
				bool hit = false;
				for(const QPolygonF& u : used)
					hit = hit || Overlap(p, u);
				if(hit)
					continue;
				used << p;
				seats << s;
			}
		if(seats.size() > l.crew.size())
			l.crew = seats;
		if(l.crew.size() >= crew || apart <= least * .6 + 1e-9)
			break;
	}
	l.ok = true;
	return l;
}

// The layouts whose seats are at set places round the captain: (x fore, y
// port) feet from the captain's seat. 'solid' has to be free floor, 'holos'
// is where a hologram's near edge would be.
struct Places
{
	Seat				captain;
	QList<Seat>			crew;
	QList<QPolygonF>	solid;
	double				rx = 6, ry = 6;
	double				holoFrom = 0;		// 0: none.
};

const double kWalkwayHalf = 2.6, kAisle = 1.7, kTierDepth = 7.0, kSeatPitch = 4.7;

QList<Places> PlacesOf(const QString& layout, int crew, double high)
{
	QList<Places> list;
	if(layout == "walkway")
		// The captain at the fore end of a raised walkway, the crew along
		// both its sides on the deck below, facing the walls of their pits.
		for(double gap : { 1.8, 1.0 })
		{
			Places p;
			p.captain.up = high;
			p.ry = kWalkwayHalf + gap + kDeskBehind;
			const int rows = qMax(2, (crew + 1) / 2);
			for(int i = 0; i < rows + 2; ++i)
				for(int side : { 1, -1 })
				{
					Seat s;
					s.at = QPointF(1.2 - i * kSeatPitch, side * p.ry);
					s.yaw = side * kPi / 2;
					p.crew << s;
				}
			p.rx = qMax(6.0, rows * kSeatPitch - 2);
			p.solid << Box(QPointF(-p.rx - kSteps - 1.5, -kWalkwayHalf), QPointF(PlatformFore(), kWalkwayHalf));
			p.holoFrom = PlatformFore() + 1.5;
			list << p;
		}
	else if(layout == "tiers")
		// Rows of desks, each higher than the one before it, an aisle through
		// their middle, and the captain highest, aft of them all.
		for(int side = qBound(1, (crew + 3) / 4, 3); side >= 1; --side)
		{
			Places p;
			p.captain.up = high;
			p.ry = kAisle + side * kSeatPitch + .3;
			p.rx = PlatformFore() + kTierDepth;
			for(int row = 0; row < 2; ++row)
				for(int k = 0; k < side; ++k)
					for(int hand : { 1, -1 })
					{
						Seat s;
						// The front row first: the helm looks out over nobody.
						s.at = QPointF(PlatformFore() + (row ? 0 : kTierDepth) + 2.1 + kDeskBehind, hand * (kAisle + kSeatPitch * (k + .5)));
						s.up = row ? high / 2 : 0;
						p.crew << s;
					}
			// Where the rows are short: on the deck, on both sides of the captain.
			for(int k = 0; k < 2; ++k)
				for(int back = 0; back < 2; ++back)
					for(int hand : { 1, -1 })
					{
						Seat s;
						s.at = QPointF(PlatformFore() - kDeskReach - 1 - back * 6.2, hand * (PlatformHalf() + 2.7 + k * kSeatPitch));
						p.crew << s;
					}
			p.solid << Box(QPointF(-PlatformAft() - kSteps - 1.0, -PlatformHalf()), QPointF(PlatformFore(), PlatformHalf()))
					<< Box(QPointF(PlatformFore(), -p.ry - 1.8), QPointF(p.rx + 2, p.ry + 1.8));
			p.holoFrom = p.rx + kTierDepth + 1.5;
			list << p;
		}
	else if(layout == "oval")
		// The captain in the middle, two desks before them, one behind them
		// and the rest along the aft walls.
		for(double ry : { 9.0, 8.0, 7.0, 6.2 })
			for(double rx : { 11.0, 9.5, 8.5 })
			{
				Places p;
				p.rx = rx;
				p.ry = ry;
				for(int side : { 1, -1 })
				{
					Seat s;
					s.at = QPointF(kDeskReach + 1.6 + kDeskBehind, side * 2.8);
					p.crew << s;
				}
				Seat tactical;
				tactical.at = QPointF(-(kDeskBehind + 1.9 + kDeskReach), 0);
				p.crew << tactical;
				for(double a = 1.45; a < kPi - .3; a += .05)
					for(int side : { 1, -1 })
					{
						Seat s;
						s.at = QPointF(rx * std::cos(a), side * ry * std::sin(a));
						s.yaw = std::atan2(side * std::sin(a) / ry, std::cos(a) / rx);
						p.crew << s;
					}
				p.solid << Box(QPointF(-kDeskBehind - .6, -2.6), QPointF(kDeskReach + .8, 2.6));
				list << p;
			}
	return list;
}

Layout TryPlaces(const std::function<bool(const QPolygonF&)>& free, const Places& p, const QPointF& at, int crew)
{
	Layout l;
	const QPolygonF captain = Footprint(at, 0, .2);
	if(!free(captain))
		return l;
	QList<QPolygonF> taken;
	taken << captain;
	for(const QPolygonF& s : p.solid)
	{
		if(!free(s.translated(at)))
			return l;
	}
	l.captain = p.captain;
	l.captain.at = at;
	for(const Seat& s : p.crew)
	{
		if(l.crew.size() >= crew)
			break;
		Seat seat = s;
		seat.at += at;
		const QPolygonF foot = Footprint(seat.at, seat.yaw, .25);
		bool hit = !free(foot);
		for(const QPolygonF& u : taken)
			hit = hit || Overlap(foot, u);
		if(hit)
			continue;
		taken << foot;
		l.crew << seat;
	}
	for(double size = 5; p.holoFrom > 0 && size >= 3 && l.holoSize == 0; size -= 1)
	{
		const QPointF c = at + QPointF(p.holoFrom + size / 2, 0);
		if(free(Box(c - QPointF(size / 2 + .8, size / 2 + .8), c + QPointF(size / 2 + .8, size / 2 + .8))))
		{
			l.holo = c;
			l.holoSize = size;
		}
	}
	l.rx = p.rx;
	l.ry = p.ry;
	l.ok = true;
	return l;
}

Layout Find(const TriPlan& plan, int room, int deck, const QString& layout, int crew, bool captain, double high)
{
	const bool round = layout == "round" || layout == "lookout";
	// All of the room on the deck, whatever its outline: what is free decides.
	QRectF floor;
	for(int y = 0; y < plan.Depth(); ++y)
		for(int x = 0; x < plan.Width(); ++x)
			if(plan.CellRoom(deck, x, y) == room)
				floor |= QRectF(plan.Corner(x, y), plan.Corner(x + 1, y + 1)).normalized();
	const QList<QPolygonF> keep = KeepClear(plan, deck);
	auto cellOf = [&](const QPointF& p) { return (p - plan.Corner(0, 0)) / plan.cellFeet; };
	auto free = [&](const QPolygonF& p) {
		for(int i = 0; i < p.size(); ++i)
			for(double t : { 0.0, .5 })
			{
				const QPointF c = cellOf(p.at(i) * (1 - t) + p.at((i + 1) % p.size()) * t);
				if(plan.RoomAtPoint(deck, c.x(), c.y()) != room)
					return false;
			}
		for(const QPolygonF& k : keep)
			if(Overlap(p, k))
				return false;
		return true;
	};
	if(layout == "walkway" || layout == "tiers" || layout == "oval")
	{
		Layout best;
		for(const Places& p : PlacesOf(layout, crew, high))
			for(double x = floor.left() + 1.5; x < floor.right(); x += 1.25)
				for(double y = 0; y < floor.height() / 2; y += 1.25)
					for(int side : { 1, -1 })
					{
						if(y == 0 && side < 0)
							continue;
						const QPointF at(x, floor.center().y() + y * side);
						Layout l = TryPlaces(free, p, at, crew);
						if(!l.ok)
							continue;
						// Everybody first, then a hologram, the middle, and roomy.
						l.score = l.crew.size() * 100 + l.holoSize * 3 - y * 3 + (layout == "oval" ? l.rx + l.ry * 2
								- std::fabs(x - floor.center().x()) * .5 : -std::fabs(x - floor.center().x()) * .3);
						if(l.score > best.score)
							best = l;
					}
		return best;
	}
	// Under the hub in the ceiling, or floating.
	const QPointF mid = cellOf(floor.center());
	const double most = round ? qMin(6.0, plan.HoloMostFeet(deck, "table") - .5)
			: qMin(layout == "throne" ? 12.0 : 9.0, plan.HoloMostFeet(deck, "floating", mid.x(), mid.y()));
	Stand stage = StandOf(layout, high);
	// The aft of a round bridge is the captain's; at the windows the crew sits
	// before them, and further round only where that is too little.
	if(round)
		stage.reach = captain ? kPi - .5 : kPi - .25;
	QList<double> reaches;
	if(layout == "lookout")
		reaches << 1.8;
	reaches << stage.reach;
	const double outer = kDeskReach + .5;
	Layout best;
	for(double size = std::floor(most * 2) / 2; size >= 3; size -= round ? .5 : 1)
	{
		// The least ways round: roomy first, and in a narrow bridge closer.
		const double walk = size > 3.9 ? 2.6 : 2.0;
		const double inner = round ? size / 2 + walk + kDeskBehind : stage.half + (layout == "throne" ? 2.0 : 2.4) + kDeskBehind;
		const double innerX = round ? inner : (stage.aft + stage.fore + .8 + size) / 2 + 2.4;
		for(double ry = inner; ry <= qMin(floor.height() / 2 - outer, inner + 5); ry += 1)
			for(double rx = qMax(innerX, ry); rx <= qMin(floor.width() / 2 - outer, qMax(innerX, ry) + 9) + 1e-9; rx += 1.5)
				for(double x = 0; x <= floor.width() / 2 - rx - outer + 1e-9; x += 2.5)
					for(double y = 0; y <= floor.height() / 2 - ry - outer + 1e-9; y += 2.5)
						for(int side = 0; side < 4; ++side)
						{
							if((x == 0 && side % 2) || (y == 0 && side > 1))
								continue;
							const QPointF off(side % 2 ? -x : x, side > 1 ? -y : y);
							Layout l;
							for(double reach : reaches)
							{
								Stand s = stage;
								s.reach = reach;
								l = Try(free, round, s, floor.center() + off, rx, ry, size, crew, captain);
								if(!l.ok || l.crew.size() >= crew)
									break;
							}
							if(!l.ok)
								continue;
							l.captain.up = round ? 0 : high;
							// Everybody first; then a big hologram, a snug ring, the middle.
							l.score = l.crew.size() * 100 + size * 3 - (rx + ry) * .5 - (x + y) * .4 - (rx - ry) * .3;
							if(l.score > best.score)
								best = l;
						}
		if(best.ok && best.crew.size() >= crew && size <= best.holoSize - 1)
			break;
	}
	return best;
}

}	// namespace

QList<QPair<QString, QString> > BridgeLayoutChoices()
{
	return QList<QPair<QString, QString> >() << qMakePair(QString(), QString("Rows facing fore"))
			<< qMakePair(QString("round"), QString("In the round: star map in the middle"))
			<< qMakePair(QString("platform"), QString("Captain's platform and a big hologram"))
			<< qMakePair(QString("walkway"), QString("Command walkway between crew pits"))
			<< qMakePair(QString("oval"), QString("Oval with a viewscreen, captain in the middle"))
			<< qMakePair(QString("throne"), QString("Throne on a dais under a great hologram"))
			<< qMakePair(QString("tiers"), QString("Rising rows, captain highest"))
			<< qMakePair(QString("lookout"), QString("Round table, crew at the windows"));
}

bool IsBridgeLayout(const QString& key)
{
	for(const QPair<QString, QString>& c : BridgeLayoutChoices())
		if(!key.isEmpty() && c.first == key)
			return true;
	return false;
}

int BridgeLayoutDecks(const QString& key)
{
	return key == "throne" ? 3 : key == "walkway" || key == "oval" || key == "tiers" || key == "lookout" ? 2 : 1;
}

bool ArrangeBridge(TriPlan& plan, int room, const QString& layout, QList<PlanStation>& stations, QString* why)
{
	auto no = [&](const QString& text) {
		if(why)
			*why = text;
		return false;
	};
	if(room < 0 || room >= plan.rooms.size())
		return no("there is no such room");
	int deck = 0;
	const QRect cells = RoomCells(plan, room, deck);
	if(cells.isEmpty())
		return no("the room has no floor of whole cells");
	int captainAt = -1;
	QList<int> crew;
	for(int i = 0; i < stations.size(); ++i)
		if(stations.at(i).type == "command" && captainAt < 0)
			captainAt = i;
		else
			crew << i;
	if(!IsBridgeLayout(layout))
		return no("there is no such bridge layout");
	const bool round = layout == "round" || layout == "lookout";
	// A ship without a captain: the helm has the platform.
	for(int i = 0; !round && captainAt < 0 && i < crew.size(); ++i)
		if(stations.at(crew.at(i)).type == "helm" || i == crew.size() - 1)
			captainAt = crew.takeAt(i);
	// The desk behind the captain is fire control's.
	if(layout == "oval")
		for(int i = 2; i < crew.size(); ++i)
			if(stations.at(crew.at(i)).type == "firecontrol")
			{
				crew.move(i, 2);
				break;
			}
	const QPointF middle = QRectF(cells).center();
	const double clear = plan.TallFeet(deck, middle.x(), middle.y());
	const double high = layout == "throne" ? 1.8 : layout == "tiers" ? qBound(1.8, clear - 6.4, 3.4)
			: layout == "oval" || round ? 0 : qBound(1.5, clear - 6.4, double(TriPlan::kPlatformFeet));
	Layout l = Find(plan, room, deck, layout, crew.size(), captainAt >= 0 || !round, high);
	if(layout == "throne" && (!l.ok || l.crew.size() < crew.size()))
	{
		const Layout low = Find(plan, room, deck, layout, crew.size(), true, 1.2);
		if(low.ok && (!l.ok || low.crew.size() > l.crew.size()))
			l = low;
	}
	if(!l.ok || l.crew.size() < .6 * crew.size())
		return no(QString("the room is too small for it (it takes about %1 of clear floor)").arg(round || layout == "oval" ? "22 by 24 ft" : layout == "throne" ? "24 by 28 ft" : "20 by 30 ft"));
	auto cellOf = [&](const QPointF& p) { return (p - plan.Corner(0, 0)) / plan.cellFeet; };
	PlanHolo h;
	h.deck = deck;
	h.kind = "nav";
	h.place = round ? "table" : "floating";
	h.size = l.holoSize;
	h.x = cellOf(l.holo).x();
	h.y = cellOf(l.holo).y();
	if(l.holoSize > 0)
		plan.holos << h;
	QSet<int> used;
	auto put = [&](int i, const Seat& s) {
		PlanStation st = stations.at(i);
		st.deck = deck;
		st.x = cellOf(s.at).x();
		st.y = cellOf(s.at).y();
		st.yaw = std::fmod(s.yaw * 180 / kPi + 720, 360);
		st.raised = s.up;
		plan.stations << st;
		used << i;
	};
	if(captainAt >= 0)
		put(captainAt, l.captain);
	for(int i = 0; i < l.crew.size() && i < crew.size(); ++i)
		put(crew.at(i), l.crew.at(i));
	QList<PlanStation> left;
	for(int i = 0; i < stations.size(); ++i)
		if(!used.contains(i))
			left << stations.at(i);
	stations = left;
	plan.rooms[room].bridgeLayout = layout;
	plan.rooms[room].bridgeRx = l.rx;
	plan.rooms[room].bridgeRy = l.ry;
	return true;
}

QString RearrangeBridge(TriPlan& plan, int room, const QString& layout, QString* why)
{
	if(room < 0 || room >= plan.rooms.size())
		return QString();
	TriPlan to = plan;
	QList<PlanStation> stations;
	auto here = [&](int deck, double x, double y) { return plan.RoomAtPoint(deck, x, y) == room; };
	for(int i = to.stations.size() - 1; i >= 0; --i)
	{
		const PlanStation& st = to.stations.at(i);
		if(!here(st.deck, st.x, st.y) || st.type == "gunner" || st.type == "transporter")
			continue;
		stations.prepend(st);
		to.stations.removeAt(i);
	}
	if(stations.isEmpty())
		for(const char* type : { "command", "helm", "navigator", "sensor", "shield", "firecontrol", "engineer" })
		{
			if(to.leaveOut.contains(type))
				continue;
			PlanStation st;
			st.type = type;
			st.bay = st.type == "firecontrol" ? to.NextWeaponBay() : 0;
			stations << st;
		}
	for(int i = to.holos.size() - 1; i >= 0; --i)
		if(here(to.holos.at(i).deck, to.holos.at(i).x, to.holos.at(i).y) && to.holos.at(i).kind != "damage")
			to.holos.removeAt(i);
	const int all = stations.size();
	if(layout.isEmpty())
	{
		int deck = 0;
		if(!RowBridge(to, room, stations, 0, 0) || RoomCells(to, room, deck).isEmpty())
		{
			if(why)
				*why = "the room is too small";
			return QString();
		}
		to.rooms[room].bridgeLayout.clear();
	}
	else if(!ArrangeBridge(to, room, layout, stations, why))
		return QString();
	plan = to;
	QString text = QString("%1 stations placed").arg(all - stations.size());
	if(!stations.isEmpty())
	{
		QStringList left;
		for(const PlanStation& st : stations)
			left << st.type;
		text += QString("; no room for %1 (the build puts in what the ship needs)").arg(left.join(", "));
	}
	return text + ".";
}

bool RowBridge(TriPlan& plan, int room, QList<PlanStation>& stations, int* tablesOut, double* sizeOut)
{
	int deck = 0;
	const QRect cells = RoomCells(plan, room, deck);
	if(cells.isEmpty())
		return false;
	int captainAt = -1;
	for(int i = 0; i < stations.size() && captainAt < 0; ++i)
		if(stations.at(i).type == "command")
			captainAt = i;
	const bool captain = captainAt >= 0;
	QList<PlanStation> types = stations;
	PlanStation chief;
	if(captain)
		chief = types.takeAt(captainAt);
	// From above with fore up: x to starboard, y fore.
	auto box = [&](const QRect& c) {
		const QPointF a = plan.Corner(c.left(), c.top()), b = plan.Corner(c.right() + 1, c.bottom() + 1);
		return QRectF(QPointF(-b.y(), a.x()), QPointF(-a.y(), b.x())).normalized();
	};
	const QRectF floor = box(cells);
	QList<QRectF> keep;
	auto clear = [&](int d, const QRect& c) {
		if(d == deck)
			keep << box(c).adjusted(-1, -1, 1, 1);
	};
	for(const PlanDoor& d : plan.doors)
		clear(d.deck, QRect(d.cx, d.cy, 1, 1).adjusted(d.side == TRI_W ? -1 : 0, d.side == TRI_S ? -1 : 0,
				d.side == TRI_E ? 1 : 0, d.side == TRI_N ? 1 : 0));
	for(const PlanLadder& l : plan.ladders)
		for(int d : { l.deck, l.deck + 1 })
			clear(d, QRect(l.cx, l.cy, 1, 1));
	for(const PlanStair& st : plan.stairs)
		for(int lane = 0; lane < qMax(1, st.width); ++lane)
			for(int i = 0; i <= plan.StairCells(st); ++i)
			{
				int x, y;
				plan.StairCell(st, i, x, y, lane);
				for(int d : { st.deck, st.deck + 1 })
					clear(d, QRect(x, y, 1, 1));
			}
	const BridgeSeats bare = LayOutBridge(floor, types.size(), captain, keep);
	BridgeSeats seats = bare;
	// The tables: the biggest two that cost no station its place, else one.
	const double walk = 2.5;
	QList<QPointF> tables;
	double size = 0;
	const double most = qMin(5.0, plan.HoloMostFeet(deck, "table"));
	for(int count : { 2, 1 })
		for(double sz = 5; sz >= 3 && tables.isEmpty(); sz -= .5)
		{
			if(sz > most)
				continue;
			// Side by side, or one behind the other.
			double best = 0;
			for(int across : { 1, 0 })
				for(double y = floor.top() + walk + sz / 2; y <= floor.bottom() - walk - sz / 2; y += 1)
				{
					const double off = (sz + walk) / 2;
					QList<QPointF> at;
					if(count == 1)
						at << QPointF(floor.center().x(), y);
					else if(across)
						at << QPointF(floor.center().x() - off, y) << QPointF(floor.center().x() + off, y);
					else
						at << QPointF(floor.center().x(), y + off) << QPointF(floor.center().x(), y - off);
					QList<QRectF> with = keep;
					double room = 1e9;		// The least way left round them.
					for(const QPointF& p : at)
					{
						const QRectF r(p.x() - sz / 2, p.y() - sz / 2, sz, sz);
						room = qMin(room, qMin(qMin(r.left() - floor.left(), floor.right() - r.right()),
								qMin(r.top() - floor.top(), floor.bottom() - r.bottom())));
						for(const QRectF& k : keep)
							if(k.intersects(r))
								room = -1;
						with << r.adjusted(-walk, -walk, walk, walk);
					}
					if(room < walk)
						continue;
					const BridgeSeats s = LayOutBridge(floor, types.size(), captain, with);
					if(s.crew.size() < bare.crew.size() || s.hasCaptain != bare.hasCaptain || s.captainBehind != bare.captainBehind)
						continue;
					for(const BridgeSeat& c : s.crew + (s.hasCaptain ? QList<BridgeSeat>() << s.captain : QList<BridgeSeat>()))
						for(const QPointF& p : at)
							room = qMin(room, std::hypot(c.x - p.x(), c.y - p.y()) - sz / 2);
					if(room > best)
					{
						best = room;
						tables = at;
						seats = s;
						size = sz;
					}
				}
		}
	auto cellPoint = [&](double x, double y) { return (QPointF(y, -x) - plan.Corner(0, 0)) / plan.cellFeet; };
	for(int i = 0; i < tables.size(); ++i)
	{
		const QPointF c = cellPoint(tables.at(i).x(), tables.at(i).y());
		PlanHolo h;
		h.deck = deck;
		h.x = c.x();
		h.y = c.y();
		h.kind = i ? "sensors" : "nav";
		h.size = size;
		plan.holos << h;
	}
	auto put = [&](PlanStation st, const BridgeSeat& s) {
		const QPointF c = cellPoint(s.x, s.y);
		st.deck = deck;
		st.x = c.x();
		st.y = c.y();
		st.yaw = fmod(s.yaw * 180 / M_PI - 90 + 720, 360);
		st.raised = 0;
		plan.stations << st;
	};
	if(captain && seats.hasCaptain)
		put(chief, seats.captain);
	stations.clear();
	for(int i = 0; i < types.size(); ++i)
		if(i < seats.crew.size())
			put(types.at(i), seats.crew.at(i));
		else
			stations << types.at(i);
	if(captain && !seats.hasCaptain)
		stations.prepend(chief);
	plan.rooms[room].bridgeLayout.clear();
	if(tablesOut)
		*tablesOut = tables.size();
	if(sizeOut)
		*sizeOut = size;
	return true;
}

//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
// The structure.

namespace {

struct Mesh
{
	AuScFaceList	faces;
	int				tris = 0;
};

// Wound for the game: seen from the side away from 'ref' (interiortrim.cpp).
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

// A convex profile (a, b) pushed from c0 to c1; 'at' gives the point of (a, b, c).
typedef std::function<AuPoint(double, double, double)> At;
void Prism(Mesh& mesh, const At& at, const QList<QPointF>& profile, double c0, double c1, const QColor& colour, float glow = 0,
		bool caps = true)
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
	{
		const int j = (i + 1) % n;
		Tri(mesh, r0.at(i), r0.at(j), r1.at(j), middle, colour, glow);
		Tri(mesh, r0.at(i), r1.at(j), r1.at(i), middle, colour, glow);
	}
	for(int i = 1; caps && i + 1 < n; ++i)
	{
		Tri(mesh, r0.at(0), r0.at(i), r0.at(i + 1), middle, colour, glow);
		Tri(mesh, r1.at(0), r1.at(i), r1.at(i + 1), middle, colour, glow);
	}
}

QList<QPointF> Rect(double a0, double b0, double a1, double b1)
{
	return QList<QPointF>() << QPointF(a0, b0) << QPointF(a1, b0) << QPointF(a1, b1) << QPointF(a0, b1);
}

QList<QPointF> Disc(double r, int sides, double ca = 0, double cb = 0)
{
	QList<QPointF> ring;
	for(int i = 0; i < sides; ++i)
		ring << QPointF(ca + std::cos((i + .5) * 2 * kPi / sides) * r, cb + std::sin((i + .5) * 2 * kPi / sides) * r);
	return ring;
}

// The colours of a bridge: of the room's interior style where it has one.
struct Look
{
	QColor	frame, dark, panel, light, accent;
};

Look LookOf(const TriPlan& plan, const PlanRoom& room)
{
	Look k;
	const QString l = room.bridgeLayout;
	if(l == "walkway")
		k = Look{ QColor(74, 78, 84), QColor(26, 28, 32), QColor(48, 51, 56), QColor(236, 242, 250), QColor(224, 40, 44) };
	else if(l == "oval")
		k = Look{ QColor(150, 146, 142), QColor(70, 70, 76), QColor(124, 118, 114), QColor(255, 250, 238), QColor(244, 160, 48) };
	else if(l == "throne")
		k = Look{ QColor(226, 224, 218), QColor(48, 44, 54), QColor(116, 74, 44), QColor(255, 236, 200), QColor(222, 172, 62) };
	else if(l == "tiers")
		k = Look{ QColor(104, 134, 120), QColor(40, 54, 50), QColor(76, 100, 90), QColor(190, 236, 222), QColor(96, 168, 228) };
	else if(l == "lookout")
		k = Look{ QColor(108, 118, 130), QColor(46, 52, 62), QColor(80, 90, 102), QColor(236, 244, 255), QColor(80, 176, 236) };
	else if(l == "round")
		k = Look{ QColor(142, 140, 164), QColor(62, 60, 80), QColor(112, 110, 134), QColor(226, 224, 255), QColor(120, 160, 255) };
	else
		k = Look{ QColor(66, 74, 84), QColor(34, 39, 46), QColor(50, 57, 66), QColor(170, 232, 246), QColor(214, 44, 36) };
	InteriorStyle style;
	if(FindInteriorStyle(RoomInteriorStyle(plan, room), style))
	{
		k.frame = style.trim;
		k.dark = style.trim.darker(170);
		k.panel = style.trim.darker(125);
		k.accent = style.accent;
		if(style.light.isValid())
			k.light = style.light;
	}
	return k;
}

struct Builder
{
	Builder(AuDesign& d, const TriPlan& p, const AuMatrix4x4& t, const AuPoint& s, int faceLimit, InteriorTrimResult& r)
		: design(d), plan(p), turn(t), shift(s), limit(faceLimit), result(r) {}
	AuDesign&				design;
	const TriPlan&			plan;
	const AuMatrix4x4&		turn;
	const AuPoint&			shift;
	int						limit;
	InteriorTrimResult&		result;
	QList<Obstacle>			obstacles;
	QList<QPair<AuPoint, AuPoint> >	walks, windows;
	int						room = 0, deck = 0;
	QString					group;
	QPointF					centre, fore = QPointF(1, 0), port = QPointF(0, 1);
	double					rx = 0, ry = 0, clear = 9;
	Look					look;
	bool					capped = false;
	AuPoint					origin, unitX, unitY;	// The plan's axes in the design (Ready).
	mutable QHash<qint64, double>	clears;		// ClearAt by cell.

	void Ready()
	{
		origin = turn.Project(AuPoint(0, 0, 0)) + shift;
		unitX = turn.Project(AuPoint(1, 0, 0)) + shift - origin;
		unitY = turn.Project(AuPoint(0, 1, 0)) + shift - origin;
	}
	// How high the room is at a point: more where the decks above are open to it.
	double ClearAt(const QPointF& p) const
	{
		const QPointF c = (p - plan.Corner(0, 0)) / plan.cellFeet;
		const QPoint cell(int(std::floor(c.x())), int(std::floor(c.y())));
		const qint64 key = qint64(cell.y()) * 100000 + cell.x();
		QHash<qint64, double>::const_iterator it = clears.constFind(key);
		if(it == clears.constEnd())
			it = clears.insert(key, plan.TallFeet(deck, cell.x() + .5, cell.y() + .5));
		return it.value();
	}
	// Under the ceiling, wherever it is.
	bool Under(const Mesh& piece) const
	{
		const double floor = plan.DeckFloor(deck) + plan.floorFeet / 2;
		for(const AuScFace* f : piece.faces)
			for(int v = 0; v < f->VertexCount(); ++v)
			{
				const AuPoint q = AuPoint(f->Vertex(v)) - origin;
				const double up = q.z - floor;
				if(up > clearLow && up > ClearAt(QPointF(q.Dot(unitX), q.Dot(unitY))) + .01)
					return false;
			}
		return true;
	}
	double					clearLow = 9;		// The deck's own ceiling.

	AuPoint P(const QPointF& p, double up) const
	{
		return turn.Project(AuPoint(p.x(), p.y(), plan.DeckFloor(deck) + plan.floorFeet / 2 + up)) + shift;
	}
	// On the crew's ellipse at an angle, 'off' feet outside where they sit.
	QPointF E(double angle, double off) const
	{
		return centre + fore * ((rx + off) * std::cos(angle)) + port * ((ry + off) * std::sin(angle));
	}
	At Round() const { return [this](double off, double up, double angle) { return P(E(angle, off), up); }; }
	bool InRoom(const QPointF& p) const
	{
		const QPointF c = (p - plan.Corner(0, 0)) / plan.cellFeet;
		return plan.RoomAtPoint(deck, c.x(), c.y()) == room;
	}
	static void Grow(AuPoint& mn, AuPoint& mx, const AuPoint& p)
	{
		mn = mn.Min(p);
		mx = mx.Max(p);
	}
	// Whether a walk path passes the box.
	bool OnWalk(const AuPoint& mn, const AuPoint& mx) const
	{
		for(const auto& w : walks)
		{
			const int n = qMax(2, int(w.first.Distance(w.second) * 2));
			for(int i = 0; i <= n; ++i)
			{
				const AuPoint p = w.first + (w.second - w.first) * (double(i) / n);
				if(p.x > mn.x - 1 && p.x < mx.x + 1 && p.y > mn.y - 1 && p.y < mx.y + 1 && p.z > mn.z - 4 && p.z < mx.z + 1)
					return true;
			}
		}
		return false;
	}
	// Adds 'piece' to 'to' where nothing is in its way; 'solid': off the walk paths too.
	bool Put(Mesh& to, const Mesh& piece, bool solid = false)
	{
		AuPoint mn(1e30, 1e30, 1e30), mx(-1e30, -1e30, -1e30);
		for(const AuScFace* f : piece.faces)
			for(int v = 0; v < f->VertexCount(); ++v)
				Grow(mn, mx, f->Vertex(v));
		if(piece.tris == 0 || !Under(piece) || ObstacleHit(obstacles, mn, mx) || (solid && OnWalk(mn, mx)))
			return false;
		to.faces.AddFaces(piece.faces);
		to.tris += piece.tris;
		return true;
	}
	void Add(Mesh& mesh)
	{
		if(mesh.tris == 0)
			return;
		if(limit > 0 && result.faces + mesh.tris > limit)
		{
			capped = true;
			return;
		}
		AuScMesh part;
		part.AddFaces(mesh.faces);
		part.SetGroupName(group);
		if(part.IsValid() && design.Parts().AddPart(part))
		{
			++result.parts;
			result.faces += mesh.tris;
		}
	}
	// A straight tube or square bar between two points.
	Mesh Tube(const AuPoint& a, const AuPoint& b, double r, int sides, const QColor& colour, float glow = 0) const
	{
		AuPoint d = b - a;
		const double len = d.Length();
		d = d / qMax(1e-6, len);
		AuPoint s = d.Cross(std::fabs(d.z) > .9 ? AuPoint(1, 0, 0) : AuPoint(0, 0, 1));
		s.Unit();
		const AuPoint u = s.Cross(d);
		Mesh m;
		Prism(m, [&](double p, double q, double c) { return a + d * c + s * p + u * q; }, Disc(r, sides), 0, len, colour, glow);
		return m;
	}
	// A band round the ellipse, piece by piece, where 'want' and nothing in its way.
	void Band(Mesh& to, const QList<QPointF>& profile, int pieces, const QColor& colour, float glow, bool solid,
			const std::function<bool(double, double)>& want = std::function<bool(double, double)>())
	{
		for(int i = 0; i < pieces; ++i)
		{
			const double a0 = i * 2 * kPi / pieces, a1 = (i + 1) * 2 * kPi / pieces;
			bool in = true;
			for(double a : { a0, a1 })
				for(const QPointF& p : profile)
					in = in && InRoom(E(a, p.x()));
			if(!in || (want && !want(a0, a1)))
				continue;
			Mesh m;
			Prism(m, Round(), profile, a0, a1, colour, glow);
			Put(to, m, solid);
		}
	}
	// The same, its profile for the height of the room there ('at' feet out).
	void TallBand(Mesh& to, double at, const std::function<QList<QPointF>(double)>& profile, int pieces, const QColor& colour, float glow,
			bool solid, const std::function<bool(double, double)>& want = std::function<bool(double, double)>())
	{
		for(int i = 0; i < pieces; ++i)
		{
			const double a0 = i * 2 * kPi / pieces, a1 = (i + 1) * 2 * kPi / pieces;
			const double h = qMin(ClearAt(E(a0, at)), ClearAt(E(a1, at)));
			const QList<QPointF> shape = profile(h);
			bool in = true;
			for(double a : { a0, a1 })
				for(const QPointF& p : shape)
					in = in && InRoom(E(a, p.x()));
			if(!in || (want && !want(a0, a1)))
				continue;
			Mesh m;
			Prism(m, Round(), shape, a0, a1, colour, glow);
			Put(to, m, solid);
		}
	}
	// Whether a window is seen from the middle that way.
	bool Window(double angle) const
	{
		const QPointF d = E(angle, 100) - centre;
		const double len = std::hypot(d.x(), d.y());
		for(double u = 4; u < 70; u += .7)
		{
			const AuPoint p = P(centre + d * (u / len), 4.5);
			for(const auto& w : windows)
				if(p.x > w.first.x - 1 && p.x < w.second.x + 1 && p.y > w.first.y - 1 && p.y < w.second.y + 1
						&& p.z > w.first.z - 3 && p.z < w.second.z + 3)
					return true;
		}
		return false;
	}
	// Keeps a way open from each door, ladder, hatch and stair of the room to
	// the crew's circle, as if the crew walked there, two abreast.
	void Ways()
	{
		auto way = [&](int cx, int cy) {
			if(plan.CellRoom(deck, cx, cy) != room)
				return;
			const QPointF from = plan.CellCentre(cx, cy), d = centre - from;
			const double len = std::hypot(d.x(), d.y());
			// Where the line meets the circle.
			double u = 0;
			for(; u < len; u += .5)
			{
				const QPointF p = from + d * (u / len) - centre;
				const double x = QPointF::dotProduct(p, fore) / rx, y = QPointF::dotProduct(p, port) / ry;
				if(x * x + y * y <= 1)
					break;
			}
			if(len < .1 || u <= 0)
				return;
			const QPointF aside = QPointF(-d.y(), d.x()) / len * 1.3;
			for(int s = -1; s <= 1; ++s)
				walks << qMakePair(P(from + aside * s, 3), P(from + d * (u / len) + aside * s, 3));
		};
		for(const PlanDoor& door : plan.doors)
			if(door.deck == deck)
			{
				way(door.cx, door.cy);
				way(door.cx + (door.side == TRI_E ? 1 : door.side == TRI_W ? -1 : 0),
						door.cy + (door.side == TRI_N ? 1 : door.side == TRI_S ? -1 : 0));
			}
		for(const PlanLadder& l : plan.ladders)
			if(l.deck == deck || l.deck + 1 == deck)
				way(l.cx, l.cy);
		for(const PlanHatch& h : plan.hatches)
			if(h.deck == deck || h.deck + 1 == deck)
				way(h.cx, h.cy);
		for(const PlanStair& st : plan.stairs)
			if(st.deck == deck || st.deck + 1 == deck)
				for(int end : { 0, plan.StairCells(st) })
				{
					int x, y;
					plan.StairCell(st, end, x, y, 0);
					way(x, y);
				}
	}
	// Feet from the ellipse outwards to the room's wall.
	double ToWall(double angle, double off) const
	{
		const QPointF from = E(angle, off), d = E(angle, off + 1) - from;
		double u = 0;
		while(u < 40 && InRoom(from + d * u))
			u += .25;
		return u;
	}

	// The room made round: a curved wall behind the desks across its corners,
	// where no window, door or way is behind it.
	void Corners(const QColor& colour, const QColor& screens)
	{
		const double off = kDeskReach + .7;
		Mesh wall, light;
		auto corner = [&](double a0, double a1) {
			const double a = (a0 + a1) / 2;
			return ToWall(a, off) > 2.5 && !Window(a) && !Window(a0) && !Window(a1);
		};
		TallBand(wall, off + .25, [&](double h) { return Rect(off, .02, off + .25, h - .02); }, 40, colour, 0, true, corner);
		if(wall.tris)
			TallBand(light, off + .25, [&](double h) { return Rect(off - .06, h - 2.0, off - .01, h - 1.8); }, 40, look.light, .9f, true, corner);
		// Glowing panels on it, at eye height.
		Mesh panels;
		if(wall.tris)
			Band(panels, Rect(off - .07, 3.4, off - .01, 5.7), 80, screens, .6f, true, [&](double a0, double a1) {
				const int i = qRound(a0 / (2 * kPi / 80));
				return i % 4 != 3 && corner(std::floor(i / 2) * kPi / 20, (std::floor(i / 2) + 1) * kPi / 20) && a1 > a0;
			});
		Add(wall);
		Add(light);
		Add(panels);
		Upper(off, corner);
	}

	// The upper part of a tall room's curved wall: ribs, a line of light and
	// long panels between them.
	void Upper(double off, const std::function<bool(double, double)>& where)
	{
		Mesh ribs, line, plates, backs;
		TallBand(line, off + .2, [&](double h) { return h > clearLow + 3 ? Rect(off - .07, 8.1, off - .01, 8.35) : Rect(off, -9, off, -9); }, 40, look.light, .9f, true, where);
		for(int i = 0; i < 40; ++i)
		{
			const double a0 = i * kPi / 20, a1 = a0 + kPi / 20, w = a1 - a0, h = qMin(ClearAt(E(a0, off)), ClearAt(E(a1, off)));
			if(h < clearLow + 3 || !where(a0, a1) || !InRoom(E(a0, off + .25)) || !InRoom(E(a1, off + .25)))
				continue;
			// Over a doorway too, where the wall below is left open.
			Mesh r, p, back;
			Flat(back, Round()(off + .04, 8, a0), Round()(off + .04, 8, a1), Round()(off + .04, h - .05, a1), Round()(off + .04, h - .05, a0), P(E(a0, off + 6), 12), look.frame);
			if(!Put(backs, back, true))
				continue;
			if(i % 2 == 0)
				Prism(r, Round(), QList<QPointF>() << QPointF(off - .3, 8.6) << QPointF(off, 8.4) << QPointF(off, h - .05) << QPointF(off - 1.1, h - .05), a0 - w * .08, a0 + w * .08, look.frame);
			Put(ribs, r, true);
			Prism(p, Round(), Rect(off - .1, 9.2, off - .01, h - 2.4), a0 + w * .16, a1 - w * .16, i % 2 ? look.frame.darker(112) : look.frame.darker(124));
			Put(plates, p, true);
		}
		Add(backs);
		Add(ribs);
		Add(line);
		Add(plates);
	}

	// A low bank of consoles behind the desks, all round where nobody walks,
	// with glowing panels on its slope.
	void Bank(const QColor& colour, const QColor& screens)
	{
		const double o = kDeskReach;
		Mesh bank, glow;
		Band(bank, QList<QPointF>() << QPointF(o + .08, .02) << QPointF(o + .65, .02) << QPointF(o + .65, 2.9) << QPointF(o + .08, 2.2),
				40, colour, 0, true);
		Band(glow, QList<QPointF>() << QPointF(o + .14, 2.3) << QPointF(o + .59, 2.85) << QPointF(o + .59, 2.9) << QPointF(o + .14, 2.35),
				80, screens, .8f, true, [&](double a0, double a1) { return qRound((a0 + a1) * 20 / kPi) % 8 != 7; });
		Add(bank);
		if(bank.tris)
			Add(glow);
	}

	void InTheRound(double table)
	{
		const double h = clear, ring = -kDeskBehind - .7;
		// Pillars, between the seats behind them, with a rail on every other span.
		QList<double> at;
		Mesh pillars, collars, rails;
		for(int i = 0; i < 6; ++i)
		{
			const double a = (i + .5) * kPi / 3;
			const QPointF p = E(a, ring);
			Mesh m, c;
			auto up = [&](double x, double y, double z) { return P(p + QPointF(x, y), z); };
			Prism(m, up, Disc(.34, 8), .02, h - .02, look.dark);
			Prism(c, up, Disc(.48, 8), .02, 2.7, look.frame);
			if(!Put(pillars, m, true))
				continue;
			Put(collars, c);
			at << a;
		}
		for(int i = 0; i < 6; i += 2)
		{
			// The front, and the two aft sides beside the captain: the ways in are between.
			const double a0 = (i * 1.0 - .5) * kPi / 3, step = kPi / 3 / 5;
			for(double z : { 1.9, 3.3 })
				for(int k = 0; k < 5; ++k)
					Put(rails, Tube(P(E(a0 + k * step, ring), z), P(E(a0 + (k + 1) * step, ring), z), z > 3 ? .1 : .06, 6, look.frame), true);
		}
		Add(pillars);
		Add(collars);
		Add(rails);
		// The ceiling: a heavy ring over the pillars with light under it, and
		// spokes to a hub over the table.
		Mesh band, light, spokes;
		Band(band, QList<QPointF>() << QPointF(ring - .7, h - .8) << QPointF(ring + .7, h - .8) << QPointF(ring + 1.2, h - .02)
				<< QPointF(ring - .9, h - .02), 32, look.panel, 0, false);
		Band(light, Rect(ring - .25, h - .9, ring + .25, h - .81), 32, look.light, 1.f, false);
		for(int i = 0; i < 6; ++i)
		{
			const double a = (i + .5) * kPi / 3;
			Put(spokes, Tube(P(centre + (E(a, ring) - centre) * .16, h - .25), P(E(a, ring - .8), h - .25), .14, 4, look.dark));
		}
		{
			Mesh hub;
			Prism(hub, [&](double x, double y, double z) { return P(centre + QPointF(x, y), z); }, Disc(1.3, 10), h - .42, h - .02, look.dark);
			Put(spokes, hub);
		}
		Add(band);
		Add(light);
		Add(spokes);
		// The floor inside: lit gratings in two circles round the table.
		Mesh grate, frame;
		const double from = table / 2 * 1.45 + .4, to = qMin(rx, ry) + ring - .7;
		for(int c = 0; c < 2 && to - from > 1.2; ++c)
		{
			const double r0 = from + (to - from) * c / 2 + .1, r1 = from + (to - from) * (c + 1) / 2 - .1;
			for(int i = 0; i < 24; ++i)
			{
				const double a0 = (i + .07) * kPi / 12, a1 = (i + .93) * kPi / 12;
				Mesh m;
				Prism(m, [&](double r, double z, double a) { return P(centre + QPointF(std::cos(a), std::sin(a)) * r, z); },
						Rect(r0, .01, r1, .05), a0, a1, look.light.darker(i % 2 ? 118 : 140), i % 2 ? .75f : .5f);
				Put(grate, m);
			}
		}
		Add(grate);
		// Over the desks a sloping hood, lit below.
		Mesh hood, under;
		const double o = kDeskReach;
		TallBand(hood, o + .5, [&](double h) { return QList<QPointF>() << QPointF(o - 1.2, h - 1.1) << QPointF(o + .5, h - 1.9)
				<< QPointF(o + .5, h - .02) << QPointF(o - 1.2, h - .02); }, 36, look.frame, 0, false, [&](double a0, double a1) { return !Window((a0 + a1) / 2); });
		if(hood.tris)
			TallBand(under, o + .5, [&](double h) { return QList<QPointF>() << QPointF(o - .8, h - 1.42) << QPointF(o - .2, h - 1.7)
					<< QPointF(o - .2, h - 1.6) << QPointF(o - .8, h - 1.32); }, 36, look.light, 1.f, false, [&](double a0, double a1) { return !Window((a0 + a1) / 2); });
		Add(hood);
		Add(under);
		// The table's sides: lit panels behind a cross of braces.
		Mesh skirt, braces;
		const double s = table / 2 - .35, top = TriPlan::kHoloTableFeet - .4;
		for(int side = 0; side < 4; ++side)
		{
			const QPointF n = Along(side * kPi / 2), t(-n.y(), n.x());
			auto at = [&](double along, double up, double out) { return P(centre + n * (s + out) + t * along, up); };
			Prism(skirt, at, Rect(-s, .06, s, top), -.12, 0, look.light.darker(125), .35f);
			for(double u : { -s, 0.0 })
				for(int way = 0; way < 2; ++way)
				{
					const Mesh m = Tube(at(u, way ? top - .1 : .16, .05), at(u + s, way ? .16 : top - .1, .05), .07, 4, look.frame.lighter(150));
					braces.faces.AddFaces(m.faces);
					braces.tris += m.tris;
				}
		}
		Add(skirt);
		Add(braces);
		Bank(look.frame, look.accent.darker(130));
		Corners(look.panel, look.accent.darker(150));
	}

	void OnPlatform(const QPointF& captain, const QPointF& holo, bool over, double high)
	{
		const double h = clear, aft = PlatformAft(), front = PlatformFore(), w = PlatformHalf();
		// Feet front and to port of the captain's seat.
		auto L = [&](double x, double y, double z) { return P(captain + fore * x + port * y, z); };
		const At alongX = [&](double y, double z, double x) { return L(x, y, z); };
		const At across = [&](double x, double z, double y) { return L(x, y, z); };
		// What people stand on: the deck of it, and a slope under the steps.
		{
			Mesh stand;
			Prism(stand, across, QList<QPointF>() << QPointF(-aft - kSteps, -.05) << QPointF(front, -.05) << QPointF(front, high)
					<< QPointF(-aft, high), -w, w, look.dark);
			AuScBarrier barrier;
			barrier.AddFaces(stand.faces);
			barrier.SetGroupName(group);
			if(!barrier.IsValid() || !design.Parts().AddPart(barrier))
			{
				result.warnings << "The captain's platform was not taken by the engine; their seat is raised without one.";
				return;
			}
		}
		Mesh body, plate, edge, red;
		// The body: armoured sides, leaning in, a dark deck plate, light round its top.
		Prism(body, alongX, QList<QPointF>() << QPointF(-w, .02) << QPointF(w, .02) << QPointF(w - .1, high - .45) << QPointF(w - .4, high - .06)
				<< QPointF(-w + .4, high - .06) << QPointF(-w + .1, high - .45), -aft, front, look.panel);
		Prism(plate, alongX, Rect(-w + .4, high - .06, w - .4, high), -aft, front, look.dark);
		for(int s = -1; s <= 1; s += 2)
		{
			Prism(edge, alongX, Rect(s * (w - .36), high - .05, s * (w - .24), high + .03), -aft + .3, front - .3, look.light, 1.f);
			Prism(red, alongX, Rect(s * (w + .01), .35, s * (w - .06), .5), -aft + .4, front - .4, look.accent, .9f);
			// Housings beside the steps and at the front corners.
			for(double x : { -aft, front - 1.3 })
				Prism(body, across, QList<QPointF>() << QPointF(x - .1, .02) << QPointF(x + 1.4, .02) << QPointF(x + 1.4, high + .25)
						<< QPointF(x + 1.0, high + .55) << QPointF(x + .3, high + .55) << QPointF(x - .1, high + .15), s * (w - .15), s * (w + .55), look.frame);
			Prism(red, across, Rect(-aft + .2, high - .35, -aft + 1.1, high - .2), s * (w + .55), s * (w + .59), look.accent, 1.f);
		}
		// Open steps with a lit nose each.
		const double half = 1.7;
		for(int i = 0; i < 3; ++i)
		{
			const double x = -aft - kSteps + i, z = high * (i + 1) / 4;
			Prism(plate, across, Rect(x + .1, z - .12, x + 1.15, z), -half, half, look.frame);
			Prism(edge, across, Rect(x + .06, z - .1, x + .1, z - .02), -half + .2, half - .2, look.light, 1.f);
		}
		Add(body);
		Add(plate);
		Add(edge);
		Add(red);
		// Bent handrails, up the steps and along the sides.
		Mesh rails;
		for(int s = -1; s <= 1; s += 2)
		{
			const QList<AuPoint> bend = { L(-aft - kSteps + .1, s * (half + .15), .02), L(-aft - kSteps + .7, s * (half + .15), 2.6),
					L(-aft - .3, s * (half + .15), high + 3.1), L(-aft + .4, s * (w - .15), high + 3.1), L(front - .9, s * (w - .15), high + 3.1),
					L(front - .4, s * (w - .15), high + .5) };
			for(int i = 0; i + 1 < bend.size(); ++i)
				Put(rails, Tube(bend.at(i), bend.at(i + 1), .09, 6, look.frame.lighter(150)));
			Put(rails, Tube(L(-aft + .4, s * (w - .15), high + .5), L(-aft + .4, s * (w - .15), high + 3.1), .07, 6, look.frame.lighter(150)));
		}
		Add(rails);
		// A ring of light in the ceiling over the hologram, and one over the captain.
		Mesh halo, lit;
		for(int which = 0; which < 2; ++which)
		{
			if(!which && !over)
				continue;
			const QPointF c = which ? captain : holo;
			const double r = which ? 2.2 : 3.4;
			const At round = [&](double off, double z, double a) { return P(c + QPointF(std::cos(a), std::sin(a)) * (r + off), z); };
			for(int i = 0; i < 20; ++i)
			{
				Mesh m, g;
				Prism(m, round, Rect(-.35, h - .35, .35, h - .02), i * kPi / 10, (i + 1) * kPi / 10, look.frame);
				Prism(g, round, Rect(-.12, h - .42, .12, h - .36), i * kPi / 10, (i + 1) * kPi / 10, look.light, 1.f);
				if(InRoom(c + QPointF(std::cos((i + .5) * kPi / 10), std::sin((i + .5) * kPi / 10)) * (r + .4)) && Put(halo, m))
					Put(lit, g);
			}
		}
		Add(halo);
		Add(lit);
		// Slanting ribs from the floor behind the desks over into the ceiling,
		// with bars of light between them.
		Mesh ribs, bars, tiles;
		const double o = kDeskReach;
		for(int i = 0; i < 16; ++i)
		{
			const double a = (i + .5) * kPi / 8;
			if(Window(a) || !InRoom(E(a, o + 1.2)))
				continue;
			const AuPoint p[4] = { P(E(a, o + .7), .02), P(E(a, o + 1.0), h * .52), P(E(a, o + .3), h * .8), P(E(a, o - 1.6), h - .12) };
			for(int k = 0; k < 3; ++k)
				Put(ribs, Tube(p[k], p[k + 1], .28, 4, look.frame), true);
		}
		Band(bars, Rect(o + .55, h - 2.1, o + .68, h - 1.85), 48, look.light, 1.f, true, [&](double a0, double a1) {
			return !Window((a0 + a1) / 2) && std::fabs(std::fmod((a0 + a1) / 2, kPi / 8) - kPi / 16) > .07;
		});
		Add(ribs);
		Add(bars);
		// Lit tiles let into the floor of the way round, in pairs.
		for(int i = 0; i < 32; ++i)
			for(int k = 0; k < 2; ++k)
			{
				if(i % 4 == 3)
					continue;
				const double a = i * kPi / 16, off = -kDeskBehind - .9 - k * .5;
				Mesh m;
				Prism(m, Round(), Rect(off - .16, .01, off + .16, .05), a + .03, a + kPi / 16 - .03, look.light.darker(115), .7f);
				const QPointF from = E(a + kPi / 32, off) - captain;
				const QPointF mid(QPointF::dotProduct(from, fore), QPointF::dotProduct(from, port));
				if(mid.x() > -aft - kSteps - .3 && mid.x() < front + .3 && std::fabs(mid.y()) < w + .7)
					continue;
				Put(tiles, m);
			}
		Add(tiles);
		const QColor blue(70, 150, 200);
		Bank(look.panel, blue);
		Corners(look.dark, blue.darker(140));
	}

	//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
	// Shared by the five that follow. 'c' is the captain's seat, from above;
	// lengths are fore and to port of it.

	At From(const QPointF& c) const { return [this, c](double x, double y, double z) { return P(c + fore * x + port * y, z); }; }

	// A floor people stand on: a convex block, its top 'high' feet up, with a
	// slope down over 'slope' feet at one end (aft < 0 < fore).
	bool Stage(const QPointF& c, double x0, double x1, double y0, double y1, double high, double slopeAft, double slopeFore)
	{
		const At at = From(c);
		QList<QPointF> side;
		side << QPointF(x0 - slopeAft, -.05) << QPointF(x1 + slopeFore, -.05) << QPointF(x1, high) << QPointF(x0, high);
		Mesh m;
		Prism(m, [&](double x, double z, double y) { return at(x, y, z); }, side, y0, y1, look.dark);
		return Stand(m);
	}
	bool Stand(const Mesh& m)
	{
		AuScBarrier barrier;
		barrier.AddFaces(m.faces);
		barrier.SetGroupName(group);
		if(barrier.IsValid() && design.Parts().AddPart(barrier))
			return true;
		result.warnings << QString("%1: a raised floor was not taken by the engine; the seat on it is raised without one.").arg(group);
		return false;
	}
	// Open steps up to 'high', rising towards fore (way 1) or aft (-1) and
	// ending at x, 'half' feet to either side of y.
	void Steps(Mesh& tread, Mesh& nose, const QPointF& c, double x, double y, double half, double low, double high, double run, int way)
	{
		const At at = From(c);
		const int n = qMax(2, qRound((high - low) / .8));
		for(int i = 0; i < n; ++i)
		{
			const double a = x - way * run * (1 - double(i) / n), b = x - way * run * (1 - (i + 1.0) / n) + way * .05;
			const double z = low + (high - low) * (i + 1) / (n + 1);
			Prism(tread, [&](double u, double v, double w) { return at(u, y + w, v); }, Rect(a, low + .02, b, z), -half, half, look.frame);
			Prism(nose, [&](double u, double v, double w) { return at(u, y + w, v); }, Rect(a - way * .04, z - .12, a, z - .03), -half + .15, half - .15,
					look.light, 1.f);
		}
	}
	// One flat face, seen from the side away from 'in'.
	static void Flat(Mesh& to, const AuPoint& a, const AuPoint& b, const AuPoint& c, const AuPoint& d, const AuPoint& in, const QColor& colour, float glow = 0)
	{
		Tri(to, a, b, c, in, colour, glow);
		Tri(to, a, c, d, in, colour, glow);
	}
	// Whether a window is within so many feet of a point.
	bool WindowAt(const AuPoint& p, double within) const
	{
		for(const auto& w : windows)
			if(p.x > w.first.x - within && p.x < w.second.x + within && p.y > w.first.y - within && p.y < w.second.y + within
					&& p.z > w.first.z - within && p.z < w.second.z + within)
				return true;
		return false;
	}
	// Whether a real window is out that way from the wall there: the pane can be
	// some feet out, where the hull slopes or its skin is thick (a corvette
	// with a window all along its bow had a screen of stars before it).
	bool WindowOut(const QPointF& from, const QPointF& way, double z) const
	{
		for(double u = 0; u <= 12; u += .5)
			if(WindowAt(P(from + way * u, z), 1.5))
				return true;
		return false;
	}
	// Small lamps and screens on a flat: 'at' gives (along, up, out).
	void Lamps(Mesh& to, const At& at, double u0, double u1, double v0, double v1, double du, double dv, double fill, const QList<QColor>& colours, int seed)
	{
		const int nu = int((u1 - u0) / du), nv = int((v1 - v0) / dv);
		for(int i = 0; i < nu; ++i)
		{
			Mesh column;
			for(int j = 0; j < nv; ++j)
			{
				const quint32 r = quint32(seed * 7919 + i * 104729 + j * 1299709) * 2654435761u;
				if((r >> 8) % 1000 >= fill * 1000)
					continue;
				const double u = u0 + (i + .5) * du, v = v0 + (j + .5) * dv, a = du * ((r >> 20) % 3 ? .3 : .42), b = dv * .32;
				const QColor c = colours.at((r >> 24) % colours.size());
				const AuPoint in = at(u, v, -1);
				Tri(column, at(u - a, v - b, .02), at(u + a, v - b, .02), at(u + a, v + b, .02), in, c, 1.f);
				Tri(column, at(u - a, v - b, .02), at(u + a, v + b, .02), at(u - a, v + b, .02), in, c, 1.f);
			}
			Put(to, column, true);
		}
	}
	// Feet from a point of the captain's frame to the room's wall, fore (1) or
	// aft (-1), or to a side; under 'most'.
	double WallFrom(const QPointF& c, const QPointF& way, double most) const
	{
		double u = 0;
		while(u < most && InRoom(c + way * u))
			u += .25;
		return u;
	}
	// Slanted frames before the windows on one side of the room: struts that
	// lean in as they rise, a sill and a head between them. Where there is no
	// window behind, a screen that shows the stars.
	void Frames(const QPointF& c, const QPointF& way, const QPointF& along, double reach, double every, double lean, double thick, bool lattice)
	{
		Mesh bars, screens, stars;
		AuPoint sill, head;
		QPointF lastFoot;
		double lastTop = 0;
		bool last = false;
		const int n = qMax(1, int(reach / every));
		for(int i = -n; i <= n; ++i)
		{
			const QPointF from = c + along * (i * every);
			const double wall = InRoom(from) ? WallFrom(from, way, 60) : 60;
			if(wall >= 60 || wall < 3)
			{
				last = false;
				continue;
			}
			const QPointF foot = from + way * (wall - .3), top = from + way * (wall - .3 - lean) - along * (i * every * .1);
			const double h = qMin(ClearAt(foot), ClearAt(top)) - .25;
			const AuPoint a = P(foot, 2.6), b = P(top, h);
			Put(bars, Tube(a, b, thick, 4, look.frame));
			if(last && std::fabs(QPointF::dotProduct(foot - lastFoot, way)) < 6)
			{
				Put(bars, Tube(sill, a, thick * 1.2, 4, look.frame));
				Put(bars, Tube(head, b, thick * 1.2, 4, look.frame));
				// The screen, flat on the wall behind them.
				const QPointF q0 = lastFoot + way * .16, q1 = foot + way * .16, mid = (q0 + q1) / 2;
				const double z0 = 2.7, z1 = qMin(h, lastTop) - .1;
				bool seen = false;
				for(double z = 4; z < z1; z += 3)
					seen = seen || WindowOut(mid, way, z);
				if(!seen && z1 > z0 + 2)
				{
					Mesh one;
					Flat(one, P(q0, z0), P(q1, z0), P(q1, z1), P(q0, z1), P(mid + way * 2, (z0 + z1) / 2), QColor(7, 10, 24), .5f);
					if(Put(screens, one))
					{
						++result.starScreens;
						result.starsAhead += way.x() > .5 ? 1 : 0;
						Lamps(stars, [&](double u, double v, double out) { return P(q0 + (q1 - q0) * u - way * out * .5, v); }, .06, .94, z0 + .3, z1 - .3, .07, .22, .06,
								QList<QColor>() << QColor(255, 255, 255) << QColor(170, 196, 255) << QColor(255, 226, 190), i + 40);
					}
				}
				if(lattice)
				{
					Put(bars, Tube((sill + head) / 2.0, b, thick * .7, 4, look.panel), true);
					Put(bars, Tube((a + b) / 2.0, head, thick * .7, 4, look.panel), true);
				}
			}
			sill = a;
			head = b;
			lastFoot = foot;
			lastTop = h;
			last = true;
		}
		Add(bars);
		Add(screens);
		Add(stars);
	}

	// A command deck like a star destroyer's: the walkway, its pits with walls
	// of lamps, pipes under the ceiling, slanted window frames.
	void Walkway(const QPointF& c, double high)
	{
		const double w = kWalkwayHalf, x1 = PlatformFore(), x0 = -rx, wall = ry + kDeskReach + .3;
		const At at = From(c);
		const At along = [&](double y, double z, double x) { return at(x, y, z); };
		if(!Stage(c, x0, x1, -w, w, high, kSteps, 0))
			return;
		Mesh body, plate, edge, nose, lamps, pits, ledge;
		Prism(body, along, Rect(-w, .02, w, high - .1), x0, x1, look.panel);
		Prism(plate, along, QList<QPointF>() << QPointF(-w - .25, high - .1) << QPointF(w + .25, high - .1) << QPointF(w + .1, high) << QPointF(-w - .1, high),
				x0, x1 + .2, look.dark);
		for(int s = -1; s <= 1; s += 2)
			Prism(edge, along, Rect(s * (w - .28), high - .02, s * (w - .2), high + .03), x0 + .2, x1 - .2, look.light, .9f);
		for(double x = x0 + 3; x < x1 - 4; x += 4)
			Prism(edge, [&](double x, double z, double y) { return at(x, y, z); }, Rect(x, high - .02, x + .08, high + .03), -w + .3, w - .3, look.light, .5f);
		Steps(body, nose, c, x0, 0, w - .3, 0, high, kSteps, 1);
		const QList<QColor> colours = QList<QColor>() << look.light << look.light << look.light.darker(130) << look.accent << QColor(255, 190, 90);
		for(int s = -1; s <= 1; s += 2)
		{
			// The walkway's flank, and the pit's outer wall with its ledge.
			Lamps(lamps, [&](double u, double v, double out) { return at(u, s * (w + out), v); }, x0 + .4, x1 - .4, .5, high - .3, .55, .32, .55, colours, 3 + s);
			for(double x = x0 - 1; x < x1; x += 2)
			{
				Mesh m, l;
				Prism(m, along, Rect(s * wall, .02, s * (wall + .5), 3.3), x, x + 2, look.panel);
				if(!InRoom(c + fore * (x + 1) + port * (s * (wall + .5))) || !Put(pits, m, true))
					continue;
				Prism(l, along, QList<QPointF>() << QPointF(s * (wall - .25), 3.3) << QPointF(s * (wall + .7), 3.3) << QPointF(s * (wall + .7), 3.75) << QPointF(s * (wall - .25), 3.42),
						x, x + 2, look.frame);
				Put(ledge, l, true);
				Lamps(lamps, [&](double u, double v, double out) { return at(u, s * (wall - out), v); }, x + .1, x + 1.9, .4, 3.2, .45, .31, .7, colours, int(x * 3) + s);
			}
		}
		Add(body);
		Add(plate);
		Add(edge);
		Add(nose);
		Add(pits);
		Add(ledge);
		Add(lamps);
		// Heavy pipes and beams under the ceiling, a lit slot in each beam.
		Mesh pipes, litSlots;
		for(int s = -1; s <= 1; s += 2)
			for(double x = x0 - 2; x < x1 + 8; x += 3)
			{
				const QPointF m = c + fore * (x + 1.5) + port * (s * (w + 2.4));
				if(!InRoom(m) || !InRoom(m + fore * 1.5))
					continue;
				const double h = ClearAt(m);
				Put(pipes, Tube(at(x, s * (w + 2.4), h - .75), at(x + 3, s * (w + 2.4), h - .75), .62, 10, look.panel));
				Put(pipes, Tube(at(x + 1.3, s * (w + 2.4), h - .75), at(x + 1.7, s * (w + 2.4), h - .75), .72, 10, look.frame));
			}
		for(double x = x0; x < x1 + 6; x += 5)
			for(int s = -1; s <= 1; s += 2)
			{
				const double h = ClearAt(c + fore * x + port * (s * 1.0));
				Mesh m, l;
				Prism(m, [&](double u, double z, double y) { return at(u, y, z); }, Rect(x - .3, h - .55, x + .3, h - .02), s * .05, s * (w + 1.7), look.frame);
				Prism(l, [&](double u, double z, double y) { return at(u, y, z); }, Rect(x - .1, h - .62, x + .1, h - .56), s * .6, s * (w + 1.0), look.light, 1.f);
				if(Put(pipes, m))
					Put(litSlots, l);
			}
		Add(pipes);
		Add(litSlots);
		Frames(c, fore, port, wall + 2, 4, 2.2, .28, false);
	}

	// Rows that rise aft, each before a parapet with lit dials.
	void Tiers(const QPointF& c, double high)
	{
		const At at = From(c);
		const At across = [&](double x, double z, double y) { return at(x, y, z); };
		const double cap = PlatformHalf(), aft = -PlatformAft(), x1 = PlatformFore(), x2 = x1 + kTierDepth, half = ry, mid = high / 2;
		if(!Stage(c, aft, x1, -cap, cap, high, kSteps, 0) || !Stage(c, x1, x2, -half, half, mid, 0, 0)
				|| !Stage(c, x2 - .5, x2, -kAisle + .1, kAisle - .1, mid, 0, 2.2))
			return;
		Mesh body, plate, edge, nose, dials, rails;
		auto block = [&](double a, double b, double w, double z) {
			Prism(body, across, QList<QPointF>() << QPointF(a, .02) << QPointF(b, .02) << QPointF(b - .12, z - .08) << QPointF(a, z - .08), -w, w, look.panel);
			Prism(plate, across, Rect(a, z - .08, b - .05, z), -w + .05, w - .05, look.dark);
			Prism(edge, across, Rect(b - .16, z - .3, b - .02, z - .2), -w + .3, w - .3, look.light, .9f);
		};
		block(aft, x1, cap, high);
		block(x1, x2, half, mid);
		Steps(body, nose, c, aft, 0, cap - .4, 0, high, kSteps, 1);
		Steps(body, nose, c, x2, 0, kAisle - .15, 0, mid, 2.2, -1);
		// The parapets: before the captain, before each row; open at the aisle.
		auto parapet = [&](double x, double y0, double y1, double floor) {
			const double n = qMax(1.0, std::floor((y1 - y0) / 2.2));
			for(int k = 0; k < n; ++k)
			{
				const double a = y0 + (y1 - y0) * k / n, b = y0 + (y1 - y0) * (k + 1) / n;
				Mesh m;
				Prism(m, across, QList<QPointF>() << QPointF(x - .1, floor + .02) << QPointF(x + .35, floor + .02) << QPointF(x + .5, floor + 2.0)
						<< QPointF(x + .1, floor + 2.5) << QPointF(x - .1, floor + 2.5), a, b, look.frame);
				if(!Put(body, m, true))
					continue;
				// A round dial on its face, half lit.
				Mesh d;
				Prism(d, [&](double u, double v, double w) { return at(x + .43 + w, (a + b) / 2 + u, floor + 1.35 + v); }, Disc(.55, 10), 0, .08, look.accent, .8f);
				Put(dials, d);
			}
		};
		parapet(x1 - .45, -cap + .1, cap - .1, high);
		for(int s = -1; s <= 1; s += 2)
		{
			parapet(x2 - .5, qMin(s * (kAisle + .1), s * half), qMax(s * (kAisle + .1), s * half), mid);
			parapet(x2 + kTierDepth - .9, qMin(s * (kAisle + .1), s * half), qMax(s * (kAisle + .1), s * half), 0);
			// Rails on the open sides, and up the captain's steps.
			const AuPoint r[4] = { at(aft - kSteps + .3, s * (cap - .25), 2.6), at(aft, s * (cap - .15), high + 3), at(x1 - .8, s * (cap - .15), high + 3), at(x1 - .8, s * (cap - .15), high + .1) };
			for(int k = 0; k < 3; ++k)
				Put(rails, Tube(r[k], r[k + 1], .08, 6, look.frame.lighter(130)));
			for(double z : { 1.6, 3.0 })
				Put(rails, Tube(at(x1 + .4, s * (half - .15), mid + z), at(x2 - .6, s * (half - .15), mid + z), .07, 6, look.frame.lighter(130)));
			for(double x : { x1 + .4, (x1 + x2) / 2, x2 - .6 })
				Put(rails, Tube(at(x, s * (half - .15), mid), at(x, s * (half - .15), mid + 3), .07, 6, look.frame.lighter(130)));
		}
		Add(body);
		Add(plate);
		Add(edge);
		Add(nose);
		Add(dials);
		Add(rails);
		// The board of instruments hung over the front, a red lamp at each end.
		Mesh board, lit;
		const double bx = x2 - 1, h = ClearAt(c + fore * bx) - .4, bz = h - 1.9;
		Prism(board, across, QList<QPointF>() << QPointF(bx, bz) << QPointF(bx + .5, bz) << QPointF(bx + .8, bz + 1.4) << QPointF(bx + .3, bz + 1.4), -5, 5, look.frame);
		for(int s = -1; s <= 1; s += 2)
			Prism(board, across, Rect(bx + .35, bz + 1.35, bx + .65, h + .38), s * 3.6, s * 3.9, look.dark);
		Mesh hung;
		if(bz > mid + 5.2 && Put(hung, board))
		{
			Add(hung);
			const At face = [&](double u, double v, double out) { return at(bx + .02 - out + v * .21, u, bz + v); };
			Lamps(lit, face, -4.2, 4.2, .25, 1.2, .45, .3, .6, QList<QColor>() << QColor(110, 230, 225) << look.light << QColor(240, 90, 120), 11);
			Lamps(lit, face, -4.85, -4.35, .4, 1.0, .5, .6, 1, QList<QColor>() << QColor(255, 40, 30), 1);
			Lamps(lit, face, 4.35, 4.85, .4, 1.0, .5, .6, 1, QList<QColor>() << QColor(255, 40, 30), 1);
			Add(lit);
		}
		Frames(c, fore, port, half + 6, 5, 2.6, .22, true);
		Frames(c + fore * x1, port, fore, 14, 5, 1.6, .22, true);
		Frames(c + fore * x1, -port, fore, 14, 5, 1.6, .22, true);
	}

	// The oval: a rail bowed round the captain, warm walls with tall panels, a
	// viewscreen fore and a dome of light.
	void Oval(const QPointF& c)
	{
		const At at = From(c);
		const At ringAt = [&](double r, double z, double a) { return at(std::cos(a) * r, std::sin(a) * r, z); };
		// The rail bowed round the captain's back, down to the floor at its ends.
		Mesh bow, top, legs;
		const double r = 3.05, a0 = 1.75, a1 = 2 * kPi - 1.75;
		const int n = 16;
		for(int i = 0; i < n; ++i)
		{
			const double b0 = a0 + (a1 - a0) * i / n, b1 = a0 + (a1 - a0) * (i + 1) / n;
			auto rise = [&](double b) { return .5 + 2.9 * std::sqrt(qMax(0.0, std::sin((b - a0) / (a1 - a0) * kPi))); };
			Mesh m, t;
			const At bent = [&](double u, double v, double b) { return ringAt(r + u, v < 0 ? rise(b) + v : rise(b) + v, b); };
			Prism(m, bent, Rect(-.12, -.42, .32, 0), b0, b1, look.panel);
			Prism(t, bent, Rect(-.2, 0, .42, .12), b0, b1, QColor(120, 78, 52));
			if(Put(bow, m))
				Put(top, t);
		}
		for(double b : { 2.2, 2 * kPi - 2.2 })
			Put(legs, Tube(ringAt(r + .1, .02, b), ringAt(r + .1, 2.2, b), .14, 6, look.dark), true);
		Add(bow);
		Add(top);
		Add(legs);
		// The walls: curved, warm grey, tall amber strips and dark screens.
		const double off = kDeskReach + .7;
		auto free = [&](double a, double b) { return !Window((a + b) / 2) && !Window(a) && !Window(b); };
		Mesh wall, base, amber, screens, cove;
		TallBand(wall, off + .25, [&](double h) { return Rect(off, .02, off + .25, h - .02); }, 48, look.frame, 0, true, free);
		TallBand(cove, off + .25, [&](double h) { return QList<QPointF>() << QPointF(off - 1.1, h - .02) << QPointF(off - .02, h - 1.3) << QPointF(off - .02, h - .02); },
				48, look.panel, 0, false, free);
		Band(base, Rect(off - .1, .15, off - .01, .4), 48, look.light, 1.f, true, free);
		for(int i = 0; i < 48 && wall.tris; ++i)
		{
			const double b0 = i * kPi / 24, b1 = b0 + kPi / 24, w = b1 - b0;
			if(!free(b0, b1) || !InRoom(E(b0, off)) || !InRoom(E(b1, off)))
				continue;
			Mesh m;
			if(i % 6 == 0)
			{
				Prism(m, Round(), Rect(off - .06, 2.6, off - .01, 6.8), b0 + w * .38, b1 - w * .38, look.accent, .8f);
				Put(amber, m, true);
				continue;
			}
			Prism(m, Round(), Rect(off - .08, 3.6, off - .02, 6.6), b0 + w * .05, b1 - w * .05, QColor(12, 14, 20));
			if(!Put(screens, m, true))
				continue;
			const QList<QColor> lcars = QList<QColor>() << QColor(120, 170, 240) << QColor(90, 130, 220) << look.accent << QColor(214, 196, 236);
			Lamps(amber, [&](double u, double v, double out) { return P(E(b0 + w * (.1 + .8 * u), off - .08 - out), v); }, 0, 1, 3.7, 6.5, .25, .35, .75, lcars, i);
		}
		Add(wall);
		Add(cove);
		Add(base);
		Add(screens);
		Add(amber);
		Upper(off, free);
		Bank(look.panel, QColor(70, 110, 190));
		// The viewscreen, or its frame round the windows.
		const double ahead = WallFrom(c, fore, 70);
		if(ahead > 8 && ahead < 70)
		{
			const double x = ahead - .35, z0 = 2.6, h = ClearAt(c + fore * (x - .5)), z1 = qMin(h - .5, 9.0), half = qMin(7.0, ry), b = .9;
			bool sees = false;
			for(double y = -half; y <= half; y += half / 2)
				sees = sees || WindowOut(c + fore * x + QPointF(-fore.y(), fore.x()) * y, fore, 5);
			Mesh rim, screen, stars;
			const At flat = [&](double y, double z, double u) { return at(x - u, y, z); };
			// Rounded at the corners: eight sides.
			const QPointF o[8] = { { -half + b, z0 }, { half - b, z0 }, { half, z0 + b }, { half, z1 - b }, { half - b, z1 }, { -half + b, z1 }, { -half, z1 - b }, { -half, z0 + b } };
			for(int i = 0; i < 8; ++i)
			{
				const QPointF p = o[i], q = o[(i + 1) % 8], m(0, (z0 + z1) / 2);
				const QPointF pi = m + (p - m) * .92, qi = m + (q - m) * .92;
				Mesh one;
				Prism(one, flat, QList<QPointF>() << p << q << qi << pi, 0, .35, look.dark);
				Put(rim, one, true);
			}
			if(!sees)
			{
				QList<QPointF> face;
				for(const QPointF& p : o)
					face << QPointF(p.x() * .92, (z0 + z1) / 2 + (p.y() - (z0 + z1) / 2) * .92);
				Prism(screen, flat, face, .05, .12, QColor(6, 9, 20), .6f);
				Mesh in;
				if(Put(in, screen, true))
				{
					Add(in);
					Lamps(stars, [&](double u, double v, double out) { return at(x - .12 - out, u, v); }, -half * .8, half * .8, z0 + .6, z1 - .6, .3, .2, .05,
							QList<QColor>() << QColor(255, 255, 255) << QColor(190, 210, 255), 5);
					Add(stars);
				}
			}
			Add(rim);
		}
		// The dome: rings of light between ribs, higher to the middle.
		Mesh glow, ribs;
		for(int ring = 0; ring < 3; ++ring)
			for(int i = 0; i < 16; ++i)
			{
				const double b0 = i * kPi / 8 + .035, b1 = (i + 1) * kPi / 8 - .035;
				const double f0 = .14 + ring * .24, f1 = f0 + .21;
				const double h = qMin(ClearAt(E(b0, 0)), ClearAt(E(b1, 0)));
				const double sag = h > 11 ? 2.4 : .7;
				const At dome = [&](double f, double z, double a) { return P(centre + (E(a, 0) - centre) * f, h - .12 - sag * f * f + z); };
				Mesh m, k;
				Flat(m, dome(f0, -.05, b0), dome(f1, -.05, b0), dome(f1, -.05, b1), dome(f0, -.05, b1), P(centre, h + 9), look.light, 1.f);
				Put(glow, m);
				Prism(k, dome, Rect(f0 - .02, -.16, f1 + .02, .06), b1, b1 + .07, look.dark);
				Put(ribs, k);
			}
		for(int i = 0; i < 24; ++i)
		{
			const double b0 = i * kPi / 12, b1 = b0 + kPi / 12, h = qMin(ClearAt(E(b0, 0)), ClearAt(E(b1, 0))), sag = h > 11 ? 2.4 : .7;
			Mesh m;
			Prism(m, [&](double f, double z, double a) { return P(centre + (E(a, 0) - centre) * f, h - z); }, QList<QPointF>() << QPointF(.84, .02) << QPointF(1.0, .02)
					<< QPointF(1.0, sag + .5) << QPointF(.84, sag + .3), b0, b1, look.frame);
			Put(ribs, m);
		}
		Add(glow);
		Add(ribs);
	}

	// The throne room: a round dais of three steps, the throne, gilded rings on
	// a wooden floor, dark columns, a great ring over the hologram.
	void Throne(const QPointF& c, const QPointF& holo, double size, double high)
	{
		const double foot0 = DaisFoot(high), top0 = DaisTop(high);
		const QPointF m = c + fore * kDaisFore;
		const At disc = [&](double x, double y, double z) { return P(m + QPointF(x, y), z); };
		{
			// A cone cut off: what people stand on and walk up, from any side.
			Mesh stand;
			const int n = 16;
			AuPoint in = P(m, high / 2);
			QList<AuPoint> foot, top;
			for(const QPointF& p : Disc(1, n))
			{
				foot << P(m + p * foot0, -.05);
				top << P(m + p * top0, high);
			}
			for(int i = 0; i < n; ++i)
			{
				const int j = (i + 1) % n;
				Tri(stand, foot.at(i), foot.at(j), top.at(j), in, look.dark, 0);
				Tri(stand, foot.at(i), top.at(j), top.at(i), in, look.dark, 0);
				if(i > 0 && i + 1 < n)
				{
					Tri(stand, foot.at(0), foot.at(i), foot.at(j), in, look.dark, 0);
					Tri(stand, top.at(0), top.at(i), top.at(j), in, look.dark, 0);
				}
			}
			if(!Stand(stand))
				return;
		}
		Mesh dais, gold, carpet;
		for(int i = 0; i < 3; ++i)
		{
			const double r = foot0 - (foot0 - top0) * (i + .5) / 3 + (i == 2 ? .3 : 0), z0 = high * i / 3 + .02, z1 = high * (i + 1) / 3;
			Prism(dais, disc, Disc(r, 32), z0, z1 - .02, look.frame);
			const QList<QPointF> edge = Disc(r + .03, 32);
			for(int k = 0; k < 32; ++k)
			{
				const QPointF p = m + edge.at(k), q = m + edge.at((k + 1) % 32);
				Flat(gold, P(p, z1 - .24), P(q, z1 - .24), P(q, z1 - .08), P(p, z1 - .08), P(m, z1), look.accent, .5f);
			}
		}
		Prism(carpet, disc, Disc(top0 - .5, 24), high - .02, high + .02, QColor(120, 22, 30));
		Add(dais);
		Add(gold);
		Add(carpet);
		// The throne round the captain's seat: a pointed back, wings, a red pad.
		{
			const At at = From(c);
			const At back = [&](double y, double z, double x) { return at(x, y, high + z); };
			Mesh frame, trim, pad;
			Prism(frame, back, QList<QPointF>() << QPointF(-1.5, .05) << QPointF(1.5, .05) << QPointF(1.7, 4.4) << QPointF(1.1, 5.3) << QPointF(0, 5.8)
					<< QPointF(-1.1, 5.3) << QPointF(-1.7, 4.4), -1.85, -1.5, look.frame);
			Prism(pad, back, QList<QPointF>() << QPointF(-1.1, .5) << QPointF(1.1, .5) << QPointF(1.25, 4.2) << QPointF(0, 5.1) << QPointF(-1.25, 4.2), -1.5, -1.42, QColor(170, 26, 34));
			for(int s = -1; s <= 1; s += 2)
			{
				Prism(frame, [&](double x, double z, double y) { return at(x, y, high + z); }, QList<QPointF>() << QPointF(-1.5, .05) << QPointF(-.5, .05) << QPointF(-.7, 3.2)
						<< QPointF(-1.5, 4.2), s * 1.45, s * 1.7, look.frame);
				const AuPoint t[5] = { at(-1.45, s * 1.5, high + .1), at(-1.45, s * 1.7, high + 4.4), at(-1.45, s * 1.1, high + 5.3), at(-1.45, 0, high + 5.8), at(-1.45, 0, high + 6.2) };
				for(int k = 0; k < 4; ++k)
				{
					const Mesh g = Tube(t[k], t[k + 1], .09, 6, look.accent, .35f);
					trim.faces.AddFaces(g.faces);
					trim.tris += g.tris;
				}
			}
			// (Round the seat itself, so not kept clear of it.)
			if(high + 6.3 < ClearAt(c))
			{
				Add(frame);
				Add(pad);
				Add(trim);
			}
		}
		// The floor: wood round the dais, a white sweep with gold lines.
		Mesh wood, sweep;
		for(int i = 0; i < 32; ++i)
		{
			const double a0 = i * kPi / 16, a1 = a0 + kPi / 16;
			const At flat = [&](double r, double z, double a) { return P(m + QPointF(std::cos(a), std::sin(a)) * r, z); };
			for(int k = 0; k < 4; ++k)
			{
				const double r0 = foot0 + .1 + k * .75, r1 = r0 + .7;
				bool in = InRoom(m + QPointF(std::cos(a0), std::sin(a0)) * r1) && InRoom(m + QPointF(std::cos(a1), std::sin(a1)) * r1);
				// Not over the hologram's pad.
				for(double a : { a0, a1 })
				{
					const QPointF d = m + QPointF(std::cos(a), std::sin(a)) * r1 - holo;
					in = in && !(size > 0 && qMax(std::fabs(d.x()), std::fabs(d.y())) < size / 2 + .3);
				}
				if(!in)
					continue;
				Mesh t;
				const double z = k == 1 ? .06 : .04;
				Flat(t, flat(r0, z, a0), flat(r1, z, a0), flat(r1, z, a1), flat(r0, z, a1), P(m, -5), k == 1 ? look.frame : i % 2 ? look.panel : look.panel.darker(118));
				Put(wood, t);
				if(k == 1)
				{
					Mesh g;
					Flat(g, flat(r0 + .28, .08, a0), flat(r0 + .42, .08, a0), flat(r0 + .42, .08, a1), flat(r0 + .28, .08, a1), P(m, -5), look.accent, .5f);
					Put(sweep, g);
				}
			}
		}
		Add(wood);
		Add(sweep);
		// Dark columns behind the crew, gilded at foot and head.
		Mesh columns, rings;
		for(int i = 0; i < 10; ++i)
		{
			const double a = (i + .5) * kPi / 5;
			const QPointF p = E(a, kDeskReach + 1.1);
			if(Window(a) || !InRoom(p))
				continue;
			const double h = ClearAt(p);
			auto up = [&](double x, double y, double z) { return P(p + QPointF(x, y), z); };
			Mesh s, g;
			Prism(s, up, Disc(.5, 10), .02, h - .02, look.dark);
			for(double z : { .02, h - 1.0 })
				Prism(g, up, Disc(.68, 10), z, z + .7, look.accent, .25f);
			if(Put(columns, s, true))
				Put(rings, g);
		}
		Add(columns);
		Add(rings);
		// The great ring in the ceiling over the hologram, and a smaller one.
		if(size > 0)
		{
			Mesh ring, lit;
			for(double r : { size / 2 + .6, size / 2 - .8 })
				for(int i = 0; i < 20; ++i)
				{
					const double a0 = i * kPi / 10, a1 = a0 + kPi / 10, h = ClearAt(holo);
					const At round = [&](double u, double z, double a) { return P(holo + QPointF(std::cos(a), std::sin(a)) * (r + u), z); };
					Mesh one, g;
					Prism(one, round, Rect(-.25, h - .4, .25, h - .02), a0, a1, look.accent);
					Prism(g, round, Rect(-.08, h - .46, .08, h - .41), a0, a1, look.light, 1.f);
					if(Put(ring, one))
						Put(lit, g);
				}
			Add(ring);
			Add(lit);
		}
		Bank(look.dark, QColor(70, 110, 200));
		Corners(look.dark, QColor(30, 44, 90));
	}

	// The lookout: a big round table under a double ring, arches of light at
	// the doors, slanted frames at the windows.
	void Lookout(double table)
	{
		const QPointF c = centre;
		const At disc = [&](double x, double y, double z) { return P(c + QPointF(x, y), z); };
		const double r = table * .5 * 1.42 + .25, top = TriPlan::kHoloTableFeet - .35;
		Mesh drum, rim, lamps;
		Prism(drum, disc, Disc(r * .62, 16), .02, top - .5, look.dark);
		Prism(drum, disc, Disc(r, 24), top - .5, top, look.frame);
		for(int i = 0; i < 24; ++i)
		{
			const double a0 = i * kPi / 12, a1 = a0 + kPi / 12;
			Prism(rim, [&](double u, double z, double a) { return P(c + QPointF(std::cos(a), std::sin(a)) * (r + u), z); }, Rect(-.02, top - .32, .05, top - .18), a0 + .03, a1 - .03,
					look.accent, 1.f);
			Prism(rim, [&](double u, double z, double a) { return P(c + QPointF(std::cos(a), std::sin(a)) * (r * .62 + u), z); }, Rect(-.02, .15, .04, .35), a0 + .06, a1 - .06,
					QColor(255, 150, 60), .9f);
		}
		Add(drum);
		Add(rim);
		// Over it two rings, slits of light like spokes between them.
		Mesh rings, slits;
		const double h = ClearAt(c), low = h > 11 ? h - 2.2 : h - .45;
		for(int i = 0; i < 28; ++i)
		{
			const double a0 = i * kPi / 14, a1 = a0 + kPi / 14;
			const At round = [&](double u, double z, double a) { return P(c + QPointF(std::cos(a), std::sin(a)) * u, z); };
			for(double q : { r + 1.6, r * .5 })
			{
				Mesh m;
				Prism(m, round, QList<QPointF>() << QPointF(q - .3, low) << QPointF(q + .3, low) << QPointF(q + .5, low + .42) << QPointF(q - .5, low + .42), a0, a1, look.frame);
				Put(rings, m);
			}
			Mesh s;
			Prism(s, round, Rect(r * .5 + .7, low + .22, r + 1.0, low + .3), a0 + .06, a1 - .06, i % 4 ? look.light : QColor(255, 170, 90), 1.f);
			Put(slits, s);
			Mesh back;
			Prism(back, round, Rect(r * .5 + .4, low + .32, r + 1.3, low + .42), a0, a1, look.dark);
			Put(rings, back);
		}
		if(low < h - 1)
			for(int i = 0; i < 4; ++i)
			{
				const QPointF p = c + Along((i + .5) * kPi / 2) * (r + 1.6);
				Put(rings, Tube(P(p, low + .4), P(p, h - .03), .12, 6, look.dark));
			}
		Add(rings);
		Add(slits);
		// An arch of light round each door from inside.
		Mesh arches, white;
		for(const PlanDoor& d : plan.doors)
		{
			if(d.deck != deck)
				continue;
			const QPoint step = d.side == TRI_E ? QPoint(1, 0) : d.side == TRI_W ? QPoint(-1, 0) : d.side == TRI_N ? QPoint(0, 1) : QPoint(0, -1);
			for(int side = 0; side < 2; ++side)
			{
				const QPoint cell = side ? QPoint(d.cx, d.cy) + step : QPoint(d.cx, d.cy);
				if(plan.CellRoom(deck, cell.x(), cell.y()) != room)
					continue;
				const QPointF out = QPointF(side ? -step : step), foot = plan.CellCentre(cell.x(), cell.y()) + out * (plan.cellFeet / 2 - .35), t(-out.y(), out.x());
				const double half = 3.2, tall = qMin(8.4, ClearAt(foot) - .4);
				for(int i = 0; i < 12; ++i)
				{
					// Straight at the sides, round over the top.
					auto point = [&](int k, double grow) {
						const double a = kPi * k / 12;
						const double x = std::cos(a) * (half + grow), z = tall - 3.2 + std::sin(a) * (3.2 + grow);
						return QPointF(x, k == 0 || k == 12 ? .02 : z);
					};
					const QList<QPointF> shape = QList<QPointF>() << point(i, 0) << point(i + 1, 0) << point(i + 1, -.7) << point(i, -.7);
					Mesh m, g;
					Prism(m, [&](double u, double z, double w) { return P(foot + t * u - out * w, z); }, shape, 0, .35, look.frame);
					QList<QPointF> within;
					QPointF mid;
					for(const QPointF& p : shape)
						mid += p / 4;
					for(const QPointF& p : shape)
						within << mid + (p - mid) * .62;
					Prism(g, [&](double u, double z, double w) { return P(foot + t * u - out * w, z); }, within, .35, .4, look.light, 1.f);
					if(Put(arches, m))
						Put(white, g);
				}
			}
		}
		Add(arches);
		Add(white);
		Bank(look.panel, look.accent.darker(120));
		Corners(look.panel, look.accent.darker(150));
		Frames(c, fore, port, ry + 6, 4.5, 2.8, .3, false);
		Frames(c, port, fore, rx + 4, 5, 2.0, .3, false);
		Frames(c, -port, fore, rx + 4, 5, 2.0, .3, false);
	}
};

}	// namespace

InteriorTrimResult AddBridgeShapes(AuDesign& design, const TriPlan& plan, const QList<TrimRoom>& rooms,
		const AuMatrix4x4& turn, const AuPoint& shift, int faceLimit)
{
	InteriorTrimResult result;
	QList<Obstacle> obstacles;
	bool read = false;
	QList<QPair<AuPoint, AuPoint> > walks, windows;
	for(const TrimRoom& tr : rooms)
	{
		if(tr.room < 0 || tr.room >= plan.rooms.size() || plan.rooms.at(tr.room).bridgeLayout.isEmpty())
			continue;
		const PlanRoom& room = plan.rooms.at(tr.room);
		const QString layout = room.bridgeLayout;
		const bool round = layout == "round" || layout == "lookout", raised = !round && layout != "oval";
		// Where it is: round the hologram, or the captain (the highest seat, or
		// the helm's where the ship has none).
		const PlanHolo* holo = 0;
		const PlanStation* captain = 0;
		bool here = false;
		for(const PlanHolo& h : plan.holos)
			if(!holo && !h.skip && h.deck == tr.deck && h.kind == "nav" && (h.place == "table") == round && plan.RoomAtPoint(h.deck, h.x, h.y) == tr.room)
				holo = &h;
		for(const PlanStation& st : plan.stations)
			if(!st.skip && st.deck == tr.deck && plan.RoomAtPoint(st.deck, st.x, st.y) == tr.room)
			{
				here = true;
				if(raised ? st.raised > (captain ? captain->raised : 0) : st.type == "command" || (!captain && layout == "oval" && st.type == "helm"))
					captain = &st;
			}
		if(!holo && !here)
			continue;		// Another deck of it.
		if(round ? !holo : !captain)
		{
			result.warnings << QString("%1: its bridge layout has lost its %2, so the structure round it is left out; choose the layout again.")
					.arg(tr.group, round ? "hologram table" : "captain's station");
			continue;
		}
		if(!read)
		{
			read = true;
			obstacles = RoomObstacles(design);
			for(AuScParts::const_iterator it = design.Parts().constBegin(); it != design.Parts().constEnd(); ++it)
			{
				AuPoint mn, mx;
				if(it.value() && it.value()->IsPath())
					walks << qMakePair(it.value()->PathSegment(0).Loc1(), it.value()->PathSegment(0).Loc2());
				else if(it.value() && it.value()->IsWindow() && it.value()->ModelExtents(mn, mx))
					windows << qMakePair(mn, mx);
			}
		}
		Builder b(design, plan, turn, shift, faceLimit, result);
		b.obstacles = obstacles;
		b.walks = walks;
		b.windows = windows;
		b.room = tr.room;
		b.deck = tr.deck;
		b.group = tr.group;
		b.rx = qMax(6.0, room.bridgeRx);
		b.ry = qMax(6.0, room.bridgeRy);
		b.clearLow = plan.deckFeet - plan.floorFeet;
		if(plan.ceilingFeet > 0)
			b.clearLow = qMin(b.clearLow, plan.ceilingFeet);
		b.look = LookOf(plan, room);
		b.Ready();
		// Fore as the captain faces, to the nearest quarter: the plan may have been turned.
		if(captain)
		{
			b.fore = Along(qRound(captain->yaw / 90) * kPi / 2);
			b.port = QPointF(-b.fore.y(), b.fore.x());
		}
		const double size = holo ? holo->size : 0;
		const QPointF at = holo ? plan.CellPointToWorld(holo->x, holo->y) : QPointF();
		const int before = result.parts;
		if(round)
		{
			b.centre = at;
			b.clear = b.ClearAt(b.centre);
			b.Ways();
			if(layout == "lookout")
				b.Lookout(size);
			else
				b.InTheRound(size);
		}
		else
		{
			const QPointF c = plan.CellPointToWorld(captain->x, captain->y);
			b.clear = b.ClearAt(c);
			const Stand stage = StandOf(layout, captain->raised);
			const double from = -stage.aft, to = holo ? QPointF::dotProduct(at - c, b.fore) + size / 2 : stage.fore;
			b.centre = layout == "platform" || layout == "throne" ? c + b.fore * ((from + to) / 2) : c;
			b.Ways();
			if(layout == "walkway")
				b.Walkway(c, captain->raised);
			else if(layout == "tiers")
				b.Tiers(c, captain->raised);
			else if(layout == "oval")
				b.Oval(c);
			else if(layout == "throne")
				b.Throne(c, at, holo ? size : 0, captain->raised);
			else
				b.OnPlatform(c, at, holo, captain->raised);
		}
		if(b.capped)
			result.warnings << QString("%1: part of its structure is left out, the face budget (%2) is used up.").arg(tr.group).arg(faceLimit);
		if(result.parts > before)
			++result.rooms;
	}
	if(result.parts)
		result.notes << QString("Bridge layout: %1 part(s) and %2 faces of structure in %3 room(s)%4.").arg(result.parts).arg(result.faces).arg(result.rooms)
				.arg(result.starScreens ? QString("; %1 screens of stars where a frame has no window behind it, %2 of them ahead").arg(result.starScreens).arg(result.starsAhead) : QString());
	return result;
}
