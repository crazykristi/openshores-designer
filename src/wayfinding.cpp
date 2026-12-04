//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
// shipgen - wayfinding (#29); see wayfinding.h.
//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|

#include "wayfinding.h"
#include "triplan.h"
#include "names.h"
#include "audesign.h"
#include "auscparts.h"
#include <QHash>
#include <QMap>
#include <QPainter>
#include <QPolygonF>
#include <QSet>
#include <cmath>
#include <functional>
#include <queue>
#include <vector>

const char* WayfindingImageName()
{
	return "wayfinding-1.png";
}

namespace {

//-- The look --------------------------------------------------------------------------------------------------------------

struct SignLook
{
	QColor	panel;			// The sign's face behind the lettering.
	QColor	ink;			// Lettering and walls on the plan.
	QColor	accent;			// Arrows, the deck heading, lifts and ladders on the plan.
	QColor	body;			// The panel's edges and back.
	bool	pills = false;	// LCARS: each row a rounded block of colour, dark lettering.
	bool	holo = false;	// See-through and glowing.
};

SignLook LookFor(const TriPlan& plan)
{
	const QString& key = plan.bridgeStyle;
	SignLook l;
	l.panel = QColor(24, 26, 30);
	l.ink = QColor(232, 234, 238);
	l.accent = QColor(96, 176, 236);
	l.body = QColor(54, 56, 60);
	if(key == "lcars")
	{
		l.panel = QColor(0, 0, 0);
		l.ink = QColor(0, 0, 0);
		l.accent = QColor(255, 153, 0);
		l.body = QColor(30, 28, 34);
		l.pills = true;
	}
	else if(key == "upright")
	{
		l.panel = QColor(30, 34, 46);
		l.ink = QColor(236, 224, 192);
		l.accent = QColor(196, 160, 88);
		l.body = QColor(58, 66, 84);
	}
	else if(key == "stargate")
	{
		l.panel = QColor(64, 66, 70);
		l.ink = QColor(214, 232, 255);
		l.accent = QColor(120, 172, 255);
		l.body = QColor(104, 106, 110);
	}
	else if(key == "starwars")
	{
		l.panel = QColor(42, 42, 44);
		l.ink = QColor(242, 240, 230);
		l.accent = QColor(226, 70, 44);
		l.body = QColor(128, 126, 120);
	}
	if(key == "holographic" || plan.consoleHolo)
	{
		l.panel = QColor(8, 40, 60);
		l.ink = QColor(156, 232, 255);
		l.accent = QColor(96, 206, 255);
		l.body = QColor(20, 70, 96);
		l.pills = false;
		l.holo = true;
	}
	return l;
}

QColor Mix(const QColor& a, const QColor& b, double t)
{
	return QColor(qRound(a.red() + (b.red() - a.red()) * t), qRound(a.green() + (b.green() - a.green()) * t),
			qRound(a.blue() + (b.blue() - a.blue()) * t));
}

//-- Pixel font ------------------------------------------------------------------------------------------------------------

// 5 by 7, each row the low five bits, the top row first.
const unsigned char* Glyph(QChar c)
{
	static const unsigned char letters[26][7] = {
		{ 0x0E,0x11,0x11,0x1F,0x11,0x11,0x11 }, { 0x1E,0x11,0x11,0x1E,0x11,0x11,0x1E },
		{ 0x0E,0x11,0x10,0x10,0x10,0x11,0x0E }, { 0x1E,0x11,0x11,0x11,0x11,0x11,0x1E },
		{ 0x1F,0x10,0x10,0x1E,0x10,0x10,0x1F }, { 0x1F,0x10,0x10,0x1E,0x10,0x10,0x10 },
		{ 0x0E,0x11,0x10,0x17,0x11,0x11,0x0F }, { 0x11,0x11,0x11,0x1F,0x11,0x11,0x11 },
		{ 0x0E,0x04,0x04,0x04,0x04,0x04,0x0E }, { 0x07,0x02,0x02,0x02,0x02,0x12,0x0C },
		{ 0x11,0x12,0x14,0x18,0x14,0x12,0x11 }, { 0x10,0x10,0x10,0x10,0x10,0x10,0x1F },
		{ 0x11,0x1B,0x15,0x15,0x11,0x11,0x11 }, { 0x11,0x11,0x19,0x15,0x13,0x11,0x11 },
		{ 0x0E,0x11,0x11,0x11,0x11,0x11,0x0E }, { 0x1E,0x11,0x11,0x1E,0x10,0x10,0x10 },
		{ 0x0E,0x11,0x11,0x11,0x15,0x12,0x0D }, { 0x1E,0x11,0x11,0x1E,0x14,0x12,0x11 },
		{ 0x0F,0x10,0x10,0x0E,0x01,0x01,0x1E }, { 0x1F,0x04,0x04,0x04,0x04,0x04,0x04 },
		{ 0x11,0x11,0x11,0x11,0x11,0x11,0x0E }, { 0x11,0x11,0x11,0x11,0x11,0x0A,0x04 },
		{ 0x11,0x11,0x11,0x15,0x15,0x15,0x0A }, { 0x11,0x11,0x0A,0x04,0x0A,0x11,0x11 },
		{ 0x11,0x11,0x11,0x0A,0x04,0x04,0x04 }, { 0x1F,0x01,0x02,0x04,0x08,0x10,0x1F } };
	static const unsigned char digits[10][7] = {
		{ 0x0E,0x11,0x13,0x15,0x19,0x11,0x0E }, { 0x04,0x0C,0x04,0x04,0x04,0x04,0x0E },
		{ 0x0E,0x11,0x01,0x02,0x04,0x08,0x1F }, { 0x1F,0x02,0x04,0x02,0x01,0x11,0x0E },
		{ 0x02,0x06,0x0A,0x12,0x1F,0x02,0x02 }, { 0x1F,0x10,0x1E,0x01,0x01,0x11,0x0E },
		{ 0x06,0x08,0x10,0x1E,0x11,0x11,0x0E }, { 0x1F,0x01,0x02,0x04,0x08,0x08,0x08 },
		{ 0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E }, { 0x0E,0x11,0x11,0x0F,0x01,0x02,0x0C } };
	static const unsigned char dash[7] = { 0, 0, 0, 0x1F, 0, 0, 0 };
	static const unsigned char dot[7] = { 0, 0, 0, 0, 0, 0x0C, 0x0C };
	const QChar u = c.toUpper();
	if(u >= 'A' && u <= 'Z')
		return letters[u.unicode() - 'A'];
	if(u >= '0' && u <= '9')
		return digits[u.unicode() - '0'];
	if(u == '-')
		return dash;
	if(u == '.')
		return dot;
	return 0;
}

const int kScale = 2;					// Font pixels to image pixels.
const int kAdvance = 6 * kScale;		// A letter and its gap.
const int kRowH = 20;					// A sign row's picture height.
const int kRowW = 212;					// Room for an arrow and 15 letters ("ENGINEERING D12").
const int kPlanPx = 128;				// A deck plan picture's side.
const int kMarkerPx = 16;

int TextWidth(const QString& text)
{
	return text.isEmpty() ? 0 : text.size() * kAdvance - kScale;
}

void DrawText(QImage& image, int x, int y, const QString& text, const QColor& colour)
{
	const QRgb rgb = colour.rgba();
	for(const QChar c : text)
	{
		if(const unsigned char* g = Glyph(c))
			for(int row = 0; row < 7; ++row)
				for(int col = 0; col < 5; ++col)
					if(g[row] & (0x10 >> col))
						for(int dy = 0; dy < kScale; ++dy)
							for(int dx = 0; dx < kScale; ++dx)
							{
								const int px = x + col * kScale + dx, py = y + row * kScale + dy;
								if(px >= 0 && py >= 0 && px < image.width() && py < image.height())
									image.setPixel(px, py, rgb);
							}
		x += kAdvance;
	}
}

//-- Pictures --------------------------------------------------------------------------------------------------------------

enum Arrow { ARROW_Left, ARROW_Right, ARROW_Up, ARROW_Down };

const QColor kPillColours[] = { QColor(255, 153, 0), QColor(204, 153, 204), QColor(153, 153, 255), QColor(255, 204, 102) };

QImage RowPicture(const SignLook& look, const QString& label, Arrow arrow, int colourIndex)
{
	QImage image(kRowW, kRowH, QImage::Format_ARGB32);
	image.fill(look.holo ? QColor(look.panel.red(), look.panel.green(), look.panel.blue(), 110) : look.panel);
	QPainter p(&image);
	p.setPen(Qt::NoPen);
	QColor arrowColour = look.accent;
	if(look.pills)
	{
		const QColor pill = kPillColours[colourIndex % 4];
		p.setBrush(pill);
		p.drawRoundedRect(QRectF(1, 2, kRowW - 2, kRowH - 4), (kRowH - 4) / 2.0, (kRowH - 4) / 2.0);
		arrowColour = QColor(0, 0, 0);
	}
	// The arrow in a square at the left.
	const double c = kRowH / 2.0, r = 6.5;
	const double ax = 4 + c;
	QPolygonF head;
	switch(arrow)
	{
	case ARROW_Left:	head << QPointF(ax - r, c) << QPointF(ax + r * .2, c - r) << QPointF(ax + r * .2, c + r); break;
	case ARROW_Right:	head << QPointF(ax + r, c) << QPointF(ax - r * .2, c - r) << QPointF(ax - r * .2, c + r); break;
	case ARROW_Up:		head << QPointF(ax, c - r) << QPointF(ax - r, c + r * .2) << QPointF(ax + r, c + r * .2); break;
	case ARROW_Down:	head << QPointF(ax, c + r) << QPointF(ax - r, c - r * .2) << QPointF(ax + r, c - r * .2); break;
	}
	p.setBrush(arrowColour);
	p.drawPolygon(head);
	if(arrow == ARROW_Left || arrow == ARROW_Right)
		p.drawRect(QRectF(arrow == ARROW_Left ? ax : ax - r + 1, c - 2, r - 1, 4));
	else
		p.drawRect(QRectF(ax - 2, arrow == ARROW_Up ? c : c - r + 1, 4, r - 1));
	p.end();
	DrawText(image, 4 + kRowH + 4, (kRowH - 7 * kScale) / 2, label.left(15), look.ink);
	return image;
}

QImage HeadingPicture(const SignLook& look, const QString& text)
{
	QImage image(kRowW, kRowH, QImage::Format_ARGB32);
	image.fill(look.holo ? QColor(look.panel.red(), look.panel.green(), look.panel.blue(), 110) : look.panel);
	QPainter p(&image);
	p.setPen(Qt::NoPen);
	p.setBrush(look.accent);
	if(look.pills)
		p.drawRoundedRect(QRectF(1, 1, kRowW - 2, kRowH - 2), 8, 8);
	else
		p.drawRect(QRectF(0, kRowH - 2, kRowW, 2));
	p.end();
	DrawText(image, (kRowW - TextWidth(text)) / 2, (kRowH - 7 * kScale) / 2 - (look.pills ? 0 : 1), text,
			look.pills ? QColor(0, 0, 0) : look.accent);
	return image;
}

QImage MarkerPicture()
{
	QImage image(kMarkerPx, kMarkerPx, QImage::Format_ARGB32);
	image.fill(Qt::transparent);
	QPainter p(&image);
	p.setPen(Qt::NoPen);
	p.setBrush(QColor(255, 255, 255));
	p.drawEllipse(QRectF(1, 1, kMarkerPx - 2, kMarkerPx - 2));
	p.setBrush(QColor(255, 48, 32));
	p.drawEllipse(QRectF(3.5, 3.5, kMarkerPx - 7, kMarkerPx - 7));
	return image;
}

//-- Destinations ----------------------------------------------------------------------------------------------------------

struct Destination
{
	QString		label;
	QStringList	types;		// Room types, any case.
};

const QList<Destination>& Destinations()
{
	static QList<Destination> list;
	if(list.isEmpty())
	{
		list << Destination{ "BRIDGE", { "Bridge", "Command Center", "Control Room" } };
		list << Destination{ "ENGINEERING", { "Engine Room", "Engineering", "Power Plant", "Generator Room", "Reactor Room" } };
		list << Destination{ "SICK BAY", { "Sick Bay", "Medical Bay", "Infirmary", "Hospital" } };
		list << Destination{ "TRANSPORTER", { "Transporter Room" } };
		list << Destination{ "HANGAR", { "Hangar", "Hangar Bay", "Vehicle Bay", "Shuttle Bay", "Main Terminal" } };
		list << Destination{ "GALLEY", { "Galley", "Mess Hall", "Mess", "Lounge" } };
		list << Destination{ "QUARTERS", { "Crew Quarters", "Quarters", "Officer Quarters", "Crew Cabin", "Officer Cabin", "Stateroom", "Barracks", "Dormitory", "Apartment", "Home" } };
		list << Destination{ "LIFT", {} };
		list << Destination{ "LADDER", {} };
		list << Destination{ "STAIRS", {} };
		list << Destination{ "LOBBY", { "Lobby", "Reception", "Main Terminal" } };
		list << Destination{ "CONFERENCE", { "Conference Room", "Council Chamber" } };
		list << Destination{ "SHOPS", { "Shop", "Store", "Market" } };
		list << Destination{ "EXIT", {} };
	}
	return list;
}
const int kLift = 7, kLadder = 8, kStairs = 9, kExit = 13;

int DestinationOfType(const QString& type)
{
	if(IsLiftRoomType(type))
		return kLift;
	const QList<Destination>& d = Destinations();
	for(int i = 0; i < d.size(); ++i)
		for(const QString& t : d.at(i).types)
			if(t.compare(type, Qt::CaseInsensitive) == 0)
				return i;
	return -1;
}

//-- The ship's walk -------------------------------------------------------------------------------------------------------

// Every triangle one can stand in, on every deck, and the steps between
// them: across edges in a room, through doors, and up and down ladders,
// stairs and lift shafts.
struct ShipWalk
{
	const TriPlan& plan;
	int W, D;
	QVector<TriRef> nodes;
	QHash<qint64, int> index;
	std::vector<std::vector<std::pair<int, float> > > links;

