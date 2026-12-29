/*
 * bridgeshape.h
 *
 * Bridges with a shape of their own (the user, 2026-12-28, after pictures of
 * a battleship's and a raider's bridge): where the crew sits, and the
 * structure round them. PlanRoom::bridgeLayout:
 *
 *  * "round": the star map's table in the middle, inside a ring of pillars
 *    with rails and a lit ceiling ring; the crew in a circle round it, facing
 *    outwards, and the captain aft of the table, facing it;
 *  * "platform": the captain on a raised platform with steps and handrails, a
 *    big hologram floating before them; the crew round both, facing the walls;
 *  * "walkway": the captain at the end of a raised walkway, the crew in pits
 *    along both its sides;
 *  * "oval": the captain in the middle, two desks before them, one behind, the
 *    rest along the walls, a viewscreen fore and a lit dome;
 *  * "throne": the captain on a round dais, a great hologram before them;
 *  * "tiers": rows of desks rising to the captain's, aft;
 *  * "lookout": a round table for the star map, the crew at the windows.
 *
 * The stations and holograms are placed as by hand, so each can be moved. The
 * structure is made by the build, round where the hologram and the captain
 * are, and keeps clear of doors, windows, desks and walk paths; it is for the
 * eye only, but for the platform and its steps, which people stand on.
 */
#ifndef SHIPGEN_BRIDGESHAPE_H
#define SHIPGEN_BRIDGESHAPE_H

#include "interiortrim.h"
#include "triplan.h"

// Key and name of each layout; "" is rows facing fore.
QList<QPair<QString, QString> >	BridgeLayoutChoices();
bool		IsBridgeLayout(const QString& key);		// Not "".
// How many decks high it is at its best; it is made for one too.
int			BridgeLayoutDecks(const QString& key);

// Places 'stations' (their type, module, bay and volume; the captain's is
// "command") and the holograms in the room, and sets its layout; those placed
// are taken off the list. False, with 'why', and nothing changed when the room
// has no space for it: at least the captain and 60 % of the crew.
bool		ArrangeBridge(TriPlan& plan, int room, const QString& layout, QList<PlanStation>& stations, QString* why = 0);
// The same for the stations and holograms the room has now (the usual ones
// when it has none), in place of where they are. What was done, or why not in 'why'.
QString		RearrangeBridge(TriPlan& plan, int room, const QString& layout, QString* why);

// Rows facing fore, with tables for the holograms inside their curve (how
// many, and their size); as ArrangeBridge.
bool		RowBridge(TriPlan& plan, int room, QList<PlanStation>& stations, int* tables, double* size);

// The structure, after the furniture and the room shapes.
InteriorTrimResult	AddBridgeShapes(AuDesign& design, const TriPlan& plan, const QList<TrimRoom>& rooms,
								const AuMatrix4x4& turn, const AuPoint& shift, int faceLimit = 0);

#endif
