/*
 * plangen.h
 *
 * Generating a design from a seed, a style and a purpose (#11 buildings,
 * #12 ships). The generator writes a normal triangle plan (triplan.h), which
 * opens in the designer and is changed like anything drawn by hand; the
 * build, furnishing and checks after it are the usual ones.
 *
 * A style says, deck by deck, where the hull is (outlines in cells), where
 * the corridors run, where the stairs or ladders go and where the way in is.
 * The rest is the same for every style: rooms are cut off the corridors,
 * each with a door onto one, windows go on the outside walls, the decks are
 * joined, and the hull is painted from a look of the style guide
 * (styleguide.h). Several seeds are tried: each plan is scored on its own,
 * and the best few are built and checked with the engine's report.
 *
 * The same seed and settings always give the same plan. The styles are
 * written against a small set of calls (StyleCanvas in plangen.cpp), the
 * ones a Lua style will get (#20).
 */
#ifndef SHIPGEN_PLANGEN_H
#define SHIPGEN_PLANGEN_H

#include <QList>
#include <QSharedPointer>
#include <QString>
#include <QStringList>
#include <functional>

#include "triplan.h"

class AuDesign;

struct PlanGenSettings
{
	QString	kind = "building";	// "building" or "ship".
	QString	style;				// PlanGenStyles(kind); empty: the kind's first.
	// What it is for: a building template (AllBuildingTemplates) or a ship
	// template (AllTemplates); empty: the style's own.
	QString	purpose;
	quint32	seed = 1;
	double	lengthFeet = 0;		// Along x (fore and aft); 0: the style's.
	double	widthFeet = 0;		// Along y; 0: the style's.
	int		decks = 0;			// Floors or decks; 0: the style's.
	// How many of a style's elements: towers on a building's base, wings of
	// a courtyard building (2 to 4), a ship's engine pods or wings. -1: the
	// style picks from the seed.
	int		towers = -1;
	int		wings = -1;
	// A look from the style guide (StyleGuideStyles); empty: the style's
	// own. A building takes its paint and its shape from it (setbacks,
	// corners, what stands on the roofs); a ship its paint, and its
	// consoles when 'console' is empty.
	QString	look;
	// Ships: how the stations look (BridgeStyles in names.h: "hazeron" for
	// the game's swivel chairs, or an integrated desk style); empty: those
	// that suit the look, else the style's own.
	QString	console;
	// Ships: vehicle bays (the user, 2026-12-01). "" the style's own (the
	// carrier's fighter hangars, the dropship's ground bay), "none",
	// "ground" (a bay on the lowest deck with a ramp, for bikes, SUVs and
	// APCs), "fighters" (bays with a bay door out into space, a mirrored
	// pair where they fit) or "both".
	QString	bays;
	// Fighter bays with a space vehicle launcher beside the vehicle spot and
	// a recovery runway out of the bay door, instead of only the door.
	bool	launchers = false;
	// Ships: what the ship has (the Generate dialog's ticks; the user,
	// 2026-12-01). A transporter room with its console and pads; a sick bay
	// with its medic station; a weapon bay with fire control and the weapons
	// it runs; shields. Each false: none, and its station and system left
	// out of the build (TriPlan::leaveOut "transporter", "medic",
	// "firecontrol", "shield").
	bool	transporter = true;
	bool	sickBay = true;
	bool	weapons = true;
	bool	shields = true;
	// The style's proportions kept (the user, 2026-12-02): a length or width
	// set has the style drawn at its own size and scaled to it, its parts
	// (pods, hangars, decks) growing with it; the Generate dialog keeps the
	// length, width and decks in the style's ideal ratio. false: the parts
	// keep their size and the hull is stretched round them, which can come
	// out odd.
	bool	scaleParts = true;
	// Direction signs and deck plans (#29, wayfinding.h) by the lifts,
	// ladders and stairs, and signs where halls branch.
	bool	signs = true;
	int		tries = 6;			// Seeds tried: seed, seed + 1, ...
	int		builds = 2;			// The best plans (by their own score) built and checked; 0: none.
	// Keep each built plan's blueprint in the result's options (to show
	// them, so that the user can choose one).
	bool	keepDesigns = false;
};

struct PlanGenStyle
{
	QString	kind;
	QString	key;
	QString	label;
	QString	description;
	QString	purpose;			// The purpose it suits best.
	QString	look;				// Its paint (StyleGuideStyles), or empty for plain ship paint.
	QString	console;			// Ships: its consoles (BridgeStyles).
};
// The styles of a kind ("building" or "ship"), or of both.
QList<PlanGenStyle>	PlanGenStyles(const QString& kind = QString());
// A style's own size for a seed, its ideal proportions: length (x) and
// width (y) in feet and its decks. False for a style not known.
bool	PlanGenStyleSize(const QString& kind, const QString& style, quint32 seed, double& lengthFeet, double& widthFeet,
		int& decks);

struct PlanGenResult
{
	bool		ok = false;
	QString		error;			// When not ok.
	TriPlan		plan;
	quint32		seed = 0;		// The seed the plan came from.
	double		score = 0;		// Lower is better.
	QStringList	notes;			// How it was made and how each try scored.
	QStringList	warnings;		// From the build check of the chosen plan.
	// Every plan that was built and checked, the best first (the chosen one
	// is the first): to choose another.
	struct Option
	{
		TriPlan		plan;
		quint32		seed = 0;
		double		score = 0;
		int			errors = 0;
		QString		summary;
		QStringList	warnings;
		QSharedPointer<AuDesign>	design;		// With keepDesigns.
	};
	QList<Option>	options;
};

// Makes the plan. 'progress', if given, is told how far it is (step, steps)
// and what it is doing; it may return false to stop early (the best plan so
// far is kept).
PlanGenResult	GeneratePlan(const PlanGenSettings& settings,
		const std::function<bool(int, int, const QString&)>& progress = std::function<bool(int, int, const QString&)>());

#endif
