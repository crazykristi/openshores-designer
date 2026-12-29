//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
// shipgen designer - the triangle grid of one deck, seen from above.
//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|

#include "planview.h"
#include "../plantools.h"
#include "pieceparts.h"
#include "pieces.h"
#include "names.h"

#include <QHash>
#include <QInputDialog>
#include <QKeyEvent>
#include <QLineF>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QWheelEvent>
#include <cmath>
#include "planbuild.h"
#include "windowhelp.h"

// Windows and balconies go only between two rooms; doors, openings, shields
// and shield doors also out through the hull.
static bool BetweenRoomsOnly(const QString& doorKind)
{
	return doorKind == "window" || doorKind == "balcony";
}

namespace {

const QColor kBackground(34, 38, 46);
const QColor kHull(110, 140, 180);
const QColor kHullInRoomMode(92, 102, 118);
const QColor kGhost(58, 66, 80);
const QColor kGridLine(20, 22, 28);
const QColor kDiagonal(20, 22, 28, 90);
const QColor kInteriorDoor(250, 220, 60);
const QColor kHullDoor(255, 140, 40);
const QColor kWindow(140, 220, 255);
const QColor kNotRoomable(220, 50, 50);
const QColor kRoomWall(12, 12, 16);		// The bold line between rooms,
const QColor kRoomWallCore(235, 235, 240);	// and its light middle.

const char* kSideNames[4] = { "starboard", "fore", "port", "aft" };

}	// namespace

PlanView::PlanView(QWidget* parent) : QWidget(parent)
{
	setMouseTracking(true);
	setMinimumSize(400, 300);
	setFocusPolicy(Qt::StrongFocus);
}

void PlanView::SetPlan(TriPlan* plan)
{
	m_plan = plan;
	m_deck = qBound(0, m_deck, plan ? plan->Decks() - 1 : 0);
	ClearRoomable();
	FitToWindow();
}

void PlanView::SetDeck(int deck)
{
	if(!m_plan)
		return;
	m_deck = qBound(0, deck, m_plan->Decks() - 1);
	update();
}

void PlanView::SetMode(Mode mode)
{
	if(mode != m_mode && m_buttonDoor >= 0)
		StopButtons();
	m_pathDrag = false;
	m_pieceDrag = false;
	m_mode = mode;
	update();
}

void PlanView::SetRoomable(const QVector<QVector<bool> >& roomable)
{
	m_roomable = roomable;
	update();
}

void PlanView::ClearRoomable()
{
	m_roomable.clear();
	update();
}

void PlanView::FitToWindow()
{
	if(!m_plan)
		return;
	const double w = m_plan->Width() * m_plan->cellFeet;
	const double d = m_plan->Depth() * m_plan->cellFeet;
	m_scale = qMax(0.5, qMin(width() / w, height() / d) * 0.88);
	m_offset = QPointF(width() / 2.0, height() / 2.0);
	update();
}

QPointF PlanView::ToScreen(const QPointF& world) const
{
	return QPointF(m_offset.x() + world.x() * m_scale, m_offset.y() - world.y() * m_scale);
}

QPointF PlanView::ToWorld(const QPointF& screen) const
{
	return QPointF((screen.x() - m_offset.x()) / m_scale, -(screen.y() - m_offset.y()) / m_scale);
}

bool PlanView::TriangleAt(const QPointF& screen, TriRef& out) const
{
	if(!m_plan)
		return false;
	const QPointF w = ToWorld(screen);
	const double s = m_plan->cellFeet;
	const double gx = w.x() / s + m_plan->Width() / 2.0;
	const double gy = w.y() / s + m_plan->Depth() / 2.0;
	const int cx = int(floor(gx)), cy = int(floor(gy));
	if(cx < 0 || cy < 0 || cx >= m_plan->Width() || cy >= m_plan->Depth())
		return false;
	// Which of the four triangles: compare with the two diagonals.
	const double u = gx - cx, v = gy - cy;
	const double d1 = v - u, d2 = v + u - 1;
	int k;
	if(d1 < 0 && d2 < 0)
		k = TRI_S;
	else if(d1 < 0)
		k = TRI_E;
	else if(d2 >= 0)
		k = TRI_N;
	else
		k = TRI_W;
	out = TriRef(m_deck, cx, cy, k);
	return true;
}

int PlanView::SpacecraftSpotUnder(const QPointF& world) const
{
	if(!m_plan)
		return -1;
	for(int i = 0; i < m_plan->parking.size(); ++i)
	{
		const PlanParking& spot = m_plan->parking.at(i);
		if(!spot.spacecraft || spot.deck != m_deck)
			continue;
		const QPointF c = m_plan->Corner(spot.cx, spot.cy), half = m_plan->ParkingSize(spot) / 2.0;
		if(qAbs(world.x() - c.x()) <= half.x() && qAbs(world.y() - c.y()) <= half.y())
			return i;
	}
	return -1;
}

bool PlanView::OfferDecksUp(int door)
{
	if(!m_plan || door < 0 || door >= m_plan->doors.size() || !m_plan->doors.at(door).Passable())
		return false;
	QList<int> row = ButtonRow(door);
	int most = 1 << 20;
	for(int i : row)
		most = qMin(most, m_plan->DoorDecksUpMost(m_plan->doors.at(i)));
	if(most <= 0)
	{
		// Nothing above to reach into (any more): one deck.
		for(int i : row)
			m_plan->doors[i].decksUp = 0;
		return false;
	}
	const PlanDoor& d = m_plan->doors.at(door);
	bool ok = false;
	const int n = QInputDialog::getInt(this, "Door through the decks above",
			QString("Above this door, deck%1 %2 open to the deck below on both its sides, so the door can reach up "
					"through them as one tall door (a hangar door, for example).\n\nHow many decks above deck %3 "
					"should it reach? 0 keeps it on its own deck.")
				.arg(most == 1 ? "" : "s").arg(most == 1 ? QString("%1 is").arg(d.deck + 2)
						: QString("%1 to %2 are").arg(d.deck + 2).arg(d.deck + 1 + most)).arg(d.deck + 1),
			qMin(d.decksUp, most), 0, most, 1, &ok);
	if(!ok)
		return true;
	for(int i : row)
		m_plan->doors[i].decksUp = n;
	if(m_mirror)
	{
		const TriRef m = m_plan->Mirror(TriRef(d.deck, d.cx, d.cy, d.side));
		const int other = m_plan->DoorAt(m.deck, m.cx, m.cy, m.k);
		if(other >= 0 && !row.contains(other))
			for(int i : ButtonRow(other))
				m_plan->doors[i].decksUp = qMin(n, m_plan->DoorDecksUpMost(m_plan->doors.at(i)));
	}
	return true;
}

QList<int> PlanView::ButtonRow(int door) const
{
	QList<int> row;
	if(!m_plan || door < 0 || door >= m_plan->doors.size())
		return row;
	row << door;
	for(int at = 0; at < row.size(); ++at)
		for(int i = 0; i < m_plan->doors.size(); ++i)
			if(!row.contains(i) && m_plan->DoorsJoin(m_plan->doors.at(i), m_plan->doors.at(row[at])))
				row << i;
	return row;
}

// A button goes on a wall of one of the door's rooms, its middle within 12 ft
// of the door (of its nearest part, for a row of doors), where the mouse is along the wall (in steps of a quarter of a
// foot). A hull door's button can also go outside: on the hull beside the
// door, clicked beyond the door's wall.
bool PlanView::ButtonSpot(const QPointF& world, QPointF& eighths, QPointF& wallA, QPointF& wallB, QString* why) const
{
	const QList<int> row = ButtonRow(m_buttonDoor);
	if(row.isEmpty())
		return false;
	const double margin = .5, step = .25, halfPlate = .35;
	QList<int> rooms;
	QPointF middle(0, 0), dir(0, 0), outward(0, 0);
	bool hullDoor = false;
	QList<QPointF> ends;
	for(int i : row)
	{
		const PlanDoor& d = m_plan->doors.at(i);
		const TriRef a(d.deck, d.cx, d.cy, d.side);
		const TriRef b = m_plan->AcrossCellEdge(d.deck, d.cx, d.cy, d.side);
		const bool roomA = m_plan->Valid(a) && m_plan->Room(a) >= 0, roomB = m_plan->Valid(b) && m_plan->Room(b) >= 0;
		for(const TriRef& t : { a, b })
			if(m_plan->Valid(t) && m_plan->Room(t) >= 0 && !rooms.contains(m_plan->Room(t)))
				rooms << m_plan->Room(t);
		QPointF c[3];
		m_plan->TriCorners(a, c);
		middle += (c[0] + c[1]) / 2.0;
		ends << c[0] << c[1];
		if(dir.isNull())
		{
			dir = c[1] - c[0];
			dir /= sqrt(QPointF::dotProduct(dir, dir));
		}
		if(roomA != roomB && outward.isNull())
		{
			hullDoor = true;
			// Out of the room, across the door's edge.
			const QPointF inside = m_plan->TriCentre(roomA ? a : b);
			outward = QPointF(-dir.y(), dir.x());
			if(QPointF::dotProduct(outward, (c[0] + c[1]) / 2.0 - inside) < 0)
				outward = -outward;
		}
	}
	middle /= row.size();
	double lo = 1e30, hi = -1e30;
	for(const QPointF& e : ends)
	{
		lo = qMin(lo, QPointF::dotProduct(e - middle, dir));
		hi = qMax(hi, QPointF::dotProduct(e - middle, dir));
	}

	TriRef t;
	const bool inRoom = m_plan->TriAt(m_plan->doors.at(row[0]).deck, world, t) && rooms.contains(m_plan->Room(t));
	if(!inRoom && hullDoor && QPointF::dotProduct(world - middle, outward) > 0)
	{
		// Outside: on the hull beside the door, clear of its frame.
		double along = qRound(QPointF::dotProduct(world - middle, dir) / step) * step;
		if(along < 0)
			along = qMin(along, lo - .8);
		else
			along = qMax(along, hi + .8);
		if(along < lo - 12 || along > hi + 12)
		{
			if(why)
				*why = "A door's button has to be within 12 ft of the door (the game shows its switch within 3 m).";
			return false;
		}
		const QPointF spot = middle + dir * along;
		wallA = spot - dir * halfPlate + outward * .15;
		wallB = spot + dir * halfPlate + outward * .15;
		eighths = m_plan->ToEighths(spot + outward * (m_plan->cellFeet / 8.0));
		return true;
	}
	if(!inRoom)
	{
		if(why)
			*why = hullDoor ? "A door's button goes on a wall of the door's room, or outside on the hull beside the door."
					: "A door's button goes on a wall of one of the rooms the door opens into.";
		return false;
	}
	QPointF spot, in, a, b;
	if(!m_plan->ButtonWallSpot(t, world, margin, spot, in, &a, &b))
	{
		if(why)
			*why = "Point at a wall of the room: a door's button goes on a wall.";
		return false;
	}
	// In steps along the wall, from its end.
	const QPointF ab = b - a;
	const double len = sqrt(QPointF::dotProduct(ab, ab));
	const QPointF along = ab / len;
	const double m = qMin(margin, len / 2);
	const double at = qBound(m, qRound(QPointF::dotProduct(spot - a, along) / step) * step, len - m);
	spot = a + along * at;
	// Measured from the nearest part of the door: a long door's ends are far
	// from its middle, and every button beside it was refused.
	const double u = qBound(lo, QPointF::dotProduct(spot - middle, dir), hi);
	const QPointF toDoor = spot - (middle + dir * u);
	if(QPointF::dotProduct(toDoor, toDoor) > 12.0 * 12.0)
	{
		if(why)
			*why = "A door's button has to be within 12 ft of the door (the game shows its switch within 3 m).";
		return false;
	}
	wallA = spot - along * halfPlate;
	wallB = spot + along * halfPlate;
	// A little in from the wall, into the triangle: not so far near a corner
	// of it that the point falls into the next one.
	const double offset = qMin(m_plan->cellFeet / 8.0, .25 * qMin(at, len - at));
	eighths = m_plan->ToEighths(spot + in * offset);
	return true;
}

void PlanView::StartButtons(int door)
{
	m_buttonDoor = door;
	m_buttonHover = false;
	emit Hover("Now click a wall within 12 ft of the door for a button that opens and closes it, then one on the "
			"other side if you like (for a hull door, click outside beside it for one on the hull). Esc, or a click "
			"anywhere else, for no (more) buttons.");
	m_notice = "button";
	setFocus();		// For Esc.
	update();
}

void PlanView::StopButtons()
{
	m_buttonDoor = -1;
	m_buttonHover = false;
	m_notice.clear();
	emit Hover(QString());
	update();
}

QColor PlanView::TriangleColour(const TriRef& t) const
{
	const bool hull = m_plan->Hull(t);
	if(m_mode == HullMode || m_mode == LineMode)		// Lines are drawn over the hull.
	{
		if(hull)
			return kHull;
		if(m_plan->Hull(TriRef(t.deck - 1, t.cx, t.cy, t.k)))
			return kGhost;
		return QColor();
	}
	if(!hull)
		return QColor();
	if(m_mode == PaintMode)
	{
		const int p = m_plan->Paint(t);
		return p < m_plan->palette.size() ? m_plan->palette.at(p).colour : kHull;
	}
	const int room = m_plan->Room(t);
	if(room >= 0 && room < m_plan->rooms.size())
		return m_plan->rooms.at(room).colour;
	return kHullInRoomMode;
}

