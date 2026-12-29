//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
// shipgen - a ship drawn with triangles.
//
// The plan is a grid of square cells seen from above, one grid per deck. Each
// cell is split along its diagonals into four triangles that meet in its
// middle, so four triangles make a square and two make a 45 degree slope:
//
//        tl ------- tr          x runs fore (+x) and aft (-x),
//         | \  N  / |           y runs port (+y) and starboard (-y),
//         |  \   /  |           z runs up, one deck at a time.
//         | W  c  E |
//         |  /   \  |
//         | /  S  \ |
//        bl ------- br
//
// The drawing goes in three passes, all on the same triangles:
//
//   1. the hull: which triangles of each deck are inside the ship;
//   2. the rooms: which hull triangles belong to which room, and the doors,
//      which sit on the edge between two cells;
//   3. the paint: the colour of the hull over each triangle.
//
// planbuild.h turns a plan into a blueprint: the triangles become a closed,
// smoothed hull, the rooms become room meshes with their voids, the doors get
// their doorway voids, and the rest is furnished by the generator.
//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|

#ifndef SHIPGEN_TRIPLAN_H
#define SHIPGEN_TRIPLAN_H

#include <QByteArray>
#include <QColor>
#include <QJsonObject>
#include <QList>
#include <QPoint>
#include <QPointF>
#include <QRectF>
#include <QString>
#include <QStringList>
#include <QVector>
#include <QVector3D>
#include <functional>

#include "building.h"
#include "decal.h"

// The ship system volumes that can be set by hand: key (as in a plan file),
// label, and the field of a ModuleSpec.
struct HandModuleKey { const char* key; const char* label; quint32 ModuleSpec::* field; };
const QList<HandModuleKey>& HandModuleKeys();

// The four triangles of a cell, named after the cell edge they stand on.
enum TriSide
{
	TRI_S = 0,		// On the -y edge.
	TRI_E = 1,		// On the +x edge.
	TRI_N = 2,		// On the +y edge.
	TRI_W = 3		// On the -x edge.
};

// One triangle of the plan.
struct TriRef
{
	int		deck = 0;
	int		cx = 0;
	int		cy = 0;
	int		k = 0;		// TriSide.

	TriRef() {}
	TriRef(int deck_, int cx_, int cy_, int k_) : deck(deck_), cx(cx_), cy(cy_), k(k_) {}
	bool operator==(const TriRef& o) const { return deck == o.deck && cx == o.cx && cy == o.cy && k == o.k; }
};

struct PlanRoom
{
	QString	type;			// An engine room type, such as "Bridge" (names.h, SpacecraftRoomTypes()).
	QString	label;			// The room's name in the design, such as "Bridge 1".
	QColor	colour;			// How it is drawn in the editor.
	// Textures from the game's library (InteriorTextures in names.h), or -1
	// for the usual look.
	int		wallTex = -1;
	int		floorTex = -1;
	int		ceilingTex = -1;
	// A turbolift's car (IsLiftRoomType): how high it is inside, in feet; 0
	// for the deck's room height. Taller for vehicles; the cells above its
	// highest stop must then be drawn as the lift too.
	double	carFeet = 0;
	// Who may be in it, as the game's PERSONNEL_ACCESS bits: 1 officers
	// (captain and officers), 2 crew, 4 passengers, 8 troops; 15 everyone.
	int		access = 15;
	// Its ceiling lights' colour (TriPlan::ceilingLights); invalid for the
	// plan's own (TriPlan::lightColour).
	QColor	lightColour;
	// Its interior style (#25, interiorstyle.h): "" the plan's, "none" no
	// style (the usual look), or a style's key.
	QString	interiorStyle;
	// Its room shapes (TriPlan::interiorShapes): "" the plan's, "on" or "off".
	QString	shapes;
	// A bridge's layout and structure (bridgeshape.h): "" rows facing fore,
	// "round" or "platform"; and its crew's ellipse, feet fore and across.
	QString	bridgeLayout;
	double	bridgeRx = 0, bridgeRy = 0;
};

// A door on the edge of a cell. The edge is the one triangle 'side' of the
// cell stands on, so a door joins that triangle and the one across the edge.
struct PlanDoor
{
	int		deck = 0;
	int		cx = 0;
	int		cy = 0;
	int		side = TRI_S;
	// Windows only: 0 for the cell edge 'side', 1 or 2 for one of the
	// diagonals of triangle 'side' (TriPlan::Across), where a room's wall runs
	// across a cell.
	int		edge = 0;
	// Doors: neighbours on one wall with the same row are one wide door; a
	// dragged row shares a number, a single click gets its own. 0 is for plans
	// from before rows existed: every neighbour with 0 joins. Windows: a
	// dragged run shares a number and is joined into one window (straight
	// stretches, and round corners one flat pane), as joinWindows joins all
	// windows; 0 joins only with joinWindows.
	int		row = 0;
	int		tex = -1;		// A texture from the game's library, or -1 for the usual look.
	// Hull doors only; a row takes these from the door in its middle, and the
	// designer sets them for a whole row. The way down: empty for the ship's
	// hullDoorExit, or "auto", "ladder", "ramp" (up to SHIPGEN_RAMP_LONGEST_RISE,
	// where "auto" stops at SHIPGEN_RAMP_MAX_RISE) or "none" (a docking door).
	QString	exit;
	// (Plans from 2 to 6 November 2026 may have "exitOpenOnly", a way down tied
	// to the door's state. It did not work in the game and is ignored.)
	// Feet of ramp for each foot it falls; 0 for the usual SHIPGEN_RAMP_RUN_PER_RISE.
	double	rampRun = 0;
	// Doors only: what is in the opening (tracks 8 and 9). Empty for a door;
	// "window" for a window between two rooms (a pane from the plan's sill to
	// its top), "balcony" for an opening above a parapet a third of the
	// room's height. Both only between two rooms; nobody walks through them.
	// (The user, 2026-12-13:) "open" an opening with no door, always there,
	// that everyone walks through (the wall taken away); "shield" the same
	// with a field of light in it (shieldColour), as at a docking bay; and
	// "shieldDoor" a door that looks like such a field. These three also on
	// the outside, as hull doors; a wide one takes vehicles, as a bay door.
	QString	kind;
	// Doors only: buttons that open and close it (the user, 2026-11-06), at
	// most two for a row (one each side), in eighths of a cell from the grid's
	// corner 0,0 (fractions allowed since 8 November 2026; before, each was an
	// eighth of a cell in from the middle of a wall edge). Inside, a point a
	// little in from a wall of one of the door's rooms: the triangle it lies
	// in says on which side of the wall the button is, and the button goes
	// where the point is along the wall (TriPlan::ButtonWallSpot). For a hull
	// door also outside, a point beyond the door's wall line: the button goes
	// on the hull surface, there along the wall. 4 ft above the floor.
	QList<QPointF> buttons;
	// Wall windows only: how this one is made. "" as the plan's windowStyle,
	// "frame" cut with a window jig (a frame round it), "hull" the hull's own
	// triangles become the glass (follows the hull) the plan's way
	// (hullWindowGlass), or one of those ways for this window alone:
	// "faces", "pane" or "slope" (see hullWindowGlass), or "screen" (the user,
	// 2026-12-13): the room's wall alone is cut and the hull left whole, with
	// a faint glowing pane facing into the room. The game draws the hull from
	// outside only, so from inside the room looks out, as through a screen
	// on an armoured bridge, and from outside the hull is whole. Anything
	// between the wall and the hull that is drawn from inside stands in the
	// view.
	QString	style;
	// Doors only (wall and hull doors): the state the door is in when the
	// blueprint is built, open or closed (the user, 2026-11-17). A row takes
	// it from the door in its middle; the designer sets it for a whole row.
	bool	open = false;
	// Doors only (wall and hull doors): how many decks above its own the door
	// reaches up through, 0 for one deck (the user, 2026-11-21). Each of those
	// decks needs an "Open to Deck Below" room on the door's room sides, and
	// the outside on a hull door's outer side (TriPlan::DoorDecksUpMost). A row
	// takes it from the door in its middle; the designer sets it for a row.
	int		decksUp = 0;
	bool	skip = false;		// Kept in the plan but left out of the build (Build page).

