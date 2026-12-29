/*
 * pieceparts.h
 *
 * The parts among the building pieces (pieces.h): what a ship or a building
 * is fitted with, finer than the plan's cells can draw it. Engines and warp
 * nacelles, turrets, fins and wings, superstructure blocks, masts and
 * dishes, fields of surface detail, stacks (chimneys, cooling towers, tanks,
 * spires), wind turbines, mirrors, tubes and trusses, rings and battlements
 * (#11, #12). The generator fits its designs with them; they can be put in
 * by hand like any other piece.
 *
 * Every solid is closed, so that the game takes it as a hull part.
 */
#ifndef SHIPGEN_PIECEPARTS_H
#define SHIPGEN_PIECEPARTS_H

#include "pieces.h"

// The parts' kinds, added to PieceKinds().
const QList<PieceKindInfo>&	PartKinds();
bool		IsPartKind(const QString& kind);
PiecePick	PartPick(const PlanPiece& piece);
// Fills in a part's zeros (sizes, heights) with its kind's own.
void		FillPart(const TriPlan& plan, PlanPiece& piece);
// Makes a part standing at 'zBase' (feet, plan space).
void		MakePart(PieceFaces& pf, const TriPlan& plan, const PlanPiece& piece, double zBase, int lod);

// Where a media screen (kind "screen", buildings only: a screen a hook in the
// client may show the player's pictures on, livedisplay.h) is, before the
// build moves it out onto the shaped hull's surface: its lower corners as its
// reader sees them, its up and the way it faces, plan space.
struct ScreenPlace
{
	AuPoint	left, right, up, face, out;		// 'out': level, away from the wall.
	double	width = 0, height = 0;
};
ScreenPlace	PlaceScreen(const TriPlan& plan, const PlanPiece& piece, double zBase);

#endif