void PlanView::paintEvent(QPaintEvent*)
{
	QPainter p(this);
	p.fillRect(rect(), kBackground);
	if(!m_plan)
		return;
	p.setRenderHint(QPainter::Antialiasing, false);

	const int W = m_plan->Width(), D = m_plan->Depth();
	const double s = m_plan->cellFeet;
	const double cellPixels = s * m_scale;
	// The roomable triangles fit the plan they were found for: after a resize
	// (decks, or the width and depth) they wait for the next shaping. A
	// stale grid read past its end (a crash, 4 Dec 2026).
	const bool haveRoomable = m_mode != HullMode && m_mode != LineMode && m_mode != PaintMode &&
			m_roomable.size() == m_plan->Decks() && m_deck >= 0 && m_deck < m_roomable.size() &&
			m_roomable[m_deck].size() == W * D * 4;

	// The grid area.
	const QPointF g0 = ToScreen(m_plan->Corner(0, 0)), g1 = ToScreen(m_plan->Corner(W, D));
	p.fillRect(QRectF(g0, g1).normalized(), QColor(28, 31, 38));

	for(int cy = 0; cy < D; ++cy)
	{
		for(int cx = 0; cx < W; ++cx)
		{
			const QPointF corner = ToScreen(m_plan->Corner(cx, cy + 1));
			if(corner.x() > width() || corner.y() > height() || corner.x() + cellPixels < 0 || corner.y() + cellPixels < 0)
				continue;
			for(int k = 0; k < 4; ++k)
			{
				const TriRef t(m_deck, cx, cy, k);
				const QColor colour = TriangleColour(t);
				QPointF c[3];
				m_plan->TriCorners(t, c);
				QPolygonF poly;
				poly << ToScreen(c[0]) << ToScreen(c[1]) << ToScreen(c[2]);
				if(colour.isValid())
				{
					p.setPen(Qt::NoPen);
					p.setBrush(colour);
					p.drawPolygon(poly);
				}
				if(haveRoomable && m_plan->Hull(t) && !m_roomable[m_deck][(cy * W + cx) * 4 + k])
				{
					// Outside the shaped hull: no room can go here.
					p.setPen(Qt::NoPen);
					p.setBrush(QBrush(kNotRoomable, m_plan->Room(t) >= 0 ? Qt::DiagCrossPattern : Qt::BDiagPattern));
					p.drawPolygon(poly);
				}
			}
		}
	}

	// The lines of the grid.
	if(cellPixels > 6)
	{
		p.setPen(QPen(kGridLine, 1));
		for(int ix = 0; ix <= W; ++ix)
			p.drawLine(ToScreen(m_plan->Corner(ix, 0)), ToScreen(m_plan->Corner(ix, D)));
		for(int iy = 0; iy <= D; ++iy)
			p.drawLine(ToScreen(m_plan->Corner(0, iy)), ToScreen(m_plan->Corner(W, iy)));
	}
	if(cellPixels > 18)
	{
		p.setPen(QPen(kDiagonal, 1));
		for(int cy = 0; cy < D; ++cy)
			for(int cx = 0; cx < W; ++cx)
			{
				p.drawLine(ToScreen(m_plan->Corner(cx, cy)), ToScreen(m_plan->Corner(cx + 1, cy + 1)));
				p.drawLine(ToScreen(m_plan->Corner(cx + 1, cy)), ToScreen(m_plan->Corner(cx, cy + 1)));
			}
	}

	// The walls of the rooms: a bold line wherever a room meets another room
	// or no room, on cell edges and diagonals, so that two rooms of the same
	// colour stay apart. Each edge is drawn once, from the higher room number.
	if(m_mode != HullMode && m_mode != LineMode && m_mode != PaintMode)
	{
		QVector<QLineF> walls;
		for(int cy = 0; cy < D; ++cy)
			for(int cx = 0; cx < W; ++cx)
			{
				const QPointF corner = ToScreen(m_plan->Corner(cx, cy + 1));
				if(corner.x() > width() || corner.y() > height() || corner.x() + cellPixels < 0 || corner.y() + cellPixels < 0)
					continue;
				for(int k = 0; k < 4; ++k)
				{
					const TriRef t(m_deck, cx, cy, k);
					const int room = m_plan->Room(t);
					if(room < 0)
						continue;
					for(int e = 0; e < 3; ++e)
					{
						const TriRef o = m_plan->Across(t, e);
						const int other = m_plan->Valid(o) ? m_plan->Room(o) : -1;
						// Inside one cell both triangles see the diagonal; across a
						// cell edge too, so the higher room number draws it.
						if(other == room || (other >= 0 && other > room))
							continue;
						QPointF a, b;
						m_plan->EdgeEnds(t, e, a, b);
						walls << QLineF(ToScreen(a), ToScreen(b));
					}
				}
			}
		// Wide and dark with a light core, so it shows on any room colour
		// and stands apart from the grid lines.
		const double wide = qBound(4.5, cellPixels / 3.5, 9.0);
		p.setRenderHint(QPainter::Antialiasing, true);
		p.setPen(QPen(kRoomWall, wide, Qt::SolidLine, Qt::RoundCap));
		p.drawLines(walls);
		p.setPen(QPen(kRoomWallCore, qMax(1.5, wide / 3), Qt::SolidLine, Qt::FlatCap));
		p.drawLines(walls);
		p.setRenderHint(QPainter::Antialiasing, false);
	}

	// The decks below and above, see-through over this one (blue below,
	// orange above): their rooms and hull filled faintly, their walls and
	// the hull's edge dashed.
	for(int which = 0; which < 2; ++which)
	{
		const int d = which == 0 ? m_deck - 1 : m_deck + 1;
		if((which == 0 ? !m_showBelow : !m_showAbove) || d < 0 || d >= m_plan->Decks())
			continue;
		const QColor tint = which == 0 ? QColor(90, 170, 255) : QColor(255, 165, 70);
		QColor roomFill = tint, hullFill = tint, line = tint;
		roomFill.setAlpha(58);
		hullFill.setAlpha(24);
		line.setAlpha(210);
		// What a triangle is, to find the edges between different things:
		// 0 outside, 1 hull, 2 and up a room.
		auto kind = [&](const TriRef& t) {
			if(!m_plan->Valid(t))
				return 0;
			const int room = m_plan->Room(t);
			return room >= 0 ? room + 2 : m_plan->Hull(t) ? 1 : 0;
		};
		QVector<QLineF> edges;
		p.setPen(Qt::NoPen);
		for(int cy = 0; cy < D; ++cy)
			for(int cx = 0; cx < W; ++cx)
			{
				const QPointF corner = ToScreen(m_plan->Corner(cx, cy + 1));
				if(corner.x() > width() || corner.y() > height() || corner.x() + cellPixels < 0 || corner.y() + cellPixels < 0)
					continue;
				for(int k = 0; k < 4; ++k)
				{
					const TriRef t(d, cx, cy, k);
					const int what = kind(t);
					if(!what)
						continue;
					QPointF c[3];
					m_plan->TriCorners(t, c);
					QPolygonF poly;
					poly << ToScreen(c[0]) << ToScreen(c[1]) << ToScreen(c[2]);
					p.setBrush(what >= 2 ? roomFill : hullFill);
					p.drawPolygon(poly);
					for(int e = 0; e < 3; ++e)
					{
						const int other = kind(m_plan->Across(t, e));
						if(other >= what)
							continue;		// The same, or drawn from the other side.
						QPointF a, b;
						m_plan->EdgeEnds(t, e, a, b);
						edges << QLineF(ToScreen(a), ToScreen(b));
					}
				}
			}
		p.setRenderHint(QPainter::Antialiasing, true);
		p.setPen(QPen(line, qBound(1.5, cellPixels / 10, 3.0), Qt::DashLine, Qt::FlatCap));
		p.drawLines(edges);
		p.setRenderHint(QPainter::Antialiasing, false);
	}

	// Turbolifts run on one vertical axis: on the decks of a shaft, and the
	// decks just above and below it, the shaft's cells (those of its lowest
	// deck) are hatched in the room's colour where this deck lacks them, and
	// lift cells off the shaft are hatched red.
	if(m_mode != HullMode && m_mode != LineMode && m_mode != PaintMode)
	{
		for(int r = 0; r < m_plan->rooms.size(); ++r)
		{
			if(!IsLiftRoomType(m_plan->rooms.at(r).type))
				continue;
			const int base = m_plan->RoomLowestDeck(r);
			if(base < 0 || base == m_deck)
				continue;
			auto onDeck = [&](int d) {
				for(int cy = 0; cy < D; ++cy)
					for(int cx = 0; cx < W; ++cx)
						for(int k = 0; k < 4; ++k)
							if(m_plan->Room(TriRef(d, cx, cy, k)) == r)
								return true;
				return false;
			};
			int top = base;
			for(int d = m_plan->Decks() - 1; d > base && top == base; --d)
				if(onDeck(d))
					top = d;
			if(m_deck < base - 1 || m_deck > top + 1)
				continue;
			QColor shaft = m_plan->rooms.at(r).colour;
			shaft.setAlpha(200);
			for(int cy = 0; cy < D; ++cy)
				for(int cx = 0; cx < W; ++cx)
					for(int k = 0; k < 4; ++k)
					{
						const bool inShaft = m_plan->Room(TriRef(base, cx, cy, k)) == r;
						const bool here = m_plan->Room(TriRef(m_deck, cx, cy, k)) == r;
						if(inShaft == here)
							continue;
						QPointF c[3];
						m_plan->TriCorners(TriRef(m_deck, cx, cy, k), c);
						QPolygonF poly;
						poly << ToScreen(c[0]) << ToScreen(c[1]) << ToScreen(c[2]);
						p.setPen(Qt::NoPen);
						p.setBrush(QBrush(inShaft ? shaft : QColor(255, 80, 80), inShaft ? Qt::Dense6Pattern : Qt::DiagCrossPattern));
						p.drawPolygon(poly);
					}
		}
	}

	// The centre line, which the mirror works about.
	if(m_mirror)
	{
		p.setPen(QPen(QColor(200, 200, 220, 120), 1, Qt::DashLine));
		p.drawLine(ToScreen(QPointF(m_plan->Corner(0, 0).x(), 0)), ToScreen(QPointF(m_plan->Corner(W, 0).x(), 0)));
	}

	PaintLines(p, cellPixels);
	PaintFields(p);

	// The doors and the ladders, whatever the mode, once there are rooms.
	if(m_mode != HullMode && m_mode != LineMode)
	{
		for(const PlanDoor& door : m_plan->doors)
		{
			// A tall door passes through the decks above its own: dashed there.
			// As far as it will be built: the rooms above may have changed.
			const int decksUp = door.decksUp > 0 ? qMin(door.decksUp, m_plan->DoorDecksUpMost(door)) : 0;
			if(door.deck < m_deck && m_deck <= door.deck + decksUp)
			{
				QPointF c[3];
				m_plan->TriCorners(TriRef(m_deck, door.cx, door.cy, door.side), c);
				const TriRef b = m_plan->AcrossCellEdge(door.deck, door.cx, door.cy, door.side);
				const bool hullDoor = m_plan->Room(TriRef(door.deck, door.cx, door.cy, door.side)) < 0 || m_plan->Room(b) < 0;
				p.setPen(QPen(hullDoor ? kHullDoor : kInteriorDoor, qMax(2.0, cellPixels / 7), Qt::DashLine, Qt::FlatCap));
				p.drawLine(ToScreen(c[0]), ToScreen(c[1]));
				continue;
			}
			if(door.deck != m_deck)
				continue;
			const TriRef a(door.deck, door.cx, door.cy, door.side);
			const TriRef b = m_plan->AcrossCellEdge(door.deck, door.cx, door.cy, door.side);
			const bool hullDoor = m_plan->Room(a) < 0 || m_plan->Room(b) < 0;
			QPointF c[3];
			m_plan->TriCorners(a, c);
			// A window between rooms light blue and dashed, a balcony orange and dotted;
			// an opening grey and dotted, a shield its colour and dotted, a shield
			// door its colour and solid.
			if(door.kind == "open")
				p.setPen(QPen(QColor(200, 200, 200), qMax(3.0, cellPixels / 5), Qt::DotLine, Qt::FlatCap));
			else if(door.kind == "shield" || door.kind == "shieldDoor")
				p.setPen(QPen(m_plan->shieldColour.lighter(130), qMax(3.0, cellPixels / 5),
						door.kind == "shield" ? Qt::DotLine : Qt::SolidLine, Qt::FlatCap));
			else if(door.kind == "window")
				p.setPen(QPen(QColor(150, 210, 255), qMax(3.0, cellPixels / 5), Qt::DashLine, Qt::FlatCap));
			else if(door.kind == "balcony")
				p.setPen(QPen(QColor(255, 170, 70), qMax(3.0, cellPixels / 5), Qt::DotLine, Qt::FlatCap));
			else
				p.setPen(QPen(hullDoor ? kHullDoor : kInteriorDoor, qMax(3.0, cellPixels / 5), Qt::SolidLine, Qt::FlatCap));
			const QPointF e0 = ToScreen(c[0]), e1 = ToScreen(c[1]);
			// A row is one door: no gap where it meets its neighbour.
			bool at0 = false, at1 = false;
			for(const PlanDoor& other : m_plan->doors)
				if(m_plan->DoorsJoin(door, other))
				{
					const QPointF o = m_plan->CellCentre(other.cx, other.cy);
					const QPointF near0 = c[0] - o, near1 = c[1] - o;
					(QPointF::dotProduct(near0, near0) < QPointF::dotProduct(near1, near1) ? at0 : at1) = true;
				}
			p.drawLine(at0 ? e0 : e0 + (e1 - e0) * 0.12, at1 ? e1 : e1 + (e0 - e1) * 0.12);
			// A hull door's own way down, if it has one: a letter on the door.
			if(hullDoor && !door.exit.isEmpty() && cellPixels >= 10)
			{
				const QString way = door.exit == "ladder" ? "L" : door.exit == "ramp" ? "R" : door.exit == "none" ? "D"
						: door.exit == "auto" ? "A" : "S";
				const QPointF middle = (e0 + e1) / 2.0;
				const QRectF box(middle.x() - cellPixels / 2, middle.y() - cellPixels / 2, cellPixels, cellPixels);
				p.setPen(Qt::black);
				p.drawText(box.translated(1, 1), Qt::AlignCenter, way);
				p.setPen(Qt::white);
				p.drawText(box, Qt::AlignCenter, way);
			}
			// A door that reaches up through decks above: an arrow and how many.
			// Once for a row: on its first door.
			bool firstOfRow = true;
			for(const PlanDoor& other : m_plan->doors)
				if(m_plan->DoorsJoin(door, other) && other.cx + other.cy < door.cx + door.cy)
					firstOfRow = false;
			if(decksUp > 0 && firstOfRow && door.Passable() && cellPixels >= 10)
			{
				const QPointF middle = (e0 + e1) / 2.0 + QPointF(-cellPixels * .55, -cellPixels * .55);
				const QRectF box(middle.x() - cellPixels, middle.y() - cellPixels / 2, cellPixels * 2, cellPixels);
				const QString up = QString::fromUtf8("\u2191%1").arg(decksUp);
				p.setPen(Qt::black);
				p.drawText(box.translated(1, 1), Qt::AlignCenter, up);
				p.setPen(QColor(120, 230, 255));
				p.drawText(box, Qt::AlignCenter, up);
			}
			// A door that starts open: an O beside its middle.
			if(door.open && door.HasLeaf() && cellPixels >= 10)
			{
				const QPointF middle = (e0 + e1) / 2.0 + QPointF(cellPixels * .55, -cellPixels * .55);
				const QRectF box(middle.x() - cellPixels / 2, middle.y() - cellPixels / 2, cellPixels, cellPixels);
				p.setPen(Qt::black);
				p.drawText(box.translated(1, 1), Qt::AlignCenter, "O");
				p.setPen(QColor(255, 176, 40));
				p.drawText(box, Qt::AlignCenter, "O");
			}
			// Its buttons: small green squares on the wall.
			for(const QPointF& b : door.buttons)
			{
				const QPointF at = ToScreen(m_plan->EighthPoint(b));
				const double r = qMax(3.0, cellPixels * .12);
				p.setPen(QPen(Qt::black, 1));
				p.setBrush(QColor(70, 230, 110));
				p.drawRect(QRectF(at.x() - r, at.y() - r, 2 * r, 2 * r));
				p.setBrush(Qt::NoBrush);
			}
		}
		// Where a click would put a door's button.
		if(m_mode == DoorMode && m_buttonDoor >= 0 && m_buttonHover)
		{
			p.setPen(QPen(QColor(70, 230, 110), qMax(3.0, cellPixels / 6), Qt::SolidLine, Qt::RoundCap));
			p.drawLine(ToScreen(m_buttonWallA), ToScreen(m_buttonWallB));
		}
		for(const PlanDoor& window : m_plan->windows)
		{
			if(window.deck != m_deck)
				continue;
			QPointF c0, c1;
			m_plan->EdgeEnds(TriRef(window.deck, window.cx, window.cy, window.side), window.edge, c0, c1);
			// Dots for a window that follows the hull, dashes for a framed one.
			p.setPen(QPen(kWindow, qMax(2.0, cellPixels / 8), m_plan->WindowIsHull(window) ? Qt::DotLine : Qt::DashLine, Qt::FlatCap));
			const QPointF e0 = ToScreen(c0), e1 = ToScreen(c1);
			p.drawLine(e0 + (e1 - e0) * 0.1, e1 + (e0 - e1) * 0.1);
		}
		// Where the window tool would put a window (or take one out), and the
		// run it would make with its neighbours.
		if(m_mode == WindowMode && m_winHoverEdge >= 0 && !m_windowDrag && m_winHoverTri.deck == m_deck)
		{
			QPointF c0, c1;
			m_plan->EdgeEnds(m_winHoverTri, m_winHoverEdge, c0, c1);
			const QString key = m_winHoverTaking ? QString() : WindowStyleKey(*m_plan, m_windowStyle);
			const QColor ink = m_winHoverTaking ? QColor(255, 120, 90) : QColor(110, 240, 140);
			const double penWidth = qMax(3.0, cellPixels / 5);
			QColor glow = ink;
			glow.setAlpha(70);
			p.setPen(QPen(glow, penWidth * 2.2, Qt::SolidLine, Qt::RoundCap));
			p.drawLine(ToScreen(c0), ToScreen(c1));
			p.setPen(QPen(ink, penWidth * .6, key == "screen" ? Qt::SolidLine : key == "frame" ? Qt::DashLine : Qt::DotLine, Qt::FlatCap));
			p.drawLine(ToScreen(c0), ToScreen(c1));
			const WindowJoin join = JoinedWindows(m_winHoverTri, m_winHoverEdge);
			if(join.count > 1)
			{
				p.setPen(QPen(ink, qMax(2.0, cellPixels / 10)));
				const QPointF a = ToScreen(join.from), b = ToScreen(join.to);
				p.drawLine(a, b);
				p.drawEllipse(a, 3.0, 3.0);
				p.drawEllipse(b, 3.0, 3.0);
			}
			auto size = [](double feet) { return QString("%1 ft (%2 m)").arg(feet, 0, 'f', 1).arg(feet * .3048, 0, 'f', 1); };
			QString text;
			if(m_winHoverTaking)
				text = "Click: take this window out";
			else
			{
				static const QHash<QString, QString> names = { { "frame", "framed" }, { "pane", "flat pane in a recess" },
						{ "slope", "flat pane on the slope" }, { "faces", "the hull's own faces" }, { "screen", "screen, hull left whole" } };
				text = QString("Window, %1").arg(names.value(key));
			}
			text += QString(": wall %1").arg(size(sqrt(QPointF::dotProduct(c1 - c0, c1 - c0))));
			if(join.count > 1)
				text += join.zigzag ? QString("; joins %1 along a zigzag wall: one flat pane %2 across").arg(join.count).arg(size(join.chord))
									: QString("; joins %1 into one window %2 long").arg(join.count).arg(size(join.chord));
			else if(!m_plan->joinWindows)
				text += "; stands alone (a dragged row, or Join windows on the Hull page, joins them)";
			QFont font = p.font();
			font.setPixelSize(12);
			p.setFont(font);
			const QRectF box = QFontMetricsF(font).boundingRect(QRectF(0, 0, 340, 200), Qt::AlignLeft | Qt::TextWordWrap, text).adjusted(-5, -3, 5, 3);
			QPointF at = ToScreen((c0 + c1) / 2.0) + QPointF(14, -18);
			QRectF placed = box.translated(at.x(), at.y() - box.height());
			placed.moveLeft(qBound(2.0, placed.left(), width() - placed.width() - 2));
			placed.moveTop(qBound(2.0, placed.top(), height() - placed.height() - 2));
			p.setPen(Qt::NoPen);
			p.setBrush(QColor(15, 18, 24, 225));
			p.drawRoundedRect(placed, 4, 4);
			p.setBrush(Qt::NoBrush);
			p.setPen(ink);
			p.drawText(placed, Qt::AlignCenter | Qt::TextWordWrap, text);
		}
		for(const PlanSkylight& window : m_plan->skylights)
		{
			if(window.deck != m_deck)
				continue;
			p.setPen(QPen(kWindow, qMax(1.5, cellPixels / 10), m_plan->SkylightIsHull(window) ? Qt::DotLine : Qt::DashLine));
			// A canopy is filled, as glass.
			if(window.shape == "canopy")
			{
				QColor glass = kWindow;
				glass.setAlpha(80);
				p.setBrush(glass);
			}
			else
				p.setBrush(Qt::NoBrush);
			if(window.k < 0)
			{
				const QRectF r = QRectF(ToScreen(m_plan->Corner(window.cx, window.cy)), ToScreen(m_plan->Corner(window.cx + 1, window.cy + 1)))
						.normalized().adjusted(cellPixels * .15, cellPixels * .15, -cellPixels * .15, -cellPixels * .15);
				p.drawRect(r);
				p.drawLine(r.topLeft(), r.bottomRight());
			}
			else
			{
				QPointF c[3];
				m_plan->TriCorners(TriRef(window.deck, window.cx, window.cy, window.k), c);
				const QPointF centre = (c[0] + c[1] + c[2]) / 3.0;
				QPolygonF tri;
				for(const QPointF& q : c)
					tri << ToScreen(centre + (q - centre) * .7);
				p.drawPolygon(tri);
			}
		}
		// Where a parked vehicle's front goes: a wedge against that side of
		// its box and the side drawn solid. A landing spot has no front.
		auto drawFront = [&](const PlanParking& spot, const QColor& colour) {
			if(spot.spacecraft)
				return;
			static const QPointF dirs[4] = { QPointF(1, 0), QPointF(0, 1), QPointF(-1, 0), QPointF(0, -1) };
			const QPointF dir = dirs[ParkingFacing(spot)], side(-dir.y(), dir.x());
			const QPointF centre = m_plan->Corner(spot.cx, spot.cy), half = m_plan->ParkingSize(spot) / 2.0;
			const double along = qAbs(dir.x()) * half.x() + qAbs(dir.y()) * half.y();
			const double across = qAbs(side.x()) * half.x() + qAbs(side.y()) * half.y();
			const QPointF front = centre + dir * along;
			const double w = qMin(across * .6, along * .5);
			QPolygonF wedge;
			wedge << ToScreen(front - dir * (w * .1)) << ToScreen(front - dir * (w * .9) + side * w)
				  << ToScreen(front - dir * (w * .9) - side * w);
			QColor fill = colour;
			fill.setAlpha(210);
			p.setPen(Qt::NoPen);
			p.setBrush(fill);
			p.drawPolygon(wedge);
			p.setPen(QPen(colour, qMax(2.0, cellPixels / 8)));
			p.setBrush(Qt::NoBrush);
			p.drawLine(ToScreen(front + side * across), ToScreen(front - side * across));
		};
		// A recovery runway: 20 m wide and 500 m long from its corner the way
		// it faces (AuScSpaceVehicleLandingSystem), most of it past the hull.
		// A launcher: an arrow out of its pad the way it launches.
		auto drawRunway = [&](const PlanParking& spot, const QColor& colour, bool hover) {
			static const QPointF dirs[4] = { QPointF(1, 0), QPointF(0, 1), QPointF(-1, 0), QPointF(0, -1) };
			const QPointF dir = dirs[ParkingFacing(spot)], side(-dir.y(), dir.x());
			const QPointF o = m_plan->Corner(spot.cx, spot.cy);
			const double length = 500 * 3.2808399, half = 10 * 3.2808399;
			QPolygonF strip;
			strip << ToScreen(o + side * half) << ToScreen(o + side * half + dir * length)
				  << ToScreen(o - side * half + dir * length) << ToScreen(o - side * half);
			QColor fill = colour;
			fill.setAlpha(hover ? 45 : 30);
			p.setPen(QPen(colour, qMax(1.5, cellPixels / 12), Qt::DashLine));
			p.setBrush(fill);
			p.drawPolygon(strip);
			p.setBrush(Qt::NoBrush);
			// Chevrons along the middle, pointing out.
			p.setPen(QPen(colour, qMax(1.5, cellPixels / 10)));
			for(double t = half; t < length; t += half * 3)
			{
				const QPointF m = o + dir * t;
				p.drawLine(ToScreen(m - dir * half * .5 + side * half * .5), ToScreen(m));
				p.drawLine(ToScreen(m - dir * half * .5 - side * half * .5), ToScreen(m));
			}
			const double r = qMax(4.0, cellPixels * .25);
			p.setBrush(colour);
			p.drawEllipse(ToScreen(o), r, r);
			p.setBrush(Qt::NoBrush);
			if(!hover)
				p.drawText(QRectF(ToScreen(o + dir * half * 3) - QPointF(150, 30), QSizeF(300, 20)), Qt::AlignCenter,
						"recovery runway, 500 m");
		};
		auto drawLaunchWay = [&](const PlanParking& spot, const QColor& colour) {
			static const QPointF dirs[4] = { QPointF(1, 0), QPointF(0, 1), QPointF(-1, 0), QPointF(0, -1) };
			const QPointF dir = dirs[ParkingFacing(spot)], side(-dir.y(), dir.x());
			const QPointF c = m_plan->Corner(spot.cx, spot.cy), size = m_plan->ParkingSize(spot);
			const double along = qAbs(dir.x()) * size.x() / 2 + qAbs(dir.y()) * size.y() / 2;
			const QPointF from = c + dir * along, to = from + dir * along * 1.5;
			p.setPen(QPen(colour, qMax(1.5, cellPixels / 10), Qt::DashLine));
			p.drawLine(ToScreen(from), ToScreen(to));
			const double head = along * .3;
			QPolygonF tip;
			tip << ToScreen(to + dir * head) << ToScreen(to + side * head * .6) << ToScreen(to - side * head * .6);
			p.setPen(Qt::NoPen);
			p.setBrush(colour);
			p.drawPolygon(tip);
			p.setBrush(Qt::NoBrush);
		};
		for(const PlanParking& spot : m_plan->parking)
		{
			if(spot.deck != m_deck)
				continue;
			if(spot.recovery)
			{
				drawRunway(spot, QColor(120, 230, 255), false);
				continue;
			}
			const QPointF centre = m_plan->Corner(spot.cx, spot.cy), half = m_plan->ParkingSize(spot) / 2.0;
			const QRectF r = QRectF(ToScreen(centre - half), ToScreen(centre + half)).normalized();
			if(spot.launcher)
				drawLaunchWay(spot, QColor(255, 210, 60));
			p.setPen(QPen(QColor(255, 210, 60), qMax(1.5, cellPixels / 12), Qt::DashDotLine));
			p.setBrush(Qt::NoBrush);
			p.drawRect(r);
			const PlanVehicle* vehicle = spot.vehicle.isEmpty() ? 0 : FindPlanVehicle(spot.vehicle);
			p.drawText(r, Qt::AlignCenter, !spot.vehicle.isEmpty() ? (vehicle ? QString(vehicle->name) : spot.vehicle)
					: spot.spacecraft ? "spacecraft landing" : spot.rocket ? "rocket" : spot.water ? "boat"
					: spot.launcher ? "launcher" : spot.space ? "space vehicle" : "vehicle");
			drawFront(spot, QColor(255, 210, 60));	// Over the name, which may reach it on a short spot.
		}
		// Stairs: the steps on the deck they start from, the opening on the
		// deck above.
		for(const PlanStair& stair : m_plan->stairs)
		{
			if(stair.deck != m_deck && stair.deck + 1 != m_deck)
				continue;
			const int n = m_plan->StairCells(stair);
			const int lanes = qMax(1, stair.width);
			int xa, ya, xb, yb;
			m_plan->StairCell(stair, 0, xa, ya, 0);
			m_plan->StairCell(stair, n - 1, xb, yb, lanes - 1);
			const QPointF lo = ToScreen(m_plan->Corner(qMin(xa, xb), qMin(ya, yb)));
			const QPointF hi = ToScreen(m_plan->Corner(qMax(xa, xb) + 1, qMax(ya, yb) + 1));

			const QRectF r = QRectF(lo, hi).normalized().adjusted(cellPixels * .1, cellPixels * .1, -cellPixels * .1, -cellPixels * .1);
			const bool alongX = stair.side == TRI_E || stair.side == TRI_W;
			p.setBrush(Qt::NoBrush);
			if(stair.deck == m_deck)
			{
				p.setPen(QPen(Qt::white, qMax(1.5, cellPixels / 14)));
				p.drawRect(r);
				// Steps across the stairs; a ramp has a line down each side
				// only, with long dashes along it.
				const int steps = stair.IsRamp() ? 0 : 4 * n;
				if(stair.IsRamp())
				{
					p.setPen(QPen(QColor(255, 255, 255, 170), qMax(1.0, cellPixels / 20), Qt::DashLine));
					for(int i = 1; i < 2 * lanes; ++i)
					{
						if(alongX)
						{
							const double y = r.top() + r.height() * i / (2 * lanes);
							p.drawLine(QPointF(r.left(), y), QPointF(r.right(), y));
						}
						else
						{
							const double x = r.left() + r.width() * i / (2 * lanes);
							p.drawLine(QPointF(x, r.top()), QPointF(x, r.bottom()));
						}
					}
				}
				for(int i = 1; i < steps; ++i)
				{
					if(alongX)
					{
						const double x = r.left() + r.width() * i / steps;
						p.drawLine(QPointF(x, r.top()), QPointF(x, r.bottom()));
					}
					else
					{
						const double y = r.top() + r.height() * i / steps;
						p.drawLine(QPointF(r.left(), y), QPointF(r.right(), y));
					}
				}
				// An arrow up the stairs.
				int xm0, ym0, xm1, ym1, xn0, yn0, xn1, yn1;
				m_plan->StairCell(stair, 0, xm0, ym0, 0);
				m_plan->StairCell(stair, 0, xn0, yn0, lanes - 1);
				m_plan->StairCell(stair, n - 1, xm1, ym1, 0);
				m_plan->StairCell(stair, n - 1, xn1, yn1, lanes - 1);
				const QPointF c0 = (ToScreen(m_plan->CellCentre(xm0, ym0)) + ToScreen(m_plan->CellCentre(xn0, yn0))) / 2;
				const QPointF c1 = (ToScreen(m_plan->CellCentre(xm1, ym1)) + ToScreen(m_plan->CellCentre(xn1, yn1))) / 2;
				const QPointF d = (c1 - c0) / qMax(1.0, std::hypot(c1.x() - c0.x(), c1.y() - c0.y()));
				const QPointF side(-d.y(), d.x());
				p.setPen(QPen(QColor(255, 220, 120), qMax(2.0, cellPixels / 10)));
				p.drawLine(c0, c1);
				p.drawLine(c1, c1 - d * cellPixels * .3 + side * cellPixels * .2);
				p.drawLine(c1, c1 - d * cellPixels * .3 - side * cellPixels * .2);
			}
			else
			{
				p.setPen(QPen(QColor(255, 255, 255, 150), qMax(1.5, cellPixels / 14), Qt::DashLine));
				p.drawRect(r);
				p.drawText(r, Qt::AlignCenter, stair.IsRamp() ? "ramp" : "stairs");
			}
		}
		for(const PlanLadder& ladder : m_plan->ladders)
		{
			if(ladder.deck != m_deck && ladder.deck + 1 != m_deck)
				continue;
			const QPointF lo = ToScreen(m_plan->Corner(ladder.cx, ladder.cy));
			const QPointF hi = ToScreen(m_plan->Corner(ladder.cx + 1, ladder.cy + 1));
			const QRectF r = QRectF(lo, hi).normalized().adjusted(cellPixels * .25, cellPixels * .1, -cellPixels * .25, -cellPixels * .1);
			p.setPen(QPen(ladder.deck == m_deck ? Qt::white : QColor(255, 255, 255, 110), qMax(1.5, cellPixels / 14)));
			p.drawLine(r.topLeft(), r.bottomLeft());
			p.drawLine(r.topRight(), r.bottomRight());
			for(int i = 1; i <= 3; ++i)
			{
				const double y = r.top() + r.height() * i / 4.0;
				p.drawLine(QPointF(r.left(), y), QPointF(r.right(), y));
			}
		}
		// Doors in the floor (solid) and the ceiling (dashed), amber; a row's
		// cells join into one door, so only its outline is drawn, and an O
		// marks one that starts open.
		for(const PlanHatch& h : m_plan->hatches)
		{
			if(h.deck != m_deck && h.deck + 1 != m_deck)
				continue;
			const bool floor = h.deck + 1 == m_deck;
			auto joined = [&](int cx, int cy) {
				const int o = m_plan->HatchAt(h.deck, cx, cy);
				return o >= 0 && h.row && m_plan->hatches.at(o).row == h.row;
			};
			const QPointF lo = ToScreen(m_plan->Corner(h.cx, h.cy));
			const QPointF hi = ToScreen(m_plan->Corner(h.cx + 1, h.cy + 1));
			const QRectF r = QRectF(lo, hi).normalized();
			const QColor amber(255, 176, 40);
			QColor fill = amber;
			fill.setAlpha(floor ? 90 : 40);
			p.fillRect(r, fill);
			p.setPen(QPen(amber, qMax(2.0, cellPixels / 10), floor ? Qt::SolidLine : Qt::DashLine));
			// Each side of the cell that no cell of the same door is on, found
			// on the screen, however the view turns the plan.
			const QPointF mid = r.center();
			const int nx[4] = { -1, 1, 0, 0 }, ny[4] = { 0, 0, -1, 1 };
			for(int n = 0; n < 4; ++n)
			{
				if(joined(h.cx + nx[n], h.cy + ny[n]))
					continue;
				const QPointF d = ToScreen(m_plan->CellCentre(h.cx + nx[n], h.cy + ny[n])) - mid;
				if(fabs(d.x()) > fabs(d.y()))
					p.drawLine(d.x() < 0 ? r.topLeft() : r.topRight(), d.x() < 0 ? r.bottomLeft() : r.bottomRight());
				else
					p.drawLine(d.y() < 0 ? r.topLeft() : r.bottomLeft(), d.y() < 0 ? r.topRight() : r.bottomRight());
			}
			if(h.open && !joined(h.cx - 1, h.cy) && !joined(h.cx, h.cy - 1))	// Once a door.
			{
				p.setPen(amber);
				p.drawText(r, Qt::AlignCenter, "O");
			}
			// Its way up or down, once a door: a bar where the ladder stands
			// (a dot in the middle where it is left to the build), an arrow
			// to the edge where a ramp meets the deck.
			if(!h.way.isEmpty() && !joined(h.cx - 1, h.cy) && !joined(h.cx, h.cy - 1))
			{
				int x0 = h.cx, x1 = h.cx, y0 = h.cy, y1 = h.cy;
				for(const PlanHatch& o : m_plan->hatches)
					if(o.deck == h.deck && h.row && o.row == h.row)
					{
						x0 = qMin(x0, o.cx);
						x1 = qMax(x1, o.cx);
						y0 = qMin(y0, o.cy);
						y1 = qMax(y1, o.cy);
					}
				const QPointF a = m_plan->Corner(x0, y0), b = m_plan->Corner(x1 + 1, y1 + 1);
				const QPointF centre = (a + b) / 2;
				const double inset = m_plan->cellFeet * .15;
				p.setPen(QPen(QColor(90, 50, 0), qMax(2.0, cellPixels / 8), Qt::SolidLine, Qt::RoundCap));
				if(h.way == "ladder" && h.ladderAt >= 0)
				{
					static const int sx[8] = { 0, 1, 1, 1, 0, -1, -1, -1 }, sy[8] = { -1, -1, 0, 1, 1, 1, 0, -1 };
					const int dx = sx[h.ladderAt], dy = sy[h.ladderAt];
					const double px = dx > 0 ? b.x() - inset - (dy ? m_plan->cellFeet * .3 : 0) : dx < 0 ? a.x() + inset
							+ (dy ? m_plan->cellFeet * .3 : 0) : centre.x();
					const double py = dy > 0 ? b.y() - inset : dy < 0 ? a.y() + inset : centre.y();
					// Across the way the climber faces.
					const double half = m_plan->cellFeet * .25;
					const QPointF along = dy ? QPointF(half, 0) : QPointF(0, half);
					p.drawLine(ToScreen(QPointF(px, py) - along), ToScreen(QPointF(px, py) + along));
				}
				else if(h.way == "ladder")
					p.drawPoint(ToScreen(centre));
				else if(h.way == "ramp")
				{
					const int k = h.rampSide;
					const QPointF tip = k == TRI_E ? QPointF(b.x() - inset, centre.y()) : k == TRI_W ? QPointF(a.x() + inset, centre.y())
							: k == TRI_N ? QPointF(centre.x(), b.y() - inset) : k == TRI_S ? QPointF(centre.x(), a.y() + inset) : centre;
					const QPointF from = centre - (tip - centre);
					p.drawLine(ToScreen(from), ToScreen(tip));
					if(k >= 0)
					{
						const QPointF back = (centre - tip) * .35, side(-back.y(), back.x());
						p.drawLine(ToScreen(tip), ToScreen(tip + back + side * .6));
						p.drawLine(ToScreen(tip), ToScreen(tip + back - side * .6));
					}
				}
			}
		}

		// Emitters: a contrail as an arrow pointing aft, a weapon emitter as
		// a ring with a cross.
		for(const PlanEmitter& e : m_plan->emitters)
		{
			if(e.deck != m_deck)
				continue;
			const QPointF c = ToScreen(m_plan->TriCentre(TriRef(e.deck, e.cx, e.cy, e.k)));
			const double r = qMax(6.0, cellPixels * .35);
			p.setBrush(Qt::NoBrush);
			if(e.marking)
			{
				// A flag on a pole, or a name plate.
				const QColor colour(240, 200, 255);
				p.setPen(QPen(colour, qMax(1.5, cellPixels / 14)));
				if(e.marking == 1)
				{
					p.drawLine(c + QPointF(-r * .6, r), c + QPointF(-r * .6, -r));
					p.setBrush(QColor(240, 200, 255, 120));
					p.drawRect(QRectF(c.x() - r * .6, c.y() - r, r * 1.4, r * .9));
				}
				else
				{
					const QRectF plate(c.x() - r * 1.2, c.y() - r * .45, r * 2.4, r * .9);
					p.drawRect(plate);
					if(cellPixels >= 10)
						p.drawText(plate, Qt::AlignCenter, "N");
				}
				p.setBrush(Qt::NoBrush);
			}
			else if(e.weapon)
			{
				p.setPen(QPen(QColor(255, 80, 80), qMax(1.5, cellPixels / 14)));
				p.drawEllipse(c, r, r);
				p.drawLine(c - QPointF(r * 1.4, 0), c + QPointF(r * 1.4, 0));
				p.drawLine(c - QPointF(0, r * 1.4), c + QPointF(0, r * 1.4));
				// The weapon bay it fires for (its fire control station's
				// number), or a question mark for none.
				if(cellPixels >= 10)
				{
					const QString letter = m_plan->StationOfBay(e.bay) >= 0 ? QString::number(e.bay) : QString("?");
					const QRectF box(c.x() + r * .6, c.y() - r * 1.9, r * 1.6, r * 1.3);
					p.setPen(Qt::black);
					p.drawText(box.translated(1, 1), Qt::AlignCenter, letter);
					p.setPen(QColor(255, 80, 80));
					p.drawText(box, Qt::AlignCenter, letter);
				}
			}
			else
			{
				// A ball where the emitter ends up on the hull, with an arrow
				// the way the trail goes (aft is to the left on the screen),
				// and a faint line back to the triangle it was put in from.
				const QPointF ball = ToScreen(ContrailSpot(e));
				const QColor colour(120, 200, 255);
				const double br = qMax(4.0, cellPixels * .22), length = qMax(16.0, cellPixels * 1.1), head = length * .28;
				p.setPen(QPen(colour, 1, Qt::DotLine));
				p.drawLine(c, ball);
				p.setPen(QPen(colour, qMax(2.0, cellPixels / 10), Qt::SolidLine, Qt::RoundCap));
				const QPointF tip = ball - QPointF(br + length, 0);
				p.drawLine(ball, tip);
				p.drawLine(tip, tip + QPointF(head, -head * .7));
				p.drawLine(tip, tip + QPointF(head, head * .7));
				p.setPen(Qt::NoPen);
				p.setBrush(colour);
				p.drawEllipse(ball, br, br);
				p.setBrush(Qt::NoBrush);
			}
		}

		// The outline of the parking spot the mouse would place.
		if(IsParkingMode() && m_hovering)
		{
			PlanParking spot;
			spot.deck = m_deck;
			NearestCorner(m_hoverWorld, spot.cx, spot.cy);
			spot.space = m_mode == SpaceParkingMode;
			spot.spacecraft = m_mode == SpacecraftParkingMode;
			spot.rocket = m_mode == RocketParkingMode;
			spot.water = m_mode == WaterParkingMode;
			spot.launcher = m_mode == LauncherMode;
			spot.recovery = m_mode == RecoveryMode;
			if(m_mode == VehicleParkingMode)
				spot.vehicle = m_parkingVehicle;
			if(!spot.spacecraft)
				SetParkingFacing(spot, m_parkingFacing);
			const bool taken = SpacecraftSpotUnder(m_hoverWorld) >= 0 || (!spot.spacecraft && m_plan->ParkingAt(m_deck, spot.cx, spot.cy) >= 0);
			const bool fits = m_plan->ParkingFits(spot);
			const QColor colour = taken ? QColor(255, 160, 60) : fits ? QColor(90, 230, 120) : QColor(255, 90, 90);
			const QPointF centre = m_plan->Corner(spot.cx, spot.cy), half = m_plan->ParkingSize(spot) / 2.0;
			const QRectF r = QRectF(ToScreen(centre - half), ToScreen(centre + half)).normalized();
			p.setPen(QPen(colour, qMax(1.5, cellPixels / 10)));
			QColor fill = colour;
			fill.setAlpha(45);
			p.setBrush(fill);
			if(spot.recovery)
				drawRunway(spot, colour, true);
			else
			{
				p.drawRect(r);
				drawFront(spot, colour);
				if(spot.launcher)
					drawLaunchWay(spot, colour);
			}
			p.setPen(QPen(colour, qMax(1.5, cellPixels / 10)));
			p.setBrush(Qt::NoBrush);
			p.drawText(QRectF(r.center().x() - 300, r.bottom() + 2, 600, 40), Qt::AlignHCenter | Qt::AlignTop,
					taken ? "click takes this spot away" : fits ? QString("click to place %1 %2, R turns it")
						.arg(spot.recovery ? "running" : spot.launcher ? "launching" : "facing").arg(ParkingFacingName(m_parkingFacing))
					: m_plan->IsBuilding() ? "not on one room's floor nor all outside, R turns it"
					: "does not fit on one room's floor, R turns it");
		}

		// Stations, berths, pads and paths placed by hand (Crew step).
		PaintGround(p, cellPixels);
		PaintPieces(p, cellPixels);
		PaintCrew(p, cellPixels);

		// Room names in the middle of each room.
		QHash<int, QPointF> sum;
		QHash<int, int> count;
		for(int cy = 0; cy < D; ++cy)
			for(int cx = 0; cx < W; ++cx)
				for(int k = 0; k < 4; ++k)
				{
					const int r = m_plan->Room(TriRef(m_deck, cx, cy, k));
					if(r < 0)
						continue;
					sum[r] += m_plan->TriCentre(TriRef(m_deck, cx, cy, k));
					count[r]++;
				}
		p.setPen(Qt::white);
		QFont font = p.font();
		font.setBold(true);
		p.setFont(font);
		for(QHash<int, QPointF>::const_iterator it = sum.constBegin(); it != sum.constEnd(); ++it)
		{
			if(it.key() >= m_plan->rooms.size())
				continue;
			const QPointF c = ToScreen(it.value() / count.value(it.key()));
			const QString text = m_plan->rooms.at(it.key()).label;
			const QRectF box(c.x() - 100, c.y() - 10, 200, 20);
			p.drawText(box, Qt::AlignCenter, text);
		}
	}

	// Which way is which.
	p.setPen(QColor(200, 205, 215));
	p.drawText(QRectF(8, 6, width() - 16, 20), Qt::AlignLeft,
			QString("Deck %1 of %2  -  fore is to the right, port is up").arg(m_deck + 1).arg(m_plan->Decks()));
}

