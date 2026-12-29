//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
// shipgen - simple tools that change a triangle plan; see plantools.h.
//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|

#include "plantools.h"
#include "bridgeshape.h"
#include "interiorstyle.h"
#include "texcompress.h"
#include "plangen.h"
#include "styleguide.h"
#include "stylepaint.h"
#include "proctex.h"
#include "pieces.h"

#include <QFile>
#include <QHash>
#include <QJsonDocument>
#include <QMap>
#include <QPolygonF>
#include <QRectF>
#include <QSet>
#include <QTemporaryDir>
#include <QtMath>
#include <algorithm>
#include <cmath>
#include <functional>

#include "building.h"
#include "generate.h"
#include "names.h"
#include "shipgen.h"
#include "triplan.h"
#include "augleffects.h"
#include "auscface.h"

QColor RoomColour(int index)
{
	static const QColor colours[] = {
		QColor(90, 140, 220), QColor(220, 130, 70), QColor(120, 190, 110), QColor(200, 90, 160),
		QColor(80, 190, 190), QColor(210, 190, 80), QColor(150, 110, 210), QColor(200, 100, 100),
	};
	return colours[index % 8];
}

QStringList HandBerthWarnings(const TriPlan& plan)
{
	QStringList w;
	if(plan.IsBuilding() || plan.autoBerths)
		return w;
	int stations = 0, crew = 0, any = 0;
	for(const PlanStation& st : plan.stations)
		if(!st.skip && st.type != "transporter" && st.type != "gunner")
			++stations;
	for(const PlanBerth& b : plan.berths)
	{
		if(b.skip)
			continue;
		++any;
		if(b.kind == "crew")
			++crew;
	}
	if(plan.autoStations)
	{
		if(any == 0)
			w << "The automatic berths are off and no berths are placed by hand: the ship will have no berths "
				 "at all, and the game will not warn about it.";
		else if(stations > crew)
			w << QString("The automatic berths are off: %1 station(s) are placed by hand but only %2 crew "
						 "berth(s), and the template's own stations need crew too.").arg(stations).arg(crew);
	}
	else if(stations > crew)
		w << QString("The automatic berths are off: %1 station(s) placed by hand but only %2 crew berth(s).")
				.arg(stations).arg(crew);
	int turrets = 0, troops = 0;
	for(const PlanPiece& p : plan.pieces)
		turrets += p.Works() && !p.skip ? 1 : 0;
	for(const PlanBerth& b : plan.berths)
		troops += b.kind == "troop" && !b.skip ? 1 : 0;
	if(turrets > troops)
		w << QString("The automatic berths are off: %1 working turret(s) but only %2 troop berth(s) for their gunners.")
				.arg(turrets).arg(troops);
	return w;
}

namespace
{

QString PaintSummary(const PlanPaint& p);
QString EffectNameList();
QString StationModuleName(const PlanStation& st);

//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
// The schemas.

QJsonObject Prop(const char* type, const QString& description)
{
	QJsonObject o;
	o["type"] = QString::fromLatin1(type);
	o["description"] = description;
	return o;
}

QJsonObject Choice(const QStringList& values, const QString& description)
{
	QJsonObject o = Prop("string", description);
	o["enum"] = QJsonArray::fromStringList(values);
	return o;
}

// The bridge layouts by key, rows first, and what each is.
QStringList BridgeKeys()
{
	QStringList keys;
	for(const QPair<QString, QString>& c : BridgeLayoutChoices())
		keys << (c.first.isEmpty() ? QString("rows") : c.first);
	return keys;
}
QString BridgeHelp()
{
	QStringList text;
	for(const QPair<QString, QString>& c : BridgeLayoutChoices())
		text << (c.first.isEmpty() ? QString("rows") : c.first) + ": " + c.second.toLower();
	return text.join("; ");
}

QJsonObject Tool(const char* name, const QString& description, const QJsonObject& props = QJsonObject(),
				 const QStringList& required = QStringList())
{
	QJsonObject schema;
	schema["type"] = "object";
	schema["properties"] = props;
	if(!required.isEmpty())
		schema["required"] = QJsonArray::fromStringList(required);
	QJsonObject tool;
	tool["name"] = QString::fromLatin1(name);
	tool["description"] = description;
	tool["inputSchema"] = schema;
	return tool;
}

// The rectangle of cells most tools take.
void AddRect(QJsonObject& props)
{
	props["x"] = Prop("integer", "The aft-most cell column (0 is the grid's aft end; x grows towards the fore).");
	props["y"] = Prop("integer", "The starboard-most cell row (0 is the grid's starboard side; y grows towards port). "
						 "Leave it out with centred.");
	props["sizeX"] = Prop("integer", "Cells along x (fore and aft).");
	props["sizeY"] = Prop("integer", "Cells along y (across, port to starboard).");
	props["centred"] = Prop("boolean", "Centre it across the grid (y is worked out). Ships are usually symmetric.");
}

QJsonObject DeckProp(const QString& what = "The deck, from 1 at the bottom.")
{
	return Prop("integer", what);
}

const QStringList kStationTypes = { "helm", "navigator", "command", "engineer", "firecontrol", "sensor", "shield",
									"medic", "transporter", "powerrelay", "gunner" };
const QStringList kBerthKinds = { "crew", "officer", "capt", "passenger", "troop" };

}

