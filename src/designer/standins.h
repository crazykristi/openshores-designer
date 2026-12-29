//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
// shipgen designer - what stands in a design only while flying through it:
// a vehicle on each parking spot and an example hologram over each pad.
// They are for the eye, and never in the plan or the blueprint.
//
// The vehicles are the game's own models, read from its model library
// (libAuModelRes, beside the texture library the designer finds): 3DS files
// kept as Qt resources, in feet, their front along +y. A vehicle the game has
// no model of, or without the library, is a plain shape of the spot's size.
//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|

#ifndef SHIPGEN_STANDINS_H
#define SHIPGEN_STANDINS_H

#include "preview.h"

class AuDesign;
class TriPlan;

// 'design' is what the 3D view shows. A finished blueprint (blueprint) was
// moved by 'moved' after it was turned to the game's axes, and has the pads the
// build put in too; a draft shows only those placed by hand. 'hull' (plan
// space) is the ship a damage hologram shows.
QList<PreviewProp> FlightProps(const TriPlan& plan, const AuDesign* design, bool blueprint, const AuPoint& moved, const AuScTriList& hull);

// The holographic displays placed by hand (TriPlan::displays) that 'design' does
// not have yet, where the next build puts them.
QList<PreviewProp> DisplayProps(const TriPlan& plan, const AuDesign* design, bool blueprint, const AuPoint& moved);

#endif
