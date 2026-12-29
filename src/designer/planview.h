//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
// shipgen designer - the triangle grid of one deck, seen from above.
//
// The left button draws and the right button rubs out. What is drawn
// depends on the mode: hull triangles, the triangles of the chosen room, a
// door on the cell edge under the mouse (the triangle under the mouse stands
// on that edge), a ladder up from the cell, a window, a vehicle parking spot
// (on the grid corner nearest the mouse), a contrail or weapon emitter (on
// the hull triangle clicked), or paint. The wheel zooms, the
// middle button pans. With the mirror on, everything drawn on one side of
// the ship is drawn on the other side as well.
//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|

#ifndef SHIPGEN_PLANVIEW_H
#define SHIPGEN_PLANVIEW_H

#include <QPointF>
#include <QPolygonF>
#include <QVector>
#include <QWidget>
class QPainter;

#include <QHash>
#include "auscface.h"
#include "triplan.h"
#include "planbuild.h"

class PlanView : public QWidget
{
	Q_OBJECT

public:
	void	SetDoorTexture(int texture) { m_doorTexture = texture; }
	// What the door tool puts in from now on (PlanDoor::kind): "" a door,
	// "window" a window between two rooms, "balcony".
	void	SetDoorKind(const QString& kind) { m_doorKind = kind; }
	void	SetWindowStyle(const QString& style) { m_windowStyle = style; }	// PlanDoor::style of wall windows put in from now on.
	void	SetSkylightShape(const QString& shape) { m_skylightShape = shape; }	// PlanSkylight::shape.
	// For hull doors placed from now on, or right clicked: as in PlanDoor.
	void	SetDoorExit(const QString& exit, double rampRun)
	{
		m_doorExit = exit;
		m_doorRampRun = rampRun;
	}
	// Doors and hatches placed from now on, or right clicked, start open.
	void	SetDoorOpen(bool open) { m_doorOpen = open; }
	// Stairs and ramps placed from now on, or right clicked: "" stairs or
	// "ramp", 1 to 3 cells wide, "" normal, "steep" or "gentle".
	void	SetStairStyle(const QString& kind, int width, const QString& slope)
	{ m_stairKind = kind; m_stairWidth = width; m_stairSlope = slope; }
	// The hatch tool puts doors in the floor of the deck shown (true) or its ceiling.
	void	SetHatchFloor(bool floor) { m_hatchFloor = floor; }
	// How doors in floors and ceilings placed or right clicked from now on are
	// climbed (PlanHatch::way, ladderAt, rampSide).
	void	SetHatchWay(const QString& way, int ladderAt, int rampSide)
	{ m_hatchWay = way; m_hatchLadderAt = ladderAt; m_hatchRampSide = rampSide; }
	enum Mode { HullMode, RoomMode, DoorMode, LadderMode, PaintMode, WindowMode, GroundParkingMode, SpaceParkingMode, SpacecraftParkingMode, StairMode,
			ContrailMode, WeaponMode, SkylightMode, MarkingMode,
			// The Crew step: stations, berths, transporter pads and walk paths placed by hand.
			StationMode, BerthMode, PadMode, HoloMode, PathMode,
			// Building mode: more parking, ground areas and props.
			RocketParkingMode, WaterParkingMode, AreaMode, PropMode,
			// Building pieces (#24): domes, spires, columns, arches, roofs and the like.
			PieceMode,
			// A generic vehicle spot for the vehicle SetParkingVehicle picked.
			VehicleParkingMode,
			// Space vehicle launchers and recovery runways (PlanParking).
			LauncherMode, RecoveryMode,
			// Doors in the ceiling or the floor (SetHatchFloor).
			HatchMode,
			// Straight edges and slopes the hull follows (PlanLine): a click on a
			// grid corner starts one, a click on another (this deck or another)
			// ends it; the right button takes one away.
			LineMode };
	enum Brush { TriangleBrush, CellBrush, WideBrush };

	explicit PlanView(QWidget* parent = 0);

