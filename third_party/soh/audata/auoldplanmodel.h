// Copyright (c) 2026 OpenShores

#ifndef AuOldPlanModel_H
#define AuOldPlanModel_H

#include "oldpathship.h"
#include "aupoint.h"
#include <QHash>
#include <memory>
#include <vector>

class AuDoorStateHash;
class AuScParts;

struct AuOldPlanModel
{
	static const quint16 RoomIdBase = 0xF000;

	OldPath::Openings		openings;
	OldPath::Path			path;
	OldPath::RoomArray		rooms;
	OldPath::ShipFrame		frame;
	std::vector<quint16>	doorPart;
	std::vector<quint8>		doorAutomatic;
	std::vector<std::vector<uint32_t> >	roomCells;
	OldPath::DoorStates		allShut;
	std::unique_ptr<OldPath::ShipWalk>	walk;

	static std::shared_ptr<const AuOldPlanModel> Build(const OldShip::Design& design, const AuPoint& offset,
			const QHash<qint32, quint16>& doorParts);

	int RoomIndex(quint16 oldRoomId) const;

	inline int RoomIndexOfId(quint16 roomId) const
	{
		return roomId >= RoomIdBase && roomId - RoomIdBase < (int)frame.rooms.size() ? roomId - RoomIdBase : -1;
	}

	quint16 RoomIdAt(const AuPoint& loc) const;

	int RoomDeck(int index) const;

	bool RandomFloorLocation(int index, AuPoint& loc) const;

	void DoorStates(const AuDoorStateHash& states, OldPath::DoorStates& out) const;

	bool IsOpenWayAt(int deck, double x, double y, const AuDoorStateHash& states) const;

	bool Sight(const OldShip::Design& design, const AuPoint& eyeLoc, AuPoint& sightLoc, const AuDoorStateHash& states,
			AuPoint& sightNormal) const;

	static inline OldPath::Point ToPath(const AuPoint& p)
	{
		return OldPath::Point(p.x, p.y, p.z);
	}

	static inline AuPoint FromPath(const OldPath::Point& p)
	{
		return AuPoint(p.x, p.y, p.z);
	}
};

#endif