	explicit ShipWalk(const TriPlan& p) : plan(p), W(p.Width()), D(p.Depth())
	{
		for(int deck = 0; deck < plan.Decks(); ++deck)
			for(int cy = 0; cy < D; ++cy)
				for(int cx = 0; cx < W; ++cx)
					for(int k = 0; k < 4; ++k)
					{
						const TriRef t(deck, cx, cy, k);
						if(Walkable(t))
						{
							index.insert(Key(t), nodes.size());
							nodes << t;
						}
					}
		links.resize(size_t(nodes.size()));
		for(int i = 0; i < nodes.size(); ++i)
		{
			const TriRef& t = nodes.at(i);
			const QPointF c = plan.TriCentre(t);
			for(int e = 0; e < 3; ++e)
			{
				TriRef to;
				if(!Step(t, e, to))
					continue;
				const QPointF d = plan.TriCentre(to) - c;
				links[size_t(i)].push_back(std::make_pair(index.value(Key(to)), float(std::sqrt(QPointF::dotProduct(d, d)))));
			}
			// A lift shaft: the car goes on up through its own cells.
			if(IsLiftRoomType(plan.rooms.at(plan.Room(t)).type))
			{
				const TriRef above(t.deck + 1, t.cx, t.cy, t.k);
				const int j = Node(above);
				if(j >= 0 && IsLiftRoomType(plan.rooms.at(plan.Room(above)).type))
					Link(i, j, float(plan.deckFeet * .4));
			}
		}
		auto linkCells = [&](int deck0, int cx0, int cy0, int deck1, int cx1, int cy1, float cost) {
			int a = -1, b = -1;
			for(int k = 0; k < 4 && (a < 0 || b < 0); ++k)
			{
				if(a < 0)
					a = Node(TriRef(deck0, cx0, cy0, k));
				if(b < 0)
					b = Node(TriRef(deck1, cx1, cy1, k));
			}
			if(a >= 0 && b >= 0)
				Link(a, b, cost);
		};
		for(const PlanLadder& ladder : plan.ladders)
			if(!ladder.skip)
				linkCells(ladder.deck, ladder.cx, ladder.cy, ladder.deck + 1, ladder.cx, ladder.cy, float(plan.deckFeet * 1.5));
		for(const PlanStair& stair : plan.stairs)
			if(!stair.skip)
			{
				int x0, y0, x1, y1;
				plan.StairCell(stair, 0, x0, y0, 0);
				plan.StairCell(stair, plan.StairCells(stair), x1, y1, 0);
				linkCells(stair.deck, x0, y0, stair.deck + 1, x1, y1, float(plan.StairCells(stair) * plan.cellFeet + plan.deckFeet));
			}
	}

	qint64 Key(const TriRef& t) const { return ((qint64(t.deck) * D + t.cy) * W + t.cx) * 4 + t.k; }
	int Node(const TriRef& t) const { return plan.Valid(t) ? index.value(Key(t), -1) : -1; }
	void Link(int a, int b, float cost)
	{
		links[size_t(a)].push_back(std::make_pair(b, cost));
		links[size_t(b)].push_back(std::make_pair(a, cost));
	}