	void	SetPlan(TriPlan* plan);		// Not owned.
	void	SetDeck(int deck);
	int		Deck() const { return m_deck; }
	void	SetMode(Mode mode);
	Mode	CurrentMode() const { return m_mode; }
	void	SetBrush(Brush brush) { m_brush = brush; }
	void	SetMirror(bool mirror) { m_mirror = mirror; update(); }
	// The decks just below and above this one, drawn over it see-through
	// (the user, 2026-11-30), so rooms can be placed over or under others.
	// Where the working turrets can fire (TurretFields): a disc round each on
	// this deck, and round one about to be placed.
	void	SetShowFields(bool show) { m_showFields = show; update(); }
	const QList<TurretField>&	Fields();
	void	SetShowNeighbourDecks(bool below, bool above) { m_showBelow = below; m_showAbove = above; update(); }
	void	SetRoom(int room) { m_room = room; }
	void	SetPaintIndex(int paint) { m_paintIndex = paint; }
	void	SetEmitterSize(double feet) { m_emitterFeet = feet; }		// For contrail emitters placed from now on.
	// The weapon bay of weapon emitters placed from now on, or right clicked:
	// a fire control module, 0 for the ship's (PlanEmitter::module).
	// The fire control station (its bay, PlanStation::bay) weapon emitters
	// placed from now on fire for.
	void	SetWeaponBay(int bay) { m_weaponBay = bay; }
	// What the Crew step's tools put in from now on (PlanStation, PlanBerth).
	void	SetStationChoice(const QString& type, const QString& seat, int module)
	{
		m_stationType = type;
		m_stationSeat = seat;
		m_stationModule = module;
		update();
	}
	void	SetBerthKind(const QString& kind) { m_berthKind = kind; }
	// What the hologram tool puts down: its deck and place are the click's.
	void	SetHoloChoice(const QString& kind, const QString& place, double size, double height)
	{
		m_holo.kind = kind;
		m_holo.place = place;
		m_holo.size = size;
		m_holo.height = place == "floating" ? height : 0;
		update();
	}
	// Building mode: the kind of ground area (PlanArea::kind) and of prop
	// (PlanProp::kind) the tools put in from now on.
	void	SetAreaKind(const QString& kind) { m_areaKind = kind; update(); }
	void	SetPropKind(const QString& kind) { m_propKind = kind; update(); }
	// The kind of building piece (PlanPiece) the piece tool puts in from now
	// on, with its shape and style ("" for the kind's first), its paint (a
	// palette entry) and its tint (-1 for its own).
	void	SetPiece(const QString& kind, const QString& shape, const QString& style, int paint, int tint)
	{
		m_pieceKind = kind;
		m_pieceShape = shape;
		m_pieceStyle = style;
		m_piecePaint = paint;
		m_pieceTint = tint;
		m_pieceDrag = false;
		update();
	}
	void	SetPiecePart(int trim, double lift, double lean, const QString& base)
	{
		m_pieceTrim = trim;
		m_pieceLift = lift;
		m_pieceLean = lean;
		m_pieceBase = base;
	}
	// A turret's weapon (PlanPiece::weapon), "" for the shape alone.
	void	SetPieceWeapon(const QString& weapon) { m_pieceWeapon = weapon; }
	// Whether an arch snaps to the door it is put by (SnapArchToDoor): on, a click
	// near a door fits the arch to that doorway; off, or with no door near, the
	// arch is dragged out from one end to the other.
	void	SetSnapArches(bool on) { m_snapArches = on; update(); }
	void	SetParkingVehicle(const QString& key) { m_parkingVehicle = key; update(); }	// PlanVehicles' key.
	void	SetMarking(int marking, double widthFeet) { m_marking = marking; m_markingFeet = widthFeet; }	// PlanEmitter::marking.

	// The triangles a room fits in, from the last time the hull was shaped.
	// The ones that do not are marked.
	void	SetRoomable(const QVector<QVector<bool> >& roomable);
	void	ClearRoomable();

	// The shaped hull, to show contrail emitters where they end up on it.
	void	SetHullTris(const AuScTriList& tris);

	// A click did nothing and the status bar says why (Notice); the text
	// stays until the mouse leaves that triangle.
	bool	HasNotice() const { return !m_notice.isEmpty(); }

	void	FitToWindow();

signals:
	void	AboutToChange();				// Before an edit, for the undo stack.
	void	PlanChanged(bool hullChanged);
	void	Hover(const QString& text);

protected:
	void	paintEvent(QPaintEvent* event) override;
	void	mousePressEvent(QMouseEvent* event) override;
	void	mouseMoveEvent(QMouseEvent* event) override;
	void	mouseReleaseEvent(QMouseEvent* event) override;
	bool	PlaceDoorInRow(int deck, int cx, int cy, int side);
	void	wheelEvent(QWheelEvent* event) override;
	void	resizeEvent(QResizeEvent* event) override;
	void	keyPressEvent(QKeyEvent* event) override;
	void	leaveEvent(QEvent* event) override;

private:
	QPointF	ToScreen(const QPointF& world) const;
	QPointF	ToWorld(const QPointF& screen) const;
	bool	TriangleAt(const QPointF& screen, TriRef& out) const;
	int		SpacecraftSpotUnder(const QPointF& world) const;	// Index in parking, -1 if none.
	void	Apply(const TriRef& t, bool erase);
	void	ApplyOne(const TriRef& t, bool erase);
	QColor	TriangleColour(const TriRef& t) const;
	// Says why a click did nothing. The text stays until the mouse leaves
	// the triangle, rather than being replaced by the hover text at once.
	void	Notice(const TriRef& t, const QString& text);
	// The grid corner nearest a point of the plan.
	// 'beyond': how many cells past the grid's edge the corner may be (the
	// site, so that it can hold the hull's skin round cells at the edge).
	void	NearestCorner(const QPointF& world, int& ix, int& iy, int beyond = 0) const;
	int		SiteBeyond() const;
	// Where a contrail emitter is drawn: where it ends up on the hull.
	QPointF	ContrailSpot(const PlanEmitter& e) const;

