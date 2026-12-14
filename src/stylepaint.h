/*
 * stylepaint.h
 *
 * Paints a plan with a style guide look (styleguide.h): the look's palette,
 * and then each of its paints on the part of the design it is made for,
 * found by reading the plan itself, so it works on a generated plan and on a
 * hand drawn one, a building or a ship.
 */
#ifndef SHIPGEN_STYLEPAINT_H
#define SHIPGEN_STYLEPAINT_H

#include <QList>
#include <QPair>
#include <QString>
#include <functional>

class TriPlan;

enum StylePaintMode
{
	STYLEPAINT_PALETTE = 0,		// Only add the palette (the first paint becomes the base coat).
	STYLEPAINT_ALL,				// Repaint every hull triangle.
	STYLEPAINT_UNPAINTED		// Paint only the triangles that still have the base coat (paint 0).
};

// "palette", "all" or "unpainted" (also "keep"/"keepown"); false if it is none of them.
bool			StylePaintModeFromName(const QString& name, StylePaintMode& mode);
const char*		StylePaintModeName(StylePaintMode mode);

struct StylePaintResult
{
	bool	ok = false;
	QString	error;			// When not ok: why (the plan is then unchanged).
	QString	layOn;			// The style's own advice for laying the paints on by hand.
	int		palettePaints = 0;		// Paints added to (or, for the base coat, set in) the palette.
	int		triangles = 0;			// Hull triangles painted.
	// How many triangles each role went on, in the order they are laid on:
	// "base", "windows", "bands", "roof", "accent", "neon".
	QList<QPair<QString, int> >	roles;
	QString	Summary() const;		// One or two sentences for the user.
};

// Adds the style's palette to 'plan' and, unless 'mode' is STYLEPAINT_PALETTE, lays its
// paints on the hull. 'solid' (optional) says which cells are solid structures (a chimney, a
// mast, a dam): they only get the base coat, as the generator does.
StylePaintResult	PaintPlanWithStyle(TriPlan& plan, const QString& style, StylePaintMode mode,
									   const std::function<bool(int deck, int cx, int cy)>& solid = std::function<bool(int, int, int)>());

#endif
