//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
// shipgen designer - what each way of making a window does, in words and in
// a small cross-section.
//
// The words are what the build really does (planbuild.cpp: the window jig
// cut, HullWindow's recess, press and faces, the screens, the ceiling
// windows); the picture is a cut through the wall and the hull at the window,
// the inside of the ship on the left and the outside on the right (for a
// ceiling window turned: inside below, outside above).
//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|

#ifndef SHIPGEN_WINDOWHELP_H
#define SHIPGEN_WINDOWHELP_H

#include <QString>
#include <QWidget>

class TriPlan;

// The way a wall window really gets made, for a PlanDoor::style: "frame",
// "pane", "slope", "faces" or "screen". "" is the plan's own way, "hull" the
// plan's glass (TriPlan::hullWindowGlass).
QString	WindowStyleKey(const TriPlan& plan, const QString& style);
// The same for a ceiling window's PlanSkylight::shape: "sky-frame" (flat),
// "sky-hull", "sky-canopy".
QString	SkylightStyleKey(const TriPlan& plan, const QString& shape);
// Rich text saying what that does to the hull and the room's wall, how it
// looks from inside and outside, and when to pick it. 'chosen' is the combo's
// own value, so that "as the ship" and "follow the hull" can say what they
// come to.
QString	WindowStyleText(const TriPlan& plan, const QString& chosen, bool ceiling = false);
// One or two plain sentences for a tool that puts something on a wall
// (doors, windows between rooms, balconies, openings, shields, shield
// doors), by the tool's key; empty for the others.
QString	WallToolText(const QString& tool);

class WindowDiagram : public QWidget
{
	Q_OBJECT
public:
	explicit WindowDiagram(QWidget* parent = 0);
	// One of the keys WindowStyleKey and SkylightStyleKey give.
	void	SetKey(const QString& key);
	QSize	sizeHint() const override { return QSize(150, 150); }
	QSize	minimumSizeHint() const override { return QSize(150, 150); }

protected:
	void	paintEvent(QPaintEvent* event) override;

private:
	QString	m_key = "frame";
};

#endif
