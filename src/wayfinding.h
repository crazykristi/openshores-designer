//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
// shipgen - wayfinding (#29): direction signs and "you are here" deck plans
// on the walls by every lift door, ladder and stair, in the console style.
//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
//
// Each place gets up to two panels on the nearest free wall of its room:
//   a direction sign: "DECK n" over rows of an arrow and a name (bridge,
//     engineering, sick bay, ...), each arrow along the shortest walk on the
//     deck from the sign, through rooms and doors as drawn;
//   a plan of the deck turned so that the way the reader faces is up, with
//     a glowing marker where they stand.
// The lettering is our own pixel font (no system fonts, so the command line
// and Windows builds draw the same). Every picture is one atlas image in one
// free texture slot, as the console pictures are; identical deck plans share
// one picture.
//
// Holographic displays (#28, TriPlan::holoDisplays): see-through, glowing
// planes high on the bridge walls, the fore wall first, each over a glowing
// emitter bar, with static pictures in the console style (a star chart, the
// ship's own outline, a tactical plot, ring dials, graphs). They share the
// atlas. Every panel keeps clear of the parts already on the walls.

#ifndef SHIPGEN_WAYFINDING_H
#define SHIPGEN_WAYFINDING_H

#include <QImage>
#include <QString>
#include <QStringList>
#include <functional>
#include "aumatrix4x4.h"

class AuDesign;
class TriPlan;

struct WayfindingResult
{
	int			signs = 0;			// Direction signs placed.
	int			plans = 0;			// Deck plans placed.
	int			pictures = 0;		// Distinct deck plan pictures.
	int			holoPlanes = 0;		// Holographic displays on the bridges (#28).
	int			labels = 0;			// Signs with words of the plan's own (TriPlan::labels).
	QImage		atlas;				// For the slot; null when nothing was placed.
	QStringList	notes;
};

// Adds the panels as interior meshes. Plan space (feet, the plan's own
// axes) goes to the design by turn.Project(p) + shift, as the build's other
// interior parts do. 'slot' is the free texture slot the faces use; the
// caller puts the atlas there. 'standAt' gives the plan-space height where
// people stand outdoors on a deck at plan point x, y (feet), for the signs of
// the plan's own that stand on posts outside every room (PlanLabel::face);
// without it the deck's floor is taken.
WayfindingResult AddWayfinding(AuDesign& design, const TriPlan& plan, const AuMatrix4x4& turn, const AuPoint& shift,
		int slot, const std::function<double(int, double, double)>& standAt = nullptr);

// The atlas name in the palette.
const char* WayfindingImageName();		// "wayfinding-1.png".

#endif
