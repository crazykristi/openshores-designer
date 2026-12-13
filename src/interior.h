//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
// shipgen - the parts that make an interior walkable: room voids, doors,
// doorway voids, hull voids and walk paths.
//
// How the engine reads them (audata/auscparts.cpp, AuScParts::ListRoomNames,
// VoidContainingLocConstant and VoidContainingLocVariable):
//
//  * A void with no associated part is constant. It is always there, and the
//    constant room voids are what the game lists as the rooms.
//  * A void associated with a part state "comes and goes": it only exists
//    while that door is in that state. ListRoomNames skips it.
//
// So a room's own void must never be associated with a door, or the room is
// only there while the door is open. Each door gets a small doorway void of
// its own across the wall, associated with its open state; that is what the
// report asks for ("Associate a room void with its open state") and it joins
// the two room voids only while the door is open. A hull door gets a doorway
// void from the room to the outside and a hull void that cuts the opening
// through the hull, both associated with its open state.
//
// The hull void is made generous on purpose. The White Star's openings are
// cut tight to the door, and players get stuck in them.
//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|

#ifndef SHIPGEN_INTERIOR_H
#define SHIPGEN_INTERIOR_H

#include <QColor>
#include <QtNumeric>
#include <QString>
#include "consolestyle.h"

#include "auscface.h"
#include "aupoint.h"
#include "audef.h"

class AuDesign;
class AuScPart;
class AuScRoomVoid;

// How far a doorway void reaches into the room on each side of the wall.
// How far above a floor a ladder path begins and ends. A climber has reached
// the end of a ladder when their centre of gravity is within a foot of it, so
// a ladder that ends at the floor is never finished: the crew stand at its foot
// for ever. (The Atlantis's ladders end 3.25 ft above the floor.)
#define SHIPGEN_LADDER_HOLD 3.25
// How far a ladder between decks stands from the edge of its hole, which it
// faces: within the 0.6 ft of a floor a climber needs to let go onto it.
#define SHIPGEN_LADDER_TO_EDGE 0.45
#define SHIPGEN_DOORWAY_REACH 2.0
// How far below the bottom of the hull the ladder from a hull door reaches,
// as in the working designs (2 to 3 ft): the ground under a landed ship.
#define SHIPGEN_LADDER_BELOW_HULL 2.5
// How far outside the hull surface that ladder stands. It has to be inside
// the doorway's voids, which reach SHIPGEN_DOORWAY_OUTSIDE beyond the hull:
// with the ladder 3 ft out, past their end, the user had to jump to get in.
#define SHIPGEN_LADDER_OUTSIDE 0.75
#define SHIPGEN_DOORWAY_OUTSIDE 1.5
// How far beyond the hull surface the floor of a hull doorway reaches. The
// constant hull void outside the door starts just beyond it, and the ladder
// stands beyond that.
#define SHIPGEN_THRESHOLD_OUTSIDE 0.35
// How much bigger than the door the hull opening is, on every side but the floor.
#define SHIPGEN_HULL_VOID_MARGIN 1.5
// How far round a hull part the game keeps everyone out (d_ObstructMargin in
// the game's auscparts.cpp: each hull part's silhouette is built this much
// bigger). A hull void lets people in.
#define SHIPGEN_OBSTRUCT_MARGIN 2.0
// A ramp down from a hull door runs this far out for each foot it falls
// (about 34 degrees; the user's aircraft factory has 45), and is only put
// where the door is no higher than this above the ground; higher doors get
// a ladder.
#define SHIPGEN_RAMP_RUN_PER_RISE 1.5
#define SHIPGEN_RAMP_MAX_RISE 15.0
// How high a door can be for a ramp asked for by name, on that door. Above
// this it gets a ladder, and the build says so.
#define SHIPGEN_RAMP_LONGEST_RISE 60.0
// The foot of the ramp is this far below the bottom of the hull. The ramp is
// a hull part, so the ship rests on its foot too; level with the bottom.
#define SHIPGEN_RAMP_BELOW_HULL 0.0
// How far past the hull surface the hull opening goes.
#define SHIPGEN_HULL_VOID_OUTSIDE 4.0
// ... and at most this far, where the game's zone round the hull reaches further.
#define SHIPGEN_HULL_VOID_OUTSIDE_MOST 80.0

