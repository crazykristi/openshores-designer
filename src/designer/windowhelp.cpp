//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
// shipgen designer - what each way of making a window does.
//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|

#include "windowhelp.h"
#include "triplan.h"

#include <QPainter>
#include <QPainterPath>
#include <QPolygonF>

QString WindowStyleKey(const TriPlan& plan, const QString& style)
{
	if(style == "screen")
		return "screen";
	if(style == "pane" || style == "slope" || style == "faces")
		return style;
	if(style == "frame" || (style.isEmpty() && plan.windowStyle != "hull"))
		return "frame";
	return plan.hullWindowGlass == "slope" || plan.hullWindowGlass == "faces" ? plan.hullWindowGlass : QString("pane");
}

QString SkylightStyleKey(const TriPlan& plan, const QString& shape)
{
	if(shape == "canopy")
		return plan.canopyOpen ? "sky-canopy" : "sky-canopy-closed";
	if(shape == "hull" || (shape.isEmpty() && plan.windowStyle == "hull"))
		return "sky-hull";
	return "sky-frame";
}

static QString Entry(const QString& label, const QString& text)
{
	return QString("<b>%1</b> %2<br>").arg(label, text);
}

QString WindowStyleText(const TriPlan& plan, const QString& chosen, bool ceiling)
{
	const QString key = ceiling ? SkylightStyleKey(plan, chosen) : WindowStyleKey(plan, chosen);
	QString text;
	if(!ceiling && chosen.isEmpty())
		text += QString("<i>As the ship: what the Hull page says (Windows follow the hull's own triangles %1). "
						"Today that is:</i><br>").arg(plan.windowStyle == "hull" ? "is on" : "is off");
	else if(!ceiling && chosen == "hull")
		text += QString("<i>Follow the hull: the glass is what the Hull page's \"Hull window glass\" says. "
						"Today that is:</i><br>");
	else if(ceiling && chosen.isEmpty())
		text += "<i>Like the wall windows (the Hull page's setting). Today that is:</i><br>";
	if(key == "frame")
		text += Entry("Hull:", "a box is cut straight through the hull, as deep as the hull is there. The hull keeps "
				"its shape everywhere else.")
			+ Entry("Room wall:", "cut to the same box; a frame lines the tunnel from the pane out to the hull.")
			+ Entry("Inside:", "a pane in the wall, with a tunnel behind it out to the hull's surface (a long "
				"tunnel where the hull is far out: the build warns).")
			+ Entry("Outside:", "a framed hole in the hull, square to the wall.")
			+ Entry("Pick it:", "for any hull, as the plain choice; best where the wall is close behind a flat hull.");
	else if(key == "pane")
		text += Entry("Hull:", "the hull in front of the window, inside its outline, is taken out, and walls run "
				"from the glass back to the edge of the hole. Nothing else moves. Where no recess fits (round a "
				"corner, beside another recess) the hull is pressed flat onto the pane, or its own faces are the glass.")
			+ Entry("Room wall:", "cut to the outline; no frame.")
			+ Entry("Inside:", "one clean upright pane just in front of the hull's nearest point, full view out.")
			+ Entry("Outside:", "the pane sits in a recess in the hull; no frame stands out.")
			+ Entry("Pick it:", "for a hull from a 3D model, with big odd faces in front of the windows.");
	else if(key == "slope")
		text += Entry("Hull:", "the hull in front of the window is pressed flat onto a pane that leans with the "
				"hull there (at most 50 degrees); the faces round it stretch to meet it, so the hull stays closed.")
			+ Entry("Room wall:", "cut to the outline; no frame.")
			+ Entry("Inside:", "one clean pane, leaning out with the hull, and no hull standing in the view.")
			+ Entry("Outside:", "a flat patch in the hull's slope, in line with it.")
			+ Entry("Pick it:", "where the hull slopes steeply over the window (a bridge dome, a wedge nose).");
	else if(key == "faces")
		text += Entry("Hull:", "the hull's own faces inside the outline become the glass, as they are, so the "
				"hull keeps its exact shape and edges. If whole faces cover less than half of the outline, the "
				"window is cut with a frame instead.")
			+ Entry("Room wall:", "cut to the outline; no frame.")
			+ Entry("Inside:", "the view is through the hull's faces; a model's big odd faces can stand in it "
				"as shards.")
			+ Entry("Outside:", "no frame and no recess: the window is a patch of the hull itself.")
			+ Entry("Pick it:", "on a hull of fine, smooth faces (a fighter's) where its shape must stay exact.");
	else if(key == "screen")
		text += Entry("Hull:", "left whole. Nothing is cut in it.")
			+ Entry("Room wall:", "cut to the outline, with a faint glowing pane a little inside the room.")
			+ Entry("Inside:", "the room looks out through the hull, as on a screen. The game draws the hull from "
				"outside only, so from inside you see through it. Anything between the wall and the hull that is "
				"drawn from inside (another room's floor, a part of odd shape) stands in the view.")
			+ Entry("Outside:", "nothing shows; the hull is whole.")
			+ Entry("Pick it:", "for a bridge deep inside an armoured ship that has a view on screens. Our 3D "
				"preview draws both sides of faces, so there the hull shows from inside; the game does not.");
	else if(key == "sky-frame")
		text += Entry("Hull:", "a level cutout straight up through the hull.")
			+ Entry("Room ceiling:", "cut to the same shape, with a flat pane.")
			+ Entry("Inside:", "a level pane overhead, with a shaft up to the hull.")
			+ Entry("Outside:", "a hole in the hull's top, framed.")
			+ Entry("Pick it:", "under a flat roof, or where the hull above is level.");
	else if(key == "sky-hull")
		text += Entry("Hull:", "the hull's own surface over the window becomes the glass, in the hull's shape.")
			+ Entry("Room ceiling:", "cut to the outline.")
			+ Entry("Inside:", "the sky through the hull's own faces; neighbouring triangles make one window of "
				"any shape.")
			+ Entry("Outside:", "the glass is part of the hull's surface, with no frame.")
			+ Entry("Pick it:", "under a curved or sloping hull top.");
	else if(key == "sky-canopy-closed")
		text += Entry("Hull:", "the hull over the room's cells is glass from the window sill up, its sides too.")
			+ Entry("Room walls:", "stay, up to just under the pilot's eyes (the eye height above).")
			+ Entry("Inside:", "a closed cockpit under a bubble of glass; the hull is seen from inside.")
			+ Entry("Outside:", "a glass canopy standing in the hull.")
			+ Entry("Pick it:", "for a cockpit under a bubble (a fighter's); draw it over the cells under the canopy and on "
					"over the nose as far as the bubble goes. <i>Open all round</i> takes the walls away too.");
	else if(key == "sky-canopy")
		text += Entry("Hull:", "the hull over the room's cells is glass from the window sill up, its sides too.")
			+ Entry("Room walls:", "open above the sill, so the pilot sees out all round.")
			+ Entry("Inside:", "a bubble of glass all round the seat.")
			+ Entry("Outside:", "a glass canopy standing in the hull.")
			+ Entry("Pick it:", "for a cockpit under a bubble (a fighter's); draw it over the cells under the canopy.");
	return text;
}

