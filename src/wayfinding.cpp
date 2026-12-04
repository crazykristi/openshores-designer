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
const int kRowW = 164;					// Room for an arrow and 11 letters.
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
	DrawText(image, 4 + kRowH + 4, (kRowH - 7 * kScale) / 2, label.left(11), look.ink);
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
	}
	return list;
}
const int kLift = 7, kLadder = 8, kStairs = 9;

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

//-- One deck's walk -------------------------------------------------------------------------------------------------------

struct DeckWalk
{
	const TriPlan& plan;
	int deck, W, D;
	DeckWalk(const TriPlan& p, int d) : plan(p), deck(d), W(p.Width()), D(p.Depth()) {}

	int Index(const TriRef& t) const { return (t.cy * W + t.cx) * 4 + t.k; }
	TriRef Ref(int i) const { return TriRef(deck, (i / 4) % W, i / 4 / W, i % 4); }
	int Count() const { return W * D * 4; }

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
	// Whether one can step from t over its edge e.
	bool Step(const TriRef& t, int e, TriRef& to) const
	{
		to = plan.Across(t, e);
		if(!Walkable(to))
			return false;
		if(plan.Room(to) == plan.Room(t))
			return true;
		return e == 0 && DoorBetween(t, to);
	}
	// Walking distance in feet to the nearest of 'targets' from every triangle.
	std::vector<float> Field(const QList<int>& targets) const
	{
		std::vector<float> dist(size_t(Count()), 1e30f);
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
			const TriRef t = Ref(top.second);
			const QPointF c = plan.TriCentre(t);
			for(int e = 0; e < 3; ++e)
			{
				TriRef to;
				if(!Step(t, e, to))
					continue;
				const QPointF d = plan.TriCentre(to) - c;
				const float nd = top.first + float(std::sqrt(QPointF::dotProduct(d, d)));
				const int j = Index(to);
				if(nd < dist[size_t(j)])
				{
					dist[size_t(j)] = nd;
					queue.push(Item(nd, j));
				}
			}
		}
		return dist;
	}
	// A point some way along the shortest walk from t towards the field's targets.
	QPointF Towards(const std::vector<float>& field, TriRef t, double feet) const
	{
		const QPointF start = plan.TriCentre(t);
		QPointF at = start;
		for(int guard = 0; guard < 400; ++guard)
		{
			const float here = field[size_t(Index(t))];
			if(here <= 0)
				break;
			TriRef best;
			float bestDist = here;
			for(int e = 0; e < 3; ++e)
			{
				TriRef to;
				if(Step(t, e, to) && field[size_t(Index(to))] < bestDist)
				{
					bestDist = field[size_t(Index(to))];
					best = to;
				}
			}
			if(!(bestDist < here))
				break;
			t = best;
			at = plan.TriCentre(t);
			const QPointF d = at - start;
			if(QPointF::dotProduct(d, d) >= feet * feet)
				break;
		}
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

// The free wall of the reader's room nearest 'near', within a few cells,
// long enough for a panel 'width' feet wide, clear of the panels placed.
bool FindWall(const TriPlan& plan, const DeckWalk& walk, const TriRef& start, const QPointF& near, double width,
		const QList<Spot>& taken, Spot& out)
{
	const int room = plan.Room(start);
	const double reach = plan.cellFeet * 3.5;
	QSet<int> seen;
	QList<TriRef> todo;
	todo << start;
	seen << walk.Index(start);
	double best = 1e30;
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
				if(!seen.contains(walk.Index(across)) && QPointF::dotProduct(d, d) <= reach * reach)
				{
					seen << walk.Index(across);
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
			const QPointF d = mid - near;
			const double score = QPointF::dotProduct(d, d);
			if(score < best)
			{
				best = score;
				out = Spot{ t.deck, mid, in, width };
			}
		}
	}
	return best < 1e29;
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
	// The pictures down the panel, top first, each a band of the panel's
	// height in proportion to its pixels; or one square deck plan.
	QList<int> rows;
	int		plan = -1;
	// Deck plans: the plan point at the panel's middle, the plan axes along
	// the panel's right and up, and feet of plan to half the panel.
	QPointF	planCentre, planRight, planUp;
	double	planHalf = 1;
	QPointF	marker;				// Where the reader stands, in plan space.
};

}	// namespace