void PlanView::ApplyOne(const TriRef& t, bool erase)
{
	if(!m_plan->Valid(t))
		return;
	switch(m_mode)
	{
	case HullMode:
		if(m_plan->Hull(t) != !erase)
		{
			m_plan->SetHull(t, !erase);
			m_hullTouched = true;
		}
		break;
	case RoomMode:
		m_plan->SetRoom(t, erase ? -1 : m_room);
		break;
	case PaintMode:
		if(m_plan->Hull(t))
		{
			m_plan->SetPaint(t, erase ? 0 : m_paintIndex);
			m_hullTouched = true;
		}
		break;
	default:
		break;
	}
}

void PlanView::Apply(const TriRef& t, bool erase)
{
	QList<TriRef> tris;
	if(m_brush == TriangleBrush)
		tris << t;
	else
	{
		const int r = (m_brush == WideBrush) ? 1 : 0;
		for(int dy = -r; dy <= r; ++dy)
			for(int dx = -r; dx <= r; ++dx)
				for(int k = 0; k < 4; ++k)
					tris << TriRef(t.deck, t.cx + dx, t.cy + dy, k);
	}
	for(const TriRef& one : tris)
	{
		ApplyOne(one, erase);
		if(m_mirror)
			ApplyOne(m_plan->Mirror(one), erase);
	}
}

void PlanView::Notice(const TriRef& t, const QString& text)
{
	m_notice = text;
	m_noticeTri = t;
	emit Hover(text);
}