// A closed box. Its faces wind the way the game wants voids.
AuScFaceList BoxFaces(const AuPoint& mn, const AuPoint& mx);

// Which way the game wants faces to wind, found by comparing with blueprints
// that work in the game: measured as the right-handed signed volume, hulls
// and voids are negative (visible from outside) and room meshes positive
// (visible from inside). A hull wound the other way is see-through from
// outside.
double SignedVolume(const AuScFaceList& faces);
// Reverses the faces if needed, so that the signed volume is positive or not.
void OrientFaces(AuScFaceList& faces, bool positive);
inline void OrientAsHull(AuScFaceList& faces)	{ OrientFaces(faces, false); }
inline void OrientAsVoid(AuScFaceList& faces)	{ OrientFaces(faces, false); }
inline void OrientAsRoom(AuScFaceList& faces)	{ OrientFaces(faces, true); }

// Cuts an opening the way the game's designer does (AuScParts::JigCutParts):
// a jig of type 'jigType' (Part_DoorJig, Part_WindowJig, ...) made of
// 'jigFaces' is cut through the hull part 'hullId' and, if not 0, the room
// mesh 'roomId'. The hole is cut in both and lined; a door jig turns the
// cut-away pieces into a door, a window jig into a window pane. The jig is
// removed afterwards. 'added' gets the ids of the new parts.
//
// With 'axis' (0 for an opening through a wall at a constant x, 1 for y) the
// lining the engine makes in the hull, which comes out as overlapping
// fragments on a curved hull, is taken out and a clean frame of four thin
// boxes (three without 'frameBottom', for a door) is put round the opening
// as a small hull part, with the look of the hull there. With 'sleeveTo'
// (a coordinate along the axis, usually the room wall) the frame reaches back
// to it, lining the tunnel when the room is some way inside the hull.
bool JigCut(AuDesign& design, int jigType, const AuScFaceList& jigFaces, quint16 hullId, quint16 roomId,
		QList<quint16>* added = 0, int axis = -1, bool frameBottom = true, double sleeveTo = qQNaN());

// The room's constant void and its visible mesh, both a box.
// Buildings stand on a world and use its natural gravity; ships make their own.
// The floor is metal tiles, the walls panels painted 'wallTint' (RoomTint
// of the name when it is not given), the ceiling light plates.
bool AddBoxRoom(AuDesign& design, const QString& groupName, const AuPoint& mn, const AuPoint& mx,
		quint16& voidId, quint16& meshId, bool naturalGravity = false, const QColor& wallTint = QColor());

// The room's constant void and its visible mesh from a closed face list
// (any shape), wound either way: each part is oriented the way the game
// wants it.
bool AddMeshRoom(AuDesign& design, const QString& groupName, const AuScFaceList& faces,
		quint16& voidId, quint16& meshId, bool naturalGravity = false, const QColor& wallTint = QColor());

// How a room's faces should look, once every cut is made. A slot of -1 keeps
// the usual texture. A slot that is given replaces the texture, unpainted;
// otherwise only faces with no look yet change: the linings cuts leave.
struct RoomLook
{
	int		wallSlot = -1;
	int		floorSlot = -1;
	int		ceilingSlot = -1;
	QColor	wallTint;
	// One repeat of a given slot's texture, in feet; 0 for the usual (floors
	// 6 ft, walls and ceilings 8 ft).
	double	wallFeet = 0;
	double	floorFeet = 0;
	double	ceilingFeet = 0;
};
void RestyleRoom(AuDesign& design, quint16 meshId, const RoomLook& look);

