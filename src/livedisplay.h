/*
 * livedisplay.h
 *
 * Live displays: the holographic planes on a bridge (wayfinding.h, #28) are
 * marked by name, so that a hook in the game's client can find them and draw
 * the ship's real state over their static picture. Without such a hook the
 * picture stays; the blueprint is an ordinary one either way.
 *
 * The mark, version 1: a mesh part whose group name has "#osd1-<kind>" in it,
 * "Holo 3 #osd1-status" (the game takes no : in a name, nor more than 30
 * characters). Its screen is the part's unpainted (pictured)
 * faces: one rectangle, maybe in several tiles; the painted ones are its back
 * and edges. It is seen from the side the game shows, and its up is the
 * design's up along the plane (of a level one, the ship's fore: +y in a
 * blueprint).
 *
 * After the kind may come the look of the ship's consoles, "#osd1-status-4h":
 * the number of the console style's picture (ConsoleStyle::picture) and an h
 * when the desks are holographic panels.
 *
 * A hologram's mark may end in "-z45", after the look if there is one: the
 * hologram's middle that many tenths of a foot over its pad (two or three
 * digits). Without it the hologram stands on the pad, HoloPadGap over it.
 *
 * Designs from before the mark have parts named just "Holo Display <deck>";
 * their kinds go round the list in the order of the part numbers.
 */
#ifndef SHIPGEN_LIVEDISPLAY_H
#define SHIPGEN_LIVEDISPLAY_H

#include <QList>
#include <QString>
#include <QStringList>
#include "aupoint.h"

class AuDesign;
class TriPlan;

struct LiveDisplay
{
	quint16	part = 0;
	QString	name;				// The part's group name.
	QString	kind;				// One of LiveDisplayKinds; as written, for one that is not.
	QString	style;				// The consoles' look, "4" or "4h"; empty for plain desks.
	double	lift = 0;			// A floating hologram's middle over its pad, in feet; 0: it stands on it.
	int		version = 0;		// 0: from before the mark.
	AuPoint	ll, lr, ur, ul;		// The screen's corners as its reader sees them, in feet.
	AuPoint	normal;				// Towards the reader.
	double	width = 0, height = 0;
	QString	problem;			// Why a client could not use it; empty when fine.
};

// "nav", "ship", "tactical", "status", "ftl", "damage": in the order of the static
// pictures. "damage" (28 Dec 2026) is the own ship's damage control.
const QStringList&	LiveDisplayKinds();
// "navmap", "sensmap" and "damagemap" (the own ship, what is hit in red, its nose
// to the pad's fore): hologram pads, level planes facing up. The hologram
// is a sphere as wide as the pad, HoloPadGap over it.
const QStringList&	LiveHologramKinds();
const double		HoloPadGap = .25;		// Feet.
// "media" (29 Dec 2026): a screen on a building for the player's own pictures
// and videos, "Screen 3 #osd1-media". In a room a mesh part; outdoors a hull
// part, as the game takes no mesh outside the hull. No look or lift after it.
const char* const	LiveMediaKind = "media";
// "view" (29 Dec 2026): a viewscreen, a wall that shows what is outside behind it
// as if the ship were not there. An upright plane, often a whole wall, over all
// the decks it is open to: "Holo 3 #osd1-view". No look or lift after it.
const char* const	LiveViewKind = "view";
// What can be placed by hand on a wall (TriPlan::displays): the displays and the viewscreen.
QStringList			PlacedDisplayKinds();
// What to add to a part's group name for a kind, with the plan's console style.
// 'lift': a floating hologram's middle over its pad, in feet (0: it stands on it).
QString				LiveDisplayMark(const QString& kind, const TriPlan& plan, double lift = 0);
QList<LiveDisplay>	FindLiveDisplays(const AuDesign& design);

#endif
