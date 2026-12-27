//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
// shipgen - the inside of a closed cockpit under a canopy.
//
// The canopy takes the ceiling off the cockpit, and between the tops of its
// walls and the hull the pilot looked into the craft (the user, 27 December
// 2026). What still stands between the pilot's eye and the view ahead above
// the walls becomes glass, a ledge runs from the walls' tops out to the hull,
// and a bulkhead stands behind the seat, up to the hull.
//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|

#ifndef SHIPGEN_COCKPIT_H
#define SHIPGEN_COCKPIT_H

#include <QString>

class AuDesign;

struct CockpitShell
{
	int		glass = 0;			// Hull faces ahead of the pilot that became glass.
	int		ledge = 0;			// Faces of the ledge.
	int		bulkhead = 0;		// Faces of the bulkhead.
};

// 'eyeAboveSeat' in feet; 'group' is the cockpit's room. The hull must be
// finished, windows and doors in it.
CockpitShell	CloseCockpit(AuDesign& design, const QString& group, double eyeAboveSeat);

#endif // SHIPGEN_COCKPIT_H
