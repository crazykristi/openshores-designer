//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
// shipgen - a ship drawn with triangles.

//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|

#include "triplan.h"
#include "livedisplay.h"
#include "bridgeshape.h"
#include "texcompress.h"
#include "interiorstyle.h"
#include <QCryptographicHash>

#include <QSet>
#include <QMap>
#include "names.h"

#include <QDir>
#include <QFile>
#include <QHash>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QStringList>
#include <algorithm>
#include <cmath>

const QList<HandModuleKey>& HandModuleKeys()
{
	static const QList<HandModuleKey> keys = {
		{ "powerPlant",		"Power plant",		&ModuleSpec::powerPlant },
		{ "maneuverDrive",	"Maneuver drive",	&ModuleSpec::maneuverDrive },
		{ "capacitor",		"Capacitor",		&ModuleSpec::capacitor },
		{ "fuel",			"Fuel",				&ModuleSpec::fuel },
		{ "lifeSupport",	"Life support",		&ModuleSpec::lifeSupport },
		{ "sensors",		"Sensors",			&ModuleSpec::sensors },
		{ "shields",		"Shields",			&ModuleSpec::shields },
		{ "armor",			"Armor",			&ModuleSpec::armor },
		{ "hold",			"Hold",				&ModuleSpec::hold },
		{ "skeleton",		"Structure",		&ModuleSpec::skeleton },
		{ "ftlDrive",		"Each FTL drive",	&ModuleSpec::ftlDrive },
		{ "weaponBay",		"Each weapon bay",	&ModuleSpec::weaponBay },
	};
	return keys;
}

namespace {

// Run length coding for a layer: "count*value,count*value,...".
template<class T>
QString Encode(const QVector<T>& v)
{
	QStringList runs;
	int i = 0;
	while(i < v.size())
	{
		int j = i;
		while(j < v.size() && v.at(j) == v.at(i))
			++j;
		runs << QString("%1*%2").arg(j - i).arg(int(v.at(i)));
		i = j;
	}
	return runs.join(',');
}

template<class T>
bool Decode(const QString& text, int size, QVector<T>& out)
{
	out.clear();
	out.reserve(size);
	if(!text.isEmpty())
	{
		for(const QString& run : text.split(','))
		{
			const int star = run.indexOf('*');
			if(star < 0)
				return false;
			const int count = run.left(star).toInt();
			const int value = run.mid(star + 1).toInt();
			for(int i = 0; i < count; ++i)
				out.append(T(value));
		}
	}
	return out.size() == size;
}

QString ColourName(const QColor& c)
{
	return c.name(QColor::HexRgb);
}

}	// namespace

const double TriPlan::kBiggestCellFeet = 40.0;
const double TriPlan::kBiggestDeckFeet = 40.0;

double TriPlan::CellFeetToFit(double extentFeet, double cellFeet, int marginCells)
{
	auto fits = [&](double cell) { return int(std::ceil(extentFeet / cell - 1e-9)) + marginCells <= int(kMaxCells); };
	if(cellFeet <= 0 || fits(cellFeet))
		return cellFeet;
	// Steps of 2.5 ft, so that the cells stay on round numbers (5, 7.5, 10, 12.5, 15).
	double cell = std::ceil(cellFeet / 2.5 + 1e-9) * 2.5;
	while(cell < kBiggestCellFeet && !fits(cell))
		cell += 2.5;
	return qMin(cell, double(kBiggestCellFeet));
}

double TriPlan::DeckFeetToFit(double heightFeet, double deckFeet)
{
	auto fits = [&](double deck) { return int(std::ceil(heightFeet / deck - .2)) <= int(kMostDecksBeforeGrowing); };
	if(deckFeet <= 0 || fits(deckFeet))
		return deckFeet;
	double deck = std::ceil(deckFeet + 1e-9);
	while(deck < kBiggestDeckFeet && !fits(deck))
		deck += 1.0;
	return qMin(deck, double(kBiggestDeckFeet));
}

TriPlan::TriPlan()
{
	PlanPaint base;
	base.name = "Hull";
	palette << base;
	Resize(m_width, m_depth);
}

void TriPlan::Resize(int width, int depth)
{
	width = qBound(2, width, int(kMaxCells));
	depth = qBound(2, depth, int(kMaxCells));
	const int ox = (width - m_width) / 2;
	const int oy = (depth - m_depth) / 2;
	const bool empty = m_hull.isEmpty();
	// Plan space is centred on the grid: the cells move by half a cell where
	// the grid grows by an odd number of them.
	{
		const QVector3D shift(float((ox - (width - m_width) / 2.0) * cellFeet),
							  float((oy - (depth - m_depth) / 2.0) * cellFeet), 0.f);
		if(!shift.isNull())
			TransformStrokes([shift](const QVector3D& p) { return p + shift; }, [](const QVector3D& v) { return v; });
	}

	QVector<QVector<quint8> > hull(m_decks), paint(m_decks);
	QVector<QVector<qint16> > room(m_decks);
	for(int d = 0; d < m_decks; ++d)
	{
		hull[d].fill(0, width * depth * 4);
		paint[d].fill(0, width * depth * 4);
		room[d].fill(-1, width * depth * 4);
		if(empty)
			continue;
		for(int cy = 0; cy < m_depth; ++cy)
			for(int cx = 0; cx < m_width; ++cx)
			{
				const int nx = cx + ox, ny = cy + oy;
				if(nx < 0 || ny < 0 || nx >= width || ny >= depth)
					continue;
				for(int k = 0; k < 4; ++k)
				{
					const int from = Index(cx, cy, k);
					const int to = (ny * width + nx) * 4 + k;
					hull[d][to] = m_hull[d][from];
					paint[d][to] = m_paint[d][from];
					room[d][to] = m_room[d][from];
				}
			}
	}
	m_width = width;
	m_depth = depth;
	m_hull = hull;
	m_paint = paint;
	m_room = room;
	for(PlanDoor& door : doors)
	{
		door.cx += ox;
		door.cy += oy;
		for(QPointF& b : door.buttons)
			b += QPointF(8 * ox, 8 * oy);
	}
	for(PlanDoor& window : windows)
	{
		window.cx += ox;
		window.cy += oy;
	}
	for(PlanLadder& ladder : ladders)
	{
		ladder.cx += ox;
		ladder.cy += oy;
	}
	for(PlanHatch& hatch : hatches)
	{
		hatch.cx += ox;
		hatch.cy += oy;
	}
	for(PlanLine& line : lines)
	{
		line.x0 += ox;
		line.y0 += oy;
		line.x1 += ox;
		line.y1 += oy;
	}
	for(PlanSkylight& window : skylights)
	{
		window.cx += ox;
		window.cy += oy;
	}
	for(PlanParking& spot : parking)
	{
		spot.cx += ox;
		spot.cy += oy;
	}
	for(PlanStair& stair : stairs)
	{
		stair.cx += ox;
		stair.cy += oy;
	}
	for(PlanEmitter& e : emitters)
	{
		e.cx += ox;
		e.cy += oy;
	}
	for(PlanStation& st : stations)
	{
		st.x += ox;
		st.y += oy;
	}
	for(PlanArea& a : areas)
	{
		a.cx0 += ox;
		a.cx1 += ox;
		a.cy0 += oy;
		a.cy1 += oy;
	}
	for(PlanProp& pr : props)
	{
		pr.x += ox;
		pr.y += oy;
	}
	for(PlanPiece& pc : pieces)
	{
		pc.x += ox;
		pc.y += oy;
		pc.x2 += ox;
		pc.y2 += oy;
	}
	for(PlanBerth& b : berths)
	{
		b.x += ox;
		b.y += oy;
	}
	for(PlanPad& pad : pads)
	{
		pad.x += ox;
		pad.y += oy;
	}
	for(PlanHolo& pad : holos)
	{
		pad.x += ox;
		pad.y += oy;
	}
	for(PlanDisplay& d : displays)
	{
		d.x += ox;
		d.y += oy;
	}
	for(PlanPath& path : paths)
	{
		path.ax += ox;
		path.ay += oy;
		path.bx += ox;
		path.by += oy;
	}
	Tidy();
}

void TriPlan::AddDeck(bool below)
{
	const int n = m_width * m_depth * 4;
	QVector<quint8> hull(n, 0), paint(n, 0);
	QVector<qint16> room(n, -1);
	if(below)
	{
		m_hull.prepend(hull);
		m_paint.prepend(paint);
		m_room.prepend(room);
		const QVector3D up(0.f, 0.f, float(deckFeet));
		TransformStrokes([up](const QVector3D& p) { return p + up; }, [](const QVector3D& v) { return v; });
		for(PlanDoor& door : doors)
			++door.deck;
		for(PlanDoor& window : windows)
			++window.deck;
		for(PlanLadder& ladder : ladders)
			++ladder.deck;
		for(PlanHatch& hatch : hatches)
			++hatch.deck;
		for(PlanLine& line : lines)
		{
			++line.deck0;
			++line.deck1;
		}
		for(PlanSkylight& window : skylights)
			++window.deck;
		for(PlanParking& spot : parking)
			++spot.deck;
		for(PlanStair& stair : stairs)
			++stair.deck;
		for(PlanEmitter& e : emitters)
			++e.deck;
		for(PlanStation& st : stations)
			++st.deck;
		for(PlanArea& a : areas)
			if(a.kind != "site")
				++a.deck;
		for(PlanProp& pr : props)
			++pr.deck;
		for(PlanPiece& pc : pieces)
			++pc.deck;
		for(PlanBerth& b : berths)
			++b.deck;
		for(PlanPad& pad : pads)
			++pad.deck;
		for(PlanHolo& pad : holos)
			++pad.deck;
		for(PlanDisplay& d : displays)
			++d.deck;
		for(PlanPath& path : paths)
			++path.deck;
	}
	else
	{
		m_hull.append(hull);
		m_paint.append(paint);
		m_room.append(room);
	}
	++m_decks;
}

// Makes room for a deck inserted at `at` (the items there and above move up
// one) and copies the items of deck `from` onto it.
template<typename T> static void InsertDeckCopy(QList<T>& list, int from, int at, bool copy)
{
	QList<T> copies;
	for(T& item : list)
	{
		if(copy && item.deck == from)
		{
			T c = item;
			c.deck = at;
			copies << c;
		}
		if(item.deck >= at)
			++item.deck;
	}
	list << copies;
}

int TriPlan::CopyDeck(int deck, int times, bool withRooms)
{
	if(deck < 0 || deck >= m_decks || times < 1)
		return 0;
	int roomsAdded = 0;
	QStringList labels;
	for(const PlanRoom& r : rooms)
		labels << r.label;
	for(int c = 1; c <= times; ++c)
	{
		const int at = deck + c;
		const int from = at - 1;	// Copy the copy before, which is the same deck.
		QVector<qint16> roomGrid(m_width * m_depth * 4, -1);
		if(withRooms)
		{
			// Each room on the deck becomes a new room, but a turbolift
			// stays one shaft.
			QHash<int, int> map;
			const QVector<qint16>& src = m_room.at(from);
			for(int i = 0; i < src.size(); ++i)
			{
				const int r = src.at(i);
				if(r < 0 || r >= rooms.size())
					continue;
				if(!map.contains(r))
				{
					if(IsLiftRoomType(rooms.at(r).type))
						map.insert(r, r);
					else
					{
						PlanRoom copy = rooms.at(r);
						QString base = copy.label;
						base.remove(QRegularExpression("\\s+\\d+$"));
						if(base.isEmpty())
							base = copy.type;
						int n = 2;
						while(labels.contains(QString("%1 %2").arg(base).arg(n)))
							++n;
						copy.label = QString("%1 %2").arg(base).arg(n);
						labels << copy.label;
						rooms << copy;
						map.insert(r, rooms.size() - 1);
						++roomsAdded;
					}
				}
				roomGrid[i] = (qint16)map.value(r);
			}
		}
		{
			// What was brushed on the decks from 'at' up goes up with them.
			const QVector3D up(0.f, 0.f, float(deckFeet));
			TransformStrokes([up](const QVector3D& p) { return p + up; }, [](const QVector3D& v) { return v; },
							 [this, at](const PlanStamp& s) { return DeckAt(s.at.z()) >= at; });
		}
		m_hull.insert(at, m_hull.at(from));
		m_paint.insert(at, m_paint.at(from));
		m_room.insert(at, roomGrid);
		++m_decks;
		InsertDeckCopy(doors, from, at, withRooms);
		InsertDeckCopy(windows, from, at, withRooms);
		InsertDeckCopy(ladders, from, at, withRooms);
		InsertDeckCopy(hatches, from, at, withRooms);
		{
			// The decks from 'at' up move up; a line on the copied deck alone
			// is copied with it.
			QList<PlanLine> copies;
			for(PlanLine& line : lines)
			{
				if(withRooms && line.deck0 == from && line.deck1 == from)
				{
					PlanLine copy = line;
					copy.deck0 = copy.deck1 = at;
					copies << copy;
				}
				if(line.deck0 >= at)
					++line.deck0;
				if(line.deck1 >= at)
					++line.deck1;
			}
			lines << copies;
		}
		InsertDeckCopy(skylights, from, at, withRooms);
		InsertDeckCopy(parking, from, at, withRooms);
		InsertDeckCopy(stairs, from, at, withRooms);
		InsertDeckCopy(emitters, from, at, withRooms);
		InsertDeckCopy(stations, from, at, withRooms);
		TidyWeaponBays();	// The copied fire control stations get bays of their own.
		InsertDeckCopy(areas, from, at, withRooms);
		// One site, on every deck: not copied with a deck.
		{
			bool seen = false;
			for(int i = 0; i < areas.size(); ++i)
				if(areas.at(i).kind == "site")
				{
					if(seen)
						areas.removeAt(i--);
					else
					{
						areas[i].deck = 0;
						seen = true;
					}
				}
		}
		InsertDeckCopy(props, from, at, withRooms);
		InsertDeckCopy(pieces, from, at, withRooms);
		InsertDeckCopy(berths, from, at, withRooms);
		InsertDeckCopy(pads, from, at, withRooms);
		InsertDeckCopy(holos, from, at, withRooms);
		InsertDeckCopy(displays, from, at, withRooms);
		InsertDeckCopy(paths, from, at, withRooms);
	}
	Tidy();
	return roomsAdded;
}

int TriPlan::RoomLowestDeck(int room) const
{
	for(int d = 0; d < m_decks; ++d)
		if(m_room.at(d).contains((qint16)room))
			return d;
	return -1;
}

QStringList TriPlan::LiftProblems() const
{
	QStringList problems;
	for(int r = 0; r < rooms.size(); ++r)
	{
		if(!IsLiftRoomType(rooms.at(r).type))
			continue;
		const int base = RoomLowestDeck(r);
		if(base < 0)
			continue;
		int top = base;
		for(int d = base + 1; d < m_decks; ++d)
			if(m_room.at(d).contains((qint16)r))
				top = d;
		for(int d = base + 1; d <= top; ++d)
		{
			if(!m_room.at(d).contains((qint16)r))
			{
				problems << QString("The turbolift '%1' is not drawn on deck %2, between its stops on decks %3 and %4: "
						"the car runs straight up and down through every deck between, so draw it there too.")
						.arg(rooms.at(r).label).arg(d + 1).arg(base + 1).arg(top + 1);
				continue;
			}
			bool same = true;
			for(int i = 0; i < m_room.at(d).size() && same; ++i)
				same = (m_room.at(d).at(i) == r) == (m_room.at(base).at(i) == r);
			if(!same)
				problems << QString("The turbolift '%1' is drawn on other cells on deck %2 than on deck %3. A turbolift "
						"only works on one vertical axis: draw every stop on the same cells (on the Rooms page, "
						"the hatched cells show where).").arg(rooms.at(r).label).arg(d + 1).arg(base + 1);
		}
	}
	return problems;
}

// Takes the items on a deck that goes away out of a list, and moves those
// above it down one.
template<typename T> static void DropDeck(QList<T>& list, int deck)
{
	for(int k = list.size() - 1; k >= 0; --k)
	{
		if(list.at(k).deck == deck)
			list.removeAt(k);
		else if(list.at(k).deck > deck)
			--list[k].deck;
	}
}

void TriPlan::RemoveDeck(int deck)
{
	if(m_decks <= 1 || deck < 0 || deck >= m_decks)
		return;
	// What was brushed on the deck goes with it; what is above comes down.
	for(int i = strokes.size() - 1; i >= 0; --i)
	{
		QList<PlanStamp>& stamps = strokes[i].stamps;
		for(int j = stamps.size() - 1; j >= 0; --j)
			if(DeckAt(stamps.at(j).at.z()) == deck)
				stamps.removeAt(j);
		if(stamps.isEmpty())
			strokes.removeAt(i);
	}
	{
		const QVector3D down(0.f, 0.f, float(-deckFeet));
		TransformStrokes([down](const QVector3D& p) { return p + down; }, [](const QVector3D& v) { return v; },
						 [this, deck](const PlanStamp& s) { return DeckAt(s.at.z()) > deck; });
	}
	m_hull.remove(deck);
	m_paint.remove(deck);
	m_room.remove(deck);
	--m_decks;
	QList<PlanDoor> kept;
	for(PlanDoor door : doors)
	{
		if(door.deck == deck)
			continue;
		if(door.deck > deck)
			--door.deck;
		kept << door;
	}
	doors = kept;
	QList<PlanDoor> keptWindows;
	for(PlanDoor window : windows)
	{
		if(window.deck == deck)
			continue;
		if(window.deck > deck)
			--window.deck;
		keptWindows << window;
	}
	windows = keptWindows;

	QList<PlanLadder> keptLadders;
	for(PlanLadder ladder : ladders)
	{
		if(ladder.deck == deck || ladder.deck + 1 == deck)
			continue;
		if(ladder.deck > deck)
			--ladder.deck;
		keptLadders << ladder;
	}
	ladders = keptLadders;

	QList<PlanHatch> keptHatches;
	for(PlanHatch hatch : hatches)
	{
		if(hatch.deck == deck || hatch.deck + 1 == deck)
			continue;
		if(hatch.deck > deck)
			--hatch.deck;
		keptHatches << hatch;
	}
	hatches = keptHatches;

	QList<PlanLine> keptLines;
	for(PlanLine line : lines)
	{
		if(line.deck0 == deck || line.deck1 == deck)
			continue;
		if(line.deck0 > deck)
			--line.deck0;
		if(line.deck1 > deck)
			--line.deck1;
		keptLines << line;
	}
	lines = keptLines;

	QList<PlanSkylight> keptSkylights;
	for(PlanSkylight window : skylights)
	{
		if(window.deck == deck)
			continue;
		if(window.deck > deck)
			--window.deck;
		keptSkylights << window;
	}
	skylights = keptSkylights;

	QList<PlanParking> keptParking;
	for(PlanParking spot : parking)
	{
		if(spot.deck == deck)
			continue;
		if(spot.deck > deck)
			--spot.deck;
		keptParking << spot;
	}
	parking = keptParking;

	QList<PlanStair> keptStairs;
	for(PlanStair stair : stairs)
	{
		if(stair.deck == deck || stair.deck + 1 == deck)
			continue;
		if(stair.deck > deck)
			--stair.deck;
		keptStairs << stair;
	}
	stairs = keptStairs;

	QList<PlanEmitter> keptEmitters;
	for(PlanEmitter e : emitters)
	{
		if(e.deck == deck)
			continue;
		if(e.deck > deck)
			--e.deck;
		keptEmitters << e;
	}
	emitters = keptEmitters;
	// The rest placed by hand, in one go.
	DropDeck(stations, deck);
	// The site is on every deck: it stays, on deck 1.
	for(PlanArea& a : areas)
		if(a.kind == "site")
			a.deck = deck == 0 ? 1 : 0;
	DropDeck(areas, deck);
	DropDeck(props, deck);
	DropDeck(pieces, deck);
	DropDeck(berths, deck);
	DropDeck(pads, deck);
	DropDeck(holos, deck);
	DropDeck(displays, deck);
	DropDeck(paths, deck);
}

bool TriPlan::Valid(const TriRef& t) const
{
	return t.deck >= 0 && t.deck < m_decks && t.cx >= 0 && t.cy >= 0 && t.cx < m_width && t.cy < m_depth
		&& t.k >= 0 && t.k < 4;
}

bool TriPlan::Hull(const TriRef& t) const
{
	return Valid(t) && m_hull[t.deck][Index(t.cx, t.cy, t.k)];
}