	// People walk through it (a door, an opening, a shield, a shield door),
	// so it may also lead outside; not a window or a balcony.
	bool	Passable() const	{ return kind.isEmpty() || kind == "open" || kind == "shield" || kind == "shieldDoor"; }
	// It has a door that opens and closes, with buttons (a door or a shield door).
	bool	HasLeaf() const		{ return kind.isEmpty() || kind == "shieldDoor"; }
};

// A sign with words of its own on a wall (the user, 2026-12-14: test ships
// point out what to test). It goes on the free wall of the room nearest the
// middle of cell cx,cy of 'deck', in the style of the direction signs; '|'
// starts a new line.
struct PlanLabel
{
	int		deck = 0;
	int		cx = 0;
	int		cy = 0;
	QString	text;
	// Outdoors (the cell is not in a room, say by a building piece on a roof or
	// the ground): the sign stands on a post of its own in that cell, as a
	// hull part, and looks towards this side (a TriSide: TRI_E looks along +x);
	// -1 for TRI_N.
	int		face = -1;
};

// A door in the floor between a cell of one deck and the same cell of the
// deck above (a hatch): a door in the ceiling of the lower room and the floor
// of the upper one. Hatches with the same row (one drag) are one door; a
// ladder may stand in the same cell, and is then only there while the hatch
// is open. One of the two cells may be outside a room (#22, #23): then it is
// a door out through the hull, in a room's ceiling (up onto the roof) or its
// floor ('deck' -1 for the floor of the bottom deck; down to the ground).
//
// 'way' is how it is climbed (a row takes it, and the rest, from its first
// hatch): "" nothing, "ladder", or for a door to the outside "ramp". The way
// goes where the drop is: up from the room's floor to a door in its ceiling,
// down to the ground from a door in its floor (between two rooms, from the
// lower floor up). 'ladderAt' is where in the opening the ladder stands, in
// steps of 45 degrees counter-clockwise from starboard (0 S, 1 SE, 2 E for
// fore, 3 NE, 4 N for port, 5 NW, 6 W for aft, 7 SW): an edge's middle or a
// corner, the climber facing out over that edge (at a corner, the port or
// starboard edge); -1 picks the side with a floor beyond it. 'rampSide' (a
// TriSide) is the edge of the opening where a ramp meets the deck, the ramp
// running away from it across the opening; -1 picks one.
struct PlanHatch
{
	int		deck = 0;		// The lower deck (-1 below the bottom deck).
	int		cx = 0;
	int		cy = 0;
	int		row = 0;
	bool	open = false;		// Open when the blueprint is built.
	int		tex = -1;		// A texture from the game's library, or -1 for the plan's door texture.
	QString	way;
	int		ladderAt = -1;
	int		rampSide = -1;
	bool	skip = false;		// Kept in the plan but left out of the build (Build page).
};

// A ladder up from a cell of one deck into the same cell of the deck above.
// The cell has to be in a room on both decks.
struct PlanLadder
{
	int		deck = 0;		// The lower deck.
	int		cx = 0;
	int		cy = 0;
	bool	skip = false;		// Kept in the plan but left out of the build (Build page).
};

// A straight line the hull follows (#8), from grid corner (x0, y0) of one
// deck to grid corner (x1, y1) of the same or another deck. On one deck it is
// an upright wall along the line, through that deck: a shallow diagonal (5
// cells along, 1 across) comes out as one flat side instead of a staircase.
// Between decks it is a slope from the lower deck's floor to the upper deck's
// ceiling: a raked bow or a sloped deck as one flat face instead of steps.
// After the hull is shaped (any style), its surface near the line, along the
// line's length and within its decks, is pressed onto that plane, the skin
// out from it (PlanLineSnap in planbuild.cpp). The drawn hull says which side
// is the inside.
struct PlanLine
{
	int		deck0 = 0;
	int		x0 = 0;
	int		y0 = 0;
	int		deck1 = 0;
	int		x1 = 0;
	int		y1 = 0;
	bool	skip = false;		// Kept in the plan but left out of the build (Build page).
	bool	Slope() const { return deck0 != deck1; }
};

// A window in the ceiling of a cell of a room, straight out through the hull
// above it (experimental). No room may be above it, on any deck. 'floor' is the
// same in the floor: it is what a ceiling window becomes when a plan is turned
// upside down. 'k' is one triangle of the cell (a TriSide), or -1 for the
// whole cell. 'shape' is "hull" (the glass is the hull's own surface above
// it), "flat" (a level pane in a cutout) or "" (the plan's windowStyle).
struct PlanSkylight
{
	int		deck = 0;
	int		cx = 0;
	int		cy = 0;
	int		k = -1;
	bool	floor = false;
	QString	shape;			// "", "hull", "flat" or "canopy" (glass from the sill up, the walls under it opened).
	bool	skip = false;		// Kept in the plan but left out of the build (Build page).
};

// A flight of stairs (or a ramp) up from one deck to the deck above. It
// starts at cell (cx, cy) of the lower deck and climbs towards the cell edge
// 'side' (a TriSide: TRI_E climbs along +x), over TriPlan::StairCells(stair)
// cells, 'width' cells wide (the further lanes to the left of the way up), onto
// the landing: the next cell, on the deck above. The run has to be in one
// room on the lower deck, and the run and the landing in one room on the
// deck above (the opening is cut through that room's floor, with a rail
// round it).
struct PlanStair
{
	int		deck = 0;		// The lower deck.
	int		cx = 0;
	int		cy = 0;
	int		side = TRI_E;
	QString	kind;			// "" stairs, "ramp" a smooth slope.
	int		width = 1;		// Cells across, 1 to 3.
	QString	slope;			// "" normal, "steep" or "gentle" (StairRunPerRise).
	bool	skip = false;		// Kept in the plan but left out of the build (Build page).
	bool	IsRamp() const { return kind == "ramp"; }
};

// Feet of run for each foot of rise: stairs steep 1.1, normal 1.4, gentle
// 2.0; ramps steep 1.5 (as the hull door ramps), normal 2.5, gentle 4.0.
double	StairRunPerRise(const QString& kind, const QString& slope);

// A vehicle parking spot on the floor of a room, centred on a cell corner
// (the corner at the cell's low x and y). The game's spots have fixed sizes:
// a ground vehicle 6 by 12 m, a space vehicle 12 by 17 m. The long side is
// along the plan's x, which is fore and aft in the game, unless 'across'. The room needs a bay door (doors on
// neighbouring edges of one wall make one wide door) to get vehicles out.
struct PlanParking
{
	int		deck = 0;
	int		cx = 0;
	int		cy = 0;
	bool	space = false;		// A space vehicle; a ground vehicle otherwise.
	bool	across = false;
	// A landing spot for a whole spacecraft (AuScSpacecraftParkingSpot): a
	// square 238 ft each way (twice GroundSpawnSizeLimit), on a deck or on
	// top of the hull. It does not have to lie in one room; it only must not
	// overlap another landing spot on the same deck.
	bool	spacecraft = false;
	bool	rocket = false;		// A space rocket spot (10 by 10 m), buildings only.
	bool	water = false;		// A water vehicle spot (24 by 12 m), buildings only.
	bool	skip = false;		// Kept in the plan but left out of the build (Build page).
	// A space vehicle launcher (AuScSpaceVehicleLauncher): a pad the size of
	// a space vehicle spot on a room's floor, launching the way it faces.
	// The build puts its exit where that way leaves the hull, which has to
	// be through a door: the game opens the doors in the way (launch tube
	// doors) and shoots the vehicle out.
	bool	launcher = false;
	// A space vehicle recovery system (AuScSpaceVehicleLandingSystem): a
	// runway 20 m wide and 500 m long, from its corner the way it faces. A
	// space fighter, transport or rocket that asks to be recovered and flies
	// within 10 m of it is taken aboard onto a free space vehicle spot.
	bool	recovery = false;
	// A generic vehicle spot (the game's "Vehicle Spot", part type 93) for
	// one vehicle, by its key in PlanVehicles(): "SUV", "Helicopter", ...
	// Empty for the typed spots above. The box follows the vehicle's size.
	QString	vehicle;
	// The vehicle faces the other way along the same line: with 'across'
	// false the vehicle faces aft unless reversed (fore), with it true port
	// unless reversed (starboard). See ParkingFacing.
	bool	reversed = false;
};

