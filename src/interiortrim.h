//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
// shipgen - room shapes of the interior styles (#25, step 2): bevelled or
// rounded corners, skirting, pipes, grab handles, ribs, stencils, round view
// screens and light strips, as parts of their own.
//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
//
// Why separate parts and not the room's mesh (the user, 2026-12-14: optional,
// per plan and per room): the room's mesh is cut by the door and window jigs,
// retextured by surface from its normals and walked on by the game's voids;
// changing its walls would meddle with all three. A trim part is a plain mesh
// beside it, as the stair flights and the ceiling lights are: it has no void
// and nothing in the game walks on it, so a room's void and walk paths stay as
// they are. The price is that the trim is only for the eye (a bevelled corner
// is a filler in the corner of a straight-walled void).
//
// It is added after the furniture, doors, buttons and screens, and keeps clear
// of every part there is (lights.h, ObstacleHit), so the doors and windows cut
// into the walls, the door buttons, stations and berths stay as they were;
// the signs and holographic panels (wayfinding.cpp, PartBoxes) and the ceiling
// lights come after and keep clear of it. Long strips are in pieces of at most
// ten feet, low and high on the wall, so the box round a piece (which is what
// the panels and lights test) does not cover the wall's middle.
//
// A part is seen from outside it, the game's clockwise rule: every face is
// wound so that (V2 - V0) x (V1 - V0) points away from the shape.

#ifndef SHIPGEN_INTERIORTRIM_H
#define SHIPGEN_INTERIORTRIM_H

#include <QList>
#include <QString>
#include <QStringList>
#include "aumatrix4x4.h"
#include "aupoint.h"

class AuDesign;
class TriPlan;
struct PlanRoom;

// A room's mesh on a deck, as the build made it.
struct TrimRoom
{
	int			room = -1;
	int			deck = 0;
	QString		group;		// Its group in the design.
};

struct InteriorTrimResult
{
	int			parts = 0;
	int			faces = 0;
	int		starScreens = 0;	// Bridge layouts: screens in frames with no window behind,
	int		starsAhead = 0;		// and those of them at the fore end.
	int			rooms = 0;
	QStringList	notes;
	QStringList	warnings;
};

// Whether the room has the room shapes of its interior style: it is in a style
// and the room says "on", or says nothing and the plan has them on.
bool RoomHasShapes(const TriPlan& plan, const PlanRoom& room);

// Plan space (feet, the plan's own axes) goes to the design by
// turn.Project(p) + shift, as AddCeilingLights does. At most 'faceLimit' faces
// are added (0: any number).
InteriorTrimResult AddInteriorTrim(AuDesign& design, const TriPlan& plan, const QList<TrimRoom>& rooms,
		const AuMatrix4x4& turn, const AuPoint& shift, int faceLimit = 0);

#endif