int TriPlan::Room(const TriRef& t) const
{
	return Valid(t) ? m_room[t.deck][Index(t.cx, t.cy, t.k)] : -1;
}

int TriPlan::Paint(const TriRef& t) const
{
	return Valid(t) ? m_paint[t.deck][Index(t.cx, t.cy, t.k)] : 0;
}

void TriPlan::SetHull(const TriRef& t, bool on)
{
	if(!Valid(t))
		return;
	m_hull[t.deck][Index(t.cx, t.cy, t.k)] = on ? 1 : 0;
	if(!on)
		m_room[t.deck][Index(t.cx, t.cy, t.k)] = -1;
}

void TriPlan::SetRoom(const TriRef& t, int room)
{
	if(!Valid(t))
		return;
	if(room >= 0 && !Hull(t))
		return;			// A room has to be inside the hull.
	m_room[t.deck][Index(t.cx, t.cy, t.k)] = qint16(room);
}

void TriPlan::SetPaint(const TriRef& t, int paint)
{
	if(!Valid(t))
		return;
	m_paint[t.deck][Index(t.cx, t.cy, t.k)] = quint8(qBound(0, paint, 255));
}

int TriPlan::CopyPaint(int from, const QList<int>& to)
{
	if(from < 0 || from >= m_decks)
		return 0;
	int changed = 0;
	for(int deck : to)
	{
		if(deck == from || deck < 0 || deck >= m_decks)
			continue;
		for(int i = 0; i < m_paint[from].size(); ++i)
		{
			const quint8 paint = m_paint[from][i];
			if(paint == 0 || !m_hull[deck][i] || m_paint[deck][i] == paint)
				continue;
			m_paint[deck][i] = paint;
			++changed;
		}
	}
	return changed;
}

bool TriPlan::ParseDeckRanges(const QString& text, int decks, QList<int>& out, QString& error)
{
	out.clear();
	QSet<int> seen;
	const QRegularExpression part("^\\s*(\\d+)\\s*(?:-\\s*(\\d+)\\s*)?$");
	const QStringList parts = text.split(',');
	for(const QString& piece : parts)
	{
		if(piece.trimmed().isEmpty() && parts.size() > 1)
			continue;
		const QRegularExpressionMatch m = part.match(piece);
		if(!m.hasMatch())
		{
			error = QString("\"%1\" is not a deck or a range of decks (write them as 6-12, or 6-11, 14-21).")
					.arg(piece.trimmed());
			return false;
		}
		int a = m.captured(1).toInt(), b = m.captured(2).isEmpty() ? a : m.captured(2).toInt();
		if(b < a)
			std::swap(a, b);
		if(a < 1 || b > decks)
		{
			error = QString("There is no deck %1: the plan has decks 1 to %2.").arg(a < 1 ? a : b).arg(decks);
			return false;
		}
		for(int d = a; d <= b; ++d)
			seen.insert(d - 1);
	}
	if(seen.isEmpty())
	{
		error = "No decks given (write them as 6-12, or 6-11, 14-21).";
		return false;
	}
	out = seen.values();
	std::sort(out.begin(), out.end());
	return true;
}

int TriPlan::DeckAt(double z) const
{
	return qBound(0, int(std::floor(z / qMax(0.1, deckFeet))), m_decks - 1);
}

void TriPlan::TransformStrokes(const std::function<QVector3D(const QVector3D&)>& point,
							   const std::function<QVector3D(const QVector3D&)>& vector,
							   const std::function<bool(const PlanStamp&)>& which)
{
	for(PlanStroke& s : strokes)
		for(PlanStamp& st : s.stamps)
			if(!which || which(st))
			{
				st.at = point(st.at);
				st.eye = point(st.eye);
				st.up = vector(st.up);
			}
}

QPointF TriPlan::Corner(int ix, int iy) const
{
	return QPointF((ix - m_width / 2.0) * cellFeet, (iy - m_depth / 2.0) * cellFeet);
}

QPointF TriPlan::EighthPoint(const QPointF& q) const
{
	return QPointF((q.x() / 8.0 - m_width / 2.0) * cellFeet, (q.y() / 8.0 - m_depth / 2.0) * cellFeet);
}

QPointF TriPlan::ToEighths(const QPointF& w) const
{
	return QPointF((w.x() / cellFeet + m_width / 2.0) * 8.0, (w.y() / cellFeet + m_depth / 2.0) * 8.0);
}

bool TriPlan::ButtonWallSpot(const TriRef& t, const QPointF& p, double margin, QPointF& spot, QPointF& inward,
		QPointF* wallA, QPointF* wallB) const
{
	if(!Valid(t))
		return false;
	double best = 1e30;
	for(int e = 0; e < 3; ++e)
	{
		const TriRef across = Across(t, e);
		if(Valid(across) && Room(across) == Room(t))
			continue;		// Not a wall.
		if(e == 0 && DoorAt(t.deck, t.cx, t.cy, t.k) >= 0)
			continue;		// A doorway.
		QPointF a, b;
		EdgeEnds(t, e, a, b);
		const QPointF ab = b - a;
		const double len = sqrt(QPointF::dotProduct(ab, ab));
		if(len < 1e-9)
			continue;
		const QPointF dir = ab / len;
		const double m = qMin(margin, len / 2);
		const double along = qBound(m, QPointF::dotProduct(p - a, dir), len - m);
		const QPointF on = a + dir * along, off = p - on;
		const double d = QPointF::dotProduct(off, off);
		if(d < best)
		{
			best = d;
			spot = on;
			QPointF in(-dir.y(), dir.x());
			if(QPointF::dotProduct(in, TriCentre(t) - on) < 0)
				in = -in;
			inward = in;
			if(wallA)
				*wallA = a;
			if(wallB)
				*wallB = b;
		}
	}
	return best < 1e29;
}

bool TriPlan::TriAt(int deck, const QPointF& w, TriRef& out) const
{
	const double gx = w.x() / cellFeet + m_width / 2.0, gy = w.y() / cellFeet + m_depth / 2.0;
	const int cx = int(floor(gx)), cy = int(floor(gy));
	if(deck < 0 || deck >= m_decks || cx < 0 || cy < 0 || cx >= m_width || cy >= m_depth)
		return false;
	// Which of the four triangles: compare with the two diagonals.
	const double u = gx - cx, v = gy - cy;
	const double d1 = v - u, d2 = v + u - 1;
	const int k = (d1 < 0 && d2 < 0) ? TRI_S : (d1 < 0 ? TRI_E : (d2 >= 0 ? TRI_N : TRI_W));
	out = TriRef(deck, cx, cy, k);
	return true;
}

QPointF TriPlan::CellCentre(int cx, int cy) const
{
	return QPointF((cx + 0.5 - m_width / 2.0) * cellFeet, (cy + 0.5 - m_depth / 2.0) * cellFeet);
}

void TriPlan::TriCorners(const TriRef& t, QPointF out[3]) const
{
	const QPointF corners[4] = { Corner(t.cx, t.cy), Corner(t.cx + 1, t.cy),
			Corner(t.cx + 1, t.cy + 1), Corner(t.cx, t.cy + 1) };
	out[0] = corners[t.k];
	out[1] = corners[(t.k + 1) % 4];
	out[2] = CellCentre(t.cx, t.cy);
}

QPointF TriPlan::TriCentre(const TriRef& t) const
{
	QPointF c[3];
	TriCorners(t, c);
	return (c[0] + c[1] + c[2]) / 3.0;
}

TriRef TriPlan::AcrossCellEdge(int deck, int cx, int cy, int side) const
{
	static const int dx[4] = { 0, 1, 0, -1 };
	static const int dy[4] = { -1, 0, 1, 0 };
	return TriRef(deck, cx + dx[side], cy + dy[side], (side + 2) % 4);
}

TriRef TriPlan::Across(const TriRef& t, int edge) const
{
	if(edge == 0)
		return AcrossCellEdge(t.deck, t.cx, t.cy, t.k);
	if(edge == 1)
		return TriRef(t.deck, t.cx, t.cy, (t.k + 1) % 4);
	return TriRef(t.deck, t.cx, t.cy, (t.k + 3) % 4);
}

TriRef TriPlan::Mirror(const TriRef& t) const
{
	int k = t.k;
	if(k == TRI_S)
		k = TRI_N;
	else if(k == TRI_N)
		k = TRI_S;
	return TriRef(t.deck, t.cx, m_depth - 1 - t.cy, k);
}

int TriPlan::DoorDecksUpMost(const PlanDoor& door) const
{
	if(!door.Passable())
		return 0;
	const TriRef a(door.deck, door.cx, door.cy, door.side);
	const TriRef b = AcrossCellEdge(door.deck, door.cx, door.cy, door.side);
	const int ra = Room(a), rb = Valid(b) ? Room(b) : -1;
	if(ra < 0 && rb < 0)
		return 0;
	for(int r : { ra, rb })
		if(r >= 0 && IsLiftRoomType(rooms.at(r).type))
			return 0;
	int n = 0;
	for(int d = door.deck + 1; d < Decks(); ++d)
	{
		const TriRef ua(d, a.cx, a.cy, a.k), ub(d, b.cx, b.cy, b.k);
		auto fits = [&](int below, const TriRef& up) {
			const int r = Valid(up) ? Room(up) : -1;
			if(below < 0)
				return r < 0;		// The outside stays outside.
			return r >= 0 && IsOpenToDeckBelowType(rooms.at(r).type);
		};
		if(!fits(ra, ua) || !fits(rb, ub))
			break;
		// One open room over both sides has no wall there to reach up through.
		if(ra >= 0 && rb >= 0 && Room(ua) == Room(ub))
			break;
		++n;
	}
	return n;
}

bool TriPlan::DoorsJoin(const PlanDoor& a, const PlanDoor& b) const
{
	if(a.deck != b.deck || a.row != b.row || a.kind != b.kind)
		return false;
	const bool xWall = a.side == TRI_E || a.side == TRI_W;
	if(xWall != (b.side == TRI_E || b.side == TRI_W))
		return false;
	// The line of the wall, the same whichever cell names the door.
	auto line = [](const PlanDoor& d) {
		return d.side == TRI_E ? d.cx + 1 : d.side == TRI_W ? d.cx : d.side == TRI_N ? d.cy + 1 : d.cy;
	};
	if(line(a) != line(b) || abs(xWall ? a.cy - b.cy : a.cx - b.cx) != 1)
		return false;
	auto rooms = [this](const PlanDoor& d) {
		const int p = Room(TriRef(d.deck, d.cx, d.cy, d.side));
		const int q = Room(AcrossCellEdge(d.deck, d.cx, d.cy, d.side));
		return qMakePair(qMin(p, q), qMax(p, q));
	};
	return rooms(a) == rooms(b);
}

int TriPlan::NewDoorRow() const
{
	int most = 0;
	for(const PlanDoor& d : doors)
		most = qMax(most, d.row);
	return most + 1;
}

int TriPlan::NewHatchRow() const
{
	int most = 0;
	for(const PlanHatch& h : hatches)
		most = qMax(most, h.row);
	return most + 1;
}

int TriPlan::HatchAt(int deck, int cx, int cy) const
{
	for(int i = 0; i < hatches.size(); ++i)
		if(hatches.at(i).deck == deck && hatches.at(i).cx == cx && hatches.at(i).cy == cy)
			return i;
	return -1;
}

bool TriPlan::HatchFits(int deck, int cx, int cy, bool* toOutside) const
{
	if(deck < -1 || deck >= m_decks || cx < 0 || cy < 0 || cx >= Width() || cy >= Depth())
		return false;
	const bool lower = deck >= 0 && CellRoom(deck, cx, cy) >= 0;
	const bool upper = deck + 1 < m_decks && CellRoom(deck + 1, cx, cy) >= 0;
	if(toOutside)
		*toOutside = lower != upper;
	return lower || upper;
}

int TriPlan::NewWindowRow() const
{
	int most = 0;
	for(const PlanDoor& w : windows)
		most = qMax(most, w.row);
	return most + 1;
}

int TriPlan::DoorAt(int deck, int cx, int cy, int side) const
{
	// A door can be named from either cell.
	const TriRef other = AcrossCellEdge(deck, cx, cy, side);
	for(int i = 0; i < doors.size(); ++i)
	{
		const PlanDoor& d = doors.at(i);
		if(d.deck != deck)
			continue;
		if(d.cx == cx && d.cy == cy && d.side == side)
			return i;
		if(d.cx == other.cx && d.cy == other.cy && d.side == other.k)
			return i;
	}
	return -1;
}

int TriPlan::WindowAt(int deck, int cx, int cy, int side, int edge) const
{
	// A window can be named from the triangle on either side of its edge.
	TriRef other = edge == 0 ? AcrossCellEdge(deck, cx, cy, side) : Across(TriRef(deck, cx, cy, side), edge);
	const int otherEdge = edge == 0 ? 0 : 3 - edge;
	for(int i = 0; i < windows.size(); ++i)
	{
		const PlanDoor& w = windows.at(i);
		if(w.deck != deck)
			continue;
		if(w.cx == cx && w.cy == cy && w.side == side && w.edge == edge)
			return i;
		if(w.cx == other.cx && w.cy == other.cy && w.side == other.k && w.edge == otherEdge)
			return i;
	}
	return -1;
}

void TriPlan::EdgeEnds(const TriRef& t, int edge, QPointF& a, QPointF& b) const
{
	QPointF c[3];
	TriCorners(t, c);
	a = c[edge % 3];
	b = c[(edge + 1) % 3];
}

int TriPlan::ParkingAt(int deck, int cx, int cy) const
{
	for(int i = 0; i < parking.size(); ++i)
		if(parking.at(i).deck == deck && parking.at(i).cx == cx && parking.at(i).cy == cy)
			return i;
	return -1;
}

int TriPlan::EmitterAt(const TriRef& t, bool weapon, int marking) const
{
	for(int i = 0; i < emitters.size(); ++i)
	{
		const PlanEmitter& e = emitters.at(i);
		if(e.weapon == weapon && e.marking == marking && e.deck == t.deck && e.cx == t.cx && e.cy == t.cy && e.k == t.k)
			return i;
	}
	return -1;
}

const QList<PlanVehicle>& PlanVehicles()
{
	const double m = 3.2808399;
	static const QList<PlanVehicle> list = {
		{ "DirtBike", "Dirt bike", "ground", 11, 5, true },					// mMotorBike 8.6 x 3.0
		{ "SUV", "SUV", "ground", 20.5, 18.5, true },						// mSUV 18.3 x 16.4
		{ "FarmMachinery", "Farm machinery", "ground", 18, 11, true },		// mFarmEquipment 15.7 x 8.8
		{ "MineMachinery", "Mine machinery", "ground", 12 * m, 6 * m, false },
		{ "APC", "APC", "ground", 12 * m, 6 * m, false },
		{ "Tank", "Tank", "ground", 12 * m, 6 * m, false },
		{ "Helicopter", "Helicopter", "space", 26, 19, true },				// mHelicopter 23.6 x 16.6
		{ "SpaceFighter", "Space fighter", "space", 32, 30.5, true },		// mSpacefighter 29.6 x 28.1
		{ "AdvSpaceFighter", "Advanced space fighter", "space", 34.5, 28, true },	// mSpaceFighter2 32.4 x 25.5
		{ "SpaceTransport", "Space transport", "space", 17 * m, 12 * m, false },
		{ "CommercialShip", "Commercial ship", "water", 53, 20, true },		// mCommercialShip 50.5 x 17.8
		{ "NavalShip", "Naval ship", "water", 24 * m, 12 * m, false },
		{ "SailBoat", "Sail boat", "water", 24 * m, 12 * m, false },
		{ "Submarine", "Submarine", "water", 24 * m, 12 * m, false },
		{ "SpaceRocket", "Space rocket", "rocket", 10 * m, 10 * m, false },
	};
	return list;
}

int TriPlan::StationOfBay(int bay) const
{
	for(int i = 0; bay > 0 && i < stations.size(); ++i)
		if(stations.at(i).type == "firecontrol" && stations.at(i).bay == bay)
			return i;
	return -1;
}

int TriPlan::EmitterOfBay(int bay) const
{
	for(int i = 0; bay > 0 && i < emitters.size(); ++i)
		if(emitters.at(i).weapon && !emitters.at(i).marking && emitters.at(i).bay == bay)
			return i;
	return -1;
}

double TriPlan::TallFeet(int deck, double x, double y) const
{
	double clear = ClearFeet(deck);
	for(int up = 1; x >= 0 && y >= 0 && deck + up < m_decks; ++up)
	{
		const int r = RoomAtPoint(deck + up, x, y);
		if(r < 0 || !IsOpenToDeckBelowType(rooms.at(r).type))
			break;
		clear = up * deckFeet + deckFeet - floorFeet;
	}
	return clear;
}

double TriPlan::HoloMostFeet(int deck, const QString& place, double x, double y) const
{
	// .1 ft of pad, the hologram .25 ft over it, .3 ft left under the ceiling.
	const double clear = TallFeet(deck, x, y);
	if(place == "floating")
		return qMin(clear - .1 - .5, clear - .1 - .6);		// Halfway up: half its size either way.
	return clear - .65 - (place == "table" ? kHoloTableFeet : 0);
}

double TriPlan::HoloLiftFeet(const PlanHolo& h, double size) const
{
	if(h.place != "floating")
		return 0;
	const double clear = TallFeet(h.deck, h.x, h.y) - .1;		// Over the pad.
	if(h.height <= 0)
		return clear / 2;
	return qMax(size / 2 + .3, qMin(qMin(h.height, clear - .3 - size / 2), 99.0));
}

double TriPlan::RaisedFeet(const PlanStation& st) const
{
	const int room = st.raised > 0 ? RoomAtPoint(st.deck, st.x, st.y) : -1;
	return room >= 0 && !rooms.at(room).bridgeLayout.isEmpty() ? st.raised : 0;
}

bool TriPlan::HoloTableAt(const TriRef& t) const
{
	const QPointF c = TriCentre(t);
	for(const PlanHolo& h : holos)
	{
		if(h.deck != t.deck || h.place != "table" || h.skip)
			continue;
		const QPointF d = c - CellPointToWorld(h.x, h.y);
		if(qMax(fabs(d.x()), fabs(d.y())) < h.size / 2 + 1.5)
			return true;
	}
	return false;
}

int TriPlan::NextWeaponBay() const
{
	int top = 0;
	for(const PlanStation& st : stations)
		if(st.type == "firecontrol")
			top = qMax(top, st.bay);
	return top + 1;
}

int TriPlan::TidyWeaponBays()
{
	QSet<int> seen;
	for(PlanStation& st : stations)
	{
		if(st.type != "firecontrol")
		{
			st.bay = 0;
			continue;
		}
		if(st.bay <= 0 || seen.contains(st.bay))
			st.bay = 0;
		else
			seen.insert(st.bay);
	}
	for(PlanStation& st : stations)
		if(st.type == "firecontrol" && st.bay == 0)
		{
			st.bay = NextWeaponBay();
			seen.insert(st.bay);
		}
	int lost = 0;
	QSet<int> taken;
	for(PlanEmitter& e : emitters)
		if(e.bay > 0 && (!e.weapon || e.marking || !seen.contains(e.bay) || taken.contains(e.bay)))
		{
			e.bay = 0;
			++lost;
		}
		else if(e.bay > 0)
			taken.insert(e.bay);
	return lost;
}

int ParkingFacing(const PlanParking& spot)
{
	return spot.across ? (spot.reversed ? 3 : 1) : (spot.reversed ? 0 : 2);
}

void SetParkingFacing(PlanParking& spot, int facing)
{
	facing = ((facing % 4) + 4) % 4;
	spot.across = facing % 2 == 1;
	spot.reversed = facing == 0 || facing == 3;
}

const char* ParkingFacingName(int facing)
{
	static const char* names[] = { "fore", "port", "aft", "starboard" };
	return names[((facing % 4) + 4) % 4];
}

int ParkingFacingFromName(const QString& name)
{
	for(int i = 0; i < 4; ++i)
		if(name.compare(ParkingFacingName(i), Qt::CaseInsensitive) == 0)
			return i;
	return -1;
}

const PlanVehicle* FindPlanVehicle(const QString& key)
{
	for(const PlanVehicle& v : PlanVehicles())
		if(key.compare(v.key, Qt::CaseInsensitive) == 0)
			return &v;
	return 0;
}