// Where a parked vehicle's front points: 0 fore, 1 port, 2 aft, 3 starboard
// (anticlockwise seen from above). The game parks a vehicle with its front
// along its spot's own +y (AuScIcon fore).
int		ParkingFacing(const PlanParking& spot);
void	SetParkingFacing(PlanParking& spot, int facing);
const char* ParkingFacingName(int facing);	// "fore", "port", "aft", "starboard".
int		ParkingFacingFromName(const QString& name);	// -1 if not one of them.

// A vehicle a generic vehicle spot can hold: the ones the game's road and
// air vehicle factories make (DaVehicle::ParkingSpotType). The sizes are
// the boxes of the game's own models (libAuModelRes, feet, marker objects
// left out) with a foot to spare all round; where the model is not known,
// the size of the typed spot of the same kind.
struct PlanVehicle
{
	const char*	key;		// As kept in the plan and in commodity names (CID_<key>).
	const char*	name;		// For the user.
	const char*	kind;		// "ground", "water", "space" or "rocket".
	double		length;		// Feet, along the spot's long side.
	double		width;
	bool		measured;	// From the model; otherwise the typed spot's size.
};
const QList<PlanVehicle>& PlanVehicles();
const PlanVehicle* FindPlanVehicle(const QString& key);

// Building mode: an area of the ground (or of a roof or deck), a rectangle of
// whole cells from (cx0, cy0) up to but not including (cx1, cy1):
//  * "field": cracked earth the game counts as field (4,000 m² a field);
//  * "paving": paved ground; "grass": a lawn;
//  * "buildzone": where other buildings may be built (platforms), on top of
//    the hull of the deck below, or on the ground on deck 1;
//  * "site": the building's plot (at most one, on every deck): the game's
//    build site. Everything drawn has to be inside it; without one, the build
//    makes the closest rectangle round all of it.
//  * "walkway", "walkway_railed" (ships too, #19): outdoors where people may
//    walk, outside the hull of its deck: on the roof of the deck below, on the
//    ground (a building's deck 1), or out in the air as a balcony with a floor
//    of its own; "walkway_railed" has railings along its open edges. Built as
//    the game needs it (AddWalkways): an invisible Barrier to stand on and a
//    hull void over it, since outdoors only Barriers carry anyone and the hull
//    keeps people a margin away from itself.
struct PlanArea
{
	int		deck = 0;
	int		cx0 = 0, cy0 = 0, cx1 = 0, cy1 = 0;
	QString	kind;
	bool	skip = false;
};

// Building mode: a thing put on the ground, a floor or a roof, at a point in
// cells: "tree", "shrub", "lamp" (a street lamp), "citizen", "guard" or
// "livestock" (posts).
struct PlanProp
{
	int		deck = 0;
	double	x = 0;
	double	y = 0;
	QString	kind;
	bool	skip = false;
};

// Building pieces (the user, 2026-12-14; #24): bigger things placed like a
// prop or a roof shape, built as hull parts so that the game takes them
// outside the hull (a mesh part there is refused). 'kind':
//
//  * "dome": glass over the point x,y, 'size' cells in radius; 'shape'
//    "full" (a hemisphere), "half" (half as high) or "saucer" (a flat disc);
//    'style' "solid" (a glass shell) or "lattice" (the same with iron ribs);
//  * "spire": a slim translucent needle, self-lit, on the point x,y with a
//    foot 'size' cells in radius and 'height' feet high;
//  * "crystal": shards of translucent self-lit crystal leaning from the point
//    x,y, 'size' cells across and up to 'height' feet high; 'shape'
//    "cluster" (standing on the ground) or "floating" (hung over it);
//  * "column": one column at x,y; "colonnade": columns with a beam on top,
//    'shape' "row" from x,y to x2,y2 or "ring" round x,y at 'size' cells,
//    'spacing' cells apart;
//  * "arch": from x,y to x2,y2, 'shape' "single" (one arch across, as over a
//    doorway or freestanding) or "row" (an arcade of arches 'spacing' cells
//    wide); 'style' "round" or "pointed"; 'height' to the crown;
//  * "roof": over the rectangle x,y to x2,y2, 'shape' "pitched", "hipped" or
//    "mansard", 'height' feet of rise;
//  * "frame": a glass barrel vault over the rectangle x,y to x2,y2 with iron
//    ribs 'spacing' cells apart, 'height' feet of rise;
//  * "strip": a strip of light from x,y to x2,y2, 'height' feet above the
//    ground.
//
// x, y, x2 and y2 are in cells (fractions allowed), on 'deck' as a prop's.
// 'paint' is the palette entry of the structure (columns, ribs, roofs, arches;
// 0 is the base coat); 'tint' the palette entry whose colour tints the glass,
// crystal or light (-1 for the piece's own). A size, height, spacing or
// thickness of 0 is the kind's own default (PieceDefaults).
struct PlanPiece
{
	int		deck = 0;
	QString	kind;
	QString	shape;
	QString	style;
	double	x = 0, y = 0;
	double	x2 = 0, y2 = 0;
	double	size = 0;			// Cells.
	double	height = 0;			// Feet.
	double	spacing = 0;		// Cells.
	double	thick = 0;			// Feet: the radius of a column, the width of a rib, the eave of a roof.
	int		paint = 0;
	int		tint = -1;
	// The parts (pieceparts.h): 'trim' the palette entry of their second
	// material (barrels, bells, bands; -1 a dark metal of their own); 'lift'
	// feet above where they stand; 'lean' degrees (a gun raised, a fin leaning
	// out, a panel tilted). 'base': "" standing as a prop does, "roof" on top
	// of the hull of 'deck' (also of the highest deck), "deck" from the level
	// of the deck's floor, whatever is under it (an engine at a hull's side),
	// "under" hanging from the underside of the hull of 'deck' (turrets).
	int		trim = -1;
	double	lift = 0;
	double	lean = 0;
	QString	base;
	// The build puts each solid of the piece (as SplitSolids takes them apart) in
	// a hull part of its own, not all of one finish together: for test ships
	// that tell whether the game takes solids built through each other in one part.
	bool	split = false;
	// A turret that works in the game (Part_Turret, ships only): "energy",
	// "ballistic" or "launcher"; "" is a shape on the hull. It rests looking
	// fore (the game turns it from there) and needs a gunner: a station of
	// type "gunner", which the build puts in when there is none.
	QString	weapon;
	bool	skip = false;
	bool Works() const { return kind == "turret" && !weapon.isEmpty(); }
};

// An emitter on the hull, put in from a hull triangle of a deck (seen from
// above, it stands at mid-deck height over the triangle's middle):
//
//  * a contrail emitter, the trail the ship leaves behind it in the game: on
//    the hull straight aft of the triangle, facing aft; 'sizeFeet' is the
//    trail's width (the game's own is 2 m);
//  * a weapon emitter, where the ship's guns fire from: on the hull nearest
//    the triangle. The game keeps one on each fire control station, so the
//    first goes to the first station, and so on (planbuild.cpp).
struct PlanEmitter
{
	int		deck = 0;
	int		cx = 0;
	int		cy = 0;
	int		k = 0;				// TriSide.
	bool	weapon = false;		// A weapon emitter; a contrail emitter otherwise.
	// A weapon emitter's bay: the module its own fire control station runs
	// (FireControlModules in names.h); 0 for the plan's fireControlModule. Each
	// weapon emitter is a weapon bay of its own (the user, 2026-11-06).
	int		module = 0;
	// The weapon bay it fires for: the fire control station placed by hand
	// with this bay number (PlanStation::bay) gets it, and runs that
	// station's bay type. 0 for none (plans from before 0.3.9): then the
	// build gives it to a station by the order above.
	int		bay = 0;
	// A marking instead of an emitter: 1 the owner's empire flag
	// (AuScEmpireFlag), 2 the empire's name (AuScEmpireName), 3 the ship's
	// name (AuScShipName), 4 the captain's name (AuScCaptName), flat on the
	// nearest point of the hull, sizeFeet wide (a flag 2/3 as high, a name
	// 1/4). The game draws the owner's flag or name on it.
	int		marking = 0;
	double	sizeFeet = 6.5616798;	// 2 m.
	bool	skip = false;		// Kept in the plan but left out of the build (Build page).
};