	bool Walkable(const TriRef& t) const
	{
		if(!plan.Valid(t))
			return false;
		const int r = plan.Room(t);
		return r >= 0 && !IsOpenToDeckBelowType(plan.rooms.at(r).type);
	}
	bool DoorBetween(const TriRef& t, const TriRef& across) const
	{
		return plan.DoorAt(t.deck, t.cx, t.cy, t.k) >= 0 || plan.DoorAt(across.deck, across.cx, across.cy, across.k) >= 0;
	}
	bool Step(const TriRef& t, int e, TriRef& to) const
	{
		to = plan.Across(t, e);
		if(!Walkable(to))
			return false;
		if(plan.Room(to) == plan.Room(t))
			return true;
		return e == 0 && DoorBetween(t, to);
	}
	// Walking distance in feet to the nearest of 'targets' from every node.
	std::vector<float> Field(const QList<int>& targets) const
	{
		std::vector<float> dist(size_t(nodes.size()), 1e30f);
		typedef std::pair<float, int> Item;
		std::priority_queue<Item, std::vector<Item>, std::greater<Item> > queue;
		for(int i : targets)
		{
			dist[size_t(i)] = 0;
			queue.push(Item(0.f, i));
		}
		while(!queue.empty())
		{
			const Item top = queue.top();
			queue.pop();
			if(top.first > dist[size_t(top.second)])
				continue;
			for(const auto& l : links[size_t(top.second)])
			{
				const float nd = top.first + l.second;
				if(nd < dist[size_t(l.first)])
				{
					dist[size_t(l.first)] = nd;
					queue.push(Item(nd, l.first));
				}
			}
		}
		return dist;
	}
	// Down the shortest walk from node i: the point 'feet' along it, or where
	// it leaves the deck (the lift door, ladder or stair to take), and the
	// deck it ends on.
	QPointF Towards(const std::vector<float>& field, int i, double feet, int& endDeck) const
	{
		const int deck = nodes.at(i).deck;
		const QPointF start = plan.TriCentre(nodes.at(i));
		QPointF at = start;
		bool fixed = false;
		for(int guard = 0; guard < 100000; ++guard)
		{
			const float here = field[size_t(i)];
			int best = -1;
			float bestDist = here;
			for(const auto& l : links[size_t(i)])
				if(field[size_t(l.first)] < bestDist)
				{
					bestDist = field[size_t(l.first)];
					best = l.first;
				}
			if(best < 0)
				break;
			if(nodes.at(best).deck != deck)
				fixed = true;
			i = best;
			if(!fixed)
			{
				at = plan.TriCentre(nodes.at(i));
				const QPointF d = at - start;
				fixed = QPointF::dotProduct(d, d) >= feet * feet;
			}
		}
		endDeck = nodes.at(i).deck;
		return at;
	}
};

//-- Where panels go -------------------------------------------------------------------------------------------------------

struct Anchor
{
	TriRef	tri;			// Where the reader stands, in the room they are in.
	QPointF	at;				// The lift door, ladder or stair it is for.
	int		kind;			// kLift, kLadder or kStairs.
};

struct Spot
{
	int		deck;
	QPointF	mid;			// On the wall.
	QPointF	inward;			// Into the room.
	double	width;
};

// The free walls of the reader's room within 'reach' feet of 'near' (every
// wall of the room for a reach of 0), long enough for a panel 'width' feet
// wide, clear of the panels placed; ordered by 'score' (lower first,
// distance from 'near' when none is given).
QList<Spot> FindWalls(const TriPlan& plan, const ShipWalk& walk, const TriRef& start, const QPointF& near, double width,
		const QList<Spot>& taken, double reach, const std::function<double(const Spot&)>& score = nullptr)
{
	const int room = plan.Room(start);
	QSet<qint64> seen;
	QList<TriRef> todo;
	todo << start;
	seen << walk.Key(start);
	QList<QPair<double, Spot> > found;
	while(!todo.isEmpty())
	{
		const TriRef t = todo.takeFirst();
		for(int e = 0; e < 3; ++e)
		{
			const TriRef across = plan.Across(t, e);
			const bool wall = !plan.Valid(across) || plan.Room(across) != room;
			if(!wall)
			{
				const QPointF d = plan.TriCentre(across) - near;
				if(!seen.contains(walk.Key(across)) && (reach <= 0 || QPointF::dotProduct(d, d) <= reach * reach))
				{
					seen << walk.Key(across);
					todo << across;
				}
				continue;
			}
			if(e == 0 && plan.Valid(across) && walk.DoorBetween(t, across))
				continue;
			if(plan.WindowAt(t.deck, t.cx, t.cy, t.k, e) >= 0)
				continue;
			if(plan.Valid(across) && plan.WindowAt(across.deck, across.cx, across.cy, across.k, e) >= 0)
				continue;
			QPointF a, b;
			plan.EdgeEnds(t, e, a, b);
			const QPointF ab = b - a;
			const double len = std::sqrt(QPointF::dotProduct(ab, ab));
			if(len < width + .3)
				continue;
			const QPointF mid = (a + b) / 2, dir = ab / len;
			QPointF in(-dir.y(), dir.x());
			if(QPointF::dotProduct(in, plan.TriCentre(t) - mid) < 0)
				in = -in;
			bool clear = true;
			for(const Spot& s : taken)
			{
				const QPointF d = s.mid - mid;
				clear = clear && !(s.deck == t.deck && std::sqrt(QPointF::dotProduct(d, d)) < (s.width + width) / 2 + .3);
			}
			if(!clear)
				continue;
			const Spot spot{ t.deck, mid, in, width };
			const QPointF d = mid - near;
			found << qMakePair(score ? score(spot) : QPointF::dotProduct(d, d), spot);
		}
	}
	std::stable_sort(found.begin(), found.end(), [](const QPair<double, Spot>& x, const QPair<double, Spot>& y) {
		return x.first < y.first; });
	QList<Spot> spots;
	for(const auto& f : found)
		spots << f.second;
	return spots;
}

//-- Holographic displays (#28) ------------------------------------------------------------------------------------------

const int kHoloW = 192, kHoloH = 128;

struct Lcg
{
	quint32 s;
	explicit Lcg(quint32 seed) : s(seed * 2654435761u + 12345) {}
	double Next() { s = s * 1664525u + 1013904223u; return (s >> 8) / double(1 << 24); }
};

// One of five kinds of static picture, in the look's colours, bright on a
// faint ground (the game multiplies glow by the texture, so dark content
// would not show on a see-through plane).
QImage HoloPicture(const SignLook& look, const TriPlan& plan, int kind, int seed)
{
	QImage image(kHoloW, kHoloH, QImage::Format_ARGB32);
	image.fill(QColor(look.holo ? look.panel.red() : 6, look.holo ? look.panel.green() : 24, look.holo ? look.panel.blue() : 36, 70));
	const QColor line = look.pills ? kPillColours[kind % 4] : look.accent.lighter(130);
	const QColor bright = look.pills ? QColor(255, 220, 180) : look.ink;
	const QColor dim(line.red(), line.green(), line.blue(), 150);
	QPainter p(&image);
	p.setRenderHint(QPainter::Antialiasing, true);
	Lcg rng(quint32(seed * 7 + kind));
	// A frame, corner ticks only, as such displays have.
	p.setPen(QPen(line, 2));
	for(const QPointF& c : { QPointF(3, 3), QPointF(kHoloW - 3, 3), QPointF(3, kHoloH - 3), QPointF(kHoloW - 3, kHoloH - 3) })
	{
		const double sx = c.x() < kHoloW / 2 ? 1 : -1, sy = c.y() < kHoloH / 2 ? 1 : -1;
		p.drawLine(c, c + QPointF(14 * sx, 0));
		p.drawLine(c, c + QPointF(0, 14 * sy));
	}
	const QPointF mid(kHoloW / 2.0, kHoloH / 2.0);
	switch(kind % 5)
	{
	case 0:		// A star chart: stars, a few joined, a course ring.
	{
		// Nine stars of a constellation round one spot, joined in order round
		// it; the rest scattered.
		QList<QPointF> stars;
		const QPointF heart(50 + rng.Next() * (kHoloW - 100), 40 + rng.Next() * (kHoloH - 80));
		QList<QPair<double, QPointF> > ring;
		for(int i = 0; i < 9; ++i)
		{
			const double a = rng.Next() * 2 * M_PI, r = 10 + rng.Next() * 30;
			ring << qMakePair(a, heart + QPointF(std::cos(a) * r * 1.3, std::sin(a) * r));
		}
		std::sort(ring.begin(), ring.end(), [](const QPair<double, QPointF>& x, const QPair<double, QPointF>& y) {
			return x.first < y.first; });
		for(const auto& r : ring)
			stars << r.second;
		for(int i = 0; i < 61; ++i)
			stars << QPointF(8 + rng.Next() * (kHoloW - 16), 8 + rng.Next() * (kHoloH - 16));
		p.setPen(QPen(dim, 1));
		for(int i = 0; i + 1 < 9; ++i)
			if(i != 4)		// Two open chains, as constellations are drawn.
				p.drawLine(stars.at(i), stars.at(i + 1));
		p.setPen(Qt::NoPen);
		for(int i = 0; i < stars.size(); ++i)
		{
			p.setBrush(i < 9 ? bright : dim);
			const double r = i < 9 ? 2.2 : .9 + rng.Next();
			p.drawEllipse(stars.at(i), r, r);
		}
		p.setBrush(Qt::NoBrush);
		p.setPen(QPen(line, 1.5, Qt::DashLine));
		p.drawEllipse(stars.at(4), 22, 22);
		break;
	}
	case 1:		// The ship itself from above: its hull's cells over all decks.
	{
		QSet<qint64> cells;
		int x0 = 1 << 30, y0 = 1 << 30, x1 = -1, y1 = -1;
		for(int deck = 0; deck < plan.Decks(); ++deck)
			for(int cy = 0; cy < plan.Depth(); ++cy)
				for(int cx = 0; cx < plan.Width(); ++cx)
					for(int k = 0; k < 4; ++k)
						if(plan.Hull(TriRef(deck, cx, cy, k)))
						{
							cells << (qint64(cy) << 32 | cx);
							x0 = qMin(x0, cx); y0 = qMin(y0, cy); x1 = qMax(x1, cx); y1 = qMax(y1, cy);
							break;
						}
		if(x1 >= 0)
		{
			const double sc = qMin((kHoloW - 30.0) / (x1 - x0 + 1), (kHoloH - 30.0) / (y1 - y0 + 1));
			const double ox = mid.x() - (x1 - x0 + 1) * sc / 2, oy = mid.y() + (y1 - y0 + 1) * sc / 2;
			// Solid, cell edges touching (no soft seams between them), and an
			// outline where hull meets space.
			p.setRenderHint(QPainter::Antialiasing, false);
			p.setPen(Qt::NoPen);
			p.setBrush(dim);
			auto cellRect = [&](int cx, int cy) {
				const int l = int(std::floor(ox + (cx - x0) * sc)), r = int(std::floor(ox + (cx - x0 + 1) * sc));
				const int t = int(std::floor(oy - (cy - y0 + 1) * sc)), b = int(std::floor(oy - (cy - y0) * sc));
				return QRect(l, t, qMax(1, r - l), qMax(1, b - t));
			};
			for(qint64 c : cells)
				p.drawRect(cellRect(int(c & 0xffffffff), int(c >> 32)));
			p.setPen(QPen(bright, 1));
			for(qint64 c : cells)
			{
				const int cx = int(c & 0xffffffff), cy = int(c >> 32);
				const QRect r = cellRect(cx, cy);
				if(!cells.contains(qint64(cy) << 32 | (cx + 1)))
					p.drawLine(r.right(), r.top(), r.right(), r.bottom());
				if(!cells.contains(qint64(cy) << 32 | (cx - 1)))
					p.drawLine(r.left(), r.top(), r.left(), r.bottom());
				if(!cells.contains(qint64(cy + 1) << 32 | cx))
					p.drawLine(r.left(), r.top(), r.right(), r.top());
				if(!cells.contains(qint64(cy - 1) << 32 | cx))
					p.drawLine(r.left(), r.bottom(), r.right(), r.bottom());
			}
			// Short readouts at the sides, like a status display's.
			p.setPen(Qt::NoPen);
			p.setBrush(line);
			for(int i = 0; i < 5; ++i)
			{
				p.drawRect(QRectF(8, 14 + i * 6, 8 + rng.Next() * 14, 2));
				p.drawRect(QRectF(kHoloW - 8 - (8 + rng.Next() * 14), kHoloH - 44 + i * 6, 8 + rng.Next() * 14, 2));
			}
		}
		break;
	}
	case 2:		// A tactical plot: a grid, range rings, contacts.
	{
		p.setPen(QPen(QColor(dim.red(), dim.green(), dim.blue(), 90), 1));
		for(int x = 16; x < kHoloW; x += 16)
			p.drawLine(x, 6, x, kHoloH - 6);
		for(int y = 16; y < kHoloH; y += 16)
			p.drawLine(6, y, kHoloW - 6, y);
		p.setPen(QPen(line, 1.5));
		p.setBrush(Qt::NoBrush);
		for(int r = 18; r < 64; r += 18)
			p.drawEllipse(mid, r, r);
		p.setPen(Qt::NoPen);
		for(int i = 0; i < 7; ++i)
		{
			p.setBrush(i < 2 ? QColor(255, 90, 60) : bright);
			const QPointF at = mid + QPointF((rng.Next() - .5) * 120, (rng.Next() - .5) * 100);
			p.drawConvexPolygon(QPolygonF() << at + QPointF(0, -4) << at + QPointF(4, 3) << at + QPointF(-4, 3));
		}
		break;
	}
	case 3:		// Ring dials.
	{
		for(int i = 0; i < 3; ++i)
		{
			const QPointF c(34 + i * 62, mid.y() - 8);
			p.setBrush(Qt::NoBrush);
			p.setPen(QPen(dim, 5, Qt::SolidLine, Qt::FlatCap));
			p.drawArc(QRectF(c - QPointF(24, 24), QSizeF(48, 48)), -30 * 16, 240 * 16);
			p.setPen(QPen(bright, 5, Qt::SolidLine, Qt::FlatCap));
			p.drawArc(QRectF(c - QPointF(24, 24), QSizeF(48, 48)), 210 * 16, -int((60 + rng.Next() * 170) * 16));
			p.setPen(Qt::NoPen);
			p.setBrush(line);
			p.drawRect(QRectF(c.x() - 14, c.y() + 32, 28 * (.3 + .7 * rng.Next()), 4));
		}
		break;
	}
	default:	// Bar graphs over blocks of text-like lines.
	{
		p.setPen(Qt::NoPen);
		for(int i = 0; i < 12; ++i)
		{
			const double h = 10 + rng.Next() * 44;
			p.setBrush(i % 4 == 3 ? bright : line);
			p.drawRect(QRectF(14 + i * 14, 64 - h, 9, h));
		}
		p.setBrush(dim);
		for(int row = 0; row < 6; ++row)
			for(double x = 14; x < kHoloW - 20; )
			{
				const double w = 6 + rng.Next() * 26;
				p.drawRect(QRectF(x, 74 + row * 8, qMin(w, kHoloW - 14 - x), 3));
				x += w + 5;
			}
		break;
	}
	}
	return image;
}

// The boxes of the parts already in the design (furniture, screens, doors,
// lights), in design space, to keep panels clear of them.
QList<QPair<AuPoint, AuPoint> > PartBoxes(const AuDesign& design)
{
	QList<QPair<AuPoint, AuPoint> > boxes;
	for(AuScParts::const_iterator it = design.Parts().constBegin(); it != design.Parts().constEnd(); ++it)
	{
		const AuScPart* part = it.value();
		if(!part || part->IsHullMesh() || part->IsRoomVoid() || part->IsHullVoid() || part->IsPath() || part->IsBarrier()
				|| part->Type() == AuScPart::Part_Room)
			continue;
		QSet<quint32> ids;
		part->VertexIds(ids);
		if(ids.isEmpty())
			continue;
		AuPoint mn(1e30, 1e30, 1e30), mx(-1e30, -1e30, -1e30);
		for(quint32 id : ids)
		{
			const AuPoint p = part->VertexLoc(id);
			mn = mn.Min(p);
			mx = mx.Max(p);
		}
		boxes << qMakePair(mn, mx);
	}
	return boxes;
}

//-- The atlas -------------------------------------------------------------------------------------------------------------

struct Atlas
{
	QList<QImage>	pictures;
	QHash<QString, int> byKey;
	QList<QRect>	rects;
	QImage			image;