QPointF TriPlan::ParkingSize(const PlanParking& p) const
{
	// AuScGroundVehicleParkingSpot / AuScSpaceVehicleParkingSpot::Icon*.
	const double feet = 3.2808399;
	if(const PlanVehicle* v = p.vehicle.isEmpty() ? 0 : FindPlanVehicle(p.vehicle))
		return p.across ? QPointF(v->width, v->length) : QPointF(v->length, v->width);
	if(p.spacecraft)
		return QPointF(238., 238.);	// AuScSpacecraftParkingSpot: GroundSpawnSizeLimit each way.
	if(p.recovery)
		return QPointF(0, 0);		// A point: its runway runs out from it (RecoveryRunway).
	if(p.launcher)
		return p.across ? QPointF(12 * feet, 17 * feet) : QPointF(17 * feet, 12 * feet);	// AuScSpaceVehicleLauncher::Icon*.
	const QPointF size = p.rocket ? QPointF(10 * feet, 10 * feet) : p.water ? QPointF(24 * feet, 12 * feet)
			: p.space ? QPointF(17 * feet, 12 * feet) : QPointF(12 * feet, 6 * feet);
	return p.across ? QPointF(size.y(), size.x()) : size;
}

bool TriPlan::ParkingFits(const PlanParking& p) const
{
	const QPointF centre = Corner(p.cx, p.cy), half = ParkingSize(p) / 2.0;
	if(p.recovery)
		return p.deck >= 0 && p.deck < Decks() && p.cx >= 0 && p.cx <= m_width && p.cy >= 0 && p.cy <= m_depth;
	if(p.spacecraft)
	{
		// Anywhere on the grid, as long as it keeps clear of the other
		// landing spots on its deck.
		if(p.deck < 0 || p.deck >= Decks() || p.cx < 0 || p.cx > m_width || p.cy < 0 || p.cy > m_depth)
			return false;
		for(const PlanParking& o : parking)
		{
			if(!o.spacecraft || o.deck != p.deck || (o.cx == p.cx && o.cy == p.cy))
				continue;
			const QPointF oc = Corner(o.cx, o.cy), oh = ParkingSize(o) / 2.0;
			if(qAbs(oc.x() - centre.x()) < oh.x() + half.x() - .01 && qAbs(oc.y() - centre.y()) < oh.y() + half.y() - .01)
				return false;
		}
		return true;
	}
	// A building's spot may also lie outside, all of it: on the ground on
	// deck 1, or on a roof (over the hull of the deck below) higher up.
	if(IsBuilding() && p.deck >= 0 && p.deck < Decks())
	{
		bool outside = true, under = true, any = false;
		for(int cy = 0; cy < m_depth; ++cy)
			for(int cx = 0; cx < m_width; ++cx)
			{
				const QPointF lo = Corner(cx, cy), hi = Corner(cx + 1, cy + 1);
				const double slack = cellFeet * .25;
				if(hi.x() <= centre.x() - half.x() + slack || lo.x() >= centre.x() + half.x() - slack ||
						hi.y() <= centre.y() - half.y() + slack || lo.y() >= centre.y() + half.y() - slack)
					continue;
				any = true;
				for(int k = 0; k < 4; ++k)
				{
					outside = outside && !Hull(TriRef(p.deck, cx, cy, k));
					under = under && (p.deck == 0 || Hull(TriRef(p.deck - 1, cx, cy, k)));
				}
			}
		const QPointF lo = Corner(0, 0), hi = Corner(m_width, m_depth);
		const bool onGrid = centre.x() - half.x() >= lo.x() - .01 && centre.y() - half.y() >= lo.y() - .01 &&
				centre.x() + half.x() <= hi.x() + .01 && centre.y() + half.y() <= hi.y() + .01;
		if(any && onGrid && outside && under)
			return true;
	}
	int room = -2;
	// Every cell the spot covers (less a little slack at its edges) has to be
	// a whole cell of the same room.
	for(int cy = 0; cy < m_depth; ++cy)
		for(int cx = 0; cx < m_width; ++cx)
		{
			const QPointF lo = Corner(cx, cy), hi = Corner(cx + 1, cy + 1);
			const double slack = cellFeet * .25;
			if(hi.x() <= centre.x() - half.x() + slack || lo.x() >= centre.x() + half.x() - slack ||
					hi.y() <= centre.y() - half.y() + slack || lo.y() >= centre.y() + half.y() - slack)
				continue;
			const int r = CellRoom(p.deck, cx, cy);
			if(r < 0 || (room != -2 && r != room))
				return false;
			room = r;
		}
	return room >= 0;
}

int TriPlan::LadderAt(int deck, int cx, int cy) const
{
	for(int i = 0; i < ladders.size(); ++i)
		if(ladders.at(i).deck == deck && ladders.at(i).cx == cx && ladders.at(i).cy == cy)
			return i;
	return -1;
}

int TriPlan::SkylightAt(int deck, int cx, int cy) const
{
	for(int i = 0; i < skylights.size(); ++i)
		if(skylights.at(i).deck == deck && skylights.at(i).cx == cx && skylights.at(i).cy == cy)
			return i;
	return -1;
}

int TriPlan::SkylightOn(const TriRef& t) const
{
	for(int i = 0; i < skylights.size(); ++i)
	{
		const PlanSkylight& w = skylights.at(i);
		if(w.deck == t.deck && w.cx == t.cx && w.cy == t.cy && (w.k < 0 || w.k == t.k))
			return i;
	}
	return -1;
}

bool TriPlan::SkylightFits(const PlanSkylight& window) const
{
	// A canopy may also reach over hull next to its room (a fighter's canopy
	// runs on over the nose); the build gives it the room it joins.
	const bool canopyOverHull = window.shape == "canopy" && !window.floor &&
			(window.k >= 0 ? Hull(TriRef(window.deck, window.cx, window.cy, window.k))
				: Hull(TriRef(window.deck, window.cx, window.cy, 0)) && Hull(TriRef(window.deck, window.cx, window.cy, 1)) &&
				  Hull(TriRef(window.deck, window.cx, window.cy, 2)) && Hull(TriRef(window.deck, window.cx, window.cy, 3)));
	if(!canopyOverHull && (window.k >= 0 ? Room(TriRef(window.deck, window.cx, window.cy, window.k)) < 0
			: CellRoom(window.deck, window.cx, window.cy) < 0))
		return false;
	const int step = window.floor ? -1 : 1;
	for(int d = window.deck + step; d >= 0 && d < m_decks; d += step)
		for(int k = 0; k < 4; ++k)
			if((window.k < 0 || k == window.k) && Room(TriRef(d, window.cx, window.cy, k)) >= 0)
				return false;
	return true;
}

bool TriPlan::SkylightIsHull(const PlanSkylight& window) const
{
	return window.shape == "hull" || window.shape == "canopy" || (window.shape.isEmpty() && windowStyle == "hull");
}

int TriPlan::Flip(bool foreAft, bool portStarboard, bool upsideDown, int deck)
{
	if(deck >= 0)
		upsideDown = false;
	if(!foreAft && !portStarboard && !upsideDown)
		return 0;
	const int before = ladders.size() + hatches.size() + skylights.size() + stairs.size() + parking.size();
	// Upside down is a half turn about x: y is mirrored as well as z.
	const bool my = portStarboard != upsideDown;
	auto flipped = [&](int d) { return deck < 0 || d == deck; };
	auto newDeck = [&](int d) { return upsideDown ? m_decks - 1 - d : d; };
	auto side = [&](int k) {
		if(foreAft && (k == TRI_E || k == TRI_W))
			return k == TRI_E ? int(TRI_W) : int(TRI_E);
		if(my && (k == TRI_N || k == TRI_S))
			return k == TRI_N ? int(TRI_S) : int(TRI_N);
		return k;
	};
	auto cellX = [&](int cx) { return foreAft ? m_width - 1 - cx : cx; };
	auto cellY = [&](int cy) { return my ? m_depth - 1 - cy : cy; };
	// One mirror turns the corners of a triangle the other way round: its two
	// diagonals (edges 1 and 2) swap.
	const bool reversed = (foreAft ? 1 : 0) + (my ? 1 : 0) == 1;

	QVector<QVector<quint8> > hull = m_hull, paint = m_paint;
	QVector<QVector<qint16> > room = m_room;
	for(int d = 0; d < m_decks; ++d)
	{
		if(!flipped(d))
			continue;
		const int nd = newDeck(d);
		for(int cy = 0; cy < m_depth; ++cy)
			for(int cx = 0; cx < m_width; ++cx)
				for(int k = 0; k < 4; ++k)
				{
					const int from = Index(cx, cy, k), to = Index(cellX(cx), cellY(cy), side(k));
					hull[nd][to] = m_hull[d][from];
					paint[nd][to] = m_paint[d][from];
					room[nd][to] = m_room[d][from];
				}
	}
	m_hull = hull;
	m_paint = paint;
	m_room = room;
	for(QList<PlanDoor>* list : { &doors, &windows })
		for(PlanDoor& door : *list)
			if(flipped(door.deck))
			{
				door.deck = newDeck(door.deck);
				door.cx = cellX(door.cx);
				door.cy = cellY(door.cy);
				door.side = side(door.side);
				if(reversed && door.edge != 0)
					door.edge = 3 - door.edge;
				for(QPointF& b : door.buttons)
					b = QPointF(foreAft ? 8 * m_width - b.x() : b.x(), my ? 8 * m_depth - b.y() : b.y());
			}
	for(PlanEmitter& e : emitters)
		if(flipped(e.deck))
		{
			e.deck = newDeck(e.deck);
			e.cx = cellX(e.cx);
			e.cy = cellY(e.cy);
			e.k = side(e.k);
		}
	{
		// Plan space is centred on the grid; upside down mirrors the height
		// of all the decks.
		const float sx = foreAft ? -1.f : 1.f, sy = my ? -1.f : 1.f, sz = upsideDown ? -1.f : 1.f;
		const float top = float(m_decks * deckFeet);
		TransformStrokes([=](const QVector3D& p) {
				return QVector3D(p.x() * sx, p.y() * sy, upsideDown ? top - p.z() : p.z()); },
			[=](const QVector3D& v) { return QVector3D(v.x() * sx, v.y() * sy, v.z() * sz); },
			[&](const PlanStamp& s) { return deck < 0 || DeckAt(s.at.z()) == deck; });
	}
	// Placed by hand: points in cells, and the way they face.
	auto flipYaw = [&](double yaw) {
		if(foreAft)
			yaw = 180 - yaw;
		if(my)
			yaw = -yaw;
		return fmod(yaw + 720, 360);
	};
	for(PlanArea& a : areas)
		if(flipped(a.deck))
		{
			a.deck = newDeck(a.deck);
			if(foreAft)
			{
				const int x0 = m_width - a.cx1, x1 = m_width - a.cx0;
				a.cx0 = x0;
				a.cx1 = x1;
			}
			if(my)
			{
				const int y0 = m_depth - a.cy1, y1 = m_depth - a.cy0;
				a.cy0 = y0;
				a.cy1 = y1;
			}
		}
	for(PlanProp& pr : props)
		if(flipped(pr.deck))
		{
			pr.deck = newDeck(pr.deck);
			pr.x = foreAft ? m_width - pr.x : pr.x;
			pr.y = my ? m_depth - pr.y : pr.y;
		}
	for(PlanPiece& pc : pieces)
		if(flipped(pc.deck))
		{
			pc.deck = newDeck(pc.deck);
			pc.x = foreAft ? m_width - pc.x : pc.x;
			pc.y = my ? m_depth - pc.y : pc.y;
			pc.x2 = foreAft ? m_width - pc.x2 : pc.x2;
			pc.y2 = my ? m_depth - pc.y2 : pc.y2;
			// What goes to the left of its line stays on the same side of the
			// ship or wall: a fin leans the other way, wall detail runs back.
			if(reversed && pc.kind == "fin")
				pc.lean = -pc.lean;
			else if(reversed && (pc.kind == "flank" || pc.kind == "merlons" || pc.kind == "screen"))
			{
				std::swap(pc.x, pc.x2);
				std::swap(pc.y, pc.y2);
			}
		}
	for(PlanStation& st : stations)
		if(flipped(st.deck))
		{
			st.deck = newDeck(st.deck);
			st.x = foreAft ? m_width - st.x : st.x;
			st.y = my ? m_depth - st.y : st.y;
			st.yaw = flipYaw(st.yaw);
		}
	for(PlanBerth& b : berths)
		if(flipped(b.deck))
		{
			b.deck = newDeck(b.deck);
			b.x = foreAft ? m_width - b.x : b.x;
			b.y = my ? m_depth - b.y : b.y;
			b.yaw = flipYaw(b.yaw);
		}
	for(PlanPad& pad : pads)
		if(flipped(pad.deck))
		{
			pad.deck = newDeck(pad.deck);
			pad.x = foreAft ? m_width - pad.x : pad.x;
			pad.y = my ? m_depth - pad.y : pad.y;
		}
	for(PlanDisplay& d : displays)
		if(flipped(d.deck))
		{
			if(newDeck(d.deck) != d.deck)
			{
				// Upside down: from the ceiling's side.
				d.z = deckFeet - floorFeet - d.z;
				d.nz = -d.nz;
			}
			d.deck = newDeck(d.deck);
			d.x = foreAft ? m_width - d.x : d.x;
			d.y = my ? m_depth - d.y : d.y;
			d.nx = foreAft ? -d.nx : d.nx;
			d.ny = my ? -d.ny : d.ny;
		}
	for(PlanHolo& pad : holos)
		if(flipped(pad.deck))
		{
			pad.deck = newDeck(pad.deck);
			pad.x = foreAft ? m_width - pad.x : pad.x;
			pad.y = my ? m_depth - pad.y : pad.y;
		}
	for(PlanPath& path : paths)
		if(flipped(path.deck))
		{
			path.deck = newDeck(path.deck);
			path.ax = cellX(path.ax);
			path.ay = cellY(path.ay);
			path.ak = side(path.ak);
			path.bx = cellX(path.bx);
			path.by = cellY(path.by);
			path.bk = side(path.bk);
		}
	for(PlanParking& spot : parking)
		if(flipped(spot.deck))
		{
			// Centred on the corner at the cell's low x and y.
			spot.deck = newDeck(spot.deck);
			if(foreAft)
				spot.cx = m_width - spot.cx;
			if(my)
				spot.cy = m_depth - spot.cy;
			// The vehicle's front goes with it.
			if((foreAft && !spot.across) || (my && spot.across))
				spot.reversed = !spot.reversed;
		}
	// Straight lines run from grid corner to grid corner.
	for(PlanLine& line : lines)
		if(deck < 0 || (line.deck0 == deck && line.deck1 == deck))
		{
			line.deck0 = newDeck(line.deck0);
			line.deck1 = newDeck(line.deck1);
			if(foreAft)
			{
				line.x0 = m_width - line.x0;
				line.x1 = m_width - line.x1;
			}
			if(my)
			{
				line.y0 = m_depth - line.y0;
				line.y1 = m_depth - line.y1;
			}
		}
	// A ladder or a flight joins a deck and the one above it: flipped with a
	// whole plan; with one deck it no longer meets the other, and goes unless
	// it happens to fit (Tidy).
	for(PlanSkylight& window : skylights)
	{
		if(deck >= 0 && window.deck != deck)
			continue;
		if(deck < 0 && upsideDown)
			window.deck = m_decks - 1 - window.deck;
		if(upsideDown)
			window.floor = !window.floor;
		window.cx = cellX(window.cx);
		window.cy = cellY(window.cy);
		if(window.k >= 0)
			window.k = side(window.k);
	}
	if(deck < 0)
	{
		for(PlanLadder& ladder : ladders)
		{
			ladder.deck = upsideDown ? m_decks - 2 - ladder.deck : ladder.deck;
			ladder.cx = cellX(ladder.cx);
			ladder.cy = cellY(ladder.cy);
		}
		for(PlanHatch& hatch : hatches)
		{
			hatch.deck = upsideDown ? m_decks - 2 - hatch.deck : hatch.deck;
			hatch.cx = cellX(hatch.cx);
			hatch.cy = cellY(hatch.cy);
			// Ladder spots: 45-degree steps from starboard (PlanHatch).
			if(hatch.ladderAt >= 0 && foreAft)
				hatch.ladderAt = (8 - hatch.ladderAt) % 8;
			if(hatch.ladderAt >= 0 && my)
				hatch.ladderAt = (12 - hatch.ladderAt) % 8;
			if(hatch.rampSide >= 0)
				hatch.rampSide = side(hatch.rampSide);
		}
		if(upsideDown)
			stairs.clear();		// They would climb down; drawn again by hand.
		for(PlanStair& stair : stairs)
		{
			// One mirror turns left into right: the far lane becomes the first.
			if(reversed && stair.width > 1)
				StairCell(stair, 0, stair.cx, stair.cy, stair.width - 1);
			stair.cx = cellX(stair.cx);
			stair.cy = cellY(stair.cy);
			stair.side = side(stair.side);
		}
		if(model.IsSet())
		{
			// After an odd number of quarter turns, the plan's x is the
			// model's y (the mirrors come before the turns).
			const bool odd = model.quarterTurns % 2 == 1;
			if(foreAft)
				(odd ? model.mirrorY : model.mirrorX) = !(odd ? model.mirrorY : model.mirrorX);
			if(my)
				(odd ? model.mirrorX : model.mirrorY) = !(odd ? model.mirrorX : model.mirrorY);
			if(upsideDown)
			{
				model.mirrorZ = !model.mirrorZ;
				model.height = m_decks * deckFeet;
			}
		}
	}
	Tidy();
	return before - (ladders.size() + hatches.size() + skylights.size() + stairs.size() + parking.size());
}