// A colour in the paint palette: a plain colour, or one of the owner's
// empire colours (AuScFace::THEME_ExteriorPrimary and the two after it).
// Paint brushed on the hull in the 3D view (the user, 2026-11-17). Each
// stamp of the brush is where it met the hull, where the eye was and which
// way was up on the screen, in plan space (feet, as the hull is shaped,
// before the turn to the game's axes). When the hull is painted, rays from
// the eye through the brush's footprint paint the first hull face each meets,
// so only what was in view is painted, and a stroke still lands where it was
// brushed after the hull is reshaped.
struct PlanStamp
{
	QVector3D	at;
	QVector3D	eye;
	QVector3D	up;
};

struct PlanStroke
{
	int		paint = 0;			// Palette index; -1 rubs out (back to the plan's own paint).
	bool	square = false;		// A square brush; round otherwise.
	double	size = 4.0;			// Across the brush, in feet, where it meets the hull.
	QList<PlanStamp>	stamps;
};

struct PlanPaint
{
	QColor	colour = QColor(150, 155, 165);
	int		theme = -1;		// 0, 1 or 2 for an empire colour; -1 for the plain colour.
	QString	name;
	// A livery colour (a painted pattern to keep sharp): on a hull shaped from
	// a model or angular, the hull is cut along its drawn outline, so the
	// colour edge is where it was drawn, not stepped along the hull's own
	// triangles. Costs faces.
	bool	livery = false;
	// The finish, as the game's own designer sets it on faces (Transparency,
	// Self Illumination, Polish, Glow and the surface effects).
	float	opacity = 1.f;		// 1 opaque, 0 invisible.
	float	selfLit = 0.f;		// 0 lit by the world, 1 fully self-lit.
	float	shine = 0.f;		// Specular exponent, 0 and up (the game suggests up to 1000).
	float	reflect = 0.f;		// Specular intensity, 0 to 1.
	QColor	glow;				// Added light at every corner; invalid or black for none.
	int		effect = 0;			// SURFACE_EFFECT (aumath/auscface.h); 0 for none.
	// How dense the effect is, 0 to 1: the game's Effect Density, stored as
	// the effect intensity of every vertex of the face (issue #17; a
	// blueprint saved by the game at 0.5 has 0.5 at every vertex).
	float	effectDensity = 1.f;
	// A texture instead of plain paint (the user, 2026-11-17): one of the
	// game's library textures (texLib, an id as in TEXTURE_LIBRARY.md) or an
	// image file of one's own (texFile; the game holds at most 256 pixels a
	// side, bigger ones are made smaller). How it is wrapped round the hull:
	// "face" each face laid flat on its own (no stretching), "top", "side"
	// or "front" projected flat from that way, "cylinder" round the length,
	// "sphere" round a ball. texFeet: feet per repeat; texRotate: degrees.
	// 'tint': how much of the colour above is laid over the texture, 0 (the
	// texture as it is) to 1 (only the colour); the game's shader mixes them so.
	int		texLib = -1;
	QString	texFile;
	QString	wrap = "face";
	double	texFeet = 8.0;
	double	texRotate = 0.0;
	// The repeat's height (up the image) when not the same as its width,
	// texFeet; 0: the same (the facade wrap: one deck). texOffsetX/Y: feet
	// the texture is moved along and up. texOnce: one repeat up all the
	// faces in this colour, from the lowest, so a line in the texture (neon_strip)
	// shows once along the ship instead of every repeat; not for the "face"
	// and "sphere" wraps. A neon_strip line keeps its thickness in feet.
	double	texHeightFeet = 0.0;
	double	texOffsetX = 0.0;
	double	texOffsetY = 0.0;
	bool	texOnce = false;
	float	tint = 0.f;
	// How the image is stored (texcompress.h: "full", "256", "16", "grey",
	// "2", "-flat" for no dithering); empty: the plan's textureCompression.
	// Not for the game's library textures, which are not in the blueprint.
	QString	texCompression;
	// The image's largest side in pixels, 256 to 2048; 0: the plan's
	// textureMaxSide. Past 256 the game's own designer shrinks it back if the
	// palette is changed there (texcompress.h).
	int		texMaxSide = 0;
	// The palette slot the build gives the texture (TriPlan::ForBuild); not saved.
	int		slot = -1;

	bool	HasTexture() const { return texLib >= 0 || !texFile.isEmpty(); }

	bool	HasFinish() const
	{
		return opacity < 1.f || selfLit > 0.f || shine > 0.f || reflect > 0.f || HasGlow() || effect != 0;
	}
	bool	HasGlow() const { return glow.isValid() && (glow.red() || glow.green() || glow.blue()); }
};

// The 3D model a plan was made from, and how it was placed: turned (y up
// to z up, a quarter turn about z, a half turn), moved so that 'centre' is
// at the origin, and scaled. With 'asHull' the hull is the model itself
// (with the drawn hull triangles added), not the triangles alone
// (planbuild.cpp, ModelHullMesh).
struct PlanModel
{
	QString	file;				// Absolute path.
	bool	yUp = false;
	bool	turn = false;		// A quarter turn about z (the model was longer in y).
	bool	flip = false;		// A half turn about z.
	double	centre[3] = { 0, 0, 0 };
	double	scale = 1;
	double	sealFeet = 1;
	bool	asHull = false;
	// How the model is made the hull (asHull): sharp keeps its edges sharp
	// and its flat faces flat; else it is smoothed (rounded, as before).
	bool	sharp = false;
	// What a sharp model hull is built from (#15):
	//  "grid"   - a grid of cubes a quarter of a cell across (rounds the edges
	//             a little; works for any model),
	//  "fit"    - the model's own faces when it is closed and nothing drawn
	//             stands out of it, else the grid (the default),
	//  "joined" - as "parts", but joined to the model in one surface (the
	//             Manifold library; "parts" in a build without it),
	//  "parts"  - the model's own faces, and what stands out of it (hull drawn
	//             by hand, rooms poking out) as hull parts of their own.
	QString	hullFrom = "fit";
	// For a model made for 3D printing, hollow inside: only its outside skin
	// is kept and everything inside it is solid, so the model's own faces can
	// be the hull (else such a model comes from the grid). Off by default.
	bool	fillHollow = false;
	// Flipped with the plan after it was placed (TriPlan::Flip): x, y or z
	// mirrored about the grid's centre (z about half of 'height').
	bool	mirrorX = false;
	bool	mirrorY = false;
	bool	mirrorZ = false;
	double	height = 0;			// The decks' height when it was turned upside down.
	// Quarter turns clockwise (seen from above) about the grid's middle, after
	// the mirrors (TriPlan::Rotate): 0 to 3.
	int		quarterTurns = 0;

	bool	IsSet() const { return !file.isEmpty(); }
};

// Placed by hand on the Crew page (since 8 November 2026); the build puts in
// what is still missing by itself (TriPlan::autoStations and the rest).
// Points are in cells from the grid's corner 0,0 (as a door's buttons are in
// eighths), so they move with the grid; 'yaw' is the way the operator or the
// berth faces, in degrees from fore (+x) towards port (+y).
struct PlanStation
{
	int		deck = 0;
	double	x = 0;
	double	y = 0;
	double	yaw = 0;
	QString	type;			// A station of the template: "helm", "sensor", "engineer", "firecontrol", ... (StationChoices).
	QString	seat;			// "chair" (the game's swivel chair), "desk" (an integrated desk), "" the ship's bridge style.
	int		module = 0;		// Fire control: the weapon bay it runs; engineer: the FTL drive module it runs; 0 for the ship's.
	// Fire control: its weapon bay's number, 1 up, unique in the plan; the
	// weapon emitter with the same number fires for it (PlanEmitter::bay).
	int		bay = 0;
	// Fire control: its weapon bay's volume; engineer: its FTL drive's; in
	// cubic meters, 0 for the build's (or ModuleSpec::weaponBay/ftlDrive).
	quint32	volume = 0;
	// Feet its floor is raised: the captain on a bridge's platform
	// (PlanRoom::bridgeLayout); see TriPlan::RaisedFeet.
	double	raised = 0;
	bool	skip = false;
};

