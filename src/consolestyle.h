/*
 * consolestyle.h
 *
 * How the stations of a ship look when they are integrated desks (#10): the
 * desk's shape, its colours and the picture of controls round the game's
 * screen. The game still draws its own screen and Hazeron interface on the
 * desk; everything else is the blueprint's own geometry, so the player looks
 * at and uses the station as always.
 *
 * The looks are inspired by well-known bridges, drawn here from scratch.
 * The pictures of all styles are one image in one texture slot
 * (ConsolePictureImageName), as the door pictures are.
 */
#ifndef SHIPGEN_CONSOLESTYLE_H
#define SHIPGEN_CONSOLESTYLE_H

#include <QColor>
#include <QImage>
#include <QList>
#include <QString>

enum ConsoleShape
{
	CONSOLE_Slope,			// The first integrated desk: a sloping panel on a post.
	CONSOLE_Curved,			// A wide low slope with a rounded front, on a plinth.
	CONSOLE_Angular,		// A deep angled body under a raised rear hood.
	CONSOLE_Slab,			// A thin, nearly flat panel on one post.
	CONSOLE_Upright			// A flat desk with the screen upright at its back.
};

struct ConsoleStyle
{
	QString			key;			// The plan's bridgeStyle.
	QString			label;
	ConsoleShape	shape = CONSOLE_Slope;
	bool			ownColours = false;		// false: the plan's first and last colours, as before.
	QColor			body, trim, seat;
	double			screenWidth = 3.4;		// Feet, across the desk (4 ft wide).
	double			screenMargin = .08;		// Feet left at each end of the screen's slope.
	int				picture = -1;			// Its pictures in ConsolePictures, or -1 for plain paint.
	// Holographic: the desk is only a thin, see-through, glowing panel along
	// the screen's slope, over an emitter pad on the floor (no body, no post);
	// its controls glow on it. The game's own screen floats in it.
	bool			holo = false;
	QColor			glass;					// The panel's tint (holo).
};

// The style as holographic panels: its pictures and colours, the panel tinted
// with its body colour.
ConsoleStyle	HoloConsoleStyle(const ConsoleStyle& style);

// The desk styles (not the game's own swivel chairs, "hazeron").
const QList<ConsoleStyle>&	ConsoleStyles();
// Integrated desks: every style but "hazeron".
bool					IsDeskBridgeStyle(const QString& key);
// The style for this key; the first integrated desk for one not known.
const ConsoleStyle&		FindConsoleStyle(const QString& key);

// Where the controls go on a style's desk: the face round the screen
// (CONSOLEPIC_Panel), and for an upright screen the desk in front of it
// (CONSOLEPIC_Deck).
enum ConsolePicture { CONSOLEPIC_Panel, CONSOLEPIC_Deck };
const char*	ConsolePictureImageName();		// "consoles-2.png".
QImage		MakeConsolePictures(int of);	// 256 by 256: picture 'of' and three others.
// A style's picture on that image, in texture coordinates as the game takes
// them (v up from the bottom row).
void		ConsolePictureArea(int picture, ConsolePicture which, double& u0, double& v0, double& u1, double& v1);

#endif