QJsonArray PlanToolDefinitions()
{
	QJsonArray tools;
	{
		tools << Tool("get_plan", "What the plan is: its name and kind, the grid and its scale, the decks, every room "
					  "(type, decks, cells, where), and how many doors, ladders, stations, berths and so on. Start here.");
	}
	{
		QJsonObject p;
		p["deck"] = DeckProp();
		p["full"] = Prop("boolean", "The whole grid; otherwise only round what is drawn on the deck.");
		tools << Tool("show_deck", "A map of one deck as text, one character a cell, fore to the right and port at the top, "
					  "with the rooms' letters, and a list of the doors, windows, ladders, stairs, stations and berths on it. "
					  "Use it to see the layout before and after changing it.", p, { "deck" });
	}
	{
		QJsonObject p;
		p["what"] = Choice({ "room_types", "station_types", "berth_kinds", "ship_templates", "building_templates",
							 "ftl_drives", "maneuver_drives", "fire_control", "textures", "hull_styles", "system_volumes", "all" }, "Which list; all of them without it.");
		{
			QJsonObject p;
			p["shape"] = Choice(StyleGuideShapes(), "A kind of building by its look, such as Office_tower or Spire: its decks "
								"and footprint in cells, the game's template closest to it, and how to draw it with the tools.");
			p["style"] = Choice(StyleGuideStyles(), "A visual style, such as Cozy_neon or Brutalist_Neo-brutalist: a palette "
								"as ready set_paint arguments and how to lay it on with paint_hull.");
			tools << Tool("style_guide", "Shapes and styles for buildings (and ideas for ships): call it with neither to "
						  "list them, then with a shape and a style for the numbers, the tool calls and the palette. Use it "
						  "when the player asks for a kind of building or a look in words.", p);
		}
		tools << Tool("design_rules", "What a ship, station, fighter or building needs to work in the game: rooms, "
					  "stations, berths, ways in and round, hull volume and the game's limits. Read it before designing.",
					  QJsonObject());
		tools << Tool("list_choices", "The names the other tools take: room types, station types, berth kinds, ship and "
					  "building templates, FTL drives, hull styles and the ship systems whose volumes can be set.", p);
	}
	{
		QJsonObject p;
		p["kind"] = Choice({ "ship", "building", "fighter" }, "A ship (the default), a building, or a fighter (a small craft; experimental).");
		p["template"] = Prop("string", "A ship template (list_choices ship_templates) or, for a building, a building template. "
							 "It decides the stations, berths and systems the build puts in.");
		p["name"] = Prop("string", "The design's name, as the player sees it in the game (such as 'Kestrel').");
		p["sizeX"] = Prop("integer", "Cells along x (fore and aft), up to 400.");
		p["sizeY"] = Prop("integer", "Cells along y (across), up to 400.");
		p["decks"] = Prop("integer", "How many decks (storeys).");
		p["cellFeet"] = Prop("number", "Feet per cell side (5 for a ship, 2.5 for a fighter).");
		p["deckFeet"] = Prop("number", "Feet from one deck floor to the next (10 for a ship).");
		tools << Tool("new_plan", "Starts a new, empty plan in place of the one open (the designer can undo it). Then draw the "
					  "hull with draw_hull and the rooms with add_room.", p);
	}
	{
		QJsonObject p;
		QStringList styles;
		for(const PlanGenStyle& st : PlanGenStyles())
			styles << QString("%1 %2 (%3)").arg(st.kind, st.key, st.description);
		p["kind"] = Choice({ "building", "ship" }, "What to make.");
		p["style"] = Prop("string", "The style, by kind: " + styles.join("; ") + ". Empty: the kind's first.");
		p["purpose"] = Prop("string", "A building template or a ship template (list_choices); empty: the style's own.");
		p["seed"] = Prop("integer", "The seed: the same seed and settings give the same plan.");
		p["lengthFeet"] = Prop("number", "Length along x in feet; leave out for the style's.");
		p["widthFeet"] = Prop("number", "Width along y in feet; leave out for the style's.");
		p["lengthMeters"] = Prop("number", "Length along x in meters, instead of lengthFeet.");
		p["widthMeters"] = Prop("number", "Width along y in meters, instead of widthFeet.");
		p["decks"] = Prop("integer", "Floors or decks; leave out for the style's.");
		p["towers"] = Prop("integer", "Modern buildings: towers on the base (0 to 3).");
		p["wings"] = Prop("integer", "Courtyard buildings: wings (2 to 4); cruisers: engine pods (0, 2 or 4).");
		p["look"] = Prop("string", "A look from the style guide (style_guide); empty: the style's own. Buildings take their "
						 "paint and shape from it (setbacks, corners, what stands on the roofs), ships their paint and consoles.");
		{
			QStringList keys;
			for(const QPair<QString, QString>& b : BridgeStyles())
				keys << b.first;
			p["console"] = Choice(keys, "Ships: how the stations look (as set_plan's bridgeStyle; hazeron for the game's "
								  "swivel chairs); leave out for those that suit the look, else the style's own.");
		}
		p["bays"] = Choice({ "none", "ground", "fighters", "both" }, "Ships: vehicle bays. ground: a bay on the lowest deck "
						   "with a ramp (bikes, SUVs, APCs); fighters: bays with a door out into space, a pair where they fit; "
						   "leave out for the style's own (the carrier's hangars, the dropship's bay).");
		p["launchers"] = Prop("boolean", "Ships: fighter bays get a space vehicle launcher beside the vehicle spot and a "
							  "recovery runway out of the bay door.");
		p["transporter"] = Prop("boolean", "Ships: a transporter room with its console and pads (default true); false: none.");
		p["sickBay"] = Prop("boolean", "Ships: a sick bay with its medic station (default true); false: none.");
		p["weapons"] = Prop("boolean", "Ships: a weapon bay with fire control and its weapons (default true); false: none.");
		p["screens"] = Prop("string", "Buildings: media screens on the walls, a roof and in the hall: none, few or many (default: few for the "
						"skyscraper, retail and shop styles, none for the others).");
		p["turrets"] = Prop("boolean", "Ships: a few turrets that work in the game, by the ship's size, each with a gunner's station (default: "
				"as weapons); false: turrets are only shapes on the hull.");
		p["size"] = Choice({ "planet", "medium", "biggest" }, "Ships, instead of a length: planet: can be built on the ground; "
				"medium: 200 m; biggest: as big as the game takes (1.6 km, or less by hull volume).");
		p["weaponBays"] = Prop("integer", "Ships: how many weapon bays (0 to 10), each with a fire control station and an "
				"emitter on the hull where the ship hides the least of the sky from it; leave out for the template's number.");
		p["hangar"] = Prop("boolean", "Ships: a hangar several decks high with a door to match, for ships that can be built on a planet "
				"(default: on ships of about 550 ft and more, where one fits).");
		p["ftlDrives"] = Prop("integer", "Ships: how many FTL drives, 0, 1 or 2 (a wormhole drive and a warp drive), each run by its own engineer (default 1).");
		p["bridge"] = Choice(BridgeKeys(), "Ships: the bridge's layout and structure (default rows): " + BridgeHelp()
				+ ". Rows where the bridge is too small; the last five are up to three decks high where the hull has room.");
		p["bridgeTall"] = Prop("boolean", "Ships: true gives a layout for a tall bridge its two or three decks even where the bridge "
				"then has no windows ahead (screens with stars instead); default false: only where it keeps its view.");
		p["ftlDrive"] = Prop("string", "Ships: which FTL drive (list_choices ftl_drives).");
		p["shields"] = Prop("boolean", "Ships: shields and their station (default true); false: none.");
		p["signs"] = Prop("boolean", "Direction signs and deck plans by the lifts, ladders and stairs, and hanging "
				"signs where halls branch (default true); false: none.");
		p["scaleParts"] = Prop("boolean", "With a length or width set: the style is drawn at its own size and scaled to "
				"it, its parts and decks growing with it (default true); false: the parts keep their size and the hull "
				"is stretched round them, which can come out odd.");
		p["tries"] = Prop("integer", "Seeds tried, from 'seed' up (default 6); the best is kept.");
		p["builds"] = Prop("integer", "How many of the best tries are built and checked (default 2, about 10 to 20 s each; 0: none).");
		tools << Tool("generate_plan", "Makes a whole plan from a style, a purpose and a seed, in place of the one open (the "
					  "designer can undo it): hull, corridors, rooms with doors, windows, stairs or ladders, paint. "
					  "Change it afterwards like any plan.", p);
	}
	{
		QJsonObject p;
		p["name"] = Prop("string", "The design's name, as the player sees it in the game (such as 'Kestrel').");
		p["template"] = Prop("string", "Ships: the ship template (list_choices ship_templates). It decides the stations, berths and systems the build puts in.");
		p["ftlDrive"] = Prop("string", "Ships: the FTL drive (list_choices ftl_drives).");
		p["maneuverDrive"] = Choice({ "gravity", "rocket" }, "Ships: the maneuver drive. A gravity drive runs on power; a "
									"rocket drive burns fuel and uses no power.");
		p["hullType"] = Choice({ "none", "atmospheric", "seasurface", "submersible" }, "Ships: the hull type (streamlining). "
				"none (unstreamlined) is the lightest but slow in an atmosphere and corrodes there; atmospheric stands the "
				"air, seasurface the sea too, submersible being under water. Each step makes the hull 10 % heavier.");
		p["station"] = Prop("boolean", "Ships: a space station (built in space, no FTL drive).");
		p["cellFeet"] = Prop("number", "Feet per cell side.");
		p["deckFeet"] = Prop("number", "Feet from one deck floor to the next.");
		p["hullStyle"] = Choice({ "smooth", "angular", "classic" }, "How the hull is shaped round the drawn cells.");
		p["modelHullFrom"] = Choice({ "fit", "parts", "joined", "grid" }, "For a plan whose sharp 3D model is the hull: fit "
									"(the default) uses the model's own faces when it is closed and nothing drawn stands "
									"out of it, else a grid of cubes; parts adds what stands out (hand-drawn hull, rooms "
									"poking out) as hull parts of their own; joined adds it joined to the model in one "
									"surface; grid always rebuilds the model from cubes "
									"(rounds edges a little, works for open models).");
		p["modelFillHollow"] = Prop("boolean", "For a plan whose sharp 3D model is the hull: fill hollow models. For models "
									"made for 3D printing that are hollow inside: keeps only the outside skin and fills "
									"everything inside it solid, so the hull uses the model's own faces instead of the "
									"grid. Inner tubes, cavities and rooms inside the model are lost. Off (the default): "
									"such models use the blockier grid hull.");
		p["smoothing"] = Prop("integer", "How much the hull edges are rounded, 0 to 10.");
		p["slopedDecks"] = Prop("boolean", "The hull slopes between decks of different sizes instead of stepping.");
		p["roofsWalkable"] = Prop("boolean", "Every top of the hull with no deck over it that people can get onto (by a "
								  "hull door, a door out through a ceiling or outdoor stairs) is a walkway they can stand and "
								  "walk on outdoors (true, the default); add_walkway adds more (experimental).");
		p["doorLook"] = Prop("string", "pictures (the default): each door without a texture of its own shows a metal door "
							 "of its kind (through the hull or between rooms, one cell or wider, a round or long hatch), "
							 "all in one texture slot; plain: the old tinted metal.");
		p["autoStations"] = Prop("boolean", "The build puts in the template's stations that are not placed by hand.");
		p["autoBerths"] = Prop("boolean", "The build puts in the template's berths. Off: only the berths placed by hand.");
		p["autoPads"] = Prop("boolean", "Transporter pads for transporters whose room has none placed by hand.");
		p["autoPaths"] = Prop("boolean", "Walk paths through every door, ladder and stairs.");
		p["consoleHolo"] = Prop("boolean", "Integrated desks as holographic panels in their console style: a thin "
				"see-through glowing panel with the style's controls, over an emitter pad, the game's screen in it.");
		p["directionSigns"] = Prop("boolean", "Direction signs by every lift door, ladder and stair: the deck "
				"number and arrows along the shortest walk to the bridge, engineering, sick bay, transporter, hangar, "
				"galley, quarters, lifts, ladders and stairs on that deck, in the console style.");
		p["deckPlans"] = Prop("boolean", "A 'you are here' plan of the deck by every lift door, ladder and stair, turned "
				"so the way the reader faces is up, in the console style.");
		p["holoDisplays"] = Prop("string", "Holographic display planes high on the bridge walls, the fore wall first: "
				"none, few (two a bridge) or many (six). See-through and glowing over an emitter bar, with static "
				"pictures in the console style.");
		p["holoMap"] = Prop("string", "Hologram pads on the bridge floor, where a hook in the game's client can show a "
				"hologram above them: none, nav (the navigator's star map), sensors (the sensor console's) or both. "
				"Without a hook they are glowing pads.");
		p["holoNavPlace"] = Prop("string", "Where the star map's hologram is: floor (standing on its pad), table (the pad "
				"on a table's top, clear of the crew's walk paths) or floating (halfway between floor and ceiling).");
		p["holoSensorPlace"] = Prop("string", "The same for the sensor console's hologram: floor, table or floating.");
		p["volumeGrid"] = Prop("boolean", "Ships: move the hull up to half a meter fore and aft and up and down (never "
				"sideways) to where the game's hull volume, counted on a whole-meter grid, comes out highest.");
		p["ceilingLights"] = Prop("string", "Light fittings on the rooms' ceilings: none, bulbs (round lamps) or strips "
				"(rectangular light strips), a few of them with the game's lights; in lightColour unless a room has its "
				"own (edit_room lightColour).");
		p["lightColour"] = Prop("string", "The ceiling lights' colour, as #rrggbb (a warm white, #fff4e4, if never set).");
		p["lightStrength"] = Prop("number", "How strongly the ceiling lights light, 0.05 to 1 (0.10 if never set): the "
				"game's lights and the fittings' glow get their colour turned down this far.");
		p["lightRoomsDim"] = Prop("boolean", "Rooms with ceiling lights start with their own light dimmed, for the "
				"fittings to light them.");
		{
			QStringList styles;
			for(const InteriorStyle& s : InteriorStyles())
				styles << s.key + " (" + s.help + ")";
			p["interiorStyle"] = Prop("string", "The rooms' look: walls, floors and ceilings in drawn textures, door "
					"pictures to match, and the ceiling lights' colour (unless lightColour is set): an empty string "
					"for none, or " + styles.join("; ") + ". A room may have its own (edit_room interiorStyle), and a "
					"texture from the game's library set for the ship or a room comes first.");
		}
		p["interiorShapes"] = Prop("boolean", "The interior style's room shapes as parts of their own: bevelled or "
				"rounded corners, skirting, pipes, grab handles, ribs, round view screens and light strips, as the "
				"style has them. They cost faces (the build notes count them). A room may say otherwise (edit_room "
				"shapes).");
		p["panelLines"] = Prop("string", "Ships: thin strips a shade darker than the hull just off its skin: none, decks "
				"(round the hull at every deck line) or grid (and across it every 20 ft along its length). They cost "
				"faces, no image memory.");
		p["canopyInside"] = Prop("string", "Under a canopy (a fighter's cockpit): closed keeps the walls up to just under the "
				"pilot's eyes and lines the hull's inside; open opens the walls and lines nothing, so the pilot sees "
				"out all round through the craft.");
		p["pilotEye"] = Prop("number", "The pilot's eyes above the seat, in feet (0.8 to 10; 0 the usual 2.4). Races "
				"differ a lot in height.");
		p["statusDisplays"] = Prop("boolean", "The game's status displays (alert, mission, world map, life support) "
								   "framed on the bridge walls above the desks (true, the default).");
		p["textureCompression"] = Prop("string", "How the design's own texture images are stored, so they take less "
				"of the size limit: auto (the default: full colour, 256 colours near the limit), full (32-bit), 256, "
				"64 or 16 colours (8-bit), grey (8-bit), 2 (two colours, 1-bit). Palette ones take -flat for no "
				"dithering (256-flat). A colour's own textureCompression wins.");
		p["textureMaxSide"] = Prop("integer", "The largest side in pixels of the colours' own images: 256 (the default, "
				"what the game's designer keeps), 512, 1024 or 2048. The game keeps bigger images when the blueprint is "
				"loaded as it is, but its own designer shrinks them to 256 if the palette is changed there.");
		{
			QStringList keys;
			QStringList what;
			for(const QPair<QString, QString>& style : BridgeStyles())
			{
				keys << style.first;
				what << QString("%1: %2").arg(style.first, style.second);
			}
			p["bridgeStyle"] = Choice(keys, "How stations look: the game's swivel chairs, or integrated desks in a "
									  "console style (the desk's shape, colours and controls round the game's screen). "
									  + what.join("; ") + ".");
		}
		p["hullDoorExit"] = Choice({ "auto", "ladder", "none" }, "The way down from the hull doors.");
		p["leaveOut"] = Prop("array", "Ships: stations left out, with what goes with them: shield, firecontrol, transporter. "
							 "An empty list puts them all back.");
		{
			QJsonObject leaveOut = p["leaveOut"].toObject();
			leaveOut["items"] = Choice({ "shield", "firecontrol", "transporter" }, "A station left out.");
			p["leaveOut"] = leaveOut;
		}
		p["statsQuality"] = Prop("integer", "The quality (1 to 255) expected_stats works the numbers out for.");
		p["systemVolumes"] = Prop("object", "Ships: system volumes in cubic meters set by hand, by key (list_choices "
								  "system_volumes); 0 for the template's share. The structure makes up the difference.");
		{
			QJsonObject volumes = p["systemVolumes"].toObject();
			volumes["additionalProperties"] = Prop("number", "Cubic meters for that system, such as {\"fuel\": 120}.");
			p["systemVolumes"] = volumes;
		}
		tools << Tool("set_settings", "Changes settings of the whole plan; only the ones given.", p);
	}
	{
		QJsonObject p;
		p["sizeX"] = Prop("integer", "The grid's new length in cells along x (fore and aft), up to 400. Cells drawn beyond it are lost.");
		p["sizeY"] = Prop("integer", "The grid's new width in cells along y (across), up to 400. Cells drawn beyond it are lost.");
		tools << Tool("resize_grid", "Makes the grid bigger or smaller, keeping what is drawn centred (so cell numbers move: "
					  "look again with show_deck).", p, { "sizeX", "sizeY" });
	}
	{
		QJsonObject p;
		p["below"] = Prop("boolean", "Under the bottom deck (deck numbers move up); on top otherwise.");
		tools << Tool("add_deck", "Adds an empty deck on top of the plan, or below it; draw its hull with draw_hull.", p);
	}
	{
		QJsonObject p;
		p["deck"] = DeckProp();
		tools << Tool("remove_deck", "Takes a deck away, with everything on it.", p, { "deck" });
	}
	{
		QJsonObject p;
		p["deck"] = DeckProp();
		p["times"] = Prop("integer", "How many copies go on top of it (the decks above move up). 1 if left out.");
		p["withRooms"] = Prop("boolean", "Copy its rooms, doors and the rest too (as new rooms); only the hull otherwise.");
		tools << Tool("copy_deck", "Puts copies of a deck straight on top of it.", p, { "deck" });
	}
	{
		QJsonObject p;
		p["deck"] = DeckProp();
		p["toDeck"] = DeckProp("The same on every deck from 'deck' up to this one.");
		AddRect(p);
		p["shape"] = Choice({ "rect", "ellipse", "wedge_fore", "wedge_aft" }, "rect (the default); ellipse; wedge_fore "
							"narrows to a point at the fore end, wedge_aft at the aft end. Slanted edges use half cells.");
		p["erase"] = Prop("boolean", "Take the hull (and any rooms) away there instead.");
		tools << Tool("draw_hull", "Draws the hull outline of a deck: where the inside of the ship is. Rooms can only go on "
					  "hull. The build shapes the real hull round it (skinned and smoothed), so draw the decks' outlines "
					  "as the ship should look from above. add_room draws hull under a room by itself.", p,
					  { "deck", "x", "sizeX", "sizeY" });
	}
	{
		QJsonObject p;
		p["deck"] = DeckProp("The deck it is on: on that deck's floor, outside its hull.");
		AddRect(p);
		p["railings"] = Prop("boolean", "Railings along its open edges (not along walls of the hull). Off by default.");
		p["erase"] = Prop("boolean", "Take walkways away from these cells instead.");
		tools << Tool("add_walkway", "Marks a rectangle of cells on a deck as an outdoor walkway (experimental), where people "
					  "can stand and walk outside the hull: a terrace on the roof of the deck below, a path on the ground "
					  "(a building's deck 1), or a balcony out in the air (it gets a floor of its own). Cells inside the "
					  "hull of that deck are left out. Roofs are walkways by themselves unless roofsWalkable is turned "
					  "off (set_settings). Ships and buildings.", p, { "deck", "x", "sizeX", "sizeY" });
	}
	{
		QStringList kinds;
		QString about;
		for(const PieceKindInfo& k : PieceKinds())
		{
			kinds << k.kind;
			about += QString(" %1 (shapes: %2; styles: %3): %4").arg(k.kind, *k.shapes ? k.shapes : "none",
					*k.styles ? k.styles : "none", k.about);
		}
		QJsonObject p;
		p["kind"] = Choice(kinds, "What to put in.");
		p["deck"] = DeckProp("The deck it stands on: on that deck's floor level, which outside the hull is the roof of the "
							 "deck below (or the ground on deck 1). A thing on top of the highest roof goes on a deck above "
							 "it with nothing drawn (add_deck).");
		p["shape"] = Prop("string", "The kind's shape (see the kind); its first one if left out.");
		p["style"] = Prop("string", "The kind's style (see the kind); its first one if left out.");
		p["x"] = Prop("number", "Cells along the grid (fractions allowed): the point, or the first end or corner (x, y as "
					  "for corners; the middle of cell 3,4 is 3.5,4.5).");
		p["y"] = Prop("number", "Cells across the grid: the point, or the first end or corner.");
		p["x2"] = Prop("number", "The other end or corner, for the kinds with a line (colonnade row, arch, strip) or "
					   "a rectangle (roof, frame).");
		p["y2"] = Prop("number", "The other end or corner.");
		p["size"] = Prop("number", "Cells: the radius of a dome, the foot of a spire, how far across a crystal cluster "
						 "is, the radius of a colonnade ring. A default if left out.");
		p["height"] = Prop("number", "Feet: of a spire, a crystal, a column, to the crown of an arch, the rise of a roof "
						   "or vault, above the ground for a light strip. A default if left out.");
		p["spacing"] = Prop("number", "Cells between columns, between ribs, or the width of an arch in a row.");
		p["thickness"] = Prop("number", "Feet: a column's radius, a rib's or arch's width, a roof's eave, a strip's "
							   "half width, the glass of a dome.");
		p["paint"] = Prop("integer", "The palette entry of the solid parts (columns, ribs, arches, roofs); 0 is the base coat.");
		p["tint"] = Prop("integer", "The palette entry whose colour tints the glass, crystal or light; the piece's own if left out.");
		p["trim"] = Prop("integer", "The parts (engine, turret, fin, vane, block, mast, detail, stack, rotor, panel, tube, hoop, flank, merlons): "
						 "the palette entry of their second material (barrels, bells, bands); dark metal if left out.");
		p["lift"] = Prop("number", "The parts: feet above where it stands (may be negative).");
		p["lean"] = Prop("number", "The parts, in degrees: a turret's guns raised, a fin leaning to its line's left (90: a wing), "
						 "a panel or dish tilted.");
		p["base"] = Choice({ "stand", "roof", "deck", "under" }, "What it stands on: stand as the deck says (the default), roof on top "
						   "of the hull of its deck, deck the level of the deck's floor whatever is under it, under (turrets) hanging "
						   "from the underside of the hull of its deck, to fire at what is below.");
		p["weapon"] = Choice({ "none", "energy", "ballistic", "launcher" }, "Turrets of ships and stations only: the game's own turret, that turns "
						   "and fires (experimental). It rests looking fore whatever x2, y2 say, fires at what is above the "
						   "deck it stands on, and needs a gunner station (added by itself) and a troop berth. Energy needs "
						   "no ammunition. None, the default, is a shape on the hull.");
		p["split"] = Prop("boolean", "Test ships: each solid of the piece (the bands and piers of an arch, the ribs of a dome) "
						  "goes in a hull part of its own, instead of all the solids of one finish in one part.");
		p["door"] = Prop("string", "Arches only: fit the arch to a door of that deck, so that it spans the doorway (its width, "
						 "height and place come from the door; x2, y2, size and a missing height are worked out, and the "
						 "piece keeps what it needs). A door's number (as in the plan's doors list, from 0), or \"nearest\" "
						 "for the door nearest x, y (a point in cells).");
		tools << Tool("add_piece", "Puts a building piece (experimental) on a deck: a glass dome, a spire or crystal "
					  "shards, columns, arches, a roof shape, a glass vault with iron ribs, a light strip, or on a building a "
					  "media screen, which shows the player's own pictures with the OpenShores Linux hook. All but a screen in a room are "
					  "hull parts (the game takes no other part outside the hull), so they block, and count against "
					  "the face budget (a third of it at most; the build thins the pieces, then the hull, to fit). "
					  "Domes, vaults, spires, crystals and strips are translucent or softly lit and never flash. Ships "
					  "and buildings. Take them away with remove_items what=pieces." + about, p, { "kind", "deck", "x", "y" });
	}
	{
		QJsonObject p;
		p["deck"] = DeckProp("The deck of the first end.");
		p["x"] = Prop("integer", "The first end: a grid corner, 0 to the grid's width (corner x is the aft edge of cell x).");
		p["y"] = Prop("integer", "The first end: a grid corner, 0 to the grid's depth (corner y is the starboard edge of cell y).");
		p["toDeck"] = DeckProp("The deck of the other end: the same deck for a straight edge, another for a slope.");
		p["toX"] = Prop("integer", "The other end's grid corner x.");
		p["toY"] = Prop("integer", "The other end's grid corner y.");
		tools << Tool("add_line", "A straight line the hull follows, from grid corner to grid corner. On one deck: the hull's "
					  "side along it is one flat face (a shallow diagonal such as 5 cells along per 1 across, which "
					  "the triangles can only draw as a staircase). Between decks: the hull slopes along it from the "
					  "lower deck's floor to the upper deck's ceiling (a raked bow, a sloped deck over several cells). "
					  "Draw the hull roughly along it first (draw_hull): the drawn hull says which side is inside.", p,
					  { "deck", "x", "y", "toX", "toY" });
	}
	{
		QJsonObject p;
		p["type"] = Prop("string", "The room type (list_choices room_types), such as Bridge, Engine Room, Crew Cabin, Officer Cabin, Hall, Hold.");
		p["label"] = Prop("string", "Its name, unique; 'Type N' if left out.");
		p["deck"] = DeckProp();
		p["toDeck"] = DeckProp("Turbolifts only: the highest deck the lift goes to (the same cells on every deck between).");
		AddRect(p);
		p["replace"] = Prop("boolean", "Take the cells from rooms already there; otherwise overlapping is an error.");
		tools << Tool("add_room", "Adds a room: a rectangle of whole cells on a deck, with hull drawn under it if there was "
					  "none. Rooms that touch share a wall; join them with add_door. For other shapes add a rectangle and "
					  "grow it with extend_room.", p, { "type", "deck", "x", "sizeX", "sizeY" });
	}
	{
		QJsonObject p;
		p["room"] = Prop("string", "The room's name, as add_room gave it or get_plan lists it (such as 'Bridge 1').");
		p["deck"] = DeckProp();
		AddRect(p);
		p["replace"] = Prop("boolean", "Take the cells from rooms already there.");
		tools << Tool("extend_room", "Adds a rectangle of cells to a room (an L shape, a wider end, or the same room on "
					  "another deck for a turbolift).", p, { "room", "deck", "x", "sizeX", "sizeY" });
	}
	{
		QJsonObject p;
		p["room"] = Prop("string", "The room's name, as add_room gave it or get_plan lists it (such as 'Bridge 1').");
		p["label"] = Prop("string", "A new name for the room, unique in the plan.");
		p["type"] = Prop("string", "A new room type (list_choices room_types), such as Crew Cabin or Hold.");
		p["access"] = Prop("array", "Who may be in it: any of officers, crew, passengers, troops (everyone if left out).");
		{
			QJsonObject access = p["access"].toObject();
			access["items"] = Choice({ "officers", "crew", "passengers", "troops" }, "Who may be in the room.");
			p["access"] = access;
		}
		p["lightColour"] = Prop("string", "Its ceiling lights' colour, as #rrggbb, or an empty string for the plan's "
				"(set_settings lightColour).");
		p["shapes"] = Prop("string", "Its room shapes (set_settings interiorShapes): an empty string for the plan's, "
				"on or off.");
		p["bridgeLayout"] = Choice(BridgeKeys(), "Lays the room's crew stations and star map out anew (its usual ones where it "
				"has none), with a structure to match: " + BridgeHelp() + ".");
		p["interiorStyle"] = Prop("string", "Its interior style: an empty string for the plan's (set_settings "
				"interiorStyle), none for the usual look, or one of " + InteriorStyleKeys().join(", ") + ".");
		tools << Tool("edit_room", "Renames a room, or changes its type, who may be in it, its lights' colour or its "
				"interior style.", p, { "room" });
	}
	{
		QJsonObject p;
		p["room"] = Prop("string", "The room's name, as add_room gave it or get_plan lists it (such as 'Bridge 1').");
		tools << Tool("remove_room", "Takes a room away (its cells stay hull) with its doors and what was in it.", p, { "room" });
	}
	{
		QJsonObject p;
		p["from"] = Prop("string", "One room's name, as add_room gave it or get_plan lists it (such as 'Hall 1').");
		p["to"] = Prop("string", "The other room's name, or \"outside\" for a door through the hull (a way in).");
		p["deck"] = DeckProp("The deck, where the rooms meet on more than one.");
		p["width"] = Prop("integer", "Cells wide (1 if left out; 2 or more for a wide door or a vehicle bay door).");
		p["side"] = Choice({ "fore", "aft", "port", "starboard" }, "Which wall of 'from' it goes in, if it matters.");
		p["kind"] = Choice({ "door", "window", "balcony", "open", "shield", "shieldDoor" }, "A door if left out. Between "
						   "two rooms only: a window (nobody walks through) or a balcony (an opening above a low parapet). "
						   "Also through the hull: open (no door, always there, everyone walks through; as wide as the "
						   "wall takes the wall away), shield (the same with a glowing field of light in it, as at a "
						   "docking bay) or shieldDoor (a door that looks like such a field).");
		p["open"] = Prop("boolean", "The door is open when the blueprint is built.");
		p["exit"] = Choice({ "auto", "ladder", "ramp", "none" }, "Hull doors: the way down to the ground (none: a docking door).");
		p["decksUp"] = Prop("integer", "How many decks above its own the door reaches up through (0 for one deck): a tall "
							"door, such as a vehicle bay's. Each of those decks needs an \"Open to Deck Below\" room over "
							"the door's room, and the outside over a hull door's outer side.");
		tools << Tool("add_door", "Puts a door in the wall between two rooms that touch on the same deck, or between a room "
					  "and the outside. It picks the middle of the longest stretch of wall they share.", p, { "from", "to" });
	}
	{
		QJsonObject p;
		p["room"] = Prop("string", "The room's name, as add_room gave it or get_plan lists it (such as 'Bridge 1').");
		p["side"] = Choice({ "fore", "aft", "port", "starboard", "any" }, "Which outer wall; the longest one with any.");
		p["length"] = Prop("integer", "Cells long (2 if left out).");
		p["deck"] = DeckProp("The deck, for a room on more than one.");
		p["style"] = Choice({ "window", "screen" }, "A window if left out. A screen: only the room's wall is cut and the "
							"hull left whole, with a faint glowing pane facing in; from inside the room looks out through "
							"the hull (the game draws it from outside only), from outside nothing shows. Whatever lies "
							"between the wall and the hull can stand in the view.");
		tools << Tool("add_window", "Puts a window in an outer wall of a room (a wall with no room beyond it).", p, { "room" });
	}
	{
		QJsonObject p;
		p["text"] = Prop("string", "The sign's words; '|' starts a new line (lines of at most 18 letters, five lines).");
		p["room"] = Prop("string", "The room it goes in, by its middle; or give deck, x and y instead.");
		p["deck"] = DeckProp("The deck.");
		p["x"] = Prop("integer", "With y: the cell it goes by.");
		p["y"] = Prop("integer", "With x: the cell it goes by.");
		p["face"] = Choice({ "S", "E", "N", "W" }, "Outdoors only (the cell is not in a room): which way the sign looks, S to "
						   "-y, E to +x, N to +y, W to -x. N if left out.");
		tools << Tool("add_label", "Puts a sign with words of its own on the nearest free wall of a room, in the style "
					  "of the direction signs: to name a place, or to point out what to look at on a test ship. Given a "
					  "cell outside every room (deck, x, y: the ground, a roof, a walkway), it stands on a post of its "
					  "own there instead, a hull part a little larger than a wall sign, looking the way 'face' says.", p, { "text" });
	}
	{
		QJsonObject p;
		p["lower"] = Prop("string", "The name of the room on the lower deck (as get_plan lists it).");
		p["deck"] = DeckProp("The lower deck, when the rooms meet on more than one pair of decks (one room drawn on several "
							 "decks joined to itself, say). The lowest pair that fits if left out.");
		p["upper"] = Prop("string", "The name of the room on the deck above it, over the same cells (as get_plan lists it).");
		p["kind"] = Choice({ "ladder", "hatch_ladder", "hatch", "stairs", "ramp" }, "A ladder (the default), a ladder "
						   "through a hatch that opens and closes, a hatch alone, stairs or a ramp (they need a run of "
						   "cells in both rooms).");
		p["x"] = Prop("integer", "Ladders and hatches: the cell, if it matters.");
		p["y"] = Prop("integer", "Ladders and hatches: the cell, if it matters.");
		p["width"] = Prop("integer", "Stairs and ramps: cells across, 1 to 3.");
		tools << Tool("connect_decks", "Joins a room to a room on the deck above, where they overlap.", p, { "lower", "upper" });
	}
	{
		QJsonObject p;
		p["deck"] = DeckProp("The deck of the room it is in.");
		AddRect(p);
		p["through"] = Choice({ "ceiling", "floor" }, "Through the room's ceiling or its floor.");
		p["way"] = Choice({ "none", "ladder", "ramp" }, "How it is climbed (none if left out). A ladder or ramp goes where "
						  "the drop is: from the lower floor up between rooms; from the room's floor up onto the roof "
						  "through a ceiling out of the hull; from the ground up into the room through a floor out of "
						  "the hull. Ramps only for doors out of the hull.");
		p["ladderAt"] = Choice({ "auto", "S", "SE", "E", "NE", "N", "NW", "W", "SW" }, "Where in the opening the ladder "
							   "stands (N port, E fore): an edge's middle or a corner; auto: the side with floor beyond it.");
		p["rampSide"] = Choice({ "auto", "fore", "aft", "port", "starboard" }, "The edge of the opening where a ramp "
							   "meets the deck (the roof, or the room's floor); it runs away from there.");
		p["open"] = Prop("boolean", "Open when the blueprint is built.");
		tools << Tool("add_hatch", "A door in the floor or ceiling of a room over a rectangle of its cells (one door): to "
					  "the room above or below, or, with no room there, out through the hull onto the roof or down to "
					  "the ground. Optionally with a ladder or a ramp.", p, { "deck", "x", "sizeX", "sizeY", "through" });
	}
	{
		QJsonObject p;
		p["deck"] = DeckProp("The deck it starts on (it climbs to the next deck up, or onto the top deck's roof).");
		p["x"] = Prop("integer", "Its first cell, outside the hull of that deck.");
		p["y"] = Prop("integer", "Its first cell, outside the hull of that deck.");
		p["climbs"] = Choice({ "fore", "aft", "port", "starboard" }, "Which way it climbs.");
		p["kind"] = Choice({ "stairs", "ramp" }, "Stairs (the default) or a ramp.");
		p["width"] = Prop("integer", "Cells across, 1 to 3 (more go to the left of the way up).");
		p["slope"] = Choice({ "steep", "normal", "gentle" }, "Steeper is shorter.");
		tools << Tool("add_outdoor_stairs", "Outdoor stairs or a ramp (experimental), over cells with no hull on its deck "
					  "nor the one above: from somewhere people can walk (a building's ground on deck 1, a roof, a "
					  "walkway) or a room's hull door, up to a roof or walkway a deck up, or to a room's hull door "
					  "there (it then is that door's way out, instead of a ramp or ladder). The cell before its first "
					  "and the cell after its last are where it starts and lands; a hull door has to be on the edge "
					  "of the room facing it.", p, { "deck", "x", "y", "climbs" });
	}
	{
		QJsonObject p;
		p["type"] = Choice(kStationTypes, "Which station: helm, navigator and command on the Bridge, engineer in the Engine Room, firecontrol for a weapon bay, and so on (list_choices station_types).");
		p["room"] = Prop("string", "The room it goes in (the helm, navigator and command usually on the Bridge, the "
						 "engineer in the Engine Room).");
		p["count"] = Prop("integer", "How many (1 if left out).");
		p["seat"] = Choice({ "chair", "desk" }, "A swivel chair or an integrated desk; the ship's bridge style if left out.");
		p["module"] = Prop("string", "Fire control: the weapon bay it runs (its number, list_choices fire_control); engineer: "
						 "its FTL drive (its name, list_choices ftl_drives). The plan's own if left out.");
		p["volume"] = Prop("number", "Fire control: its weapon bay's cubic meters; engineer: its FTL drive's. Left out, "
						 "the systemVolumes weaponBay or ftlDrive (each), or the build's share.");
		tools << Tool("add_station", "Places crew stations in a room, against a wall, clear of doors and of each other. Each one "
					  "placed counts towards the template's: the build puts in only the rest (unless autoStations is off).",
					  p, { "type", "room" });
	}
	{
		QJsonObject p;
		p["room"] = Prop("string", "The room it goes in, any room: on a free place near its middle. Or give deck, x and y.");
		p["deck"] = DeckProp("With x and y: the deck, from 1 at the bottom.");
		p["x"] = Prop("number", "Its middle, in cells (fractions allowed), as get_plan counts them.");
		p["y"] = Prop("number", "Its middle, in cells.");
		p["kind"] = Choice({ "nav", "sensors", "damage" }, "What it shows: the star map (nav, if left out), the sensors or the own ship's damage.");
		p["place"] = Choice({ "table", "floor", "floating" }, "On a table (if left out), on the floor, or floating in the air over its pad.");
		p["size"] = Prop("number", "Feet across, 2 to 30 (4 if left out). The hologram is a ball as wide, so the ceiling limits it.");
		p["height"] = Prop("number", "Floating: feet from the pad to the hologram's middle (halfway up to the ceiling if left out). Under a room "
							 "\"Open to Deck Below\" it can go up into the decks above; the pad goes on the lowest deck.");
		tools << Tool("add_hologram", "Places a hologram table or pad. The build's own pads (holoMap) of the same kind are left "
					  "out then. remove_items 'holograms' takes them away.", p, {});
	}
	{
		QJsonObject p;
		p["type"] = Choice({ "firecontrol", "engineer", "turret" }, "A weapon bay (its fire control station), an FTL drive (its engineer "
						   "station), or a turret on the hull: its module is none (a shape), energy, ballistic or launcher (it works in the game).");
		p["number"] = Prop("integer", "Which: the weapon bay's number, or the first, second, ... engineer station placed by "
						 "hand, as get_plan lists them.");
		p["module"] = Prop("string", "The weapon bay's type (its number, list_choices fire_control) or the FTL drive (its name, "
						 "list_choices ftl_drives); 'ship' for the plan's own.");
		p["volume"] = Prop("number", "The module's cubic meters; 0 for the build's share.");
		tools << Tool("edit_station", "Changes the weapon bay or FTL drive that a station placed by hand runs: its type, its "
					  "volume or both.", p, { "type", "number" });
	}
	{
		QJsonObject p;
		p["kind"] = Choice(kBerthKinds, "Whose berth: crew, officer, capt (the captain), passenger or troop.");
		p["room"] = Prop("string", "The room they go in (usually a Crew Cabin, Officer Cabin, Stateroom or Barracks).");
		p["count"] = Prop("integer", "How many (1 if left out).");
		tools << Tool("add_berths", "Places berths (beds) in a room, along the walls and clear of doors. With autoBerths "
					  "on, the build adds the template's other berths too.", p, { "kind", "room" });
	}
	{
		QJsonObject p;
		p["kind"] = Choice({ "spacecraft", "space_vehicle", "ground_vehicle", "launcher", "recovery" }, "spacecraft: a landing spot for a whole "
						   "spaceship (238 ft square), on a deck or on top of the hull; space_vehicle: a space fighter or "
						   "shuttle (12 by 17 m); ground_vehicle: a ground vehicle (6 by 12 m); launcher: a space vehicle "
						   "launcher pad (12 by 17 m) that launches the way it faces, through a door; recovery: a space "
						   "vehicle recovery runway (20 m wide, 500 m long, from its point the way it faces) that brings "
						   "space vehicles aboard onto free space vehicle spots.");
		p["deck"] = DeckProp("The deck. For a landing spot on top of the ship, add an empty deck on top (add_deck) "
							 "and use it: the spot lies on the hull of the deck below.");
		p["room"] = Prop("string", "Vehicles: the room it goes in (a Vehicle Bay, with a wide door to the outside).");
		p["x"] = Prop("integer", "The cell corner its middle is on, if it matters (along x).");
		p["y"] = Prop("integer", "The cell corner its middle is on, if it matters (along y).");
		p["across"] = Prop("boolean", "Vehicles: the long side across the ship (port to starboard) instead of fore and aft.");
		p["facing"] = Choice({ "fore", "port", "aft", "starboard" }, "Vehicles: where the parked vehicle's front points "
							 "(instead of across); launcher: the way it launches; recovery: the way its runway runs. "
							 "Without it: aft, or port when across.");
		tools << Tool("add_parking", "Puts in a parking spot: a landing spot for a spaceship, or a spot for a space or "
					  "ground vehicle in a room. A vehicle bay needs a door to the outside wide enough for it (add_door "
					  "with width).", p, { "kind", "deck" });
	}
	{
		QJsonObject p;
		p["side"] = Choice({ "top", "port", "starboard", "fore", "aft", "bottom" }, "Where on the hull it fires from (top if left out).");
		p["deck"] = DeckProp("The deck (the highest deck with hull there for top, the lowest for bottom, if left out).");
		p["x"] = Prop("integer", "Along x, the cell column (the middle of the hull if left out).");
		p["module"] = Prop("integer", "The bay (a fire control module id, list_choices fire_control); the plan's own if left out. "
						   "An emitter firing for a station placed by hand takes that station's.");
		p["bay"] = Prop("integer", "The weapon bay it fires for: the number of a fire control station placed by hand "
						"(add_station firecontrol says each one's). If left out, the first station without an emitter.");
		tools << Tool("add_weapon", "Puts a weapon emitter on the hull: where a weapon bay fires from. Each one is a weapon "
					  "bay of its own and fires for one fire control station (add_station firecontrol first; each "
					  "station takes one emitter).", p);
	}
	{
		QJsonObject p;
		p["index"] = Prop("integer", "The palette entry to change; a new one is added if left out. 0 is the base coat, "
						  "the colour of everything not painted otherwise.");
		p["name"] = Prop("string", "A name for it (\"Hull grey\", \"Deck wood\"); paint_hull can use it.");
		p["colour"] = Prop("string", "A plain colour as #rrggbb.");
		p["empire"] = Choice({ "none", "primary", "secondary", "tertiary" }, "One of the owner's empire colours instead "
							 "of a plain colour (the game fills it in for whoever builds it).");
		p["texture"] = Prop("string", "One of the game's library textures, by name or number (list_choices textures), or "
							"\"none\" for plain paint.");
		p["wrap"] = Choice({ "face", "facade", "top", "side", "front", "cylinder", "sphere" }, "How the texture is laid on: "
						   "face (each face flat, no stretching, the usual); facade (walls: one repeat a deck high from the "
						   "deck floors, textureFeet along, so window rows and bands match the storeys; flat tops laid on "
						   "from above); projected from the top, side or front; or round the length (cylinder) or a ball "
						   "(sphere).");
		p["procedural"] = Choice(ProcTexKinds(), "A texture made for the design instead of a library one, which "
								 "repeats without a seam: " + ProcTexKinds().join(", ") + ". Its colours: colour (the "
								 "main one), colour2 (joints, frames), colour3 (glass, light); good ones if left out. "
								 "windows, strip_windows and neon_strip are one storey each: use wrap facade.");
		p["colour2"] = Prop("string", "procedural: the second colour as #rrggbb (mortar, seams, window frames, the wall "
							"behind a neon strip).");
		p["colour3"] = Prop("string", "procedural: the third colour as #rrggbb (the glass of windows).");
		p["wear"] = Prop("number", "procedural: 0 clean to 1 grimy (stains, rain streaks); 0.2 if left out.");
		p["density"] = Prop("number", "procedural: more (up to 4) or fewer (down to 0.25) bricks, panels or windows per "
							"repeat; 1 if left out.");
		p["lit"] = Prop("number", "procedural windows: the share of windows lit from inside, 0 to 1 (0 if left out).");
		p["seed"] = Prop("integer", "procedural: a number for a different pattern of the same kind (1 if left out).");
		p["textureFeet"] = Prop("number", "Feet per repeat of the texture (8 if left out).");
		p["textureRotate"] = Prop("number", "Degrees to turn the texture.");
		p["textureHeightFeet"] = Prop("number", "Feet per repeat up the texture when not textureFeet (0: the same; "
									  "the facade wrap: a deck). Not for the sphere wrap.");
		p["textureOffsetX"] = Prop("number", "Feet to move the texture along (0 if left out).");
		p["textureOffsetY"] = Prop("number", "Feet to move the texture up (0 if left out).");
		p["textureCompression"] = Prop("string", "How this colour's own image is stored (not for game textures): full, "
				"256, 64, 16, grey or 2 (colours), palette ones with -flat for no dithering; empty: as the plan's "
				"textureCompression.");
		p["textureMaxSide"] = Prop("integer", "This colour's own image: its largest side in pixels, 256 to 2048; 0 "
				"(or left out): the plan's textureMaxSide.");
		p["textureOnce"] = Prop("boolean", "One repeat up all the faces in this colour (from the lowest; the whole "
								"hull if it is all this colour), so a line in the "
								"texture (neon_strip) runs once along the ship instead of every repeat; textureOffsetY "
								"moves it up or down. A neon_strip line keeps its thickness. Not for the face and "
								"sphere wraps.");
		p["tint"] = Prop("number", "How much of the colour is laid over the texture: 0 the texture as it is, 1 only the colour.");
		p["shine"] = Prop("number", "Specular exponent, 0 (matt) and up; the game suggests up to 1000.");
		p["reflect"] = Prop("number", "Specular intensity, 0 to 1.");
		p["selfLit"] = Prop("number", "0 lit by the world, 1 lit by itself (shows in the dark).");
		p["glow"] = Prop("string", "A glow colour as #rrggbb, or none.");
		p["effect"] = Prop("string", "One of the game's animated surfaces, by name or number: " + EffectNameList() +
						   "; none for no effect.");
		p["effectDensity"] = Prop("number", "How dense the effect is, 0 to 1 (the game's Effect Density); 1 if left out.");
		p["livery"] = Prop("boolean", "Keep this colour's edges sharp where they are drawn (a painted pattern, a stripe); "
						   "costs hull faces.");
		tools << Tool("set_paint", "Adds or changes a paint in the plan's palette: a colour, an empire colour or a library "
					  "texture, with its finish. Then paint_hull puts it on the hull.", p);
	}
	{
		QJsonObject p;
		p["paint"] = Prop("string", "The palette entry: its number or its name (set_paint).");
		p["deck"] = DeckProp("The lowest deck to paint (all of them if left out).");
		p["toDeck"] = DeckProp("The highest deck to paint, from 1 at the bottom (only 'deck' if left out). For every deck "
							   "from 'deck' up, give the top deck's number.");
		p["x"] = Prop("integer", "The aft end of the box, a cell (the whole length if left out).");
		p["sizeX"] = Prop("integer", "The box's length in cells along x, from x towards the fore (to the fore end if left out).");
		p["y"] = Prop("integer", "The starboard side of the box, a cell (the whole beam if left out).");
		p["sizeY"] = Prop("integer", "The box's width in cells along y, from y towards port (to the port side if left out).");
		p["awayFromEdge"] = Prop("integer", "Paint only cells at least this many cells in from the edge of the deck's "
								 "hull: the deck's top, not its sides (teak on the main deck, the sides grey). 0 if left out.");
		tools << Tool("paint_hull", "Paints the hull with one palette entry over a box of cells on a range of decks. The "
					  "outside of the hull takes the paint of the deck and cells it is beside, so a deck range makes a "
					  "band (a waterline, the deck tops), and a box makes a stripe or a turret's colour. Later calls "
					  "paint over earlier ones.", p, { "paint" });
	}
	{
		QJsonObject p;
		p["deck"] = DeckProp("The deck whose paint is copied, from 1 at the bottom.");
		p["toDecks"] = Prop("string", "The decks to paint, from 1: a range as \"6-12\", or several as \"6-11, 14-21\".");
		tools << Tool("copy_paint", "Paints other decks as one deck is painted: each triangle painted on 'deck' in "
					  "anything but the base coat paints the same triangle of the other decks, where that is hull "
					  "(where it is not, it is left out). The base coat is not copied, so what is painted on the other "
					  "decks already stays where 'deck' has only the base coat.", p, { "deck", "toDecks" });
	}
	{
		QJsonObject p;
		p["style"] = Choice(StyleGuideStyles(), "The style (style_guide lists them).");
		p["paint"] = Choice({ "palette", "all", "unpainted" }, "palette: only add the style's palette, the first paint becoming "
							"the base coat (as set_paint would). all: also repaint the whole hull with it. unpainted: also "
							"paint, but only the triangles that still have the base coat (paint 0), so paint drawn by hand "
							"stays. Default palette.");
		tools << Tool("apply_style", "Adds a style's palette (style_guide) to the plan and, with paint all or unpainted, lays "
					  "it on the hull by reading the plan: the base coat everywhere, windows on every deck with rooms, "
					  "bands on the ground deck, the setbacks and every 4th to 6th deck of a tall building (a stripe round "
					  "a ship), accent on a building's outside corners or a ship's bridge and pods, the roof on the "
					  "tops, and thin neon along a building's roofline. A paint the style does not have is skipped.",
					  p, { "style" });
	}
	{
		QJsonObject p;
		p["what"] = Choice({ "doors", "windows", "ladders", "hatches", "lines", "stairs", "stations", "berths", "pads", "holograms", "parking",
						   "weapons", "pieces" }, "What to take away.");
		p["room"] = Prop("string", "Only those in or on the walls of this room.");
		p["deck"] = DeckProp("Only those on this deck, from 1 at the bottom (every deck if left out).");
		p["kind"] = Prop("string", "pieces only: only this kind of piece (dome, spire, ...).");
		tools << Tool("remove_items", "Takes doors, windows, ladders, hatches, straight lines, stairs, stations or berths away.", p, { "what" });
	}
	{
		tools << Tool("check_plan", "Looks for problems before building: rooms nobody can reach from a door to the outside, "
					  "no way in, turbolift shafts that do not line up, too few berths placed by hand, things outside a "
					  "building's site. Build to have the engine's own checks.");
	}
	{
		tools << Tool("get_plan_json", "The whole plan as JSON, the designer's own file format, for detailed changes the "
					  "simple tools cannot make. Prefer the simple tools.");
	}
	{
		QJsonObject p;
		p["plan"] = Prop("object", "The plan, as get_plan_json gives it.");
		tools << Tool("set_plan_json", "Replaces the plan with JSON in the designer's file format.", p, { "plan" });
	}
	return tools;
}