void PlanView::mousePressEvent(QMouseEvent* event)
{
	m_lastMouse = event->pos();
	if(event->button() == Qt::MiddleButton)
	{
		m_panning = true;
		return;
	}
	if(!m_plan)
		return;
	const bool erase = event->button() == Qt::RightButton;
	if(m_mode == LineMode)
	{
		LineClick(ToWorld(event->pos()), erase);
		return;
	}
	if(m_mode == DoorMode && m_buttonDoor >= 0)
	{
		// Placing a door's buttons: a click on a wall near it puts one there;
		// anywhere else stops, and the click does what it would have done.
		QPointF at;
		QPointF wa, wb;
		// A click on a door (this one or another) is a click on the door:
		// it stops placing buttons and takes the door away, as usual.
		// (A hull door's outside button can be off the grid.)
		TriRef under;
		const bool onDoor = TriangleAt(event->pos(), under) && m_plan->DoorAt(under.deck, under.cx, under.cy, under.k) >= 0;
		if(!erase && !onDoor && ButtonSpot(ToWorld(event->pos()), at, wa, wb, 0))
		{
			emit AboutToChange();
			const QList<int> row = ButtonRow(m_buttonDoor);
			PlanDoor& first = m_plan->doors[row[0]];
			int count = 0;
			for(int i : row)
				count += m_plan->doors.at(i).buttons.size();
			first.buttons << at;
			// The mirrored door, when drawing both sides, gets the mirrored button.
			if(m_mirror)
			{
				const PlanDoor& d = m_plan->doors.at(row[0]);
				const TriRef m = m_plan->Mirror(TriRef(d.deck, d.cx, d.cy, d.side));
				const int other = m_plan->DoorAt(m.deck, m.cx, m.cy, m.k);
				if(other >= 0 && !row.contains(other))
					m_plan->doors[ButtonRow(other)[0]].buttons << QPointF(at.x(), 8 * m_plan->Depth() - at.y());
			}
			emit PlanChanged(false);
			if(count + 1 >= 2)
				StopButtons();
			else
				StartButtons(m_buttonDoor);
			return;
		}
		StopButtons();
	}
	TriRef t;
	if(!TriangleAt(event->pos(), t))
		return;

	if(CrewMode())
	{
		CrewClick(ToWorld(event->pos()), t, erase);
		return;
	}
	if(m_mode == DoorMode)
	{
		const int existing = m_plan->DoorAt(t.deck, t.cx, t.cy, t.k);
		// Shift and a click on a door: place its buttons again.
		if(!erase && existing >= 0 && (event->modifiers() & Qt::ShiftModifier) && m_plan->doors.at(existing).HasLeaf())
		{
			emit AboutToChange();
			for(int i : ButtonRow(existing))
				m_plan->doors[i].buttons.clear();
			emit PlanChanged(false);
			StartButtons(existing);
			return;
		}
		if(erase)
		{
			// The right button gives a door, and the rest of its row, the
			// texture and the way down picked for doors.
			if(existing < 0)
				return;
			emit AboutToChange();
			QList<int> row;
			row << existing;
			for(int at = 0; at < row.size(); ++at)
				for(int i = 0; i < m_plan->doors.size(); ++i)
					if(!row.contains(i) && m_plan->DoorsJoin(m_plan->doors.at(i), m_plan->doors.at(row[at])))
						row << i;
			for(int i : row)
			{
				PlanDoor& door = m_plan->doors[i];
				door.tex = m_doorTexture;
				door.exit = m_doorExit;
				door.rampRun = m_doorRampRun;
				door.open = m_doorOpen;
			}
			OfferDecksUp(existing);
			emit PlanChanged(false);
			update();
			return;
		}
		emit AboutToChange();
		m_doorDrag = true;
		m_doorMoved = false;
		m_doorStart = t;
		m_doorAlong = (t.k == TRI_E || t.k == TRI_W) ? t.cy : t.cx;
		m_doorHadOne = existing >= 0;
		m_doorRow = m_plan->NewDoorRow();
		m_doorMirrorRow = m_doorRow + 1;
		if(existing < 0 && !PlaceDoorInRow(t.deck, t.cx, t.cy, t.k))
		{
			m_doorDrag = false;
			Notice(t, !BetweenRoomsOnly(m_doorKind) ? "A door has to be on the edge between a room and another room, or the outside: click the "
					"triangle of the room cell that stands on that edge." : "A window or a balcony between rooms goes on the "
					"edge between two rooms: click the triangle of a room cell that stands on that edge.");
		}
		emit PlanChanged(false);
		update();
		return;
	}
	if(m_mode == SkylightMode)
	{
		emit AboutToChange();
		// A triangle with the triangle brush, else (or with Shift) the whole
		// cell, and with the wide brush the cells round it. Taking one triangle out
		// of a whole cell leaves the other three; four triangles of one kind
		// become a whole cell again.
		const bool wholeCell = (event->modifiers() & Qt::ShiftModifier) || m_brush != TriangleBrush;
		auto toggle = [this, wholeCell](const TriRef& at) -> bool {
			const int existing = m_plan->SkylightOn(at);
			if(existing >= 0)
			{
				const PlanSkylight was = m_plan->skylights.at(existing);
				if(wholeCell)
				{
					for(int i = m_plan->skylights.size() - 1; i >= 0; --i)
					{
						const PlanSkylight& w = m_plan->skylights.at(i);
						if(w.deck == at.deck && w.cx == at.cx && w.cy == at.cy)
							m_plan->skylights.removeAt(i);
					}
					return true;
				}
				m_plan->skylights.removeAt(existing);
				if(was.k < 0)
					for(int k = 0; k < 4; ++k)
						if(k != at.k)
						{
							PlanSkylight w = was;
							w.k = k;
							m_plan->skylights << w;
						}
				return true;
			}
			PlanSkylight w;
			w.deck = at.deck;
			w.cx = at.cx;
			w.cy = at.cy;
			w.k = wholeCell ? -1 : at.k;
			w.shape = m_skylightShape;
			if(wholeCell)
				for(int i = m_plan->skylights.size() - 1; i >= 0; --i)
				{
					const PlanSkylight& o = m_plan->skylights.at(i);
					if(o.deck == at.deck && o.cx == at.cx && o.cy == at.cy)
						m_plan->skylights.removeAt(i);
				}
			if(!m_plan->SkylightFits(w))
				return false;
			m_plan->skylights << w;
			// Four triangles alike make the whole cell.
			QList<int> parts;
			for(int i = 0; i < m_plan->skylights.size(); ++i)
			{
				const PlanSkylight& o = m_plan->skylights.at(i);
				if(o.deck == w.deck && o.cx == w.cx && o.cy == w.cy && o.k >= 0 && o.shape == w.shape && o.floor == w.floor)
					parts << i;
			}
			if(parts.size() == 4)
			{
				for(int j = parts.size() - 1; j >= 0; --j)
					m_plan->skylights.removeAt(parts.at(j));
				w.k = -1;
				m_plan->skylights << w;
			}
			return true;
		};
		// The brush says how much: the triangle, its cell, or the cells round
		// it too. A click on a ceiling window takes them out, elsewhere puts
		// them in.
		const bool had = m_plan->SkylightOn(t) >= 0;
		QList<TriRef> targets;
		if(m_brush == WideBrush)
		{
			for(int dy = -1; dy <= 1; ++dy)
				for(int dx = -1; dx <= 1; ++dx)
				{
					const TriRef c(t.deck, t.cx + dx, t.cy + dy, t.k);
					if(m_plan->Valid(c))
						targets << c;
				}
		}
		else
			targets << t;
		int changed = 0;
		QList<TriRef> done;
		for(const TriRef& one : targets)
			for(const TriRef& at : { one, m_mirror ? m_plan->Mirror(one) : one })
			{
				if(done.contains(at))
					continue;
				done << at;
				if((m_plan->SkylightOn(at) >= 0) == had && toggle(at))
					++changed;
			}
		if(!changed)
			Notice(t, wholeCell ? "A whole-cell ceiling window goes in a whole cell of room with no room on any deck above it."
					: "A ceiling window goes in a triangle of a room with no room on any deck above it.");
		emit PlanChanged(false);
		update();
		return;
	}
	if(m_mode == WindowMode)
	{
		emit AboutToChange();
		TriRef w;
		int we;
		WindowEdgeAt(ToWorld(event->pos()), t, w, we);
		const bool had = m_plan->WindowAt(w.deck, w.cx, w.cy, w.k, we) >= 0;
		if(!had && !WindowOuter(w, we))
		{
			Notice(t, "A window has to be on an edge between a room and the outside, where there is no door: a "
					"cell edge or a diagonal. Click near that edge, or drag along the wall for a row of them.");
			return;
		}
		// A drag from here puts windows in (or, from a window, takes them out)
		// wherever the mouse passes.
		m_windowDrag = true;
		m_windowAdding = !had;
		m_windowRow = m_plan->NewWindowRow();
		DragWindow(w, we);
		m_winHoverEdge = -1;
		emit PlanChanged(false);
		update();
		return;
	}
	if(m_mode == AreaMode)
	{
		const QPointF w = ToWorld(event->pos());
		const int under = AreaAt(w);
		if(erase || (under >= 0 && m_plan->areas.at(under).kind == m_areaKind && m_areaKind != "site"))
		{
			if(under >= 0)
			{
				emit AboutToChange();
				m_plan->areas.removeAt(under);
				emit PlanChanged(false);
				update();
			}
			return;
		}
		NearestCorner(w, m_areaX0, m_areaY0, SiteBeyond());
		m_areaX1 = m_areaX0;
		m_areaY1 = m_areaY0;
		m_areaDrag = true;
		update();
		return;
	}
	if(m_mode == PieceMode)
	{
		// A click on a piece (or its end or corner) takes it away; the right
		// button on one too. Otherwise a drag puts one in: from its point (the
		// middle of a dome, the foot of a spire) out to its radius, from one end
		// of a line to the other, or from one corner of a rectangle to the
		// other; a click puts in a point piece or one of the default size.
		const QPointF c = ToCells(ToWorld(event->pos()));
		const int under = PieceAt(c);
		if(under >= 0)
		{
			emit AboutToChange();
			m_plan->pieces.removeAt(under);
			emit PlanChanged(false);
			update();
			return;
		}
		if(erase)
			return;
		PlanPiece probe;
		probe.kind = m_pieceKind;
		probe.shape = m_pieceShape;
		// An arch by a door is fitted to its doorway at once.
		if(m_snapArches && m_pieceKind == "arch")
		{
			PlanPiece fit;
			fit.deck = m_deck;
			fit.kind = m_pieceKind;
			fit.style = m_pieceStyle;
			fit.paint = m_piecePaint;
			fit.tint = m_pieceTint;
			if(SnapArchToDoor(*m_plan, fit, c.x(), c.y(), -1))
			{
				emit AboutToChange();
				m_plan->pieces << PieceFilled(*m_plan, fit);
				const double mid = m_plan->Depth() / 2.0;
				if(m_mirror && qAbs((fit.y + fit.y2) / 2 - mid) > .3)
				{
					PlanPiece twin = m_plan->pieces.last();
					twin.y = m_plan->Depth() - twin.y;
					twin.y2 = m_plan->Depth() - twin.y2;
					m_plan->pieces << twin;
				}
				emit PlanChanged(false);
				update();
				return;
			}
		}
		m_pieceA = m_pieceB = PieceSnap(c, PiecePickOf(probe) == PickRect);
		m_pieceDrag = true;
		update();
		return;
	}
	if(m_mode == PropMode)
	{
		const QPointF w = ToWorld(event->pos());
		const int under = PropAt(w);
		emit AboutToChange();
		if(under >= 0)
			m_plan->props.removeAt(under);
		else if(!erase)
		{
			const QPointF c = ToCells(w);
			if(c.x() < 0 || c.y() < 0 || c.x() > m_plan->Width() || c.y() > m_plan->Depth())
				return;
			PlanProp pr;
			pr.deck = m_deck;
			pr.x = qRound(c.x() * 8) / 8.0;
			pr.y = qRound(c.y() * 8) / 8.0;
			pr.kind = m_propKind;
			m_plan->props << pr;
			if(m_mirror && qAbs(pr.y - m_plan->Depth() / 2.0) > .3)
			{
				pr.y = m_plan->Depth() - pr.y;
				m_plan->props << pr;
			}
		}
		emit PlanChanged(false);
		update();
		return;
	}
	if(IsParkingMode())
	{
		int ix, iy;
		NearestCorner(ToWorld(event->pos()), ix, iy);
		emit AboutToChange();
		const bool spacecraft = m_mode == SpacecraftParkingMode;
		if(spacecraft)
		{
			// A landing spot is large: a click anywhere on one takes it away.
			const int under = SpacecraftSpotUnder(ToWorld(event->pos()));
			if(under >= 0)
			{
				m_plan->parking.removeAt(under);
				emit PlanChanged(false);
				update();
				return;
			}
		}
		auto toggle = [this, spacecraft](int deck, int cx, int cy, int facing) -> bool {
			const int existing = spacecraft ? -1 : m_plan->ParkingAt(deck, cx, cy);
			if(existing >= 0)
			{
				m_plan->parking.removeAt(existing);
				return true;
			}
			PlanParking spot;
			spot.deck = deck;
			spot.cx = cx;
			spot.cy = cy;
			spot.space = (m_mode == SpaceParkingMode);
			spot.rocket = (m_mode == RocketParkingMode);
			spot.water = (m_mode == WaterParkingMode);
			spot.launcher = (m_mode == LauncherMode);
			spot.recovery = (m_mode == RecoveryMode);
			if(m_mode == VehicleParkingMode)
				spot.vehicle = m_parkingVehicle;
			spot.spacecraft = spacecraft;
			if(!spacecraft)
				SetParkingFacing(spot, facing);
			if(!m_plan->ParkingFits(spot))
				return false;
			m_plan->parking << spot;
			return true;
		};
		const bool had = m_plan->ParkingAt(m_deck, ix, iy) >= 0;
		if(spacecraft && !toggle(m_deck, ix, iy, 2))
			Notice(t, "A spacecraft landing spot (238 ft, about 73 m, square) cannot overlap another one on the same deck.");
		else if(spacecraft)
			;
		else if(!toggle(m_deck, ix, iy, m_parkingFacing))
			Notice(t, QString("A %1 parking spot (%2) has to lie on the floor of one room%3, centred on the grid corner "
					"nearest the mouse. Press R to turn it, make the room bigger, or click nearer its middle.")
					.arg(m_plan->IsBuilding() ? ", or all outside the hull (on the ground, or on a roof)" : "")
					.arg(m_mode == LauncherMode ? "space vehicle launcher" : m_mode == SpaceParkingMode ? "space vehicle" : "ground vehicle")
					.arg(m_mode == SpaceParkingMode || m_mode == LauncherMode ? "12 by 17 m, about 40 by 56 ft" : "6 by 12 m, about 20 by 40 ft"));
		else if(m_mirror)
		{
			const int my = m_plan->Depth() - iy;
			if(my != iy && (m_plan->ParkingAt(m_deck, ix, my) >= 0) == had)
				toggle(m_deck, ix, my, m_parkingFacing % 2 ? 4 - m_parkingFacing : m_parkingFacing);	// Port and starboard swap.
		}
		emit PlanChanged(false);
		update();
		return;
	}
	if(m_mode == StairMode)
	{
		emit AboutToChange();
		// The triangle clicked says which way the stairs climb.
		auto toggle = [this](int deck, int cx, int cy, int side, QString* why) -> bool {
			const int existing = m_plan->StairAt(deck, cx, cy);
			if(existing >= 0)
			{
				m_plan->stairs.removeAt(existing);
				return true;
			}
			PlanStair st;
			st.deck = deck;
			st.cx = cx;
			st.cy = cy;
			st.side = side;
			st.kind = m_stairKind;
			st.width = m_stairWidth;
			st.slope = m_stairSlope;
			if(!m_plan->StairFits(st, why))
				return false;
			m_plan->stairs << st;
			return true;
		};
		QString why;
		// The right button gives stairs or a ramp the kind, width and slope
		// picked, where it still fits.
		if(erase)
		{
			const int existing = m_plan->StairAt(t.deck, t.cx, t.cy);
			if(existing < 0)
			{
				Notice(t, "A right click on stairs or a ramp gives it the kind, width and slope picked.");
				return;
			}
			const PlanStair old = m_plan->stairs.at(existing);
			PlanStair st = old;
			st.kind = m_stairKind;
			st.width = m_stairWidth;
			st.slope = m_stairSlope;
			m_plan->stairs.removeAt(existing);
			if(!m_plan->StairFits(st, &why))
			{
				m_plan->stairs.insert(existing, old);
				Notice(t, why);
				return;
			}
			m_plan->stairs.insert(existing, st);
			emit PlanChanged(false);
			update();
			return;
		}
		const bool had = m_plan->StairAt(t.deck, t.cx, t.cy) >= 0;
		if(!toggle(t.deck, t.cx, t.cy, t.k, &why))
			Notice(t, why);
		else if(m_mirror)
		{
			const int my = m_plan->Depth() - 1 - t.cy;
			const int mside = t.k == TRI_N ? TRI_S : t.k == TRI_S ? TRI_N : t.k;
			if(my != t.cy && (m_plan->StairAt(t.deck, t.cx, my) >= 0) == had)
				toggle(t.deck, t.cx, my, mside, 0);
		}
		emit PlanChanged(false);
		update();
		return;
	}
	if(m_mode == WeaponMode && erase)
	{
		// The right button makes a weapon emitter fire for the station picked;
		// an emitter that fired for it before then fires for none.
		const int existing = m_plan->EmitterAt(t, true);
		if(existing < 0)
		{
			Notice(t, "A right click on a weapon emitter makes it fire for the fire control station picked.");
			return;
		}
		if(m_plan->StationOfBay(m_weaponBay) < 0)
		{
			Notice(t, "Pick a fire control station first. Place one on the Crew page (Stations, Fire control).");
			return;
		}
		emit AboutToChange();
		const int before = m_plan->EmitterOfBay(m_weaponBay);
		if(before >= 0 && before != existing)
			m_plan->emitters[before].bay = 0;
		m_plan->emitters[existing].bay = m_weaponBay;
		m_plan->emitters[existing].module = 0;
		emit PlanChanged(false);
		update();
		return;
	}
	if(m_mode == MarkingMode)
	{
		emit AboutToChange();
		auto toggle = [this](const TriRef& at) -> bool {
			// One marking per triangle: a click takes away a flag or a name.
			for(int marking = 1; marking <= 4; ++marking)
			{
				const int existing = m_plan->EmitterAt(at, false, marking);
				if(existing >= 0)
				{
					m_plan->emitters.removeAt(existing);
					return true;
				}
			}
			if(!m_plan->Hull(at))
				return false;
			PlanEmitter e;
			e.deck = at.deck;
			e.cx = at.cx;
			e.cy = at.cy;
			e.k = at.k;
			e.marking = m_marking;
			e.sizeFeet = m_markingFeet;
			m_plan->emitters << e;
			return true;
		};
		auto has = [this](const TriRef& at) {
			return m_plan->EmitterAt(at, false, 1) >= 0 || m_plan->EmitterAt(at, false, 2) >= 0;
		};
		const bool had = has(t);
		if(!toggle(t))
			Notice(t, "An empire flag or name goes on a hull triangle; it ends up on the nearest point of the hull.");
		else if(m_mirror)
		{
			const TriRef m = m_plan->Mirror(t);
			if(!(m == t) && has(m) == had)
				toggle(m);
		}
		emit PlanChanged(false);
		update();
		return;
	}
	if(m_mode == ContrailMode || m_mode == WeaponMode)
	{
		emit AboutToChange();
		const bool weapon = m_mode == WeaponMode;
		// A click on a contrail's ball is a click on the triangle it came from.
		if(!weapon)
		{
			const double reach = qMax(8.0, m_scale * m_plan->cellFeet * .3);
			for(const PlanEmitter& e : m_plan->emitters)
				if(!e.weapon && e.deck == m_deck)
				{
					const QPointF d = ToScreen(ContrailSpot(e)) - event->pos();
					if(d.x() * d.x() + d.y() * d.y() <= reach * reach)
					{
						t = TriRef(e.deck, e.cx, e.cy, e.k);
						break;
					}
				}
		}
		// A weapon emitter fires for a fire control station: the one picked,
		// or for its mirror image one that is free.
		QString why;
		auto freeBay = [this](const TriRef& at, int preferred) -> int {
			if(m_plan->StationOfBay(preferred) >= 0 && m_plan->EmitterOfBay(preferred) < 0)
				return preferred;
			// The station mirroring the one picked, then any free one.
			const int picked = m_plan->StationOfBay(m_weaponBay);
			if(picked >= 0)
			{
				const PlanStation& ps = m_plan->stations.at(picked);
				for(const PlanStation& st : m_plan->stations)
					if(st.type == "firecontrol" && st.bay > 0 && m_plan->EmitterOfBay(st.bay) < 0 && st.deck == ps.deck
							&& fabs(st.x - ps.x) < 1 && fabs(st.y - (m_plan->Depth() - ps.y)) < 1)
						return st.bay;
			}
			Q_UNUSED(at);
			for(const PlanStation& st : m_plan->stations)
				if(st.type == "firecontrol" && st.bay > 0 && m_plan->EmitterOfBay(st.bay) < 0)
					return st.bay;
			return 0;
		};
		auto toggle = [this, weapon, &why, &freeBay](const TriRef& at, bool mirrored) -> bool {
			const int existing = m_plan->EmitterAt(at, weapon);
			if(existing >= 0)
			{
				m_plan->emitters.removeAt(existing);
				return true;
			}
			if(!m_plan->Hull(at))
				return false;
			int bay = 0;
			if(weapon)
			{
				bay = mirrored ? freeBay(at, -1) : m_weaponBay;
				const int station = m_plan->StationOfBay(bay);
				if(station < 0)
				{
					why = m_plan->StationOfBay(m_weaponBay) >= 0 ? QString("Every fire control station has its emitter; "
							"the mirror image needs one more (Crew page, Stations, Fire control).")
							: QString("A weapon emitter fires for a fire control station: place one on the Crew page "
							"(Stations, Fire control), then pick it here.");
					return false;
				}
				const int taken = m_plan->EmitterOfBay(bay);
				if(taken >= 0)
				{
					why = QString("Weapon bay %1's station has its emitter already (deck %2). Pick another station, "
							"or right click an emitter to make it fire for this one.").arg(bay)
							.arg(m_plan->emitters.at(taken).deck + 1);
					return false;
				}
			}
			PlanEmitter e;
			e.deck = at.deck;
			e.cx = at.cx;
			e.cy = at.cy;
			e.k = at.k;
			e.weapon = weapon;
			e.sizeFeet = m_emitterFeet;
			e.bay = bay;
			m_plan->emitters << e;
			return true;
		};
		const bool had = m_plan->EmitterAt(t, weapon) >= 0;
		if(!toggle(t, false))
			Notice(t, why.isEmpty() ? QString("An emitter goes on a hull triangle.") : why);
		else if(m_mirror)
		{
			const TriRef m = m_plan->Mirror(t);
			if(!(m == t) && (m_plan->EmitterAt(m, weapon) >= 0) == had && !toggle(m, true) && !why.isEmpty())
				Notice(m, why);
		}
		emit PlanChanged(false);
		update();
		return;
	}
	if(m_mode == HatchMode)
	{
		const int deck = m_hatchFloor ? t.deck - 1 : t.deck;
		const int existing = m_plan->HatchAt(deck, t.cx, t.cy);
		if(erase)
		{
			// The right button gives a hatch, and the rest of its row, the
			// door texture and the open or closed start picked for doors.
			if(existing < 0)
				return;
			emit AboutToChange();
			const int row = m_plan->hatches.at(existing).row;
			for(PlanHatch& h : m_plan->hatches)
				if(h.deck == deck && (row ? h.row == row : (h.cx == t.cx && h.cy == t.cy)))
				{
					h.open = m_doorOpen;
					h.tex = m_doorTexture;
					h.way = m_hatchWay;
					h.ladderAt = m_hatchLadderAt;
					h.rampSide = m_hatchRampSide;
				}
			emit PlanChanged(false);
			update();
			return;
		}
		emit AboutToChange();
		m_hatchDrag = true;
		m_hatchMoved = false;
		m_hatchHadOne = existing >= 0;
		m_hatchDeck = deck;
		m_hatchX0 = m_hatchX1 = t.cx;
		m_hatchY0 = m_hatchY1 = t.cy;
		m_hatchRow = m_plan->NewHatchRow();
		m_hatchMirrorRow = m_hatchRow + 1;
		if(existing < 0 && !PlaceHatch(deck, t.cx, t.cy, m_hatchRow))
		{
			m_hatchDrag = false;
			Notice(t, m_hatchFloor ? "A door in the floor goes in a whole cell of a room: to the room under it, or out "
					"through the hull to the ground." : "A door in the ceiling goes in a whole cell of a room: to the room "
					"over it, or out through the hull onto the roof.");
		}
		emit PlanChanged(false);
		update();
		return;
	}
	if(m_mode == LadderMode)
	{
		emit AboutToChange();
		auto toggle = [this](int deck, int cx, int cy) -> bool {
			const int existing = m_plan->LadderAt(deck, cx, cy);
			if(existing >= 0)
			{
				m_plan->ladders.removeAt(existing);
				return true;
			}
			if(m_plan->CellRoom(deck, cx, cy) < 0 || m_plan->CellRoom(deck + 1, cx, cy) < 0)
				return false;
			PlanLadder l;
			l.deck = deck;
			l.cx = cx;
			l.cy = cy;
			m_plan->ladders << l;
			return true;
		};
		if(!toggle(t.deck, t.cx, t.cy))
			Notice(t, "A ladder goes up from a whole cell of room into a whole cell of room on the deck above.");
		else if(m_mirror)
		{
			const int my = m_plan->Depth() - 1 - t.cy;
			if(my != t.cy && (m_plan->LadderAt(t.deck, t.cx, my) >= 0) != (m_plan->LadderAt(t.deck, t.cx, t.cy) >= 0))
				toggle(t.deck, t.cx, my);
		}
		emit PlanChanged(false);
		update();
		return;
	}

	emit AboutToChange();
	m_drawing = true;
	m_erasing = erase;
	m_hullTouched = false;
	Apply(t, erase);
	m_lastTri = t;
	m_haveLast = true;
	update();
}

