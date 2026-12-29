/*
 * sketch.h
 *
 * A quick, simplified picture of a plan: every deck a flat slab in its
 * outline, the building pieces and parts at their leanest, in the plan's own
 * paint colours. No engine, no 3D card: it is drawn in a few milliseconds, so
 * that the Generate window can show a design's shape and colours while its
 * settings are changed. What the build adds is not in it: slopes between the
 * decks, windows, textures and fine detail.
 */
#ifndef SHIPGEN_SKETCH_H
#define SHIPGEN_SKETCH_H

#include <QColor>
#include <QImage>
#include <QList>
#include <QString>
#include <QVector3D>
#include <QVector>

#include "triplan.h"

struct SketchFace
{
	QVector3D	a, b, c;		// Plan space, feet: x fore, y port, z up.
	QRgb		colour = 0;
	bool		lit = false;	// Shines by itself: not shaded.
};

// A colour of the design and how much of what is seen has it.
struct SketchColour
{
	QString	name;
	QColor	colour;
	double	share = 0;			// 0 to 1.
};

struct PlanSketch
{
	QVector<SketchFace>	faces;
	QList<SketchColour>	colours;		// The most used first.
	QVector3D	low, high;				// The box round it all.
	bool IsEmpty() const { return faces.isEmpty(); }
};

PlanSketch	MakePlanSketch(const TriPlan& plan);
// The sketch seen from 'yaw' degrees (0: from ahead, 90: from port) and
// 'pitch' degrees above, filling the picture at zoom 1.
QImage		DrawPlanSketch(const PlanSketch& sketch, const QSize& size, double yaw, double pitch, double zoom = 1,
				const QColor& back = QColor(18, 20, 26));

#endif
