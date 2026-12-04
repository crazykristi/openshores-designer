// Copyright (c) 2026 OpenShores

#include "oldshipstyle.h"

#include "model.h"
#include <cmath>

namespace OldShip
{

namespace
{

struct Preset
{
	const char*	name;
	const char*	note;
	int			count;
	float		pts[8][3];
};

const Preset Presets[] =
{
	{ "Classic", "The original wall. Its look depends on armor.", 0, { { 0, 0, 0 } } },
	{ "Slab", "Flat plate.", 2, { { 0, 0, 0 }, { 0, 8, 0 } } },
	{ "Slit", "Flat plate with a slit window.", 4, { { 0, 0, 0 }, { 0, 3.5f, 1 }, { 0, 5, 0 }, { 0, 8, 0 } } },
	{ "Gallery", "Tall windows.", 4, { { 0, 0, 0 }, { 1, 1, 1 }, { 1, 7, 0 }, { 0, 8, 0 } } },
	{ "Bunker", "Thick plate and a small window at eye level.", 6,
		{ { 0, 0, 0 }, { 1, 1, 0 }, { 1, 4.2f, 1 }, { 1, 5, 0 }, { 1, 7, 0 }, { 0, 8, 0 } } },
	{ "Tumblehome", "Leans in toward the top.", 5,
		{ { 0, 0, 0 }, { 2, 1, 0 }, { 1.6f, 4, 1 }, { .7f, 6.5f, 0 }, { 0, 8, 0 } } },
	{ "Flare", "Leans out.", 6,
		{ { 0, 0, 0 }, { .4f, 1.5f, 0 }, { 1, 4.5f, 1 }, { 2, 6.5f, 0 }, { 2, 7.3f, 0 }, { 0, 8, 0 } } },
	{ "Chine", "Two flat faces with a sharp edge between them.", 3, { { 0, 0, 0 }, { 2, 4, 0 }, { 0, 8, 0 } } },
	{ "Prow", "Like Chine, but the middle is a window.", 4, { { 0, 0, 0 }, { 1.5f, 3, 1 }, { 1.5f, 5, 0 }, { 0, 8, 0 } } },
	{ "Round", "Rounded, window in the middle.", 6,
		{ { 0, 0, 0 }, { .9f, .8f, 0 }, { 1.7f, 2.4f, 1 }, { 1.7f, 5.6f, 0 }, { .9f, 7.2f, 0 }, { 0, 8, 0 } } },
	{ "Blister", "All glass.", 6,
		{ { 0, 0, 1 }, { 1.2f, 1, 1 }, { 2, 3, 1 }, { 2, 5, 1 }, { 1.2f, 7, 1 }, { 0, 8, 1 } } },
	{ "Strake", "Recessed window between two armor belts.", 8,
		{ { 0, 0, 0 }, { 1, .6f, 0 }, { 1, 3, 0 }, { .4f, 3, 1 }, { .4f, 5, 0 }, { 1, 5, 0 }, { 1, 7.4f, 0 }, { 0, 8, 0 } } },
	{ "Overhang", "Straight wall with a brow over the window.", 6,
		{ { 0, 0, 0 }, { 0, 4.5f, 1 }, { 0, 5.5f, 0 }, { 1.6f, 6.2f, 0 }, { 1.6f, 7.5f, 0 }, { 0, 8, 0 } } },
	{ "Skirt", "Wide base, thin wall above it.", 6,
		{ { 0, 0, 0 }, { 2, .5f, 0 }, { 2, 1.5f, 0 }, { .5f, 2.5f, 1 }, { .5f, 6.5f, 0 }, { 0, 8, 0 } } },
};
const int PresetCount = (int)(sizeof(Presets) / sizeof(Presets[0]));

bool HasWindow(const std::vector<WallPoint>& points)
{
	for(size_t i = 0; i + 1 < points.size(); i++)
		if(points[i].window)
			return true;
	return false;
}

void Put8(std::vector<uint8_t>& d, uint32_t v)
{
	d.push_back((uint8_t)v);
}

void Put16(std::vector<uint8_t>& d, uint32_t v)
{
	d.push_back((uint8_t)(v >> 8));
	d.push_back((uint8_t)v);
}

struct In
{
	const uint8_t*	p;
	size_t			left;
	bool			bad;
	In(const uint8_t* bytes, size_t count) : p(bytes), left(count), bad(false) {}
	uint32_t U8()
	{
		if(left < 1)
		{
			bad = true;
			return 0;
		}
		left--;
		return *p++;
	}
	uint32_t U16()
	{
		uint32_t hi = U8();
		return (hi << 8) | U8();
	}
};

const uint8_t Magic[4] = { 'O', 'S', 'S', 'T' };
const uint8_t RecordVersion = 1;

}

int WallPresetCount()
{
	return PresetCount;
}

const char* WallPresetName(int wall)
{
	return wall >= 0 && wall < PresetCount ? Presets[wall].name : "";
}

const char* WallPresetNote(int wall)
{
	return wall >= 0 && wall < PresetCount ? Presets[wall].note : "";
}

std::vector<WallPoint> WallPresetPoints(int wall)
{
	std::vector<WallPoint> points;
	if(wall > 0 && wall < PresetCount)
		for(int i = 0; i < Presets[wall].count; i++)
			points.push_back(WallPoint(Presets[wall].pts[i][0], Presets[wall].pts[i][1], Presets[wall].pts[i][2] != 0));
	return points;
}

int ArmorTier(int armor)
{
	return armor <= 1 ? 0 : armor <= 3 ? 1 : armor <= 6 ? 2 : armor <= 8 ? 3 : 4;
}

std::vector<WallPoint> WallVariant(const std::vector<WallPoint>& pts, int tier)
{
	int n = (int)pts.size() - 1;
	if(tier == 2 || n < 1 || !HasWindow(pts))
		return pts;
	std::vector<WallPoint> out;
	if(tier == 0 || tier == 4)
	{
		for(int i = 0; i <= n; i++)
			out.push_back(WallPoint(pts[i].out, pts[i].up, tier == 0));
		return out;
	}
	if(tier == 1)
	{
		for(int i = 0; i <= n; i++)
		{
			bool near = i > 0 && i < n && (pts[i - 1].window || (i + 1 < n && pts[i + 1].window));
			out.push_back(WallPoint(pts[i].out, pts[i].up, pts[i].window || near));
		}
		return out;
	}
	int i = 0;
	while(i < n)
	{
		if(!pts[i].window)
		{
			out.push_back(WallPoint(pts[i].out, pts[i].up, false));
			i++;
			continue;
		}
		int j = i;
		while(j < n && pts[j].window)
			j++;
		std::vector<double> len;
		double total = 0;
		for(int k = i; k < j; k++)
		{
			double l = sqrt((double)(pts[k + 1].out - pts[k].out) * (pts[k + 1].out - pts[k].out)
					+ (double)(pts[k + 1].up - pts[k].up) * (pts[k + 1].up - pts[k].up));
			len.push_back(l);
			total += l;
		}
		double lo = total * .3, hi = total * .7;
		double at = 0;
		for(int k = i; k < j; k++)
		{
			const WallPoint& a = pts[k];
			const WallPoint& c = pts[k + 1];
			double l = len[k - i];
			out.push_back(WallPoint(a.out, a.up, at >= lo && at < hi));
			if(lo > at && lo < at + l)
			{
				double t = l > 0 ? (lo - at) / l : 0;
				out.push_back(WallPoint((float)(a.out + (c.out - a.out) * t), (float)(a.up + (c.up - a.up) * t), true));
			}
			if(hi > at && hi < at + l)
			{
				double t = l > 0 ? (hi - at) / l : 0;
				out.push_back(WallPoint((float)(a.out + (c.out - a.out) * t), (float)(a.up + (c.up - a.up) * t), false));
			}
			at += l;
		}
		i = j;
	}
	out.push_back(WallPoint(pts[n].out, pts[n].up, false));
	return out;
}

bool IsWallSound(const std::vector<WallPoint>& points)
{
	size_t n = points.size();
	if(n < 2 || n > (size_t)WallPointsMax)
		return false;
	if(fabs(points[0].out) > 0.001 || fabs(points[0].up) > 0.001 || fabs(points[n - 1].out) > 0.001
			|| fabs(points[n - 1].up - 8.0) > 0.001)
		return false;
	for(size_t i = 0; i < n; i++)
	{
		if(!(points[i].out >= -0.001 && points[i].out <= 4.001 && points[i].up >= -0.001 && points[i].up <= 8.001))
			return false;
		if(i && points[i].up < points[i - 1].up - 0.001)
			return false;
	}
	return true;
}

bool Style::Has(int part) const
{
	for(size_t i = 0; i < rules.size(); i++)
		if(rules[i].part == part)
			return true;
	return false;
}

const StyleRule* Style::FindExact(int part, int scope, int deck, int type, int number) const
{
	for(size_t i = 0; i < rules.size(); i++)
	{
		const StyleRule& r = rules[i];
		if(r.part != part || r.scope != scope)
			continue;
		if(scope == SCOPE_Ship || (scope == SCOPE_Type && r.type == type) || (scope == SCOPE_Deck && r.deck == deck)
				|| (scope == SCOPE_Room && r.deck == deck && r.type == type && r.number == number))
			return &r;
	}
	return 0;
}

const StyleRule* Style::Find(int part, int deck, int type, int number) const
{
	for(int scope = SCOPE_Room; scope >= SCOPE_Ship; scope--)
	{
		const StyleRule* r = FindExact(part, scope, deck, type, number);
		if(r)
			return r;
	}
	return 0;
}

bool Style::Clear(int part, int scope, int deck, int type, int number)
{
	const StyleRule* found = FindExact(part, scope, deck, type, number);
	if(!found)
		return false;
	rules.erase(rules.begin() + (found - &rules[0]));
	return true;
}

void Style::ClearUnder(int part, int scope, int deck, int type)
{
	for(size_t i = rules.size(); i-- > 0;)
	{
		const StyleRule& r = rules[i];
		if(r.part != part || r.scope <= scope)
			continue;
		bool under = scope == SCOPE_Ship || (r.scope == SCOPE_Room && ((scope == SCOPE_Type && r.type == type)
				|| (scope == SCOPE_Deck && r.deck == deck)));
		if(under)
			rules.erase(rules.begin() + i);
	}
}

void Style::Set(int part, int scope, int deck, int type, int number, const std::vector<uint8_t>& value)
{
	Clear(part, scope, deck, type, number);
	StyleRule r;
	r.part = (uint8_t)part;
	r.scope = (uint8_t)scope;
	r.deck = (int8_t)(scope == SCOPE_Deck || scope == SCOPE_Room ? deck : 0);
	r.type = (uint8_t)(scope == SCOPE_Type || scope == SCOPE_Room ? type : 0);
	r.number = (uint8_t)(scope == SCOPE_Room ? number : 0);
	r.value = value;
	rules.push_back(r);
}

int Style::WallOf(int deck, int type, int number) const
{
	const StyleRule* r = Find(STYLE_Wall, deck, type, number);
	return r && r->value.size() >= 2 ? (r->value[0] << 8) | r->value[1] : WallClassic;
}

void Style::SetWall(int scope, int deck, int type, int number, int wall)
{
	std::vector<uint8_t> value;
	Put16(value, (uint32_t)wall);
	Set(STYLE_Wall, scope, deck, type, number, value);
}

int Style::ArmorOf(int deck, int type, int number, int shipArmor) const
{
	const StyleRule* r = Find(STYLE_Armor, deck, type, number);
	return r && !r->value.empty() ? r->value[0] : shipArmor;
}

void Style::SetArmor(int scope, int deck, int type, int number, int armor)
{
	Set(STYLE_Armor, scope, deck, type, number, std::vector<uint8_t>(1, (uint8_t)(armor < 0 ? 0 : armor > 10 ? 10 : armor)));
}

bool Style::WallProfile(int deck, int type, int number, int shipArmor, std::vector<Vec3>& points, std::vector<int>& runs) const
{
	int wall = WallOf(deck, type, number);
	std::vector<WallPoint> pts;
	if(wall >= WallCustomBase)
	{
		if(wall - WallCustomBase >= (int)customWalls.size())
			return false;
		pts = customWalls[wall - WallCustomBase].points;
	}
	else
	{
		pts = WallPresetPoints(wall);
		if(!pts.empty() && wallsFollowArmor)
		{
			int tier = ArmorTier(ArmorOf(deck, type, number, shipArmor));
			pts = WallVariant(pts, type == 2 && tier > 3 ? 3 : tier);
		}
	}
	if(!IsWallSound(pts))
		return false;
	points.clear();
	runs.clear();
	for(size_t i = 0; i < pts.size(); i++)
	{
		points.push_back(Vec3(pts[i].out, 0, pts[i].up));
		runs.push_back(i + 1 < pts.size() ? (pts[i].window ? WT_Window : WT_Plate) : WT_None);
	}
	return true;
}

const char* PatternName(int pattern)
{
	static const char* const names[PATTERN_Count] = { "Plain", "Two-Tone", "Bands", "Stripes Fore And Aft",
			"Stripes Athwartships", "Checker", "Pickets", "Hazard", "Camo", "Chevrons", "Racing Stripe", "Panel Lines",
			"Digital Camo", "Gradient", "Waterline" };
	return pattern >= 0 && pattern < PATTERN_Count ? names[pattern] : "";
}

const char* FinishName(int finish)
{
	static const char* const names[FINISH_Count] = { "Standard", "Weathered", "Polished", "Matte", "Metallic", "Brushed" };
	return finish >= 0 && finish < FINISH_Count ? names[finish] : "";
}

bool PaintSecond(const StylePaint& paint, double x, double y, double height, int deck, bool flat)
{
	double stripe = 2 * GridUnit;
	switch(paint.pattern)
	{
	case PATTERN_TwoTone: return !flat && height >= 4.0;
	case PATTERN_Bands: return !flat && ((int)floor(height / 2.0) & 1) != 0;
	case PATTERN_StripesForeAft: return ((int)floor(x / stripe) & 1) != 0;
	case PATTERN_StripesAthwart: return ((int)floor(y / stripe) & 1) != 0;
	case PATTERN_Checker: return (((int)floor(x / stripe) + (int)floor(y / stripe) + deck) & 1) != 0;
	default: return false;
	}
}

const char* CapName(int kind)
{
	static const char* const names[CAP_Count] = { "Flat", "Hip", "Dome", "Mansard", "Ridge", "Terrace" };
	return kind >= 0 && kind < CAP_Count ? names[kind] : "";
}

double CapHeightAt(const StyleCap& cap, double distance)
{
	double reach = cap.reach < 0.5 ? 0.5 : cap.reach;
	double t = distance / reach < 1.0 ? distance / reach : 1.0;
	switch(cap.kind)
	{
	case CAP_Hip: return cap.height * t;
	case CAP_Dome: return cap.height * sqrt(1 - (1 - t) * (1 - t));
	case CAP_Mansard: return cap.height * (t / .3 < 1.0 ? t / .3 : 1.0);
	case CAP_Ridge: return cap.height * distance / reach;
	case CAP_Terrace: return cap.height * ceil(t * 3 - .000001) / 3;
	default: return 0;
	}
}

static void PutColor(std::vector<uint8_t>& v, const PaintColor& c);
static PaintColor GetColor(const std::vector<uint8_t>& v, size_t at);

const char* InsideWallName(int wall)
{
	static const char* const names[InsideWallCount] = { "By Room Type", "Finished", "Cargo", "Equipment", "Hull Plate",
			"Deck Grating", "Ceiling Panels", "Ribbed", "Top Plate" };
	return wall >= 0 && wall < InsideWallCount ? names[wall] : "";
}

const char* InsideFloorName(int floor)
{
	static const char* const names[InsideFloorCount] = { "Deck Grating", "Hull Plate", "Cargo Deck", "Panels", "Top Plate",
			"Tread", "Wall Panel", "Equipment Panel" };
	return floor >= 0 && floor < InsideFloorCount ? names[floor] : "";
}

const char* InsideCeilingName(int ceiling)
{
	static const char* const names[InsideCeilingCount] = { "As Built", "Panels", "Hull Plate", "Deck Grating", "Wall Panel",
			"Cargo", "Equipment Panel" };
	return ceiling >= 0 && ceiling < InsideCeilingCount ? names[ceiling] : "";
}

const char* InsideLightName(int light)
{
	static const char* const names[InsideLightCount] = { "Bright", "Dim", "Dark" };
	return light >= 0 && light < InsideLightCount ? names[light] : "";
}

int InsideWallTile(int wall)
{
	static const int tiles[InsideWallCount] = { -1, ST_IntWallFinished, ST_IntWallCargo, ST_IntWallEquipment, ST_HullWall,
			ST_IntFloor, ST_IntCeiling, ST_StairTread, ST_HullTop };
	return wall >= 0 && wall < InsideWallCount ? tiles[wall] : -1;
}

int InsideFloorTile(int floor)
{
	static const int tiles[InsideFloorCount] = { ST_IntFloor, ST_HullBottom, ST_IntWallCargo, ST_IntCeiling, ST_HullTop,
			ST_StairTread, ST_IntWallFinished, ST_IntWallEquipment };
	return floor >= 0 && floor < InsideFloorCount ? tiles[floor] : (int)ST_IntFloor;
}

int InsideCeilingTile(int ceiling)
{
	static const int tiles[InsideCeilingCount] = { -1, ST_IntCeiling, ST_HullTop, ST_IntFloor, ST_IntWallFinished,
			ST_IntWallCargo, ST_IntWallEquipment };
	return ceiling >= 0 && ceiling < InsideCeilingCount ? tiles[ceiling] : -1;
}

bool Style::InsideOf(int deck, int type, int number, StyleInside& inside) const
{
	const StyleRule* r = Find(STYLE_Inside, deck, type, number);
	if(!r || r->value.size() < 29)
		return false;
	const std::vector<uint8_t>& v = r->value;
	inside.wall = v[0] < InsideWallCount ? v[0] : 0;
	inside.floor = v[1] < InsideFloorCount ? v[1] : 0;
	inside.ceiling = v[2] < InsideCeilingCount ? v[2] : 0;
	inside.light = v[3] < InsideLightCount ? v[3] : 0;
	inside.wallColor = GetColor(v, 4);
	inside.wallSecond = GetColor(v, 8);
	inside.wallOpacity = v[12];
	inside.wallPattern = v[13] < PATTERN_Count ? v[13] : (uint8_t)PATTERN_Plain;
	inside.floorColor = GetColor(v, 14);
	inside.floorSecond = GetColor(v, 18);
	inside.floorOpacity = v[22];
	inside.floorPattern = v[23] < PATTERN_Count ? v[23] : (uint8_t)PATTERN_Plain;
	inside.ceilingColor = GetColor(v, 24);
	inside.ceilingOpacity = v[28];
	inside.wallSize = v.size() > 29 && v[29] ? v[29] : (uint8_t)PatternSizeStandard;
	inside.floorSize = v.size() > 30 && v[30] ? v[30] : (uint8_t)PatternSizeStandard;
	return true;
}

void Style::SetInside(int scope, int deck, int type, int number, const StyleInside& inside)
{
	std::vector<uint8_t> v;
	v.push_back(inside.wall);
	v.push_back(inside.floor);
	v.push_back(inside.ceiling);
	v.push_back(inside.light);
	PutColor(v, inside.wallColor);
	PutColor(v, inside.wallSecond);
	v.push_back(inside.wallOpacity);
	v.push_back(inside.wallPattern);
	PutColor(v, inside.floorColor);
	PutColor(v, inside.floorSecond);
	v.push_back(inside.floorOpacity);
	v.push_back(inside.floorPattern);
	PutColor(v, inside.ceilingColor);
	v.push_back(inside.ceilingOpacity);
	v.push_back(inside.wallSize);
	v.push_back(inside.floorSize);
	Set(STYLE_Inside, scope, deck, type, number, v);
}

bool Style::CapOf(int part, int deck, int type, int number, StyleCap& cap) const
{
	const StyleRule* r = Find(part, deck, type, number);
	if(!r || r->value.size() < 3 || r->value[0] >= CAP_Count)
		return false;
	cap.kind = r->value[0];
	cap.height = r->value[1] / 10.0f;
	cap.reach = r->value[2] / 5.0f;
	return cap.kind != CAP_Flat;
}

void Style::SetCap(int part, int scope, int deck, int type, int number, const StyleCap& cap)
{
	std::vector<uint8_t> v;
	v.push_back(cap.kind);
	v.push_back((uint8_t)lround((cap.height < 0 ? 0 : cap.height > 25 ? 25 : cap.height) * 10));
	v.push_back((uint8_t)lround((cap.reach < 0.5f ? 0.5f : cap.reach > 50 ? 50 : cap.reach) * 5));
	Set(part, scope, deck, type, number, v);
}

bool Style::HasLooks() const
{
	return Has(STYLE_Paint) || Has(STYLE_Glass) || Has(STYLE_Finish) || Has(STYLE_Trim);
}

static void PutColor(std::vector<uint8_t>& v, const PaintColor& c)
{
	v.push_back(c.source);
	v.push_back(c.r);
	v.push_back(c.g);
	v.push_back(c.b);
}

static PaintColor GetColor(const std::vector<uint8_t>& v, size_t at)
{
	PaintColor c;
	c.source = v[at] < PAINT_SourceCount ? v[at] : (uint8_t)PAINT_None;
	c.r = v[at + 1];
	c.g = v[at + 2];
	c.b = v[at + 3];
	return c;
}

bool Style::PaintOf(int deck, int type, int number, StylePaint& paint) const
{
	const StyleRule* r = Find(STYLE_Paint, deck, type, number);
	if(!r || r->value.size() < 10)
		return false;
	paint.first = GetColor(r->value, 0);
	paint.second = GetColor(r->value, 4);
	paint.opacity = r->value[8];
	paint.pattern = r->value[9] < PATTERN_Count ? r->value[9] : (uint8_t)PATTERN_Plain;
	paint.size = r->value.size() > 10 && r->value[10] ? r->value[10] : (uint8_t)PatternSizeStandard;
	if(r->value.size() > 17)
	{
		paint.third = GetColor(r->value, 11);
		paint.angle = r->value[15] > 180 ? 180 : r->value[15];
		paint.soft = r->value[16] > 100 ? 100 : r->value[16];
		paint.wear = r->value[17] > 100 ? 100 : r->value[17];
	}
	return paint.first.source != PAINT_None;
}

void Style::SetPaint(int scope, int deck, int type, int number, const StylePaint& paint)
{
	std::vector<uint8_t> v;
	PutColor(v, paint.first);
	PutColor(v, paint.second);
	v.push_back(paint.opacity);
	v.push_back(paint.pattern);
	v.push_back(paint.size);
	PutColor(v, paint.third);
	v.push_back(paint.angle);
	v.push_back(paint.soft);
	v.push_back(paint.wear);
	Set(STYLE_Paint, scope, deck, type, number, v);
}

bool Style::GlassOf(int deck, int type, int number, StyleGlass& glass) const
{
	const StyleRule* r = Find(STYLE_Glass, deck, type, number);
	if(!r || r->value.size() < 5)
		return false;
	glass.r = r->value[0];
	glass.g = r->value[1];
	glass.b = r->value[2];
	glass.opacity = r->value[3];
	glass.lit = r->value[4] < WINDOW_Count ? r->value[4] : (uint8_t)WINDOW_Steady;
	return true;
}

void Style::SetGlass(int scope, int deck, int type, int number, const StyleGlass& glass)
{
	std::vector<uint8_t> v;
	v.push_back(glass.r);
	v.push_back(glass.g);
	v.push_back(glass.b);
	v.push_back(glass.opacity);
	v.push_back(glass.lit);
	Set(STYLE_Glass, scope, deck, type, number, v);
}

int Style::FinishOf(int deck, int type, int number) const
{
	const StyleRule* r = Find(STYLE_Finish, deck, type, number);
	return r && !r->value.empty() && r->value[0] < FINISH_Count ? r->value[0] : (int)FINISH_Standard;
}

void Style::SetFinish(int scope, int deck, int type, int number, int finish)
{
	Set(STYLE_Finish, scope, deck, type, number, std::vector<uint8_t>(1, (uint8_t)finish));
}

bool Style::TrimOf(StyleTrim& trim) const
{
	const StyleRule* r = FindExact(STYLE_Trim, SCOPE_Ship, 0, 0, 0);
	if(!r || r->value.size() < 7)
		return false;
	trim.color = GetColor(r->value, 0);
	trim.opacity = r->value[4];
	trim.low = r->value[5] / 10.0f;
	trim.high = r->value[6] / 10.0f;
	return trim.color.source != PAINT_None;
}

void Style::SetTrim(const StyleTrim& trim)
{
	std::vector<uint8_t> v;
	PutColor(v, trim.color);
	v.push_back(trim.opacity);
	v.push_back((uint8_t)lround(trim.low * 10));
	v.push_back((uint8_t)lround(trim.high * 10));
	Set(STYLE_Trim, SCOPE_Ship, 0, 0, 0, v);
}

void Style::Write(std::vector<uint8_t>& d) const
{
	if(Empty())
		return;
	for(int i = 0; i < 4; i++)
		d.push_back(Magic[i]);
	Put8(d, RecordVersion);
	Put8(d, wallsFollowArmor ? 1 : 0);
	Put16(d, (uint32_t)customWalls.size());
	for(size_t i = 0; i < customWalls.size(); i++)
	{
		const CustomWall& w = customWalls[i];
		size_t nameLen = w.name.size() > 40 ? 40 : w.name.size();
		Put8(d, (uint32_t)nameLen);
		for(size_t k = 0; k < nameLen; k++)
			d.push_back((uint8_t)w.name[k]);
		Put8(d, (uint32_t)w.points.size());
		for(size_t k = 0; k < w.points.size(); k++)
		{
			Put16(d, (uint32_t)lround(w.points[k].out * 100));
			Put16(d, (uint32_t)lround(w.points[k].up * 100));
			Put8(d, w.points[k].window ? 1 : 0);
		}
	}
	Put16(d, (uint32_t)rules.size());
	for(size_t i = 0; i < rules.size(); i++)
	{
		const StyleRule& r = rules[i];
		Put8(d, r.part);
		Put8(d, r.scope);
		Put8(d, (uint8_t)r.deck);
		Put8(d, r.type);
		Put8(d, r.number);
		size_t len = r.value.size() > 255 ? 255 : r.value.size();
		Put8(d, (uint32_t)len);
		for(size_t k = 0; k < len; k++)
			d.push_back(r.value[k]);
	}
}

bool Style::Parse(const uint8_t* bytes, size_t count, std::string& why)
{
	*this = Style();
	if(count < 6 || bytes[0] != Magic[0] || bytes[1] != Magic[1] || bytes[2] != Magic[2] || bytes[3] != Magic[3])
	{
		why = "Unexpected data after the design.";
		return false;
	}
	In in(bytes + 4, count - 4);
	uint32_t version = in.U8();
	if(version != RecordVersion)
	{
		why = "The style record version is not supported.";
		return false;
	}
	wallsFollowArmor = (in.U8() & 1) != 0;
	uint32_t walls = in.U16();
	if(walls > (uint32_t)CustomWallsMax)
		in.bad = true;
	for(uint32_t i = 0; i < walls && !in.bad; i++)
	{
		CustomWall w;
		uint32_t nameLen = in.U8();
		for(uint32_t k = 0; k < nameLen && !in.bad; k++)
			w.name.push_back((char)in.U8());
		uint32_t points = in.U8();
		for(uint32_t k = 0; k < points && !in.bad; k++)
		{
			WallPoint p;
			p.out = in.U16() / 100.0f;
			p.up = in.U16() / 100.0f;
			p.window = in.U8() != 0;
			w.points.push_back(p);
		}
		customWalls.push_back(w);
	}
	uint32_t ruleCount = in.bad ? 0 : in.U16();
	for(uint32_t i = 0; i < ruleCount && !in.bad; i++)
	{
		StyleRule r;
		r.part = (uint8_t)in.U8();
		r.scope = (uint8_t)in.U8();
		r.deck = (int8_t)in.U8();
		r.type = (uint8_t)in.U8();
		r.number = (uint8_t)in.U8();
		uint32_t len = in.U8();
		for(uint32_t k = 0; k < len && !in.bad; k++)
			r.value.push_back((uint8_t)in.U8());
		rules.push_back(r);
	}
	if(in.bad || in.left != 0)
	{
		*this = Style();
		why = "The style record is damaged.";
		return false;
	}
	return true;
}

}