int TriPlan::Rotate(bool clockwise, int deck, bool* grew)
{
	if(grew)
		*grew = false;
	auto drawn = [this](int d, int cx, int cy) {
		for(int k = 0; k < 4; ++k)
		{
			const int i = Index(cx, cy, k);
			if(m_hull[d][i] || m_room[d][i] >= 0)
				return true;
		}
		return false;
	};
	if(deck >= 0)
	{
		if(deck >= m_decks)
			return 0;
		// One deck turns in the grid it has: about the middle, which needs
		// the width and depth both even or both odd (or the deck would end
		// up half a cell off the others), and room for it turned.
		auto fits = [&]() {
			if((m_width - m_depth) % 2 != 0)
				return false;
			for(int cy = 0; cy < m_depth; ++cy)
				for(int cx = 0; cx < m_width; ++cx)
				{
					if(!drawn(deck, cx, cy))
						continue;
					const int nx = clockwise ? cy + (m_width - m_depth) / 2 : (m_width + m_depth) / 2 - 1 - cy;
					const int ny = clockwise ? (m_depth + m_width) / 2 - 1 - cx : cx + (m_depth - m_width) / 2;
					if(nx < 0 || ny < 0 || nx >= m_width || ny >= m_depth)
						return false;
				}
			return true;
		};
		if(!fits())
		{
			int size = qMax(m_width, m_depth);
			Resize(size + (size - m_width) % 2, size + (size - m_depth) % 2);
			if(grew)
				*grew = true;
		}
	}
	const int before = ladders.size() + hatches.size() + skylights.size() + stairs.size() + parking.size();
	const int w = m_width, h = m_depth;
	const int nw = deck >= 0 ? w : h, nh = deck >= 0 ? h : w;
	auto turned = [&](int d) { return deck < 0 || d == deck; };
	{
		// Clockwise seen from above: (x, y) to (y, -x), about the middle.
		auto turn = [clockwise](const QVector3D& p) {
			return clockwise ? QVector3D(p.y(), -p.x(), p.z()) : QVector3D(-p.y(), p.x(), p.z());
		};
		TransformStrokes(turn, turn, [&](const PlanStamp& s) { return deck < 0 || DeckAt(s.at.z()) == deck; });
	}
	// Cells, and points in cells (corners, eighths over 8).
	auto cellX = [&](int cx, int cy) { return clockwise ? cy + (nw - h) / 2 : (nw + h) / 2 - 1 - cy; };
	auto cellY = [&](int cx, int cy) { return clockwise ? (nh + w) / 2 - 1 - cx : cx + (nh - w) / 2; };
	auto point = [&](double x, double y) {
		return clockwise ? QPointF(y + (nw - h) / 2.0, (nh + w) / 2.0 - x) : QPointF((nw + h) / 2.0 - y, x + (nh - w) / 2.0);
	};
	// Seen from above, clockwise takes +x (E) to -y (S), S to W, W to N, N to E.
	auto side = [&](int k) { return clockwise ? (k + 3) % 4 : (k + 1) % 4; };
	auto inside = [&](int cx, int cy) { return cx >= 0 && cy >= 0 && cx < nw && cy < nh; };

	QVector<QVector<quint8> > hull(m_decks), paint(m_decks);
	QVector<QVector<qint16> > room(m_decks);
	for(int d = 0; d < m_decks; ++d)
	{
		if(!turned(d))
		{
			hull[d] = m_hull[d];
			paint[d] = m_paint[d];
			room[d] = m_room[d];
			continue;
		}
		hull[d].fill(0, nw * nh * 4);
		paint[d].fill(0, nw * nh * 4);
		room[d].fill(-1, nw * nh * 4);
		for(int cy = 0; cy < h; ++cy)
			for(int cx = 0; cx < w; ++cx)
			{
				const int nx = cellX(cx, cy), ny = cellY(cx, cy);
				if(!inside(nx, ny))
					continue;
				for(int k = 0; k < 4; ++k)
				{
					const int from = Index(cx, cy, k), to = (ny * nw + nx) * 4 + side(k);
					hull[d][to] = m_hull[d][from];
					paint[d][to] = m_paint[d][from];
					room[d][to] = m_room[d][from];
				}
			}
	}
	m_width = nw;
	m_depth = nh;
	m_hull = hull;
	m_paint = paint;
	m_room = room;
	// A turn keeps a triangle's corners in the same order round it, so the
	// diagonals (a window's 'edge') stay as they are.
	for(QList<PlanDoor>* list : { &doors, &windows })
		for(PlanDoor& door : *list)
			if(turned(door.deck))
			{
				const int cx = door.cx, cy = door.cy;
				door.cx = cellX(cx, cy);
				door.cy = cellY(cx, cy);
				door.side = side(door.side);
				for(QPointF& b : door.buttons)
					b = point(b.x() / 8.0, b.y() / 8.0) * 8.0;
			}
	for(PlanEmitter& e : emitters)
		if(turned(e.deck))
		{
			const int cx = e.cx, cy = e.cy;
			e.cx = cellX(cx, cy);
			e.cy = cellY(cx, cy);
			e.k = side(e.k);
		}
	// Placed by hand: points in cells; clockwise seen from above takes a
	// heading 90 degrees round from port towards fore.
	const double turnYaw = clockwise ? -90 : 90;
	for(PlanArea& a : areas)
		if(turned(a.deck))
		{
			const QPointF p0 = point(a.cx0, a.cy0), p1 = point(a.cx1, a.cy1);
			a.cx0 = qRound(qMin(p0.x(), p1.x()));
			a.cx1 = qRound(qMax(p0.x(), p1.x()));
			a.cy0 = qRound(qMin(p0.y(), p1.y()));
			a.cy1 = qRound(qMax(p0.y(), p1.y()));
		}
	for(PlanProp& pr : props)
		if(turned(pr.deck))
		{
			const QPointF q = point(pr.x, pr.y);
			pr.x = q.x();
			pr.y = q.y();
		}
	for(PlanPiece& pc : pieces)
		if(turned(pc.deck))
		{
			const QPointF q = point(pc.x, pc.y), q2 = point(pc.x2, pc.y2);
			pc.x = q.x();
			pc.y = q.y();
			pc.x2 = q2.x();
			pc.y2 = q2.y();
		}
	for(PlanStation& st : stations)
		if(turned(st.deck))
		{
			const QPointF q = point(st.x, st.y);
			st.x = q.x();
			st.y = q.y();
			st.yaw = fmod(st.yaw + turnYaw + 720, 360);
		}
	for(PlanBerth& b : berths)
		if(turned(b.deck))
		{
			const QPointF q = point(b.x, b.y);
			b.x = q.x();
			b.y = q.y();
			b.yaw = fmod(b.yaw + turnYaw + 720, 360);
		}
	for(PlanPad& pad : pads)
		if(turned(pad.deck))
		{
			const QPointF q = point(pad.x, pad.y);
			pad.x = q.x();
			pad.y = q.y();
		}
	for(PlanDisplay& d : displays)
		if(turned(d.deck))
		{
			const QPointF q = point(d.x, d.y), way = point(d.x + d.nx, d.y + d.ny) - q;
			d.x = q.x();
			d.y = q.y();
			d.nx = way.x();
			d.ny = way.y();
		}
	for(PlanHolo& pad : holos)
		if(turned(pad.deck))
		{
			const QPointF q = point(pad.x, pad.y);
			pad.x = q.x();
			pad.y = q.y();
		}
	for(PlanPath& path : paths)
		if(turned(path.deck))
		{
			const int ax = path.ax, ay = path.ay, bx = path.bx, by = path.by;
			path.ax = cellX(ax, ay);
			path.ay = cellY(ax, ay);
			path.ak = side(path.ak);
			path.bx = cellX(bx, by);
			path.by = cellY(bx, by);
			path.bk = side(path.bk);
		}
	for(PlanSkylight& window : skylights)
		if(turned(window.deck))
		{
			const int cx = window.cx, cy = window.cy;
			window.cx = cellX(cx, cy);
			window.cy = cellY(cx, cy);
			if(window.k >= 0)
				window.k = side(window.k);
		}
	for(PlanParking& spot : parking)
		if(turned(spot.deck))
		{
			// Centred on the corner at the cell's low x and y; its long side
			// turns from along x to across, or back.
			const QPointF q = point(spot.cx, spot.cy);
			spot.cx = qRound(q.x());
			spot.cy = qRound(q.y());
			if(!spot.spacecraft)
				SetParkingFacing(spot, ParkingFacing(spot) + (clockwise ? -1 : 1));
		}
	for(PlanLine& line : lines)
		if(deck < 0 || (line.deck0 == deck && line.deck1 == deck))
		{
			const QPointF a = point(line.x0, line.y0), b = point(line.x1, line.y1);
			line.x0 = qRound(a.x());
			line.y0 = qRound(a.y());
			line.x1 = qRound(b.x());
			line.y1 = qRound(b.y());
		}
	// Ladders and stairs join two decks: turned with the whole plan; with one
	// deck they go unless they still fit (Tidy), as with Flip.
	if(deck < 0)
	{
		for(PlanLadder& ladder : ladders)
		{
			const int cx = ladder.cx, cy = ladder.cy;
			ladder.cx = cellX(cx, cy);
			ladder.cy = cellY(cx, cy);
		}
		for(PlanHatch& hatch : hatches)
		{
			const int cx = hatch.cx, cy = hatch.cy;
			hatch.cx = cellX(cx, cy);
			hatch.cy = cellY(cx, cy);
			if(hatch.ladderAt >= 0)
				hatch.ladderAt = (hatch.ladderAt + (clockwise ? 6 : 2)) % 8;
			if(hatch.rampSide >= 0)
				hatch.rampSide = side(hatch.rampSide);
		}
		for(PlanStair& stair : stairs)
		{
			const int cx = stair.cx, cy = stair.cy;
			stair.cx = cellX(cx, cy);
			stair.cy = cellY(cx, cy);
			stair.side = side(stair.side);
		}
		if(model.IsSet())
			model.quarterTurns = (model.quarterTurns + (clockwise ? 1 : 3)) % 4;
	}
	Tidy();
	return before - (ladders.size() + hatches.size() + skylights.size() + stairs.size() + parking.size());
}

int TriPlan::DisplayRoom(const PlanDisplay& d) const
{
	// A little into the room, off the wall it is on.
	return RoomAtPoint(d.deck, d.x + d.nx * .6 / cellFeet, d.y + d.ny * .6 / cellFeet);
}

DisplayPlane TriPlan::PlaneOf(const PlanDisplay& d) const
{
	DisplayPlane p;
	p.deck = d.deck;
	p.x = d.x;
	p.y = d.y;
	p.z = d.z;
	const bool view = d.kind == LiveViewKind;
	p.off = view ? .06 : PlanDisplay::OffFeet();
	p.width = d.width > 0 ? d.width : 8;
	p.height = p.width * PlanDisplay::Aspect();
	if(!view || d.width > 0 || std::fabs(d.nz) > .02)
		return p;
	const QPointF at = CellPointToWorld(d.x, d.y), out(d.nx, d.ny), along(-d.ny, d.nx);
	auto roomAt = [&](int deck, const QPointF& w) {
		TriRef t;
		return deck >= 0 && deck < m_decks && TriAt(deck, w, t) ? Room(t) : -1;
	};
	const int room = DisplayRoom(d);
	if(room < 0)
		return p;
	// The room's edge behind the surface: a panel or a round wall may stand before it.
	double back = -.6;
	while(back < 3 && roomAt(d.deck, at - out * back) == room)
		back += .05;
	if(back >= 3)
		return p;
	const QPointF edge = at - out * back;
	const double step = .1;
	// How far that wall runs to both sides, on a deck: from and to along it.
	auto run = [&](int deck, int inside, double& from, double& to) {
		QList<QPair<QPointF, QPointF> > gaps;
		for(const PlanDoor& door : doors)
			if(door.deck == deck)
			{
				QPointF a, b;
				EdgeEnds(TriRef(door.deck, door.cx, door.cy, door.side), 0, a, b);
				if(std::fabs(QPointF::dotProduct(a - edge, out)) < .3 && std::fabs(QPointF::dotProduct(b - edge, out)) < .3)
					gaps << qMakePair(a, b);
			}
		auto wall = [&](double s) {
			const QPointF w = edge + along * s;
			if(roomAt(deck, w + out * .15) != inside || roomAt(deck, w - out * .15) == inside)
				return false;
			for(const auto& g : gaps)
			{
				const double a = QPointF::dotProduct(g.first - edge, along), b = QPointF::dotProduct(g.second - edge, along);
				if(s > qMin(a, b) - .05 && s < qMax(a, b) + .05)
					return false;
			}
			return true;
		};
		from = to = 0;
		if(!wall(0))
			return false;
		while(from > -300 && wall(from - step))
			from -= step;
		while(to < 300 && wall(to + step))
			to += step;
		return true;
	};
	double from, to;
	if(!run(d.deck, room, from, to) || to - from < 1)
		return p;
	auto open = [&](int r) { return r >= 0 && IsOpenToDeckBelowType(rooms.at(r).type); };
	const QPointF before = edge + along * ((from + to) / 2) + out * .15;
	auto same = [&](int deck, int inside) {
		double a, b;
		return run(deck, inside, a, b) && std::fabs(a - from) < .25 && std::fabs(b - to) < .25;
	};
	int low = d.deck, high = d.deck;
	for(int r = room; open(r) && low > 0; --low)
	{
		r = roomAt(low - 1, before);
		if(r < 0 || !same(low - 1, r))
			break;
	}
	for(; high + 1 < m_decks; ++high)
	{
		const int r = roomAt(high + 1, before);
		if(!open(r) || !same(high + 1, r))
			break;
	}
	const double inset = .1, top = (high - low) * deckFeet + ClearFeet(high);
	const QPointF middle = at + along * ((from + to) / 2);
	const QPointF cell = (middle - CellPointToWorld(0, 0)) / cellFeet;
	p.x = cell.x();
	p.y = cell.y();
	p.deck = low;
	p.decks = high - low + 1;
	p.width = to - from - 2 * inset;
	p.height = top - 2 * inset;
	p.z = top / 2;
	p.whole = true;
	return p;
}

int TriPlan::RoomAtPoint(int deck, double x, double y) const
{
	TriRef t;
	if(deck < 0 || deck >= m_decks || !TriAt(deck, CellPointToWorld(x, y), t))
		return -1;
	return Room(t);
}

QList<QPair<QString, QString> > TriPlan::BuildKinds()
{
	return {
		{ "doors", "Doors" }, { "doorButtons", "Door buttons" }, { "innerWindows", "Windows between rooms" },
		{ "balconies", "Balconies" }, { "openings", "Openings, shields and shield doors" }, { "windows", "Windows" }, { "skylights", "Ceiling windows" },
		{ "liveries", "Livery cuts (liveries are plain paint without)" }, { "ladders", "Ladders" }, { "hatches", "Doors in floors and ceilings" }, { "stairs", "Stairs and ramps" },
		{ "lines", "Straight edges and slopes of the hull" },
		{ "ramps", "Ramps and ladders down from hull doors" }, { "parking", "Vehicle parking and landing spots" },
		{ "contrails", "Contrail emitters" }, { "weapons", "Weapon emitters" }, { "markings", "Flags and names placed on the plan (older plans)" },
		{ "stations", "Stations" }, { "berths", "Berths" }, { "pads", "Transporter pads" }, { "holograms", "Hologram tables and pads" }, { "displays", "Holographic displays placed by hand" },
		{ "systems", "System volumes and service panels" }, { "paths", "Walk paths" }, { "decals", "Decals, flags and names on the hull" },
		{ "strokes", "Paint brushed in the 3D view" } };
}

template<typename T> static void DropSkipped(QList<T>& list)
{
	for(int k = list.size() - 1; k >= 0; --k)
		if(list.at(k).skip)
			list.removeAt(k);
}

const double TriPlan::kFighterCellFeet = 2.5;
const double TriPlan::kFighterDeckFeet = 4.5;

void TriPlan::MakeFighter(bool sizes)
{
	mode = "fighter";
	templateKey = "fighter";
	ftlDrive = "none";
	windowStyle = "hull";
	autoBerths = false;		// No room for a bed in a cockpit; one can be placed by hand (Crew step).
	if(sizes)
	{
		cellFeet = kFighterCellFeet;
		deckFeet = kFighterDeckFeet;
		floorFeet = .5;
		skinFeet = .5;
		smoothing = 0;
		windowSillFeet = 1.0;
		windowTopFeet = 3.5;
	}
	bool cockpit = false;
	for(const PlanRoom& r : rooms)
		cockpit = cockpit || r.type == "Bridge";
	if(!cockpit)
	{
		PlanRoom r;
		r.type = "Bridge";
		r.label = "Cockpit";
		r.colour = QColor(90, 140, 220);
		rooms << r;
	}
}

void TriPlan::MakeBuilding(const QString& buildingTemplate, bool sizes)
{
	mode = "building";
	building = BuildingBrief();
	ApplyBuildingTemplate(building, buildingTemplate.isEmpty() ? QString("office_block") : buildingTemplate);
	building.rooms.clear();				// The rooms are drawn.
	ftlDrive = "none";
	leaveOut.clear();
	autoBerths = false;
	autoStations = false;
	hullDoorExit = "auto";
	if(sizes)
	{
		cellFeet = 5.0;
		deckFeet = 12.0;
		floorFeet = 1.0;
		skinFeet = 1.0;
		smoothing = 0;
		hullStyle = "classic";
	}
}

TriPlan TriPlan::ForBuild() const
{
	TriPlan plan = *this;
	const QStringList& out = buildLeaveOut;
	// Textured colours: a palette slot each (one for the same texture), from
	// the top down, past the slotOf a new design uses (0 to 2 and 5; slot 1
	// is the construction material). Rooms and doors take theirs from the
	// bottom up, decals from the top down past those in use.
	{
		QHash<QString, int> slotOf;
		int next = 14;		// SCTEXI_Count - 1: the palette has 15 slots, 0 to 14.
		for(PlanPaint& p : plan.palette)
		{
			p.slot = -1;
			if(!p.HasTexture())
				continue;
			const QString key = p.texLib >= 0 ? QString("lib:%1").arg(p.texLib) : "file:" + p.texFile;
			if(!slotOf.contains(key))
			{
				while(next == 5)
					--next;
				if(next < 3)
					continue;		// Out of slots: plain paint (the build says so).
				slotOf.insert(key, next--);
			}
			p.slot = slotOf.value(key);
		}
	}
	// A fighter's cockpit under glass that follows the hull is a canopy: with
	// ceiling windows the frame round the opening stood between the pilot's
	// eye and the nose (the user, 27 December 2026). A flat pane stays one.
	if(plan.IsFighter())
	{
		QSet<QPair<int, int> > glazed;		// (deck and row, column).
		for(const PlanSkylight& w : plan.skylights)
			glazed.insert(qMakePair(w.deck * 100000 + w.cy, w.cx));
		QMap<int, int> foremost;			// By deck and row, of those turned into canopy.
		for(PlanSkylight& w : plan.skylights)
		{
			if(w.skip || w.floor || w.shape == "canopy" || !SkylightIsHull(w))
				continue;
			const int room = w.k >= 0 ? Room(TriRef(w.deck, w.cx, w.cy, w.k)) : CellRoom(w.deck, w.cx, w.cy);
			if(room < 0 || room >= rooms.size() || rooms.at(room).type != "Bridge")
				continue;
			w.shape = "canopy";
			const int row = w.deck * 100000 + w.cy;
			foremost[row] = qMax(foremost.value(row, -1), w.cx);
		}
		// On over the nose, about 5 ft: a model's bubble runs on ahead of the
		// cockpit's cells, and what is left of it there is a wall ahead.
		const int further = qBound(1, qRound(5.0 / cellFeet), 4);
		for(auto it = foremost.constBegin(); it != foremost.constEnd(); ++it)
			for(int c = 1; c <= further; ++c)
			{
				PlanSkylight w;
				w.deck = it.key() / 100000;
				w.cy = it.key() % 100000;
				w.cx = it.value() + c;
				w.shape = "canopy";
				if(glazed.contains(qMakePair(it.key(), w.cx)) || !SkylightFits(w))
					break;
				plan.skylights << w;
				if(c > 1)
					continue;
				// A window in the front wall under it would only look into the nose.
				for(int k = plan.windows.size() - 1; k >= 0; --k)
				{
					const PlanDoor& front = plan.windows.at(k);
					const TriRef in(front.deck, front.cx, front.cy, front.side);
					const TriRef out = AcrossCellEdge(front.deck, front.cx, front.cy, front.side);
					const bool here = (in.cx == w.cx && in.cy == w.cy && Valid(out) && out.cx == it.value() && out.cy == w.cy) ||
							(in.cx == it.value() && in.cy == w.cy && Valid(out) && out.cx == w.cx && out.cy == w.cy);
					if(front.deck == w.deck && here)
						plan.windows.removeAt(k);
				}
			}
	}
	if(plan.IsFighter())
		plan.ftlDrive = "none";		// The FTL drive's least volume is more than a fighter's hull.
	DropSkipped(plan.doors);
	DropSkipped(plan.windows);
	DropSkipped(plan.ladders);
	DropSkipped(plan.hatches);
	DropSkipped(plan.lines);
	DropSkipped(plan.skylights);
	DropSkipped(plan.stairs);
	DropSkipped(plan.parking);
	DropSkipped(plan.areas);
	DropSkipped(plan.props);
	DropSkipped(plan.pieces);
	DropSkipped(plan.emitters);
	DropSkipped(plan.stations);
	DropSkipped(plan.berths);
	DropSkipped(plan.pads);
	DropSkipped(plan.holos);
	DropSkipped(plan.displays);
	DropSkipped(plan.paths);
	DropSkipped(plan.decals);
	if(out.contains("decals"))
		plan.decals.clear();
	if(out.contains("strokes"))
		plan.strokes.clear();
	for(int k = plan.doors.size() - 1; k >= 0; --k)
	{
		const QString& kind = plan.doors.at(k).kind;
		if((kind.isEmpty() && out.contains("doors")) || (kind == "window" && out.contains("innerWindows"))
				|| (kind == "balcony" && out.contains("balconies"))
				|| ((kind == "open" || kind == "shield" || kind == "shieldDoor") && out.contains("openings")))
			plan.doors.removeAt(k);
		else if(out.contains("doorButtons"))
			plan.doors[k].buttons.clear();
	}
	if(out.contains("windows"))
		plan.windows.clear();
	if(out.contains("skylights"))
		plan.skylights.clear();
	if(out.contains("liveries"))
		for(PlanPaint& p : plan.palette)
			p.livery = false;
	if(out.contains("ladders"))
		plan.ladders.clear();
	if(out.contains("hatches"))
		plan.hatches.clear();
	if(out.contains("lines"))
		plan.lines.clear();
	if(out.contains("stairs"))
		plan.stairs.clear();
	if(out.contains("ramps"))
	{
		plan.hullDoorExit = "none";
		for(PlanDoor& d : plan.doors)
			d.exit = "none";
	}
	if(out.contains("parking"))
		plan.parking.clear();
	for(int k = plan.emitters.size() - 1; k >= 0; --k)
	{
		const PlanEmitter& e = plan.emitters.at(k);
		if((e.marking && out.contains("markings")) || (!e.marking && e.weapon && out.contains("weapons"))
				|| (!e.marking && !e.weapon && out.contains("contrails")))
			plan.emitters.removeAt(k);
	}
	if(out.contains("stations"))
	{
		plan.stations.clear();
		plan.autoStations = false;
	}
	if(out.contains("berths"))
	{
		plan.berths.clear();
		plan.autoBerths = false;
	}
	if(out.contains("pads"))
	{
		plan.pads.clear();
		plan.autoPads = false;
	}
	if(out.contains("holograms"))
	{
		plan.holos.clear();
		plan.holoMap = "none";
	}
	if(out.contains("displays"))
		plan.displays.clear();
	if(out.contains("paths"))
	{
		plan.paths.clear();
		plan.autoPaths = false;
	}
	return plan;
}