// A door in another texture of the palette, in all its states, unpainted.
void RestyleDoor(AuScPart* part, int slot);
// A door shows its kind's picture from the door pictures in palette slot
// 'slot' (MakeDoorPictures, proctex.h): once, whole, on each of its two big
// sides, and plain metal on its edges. The kind comes from its shape: a
// door through the hull or between rooms, one cell wide or wider (wider
// than seven tenths of its height), a floor or ceiling door (flat) about
// as long as wide or longer. Returns the picture used, or -1 for no door.
int StyleDoorPicture(AuScPart* part, int slot, bool hullDoor);

// The window panes as in the game's own designs: no paint, only the opacity.
// The jig gives each the paint of the hull it replaced.
void ClearWindowGlass(AuDesign& design);

// Makes a window part one flat pane at constant x, seen from both sides.
void SetFlatPane(AuScPart* window, double x, double width, double z0, double z1);

// One flat window, where 'toWall' turns the design so that the wall is at x 0
// with the outside towards +x and 'back' undoes it: a rectangular hole in the
// hull out to 'depth', a frame round it reaching the hull surface and a pane at
// its end. The engine's own jig cut does not finish (it was still going after
// several minutes) on a hole this wide across a zigzag hull.
bool CutFlatWindow(AuDesign& design, const AuMatrix4x4& toWall, const AuMatrix4x4& back, double depth, double width,
		double sill, double top, const QString& groupName);

// A light wall colour for a room, by the words in its name (bridge, engine,
// quarters and so on), so that rooms can be told apart.
QColor RoomTint(const QString& roomName);

// Paints a door so that it stands out from the walls: hull doors yellow,
// interior doors blue, in every state of the door.
void StyleDoor(AuScPart* door, bool hullDoor);

// Shields (the user, 2026-12-13): an opening with a field of light in it
// instead of a door, as at a docking bay, and doors that look like one.
//
// A pane of light standing in the box 'mn'..'mx' (thin along one axis, its
// middle is where the pane goes): a decal, which blocks nobody, tinted
// 'colour', glowing and 'opacity' see-through. Seen from both sides, or with
// 'facing' set (a unit vector along the thin axis) only from that side (the
// game draws a triangle from one side): a screen that shows from inside a
// room and not from beyond it. Returns the part's id, 0 if not added.
quint16 AddShieldPane(AuDesign& design, const AuPoint& mn, const AuPoint& mx, const QColor& colour, float opacity,
		const QString& groupName, const AuPoint& facing = AuPoint(0, 0, 0));

// The same for a pane with the corners 'corners' (in order round it),
// seen from the side 'normal' points to, or from both.
quint16 AddShieldQuad(AuDesign& design, const AuPoint corners[4], const AuPoint& normal, bool bothSides,
		const QColor& colour, float opacity, const QString& groupName);

// Turns the door 'doorId' into an opening that is always there: the door
// taken away, and what only existed while it was open (its doorway voids,
// the void through the hull for a hull door, the walk paths through it)
// there for good. 'mn'..'mx' gets the closed door's box.
bool OpenForGood(AuDesign& design, quint16 doorId, AuPoint& mn, AuPoint& mx);

// Gives a door, in every state, the look of a shield: 'colour', glowing,
// 'opacity' see-through. It still opens and closes as a door does.
void StyleShieldDoor(AuScPart* door, const QColor& colour, float opacity);

// A door between two rooms. 'slabMin'/'slabMax' is the door slab, standing
// across the wall; 'normalAxis' is 0 when the wall is at a constant x and 1
// at a constant y. A doorway void associated with the door's open state is
// added across the wall, in the room 'groupName'.
// With both room mesh ids, the opening is cut through the two walls the way
// the game's designer does it, and the door is made of the cut-away pieces.
bool AddInteriorDoor(AuDesign& design, const AuPoint& slabMin, const AuPoint& slabMax, int normalAxis,
		const QString& groupName, quint16& doorId, quint16 roomMeshA = 0, quint16 roomMeshB = 0);

// A door in the floor between two rooms, one above the other (a hatch): the
// box 'jigMin'..'jigMax' is cut through the lower room's ceiling and the upper
// room's floor (both lie inside it) the way the game's designer cuts a door,
// and the cut-away pieces become the door. Its doorway, a void that only
// exists while the door is open, reaches 'reach' feet into both rooms.
bool AddHatch(AuDesign& design, const AuPoint& jigMin, const AuPoint& jigMax, double reach,
		const QString& groupName, quint16& doorId, quint16 lowerMeshId, quint16 upperMeshId);