	bool	IsParkingMode() const
	{
		return m_mode == GroundParkingMode || m_mode == SpaceParkingMode || m_mode == SpacecraftParkingMode
				|| m_mode == RocketParkingMode || m_mode == WaterParkingMode || m_mode == VehicleParkingMode
				|| m_mode == LauncherMode || m_mode == RecoveryMode;
	}
	int		AreaAt(const QPointF& world) const;		// Index in areas on this deck, -1 if none.
	int		PropAt(const QPointF& world) const;		// Index in props on this deck, -1 if none.
	int		PieceAt(const QPointF& cells) const;	// Index in pieces on this deck, -1 if none.
	QPointF	PieceSnap(const QPointF& cells, bool wholeCells) const;
	void	PaintPieces(QPainter& p, double cellPixels);
	void	PaintGround(QPainter& p, double cellPixels);
	QString		m_areaKind = "field";
	QString		m_propKind = "tree";
	QString		m_pieceKind = "dome", m_pieceShape, m_pieceStyle;
	int			m_piecePaint = 0, m_pieceTint = -1;
	int			m_pieceTrim = -1;		// The parts' (pieceparts.h): second paint, feet up, degrees,
	double		m_pieceLift = 0, m_pieceLean = 0;
	QString		m_pieceWeapon;
	QString		m_pieceBase;			// what they stand on.
	bool		m_pieceDrag = false;
	bool		m_snapArches = true;
	QPointF		m_pieceA, m_pieceB;		// In cells.
	QString		m_parkingVehicle = "SUV";
	bool		m_areaDrag = false;
	int			m_areaX0 = 0, m_areaY0 = 0, m_areaX1 = 0, m_areaY1 = 0;

	TriPlan*	m_plan = 0;
	int			m_deck = 0;
	Mode		m_mode = HullMode;
	Brush		m_brush = CellBrush;
	bool		m_mirror = true;
	bool		m_showFields = false;
	QList<TurretField>	m_fields;
	QString		m_fieldsOf;				// The pieces and the hull they were found for.
	int			m_hullCount = 0;		// Counts the hulls given (SetHullTris).
	TurretField	m_hoverField;
	QString		m_hoverFieldOf;
	void		PaintField(QPainter& p, const TurretField& f, const QPointF& at);
	void		PaintFields(QPainter& p);
	bool		m_showBelow = false;
	bool		m_showAbove = false;
	int			m_room = 0;
	int			m_paintIndex = 0;
	double		m_emitterFeet = 6.5616798;
	int			m_weaponBay = 0;
	int			m_marking = 1;
	double		m_markingFeet = 10.;

	QVector<QVector<bool> >	m_roomable;
	AuScTriList	m_hullTris;
	mutable QHash<qint64, QPointF>	m_contrailSpots;

	// The Crew step. Items are kept in cell units from the grid's corner 0,0.
	QString		m_stationType = "helm";
	QString		m_stationSeat;
	PlanHolo	m_holo;						// The next hologram: kind, place, size.
	int			m_stationModule = 0;
	QString		m_berthKind = "crew";
	double		m_itemYaw = 0;				// Degrees from fore, towards port; R turns it 45 degrees.
	bool		m_pathDrag = false;
	TriRef		m_pathStart;
	QPointF		m_pathEnd;					// Plan point the dragged path ends at, for drawing it.
	bool	CrewMode() const { return m_mode == StationMode || m_mode == BerthMode || m_mode == PadMode || m_mode == HoloMode || m_mode == PathMode; }
	QPointF	ToCells(const QPointF& world) const;
	// The outline of an item on the floor, in plan feet: kind 0 a station
	// (with 'seat' "desk" or a chair), 1 a berth, 2 a pad.
	QPolygonF	ItemOutline(int kind, const QPointF& world, double yawDegrees, const QString& seat) const;
	// The room the whole outline is in, -1 if it is not in one room.
	int		OutlineRoom(int deck, const QPolygonF& outline) const;
	double	HoloMost(const QPointF& world) const;	// The largest hologram there, feet.
	// The hand-placed item of the mode under a plan point, index in its list or -1.
	int		CrewItemAt(const QPointF& world) const;
	int		PathAt(const QPointF& world) const;
	void	CrewClick(const QPointF& world, const TriRef& t, bool erase);
	void	PaintCrew(QPainter& p, double cellPixels);
	int			m_parkingFacing = 0;	// Where spots placed from now on face (ParkingFacing; R turns them).
	bool		m_hovering = false;
	QPointF		m_hoverWorld;