double StairRunPerRise(const QString& kind, const QString& slope)
{
	if(kind == "ramp")
		return slope == "steep" ? 1.5 : slope == "gentle" ? 4.0 : 2.5;
	return slope == "steep" ? 1.1 : slope == "gentle" ? 2.0 : 1.4;
}

QString TriPlan::StationStyle() const
{
	if(bridgeStyle != "auto")
		return bridgeStyle;
	InteriorStyle style;
	if(FindInteriorStyle(interiorStyle, style) && !style.console.isEmpty())
		return style.console;
	return "hazeron";
}

int TriPlan::StairCells(const QString& kind, const QString& slope, double rise) const
{
	if(rise <= 0)
		rise = deckFeet;
	auto cells = [this, &kind, rise](const QString& s) {
		return qMax(2, int(ceil(rise * StairRunPerRise(kind, s) / cellFeet - 1e-6)));
	};
	// Steep and gentle are at least a cell shorter and longer than normal
	// (on a coarse grid they would round to the same length).
	const int normal = cells(QString());
	if(slope == "steep")
		return qMax(2, qMin(cells(slope), normal - 1));
	if(slope == "gentle")
		return qMax(cells(slope), normal + 1);
	return normal;
}

int TriPlan::StairCells(const PlanStair& stair) const
{
	// Outdoors from a building's ground: up through the skin under the floor
	// and the roof's skin as well.
	const double rise = StairOutdoor(stair) && IsBuilding() && stair.deck == 0 ? deckFeet + 2 * qMax(0.0, skinFeet) : deckFeet;
	return StairCells(stair.kind, stair.slope, rise);
}

void TriPlan::StairCell(const PlanStair& stair, int i, int& cx, int& cy, int lane) const
{
	// Up and to the left of up.
	const int ux = stair.side == TRI_E ? 1 : stair.side == TRI_W ? -1 : 0;
	const int uy = stair.side == TRI_N ? 1 : stair.side == TRI_S ? -1 : 0;
	cx = stair.cx + ux * i - uy * lane;
	cy = stair.cy + uy * i + ux * lane;
}

int TriPlan::StairAt(int deck, int cx, int cy) const
{
	for(int i = 0; i < stairs.size(); ++i)
	{
		if(stairs.at(i).deck != deck)
			continue;
		const PlanStair& st = stairs.at(i);
		for(int lane = 0; lane < qMax(1, st.width); ++lane)
			for(int j = 0; j < StairCells(st); ++j)
			{
				int x, y;
				StairCell(st, j, x, y, lane);
				if(x == cx && y == cy)
					return i;
			}
	}
	return -1;
}

bool TriPlan::StairFits(const PlanStair& stair, QString* why) const
{
	auto no = [why](const QString& text) {
		if(why)
			*why = text;
		return false;
	};
	const int n = StairCells(stair);
	const int lanes = qMax(1, stair.width);
	const QString what = stair.IsRamp() ? "ramp" : "stairs";
	const QString What = stair.IsRamp() ? "The ramp" : "The stairs";
	if(stair.width < 1 || stair.width > 3)
		return no(QString("%1 can be 1 to 3 cells wide.").arg(What));
	if(StairOutdoor(stair))
	{
		// Outdoors (#18): over cells with no hull on its deck nor the one
		// above, from somewhere to walk to somewhere to walk or a hull door.
		if(stair.deck < 0 || stair.deck >= m_decks)
			return no(QString("%1 is not on a deck.").arg(What));
		int x, y;
		auto inGrid = [this](int cx, int cy) { return cx >= 0 && cy >= 0 && cx < Width() && cy < Depth(); };
		auto open = [this](int deck, int cx, int cy) {
			if(deck >= m_decks)
				return true;
			for(int k = 0; k < 4; ++k)
				if(Hull(TriRef(deck, cx, cy, k)))
					return false;
			return true;
		};
		const int up = stair.deck + 1;
		const int topDoor = StairDoor(stair, true), footDoor = StairDoor(stair, false);
		for(int lane = 0; lane < lanes; ++lane)
		{
			for(int i = 0; i < n; ++i)
			{
				StairCell(stair, i, x, y, lane);
				if(!inGrid(x, y))
					return no(QString("%1 climbs %2 cells; it runs off the grid.").arg(What).arg(n));
				if(!open(stair.deck, x, y) || !open(up, x, y))
					return no(QString("%1 starts outside the hull, so it is outdoors: it needs %2 by %3 cells with no hull "
							"on its deck nor on the deck above.").arg(What).arg(n).arg(lanes));
				for(int j = 0; j < stairs.size(); ++j)
				{
					const PlanStair& other = stairs.at(j);
					if(other.deck == stair.deck && other.cx == stair.cx && other.cy == stair.cy && other.side == stair.side)
						continue;
					for(int d = -1; d <= 1; ++d)
						if(StairAt(stair.deck + d, x, y) == j)
							return no(QString("%1 would run into other stairs or a ramp.").arg(What));
				}
			}
			StairCell(stair, n, x, y, lane);
			if(!inGrid(x, y))
				return no(QString("%1 climbs %2 cells and lands on the next cell; that is off the grid.").arg(What).arg(n));
			if(topDoor < 0 && !WalkableAt(up, x, y))
				return no(QString("%1 (outdoors) runs %2 cells and comes out on the next %3, a deck up; %4 to be "
						"somewhere to walk (a roof, a walkway) or a room with a hull door facing it.")
						.arg(What).arg(n).arg(lanes == 1 ? "cell" : QString("%1 cells").arg(lanes))
						.arg(lanes == 1 ? "that cell has" : "they have"));
			StairCell(stair, -1, x, y, lane);
			if(footDoor < 0 && (!inGrid(x, y) || !WalkableAt(stair.deck, x, y)))
				return no(QString("%1 (outdoors) starts from the cell before its first: that has to be somewhere to "
						"walk (the ground of a building, a roof, a walkway) or a room with a hull door facing it.")
						.arg(What));
		}
		return true;
	}
	if(stair.deck < 0 || stair.deck + 1 >= m_decks)
		return no(QString("%1 goes up to the deck above; there is none.").arg(What));
	int x, y;
	StairCell(stair, 0, x, y);
	const int lower = CellRoom(stair.deck, x, y);
	StairCell(stair, n, x, y);
	const int upper = CellRoom(stair.deck + 1, x, y);
	for(int lane = 0; lane < lanes; ++lane)
	{
		StairCell(stair, n, x, y, lane);
		if(upper < 0 || CellRoom(stair.deck + 1, x, y) != upper)
			return no(QString("%1 climbs %2 cells and comes out on the next %3, on the deck above; %4 to be "
					"whole cells of one room.").arg(What).arg(n).arg(lanes == 1 ? "cell" : QString("%1 cells").arg(lanes))
					.arg(lanes == 1 ? "that cell has" : "they have"));
		for(int i = 0; i < n; ++i)
		{
			StairCell(stair, i, x, y, lane);
			if(lower < 0 || CellRoom(stair.deck, x, y) != lower)
				return no(QString("The %1 by %2 cells the %3 climbs over have to be whole cells of one room.")
						.arg(n).arg(lanes).arg(what));
			if(CellRoom(stair.deck + 1, x, y) != upper)
				return no(QString("On the deck above, the cells over the %1 have to be in the room it comes out in "
						"(the opening is cut through its floor).").arg(what));
			if(LadderAt(stair.deck, x, y) >= 0 || LadderAt(stair.deck + 1, x, y) >= 0)
				return no(QString("%1 would run into a ladder.").arg(What));
			for(int j = 0; j < stairs.size(); ++j)
			{
				const PlanStair& other = stairs.at(j);
				if(other.deck == stair.deck && other.cx == stair.cx && other.cy == stair.cy && other.side == stair.side)
					continue;
				for(int d = -1; d <= 1; ++d)
					if(StairAt(stair.deck + d, x, y) == j)
						return no(QString("%1 would run into other stairs or a ramp.").arg(What));
			}
		}
	}
	return true;
}

bool TriPlan::StairOutdoor(const PlanStair& stair) const
{
	int x, y;
	StairCell(stair, 0, x, y);
	if(x < 0 || y < 0 || x >= Width() || y >= Depth() || stair.deck < 0 || stair.deck >= m_decks)
		return false;
	for(int k = 0; k < 4; ++k)
		if(Hull(TriRef(stair.deck, x, y, k)))
			return false;
	return true;
}

bool TriPlan::WalkableAt(int level, int cx, int cy) const
{
	if(cx < 0 || cy < 0 || cx >= Width() || cy >= Depth() || level < 0 || level > m_decks)
		return false;
	auto hull = [&](int deck, int k) { return deck >= 0 && deck < m_decks && Hull(TriRef(deck, cx, cy, k)); };
	for(int k = 0; k < 4; ++k)
		if(hull(level, k))
			return false;
	if(IsBuilding() && level == 0)
		return true;
	for(const PlanArea& a : areas)
		if(!a.skip && a.deck == level && a.kind.startsWith("walkway") && cx >= a.cx0 && cx < a.cx1 && cy >= a.cy0 && cy < a.cy1)
			return true;
	if(!roofsWalkable)
		return false;
	for(int k = 0; k < 4; ++k)
		if(!hull(level - 1, k))
			return false;
	return true;
}

int TriPlan::StairDoor(const PlanStair& stair, bool top) const
{
	// The middle lane: the edge between the last cell of the run and the
	// landing (top), or between the cell before the run and its first (foot).
	const int lane = (qMax(1, stair.width) - 1) / 2;
	const int i = top ? StairCells(stair) : 0;
	const int deck = top ? stair.deck + 1 : stair.deck;
	if(deck >= m_decks)
		return -1;
	int x, y;
	StairCell(stair, i, x, y, lane);
	const int back = stair.side == TRI_E ? TRI_W : stair.side == TRI_W ? TRI_E : stair.side == TRI_N ? TRI_S : TRI_N;
	if(x < 0 || y < 0 || x >= Width() || y >= Depth())
		return -1;
	// The room is on the far side of that edge: the landing (top), the cell before (foot).
	int rx = x, ry = y;
	if(!top)
		StairCell(stair, -1, rx, ry, lane);
	if(rx < 0 || ry < 0 || rx >= Width() || ry >= Depth() || CellRoom(deck, rx, ry) < 0)
		return -1;
	const int door = DoorAt(deck, x, y, back);
	return door >= 0 && doors.at(door).Passable() ? door : -1;
}

int TriPlan::CellRoom(int deck, int cx, int cy) const
{
	const int room = Room(TriRef(deck, cx, cy, 0));
	for(int k = 1; k < 4; ++k)
		if(Room(TriRef(deck, cx, cy, k)) != room)
			return -1;
	return room;
}

double TriPlan::ClearFeet(int deck) const
{
	const double full = deckFeet - floorFeet;
	if(ceilingFeet <= 0 || ceilingFeet >= full)
		return full;
	for(int r = 0; r < rooms.size(); ++r)
		if(IsOpenToDeckBelowType(rooms.at(r).type))
			for(int d = qMax(0, deck); d <= deck + 1 && d < m_decks; ++d)
				if(m_room.at(d).contains(qint16(r)))
					return full;
	return ceilingFeet;
}

void TriPlan::Tidy()
{
	for(int d = 0; d < m_decks; ++d)
		for(int i = 0; i < m_hull[d].size(); ++i)
		{
			if(!m_hull[d][i])
				m_room[d][i] = -1;
			if(m_room[d][i] >= rooms.size())
				m_room[d][i] = -1;
			if(m_paint[d][i] >= palette.size())
				m_paint[d][i] = 0;
		}

	QList<PlanDoor> kept;
	for(const PlanDoor& door : doors)
	{
		const TriRef a(door.deck, door.cx, door.cy, door.side);
		const TriRef b = AcrossCellEdge(door.deck, door.cx, door.cy, door.side);
		if(!Valid(a) && !Valid(b))
			continue;
		if(Room(a) < 0 && Room(b) < 0)
			continue;			// A door has to lead out of a room.
		if(Room(a) == Room(b))
			continue;			// Not across a wall.
		if(!door.Passable() && (Room(a) < 0 || Room(b) < 0))
			continue;			// A window or a balcony between two rooms only.
		kept << door;
	}
	doors = kept;

	// A window looks out of a room: a room on one side, no room on the other.
	QList<PlanDoor> keptWindows;
	for(const PlanDoor& window : windows)
	{
		const TriRef a(window.deck, window.cx, window.cy, window.side);
		const TriRef b = Across(a, window.edge);
		if((Room(a) < 0) == (Room(b) < 0))
			continue;
		if(window.edge == 0 && DoorAt(window.deck, window.cx, window.cy, window.side) >= 0)
			continue;
		keptWindows << window;
	}
	windows = keptWindows;

	QList<PlanLadder> keptLadders;
	for(const PlanLadder& ladder : ladders)
		if(CellRoom(ladder.deck, ladder.cx, ladder.cy) >= 0 && CellRoom(ladder.deck + 1, ladder.cx, ladder.cy) >= 0)
			keptLadders << ladder;
	ladders = keptLadders;

	// A hatch needs a room on at least one side of the floor, and one per cell.
	QList<PlanHatch> keptHatches;
	for(const PlanHatch& hatch : hatches)
	{
		bool twice = false;
		for(const PlanHatch& k : keptHatches)
			twice = twice || (k.deck == hatch.deck && k.cx == hatch.cx && k.cy == hatch.cy);
		if(!twice && HatchFits(hatch.deck, hatch.cx, hatch.cy))
			keptHatches << hatch;
	}
	hatches = keptHatches;

	// A line has two different ends on the grid, on decks there are.
	QList<PlanLine> keptLines;
	for(const PlanLine& line : lines)
	{
		auto onGrid = [this](int d, int x, int y) { return d >= 0 && d < m_decks && x >= 0 && y >= 0 && x <= m_width && y <= m_depth; };
		if(!onGrid(line.deck0, line.x0, line.y0) || !onGrid(line.deck1, line.x1, line.y1))
			continue;
		if(line.x0 == line.x1 && line.y0 == line.y1)
			continue;		// Straight up: no slope to follow.
		keptLines << line;
	}
	lines = keptLines;

	// One at a time, so of two that cover the same triangle the first stays.
	const QList<PlanSkylight> allSkylights = skylights;
	skylights.clear();
	for(const PlanSkylight& window : allSkylights)
	{
		bool covered = false;
		for(int k = 0; k < 4 && !covered; ++k)
			covered = (window.k < 0 || k == window.k) && SkylightOn(TriRef(window.deck, window.cx, window.cy, k)) >= 0;
		if(!covered && SkylightFits(window))
			skylights << window;
	}

	// One at a time, so of two landing spots that overlap the first stays.
	const QList<PlanParking> allParking = parking;
	parking.clear();
	for(const PlanParking& spot : allParking)
		if(ParkingFits(spot))
			parking << spot;

	QList<PlanStair> keptStairs;
	for(const PlanStair& stair : stairs)
		if(StairFits(stair))
			keptStairs << stair;
	stairs = keptStairs;

	QList<PlanEmitter> keptEmitters;
	for(const PlanEmitter& e : emitters)
		if(Hull(TriRef(e.deck, e.cx, e.cy, e.k)))
			keptEmitters << e;
	emitters = keptEmitters;

	// Placed by hand: on the floor of a room, a path in one room.
	for(int k = stations.size() - 1; k >= 0; --k)
		if(RoomAtPoint(stations.at(k).deck, stations.at(k).x, stations.at(k).y) < 0)
			stations.removeAt(k);
	TidyWeaponBays();
	for(int k = berths.size() - 1; k >= 0; --k)
		if(RoomAtPoint(berths.at(k).deck, berths.at(k).x, berths.at(k).y) < 0)
			berths.removeAt(k);
	for(int k = pads.size() - 1; k >= 0; --k)
		if(RoomAtPoint(pads.at(k).deck, pads.at(k).x, pads.at(k).y) < 0)
			pads.removeAt(k);
	for(int k = holos.size() - 1; k >= 0; --k)
		if(RoomAtPoint(holos.at(k).deck, holos.at(k).x, holos.at(k).y) < 0)
			holos.removeAt(k);
	for(int k = displays.size() - 1; k >= 0; --k)
		if(DisplayRoom(displays.at(k)) < 0)
			displays.removeAt(k);
	for(int k = paths.size() - 1; k >= 0; --k)
	{
		const PlanPath& path = paths.at(k);
		const TriRef a(path.deck, path.ax, path.ay, path.ak), b(path.deck, path.bx, path.by, path.bk);
		if(!Valid(a) || !Valid(b) || Room(a) < 0 || Room(a) != Room(b))
			paths.removeAt(k);
	}
}