bool PlanView::PlaceHatch(int deck, int cx, int cy, int row)
{
	auto place = [this](int deck, int cx, int cy, int row) {
		const int existing = m_plan->HatchAt(deck, cx, cy);
		if(existing >= 0)
		{
			m_plan->hatches[existing].row = row;
			return true;
		}
		// A room in the cell on the deck in view (the one above or below may
		// be outside the hull: a door out through it).
		if(!m_plan->HatchFits(deck, cx, cy) || m_plan->CellRoom(m_hatchFloor ? deck + 1 : deck, cx, cy) < 0)
			return false;
		PlanHatch h;
		h.deck = deck;
		h.cx = cx;
		h.cy = cy;
		h.row = row;
		h.open = m_doorOpen;
		h.tex = m_doorTexture;
		h.way = m_hatchWay;
		h.ladderAt = m_hatchLadderAt;
		h.rampSide = m_hatchRampSide;
		m_plan->hatches << h;
		return true;
	};
	if(!place(deck, cx, cy, row))
		return false;
	if(m_mirror)
	{
		const int my = m_plan->Depth() - 1 - cy;
		if(my != cy)
			place(deck, cx, my, row == m_hatchRow ? m_hatchMirrorRow : row);
	}
	return true;
}

// The drag reaches cell (cx, cy): every cell of the rectangle from where it
// started that can take one gets a hatch of the drag's row, so they are one door.
void PlanView::DragHatch(int cx, int cy)
{
	if(cx == m_hatchX1 && cy == m_hatchY1 && !m_hatchMoved)
		return;
	m_hatchX1 = cx;
	m_hatchY1 = cy;
	m_hatchMoved = m_hatchMoved || cx != m_hatchX0 || cy != m_hatchY0;
	if(!m_hatchMoved)
		return;
	// Cells of this drag outside the rectangle now (the mouse went back) go.
	const int x0 = qMin(m_hatchX0, cx), x1 = qMax(m_hatchX0, cx), y0 = qMin(m_hatchY0, cy), y1 = qMax(m_hatchY0, cy);
	auto inside = [&](int x, int y) {
		if(x >= x0 && x <= x1 && y >= y0 && y <= y1)
			return true;
		const int my = m_plan->Depth() - 1 - y;
		return m_mirror && x >= x0 && x <= x1 && my >= y0 && my <= y1;
	};
	for(int i = m_plan->hatches.size() - 1; i >= 0; --i)
	{
		const PlanHatch& h = m_plan->hatches.at(i);
		if(h.deck == m_hatchDeck && (h.row == m_hatchRow || h.row == m_hatchMirrorRow) && !inside(h.cx, h.cy))
			m_plan->hatches.removeAt(i);
	}
	for(int y = y0; y <= y1; ++y)
		for(int x = x0; x <= x1; ++x)
			PlaceHatch(m_hatchDeck, x, y, m_hatchRow);
	emit PlanChanged(false);
	update();
}

bool PlanView::PlaceDoorInRow(int deck, int cx, int cy, int side)
{
	auto place = [this](int deck, int cx, int cy, int side, int row) {
		const int existing = m_plan->DoorAt(deck, cx, cy, side);
		if(existing >= 0)
		{
			m_plan->doors[existing].row = row;
			return true;
		}
		const TriRef a(deck, cx, cy, side);
		const TriRef b = m_plan->AcrossCellEdge(deck, cx, cy, side);
		if((m_plan->Room(a) < 0 && m_plan->Room(b) < 0) || m_plan->Room(a) == m_plan->Room(b))
			return false;
		if(BetweenRoomsOnly(m_doorKind) && (m_plan->Room(a) < 0 || m_plan->Room(b) < 0))
			return false;		// A window or a balcony goes between two rooms.
		PlanDoor d;
		d.deck = deck;
		d.cx = cx;
		d.cy = cy;
		d.side = side;
		d.row = row;
		d.tex = m_doorTexture;
		d.exit = m_doorExit;
		d.rampRun = m_doorRampRun;
		d.kind = m_doorKind;
		d.open = m_doorOpen && (m_doorKind.isEmpty() || m_doorKind == "shieldDoor");
		m_plan->doors << d;
		return true;
	};
	if(!place(deck, cx, cy, side, m_doorRow))
		return false;
	if(m_mirror)
	{
		const TriRef t(deck, cx, cy, side);
		const TriRef m = m_plan->Mirror(t);
		if(!(m == t))
			place(m.deck, m.cx, m.cy, m.k, m_doorMirrorRow);
	}
	return true;
}

// An edge (the cell edge or a diagonal) is an outer wall when there is a room
// on one side of it only, and no door on it.
bool PlanView::WindowOuter(const TriRef& a, int edge) const
{
	const TriRef b = m_plan->Across(a, edge);
	return (m_plan->Room(a) < 0) != (m_plan->Room(b) < 0)
			&& (edge != 0 || m_plan->DoorAt(a.deck, a.cx, a.cy, a.k) < 0);
}

// The edge of triangle t nearest the point, or, when that is not an outer
// wall, the cell's one outer wall if it has only one. False when neither.
bool PlanView::WindowEdgeAt(const QPointF& at, const TriRef& t, TriRef& w, int& we) const
{
	auto distance = [](const QPointF& p, const QPointF& a, const QPointF& b) {
		const QPointF ab = b - a;
		const double len2 = QPointF::dotProduct(ab, ab);
		const double u = len2 > 0 ? qBound(0.0, QPointF::dotProduct(p - a, ab) / len2, 1.0) : 0.0;
		const QPointF d = p - (a + ab * u);
		return sqrt(QPointF::dotProduct(d, d));
	};
	int edge = 0;
	double best = 1e30;
	for(int e = 0; e < 3; ++e)
	{
		QPointF p, q;
		m_plan->EdgeEnds(t, e, p, q);
		const double d = distance(at, p, q);
		if(d < best)
		{
			best = d;
			edge = e;
		}
	}
	w = t;
	we = edge;
	if(m_plan->WindowAt(t.deck, t.cx, t.cy, t.k, edge) >= 0 || WindowOuter(t, edge))
		return true;
	int found = 0;
	TriRef fw;
	int fe = 0;
	for(int k = 0; k < 4; ++k)
		for(int e = 0; e < 2; ++e)		// Edge 2 of a triangle is edge 1 of the one before it.
			if(WindowOuter(TriRef(t.deck, t.cx, t.cy, k), e))
			{
				fw = TriRef(t.deck, t.cx, t.cy, k);
				fe = e;
				++found;
			}
	if(found != 1)
		return false;
	w = fw;
	we = fe;
	return true;
}

// Puts a window in on an edge, or takes it out, as the drag does, and the
// same on the mirrored edge.
void PlanView::DragWindow(const TriRef& w, int we)
{
	auto apply = [this](const TriRef& a, int edge) {
		const int existing = m_plan->WindowAt(a.deck, a.cx, a.cy, a.k, edge);
		if(!m_windowAdding)
		{
			if(existing >= 0)
				m_plan->windows.removeAt(existing);
			return;
		}
		if(existing >= 0 || !WindowOuter(a, edge))
			return;
		PlanDoor nw;
		nw.deck = a.deck;
		nw.cx = a.cx;
		nw.cy = a.cy;
		nw.side = a.k;
		nw.edge = edge;
		nw.row = m_windowRow;
		nw.style = m_windowStyle;
		m_plan->windows << nw;
	};
	// Once for each drag: what a screen shows and what stands in its view.
	if(m_windowAdding && m_windowStyle == "screen" && m_plan->WindowAt(w.deck, w.cx, w.cy, w.k, we) < 0
			&& m_screenNoticeRow != m_windowRow)
	{
		m_screenNoticeRow = m_windowRow;
		Notice(w, "A screen: the room's wall is cut and the hull left whole. From inside the room looks out through "
				"the hull; from outside nothing shows. Anything between this wall and the hull that is drawn from "
				"inside (another room's floor or ceiling, a part of odd shape) stands in the view.");
	}
	apply(w, we);
	if(m_mirror)
	{
		const TriRef m = m_plan->Mirror(w);
		const int me = we == 0 ? 0 : 3 - we;		// Mirroring swaps the two diagonals.
		if(!(m == w && me == we))
			apply(m, me);
	}
}

// What the mouse is over with the window tool: the wall edge a click would
// put a window on (or take one from).
void PlanView::UpdateWindowHover(const QPoint& pos)
{
	m_winHoverEdge = -1;
	TriRef t, w;
	int we;
	if(!TriangleAt(pos, t) || !WindowEdgeAt(ToWorld(pos), t, w, we))
		return;
	m_winHoverTaking = m_plan->WindowAt(w.deck, w.cx, w.cy, w.k, we) >= 0;
	if(!m_winHoverTaking && !WindowOuter(w, we))
		return;
	m_winHoverTri = w;
	m_winHoverEdge = we;
}

// The windows a window on this edge would be one with, as the build joins
// them (planbuild.cpp, the window runs): windows end to end on one wall, when
// Join windows is on; along a zigzag wall one flat pane, when that is on too.
PlanView::WindowJoin PlanView::JoinedWindows(const TriRef& w, int we) const
{
	struct Edge { QPointF p, q; int room; bool hull, screen; };
	auto edgeOf = [this](const PlanDoor& d, bool newOne) {
		Edge e;
		const TriRef a(d.deck, d.cx, d.cy, d.side);
		m_plan->EdgeEnds(a, d.edge, e.p, e.q);
		const TriRef b = m_plan->Across(a, d.edge);
		e.room = m_plan->Room(a) >= 0 ? m_plan->Room(a) : m_plan->Room(b);
		e.hull = m_plan->WindowIsHull(d);
		e.screen = d.style == "screen";
		Q_UNUSED(newOne);
		return e;
	};
	PlanDoor mine;
	mine.deck = w.deck;
	mine.cx = w.cx;
	mine.cy = w.cy;
	mine.side = w.k;
	mine.edge = we;
	mine.style = m_windowStyle;
	const int existing = m_plan->WindowAt(w.deck, w.cx, w.cy, w.k, we);
	if(existing >= 0)
		mine = m_plan->windows.at(existing);
	const Edge first = edgeOf(mine, true);
	QList<Edge> chain;
	chain << first;
	WindowJoin join;
	join.from = first.p;
	join.to = first.q;
	if(m_plan->joinWindows)
	{
		QList<Edge> others;
		for(int i = 0; i < m_plan->windows.size(); ++i)
		{
			const PlanDoor& d = m_plan->windows.at(i);
			if(d.deck != w.deck || i == existing)
				continue;
			const Edge e = edgeOf(d, false);
			if(e.room == first.room && e.hull == first.hull && e.screen == first.screen)
				others << e;
		}
		auto close = [](const QPointF& a, const QPointF& b) { return (a - b).manhattanLength() < 1e-6; };
		auto cross = [](const QPointF& u, const QPointF& v) { return u.x() * v.y() - u.y() * v.x(); };
		const QPointF dir = first.q - first.p;
		bool grew = true;
		while(grew)
		{
			grew = false;
			for(int i = 0; i < others.size(); ++i)
			{
				const Edge& e = others[i];
				bool next = false;
				for(const Edge& r : chain)
					next = next || close(e.p, r.p) || close(e.p, r.q) || close(e.q, r.p) || close(e.q, r.q);
				if(!next)
					continue;
				const bool straight = fabs(cross(dir, e.q - e.p)) < 1e-6 && fabs(cross(dir, e.p - first.p)) < 1e-6;
				if(!straight && !m_plan->flatWindows)
					continue;
				if(!straight)
					join.zigzag = true;
				chain << others.takeAt(i);
				grew = true;
				break;
			}
		}
		// The ends of the run: the two points furthest apart.
		double best = -1;
		QList<QPointF> pts;
		for(const Edge& e : chain)
			pts << e.p << e.q;
		for(const QPointF& a : pts)
			for(const QPointF& b : pts)
			{
				const QPointF d = a - b;
				const double len = QPointF::dotProduct(d, d);
				if(len > best)
				{
					best = len;
					join.from = a;
					join.to = b;
				}
			}
	}
	join.count = chain.size();
	for(const Edge& e : chain)
	{
		const QPointF d = e.q - e.p;
		join.length += sqrt(QPointF::dotProduct(d, d));
	}
	const QPointF d = join.to - join.from;
	join.chord = sqrt(QPointF::dotProduct(d, d));
	return join;
}

void PlanView::mouseMoveEvent(QMouseEvent* event)
{
	if(m_panning)
	{
		m_offset += event->pos() - m_lastMouse;
		m_lastMouse = event->pos();
		update();
		return;
	}
	if(m_windowDrag)
	{
		TriRef t, w;
		int we;
		if(TriangleAt(event->pos(), t) && WindowEdgeAt(ToWorld(event->pos()), t, w, we))
		{
			const int before = m_plan->windows.size();
			DragWindow(w, we);
			if(m_plan->windows.size() != before)
			{
				emit PlanChanged(false);
				update();
			}
		}
		return;
	}
	if(m_hatchDrag)
	{
		TriRef under;
		if(TriangleAt(event->pos(), under))
			DragHatch(under.cx, under.cy);
		return;
	}
	if(m_doorDrag)
	{
		// Along the wall the door is on, however far the mouse strays from it.
		const QPointF world = ToWorld(event->pos());
		const bool xWall = m_doorStart.k == TRI_E || m_doorStart.k == TRI_W;
		int to = m_doorAlong;
		for(int i = 0; i < (xWall ? m_plan->Depth() : m_plan->Width()); ++i)
		{
			const QPointF c = xWall ? m_plan->CellCentre(m_doorStart.cx, i) : m_plan->CellCentre(i, m_doorStart.cy);
			const QPointF at = xWall ? m_plan->CellCentre(m_doorStart.cx, to) : m_plan->CellCentre(to, m_doorStart.cy);
			if(fabs((xWall ? c.y() : c.x()) - (xWall ? world.y() : world.x())) < fabs((xWall ? at.y() : at.x()) - (xWall ? world.y() : world.x())))
				to = i;
		}
		if(to != m_doorAlong || m_doorMoved)
		{
			m_doorMoved = true;
			for(int i = qMin(m_doorAlong, to); i <= qMax(m_doorAlong, to); ++i)
				PlaceDoorInRow(m_doorStart.deck, xWall ? m_doorStart.cx : i, xWall ? i : m_doorStart.cy, m_doorStart.k);
			emit PlanChanged(false);
			update();
		}
		return;
	}
	if(m_mode == DoorMode && m_buttonDoor >= 0)
	{
		QString why;
		const bool was = m_buttonHover;
		TriRef under;
		const bool onDoor = TriangleAt(event->pos(), under) && m_plan->DoorAt(under.deck, under.cx, under.cy, under.k) >= 0;
		m_buttonHover = !onDoor && ButtonSpot(ToWorld(event->pos()), m_buttonAt, m_buttonWallA, m_buttonWallB, &why);
		if(m_buttonHover || was)
			update();
		return;		// The hint about the buttons stays in the status bar.
	}
	if(m_mode == WindowMode)
	{
		UpdateWindowHover(event->pos());
		update();
	}
	if(IsParkingMode() || m_mode == AreaMode || m_mode == PropMode || m_mode == PieceMode || CrewMode())
	{
		m_hovering = true;
		m_hoverWorld = ToWorld(event->pos());
		if(m_pieceDrag)
		{
			PlanPiece probe;
			probe.kind = m_pieceKind;
			probe.shape = m_pieceShape;
			m_pieceB = PieceSnap(ToCells(m_hoverWorld), PiecePickOf(probe) == PickRect);
		}
		if(m_areaDrag)
			NearestCorner(m_hoverWorld, m_areaX1, m_areaY1, SiteBeyond());
		if(m_pathDrag)
			m_pathEnd = m_hoverWorld;
		setFocus();		// For R.
		update();
	}
	TriRef t;
	if(!TriangleAt(event->pos(), t))
	{
		emit Hover(QString());
		return;
	}
	if(!m_notice.isEmpty() && t == m_noticeTri)
		return;		// Keep saying why the last click did nothing.
	m_notice.clear();
	QString room = "no room";
	const int r = m_plan->Room(t);
	if(r >= 0 && r < m_plan->rooms.size())
		room = m_plan->rooms.at(r).label;
	emit Hover(QString("deck %1, cell %2,%3, %4 triangle - %5%6")
			.arg(t.deck + 1).arg(t.cx).arg(t.cy).arg(kSideNames[t.k])
			.arg(m_plan->Hull(t) ? "hull" : "outside").arg(m_plan->Hull(t) ? ", " + room : QString()));

	if(m_drawing && !(m_haveLast && t == m_lastTri))
	{
		Apply(t, m_erasing);
		m_lastTri = t;
		m_haveLast = true;
		update();
	}
}