	int Add(const QString& key, const std::function<QImage()>& make)
	{
		const auto it = byKey.constFind(key);
		if(it != byKey.constEnd())
			return *it;
		pictures << make();
		byKey.insert(key, pictures.size() - 1);
		return pictures.size() - 1;
	}
	void Pack()
	{
		const int width = 512, gap = 2;
		int x = 0, y = 0, rowH = 0;
		// Tallest first packs the shelves well.
		QList<int> order;
		for(int i = 0; i < pictures.size(); ++i)
			order << i;
		std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return pictures.at(a).height() > pictures.at(b).height(); });
		rects = QVector<QRect>(pictures.size()).toList();
		for(int i : order)
		{
			const QImage& p = pictures.at(i);
			if(x + p.width() > width)
			{
				x = 0;
				y += rowH + gap;
				rowH = 0;
			}
			rects[i] = QRect(x, y, p.width(), p.height());
			x += p.width() + gap;
			rowH = qMax(rowH, p.height());
		}
		const int height = (y + rowH + 3) / 4 * 4;
		image = QImage(width, qMax(4, height), QImage::Format_ARGB32);
		image.fill(Qt::transparent);
		QPainter p(&image);
		p.setCompositionMode(QPainter::CompositionMode_Source);
		for(int i = 0; i < pictures.size(); ++i)
			p.drawImage(rects.at(i).topLeft(), pictures.at(i));
	}
	// Texture coordinates of a pixel point of picture i (v up from the bottom).
	QPointF Uv(int i, double px, double py) const
	{
		const QRect& r = rects.at(i);
		return QPointF((r.x() + px) / image.width(), 1.0 - (r.y() + py) / image.height());
	}
};