// A door out through the hull in a room's ceiling ('up') or floor (#22, #23):
// the opening 'mn'..'mx' across (x and y), from 'roomZ' (the room's ceiling,
// or its floor) to 'surfaceZ' (the hull's outer surface above, or below). It
// is cut through the room and the hull part there the way the game's designer
// cuts a door, and the cut-away pieces are a hull door. Its doorway, and the
// opening through the hull, are voids there while it is open. It is worked
// from 4 ft over the room's floor ('floorZ') under or beside the opening, and
// from just outside the hull.
bool AddHullHatch(AuDesign& design, const AuPoint& mn, const AuPoint& mx, double roomZ, double surfaceZ, double floorZ,
		bool up, const QString& groupName, quint16& doorId, quint16 roomMeshId);

// A door out through the hull. The slab is at the hull surface; 'outward' is
// the unit direction out of the ship (along x or y); 'roomWall' is where the
// room's wall is along that axis and 'surface' where the hull surface is.
//
// With 'roomMeshId' set, the opening is cut the way the game's designer cuts
// it (a door jig through the room wall and the hull part at the door, see
// JigCut): the hull gets a real hole and the door is made of the cut-away
// pieces. Without it, or if the cut fails, the door is a box slab.
//
// Besides the doorway void and the hull void tied to the open state, a
// constant hull void clears the outside in front of the door from
// 'clearBelowZ' up to above the door. Working designs have one; the White
// Star does not, and players get stuck at its door. It only has to reach
// down as far as the hull is in the way of the ladder (the caller measures
// that); left out, it covers the door's own height.
bool AddHullDoor(AuDesign& design, const AuPoint& slabMin, const AuPoint& slabMax, const AuPoint& outward,
		double roomWall, double surface, const QString& groupName, quint16& doorId,
		quint16 roomMeshId = 0, double clearBelowZ = 1e30);

// Clear walking space round the outside of the hull. The game does not stop
// walkers at the hull's real shape but at its outlines seen from the top,
// the side and the front, each grown by 2 ft (AuScSilhouette3d), and stops
// them dead: beside a curved or tapering hull, under a wing, between two
// nacelles, people get stuck in thin air. Only voids override it. This fills
// the space at ground level (the bottom of the hull, up to 'height' above
// it) that the game blocks although it is outside and at least 'gap' away
// from every part, with constant hull voids ("Hull Clearance"). The space
// is found by a flood from outside, so nothing inside the hull is opened.
// Returns how many boxes were added; 'blockedCells' and 'clearedCells' (in
// square feet) say how much of the blocked ground there was and how much
// of it was cleared.
// The game's outlines have to be built afresh first
// (AuScParts::RefreshObstructionsCache), with every part in place.
int AddHullClearance(AuDesign& design, double gap = 1.0, double height = 7.0,
		int* blockedCells = 0, int* clearedCells = 0);

// A fixed ramp from a hull door's floor down to 'groundZ': an invisible
// Barrier that is walked on (a level landing over the threshold, then the
// slope), a hull part in the "Frame" group that shows it (a hull part so
// that the engine looks for the barrier out there at all), and a hull void
// over it. 'top' and 'foot' are
// where a walk path down it goes. False, and nothing added, if the door is
// too high ('maxRise') or too low for one. 'runPerRise' is how long it is for
// its fall. It is always there, whatever the door's state: a Barrier cannot
// be tied to a door (saving one adds a flag to the state it is tied to, so
// the game never finds it in that state, AuScBarrier::operator>>), and a hull
// void tied to the closed door did not take the ramp away in the game (the
// user's door test, 2026-11-06).
bool AddDoorRamp(AuDesign& design, const AuPoint& slabMin, const AuPoint& slabMax, const AuPoint& outward,
		double surface, double groundZ, AuPoint& top, AuPoint& foot,
		double runPerRise = SHIPGEN_RAMP_RUN_PER_RISE, double maxRise = SHIPGEN_RAMP_MAX_RISE);

