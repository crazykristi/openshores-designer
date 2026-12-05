//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
// shipgen - ceiling lights (TriPlan::ceilingLights): light fittings on the
// ceilings of the plan's rooms, with the game's own lights among them.
//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
//
// Each room (not the lifts) gets fittings on a grid of every other cell, kept
// clear of what already reaches the ceiling:
//   "bulbs": round lamps;
//   "strips": rectangular light strips along the room (along a hall's run).
// A fitting is a light lens part: it glows in the light's colour and costs
// no texture. A few of them in each room also get a light bulb part, the
// game's light, which fades out over about the room's size; the bulb is in
// the room's group, so its light is the room's.
//
// The colour is the room's own (PlanRoom::lightColour) or the plan's
// (TriPlan::lightColour).

#ifndef SHIPGEN_LIGHTS_H
#define SHIPGEN_LIGHTS_H

#include <QStringList>
#include "aumatrix4x4.h"

class AuDesign;
class TriPlan;

struct CeilingLightsResult
{
	int			fittings = 0;		// Lenses placed.
	int			bulbs = 0;			// Light bulb parts (the game's lights).
	int			rooms = 0;			// Rooms with at least one fitting.
	int			skipped = 0;		// Fitting spots given up: something reaches the ceiling there.
	int			dimmed = 0;			// Rooms whose own light starts dimmed (TriPlan::lightRoomsDim).
	QStringList	notes;
	QStringList	warnings;
};

// Plan space (feet, the plan's own axes) goes to the design by
// turn.Project(p) + shift, as AddWayfinding's does.
CeilingLightsResult AddCeilingLights(AuDesign& design, const TriPlan& plan, const AuMatrix4x4& turn, const AuPoint& shift);

#endif