//-- Geometry --------------------------------------------------------------------------------------------------------------

struct Panel
{
	Spot	spot;
	double	bottom;				// Feet over the floor.
	double	height;
	double	off = .04;			// Feet out from the wall (0: hanging, back to back with its twin).
	double	ceiling = 0;		// Hanging: a rod from the panel's top up to this, over the floor.
	// The pictures down the panel, top first, each a band of the panel's
	// height in proportion to its pixels; or one square deck plan.
	QList<int> rows;
	int		plan = -1;
	// Deck plans: the plan point at the panel's middle, the plan axes along
	// the panel's right and up, and feet of plan to half the panel.
	QPointF	planCentre, planRight, planUp;
	double	planHalf = 1;
	QPointF	marker;				// Where the reader stands, in plan space.
	bool	holoPlane = false;	// A holographic display (#28): see-through, over an emitter on the wall.
	int		picture = -1;		// Its picture.
};

bool IsHallType(const QString& type)
{
	return type.compare("Hall", Qt::CaseInsensitive) == 0 || type.contains("Corridor", Qt::CaseInsensitive)
			|| type.contains("Hallway", Qt::CaseInsensitive);
}

}	// namespace

WayfindingResult AddWayfinding(AuDesign& design, const TriPlan& plan, const AuMatrix4x4& turn, const AuPoint& shift, int slot)
{
	WayfindingResult result;
	const bool holo = plan.holoDisplays == "few" || plan.holoDisplays == "many";
	if(!plan.directionSigns && !plan.deckPlans && !holo)
		return result;
	const SignLook look = LookFor(plan);
	auto toDesign = [&](int deck, const QPointF& w, double up) {
		return turn.Project(AuPoint(w.x(), w.y(), plan.DeckFloor(deck) + plan.floorFeet / 2 + up)) + shift;
	};
	auto dirToDesign = [&](const QPointF& d) { return turn.Project(AuPoint(d.x(), d.y(), 0)) - turn.Project(AuPoint(0, 0, 0)); };
	// Clear of what is on the walls already: the box from the wall out past
	// the panel's face must not run into another part.
	const QList<QPair<AuPoint, AuPoint> > partBoxes = PartBoxes(design);
	auto blocked = [&](const Spot& s, double bottom, double height, double out) {
		const QPointF along(-s.inward.y(), s.inward.x());
		AuPoint mn(1e30, 1e30, 1e30), mx(-1e30, -1e30, -1e30);
		for(double x : { -s.width / 2, s.width / 2 })
			for(double o : { .02, out })
				for(double z : { bottom, bottom + height })
				{
					const AuPoint p = toDesign(s.deck, s.mid + along * x + s.inward * o, z);
					mn = mn.Min(p);
					mx = mx.Max(p);
				}
		const double m = .03;
		for(const auto& b : partBoxes)
			if(mn.x + m < b.second.x && mx.x - m > b.first.x && mn.y + m < b.second.y && mx.y - m > b.first.y
					&& mn.z + m < b.second.z && mx.z - m > b.first.z)
				return true;
		return false;
	};
	auto firstClear = [&](const QList<Spot>& spots, double bottom, double height, double out, Spot& chosen) {
		for(const Spot& sp : spots)
			if(!blocked(sp, bottom, height, out))
			{
				chosen = sp;
				return true;
			}
		return false;
	};
	const QList<Destination>& destinations = Destinations();
	const ShipWalk walk(plan);

	// The places, deck by deck.
	QMap<int, QList<Anchor> > anchors;
	auto addAnchor = [&](const TriRef& t, const QPointF& at, int kind) {
		if(walk.Node(t) < 0 || IsLiftRoomType(plan.rooms.at(plan.Room(t)).type))
			return;
		for(const Anchor& a : anchors[t.deck])
		{
			const QPointF d = a.at - at;
			if(QPointF::dotProduct(d, d) < plan.cellFeet * plan.cellFeet * 2.5)
				return;		// A wide door, or a ladder by a lift: one place.
		}
		anchors[t.deck] << Anchor{ t, at, kind };
	};
	auto cellAnchor = [&](int deck, int cx, int cy, int kind) {
		for(int k = 0; k < 4; ++k)
			if(walk.Node(TriRef(deck, cx, cy, k)) >= 0)
			{
				addAnchor(TriRef(deck, cx, cy, k), plan.CellCentre(cx, cy), kind);
				return;
			}
	};
	for(const PlanDoor& door : plan.doors)
	{
		const TriRef a(door.deck, door.cx, door.cy, door.side);
		const TriRef b = plan.Across(a, 0);
		if(walk.Node(a) < 0 || walk.Node(b) < 0)
			continue;
		const bool liftA = IsLiftRoomType(plan.rooms.at(plan.Room(a)).type);
		const bool liftB = IsLiftRoomType(plan.rooms.at(plan.Room(b)).type);
		if(liftA == liftB)
			continue;
		QPointF e0, e1;
		plan.EdgeEnds(a, 0, e0, e1);
		addAnchor(liftA ? b : a, (e0 + e1) / 2, kLift);
	}
	for(const PlanLadder& ladder : plan.ladders)
		if(!ladder.skip)
		{
			cellAnchor(ladder.deck, ladder.cx, ladder.cy, kLadder);
			cellAnchor(ladder.deck + 1, ladder.cx, ladder.cy, kLadder);
		}
	for(const PlanStair& stair : plan.stairs)
		if(!stair.skip)
		{
			int cx, cy;
			plan.StairCell(stair, 0, cx, cy, 0);
			cellAnchor(stair.deck, cx, cy, kStairs);
			plan.StairCell(stair, plan.StairCells(stair), cx, cy, 0);
			cellAnchor(stair.deck + 1, cx, cy, kStairs);
		}

	// Where the halls branch: a hall cell with hall on three or four sides
	// and hardly any on its corners (a narrow hall's T or crossing), not by
	// a place that has a sign already, nor by another branch.
	struct Junction { TriRef tri; QPointF at; bool alongX; };
	QMap<int, QList<Junction> > junctions;
	if(plan.directionSigns)
		for(int deck = 0; deck < plan.Decks(); ++deck)
			for(int cy = 0; cy < plan.Depth(); ++cy)
				for(int cx = 0; cx < plan.Width(); ++cx)
				{
					const int room = plan.CellRoom(deck, cx, cy);
					if(room < 0 || !IsHallType(plan.rooms.at(room).type))
						continue;
					auto in = [&](int x, int y) {
						return x >= 0 && y >= 0 && x < plan.Width() && y < plan.Depth() && plan.CellRoom(deck, x, y) == room;
					};
					const bool e = in(cx + 1, cy), w = in(cx - 1, cy), n = in(cx, cy + 1), so = in(cx, cy - 1);
					const int sides = int(e) + int(w) + int(n) + int(so);
					const int corners = int(in(cx + 1, cy + 1)) + int(in(cx - 1, cy + 1)) + int(in(cx + 1, cy - 1)) + int(in(cx - 1, cy - 1));
					if(sides < 3 || corners > 1)
						continue;
					const QPointF at = plan.CellCentre(cx, cy);
					bool near = false;
					const double apart = plan.cellFeet * 3;
					for(const Anchor& a : anchors.value(deck))
						near = near || QPointF::dotProduct(a.at - at, a.at - at) < apart * apart;
					for(const Junction& j : junctions.value(deck))
						near = near || QPointF::dotProduct(j.at - at, j.at - at) < apart * apart;
					if(near)
						continue;
					TriRef tri;
					for(int k = 0; k < 4; ++k)
						if(walk.Node(TriRef(deck, cx, cy, k)) >= 0)
						{
							tri = TriRef(deck, cx, cy, k);
							break;
						}
					if(walk.Node(tri) < 0)
						continue;
					junctions[deck] << Junction{ tri, at, e && w };
				}
	if(anchors.isEmpty() && junctions.isEmpty())
	{
		if(!holo)
		{
			result.notes << "Wayfinding: no lift doors, ladders, stairs or branching halls to put signs by.";
			return result;
		}
	}

	// Each destination's walking distances over the whole ship.
	QMap<int, std::vector<float> > fields;
	if(plan.directionSigns)
	{
		QHash<int, QList<int> > targets;
		for(int i = 0; i < walk.nodes.size(); ++i)
		{
			const int d = DestinationOfType(plan.rooms.at(plan.Room(walk.nodes.at(i))).type);
			if(d >= 0)
				targets[d] << i;
		}
		auto cellTargets = [&](int deck, int cx, int cy, int d) {
			for(int k = 0; k < 4; ++k)
			{
				const int n = walk.Node(TriRef(deck, cx, cy, k));
				if(n >= 0)
					targets[d] << n;
			}
		};
		// The ways out: a door from a room to the outside.
		for(const PlanDoor& door : plan.doors)
		{
			const TriRef a(door.deck, door.cx, door.cy, door.side);
			const TriRef b = plan.Across(a, 0);
			const int na = walk.Node(a), nb = walk.Node(b);
			if((na >= 0) != (nb >= 0) && (!plan.Valid(b) || plan.Room(b) < 0 || na < 0))
				targets[kExit] << (na >= 0 ? na : nb);
		}
		for(const PlanLadder& ladder : plan.ladders)
			if(!ladder.skip)
			{
				cellTargets(ladder.deck, ladder.cx, ladder.cy, kLadder);
				cellTargets(ladder.deck + 1, ladder.cx, ladder.cy, kLadder);
			}
		for(const PlanStair& stair : plan.stairs)
			if(!stair.skip)
			{
				int cx, cy;
				plan.StairCell(stair, 0, cx, cy, 0);
				cellTargets(stair.deck, cx, cy, kStairs);
				plan.StairCell(stair, plan.StairCells(stair), cx, cy, 0);
				cellTargets(stair.deck + 1, cx, cy, kStairs);
			}
		for(auto ti = targets.constBegin(); ti != targets.constEnd(); ++ti)
			fields.insert(ti.key(), walk.Field(ti.value()));
	}

	// The rows of a sign at node 'from', read by someone facing 'facing'
	// from 'eye': this deck's places nearest first, then the other decks'
	// ("BRIDGE D3", pointing to the way up or down).
	auto signRows = [&](Atlas& atlas, int from, const QPointF& eye, const QPointF& facing, int skipKind, int most) {
		const int deck = walk.nodes.at(from).deck;
		const QPointF right(facing.y(), -facing.x());
		const int own = DestinationOfType(plan.rooms.at(plan.Room(walk.nodes.at(from))).type);
		struct Row { bool otherDeck; double dist; int d; int arrow; int endDeck; };
		QList<Row> found;
		for(auto fi = fields.constBegin(); fi != fields.constEnd(); ++fi)
		{
			const int d = fi.key();
			if(d == skipKind || d == own)
				continue;
			const float there = fi.value()[size_t(from)];
			if(there > 1e29f || there < plan.cellFeet)
				continue;
			int endDeck = deck;
			const QPointF way = walk.Towards(fi.value(), from, plan.cellFeet * 2.5, endDeck) - eye;
			if(endDeck != deck && (d == kLift || d == kLadder || d == kStairs))
				continue;		// Those only on their own deck.
			const double len = std::sqrt(QPointF::dotProduct(way, way));
			Arrow arrow = ARROW_Up;
			if(len > 1e-6)
			{
				const double r = QPointF::dotProduct(way, right) / len, back = -QPointF::dotProduct(way, facing) / len;
				if(std::fabs(r) >= .4)
					arrow = r > 0 ? ARROW_Right : ARROW_Left;
				else
					arrow = back > 0 ? ARROW_Down : ARROW_Up;
			}
			found << Row{ endDeck != deck, double(there), d, int(arrow), endDeck };
		}
		std::sort(found.begin(), found.end(), [](const Row& a, const Row& b) {
			return a.otherDeck != b.otherDeck ? !a.otherDeck : a.dist < b.dist; });
		QList<int> rows;
		for(const Row& f : found)
		{
			if(rows.size() >= most)
				break;
			const QString name = f.d == kExit && !plan.IsBuilding() ? QString("AIRLOCK") : destinations.at(f.d).label;
			const QString label = f.otherDeck ? QString("%1 %2%3").arg(name)
					.arg(plan.IsBuilding() ? "F" : "D").arg(f.endDeck + 1)
					: name;
			rows << atlas.Add(QString("row:%1:%2").arg(label).arg(f.arrow), [&] {
				return RowPicture(look, label, Arrow(f.arrow), f.d); });
		}
		return rows;
	};

	Atlas atlas;
	const int marker = atlas.Add("marker", [] { return MarkerPicture(); });
	QList<Panel> panels;
	QList<Spot> taken;
	const double signWidth = 2.9, planSide = 1.9, rowFeet = signWidth * kRowH / kRowW;
	int hanging = 0;
	QSet<int> decks;
	for(auto it = anchors.constBegin(); it != anchors.constEnd(); ++it)
		decks << it.key();
	for(auto it = junctions.constBegin(); it != junctions.constEnd(); ++it)
		decks << it.key();
	// The bridges, for the holographic displays.
	QMap<int, QList<TriRef> > bridges;		// A triangle of each bridge room on a deck.
	if(holo)
	{
		QSet<qint64> seenRooms;
		for(const TriRef& t : walk.nodes)
		{
			const int r = plan.Room(t);
			if(plan.rooms.at(r).type.compare("Bridge", Qt::CaseInsensitive) != 0 || seenRooms.contains(qint64(r) * 1000 + t.deck))
				continue;
			seenRooms << qint64(r) * 1000 + t.deck;
			bridges[t.deck] << t;
			decks << t.deck;
		}
	}
	QList<int> deckList = decks.values();
	std::sort(deckList.begin(), deckList.end());
	for(const int deck : deckList)
	{
		const double clear = plan.deckFeet - plan.floorFeet;

		// The deck's plan picture, the same for every place on the deck.
		QRectF box;
		int planPicture = -1;
		if(plan.deckPlans && anchors.contains(deck))
		{
			bool any = false;
			for(const TriRef& t : walk.nodes)
			{
				if(t.deck != deck)
					continue;
				QPointF c[3];
				plan.TriCorners(t, c);
				for(const QPointF& p : c)
				{
					if(!any)
						box = QRectF(p, QSizeF(0, 0));
					box |= QRectF(p, QSizeF(.001, .001));
					any = true;
				}
			}
			if(any)
			{
				const double side = qMax(box.width(), box.height()) + plan.cellFeet;
				box = QRectF(box.center() - QPointF(side / 2, side / 2), QSizeF(side, side));
				const double scale = kPlanPx / side;
				auto px = [&](const QPointF& w) { return QPointF((w.x() - box.left()) * scale, (box.bottom() - w.y()) * scale); };
				QImage image(kPlanPx, kPlanPx, QImage::Format_ARGB32);
				image.fill(look.holo ? QColor(look.panel.red(), look.panel.green(), look.panel.blue(), 110) : look.panel);
				QPainter p(&image);
				p.setPen(Qt::NoPen);
				const QColor roomFill = Mix(look.panel, look.accent, look.pills ? .55 : .3);
				const QColor hallFill = Mix(look.panel, look.pills ? kPillColours[1] : look.ink, .25);
				for(const TriRef& t : walk.nodes)
				{
					if(t.deck != deck)
						continue;
					const QString& type = plan.rooms.at(plan.Room(t)).type;
					QPointF c[3];
					plan.TriCorners(t, c);
					QPolygonF poly;
					for(const QPointF& q : c)
						poly << px(q);
					p.setBrush(IsLiftRoomType(type) ? look.accent : IsHallType(type)
							|| type.compare("Lobby", Qt::CaseInsensitive) == 0 ? hallFill : roomFill);
					p.drawPolygon(poly);
				}
				p.setBrush(look.pills ? kPillColours[2] : look.accent);
				for(const PlanLadder& ladder : plan.ladders)
					if(!ladder.skip && (ladder.deck == deck || ladder.deck + 1 == deck))
					{
						const QPointF c = px(plan.CellCentre(ladder.cx, ladder.cy));
						p.drawRect(QRectF(c - QPointF(2, 2), QSizeF(4, 4)));
					}
				p.setPen(QPen(look.pills ? QColor(255, 204, 153) : look.ink, 1));
				for(const TriRef& t : walk.nodes)
				{
					if(t.deck != deck)
						continue;
					for(int e = 0; e < 3; ++e)
					{
						const TriRef across = plan.Across(t, e);
						if(plan.Valid(across) && plan.Room(across) == plan.Room(t))
							continue;
						if(e == 0 && walk.Node(across) >= 0 && walk.DoorBetween(t, across))
							continue;
						QPointF a, b;
						plan.EdgeEnds(t, e, a, b);
						p.drawLine(px(a), px(b));
					}
				}
				p.end();
				// The same deck drawn twice (the lighthouse's 90 alike) is one picture.
				const QByteArray bits(reinterpret_cast<const char*>(image.constBits()), int(image.sizeInBytes()));
				planPicture = atlas.Add(QString("plan:%1:%2").arg(qHash(bits)).arg(bits.size()), [image] { return image; });
			}
		}

		for(const Anchor& anchor : anchors.value(deck))
		{
			Spot signSpot;
			bool haveSign = false;
			const double reach = plan.cellFeet * 3.5;
			if(plan.directionSigns && firstClear(FindWalls(plan, walk, anchor.tri, anchor.at, signWidth, taken, reach),
					qMax(3.6, qMin(4.6, clear - .4 - rowFeet * 8)), rowFeet * 8, .14, signSpot))
			{
				Panel panel;
				panel.rows << atlas.Add(QString("deck:%1").arg(deck + 1), [&] {
					return HeadingPicture(look, QString("%1 %2").arg(plan.IsBuilding() ? "FLOOR" : "DECK").arg(deck + 1)); });
				panel.rows << signRows(atlas, walk.Node(anchor.tri), signSpot.mid + signSpot.inward * 1.5, -signSpot.inward,
						anchor.kind, 7);
				panel.spot = signSpot;
				panel.height = rowFeet * panel.rows.size();
				panel.bottom = qMax(3.6, qMin(4.6, clear - .4 - panel.height));
				panels << panel;
				taken << signSpot;
				haveSign = true;
				++result.signs;
			}

			// The deck plan, turned so that the way the reader faces is up.
			Spot planSpot;
			if(planPicture >= 0 && firstClear(FindWalls(plan, walk, anchor.tri, haveSign ? signSpot.mid : anchor.at, planSide,
					taken, reach), qMax(3.6, qMin(4.4, clear - .4 - planSide)), planSide, .14, planSpot))
			{
				Panel panel;
				panel.spot = planSpot;
				panel.plan = planPicture;
				panel.height = planSide;
				panel.bottom = qMax(3.6, qMin(4.4, clear - .4 - planSide));
				const QPointF facing = -planSpot.inward;
				const QPointF up = std::fabs(facing.x()) >= std::fabs(facing.y()) ? QPointF(facing.x() > 0 ? 1 : -1, 0)
						: QPointF(0, facing.y() > 0 ? 1 : -1);
				panel.planUp = up;
				panel.planRight = QPointF(up.y(), -up.x());
				panel.planCentre = box.center();
				panel.planHalf = box.width() / 2 * (kPlanPx - 1.0) / kPlanPx;
				panel.marker = planSpot.mid + planSpot.inward * 1.5;
				panels << panel;
				taken << planSpot;
				++result.plans;
			}
		}

		// Hanging signs where the halls branch, back to back, one face to each
		// way along the hall that goes on through; high enough to walk under.
		for(const Junction& j : junctions.value(deck))
		{
			const int most = int((clear - .5 - 6.8) / rowFeet);
			if(most < 1)
				continue;
			const QPointF axis = j.alongX ? QPointF(1, 0) : QPointF(0, 1);
			QList<Panel> pair;
			for(const QPointF& towardsReader : { axis, -axis })
			{
				Panel panel;
				panel.rows = signRows(atlas, walk.Node(j.tri), j.at, -towardsReader, -1, qMin(4, most));
				if(panel.rows.isEmpty())
					continue;
				panel.spot = Spot{ deck, j.at, towardsReader, signWidth };
				panel.off = 0;
				panel.height = rowFeet * panel.rows.size();
				panel.bottom = clear - .5 - panel.height;
				panel.ceiling = clear;
				pair << panel;
			}
			if(pair.isEmpty())
				continue;
			// Both faces the same size, so they make one sign.
			const double h = qMax(pair.first().height, pair.last().height);
			for(Panel& panel : pair)
			{
				panel.height = h;
				panel.bottom = clear - .5 - h;
			}
			pair.first().ceiling = clear;
			if(pair.size() > 1)
				pair.last().ceiling = 0;
			panels << pair;
			++hanging;
		}

		// Holographic displays high on the bridge's walls, the fore wall first
		// (over the forward stations), clear of the game's status displays and
		// everything else on the walls.
		const double holoW = 3.4, holoH = holoW * kHoloH / kHoloW, holoOut = .45;
		const double holoBottom = qMax(5.4, clear - .35 - holoH);
		for(const TriRef& start : bridges.value(deck))
		{
			if(holoBottom + holoH > clear - .1)
				break;
			const int most = plan.holoDisplays == "many" ? 5 : 2;
			QPointF centre(0, 0);
			int count = 0;
			for(const TriRef& t : walk.nodes)
				if(t.deck == deck && plan.Room(t) == plan.Room(start))
				{
					centre += plan.TriCentre(t);
					++count;
				}
			centre /= qMax(1, count);
			int placed = 0;
			while(placed < most)
			{
				const QList<Spot> spots = FindWalls(plan, walk, start, centre, holoW, taken, 0, [&](const Spot& sp) {
					return sp.inward.x() * 10 + std::fabs(sp.mid.y() - centre.y()) * .05; });
				Spot spot;
				if(!firstClear(spots, holoBottom - .35, holoH + .35, holoOut + .1, spot))
					break;
				Panel panel;
				panel.spot = spot;
				panel.holoPlane = true;
				panel.off = holoOut;
				panel.height = holoH;
				panel.bottom = holoBottom;
				const int kind = (placed + result.holoPlanes) % 5;
				panel.picture = atlas.Add(QString("holo:%1").arg(kind), [&] { return HoloPicture(look, plan, kind, kind); });
				panels << panel;
				taken << spot;
				++placed;
			}
			result.holoPlanes += placed;
		}
	}
	result.signs += hanging;
	if(panels.isEmpty())
	{
		result.notes << "Wayfinding: no free wall by the lift doors, ladders and stairs for a sign.";
		return result;
	}
	atlas.Pack();

	// The meshes: a thin panel standing off the wall, its face pictured.
	const QColor noPaint(0, 0, 0, 0);
	int built = 0;
	for(const Panel& panel : panels)
	{
		const Spot& s = panel.spot;
		const QPointF facing = -s.inward, right(facing.y(), -facing.x());
		const double off = panel.off, depth = panel.holoPlane ? .03 : .08, hw = s.width / 2;
		const bool seeThrough = look.holo || panel.holoPlane;
		const AuPoint n = dirToDesign(s.inward), r3 = dirToDesign(right), up(0, 0, 1);
		auto corner = [&](double x, double z, double out) {
			return toDesign(s.deck, s.mid + right * x + s.inward * out, z);
		};
		AuScFaceList faces;
		AuScFaceList* target = &faces;
		auto quad = [&](const AuPoint& a, const AuPoint& b, const AuPoint& c, const AuPoint& d, const AuPoint& normal,
				const QPointF& ua, const QPointF& ub, const QPointF& uc, const QPointF& ud, bool pictured, float opacity,
				float glow) {
			AuScFaceTri t1(AuScPoint(a, ua, normal), AuScPoint(b, ub, normal), AuScPoint(c, uc, normal));
			AuScFaceTri t2(AuScPoint(a, ua, normal), AuScPoint(c, uc, normal), AuScPoint(d, ud, normal));
			for(AuScFaceTri* t : { &t1, &t2 })
			{
				if(pictured)
				{
					t->SetTextureIndex(quint8(slot));
					t->SetPaint(noPaint);
				}
				else
					t->SetPaint(panel.holoPlane ? look.accent : look.body);
				t->SetSelfIllumination(seeThrough ? 1.f : glow);
				if(seeThrough && target == &faces)
					t->SetOpacity(panel.holoPlane ? (pictured ? .5f : .15f) : opacity);
				target->AddFace(*t);
			}
		};
		const double z0 = panel.bottom, z1 = panel.bottom + panel.height;
		const double front = off + depth;
		const QPointF zero(0, 0);
		// The back and the four edges, plain.
		quad(corner(hw, z0, off), corner(-hw, z0, off), corner(-hw, z1, off), corner(hw, z1, off), n * -1, zero, zero, zero, zero, false, .25f, 0.f);
		quad(corner(-hw, z0, off), corner(hw, z0, off), corner(hw, z0, front), corner(-hw, z0, front), up * -1, zero, zero, zero, zero, false, .25f, 0.f);
		quad(corner(-hw, z1, front), corner(hw, z1, front), corner(hw, z1, off), corner(-hw, z1, off), up, zero, zero, zero, zero, false, .25f, 0.f);
		quad(corner(-hw, z0, off), corner(-hw, z0, front), corner(-hw, z1, front), corner(-hw, z1, off), r3 * -1, zero, zero, zero, zero, false, .25f, 0.f);
		quad(corner(hw, z0, front), corner(hw, z0, off), corner(hw, z1, off), corner(hw, z1, front), r3, zero, zero, zero, zero, false, .25f, 0.f);
		if(panel.ceiling > z1)
		{
			// The rod it hangs from, at the joint of the two faces.
			const double rw = .06;
			auto rod = [&](double x, double out, double z) { return toDesign(s.deck, s.mid + right * x + s.inward * out, z); };
			const double c = panel.ceiling;
			quad(rod(-rw, -rw, z1), rod(rw, -rw, z1), rod(rw, -rw, c), rod(-rw, -rw, c), n * -1, zero, zero, zero, zero, false, .25f, 0.f);
			quad(rod(rw, rw, z1), rod(-rw, rw, z1), rod(-rw, rw, c), rod(rw, rw, c), n, zero, zero, zero, zero, false, .25f, 0.f);
			quad(rod(rw, -rw, z1), rod(rw, rw, z1), rod(rw, rw, c), rod(rw, -rw, c), r3, zero, zero, zero, zero, false, .25f, 0.f);
			quad(rod(-rw, rw, z1), rod(-rw, -rw, z1), rod(-rw, -rw, c), rod(-rw, rw, c), r3 * -1, zero, zero, zero, zero, false, .25f, 0.f);
		}
		if(panel.holoPlane)
		{
			const int pic = panel.picture;
			quad(corner(-hw, z0, front), corner(hw, z0, front), corner(hw, z1, front), corner(-hw, z1, front), n,
					atlas.Uv(pic, .5, kHoloH - .5), atlas.Uv(pic, kHoloW - .5, kHoloH - .5), atlas.Uv(pic, kHoloW - .5, .5),
					atlas.Uv(pic, .5, .5), true, .5f, 1.f);
			// The emitter on the wall below it: a solid glowing bar.
			AuScFaceList bar;
			target = &bar;
			const double ew = hw * .7, e0 = z0 - .32, e1 = z0 - .17, eo = .14, wall = .02;
			const QPointF zero(0, 0);
			quad(corner(-ew, e0, eo), corner(ew, e0, eo), corner(ew, e1, eo), corner(-ew, e1, eo), n, zero, zero, zero, zero, false, 1, 1);
			quad(corner(-ew, e0, wall), corner(ew, e0, wall), corner(ew, e0, eo), corner(-ew, e0, eo), up * -1, zero, zero, zero, zero, false, 1, 1);
			quad(corner(-ew, e1, eo), corner(ew, e1, eo), corner(ew, e1, wall), corner(-ew, e1, wall), up, zero, zero, zero, zero, false, 1, 1);
			quad(corner(-ew, e0, wall), corner(-ew, e0, eo), corner(-ew, e1, eo), corner(-ew, e1, wall), r3 * -1, zero, zero, zero, zero, false, 1, 1);
			quad(corner(ew, e0, eo), corner(ew, e0, wall), corner(ew, e1, wall), corner(ew, e1, eo), r3, zero, zero, zero, zero, false, 1, 1);
			quad(corner(ew, e0, wall), corner(-ew, e0, wall), corner(-ew, e1, wall), corner(ew, e1, wall), n * -1, zero, zero, zero, zero, false, 1, 1);
			AuScMesh emitter;
			emitter.AddFaces(bar);
			emitter.SetGroupName(QString("Holo Emitter %1").arg(s.deck + 1));
			if(emitter.IsValid())
				design.Parts().AddPart(emitter);
			target = &faces;
		}
		else if(panel.plan >= 0)
		{
			// Plan point of a panel corner: the middle plus right and up, as far as half the picture.
			const double scale = (kPlanPx - 1.0) / (panel.planHalf * 2);
			auto uvAt = [&](double sx, double sy) {
				const QPointF w = (panel.planRight * sx + panel.planUp * sy) * panel.planHalf;
				return atlas.Uv(panel.plan, kPlanPx / 2.0 + w.x() * scale, kPlanPx / 2.0 - w.y() * scale);
			};
			quad(corner(-hw, z0, front), corner(hw, z0, front), corner(hw, z1, front), corner(-hw, z1, front), n,
					uvAt(-1, -1), uvAt(1, -1), uvAt(1, 1), uvAt(-1, 1), true, .6f, .5f);
			// The marker, a little in front.
			const QPointF m = panel.marker - panel.planCentre;
			const double sx = qBound(-.92, QPointF::dotProduct(m, panel.planRight) / panel.planHalf, .92);
			const double sy = qBound(-.92, QPointF::dotProduct(m, panel.planUp) / panel.planHalf, .92);
			const double mx = sx * hw, mz = (z0 + z1) / 2 + sy * panel.height / 2, mh = .09;
			const double mf = front + .015;
			const QPointF m0 = atlas.Uv(marker, .5, kMarkerPx - .5), m1 = atlas.Uv(marker, kMarkerPx - .5, kMarkerPx - .5);
			const QPointF m2 = atlas.Uv(marker, kMarkerPx - .5, .5), m3 = atlas.Uv(marker, .5, .5);
			quad(corner(mx - mh, mz - mh, mf), corner(mx + mh, mz - mh, mf), corner(mx + mh, mz + mh, mf), corner(mx - mh, mz + mh, mf), n,
					m0, m1, m2, m3, true, 1.f, 1.f);
		}
		else
		{
			// The rows, top first, each its share of the height.
			const double each = panel.height / panel.rows.size();
			for(int i = 0; i < panel.rows.size(); ++i)
			{
				const int pic = panel.rows.at(i);
				const double top = z1 - i * each, bottom = top - each;
				quad(corner(-hw, bottom, front), corner(hw, bottom, front), corner(hw, top, front), corner(-hw, top, front), n,
						atlas.Uv(pic, .5, kRowH - .5), atlas.Uv(pic, kRowW - .5, kRowH - .5), atlas.Uv(pic, kRowW - .5, .5),
						atlas.Uv(pic, .5, .5), true, .6f, .5f);
			}
		}
		AuScMesh mesh;
		mesh.AddFaces(faces);
		mesh.SetGroupName(panel.holoPlane ? QString("Holo Display %1").arg(s.deck + 1) : panel.plan >= 0
				? QString("Deck Plan %1").arg(s.deck + 1) : panel.off == 0
				? QString("Hall Sign %1").arg(s.deck + 1) : QString("Deck Sign %1").arg(s.deck + 1));
		if(mesh.IsValid() && design.Parts().AddPart(mesh))
			++built;
	}
	result.pictures = 0;
	for(auto it = atlas.byKey.constBegin(); it != atlas.byKey.constEnd(); ++it)
		if(it.key().startsWith("plan:"))
			++result.pictures;
	if(result.holoPlanes)
		result.notes << QString("Holographic displays: %1 on the bridge.").arg(result.holoPlanes);
	if(hanging)
		result.notes << QString("Wayfinding: %1 hanging sign(s) where halls branch.").arg(hanging);
	if(built < panels.size())
		result.notes << QString("Wayfinding: %1 of %2 panels could not be added.").arg(panels.size() - built).arg(panels.size());
	result.atlas = atlas.image;
	return result;
}