// The hull part nearest to a point (0 if there is none).
quint16 HullPartAt(const AuDesign& design, const AuPoint& p);

// A shaft between two decks: a constant void that joins the room below to
// the room above through the floor. Its group name starts with
// LadderGroupPrefix(), which is how inspect knows it for a connector and
// not a room of its own.
const char* LadderGroupPrefix();
bool AddShaft(AuDesign& design, const QString& groupName, const AuPoint& mn, const AuPoint& mx, quint16& voidId);
// A room void of any closed shape, with no mesh to see.
bool AddVoid(AuDesign& design, const QString& groupName, const AuScFaceList& faces, quint16& voidId);
// What a room of a spacecraft is for, as the game reads it: the hold access
// of its room void (DaSc::InsideRoomType turns it into the room type the game
// uses; the room's name and type in the blueprint do nothing there). Galley
// Pantry, Sick Bay Pharmacy, Engine Room and Fuel Cell FuelCoupling, Brig
// Feeder, Barracks Armory, Lounge Bar, cabins Wardrobe, Vehicle Bay VehicleBay,
// Hold Hold, the rest Inaccessible (a corridor). Until 2026-11-07 every room was
// a cargo hold.
HOLD_ACCESS ShipRoomHoldAccess(const QString& roomType);
// What the game does with that: a few words for the designer.
QString ShipRoomUse(const QString& roomType);
bool SetRoomUse(AuDesign& design, quint16 voidId, const QString& roomType);
// A ship's cargo is loaded and unloaded in its rooms with hold access Hold.
// When none of 'rooms' (room void, room type) has it, the ones that give
// nothing else (halls, corridors: Inaccessible) get it, lifts and zero-G
// shafts aside. How many did.
int GiveCargoAccess(AuDesign& design, const QList<QPair<quint16, QString> >& rooms);
// Who may be in a room: PERSONNEL_ACCESS bits (PlanRoom::access); the game
// keeps it on the room's void.
bool SetRoomAccess(AuDesign& design, quint16 voidId, int access);
// A room void's name, gravity (natural, or the ship's own, down -z), hold
// and who may enter, as every room's void starts.
void SetUpRoomVoid(AuScRoomVoid& roomVoid, const QString& groupName, bool naturalGravity);
// Sets the gravity of a room void (G_Zero for a zero-G shaft).
bool SetVoidGravity(AuDesign& design, quint16 voidId, GRAVITY gravity);

// A ladder path from 'bottom' up to 'top'; 'facing' is the way a climber faces.
// With 'doorId', the path is only there while that door is open (a ladder
// through a hatch).
bool AddLadderPath(AuDesign& design, const AuPoint& bottom, const AuPoint& top, const AuPoint& facing,
		quint16 doorId = 0);

// What a ladder between decks looks like, beside its path: the opening is
// cut through the lower room's ceiling and the upper room's floor with the
// engine's cutting jig (the box 'mn'..'mx', usually the shaft), and a ladder
// of two rails and rungs is put in front of the climber, from 'bottom' to
// 3 ft above 'top' (a handhold), facing along 'facing' (X or Y).
bool CutLadderOpening(AuDesign& design, const AuPoint& mn, const AuPoint& mx, quint16 lowerRoomId, quint16 upperRoomId);
// The same through a closed jig of any shape.
bool CutOpening(AuDesign& design, const AuScFaceList& jig, quint16 lowerRoomId, quint16 upperRoomId);
// 'ahead' is how far in front of the path the rungs are, 'above' how far the
// rails go on above 'top'. 'asHull' makes it a hull part: the game does not
// take a mesh outside the hull ("Mesh is outside the hull").
bool AddLadderMesh(AuDesign& design, const AuPoint& bottom, const AuPoint& top, const AuPoint& facing,
		const QString& groupName, double ahead = .9, double above = 3.0, bool asHull = false);