bool IsPlanTool(const QString& name)
{
	static QSet<QString> names;
	if(names.isEmpty())
		for(const QJsonValue& v : PlanToolDefinitions())
			names.insert(v.toObject()["name"].toString());
	return names.contains(name);
}

QString PlanToolsDesignRules()
{
	return
		"What a design needs to work in Shores of Hazeron / OpenShores\n"
		"\n"
		"Every ship\n"
		"- A Bridge room: the helm (and the command and navigator stations) go there. The build puts the template's stations in by itself; place them by hand only to choose where.\n"
		"- An Engine Room: the engineer's station, and the maintenance consoles (service panels), which go only into an engine room, on a stretch of wall with no door or window. A ship without an engine room gets none.\n"
		"- Room types decide the other stations: Sick Bay gets the medic, Transporter Room the transporter, Sensor Room the sensors, Shield Room the shields, Weapon Bay the fire control.\n"
		"- Berths: at least one crew berth for every crew station, or those stations may stay empty. A troop berth for every turret or guard post. A captain berth (for your avatar) and an officer berth on ships that need them. With no berths at all the game says nothing, but no one can live aboard. Cabins (Crew Cabin, Officer Cabin, Stateroom, Barracks) hold the berths.\n"
		"- A way in: at least one hull door. A door above the ground gets a way down (a ramp where one fits, else a ladder); choose \"none\" only for a docking door.\n"
		"- A way round for the crew: they walk and climb ladders and stairs, and never ride a turbo lift. Every deck needs ladders or stairs to the rest of the ship as well as a lift stop, and a room drawn in separate pieces on one deck needs its own way in for each piece. A zero-G shaft needs a ladder in it. The build warns about rooms the crew cannot reach.\n"
		"\n"
		"Hull volume\n"
		"- The build sizes the systems from the hull: power plant, maneuver drive, fuel, armor, shields, sensors, life support and a capacitor big enough for a minute of the idle power. The structure (skeleton) takes the rest.\n"
		"- Every ship gets a cargo hold of at least 2 % of the hull. FTL drives and weapon bays take volume of their own.\n"
		"- System volumes can be set by hand (Ship page; set_settings); the structure makes up the difference.\n"
		"- Small craft without an engineer station keep their power plant and drive under 100 cubic meters, so the game's power warnings stay away.\n"
		"- Expected stats (Build page; expected_stats) show the game's own report for a chosen quality. They are a guide: check the design in the game before building it.\n"
		"\n"
		"Limits the game sets\n"
		"- A blueprint may use at most 120,000,000 bytes (a building 60,000,000) of the game's memory (shipgen inspect shows the use). Hull faces, rooms and big textures count most.\n"
		"- Too big for the ground build size limit: the ship must be built in space.\n"
		"- The hull must be one closed surface. 5,000 faces is the default budget; the engine copes with about 15,000.\n"
		"- The plan grid is at most 400 cells a side (about 610 m at 5 ft cells). A longer ship from import_model or generate_plan gets bigger cells by itself (up to 40 ft; the decks grow past 100 of them).\n"
		"\n"
		"Space stations: built in space, no FTL drive.\n"
		"\n"
		"Fighters (experimental): a Bridge as the cockpit with the pilot's seat, a hull door on its side, and a canopy (windows or ceiling windows that follow the hull). No FTL drive.\n"
		"\n"
		"Buildings\n"
		"- For a kind of building or a look asked for in words (an office tower, a spire, cozy neon), style_guide gives the decks, footprint, template, how to draw it and a palette.\n"
		"- Draw the building's site (an area kind): the game's build plot. Generated parking goes inside it; anything outside it stops the build.\n"
		"- The industry and template decide the stations and volumes. A military weapons base gets a fire control station for every weapon bay; a shield base gets its shields and a shield station.\n"
		"- Parks are ground only; platforms have no rooms and get a build zone.\n";
}

QString PlanToolsGuide()
{
	return
		"Shipgen designer: design Shores of Hazeron ships and buildings. Read design_rules first.\n"
		"The plan is a grid of square cells seen from above, one grid per deck. x runs aft (0) to fore, y starboard (0) "
		"to port, decks are numbered from 1 at the bottom. Rooms are rectangles of whole cells; rooms that touch share a "
		"wall.\n"
		"Usual order: get_plan (or new_plan) -> draw_hull for each deck's outline (or import_model, which draws every deck from a 3D model in the designs folder) -> add_room -> add_door between rooms and "
		"at least one to \"outside\" -> connect_decks (ladders, stairs) -> optionally add_station and add_berths (the "
		"build puts in the template's stations and berths by itself) -> check_plan -> build -> expected_stats -> "
		"save_plan and save_blueprint. Look with show_deck often, and with picture.\n"
		"A ship needs a Bridge for the helm, an Engine Room for the engineer, and cabins for the berths; list_choices "
		"gives the names. Every change can be undone in the designer (and with undo).\n"
		"A deck room needs a way up and down: one room drawn in separate pieces on a deck is joined only where it has "
		"doors, ladders or stairs of its own (connect_decks with deck). The game's crew never ride turbo lifts, so every "
		"deck needs ladders or stairs to the rest of the ship as well as a lift stop.\n"
		"Paint: set_paint adds colours, empire colours and library textures (list_choices textures) to the palette, with "
		"entry 0 the base coat; paint_hull puts one on a box of cells over a range of decks (a waterline band, deck "
		"tops, a stripe); picture view 3d shows it. apply_style paints a whole style (style_guide) on the design in one "
		"step: paint unpainted keeps what is already painted by hand, all repaints everything.\n"
		"The expected stats are only a guide worked out with the game's own code; the game can change, so the player must "
		"always check the design in the game before building it.";
}

