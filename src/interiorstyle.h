//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
// shipgen - interior styles (#25, step 1): the walls, floors and ceilings of
// a ship's rooms, its door pictures and its light colour, as one look.
//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
//
// Each style is inspired by a well-known look but made of our own
// procedural textures (proctex.h) and drawn door pictures: no copied art.
// A plan picks one for the whole ship (TriPlan::interiorStyle) and a room
// may pick another, or none (PlanRoom::interiorStyle). A texture from the
// game's library that a room or the ship asks for comes before the style's
// image for that surface.
//
// The style's images go into free slots of the ship's palette: three per
// style used (walls, floors, ceilings), and the door pictures in the
// plan's style.

#ifndef SHIPGEN_INTERIORSTYLE_H
#define SHIPGEN_INTERIORSTYLE_H

#include <QColor>
#include <QList>
#include <QString>
#include "proctex.h"

struct InteriorStyle
{
	QString		key;			// "imperial".
	QString		label;			// "Imperial: glossy black, grey panels".
	QString		help;			// A sentence for tooltips and the plan tools.
	ProcTex		wall;
	ProcTex		floor;
	ProcTex		ceiling;
	double		wallFeet = 8;	// One repeat of each image, in feet.
	double		floorFeet = 8;
	double		ceilingFeet = 8;
	DoorColours	doors;
	QColor		light;			// The ceiling lights' colour, unless the plan or the room sets one.
	QString		console;		// The console style that goes with it (consolestyle.h), unless the plan picks one (#25 step 3).
	// The room shapes (interiortrim.h): which of them the style has.
	QColor		trim;			// The skirting, ribs and brackets.
	QColor		accent;			// Stripes, handles and screens.
};

QList<InteriorStyle>	InteriorStyles();
QStringList				InteriorStyleKeys();
// The style with this key; false for "" or a key there is not.
bool					FindInteriorStyle(const QString& key, InteriorStyle& style);

// The style a room of the plan is in: the room's own ("none": no style), or
// else the plan's; "" for none.
class TriPlan;
struct PlanRoom;
QString					RoomInteriorStyle(const TriPlan& plan, const PlanRoom& room);

#endif