// The ladder down the outside of a hull from a hull door ('outward' its way
// out, 'surface' the hull surface along it, 'doorFloor' the floor of the
// doorway): a hull void round the ladder from the ground up to the doorway.
// The game keeps everyone 2 ft off a hull (the hull's silhouette is built
// that much bigger, AuScHull::IsPathBlocked), so without it a ladder 0.75 ft
// out could not be reached from the ground: the user could not take hold of
// the ladders in the door test (2026-11-06).
bool AddOutsideLadderClearance(AuDesign& design, const AuPoint& ladderFoot, const AuPoint& outward, double surface,
		double doorFloor);

// A flight of stairs, as in the user's aircraft factory: an invisible
// sloped Barrier that is walked on, from 'foot' (the middle of the bottom
// step's front edge, on the lower floor) up 'rise' over 'run' along 'dir'
// (X or Y), 'width' wide, and steps (a mesh) that show it. The opening
// above and the void through it are the caller's (CutLadderOpening,
// AddShaft), as for a ladder.
// A flight of stairs, or with 'ramp' a smooth slope (a wedge from the floor
// up) instead of the steps; either way an invisible slope is walked on.
// 'outdoors': the steps (or the ramp's wedge) are a hull part in the "Frame"
// group instead of a mesh, since the engine only looks for barriers inside
// the extents of the hull parts.
bool AddStairFlight(AuDesign& design, const AuPoint& foot, const AuPoint& dir, double width, double run, double rise,
		const QString& groupName, bool ramp = false, bool outdoors = false);

// A rail on a floor from 'from' to 'to' (along X or Y, at the floor's
// height): an invisible Barrier that nobody walks through, and a rail on
// posts to see, 3.5 ft high. Round the opening of a flight of stairs.
// A desk in the console style 'style', and a stool if 'withStool', for an
// integrated station. The operator is at 'floorLoc' (on the floor) and faces along 'yaw',
// radians from +x about z. 'topFeet' is the desk's top edge above the floor.
// 'plane', 'corner1' and 'corner2' are the station's screen on the desk top, for
// AuScStation::MakeStation.
extern const double kDeskWidth, kDeskReach, kDeskBehind;	// Feet: across, operator to far edge, room behind the operator.
bool AddStationDesk(AuDesign& design, const AuPoint& floorLoc, double yaw, const QString& groupName,
		AuMatrix4x4& plane, AuPoint& corner1, AuPoint& corner2,
		const QColor& deskPaint = QColor(150, 155, 160), const QColor& stoolPaint = QColor(90, 95, 100),
		double topFeet = 3.0, bool withStool = true, const ConsoleStyle& style = ConsoleStyles().first());
// The faces of console desks that show the console pictures (texture slot
// SCTEXI_Material and no paint until then) are given this slot. Returns how
// many desks have them; a slot of -1 only counts them.
int SetConsolePictureSlot(AuDesign& design, int slot);

bool AddRail(AuDesign& design, const AuPoint& from, const AuPoint& to, const QString& groupName);

// A walk path segment. With a door id it is only walkable while that door is open.
bool AddWalkPath(AuDesign& design, const AuPoint& from, const AuPoint& to, quint16 doorId = 0);

// Doors take precedence over our frames (the user, 2026-11-06, track 5): the
// faces of the "Frame" hull parts (window frames and the linings of their
// tunnels to the hull surface) that reach into an interior doorway are cut
// away there. Returns how many doorways had something cut out of them.
int ClearDoorways(AuDesign& design);

// A button on a wall that opens and closes a door (the user, 2026-11-06): a
// dark plate with a lit green button on it, standing 0.15 ft out of the wall.
// 'onWall' is its middle on the wall, 'inward' the unit direction into the
// room (level). The door's switch goes at the button's face, where the
// game's hot zone for it (a foot each way) covers it.
// 'outsideHull': on the outside of the hull (a hull door's outer button),
// made a hull part.
bool AddDoorButton(AuDesign& design, const AuPoint& onWall, const AuPoint& inward, const QString& groupName,
		AuPoint& switchLoc, bool outsideHull = false);

#endif