namespace
{

//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
// Helpers.

struct Fail
{
	QString	text;
};

int IntArg(const QJsonObject& args, const char* key, int fallback)
{
	const QJsonValue v = args.value(QLatin1String(key));
	if(v.isDouble())
		return int(std::lround(v.toDouble()));
	if(v.isString())
	{
		bool ok = false;
		const int n = v.toString().trimmed().toInt(&ok);
		if(ok)
			return n;
		throw Fail{ QString("%1 has to be a whole number.").arg(key) };
	}
	return fallback;
}

double NumArg(const QJsonObject& args, const char* key, double fallback)
{
	const QJsonValue v = args.value(QLatin1String(key));
	if(v.isDouble())
		return v.toDouble();
	if(v.isString())
	{
		bool ok = false;
		const double n = v.toString().trimmed().toDouble(&ok);
		if(ok)
			return n;
		throw Fail{ QString("%1 has to be a number.").arg(key) };
	}
	return fallback;
}

bool BoolArg(const QJsonObject& args, const char* key, bool fallback)
{
	const QJsonValue v = args.value(QLatin1String(key));
	if(v.isBool())
		return v.toBool();
	if(v.isString())
		return v.toString() == "true" || v.toString() == "1" || v.toString() == "yes";
	if(v.isDouble())
		return v.toDouble() != 0;
	return fallback;
}

QString StrArg(const QJsonObject& args, const char* key, const QString& fallback = QString())
{
	const QJsonValue v = args.value(QLatin1String(key));
	// A number where a name or number is asked for (a texture, a palette
	// entry): smaller models send 34 for "34".
	if(v.isDouble())
		return QString::number(v.toDouble(), 'g', 10);
	return v.isString() ? v.toString().trimmed() : fallback;
}

bool Has(const QJsonObject& args, const char* key)
{
	return args.contains(QLatin1String(key)) && !args.value(QLatin1String(key)).isNull();
}

// A deck argument from 1, as the 0-based deck.
int DeckArg(const TriPlan& plan, const QJsonObject& args, const char* key = "deck")
{
	if(!Has(args, key))
		throw Fail{ QString("%1 is needed.").arg(key) };
	const int deck = IntArg(args, key, 0);
	if(deck < 1 || deck > plan.Decks())
		throw Fail{ QString("There is no deck %1: the plan has decks 1 to %2.").arg(deck).arg(plan.Decks()) };
	return deck - 1;
}

const char* SideName(int k)
{
	switch(k)
	{
	case TRI_S: return "starboard";
	case TRI_E: return "fore";
	case TRI_N: return "port";
	default: return "aft";
	}
}

int SideFromName(const QString& name)
{
	if(name == "fore") return TRI_E;
	if(name == "aft") return TRI_W;
	if(name == "port") return TRI_N;
	if(name == "starboard") return TRI_S;
	return -1;
}

struct CellRect
{
	int	x0 = 0, y0 = 0, x1 = 0, y1 = 0;		// x1, y1 not included.
};

CellRect RectArg(const TriPlan& plan, const QJsonObject& args)
{
	CellRect r;
	const int sx = IntArg(args, "sizeX", 0), sy = IntArg(args, "sizeY", 0);
	if(sx < 1 || sy < 1)
		throw Fail{ "sizeX and sizeY have to be 1 or more." };
	if(!Has(args, "x"))
		throw Fail{ "x is needed." };
	r.x0 = IntArg(args, "x", 0);
	const bool centred = BoolArg(args, "centred", false) || BoolArg(args, "centered", false);
	r.y0 = centred || !Has(args, "y") ? (plan.Depth() - sy) / 2 : IntArg(args, "y", 0);
	r.x1 = r.x0 + sx;
	r.y1 = r.y0 + sy;
	if(r.x0 < 0 || r.y0 < 0 || r.x1 > plan.Width() || r.y1 > plan.Depth())
		throw Fail{ QString("Cells x %1 to %2, y %3 to %4 do not fit on the grid, which is x 0 to %5 and y 0 to %6. "
							"Make it bigger with resize_grid, or pick other cells.")
				.arg(r.x0).arg(r.x1 - 1).arg(r.y0).arg(r.y1 - 1).arg(plan.Width() - 1).arg(plan.Depth() - 1) };
	return r;
}

QString RectText(const CellRect& r)
{
	return QString("x %1-%2, y %3-%4").arg(r.x0).arg(r.x1 - 1).arg(r.y0).arg(r.y1 - 1);
}

QStringList RoomTypes(const TriPlan& plan)
{
	QStringList types = SpacecraftRoomTypes();
	types << "Turbo Lift";
	if(plan.IsBuilding())
	{
		types << "Public Lift";
		for(const QString& t : BuildingRoomTypes())
			if(!types.contains(t, Qt::CaseInsensitive))
				types << t;
	}
	return types;
}

QString RoomTypeArg(const TriPlan& plan, const QString& given)
{
	const QStringList types = RoomTypes(plan);
	for(const QString& t : types)
		if(t.compare(given, Qt::CaseInsensitive) == 0)
			return t;
	// What people (and AIs) tend to call them.
	static const QHash<QString, QString> aliases = {
		{ "engineering", "Engine Room" }, { "engine", "Engine Room" }, { "crew quarters", "Crew Cabin" },
		{ "quarters", "Crew Cabin" }, { "officer quarters", "Officer Cabin" }, { "cargo hold", "Hold" },
		{ "cargo", "Hold" }, { "corridor", "Hall" }, { "hallway", "Hall" }, { "medical", "Sick Bay" },
		{ "medbay", "Sick Bay" }, { "infirmary", "Sick Bay" }, { "mess", "Galley" }, { "kitchen", "Galley" },
		{ "hangar", "Vehicle Bay" }, { "lift", "Turbo Lift" }, { "elevator", "Turbo Lift" },
		{ "turbolift", "Turbo Lift" }, { "captain's quarters", "Stateroom" }, { "cockpit", "Bridge" },
		{ "armory", "Weapon Bay" }, { "sensors", "Sensor Room" }, { "shields", "Shield Room" },
		{ "transporter", "Transporter Room" }, { "troop quarters", "Barracks" } };
	const QString alias = aliases.value(given.toLower());
	if(!alias.isEmpty() && types.contains(alias))
		return alias;
	QStringList matches;
	for(const QString& t : types)
		if(t.contains(given, Qt::CaseInsensitive) || given.contains(t, Qt::CaseInsensitive))
			matches << t;
	throw Fail{ QString("There is no room type \"%1\".%2 list_choices room_types has them all.").arg(given)
			.arg(matches.isEmpty() ? QString() : QString(" Did you mean %1?").arg(matches.join(" or "))) };
}

// A room by its name (any case), or by its type when only one room has it.
int RoomArg(const TriPlan& plan, const QJsonObject& args, const char* key)
{
	const QString name = StrArg(args, key);
	if(name.isEmpty())
		throw Fail{ QString("%1 (a room's name) is needed.").arg(key) };
	for(int i = 0; i < plan.rooms.size(); ++i)
		if(plan.rooms.at(i).label.compare(name, Qt::CaseInsensitive) == 0)
			return i;
	int byType = -1, count = 0;
	for(int i = 0; i < plan.rooms.size(); ++i)
		if(plan.rooms.at(i).type.compare(name, Qt::CaseInsensitive) == 0)
		{
			byType = i;
			++count;
		}
	if(count == 1)
		return byType;
	QStringList labels;
	for(const PlanRoom& r : plan.rooms)
		labels << r.label;
	throw Fail{ QString("There is no room \"%1\". The rooms are: %2.").arg(name)
			.arg(labels.isEmpty() ? QString("none yet") : labels.join(", ")) };
}

QString NewLabel(const TriPlan& plan, const QString& type)
{
	int n = 1;
	auto taken = [&plan](const QString& label) {
		for(const PlanRoom& r : plan.rooms)
			if(r.label.compare(label, Qt::CaseInsensitive) == 0)
				return true;
		return false;
	};
	while(taken(QString("%1 %2").arg(type).arg(n)))
		++n;
	return QString("%1 %2").arg(type).arg(n);
}

// The cells of a room on a deck, whole or in part.
struct RoomExtent
{
	int		cells = 0;			// Whole cells.
	int		tris = 0;
	int		x0 = 1 << 20, y0 = 1 << 20, x1 = -1, y1 = -1;
	bool	Any() const { return tris > 0; }
};

RoomExtent Extent(const TriPlan& plan, int room, int deck)
{
	RoomExtent e;
	for(int cy = 0; cy < plan.Depth(); ++cy)
		for(int cx = 0; cx < plan.Width(); ++cx)
		{
			int n = 0;
			for(int k = 0; k < 4; ++k)
				if(plan.Room(TriRef(deck, cx, cy, k)) == room)
					++n;
			if(!n)
				continue;
			e.tris += n;
			if(n == 4)
				++e.cells;
			e.x0 = qMin(e.x0, cx);
			e.y0 = qMin(e.y0, cy);
			e.x1 = qMax(e.x1, cx);
			e.y1 = qMax(e.y1, cy);
		}
	return e;
}

QList<int> RoomDecks(const TriPlan& plan, int room)
{
	QList<int> decks;
	for(int d = 0; d < plan.Decks(); ++d)
		if(Extent(plan, room, d).Any())
			decks << d;
	return decks;
}

QString RoomName(const TriPlan& plan, int room)
{
	return room >= 0 && room < plan.rooms.size() ? plan.rooms.at(room).label : QString("outside");
}

QPointF CellsOf(const TriPlan& plan, const QPointF& world)
{
	return (world - plan.Corner(0, 0)) / plan.cellFeet;
}

// Takes a room off its triangles and moves the higher room numbers down.
void DeleteRoom(TriPlan& plan, int room)
{
	for(int d = 0; d < plan.Decks(); ++d)
		for(int cy = 0; cy < plan.Depth(); ++cy)
			for(int cx = 0; cx < plan.Width(); ++cx)
				for(int k = 0; k < 4; ++k)
				{
					const TriRef t(d, cx, cy, k);
					const int r = plan.Room(t);
					if(r == room)
						plan.SetRoom(t, -1);
					else if(r > room)
						plan.SetRoom(t, r - 1);
				}
	plan.rooms.removeAt(room);
}

// Puts a room on a rectangle of a deck, with hull under it.
void PaintRoom(TriPlan& plan, int room, int deck, const CellRect& r, bool replace)
{
	if(!replace)
	{
		QMap<int, int> others;
		for(int cy = r.y0; cy < r.y1; ++cy)
			for(int cx = r.x0; cx < r.x1; ++cx)
				for(int k = 0; k < 4; ++k)
				{
					const int o = plan.Room(TriRef(deck, cx, cy, k));
					if(o >= 0 && o != room)
						others[o]++;
				}
		if(!others.isEmpty())
		{
			QStringList names;
			for(QMap<int, int>::const_iterator i = others.cbegin(); i != others.cend(); ++i)
			{
				const RoomExtent e = Extent(plan, i.key(), deck);
				names << QString("%1 (x %2-%3, y %4-%5)").arg(RoomName(plan, i.key())).arg(e.x0).arg(e.x1).arg(e.y0).arg(e.y1);
			}
			throw Fail{ QString("Cells %1 on deck %2 overlap %3. Pick other cells, or pass replace to take them over.")
					.arg(RectText(r)).arg(deck + 1).arg(names.join(", ")) };
		}
	}
	for(int cy = r.y0; cy < r.y1; ++cy)
		for(int cx = r.x0; cx < r.x1; ++cx)
			for(int k = 0; k < 4; ++k)
			{
				const TriRef t(deck, cx, cy, k);
				plan.SetHull(t, true);
				plan.SetRoom(t, room);
			}
}

//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
// Looking.

QString PlanSummary(const TriPlan& plan)
{
	QStringList out;
	const QString kind = plan.IsBuilding() ? "building" : plan.IsFighter() ? "fighter (experimental)"
			: plan.station ? "space station" : "ship";
	out << QString("\"%1\": a %2").arg(plan.name, kind);
	if(plan.IsBuilding())
	{
		const BuildingTemplate* t = FindBuildingTemplate(plan.building.structure);
		out << QString("Building: structure %1, industry %2").arg(plan.building.structure, plan.building.industry)
				+ (t ? QString(" (%1)").arg(t->label) : QString());
	}
	else
	{
		const ShipTemplate* t = FindTemplate(plan.templateKey);
		for(const QPair<QString, QString>& c : HullTypeChoices())
			if(c.first == plan.streamline)
				out << "Hull type: " + c.second;
		out << QString("Template: %1%2   FTL drive: %3   Maneuver drive: %4").arg(plan.templateKey)
				.arg(t ? QString(" (%1)").arg(t->label) : QString()).arg(plan.ftlDrive).arg(plan.maneuverDrive);
	}
	out << QString("Grid: %1 x %2 cells of %3 ft (%4 x %5 ft); x 0-%6 aft to fore, y 0-%7 starboard to port")
			.arg(plan.Width()).arg(plan.Depth()).arg(plan.cellFeet).arg(plan.Width() * plan.cellFeet)
			.arg(plan.Depth() * plan.cellFeet).arg(plan.Width() - 1).arg(plan.Depth() - 1);
	out << QString("Decks: %1, %2 ft apart. Hull style %3.").arg(plan.Decks()).arg(plan.deckFeet).arg(plan.hullStyle);
	if(!plan.interiorStyle.isEmpty())
		out << QString("Interior style %1%2.").arg(plan.interiorStyle, plan.interiorShapes ? " with room shapes" : "");
	for(int d = 0; d < plan.Decks(); ++d)
	{
		int hull = 0, x0 = 1 << 20, y0 = 1 << 20, x1 = -1, y1 = -1;
		for(int cy = 0; cy < plan.Depth(); ++cy)
			for(int cx = 0; cx < plan.Width(); ++cx)
			{
				bool any = false;
				for(int k = 0; k < 4; ++k)
					any = any || plan.Hull(TriRef(d, cx, cy, k));
				if(!any)
					continue;
				++hull;
				x0 = qMin(x0, cx); y0 = qMin(y0, cy); x1 = qMax(x1, cx); y1 = qMax(y1, cy);
			}
		out << (hull ? QString("  deck %1: hull on %2 cells, x %3-%4, y %5-%6").arg(d + 1).arg(hull).arg(x0).arg(x1).arg(y0).arg(y1)
				: QString("  deck %1: no hull drawn").arg(d + 1));
	}
	out << QString("Rooms: %1").arg(plan.rooms.size());
	for(int i = 0; i < plan.rooms.size(); ++i)
	{
		const PlanRoom& r = plan.rooms.at(i);
		QStringList where;
		for(int d = 0; d < plan.Decks(); ++d)
		{
			const RoomExtent e = Extent(plan, i, d);
			if(e.Any())
				where << QString("deck %1: %2 cells, x %3-%4, y %5-%6").arg(d + 1).arg(e.cells).arg(e.x0).arg(e.x1).arg(e.y0).arg(e.y1);
		}
		out << QString("  %1 [%2]: %3%4").arg(r.label, r.type, where.isEmpty() ? QString("no cells drawn") : where.join("; "),
				r.interiorStyle.isEmpty() ? QString() : QString(" (interior style %1)").arg(r.interiorStyle));
	}
	int hullDoors = 0;
	for(const PlanDoor& d : plan.doors)
		if(plan.Room(TriRef(d.deck, d.cx, d.cy, d.side)) < 0 || plan.Room(plan.AcrossCellEdge(d.deck, d.cx, d.cy, d.side)) < 0)
			++hullDoors;
	int weapons = 0;
	for(const PlanEmitter& e : plan.emitters)
		if(e.weapon && !e.marking)
			++weapons;
	out << QString("Doors: %1 (to the outside: %2)   Windows: %3   Ladders: %4   Hatches: %5   Stairs: %6   Parking: %7   "
				   "Weapon emitters: %8").arg(plan.doors.size()).arg(hullDoors).arg(plan.windows.size()).arg(plan.ladders.size())
			.arg(plan.hatches.size()).arg(plan.stairs.size()).arg(plan.parking.size()).arg(weapons);
	for(const PlanArea& a : plan.areas)
		if(a.kind == "walkway" || a.kind == "walkway_railed")
			out << QString("Walkway%1: deck %2, x %3-%4, y %5-%6").arg(a.kind == "walkway_railed" ? " with railings" : "")
					.arg(a.deck + 1).arg(a.cx0).arg(a.cx1 - 1).arg(a.cy0).arg(a.cy1 - 1);
	for(const PlanPiece& pc : plan.pieces)
		out << QString("Piece: %1%2%3 on deck %4 at %5,%6%7%8").arg(pc.kind).arg(pc.shape.isEmpty() ? QString() : ", " + pc.shape)
				.arg(pc.style.isEmpty() ? QString() : ", " + pc.style).arg(pc.deck + 1).arg(pc.x).arg(pc.y)
				.arg(pc.x2 != 0 || pc.y2 != 0 ? QString(" to %1,%2").arg(pc.x2).arg(pc.y2) : QString())
				.arg(pc.skip ? " (left out of the build)" : QString());
	out << QString("Roofs are walkways: %1").arg(plan.roofsWalkable ? "yes, where people get onto them" : "no");
	out << QString("Doors: %1").arg(plan.doorTex == -1 ? "pictures" : plan.doorTex == -2 ? "plain"
			: QString("texture %1").arg(plan.doorTex));
	for(const PlanLine& line : plan.lines)
		out << (line.Slope() ? QString("Slope: corner %1,%2 on deck %3 to corner %4,%5 on deck %6").arg(line.x0).arg(line.y0)
				.arg(line.deck0 + 1).arg(line.x1).arg(line.y1).arg(line.deck1 + 1)
				: QString("Straight edge: deck %1, corner %2,%3 to %4,%5").arg(line.deck0 + 1).arg(line.x0).arg(line.y0)
				.arg(line.x1).arg(line.y1));
	{
		// The palette, and how much of the hull each paint has.
		QVector<int> used(plan.palette.size(), 0);
		for(int d = 0; d < plan.Decks(); ++d)
			for(int cy = 0; cy < plan.Depth(); ++cy)
				for(int cx = 0; cx < plan.Width(); ++cx)
					for(int k = 0; k < 4; ++k)
					{
						const TriRef t(d, cx, cy, k);
						const int i = plan.Hull(t) ? plan.Paint(t) : -1;
						if(i >= 0 && i < used.size())
							++used[i];
					}
		out << "Palette (set_paint, paint_hull):";
		for(int i = 0; i < plan.palette.size(); ++i)
			out << QString("  %1%2: %3; on %4 hull triangles").arg(i)
					.arg(plan.palette.at(i).name.isEmpty() ? QString() : " \"" + plan.palette.at(i).name + "\"")
					.arg(PaintSummary(plan.palette.at(i))).arg(used.at(i));
	}
	QMap<QString, int> st, be;
	for(const PlanStation& s : plan.stations)
		st[s.type]++;
	for(const PlanBerth& b : plan.berths)
		be[b.kind]++;
	QStringList sl, bl;
	for(QMap<QString, int>::const_iterator i = st.cbegin(); i != st.cend(); ++i)
		sl << QString("%1 %2").arg(i.value()).arg(i.key());
	for(QMap<QString, int>::const_iterator i = be.cbegin(); i != be.cend(); ++i)
		bl << QString("%1 %2").arg(i.value()).arg(i.key());
	if(!plan.IsBuilding())
	{
		out << QString("Stations placed by hand: %1; the template's others put in by the build: %2")
				.arg(sl.isEmpty() ? QString("none") : sl.join(", "), plan.autoStations ? "yes" : "no");
		int engineer = 0;
		QStringList runs;
		for(const PlanStation& s : plan.stations)
			if(s.type == "firecontrol")
				runs << QString("weapon bay %1 (deck %2): %3").arg(s.bay).arg(s.deck + 1).arg(StationModuleName(s));
			else if(s.type == "engineer")
				runs << QString("FTL drive %1 (deck %2): %3").arg(++engineer).arg(s.deck + 1).arg(StationModuleName(s));
		if(!runs.isEmpty())
			out << "What they run (edit_station): " + runs.join("; ");
		QStringList holos;
		for(const PlanHolo& h : plan.holos)
			holos << QString("%1 %2 ft %3 (deck %4, %5,%6)").arg(h.Shows()).arg(h.size)
					.arg(h.place == "table" ? "on a table" : h.place == "floating" ? "floating" : "on the floor").arg(h.deck + 1)
					.arg(h.x, 0, 'f', 1).arg(h.y, 0, 'f', 1);
		if(!holos.isEmpty())
			out << "Holograms placed by hand (add_hologram): " + holos.join("; ");
		out << QString("Berths placed by hand: %1; the template's others put in by the build: %2")
				.arg(bl.isEmpty() ? QString("none") : bl.join(", "), plan.autoBerths ? "yes" : "no");
		QStringList vols;
		for(const HandModuleKey& k : HandModuleKeys())
			if(plan.handModules.*k.field)
				vols << QString("%1 %2 m3").arg(k.key).arg(plan.handModules.*k.field);
		for(const PlanStation& st : plan.stations)
			if(st.volume)
				vols << (st.type == "firecontrol" ? QString("weapon bay %1 %2 m3").arg(st.bay).arg(st.volume)
						: QString("FTL drive of the engineer on deck %1 %2 m3").arg(st.deck + 1).arg(st.volume));
		if(!vols.isEmpty())
			out << "System volumes set by hand: " + vols.join(", ");
	}
	out << QString("Expected stats quality: Q%1").arg(plan.statsQuality);
	return out.join("\n");
}

QString DeckMap(const TriPlan& plan, int deck, bool full)
{
	static const char letters[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789";
	auto letter = [](int room) { return room < 62 ? QChar(letters[room]) : QChar('*'); };
	int x0 = 0, y0 = 0, x1 = plan.Width() - 1, y1 = plan.Depth() - 1;
	if(!full)
	{
		int bx0 = 1 << 20, by0 = 1 << 20, bx1 = -1, by1 = -1;
		for(int cy = 0; cy < plan.Depth(); ++cy)
			for(int cx = 0; cx < plan.Width(); ++cx)
				for(int k = 0; k < 4; ++k)
					if(plan.Hull(TriRef(deck, cx, cy, k)))
					{
						bx0 = qMin(bx0, cx); by0 = qMin(by0, cy); bx1 = qMax(bx1, cx); by1 = qMax(by1, cy);
					}
		if(bx1 >= 0)
		{
			x0 = qMax(0, bx0 - 1); y0 = qMax(0, by0 - 1);
			x1 = qMin(plan.Width() - 1, bx1 + 1); y1 = qMin(plan.Depth() - 1, by1 + 1);
		}
	}
	QStringList out;
	out << QString("Deck %1 of %2, cells x %3-%4 and y %5-%6 (grid %7 x %8). Fore is to the right ->, port at the top.")
			.arg(deck + 1).arg(plan.Decks()).arg(x0).arg(x1).arg(y0).arg(y1).arg(plan.Width()).arg(plan.Depth());
	out << "Key: . outside the hull   # hull with no room   + a cell split between rooms or half hull   letters: rooms";
	QString tens = "    ", units = "    ";
	for(int x = x0; x <= x1; ++x)
	{
		tens += x % 10 == 0 ? QString::number((x / 10) % 10) : QString(" ");
		units += QString::number(x % 10);
	}
	out << tens << units;
	QSet<int> seen;
	for(int y = y1; y >= y0; --y)
	{
		QString row = QString("%1 ").arg(y, 3);
		for(int x = x0; x <= x1; ++x)
		{
			int hull = 0;
			int room = -2;
			bool mixed = false;
			for(int k = 0; k < 4; ++k)
			{
				const TriRef t(deck, x, y, k);
				if(plan.Hull(t))
					++hull;
				const int r = plan.Room(t);
				if(room == -2)
					room = r;
				else if(r != room)
					mixed = true;
			}
			if(!hull)
				row += '.';
			else if(mixed || (room >= 0 && hull < 4))
				row += '+';
			else if(room >= 0)
			{
				row += letter(room);
				seen.insert(room);
			}
			else
				row += hull == 4 ? '#' : '+';
		}
		out << row;
	}
	out << "";
	QList<int> rooms = seen.values();
	std::sort(rooms.begin(), rooms.end());
	for(int r = 0; r < plan.rooms.size(); ++r)
		if(!seen.contains(r) && Extent(plan, r, deck).Any())
			rooms << r;
	for(int r : rooms)
	{
		const RoomExtent e = Extent(plan, r, deck);
		out << QString("%1 = %2 [%3]: %4 cells, x %5-%6, y %7-%8").arg(letter(r)).arg(plan.rooms.at(r).label)
				.arg(plan.rooms.at(r).type).arg(e.cells).arg(e.x0).arg(e.x1).arg(e.y0).arg(e.y1);
	}
	QStringList items;
	// Doors and windows, one line for each run of neighbouring cells on one
	// wall: "the fore edge of cells 239,22 to 239,33".
	struct Edge { QString what; int cx, cy; };
	QList<Edge> edges;
	for(const PlanDoor& d : plan.doors)
		if(d.deck == deck)
		{
			const int a = plan.Room(TriRef(d.deck, d.cx, d.cy, d.side));
			const int b = plan.Room(plan.AcrossCellEdge(d.deck, d.cx, d.cy, d.side));
			edges << Edge{ QString("door%1%2: %3 - %4, the %5 edge of cell").arg(d.kind.isEmpty() ? QString() : " (" + d.kind + ")")
					.arg(d.skip ? " (left out)" : "").arg(RoomName(plan, a), RoomName(plan, b)).arg(SideName(d.side))
					+ QString("|%1").arg(d.row), d.cx, d.cy };
		}
	for(const PlanDoor& w : plan.windows)
		if(w.deck == deck)
			edges << Edge{ QString("window: %1, the %2 of cell").arg(RoomName(plan, plan.Room(TriRef(w.deck, w.cx, w.cy, w.side))))
					.arg(w.edge == 0 ? QString("%1 edge").arg(SideName(w.side)) : QString("diagonal")), w.cx, w.cy };
	for(int i = 0; i < edges.size(); )
	{
		int j = i + 1;
		while(j < edges.size() && edges.at(j).what == edges.at(i).what
			  && qAbs(edges.at(j).cx - edges.at(j - 1).cx) + qAbs(edges.at(j).cy - edges.at(j - 1).cy) == 1)
			++j;
		QString what = edges.at(i).what;
		what = what.left(what.lastIndexOf('|') < 0 ? what.size() : what.lastIndexOf('|'));
		if(j - i == 1)
			items << QString("%1 %2,%3").arg(what).arg(edges.at(i).cx).arg(edges.at(i).cy);
		else
			items << QString("%1s %2,%3 to %4,%5 (%6 cells)").arg(what).arg(edges.at(i).cx).arg(edges.at(i).cy)
					.arg(edges.at(j - 1).cx).arg(edges.at(j - 1).cy).arg(j - i);
		i = j;
	}
	for(const PlanLadder& l : plan.ladders)
	{
		if(l.deck == deck)
			items << QString("ladder up to deck %1: cell %2,%3").arg(deck + 2).arg(l.cx).arg(l.cy);
		else if(l.deck + 1 == deck)
			items << QString("ladder down to deck %1: cell %2,%3").arg(deck).arg(l.cx).arg(l.cy);
	}
	for(const PlanHatch& h : plan.hatches)
	{
		bool out = false;
		plan.HatchFits(h.deck, h.cx, h.cy, &out);
		const QString way = h.way.isEmpty() ? QString() : QString(", with a %1").arg(h.way)
				+ (h.way == "ladder" && h.ladderAt >= 0 ? QString(" at spot %1").arg(h.ladderAt) : QString())
				+ (h.way == "ramp" && h.rampSide >= 0 ? QString(" meeting the deck %1").arg(SideName(h.rampSide)) : QString());
		if(h.deck == deck)
			items << QString("hatch in the ceiling%1: cell %2,%3%4").arg(out ? " (out onto the roof)" : "").arg(h.cx).arg(h.cy).arg(way);
		else if(h.deck + 1 == deck)
			items << QString("hatch in the floor%1: cell %2,%3%4").arg(out ? " (out to the ground)" : "").arg(h.cx).arg(h.cy).arg(way);
	}
	for(const PlanStair& s : plan.stairs)
	{
		if(s.deck == deck)
			items << QString("%1 up to %2: from cell %3,%4 climbing %5, %6 cells long, %7 wide").arg(QString(plan.StairOutdoor(s) ? "outdoor " : "") + (s.IsRamp() ? "ramp" : "stairs"))
					.arg(deck + 1 < plan.Decks() ? QString("deck %1").arg(deck + 2) : QString("the roof")).arg(s.cx).arg(s.cy).arg(SideName(s.side)).arg(plan.StairCells(s)).arg(s.width);
		else if(s.deck + 1 == deck)
		{
			int x, y;
			plan.StairCell(s, plan.StairCells(s), x, y);
			items << QString("%1 down to deck %2: landing at cell %3,%4").arg(QString(plan.StairOutdoor(s) ? "outdoor " : "") + (s.IsRamp() ? "ramp" : "stairs")).arg(deck).arg(x).arg(y);
		}
	}
	for(const PlanStation& s : plan.stations)
		if(s.deck == deck)
			items << QString("station %1: at %2,%3 facing %4 deg, in %5").arg(s.type).arg(s.x, 0, 'f', 1).arg(s.y, 0, 'f', 1)
					.arg(s.yaw).arg(RoomName(plan, plan.RoomAtPoint(deck, s.x, s.y)));
	QMap<QString, int> berths;
	for(const PlanBerth& b : plan.berths)
		if(b.deck == deck)
			berths[QString("%1 berths in %2").arg(b.kind, RoomName(plan, plan.RoomAtPoint(deck, b.x, b.y)))]++;
	for(QMap<QString, int>::const_iterator i = berths.cbegin(); i != berths.cend(); ++i)
		items << QString("%1 %2").arg(i.value()).arg(i.key());
	for(const PlanParking& p : plan.parking)
		if(p.deck == deck)
			items << QString("parking (%1): corner of cell %2,%3").arg(p.spacecraft ? "spacecraft" : p.space ? "space vehicle"
					: p.vehicle.isEmpty() ? "ground vehicle" : p.vehicle).arg(p.cx).arg(p.cy);
	for(const PlanEmitter& e : plan.emitters)
		if(e.deck == deck && e.weapon && !e.marking)
			items << QString("weapon emitter: cell %1,%2 (%3 triangle)").arg(e.cx).arg(e.cy).arg(SideName(e.k));
	if(!items.isEmpty())
	{
		out << "";
		out << items;
	}
	return out.join("\n");
}

QString Choices(const TriPlan& plan, const QString& what)
{
	QStringList out;
	const bool all = what.isEmpty() || what == "all";
	if(all || what == "room_types")
		out << "Room types (one per line):\n  " + RoomTypes(plan).join("\n  ");
	if(all || what == "station_types")
		out << "Station types: " + kStationTypes.join(", ");
	if(all || what == "berth_kinds")
		out << "Berth kinds: " + kBerthKinds.join(", ");
	if(all || what == "ship_templates")
	{
		out << "Ship templates:";
		for(const ShipTemplate& t : AllTemplates())
			out << QString("  %1: %2. %3").arg(t.key, t.label, t.description);
	}
	if(all || what == "building_templates")
	{
		out << "Building templates:";
		for(const BuildingTemplate& t : AllBuildingTemplates())
			out << QString("  %1: %2. %3").arg(t.key, t.label, t.description);
	}
	if(all || what == "ftl_drives")
	{
		QStringList d;
		for(const QPair<QString, QString>& c : FtlDriveChoices())
			d << QString("%1 (%2)").arg(c.first, c.second);
		out << "FTL drives: " + d.join(", ");
	}
	if(all || what == "fire_control")
	{
		QStringList f;
		for(const QPair<int, QString>& c : FireControlModules())
			f << QString("%1 (%2)").arg(c.first).arg(c.second);
		out << "Fire control modules (weapon bays): " + f.join(", ");
	}
	if(all || what == "textures")
	{
		QStringList t;
		const int count = AuTextureLibItem::LibraryTextureCount();
		for(int id = 0; id < count; ++id)
		{
			const QString name = AuTextureLibItem::LibraryTextureName(quint16(id));
			if(!name.isEmpty())
				t << QString("%1 %2").arg(id).arg(name);
		}
		out << "Library textures (set_paint texture): " + t.join(", ");
	}
	if(all || what == "maneuver_drives")
		out << "Maneuver drives: gravity (runs on power), rocket (burns fuel, no power)";
	if(all || what == "hull_styles")
		out << "Hull styles: smooth (rounded), angular (flat panels), classic (straight walls, as the game's old designer)";
	if(all || what == "system_volumes")
	{
		QStringList v;
		for(const HandModuleKey& k : HandModuleKeys())
			v << QString("%1 (%2)").arg(k.key, k.label);
		out << "System volumes (cubic meters): " + v.join(", ");
	}
	if(out.isEmpty())
		throw Fail{ QString("There is no list \"%1\".").arg(what) };
	return out.join("\n");
}

//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
// Doors and windows.

// One edge of a cell (a door's or window's place).
struct Edge
{
	int	deck, cx, cy, side;
};

// Edges in straight runs along one wall line.
QList<QList<Edge> > Runs(QList<Edge> edges)
{
	std::sort(edges.begin(), edges.end(), [](const Edge& a, const Edge& b) {
		const bool alongY = a.side == TRI_E || a.side == TRI_W;
		const int la = alongY ? a.cx : a.cy, lb = alongY ? b.cx : b.cy;
		const int pa = alongY ? a.cy : a.cx, pb = alongY ? b.cy : b.cx;
		if(a.deck != b.deck) return a.deck < b.deck;
		if(a.side != b.side) return a.side < b.side;
		if(la != lb) return la < lb;
		return pa < pb;
	});
	QList<QList<Edge> > runs;
	for(const Edge& e : edges)
	{
		if(!runs.isEmpty())
		{
			const Edge& last = runs.last().last();
			const bool alongY = e.side == TRI_E || e.side == TRI_W;
			if(last.deck == e.deck && last.side == e.side && (alongY ? last.cx == e.cx && last.cy + 1 == e.cy
					: last.cy == e.cy && last.cx + 1 == e.cx))
			{
				runs.last() << e;
				continue;
			}
		}
		runs << (QList<Edge>() << e);
	}
	return runs;
}

// The run to use: the longest, and of those the one nearest the middle of the room's wall.
const QList<Edge>* BestRun(const QList<QList<Edge> >& runs)
{
	const QList<Edge>* best = 0;
	for(const QList<Edge>& r : runs)
		if(!best || r.size() > best->size())
			best = &r;
	return best;
}

PlanToolResult AddDoor(TriPlan& plan, const QJsonObject& args)
{
	const int a = RoomArg(plan, args, "from");
	const QString toName = StrArg(args, "to");
	const bool outside = toName.compare("outside", Qt::CaseInsensitive) == 0;
	const int b = outside ? -1 : RoomArg(plan, args, "to");
	if(a == b)
		throw Fail{ "A door joins two different rooms." };
	const int onlyDeck = Has(args, "deck") ? DeckArg(plan, args) : -1;
	const int side = Has(args, "side") ? SideFromName(StrArg(args, "side")) : -1;
	if(Has(args, "side") && side < 0)
		throw Fail{ "side is fore, aft, port or starboard." };
	QString kind = StrArg(args, "kind");
	if(kind == "door")
		kind.clear();
	if(!kind.isEmpty() && kind != "window" && kind != "balcony" && kind != "open" && kind != "shield" && kind != "shieldDoor")
		throw Fail{ "kind is door, window, balcony, open, shield or shieldDoor." };
	if((kind == "window" || kind == "balcony") && outside)
		throw Fail{ "A window or balcony door goes between two rooms; for a window in the hull use add_window." };
	const int width = qMax(1, IntArg(args, "width", 1));
	const QString exit = StrArg(args, "exit");
	if(!exit.isEmpty() && exit != "auto" && exit != "ladder" && exit != "ramp" && exit != "none")
		throw Fail{ "exit is auto, ladder, ramp or none." };

	// Every cell edge with 'a' on one side and 'b' (or no room) on the other.
	// Through the hull, edges that are truly outside are better than ones
	// with hull (but no room) beyond them.
	QList<Edge> open, inHull;
	int already = 0;
	for(int d = 0; d < plan.Decks(); ++d)
	{
		if(onlyDeck >= 0 && d != onlyDeck)
			continue;
		for(int cy = 0; cy < plan.Depth(); ++cy)
			for(int cx = 0; cx < plan.Width(); ++cx)
				for(int k = 0; k < 4; ++k)
				{
					if(side >= 0 && k != side)
						continue;
					const TriRef ta(d, cx, cy, k);
					if(plan.Room(ta) != a)
						continue;
					const TriRef tb = plan.AcrossCellEdge(d, cx, cy, k);
					const int rb = plan.Room(tb);
					if(outside ? rb >= 0 : rb != b)
						continue;
					if(plan.DoorAt(d, cx, cy, k) >= 0)
					{
						++already;
						continue;
					}
					if(outside && plan.Hull(tb))
						inHull << Edge{ d, cx, cy, k };
					else
						open << Edge{ d, cx, cy, k };
				}
	}
	if(outside && open.isEmpty() && !inHull.isEmpty())
		throw Fail{ QString("No wall of %1%2 is on the edge of the hull: there is hull with no room beyond it, so a door "
							"there would open into the inside of the hull. Give the room a wall on the hull's edge "
							"(extend it, or draw_hull with erase), or put the door in a room that has one.")
				.arg(RoomName(plan, a)).arg(side >= 0 ? QString(" on its %1 side").arg(SideName(side)) : QString()) };
	const QList<Edge>& edges = open;
	if(edges.isEmpty())
	{
		if(already)
			throw Fail{ QString("%1 and %2 already have doors on every edge they share.").arg(RoomName(plan, a), RoomName(plan, b)) };
		throw Fail{ outside
				? QString("%1 has no%2 outer wall%3 for a door to the outside: every edge has a room beyond it.")
						.arg(RoomName(plan, a)).arg(side >= 0 ? QString(" ") + SideName(side) : QString())
						.arg(onlyDeck >= 0 ? QString(" on deck %1").arg(onlyDeck + 1) : QString())
				: QString("%1 and %2 do not share a wall%3%4. Rooms need to touch along a cell edge on the same deck; "
						  "use show_deck to see where they are.").arg(RoomName(plan, a), RoomName(plan, b))
						.arg(side >= 0 ? QString(" on the %1 side of %2").arg(SideName(side), RoomName(plan, a)) : QString())
						.arg(onlyDeck >= 0 ? QString(" on deck %1").arg(onlyDeck + 1) : QString()) };
	}
	const QList<QList<Edge> > runs = Runs(edges);
	const QList<Edge>& run = *BestRun(runs);
	const int n = qMin(width, run.size());
	const int start = (run.size() - n) / 2;
	const int row = plan.NewDoorRow();
	const int decksUp = qMax(0, IntArg(args, "decksUp", 0));
	for(int i = start; i < start + n; ++i)
	{
		const Edge& e = run.at(i);
		PlanDoor door;
		door.deck = e.deck;
		door.cx = e.cx;
		door.cy = e.cy;
		door.side = e.side;
		door.row = row;
		door.kind = kind;
		door.open = BoolArg(args, "open", false) && (kind.isEmpty() || kind == "shieldDoor");
		if(outside && !exit.isEmpty())
			door.exit = exit;
		plan.doors << door;
	}
	QString tall;
	if(decksUp > 0)
	{
		// As high as it can reach, at most what was asked.
		const PlanDoor& middle = plan.doors.at(plan.doors.size() - 1 - (n - 1) / 2);
		const int most = plan.DoorDecksUpMost(middle);
		const int up = qMin(decksUp, most);
		for(int i = plan.doors.size() - n; i < plan.doors.size(); ++i)
			plan.doors[i].decksUp = up;
		tall = up == decksUp ? QString(" It reaches up through %1 deck%2 above.").arg(up).arg(up == 1 ? "" : "s")
				: QString(" It can only reach up through %1 deck%2 above: each deck it goes through needs an \"Open to Deck "
						  "Below\" room over the door's room%3.").arg(up).arg(up == 1 ? "" : "s")
						.arg(outside ? ", and the outside over its outer side" : "");
	}
	const Edge& first = run.at(start);
	PlanToolResult res;
	res.changed = true;
	res.deck = first.deck;
	res.text = QString("Put %1%2 %3 between %4 and %5 on deck %6, on the %7 edge of cell%8 %9.")
			.arg(n == 1 ? "a" : QString("a %1 cells wide").arg(n)).arg(kind.isEmpty() ? QString() : " " + kind)
			.arg(kind.isEmpty() ? "door" : "opening").arg(RoomName(plan, a), RoomName(plan, b)).arg(first.deck + 1)
			.arg(SideName(first.side)).arg(n == 1 ? "" : "s")
			.arg(n == 1 ? QString("%1,%2").arg(first.cx).arg(first.cy)
					: QString("%1,%2 to %3,%4").arg(first.cx).arg(first.cy).arg(run.at(start + n - 1).cx).arg(run.at(start + n - 1).cy));
	if(width > n)
		res.text += QString(" The wall they share is only %1 cells long there.").arg(run.size());
	res.text += tall;
	return res;
}

// A sign with words of its own (TriPlan::labels) in a room, by its middle
// cell on the deck, or at a cell given.
PlanToolResult AddLabel(TriPlan& plan, const QJsonObject& args)
{
	const QString text = StrArg(args, "text").trimmed();
	if(text.isEmpty())
		throw Fail{ "text is the sign's words." };
	PlanLabel label;
	label.text = text;
	if(Has(args, "x") && Has(args, "y"))
	{
		label.deck = DeckArg(plan, args);
		label.cx = IntArg(args, "x", 0);
		label.cy = IntArg(args, "y", 0);
	}
	else
	{
		const int room = RoomArg(plan, args, "room");
		const int onlyDeck = Has(args, "deck") ? DeckArg(plan, args) : -1;
		// The room's cell nearest its middle on its first (or the given) deck.
		QList<QPoint> cells;
		int deck = -1;
		for(int d = 0; d < plan.Decks() && deck < 0; ++d)
		{
			if(onlyDeck >= 0 && d != onlyDeck)
				continue;
			for(int cy = 0; cy < plan.Depth(); ++cy)
				for(int cx = 0; cx < plan.Width(); ++cx)
					for(int k = 0; k < 4; ++k)
						if(plan.Room(TriRef(d, cx, cy, k)) == room)
						{
							cells << QPoint(cx, cy);
							deck = d;
							break;
						}
		}
		if(cells.isEmpty())
			throw Fail{ QString("%1 has no cells%2.").arg(RoomName(plan, room)).arg(onlyDeck >= 0 ? " on that deck" : "") };
		QPointF mid(0, 0);
		for(const QPoint& c : cells)
			mid += c;
		mid /= cells.size();
		QPoint best = cells.first();
		for(const QPoint& c : cells)
			if(QPointF::dotProduct(c - mid, c - mid) < QPointF::dotProduct(best - mid, best - mid))
				best = c;
		label.deck = deck;
		label.cx = best.x();
		label.cy = best.y();
	}
	if(Has(args, "face"))
	{
		const int face = QString("SENW").indexOf(StrArg(args, "face").left(1).toUpper());
		if(face < 0)
			throw Fail{ "face is S, E, N or W." };
		label.face = face;
	}
	plan.labels << label;
	PlanToolResult res;
	res.changed = true;
	res.deck = label.deck;
	res.text = QString("Put the sign \"%1\" on deck %2 by cell %3,%4 (on the nearest free wall of its room when built).")
			.arg(text).arg(label.deck + 1).arg(label.cx).arg(label.cy);
	return res;
}

// A building piece (TriPlan::pieces), see pieces.h.
PlanToolResult AddPiece(TriPlan& plan, const QJsonObject& args)
{
	PlanPiece p;
	p.kind = StrArg(args, "kind");
	p.deck = DeckArg(plan, args);
	p.shape = StrArg(args, "shape");
	p.style = StrArg(args, "style");
	p.x = NumArg(args, "x", 0);
	p.y = NumArg(args, "y", 0);
	p.x2 = NumArg(args, "x2", 0);
	p.y2 = NumArg(args, "y2", 0);
	p.size = NumArg(args, "size", 0);
	p.height = NumArg(args, "height", 0);
	p.spacing = NumArg(args, "spacing", 0);
	p.thick = NumArg(args, "thickness", 0);
	p.paint = IntArg(args, "paint", 0);
	p.tint = Has(args, "tint") ? IntArg(args, "tint", -1) : -1;
	p.split = BoolArg(args, "split", false);
	p.weapon = StrArg(args, "weapon");
	if(p.weapon == "none")
		p.weapon.clear();
	if(!p.weapon.isEmpty())
	{
		if(p.weapon != "energy" && p.weapon != "ballistic" && p.weapon != "launcher")
			throw Fail{ "weapon is none, energy, ballistic or launcher." };
		if(p.kind != "turret")
			throw Fail{ "Only a turret has a weapon." };
		if(plan.IsBuilding())
			throw Fail{ "Only a ship's or a station's turrets work; leave weapon out for the shape alone." };
	}
	p.trim = Has(args, "trim") ? IntArg(args, "trim", -1) : -1;
	p.lift = NumArg(args, "lift", 0);
	p.lean = NumArg(args, "lean", 0);
	p.base = StrArg(args, "base");
	if(p.base == "stand")
		p.base.clear();
	if(!p.base.isEmpty() && p.base != "roof" && p.base != "deck" && (p.base != "under" || p.kind != "turret"))
		throw Fail{ "base is stand, roof or deck, or under for a turret." };
	if(p.trim >= plan.palette.size())
		throw Fail{ QString("trim is a palette entry, 0 to %1.").arg(plan.palette.size() - 1) };
	if(p.paint < 0 || p.paint >= plan.palette.size())
		throw Fail{ QString("paint is a palette entry, 0 to %1.").arg(plan.palette.size() - 1) };
	if(Has(args, "door"))
	{
		// An arch over a door (SnapArchToDoor): its ends and height come from the door.
		const QJsonValue dv = args["door"];
		int index = -1;
		if(dv.isDouble())
			index = dv.toInt(-1);
		else if(dv.isString() && dv.toString() != "nearest")
		{
			bool ok = false;
			index = dv.toString().toInt(&ok);
			if(!ok)
				throw Fail{ "door is a door's number or \"nearest\"." };
		}
		else if(!dv.isString() && !dv.isBool())
			throw Fail{ "door is a door's number or \"nearest\"." };
		if(dv.isDouble() && (index < 0 || index >= plan.doors.size()))
			throw Fail{ QString("door is a door's number, 0 to %1.").arg(plan.doors.size() - 1) };
		if(index >= plan.doors.size())
			throw Fail{ QString("door is a door's number, 0 to %1.").arg(plan.doors.size() - 1) };
		QString why;
		if(!SnapArchToDoor(plan, p, p.x, p.y, index, p.height > 0, &why))
			throw Fail{ why + "." };
	}
	if(p.tint >= plan.palette.size())
		throw Fail{ QString("tint is a palette entry, 0 to %1.").arg(plan.palette.size() - 1) };
	const QString why = PieceProblem(plan, p);
	if(!why.isEmpty())
		throw Fail{ why + "." };
	if(p.x < 0 || p.y < 0 || p.x > plan.Width() || p.y > plan.Depth())
		throw Fail{ QString("x and y are cells of the grid (0 to %1, 0 to %2).").arg(plan.Width()).arg(plan.Depth()) };
	const PlanPiece f = PieceFilled(plan, p);
	plan.pieces << f;
	const QString gunners = f.Works() ? AddMissingGunners(plan) : QString();
	PlanToolResult res;
	res.changed = true;
	res.deck = p.deck;
	res.text = QString("A %1%2%3 on deck %4 at %5,%6%7 (%8 faces at full detail; the build thins pieces to fit the face budget).")
			.arg(f.kind).arg(f.shape.isEmpty() ? QString() : ", " + f.shape).arg(f.style.isEmpty() ? QString() : ", " + f.style)
			.arg(f.deck + 1).arg(f.x).arg(f.y).arg(PiecePickOf(f) == PickLine || PiecePickOf(f) == PickRect
					? QString(" to %1,%2").arg(f.x2).arg(f.y2) : QString())
			.arg(MakePiece(plan, f, 0, 2).Count());
	if(!gunners.isEmpty())
		res.text += " " + gunners;
	return res;
}

PlanToolResult AddWindow(TriPlan& plan, const QJsonObject& args)
{
	const int room = RoomArg(plan, args, "room");
	const QString sideName = StrArg(args, "side", "any");
	const int side = SideFromName(sideName);
	if(side < 0 && sideName != "any")
		throw Fail{ "side is fore, aft, port, starboard or any." };
	const int onlyDeck = Has(args, "deck") ? DeckArg(plan, args) : -1;
	const int length = qMax(1, IntArg(args, "length", 2));
	QList<Edge> outer, inHull;
	for(int d = 0; d < plan.Decks(); ++d)
	{
		if(onlyDeck >= 0 && d != onlyDeck)
			continue;
		for(int cy = 0; cy < plan.Depth(); ++cy)
			for(int cx = 0; cx < plan.Width(); ++cx)
				for(int k = 0; k < 4; ++k)
				{
					if(side >= 0 && k != side)
						continue;
					const TriRef t(d, cx, cy, k);
					if(plan.Room(t) != room)
						continue;
					const TriRef across = plan.AcrossCellEdge(d, cx, cy, k);
					if(plan.Room(across) >= 0 || plan.DoorAt(d, cx, cy, k) >= 0 || plan.WindowAt(d, cx, cy, k, 0) >= 0)
						continue;
					(plan.Hull(across) ? inHull : outer) << Edge{ d, cx, cy, k };
				}
	}
	if(outer.isEmpty() && !inHull.isEmpty())
		throw Fail{ QString("No free wall of %1%2 is on the edge of the hull (there is hull with no room beyond it), so a "
							"window there would look into the inside of the hull.").arg(RoomName(plan, room))
				.arg(side >= 0 ? QString(" on its %1 side").arg(SideName(side)) : QString()) };
	const QList<Edge>& edges = outer;
	if(edges.isEmpty())
		throw Fail{ QString("%1 has no free outer wall%2 (a wall with no room beyond it).").arg(RoomName(plan, room))
				.arg(side >= 0 ? QString(" on its %1 side").arg(SideName(side)) : QString()) };
	const QList<QList<Edge> > runs = Runs(edges);
	const QList<Edge>& run = *BestRun(runs);
	const int n = qMin(length, run.size());
	const int start = (run.size() - n) / 2;
	const int row = plan.NewWindowRow();
	for(int i = start; i < start + n; ++i)
	{
		const Edge& e = run.at(i);
		PlanDoor w;
		w.deck = e.deck;
		w.cx = e.cx;
		w.cy = e.cy;
		w.side = e.side;
		w.edge = 0;
		w.row = row;
		if(StrArg(args, "style") == "screen")
			w.style = "screen";
		plan.windows << w;
	}
	const Edge& first = run.at(start);
	PlanToolResult res;
	res.changed = true;
	res.deck = first.deck;
	res.text = QString("Put a %8 %1 cell%2 long in the %3 wall of %4 on deck %5, from cell %6,%7.").arg(n).arg(n == 1 ? "" : "s")
			.arg(SideName(first.side)).arg(RoomName(plan, room)).arg(first.deck + 1).arg(first.cx).arg(first.cy)
			.arg(StrArg(args, "style") == "screen" ? "screen" : "window");
	return res;
}

//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
// Ladders and stairs.

// Whether a cell of a room on a deck has a wall (a neighbour that is not the room) and a door next to it.
bool CellAtWall(const TriPlan& plan, int deck, int cx, int cy, int room)
{
	const int dx[4] = { 0, 1, 0, -1 }, dy[4] = { -1, 0, 1, 0 };
	for(int k = 0; k < 4; ++k)
	{
		const int nx = cx + dx[k], ny = cy + dy[k];
		if(nx < 0 || ny < 0 || nx >= plan.Width() || ny >= plan.Depth() || plan.CellRoom(deck, nx, ny) != room)
			return true;
	}
	return false;
}

bool CellByDoor(const TriPlan& plan, int deck, int cx, int cy)
{
	for(int k = 0; k < 4; ++k)
		if(plan.DoorAt(deck, cx, cy, k) >= 0)
			return true;
	return false;
}

PlanToolResult ConnectDecks(TriPlan& plan, const QJsonObject& args)
{
	const int lower = RoomArg(plan, args, "lower");
	const int upper = RoomArg(plan, args, "upper");
	const QString kind = StrArg(args, "kind", "ladder");
	if(kind != "ladder" && kind != "hatch_ladder" && kind != "hatch" && kind != "stairs" && kind != "ramp")
		throw Fail{ "kind is ladder, hatch_ladder, hatch, stairs or ramp." };
	// The lower deck, if given: needed when the rooms meet on more than one
	// pair of decks (one room drawn on several decks, joined to itself).
	const int onlyDeck = Has(args, "deck") ? DeckArg(plan, args) : -1;
	if(onlyDeck >= 0 && onlyDeck + 1 >= plan.Decks())
		throw Fail{ "deck is the lower deck; there is no deck above it." };
	PlanToolResult res;
	res.changed = true;

	if(kind == "stairs" || kind == "ramp")
	{
		const int width = IntArg(args, "width", 1);
		QString why;
		bool tried = false;
		for(int d = 0; d + 1 < plan.Decks(); ++d)
		{
			if(onlyDeck >= 0 && d != onlyDeck)
				continue;
			// Starts against a wall of the lower room first, so the flight runs along it.
			struct Try { PlanStair st; int score; };
			QList<Try> tries;
			for(int cy = 0; cy < plan.Depth(); ++cy)
				for(int cx = 0; cx < plan.Width(); ++cx)
				{
					if(plan.CellRoom(d, cx, cy) != lower)
						continue;
					for(int k = 0; k < 4; ++k)
					{
						PlanStair st;
						st.deck = d;
						st.cx = cx;
						st.cy = cy;
						st.side = k;
						st.width = width;
						st.kind = kind == "ramp" ? "ramp" : QString();
						int x, y;
						plan.StairCell(st, plan.StairCells(st), x, y);
						if(x < 0 || y < 0 || x >= plan.Width() || y >= plan.Depth() || plan.CellRoom(d + 1, x, y) != upper)
							continue;
						tried = true;
						if(!plan.StairFits(st, &why))
							continue;
						int score = 0;
						for(int i = 0; i < plan.StairCells(st); ++i)
						{
							plan.StairCell(st, i, x, y);
							if(CellAtWall(plan, d, x, y, lower))
								++score;
							if(CellByDoor(plan, d, x, y))
								score -= 3;
						}
						tries << Try{ st, score };
					}
				}
			if(tries.isEmpty())
				continue;
			const Try* best = &tries.first();
			for(const Try& t : tries)
				if(t.score > best->score)
					best = &t;
			plan.stairs << best->st;
			res.deck = d;
			res.text = QString("Put %1 from %2 on deck %3 up to %4: starting at cell %5,%6 and climbing %7 over %8 cells.")
					.arg(kind == "ramp" ? "a ramp" : "stairs").arg(RoomName(plan, lower)).arg(d + 1).arg(RoomName(plan, upper))
					.arg(best->st.cx).arg(best->st.cy).arg(SideName(best->st.side)).arg(plan.StairCells(best->st));
			return res;
		}
		PlanStair probe;
		probe.kind = kind == "ramp" ? "ramp" : QString();
		throw Fail{ QString("No room for %1 from %2 up to %3. A flight needs %4 cells in a row, %5 wide, in %2 with %3 over "
							"them, and one more cell of %3 to land on.%6")
				.arg(kind).arg(RoomName(plan, lower), RoomName(plan, upper)).arg(plan.StairCells(probe)).arg(width)
				.arg(tried && !why.isEmpty() ? " Last reason: " + why : QString()) };
	}

	struct Spot { int deck, cx, cy, score; };
	QList<Spot> spots;
	const bool given = Has(args, "x") && Has(args, "y");
	const int gx = IntArg(args, "x", -1), gy = IntArg(args, "y", -1);
	for(int d = 0; d + 1 < plan.Decks(); ++d)
		for(int cy = 0; cy < plan.Depth(); ++cy)
			for(int cx = 0; cx < plan.Width(); ++cx)
			{
				if(onlyDeck >= 0 && d != onlyDeck)
					continue;
				if(given && (cx != gx || cy != gy))
					continue;
				if(plan.CellRoom(d, cx, cy) != lower || plan.CellRoom(d + 1, cx, cy) != upper)
					continue;
				if(plan.LadderAt(d, cx, cy) >= 0 || plan.HatchAt(d, cx, cy) >= 0 || plan.StairAt(d, cx, cy) >= 0
						|| plan.StairAt(d + 1, cx, cy) >= 0)
					continue;
				int score = 0;
				if(CellAtWall(plan, d, cx, cy, lower)) score += 2;
				if(CellAtWall(plan, d + 1, cx, cy, upper)) score += 1;
				if(CellByDoor(plan, d, cx, cy)) score -= 4;
				if(CellByDoor(plan, d + 1, cx, cy)) score -= 4;
				spots << Spot{ d, cx, cy, score };
			}
	if(spots.isEmpty())
		throw Fail{ given ? QString("Cell %1,%2 is not a whole cell of %3 with a whole cell of %4 over it, or something is "
									"already there.").arg(gx).arg(gy).arg(RoomName(plan, lower), RoomName(plan, upper))
				: QString("%1 and %2 do not overlap: a ladder or hatch needs a whole cell of %1 with a whole cell of %2 "
						  "straight over it, on the next deck up.").arg(RoomName(plan, lower), RoomName(plan, upper)) };
	const Spot* best = &spots.first();
	for(const Spot& s : spots)
		if(s.score > best->score)
			best = &s;
	if(kind != "hatch")
	{
		PlanLadder l;
		l.deck = best->deck;
		l.cx = best->cx;
		l.cy = best->cy;
		plan.ladders << l;
	}
	if(kind != "ladder")
	{
		PlanHatch h;
		h.deck = best->deck;
		h.cx = best->cx;
		h.cy = best->cy;
		h.row = plan.NewHatchRow();
		plan.hatches << h;
	}
	res.deck = best->deck;
	res.text = QString("Put %1 from %2 on deck %3 up to %4 on deck %5, in cell %6,%7.")
			.arg(kind == "ladder" ? "a ladder" : kind == "hatch" ? "a hatch" : "a ladder through a hatch")
			.arg(RoomName(plan, lower)).arg(best->deck + 1).arg(RoomName(plan, upper)).arg(best->deck + 2).arg(best->cx).arg(best->cy);
	return res;
}

//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
// Stations and berths.

// An item's outline in feet, as the designer's Crew page draws it
// (PlanView::ItemOutline): 0 a station and its seat, 1 a berth, 2 a pad.
QPolygonF ItemOutline(const TriPlan& plan, int kind, const QPointF& world, double yawDegrees, const QString& seat, double grow = 0)
{
	double halfAcross = 1.64, behind = 1.97, ahead = 3.61;
	const bool desk = seat == "desk" || (seat.isEmpty() && IsDeskBridgeStyle(plan.StationStyle()));
	if(kind == 0 && desk)
	{
		halfAcross = 2.0;
		behind = 1.2 + 2.0;
		ahead = 3.4;
	}
	else if(kind == 1)
	{
		halfAcross = 1.65;
		behind = ahead = 3.3;
	}
	else if(kind == 2)
		halfAcross = behind = ahead = 1.5;
	halfAcross += grow;
	behind += grow;
	ahead += grow;
	const double a = yawDegrees * M_PI / 180.0;
	const QPointF f(cos(a), sin(a)), side(-sin(a), cos(a));
	QPolygonF out;
	out << world - f * behind - side * halfAcross << world + f * ahead - side * halfAcross
		<< world + f * ahead + side * halfAcross << world - f * behind + side * halfAcross;
	return out;
}

int RoomAtWorld(const TriPlan& plan, int deck, const QPointF& world)
{
	TriRef t;
	if(!plan.TriAt(deck, world, t))
		return -1;
	return plan.Room(t);
}

// The room the whole outline lies in, or -1 (PlanView::OutlineRoom).
int OutlineRoom(const TriPlan& plan, int deck, const QPolygonF& outline)
{
	QList<QPointF> points;
	QPointF mid;
	const QPointF centre = outline.boundingRect().center();
	for(int i = 0; i < outline.size(); ++i)
	{
		const QPointF a = outline.at(i), b = outline.at((i + 1) % outline.size());
		points << a + (centre - a) * 0.02 << (a + b) / 2.0 + (centre - (a + b) / 2.0) * 0.02;
		mid += a;
	}
	points << mid / outline.size();
	int room = -2;
	for(const QPointF& w : points)
	{
		const int r = RoomAtWorld(plan, deck, w);
		if(r < 0 || (room != -2 && r != room))
			return -1;
		room = r;
	}
	return room < 0 ? -1 : room;
}

// What a new item must not touch on a deck: the other items, the ground in
// front of doors, and ladders, hatches and stairs.
QList<QPolygonF> Occupied(const TriPlan& plan, int deck)
{
	QList<QPolygonF> out;
	for(const PlanStation& s : plan.stations)
		if(s.deck == deck && !s.skip)
			out << ItemOutline(plan, 0, plan.CellPointToWorld(s.x, s.y), s.yaw, s.seat);
	for(const PlanBerth& b : plan.berths)
		if(b.deck == deck && !b.skip)
			out << ItemOutline(plan, 1, plan.CellPointToWorld(b.x, b.y), b.yaw, QString());
	for(const PlanPad& p : plan.pads)
		if(p.deck == deck && !p.skip)
			out << ItemOutline(plan, 2, plan.CellPointToWorld(p.x, p.y), 0, QString());
	for(const PlanHolo& h : plan.holos)
		if(h.deck == deck && !h.skip)
		{
			const QPointF c = plan.CellPointToWorld(h.x, h.y), r(h.size / 2, h.size / 2);
			out << QPolygonF(QRectF(c - r, c + r));
		}
	auto cell = [&plan](int cx, int cy) {
		return QPolygonF(QRectF(plan.Corner(cx, cy), plan.Corner(cx + 1, cy + 1)).normalized());
	};
	for(const PlanDoor& d : plan.doors)
		if(d.deck == deck)
		{
			QPointF a, b;
			plan.EdgeEnds(TriRef(d.deck, d.cx, d.cy, d.side), 0, a, b);
			const QPointF m = (a + b) / 2.0;
			const double r = qMax(3.5, plan.cellFeet * 0.75);
			out << QPolygonF(QRectF(m - QPointF(r, r), m + QPointF(r, r)));
		}
	for(const PlanLadder& l : plan.ladders)
		if(l.deck == deck || l.deck + 1 == deck)
			out << cell(l.cx, l.cy);
	for(const PlanHatch& h : plan.hatches)
		if(h.deck == deck || h.deck + 1 == deck)
			out << cell(h.cx, h.cy);
	for(const PlanStair& s : plan.stairs)
		if(s.deck == deck || s.deck + 1 == deck)
			for(int lane = 0; lane < qMax(1, s.width); ++lane)
				for(int i = 0; i <= plan.StairCells(s); ++i)
				{
					int x, y;
					plan.StairCell(s, i, x, y, lane);
					out << cell(x, y);
				}
	return out;
}

struct Placed
{
	int		deck;
	QPointF	cells;
	double	yaw;
};

// Finds a free spot for an item in a room: against a wall, clear of the rest.
bool FindSpot(const TriPlan& plan, int room, int kind, const QString& stationType, const QString& seat, Placed& out)
{
	const QList<int> decks = RoomDecks(plan, room);
	const double step = qBound(0.5, plan.cellFeet / 4.0, 1.0);
	bool found = false;
	double bestScore = -1e9;
	for(int deck : decks)
	{
		const RoomExtent e = Extent(plan, room, deck);
		const QList<QPolygonF> occupied = Occupied(plan, deck);
		const QPointF lo = plan.Corner(e.x0, e.y0), hi = plan.Corner(e.x1 + 1, e.y1 + 1);
		const QPointF centre = (lo + hi) / 2.0;
		double s = step;
		while(((hi.x() - lo.x()) / s) * ((hi.y() - lo.y()) / s) > 40000)
			s *= 2;
		for(double wy = lo.y() + s / 2; wy < hi.y(); wy += s)
			for(double wx = lo.x() + s / 2; wx < hi.x(); wx += s)
				for(int yi = 0; yi < 4; ++yi)
				{
					const double yaw = yi * 90.0;
					const QPointF at(wx, wy);
					const QPolygonF outline = ItemOutline(plan, kind, at, yaw, seat);
					if(OutlineRoom(plan, deck, outline) != room)
						continue;
					const QPolygonF clear = ItemOutline(plan, kind, at, yaw, seat, 0.75);
					bool hit = false;
					for(const QPolygonF& o : occupied)
						if(clear.intersects(o))
						{
							hit = true;
							break;
						}
					if(hit)
						continue;
					const double a = yaw * M_PI / 180.0;
					const QPointF f(cos(a), sin(a)), side(-sin(a), cos(a));
					auto wall = [&](const QPointF& p) { return RoomAtWorld(plan, deck, p) != room; };
					double score = 0;
					if(kind == 0)
					{
						const bool desk = seat == "desk" || (seat.isEmpty() && IsDeskBridgeStyle(plan.StationStyle()));
						if(stationType != "command" && wall(at + f * ((desk ? 3.4 : 3.61) + 1.0)))
							score += 2;
						if((stationType == "helm" || stationType == "navigator" || stationType == "command") && yi == 0)
							score += 1.5;
					}
					else
					{
						if(wall(at + side * (1.65 + 1.0)) || wall(at - side * (1.65 + 1.0)))
							score += 2;
						if(wall(at - f * (3.3 + 1.0)) || wall(at + f * (3.3 + 1.0)))
							score += 1;
					}
					// Stations nearer the middle of the room, berths tidily in its corners.
					const QPointF off = at - centre;
					const double dist = sqrt(QPointF::dotProduct(off, off));
					score += kind == 0 ? -dist * 0.01 : dist * 0.005;
					if(!found || score > bestScore + 1e-9)
					{
						found = true;
						bestScore = score;
						out.deck = deck;
						out.cells = CellsOf(plan, at);
						out.yaw = yaw;
					}
				}
	}
	return found;
}

// The module argument of a fire control or engineer station: a commodity id or
// an FTL drive's name; 0 for the plan's own.
int StationModuleArg(const QJsonObject& args, const QString& type)
{
	const QString m = StrArg(args, "module");
	if(m.isEmpty() || m == "ship" || m == "0")
		return 0;
	bool number = false;
	const int id = m.toInt(&number);
	if(type == "firecontrol")
	{
		for(const QPair<int, QString>& c : FireControlModules())
			if((number && c.first == id) || c.second.compare(m, Qt::CaseInsensitive) == 0)
				return c.first;
		throw Fail{ QString("There is no weapon bay module \"%1\"; list_choices fire_control has them.").arg(m) };
	}
	if(type == "engineer")
	{
		for(const QPair<QString, QString>& c : FtlDriveChoices())
		{
			const int drive = int(FtlDriveModule(c.first));
			if(drive != int(CID_Invalid) && ((number && drive == id) || c.first == m.toLower()
					|| c.second.compare(m, Qt::CaseInsensitive) == 0))
				return drive;
		}
		throw Fail{ QString("There is no FTL drive module \"%1\"; list_choices ftl_drives has them.").arg(m) };
	}
	throw Fail{ "Only firecontrol and engineer stations have a module to choose." };
}

// What such a station runs, in words.
QString StationModuleName(const PlanStation& st)
{
	if(st.type == "firecontrol")
		for(const QPair<int, QString>& c : FireControlModules())
			if(c.first == st.module)
				return c.second;
	if(st.type == "engineer")
		for(const QPair<QString, QString>& c : FtlDriveChoices())
			if(st.module > 0 && int(FtlDriveModule(c.first)) == st.module)
				return c.second;
	return "the plan's own";
}

}

// A gunner's station for every working turret that has none: in a room for
// arms or troops first, then the engine room and the bridge, the nearest of
// those to the turret.
QString AddMissingGunners(TriPlan& plan)
{
	if(plan.IsBuilding())
		return QString();
	int have = 0, added = 0;
	for(const PlanStation& st : plan.stations)
		have += st.type == "gunner" && !st.skip ? 1 : 0;
	QStringList where;
	for(int i = 0, n = 0; i < plan.pieces.size(); ++i)
	{
		const PlanPiece p = plan.pieces.at(i);
		if(!p.Works() || p.skip || n++ < have)
			continue;
		QList<QPair<double, int> > rooms;
		for(int r = 0; r < plan.rooms.size(); ++r)
		{
			const QString type = plan.rooms.at(r).type;
			const QList<int> decks = RoomDecks(plan, r);
			if(decks.isEmpty() || IsZeroGRoomType(type) || IsOpenToDeckBelowType(type))
				continue;
			static const QStringList order = { "Gunnery", "Weapon Bay", "Armory", "Bridge", "Barracks", "Engine Room" };
			static const QStringList never = { "Hall", "Corridor", "Turbolift", "Head", "Airlock", "Transporter Room", "Sick Bay" };
			if(never.contains(type))
				continue;
			const int rank = order.contains(type) ? order.indexOf(type) : order.size() + (type.contains("Cabin") || type.contains("Stateroom")
					|| type.contains("Quarters") ? 1 : 0);
			const RoomExtent e = Extent(plan, r, decks.first());
			const double away = QLineF(QPointF((e.x0 + e.x1) / 2.0, (e.y0 + e.y1) / 2.0), QPointF(p.x, p.y)).length()
					+ qAbs(decks.first() - p.deck) * 4;
			rooms << qMakePair(rank * 1e5 + away, r);
		}
		std::sort(rooms.begin(), rooms.end());
		for(const QPair<double, int>& r : rooms)
		{
			Placed at;
			if(!FindSpot(plan, r.second, 0, "gunner", "desk", at))
				continue;
			PlanStation st;
			st.deck = at.deck;
			st.x = qRound(at.cells.x() * 16) / 16.0;
			st.y = qRound(at.cells.y() * 16) / 16.0;
			st.yaw = at.yaw;
			st.type = "gunner";
			st.seat = "desk";
			plan.stations << st;
			++added;
			where << QString("%1 (deck %2)").arg(RoomName(plan, r.second)).arg(at.deck + 1);
			break;
		}
	}
	return added ? QString("Added %1 gunner station%2 in %3.").arg(added).arg(added == 1 ? "" : "s").arg(where.join(", ")) : QString();
}

QString SetTurretWeapon(TriPlan& plan, int piece, const QString& weapon)
{
	if(piece < 0 || piece >= plan.pieces.size() || plan.pieces.at(piece).kind != "turret")
		return QString();
	plan.pieces[piece].weapon = weapon;
	int turrets = 0, gunners = 0, last = -1;
	for(const PlanPiece& p : plan.pieces)
		turrets += p.Works() && !p.skip ? 1 : 0;
	for(int i = 0; i < plan.stations.size(); ++i)
		if(plan.stations.at(i).type == "gunner" && !plan.stations.at(i).skip)
		{
			++gunners;
			last = i;
		}
	if(gunners > turrets && weapon.isEmpty())
	{
		plan.stations.removeAt(last);
		return "One gunner station was taken out.";
	}
	return AddMissingGunners(plan);
}

namespace {

PlanToolResult EditStation(TriPlan& plan, const QJsonObject& args)
{
	const QString type = StrArg(args, "type");
	if(type == "turret")
	{
		const QString weapon = StrArg(args, "module");
		if(weapon != "none" && weapon != "energy" && weapon != "ballistic" && weapon != "launcher")
			throw Fail{ "A turret's module is none, energy, ballistic or launcher." };
		if(plan.IsBuilding())
			throw Fail{ "Only a ship's or a station's turrets work." };
		int n = 0;
		for(int i = 0; i < plan.pieces.size(); ++i)
			if(plan.pieces.at(i).kind == "turret" && ++n == IntArg(args, "number", 0))
			{
				PlanToolResult res;
				res.changed = true;
				res.deck = plan.pieces.at(i).deck;
				res.text = QString("Turret %1 (deck %2): %3. ").arg(n).arg(res.deck + 1).arg(weapon == "none" ? "a shape only" : weapon)
						+ SetTurretWeapon(plan, i, weapon == "none" ? QString() : weapon);
				return res;
			}
		throw Fail{ QString("There are %1 turrets.").arg(n) };
	}
	if(type != "firecontrol" && type != "engineer")
		throw Fail{ "type is firecontrol or engineer." };
	const int number = IntArg(args, "number", 0);
	if(!Has(args, "module") && !Has(args, "volume"))
		throw Fail{ "Give a module, a volume or both." };
	int engineer = 0;
	for(PlanStation& st : plan.stations)
	{
		if(st.type != type || (type == "firecontrol" ? st.bay : ++engineer) != number)
			continue;
		if(Has(args, "module"))
			st.module = StationModuleArg(args, type);
		if(Has(args, "volume"))
			st.volume = quint32(qBound(0.0, args.value("volume").toDouble(), 1e7));
		PlanToolResult res;
		res.changed = true;
		res.deck = st.deck;
		res.text = QString("%1 %2 (deck %3): %4%5.").arg(type == "firecontrol" ? "Weapon bay" : "FTL drive").arg(number)
				.arg(st.deck + 1).arg(StationModuleName(st), st.volume ? QString(", %1 m3").arg(st.volume) : QString());
		return res;
	}
	throw Fail{ QString("No %1 station placed by hand has number %2. Those the build puts in itself follow the plan's "
						"fireControlModule and ftlDrive (set_settings); place one with add_station to give it its own.").arg(type).arg(number) };
}

PlanToolResult AddStations(TriPlan& plan, const QJsonObject& args)
{
	if(plan.IsBuilding())
		throw Fail{ "Buildings have no crew stations." };
	const QString type = StrArg(args, "type");
	if(!kStationTypes.contains(type))
		throw Fail{ QString("type is one of %1.").arg(kStationTypes.join(", ")) };
	const int room = RoomArg(plan, args, "room");
	const int count = qBound(1, IntArg(args, "count", 1), 50);
	const QString seat = StrArg(args, "seat");
	if(!seat.isEmpty() && seat != "chair" && seat != "desk")
		throw Fail{ "seat is chair or desk." };
	const int module = StationModuleArg(args, type);
	int placed = 0;
	QStringList where;
	PlanToolResult res;
	for(int i = 0; i < count; ++i)
	{
		Placed p;
		if(!FindSpot(plan, room, 0, type, seat, p))
			break;
		PlanStation st;
		st.deck = p.deck;
		st.x = qRound(p.cells.x() * 16) / 16.0;
		st.y = qRound(p.cells.y() * 16) / 16.0;
		st.yaw = p.yaw;
		st.type = type;
		st.seat = seat;
		st.module = type == "firecontrol" || type == "engineer" ? module : 0;
		st.bay = type == "firecontrol" ? plan.NextWeaponBay() : 0;
		if(type == "firecontrol" || type == "engineer")
			st.volume = quint32(qBound(0.0, Has(args, "volume") ? args.value("volume").toDouble() : 0.0, 1e7));
		plan.stations << st;
		++placed;
		res.deck = p.deck;
		where << QString("%1,%2 facing %3%4").arg(st.x).arg(st.y).arg(p.yaw == 0 ? "fore" : p.yaw == 90 ? "port" : p.yaw == 180 ? "aft" : "starboard")
				.arg(st.bay > 0 ? QString(", weapon bay %1").arg(st.bay) : QString());
	}
	if(!placed)
		throw Fail{ QString("There is no free spot for a %1 station in %2: a station and its seat need about 4 by 6 ft of "
							"floor clear of doors, ladders and other items. Make the room bigger.").arg(type, RoomName(plan, room)) };
	res.changed = true;
	res.text = QString("Placed %1 %2 station%3 in %4 (deck %5): %6.").arg(placed).arg(type).arg(placed == 1 ? "" : "s")
			.arg(RoomName(plan, room)).arg(res.deck + 1).arg(where.join("; "));
	if(placed < count)
		res.text += QString(" Only %1 of the %2 fit.").arg(placed).arg(count);
	return res;
}

PlanToolResult AddHologram(TriPlan& plan, const QJsonObject& args)
{
	PlanHolo h;
	h.kind = Has(args, "kind") ? StrArg(args, "kind") : QString("nav");
	h.place = Has(args, "place") ? StrArg(args, "place") : QString("table");
	h.size = Has(args, "size") ? args.value("size").toDouble() : 4.0;
	if(h.kind != "nav" && h.kind != "sensors" && h.kind != "damage")
		throw Fail{ "kind is nav (the star map), sensors or damage." };
	if(h.place != "table" && h.place != "floor" && h.place != "floating")
		throw Fail{ "place is table, floor or floating." };
	h.height = Has(args, "height") ? args.value("height").toDouble() : 0.0;
	if(h.height < 0 || h.height > 95 || (h.height > 0 && h.place != "floating"))
		throw Fail{ "height is for a floating hologram: its middle over the pad, up to 95 feet." };
	if(h.size < TriPlan::kHoloLeastFeet || h.size > 30)
		throw Fail{ "size is 2 to 30 feet." };
	auto square = [&](const QPointF& c, double grow) {
		const QPointF r(h.size / 2 + grow, h.size / 2 + grow);
		return QPolygonF(QRectF(c - r, c + r));
	};
	auto tooBig = [&](int deck, double x = -1, double y = -1) {
		const double most = plan.HoloMostFeet(deck, h.place, x, y);
		return most + 1e-6 < h.size ? QString("The ceiling of deck %1 leaves room for a hologram of %2 ft at most %3.").arg(deck + 1)
				.arg(floor(qMax(0.0, most) * 10) / 10).arg(h.place == "table" ? "on a table" : h.place == "floating" ? "floating" : "on the floor") : QString();
	};
	int room = -1;
	if(Has(args, "x") && Has(args, "y"))
	{
		if(!Has(args, "deck"))
			throw Fail{ "Give the deck with x and y, or a room." };
		h.deck = IntArg(args, "deck", 1) - 1;
		if(h.deck < 0 || h.deck >= plan.Decks())
			throw Fail{ "There is no such deck." };
		h.x = args.value("x").toDouble();
		h.y = args.value("y").toDouble();
		room = OutlineRoom(plan, h.deck, square(plan.CellPointToWorld(h.x, h.y), 0));
		if(room < 0)
			throw Fail{ "It has to stand on the floor of one room; that place is not." };
		const QString why = tooBig(h.deck, h.x, h.y);
		if(!why.isEmpty())
			throw Fail{ why };
	}
	else
	{
		room = RoomArg(plan, args, "room");
		double best = 1e30;
		QString why;
		for(int deck : RoomDecks(plan, room))
		{
			const QString big = tooBig(deck);
			if(!big.isEmpty())
			{
				why = big;
				continue;
			}
			const RoomExtent e = Extent(plan, room, deck);
			const QList<QPolygonF> occupied = Occupied(plan, deck);
			const QPointF lo = plan.Corner(e.x0, e.y0), hi = plan.Corner(e.x1 + 1, e.y1 + 1), centre = (lo + hi) / 2.0;
			double s = 1;
			while(((hi.x() - lo.x()) / s) * ((hi.y() - lo.y()) / s) > 40000)
				s *= 2;
			for(double wy = lo.y() + s / 2; wy < hi.y(); wy += s)
				for(double wx = lo.x() + s / 2; wx < hi.x(); wx += s)
				{
					const QPointF at(wx, wy);
					const double dist = std::hypot(wx - centre.x(), wy - centre.y());
					if(dist >= best || OutlineRoom(plan, deck, square(at, 1.5)) != room)
						continue;
					const QPolygonF clear = square(at, 1.5);
					bool hit = false;
					for(const QPolygonF& o : occupied)
						hit = hit || clear.intersects(o);
					if(hit)
						continue;
					best = dist;
					h.deck = deck;
					h.x = CellsOf(plan, at).x();
					h.y = CellsOf(plan, at).y();
				}
		}
		if(best > 1e29)
			throw Fail{ !why.isEmpty() ? why : QString("There is no free place of %1 ft in %2 with a way round it. Make it smaller or the room bigger.")
					.arg(h.size).arg(RoomName(plan, room)) };
	}
	plan.holos << h;
	PlanToolResult res;
	res.changed = true;
	res.deck = h.deck;
	res.text = QString("Placed a %1 hologram, %2 ft, %3, in %4 (deck %5) at %6,%7.").arg(h.Shows()).arg(h.size)
			.arg(h.place == "table" ? QString("on a table") : h.place == "floating" ? QString("floating, its middle %1 ft over its pad").arg(plan.HoloLiftFeet(h, h.size), 0, 'f', 1) : QString("on the floor"))
			.arg(RoomName(plan, room)).arg(h.deck + 1).arg(h.x, 0, 'f', 2).arg(h.y, 0, 'f', 2);
	return res;
}

PlanToolResult AddBerths(TriPlan& plan, const QJsonObject& args)
{
	if(plan.IsBuilding())
		throw Fail{ "Buildings have no berths." };
	const QString kind = StrArg(args, "kind");
	if(!kBerthKinds.contains(kind))
		throw Fail{ QString("kind is one of %1.").arg(kBerthKinds.join(", ")) };
	const int room = RoomArg(plan, args, "room");
	const int count = qBound(1, IntArg(args, "count", 1), 200);
	int placed = 0;
	PlanToolResult res;
	for(int i = 0; i < count; ++i)
	{
		Placed p;
		if(!FindSpot(plan, room, 1, QString(), QString(), p))
			break;
		PlanBerth b;
		b.deck = p.deck;
		b.x = qRound(p.cells.x() * 16) / 16.0;
		b.y = qRound(p.cells.y() * 16) / 16.0;
		b.yaw = p.yaw;
		b.kind = kind;
		plan.berths << b;
		++placed;
		res.deck = p.deck;
	}
	if(!placed)
		throw Fail{ QString("There is no free spot for a berth in %1: a berth needs about 3.5 by 7 ft of floor clear of "
							"doors, ladders and other items. Make the room bigger.").arg(RoomName(plan, room)) };
	res.changed = true;
	res.text = QString("Placed %1 %2 berth%3 in %4.").arg(placed).arg(kind).arg(placed == 1 ? "" : "s").arg(RoomName(plan, room));
	if(placed < count)
		res.text += QString(" Only %1 of the %2 fit; make the room bigger or use another room for the rest.").arg(placed).arg(count);
	if(plan.autoBerths)
		res.text += " The build still adds the template's other berths (autoBerths is on).";
	return res;
}

// A colour from "#rrggbb" (or a name Qt knows).
QColor ColourArg(const QJsonObject& args, const char* key)
{
	const QColor c(StrArg(args, key));
	if(!c.isValid())
		throw Fail{ QString("%1 is a colour as #rrggbb.").arg(key) };
	return c;
}

// A palette entry by number or name.
int PaintArg(const TriPlan& plan, const QJsonObject& args)
{
	const QJsonValue v = args.value("paint");
	if(v.isDouble())
	{
		const int i = v.toInt();
		if(i < 0 || i >= plan.palette.size())
			throw Fail{ QString("There is no paint %1; the palette has %2 (0 to %3).").arg(i).arg(plan.palette.size()).arg(plan.palette.size() - 1) };
		return i;
	}
	const QString name = v.toString().trimmed();
	bool number = false;
	const int i = name.toInt(&number);
	if(number && i >= 0 && i < plan.palette.size())
		return i;
	for(int k = 0; k < plan.palette.size(); ++k)
		if(plan.palette.at(k).name.compare(name, Qt::CaseInsensitive) == 0)
			return k;
	QStringList names;
	for(int k = 0; k < plan.palette.size(); ++k)
		names << QString("%1 %2").arg(k).arg(plan.palette.at(k).name.isEmpty() ? plan.palette.at(k).colour.name() : plan.palette.at(k).name);
	throw Fail{ QString("There is no paint \"%1\". The palette: %2.").arg(name, names.join(", ")) };
}

// The surface effects by name, for set_paint.
QString EffectNameList()
{
	QStringList names;
	for(int e = 1; e < EFF_Count; ++e)
		names << SurfaceEffectName(SURFACE_EFFECT(e));
	return names.join(", ");
}

// A surface effect from its name (any case, spaces optional) or number.
int EffectArg(const QString& text)
{
	bool isNumber = false;
	const int n = text.toInt(&isNumber);
	if(isNumber && n >= 0 && n < EFF_Count)
		return n;
	const QString want = text.simplified().remove(' ').toLower();
	if(want == "none" || want == "noeffect" || want.isEmpty())
		return 0;
	for(int e = 1; e < EFF_Count; ++e)
		if(SurfaceEffectName(SURFACE_EFFECT(e)).remove(' ').toLower() == want)
			return e;
	throw Fail{ QString("There is no effect \"%1\". The effects: %2.").arg(text, EffectNameList()) };
}

QString PaintSummary(const PlanPaint& p)
{
	QStringList what;
	what << (p.theme >= 0 ? QString("empire colour %1").arg(p.theme == 0 ? "primary" : p.theme == 1 ? "secondary" : "tertiary")
						  : p.colour.name());
	if(p.texLib >= 0)
		what << QString("texture %1 %2 (%3, %4 ft, tint %5)").arg(p.texLib).arg(AuTextureLibItem::LibraryTextureName(quint16(p.texLib)))
				.arg(p.wrap).arg(p.texFeet).arg(p.tint);
	else if(IsProcTexSpec(p.texFile))
		what << QString("procedural texture %1 (%2, %3 ft, tint %4)").arg(p.texFile.mid(5)).arg(p.wrap).arg(p.texFeet).arg(p.tint);
	if(p.HasTexture() && (p.texHeightFeet > 0 || p.texOffsetX != 0 || p.texOffsetY != 0 || p.texOnce))
		what << QString("repeat %1 ft high, moved %2, %3 ft%4").arg(p.texHeightFeet > 0 ? QString::number(p.texHeightFeet) : QString("as wide"))
				.arg(p.texOffsetX).arg(p.texOffsetY).arg(p.texOnce ? ", once up its faces" : "");
	if(!p.texCompression.isEmpty() && p.texLib < 0 && !p.texFile.isEmpty())
		what << "stored as " + TexCompressionLabel(p.texCompression);
	if(p.texMaxSide > 0 && p.texLib < 0 && !p.texFile.isEmpty())
		what << QString("at most %1 px a side").arg(p.texMaxSide);
	else if(!p.texFile.isEmpty())
		what << "texture file " + p.texFile;
	if(p.shine > 0 || p.reflect > 0)
		what << QString("shine %1, reflect %2").arg(p.shine).arg(p.reflect);
	if(p.selfLit > 0)
		what << QString("self-lit %1").arg(p.selfLit);
	if(p.HasGlow())
		what << "glow " + p.glow.name();
	if(p.effect > 0 && p.effect < EFF_Count)
		what << QString("effect %1%2").arg(SurfaceEffectName(SURFACE_EFFECT(p.effect)))
				.arg(p.effectDensity < 1.f ? QString(" at density %1").arg(p.effectDensity) : QString());
	if(p.livery)
		what << "livery";
	return what.join(", ");
}

PlanToolResult SetPaint(TriPlan& plan, const QJsonObject& args)
{
	int index = Has(args, "index") ? IntArg(args, "index", 0) : -1;
	if(index >= plan.palette.size() || index < -1)
		throw Fail{ QString("There is no paint %1; leave index out to add one.").arg(index) };
	if(index < 0 && plan.palette.size() >= 255)
		throw Fail{ "The palette is full (255 paints)." };
	PlanPaint p = index >= 0 ? plan.palette.at(index) : PlanPaint();
	if(Has(args, "name"))
		p.name = StrArg(args, "name");
	if(Has(args, "colour"))
	{
		p.colour = ColourArg(args, "colour");
		p.theme = -1;
	}
	if(Has(args, "empire"))
	{
		const QString e = StrArg(args, "empire");
		p.theme = e == "primary" ? 0 : e == "secondary" ? 1 : e == "tertiary" ? 2 : -1;
		if(p.theme < 0 && e != "none")
			throw Fail{ "empire is none, primary, secondary or tertiary." };
	}
	if(Has(args, "texture"))
	{
		const QString t = StrArg(args, "texture").trimmed();
		if(t.compare("none", Qt::CaseInsensitive) == 0 || t.isEmpty())
		{
			p.texLib = -1;
			p.texFile.clear();
		}
		else
		{
			const int count = AuTextureLibItem::LibraryTextureCount();
			bool number = false;
			int id = t.toInt(&number);
			if(!number)
			{
				id = -1;
				for(int k = 0; k < count && id < 0; ++k)
					if(AuTextureLibItem::LibraryTextureName(quint16(k)).compare(t, Qt::CaseInsensitive) == 0)
						id = k;
				QStringList matches;
				for(int k = 0; k < count && id < 0; ++k)
					if(AuTextureLibItem::LibraryTextureName(quint16(k)).contains(t, Qt::CaseInsensitive))
						matches << QString("%1 %2").arg(k).arg(AuTextureLibItem::LibraryTextureName(quint16(k)));
				if(id < 0 && matches.size() == 1)
					id = matches.first().section(' ', 0, 0).toInt();
				else if(id < 0)
					throw Fail{ matches.isEmpty() ? QString("There is no library texture \"%1\" (list_choices textures).").arg(t)
							: QString("\"%1\" could be: %2.").arg(t, matches.join(", ")) };
			}
			if(id < 0 || id >= count || AuTextureLibItem::LibraryTextureName(quint16(id)).isEmpty())
				throw Fail{ QString("There is no library texture %1 (list_choices textures).").arg(t) };
			p.texLib = id;
			p.texFile.clear();
		}
	}
	if(Has(args, "procedural"))
	{
		const QString kind = StrArg(args, "procedural");
		ProcTex tex;
		if(!DefaultProcTex(kind, tex))
			throw Fail{ QString("There is no procedural texture \"%1\"; there are %2.").arg(kind, ProcTexKinds().join(", ")) };
		if(Has(args, "colour"))
			tex.colour = ColourArg(args, "colour");
		if(Has(args, "colour2"))
			tex.colour2 = ColourArg(args, "colour2");
		if(Has(args, "colour3"))
			tex.colour3 = ColourArg(args, "colour3");
		tex.wear = qBound(0.0, NumArg(args, "wear", .2), 1.0);
		tex.density = qBound(.25, NumArg(args, "density", 1), 4.0);
		tex.lit = qBound(0.0, NumArg(args, "lit", 0), 1.0);
		tex.seed = IntArg(args, "seed", 1);
		p.texLib = -1;
		p.texFile = ProcTexSpec(tex);
		if(!Has(args, "tint"))
			p.tint = 0;		// The colours are in the texture.
		if(!Has(args, "wrap") && (kind == "windows" || kind == "strip_windows" || kind == "neon_strip"))
			p.wrap = "facade";
	}
	if(Has(args, "wrap"))
	{
		const QString w = StrArg(args, "wrap");
		if(!QStringList({ "face", "facade", "top", "side", "front", "cylinder", "sphere" }).contains(w))
			throw Fail{ "wrap is face, facade, top, side, front, cylinder or sphere." };
		p.wrap = w;
	}
	if(Has(args, "textureFeet"))
		p.texFeet = qBound(0.1, NumArg(args, "textureFeet", 8), 1000.0);
	if(Has(args, "textureRotate"))
		p.texRotate = NumArg(args, "textureRotate", 0);
	if(Has(args, "textureHeightFeet"))
	{
		const double h = NumArg(args, "textureHeightFeet", 0);
		p.texHeightFeet = h > 0 ? qBound(0.25, h, 10000.0) : 0.0;
	}
	if(Has(args, "textureOffsetX"))
		p.texOffsetX = qBound(-10000.0, NumArg(args, "textureOffsetX", 0), 10000.0);
	if(Has(args, "textureOffsetY"))
		p.texOffsetY = qBound(-10000.0, NumArg(args, "textureOffsetY", 0), 10000.0);
	if(Has(args, "textureOnce"))
		p.texOnce = BoolArg(args, "textureOnce", false);
	if(Has(args, "textureCompression"))
	{
		const QString c = StrArg(args, "textureCompression");
		if(!c.isEmpty() && !IsTexCompressionKey(c))
			throw Fail{ QString("textureCompression must be empty or one of %1 (palette ones with -flat).")
					.arg(TexCompressionKeys().join(", ")) };
		p.texCompression = c;
	}
	if(Has(args, "textureMaxSide"))
	{
		const int side = int(NumArg(args, "textureMaxSide", 0));
		p.texMaxSide = side > 0 ? TextureSideLimit(side) : 0;
	}
	if(Has(args, "tint"))
		p.tint = float(qBound(0.0, NumArg(args, "tint", 0), 1.0));
	if(Has(args, "shine"))
		p.shine = float(qBound(0.0, NumArg(args, "shine", 0), 1000.0));
	if(Has(args, "reflect"))
		p.reflect = float(qBound(0.0, NumArg(args, "reflect", 0), 1.0));
	if(Has(args, "selfLit"))
		p.selfLit = float(qBound(0.0, NumArg(args, "selfLit", 0), 1.0));
	if(Has(args, "glow"))
		p.glow = StrArg(args, "glow") == "none" ? QColor() : ColourArg(args, "glow");
	if(Has(args, "effect"))
		p.effect = EffectArg(StrArg(args, "effect"));
	if(Has(args, "effectDensity"))
		p.effectDensity = float(qBound(0.0, NumArg(args, "effectDensity", 1), 1.0));
	if(Has(args, "livery"))
		p.livery = BoolArg(args, "livery", false);
	if(index < 0)
	{
		plan.palette << p;
		index = plan.palette.size() - 1;
	}
	else
		plan.palette[index] = p;
	PlanToolResult res;
	res.changed = true;
	res.hullChanged = true;
	res.text = QString("Paint %1%2: %3.").arg(index).arg(p.name.isEmpty() ? QString() : " \"" + p.name + "\"").arg(PaintSummary(p));
	if(index == 0)
		res.text += " This is the base coat: everything not painted otherwise.";
	else
		res.text += QString(" Put it on with paint_hull (paint %1).").arg(index);
	return res;
}

PlanToolResult PaintHull(TriPlan& plan, const QJsonObject& args)
{
	const int paint = PaintArg(plan, args);
	int d0 = 0, d1 = plan.Decks() - 1;
	if(Has(args, "deck"))
	{
		d0 = DeckArg(plan, args);
		if(StrArg(args, "toDeck") == "top")
			d1 = plan.Decks() - 1;
		else if(Has(args, "toDeck"))
		{
			QJsonObject a;
			a["deck"] = args.value("toDeck");
			d1 = DeckArg(plan, a);
		}
		else
			d1 = d0;
	}
	if(d1 < d0)
		std::swap(d0, d1);
	const int x0 = qMax(0, IntArg(args, "x", 0)), y0 = qMax(0, IntArg(args, "y", 0));
	const int x1 = qMin(plan.Width() - 1, Has(args, "sizeX") ? x0 + IntArg(args, "sizeX", 1) - 1 : plan.Width() - 1);
	const int y1 = qMin(plan.Depth() - 1, Has(args, "sizeY") ? y0 + IntArg(args, "sizeY", 1) - 1 : plan.Depth() - 1);
	const int away = qMax(0, IntArg(args, "awayFromEdge", 0));
	// A cell all hull, with only such cells within 'away' of it.
	auto wholeHull = [&plan](int d, int cx, int cy) {
		if(cx < 0 || cy < 0 || cx >= plan.Width() || cy >= plan.Depth())
			return false;
		for(int k = 0; k < 4; ++k)
			if(!plan.Hull(TriRef(d, cx, cy, k)))
				return false;
		return true;
	};
	auto inFromEdge = [&](int d, int cx, int cy) {
		for(int dy = -away; dy <= away; ++dy)
			for(int dx = -away; dx <= away; ++dx)
				if(!wholeHull(d, cx + dx, cy + dy))
					return false;
		return true;
	};
	int painted = 0;
	for(int d = d0; d <= d1; ++d)
		for(int cy = y0; cy <= y1; ++cy)
			for(int cx = x0; cx <= x1; ++cx)
			{
				if(away > 0 && !inFromEdge(d, cx, cy))
					continue;
				for(int k = 0; k < 4; ++k)
				{
					const TriRef t(d, cx, cy, k);
					if(!plan.Hull(t) || plan.Paint(t) == paint)
						continue;
					plan.SetPaint(t, paint);
					++painted;
				}
			}
	if(!painted)
		throw Fail{ QString("There is no hull there to paint, or it is that paint already (decks %1-%2, x %3-%4, y %5-%6).")
				.arg(d0 + 1).arg(d1 + 1).arg(x0).arg(x1).arg(y0).arg(y1) };
	PlanToolResult res;
	res.changed = true;
	res.hullChanged = true;
	res.deck = d0;
	res.text = QString("Painted %1 hull triangles with paint %2 (%3) on decks %4-%5, x %6-%7, y %8-%9. The paint shows "
					   "on the shaped hull (picture view 3d).").arg(painted).arg(paint).arg(PaintSummary(plan.palette.at(paint)))
			.arg(d0 + 1).arg(d1 + 1).arg(x0).arg(x1).arg(y0).arg(y1);
	return res;
}

PlanToolResult AddParking(TriPlan& plan, const QJsonObject& args)
{
	const QString kind = StrArg(args, "kind");
	if(kind != "spacecraft" && kind != "space_vehicle" && kind != "ground_vehicle" && kind != "launcher" && kind != "recovery")
		throw Fail{ "kind is spacecraft, space_vehicle, ground_vehicle, launcher or recovery." };
	const int deck = DeckArg(plan, args);
	PlanParking spot;
	spot.deck = deck;
	spot.spacecraft = kind == "spacecraft";
	spot.space = kind == "space_vehicle";
	spot.launcher = kind == "launcher";
	spot.recovery = kind == "recovery";
	spot.across = BoolArg(args, "across", false);
	if(Has(args, "facing") && !spot.spacecraft)
	{
		const int facing = ParkingFacingFromName(StrArg(args, "facing"));
		if(facing < 0)
			throw Fail{ "facing is fore, port, aft or starboard." };
		SetParkingFacing(spot, facing);
	}
	const bool given = Has(args, "x") && Has(args, "y");
	int room = -1;
	if(!spot.spacecraft)
		room = RoomArg(plan, args, "room");
	// The corners to try, nearest the middle of what it should be on first.
	QPointF aim;
	if(spot.spacecraft)
	{
		// Over the hull of this deck and the one below.
		double sx = 0, sy = 0;
		int n = 0;
		for(int d = qMax(0, deck - 1); d <= deck; ++d)
			for(int cy = 0; cy < plan.Depth(); ++cy)
				for(int cx = 0; cx < plan.Width(); ++cx)
					if(plan.Hull(TriRef(d, cx, cy, 0)))
					{
						sx += cx + .5;
						sy += cy + .5;
						++n;
					}
		if(!n)
			throw Fail{ QString("There is no hull on deck %1 or under it for a landing spot to lie on.").arg(deck + 1) };
		aim = QPointF(sx / n, sy / n);
	}
	else
	{
		const RoomExtent e = Extent(plan, room, deck);
		if(!e.Any())
			throw Fail{ QString("%1 is not on deck %2.").arg(RoomName(plan, room)).arg(deck + 1) };
		aim = QPointF((e.x0 + e.x1 + 1) / 2.0, (e.y0 + e.y1 + 1) / 2.0);
	}
	struct Corner { int cx, cy; double d; };
	QList<Corner> corners;
	for(int cy = 0; cy <= plan.Depth(); ++cy)
		for(int cx = 0; cx <= plan.Width(); ++cx)
		{
			if(given && (cx != IntArg(args, "x", -1) || cy != IntArg(args, "y", -1)))
				continue;
			const double dx = cx - aim.x(), dy = cy - aim.y();
			corners << Corner{ cx, cy, dx * dx + dy * dy };
		}
	std::sort(corners.begin(), corners.end(), [](const Corner& a, const Corner& b) { return a.d < b.d; });
	for(const Corner& c : corners)
	{
		spot.cx = c.cx;
		spot.cy = c.cy;
		if(!plan.ParkingFits(spot) || plan.ParkingAt(deck, c.cx, c.cy) >= 0)
			continue;
		if(!spot.spacecraft && plan.RoomAtPoint(deck, c.cx, c.cy) != room)
			continue;
		plan.parking << spot;
		PlanToolResult res;
		res.changed = true;
		res.deck = deck;
		const QPointF size = plan.ParkingSize(spot);
		res.text = QString("Put a %1 spot (%2 x %3 ft) on deck %4, its middle on the corner of cell %5,%6%7.")
				.arg(spot.spacecraft ? "spaceship landing" : spot.launcher ? "space vehicle launcher" : spot.recovery
					? QString("recovery runway (running %1)").arg(ParkingFacingName(ParkingFacing(spot)))
					: spot.space ? "space vehicle" : "ground vehicle")
				.arg(qRound(size.x())).arg(qRound(size.y())).arg(deck + 1).arg(c.cx).arg(c.cy)
				.arg(room >= 0 ? " in " + RoomName(plan, room) : QString());
		if(!spot.spacecraft && !spot.recovery)
		{
			// The widest door from the room straight to the outside, in cells.
			QMap<int, int> rows;
			for(const PlanDoor& d : plan.doors)
			{
				const int a = plan.Room(TriRef(d.deck, d.cx, d.cy, d.side));
				const int b = plan.Room(plan.AcrossCellEdge(d.deck, d.cx, d.cy, d.side));
				if((a == room && b < 0) || (b == room && a < 0))
					++rows[d.row];
			}
			int widest = 0;
			for(int n : rows)
				widest = qMax(widest, n);
			const double need = qMin(size.x(), size.y()) / plan.cellFeet;
			if(widest == 0)
				res.text += QString(" The room needs a door to the outside wide enough for the vehicle (at least %1 cells): "
									"add_door to outside with a width.").arg(int(ceil(need)));
			else if(widest < need)
				res.text += QString(" The room's door to the outside is %1 cells wide; the vehicle needs at least %2.")
						.arg(widest).arg(int(ceil(need)));
		}
		return res;
	}
	if(spot.spacecraft)
		throw Fail{ given ? QString("A landing spot does not fit with its middle on corner %1,%2.").arg(IntArg(args, "x", 0)).arg(IntArg(args, "y", 0))
				: QString("No room for another landing spot on deck %1: they may not overlap.").arg(deck + 1) };
	const QPointF size = plan.ParkingSize(spot);
	throw Fail{ QString("A %1 spot (%2 x %3 ft, %4 x %5 cells) does not fit on the floor of %6 on deck %7%8. Make the room "
						"bigger, or try across.").arg(spot.space ? "space vehicle" : "ground vehicle").arg(qRound(size.x()))
			.arg(qRound(size.y())).arg(size.x() / plan.cellFeet, 0, 'f', 1).arg(size.y() / plan.cellFeet, 0, 'f', 1)
			.arg(RoomName(plan, room)).arg(deck + 1).arg(given ? " there" : "") };
}

PlanToolResult AddWeapon(TriPlan& plan, const QJsonObject& args)
{
	const QString side = StrArg(args, "side", "top");
	if(side != "top" && side != "bottom" && side != "port" && side != "starboard" && side != "fore" && side != "aft")
		throw Fail{ "side is top, bottom, port, starboard, fore or aft." };
	auto hullAt = [&plan](int d, int cx, int cy) {
		for(int k = 0; k < 4; ++k)
			if(plan.Hull(TriRef(d, cx, cy, k)))
				return true;
		return false;
	};
	// The middle of the hull along x, if no column is given.
	int lo = plan.Width(), hi = -1;
	for(int d = 0; d < plan.Decks(); ++d)
		for(int cy = 0; cy < plan.Depth(); ++cy)
			for(int cx = 0; cx < plan.Width(); ++cx)
				if(hullAt(d, cx, cy))
				{
					lo = qMin(lo, cx);
					hi = qMax(hi, cx);
				}
	if(hi < 0)
		throw Fail{ "There is no hull yet to put a weapon on." };
	const int x = Has(args, "x") ? IntArg(args, "x", 0) : (lo + hi) / 2;
	TriRef best;
	bool found = false;
	if(side == "top" || side == "bottom")
	{
		// The middle of the beam, on the highest (lowest) deck with hull in that column.
		int deck = Has(args, "deck") ? DeckArg(plan, args) : -1;
		for(int d = 0; d < plan.Decks() && deck < 0; ++d)
		{
			const int dd = side == "top" ? plan.Decks() - 1 - d : d;
			for(int cy = 0; cy < plan.Depth(); ++cy)
				if(hullAt(dd, x, cy))
				{
					deck = dd;
					break;
				}
		}
		if(deck < 0)
			throw Fail{ QString("There is no hull in column x %1.").arg(x) };
		int y0 = plan.Depth(), y1 = -1;
		for(int cy = 0; cy < plan.Depth(); ++cy)
			if(hullAt(deck, x, cy))
			{
				y0 = qMin(y0, cy);
				y1 = qMax(y1, cy);
			}
		if(y1 < 0)
			throw Fail{ QString("There is no hull on deck %1 in column x %2.").arg(deck + 1).arg(x) };
		const int cy = (y0 + y1) / 2;
		for(int k = 0; k < 4 && !found; ++k)
			if(plan.Hull(TriRef(deck, x, cy, k)))
			{
				best = TriRef(deck, x, cy, k);
				found = true;
			}
	}
	else
	{
		// The outermost hull triangle on that side, in that column (fore and aft:
		// the end of the hull, in the middle of the beam).
		const int k = SideFromName(side);
		const int deck = Has(args, "deck") ? DeckArg(plan, args) : -1;
		double bestScore = -1e9;
		for(int d = 0; d < plan.Decks(); ++d)
		{
			if(deck >= 0 && d != deck)
				continue;
			for(int cy = 0; cy < plan.Depth(); ++cy)
				for(int cx = 0; cx < plan.Width(); ++cx)
				{
					const TriRef t(d, cx, cy, k);
					if(!plan.Hull(t) || plan.Hull(plan.AcrossCellEdge(d, cx, cy, k)))
						continue;
					double score;
					if(k == TRI_N || k == TRI_S)
						score = -fabs(cx - x) * 10 + (k == TRI_N ? cy : -cy);
					else
						score = (k == TRI_E ? cx : -cx) * 10 - fabs(cy - plan.Depth() / 2.0);
					if(deck < 0)
						score -= fabs(d - (plan.Decks() - 1) / 2.0) * 0.1;
					if(score > bestScore)
					{
						bestScore = score;
						best = t;
						found = true;
					}
				}
		}
	}
	if(!found)
		throw Fail{ QString("No hull edge found on the %1 side there.").arg(side) };
	if(plan.EmitterAt(best, true) >= 0)
		throw Fail{ QString("There is a weapon emitter there already (deck %1, cell %2,%3).").arg(best.deck + 1).arg(best.cx).arg(best.cy) };
	PlanEmitter e;
	e.deck = best.deck;
	e.cx = best.cx;
	e.cy = best.cy;
	e.k = best.k;
	e.weapon = true;
	e.module = IntArg(args, "module", 0);
	if(Has(args, "bay"))
	{
		e.bay = IntArg(args, "bay", 0);
		if(plan.StationOfBay(e.bay) < 0)
			throw Fail{ QString("No fire control station placed by hand has weapon bay %1.").arg(e.bay) };
		if(plan.EmitterOfBay(e.bay) >= 0)
			throw Fail{ QString("Weapon bay %1 has its emitter already; each fire control station takes one.").arg(e.bay) };
	}
	else
		for(const PlanStation& st : plan.stations)
			if(st.type == "firecontrol" && st.bay > 0 && plan.EmitterOfBay(st.bay) < 0)
			{
				e.bay = st.bay;
				break;
			}
	if(e.bay > 0)
		e.module = 0;	// The station's bay type.
	plan.emitters << e;
	int weapons = 0, fire = 0;
	for(const PlanEmitter& o : plan.emitters)
		if(o.weapon && !o.marking && !o.skip)
			++weapons;
	for(const PlanStation& st : plan.stations)
		if(st.type == "firecontrol" && !st.skip)
			++fire;
	PlanToolResult res;
	res.changed = true;
	res.deck = best.deck;
	res.text = QString("Put a weapon emitter on the %1 of the hull at deck %2, cell %3,%4%7. Weapon emitters: %5; fire control "
					   "stations placed by hand: %6.").arg(side).arg(best.deck + 1).arg(best.cx).arg(best.cy).arg(weapons).arg(fire)
			.arg(e.bay > 0 ? QString(", firing for weapon bay %1").arg(e.bay) : QString(", for no station placed by hand"));
	if(fire < weapons)
		res.text += " Each emitter needs a fire control station of its own: add_station firecontrol (the build adds "
					"the template's own only if autoStations is on).";
	return res;
}

// Takes the items 'match' picks out of a list; returns how many.
template<typename T>
int Sweep(QList<T>& list, const std::function<bool(const T&)>& match)
{
	int removed = 0;
	for(int i = list.size() - 1; i >= 0; --i)
		if(match(list.at(i)))
		{
			list.removeAt(i);
			++removed;
		}
	return removed;
}

PlanToolResult RemoveItems(TriPlan& plan, const QJsonObject& args)
{
	const QString what = StrArg(args, "what");
	const int room = Has(args, "room") ? RoomArg(plan, args, "room") : -2;
	const int deck = Has(args, "deck") ? DeckArg(plan, args) : -1;
	auto inRoom = [&](int r) { return room == -2 || r == room; };
	int removed = 0;
	if(what == "doors")
		removed = Sweep<PlanDoor>(plan.doors, [&](const PlanDoor& d) {
			return (deck < 0 || d.deck == deck) && (inRoom(plan.Room(TriRef(d.deck, d.cx, d.cy, d.side)))
					|| inRoom(plan.Room(plan.AcrossCellEdge(d.deck, d.cx, d.cy, d.side))));
		});
	else if(what == "windows")
		removed = Sweep<PlanDoor>(plan.windows, [&](const PlanDoor& w) {
			const TriRef t(w.deck, w.cx, w.cy, w.side);
			return (deck < 0 || w.deck == deck) && (inRoom(plan.Room(t)) || inRoom(plan.Room(plan.Across(t, w.edge))));
		});
	else if(what == "ladders")
		removed = Sweep<PlanLadder>(plan.ladders, [&](const PlanLadder& l) {
			return (deck < 0 || l.deck == deck || l.deck + 1 == deck) && (inRoom(plan.CellRoom(l.deck, l.cx, l.cy))
					|| inRoom(plan.CellRoom(l.deck + 1, l.cx, l.cy)));
		});
	else if(what == "hatches")
		removed = Sweep<PlanHatch>(plan.hatches, [&](const PlanHatch& h) {
			return (deck < 0 || h.deck == deck || h.deck + 1 == deck) && (inRoom(plan.CellRoom(h.deck, h.cx, h.cy))
					|| inRoom(plan.CellRoom(h.deck + 1, h.cx, h.cy)));
		});
	else if(what == "lines")
		removed = Sweep<PlanLine>(plan.lines, [&](const PlanLine& l) {
			return room == -2 && (deck < 0 || (deck >= qMin(l.deck0, l.deck1) && deck <= qMax(l.deck0, l.deck1)));
		});
	else if(what == "stairs")
		removed = Sweep<PlanStair>(plan.stairs, [&](const PlanStair& s) {
			int x, y;
			plan.StairCell(s, plan.StairCells(s), x, y);
			return (deck < 0 || s.deck == deck || s.deck + 1 == deck) && (inRoom(plan.CellRoom(s.deck, s.cx, s.cy))
					|| inRoom(plan.CellRoom(s.deck + 1, x, y)));
		});
	else if(what == "stations")
	{
		removed = Sweep<PlanStation>(plan.stations, [&](const PlanStation& s) {
			return (deck < 0 || s.deck == deck) && inRoom(plan.RoomAtPoint(s.deck, s.x, s.y));
		});
		plan.TidyWeaponBays();
	}
	else if(what == "berths")
		removed = Sweep<PlanBerth>(plan.berths, [&](const PlanBerth& b) {
			return (deck < 0 || b.deck == deck) && inRoom(plan.RoomAtPoint(b.deck, b.x, b.y));
		});
	else if(what == "pads")
		removed = Sweep<PlanPad>(plan.pads, [&](const PlanPad& p) {
			return (deck < 0 || p.deck == deck) && inRoom(plan.RoomAtPoint(p.deck, p.x, p.y));
		});
	else if(what == "holograms")
		removed = Sweep<PlanHolo>(plan.holos, [&](const PlanHolo& h) {
			return (deck < 0 || h.deck == deck) && inRoom(plan.RoomAtPoint(h.deck, h.x, h.y));
		});
	else if(what == "parking")
		removed = Sweep<PlanParking>(plan.parking, [&](const PlanParking& p) {
			return (deck < 0 || p.deck == deck) && (p.spacecraft ? room == -2 : inRoom(plan.RoomAtPoint(p.deck, p.cx, p.cy)));
		});
	else if(what == "weapons")
		removed = Sweep<PlanEmitter>(plan.emitters, [&](const PlanEmitter& e) {
			return e.weapon && !e.marking && (deck < 0 || e.deck == deck) && room == -2;
		});
	else if(what == "pieces")
		removed = Sweep<PlanPiece>(plan.pieces, [&](const PlanPiece& p) {
			return (deck < 0 || p.deck == deck) && room == -2 && (!Has(args, "kind") || p.kind == StrArg(args, "kind"));
		});
	else
		throw Fail{ "what is doors, windows, ladders, hatches, lines, stairs, stations, berths, pads, holograms, parking, weapons or pieces." };
	PlanToolResult res;
	res.changed = removed > 0;
	res.hullChanged = res.changed && what == "lines";		// The hull follows the lines.
	res.deck = deck;
	res.text = removed ? QString("Took away %1 %2.").arg(removed).arg(what) : QString("There were no %1 to take away there.").arg(what);
	return res;
}

//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
// Checking.

QString CheckPlan(const TriPlan& plan)
{
	QStringList problems, notes;
	const int n = plan.rooms.size();
	for(int r = 0; r < n; ++r)
		if(RoomDecks(plan, r).isEmpty())
			problems << QString("%1 has no cells drawn.").arg(RoomName(plan, r));

	// Who can walk where: rooms joined by doors, ladders and stairs, from the
	// doors to the outside.
	QVector<QSet<int> > links(n);
	QSet<int> entries;
	auto link = [&](int a, int b) {
		if(a < 0 || b < 0 || a == b)
			return;
		links[a].insert(b);
		links[b].insert(a);
	};
	for(const PlanDoor& d : plan.doors)
	{
		if(d.skip || !d.Passable())
			continue;
		const int a = plan.Room(TriRef(d.deck, d.cx, d.cy, d.side));
		const int b = plan.Room(plan.AcrossCellEdge(d.deck, d.cx, d.cy, d.side));
		if(a >= 0 && b < 0)
			entries.insert(a);
		else if(b >= 0 && a < 0)
			entries.insert(b);
		else
			link(a, b);
	}
	for(const PlanLadder& l : plan.ladders)
		if(!l.skip)
			link(plan.CellRoom(l.deck, l.cx, l.cy), plan.CellRoom(l.deck + 1, l.cx, l.cy));
	for(const PlanStair& s : plan.stairs)
		if(!s.skip)
		{
			int x, y;
			plan.StairCell(s, plan.StairCells(s), x, y);
			link(plan.CellRoom(s.deck, s.cx, s.cy), plan.CellRoom(s.deck + 1, x, y));
		}
	// A room open to the deck below is part of the room under it.
	for(int r = 0; r < n; ++r)
		if(IsOpenToDeckBelowType(plan.rooms.at(r).type))
			for(int d : RoomDecks(plan, r))
				if(d > 0)
					for(int cy = 0; cy < plan.Depth(); ++cy)
						for(int cx = 0; cx < plan.Width(); ++cx)
							if(plan.CellRoom(d, cx, cy) == r)
								link(r, plan.CellRoom(d - 1, cx, cy));
	if(n && entries.isEmpty())
		problems << "No door to the outside: nobody can get in. Add one with add_door to \"outside\".";
	else if(n)
	{
		QSet<int> reached = entries;
		QList<int> queue = entries.values();
		while(!queue.isEmpty())
		{
			const int r = queue.takeFirst();
			for(int o : links.at(r))
				if(!reached.contains(o))
				{
					reached.insert(o);
					queue << o;
				}
		}
		QStringList cut;
		for(int r = 0; r < n; ++r)
			if(!reached.contains(r) && !RoomDecks(plan, r).isEmpty() && !IsOpenToDeckBelowType(plan.rooms.at(r).type))
				cut << RoomName(plan, r);
		if(!cut.isEmpty())
			problems << QString("Nobody can walk to %1 from a door to the outside: add doors, ladders or stairs (a turbolift "
								"needs a door on each deck it stops at).").arg(cut.join(", "));
	}
	for(const QString& p : plan.LiftProblems())
		problems << p;
	for(const QString& w : HandBerthWarnings(plan))
		problems << w;
	if(plan.IsBuilding())
		for(const QString& s : plan.OutsideSiteText())
			problems << s;

	if(!plan.IsBuilding())
	{
		bool bridge = false;
		for(const PlanRoom& r : plan.rooms)
			if(r.type.compare("Bridge", Qt::CaseInsensitive) == 0 || r.type.compare("Cockpit", Qt::CaseInsensitive) == 0)
				bridge = true;
		if(!bridge && n)
			notes << "There is no Bridge (or Cockpit): the build puts the helm wherever it finds room.";
	}
	int hull = 0;
	for(int d = 0; d < plan.Decks(); ++d)
		for(int cy = 0; cy < plan.Depth(); ++cy)
			for(int cx = 0; cx < plan.Width(); ++cx)
				if(plan.Hull(TriRef(d, cx, cy, 0)))
					++hull;
	if(!hull)
		problems << "No hull is drawn yet.";

	QStringList out;
	if(problems.isEmpty())
		out << "No problems found in the plan.";
	else
	{
		out << QString("%1 problem(s):").arg(problems.size());
		for(const QString& p : problems)
			out << "- " + p;
	}
	for(const QString& note : notes)
		out << "Note: " + note;
	out << "Build to have the engine's own checks and the berth check (build, then expected_stats).";
	return out.join("\n");
}

//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
// The plan as a whole.

PlanToolResult NewPlan(TriPlan& plan, const QJsonObject& args)
{
	const QString kind = StrArg(args, "kind", "ship");
	TriPlan fresh;
	const QString tmpl = StrArg(args, "template");
	if(kind == "building")
	{
		const BuildingTemplate* t = tmpl.isEmpty() ? FindBuildingTemplate("office_block") : FindBuildingTemplate(tmpl);
		if(!t)
			throw Fail{ QString("There is no building template \"%1\"; list_choices building_templates has them.").arg(tmpl) };
		fresh.MakeBuilding(t->key, true);
		fresh.name = t->label;
		fresh.Resize(qBound(8, int(ceil(t->footprintX / fresh.cellFeet)) + 2, int(TriPlan::kMaxCells)),
					 qBound(8, int(ceil(t->footprintY / fresh.cellFeet)) + 2, int(TriPlan::kMaxCells)));
		while(fresh.Decks() < qBound(1, t->floors, 20))
			fresh.AddDeck();
	}
	else if(kind == "fighter")
	{
		fresh.name = "New fighter";
		fresh.MakeFighter(true);
		fresh.Resize(24, 12);
		while(fresh.Decks() < 3)
			fresh.AddDeck();
	}
	else if(kind == "ship")
	{
		fresh.name = "New ship";
		if(!tmpl.isEmpty())
		{
			if(!FindTemplate(tmpl))
				throw Fail{ QString("There is no ship template \"%1\"; list_choices ship_templates has them.").arg(tmpl) };
			fresh.templateKey = tmpl;
		}
	}
	else
		throw Fail{ "kind is ship, building or fighter." };
	if(Has(args, "name"))
		fresh.name = StrArg(args, "name");
	if(Has(args, "cellFeet"))
		fresh.cellFeet = qBound(0.5, NumArg(args, "cellFeet", fresh.cellFeet), 50.0);
	if(Has(args, "deckFeet"))
		fresh.deckFeet = qBound(3.0, NumArg(args, "deckFeet", fresh.deckFeet), 100.0);
	if(Has(args, "sizeX") || Has(args, "sizeY"))
		fresh.Resize(IntArg(args, "sizeX", fresh.Width()), IntArg(args, "sizeY", fresh.Depth()));
	if(Has(args, "decks"))
	{
		const int decks = qBound(1, IntArg(args, "decks", fresh.Decks()), 40);
		while(fresh.Decks() < decks)
			fresh.AddDeck();
		while(fresh.Decks() > decks)
			fresh.RemoveDeck(fresh.Decks() - 1);
	}
	plan = fresh;
	PlanToolResult res;
	res.changed = res.hullChanged = res.newPlan = true;
	res.deck = 0;
	res.text = "Started a new plan.\n" + PlanSummary(plan);
	return res;
}

PlanToolResult GeneratePlanTool(TriPlan& plan, const QJsonObject& args)
{
	PlanGenSettings st;
	st.kind = StrArg(args, "kind", st.kind);
	st.style = StrArg(args, "style");
	st.purpose = StrArg(args, "purpose");
	st.seed = quint32(qMax(0, IntArg(args, "seed", 1)));
	st.lengthFeet = args.contains("lengthMeters") ? NumArg(args, "lengthMeters", 0) / 0.3048 : NumArg(args, "lengthFeet", 0);
	st.widthFeet = args.contains("widthMeters") ? NumArg(args, "widthMeters", 0) / 0.3048 : NumArg(args, "widthFeet", 0);
	st.decks = IntArg(args, "decks", 0);
	st.towers = IntArg(args, "towers", -1);
	st.wings = IntArg(args, "wings", -1);
	st.look = StrArg(args, "look");
	st.console = StrArg(args, "console");
	st.bays = StrArg(args, "bays");
	st.launchers = args.value("launchers").toBool(false);
	st.transporter = args.value("transporter").toBool(true);
	st.sickBay = args.value("sickBay").toBool(true);
	st.weapons = args.value("weapons").toBool(true);
	st.turrets = args.value("turrets").toBool(st.weapons);
	st.shields = args.value("shields").toBool(true);
	st.weaponBays = IntArg(args, "weaponBays", st.weaponBays);
	if(args.contains("hangar"))
		st.hangar = args.value("hangar").toBool() ? 1 : 0;
	st.bridge = StrArg(args, "bridge") == "rows" ? QString() : StrArg(args, "bridge");
	if(!st.bridge.isEmpty() && !IsBridgeLayout(st.bridge))
		throw Fail{ "bridge is one of " + BridgeKeys().join(", ") + "." };
	st.bridgeTall = args.value("bridgeTall").toBool(false);
	st.ftlDrives = IntArg(args, "ftlDrives", st.ftlDrives);
	st.ftlDrive = StrArg(args, "ftlDrive");
	st.signs = args.value("signs").toBool(true);
	st.screens = StrArg(args, "screens");
	st.scaleParts = args.value("scaleParts").toBool(true);
	st.tries = IntArg(args, "tries", st.tries);
	st.builds = IntArg(args, "builds", st.builds);
	if(!StrArg(args, "size").isEmpty() && !PlanGenSetSize(st, StrArg(args, "size")))
		throw Fail{ "size is planet, medium or biggest, for a ship." };
	const PlanGenResult gen = GeneratePlan(st);
	if(!gen.ok)
		throw Fail{ gen.error };
	plan = gen.plan;
	PlanToolResult res;
	res.changed = res.hullChanged = res.newPlan = true;
	res.deck = 0;
	res.text = "Generated a plan.\n" + gen.notes.join("\n");
	if(!gen.warnings.isEmpty())
		res.text += "\nThe build check:\n" + gen.warnings.join("\n");
	res.text += "\n" + PlanSummary(plan);
	return res;
}

PlanToolResult SetSettings(TriPlan& plan, const QJsonObject& args)
{
	QStringList done;
	bool hull = false;
	for(QJsonObject::const_iterator i = args.constBegin(); i != args.constEnd(); ++i)
	{
		const QString key = i.key();
		if(key == "name")
			plan.name = StrArg(args, "name", plan.name);
		else if(key == "template")
		{
			const QString t = StrArg(args, "template");
			if(plan.IsBuilding())
				throw Fail{ "A building's template is chosen with new_plan." };
			if(!FindTemplate(t))
				throw Fail{ QString("There is no ship template \"%1\"; list_choices ship_templates has them.").arg(t) };
			plan.templateKey = t;
		}
		else if(key == "ftlDrive")
		{
			const QString d = StrArg(args, "ftlDrive");
			bool known = false;
			for(const QPair<QString, QString>& c : FtlDriveChoices())
				known = known || c.first == d;
			if(!known)
				throw Fail{ QString("There is no FTL drive \"%1\"; list_choices ftl_drives has them.").arg(d) };
			plan.ftlDrive = d;
		}
		else if(key == "maneuverDrive")
		{
			const QString d = StrArg(args, "maneuverDrive");
			if(d != "gravity" && d != "rocket")
				throw Fail{ "maneuverDrive is gravity or rocket." };
			plan.maneuverDrive = d;
		}
		else if(key == "hullType")
		{
			const QString h = StrArg(args, "hullType");
			if(plan.IsBuilding())
				throw Fail{ "Buildings have no hull type." };
			bool known = false;
			for(const QPair<QString, QString>& c : HullTypeChoices())
				known = known || c.first == h;
			if(!known)
				throw Fail{ QString("hullType is none, atmospheric, seasurface or submersible, not '%1'.").arg(h) };
			plan.streamline = h;
		}
		else if(key == "station")
			plan.station = BoolArg(args, "station", plan.station);
		else if(key == "cellFeet")
		{
			plan.cellFeet = qBound(0.5, NumArg(args, "cellFeet", plan.cellFeet), 50.0);
			hull = true;
		}
		else if(key == "deckFeet")
		{
			plan.deckFeet = qBound(3.0, NumArg(args, "deckFeet", plan.deckFeet), 100.0);
			hull = true;
		}
		else if(key == "modelHullFrom")
		{
			const QString s = StrArg(args, "modelHullFrom");
			if(s != "fit" && s != "parts" && s != "joined" && s != "grid")
				throw Fail{ "modelHullFrom is fit, parts, joined or grid." };
			plan.model.hullFrom = s;
			hull = true;
		}
		else if(key == "modelFillHollow")
		{
			plan.model.fillHollow = BoolArg(args, "modelFillHollow", plan.model.fillHollow);
			hull = true;
		}
		else if(key == "hullStyle")
		{
			const QString s = StrArg(args, "hullStyle");
			if(s != "smooth" && s != "angular" && s != "classic")
				throw Fail{ "hullStyle is smooth, angular or classic." };
			plan.hullStyle = s;
			hull = true;
		}
		else if(key == "smoothing")
		{
			plan.smoothing = qBound(0, IntArg(args, "smoothing", plan.smoothing), 10);
			hull = true;
		}
		else if(key == "roofsWalkable")
			plan.roofsWalkable = BoolArg(args, "roofsWalkable", plan.roofsWalkable);
		else if(key == "doorLook")
		{
			const QString look = StrArg(args, "doorLook");
			if(look != "pictures" && look != "plain")
				throw Fail{ "doorLook is pictures or plain." };
			plan.doorTex = look == "pictures" ? -1 : -2;
		}
		else if(key == "slopedDecks")
		{
			plan.slopedDecks = BoolArg(args, "slopedDecks", plan.slopedDecks);
			hull = true;
		}
		else if(key == "autoStations")
			plan.autoStations = BoolArg(args, "autoStations", plan.autoStations);
		else if(key == "autoBerths")
			plan.autoBerths = BoolArg(args, "autoBerths", plan.autoBerths);
		else if(key == "autoPads")
			plan.autoPads = BoolArg(args, "autoPads", plan.autoPads);
		else if(key == "autoPaths")
			plan.autoPaths = BoolArg(args, "autoPaths", plan.autoPaths);
		else if(key == "canopyInside")
		{
			const QString inside = args["canopyInside"].toString();
			if(inside != "closed" && inside != "open")
				throw Fail{ QString("canopyInside is closed or open, not '%1'").arg(inside) };
			plan.canopyOpen = inside == "open";
		}
		else if(key == "pilotEye")
		{
			const double feet = args["pilotEye"].toDouble(-1);
			if(feet < 0 || feet > 10 || (feet > 0 && feet < .8))
				throw Fail{ QString("pilotEye is 0.8 to 10 feet above the seat, or 0 for the usual 2.4") };
			plan.pilotEyeFeet = feet;
		}
		else if(key == "statusDisplays")
			plan.statusDisplays = BoolArg(args, "statusDisplays", plan.statusDisplays);
		else if(key == "directionSigns")
			plan.directionSigns = BoolArg(args, "directionSigns", plan.directionSigns);
		else if(key == "deckPlans")
			plan.deckPlans = BoolArg(args, "deckPlans", plan.deckPlans);
		else if(key == "volumeGrid")
			plan.volumeGrid = BoolArg(args, "volumeGrid", plan.volumeGrid);
		else if(key == "ceilingLights")
		{
			const QString l = args["ceilingLights"].toString();
			if(l != "none" && l != "bulbs" && l != "strips")
				throw Fail{ QString("ceilingLights is none, bulbs or strips, not '%1'").arg(l) };
			plan.ceilingLights = l;
		}
		else if(key == "lightColour")
		{
			const QColor c(args["lightColour"].toString());
			if(!c.isValid())
				throw Fail{ QString("lightColour is a colour such as #fff4e4, not '%1'").arg(args["lightColour"].toString()) };
			plan.lightColour = c;
		}
		else if(key == "lightStrength")
		{
			const double v = args["lightStrength"].toDouble(-1);
			if(v < .05 || v > 1)
				throw Fail{ "lightStrength is a number from 0.05 to 1" };
			plan.lightStrength = v;
		}
		else if(key == "lightRoomsDim")
			plan.lightRoomsDim = BoolArg(args, "lightRoomsDim", plan.lightRoomsDim);
		else if(key == "interiorShapes")
			plan.interiorShapes = BoolArg(args, "interiorShapes", plan.interiorShapes);
		else if(key == "interiorStyle")
		{
			const QString st = args["interiorStyle"].toString();
			if(!st.isEmpty() && !InteriorStyleKeys().contains(st))
				throw Fail{ QString("interiorStyle is empty (none) or one of %1, not '%2'").arg(InteriorStyleKeys().join(", "), st) };
			plan.interiorStyle = st;
		}
		else if(key == "panelLines")
		{
			const QString l = args["panelLines"].toString();
			if(l != "none" && l != "decks" && l != "grid")
				throw Fail{ QString("panelLines is none, decks or grid, not '%1'").arg(l) };
			plan.panelLines = l;
		}
		else if(key == "holoDisplays")
		{
			const QString h = args["holoDisplays"].toString();
			if(h != "none" && h != "few" && h != "many")
				throw Fail{ QString("holoDisplays is none, few or many, not '%1'").arg(h) };
			plan.holoDisplays = h;
		}
		else if(key == "holoMap")
		{
			const QString h = args["holoMap"].toString();
			if(h != "none" && h != "nav" && h != "sensors" && h != "both")
				throw Fail{ QString("holoMap is none, nav, sensors or both, not '%1'").arg(h) };
			plan.holoMap = h;
		}
		else if(key == "holoNavPlace" || key == "holoSensorPlace")
		{
			const QString h = args[key].toString();
			if(h != "floor" && h != "table" && h != "floating")
				throw Fail{ QString("%1 is floor, table or floating, not '%2'").arg(key, h) };
			(key == "holoNavPlace" ? plan.holoNavPlace : plan.holoSensorPlace) = h;
		}
		else if(key == "textureCompression")
		{
			const QString c = StrArg(args, "textureCompression");
			if(!IsTexCompressionKey(c, true))
				throw Fail{ QString("textureCompression must be auto or one of %1 (palette ones with -flat).")
						.arg(TexCompressionKeys().join(", ")) };
			plan.textureCompression = c;
		}
		else if(key == "textureMaxSide")
			plan.textureMaxSide = TextureSideLimit(int(NumArg(args, "textureMaxSide", 256)));
		else if(key == "consoleHolo")
			plan.consoleHolo = BoolArg(args, "consoleHolo", plan.consoleHolo);
		else if(key == "bridgeStyle")
		{
			const QString s = StrArg(args, "bridgeStyle");
			QStringList keys;
			for(const QPair<QString, QString>& style : BridgeStyles())
				keys << style.first;
			if(!keys.contains(s))
				throw Fail{ "bridgeStyle is one of: " + keys.join(", ") + "." };
			plan.bridgeStyle = s;
		}
		else if(key == "hullDoorExit")
		{
			const QString s = StrArg(args, "hullDoorExit");
			if(s != "auto" && s != "ladder" && s != "none")
				throw Fail{ "hullDoorExit is auto, ladder or none." };
			plan.hullDoorExit = s;
		}
		else if(key == "leaveOut")
		{
			QStringList out;
			for(const QJsonValue& v : i.value().toArray())
			{
				const QString s = v.toString();
				if(s != "shield" && s != "firecontrol" && s != "transporter")
					throw Fail{ "leaveOut takes shield, firecontrol and transporter." };
				out << s;
			}
			plan.leaveOut = out;
		}
		else if(key == "statsQuality")
			plan.statsQuality = qBound(1, IntArg(args, "statsQuality", plan.statsQuality), 255);
		else if(key == "systemVolumes")
		{
			if(plan.IsBuilding())
				throw Fail{ "System volumes are for ships; a building's volumes come from its template." };
			const QJsonObject v = i.value().toObject();
			for(QJsonObject::const_iterator j = v.constBegin(); j != v.constEnd(); ++j)
			{
				const HandModuleKey* found = 0;
				for(const HandModuleKey& k : HandModuleKeys())
					if(j.key() == k.key)
						found = &k;
				if(!found)
					throw Fail{ QString("There is no system \"%1\"; list_choices system_volumes has them.").arg(j.key()) };
				plan.handModules.*found->field = quint32(qBound(0.0, j.value().toDouble(), 1e7));
			}
		}
		else
			throw Fail{ QString("There is no setting \"%1\".").arg(key) };
		done << key;
	}
	if(done.isEmpty())
		throw Fail{ "No settings were given." };
	PlanToolResult res;
	res.changed = true;
	res.hullChanged = hull;
	res.text = "Changed " + done.join(", ") + ".";
	return res;
}

PlanToolResult DrawHull(TriPlan& plan, const QJsonObject& args)
{
	const int deck = DeckArg(plan, args);
	const int toDeck = Has(args, "toDeck") ? DeckArg(plan, args, "toDeck") : deck;
	if(toDeck < deck)
		throw Fail{ "toDeck has to be at or above deck." };
	const CellRect r = RectArg(plan, args);
	const QString shape = StrArg(args, "shape", "rect");
	if(shape != "rect" && shape != "ellipse" && shape != "wedge_fore" && shape != "wedge_aft")
		throw Fail{ "shape is rect, ellipse, wedge_fore or wedge_aft." };
	const bool erase = BoolArg(args, "erase", false);
	const double w = r.x1 - r.x0, h = r.y1 - r.y0;
	const double mx = (r.x0 + r.x1) / 2.0, my = (r.y0 + r.y1) / 2.0;
	auto inside = [&](const QPointF& c) {
		if(shape == "ellipse")
		{
			const double dx = (c.x() - mx) / (w / 2.0), dy = (c.y() - my) / (h / 2.0);
			return dx * dx + dy * dy <= 1.0;
		}
		if(shape == "wedge_fore" || shape == "wedge_aft")
		{
			// Full width at one end, a point at the other.
			const double along = shape == "wedge_fore" ? (r.x1 - c.x()) / w : (c.x() - r.x0) / w;
			return fabs(c.y() - my) <= along * h / 2.0;
		}
		return true;
	};
	int count = 0;
	for(int d = deck; d <= toDeck; ++d)
		for(int cy = r.y0; cy < r.y1; ++cy)
			for(int cx = r.x0; cx < r.x1; ++cx)
				for(int k = 0; k < 4; ++k)
				{
					const TriRef t(d, cx, cy, k);
					if(!inside(CellsOf(plan, plan.TriCentre(t))))
						continue;
					if(erase)
					{
						if(!plan.Hull(t))
							continue;
						plan.SetRoom(t, -1);
						plan.SetHull(t, false);
					}
					else
					{
						if(plan.Hull(t))
							continue;
						plan.SetHull(t, true);
					}
					++count;
				}
	if(erase)
		plan.Tidy();
	PlanToolResult res;
	res.changed = res.hullChanged = count > 0;
	res.deck = deck;
	res.text = QString("%1 %2 triangles (%3 cells) of hull on deck%4 %5, %6 %7.").arg(erase ? "Took away" : "Drew")
			.arg(count).arg(count / 4.0).arg(toDeck > deck ? "s" : "")
			.arg(toDeck > deck ? QString("%1-%2").arg(deck + 1).arg(toDeck + 1) : QString::number(deck + 1))
			.arg(shape).arg(RectText(r));
	if(!count)
		res.text += erase ? " There was no hull there." : " It was all hull already.";
	return res;
}

PlanToolResult AddRoom(TriPlan& plan, const QJsonObject& args, bool extend)
{
	int room;
	const int deck = DeckArg(plan, args);
	const CellRect r = RectArg(plan, args);
	const bool replace = BoolArg(args, "replace", false);
	PlanToolResult res;
	if(extend)
	{
		room = RoomArg(plan, args, "room");
		PaintRoom(plan, room, deck, r, replace);
		res.text = QString("Added cells %1 on deck %2 to %3.").arg(RectText(r)).arg(deck + 1).arg(RoomName(plan, room));
	}
	else
	{
		const QString type = RoomTypeArg(plan, StrArg(args, "type"));
		QString label = StrArg(args, "label");
		if(label.isEmpty())
			label = NewLabel(plan, type);
		for(const PlanRoom& o : plan.rooms)
			if(o.label.compare(label, Qt::CaseInsensitive) == 0)
				throw Fail{ QString("There is a room called \"%1\" already; every room needs its own name.").arg(label) };
		const int toDeck = Has(args, "toDeck") ? DeckArg(plan, args, "toDeck") : deck;
		if(toDeck < deck)
			throw Fail{ "toDeck has to be at or above deck." };
		if(toDeck > deck && !IsLiftRoomType(type))
			throw Fail{ "Only a turbolift spans decks. For a tall room, put an \"Open to Deck Below\" room over it on the "
						"deck above." };
		PlanRoom pr;
		pr.type = type;
		pr.label = label;
		pr.colour = RoomColour(plan.rooms.size());
		room = plan.rooms.size();
		plan.rooms << pr;
		for(int d = deck; d <= toDeck; ++d)
			PaintRoom(plan, room, d, r, replace);
		res.text = QString("Added %1 [%2] on deck%3 %4, cells %5 (%6 x %7 ft).").arg(label, type).arg(toDeck > deck ? "s" : "")
				.arg(toDeck > deck ? QString("%1-%2").arg(deck + 1).arg(toDeck + 1) : QString::number(deck + 1))
				.arg(RectText(r)).arg((r.x1 - r.x0) * plan.cellFeet).arg((r.y1 - r.y0) * plan.cellFeet);
		if(IsLiftRoomType(type))
			res.text += " A turbolift needs a door on each deck it stops at.";
	}
	// Rooms left with no cells by 'replace'.
	QStringList emptied;
	for(int i = 0; i < plan.rooms.size(); ++i)
		if(i != room && RoomDecks(plan, i).isEmpty())
			emptied << RoomName(plan, i);
	if(!emptied.isEmpty())
		res.text += QString(" %1 now ha%2 no cells; remove_room takes it away.").arg(emptied.join(", ")).arg(emptied.size() == 1 ? "s" : "ve");
	plan.Tidy();
	res.changed = true;
	res.hullChanged = true;
	res.deck = deck;
	return res;
}

PlanToolResult EditRoom(TriPlan& plan, const QJsonObject& args)
{
	const int room = RoomArg(plan, args, "room");
	QStringList done;
	if(Has(args, "label"))
	{
		const QString label = StrArg(args, "label");
		if(label.isEmpty())
			throw Fail{ "A room needs a name." };
		for(int i = 0; i < plan.rooms.size(); ++i)
			if(i != room && plan.rooms.at(i).label.compare(label, Qt::CaseInsensitive) == 0)
				throw Fail{ QString("There is a room called \"%1\" already.").arg(label) };
		plan.rooms[room].label = label;
		done << "renamed it " + label;
	}
	if(Has(args, "type"))
	{
		plan.rooms[room].type = RoomTypeArg(plan, StrArg(args, "type"));
		done << "made it a " + plan.rooms.at(room).type;
	}
	if(Has(args, "access"))
	{
		int bits = 0;
		for(const QJsonValue& v : args.value("access").toArray())
		{
			const QString s = v.toString();
			if(s == "officers") bits |= 1;
			else if(s == "crew") bits |= 2;
			else if(s == "passengers") bits |= 4;
			else if(s == "troops") bits |= 8;
			else
				throw Fail{ "access takes officers, crew, passengers and troops." };
		}
		plan.rooms[room].access = bits ? bits : 15;
		done << "set who may be in it";
	}
	if(Has(args, "lightColour"))
	{
		const QString name = StrArg(args, "lightColour");
		const QColor c(name);
		if(!name.isEmpty() && !c.isValid())
			throw Fail{ QString("lightColour is a colour such as #fff4e4, or empty for the plan's, not '%1'").arg(name) };
		plan.rooms[room].lightColour = name.isEmpty() ? QColor() : c;
		done << (name.isEmpty() ? QString("gave it the plan's light colour") : "set its light colour to " + c.name());
	}
	if(Has(args, "interiorStyle"))
	{
		const QString st = StrArg(args, "interiorStyle");
		if(!st.isEmpty() && st != "none" && !InteriorStyleKeys().contains(st))
			throw Fail{ QString("interiorStyle is empty (the plan's), none or one of %1, not '%2'")
					.arg(InteriorStyleKeys().join(", "), st) };
		plan.rooms[room].interiorStyle = st;
		done << (st.isEmpty() ? QString("gave it the plan's interior style") : st == "none" ? QString("gave it no interior style")
				: "set its interior style to " + st);
	}
	if(Has(args, "shapes"))
	{
		const QString sh = StrArg(args, "shapes");
		if(!sh.isEmpty() && sh != "on" && sh != "off")
			throw Fail{ QString("shapes is empty (the plan's), on or off, not '%1'").arg(sh) };
		plan.rooms[room].shapes = sh;
		done << (sh.isEmpty() ? QString("gave it the plan's room shapes") : "switched its room shapes " + sh);
	}
	if(Has(args, "bridgeLayout"))
	{
		const QString key = StrArg(args, "bridgeLayout");
		if(!BridgeKeys().contains(key))
			throw Fail{ "bridgeLayout is one of " + BridgeKeys().join(", ") + "." };
		QString why;
		const QString text = RearrangeBridge(plan, room, key == "rows" ? QString() : key, &why);
		if(text.isEmpty())
			throw Fail{ QString("That bridge layout does not fit: %1.").arg(why) };
		done << QString("laid it out as %1: %2").arg(key, text.left(text.size() - 1));
	}
	if(done.isEmpty())
		throw Fail{ "Nothing to change: give label, type, access, lightColour, interiorStyle, shapes or bridgeLayout." };
	PlanToolResult res;
	res.changed = true;
	res.text = QString("%1: %2.").arg(StrArg(args, "room"), done.join(", "));
	return res;
}

PlanToolResult RemoveRoom(TriPlan& plan, const QJsonObject& args)
{
	const int room = RoomArg(plan, args, "room");
	const QString name = RoomName(plan, room);
	const QList<int> decks = RoomDecks(plan, room);
	// What stood in it goes with it.
	for(int i = plan.stations.size() - 1; i >= 0; --i)
		if(plan.RoomAtPoint(plan.stations.at(i).deck, plan.stations.at(i).x, plan.stations.at(i).y) == room)
			plan.stations.removeAt(i);
	plan.TidyWeaponBays();
	for(int i = plan.berths.size() - 1; i >= 0; --i)
		if(plan.RoomAtPoint(plan.berths.at(i).deck, plan.berths.at(i).x, plan.berths.at(i).y) == room)
			plan.berths.removeAt(i);
	for(int i = plan.pads.size() - 1; i >= 0; --i)
		if(plan.RoomAtPoint(plan.pads.at(i).deck, plan.pads.at(i).x, plan.pads.at(i).y) == room)
			plan.pads.removeAt(i);
	for(int i = plan.holos.size() - 1; i >= 0; --i)
		if(plan.RoomAtPoint(plan.holos.at(i).deck, plan.holos.at(i).x, plan.holos.at(i).y) == room)
			plan.holos.removeAt(i);
	DeleteRoom(plan, room);
	plan.Tidy();
	PlanToolResult res;
	res.changed = true;
	res.hullChanged = true;
	res.deck = decks.isEmpty() ? -1 : decks.first();
	res.text = QString("Took %1 away; its cells are hull with no room now.").arg(name);
	return res;
}

PlanToolResult GetJson(const TriPlan& plan)
{
	QTemporaryDir dir;
	if(!dir.isValid())
		throw Fail{ "Could not make a temporary folder." };
	const QString file = dir.filePath("plan.json");
	QString error;
	if(!plan.Save(file, error))
		throw Fail{ error };
	QFile f(file);
	if(!f.open(QIODevice::ReadOnly))
		throw Fail{ "Could not read the plan back." };
	PlanToolResult res;
	res.text = QString::fromUtf8(f.readAll());
	return res;
}

PlanToolResult SetJson(TriPlan& plan, const QJsonObject& args)
{
	QByteArray data;
	const QJsonValue v = args.value("plan");
	if(v.isObject())
		data = QJsonDocument(v.toObject()).toJson();
	else if(v.isString())
		data = v.toString().toUtf8();
	else
		throw Fail{ "plan (the plan as JSON) is needed." };
	QTemporaryDir dir;
	if(!dir.isValid())
		throw Fail{ "Could not make a temporary folder." };
	const QString file = dir.filePath("plan.json");
	QFile f(file);
	if(!f.open(QIODevice::WriteOnly) || f.write(data) != data.size())
		throw Fail{ "Could not write the plan to a temporary file." };
	f.close();
	TriPlan loaded;
	QString error;
	if(!loaded.Load(file, error))
		throw Fail{ "The plan could not be read: " + error };
	plan = loaded;
	PlanToolResult res;
	res.changed = res.hullChanged = res.newPlan = true;
	res.deck = 0;
	res.text = "Replaced the plan.\n" + PlanSummary(plan);
	return res;
}

}

PlanToolResult RunPlanTool(TriPlan& plan, const QString& name, const QJsonObject& args)
{
	TriPlan before = plan;
	PlanToolResult res;
	try
	{
		if(name == "get_plan")
			res.text = PlanSummary(plan);
		else if(name == "show_deck")
		{
			const int deck = DeckArg(plan, args);
			res.text = DeckMap(plan, deck, BoolArg(args, "full", false));
			res.deck = deck;
		}
		else if(name == "style_guide")
		{
			QString error;
			res.text = StyleGuideText(StrArg(args, "shape"), StrArg(args, "style"), error);
			if(!error.isEmpty())
				throw Fail{ error };
		}
		else if(name == "design_rules")
		{
			res.text = PlanToolsDesignRules();
		}
		else if(name == "list_choices")
			res.text = Choices(plan, StrArg(args, "what"));
		else if(name == "new_plan")
			res = NewPlan(plan, args);
		else if(name == "generate_plan")
			res = GeneratePlanTool(plan, args);
		else if(name == "set_settings")
			res = SetSettings(plan, args);
		else if(name == "resize_grid")
		{
			const int w = IntArg(args, "sizeX", plan.Width()), d = IntArg(args, "sizeY", plan.Depth());
			if(w < 2 || d < 2 || w > TriPlan::kMaxCells || d > TriPlan::kMaxCells)
				throw Fail{ QString("The grid can be 2 to %1 cells each way.").arg(int(TriPlan::kMaxCells)) };
			const int ox = (w - plan.Width()) / 2, oy = (d - plan.Depth()) / 2;
			plan.Resize(w, d);
			plan.Tidy();
			res.changed = res.hullChanged = res.newPlan = true;
			res.text = QString("The grid is %1 x %2 cells now. What was drawn moved by %3 cells along x and %4 along y.")
					.arg(plan.Width()).arg(plan.Depth()).arg(ox).arg(oy);
		}
		else if(name == "add_deck")
		{
			const bool below = BoolArg(args, "below", false);
			plan.AddDeck(below);
			res.changed = true;
			res.deck = below ? 0 : plan.Decks() - 1;
			res.text = QString("Added deck %1%2; the plan has %3 decks.").arg(res.deck + 1)
					.arg(below ? " at the bottom (the others moved up one)" : " on top").arg(plan.Decks());
		}
		else if(name == "remove_deck")
		{
			const int deck = DeckArg(plan, args);
			if(plan.Decks() < 2)
				throw Fail{ "The plan needs at least one deck." };
			plan.RemoveDeck(deck);
			plan.Tidy();
			res.changed = res.hullChanged = true;
			res.deck = qMin(deck, plan.Decks() - 1);
			res.text = QString("Took deck %1 away; the plan has %2 decks.").arg(deck + 1).arg(plan.Decks());
		}
		else if(name == "copy_deck")
		{
			const int deck = DeckArg(plan, args);
			const int times = qBound(1, IntArg(args, "times", 1), 20);
			const int rooms = plan.CopyDeck(deck, times, BoolArg(args, "withRooms", false));
			res.changed = res.hullChanged = true;
			res.deck = deck + 1;
			res.text = QString("Put %1 cop%2 of deck %3 on top of it (%4 rooms added); the plan has %5 decks.").arg(times)
					.arg(times == 1 ? "y" : "ies").arg(deck + 1).arg(rooms).arg(plan.Decks());
		}
		else if(name == "draw_hull")
			res = DrawHull(plan, args);
		else if(name == "add_walkway")
		{
			const int deck = DeckArg(plan, args);
			const CellRect r = RectArg(plan, args);
			// Walkways already there are cut round the rectangle (they are
			// rectangles too): the parts outside it stay.
			int removed = 0;
			QList<PlanArea> kept;
			for(const PlanArea& a : plan.areas)
			{
				const bool walkway = a.kind == "walkway" || a.kind == "walkway_railed";
				if(!walkway || a.deck != deck || a.cx1 <= r.x0 || a.cx0 >= r.x1 || a.cy1 <= r.y0 || a.cy0 >= r.y1)
				{
					kept << a;
					continue;
				}
				++removed;
				auto piece = [&](int x0, int y0, int x1, int y1) {
					if(x1 > x0 && y1 > y0)
					{
						PlanArea b = a;
						b.cx0 = x0; b.cy0 = y0; b.cx1 = x1; b.cy1 = y1;
						kept << b;
					}
				};
				piece(a.cx0, a.cy0, a.cx1, r.y0);								// Starboard of it.
				piece(a.cx0, r.y1, a.cx1, a.cy1);								// Port of it.
				piece(a.cx0, qMax(a.cy0, r.y0), r.x0, qMin(a.cy1, r.y1));		// Aft.
				piece(r.x1, qMax(a.cy0, r.y0), a.cx1, qMin(a.cy1, r.y1));		// Fore.
			}
			plan.areas = kept;
			const bool erase = BoolArg(args, "erase", false);
			if(!erase)
			{
				PlanArea a;
				a.deck = deck;
				a.cx0 = r.x0; a.cy0 = r.y0; a.cx1 = r.x1; a.cy1 = r.y1;
				a.kind = BoolArg(args, "railings", false) ? "walkway_railed" : "walkway";
				plan.areas << a;
			}
			res.changed = erase ? removed > 0 : true;
			res.deck = deck;
			res.text = erase ? QString("Took walkways away from deck %1, %2.").arg(deck + 1).arg(RectText(r))
					: QString("A walkway%1 on deck %2, %3 (cells inside that deck's hull are left out).")
							.arg(BoolArg(args, "railings", false) ? " with railings" : "").arg(deck + 1).arg(RectText(r));
		}
		else if(name == "add_line")
		{
			PlanLine line;
			line.deck0 = DeckArg(plan, args);
			line.deck1 = Has(args, "toDeck") ? DeckArg(plan, args, "toDeck") : line.deck0;
			line.x0 = IntArg(args, "x", 0);
			line.y0 = IntArg(args, "y", 0);
			line.x1 = IntArg(args, "toX", 0);
			line.y1 = IntArg(args, "toY", 0);
			auto onGrid = [&plan](int x, int y) { return x >= 0 && y >= 0 && x <= plan.Width() && y <= plan.Depth(); };
			if(!onGrid(line.x0, line.y0) || !onGrid(line.x1, line.y1))
				throw Fail{ QString("The corners go from 0,0 to %1,%2.").arg(plan.Width()).arg(plan.Depth()) };
			if(line.x0 == line.x1 && line.y0 == line.y1)
				throw Fail{ QString("The two ends are the same corner seen from above: a line needs two.") };
			plan.lines << line;
			res.changed = res.hullChanged = true;
			res.deck = line.deck0 + 1;
			res.text = line.Slope()
					? QString("A slope from corner %1,%2 on deck %3 to corner %4,%5 on deck %6.").arg(line.x0).arg(line.y0)
							.arg(line.deck0 + 1).arg(line.x1).arg(line.y1).arg(line.deck1 + 1)
					: QString("A straight edge on deck %1 from corner %2,%3 to %4,%5.").arg(line.deck0 + 1).arg(line.x0)
							.arg(line.y0).arg(line.x1).arg(line.y1);
		}
		else if(name == "add_room")
			res = AddRoom(plan, args, false);
		else if(name == "extend_room")
			res = AddRoom(plan, args, true);
		else if(name == "edit_room")
			res = EditRoom(plan, args);
		else if(name == "remove_room")
			res = RemoveRoom(plan, args);
		else if(name == "add_door")
			res = AddDoor(plan, args);
		else if(name == "add_window")
			res = AddWindow(plan, args);
		else if(name == "add_label")
			res = AddLabel(plan, args);
		else if(name == "add_piece")
			res = AddPiece(plan, args);
		else if(name == "connect_decks")
			res = ConnectDecks(plan, args);
		else if(name == "add_hatch")
		{
			const int roomDeck = DeckArg(plan, args);
			const CellRect r = RectArg(plan, args);
			const QString through = StrArg(args, "through");
			if(through != "ceiling" && through != "floor")
				throw Fail{ "through is ceiling or floor." };
			const int deck = through == "ceiling" ? roomDeck : roomDeck - 1;
			const QString way = StrArg(args, "way", "none");
			if(way != "none" && way != "ladder" && way != "ramp")
				throw Fail{ "way is none, ladder or ramp." };
			static const QStringList spots = { "S", "SE", "E", "NE", "N", "NW", "W", "SW" };
			const QString at = StrArg(args, "ladderAt", "auto");
			if(at != "auto" && !spots.contains(at))
				throw Fail{ "ladderAt is auto, S, SE, E, NE, N, NW, W or SW." };
			const QString sideArg = StrArg(args, "rampSide", "auto");
			const int side = sideArg == "auto" ? -1 : SideFromName(sideArg);
			if(sideArg != "auto" && side < 0)
				throw Fail{ "rampSide is auto, fore, aft, port or starboard." };
			bool out = false;
			for(int cy = r.y0; cy < r.y1; ++cy)
				for(int cx = r.x0; cx < r.x1; ++cx)
				{
					if(plan.CellRoom(roomDeck, cx, cy) < 0 || !plan.HatchFits(deck, cx, cy, &out))
						throw Fail{ QString("Cell %1,%2 on deck %3 is not a whole cell of a room.").arg(cx).arg(cy).arg(roomDeck + 1) };
					if(plan.HatchAt(deck, cx, cy) >= 0)
						throw Fail{ QString("Cell %1,%2 already has a door in its %3.").arg(cx).arg(cy).arg(through) };
				}
			if(way == "ramp" && !out)
				throw Fail{ "A ramp is only for a door out through the hull; between rooms use stairs (connect_decks kind ramp)." };
			const int row = plan.NewHatchRow();
			for(int cy = r.y0; cy < r.y1; ++cy)
				for(int cx = r.x0; cx < r.x1; ++cx)
				{
					PlanHatch h;
					h.deck = deck;
					h.cx = cx;
					h.cy = cy;
					h.row = row;
					h.open = BoolArg(args, "open", false);
					h.way = way == "none" ? QString() : way;
					h.ladderAt = at == "auto" ? -1 : spots.indexOf(at);
					h.rampSide = side;
					plan.hatches << h;
				}
			res.changed = true;
			res.deck = roomDeck;
			res.text = QString("A door in the %1 on deck %2, %3%4%5.").arg(through).arg(roomDeck + 1).arg(RectText(r))
					.arg(out ? (through == "ceiling" ? ", out through the hull onto the roof" : ", out through the hull to the ground")
							: QString())
					.arg(way == "none" ? QString() : QString(", with a %1").arg(way));
		}
		else if(name == "add_outdoor_stairs")
		{
			PlanStair st;
			st.deck = DeckArg(plan, args);
			st.cx = IntArg(args, "x", -1);
			st.cy = IntArg(args, "y", -1);
			st.side = SideFromName(StrArg(args, "climbs"));
			if(st.side < 0)
				throw Fail{ "climbs is fore, aft, port or starboard." };
			const QString kind = StrArg(args, "kind", "stairs");
			if(kind != "stairs" && kind != "ramp")
				throw Fail{ "kind is stairs or ramp." };
			st.kind = kind == "ramp" ? "ramp" : QString();
			st.width = IntArg(args, "width", 1);
			const QString slope = StrArg(args, "slope", "normal");
			st.slope = slope == "steep" || slope == "gentle" ? slope : QString();
			if(!plan.StairOutdoor(st))
				throw Fail{ QString("Cell %1,%2 on deck %3 is not wholly outside the hull; stairs inside go between "
									"rooms (connect_decks).").arg(st.cx).arg(st.cy).arg(st.deck + 1) };
			QString why;
			if(!plan.StairFits(st, &why))
				throw Fail{ why };
			plan.stairs << st;
			res.changed = true;
			res.deck = st.deck;
			const int top = plan.StairDoor(st, true), foot = plan.StairDoor(st, false);
			res.text = QString("Outdoor %1 on deck %2 from cell %3,%4 climbing %5 over %6 cells%7.")
					.arg(kind).arg(st.deck + 1).arg(st.cx).arg(st.cy).arg(SideName(st.side)).arg(plan.StairCells(st))
					.arg(top >= 0 ? ", up to a hull door" : foot >= 0 ? ", from a hull door" : "");
		}
		else if(name == "add_hologram")
			res = AddHologram(plan, args);
		else if(name == "add_station")
			res = AddStations(plan, args);
		else if(name == "edit_station")
			res = EditStation(plan, args);
		else if(name == "add_berths")
			res = AddBerths(plan, args);
		else if(name == "set_paint")
			res = SetPaint(plan, args);
		else if(name == "paint_hull")
			res = PaintHull(plan, args);
		else if(name == "apply_style")
		{
			StylePaintMode mode = STYLEPAINT_PALETTE;
			const QString m = StrArg(args, "paint");
			if(!m.isEmpty() && !StylePaintModeFromName(m, mode))
				throw Fail{ "paint is palette, all or unpainted." };
			const StylePaintResult r = PaintPlanWithStyle(plan, StrArg(args, "style"), mode);
			if(!r.ok)
				throw Fail{ r.error };
			res.changed = true;
			res.text = QString("Applied the style %1 (%2). %3").arg(StrArg(args, "style"), StylePaintModeName(mode), r.Summary());
			if(mode == STYLEPAINT_PALETTE)
				res.text += " How to lay it on: " + r.layOn;
		}
		else if(name == "copy_paint")
		{
			const int deck = DeckArg(plan, args);
			QList<int> to;
			QString error;
			if(!TriPlan::ParseDeckRanges(StrArg(args, "toDecks"), plan.Decks(), to, error))
				throw Fail{ error };
			to.removeAll(deck);
			if(to.isEmpty())
				throw Fail{ QString("toDecks names only deck %1 itself.").arg(deck + 1) };
			const int changed = plan.CopyPaint(deck, to);
			res.changed = changed > 0;
			res.deck = deck + 1;
			res.text = QString("Copied the paint of deck %1 to %2 deck(s) (%3): %4 triangle(s) took a new colour.")
					.arg(deck + 1).arg(to.size()).arg(StrArg(args, "toDecks").trimmed()).arg(changed);
		}
		else if(name == "add_parking")
			res = AddParking(plan, args);
		else if(name == "add_weapon")
			res = AddWeapon(plan, args);
		else if(name == "remove_items")
			res = RemoveItems(plan, args);
		else if(name == "check_plan")
			res.text = CheckPlan(plan);
		else if(name == "get_plan_json")
			res = GetJson(plan);
		else if(name == "set_plan_json")
			res = SetJson(plan, args);
		else
			throw Fail{ QString("There is no tool \"%1\".").arg(name) };
	}
	catch(const Fail& f)
	{
		plan = before;
		res = PlanToolResult();
		res.ok = false;
		res.text = f.text;
	}
	return res;
}