// A berth (bed) placed by hand: "crew", "officer", "capt", "passenger" or "troop".
struct PlanBerth
{
	int		deck = 0;
	double	x = 0;
	double	y = 0;
	double	yaw = 0;
	QString	kind = "crew";
	bool	skip = false;
};

// A transporter pad placed by hand (3 ft square), for the transporter station
// in the same room. A room with pads placed by hand gets no others.
struct PlanPad
{
	int		deck = 0;
	double	x = 0;
	double	y = 0;
	bool	skip = false;
};

// A hologram placed by hand: a square pad (livedisplay.h) of its own size, where
// a hook in the game's client shows the star map, the sensors or the own ship's damage. Of a kind that
// is placed by hand, the build adds none itself (TriPlan::holoMap).
struct PlanHolo
{
	int		deck = 0;
	double	x = 0;
	double	y = 0;
	QString	kind = "nav";		// "nav" (the star map), "sensors" or "damage".
	QString	place = "table";	// "floor", "table" (the pad is its top) or "floating".
	double	size = 4;			// Feet, the pad's side; the hologram is as wide.
	double	height = 0;			// Floating: its middle over the pad, feet; 0: halfway up to the ceiling.
	bool	skip = false;

	int		Kind() const { return kind == "sensors" ? 1 : kind == "damage" ? 2 : 0; }	// Of LiveHologramKinds.
	const char*	Shows() const { return kind == "sensors" ? "sensors" : kind == "damage" ? "damage control" : "star map"; }
};

// A holographic display placed by hand on a wall, floor or ceiling, in any
// room: a see-through plane a little off the surface, over an emitter bar on it,
// where a hook in the game's client draws the ship's real state (livedisplay.h).
struct PlanDisplay
{
	int		deck = 0;
	double	x = 0, y = 0;		// The point on the surface behind its middle, in cells as a PlanPad's.
	double	z = 5;				// And in feet over the deck's floor.
	double	nx = 1, ny = 0, nz = 0;	// Out of the surface, into the room; along the plan's axes, z up.
	QString	kind = "nav";		// One of PlacedDisplayKinds.
	double	width = 4;			// Feet; it is two thirds as high. A viewscreen: 0 for the whole wall.
	bool	skip = false;

	static double	Aspect() { return 2 / 3.0; }
	static double	OffFeet() { return .45; }		// The plane from the surface.
};

// Where such a display's plane is (TriPlan::PlaneOf).
struct DisplayPlane
{
	int		deck = 0;			// Its lowest.
	int		decks = 1;
	double	x = 0, y = 0, z = 0;	// Behind its middle, as a PlanDisplay's; z over the floor of 'deck'.
	double	width = 0, height = 0;	// Feet.
	double	off = 0;			// Feet from the surface.
	bool	whole = false;		// A viewscreen on a whole wall.
};

// A walk path drawn by hand: straight from the middle of one triangle to the
// middle of another, on the floor of one room (the automatic paths run
// through triangle middles too, so they meet).
struct PlanPath
{
	int		deck = 0;
	int		ax = 0, ay = 0, ak = 0;
	int		bx = 0, by = 0, bk = 0;
	bool	skip = false;
};

class TriPlan
{
public:
	TriPlan();

