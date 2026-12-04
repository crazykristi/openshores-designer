// Copyright (c) 2026 OpenShores

#ifndef OLDSHIPSTYLE_H
#define OLDSHIPSTYLE_H

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace OldShip
{

struct Vec3;

enum STYLE_PART
{
	STYLE_Wall = 1,
	STYLE_Armor = 2,
	STYLE_Paint = 3,
	STYLE_Glass = 4,
	STYLE_Finish = 5,
	STYLE_Trim = 6,
	STYLE_Roof = 7,
	STYLE_Keel = 8,
	STYLE_Inside = 9
};

enum CAP_KIND
{
	CAP_Flat,
	CAP_Hip,
	CAP_Dome,
	CAP_Mansard,
	CAP_Ridge,
	CAP_Terrace,
	CAP_Count
};

const int CapShapedTag = 0x1000000;

enum PAINT_SOURCE
{
	PAINT_None = 0,
	PAINT_Color = 1,
	PAINT_EmpirePrimary = 2,
	PAINT_EmpireSecondary = 3,
	PAINT_EmpireTertiary = 4,
	PAINT_SourceCount
};

enum PAINT_PATTERN
{
	PATTERN_Plain,
	PATTERN_TwoTone,
	PATTERN_Bands,
	PATTERN_StripesForeAft,
	PATTERN_StripesAthwart,
	PATTERN_Checker,
	PATTERN_Pickets,
	PATTERN_Hazard,
	PATTERN_Camo,
	PATTERN_Chevrons,
	PATTERN_Racing,
	PATTERN_Panels,
	PATTERN_Digital,
	PATTERN_Gradient,
	PATTERN_Waterline,
	PATTERN_Count
};

enum FINISH
{
	FINISH_Standard,
	FINISH_Weathered,
	FINISH_Polished,
	FINISH_Matte,
	FINISH_Metallic,
	FINISH_Brushed,
	FINISH_Count
};

enum STYLE_SCOPE
{
	SCOPE_Ship = 0,
	SCOPE_Type = 1,
	SCOPE_Deck = 2,
	SCOPE_Room = 3
};

const int WallClassic = 0;
const int WallCustomBase = 0x100;
const int WallPointsMax = 16;
const int CustomWallsMax = 64;

struct WallPoint
{
	float	out, up;
	bool	window;
	WallPoint() : out(0), up(0), window(false) {}
	WallPoint(float o, float u, bool w) : out(o), up(u), window(w) {}
};

struct StyleRule
{
	uint8_t					part;
	uint8_t					scope;
	int8_t					deck;
	uint8_t					type;
	uint8_t					number;
	std::vector<uint8_t>	value;
	StyleRule() : part(0), scope(0), deck(0), type(0), number(0) {}
	bool SamePlace(const StyleRule& o) const
	{
		return part == o.part && scope == o.scope && deck == o.deck && type == o.type && number == o.number;
	}
};

struct PaintColor
{
	uint8_t	source, r, g, b;
	PaintColor() : source(PAINT_None), r(154), g(163), b(176) {}
};

const int PatternSizeStandard = 16;

enum WINDOW_LIGHT
{
	WINDOW_Dark,
	WINDOW_Steady,
	WINDOW_Varied,
	WINDOW_Flicker,
	WINDOW_Count
};

struct StylePaint
{
	PaintColor	first, second, third;
	uint8_t		opacity;
	uint8_t		pattern;
	uint8_t		size;
	uint8_t		angle, soft, wear;
	StylePaint() : opacity(115), pattern(PATTERN_Plain), size(PatternSizeStandard), angle(0), soft(0), wear(0) {}
};

struct StyleGlass
{
	uint8_t	r, g, b, opacity;
	uint8_t	lit;
	StyleGlass() : r(26), g(51), b(87), opacity(90), lit(false) {}
};

struct StyleTrim
{
	PaintColor	color;
	uint8_t		opacity;
	float		low, high;
	StyleTrim() : opacity(217), low(3), high(4) {}
};

struct StyleInside
{
	uint8_t		wall, floor, ceiling, light;
	PaintColor	wallColor, wallSecond;
	uint8_t		wallOpacity, wallPattern;
	PaintColor	floorColor, floorSecond;
	uint8_t		floorOpacity, floorPattern;
	PaintColor	ceilingColor;
	uint8_t		ceilingOpacity;
	uint8_t		wallSize, floorSize;
	StyleInside() : wall(0), floor(0), ceiling(0), light(0), wallOpacity(200), wallPattern(PATTERN_Plain), floorOpacity(200),
			floorPattern(PATTERN_Plain), ceilingOpacity(200), wallSize(PatternSizeStandard), floorSize(PatternSizeStandard) {}
};

const int InsideWallCount = 9;
const int InsideFloorCount = 8;
const int InsideCeilingCount = 7;
const int InsideLightCount = 3;

struct StyleCap
{
	uint8_t	kind;
	float	height, reach;
	StyleCap() : kind(CAP_Flat), height(3), reach(8) {}
};

struct CustomWall
{
	std::string				name;
	std::vector<WallPoint>	points;
};

struct Style
{
	bool					wallsFollowArmor;
	std::vector<CustomWall>	customWalls;
	std::vector<StyleRule>	rules;

	Style() : wallsFollowArmor(true) {}

	bool Empty() const { return rules.empty() && customWalls.empty() && wallsFollowArmor; }
	bool Has(int part) const;

	const StyleRule* Find(int part, int deck, int type, int number) const;
	const StyleRule* FindExact(int part, int scope, int deck, int type, int number) const;
	void Set(int part, int scope, int deck, int type, int number, const std::vector<uint8_t>& value);
	bool Clear(int part, int scope, int deck, int type, int number);
	void ClearUnder(int part, int scope, int deck, int type);

	int WallOf(int deck, int type, int number) const;
	void SetWall(int scope, int deck, int type, int number, int wall);
	int ArmorOf(int deck, int type, int number, int shipArmor) const;
	void SetArmor(int scope, int deck, int type, int number, int armor);

	bool WallProfile(int deck, int type, int number, int shipArmor, std::vector<Vec3>& points, std::vector<int>& runs) const;

	bool PaintOf(int deck, int type, int number, StylePaint& paint) const;
	void SetPaint(int scope, int deck, int type, int number, const StylePaint& paint);
	bool GlassOf(int deck, int type, int number, StyleGlass& glass) const;
	void SetGlass(int scope, int deck, int type, int number, const StyleGlass& glass);
	int FinishOf(int deck, int type, int number) const;
	void SetFinish(int scope, int deck, int type, int number, int finish);
	bool TrimOf(StyleTrim& trim) const;
	void SetTrim(const StyleTrim& trim);
	bool HasLooks() const;
	bool InsideOf(int deck, int type, int number, StyleInside& inside) const;
	void SetInside(int scope, int deck, int type, int number, const StyleInside& inside);
	bool CapOf(int part, int deck, int type, int number, StyleCap& cap) const;
	void SetCap(int part, int scope, int deck, int type, int number, const StyleCap& cap);

	void Write(std::vector<uint8_t>& data) const;
	bool Parse(const uint8_t* bytes, size_t count, std::string& reason);
};

int WallPresetCount();
const char* WallPresetName(int wall);
const char* WallPresetNote(int wall);
std::vector<WallPoint> WallPresetPoints(int wall);
int ArmorTier(int armor);
std::vector<WallPoint> WallVariant(const std::vector<WallPoint>& points, int tier);
bool IsWallSound(const std::vector<WallPoint>& points);
const char* PatternName(int pattern);
const char* FinishName(int finish);
const char* CapName(int kind);
const char* InsideWallName(int wall);
const char* InsideFloorName(int floor);
const char* InsideCeilingName(int ceiling);
const char* InsideLightName(int light);
int InsideWallTile(int wall);
int InsideFloorTile(int floor);
int InsideCeilingTile(int ceiling);
double CapHeightAt(const StyleCap& cap, double distance);
bool PaintSecond(const StylePaint& paint, double x, double y, double height, int deck, bool flat);

}

#endif
