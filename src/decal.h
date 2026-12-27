//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
// shipgen - decals: one image put onto the hull at a chosen place.
//
// The game has a Decal part. It is drawn after the hull, so a decal can lie
// over the hull without cutting it. The tool takes the hull faces under the
// image, trims them exactly to the image's edges (the game repeats a texture
// past its edge), gives them texture coordinates that run from 0 to 1 over
// the image, lifts them 0.02 ft off the hull so that they never flicker, and
// makes them into one Decal part. The image goes into a free slot of the
// design's texture palette, at most 256 by 256 pixels.
//
// Two ways to project:
//   Flat - like a slide projector: straight along one direction. Good for
//          flat sides and buildings; it stretches on steep slopes.
//   Wrap - round the hull's long axis, so that the image keeps its width
//          round a curved fuselage.
// Faces turned away from the projection, and faces hidden behind other parts
// of the hull, are left out.
//
// A decal may instead be one of the owner's markings, which the game draws
// itself: the empire's flag, the empire's name, the ship's name or the
// captain's name. It is placed the same way, but the game's marking is one
// flat panel, so it lies square to the hull where it is aimed (lifted clear
// of a curved hull under it) and cannot wrap round it or be mirrored.
//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|

#ifndef SHIPGEN_DECAL_H
#define SHIPGEN_DECAL_H

#include <QJsonObject>
#include <QString>
#include <QStringList>

#include "audesign.h"

enum class DecalProjection
{
	Flat,
	Wrap
};

enum class DecalSides
{
	One,			// Only where it was aimed.
	Both,			// And a copy on the other side (port and starboard), reading the right way round.
	BothMirrored	// And a mirror image on the other side.
};

struct DecalOptions
{
	QString				image;				// An image file.
	// A marking instead of an image: 1 the owner's empire flag (a panel 2/3 as
	// high as it is wide), 2 the empire's name, 3 the ship's name, 4 the
	// captain's name (each 1/4 as high as wide). 0 for an image.
	int					marking = 0;

	DecalProjection		projection = DecalProjection::Flat;

	// Where the projector stands, seen from the design: +x is starboard, +y
	// the bow and +z up. Need not be a unit vector.
	double				fromX = 1, fromY = 0, fromZ = 0;

	// The point aimed at. The decal's centre is where a ray along the
	// projection through this point first meets the hull. Without one, the
	// middle of the hull is aimed at.
	bool				haveAim = false;
	double				aimX = 0, aimY = 0, aimZ = 0;
	// On a wall, floor or ceiling inside (a room's mesh) instead of the hull:
	// the aim is a point on that surface (a click in the 3D view inside the
	// design), the projection flat, and only the surface there, a foot or so
	// either side of the aim, takes the image.
	bool				inside = false;

	double				width = 20.0;		// Feet across the image.
	double				rotate = 0.0;		// Degrees, anticlockwise as seen by the projector.
	bool				mirror = false;		// Flip the image left to right.
	DecalSides			sides = DecalSides::One;

	double				selfLit = 0.0;		// 0 to 1: how much the decal lights itself.
	double				opacity = 1.0;		// Below 1 makes it see-through.

	bool				skip = false;		// Left out of the build (the designer's Build page).

	bool IsSet() const
	{
		return !image.isEmpty() || (marking >= 1 && marking <= 4);
	}

	QJsonObject			ToJson() const;
	static DecalOptions	FromJson(const QJsonObject& obj);
};

struct DecalResult
{
	int					faces = 0;			// Faces the decal(s) added.
	int					parts = 0;			// Decal parts added.
	int					slot = -1;			// Palette slot the image went into.
	QStringList			notes;
};

// Names for the command line, the plan file and the combo boxes.
QString				DecalProjectionName(DecalProjection projection);
bool				DecalProjectionFromName(const QString& name, DecalProjection& projection);
QString				DecalSidesName(DecalSides sides);
bool				DecalSidesFromName(const QString& name, DecalSides& sides);

// A marking's name in the plan file and on the command line (empire-flag,
// empire-name, ship-name, captain-name), and back (0 when it is none).
QString				DecalMarkingName(int marking);
int					DecalMarkingFromName(const QString& name);
// What a decal is, for lists: the image's file name, or the marking ("Ship name").
QString				DecalLabel(const DecalOptions& decal);

// Reads +x, -y, top, bottom, port, starboard, front, back, or "x,y,z".
bool				DecalFromDirection(const QString& text, double& x, double& y, double& z);

// Adds the decal(s) to the design. Leaves the design alone on failure.
bool				AddDecal(AuDesign& design, const DecalOptions& opts, DecalResult& result, QString& error);

// Adds every decal of a list that is not skipped. Each one that cannot be
// placed gives a warning; the rest still go on.
struct DecalsApplied
{
	int					parts = 0;
	int					faces = 0;
	QStringList			notes;
	QStringList			warnings;
};
DecalsApplied		ApplyDecals(AuDesign& design, const QList<DecalOptions>& decals);

// The decals with their aim points moved by (dx, dy, dz) feet: the volume
// grid fit moves the whole design, and a decal's aim is kept as if it had not
// (PlanBuildReport::volumeShiftX...). Decals without an aim are unchanged.
QList<DecalOptions>	DecalsMoved(const QList<DecalOptions>& decals, double dx, double dy, double dz);

// Takes away the decal parts and markings this tool made (named "Decal ..."), so that a
// changed list can be put on again. Returns how many went.
int					RemoveDecals(AuDesign& design);

// Where the copy on the other side (DecalSides::Both...) of a decal aimed at
// 'aimX' with its projector at 'fromX' (of 'from', the whole direction's
// length) would be no copy at all, as it lands on the decal itself: aimed
// at the hull's middle from above, below, fore or aft. For the designer's
// mirroring.
bool				DecalOnCentreLine(const AuDesign& design, const DecalOptions& decal);

// Every face of every part, as the game counts them.
int					DesignFaceCount(const AuDesign& design);

// Every triangle of every face of every part (the blueprint's triangle count).
int					DesignTriangleCount(const AuDesign& design);

// How full the design is, as a percentage of the game's blueprint size
// limit (uncompressed: 120,000,000 bytes for a ship, 60,000,000 for a building).
double				DesignSizePercent(const AuDesign& design);

#endif // SHIPGEN_DECAL_H