void PlanView::mouseReleaseEvent(QMouseEvent*)
{
	m_windowDrag = false;
	if(m_hatchDrag)
	{
		m_hatchDrag = false;
		// A click on a hatch, not a drag from it, takes its whole row away
		// (the one door it is part of).
		if(m_hatchHadOne && !m_hatchMoved)
		{
			const int at = m_plan->HatchAt(m_hatchDeck, m_hatchX0, m_hatchY0);
			if(at >= 0)
			{
				const PlanHatch was = m_plan->hatches.at(at);
				for(int i = m_plan->hatches.size() - 1; i >= 0; --i)
				{
					const PlanHatch& h = m_plan->hatches.at(i);
					if(i == at || (was.row && h.deck == was.deck && h.row == was.row))
						m_plan->hatches.removeAt(i);
				}
				emit PlanChanged(false);
			}
		}
		update();
		return;
	}
	if(m_pieceDrag)
	{
		m_pieceDrag = false;
		PlanPiece pc;
		pc.deck = m_deck;
		pc.kind = m_pieceKind;
		pc.shape = m_pieceShape;
		pc.style = m_pieceStyle;
		pc.paint = m_piecePaint;
		pc.tint = m_pieceTint;
		if(IsPartKind(pc.kind))
		{
			pc.trim = m_pieceTrim;
			pc.lift = m_pieceLift;
			pc.lean = m_pieceLean;
			pc.base = m_pieceBase == "under" && pc.kind != "turret" ? QString() : m_pieceBase;
			if(pc.kind == "turret" && !m_plan->IsBuilding())
				pc.weapon = m_pieceWeapon;
		}
		pc.x = m_pieceA.x();
		pc.y = m_pieceA.y();
		const double length = QLineF(m_pieceA, m_pieceB).length();
		const PiecePick pick = PiecePickOf(pc);
		if(pick == PickRadius && length >= .4)
			pc.size = qMax(.5, qRound(length * 2) / 2.0);
		else if(pick == PickLine || pick == PickRect)
		{
			pc.x2 = m_pieceB.x();
			pc.y2 = m_pieceB.y();
		}
		const QString why = PieceProblem(*m_plan, pc);
		if(m_pieceA.x() < 0 || m_pieceA.y() < 0 || m_pieceA.x() > m_plan->Width() || m_pieceA.y() > m_plan->Depth())
			emit Hover("A piece goes on the grid.");
		else if(!why.isEmpty())
			emit Hover(QString("Not placed: %1. Drag %2.").arg(why).arg(pick == PickRect ? "from one corner to the other"
					: "from one end to the other"));
		else
		{
			emit AboutToChange();
			m_plan->pieces << PieceFilled(*m_plan, pc);
			// The other side too, when mirroring and off the middle line.
			const double mid = m_plan->Depth() / 2.0;
			if(m_mirror && qAbs((pc.y + (pick == PickLine || pick == PickRect ? pc.y2 : pc.y)) / 2 - mid) > .3)
			{
				PlanPiece twin = m_plan->pieces.last();
				twin.y = m_plan->Depth() - twin.y;
				twin.y2 = twin.y2 != 0 || pick == PickLine || pick == PickRect ? m_plan->Depth() - twin.y2 : 0;
				m_plan->pieces << twin;
			}
			if(m_plan->pieces.last().Works())
			{
				const QString gunners = AddMissingGunners(*m_plan);
				if(!gunners.isEmpty())
					emit Hover(gunners + " It can be moved on the Crew page.");
			}
			emit PlanChanged(false);
		}
		update();
		return;
	}
	if(m_areaDrag)
	{
		m_areaDrag = false;
		PlanArea a;
		a.deck = m_deck;
		a.cx0 = qMin(m_areaX0, m_areaX1);
		a.cx1 = qMax(m_areaX0, m_areaX1);
		a.cy0 = qMin(m_areaY0, m_areaY1);
		a.cy1 = qMax(m_areaY0, m_areaY1);
		a.kind = m_areaKind;
		if(a.kind == "site")
		{
			// One site, on every deck (kept on deck 1): a new one takes the
			// old one's place; a click on it without a drag takes it away.
			a.deck = 0;
			int old = -1;
			for(int i = 0; i < m_plan->areas.size() && old < 0; ++i)
				if(m_plan->areas.at(i).kind == "site")
					old = i;
			const bool drawnOne = a.cx1 > a.cx0 && a.cy1 > a.cy0;
			if(drawnOne || old >= 0)
			{
				const PlanArea& o = old >= 0 ? m_plan->areas.at(old) : a;
				const bool clickedOld = !drawnOne && m_areaX0 >= o.cx0 && m_areaX0 <= o.cx1 && m_areaY0 >= o.cy0
						&& m_areaY0 <= o.cy1;
				if(drawnOne || clickedOld)
				{
					emit AboutToChange();
					if(old >= 0)
						m_plan->areas.removeAt(old);
					if(drawnOne)
						m_plan->areas << a;
					emit PlanChanged(false);
				}
			}
		}
		else if(a.cx1 > a.cx0 && a.cy1 > a.cy0)
		{
			emit AboutToChange();
			m_plan->areas << a;
			emit PlanChanged(false);
		}
		update();
		return;
	}
	if(m_pathDrag)
	{
		m_pathDrag = false;
		TriRef end;
		const int room = m_plan->Room(m_pathStart);
		if(m_plan->TriAt(m_deck, m_pathEnd, end) && !(end == m_pathStart) && room >= 0 && m_plan->Room(end) == room)
		{
			emit AboutToChange();
			auto add = [this](const TriRef& a, const TriRef& b) {
				PlanPath path;
				path.deck = a.deck;
				path.ax = a.cx, path.ay = a.cy, path.ak = a.k;
				path.bx = b.cx, path.by = b.cy, path.bk = b.k;
				m_plan->paths << path;
			};
			add(m_pathStart, end);
			if(m_mirror)
			{
				const TriRef ma = m_plan->Mirror(m_pathStart), mb = m_plan->Mirror(end);
				const bool same = (ma == m_pathStart && mb == end) || (ma == end && mb == m_pathStart);
				if(!same && m_plan->Room(ma) >= 0 && m_plan->Room(ma) == m_plan->Room(mb))
					add(ma, mb);
			}
			emit PlanChanged(false);
		}
		update();
	}
	if(m_doorDrag)
	{
		m_doorDrag = false;
		// A door was put in: offer its buttons.
		if(!(m_doorHadOne && !m_doorMoved))
		{
			const int placed = m_plan->DoorAt(m_doorStart.deck, m_doorStart.cx, m_doorStart.cy, m_doorStart.k);
			if(placed >= 0 && m_plan->doors.at(placed).Passable())
			{
				if(OfferDecksUp(placed))
					emit PlanChanged(false);
				if(m_plan->doors.at(placed).HasLeaf())
					StartButtons(placed);
			}
		}
		// A click on a door, not a drag from it, takes it away; with another
		// of the three tools (door, window between rooms, balcony) it becomes
		// what that tool puts in, its whole row.
		const int clicked = m_doorHadOne && !m_doorMoved
				? m_plan->DoorAt(m_doorStart.deck, m_doorStart.cx, m_doorStart.cy, m_doorStart.k) : -1;
		if(clicked >= 0 && m_plan->doors.at(clicked).kind != m_doorKind)
		{
			const PlanDoor& was = m_plan->doors.at(clicked);
			if(BetweenRoomsOnly(m_doorKind))
			{
				// Windows and balconies only between two rooms.
				const TriRef b = m_plan->AcrossCellEdge(was.deck, was.cx, was.cy, was.side);
				if(!m_plan->Valid(b) || m_plan->Room(b) < 0 || m_plan->Room(TriRef(was.deck, was.cx, was.cy, was.side)) < 0)
				{
					Notice(m_doorStart, "A window or a balcony between rooms goes on the edge between two rooms; this "
							"door opens to the outside.");
					m_doorHadOne = false;
				}
			}
			if(m_doorHadOne)
			{
				QList<int> rows = ButtonRow(clicked);
				if(m_mirror)
				{
					const TriRef m = m_plan->Mirror(TriRef(was.deck, was.cx, was.cy, was.side));
					const int other = m_plan->DoorAt(m.deck, m.cx, m.cy, m.k);
					if(other >= 0)
						for(int i : ButtonRow(other))
							if(!rows.contains(i))
								rows << i;
				}
				for(int i : rows)
				{
					m_plan->doors[i].kind = m_doorKind;
					if(!m_doorKind.isEmpty() && m_doorKind != "shieldDoor")
						m_plan->doors[i].buttons.clear();
				}
				emit PlanChanged(false);
				update();
				m_doorHadOne = false;		// Not taken away below.
			}
			else
				m_doorHadOne = false;
		}
		if(m_doorHadOne && !m_doorMoved)
		{
			const TriRef t = m_doorStart;
			const int existing = m_plan->DoorAt(t.deck, t.cx, t.cy, t.k);
			if(existing >= 0)
				m_plan->doors.removeAt(existing);
			if(m_mirror)
			{
				const TriRef m = m_plan->Mirror(t);
				const int other = m_plan->DoorAt(m.deck, m.cx, m.cy, m.k);
				if(!(m == t) && other >= 0)
					m_plan->doors.removeAt(other);
			}
			emit PlanChanged(false);
			update();
		}
	}
	if(m_drawing)
		emit PlanChanged(m_hullTouched || m_mode == HullMode);
	m_drawing = false;
	m_panning = false;
	m_haveLast = false;
}

void PlanView::wheelEvent(QWheelEvent* event)
{
	const QPointF at = event->position();
	const QPointF before = ToWorld(at);
	const double factor = event->angleDelta().y() > 0 ? 1.15 : 1 / 1.15;
	m_scale = qBound(0.5, m_scale * factor, 200.0);
	const QPointF after = ToScreen(before);
	m_offset += at - after;
	update();
}

void PlanView::resizeEvent(QResizeEvent*)
{
	FitToWindow();
}

// The straight lines (PlanLine) that touch the deck shown: on it, a line
// along the grid corners; a slope as a dashed line, its end on this deck
// marked, with the deck number of its other end by the end that is not here.
// The corner of a line begun, and in LineMode the corner the mouse is at.
void PlanView::PaintLines(QPainter& p, double cellPixels)
{
	const QColor colour(80, 230, 255);
	for(const PlanLine& line : m_plan->lines)
	{
		const int lo = qMin(line.deck0, line.deck1), hi = qMax(line.deck0, line.deck1);
		if(m_deck < lo || m_deck > hi)
			continue;
		const QPointF a = ToScreen(m_plan->Corner(line.x0, line.y0)), b = ToScreen(m_plan->Corner(line.x1, line.y1));
		QColor c = colour;
		if(line.skip)
			c.setAlpha(110);
		p.setPen(QPen(c, qMax(2.0, cellPixels / 8), line.Slope() ? Qt::DashLine : Qt::SolidLine, Qt::RoundCap));
		p.drawLine(a, b);
		p.setBrush(c);
		const double r = qMax(3.0, cellPixels / 6);
		if(line.deck0 == m_deck)
			p.drawEllipse(a, r, r);
		if(line.deck1 == m_deck)
			p.drawEllipse(b, r, r);
		p.setBrush(Qt::NoBrush);
		if(line.Slope() && cellPixels > 10)
		{
			p.setPen(c);
			if(line.deck0 != m_deck)
				p.drawText(a + QPointF(r + 2, -r - 2), QString("deck %1").arg(line.deck0 + 1));
			if(line.deck1 != m_deck)
				p.drawText(b + QPointF(r + 2, -r - 2), QString("deck %1").arg(line.deck1 + 1));
		}
	}
	if(m_lineStarted)
	{
		const QPointF a = ToScreen(m_plan->Corner(m_lineX, m_lineY));
		const double r = qMax(4.0, cellPixels / 4);
		p.setPen(QPen(colour, 2));
		p.setBrush(Qt::NoBrush);
		p.drawEllipse(a, r, r);
		if(m_lineDeck != m_deck && cellPixels > 10)
			p.drawText(a + QPointF(r + 2, -r - 2), QString("deck %1").arg(m_lineDeck + 1));
	}
}

// A click in LineMode: the first corner of a line, or its other end (on this
// deck an upright edge, on another a slope). The right button takes away the
// line nearest the click that touches this deck (and its mirror image).
void PlanView::LineClick(const QPointF& world, bool erase)
{
	if(erase)
	{
		m_lineStarted = false;
		int best = -1;
		double bestDist = m_plan->cellFeet;
		for(int i = 0; i < m_plan->lines.size(); ++i)
		{
			const PlanLine& line = m_plan->lines.at(i);
			if(m_deck < qMin(line.deck0, line.deck1) || m_deck > qMax(line.deck0, line.deck1))
				continue;
			const QPointF a = m_plan->Corner(line.x0, line.y0), ab = m_plan->Corner(line.x1, line.y1) - a;
			const double len2 = QPointF::dotProduct(ab, ab);
			const double u = len2 > 0 ? qBound(0.0, QPointF::dotProduct(world - a, ab) / len2, 1.0) : 0.0;
			const QPointF d = world - (a + ab * u);
			const double dist = sqrt(QPointF::dotProduct(d, d));
			if(dist < bestDist)
			{
				bestDist = dist;
				best = i;
			}
		}
		if(best < 0)
		{
			update();
			return;
		}
		emit AboutToChange();
		const PlanLine gone = m_plan->lines.takeAt(best);
		if(m_mirror)
		{
			const int D = m_plan->Depth();
			for(int i = 0; i < m_plan->lines.size(); ++i)
			{
				const PlanLine& l = m_plan->lines.at(i);
				if(l.deck0 == gone.deck0 && l.deck1 == gone.deck1 && l.x0 == gone.x0 && l.x1 == gone.x1
						&& l.y0 == D - gone.y0 && l.y1 == D - gone.y1)
				{
					m_plan->lines.removeAt(i);
					break;
				}
			}
		}
		emit PlanChanged(true);
		update();
		return;
	}
	int ix, iy;
	NearestCorner(world, ix, iy);
	if(!m_lineStarted)
	{
		m_lineStarted = true;
		m_lineDeck = m_deck;
		m_lineX = ix;
		m_lineY = iy;
		emit Hover(QString("A straight line from here: click its other end, on this deck for a straight edge, or on "
						   "another deck for a slope from one to the other. Esc stops."));
		update();
		return;
	}
	m_lineStarted = false;
	if(ix == m_lineX && iy == m_lineY)
	{
		emit Hover(m_lineDeck == m_deck ? QString() : QString("A slope needs its ends at different places seen from above."));
		update();
		return;
	}
	emit AboutToChange();
	PlanLine line;
	line.deck0 = m_lineDeck;
	line.x0 = m_lineX;
	line.y0 = m_lineY;
	line.deck1 = m_deck;
	line.x1 = ix;
	line.y1 = iy;
	m_plan->lines << line;
	if(m_mirror)
	{
		PlanLine mirrored = line;
		mirrored.y0 = m_plan->Depth() - line.y0;
		mirrored.y1 = m_plan->Depth() - line.y1;
		if(mirrored.y0 != line.y0 || mirrored.y1 != line.y1)
			m_plan->lines << mirrored;
	}
	emit Hover(QString());
	emit PlanChanged(true);
	update();
}

void PlanView::NearestCorner(const QPointF& world, int& ix, int& iy, int beyond) const
{
	const QPointF origin = m_plan->Corner(0, 0);
	ix = qBound(-beyond, qRound((world.x() - origin.x()) / m_plan->cellFeet), m_plan->Width() + beyond);
	iy = qBound(-beyond, qRound((world.y() - origin.y()) / m_plan->cellFeet), m_plan->Depth() + beyond);
}

int PlanView::SiteBeyond() const
{
	if(m_areaKind != "site" || !m_plan || m_plan->cellFeet <= 0)
		return 0;
	// The skin, and the ramps down from hull doors (about 10 ft out).
	return int(std::ceil((m_plan->skinFeet + 12.0) / m_plan->cellFeet)) + 1;
}

void PlanView::SetHullTris(const AuScTriList& tris)
{
	m_hullTris = tris;
	++m_hullCount;
	m_contrailSpots.clear();
	update();
}

QPointF PlanView::ContrailSpot(const PlanEmitter& e) const
{
	const qint64 key = ((qint64(e.deck) * m_plan->Depth() + e.cy) * m_plan->Width() + e.cx) * 4 + e.k;
	QHash<qint64, QPointF>::const_iterator it = m_contrailSpots.constFind(key);
	if(it != m_contrailSpots.constEnd())
		return it.value();
	QPointF spot = m_plan->TriCentre(TriRef(e.deck, e.cx, e.cy, e.k));
	AuPoint at;
	if(ContrailEmitterAt(*m_plan, m_hullTris, e, at))
		spot = QPointF(at.x, at.y);
	m_contrailSpots.insert(key, spot);
	return spot;
}

void PlanView::keyPressEvent(QKeyEvent* event)
{
	if(event->key() == Qt::Key_Escape && m_buttonDoor >= 0)
	{
		StopButtons();
		return;
	}
	if(event->key() == Qt::Key_Escape && m_lineStarted)
	{
		m_lineStarted = false;
		emit Hover(QString());
		update();
		return;
	}
	if(event->key() == Qt::Key_R && (m_mode == StationMode || m_mode == BerthMode))
	{
		// Shift+R turns the other way.
		m_itemYaw += (event->modifiers() & Qt::ShiftModifier) ? -45 : 45;
		m_itemYaw = fmod(m_itemYaw + 360.0, 360.0);
		if(m_itemYaw > 180)
			m_itemYaw -= 360;
		update();
		return;
	}
	if(event->key() == Qt::Key_R && IsParkingMode())
	{
		// A quarter turn anticlockwise, seen from above; with Shift clockwise.
		m_parkingFacing = (m_parkingFacing + (event->modifiers() & Qt::ShiftModifier ? 3 : 1)) % 4;
		update();
		return;
	}
	QWidget::keyPressEvent(event);
}

void PlanView::leaveEvent(QEvent* event)
{
	m_hovering = false;
	m_winHoverEdge = -1;
	update();
	QWidget::leaveEvent(event);
}

//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
// The Crew step: stations, berths, transporter pads and walk paths by hand.
//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|

QPointF PlanView::ToCells(const QPointF& world) const
{
	return (world - m_plan->Corner(0, 0)) / m_plan->cellFeet;
}

