/*
 * proctex.h
 *
 * Procedural textures: images that tile without a seam, made from a kind,
 * up to three colours, a few numbers and a seed, so the same recipe always
 * gives the same image. A plan keeps only the recipe, written in a paint's
 * texture file as "proc:<kind>;colour=#rrggbb;colour2=...;wear=0.3;seed=7"
 * (LoadPaintImage makes the image from it), so plans stay small and need no
 * image files.
 *
 * With the "facade" wrap, one repeat is one deck high, starting at the deck
 * floors: the kinds made for walls (windows, strip_windows, neon_strip) draw
 * one storey per image, its floor at the bottom.
 */
#ifndef SHIPGEN_PROCTEX_H
#define SHIPGEN_PROCTEX_H

#include <QColor>
#include <QImage>
#include <QString>
#include <QStringList>

struct ProcTex
{
	QString	kind;				// ProcTexKinds().
	QColor	colour;				// The main colour (brick, concrete, the wall between windows).
	QColor	colour2;			// Joints, seams, frames, mortar.
	QColor	colour3;			// Glass, light, the accent.
	double	wear = .2;			// 0 clean to 1 grimy: stains, rain streaks, uneven tone.
	double	density = 1;		// More (above 1) or fewer (below 1) bricks, panels, windows per repeat.
	double	lit = 0;			// windows, strip_windows: the share of windows lit from inside, 0 to 1.
	int		seed = 1;
	// neon_strip: the line this many times thinner, for a repeat taller than
	// it is wide (PlanPaint::texHeightFeet, texOnce). Not in the spec.
	double	thin = 1;
};

QStringList	ProcTexKinds();
QString		ProcTexKindHelp(const QString& kind);	// One line: what it is and what its colours are.
// A kind with its own colours (such as red brick and pale mortar); false for
// a kind there is not.
bool		DefaultProcTex(const QString& kind, ProcTex& tex);

bool		IsProcTexSpec(const QString& text);		// Starts with "proc:".
bool		ParseProcTex(const QString& spec, ProcTex& tex, QString& error);
QString		ProcTexSpec(const ProcTex& tex);
QString		ProcTexImageName(const ProcTex& tex);	// "brick-7.png": the name the blueprint keeps.

QImage		MakeProcTex(const ProcTex& tex, int size = 256);

// Doors (the user, 2026-11-30): one image with a picture for each kind of
// door, after the old game's own door textures (txSpacecraft0Lit: a framed
// door with a window, striped two-leaf doors, round iris hatches) but drawn
// here. Each door's faces show its kind's picture once, whole
// (StyleDoorPicture in interior.cpp); the edges of the slab show plain metal.
enum DoorPicture
{
	DOORPIC_Room,			// A door between rooms, one cell wide.
	DOORPIC_Hull,			// A door through the hull, one cell wide.
	DOORPIC_RoomWide,		// Between rooms, wider: two leaves.
	DOORPIC_HullWide,		// Through the hull, wider: a cargo door.
	DOORPIC_HatchRound,		// A floor or ceiling door about as long as wide: an iris.
	DOORPIC_HatchWide,		// A longer floor or ceiling door: two leaves.
	DOORPIC_Edge,			// Plain metal, for the edges.
	DOORPIC_Count
};
// The door pictures' colours: the usual metal ones, or an interior style's.
struct DoorColours
{
	QColor	frame = QColor(58, 63, 69);		// Frames, rivets.
	QColor	steel = QColor(124, 130, 137);	// Hull doors, hatches, the edges.
	QColor	leaf = QColor(184, 190, 196);	// The leaves of doors between rooms.
	QColor	glass = QColor(26, 44, 54);
	QColor	accent = QColor(52, 178, 196);	// The lit strips of doors between rooms.
	QColor	warn = QColor(232, 176, 36);	// Warning stripes and hull door lamps.
	QColor	dark = QColor(28, 28, 28);		// Seams, the other warning stripe.
	QColor	lamp = QColor(90, 230, 120);	// The lamps of doors between rooms.
};

const char*	DoorPictureImageName();			// "doors-1.png": the name the blueprint keeps.
QImage		MakeDoorPictures(const DoorColours& colours = DoorColours());	// 256 by 256, the game's largest.
// Where a picture is on that image, in texture coordinates as the game takes
// them (v up from the bottom row): u0, v0 at its bottom left, u1, v1 top right.
void		DoorPictureArea(DoorPicture which, double& u0, double& v0, double& u1, double& v1);

#endif
