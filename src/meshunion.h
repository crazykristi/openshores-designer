#ifndef MESHUNION_H
#define MESHUNION_H

// One closed surface from a model made of pieces that overlap (models made
// for printing: thousands of parts pushed into each other, many with small
// openings), with the Manifold library when shipgen is built with it.

#include <QString>
#include <QPair>
#include <QVector>
#include <functional>

class AuScTriList;
class AuPoint;

struct MeshUnionReport
{
	int		pieces = 0;			// Separate pieces in the model.
	int		turned = 0;			// Of those, closed once their faces were turned one way round.
	int		lidded = 0;			// Of those, closed with lids first.
	int		split = 0;			// Of those, closed sheet by sheet (where they fold into themselves).
	int		thin = 0;			// Left out: bands of a single surface, with no thickness.
	int		thinFaces = 0;		// Their faces, kept when asked (UnionPieces' 'thinOut'), each once.
	int		dropped = 0;		// Left out: no closed solid could be made of them.
	int		droppedFaces = 0;	// Their faces.
	int		faces = 0;			// The model's faces, all pieces.
	QString	why;				// When it fails: why.
};

bool	MeshUnionAvailable();	// Built with Manifold.

// The faces turned one way round, outward, sheet by sheet. A sheet is the
// faces joined through edges that only two faces share; an edge of three or
// more faces (where a piece folds onto itself, or two touch) is not gone
// across, as FixWindings does, since there one face's way round says nothing
// of the next one's. Each sheet is then turned to face out, by rays from a
// few of its faces counting how often they cross the rest.
AuScTriList	OrientSheets(const AuScTriList& tris);

// Lids over the holes of a surface whose faces go one way round: each hole
// (a loop of edges with a face on one side only) gets a lid in its own
// plane, cut into triangles that stay inside its edge.
AuScTriList	LidHoles(const AuScTriList& tris);

// Each piece of 'tris' (faces joined by shared corners) closed (its faces
// turned outward, its holes lidded), then all of them joined into one
// surface: 'points' and three 'corners' per face, closed, its faces outward
// the way an STL file's are. Where the joined pieces only touch, a place has
// a corner for each side (joined by place, the edge there would have four
// faces). False when nothing could be joined (or without Manifold).
// 'closer', when given, closes a piece that is not closed: its corners and
// three per face, true when closed (corners in one place may be apart, where
// the piece touches itself); without it, or when it fails, the lids are put
// on here. 'thinOut', when given, gets the faces of the bands of a single
// surface with no thickness (MeshUnionReport::thin), each face once: no
// solid, so they are not in the joined surface, but they can be drawn.
// 'plug', when given, is boxes (low, high corners) joined with the pieces: they
// fill what the pieces leave hollow.
typedef std::function<bool(const AuScTriList& piece, QVector<AuPoint>& points, QVector<int>& corners)> PieceCloser;
bool	UnionPieces(const AuScTriList& tris, QVector<AuPoint>& points, QVector<int>& corners, MeshUnionReport& report,
		const PieceCloser& closer = PieceCloser(), AuScTriList* thinOut = 0,
		const QVector<QPair<AuPoint, AuPoint> >* plug = 0);

#endif