QPolygonF PlanView::ItemOutline(int kind, const QPointF& world, double yawDegrees, const QString& seat) const
{
	// Across and along the facing, in feet: a swivel chair about 1 m wide,
	// 0.6 m behind its middle and 1.1 m in front (the console); an
	// integrated desk 4 ft wide, 3.4 ft deep in front and 1.2 ft behind plus
	// the seat; a berth about 1 by 2 m; a pad 3 ft square.
	double halfAcross = 1.64, behind = 1.97, ahead = 3.61;
	const bool desk = seat == "desk" || (seat.isEmpty() && IsDeskBridgeStyle(m_plan->StationStyle()));
	if(kind == 0 && desk)
	{
		halfAcross = 2.0;
		behind = 1.2 + 2.0;
		ahead = 3.4;
	}
	else if(kind == 1)
	{
		halfAcross = 1.65;
		behind = ahead = 3.3;
	}
	else if(kind == 2)
		halfAcross = behind = ahead = 1.5;
	else if(kind == 3)
		halfAcross = behind = ahead = m_holo.size / 2;
	const double a = yawDegrees * M_PI / 180.0;
	const QPointF f(cos(a), sin(a)), side(-sin(a), cos(a));
	QPolygonF out;
	out << world - f * behind - side * halfAcross << world + f * ahead - side * halfAcross
		<< world + f * ahead + side * halfAcross << world - f * behind + side * halfAcross;
	return out;
}

double PlanView::HoloMost(const QPointF& world) const
{
	const QPointF cell = (world - m_plan->Corner(0, 0)) / m_plan->cellFeet;
	return m_plan->HoloMostFeet(m_deck, m_holo.place, cell.x(), cell.y());
}

int PlanView::OutlineRoom(int deck, const QPolygonF& outline) const
{
	// The corners, the middles of the sides and the middle all in one room.
	QList<QPointF> points;
	QPointF mid;
	for(int i = 0; i < outline.size(); ++i)
	{
		const QPointF a = outline.at(i), b = outline.at((i + 1) % outline.size());
		const QPointF in = (outline.boundingRect().center() - a) * 0.02;		// Just inside, not on a wall.
		points << a + in << (a + b) / 2.0 + ((outline.boundingRect().center() - (a + b) / 2.0) * 0.02);
		mid += a;
	}
	points << mid / outline.size();
	int room = -2;
	for(const QPointF& w : points)
	{
		const QPointF c = ToCells(w);
		const int r = m_plan->RoomAtPoint(deck, c.x(), c.y());
		if(r < 0 || (room != -2 && r != room))
			return -1;
		room = r;
	}
	return room < 0 ? -1 : room;
}

int PlanView::CrewItemAt(const QPointF& world) const
{
	const QPointF c = ToCells(world);
	const double reach = 2.0 / m_plan->cellFeet;	// 2 ft.
	auto closeTo = [&](int deck, double x, double y) {
		return deck == m_deck && std::hypot(x - c.x(), y - c.y()) <= reach;
	};
	if(m_mode == StationMode)
	{
		for(int i = 0; i < m_plan->stations.size(); ++i)
			if(closeTo(m_plan->stations.at(i).deck, m_plan->stations.at(i).x, m_plan->stations.at(i).y))
				return i;
	}
	else if(m_mode == BerthMode)
	{
		for(int i = 0; i < m_plan->berths.size(); ++i)
			if(closeTo(m_plan->berths.at(i).deck, m_plan->berths.at(i).x, m_plan->berths.at(i).y))
				return i;
	}
	else if(m_mode == PadMode)
	{
		for(int i = 0; i < m_plan->pads.size(); ++i)
			if(closeTo(m_plan->pads.at(i).deck, m_plan->pads.at(i).x, m_plan->pads.at(i).y))
				return i;
	}
	else if(m_mode == HoloMode)
	{
		for(int i = 0; i < m_plan->holos.size(); ++i)
		{
			const PlanHolo& h = m_plan->holos.at(i);
			const double half = h.size / 2 / m_plan->cellFeet;
			if(h.deck == m_deck && fabs(h.x - c.x()) <= half && fabs(h.y - c.y()) <= half)
				return i;
		}
	}
	return -1;
}

int PlanView::PathAt(const QPointF& world) const
{
	const double reach = qMax(0.8, 6.0 / m_scale);		// Feet, at least a few pixels.
	for(int i = 0; i < m_plan->paths.size(); ++i)
	{
		const PlanPath& path = m_plan->paths.at(i);
		if(path.deck != m_deck)
			continue;
		const QPointF a = m_plan->TriCentre(TriRef(path.deck, path.ax, path.ay, path.ak));
		const QPointF b = m_plan->TriCentre(TriRef(path.deck, path.bx, path.by, path.bk));
		const QPointF ab = b - a;
		const double len2 = QPointF::dotProduct(ab, ab);
		const double t = len2 > 0 ? qBound(0.0, QPointF::dotProduct(world - a, ab) / len2, 1.0) : 0.0;
		const QPointF d = world - (a + ab * t);
		if(std::hypot(d.x(), d.y()) <= reach)
			return i;
	}
	return -1;
}

void PlanView::CrewClick(const QPointF& world, const TriRef& t, bool erase)
{
	if(m_mode == PathMode)
	{
		const int existing = PathAt(world);
		if(existing >= 0 || erase)
		{
			if(existing < 0)
				return;
			emit AboutToChange();
			const PlanPath was = m_plan->paths.at(existing);
			m_plan->paths.removeAt(existing);
			if(m_mirror)
			{
				// Its mirror image, if there is one.
				const TriRef ma = m_plan->Mirror(TriRef(was.deck, was.ax, was.ay, was.ak));
				const TriRef mb = m_plan->Mirror(TriRef(was.deck, was.bx, was.by, was.bk));
				for(int i = 0; i < m_plan->paths.size(); ++i)
				{
					const PlanPath& o = m_plan->paths.at(i);
					const TriRef oa(o.deck, o.ax, o.ay, o.ak), ob(o.deck, o.bx, o.by, o.bk);
					if((oa == ma && ob == mb) || (oa == mb && ob == ma))
					{
						m_plan->paths.removeAt(i);
						break;
					}
				}
			}
			emit PlanChanged(false);
			update();
			return;
		}
		if(m_plan->Room(t) < 0)
		{
			Notice(t, "A walk path runs on the floor of a room: start it in a room.");
			return;
		}
		m_pathDrag = true;
		m_pathStart = t;
		m_pathEnd = world;
		update();
		return;
	}

	const QPointF c = ToCells(world);
	const int existing = CrewItemAt(world);
	if(existing >= 0 || erase)
	{
		if(existing < 0)
			return;
		emit AboutToChange();
		// The item and its mirror image.
		double x = 0, y = 0;
		auto take = [&](double mx, double my) {
			const QPointF w = m_plan->CellPointToWorld(mx, my);
			const int i = CrewItemAt(w);
			if(i < 0)
				return;
			if(m_mode == StationMode)
				m_plan->stations.removeAt(i);
			else if(m_mode == BerthMode)
				m_plan->berths.removeAt(i);
			else if(m_mode == HoloMode)
				m_plan->holos.removeAt(i);
			else
				m_plan->pads.removeAt(i);
		};
		if(m_mode == StationMode)
			x = m_plan->stations.at(existing).x, y = m_plan->stations.at(existing).y;
		else if(m_mode == BerthMode)
			x = m_plan->berths.at(existing).x, y = m_plan->berths.at(existing).y;
		else if(m_mode == HoloMode)
			x = m_plan->holos.at(existing).x, y = m_plan->holos.at(existing).y;
		else
			x = m_plan->pads.at(existing).x, y = m_plan->pads.at(existing).y;
		take(x, y);
		if(m_mirror && fabs(m_plan->Depth() - 2 * y) > 0.2)
			take(x, m_plan->Depth() - y);
		m_plan->TidyWeaponBays();	// Its emitter fires for no station now.
		emit PlanChanged(false);
		update();
		return;
	}

	// Snap to half a foot.
	const QPointF snapped(qRound(world.x() * 2) / 2.0, qRound(world.y() * 2) / 2.0);
	const int kind = m_mode == StationMode ? 0 : m_mode == BerthMode ? 1 : m_mode == PadMode ? 2 : 3;
	if(kind == 3 && HoloMost(snapped) + 1e-6 < m_holo.size)
	{
		const double most = floor(qMax(0.0, HoloMost(snapped)) * 2) / 2;
		Notice(t, most < TriPlan::kHoloLeastFeet ? QString("The ceiling of this deck is too low for a hologram %1.")
						.arg(m_holo.place == "table" ? "on a table" : "here")
				: QString("The hologram is a ball as wide as its table or pad, and this deck's ceiling leaves room for %1 ft at most.").arg(most));
		return;
	}
	const QPolygonF outline = ItemOutline(kind, snapped, kind == 3 ? 0 : m_itemYaw, m_stationSeat);
	if(OutlineRoom(m_deck, outline) < 0)
	{
		Notice(t, kind == 0 ? "A station and its seat have to stand on the floor of one room. Press R to turn it, or click "
						"further from the walls."
				: kind == 1 ? "A berth has to lie on the floor of one room. Press R to turn it, or click further from the walls."
				: kind == 2 ? "A transporter pad (3 ft square) has to lie on the floor of one room."
				: "A hologram table or pad has to stand on the floor of one room: click further from the walls or make it smaller.");
		return;
	}
	emit AboutToChange();
	const QPointF at = ToCells(snapped);
	auto add = [&](double x, double y, double yaw) {
		if(kind == 0)
		{
			PlanStation st;
			st.deck = m_deck;
			st.x = x;
			st.y = y;
			st.yaw = yaw;
			st.type = m_stationType;
			st.seat = m_stationSeat;
			st.module = m_stationType == "firecontrol" || m_stationType == "engineer" ? m_stationModule : 0;
			st.bay = m_stationType == "firecontrol" ? m_plan->NextWeaponBay() : 0;
			m_plan->stations << st;
		}
		else if(kind == 1)
		{
			PlanBerth b;
			b.deck = m_deck;
			b.x = x;
			b.y = y;
			b.yaw = yaw;
			b.kind = m_berthKind;
			m_plan->berths << b;
		}
		else if(kind == 3)
		{
			PlanHolo h = m_holo;
			h.deck = m_deck;
			h.x = x;
			h.y = y;
			m_plan->holos << h;
		}
		else
		{
			PlanPad pad;
			pad.deck = m_deck;
			pad.x = x;
			pad.y = y;
			m_plan->pads << pad;
		}
	};
	add(at.x(), at.y(), m_itemYaw);
	if(m_mirror && fabs(m_plan->Depth() - 2 * at.y()) > 0.2)
	{
		const double my = m_plan->Depth() - at.y();
		const QPointF mw = m_plan->CellPointToWorld(at.x(), my);
		// (A hologram that its own mirror image would touch stays one.)
		const bool apart = kind != 3 || fabs(m_plan->Depth() - 2 * at.y()) * m_plan->cellFeet > m_holo.size + 1;
		if(apart && CrewItemAt(mw) < 0 && OutlineRoom(m_deck, ItemOutline(kind, mw, kind == 3 ? 0 : -m_itemYaw, m_stationSeat)) >= 0)
			add(at.x(), my, -m_itemYaw);
	}
	(void)c;
	emit PlanChanged(false);
	update();
}

void PlanView::PaintCrew(QPainter& p, double cellPixels)
{
	const double pen = qMax(1.5, cellPixels / 12);
	auto drawOutline = [&](const QPolygonF& outline, double yaw, const QColor& colour, bool skipped, const QString& label,
			bool station = false) {
		QColor c = skipped ? QColor(120, 120, 120) : colour;
		QPolygonF screen;
		for(const QPointF& w : outline)
			screen << ToScreen(w);
		p.setPen(QPen(c, pen, skipped ? Qt::DashLine : Qt::SolidLine));
		QColor fill = c;
		fill.setAlpha(50);
		p.setBrush(fill);
		p.drawPolygon(screen);
		p.setBrush(Qt::NoBrush);
		const QPointF centre = (outline.at(0) + outline.at(2)) / 2.0;
		const double a = yaw * M_PI / 180.0;
		const QPointF f(cos(a), sin(a));
		if(station)
		{
			// The desk or console in front, solid, with its screen as a thick
			// bright edge; the seat behind as a circle; so which way it faces
			// shows at a glance (the user placed one the wrong way round).
			const QPointF front0 = outline.at(1), front1 = outline.at(2);
			const QPointF back = f * 1.1;
			QPolygonF deskShape;
			deskShape << ToScreen(front0 - back) << ToScreen(front0) << ToScreen(front1) << ToScreen(front1 - back);
			QColor solid = c;
			solid.setAlpha(150);
			p.setPen(Qt::NoPen);
			p.setBrush(solid);
			p.drawPolygon(deskShape);
			p.setPen(QPen(c.lighter(150), pen * 2.2, Qt::SolidLine, Qt::FlatCap));
			p.drawLine(ToScreen(front0), ToScreen(front1));
			const QPointF seat = (outline.at(0) + outline.at(3)) / 2.0 + f * 1.0;
			const double r = (ToScreen(seat + QPointF(.75, 0)) - ToScreen(seat)).manhattanLength();
			p.setPen(QPen(c, pen));
			p.setBrush(Qt::NoBrush);
			p.drawEllipse(ToScreen(seat), r, r);
		}
		// An arrow the way it faces, with a head.
		const QPointF from = station ? (outline.at(0) + outline.at(3)) / 2.0 + f * 1.0 : centre;
		const QPointF tip = from + f * (station ? 2.6 : 2.5);
		p.setPen(QPen(c, pen, Qt::SolidLine, Qt::RoundCap));
		p.drawLine(ToScreen(from), ToScreen(tip));
		const QPointF side(-f.y(), f.x());
		QPolygonF head;
		head << ToScreen(tip + f * .5) << ToScreen(tip - f * .3 + side * .55) << ToScreen(tip - f * .3 - side * .55);
		p.setBrush(c);
		p.drawPolygon(head);
		p.setBrush(Qt::NoBrush);
		if(!label.isEmpty() && cellPixels > 18)
		{
			p.setPen(c.lighter(140));
			// Under the outline, clear of the desk and its arrow.
			const QRectF box = screen.boundingRect();
			p.drawText(QRectF(box.center().x() - 80, box.bottom() + 2, 160, 18), Qt::AlignHCenter | Qt::AlignTop | Qt::TextDontClip, label);
		}
	};
	for(const PlanStation& st : m_plan->stations)
		if(st.deck == m_deck)
			drawOutline(ItemOutline(0, m_plan->CellPointToWorld(st.x, st.y), st.yaw, st.seat), st.yaw, QColor(120, 200, 255), st.skip,
					st.type + (st.bay > 0 ? QString(" %1").arg(st.bay) : QString())
					+ (st.seat.isEmpty() ? QString() : " (" + st.seat + ")"), true);
	for(const PlanBerth& b : m_plan->berths)
		if(b.deck == m_deck)
			drawOutline(ItemOutline(1, m_plan->CellPointToWorld(b.x, b.y), b.yaw, QString()), b.yaw, QColor(230, 180, 255), b.skip,
					b.kind + " berth");
	for(const PlanPad& pad : m_plan->pads)
		if(pad.deck == m_deck)
		{
			const QPointF w = m_plan->CellPointToWorld(pad.x, pad.y);
			const QColor c = pad.skip ? QColor(120, 120, 120) : QColor(255, 220, 120);
			const QRectF r = QRectF(ToScreen(w - QPointF(1.5, 1.5)), ToScreen(w + QPointF(1.5, 1.5))).normalized();
			p.setPen(QPen(c, pen, pad.skip ? Qt::DashLine : Qt::SolidLine));
			p.drawRect(r);
			p.drawEllipse(r.adjusted(r.width() * .15, r.height() * .15, -r.width() * .15, -r.height() * .15));
		}
	auto drawHolo = [&](const PlanHolo& h, const QPointF& w, const QColor& c, bool words) {
		const QPointF half(h.size / 2, h.size / 2);
		const QRectF r = QRectF(ToScreen(w - half), ToScreen(w + half)).normalized();
		QColor fill = c;
		fill.setAlpha(h.place == "table" ? 90 : 35);
		p.setPen(QPen(c, pen, h.skip ? Qt::DashLine : Qt::SolidLine));
		p.setBrush(fill);
		p.drawRect(r);
		p.setBrush(Qt::NoBrush);
		p.drawEllipse(r.adjusted(pen, pen, -pen, -pen));
		if(words && cellPixels > 18)
			p.drawText(QRectF(r.center().x() - 80, r.bottom() + 2, 160, 18), Qt::AlignHCenter | Qt::AlignTop | Qt::TextDontClip,
					h.place != "floating" ? QString(h.Shows())
					: QString("%1, %2 ft (%3 m) up").arg(h.Shows()).arg(m_plan->HoloLiftFeet(h, h.size), 0, 'f', 1)
							.arg(m_plan->HoloLiftFeet(h, h.size) * .3048, 0, 'f', 1));
	};
	for(const PlanHolo& h : m_plan->holos)
		if(h.deck == m_deck)
			drawHolo(h, m_plan->CellPointToWorld(h.x, h.y), h.skip ? QColor(120, 120, 120) : QColor(90, 230, 190), true);
	for(const PlanPath& path : m_plan->paths)
		if(path.deck == m_deck)
		{
			const QColor c = path.skip ? QColor(120, 120, 120) : QColor(90, 230, 120);
			p.setPen(QPen(c, pen, path.skip ? Qt::DotLine : Qt::SolidLine, Qt::RoundCap));
			const QPointF a = ToScreen(m_plan->TriCentre(TriRef(path.deck, path.ax, path.ay, path.ak)));
			const QPointF b = ToScreen(m_plan->TriCentre(TriRef(path.deck, path.bx, path.by, path.bk)));
			p.drawLine(a, b);
			p.setBrush(c);
			p.drawEllipse(a, pen * 1.5, pen * 1.5);
			p.drawEllipse(b, pen * 1.5, pen * 1.5);
			p.setBrush(Qt::NoBrush);
		}

	if(!CrewMode() || !m_hovering)
		return;
	if(m_mode == PathMode)
	{
		if(m_pathDrag)
		{
			TriRef end;
			const bool haveEnd = m_plan->TriAt(m_deck, m_pathEnd, end);
			const bool ok = haveEnd && !(end == m_pathStart) && m_plan->Room(end) >= 0 && m_plan->Room(end) == m_plan->Room(m_pathStart);
			const QPointF a = ToScreen(m_plan->TriCentre(m_pathStart));
			const QPointF b = ToScreen(haveEnd ? m_plan->TriCentre(end) : m_pathEnd);
			p.setPen(QPen(ok ? QColor(90, 230, 120) : QColor(255, 90, 90), pen, Qt::DashLine, Qt::RoundCap));
			p.drawLine(a, b);
			p.drawText(QRectF(b.x() - 200, b.y() + 6, 400, 20), Qt::AlignHCenter | Qt::AlignTop,
					ok ? "let go to put the path in" : "a path stays in one room");
		}
		else
		{
			const QPointF s = ToScreen(m_hoverWorld);
			const bool on = PathAt(m_hoverWorld) >= 0;
			p.setPen(on ? QColor(255, 160, 60) : QColor(200, 205, 215));
			p.drawText(QRectF(s.x() - 200, s.y() + 14, 400, 20), Qt::AlignHCenter | Qt::AlignTop,
					on ? "click takes this path away" : "drag from one triangle to another of the same room");
		}
		return;
	}
	const int kind = m_mode == StationMode ? 0 : m_mode == BerthMode ? 1 : m_mode == PadMode ? 2 : 3;
	const bool taken = CrewItemAt(m_hoverWorld) >= 0;
	const QPointF snapped(qRound(m_hoverWorld.x() * 2) / 2.0, qRound(m_hoverWorld.y() * 2) / 2.0);
	const QPolygonF outline = ItemOutline(kind, snapped, kind == 3 ? 0 : m_itemYaw, m_stationSeat);
	const bool low = kind == 3 && HoloMost(snapped) + 1e-6 < m_holo.size;
	const bool fits = OutlineRoom(m_deck, outline) >= 0 && !low;
	const QColor colour = taken ? QColor(255, 160, 60) : fits ? QColor(90, 230, 120) : QColor(255, 90, 90);
	if(!taken && kind == 3)
		drawHolo(m_holo, snapped, colour, false);
	else if(!taken)
		drawOutline(outline, m_itemYaw, colour, false, QString(), kind == 0);
	// Which way it faces, in words: a plan heading turns from fore towards port.
	QString facing;
	if(kind < 2)
	{
		static const char* names[] = { "fore", "fore-port", "port", "aft-port", "aft", "aft-starboard", "starboard", "fore-starboard" };
		double yaw = fmod(m_itemYaw, 360.0);
		if(yaw < 0)
			yaw += 360.0;
		facing = QString(kind == 0 ? ", faces %1" : ", points %1").arg(names[int(floor(yaw / 45.0 + .5)) % 8]);
	}
	const QPointF s = ToScreen(snapped);
	p.setPen(colour);
	p.drawText(QRectF(s.x() - 250, s.y() + cellPixels * .6 + 8, 500, 20), Qt::AlignHCenter | Qt::AlignTop,
			taken ? "click takes this away" : fits ? (kind >= 2 ? "click to place" : "click to place" + facing + ", R turns it")
			: low ? QString("too big for this deck's ceiling") : "does not fit in one room" + QString(kind >= 2 ? "" : facing + ", R turns it"));
}