QJsonObject TriPlan::ToJson() const
{
	QJsonObject root;
	root["format"] = "shipgen-triplan";
	root["version"] = 1;
	root["name"] = name;
	root["template"] = templateKey;
	root["ftl"] = ftlDrive;
	// Every setting is written, also when it has its usual value: the plan
	// then builds the same in a later version whose defaults have changed.
	root["maneuverDrive"] = maneuverDrive;
	root["streamline"] = streamline;
	root["station"] = station;
	if(!mode.isEmpty())
		root["mode"] = mode;
	if(IsBuilding())
		root["building"] = BuildingBriefToJson(building);
	root["leaveOut"] = QJsonArray::fromStringList(leaveOut);
	root["fireControlModule"] = fireControlModule;
	root["cellFeet"] = cellFeet;
	root["deckFeet"] = deckFeet;
	root["floorFeet"] = floorFeet;
	root["skinFeet"] = skinFeet;
	root["smoothing"] = smoothing;
	root["panels"] = panels;
	if(model.IsSet())
	{
		QJsonObject m;
		m["file"] = model.file;
		m["yUp"] = model.yUp;
		m["turn"] = model.turn;
		m["flip"] = model.flip;
		m["centre"] = QJsonArray({ model.centre[0], model.centre[1], model.centre[2] });
		m["scale"] = model.scale;
		m["seal"] = model.sealFeet;
		m["asHull"] = model.asHull;
		if(model.sharp)
			m["sharp"] = true;
		if(model.hullFrom != "fit")
			m["hullFrom"] = model.hullFrom;
		if(model.fillHollow)
			m["fillHollow"] = true;
		if(model.quarterTurns)
			m["quarterTurns"] = model.quarterTurns;
		if(model.mirrorX || model.mirrorY || model.mirrorZ)
		{
			m["mirror"] = QJsonArray({ model.mirrorX, model.mirrorY, model.mirrorZ });
			m["height"] = model.height;
		}
		root["model"] = m;
	}
	root["maxFaces"] = maxFaces;
	if(ceilingFeet > 0)
		root["ceilingFeet"] = ceilingFeet;
	root["windowSill"] = windowSillFeet;
	root["windowTop"] = windowTopFeet;
	root["joinWindows"] = joinWindows;
	root["wallTexture"] = wallTex;
	root["floorTexture"] = floorTex;
	root["ceilingTexture"] = ceilingTex;
	root["doorTexture"] = doorTex;
	root["flatWindows"] = flatWindows;
	root["windowStyle"] = windowStyle.isEmpty() ? QString("flat") : windowStyle;
	root["hullWindowGlass"] = hullWindowGlass;
	root["windowLining"] = windowLining;
	root["canopyInside"] = canopyOpen ? "open" : "closed";
	root["pilotEye"] = pilotEyeFeet;
	if(shieldColour != QColor(70, 160, 255))
		root["shieldColour"] = shieldColour.name();
	if(shieldOpacity != .2)
		root["shieldOpacity"] = shieldOpacity;
	root["roofsWalkable"] = roofsWalkable;
	root["bridgeStyle"] = bridgeStyle;
	root["deskStanding"] = deskStanding;
	root["consoleHolo"] = consoleHolo;
	root["statusDisplays"] = statusDisplays;
	root["directionSigns"] = directionSigns;
	root["deckPlans"] = deckPlans;
	root["holoDisplays"] = holoDisplays;
	root["holoMap"] = holoMap;
	root["holoNavPlace"] = holoNavPlace;
	root["holoSensorPlace"] = holoSensorPlace;
	root["volumeGrid"] = volumeGrid;
	root["panelLines"] = panelLines;
	root["ceilingLights"] = ceilingLights;
	root["lightColour"] = ColourName(lightColour);
	root["lightStrength"] = lightStrength;
	root["lightRoomsDim"] = lightRoomsDim;
	root["interiorStyle"] = interiorStyle.isEmpty() ? QString("none") : interiorStyle;
	root["interiorShapes"] = interiorShapes;
	root["textureCompression"] = textureCompression;
	root["textureMaxSide"] = textureMaxSide;
	root["deskHeight"] = deskHeightFeet;
	{
		QJsonObject hand;
		for(const HandModuleKey& k : HandModuleKeys())
			hand[k.key] = double(handModules.*k.field);
		root["handModules"] = hand;
	}
	root["statsQuality"] = statsQuality;
	root["hullDoorExit"] = hullDoorExit;
	root["hullStyle"] = hullStyle;
	root["slopedDecks"] = slopedDecks;
	root["width"] = m_width;
	root["depth"] = m_depth;
	root["decks"] = m_decks;

	QJsonArray roomArray;
	for(const PlanRoom& r : rooms)
	{
		QJsonObject o;
		o["type"] = r.type;
		o["label"] = r.label;
		o["colour"] = ColourName(r.colour);
		if(r.wallTex >= 0)
			o["wallTexture"] = r.wallTex;
		if(r.floorTex >= 0)
			o["floorTexture"] = r.floorTex;
		if(r.ceilingTex >= 0)
			o["ceilingTexture"] = r.ceilingTex;
		if(r.carFeet > 0)
			o["carHeight"] = r.carFeet;
		if(r.lightColour.isValid())
			o["lightColour"] = ColourName(r.lightColour);
		if(!r.interiorStyle.isEmpty())
			o["interiorStyle"] = r.interiorStyle;
		if(!r.shapes.isEmpty())
			o["shapes"] = r.shapes;
		if(!r.bridgeLayout.isEmpty())
		{
			o["bridgeLayout"] = r.bridgeLayout;
			o["bridgeFore"] = r.bridgeRx;
			o["bridgeAcross"] = r.bridgeRy;
		}
		if((r.access & 15) != 15)
		{
			QJsonArray who;
			const char* names[4] = { "officers", "crew", "passengers", "troops" };
			for(int i = 0; i < 4; ++i)
				if(r.access & (1 << i))
					who.append(QString(names[i]));
			o["access"] = who;
		}
		roomArray.append(o);
	}
	root["rooms"] = roomArray;

	QJsonArray doorArray;
	for(const PlanDoor& d : doors)
	{
		QJsonObject o;
		o["deck"] = d.deck;
		o["x"] = d.cx;
		o["y"] = d.cy;
		o["side"] = d.side;
		if(d.row)
			o["row"] = d.row;
		if(d.tex >= 0)
			o["texture"] = d.tex;
		if(!d.exit.isEmpty())
			o["exit"] = d.exit;
		if(d.rampRun > 0)
			o["rampRun"] = d.rampRun;
		if(!d.kind.isEmpty())
			o["kind"] = d.kind;
		if(d.open)
			o["open"] = true;
		if(d.decksUp > 0)
			o["decksUp"] = d.decksUp;
		if(!d.buttons.isEmpty())
		{
			QJsonArray buttons;
			// Two decimals of an eighth are under a hundredth of a foot.
			for(const QPointF& b : d.buttons)
				buttons.append(QJsonArray{ std::round(b.x() * 100) / 100, std::round(b.y() * 100) / 100 });
			o["buttons"] = buttons;
		}
		if(d.skip)
			o["skip"] = true;
		doorArray.append(o);
	}
	root["doors"] = doorArray;

	QJsonArray windowArray;
	for(const PlanDoor& w : windows)
	{
		QJsonObject o;
		o["deck"] = w.deck;
		o["x"] = w.cx;
		o["y"] = w.cy;
		o["side"] = w.side;
		if(w.edge)
			o["edge"] = w.edge;
		if(w.row)
			o["row"] = w.row;
		if(!w.style.isEmpty())
			o["style"] = w.style;
		if(w.skip)
			o["skip"] = true;
		windowArray.append(o);
	}
	root["windows"] = windowArray;
	if(!labels.isEmpty())
	{
		QJsonArray labelArray;
		for(const PlanLabel& l : labels)
		{
			QJsonObject o;
			o["deck"] = l.deck;
			o["x"] = l.cx;
			o["y"] = l.cy;
			o["text"] = l.text;
			if(l.face >= 0)
				o["face"] = l.face;
			labelArray << o;
		}
		root["labels"] = labelArray;
	}

	QJsonArray ladderArray;
	for(const PlanLadder& l : ladders)
	{
		QJsonObject o;
		o["deck"] = l.deck;
		o["x"] = l.cx;
		o["y"] = l.cy;
		if(l.skip)
			o["skip"] = true;
		ladderArray.append(o);
	}
	root["ladders"] = ladderArray;

	QJsonArray lineArray;
	for(const PlanLine& l : lines)
	{
		QJsonObject o;
		o["deck"] = l.deck0;
		o["x"] = l.x0;
		o["y"] = l.y0;
		o["toDeck"] = l.deck1;
		o["toX"] = l.x1;
		o["toY"] = l.y1;
		if(l.skip)
			o["skip"] = true;
		lineArray.append(o);
	}
	root["lines"] = lineArray;

	QJsonArray hatchArray;
	for(const PlanHatch& h : hatches)
	{
		QJsonObject o;
		o["deck"] = h.deck;
		o["x"] = h.cx;
		o["y"] = h.cy;
		if(h.row)
			o["row"] = h.row;
		if(h.open)
			o["open"] = true;
		if(h.tex >= 0)
			o["texture"] = h.tex;
		if(!h.way.isEmpty())
			o["way"] = h.way;
		if(h.ladderAt >= 0)
			o["ladderAt"] = h.ladderAt;
		if(h.rampSide >= 0)
			o["rampSide"] = h.rampSide;
		if(h.skip)
			o["skip"] = true;
		hatchArray.append(o);
	}
	if(!hatchArray.isEmpty())
		root["hatches"] = hatchArray;

	QJsonArray skylightArray;
	for(const PlanSkylight& window : skylights)
	{
		QJsonObject o;
		o["deck"] = window.deck;
		o["x"] = window.cx;
		o["y"] = window.cy;
		if(window.k >= 0)
			o["k"] = window.k;
		if(window.floor)
			o["floor"] = true;
		if(!window.shape.isEmpty())
			o["shape"] = window.shape;
		if(window.skip)
			o["skip"] = true;
		skylightArray.append(o);
	}
	if(!skylightArray.isEmpty())
		root["skylights"] = skylightArray;

	QJsonArray parkingArray;
	for(const PlanParking& p : parking)
	{
		QJsonObject o;
		o["deck"] = p.deck;
		o["x"] = p.cx;
		o["y"] = p.cy;
		o["kind"] = !p.vehicle.isEmpty() ? "vehicle" : p.spacecraft ? "spacecraft" : p.rocket ? "rocket" : p.water ? "water"
				: p.launcher ? "launcher" : p.recovery ? "recovery" : p.space ? "space" : "ground";
		if(!p.vehicle.isEmpty())
			o["vehicle"] = p.vehicle;
		o["across"] = p.across;
		if(p.reversed)
			o["facing"] = ParkingFacingName(ParkingFacing(p));
		if(p.skip)
			o["skip"] = true;
		parkingArray.append(o);
	}
	root["parking"] = parkingArray;
	QJsonArray areaArray;
	for(const PlanArea& a : areas)
	{
		QJsonObject o;
		o["deck"] = a.deck;
		o["x0"] = a.cx0;
		o["y0"] = a.cy0;
		o["x1"] = a.cx1;
		o["y1"] = a.cy1;
		o["kind"] = a.kind;
		if(a.skip)
			o["skip"] = true;
		areaArray.append(o);
	}
	if(!areaArray.isEmpty())
		root["areas"] = areaArray;
	QJsonArray propArray;
	for(const PlanProp& pr : props)
	{
		QJsonObject o;
		o["deck"] = pr.deck;
		o["x"] = qRound(pr.x * 1000) / 1000.0;
		o["y"] = qRound(pr.y * 1000) / 1000.0;
		o["kind"] = pr.kind;
		if(pr.skip)
			o["skip"] = true;
		propArray.append(o);
	}
	if(!propArray.isEmpty())
		root["props"] = propArray;
	if(!pieces.isEmpty())
	{
		auto round3 = [](double v) { return qRound(v * 1000) / 1000.0; };
		QJsonArray pieceArray;
		for(const PlanPiece& pc : pieces)
		{
			QJsonObject o;
			o["deck"] = pc.deck;
			o["kind"] = pc.kind;
			if(!pc.shape.isEmpty())
				o["shape"] = pc.shape;
			if(!pc.style.isEmpty())
				o["style"] = pc.style;
			o["x"] = round3(pc.x);
			o["y"] = round3(pc.y);
			if(pc.x2 != 0 || pc.y2 != 0)
			{
				o["x2"] = round3(pc.x2);
				o["y2"] = round3(pc.y2);
			}
			if(pc.size != 0)
				o["size"] = round3(pc.size);
			if(pc.height != 0)
				o["height"] = round3(pc.height);
			if(pc.spacing != 0)
				o["spacing"] = round3(pc.spacing);
			if(pc.thick != 0)
				o["thick"] = round3(pc.thick);
			if(pc.paint != 0)
				o["paint"] = pc.paint;
			if(pc.tint >= 0)
				o["tint"] = pc.tint;
			if(pc.trim >= 0)
				o["trim"] = pc.trim;
			if(pc.lift != 0)
				o["lift"] = round3(pc.lift);
			if(pc.lean != 0)
				o["lean"] = round3(pc.lean);
			if(!pc.base.isEmpty())
				o["base"] = pc.base;
			if(!pc.weapon.isEmpty())
				o["weapon"] = pc.weapon;
			if(pc.split)
				o["split"] = true;
			if(pc.skip)
				o["skip"] = true;
			pieceArray << o;
		}
		root["pieces"] = pieceArray;
	}

	QJsonArray stairArray;
	for(const PlanStair& st : stairs)
	{
		QJsonObject o;
		o["deck"] = st.deck;
		o["x"] = st.cx;
		o["y"] = st.cy;
		o["side"] = st.side;
		if(st.IsRamp())
			o["kind"] = st.kind;
		if(st.width != 1)
			o["width"] = st.width;
		if(!st.slope.isEmpty())
			o["slope"] = st.slope;
		if(st.skip)
			o["skip"] = true;
		stairArray.append(o);
	}
	root["stairs"] = stairArray;

	QJsonArray emitterArray;
	for(const PlanEmitter& e : emitters)
	{
		QJsonObject o;
		o["deck"] = e.deck;
		o["x"] = e.cx;
		o["y"] = e.cy;
		o["side"] = e.k;
		o["kind"] = e.marking == 1 ? "flag" : e.marking == 2 ? "name" : e.marking == 3 ? "shipName" : e.marking == 4
				? "captainName" : e.weapon ? "weapon" : "contrail";
		o["size"] = e.sizeFeet;
		if(e.weapon && e.module > 0)
			o["module"] = e.module;
		if(e.weapon && e.bay > 0)
			o["bay"] = e.bay;
		if(e.skip)
			o["skip"] = true;
		emitterArray.append(o);
	}
	if(!emitterArray.isEmpty())
		root["emitters"] = emitterArray;

	// Placed by hand on the Crew page.
	auto xy = [](QJsonObject& o, double x, double y) {
		o["x"] = qRound(x * 1000) / 1000.0;
		o["y"] = qRound(y * 1000) / 1000.0;
	};
	QJsonArray stationArray;
	for(const PlanStation& st : stations)
	{
		QJsonObject o;
		o["deck"] = st.deck;
		xy(o, st.x, st.y);
		o["yaw"] = st.yaw;
		o["type"] = st.type;
		if(!st.seat.isEmpty())
			o["seat"] = st.seat;
		if(st.module > 0)
			o["module"] = st.module;
		if(st.bay > 0)
			o["bay"] = st.bay;
		if(st.volume > 0)
			o["volume"] = double(st.volume);
		if(st.raised > 0)
			o["raised"] = qRound(st.raised * 1000) / 1000.0;
		if(st.skip)
			o["skip"] = true;
		stationArray.append(o);
	}
	if(!stationArray.isEmpty())
		root["stations"] = stationArray;
	QJsonArray berthArray;
	for(const PlanBerth& b : berths)
	{
		QJsonObject o;
		o["deck"] = b.deck;
		xy(o, b.x, b.y);
		o["yaw"] = b.yaw;
		o["kind"] = b.kind;
		if(b.skip)
			o["skip"] = true;
		berthArray.append(o);
	}
	if(!berthArray.isEmpty())
		root["berths"] = berthArray;
	QJsonArray padArray;
	for(const PlanPad& pad : pads)
	{
		QJsonObject o;
		o["deck"] = pad.deck;
		xy(o, pad.x, pad.y);
		if(pad.skip)
			o["skip"] = true;
		padArray.append(o);
	}
	if(!padArray.isEmpty())
		root["pads"] = padArray;
	QJsonArray holoArray;
	for(const PlanHolo& h : holos)
	{
		QJsonObject o;
		o["deck"] = h.deck;
		xy(o, h.x, h.y);
		o["kind"] = h.kind;
		o["place"] = h.place;
		o["size"] = h.size;
		if(h.height > 0)
			o["height"] = h.height;
		if(h.skip)
			o["skip"] = true;
		holoArray.append(o);
	}
	if(!holoArray.isEmpty())
		root["holograms"] = holoArray;
	QJsonArray displayArray;
	for(const PlanDisplay& d : displays)
	{
		QJsonObject o;
		o["deck"] = d.deck;
		xy(o, d.x, d.y);
		o["z"] = d.z;
		o["facing"] = QJsonArray{ d.nx, d.ny, d.nz };
		o["kind"] = d.kind;
		o["width"] = d.width;
		if(d.skip)
			o["skip"] = true;
		displayArray.append(o);
	}
	if(!displayArray.isEmpty())
		root["displays"] = displayArray;
	QJsonArray pathArray;
	for(const PlanPath& path : paths)
	{
		QJsonObject o;
		o["deck"] = path.deck;
		o["from"] = QJsonArray{ path.ax, path.ay, path.ak };
		o["to"] = QJsonArray{ path.bx, path.by, path.bk };
		if(path.skip)
			o["skip"] = true;
		pathArray.append(o);
	}
	if(!pathArray.isEmpty())
		root["paths"] = pathArray;
	if(!autoStations)
		root["autoStations"] = false;
	if(!autoBerths)
		root["autoBerths"] = false;
	if(!autoPads)
		root["autoPads"] = false;
	if(!autoPaths)
		root["autoPaths"] = false;
	if(!buildLeaveOut.isEmpty())
		root["buildLeaveOut"] = QJsonArray::fromStringList(buildLeaveOut);

	// Three decimals: floats would otherwise be written as 0.6000000238.
	auto Rounded = [](float v) { return std::round(double(v) * 1000.0) / 1000.0; };
	QJsonArray paintArray;
	for(const PlanPaint& p : palette)
	{
		QJsonObject o;
		o["colour"] = ColourName(p.colour);
		o["theme"] = p.theme;
		o["name"] = p.name;
		if(p.livery)
			o["livery"] = true;
		// The finish is written only where it is not the plain default, so
		// older plans and plain colours stay as they were.
		if(p.opacity < 1.f)
			o["opacity"] = Rounded(p.opacity);
		if(p.selfLit > 0.f)
			o["selfLit"] = Rounded(p.selfLit);
		if(p.shine > 0.f)
			o["shine"] = Rounded(p.shine);
		if(p.reflect > 0.f)
			o["reflect"] = Rounded(p.reflect);
		if(p.HasGlow())
			o["glow"] = ColourName(p.glow);
		if(p.effect != 0)
			o["effect"] = p.effect;
		if(p.effect != 0 && p.effectDensity < 1.f)
			o["effectDensity"] = Rounded(p.effectDensity);
		if(p.HasTexture())
		{
			if(p.texLib >= 0)
				o["texture"] = p.texLib;
			else
				o["textureFile"] = p.texFile;
			o["wrap"] = p.wrap;
			o["textureFeet"] = std::round(p.texFeet * 100) / 100;
			if(p.texRotate != 0)
				o["textureRotate"] = std::round(p.texRotate * 10) / 10;
			if(p.texHeightFeet > 0)
				o["textureHeightFeet"] = std::round(p.texHeightFeet * 100) / 100;
			if(p.texOffsetX != 0)
				o["textureOffsetX"] = std::round(p.texOffsetX * 100) / 100;
			if(p.texOffsetY != 0)
				o["textureOffsetY"] = std::round(p.texOffsetY * 100) / 100;
			if(p.texOnce)
				o["textureOnce"] = true;
			if(!p.texCompression.isEmpty())
				o["textureCompression"] = p.texCompression;
			if(p.texMaxSide > 0)
				o["textureMaxSide"] = p.texMaxSide;
			if(p.tint > 0.f)
				o["tint"] = Rounded(p.tint);
		}
		paintArray.append(o);
	}
	root["palette"] = paintArray;
	if(!strokes.isEmpty())
	{
		// Each stamp: where it met the hull, the eye, up on the screen.
		auto r2 = [](float v) { return std::round(double(v) * 100.0) / 100.0; };
		auto r3 = [](float v) { return std::round(double(v) * 1000.0) / 1000.0; };
		QJsonArray strokeArray;
		for(const PlanStroke& s : strokes)
		{
			QJsonObject o;
			o["paint"] = s.paint;
			o["shape"] = s.square ? "square" : "circle";
			o["size"] = std::round(s.size * 100) / 100;
			QJsonArray stamps;
			for(const PlanStamp& st : s.stamps)
				stamps.append(QJsonArray({ r2(st.at.x()), r2(st.at.y()), r2(st.at.z()), r2(st.eye.x()), r2(st.eye.y()),
						r2(st.eye.z()), r3(st.up.x()), r3(st.up.y()), r3(st.up.z()) }));
			o["stamps"] = stamps;
			strokeArray.append(o);
		}
		root["strokes"] = strokeArray;
	}
	if(!decals.isEmpty())
	{
		QJsonArray decalArray;
		for(const DecalOptions& d : decals)
			decalArray.append(d.ToJson());
		root["decals"] = decalArray;
	}

	QJsonArray layers;
	for(int d = 0; d < m_decks; ++d)
	{
		QJsonObject o;
		o["hull"] = Encode(m_hull[d]);
		o["room"] = Encode(m_room[d]);
		o["paint"] = Encode(m_paint[d]);
		layers.append(o);
	}
	root["layers"] = layers;
	return root;
}

bool TriPlan::Save(const QString& fileName, QString& error) const
{
	QFile file(fileName);
	if(!file.open(QFile::WriteOnly | QFile::Truncate))
	{
		error = QString("could not write %1").arg(fileName);
		return false;
	}
	file.write(QJsonDocument(ToJson()).toJson(QJsonDocument::Indented));
	return true;
}