QString WallToolText(const QString& tool)
{
	if(tool == "doors")
		return "A door: the wall is cut and a door goes in it, between two rooms or out through the hull. It opens "
			   "and closes, has buttons, and people walk through it.";
	if(tool == "innerWindows")
		return "A window between two rooms: both walls are cut and a pane fills the cut from the window sill to "
			   "its top. Nobody walks through. The two rooms stay separate spaces.";
	if(tool == "balconies")
		return "A balcony: both walls are cut open from a parapet (a third of the room's height) up to the ceiling, "
			   "with no glass. Nobody walks through. Over a room that is open to the deck below, it is a gallery.";
	if(tool == "openings")
		return "An opening: the wall is taken away where you click, with no door at all. Everyone walks through, "
			   "also out through the hull; a wide one in the hull takes vehicles.";
	if(tool == "shields")
		return "A shield: an opening with a field of light in it (the Hull page's shield colour). Everyone passes "
			   "through it, as at a docking bay; vehicles too through a wide one in the hull.";
	if(tool == "shieldDoors")
		return "A shield door: a door that looks like a field of light. It opens and closes and blocks the way "
			   "while closed, as a door does.";
	return QString();
}

//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|

WindowDiagram::WindowDiagram(QWidget* parent) : QWidget(parent)
{
	setToolTip("A cut through the wall and the hull at the window. Left: inside the ship. Right: outside "
			   "(ceiling windows: inside below, outside above). Orange: frame; blue: glass; dotted: faces the game "
			   "does not draw from that side.");
}

void WindowDiagram::SetKey(const QString& key)
{
	if(key == m_key)
		return;
	m_key = key;
	update();
}