	// The whole plan.
	QString	name = "Drawn ship";
	QString	templateKey = "military_frigate";	// What the furnishing follows (shipgen.h, AllTemplates()).
	QString	ftlDrive = "wormhole-p";			// The FTL drive (Brief::ftlDrive).
	QString	maneuverDrive = "gravity";			// "gravity" or "rocket" (Brief::maneuverDrive).
	// Ships: the hull type (HullTypeChoices): "none" (unstreamlined),
	// "atmospheric", "seasurface" or "submersible".
	QString	streamline = "none";
	bool	station = false;				// A space station (SC_Station): built in space, no FTL drive.
	// Stations of the template left out, and what goes with them:
	// "shield" (and the shields), "firecontrol" (and the weapon bay),
	// "transporter".
	QStringList	leaveOut;
	int		fireControlModule = 252;	// What the fire control station runs (FireControlModules in names.h).
	double	cellFeet = 5.0;			// The side of a cell.
	double	deckFeet = 10.0;			// From one deck floor to the next.
	double	floorFeet = 1.0;			// The structure between a room and the deck above or below it.
	double	skinFeet = 2.0;			// How far the hull surface stands out from the drawn triangles.
	int		smoothing = 6;			// How much the hull edges are rounded, 0 for none.
	int		panels = 0;				// A hull of about this many flat panels (planbuild.cpp, PanelPartition); 0: smooth.
	PlanModel	model;				// The 3D model it was made from, if any.
	int		maxFaces = 5000;		// The face budget of the hull.
	// The hull between decks: false, it steps from one deck's outline to the
	// next; true, it slopes (the ledge rises to the top of the narrower deck
	// above, an overhang falls to the bottom of the deck below). Either way
	// the drawn triangles are the least the hull may be.
	bool	slopedDecks = false;
	// Decks further apart than rooms are high (a very tall ship): the rooms'
	// height, the rest above the ceiling is the ship's structure. 0: up to the
	// deck above. See ClearFeet.
	double	ceilingFeet = 0;
	double	windowSillFeet = 3.0;		// Windows: from this high above the floor
	double	windowTopFeet = 7.5;		// up to this high (less, in a low room).
	// How stations look (BridgeStyles in names.h). "auto": the console style
	// of the interior style (StationStyle), the game's chairs with none.
	QString	bridgeStyle = "auto";
	bool	deskStanding = false;		// Integrated desks: the operator stands, with no stool.
	bool	consoleHolo = false;		// Integrated desks as holographic panels, in any console style.
	bool	statusDisplays = true;		// The game's status displays on the bridge walls (#10).
	// Wayfinding (#29, wayfinding.h): direction signs and "you are here"
	// deck plans by every lift door, ladder and stair, in the console style.
	bool	directionSigns = false;
	bool	deckPlans = false;
	// Holographic display planes high on the bridge walls (#28): "none",
	// "few" (two a bridge) or "many" (six).
	QString	holoDisplays = "none";
	// Hologram pads on the bridge floor, where a hook in the game's client can
	// show a hologram (livedisplay.h): "none", "nav" (the navigator's star
	// map), "sensors" (the sensor console's) or "both".
	QString	holoMap = "none";
	// Where each pad's hologram is: "floor" (standing on the pad), "table" (the
	// pad on a table's top) or "floating" (the pad on the floor, the hologram
	// halfway up to the ceiling).
	QString	holoNavPlace = "floor", holoSensorPlace = "floor";
	// Ships: the hull moved by up to half a meter fore and aft and up and down
	// (never sideways, so it stays on the centre line) to where the game's
	// volume measure, which counts whole-meter grid points inside the hull,
	// comes out highest. Off in plans saved before it existed.
	bool	volumeGrid = false;
	// Ships: thin strips a shade darker than the hull just off its skin:
	// "none", "decks" (round the hull at every deck line) or "grid" (and
	// across it every 20 ft along its length).
	QString	panelLines = "none";
	// Light fittings on the rooms' ceilings (lights.h): "none", "bulbs"
	// (round lamps) or "strips" (rectangular light strips), with the game's
	// lights among them, in this colour unless a room has its own.
	QString	ceilingLights = "none";
	QColor	lightColour = QColor(255, 244, 228);
	// How strongly they light, 0.05 to 1: the game's lights and the
	// fittings' glow get the colour turned down this far.
	double	lightStrength = .10;
	// The rooms with fittings start with their own light dimmed.
	bool	lightRoomsDim = false;
	// The rooms' look (#25, interiorstyle.h): walls, floors, ceilings, door
	// pictures and the light colour of a style; "" for none.
	QString	interiorStyle;
	// Room shapes of the interior styles (#25 step 2, interiortrim.h): bevelled
	// or rounded corners, pipes, handles, trim and light strips as parts of
	// their own. They cost faces, so a plan asks for them; a room may say
	// otherwise (PlanRoom::shapes).
	bool	interiorShapes = false;
	// How the design's own texture images are stored (#26, texcompress.h):
	// "auto" (full colour, 256 colours near the size limit) or a key such as
	// "full", "256", "256-flat", "grey", "2". A colour's texCompression wins.
	QString	textureCompression = "auto";
	int		textureMaxSide = 256;		// The colours' images' largest side, unless a colour sets its own.
	double	deskHeightFeet = 0;			// Their top edge above the floor. 0: the usual height for sitting or standing.
	// Ship system volumes set by hand on the Build page, cubic meters (0: the
	// template's share). The structure makes up the difference.
	ModuleSpec	handModules;
	// The quality of modules and materials the Build page works the expected
	// stats out for. Only for the stats: it is not put in the blueprint.
	int		statsQuality = 100;
	// The height of the desks' top edge, within what suits sitting or standing.
	double DeskTopFeet() const
	{
		if(deskStanding)
			return deskHeightFeet > 0 ? qBound(2.8, deskHeightFeet, 5.5) : 4.2;
		return deskHeightFeet > 0 ? qBound(2.2, deskHeightFeet, 4.5) : 3.0;
	}
	// Textures from the game's library for the whole ship, for every room and
	// door that does not ask for one of its own (-1: none, the usual look).
	int		wallTex = -1;
	int		floorTex = -1;
	int		ceilingTex = -1;
	int		doorTex = -1;			// -1: the door pictures (proctex.h); -2: plain tinted metal.
	bool	joinWindows = false;		// Windows side by side on one straight wall make one long window.
	bool	flatWindows = true;			// Joined windows along a zigzag wall are one flat pane, not one per tooth.
	// How wall windows are made: "" cut with a window jig (a box through the
	// hull, a frame round it), or "hull": the hull's own triangles inside the
	// window's outline become the glass, so the window follows the hull's
	// shape and edges (the user, 2026-11-06: for model hulls). Where too few
	// whole triangles fit, the window is cut as usual.
	QString	windowStyle;
	// How a window that follows the hull gets its glass (the user,
	// 2026-11-14: a model's thinned hull has big, odd faces, which stood in the
	// view as shards):
	//   "pane"  the hull in front of the window is pressed flat onto one
	//           upright plane: one clean pane, the hull round it bent in to
	//           meet it (the default);
	//   "slope" the same, on a plane along the hull's own slope there;
	//   "faces" the hull's faces as they are (the way before 14 Nov).
	QString	hullWindowGlass = "pane";
	// Inward copies of the hull faces seen from inside through a window
	// (windowleak.h), so the sky does not show through them.
	bool	windowLining = true;
	// Under a canopy: false keeps the room as a closed cockpit (its walls up
	// to just under the pilot's eye, the hull's inside lined), true opens the
	// walls from the window sill up and lines nothing, so the pilot sees out
	// all round through the craft itself.
	bool	canopyOpen = false;
	// The pilot's eye above the seat, in feet; 0 the usual 2.4. The game's
	// races differ a lot in height.
	double	pilotEyeFeet = 0;
	double	PilotEye() const { return pilotEyeFeet > 0 ? qBound(.8, pilotEyeFeet, 10.0) : 2.4; }
	// The colour of shields (door kinds "shield" and "shieldDoor") and of
	// the panes of "screen" windows, and how solid they look (0 to 1).
	QColor	shieldColour = QColor(70, 160, 255);
	double	shieldOpacity = .2;
	// Roofs are walkways by themselves (#19): every top of the hull with no
	// deck over it, as an area of kind "walkway" there would make it.
	bool	roofsWalkable = true;
	// The way out of the hull doors: "auto" a ramp where the door is low
	// enough, else a ladder down to the ground; "ladder" always a ladder;
	// "none" no way down (a docking door, for a ship that stays in space).
	QString	hullDoorExit = "auto";
	// How the hull is shaped from the drawn triangles: "smooth" pushed out
	// by the skin and rounded; "angular" sloped between the decks and
	// pushed out with mitred corners, so that flat areas stay flat panels;
	// "classic" as the old Shores of Hazeron designer made it (its hull wall
	// skinner): straight up from the drawn outline, flat on top and below
	// each deck, with mitred corners.
	QString	hullStyle = "smooth";