	double		m_scale = 12.0;			// Pixels per foot.
	QPointF		m_offset;				// Screen position of the world origin.
	bool		m_drawing = false;
	bool		m_erasing = false;
	bool		m_panning = false;
	bool		m_hullTouched = false;
	QPointF		m_lastMouse;
	TriRef		m_lastTri;
	bool		m_haveLast = false;
	QString		m_notice;
	TriRef		m_noticeTri;

	// Windows being dragged along walls: put in (or, from a window, taken out)
	// wherever the mouse passes; those put in share a row.
	bool	m_windowDrag = false;
	bool	m_windowAdding = false;
	int		m_windowRow = 0;
	bool	WindowEdgeAt(const QPointF& world, const TriRef& t, TriRef& w, int& we) const;
	bool	WindowOuter(const TriRef& a, int edge) const;
	void	DragWindow(const TriRef& w, int we);
	// The window the mouse would put in (or take out): its edge, and what the
	// run it would join comes to. m_winHoverEdge is -1 when there is none.
	TriRef	m_winHoverTri;
	int		m_winHoverEdge = -1;
	bool	m_winHoverTaking = false;		// A window is there: a click takes it out.
	void	UpdateWindowHover(const QPoint& pos);
	// The wall run the hovered window would be one window with, as the build
	// joins them: its ends, how many windows, whether the wall zigzags.
	struct WindowJoin { QPointF from, to; int count = 1; bool zigzag = false; double length = 0; double chord = 0; };
	WindowJoin	JoinedWindows(const TriRef& w, int we) const;
	// A door being dragged along a wall into a row.
	bool	m_doorDrag = false;
	bool	m_doorMoved = false;
	bool	m_doorHadOne = false;
	TriRef	m_doorStart;
	int		m_doorAlong = 0;
	int		m_doorRow = 0;
	int		m_doorMirrorRow = 0;
	int		m_doorTexture = -1;
	QString	m_doorKind;
	QString	m_skylightShape;
	QString	m_windowStyle;
	int		m_screenNoticeRow = -1;		// The window row the screen notice was last shown for.
	QString	m_doorExit;
	double	m_doorRampRun = 0;
	bool	m_doorOpen = false;
	QString	m_stairKind;
	int		m_stairWidth = 1;
	QString	m_stairSlope;
	// A hatch (door in the floor or ceiling) being dragged into a rectangle of
	// cells: one row, one door.
	bool	m_hatchFloor = false;
	QString	m_hatchWay;
	int		m_hatchLadderAt = -1;
	int		m_hatchRampSide = -1;
	// A straight line begun (LineMode): its first corner.
	bool	m_lineStarted = false;
	int		m_lineDeck = 0, m_lineX = 0, m_lineY = 0;
	void	LineClick(const QPointF& world, bool erase);
	void	PaintLines(QPainter& p, double cellPixels);
	bool	m_hatchDrag = false;
	bool	m_hatchMoved = false;
	bool	m_hatchHadOne = false;
	int		m_hatchDeck = 0;		// The lower deck.
	int		m_hatchX0 = 0, m_hatchY0 = 0, m_hatchX1 = 0, m_hatchY1 = 0;
	int		m_hatchRow = 0;
	int		m_hatchMirrorRow = 0;
	bool	PlaceHatch(int deck, int cx, int cy, int row);
	void	DragHatch(int cx, int cy);

	// After a door is placed: its buttons (PlanDoor::buttons), clicked on a
	// wall near it, until two are placed, Esc, or a click elsewhere.
	int		m_buttonDoor = -1;		// A door of the row, in doors; -1 when not placing buttons.
	bool	m_buttonHover = false;
	QPointF	m_buttonAt;				// Where a click would put one, in eighths of a cell.
	QPointF	m_buttonWallA, m_buttonWallB;	// The stretch of wall the button would cover.
	QList<int> ButtonRow(int door) const;	// The doors of that door's row.
	bool	ButtonSpot(const QPointF& world, QPointF& eighths, QPointF& wallA, QPointF& wallB, QString* why) const;
	void	StartButtons(int door);
	// Where the door's row can reach up through the decks above (open to
	// the deck below on its sides), asks how many decks it should, and sets
	// that for the row and its mirror. Returns false when nothing was asked.
	bool	OfferDecksUp(int door);
	void	StopButtons();
};

#endif