// What the hull is shaped from: the plan as saved, less the paint that only
// colours it (the user, 2026-12-14: painting must not shape the hull again).
// The palette keeps its size and which colours are livery (the cuts follow
// those); the strokes and decals are laid on afterwards. A hull from a model
// also keeps the names of the colours drawn on it, which its notes quote
// (not the base coat, which is never drawn).
QByteArray TriPlan::HullFingerprint() const
{
	TriPlan plan = *this;
	plan.strokes.clear();
	plan.decals.clear();
	const bool names = plan.model.IsSet() && plan.model.asHull;
	for(int i = 0; i < plan.palette.size(); ++i)
	{
		PlanPaint& p = plan.palette[i];
		PlanPaint kept;
		kept.livery = p.livery;
		if(names && i > 0 && !p.livery)
		{
			kept.name = p.name;
			kept.colour = p.colour;
		}
		p = kept;
	}
	QCryptographicHash hash(QCryptographicHash::Sha1);
	hash.addData(QJsonDocument(plan.ToJson()).toJson(QJsonDocument::Compact));
	// A model is read from its file: edited on disk, the hull is shaped anew.
	if(plan.model.IsSet())
	{
		const QFileInfo info(plan.model.file);
		hash.addData(QByteArray::number(info.size()));
		hash.addData(QByteArray::number(info.lastModified().toMSecsSinceEpoch()));
	}
	return hash.result();
}

bool TriPlan::Load(const QString& fileName, QString& error)
{
	QFile file(fileName);
	if(!file.open(QFile::ReadOnly))
	{
		error = QString("could not read %1").arg(fileName);
		return false;
	}
	QJsonParseError parseError;
	const QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &parseError);
	if(doc.isNull())
	{
		error = QString("%1 is not JSON: %2").arg(fileName, parseError.errorString());
		return false;
	}
	const QJsonObject root = doc.object();
	if(root["format"].toString() != "shipgen-triplan")
	{
		error = QString("%1 is not a triangle plan").arg(fileName);
		return false;
	}

	TriPlan plan;
	plan.name = root["name"].toString(plan.name);
	plan.templateKey = root["template"].toString(plan.templateKey);
	plan.ftlDrive = root["ftl"].toString(plan.ftlDrive);
	plan.maneuverDrive = root["maneuverDrive"].toString() == "rocket" ? "rocket" : "gravity";
	plan.streamline = root["streamline"].toString("none");
	if(plan.streamline != "atmospheric" && plan.streamline != "seasurface" && plan.streamline != "submersible")
		plan.streamline = "none";
	plan.station = root["station"].toBool(false);
	plan.mode = root["mode"].toString();
	if(plan.mode != "fighter" && plan.mode != "building")
		plan.mode.clear();
	if(plan.IsBuilding())
		BuildingBriefFromJson(root["building"].toObject(), plan.building);
	plan.fireControlModule = root["fireControlModule"].toInt(252);
	plan.leaveOut.clear();
	for(const QJsonValue& v : root["leaveOut"].toArray())
		plan.leaveOut << v.toString();
	plan.cellFeet = root["cellFeet"].toDouble(plan.cellFeet);
	plan.deckFeet = root["deckFeet"].toDouble(plan.deckFeet);
	plan.floorFeet = root["floorFeet"].toDouble(plan.floorFeet);
	plan.skinFeet = root["skinFeet"].toDouble(plan.skinFeet);
	plan.smoothing = root["smoothing"].toInt(plan.smoothing);
	plan.panels = root["panels"].toInt(plan.panels);
	if(root["model"].isObject())
	{
		const QJsonObject m = root["model"].toObject();
		plan.model.file = m["file"].toString();
		plan.model.yUp = m["yUp"].toBool();
		plan.model.turn = m["turn"].toBool();
		plan.model.flip = m["flip"].toBool();
		const QJsonArray c = m["centre"].toArray();
		for(int i = 0; i < 3 && i < c.size(); ++i)
			plan.model.centre[i] = c.at(i).toDouble();
		plan.model.scale = m["scale"].toDouble(1);
		plan.model.sealFeet = m["seal"].toDouble(1);
		plan.model.asHull = m["asHull"].toBool();
		plan.model.sharp = m["sharp"].toBool();
		plan.model.hullFrom = m["hullFrom"].toString("fit");
		if(plan.model.hullFrom != "grid" && plan.model.hullFrom != "parts" && plan.model.hullFrom != "joined")
			plan.model.hullFrom = "fit";
		plan.model.fillHollow = m["fillHollow"].toBool();
		const QJsonArray mirror = m["mirror"].toArray();
		plan.model.mirrorX = mirror.size() > 0 && mirror.at(0).toBool();
		plan.model.mirrorY = mirror.size() > 1 && mirror.at(1).toBool();
		plan.model.mirrorZ = mirror.size() > 2 && mirror.at(2).toBool();
		plan.model.height = m["height"].toDouble(0);
		plan.model.quarterTurns = ((m["quarterTurns"].toInt(0) % 4) + 4) % 4;
	}
	plan.maxFaces = root["maxFaces"].toInt(plan.maxFaces);
	plan.ceilingFeet = qMax(0.0, root["ceilingFeet"].toDouble(0));
	plan.windowSillFeet = root["windowSill"].toDouble(plan.windowSillFeet);
	plan.windowTopFeet = root["windowTop"].toDouble(plan.windowTopFeet);
	plan.joinWindows = root["joinWindows"].toBool(plan.joinWindows);
	plan.wallTex = root["wallTexture"].toInt(-1);
	plan.floorTex = root["floorTexture"].toInt(-1);
	plan.ceilingTex = root["ceilingTexture"].toInt(-1);
	plan.doorTex = qMax(-2, root["doorTexture"].toInt(-1));
	plan.flatWindows = root["flatWindows"].toBool(true);
	plan.windowStyle = root["windowStyle"].toString() == "hull" ? QString("hull") : QString();
	plan.hullWindowGlass = root["hullWindowGlass"].toString("pane");
	if(plan.hullWindowGlass != "faces" && plan.hullWindowGlass != "slope")
		plan.hullWindowGlass = "pane";
	plan.windowLining = root["windowLining"].toBool(true);
	plan.canopyOpen = root["canopyInside"].toString() == "open";
	plan.pilotEyeFeet = root["pilotEye"].toDouble(0);
	plan.shieldColour = QColor(root["shieldColour"].toString("#46a0ff"));
	if(!plan.shieldColour.isValid())
		plan.shieldColour = QColor(70, 160, 255);
	plan.shieldOpacity = qBound(.02, root["shieldOpacity"].toDouble(.2), 1.0);
	plan.roofsWalkable = root["roofsWalkable"].toBool(true);
	plan.bridgeStyle = root["bridgeStyle"].toString("auto");
	plan.interiorShapes = root["interiorShapes"].toBool(false);
	plan.deskStanding = root["deskStanding"].toBool(false);
	plan.consoleHolo = root["consoleHolo"].toBool(false);
	plan.statusDisplays = root["statusDisplays"].toBool(true);
	plan.directionSigns = root["directionSigns"].toBool(false);
	plan.deckPlans = root["deckPlans"].toBool(false);
	plan.holoDisplays = root["holoDisplays"].toString("none");
	plan.volumeGrid = root["volumeGrid"].toBool(false);
	plan.panelLines = root["panelLines"].toString("none");
	plan.ceilingLights = root["ceilingLights"].toString("none");
	if(plan.ceilingLights != "bulbs" && plan.ceilingLights != "strips")
		plan.ceilingLights = "none";
	{
		const QColor c(root["lightColour"].toString("#fff4e4"));
		plan.lightColour = c.isValid() ? c : QColor(255, 244, 228);
	}
	plan.lightStrength = qBound(.05, root["lightStrength"].toDouble(.10), 1.0);
	plan.lightRoomsDim = root["lightRoomsDim"].toBool(false);
	plan.interiorStyle = root["interiorStyle"].toString();
	if(!InteriorStyleKeys().contains(plan.interiorStyle))
		plan.interiorStyle.clear();
	if(plan.panelLines != "decks" && plan.panelLines != "grid")
		plan.panelLines = "none";
	if(plan.holoDisplays != "few" && plan.holoDisplays != "many")
		plan.holoDisplays = "none";
	plan.holoMap = root["holoMap"].toString("none");
	if(plan.holoMap != "nav" && plan.holoMap != "sensors" && plan.holoMap != "both")
		plan.holoMap = "none";
	plan.holoNavPlace = root["holoNavPlace"].toString("floor");
	plan.holoSensorPlace = root["holoSensorPlace"].toString("floor");
	for(QString* place : { &plan.holoNavPlace, &plan.holoSensorPlace })
		if(*place != "table" && *place != "floating")
			*place = "floor";
	plan.textureCompression = root["textureCompression"].toString("auto");
	if(!IsTexCompressionKey(plan.textureCompression, true))
		plan.textureCompression = "auto";
	plan.textureMaxSide = TextureSideLimit(root["textureMaxSide"].toInt(256));
	plan.deskHeightFeet = root["deskHeight"].toDouble(0);
	{
		const QJsonObject hand = root["handModules"].toObject();
		for(const HandModuleKey& k : HandModuleKeys())
			plan.handModules.*k.field = quint32(qBound(0.0, hand[k.key].toDouble(0), 10000000.0));
	}
	plan.statsQuality = qBound(1, root["statsQuality"].toInt(100), 255);
	plan.hullDoorExit = root["hullDoorExit"].toString("auto");
	if(plan.hullDoorExit != "ladder" && plan.hullDoorExit != "none")
		plan.hullDoorExit = "auto";
	plan.hullStyle = root["hullStyle"].toString("smooth");
	if(plan.hullStyle != "angular" && plan.hullStyle != "classic")
		plan.hullStyle = "smooth";
	plan.slopedDecks = root["slopedDecks"].toBool(plan.slopedDecks);
	plan.m_width = qBound(2, root["width"].toInt(), int(kMaxCells));
	plan.m_depth = qBound(2, root["depth"].toInt(), int(kMaxCells));
	// As many decks as the plan was saved with: a plan from a tall model has
	// more than 64 (the space elevator 86), and capping them here left the
	// plan unreadable ("has 64 decks but 86 layers").
	plan.m_decks = qBound(1, root["decks"].toInt(), int(kMaxCells));

	plan.rooms.clear();
	for(const QJsonValue& v : root["rooms"].toArray())
	{
		const QJsonObject o = v.toObject();
		PlanRoom r;
		r.type = o["type"].toString();
		if(IsZeroGRoomType(r.type))
			r.type = ZeroGRoomType();		// Plans from before 0.3.5-alpha say "Gravity Well".
		r.label = o["label"].toString();
		r.colour = QColor(o["colour"].toString("#808080"));
		r.wallTex = o["wallTexture"].toInt(-1);
		r.floorTex = o["floorTexture"].toInt(-1);
		r.ceilingTex = o["ceilingTexture"].toInt(-1);
		r.carFeet = qMax(0.0, o["carHeight"].toDouble(0));
		if(o.contains("lightColour"))
			r.lightColour = QColor(o["lightColour"].toString());
		r.interiorStyle = o["interiorStyle"].toString();
		if(r.interiorStyle != "none" && !InteriorStyleKeys().contains(r.interiorStyle))
			r.interiorStyle.clear();
		r.shapes = o["shapes"].toString();
		if(r.shapes != "on" && r.shapes != "off")
			r.shapes.clear();
		r.bridgeLayout = o["bridgeLayout"].toString();
		if(!IsBridgeLayout(r.bridgeLayout))
			r.bridgeLayout.clear();
		else
		{
			r.bridgeRx = qBound(6.0, o["bridgeFore"].toDouble(10), 60.0);
			r.bridgeRy = qBound(6.0, o["bridgeAcross"].toDouble(10), 60.0);
		}
		if(o.contains("access"))
		{
			r.access = 0;
			const char* names[4] = { "officers", "crew", "passengers", "troops" };
			for(const QJsonValue& who : o["access"].toArray())
				for(int i = 0; i < 4; ++i)
					if(who.toString().compare(names[i], Qt::CaseInsensitive) == 0)
						r.access |= 1 << i;
			if(!r.access)
				r.access = 15;		// Nobody at all is not a choice the game has.
		}
		plan.rooms << r;
	}
	plan.doors.clear();
	for(const QJsonValue& v : root["doors"].toArray())
	{
		const QJsonObject o = v.toObject();
		PlanDoor d;
		d.deck = o["deck"].toInt();
		d.cx = o["x"].toInt();
		d.cy = o["y"].toInt();
		d.side = o["side"].toInt();
		d.row = o["row"].toInt();
		d.tex = o["texture"].toInt(-1);
		d.exit = o["exit"].toString();
		if(d.exit != "auto" && d.exit != "ladder" && d.exit != "ramp" && d.exit != "none")
			d.exit.clear();
		d.rampRun = o["rampRun"].toDouble();
		d.rampRun = d.rampRun > 0 ? qBound(1.0, d.rampRun, 8.0) : 0.0;
		d.kind = o["kind"].toString();
		if(d.kind != "window" && d.kind != "balcony" && d.kind != "open" && d.kind != "shield" && d.kind != "shieldDoor")
			d.kind.clear();
		d.open = o["open"].toBool();
		d.decksUp = qBound(0, o["decksUp"].toInt(), 60);
		for(const QJsonValue& b : o["buttons"].toArray())
			if(b.toArray().size() == 2 && d.buttons.size() < 2)
				d.buttons << QPointF(b.toArray().at(0).toDouble(), b.toArray().at(1).toDouble());
		d.skip = o["skip"].toBool();
		plan.doors << d;
	}
	plan.windows.clear();
	for(const QJsonValue& v : root["windows"].toArray())
	{
		const QJsonObject o = v.toObject();
		PlanDoor w;
		w.deck = o["deck"].toInt();
		w.cx = o["x"].toInt();
		w.cy = o["y"].toInt();
		w.side = o["side"].toInt();
		w.edge = qBound(0, o["edge"].toInt(), 2);
		w.row = qMax(0, o["row"].toInt());
		w.style = o["style"].toString();
		if(w.style != "hull" && w.style != "frame" && w.style != "faces" && w.style != "pane" && w.style != "slope"
				&& w.style != "screen")
			w.style.clear();
		w.skip = o["skip"].toBool();
		plan.windows << w;
	}
	plan.labels.clear();
	for(const QJsonValue& v : root["labels"].toArray())
	{
		const QJsonObject o = v.toObject();
		PlanLabel l;
		l.deck = o["deck"].toInt();
		l.cx = o["x"].toInt();
		l.cy = o["y"].toInt();
		l.text = o["text"].toString().trimmed();
		l.face = o.contains("face") ? qBound(0, o["face"].toInt(), 3) : -1;
		if(!l.text.isEmpty())
			plan.labels << l;
	}
	plan.ladders.clear();
	for(const QJsonValue& v : root["ladders"].toArray())
	{
		const QJsonObject o = v.toObject();
		PlanLadder l;
		l.deck = o["deck"].toInt();
		l.cx = o["x"].toInt();
		l.cy = o["y"].toInt();
		l.skip = o["skip"].toBool();
		plan.ladders << l;
	}
	plan.lines.clear();
	for(const QJsonValue& v : root["lines"].toArray())
	{
		const QJsonObject o = v.toObject();
		PlanLine l;
		l.deck0 = o["deck"].toInt();
		l.x0 = o["x"].toInt();
		l.y0 = o["y"].toInt();
		l.deck1 = o["toDeck"].toInt(l.deck0);
		l.x1 = o["toX"].toInt();
		l.y1 = o["toY"].toInt();
		l.skip = o["skip"].toBool();
		plan.lines << l;
	}
	plan.hatches.clear();
	for(const QJsonValue& v : root["hatches"].toArray())
	{
		const QJsonObject o = v.toObject();
		PlanHatch h;
		h.deck = o["deck"].toInt();
		h.cx = o["x"].toInt();
		h.cy = o["y"].toInt();
		h.row = qMax(0, o["row"].toInt());
		h.open = o["open"].toBool();
		h.tex = o["texture"].toInt(-1);
		h.way = o["way"].toString();
		if(h.way != "ladder" && h.way != "ramp")
			h.way.clear();
		h.ladderAt = qBound(-1, o["ladderAt"].toInt(-1), 7);
		h.rampSide = qBound(-1, o["rampSide"].toInt(-1), 3);
		h.skip = o["skip"].toBool();
		plan.hatches << h;
	}
	plan.skylights.clear();
	for(const QJsonValue& v : root["skylights"].toArray())
	{
		const QJsonObject o = v.toObject();
		PlanSkylight window;
		window.deck = o["deck"].toInt();
		window.cx = o["x"].toInt();
		window.cy = o["y"].toInt();
		window.floor = o["floor"].toBool();
		window.k = o["k"].toInt(-1);
		if(window.k < -1 || window.k > 3)
			window.k = -1;
		window.shape = o["shape"].toString();
		if(window.shape != "hull" && window.shape != "flat" && window.shape != "canopy")
			window.shape.clear();
		window.skip = o["skip"].toBool();
		plan.skylights << window;
	}
	plan.parking.clear();
	for(const QJsonValue& v : root["parking"].toArray())
	{
		const QJsonObject o = v.toObject();
		PlanParking p;
		p.deck = o["deck"].toInt();
		p.cx = o["x"].toInt();
		p.cy = o["y"].toInt();
		p.space = o["kind"].toString() == "space";
		p.spacecraft = o["kind"].toString() == "spacecraft";
		p.rocket = o["kind"].toString() == "rocket";
		p.water = o["kind"].toString() == "water";
		p.launcher = o["kind"].toString() == "launcher";
		p.recovery = o["kind"].toString() == "recovery";
		if(o["kind"].toString() == "vehicle")
		{
			const PlanVehicle* v = FindPlanVehicle(o["vehicle"].toString());
			const QString key = o["vehicle"].toString();
			p.vehicle = v ? QString(v->key) : key.isEmpty() ? QString("SUV") : key;	// Unknown: kept, warned at build.
		}
		p.across = o["across"].toBool();
		const int facing = ParkingFacingFromName(o["facing"].toString());
		if(facing >= 0)
			SetParkingFacing(p, facing);
		p.skip = o["skip"].toBool();
		plan.parking << p;
	}
	plan.areas.clear();
	for(const QJsonValue& v : root["areas"].toArray())
	{
		const QJsonObject o = v.toObject();
		PlanArea a;
		a.deck = o["deck"].toInt();
		a.cx0 = o["x0"].toInt();
		a.cy0 = o["y0"].toInt();
		a.cx1 = o["x1"].toInt();
		a.cy1 = o["y1"].toInt();
		a.kind = o["kind"].toString();
		a.skip = o["skip"].toBool();
		plan.areas << a;
	}
	plan.props.clear();
	for(const QJsonValue& v : root["props"].toArray())
	{
		const QJsonObject o = v.toObject();
		PlanProp pr;
		pr.deck = o["deck"].toInt();
		pr.x = o["x"].toDouble();
		pr.y = o["y"].toDouble();
		pr.kind = o["kind"].toString();
		pr.skip = o["skip"].toBool();
		plan.props << pr;
	}
	plan.pieces.clear();
	for(const QJsonValue& v : root["pieces"].toArray())
	{
		const QJsonObject o = v.toObject();
		PlanPiece pc;
		pc.deck = o["deck"].toInt();
		pc.kind = o["kind"].toString();
		pc.shape = o["shape"].toString();
		pc.style = o["style"].toString();
		pc.x = o["x"].toDouble();
		pc.y = o["y"].toDouble();
		pc.x2 = o["x2"].toDouble();
		pc.y2 = o["y2"].toDouble();
		pc.size = o["size"].toDouble();
		pc.height = o["height"].toDouble();
		pc.spacing = o["spacing"].toDouble();
		pc.thick = o["thick"].toDouble();
		pc.paint = o["paint"].toInt();
		pc.tint = o.contains("tint") ? o["tint"].toInt() : -1;
		pc.trim = o.contains("trim") ? o["trim"].toInt() : -1;
		pc.lift = o["lift"].toDouble();
		pc.lean = o["lean"].toDouble();
		pc.base = o["base"].toString();
		pc.weapon = o["weapon"].toString();
		if(pc.weapon != "energy" && pc.weapon != "ballistic" && pc.weapon != "launcher")
			pc.weapon.clear();
		pc.split = o["split"].toBool();
		pc.skip = o["skip"].toBool();
		if(!pc.kind.isEmpty())
			plan.pieces << pc;
	}
	plan.stairs.clear();
	for(const QJsonValue& v : root["stairs"].toArray())
	{
		const QJsonObject o = v.toObject();
		PlanStair st;
		st.deck = o["deck"].toInt();
		st.cx = o["x"].toInt();
		st.cy = o["y"].toInt();
		st.side = qBound(0, o["side"].toInt(), 3);
		st.kind = o["kind"].toString() == "ramp" ? "ramp" : "";
		st.width = qBound(1, o["width"].toInt(1), 3);
		st.slope = o["slope"].toString();
		if(st.slope != "steep" && st.slope != "gentle")
			st.slope.clear();
		st.skip = o["skip"].toBool();
		plan.stairs << st;
	}
	plan.emitters.clear();
	for(const QJsonValue& v : root["emitters"].toArray())
	{
		const QJsonObject o = v.toObject();
		PlanEmitter e;
		e.deck = o["deck"].toInt();
		e.cx = o["x"].toInt();
		e.cy = o["y"].toInt();
		e.k = qBound(0, o["side"].toInt(), 3);
		e.weapon = o["kind"].toString() == "weapon";
		{
			const QString kind = o["kind"].toString();
			e.marking = kind == "flag" ? 1 : kind == "name" ? 2 : kind == "shipName" ? 3 : kind == "captainName" ? 4 : 0;
		}
		e.sizeFeet = o["size"].toDouble(e.sizeFeet);
		e.module = e.weapon ? o["module"].toInt(0) : 0;
		e.bay = e.weapon ? qMax(0, o["bay"].toInt(0)) : 0;
		e.skip = o["skip"].toBool();
		plan.emitters << e;
	}
	for(const QJsonValue& v : root["stations"].toArray())
	{
		const QJsonObject o = v.toObject();
		PlanStation st;
		st.deck = o["deck"].toInt();
		st.x = o["x"].toDouble();
		st.y = o["y"].toDouble();
		st.yaw = o["yaw"].toDouble();
		st.type = o["type"].toString();
		st.seat = o["seat"].toString();
		st.module = o["module"].toInt();
		st.bay = st.type == "firecontrol" ? qMax(0, o["bay"].toInt()) : 0;
		if(st.type == "firecontrol" || st.type == "engineer")
			st.volume = quint32(qBound(0.0, o["volume"].toDouble(0), 10000000.0));
		st.raised = qBound(0.0, o["raised"].toDouble(0), kMostRaised);
		st.skip = o["skip"].toBool();
		plan.stations << st;
	}
	plan.TidyWeaponBays();
	for(const QJsonValue& v : root["berths"].toArray())
	{
		const QJsonObject o = v.toObject();
		PlanBerth b;
		b.deck = o["deck"].toInt();
		b.x = o["x"].toDouble();
		b.y = o["y"].toDouble();
		b.yaw = o["yaw"].toDouble();
		b.kind = o["kind"].toString("crew");
		b.skip = o["skip"].toBool();
		plan.berths << b;
	}
	for(const QJsonValue& v : root["pads"].toArray())
	{
		const QJsonObject o = v.toObject();
		PlanPad pad;
		pad.deck = o["deck"].toInt();
		pad.x = o["x"].toDouble();
		pad.y = o["y"].toDouble();
		pad.skip = o["skip"].toBool();
		plan.pads << pad;
	}
	for(const QJsonValue& v : root["holograms"].toArray())
	{
		const QJsonObject o = v.toObject();
		PlanHolo h;
		h.deck = o["deck"].toInt();
		h.x = o["x"].toDouble();
		h.y = o["y"].toDouble();
		h.kind = o["kind"].toString("nav");
		if(h.kind != "sensors" && h.kind != "damage")
			h.kind = "nav";
		h.place = o["place"].toString("table");
		if(h.place != "floor" && h.place != "floating")
			h.place = "table";
		h.size = qBound(double(kHoloLeastFeet), o["size"].toDouble(4), 40.0);
		h.height = qBound(0.0, o["height"].toDouble(0), 99.0);
		h.skip = o["skip"].toBool();
		plan.holos << h;
	}
	for(const QJsonValue& v : root["displays"].toArray())
	{
		const QJsonObject o = v.toObject();
		PlanDisplay d;
		d.deck = o["deck"].toInt();
		d.x = o["x"].toDouble();
		d.y = o["y"].toDouble();
		d.z = o["z"].toDouble(5);
		const QJsonArray n = o["facing"].toArray();
		const double nx = n.at(0).toDouble(), ny = n.at(1).toDouble(), nz = n.at(2).toDouble();
		const double length = std::sqrt(nx * nx + ny * ny + nz * nz);
		if(length > 1e-6)
		{
			d.nx = nx / length;
			d.ny = ny / length;
			d.nz = nz / length;
		}
		d.kind = o["kind"].toString("nav");
		if(!PlacedDisplayKinds().contains(d.kind))
			d.kind = "nav";
		d.width = qBound(1.0, o["width"].toDouble(4), 40.0);
		if(d.kind == LiveViewKind && o["width"].toDouble(0) <= 0)
			d.width = 0;		// The whole wall.
		d.skip = o["skip"].toBool();
		plan.displays << d;
	}
	for(const QJsonValue& v : root["paths"].toArray())
	{
		const QJsonObject o = v.toObject();
		const QJsonArray a = o["from"].toArray(), b = o["to"].toArray();
		if(a.size() < 3 || b.size() < 3)
			continue;
		PlanPath path;
		path.deck = o["deck"].toInt();
		path.ax = a.at(0).toInt();
		path.ay = a.at(1).toInt();
		path.ak = a.at(2).toInt() & 3;
		path.bx = b.at(0).toInt();
		path.by = b.at(1).toInt();
		path.bk = b.at(2).toInt() & 3;
		path.skip = o["skip"].toBool();
		plan.paths << path;
	}
	plan.autoStations = root["autoStations"].toBool(true);
	plan.autoBerths = root["autoBerths"].toBool(true);
	plan.autoPads = root["autoPads"].toBool(true);
	plan.autoPaths = root["autoPaths"].toBool(true);
	for(const QJsonValue& v : root["buildLeaveOut"].toArray())
		plan.buildLeaveOut << v.toString();

	plan.strokes.clear();
	for(const QJsonValue& v : root["strokes"].toArray())
	{
		const QJsonObject o = v.toObject();
		PlanStroke s;
		s.paint = qMax(-1, o["paint"].toInt(0));
		s.square = o["shape"].toString() == "square";
		s.size = qBound(0.1, o["size"].toDouble(4.0), 1000.0);
		for(const QJsonValue& sv : o["stamps"].toArray())
		{
			const QJsonArray a = sv.toArray();
			if(a.size() < 9)
				continue;
			PlanStamp st;
			st.at = QVector3D(float(a[0].toDouble()), float(a[1].toDouble()), float(a[2].toDouble()));
			st.eye = QVector3D(float(a[3].toDouble()), float(a[4].toDouble()), float(a[5].toDouble()));
			st.up = QVector3D(float(a[6].toDouble()), float(a[7].toDouble()), float(a[8].toDouble()));
			s.stamps << st;
		}
		if(!s.stamps.isEmpty())
			plan.strokes << s;
	}
	plan.decals.clear();
	for(const QJsonValue& v : root["decals"].toArray())
	{
		DecalOptions d = DecalOptions::FromJson(v.toObject());
		if(!d.image.isEmpty() && QFileInfo(d.image).isRelative())
			d.image = QFileInfo(fileName).dir().absoluteFilePath(d.image);
		if(d.IsSet())
			plan.decals << d;
	}

	const QJsonArray paints = root["palette"].toArray();
	if(!paints.isEmpty())
	{
		plan.palette.clear();
		for(const QJsonValue& v : paints)
		{
			const QJsonObject o = v.toObject();
			PlanPaint p;
			p.colour = QColor(o["colour"].toString("#9aa0a8"));
			p.theme = o["theme"].toInt(-1);
			p.name = o["name"].toString();
			p.livery = o["livery"].toBool();
			p.opacity = float(qBound(0.0, o["opacity"].toDouble(1.0), 1.0));
			p.selfLit = float(qBound(0.0, o["selfLit"].toDouble(0.0), 1.0));
			p.shine = float(qMax(0.0, o["shine"].toDouble(0.0)));
			p.reflect = float(qBound(0.0, o["reflect"].toDouble(0.0), 1.0));
			if(o.contains("glow"))
				p.glow = QColor(o["glow"].toString());
			p.effect = qMax(0, o["effect"].toInt(0));		// Checked against the engine when built.
			p.effectDensity = float(qBound(0.0, o["effectDensity"].toDouble(1.0), 1.0));
			p.texLib = o["texture"].toInt(-1);
			p.texFile = p.texLib >= 0 ? QString() : o["textureFile"].toString();
			p.wrap = o["wrap"].toString("face");
			if(!QStringList({ "face", "facade", "top", "side", "front", "cylinder", "sphere" }).contains(p.wrap))
				p.wrap = "face";
			p.texFeet = qBound(0.25, o["textureFeet"].toDouble(8.0), 1000.0);
			p.texRotate = o["textureRotate"].toDouble(0.0);
			p.texHeightFeet = o["textureHeightFeet"].toDouble(0.0) > 0 ? qBound(0.25, o["textureHeightFeet"].toDouble(), 10000.0) : 0.0;
			p.texOffsetX = qBound(-10000.0, o["textureOffsetX"].toDouble(0.0), 10000.0);
			p.texOffsetY = qBound(-10000.0, o["textureOffsetY"].toDouble(0.0), 10000.0);
			p.texOnce = o["textureOnce"].toBool(false);
			p.texCompression = o["textureCompression"].toString();
			if(!IsTexCompressionKey(p.texCompression))
				p.texCompression.clear();
			p.texMaxSide = o["textureMaxSide"].toInt(0);
			if(p.texMaxSide > 0)
				p.texMaxSide = TextureSideLimit(p.texMaxSide);
			p.tint = float(qBound(0.0, o["tint"].toDouble(0.0), 1.0));
			plan.palette << p;
		}
	}

	const QJsonArray layers = root["layers"].toArray();
	if(layers.size() != plan.m_decks)
	{
		error = QString("%1 has %2 decks but %3 layers").arg(fileName).arg(plan.m_decks).arg(layers.size());
		return false;
	}
	const int n = plan.m_width * plan.m_depth * 4;
	plan.m_hull.resize(plan.m_decks);
	plan.m_room.resize(plan.m_decks);
	plan.m_paint.resize(plan.m_decks);
	for(int d = 0; d < plan.m_decks; ++d)
	{
		const QJsonObject o = layers.at(d).toObject();
		if(!Decode(o["hull"].toString(), n, plan.m_hull[d]) || !Decode(o["room"].toString(), n, plan.m_room[d]) ||
				!Decode(o["paint"].toString(), n, plan.m_paint[d]))
		{
			error = QString("deck %1 of %2 is damaged").arg(d + 1).arg(fileName);
			return false;
		}
	}
	plan.Tidy();
	*this = plan;
	return true;
}