WayfindingResult AddWayfinding(AuDesign& design, const TriPlan& plan, const AuMatrix4x4& turn, const AuPoint& shift, int slot)
{
	WayfindingResult result;
	if(!plan.directionSigns && !plan.deckPlans)
		return result;
	const SignLook look = LookFor(plan);
	const QList<Destination>& destinations = Destinations();

	// The places, deck by deck.
	QMap<int, QList<Anchor> > anchors;
	auto addAnchor = [&](const TriRef& t, const QPointF& at, int kind) {
		if(!plan.Valid(t) || plan.Room(t) < 0 || IsLiftRoomType(plan.rooms.at(plan.Room(t)).type))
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
		if(deck < 0 || deck >= plan.Decks())
			return;
		for(int k = 0; k < 4; ++k)
		{
			const TriRef t(deck, cx, cy, k);
			if(plan.Valid(t) && plan.Room(t) >= 0 && !IsOpenToDeckBelowType(plan.rooms.at(plan.Room(t)).type))
			{
				addAnchor(t, plan.CellCentre(cx, cy), kind);
				return;
			}
		}
	};
	for(const PlanDoor& door : plan.doors)
	{
		const TriRef a(door.deck, door.cx, door.cy, door.side);
		const TriRef b = plan.Across(a, 0);
		if(!plan.Valid(a) || !plan.Valid(b) || plan.Room(a) < 0 || plan.Room(b) < 0)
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
	if(anchors.isEmpty())
	{
		result.notes << "Wayfinding: no lift doors, ladders or stairs to put signs by.";
		return result;
	}

	Atlas atlas;
	const int marker = atlas.Add("marker", [] { return MarkerPicture(); });
	QList<Panel> panels;
	QList<Spot> taken;
	const double signWidth = 2.4, planSide = 1.9;
	for(auto di = anchors.constBegin(); di != anchors.constEnd(); ++di)
	{
		const int deck = di.key();
		const DeckWalk walk(plan, deck);
		double z0f = plan.DeckFloor(deck) + plan.floorFeet / 2, z1f = plan.DeckFloor(deck) + plan.deckFeet - plan.floorFeet / 2;
		const double clear = z1f - z0f;

		// Each destination's walking distances, worked out once a deck.
		QMap<int, std::vector<float> > fields;
		if(plan.directionSigns)
		{
			QHash<int, QList<int> > targets;
			for(int i = 0; i < walk.Count(); ++i)
			{
				const TriRef t = walk.Ref(i);
				if(!walk.Walkable(t))
					continue;
				const int d = DestinationOfType(plan.rooms.at(plan.Room(t)).type);
				if(d >= 0)
					targets[d] << i;
			}
			for(const PlanLadder& ladder : plan.ladders)
				if(!ladder.skip && (ladder.deck == deck || ladder.deck + 1 == deck))
					for(int k = 0; k < 4; ++k)
						if(walk.Walkable(TriRef(deck, ladder.cx, ladder.cy, k)))
							targets[kLadder] << walk.Index(TriRef(deck, ladder.cx, ladder.cy, k));
			for(const PlanStair& stair : plan.stairs)
				if(!stair.skip && (stair.deck == deck || stair.deck + 1 == deck))
				{
					int cx, cy;
					plan.StairCell(stair, stair.deck == deck ? 0 : plan.StairCells(stair), cx, cy, 0);
					for(int k = 0; k < 4; ++k)
						if(walk.Walkable(TriRef(deck, cx, cy, k)))
							targets[kStairs] << walk.Index(TriRef(deck, cx, cy, k));
				}
			for(auto ti = targets.constBegin(); ti != targets.constEnd(); ++ti)
				fields.insert(ti.key(), walk.Field(ti.value()));
		}

		// The deck's plan picture, the same for every place on the deck.
		QRectF box;
		int planPicture = -1;
		if(plan.deckPlans)
		{
			bool any = false;
			for(int i = 0; i < walk.Count(); ++i)
			{
				const TriRef t = walk.Ref(i);
				if(!plan.Valid(t) || plan.Room(t) < 0)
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
				for(int i = 0; i < walk.Count(); ++i)
				{
					const TriRef t = walk.Ref(i);
					if(!plan.Valid(t) || plan.Room(t) < 0)
						continue;
					const QString& type = plan.rooms.at(plan.Room(t)).type;
					QPointF c[3];
					plan.TriCorners(t, c);
					QPolygonF poly;
					for(const QPointF& q : c)
						poly << px(q);
					p.setBrush(IsLiftRoomType(type) ? look.accent : type.compare("Hall", Qt::CaseInsensitive) == 0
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
				for(int i = 0; i < walk.Count(); ++i)
				{
					const TriRef t = walk.Ref(i);
					if(!plan.Valid(t) || plan.Room(t) < 0)
						continue;
					for(int e = 0; e < 3; ++e)
					{
						const TriRef across = plan.Across(t, e);
						if(plan.Valid(across) && plan.Room(across) == plan.Room(t))
							continue;
						if(e == 0 && plan.Valid(across) && plan.Room(across) >= 0 && walk.DoorBetween(t, across))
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

		for(const Anchor& anchor : di.value())
		{
			// The direction sign's rows: nearest first, seven at most.
			QList<QPair<double, int> > rows;
			Spot signSpot;
			bool haveSign = false;
			if(plan.directionSigns && FindWall(plan, walk, anchor.tri, anchor.at, signWidth, taken, signSpot))
			{
				const QPointF facing = -signSpot.inward;
				const QPointF right(facing.y(), -facing.x());
				const int ownDestination = DestinationOfType(plan.rooms.at(plan.Room(anchor.tri)).type);
				QList<QPair<double, QPair<int, int> > > found;
				for(auto fi = fields.constBegin(); fi != fields.constEnd(); ++fi)
				{
					const int d = fi.key();
					if(d == anchor.kind || d == ownDestination)
						continue;
					const float there = fi.value()[size_t(walk.Index(anchor.tri))];
					if(there > 1e29f || there < plan.cellFeet)
						continue;
					const QPointF way = walk.Towards(fi.value(), anchor.tri, plan.cellFeet * 2.5) - (signSpot.mid + signSpot.inward * 1.5);
					const double len = std::sqrt(QPointF::dotProduct(way, way));
					Arrow arrow = ARROW_Up;
					if(len > 1e-6)
					{
						const double r = QPointF::dotProduct(way, right) / len, back = QPointF::dotProduct(way, signSpot.inward) / len;
						if(std::fabs(r) >= .4)
							arrow = r > 0 ? ARROW_Right : ARROW_Left;
						else
							arrow = back > 0 ? ARROW_Down : ARROW_Up;
					}
					found << qMakePair(double(there), qMakePair(d, int(arrow)));
				}
				std::sort(found.begin(), found.end(), [](const QPair<double, QPair<int, int> >& a,
						const QPair<double, QPair<int, int> >& b) { return a.first < b.first; });
				Panel panel;
				panel.rows << atlas.Add(QString("deck:%1").arg(deck + 1), [&] {
					return HeadingPicture(look, QString("DECK %1").arg(deck + 1)); });
				int n = 0;
				for(const auto& f : found)
				{
					if(n >= 7)
						break;
					const int d = f.second.first, arrow = f.second.second;
					panel.rows << atlas.Add(QString("row:%1:%2").arg(d).arg(arrow), [&] {
						return RowPicture(look, destinations.at(d).label, Arrow(arrow), d); });
					++n;
				}
				panel.spot = signSpot;
				panel.height = signWidth * kRowH / kRowW * panel.rows.size();
				panel.bottom = qMax(3.6, qMin(4.6, clear - .4 - panel.height));
				panels << panel;
				taken << signSpot;
				haveSign = true;
				++result.signs;
			}

			// The deck plan, turned so that the way the reader faces is up.
			Spot planSpot;
			if(planPicture >= 0 && FindWall(plan, walk, anchor.tri, haveSign ? signSpot.mid : anchor.at, planSide, taken, planSpot))
			{
				Panel panel;
				panel.spot = planSpot;
				panel.plan = planPicture;
				panel.height = planSide;
				panel.bottom = qMax(3.6, qMin(4.4, clear - .4 - planSide));
				const QPointF facing = -planSpot.inward;
				QPointF up = std::fabs(facing.x()) >= std::fabs(facing.y()) ? QPointF(facing.x() > 0 ? 1 : -1, 0)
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
	}
	if(panels.isEmpty())
	{
		result.notes << "Wayfinding: no free wall by the lift doors, ladders and stairs for a sign.";
		return result;
	}
	atlas.Pack();

	// The meshes: a thin panel standing off the wall, its face pictured.
	auto toDesign = [&](int deck, const QPointF& w, double up) {
		return turn.Project(AuPoint(w.x(), w.y(), plan.DeckFloor(deck) + plan.floorFeet / 2 + up)) + shift;
	};
	auto dirToDesign = [&](const QPointF& d) { return turn.Project(AuPoint(d.x(), d.y(), 0)) - turn.Project(AuPoint(0, 0, 0)); };
	const QColor noPaint(0, 0, 0, 0);
	int built = 0;
	for(const Panel& panel : panels)
	{
		const Spot& s = panel.spot;
		const QPointF facing = -s.inward, right(facing.y(), -facing.x());
		const double off = .04, depth = .08, hw = s.width / 2;
		const AuPoint n = dirToDesign(s.inward), r3 = dirToDesign(right), up(0, 0, 1);
		auto corner = [&](double x, double z, double out) {
			return toDesign(s.deck, s.mid + right * x + s.inward * out, z);
		};
		AuScFaceList faces;
		auto quad = [&](const AuPoint& a, const AuPoint& b, const AuPoint& c, const AuPoint& d, const AuPoint& normal,
				const QPointF& ua, const QPointF& ub, const QPointF& uc, const QPointF& ud, bool pictured, float opacity) {
			AuScFaceTri t1(AuScPoint(a, ua, normal), AuScPoint(b, ub, normal), AuScPoint(c, uc, normal));
			AuScFaceTri t2(AuScPoint(a, ua, normal), AuScPoint(c, uc, normal), AuScPoint(d, ud, normal));
			for(AuScFaceTri* t : { &t1, &t2 })
			{
				if(pictured)
				{
					t->SetTextureIndex(quint8(slot));
					t->SetPaint(noPaint);
					t->SetSelfIllumination(look.holo ? 1.f : .5f);
				}
				else
				{
					t->SetPaint(look.body);
					if(look.holo)
						t->SetSelfIllumination(1.f);
				}
				if(look.holo)
					t->SetOpacity(opacity);
				faces.AddFace(*t);
			}
		};
		const double z0 = panel.bottom, z1 = panel.bottom + panel.height;
		const double front = off + depth;
		const QPointF zero(0, 0);
		// The back and the four edges, plain.
		quad(corner(hw, z0, off), corner(-hw, z0, off), corner(-hw, z1, off), corner(hw, z1, off), n * -1, zero, zero, zero, zero, false, .25f);
		quad(corner(-hw, z0, off), corner(hw, z0, off), corner(hw, z0, front), corner(-hw, z0, front), up * -1, zero, zero, zero, zero, false, .25f);
		quad(corner(-hw, z1, front), corner(hw, z1, front), corner(hw, z1, off), corner(-hw, z1, off), up, zero, zero, zero, zero, false, .25f);
		quad(corner(-hw, z0, off), corner(-hw, z0, front), corner(-hw, z1, front), corner(-hw, z1, off), r3 * -1, zero, zero, zero, zero, false, .25f);
		quad(corner(hw, z0, front), corner(hw, z0, off), corner(hw, z1, off), corner(hw, z1, front), r3, zero, zero, zero, zero, false, .25f);
		if(panel.plan >= 0)
		{
			// Plan point of a panel corner: the middle plus right and up, as far as half the picture.
			auto uvAt = [&](double sx, double sy) {
				const QPointF w = panel.planCentre + (panel.planRight * sx + panel.planUp * sy) * panel.planHalf;
				const double scale = kPlanPx / (panel.planHalf * 2 * kPlanPx / (kPlanPx - 1.0));
				const double half = kPlanPx / 2.0;
				return atlas.Uv(panel.plan, half + (w.x() - panel.planCentre.x()) * scale, half - (w.y() - panel.planCentre.y()) * scale);
			};
			quad(corner(-hw, z0, front), corner(hw, z0, front), corner(hw, z1, front), corner(-hw, z1, front), n,
					uvAt(-1, -1), uvAt(1, -1), uvAt(1, 1), uvAt(-1, 1), true, .6f);
			// The marker, a little in front.
			const QPointF m = panel.marker - panel.planCentre;
			const double sx = qBound(-.92, QPointF::dotProduct(m, panel.planRight) / panel.planHalf, .92);
			const double sy = qBound(-.92, QPointF::dotProduct(m, panel.planUp) / panel.planHalf, .92);
			const double mx = sx * hw, mz = (z0 + z1) / 2 + sy * panel.height / 2, mh = .09;
			const double mf = front + .015;
			const QPointF m0 = atlas.Uv(marker, .5, kMarkerPx - .5), m1 = atlas.Uv(marker, kMarkerPx - .5, kMarkerPx - .5);
			const QPointF m2 = atlas.Uv(marker, kMarkerPx - .5, .5), m3 = atlas.Uv(marker, .5, .5);
			const int before = faces.size();
			quad(corner(mx - mh, mz - mh, mf), corner(mx + mh, mz - mh, mf), corner(mx + mh, mz + mh, mf), corner(mx - mh, mz + mh, mf), n,
					m0, m1, m2, m3, true, 1.f);
			for(int i = before; i < faces.size(); ++i)
				faces.at(i)->SetSelfIllumination(1.f);
		}
		else
		{
			// The rows, top first, each its share of the height.
			const double rowFeet = panel.height / panel.rows.size();
			for(int i = 0; i < panel.rows.size(); ++i)
			{
				const int pic = panel.rows.at(i);
				const double top = z1 - i * rowFeet, bottom = top - rowFeet;
				quad(corner(-hw, bottom, front), corner(hw, bottom, front), corner(hw, top, front), corner(-hw, top, front), n,
						atlas.Uv(pic, .5, kRowH - .5), atlas.Uv(pic, kRowW - .5, kRowH - .5), atlas.Uv(pic, kRowW - .5, .5),
						atlas.Uv(pic, .5, .5), true, .6f);
			}
		}
		AuScMesh mesh;
		mesh.AddFaces(faces);
		mesh.SetGroupName(panel.plan >= 0 ? QString("Deck Plan %1").arg(s.deck + 1) : QString("Deck Sign %1").arg(s.deck + 1));
		if(mesh.IsValid() && design.Parts().AddPart(mesh))
			++built;
	}
	result.pictures = 0;
	for(auto it = atlas.byKey.constBegin(); it != atlas.byKey.constEnd(); ++it)
		if(it.key().startsWith("plan:"))
			++result.pictures;
	if(built < panels.size())
		result.notes << QString("Wayfinding: %1 of %2 panels could not be added.").arg(panels.size() - built).arg(panels.size());
	result.atlas = atlas.image;
	return result;
}
