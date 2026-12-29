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

// Fits an arch to a doorway (#24): the arch spans the door's opening (its
// width, its height and where it stands come from the door), its piers just
// outside the opening so that nobody is blocked, its springing at the door's
// top. The door is plan.doors[doorIndex], or with doorIndex -1 the passable
// door of the arch's deck whose row's middle is nearest the point 'nearX',
// 'nearY' (cells), at most about a cell and a half from it. Sets the arch's
// deck, x, y, x2, y2, shape ("single") and height (its own height is kept
// when 'keepHeight'); everything it needs is then in the piece itself, so the
// plan builds the same afterwards. False, with 'why', when there is no door.
bool		SnapArchToDoor(const TriPlan& plan, PlanPiece& arch, double nearX, double nearY, int doorIndex,
					bool keepHeight = false, QString* why = 0, int* usedDoor = 0);

// A piece's faces by what they are made of: the structure takes the piece's
// palette paint; glass, crystal and light have a finish of their own (calm:
// translucent, softly self-lit, no effects, nothing that flashes).
struct PieceFaces
{
	AuScFaceList	structure;
	AuScFaceList	trim;		// The parts' second material (PlanPiece::trim).
	AuScFaceList	glass;
	AuScFaceList	crystal;
	AuScFaceList	light;
	// A turret that works in the game (PlanPiece::weapon): what turns, and what
	// is raised with the gun, in the piece's paint and its second material.
	bool			turret = false;
	AuScFaceList	base, baseTrim, gun, gunTrim;
	AuPoint			basePivot, gunPivot, gunAxis, emitLoc, emitVec, sightLoc;
	// All of it as a plain shape.
	void Still()
	{
		structure.AddFaces(base);
		structure.AddFaces(gun);
		trim.AddFaces(baseTrim);
		trim.AddFaces(gunTrim);
		for(AuScFaceList* l : { &base, &gun, &baseTrim, &gunTrim })
			l->clear();
		turret = false;
	}
	int Count() const
	{
		return int(structure.size() + trim.size() + glass.size() + crystal.size() + light.size()
				+ base.size() + baseTrim.size() + gun.size() + gunTrim.size());
	}
};

// The faces of one piece standing at 'zBase' (feet, plan space) in plan
// space, at a level of detail 0 (lean) to 2 (full).
PieceFaces	MakePiece(const TriPlan& plan, const PlanPiece& piece, double zBase, int lod);

// A list of faces taken apart into its solids: the faces that share corners
// stay together, so solids that were built through each other (ribs through
// glass, the bands and piers of an arch) come out as separate lists. With
// PlanPiece::split the build puts each in a hull part of its own, to tell what
// the game does with overlapping solids in one part.
QList<AuScFaceList>	SplitSolids(const AuScFaceList& faces);

// The faces all the plan's pieces take at a level of detail.
int			PieceFaceTotal(const TriPlan& plan, int lod);
// The level of detail the build uses: the most that keeps the pieces within
// a third of the plan's face budget (never below 0).
int			PieceLod(const TriPlan& plan);
// What the build takes from the hull's face budget for the pieces.
int			PieceFaceBudget(const TriPlan& plan);

#endif
