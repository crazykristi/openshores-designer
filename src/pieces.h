//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
// shipgen - building pieces (#24): domes, spires, crystals, columns,
// colonnades, arches, roofs, glass vaults and light strips, as faces.
//
// Why hull parts, all of them (the user, 2026-12-14): the game refuses a mesh
// part outside the hull ("Mesh is outside the hull"; audit.cpp ShouldBeInside),
// and takes hull parts and decals anywhere. So every piece is made of closed
// solids, wound as hulls, with a thin shell where something must be hollow
// (a dome, a vault) so that it can stand over a walkway or a plaza. They are
// solid and block, which a column, an arch, a roof and a rib should. Glass and
// crystal are hull too, with their finish set on the faces (opacity, self
// illumination, glow), as the kit's fields of light are.
//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|

#ifndef SHIPGEN_PIECES_H
#define SHIPGEN_PIECES_H

#include <QList>
#include <QString>
#include <QStringList>

#include "auscface.h"
#include "triplan.h"

// What the mouse (and the plan tool) takes to place a piece: one point, a
// point and a radius, a line or a rectangle.
enum PiecePick { PickPoint, PickRadius, PickLine, PickRect };

struct PieceKindInfo
{
	const char*	kind;
	const char*	label;
	const char*	shapes;		// Comma separated, the first is the default; empty for none.
	const char*	styles;
	const char*	about;
};
const QList<PieceKindInfo>&	PieceKinds();
const PieceKindInfo*		FindPieceKind(const QString& kind);
QStringList					PieceShapes(const QString& kind);
QStringList					PieceStyles(const QString& kind);
PiecePick					PiecePickOf(const PlanPiece& piece);

// The piece with its defaults filled in (a zero size, height, spacing or
// thickness, an empty shape or style), for the plan's cell and deck sizes.
PlanPiece	PieceFilled(const TriPlan& plan, PlanPiece piece);
// Why a piece cannot be built (an unknown kind or shape, a line of no
// length, a rectangle too small); empty when it can.
QString		PieceProblem(const TriPlan& plan, const PlanPiece& piece);

// A piece's faces by what they are made of: the structure takes the piece's
// palette paint; glass, crystal and light have a finish of their own (calm:
// translucent, softly self-lit, no effects, nothing that flashes).
struct PieceFaces
{
	AuScFaceList	structure;
	AuScFaceList	glass;
	AuScFaceList	crystal;
	AuScFaceList	light;
	int Count() const { return int(structure.size() + glass.size() + crystal.size() + light.size()); }
};

// The faces of one piece standing at 'zBase' (feet, plan space) in plan
// space, at a level of detail 0 (lean) to 2 (full).
PieceFaces	MakePiece(const TriPlan& plan, const PlanPiece& piece, double zBase, int lod);

// The faces all the plan's pieces take at a level of detail.
int			PieceFaceTotal(const TriPlan& plan, int lod);
// The level of detail the build uses: the most that keeps the pieces within
// a third of the plan's face budget (never below 0).
int			PieceLod(const TriPlan& plan);
// What the build takes from the hull's face budget for the pieces.
int			PieceFaceBudget(const TriPlan& plan);

#endif
