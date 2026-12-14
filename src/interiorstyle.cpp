//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
// shipgen - interior styles (interiorstyle.h).
//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|

#include "interiorstyle.h"
#include "triplan.h"

#include <QStringList>

namespace
{

ProcTex Tex(const char* kind, const char* c1, const char* c2, const char* c3, double wear, double density, int seed)
{
	ProcTex t;
	DefaultProcTex(kind, t);
	t.colour = QColor(c1);
	t.colour2 = QColor(c2);
	if(c3)
		t.colour3 = QColor(c3);
	t.wear = wear;
	t.density = density;
	t.seed = seed;
	return t;
}

DoorColours Doors(const char* frame, const char* steel, const char* leaf, const char* glass, const char* accent,
		const char* warn, const char* dark, const char* lamp)
{
	DoorColours d;
	d.frame = QColor(frame);
	d.steel = QColor(steel);
	d.leaf = QColor(leaf);
	d.glass = QColor(glass);
	d.accent = QColor(accent);
	d.warn = QColor(warn);
	d.dark = QColor(dark);
	d.lamp = QColor(lamp);
	return d;
}

QList<InteriorStyle> Make()
{
	QList<InteriorStyle> list;
	{
		InteriorStyle s;
		s.key = "alliance";
		s.label = "Alliance: pale grey-green, tall and practical";
		s.help = "Clean, pale grey-green walls, light tiled floors and plain pale ceilings, as the Free Planets "
				"Alliance's ships; cool white light.";
		s.wall = Tex("panels", "#c3cec7", "#93a099", 0, .08, .5, 25101);
		s.floor = Tex("tiles", "#a7b2ab", "#7f8a84", 0, .1, .5, 25102);
		s.ceiling = Tex("plaster", "#e2e8e4", "#b9c2bc", 0, 0, 1, 25103);
		s.doors = Doors("#7f8c85", "#a3aea8", "#d6ded9", "#22343a", "#4fa3c8", "#d8b13a", "#2a2f2c", "#7ad6f0");
		s.light = QColor("#eef8f2");
		s.console = "upright";
		s.trim = QColor("#8e9c95");
		s.accent = QColor("#4fa3c8");
		list << s;
	}
	{
		InteriorStyle s;
		s.key = "imperial";
		s.label = "Imperial: glossy black floors, grey panels, light strips";
		s.help = "Glossy black floors, grey wall panels with lit grooves and dark ceilings, as an Imperial star "
				"destroyer's halls; cold white light.";
		s.wall = Tex("light_panels", "#5f6368", "#26282b", "#e6eeff", 0, 1, 25201);
		s.floor = Tex("tiles", "#141518", "#2c2e33", 0, .03, .5, 25202);
		s.ceiling = Tex("panels", "#3b3e42", "#1f2124", 0, .05, 1, 25203);
		s.doors = Doors("#1c1d20", "#55595e", "#6c7075", "#0d1216", "#dfe8ff", "#c8ccd2", "#101113", "#ff4a3a");
		s.light = QColor("#f2f5ff");
		s.console = "angular";
		s.trim = QColor("#17181b");
		s.accent = QColor("#dfe8ff");
		list << s;
	}
	{
		InteriorStyle s;
		s.key = "rebel";
		s.label = "Rebel: worn beige, deck plates";
		s.help = "Worn beige panels, scuffed deck plates and ribbed ceilings, as a Rebel transport; warm light.";
		s.wall = Tex("panels", "#b7a788", "#6b604e", 0, .55, 1, 25301);
		s.floor = Tex("deck_plate", "#6e695f", "#3a3731", 0, .45, 1, 25302);
		s.ceiling = Tex("corrugated", "#8c8474", "#4d483f", 0, .35, 1, 25303);
		s.doors = Doors("#5c5446", "#8e8472", "#b3a385", "#2a2a22", "#d9822b", "#d9a032", "#262219", "#f0b04a");
		s.light = QColor("#ffe4b8");
		s.console = "starwars";
		s.trim = QColor("#6b604e");
		s.accent = QColor("#d9822b");
		list << s;
	}
	{
		InteriorStyle s;
		s.key = "federation";
		s.label = "Federation: carpet, beige and blue-grey";
		s.help = "Blue-grey carpet, beige walls and pale ceilings, as a Federation starship's decks; soft, warm light.";
		s.wall = Tex("plaster", "#d6cab2", "#a99d86", 0, .03, 1, 25401);
		s.floor = Tex("carpet", "#3c4b63", "#2e3a4f", 0, .05, 1, 25402);
		s.ceiling = Tex("panels", "#e6e0d3", "#c4bcab", 0, 0, .5, 25403);
		s.doors = Doors("#6e7c8e", "#a9a495", "#cbbfa6", "#1c2733", "#6aa8d8", "#d29a3c", "#2a2d33", "#8fd0ff");
		s.light = QColor("#fff2de");
		s.console = "curved";
		s.trim = QColor("#8d9bb0");
		s.accent = QColor("#6aa8d8");
		list << s;
	}
	{
		InteriorStyle s;
		s.key = "expanse";
		s.label = "Expanse: gunmetal, deck plates, worn";
		s.help = "Gunmetal panels, worn deck plates and dark ceilings, as a Belter or Martian ship of The Expanse; "
				"white light.";
		s.wall = Tex("panels", "#4a5056", "#23262a", 0, .6, 1, 25501);
		s.floor = Tex("deck_plate", "#3f4348", "#1f2124", 0, .5, 1, 25502);
		s.ceiling = Tex("panels", "#33373b", "#1a1c1f", 0, .4, 2, 25503);
		s.doors = Doors("#2a2d31", "#5a6066", "#5f656b", "#141a1e", "#e0b020", "#e0b020", "#141517", "#e0b020");
		s.light = QColor("#eef2f8");
		s.console = "slab";
		s.trim = QColor("#2b2e32");
		s.accent = QColor("#e0b020");
		list << s;
	}
	return list;
}

} // namespace

QList<InteriorStyle> InteriorStyles()
{
	static const QList<InteriorStyle> list = Make();
	return list;
}

QStringList InteriorStyleKeys()
{
	QStringList keys;
	for(const InteriorStyle& s : InteriorStyles())
		keys << s.key;
	return keys;
}

bool FindInteriorStyle(const QString& key, InteriorStyle& style)
{
	for(const InteriorStyle& s : InteriorStyles())
		if(s.key == key)
		{
			style = s;
			return true;
		}
	return false;
}

QString RoomInteriorStyle(const TriPlan& plan, const PlanRoom& room)
{
	const QString key = room.interiorStyle.isEmpty() ? plan.interiorStyle : room.interiorStyle;
	return key == "none" ? QString() : key;
}