TriPlan TriPlan::Example()
{
	TriPlan plan;
	plan.name = "Wedge";
	// The user tests the Wedge without these (2026-10-31).
	plan.leaveOut << "shield" << "firecontrol" << "transporter";
	plan.Resize(36, 16);

	// A wedge: full width aft, with the stern corners cut off, narrowing to
	// a point at the bow. The slopes are 45 degrees, which the diagonals of
	// the cells draw exactly: a triangle is hull when all its corners are
	// inside the outline.
	const int W = plan.Width(), D = plan.Depth();
	const double s = plan.cellFeet;
	const double xMin = plan.Corner(0, 0).x();
	for(int deck = 0; deck < 2; ++deck)
	{
		const double inset = deck == 1 ? 2 * s : 0.0;	// The upper deck is narrower all round.
		const double full = D / 2.0 * s - inset;
		const double bowTip = plan.Corner(W, 0).x() - inset;
		const double sternStart = xMin + inset;
		auto halfWidth = [&](double x) {
			if(x < sternStart - 1e-6)
				return -1.0;
			return qMin(full, qMin(bowTip - x, full - 2 * s + (x - sternStart)));
		};
		for(int cy = 0; cy < D; ++cy)
			for(int cx = 0; cx < W; ++cx)
				for(int k = 0; k < 4; ++k)
				{
					const TriRef t(deck, cx, cy, k);
					QPointF c[3];
					plan.TriCorners(t, c);
					bool inside = true;
					for(const QPointF& p : c)
						if(fabs(p.y()) > halfWidth(p.x()) + 1e-6)
							inside = false;
					if(inside)
						plan.SetHull(t, true);
				}
	}

	PlanRoom bridge;
	bridge.type = "Bridge";
	bridge.label = "Bridge 1";
	bridge.colour = QColor(90, 140, 220);
	PlanRoom engine;
	engine.type = "Engine Room";
	engine.label = "Engine Room 1";
	engine.colour = QColor(220, 130, 70);
	PlanRoom hall;
	hall.type = "Hall";
	hall.label = "Hall 1";
	hall.colour = QColor(160, 160, 160);
	PlanRoom quarters;
	quarters.type = "Crew Quarters";
	quarters.label = "Crew Quarters 1";
	quarters.colour = QColor(120, 190, 110);
	plan.rooms << bridge << engine << hall << quarters;

	auto fill = [&plan](int deck, int x0, int x1, int y0, int y1, int room) {
		for(int cx = x0; cx <= x1; ++cx)
			for(int cy = y0; cy <= y1; ++cy)
				for(int k = 0; k < 4; ++k)
					plan.SetRoom(TriRef(deck, cx, cy, k), room);
	};
	// Deck 1: the engine room aft, a hall down the middle, quarters forward.
	fill(0, 1, 7, 2, 13, 1);
	fill(0, 8, 21, 6, 9, 2);
	fill(0, 10, 11, 10, D - 1, 2);		// A side passage out to the port hull.
	fill(0, 12, 19, 2, 5, 3);
	// Deck 2: the bridge, the full width of the deck, reaching forward into
	// the taper of the bow so that it can look ahead (the user, 2026-10-31:
	// the bridge had no front windows).
	// In the taper the bridge keeps a triangle of hull all round it: the
	// rounded bow cuts into the outermost triangles.
	for(int cx = 18; cx < W; ++cx)
		for(int cy = 2; cy <= D - 3; ++cy)
			for(int k = 0; k < 4; ++k)
			{
				const TriRef t(1, cx, cy, k);
				bool ok = plan.Hull(t);
				if(ok && cx >= 28)
					for(int e = 0; e < 3; ++e)
					{
						const TriRef b = plan.Across(t, e);
						if(!plan.Valid(b) || !plan.Hull(b))
							ok = false;
					}
				if(ok)
					plan.SetRoom(t, 0);
			}

	auto door = [&plan](int deck, int cx, int cy, int side) {
		PlanDoor d;
		d.deck = deck;
		d.cx = cx;
		d.cy = cy;
		d.side = side;
		plan.doors << d;
	};
	door(0, 7, 7, TRI_E);		// Engine room to the hall.
	door(0, 15, 5, TRI_N);		// Quarters to the hall.
	door(0, 10, D - 1, TRI_N);	// From the side passage out through the port hull: a hull door.

	auto window = [&plan](int deck, int cx, int cy, int side) {
		PlanDoor w;
		w.deck = deck;
		w.cx = cx;
		w.cy = cy;
		w.side = side;
		plan.windows << w;
	};
	for(int cx = 20; cx <= 23; ++cx)
	{
		window(1, cx, D - 3, TRI_N);	// Port windows of the bridge.
		window(1, cx, 2, TRI_S);		// Starboard windows.
	}
	// The front windows: every edge of the bridge in the taper of the bow
	// that has no room beyond it, the slanted walls and the tip.
	for(int cx = 28; cx < W; ++cx)
		for(int cy = 0; cy < D; ++cy)
			for(int k = 0; k < 4; ++k)
			{
				const TriRef t(1, cx, cy, k);
				if(plan.Room(t) != 0)
					continue;
				for(int e = 0; e < 3; ++e)
				{
					const TriRef b = plan.Across(t, e);
					if(plan.Valid(b) && plan.Room(b) >= 0)
						continue;
					PlanDoor w;
					w.deck = 1;
					w.cx = cx;
					w.cy = cy;
					w.side = k;
					w.edge = e;
					plan.windows << w;
				}
			}
	window(0, 11, D - 1, TRI_N);		// Beside the hull door.

	PlanLadder ladder;			// Up from the hall into the bridge.
	ladder.deck = 0;
	ladder.cx = 21;
	ladder.cy = 7;
	plan.ladders << ladder;

	PlanPaint stripe;
	stripe.colour = QColor(170, 40, 40);
	stripe.name = "Stripe";
	PlanPaint empire;
	empire.theme = 0;
	empire.colour = QColor(60, 90, 160);
	empire.name = "Empire colour";
	plan.palette << stripe << empire;
	for(int cx = 22; cx < 26; ++cx)
		for(int cy = 0; cy < D; ++cy)
			for(int k = 0; k < 4; ++k)
				plan.SetPaint(TriRef(0, cx, cy, k), 1);
	return plan;
}

int TriPlan::SiteArea() const
{
	if(!IsBuilding())
		return -1;
	for(int i = 0; i < areas.size(); ++i)
		if(areas.at(i).kind == "site" && !areas.at(i).skip)
			return i;
	return -1;
}

QRectF TriPlan::SiteRect() const
{
	const int i = SiteArea();
	if(i < 0)
		return QRectF();
	const PlanArea& a = areas.at(i);
	return QRectF(Corner(a.cx0, a.cy0), Corner(a.cx1, a.cy1)).normalized();
}

QList<TriPlan::SiteProblem> TriPlan::OutsideSite() const
{
	QList<SiteProblem> out;
	const QRectF site = SiteRect();
	if(site.isNull())
		return out;
	// A hair of slack for rounding.
	const QRectF inside = site.adjusted(-.01, -.01, .01, .01);
	// 'test' has to be inside; 'shown' is where to mark it. By hand, as
	// QRectF::contains turns down rectangles of no width.
	auto add = [&](int deck, const QRectF& test, const char* what, const QRectF& shown = QRectF()) {
		if(test.left() < inside.left() || test.right() > inside.right() || test.top() < inside.top()
				|| test.bottom() > inside.bottom())
		{
			SiteProblem p;
			p.deck = deck;
			p.where = shown.isNull() ? test : shown;
			p.what = what;
			out << p;
		}
	};
	for(int d = 0; d < Decks(); ++d)
		for(int cy = 0; cy < Depth(); ++cy)
			for(int cx = 0; cx < Width(); ++cx)
			{
				bool hull = false;
				for(int k = 0; k < 4 && !hull; ++k)
					hull = Hull(TriRef(d, cx, cy, k));
				if(hull)
				{
					const QRectF cell = QRectF(Corner(cx, cy), Corner(cx + 1, cy + 1)).normalized();
					add(d, cell.adjusted(-skinFeet, -skinFeet, skinFeet, skinFeet), "hull", cell);
				}
			}
	for(const PlanParking& spot : parking)
	{
		if(spot.skip)
			continue;
		const QPointF c = Corner(spot.cx, spot.cy), half = ParkingSize(spot) / 2.0;
		add(spot.deck, QRectF(c - half, c + half), "parking");
	}
	for(int i = 0; i < areas.size(); ++i)
	{
		const PlanArea& a = areas.at(i);
		if(a.skip || a.kind == "site")
			continue;
		add(a.deck, QRectF(Corner(a.cx0, a.cy0), Corner(a.cx1, a.cy1)).normalized(), "area");
	}
	for(const PlanProp& pr : props)
	{
		if(pr.skip)
			continue;
		const QPointF at = CellPointToWorld(pr.x, pr.y);
		add(pr.deck, QRectF(at, at), "prop", QRectF(at - QPointF(cellFeet * .4, cellFeet * .4), at + QPointF(cellFeet * .4, cellFeet * .4)));
	}
	return out;
}

QStringList TriPlan::OutsideSiteText() const
{
	QMap<QPair<QString, int>, int> counts;
	for(const SiteProblem& p : OutsideSite())
		counts[qMakePair(p.what, p.deck)] += 1;
	QStringList lines;
	for(auto it = counts.constBegin(); it != counts.constEnd(); ++it)
	{
		const QString& what = it.key().first;
		const int n = it.value();
		const QString thing = what == "hull" ? (n == 1 ? "hull cell (with its skin)" : "hull cells (with their skin)")
				: what == "parking" ? (n == 1 ? "parking spot" : "parking spots")
				: what == "area" ? (n == 1 ? "area" : "areas")
				: (n == 1 ? "thing on the ground" : "things on the ground");
		lines << QString("%1 %2 on deck %3 %4 outside the site").arg(n).arg(thing).arg(it.key().second + 1)
				.arg(n == 1 ? "is" : "are");
	}
	return lines;
}