	QList<PlanRoom>		rooms;
	QList<PlanDoor>		doors;
	QList<PlanDoor>		windows;		// On edges between a room and the outside.
	QList<PlanLabel>	labels;			// Signs with words of their own.
	QList<PlanLadder>	ladders;
	QList<PlanHatch>	hatches;		// Doors in floors and ceilings.
	QList<PlanLine>		lines;			// Straight edges and slopes the hull follows.
	QList<PlanSkylight>	skylights;
	QList<PlanStair>	stairs;
	QList<PlanParking>	parking;
	QList<PlanArea>		areas;			// Building mode.
	QList<PlanProp>		props;			// Building mode.
	QList<PlanPiece>	pieces;			// Domes, spires, columns, arches, roofs and the like (#24).
	QList<PlanEmitter>	emitters;
	QList<PlanPaint>	palette;		// Entry 0 is the base coat.
	// Images laid over the finished hull (decal.h), in the blueprint's feet.
	// A relative image path is taken from the plan file's folder.
	QList<DecalOptions>	decals;
	// Paint brushed in the 3D view, in the order brushed (PlanStroke).
	QList<PlanStroke>	strokes;
	// Placed by hand on the Crew page; the build fills in the rest unless
	// these are off (then only what was placed by hand).
	QList<PlanStation>	stations;
	QList<PlanBerth>	berths;
	QList<PlanPad>		pads;
	QList<PlanDisplay>	displays;
	QList<PlanHolo>		holos;
	// The biggest pad whose hologram stays under the ceiling, in feet.
	// At a place in the plan (cells): higher where the room is open upwards.
	double	HoloMostFeet(int deck, const QString& place, double x = -1, double y = -1) const;
	// A floating hologram's middle over its pad, in feet: its height as asked for,
	// kept clear of the pad and the ceiling (of the decks open above it too).
	double	HoloLiftFeet(const PlanHolo& h, double size) const;
	// How high the room is at a place: up through the "Open to Deck Below"
	// rooms over it.
	double	TallFeet(int deck, double x, double y) const;
	// Whether a hologram table stands on a triangle, or close to it.
	bool	HoloTableAt(const TriRef& t) const;
	static constexpr double kPlatformFeet = 3.2, kMostRaised = 6;	// A bridge's captain's platform, at most.
	// How far a station's floor is raised: only where its platform is.
	double			RaisedFeet(const PlanStation& st) const;
	static constexpr double kHoloTableFeet = 2.7;	// How high a table's top is.
	static constexpr double kHoloLeastFeet = 2;
	QList<PlanPath>		paths;
	bool	autoStations = true;		// The template's other stations, wherever the build finds room.
	bool	autoBerths = true;
	bool	autoPads = true;			// Pads for transporters whose room has none placed by hand.
	bool	autoPaths = true;			// Paths through every door, ladder and stairs.
	// What the build leaves out, by kind (Build page, BuildKinds()): "doors",
	// "stations", "paths", ...
	QStringList	buildLeaveOut;
	// "" a ship as usual, or "fighter": fighter mode (experimental, the user
	// 2026-11-08): a small craft, often from a 3D model, with small cells and
	// low decks; the build has no FTL drive (it would not fit) and checks
	// that there is a cockpit and a way in.
	QString	mode;
	bool	IsFighter() const { return mode == "fighter"; }
	// Makes this plan a fighter: the mode, the fighter template, no FTL,
	// windows that follow the hull (a canopy), no automatic berths, a
	// Cockpit room when there is no Bridge; with 'sizes' also the small
	// cells and low decks (2.5 ft, 4.5 ft, as the cockpit tried in the game
	// on 8 November 2026), for a plan with nothing drawn yet.
	void	MakeFighter(bool sizes);
	static const double kFighterCellFeet, kFighterDeckFeet;
	// The most cells a grid has each way (Resize): 2000 ft (610 m) at 5 ft
	// cells. It keeps the plan's memory and the drawing in bounds; bigger
	// cells make a longer ship.
	enum { kMaxCells = 400 };
	// Very long ships (the user, 2026-12-14: 1.6 km and more): where a ship
	// would not fit the grid or would need too many decks at the sizes asked
	// for, the cells and the decks grow instead of the ends being cut off.
	// The most decks a model or a style makes before the deck height grows,
	// and the biggest cell and deck there are (the designer's own limits).
	enum { kMostDecksBeforeGrowing = 100 };
	static const double kBiggestCellFeet, kBiggestDeckFeet;
	// The cell size for a ship 'extentFeet' long in its longest direction:
	// 'cellFeet' itself when the grid (kMaxCells, with 'marginCells' of empty
	// cells round the ship) holds it, else the next 2.5 ft step up that does,
	// at most kBiggestCellFeet (a ship still too long is cut off, as before).
	static double CellFeetToFit(double extentFeet, double cellFeet, int marginCells = 2);
	// The same for the decks: 'deckFeet' when 'heightFeet' makes at most
	// kMostDecksBeforeGrowing decks of it, else the next foot up that does.
	static double DeckFeetToFit(double heightFeet, double deckFeet);
	// Building mode: the plan is a building, not a ship. Deck 1 stands on
	// the ground; the build makes a building blueprint (AuBdDesign) and
	// furnishes it from 'building' (industry, structure, volumes, parking)
	// with the building generator, which leaves the drawn rooms as they are.
	BuildingBrief	building;
	bool	IsBuilding() const { return mode == "building"; }
	// Building mode: the drawn site (an index into 'areas', -1 if none; the
	// first one counts), and its rectangle in feet as Corner() gives them.
	int		SiteArea() const;
	QRectF	SiteRect() const;
	// What is drawn outside the site, each with where it is (feet, as
	// Corner()) and on which deck: hull cells (with the skin round them),
	// parking spots, areas and things on the ground. Empty without a site.
	struct SiteProblem
	{
		int		deck = 0;
		QRectF	where;
		QString	what;		// "hull", "parking", "area" or "prop".
	};
	QList<SiteProblem>	OutsideSite() const;
	// The same, one line each kind for the user ("3 hull cells on deck 1 ...").
	QStringList	OutsideSiteText() const;
	// Makes this plan a building of the template (building.h,
	// AllBuildingTemplates): the mode, the brief, and for a plan with
	// nothing drawn yet storeys of a building's height.
	void	MakeBuilding(const QString& buildingTemplate, bool sizes);
	// Of the kinds the Build page lists: key and label.
	static QList<QPair<QString, QString> > BuildKinds();
	// A copy with what the build leaves out taken away: the kinds in
	// buildLeaveOut and the items marked skip.
	TriPlan	ForBuild() const;
	// The room at a point (in cells from the corner) of a deck; -1 if none.
	int		RoomAtPoint(int deck, double x, double y) const;
	QPointF	CellPointToWorld(double x, double y) const { return Corner(0, 0) + QPointF(x, y) * cellFeet; }

	// The room a display placed by hand is in; -1: none.
	int		DisplayRoom(const PlanDisplay& d) const;
	// A viewscreen as wide as the wall it is on: the straight stretch of its
	// room's wall between corners and doors, from floor to ceiling, and on through
	// the decks above and below that are open to it ("Open to Deck Below") where the
	// wall runs as far. On anything but an upright wall it is 8 ft wide.
	DisplayPlane	PlaneOf(const PlanDisplay& d) const;

	int		Width() const { return m_width; }		// Cells along x.
	int		Depth() const { return m_depth; }		// Cells along y.
	int		Decks() const { return m_decks; }

	// Changes the size of the grid, keeping what is drawn centred.
	void	Resize(int width, int depth);
	// Adds a deck on top, or below with 'below'.
	void	AddDeck(bool below = false);
	void	RemoveDeck(int deck);
	// Puts `times` copies of a deck straight on top of it; the decks above
	// move up. With `withRooms` the copies have the deck's rooms (as new
	// rooms with their own names, but a turbolift stays the same room, so
	// its shaft carries on up), doors, windows and everything else placed
	// on it; without, only its hull and paint (the floor). Then tidied:
	// ladders and stairs that no longer meet go. Returns the rooms added.
	int		CopyDeck(int deck, int times, bool withRooms);

	// Turbolifts (IsLiftRoomType) only work on one vertical axis: the car
	// runs straight up and down, in the shape it has on its lowest deck.
	// What breaks that, one line each: a stop drawn on other cells than the
	// lowest one, or a deck missing in the middle of the shaft.
	QStringList	LiftProblems() const;
	// The lowest deck a room is drawn on, or -1.
	int		RoomLowestDeck(int room) const;
	// Flips the plan, or only one deck of it (deck >= 0): fore and aft
	// swapped (x mirrored), port and starboard (y mirrored), and, for the
	// whole plan only, upside down (the decks in the opposite order). Both x
	// and y together is turning it round. The rooms, doors, windows, ladders,
	// stairs, parking and paint go with it, and the 3D model a plan was made
	// from too; what no longer fits is taken away (Tidy). Returns how many
	// ladders, stairs and parking spots were taken away.
	int		Flip(bool foreAft, bool portStarboard, bool upsideDown = false, int deck = -1);
	// Turns the plan a quarter turn about the grid's middle, clockwise or
	// anticlockwise seen from above, or only one deck of it (deck >= 0).
	// Everything drawn goes with it as with Flip; the whole plan's grid swaps
	// its width and depth, and for one deck the grid is made bigger first
	// when the turned deck would not fit (then 'grew' is set). Returns how
	// many ladders, stairs and parking spots were taken away.
	int		Rotate(bool clockwise, int deck = -1, bool* grew = 0);

	bool	Valid(const TriRef& t) const;
	bool	Hull(const TriRef& t) const;
	int		Room(const TriRef& t) const;		// -1 when the triangle is not in a room.
	int		Paint(const TriRef& t) const;		// A palette index.
	void	SetHull(const TriRef& t, bool on);
	void	SetRoom(const TriRef& t, int room);
	void	SetPaint(const TriRef& t, int paint);
	// Paints the triangles of decks 'to' (from 0) as deck 'from' is painted,
	// all but its base coat: each painted triangle of 'from' paints the same
	// triangle of the other decks where that is hull, and is left out where
	// it is not. Returns how many triangles changed colour.
	int		CopyPaint(int from, const QList<int>& to);
	// Decks from 1 as the user writes them, "6-12" or "6-11, 14-21" (or one
	// deck, "7"), as indices from 0, in order and each once. False with
	// 'error' when the text is not like that or names a deck the plan does
	// not have.
	static bool	ParseDeckRanges(const QString& text, int decks, QList<int>& out, QString& error);

	// Where things are, in feet. The grid is centred on the origin.
	QPointF	Corner(int ix, int iy) const;			// Grid corner (0..Width, 0..Depth).
	QPointF	EighthPoint(const QPointF& q) const;	// A point in eighths of a cell from corner 0,0 (PlanDoor::buttons).
	QPointF	ToEighths(const QPointF& world) const;	// The other way round.
	// Where on a wall of triangle t a door button near 'p' goes: the wall edge
	// nearest p (not a doorway), at the point of it nearest p, kept 'margin'
	// feet from the ends of the edge. 'inward' is a unit vector into t.
	bool	ButtonWallSpot(const TriRef& t, const QPointF& p, double margin, QPointF& spot, QPointF& inward,
					QPointF* wallA = 0, QPointF* wallB = 0) const;
	bool	TriAt(int deck, const QPointF& world, TriRef& out) const;	// The triangle a point lies in.
	QPointF	CellCentre(int cx, int cy) const;
	void	TriCorners(const TriRef& t, QPointF out[3]) const;	// Counter-clockwise from above.
	QPointF	TriCentre(const TriRef& t) const;
	double	DeckFloor(int deck) const { return deck * deckFeet; }
	// From a deck's floor to the ceiling of its rooms: 'ceilingFeet', but the
	// whole height on the decks a room open to the deck below goes through.
	double	ClearFeet(int deck) const;