//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
// Building mode: ground areas and props.

int PlanView::AreaAt(const QPointF& world) const
{
	if(!m_plan)
		return -1;
	const QPointF c = ToCells(world);
	// The site (on every deck) only when nothing else is there.
	int site = -1;
	for(int i = m_plan->areas.size() - 1; i >= 0; --i)
	{
		const PlanArea& a = m_plan->areas.at(i);
		const bool isSite = a.kind == "site";
		if((a.deck == m_deck || isSite) && c.x() >= a.cx0 && c.x() <= a.cx1 && c.y() >= a.cy0 && c.y() <= a.cy1)
		{
			if(!isSite)
				return i;
			site = i;
		}
	}
	return site;
}

int PlanView::PropAt(const QPointF& world) const
{
	if(!m_plan)
		return -1;
	const QPointF c = ToCells(world);
	int best = -1;
	double bestD = .6;
	for(int i = 0; i < m_plan->props.size(); ++i)
	{
		const PlanProp& pr = m_plan->props.at(i);
		if(pr.deck != m_deck)
			continue;
		const double d = QLineF(c, QPointF(pr.x, pr.y)).length();
		if(d < bestD)
		{
			bestD = d;
			best = i;
		}
	}
	return best;
}


//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
// Building pieces (#24).

QPointF PlanView::PieceSnap(const QPointF& cells, bool wholeCells) const
{
	const double step = wholeCells ? 1.0 : .5;
	return QPointF(qRound(cells.x() / step) * step, qRound(cells.y() / step) * step);
}

// The piece whose point, end or corner (or middle) is near the cell point
// 'c', the last one placed first.
int PlanView::PieceAt(const QPointF& c) const
{
	if(!m_plan)
		return -1;
	for(int i = m_plan->pieces.size() - 1; i >= 0; --i)
	{
		const PlanPiece& pc = m_plan->pieces.at(i);
		if(pc.deck != m_deck)
			continue;
		QList<QPointF> handles;
		handles << QPointF(pc.x, pc.y);
		const PiecePick pick = PiecePickOf(pc);
		if(pick == PickLine || pick == PickRect)
			handles << QPointF(pc.x2, pc.y2) << QPointF((pc.x + pc.x2) / 2, (pc.y + pc.y2) / 2);
		if(pick == PickRect)
			handles << QPointF(pc.x, pc.y2) << QPointF(pc.x2, pc.y);
		for(const QPointF& h : handles)
			if(QLineF(c, h).length() < .6)
				return i;
	}
	return -1;
}

// All that can stand in a turret's way, as text: the fields are found again
// only when it changes.
static QString FieldsKey(const TriPlan& plan, int hull)
{
	QString key = QString("%1 %2 %3 %4;").arg(hull).arg(plan.Decks()).arg(plan.deckFeet).arg(plan.cellFeet);
	for(const PlanPiece& p : plan.pieces)
		key += QString("%1,%2,%3,%4,%5,%6,%7,%8,%9,").arg(p.kind, p.shape, p.style, p.base, p.weapon).arg(p.skip).arg(p.deck).arg(p.x).arg(p.y)
				+ QString("%1,%2,%3,%4,%5,%6,%7,%8;").arg(p.x2).arg(p.y2).arg(p.size).arg(p.height).arg(p.lift).arg(p.lean).arg(p.thick).arg(p.spacing);
	return key;
}

const QList<TurretField>& PlanView::Fields()
{
	const QString key = m_plan ? FieldsKey(*m_plan, m_hullCount) : QString();
	if(key != m_fieldsOf)
	{
		m_fieldsOf = key;
		m_fields = m_plan && !m_hullTris.isEmpty() ? TurretFields(*m_plan, m_hullTris) : QList<TurretField>();
	}
	return m_fields;
}

// The ways a turret can fire as a disc: its middle is straight up (straight
// down for one that hangs), the white ring is level, the edge the other way;
// green it can fire, red the ship is in the way.
void PlanView::PaintField(QPainter& p, const TurretField& f, const QPointF& at)
{
	const double R = qMax(56.0, f.size * m_scale * 3.2), step = R / TurretField::High;
	p.save();
	p.setRenderHint(QPainter::Antialiasing, true);
	p.setPen(Qt::NoPen);
	for(int h = 0; h < TurretField::High; ++h)
	{
		const int ring = f.under ? h : TurretField::High - 1 - h;
		const double r0 = ring * step, r1 = r0 + step;
		for(int r = 0; r < TurretField::Round; ++r)
		{
			QPolygonF cell;
			for(int k = 0; k < 4; ++k)
			{
				const double a = (r + (k == 1 || k == 2 ? .5 : -.5)) * 2 * M_PI / TurretField::Round, d = k < 2 ? r0 : r1;
				// Fore and port as the plan is drawn.
				const QPointF way = ToScreen(QPointF(std::cos(a), std::sin(a))) - ToScreen(QPointF(0, 0));
				cell << at + way / qMax(1e-9, std::hypot(way.x(), way.y())) * d;
			}
			p.setBrush(f.Open(h, r) ? QColor(70, 220, 110, 80) : QColor(255, 60, 50, 125));
			p.drawPolygon(cell);
		}
	}
	p.setBrush(Qt::NoBrush);
	p.setPen(QPen(QColor(255, 255, 255, 200), 1.4));
	p.drawEllipse(at, R / 2, R / 2);
	p.setPen(QPen(QColor(255, 255, 255, 90), 1));
	p.drawEllipse(at, R, R);
	p.restore();
}

void PlanView::PaintFields(QPainter& p)
{
	if(m_showFields && !m_plan->IsBuilding())
	{
		for(const TurretField& f : Fields())
			if(f.piece < m_plan->pieces.size() && m_plan->pieces.at(f.piece).deck == m_deck)
				PaintField(p, f, ToScreen(m_plan->CellPointToWorld(m_plan->pieces.at(f.piece).x, m_plan->pieces.at(f.piece).y)));
		// The one about to be placed.
		if(m_mode == PieceMode && m_hovering && !m_pieceDrag && m_pieceKind == "turret" && !m_pieceWeapon.isEmpty() && !m_hullTris.isEmpty()
				&& PieceAt(ToCells(m_hoverWorld)) < 0)
		{
			TriPlan to = *m_plan;
			PlanPiece pc;
			pc.deck = m_deck;
			pc.kind = m_pieceKind;
			pc.shape = m_pieceShape;
			pc.weapon = m_pieceWeapon;
			pc.base = m_pieceBase;
			pc.lift = m_pieceLift;
			pc.x = qRound(ToCells(m_hoverWorld).x() * 2) / 2.0;
			pc.y = qRound(ToCells(m_hoverWorld).y() * 2) / 2.0;
			to.pieces << pc;
			const QString key = FieldsKey(to, m_hullCount);
			if(key != m_hoverFieldOf)
			{
				m_hoverFieldOf = key;
				const QList<TurretField> one = TurretFields(to, m_hullTris, to.pieces.size() - 1);
				m_hoverField = one.isEmpty() ? TurretField() : one.first();
			}
			if(m_hoverField.piece >= 0)
				PaintField(p, m_hoverField, ToScreen(m_plan->CellPointToWorld(pc.x, pc.y)));
		}
	}
}

void PlanView::PaintPieces(QPainter& p, double cellPixels)
{
	if(!m_plan)
		return;
	auto colourOf = [](const QString& kind) {
		if(kind == "dome" || kind == "frame")	return QColor(120, 200, 235);
		if(kind == "spire" || kind == "crystal")	return QColor(170, 150, 255);
		if(kind == "strip")						return QColor(255, 225, 140);
		if(kind == "roof")						return QColor(200, 120, 90);
		return QColor(215, 205, 185);			// Columns and arches.
	};
	auto at = [this](double x, double y) { return ToScreen(m_plan->CellPointToWorld(x, y)); };
	auto draw = [&](const PlanPiece& raw, bool ghost) {
		const PlanPiece pc = PieceFilled(*m_plan, raw);
		const QColor c = colourOf(pc.kind);
		QColor fill = c;
		fill.setAlpha(ghost ? 40 : 70);
		p.setPen(QPen(c, qMax(1.5, cellPixels / 12), ghost ? Qt::DashLine : Qt::SolidLine));
		p.setBrush(fill);
		const QPointF a = at(pc.x, pc.y), b = at(pc.x2, pc.y2);
		QString letter = pc.kind.left(1).toUpper();
		switch(PiecePickOf(pc))
		{
		case PickRect:
			p.drawRect(QRectF(a, b).normalized());
			if(pc.kind == "roof" || pc.kind == "frame")
			{
				// The ridge and the ribs' direction.
				const QRectF r = QRectF(a, b).normalized();
				p.drawLine(r.width() >= r.height() ? QPointF(r.left(), r.center().y()) : QPointF(r.center().x(), r.top()),
						r.width() >= r.height() ? QPointF(r.right(), r.center().y()) : QPointF(r.center().x(), r.bottom()));
			}
			p.setBrush(Qt::NoBrush);
			p.drawText(QRectF(a, b).normalized(), Qt::AlignCenter, pc.kind + (pc.shape.isEmpty() ? QString() : " - " + pc.shape));
			break;
		case PickLine:
			p.setBrush(Qt::NoBrush);
			p.setPen(QPen(c, qMax(2.0, cellPixels / 6), ghost ? Qt::DashLine : Qt::SolidLine, Qt::RoundCap));
			p.drawLine(a, b);
			p.setPen(QPen(c.darker(150), 1.5));
			p.setBrush(fill);
			p.drawEllipse(a, qMax(3.0, cellPixels * .2), qMax(3.0, cellPixels * .2));
			p.drawEllipse(b, qMax(3.0, cellPixels * .2), qMax(3.0, cellPixels * .2));
			p.setPen(c);
			p.drawText(QRectF((a + b).x() / 2 - 60, (a + b).y() / 2 - 20, 120, 18), Qt::AlignCenter, pc.kind);
			break;
		case PickRadius:
		{
			const double r = qMax(4.0, cellPixels * (pc.kind == "colonnade" || pc.kind == "dome" ? pc.size : qMax(.4, pc.size)));
			p.drawEllipse(a, r, r);
			p.setBrush(Qt::NoBrush);
			p.setPen(Qt::black);
			p.drawText(QRectF(a.x() - r, a.y() - 9, 2 * r, 18), Qt::AlignCenter, letter);
			break;
		}
		default:
		{
			const double r = qMax(4.0, cellPixels * .3);
			p.drawEllipse(a, r, r);
			p.setBrush(Qt::NoBrush);
			p.setPen(Qt::black);
			p.drawText(QRectF(a.x() - r, a.y() - r, 2 * r, 2 * r), Qt::AlignCenter, letter);
		}
		}
		p.setBrush(Qt::NoBrush);
	};
	for(const PlanPiece& pc : m_plan->pieces)
		if(pc.deck == m_deck)
			draw(pc, false);
	if(m_pieceDrag)
	{
		PlanPiece pc;
		pc.deck = m_deck;
		pc.kind = m_pieceKind;
		pc.shape = m_pieceShape;
		pc.style = m_pieceStyle;
		pc.x = m_pieceA.x();
		pc.y = m_pieceA.y();
		const PiecePick pick = PiecePickOf(pc);
		const double length = QLineF(m_pieceA, m_pieceB).length();
		if(pick == PickRadius && length >= .4)
			pc.size = qMax(.5, qRound(length * 2) / 2.0);
		else if(pick == PickLine || pick == PickRect)
		{
			pc.x2 = m_pieceB.x();
			pc.y2 = m_pieceB.y();
		}
		draw(pc, true);
	}
	else if(m_mode == PieceMode && m_hovering)
	{
		const QPointF c = ToCells(m_hoverWorld);
		const bool over = PieceAt(c) >= 0;
		PlanPiece fit;
		fit.deck = m_deck;
		fit.kind = m_pieceKind;
		fit.style = m_pieceStyle;
		const bool snaps = !over && m_snapArches && m_pieceKind == "arch" && SnapArchToDoor(*m_plan, fit, c.x(), c.y(), -1);
		if(snaps)
			draw(fit, true);
		p.setPen(QPen(over ? QColor(255, 160, 60) : QColor(90, 230, 120), 1.5));
		p.setBrush(Qt::NoBrush);
		p.drawEllipse(m_hoverWorld.isNull() ? QPointF() : ToScreen(m_hoverWorld), qMax(4.0, cellPixels * .4), qMax(4.0, cellPixels * .4));
		p.setPen(over ? QColor(255, 160, 60) : QColor(90, 230, 120));
		p.drawText(QRectF(ToScreen(m_hoverWorld).x() - 250, ToScreen(m_hoverWorld).y() + cellPixels * .6 + 8, 500, 20),
				Qt::AlignHCenter | Qt::AlignTop, over ? "click takes this away"
				: snaps ? "click fits the arch to this door" : "click or drag to place (a piece's size is set by the drag)");
	}
}

static QColor AreaColour(const QString& kind)
{
	if(kind == "field")		return QColor(170, 120, 60);
	if(kind == "grass")		return QColor(80, 170, 70);
	if(kind == "buildzone")	return QColor(90, 160, 255);
	if(kind == "cobbles")	return QColor(160, 150, 140);
	if(kind == "tarmac")	return QColor(70, 70, 80);
	if(kind == "site")		return QColor(255, 220, 90);
	if(kind == "walkway")	return QColor(230, 150, 220);
	if(kind == "walkway_railed")	return QColor(200, 110, 230);
	return QColor(190, 190, 190);	// Paving.
}

static QString AreaLabel(const QString& kind)
{
	if(kind == "field")		return "field";
	if(kind == "grass")		return "lawn";
	if(kind == "buildzone")	return "build zone";
	if(kind == "cobbles")	return "cobbles";
	if(kind == "tarmac")	return "tarmac";
	if(kind == "site")		return "site";
	if(kind == "walkway")	return "walkway";
	if(kind == "walkway_railed")	return "walkway with railings";
	return "paving";
}

void PlanView::PaintGround(QPainter& p, double cellPixels)
{
	if(!m_plan)
		return;
	auto rectOf = [this](int x0, int y0, int x1, int y1) {
		return QRectF(ToScreen(m_plan->Corner(x0, y0)), ToScreen(m_plan->Corner(x1, y1))).normalized();
	};
	for(const PlanArea& a : m_plan->areas)
	{
		if(a.kind == "site" && m_plan->IsBuilding())
		{
			// The plot: on every deck, an outline with its size at the top.
			const QRectF r = rectOf(a.cx0, a.cy0, a.cx1, a.cy1);
			const QColor c = AreaColour(a.kind);
			p.setPen(QPen(c, qMax(2.0, cellPixels / 8), Qt::DashDotLine));
			p.setBrush(Qt::NoBrush);
			p.drawRect(r);
			const double w = (a.cx1 - a.cx0) * m_plan->cellFeet, d = (a.cy1 - a.cy0) * m_plan->cellFeet;
			const QString label = QString("site - %1 x %2 m").arg(w * 0.3048, 0, 'f', 1).arg(d * 0.3048, 0, 'f', 1);
			const QRectF box = p.boundingRect(r.adjusted(4, 4, -4, -4), Qt::AlignHCenter | Qt::AlignTop, label);
			p.fillRect(box.adjusted(-4, -1, 4, 1), QColor(20, 20, 20, 200));
			p.drawText(box, Qt::AlignCenter, label);
			continue;
		}
		if(a.deck != m_deck)
			continue;
		const QRectF r = rectOf(a.cx0, a.cy0, a.cx1, a.cy1);
		QColor c = AreaColour(a.kind);
		p.setPen(QPen(c.darker(130), qMax(1.5, cellPixels / 14), Qt::DashLine));
		c.setAlpha(60);
		p.setBrush(c);
		p.drawRect(r);
		p.setBrush(Qt::NoBrush);
		const double feet2 = (a.cx1 - a.cx0) * (a.cy1 - a.cy0) * m_plan->cellFeet * m_plan->cellFeet;
		QString text = AreaLabel(a.kind);
		if(a.kind == "field")
			text += QString(" - %1 m², %2 field(s)").arg(qRound(feet2 * 0.09290304)).arg(int(feet2 * 0.09290304 / 4000));
		p.drawText(r, Qt::AlignCenter | Qt::TextWordWrap, text);
	}
	// What is outside the site, in red.
	if(m_plan->IsBuilding() && m_plan->SiteArea() >= 0)
	{
		p.setPen(QPen(QColor(235, 50, 50), qMax(1.5, cellPixels / 12)));
		QColor fill(235, 50, 50, 70);
		p.setBrush(fill);
		for(const TriPlan::SiteProblem& sp : m_plan->OutsideSite())
			if(sp.deck == m_deck)
				p.drawRect(QRectF(ToScreen(sp.where.topLeft()), ToScreen(sp.where.bottomRight())).normalized());
		p.setBrush(Qt::NoBrush);
	}
	if(m_areaDrag)
	{
		const QRectF r = rectOf(m_areaX0, m_areaY0, m_areaX1, m_areaY1);
		QColor c = AreaColour(m_areaKind);
		p.setPen(QPen(c, qMax(1.5, cellPixels / 10)));
		c.setAlpha(45);
		p.setBrush(c);
		p.drawRect(r);
		p.setBrush(Qt::NoBrush);
		const double feet2 = r.width() * r.height() / (cellPixels * cellPixels) * m_plan->cellFeet * m_plan->cellFeet;
		p.drawText(r, Qt::AlignCenter, QString("%1 - %2 m²").arg(AreaLabel(m_areaKind)).arg(qRound(feet2 * 0.09290304)));
	}
	for(const PlanProp& pr : m_plan->props)
	{
		if(pr.deck != m_deck)
			continue;
		const QPointF at = ToScreen(m_plan->CellPointToWorld(pr.x, pr.y));
		const double rad = qMax(4.0, cellPixels * (pr.kind == "tree" ? .6 : .35));
		QColor c = pr.kind == "tree" ? QColor(40, 140, 50) : pr.kind == "shrub" ? QColor(90, 170, 80)
				: pr.kind == "lamp" ? QColor(255, 210, 120) : pr.kind == "guard" ? QColor(200, 70, 70)
				: pr.kind == "livestock" ? QColor(170, 120, 70) : QColor(80, 140, 230);
		p.setPen(QPen(c.darker(150), 1.5));
		p.setBrush(c);
		p.drawEllipse(at, rad, rad);
		p.setBrush(Qt::NoBrush);
		const QString letter = pr.kind == "tree" ? "T" : pr.kind == "shrub" ? "s" : pr.kind == "lamp" ? "L"
				: pr.kind == "guard" ? "G" : pr.kind == "livestock" ? "A" : "C";
		p.setPen(Qt::black);
		p.drawText(QRectF(at.x() - rad, at.y() - rad, 2 * rad, 2 * rad), Qt::AlignCenter, letter);
	}
	if(m_mode == PropMode && m_hovering && !m_areaDrag)
	{
		const QPointF at = ToScreen(m_hoverWorld);
		p.setPen(QPen(PropAt(m_hoverWorld) >= 0 ? QColor(255, 160, 60) : QColor(90, 230, 120), 1.5));
		p.drawEllipse(at, qMax(4.0, cellPixels * .4), qMax(4.0, cellPixels * .4));
	}
}