void WindowDiagram::paintEvent(QPaintEvent*)
{
	QPainter p(this);
	p.setRenderHint(QPainter::Antialiasing);
	p.fillRect(rect(), QColor(30, 34, 42));
	const double side = qMin(width(), height());
	p.translate((width() - side) / 2, (height() - side) / 2);
	p.scale(side / 120.0, side / 120.0);
	const QColor wallColour(150, 156, 168), hullColour(110, 140, 180), glass(120, 210, 255), frame(255, 170, 60);
	const QColor roomColour(52, 58, 70), skyColour(24, 28, 40);
	const bool ceiling = m_key.startsWith("sky-");
	const bool closed = m_key == "sky-canopy-closed", canopy = closed || m_key == "sky-canopy";
	const QString key = ceiling ? (m_key == "sky-hull" ? QString("faces") : m_key == "sky-frame" ? QString("frame") : m_key)
			: m_key;
	QFont small = font();
	small.setPixelSize(8);
	p.setFont(small);
	// Labels first: they stay upright whatever way the picture is turned.
	auto label = [&](const QString& text, const QPointF& at, const QColor& colour) {
		p.setPen(colour);
		p.drawText(QRectF(at.x() - 55, at.y() - 5, 110, 10), Qt::AlignCenter, text);
	};
	p.fillRect(QRectF(0, 0, 120, 120), skyColour);
	p.save();
	if(ceiling)
	{
		// Outside up: x (inside to outside) goes up, y goes right.
		p.translate(60, 60);
		p.rotate(-90);
		p.translate(-60, -60);
	}
	// Geometry: x runs from the inside (0) to the outside (120); the
	// window is between y = 40 and y = 80.
	const double y0 = 40, y1 = 80;
	// The hull is a slab, sheared where it slopes.
	auto hullX = [&](double y, double shear) { return 74 + shear * (y - 60); };
	const double thick = 12;
	const bool leaning = key == "slope" || key == "pane" || key == "faces";
	const double shear = key == "slope" ? .5 : (leaning ? .22 : 0.0);
	p.fillRect(QRectF(0, 0, 36, 120), roomColour);
	if(canopy)
	{
		p.restore();
		// Not turned: a room with its walls open above the sill and a glass dome over it.
		p.fillRect(QRectF(0, 0, 120, 120), skyColour);
		p.fillRect(QRectF(20, 70, 80, 40), roomColour);
		p.setPen(QPen(wallColour, 3));
		const int wallTop = closed ? 72 : 86;
		p.drawLine(20, 110, 20, wallTop);
		p.drawLine(100, 110, 100, wallTop);
		p.setPen(QPen(hullColour, 3));
		p.drawLine(4, 110, 20, 110);
		p.drawLine(100, 110, 116, 110);
		p.setPen(QPen(glass, 2.5));
		p.drawArc(QRectF(12, 20, 96, 100), 0, 180 * 16);
		p.setPen(QPen(wallColour, 1, Qt::DotLine));
		if(!closed)
		{
			p.drawLine(20, 86, 20, 36);
			p.drawLine(100, 86, 100, 36);
		}
		p.setBrush(QColor(255, 255, 255, 140));
		p.setPen(Qt::NoPen);
		p.drawEllipse(QPointF(60, closed ? 66 : 96), 5, 5);
		label("inside", QPointF(60, 114), QColor(190, 190, 200));
		label("sky", QPointF(60, 8), QColor(190, 190, 200));
		label(closed ? "walls up to the eye" : "walls open", QPointF(60, closed ? 84 : 58), glass);
		return;
	}
	// The room's wall.
	auto wallSlab = [&](bool cut) {
		p.setPen(Qt::NoPen);
		p.setBrush(wallColour);
		if(cut)
		{
			p.drawRect(QRectF(34, 0, 6, y0));
			p.drawRect(QRectF(34, y1, 6, 120 - y1));
		}
		else
			p.drawRect(QRectF(34, 0, 6, 120));
	};
	auto hullSlab = [&](double from, double to) {
		// The hull between y = from and y = to, as a sheared band.
		QPolygonF poly;
		poly << QPointF(hullX(from, shear), from) << QPointF(hullX(from, shear) + thick, from)
			 << QPointF(hullX(to, shear) + thick, to) << QPointF(hullX(to, shear), to);
		p.setPen(Qt::NoPen);
		p.setBrush(hullColour);
		p.drawPolygon(poly);
	};
	auto line = [&](const QColor& c, double w, const QPointF& a, const QPointF& b, Qt::PenStyle style = Qt::SolidLine) {
		p.setPen(QPen(c, w, style, Qt::FlatCap));
		p.drawLine(a, b);
	};
	if(key == "frame")
	{
		wallSlab(true);
		hullSlab(0, y0);
		hullSlab(y1, 120);
		// The tunnel, lined with the frame, and a pane in the wall.
		line(frame, 2.5, QPointF(40, y0), QPointF(hullX(y0, shear), y0));
		line(frame, 2.5, QPointF(40, y1), QPointF(hullX(y1, shear), y1));
		line(frame, 2.5, QPointF(hullX(y0, shear), y0), QPointF(hullX(y0, shear) + thick, y0));
		line(frame, 2.5, QPointF(hullX(y1, shear), y1), QPointF(hullX(y1, shear) + thick, y1));
		line(glass, 3, QPointF(37, y0), QPointF(37, y1));
		label("frame", QPointF(66, 33), frame);
	}
	else if(key == "pane")
	{
		wallSlab(true);
		// The hull is cut away inside the outline; the glass stands just in
		// front of its nearest point, and walls run from it back out.
		hullSlab(0, y0);
		hullSlab(y1, 120);
		const double near1 = hullX(y0, shear) - 2, near2 = hullX(y1, shear) - 2;
		const double glassX = qMin(near1, near2);
		line(hullColour.lighter(130), 2, QPointF(glassX, y0), QPointF(hullX(y0, shear), y0));
		line(hullColour.lighter(130), 2, QPointF(glassX, y1), QPointF(hullX(y1, shear), y1));
		line(glass, 3, QPointF(glassX, y0), QPointF(glassX, y1));
		label("recess", QPointF(80, 33), hullColour.lighter(150));
	}
	else if(key == "slope")
	{
		wallSlab(true);
		// The hull in front pressed flat onto a leaning pane; the hull round
		// it bends in to meet it.
		hullSlab(0, y0);
		hullSlab(y1, 120);
		line(glass, 3, QPointF(hullX(y0, shear) + 1, y0), QPointF(hullX(y1, shear) + 1, y1));
		line(hullColour, 2, QPointF(hullX(y0, shear) + thick, y0), QPointF(hullX(y1, shear) + thick, y1), Qt::DotLine);
		label("pressed flat", QPointF(88, 100), hullColour.lighter(150));
	}
	else if(key == "faces")
	{
		wallSlab(true);
		// The hull's faces inside the outline are the glass, as they are.
		hullSlab(0, y0);
		hullSlab(y1, 120);
		QPolygonF poly;
		poly << QPointF(hullX(y0, shear), y0) << QPointF(hullX(y0, shear) + thick, y0)
			 << QPointF(hullX(y1, shear) + thick, y1) << QPointF(hullX(y1, shear), y1);
		p.setPen(Qt::NoPen);
		p.setBrush(QColor(120, 210, 255, 150));
		p.drawPolygon(poly);
		line(glass, 2.5, QPointF(hullX(y0, shear), y0), QPointF(hullX(y1, shear), y1));
		line(glass, 2.5, QPointF(hullX(y0, shear) + thick, y0), QPointF(hullX(y1, shear) + thick, y1));
		label("hull's faces", QPointF(90, 100), glass);
	}
	else if(key == "screen")
	{
		wallSlab(true);
		// The hull whole; a faint pane in the room; the view goes out through it.
		hullSlab(0, 120);
		line(glass, 3, QPointF(30, y0), QPointF(30, y1), Qt::DotLine);
		p.setPen(QPen(QColor(255, 255, 255, 170), 1.2));
		for(double y : { 50.0, 60.0, 70.0 })
		{
			p.drawLine(QPointF(12, y), QPointF(70, y));
			p.drawLine(QPointF(70, y), QPointF(63, y - 3));
			p.drawLine(QPointF(70, y), QPointF(63, y + 3));
		}
		label("whole", QPointF(86, 100), hullColour.lighter(150));
	}
	p.restore();
	// Names of the parts and of the sides.
	const QColor grey(190, 190, 200);
	if(ceiling)
	{
		label("outside", QPointF(60, 6), grey);
		label("inside", QPointF(60, 114), grey);
	}
	else
	{
		label("inside", QPointF(18, 114), grey);
		label("outside", QPointF(100, 114), grey);
		label("wall", QPointF(37, 8), wallColour);
		label("hull", QPointF(82, 8), hullColour.lighter(150));
	}
}