	// The triangle across each of the three edges of a triangle, in the same
	// order as its corners: edge 0 is the cell edge, 1 and 2 the diagonals.
	// An invalid TriRef (Valid() false) when the edge is on the grid's border.
	TriRef	Across(const TriRef& t, int edge) const;
	// The triangle on the other side of the cell edge 'side' of cell (cx, cy).
	TriRef	AcrossCellEdge(int deck, int cx, int cy, int side) const;
	// The same triangle on the other side of the ship (y mirrored).
	TriRef	Mirror(const TriRef& t) const;

	// Removes rooms, doors and paint that no longer make sense: rooms on
	// triangles that are not hull, doors whose edge has no room beside it.
	void	Tidy();
	// Moves the brushed paint with the plan: 'point' and 'vector' map plan
	// space, for the stamps 'which' picks (all without it).
	void	TransformStrokes(const std::function<QVector3D(const QVector3D&)>& point,
							 const std::function<QVector3D(const QVector3D&)>& vector,
							 const std::function<bool(const PlanStamp&)>& which = std::function<bool(const PlanStamp&)>());
	// The deck a point of plan space is on (by its height).
	int		DeckAt(double z) const;

	int		DoorAt(int deck, int cx, int cy, int side) const;
	// Whether two doors are next to each other on one wall, between the same
	// rooms, in one row, however each happens to be named.
	bool	DoorsJoin(const PlanDoor& a, const PlanDoor& b) const;
	// How many decks above its own a door can reach up through (PlanDoor::decksUp):
	// the decks in a row over it where each side that is a room on the door's
	// deck is an "Open to Deck Below" room, and each side that is outside stays
	// outside. 0 for windows and balconies between rooms, and lift doors.
	int		DoorDecksUpMost(const PlanDoor& door) const;
	int		NewDoorRow() const;	// Index in doors, -1 if none.
	int		WindowAt(int deck, int cx, int cy, int side, int edge = 0) const;	// Index in windows, -1 if none.
	// The two ends of edge 'edge' of a triangle (0 the cell edge, 1 and 2 the
	// diagonals, as Across numbers them).
	void	EdgeEnds(const TriRef& t, int edge, QPointF& a, QPointF& b) const;
	int		LadderAt(int deck, int cx, int cy) const;			// Index in ladders, -1 if none.
	int		HatchAt(int deck, int cx, int cy) const;			// Index in hatches (deck: the lower deck), -1 if none.
	int		NewHatchRow() const;								// A row number no hatch has yet.
	// A room in the cell on this deck or the one above (deck -1 to Decks() - 1);
	// with one only, the door goes out through the hull. 'toOutside' says which.
	bool	HatchFits(int deck, int cx, int cy, bool* toOutside = 0) const;
	int		NewWindowRow() const;								// A row number no window has yet.
	int		SkylightAt(int deck, int cx, int cy) const;			// Index in skylights, -1 if none.
	int		SkylightOn(const TriRef& t) const;					// The skylight over a triangle (its own or its cell's), -1 if none.
	bool	SkylightFits(const PlanSkylight& window) const;		// Room (a whole cell, or the triangle) with no room beyond it; a canopy may be over hull too.
	// The style the stations are built in: the plan's bridgeStyle, or for
	// "auto" the console style that goes with the interior style (the user,
	// 2026-12-14: an explicit console choice still overrides), "hazeron" (the
	// game's chairs) when there is none.
	QString	StationStyle() const;
	bool	WindowIsHull(const PlanDoor& window) const
	{
		return window.style == "hull" || window.style == "faces" || window.style == "pane" || window.style == "slope"
				|| (window.style.isEmpty() && windowStyle == "hull");
	}
	// How a hull window gets its glass: "faces", "pane" or "slope".
	QString	WindowGlass(const PlanDoor& window) const
	{
		if(window.style == "faces" || window.style == "pane" || window.style == "slope")
			return window.style;
		return hullWindowGlass;
	}
	bool	SkylightIsHull(const PlanSkylight& window) const;		// Its glass follows the hull.
	int		ParkingAt(int deck, int cx, int cy) const;			// Index in parking, -1 if none.
	int		EmitterAt(const TriRef& t, bool weapon, int marking = 0) const;		// Index in emitters, -1 if none.
	// Weapon bays: a fire control station placed by hand and the weapon
	// emitter that fires for it share a bay number.
	int		StationOfBay(int bay) const;		// Index in stations, -1 if none.
	int		EmitterOfBay(int bay) const;		// Index in emitters (weapons), -1 if none.
	int		NextWeaponBay() const;				// A bay number no station has yet.
	// Gives every fire control station without a bay one, and takes the bay
	// away from emitters whose station is gone. Returns how many emitters
	// lost theirs.
	int		TidyWeaponBays();
	// How many cells a flight runs over, from its kind and slope (normal
	// stairs: about 35 degrees, like the stairs in the user's aircraft factory).
	int		StairCells(const PlanStair& stair) const;
	int		StairCells(const QString& kind, const QString& slope, double rise = -1) const;	// 'rise' deckFeet if left out.
	// Cell 'i' of a flight's lane 'lane' (0 to width - 1, to the left of the
	// way up): 0 is where it starts, StairCells(stair) the landing.
	void	StairCell(const PlanStair& stair, int i, int& cx, int& cy, int lane = 0) const;
	// The flight whose run (on its lower deck) covers a cell, -1 if none.
	int		StairAt(int deck, int cx, int cy) const;
	// Whether a flight can go there; if not, why not.
	bool	StairFits(const PlanStair& stair, QString* why = 0) const;
	// Outdoor stairs and ramps (#18): a flight whose first cell is outside the
	// hull of its deck. It climbs from walk level 'deck' (the ground of a
	// building's deck 1, a roof or a walkway) to walk level deck + 1 (the roof
	// of deck 'deck', a walkway, or a room's hull door on deck + 1, whose own
	// way down it then is); its foot may be at a room's hull door on 'deck'.
	bool	StairOutdoor(const PlanStair& stair) const;
	// Whether a whole cell is somewhere people can walk outdoors at walk level
	// 'level' (0 to Decks()): a walkway drawn on that deck, a roof (with
	// roofsWalkable) or a building's ground.
	bool	WalkableAt(int level, int cx, int cy) const;
	// The hull door an outdoor flight's top (or foot) comes to, -1 if none.
	int		StairDoor(const PlanStair& stair, bool top) const;
	// The size of a parking spot in feet (x, y), and whether it lies wholly
	// on the cells of one room.
	QPointF	ParkingSize(const PlanParking& p) const;
	bool	ParkingFits(const PlanParking& p) const;
	// The room the whole cell is in, or -1 when its triangles are not all in one room.
	int		CellRoom(int deck, int cx, int cy) const;

	bool	Save(const QString& fileName, QString& error) const;
	QJsonObject	ToJson() const;
	// A hash of everything the hull is shaped from: the plan without the paint
	// that only colours it (see BuildPlanHull's cache).
	QByteArray	HullFingerprint() const;
	bool	Load(const QString& fileName, QString& error);

	// A small ship to start from, so that the tool has something to show.
	static TriPlan Example();

private:
	int		Index(int cx, int cy, int k) const { return (cy * m_width + cx) * 4 + k; }

	int		m_width = 40;
	int		m_depth = 16;
	int		m_decks = 2;
	QVector<QVector<quint8> >	m_hull;		// Per deck, per triangle.
	QVector<QVector<qint16> >	m_room;
	QVector<QVector<quint8> >	m_paint;
};

#endif
