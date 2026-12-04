//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
// $Id: auskill.cpp,v 1.15 2022/02/19 18:20:19 daveh Exp $
// Copyright (c) 2022 Hazeron Freehold LLC
// Portions copyright (c) 2026 OpenShores
// All rights reserved.
//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|

#include "auskill.h"
//

AuSkill::AuSkill(SKILL skill, quint32 experience)
{
	m_Experience = experience;
	m_Skill = skill;
}

AuSkill::AuSkill()
{
	m_Skill = Invalid;
}

AuSkill::~AuSkill()
{
}

AuSkill::AuSkill(const AuSkill& c)
{
	m_Experience = c.m_Experience;
	m_Skill = c.m_Skill;
}

const AuSkill& AuSkill::operator=(const AuSkill& c)
{
	m_Experience = c.m_Experience;
	m_Skill = c.m_Skill;
	return *this;
}

bool AuSkill::operator==(const AuSkill& c) const
{
	if(m_Skill != c.m_Skill)
		return false;
	if(m_Experience != c.m_Experience)
		return false;
	return true;
}

void AuSkill::operator>>(QDataStream& out) const
{
	out << (quint16)m_Skill;
	out << m_Experience;
}

void AuSkill::operator<<(QDataStream& in)
{
	quint16 skill;
	in >> skill;
	m_Skill = (SKILL)skill;
	in >> m_Experience;
}

bool AuSkill::IsCrewStation() const
{
	switch(m_Skill)
	{
	case Engineer:
	case FireControl:
	case Helm:
	case Medic:
	case Navigator:
	case Power:
	case Sensor:
	case Shield:
	case Transporter:
		return true;
	case Architect:
	case BountyHunter:
	case Butcher:
	case CityPlanner:
	case Combat:
	case Command:
	case Construction:
	case EVSuit:
	case Forage:
	case Guard:
	case Handcraft:
	case Invalid:
	case Manufacture:
	case Exobiology:
	case SpacecraftCapture:
	case SpacecraftCombat:
	case SpaceExploration:
	case SpacecraftOperations:
	case SquadLeader:
	case Trade:
	case Turret:
	case VehicleCapture:
	case VehicleCombat:
	case VehicleDriver:
	case VehiclePilot:
	case SKILL_Count:
		break;
	};
	return false;
}

//static
QString AuSkill::Name(SKILL skill)
{
	if(skill < 0 || skill >= SKILL_Count)
		skill = Invalid;
	QString skillNames[SKILL_Count] =
	{
		QObject::tr("Invalid"),
		QObject::tr("Captain"),
		QObject::tr("Engineer"),
		QObject::tr("Fire Control"),
		QObject::tr("Helmsman"),
		QObject::tr("Navigator"),
		QObject::tr("Power Relay"),
		QObject::tr("Sensors"),
		QObject::tr("Shields"),
		QObject::tr("Medic"),
		QObject::tr("Transporter"),
		QObject::tr("Gunner"),									// Turret
		QObject::tr("Driver"),									// VehicleDriver
		QObject::tr("Pilot"),									// VehiclePilot
		QObject::tr("Guard"),
		QObject::tr("Handcraft"),
		QObject::tr("Architect"),
		QObject::tr("Spacecraft Capture"),
		QObject::tr("Spacecraft Combat"),
		QObject::tr("Space Exploration"),
		QObject::tr("Spacecraft Operations"),
		QObject::tr("Combat"),
		QObject::tr("Construction"),
		QObject::tr("Manufacture"),
		QObject::tr("Trade"),									// Trade
		QObject::tr("EV Suit"),									// EVSuit
		QObject::tr("Forage"),									// Forage
		QObject::tr("City Planner"),							// CityPlanner
		QObject::tr("Bounty Hunter"),							// BountyHunter
		QObject::tr("Vehicle Capture"),
		QObject::tr("Vehicle Combat"),
		QObject::tr("Squad Leader"),							// SquadLeader
		QObject::tr("Exobiology"),								// Exobiology
		QObject::tr("Butcher"),									// Butcher
	};
	return skillNames[skill];
}

//static
QString AuSkill::IconName(SKILL skill)
{
	if(skill < 0 || skill >= SKILL_Count)
		skill = Invalid;
	QString skillNames[SKILL_Count] =
	{
		QObject::tr(""),
		QObject::tr(":data/Captain.png"),
		QObject::tr(":data/dp_EngineerConsole.png"),
		QObject::tr(":data/dp_FireControlConsole.png"),
		QObject::tr(":data/dp_PilotConsole.png"),
		QObject::tr(":data/dp_NavConsole.png"),
		QObject::tr(":data/dp_PowerConsole.png"),
		QObject::tr(":data/dp_SensorConsole.png"),
		QObject::tr(":data/dp_ShieldConsole.png"),
		QObject::tr(":data/dp_SurgeryConsole.png"),
		QObject::tr(":data/dp_TransporterConsole.png"),
		QObject::tr(":data/dp_TurretTopBottom.png"),
		QObject::tr(":data/c_APC.png"),
		QObject::tr(":data/c_SpaceFighter.png"),
		QObject::tr(":data/ScTroop.png"),						// Guard
		QObject::tr(":data/it_HandCraft.png"),					// Handcraft
		QObject::tr(":data/bDesignStudio.png"),					// Architect
		QObject::tr(":data/DocStarshipCaptured.png"),			// SpacecraftCapture
		QObject::tr(":data/clEShip.png"),						// SpacecraftCombat
		QObject::tr(":data/SectorWormholes.png"),
		QObject::tr(":data/GovSpacecraft.png"),
		QObject::tr(":data/DocWar.png"),
		QObject::tr(":data/ConstructionSign.png"),
		QObject::tr(":data/HammerAndSickle.png"),
		QObject::tr(":data/CommTrade.png"),						// Trade
		QObject::tr(":data/c_VacSuitHelmet.png"),				// EVSuit
		QObject::tr(":data/Hand.png"),							// Forage
		QObject::tr(":data/City.png"),							// CityPlanner
		QObject::tr(":data/JobBountyHunter.png"),				// BountyHunter
		QObject::tr(":data/DocSpaceshipCaptured.png"),			// VehicleCapture
		QObject::tr(":data/clEVeh.png"),						// VehicleCombat
		QObject::tr(":data/CommMilitary.png"),					// SquadLeader
		QObject::tr(":data/DNA.png"),							// Exobiology
		QObject::tr(":data/c_Knife.png"),						// Butcher
	};
	return skillNames[skill];
}

bool AuSkill::IsCrewExperience() const
{
	switch(m_Skill)
	{
	case Combat:
	case Engineer:
	case EVSuit:
	case FireControl:
	case Helm:
	case Medic:
	case Navigator:
	case Power:
	case Sensor:
	case Shield:
	case SpacecraftCapture:
	case SpacecraftCombat:
	case SpaceExploration:
	case SpacecraftOperations:
	case Transporter:
	case VehicleCapture:
	case VehicleCombat:
	case VehicleDriver:
	case VehiclePilot:
		return true;
	case Architect:
	case BountyHunter:
	case Butcher:
	case CityPlanner:
	case Command:
	case Construction:
	case Forage:
	case Guard:
	case Handcraft:
	case Invalid:
	case Manufacture:
	case Exobiology:
	case SquadLeader:
	case Trade:
	case Turret:
	case SKILL_Count:
		break;
	};
	return false;
}

bool AuSkill::IsCommandExperience() const
{
	switch(m_Skill)
	{
	case Combat:
	case Command:
	case Engineer:
	case EVSuit:
	case FireControl:
	case Helm:
	case Medic:
	case Navigator:
	case Power:
	case Sensor:
	case Shield:
	case SpacecraftCapture:
	case SpacecraftCombat:
	case SpaceExploration:
	case SpacecraftOperations:
	case SquadLeader:
	case Trade:
	case Transporter:
	case Turret:
	case VehicleCapture:
	case VehicleCombat:
	case VehicleDriver:
	case VehiclePilot:
		return true;
	case Architect:
	case BountyHunter:
	case Butcher:
	case CityPlanner:
	case Construction:
	case Forage:
	case Guard:
	case Handcraft:
	case Invalid:
	case Manufacture:
	case Exobiology:
	case SKILL_Count:
		break;
	};
	return false;
}

bool AuSkill::IsTroopExperience() const
{
	switch(m_Skill)
	{
	case Combat:
	case EVSuit:
	case Guard:
	case SpacecraftCapture:
	case SpacecraftCombat:
	case SpaceExploration:
	case SpacecraftOperations:
	case SquadLeader:
	case Turret:
	case VehicleCapture:
	case VehicleCombat:
	case VehicleDriver:
	case VehiclePilot:
		return true;
	case Architect:
	case BountyHunter:
	case Butcher:
	case CityPlanner:
	case Command:
	case Construction:
	case Engineer:
	case FireControl:
	case Forage:
	case Handcraft:
	case Helm:
	case Invalid:
	case Manufacture:
	case Medic:
	case Navigator:
	case Power:
	case Exobiology:
	case Sensor:
	case Shield:
	case Trade:
	case Transporter:
	case SKILL_Count:
		break;
	};
	return false;
}

//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|

AuSkillSet::AuSkillSet()
{
}

AuSkillSet::~AuSkillSet()
{
}

AuSkillSet::AuSkillSet(const AuSkillSet& c) : m_Skills(c.m_Skills)
{
}

const AuSkillSet& AuSkillSet::operator=(const AuSkillSet& c)
{
	m_Skills = c.m_Skills;
	return *this;
}

bool AuSkillSet::operator==(const AuSkillSet& c) const
{
	if(m_Skills.size() != c.m_Skills.size())
		return false;
	QHash<AuSkill::SKILL, AuSkill>::const_iterator si = m_Skills.cbegin();
	QHash<AuSkill::SKILL, AuSkill>::const_iterator csi = c.m_Skills.cbegin();
	while(si != m_Skills.cend() && csi != c.m_Skills.cend())
	{
		if(*si != *csi)
			return false;
		si++;
		csi++;
	}
	return true;
}

void AuSkillSet::operator>>(QDataStream& out) const
{
	quint8 ver = 0;
	out << ver;
	out << (quint16)m_Skills.size();
	for(QHash<AuSkill::SKILL, AuSkill>::const_iterator si = m_Skills.cbegin(); si != m_Skills.cend(); si++)
		out << *si;
}

void AuSkillSet::operator<<(QDataStream& in)
{
	quint8 ver;
	in >> ver;

	m_Skills.clear();
	quint16 skills;
	in >> skills;
	while(skills--)
	{
		AuSkill skill;
		in >> skill;
		m_Skills.insert(skill.Skill(), skill);
	}
}

AuSkill::SKILL AuSkillSet::BestCrewStationSkill() const
{
	AuSkill::SKILL bestSkill = AuSkill::Invalid;
	quint32 bestXp = 0;
	for(QHash<AuSkill::SKILL, AuSkill>::const_iterator si = m_Skills.cbegin(); si != m_Skills.cend(); si++)
	{
		if(!(*si).IsCrewStation())
			continue;
		if((*si).Experience() > bestXp || bestSkill == AuSkill::Invalid)
			bestSkill = (*si).Skill();
	}
	return bestSkill;
}

quint32 AuSkillSet::CrewExperience() const
{
	quint32 xp = 0;
	for(QHash<AuSkill::SKILL, AuSkill>::const_iterator si = m_Skills.cbegin(); si != m_Skills.cend(); si++)
		if((*si).IsCrewExperience())
			xp += (*si).Experience();
	return xp;
}

quint32 AuSkillSet::CommandExperience() const
{
	quint32 xp = 0;
	for(QHash<AuSkill::SKILL, AuSkill>::const_iterator si = m_Skills.cbegin(); si != m_Skills.cend(); si++)
		if((*si).IsCommandExperience())
			xp += (*si).Experience();
	return xp;
}

quint32 AuSkillSet::TroopExperience() const
{
	quint32 xp = 0;
	for(QHash<AuSkill::SKILL, AuSkill>::const_iterator si = m_Skills.cbegin(); si != m_Skills.cend(); si++)
		if((*si).IsTroopExperience())
			xp += (*si).Experience();
	return xp;
}

quint32 AuSkillSet::TotalExperience() const
{
	quint32 xp = 0;
	for(QHash<AuSkill::SKILL, AuSkill>::const_iterator si = m_Skills.cbegin(); si != m_Skills.cend(); si++)
		xp += (*si).Experience();
	return xp;
}

namespace
{
	struct AuSkillRanks
	{
		quint32		m_Xp[AuSkill::MaxRank];
		const char*	m_Title[AuSkill::MaxRank];
	};

	const AuSkillRanks* SkillRanks(AuSkill::SKILL skill)
	{
		switch(skill)
		{
		case AuSkill::Command:
			{
				static const AuSkillRanks r = {{40, 250, 1200, 5000, 20000}, {QT_TRANSLATE_NOOP("QObject", "Acting Officer"),
						QT_TRANSLATE_NOOP("QObject", "Watch Officer"), QT_TRANSLATE_NOOP("QObject", "First Officer"),
						QT_TRANSLATE_NOOP("QObject", "Captain"), QT_TRANSLATE_NOOP("QObject", "Commodore")}};
				return &r;
			}
		case AuSkill::Engineer:
			{
				static const AuSkillRanks r = {{50, 250, 1000, 3500, 10000}, {QT_TRANSLATE_NOOP("QObject", "Engine Hand"),
						QT_TRANSLATE_NOOP("QObject", "Machinist"), QT_TRANSLATE_NOOP("QObject", "Engineer"),
						QT_TRANSLATE_NOOP("QObject", "Chief Engineer"), QT_TRANSLATE_NOOP("QObject", "Master Engineer")}};
				return &r;
			}
		case AuSkill::FireControl:
			{
				static const AuSkillRanks r = {{30, 150, 700, 2500, 7000}, {QT_TRANSLATE_NOOP("QObject", "Fire Control Hand"),
						QT_TRANSLATE_NOOP("QObject", "Fire Controller"), QT_TRANSLATE_NOOP("QObject", "Fire Control Officer"),
						QT_TRANSLATE_NOOP("QObject", "Weapons Officer"), QT_TRANSLATE_NOOP("QObject", "Master of Arms")}};
				return &r;
			}
		case AuSkill::Helm:
			{
				static const AuSkillRanks r = {{60, 300, 1200, 4500, 12000}, {QT_TRANSLATE_NOOP("QObject", "Helm Trainee"),
						QT_TRANSLATE_NOOP("QObject", "Helmsman"), QT_TRANSLATE_NOOP("QObject", "Senior Helmsman"),
						QT_TRANSLATE_NOOP("QObject", "Master Helmsman"), QT_TRANSLATE_NOOP("QObject", "Helm Master")}};
				return &r;
			}
		case AuSkill::Navigator:
			{
				static const AuSkillRanks r = {{60, 300, 1200, 4500, 12000}, {QT_TRANSLATE_NOOP("QObject", "Chart Reader"),
						QT_TRANSLATE_NOOP("QObject", "Navigator"), QT_TRANSLATE_NOOP("QObject", "Senior Navigator"),
						QT_TRANSLATE_NOOP("QObject", "Master Navigator"), QT_TRANSLATE_NOOP("QObject", "Pathfinder")}};
				return &r;
			}
		case AuSkill::Power:
			{
				static const AuSkillRanks r = {{50, 250, 1000, 3500, 10000}, {QT_TRANSLATE_NOOP("QObject", "Relay Hand"),
						QT_TRANSLATE_NOOP("QObject", "Power Technician"), QT_TRANSLATE_NOOP("QObject", "Power Engineer"),
						QT_TRANSLATE_NOOP("QObject", "Chief of Power"), QT_TRANSLATE_NOOP("QObject", "Reactor Master")}};
				return &r;
			}
		case AuSkill::Sensor:
			{
				static const AuSkillRanks r = {{40, 200, 900, 3000, 8000}, {QT_TRANSLATE_NOOP("QObject", "Scope Watcher"),
						QT_TRANSLATE_NOOP("QObject", "Sensor Operator"), QT_TRANSLATE_NOOP("QObject", "Sensor Analyst"),
						QT_TRANSLATE_NOOP("QObject", "Chief Sensor Officer"),
						QT_TRANSLATE_NOOP("QObject", "Deep Space Listener")}};
				return &r;
			}
		case AuSkill::Shield:
			{
				static const AuSkillRanks r = {{30, 150, 700, 2500, 7000}, {QT_TRANSLATE_NOOP("QObject", "Shield Hand"),
						QT_TRANSLATE_NOOP("QObject", "Shield Operator"), QT_TRANSLATE_NOOP("QObject", "Shield Technician"),
						QT_TRANSLATE_NOOP("QObject", "Shield Officer"), QT_TRANSLATE_NOOP("QObject", "Shieldmaster")}};
				return &r;
			}
		case AuSkill::Medic:
			{
				static const AuSkillRanks r = {{30, 150, 600, 2000, 6000}, {QT_TRANSLATE_NOOP("QObject", "First Aider"),
						QT_TRANSLATE_NOOP("QObject", "Field Medic"), QT_TRANSLATE_NOOP("QObject", "Medic"),
						QT_TRANSLATE_NOOP("QObject", "Surgeon"), QT_TRANSLATE_NOOP("QObject", "Chief Surgeon")}};
				return &r;
			}
		case AuSkill::Transporter:
			{
				static const AuSkillRanks r = {{30, 150, 600, 2000, 6000}, {QT_TRANSLATE_NOOP("QObject", "Pad Tender"),
						QT_TRANSLATE_NOOP("QObject", "Transporter Operator"), QT_TRANSLATE_NOOP("QObject", "Transporter Technician"),
						QT_TRANSLATE_NOOP("QObject", "Transporter Chief"), QT_TRANSLATE_NOOP("QObject", "Transporter Master")}};
				return &r;
			}
		case AuSkill::Turret:
			{
				static const AuSkillRanks r = {{60, 400, 2000, 8000, 30000}, {QT_TRANSLATE_NOOP("QObject", "Loader"),
						QT_TRANSLATE_NOOP("QObject", "Gunner"), QT_TRANSLATE_NOOP("QObject", "Gunner's Mate"),
						QT_TRANSLATE_NOOP("QObject", "Master Gunner"), QT_TRANSLATE_NOOP("QObject", "Deadeye")}};
				return &r;
			}
		case AuSkill::VehicleDriver:
			{
				static const AuSkillRanks r = {{30, 150, 600, 2000, 6000}, {QT_TRANSLATE_NOOP("QObject", "Learner"),
						QT_TRANSLATE_NOOP("QObject", "Driver"), QT_TRANSLATE_NOOP("QObject", "Seasoned Driver"),
						QT_TRANSLATE_NOOP("QObject", "Expert Driver"), QT_TRANSLATE_NOOP("QObject", "Master Driver")}};
				return &r;
			}
		case AuSkill::VehiclePilot:
			{
				static const AuSkillRanks r = {{30, 150, 600, 2000, 6000}, {QT_TRANSLATE_NOOP("QObject", "Cadet Pilot"),
						QT_TRANSLATE_NOOP("QObject", "Pilot"), QT_TRANSLATE_NOOP("QObject", "Flight Officer"),
						QT_TRANSLATE_NOOP("QObject", "Ace"), QT_TRANSLATE_NOOP("QObject", "Top Ace")}};
				return &r;
			}
		case AuSkill::Guard:
			{
				static const AuSkillRanks r = {{30, 150, 600, 2000, 6000}, {QT_TRANSLATE_NOOP("QObject", "Sentry"),
						QT_TRANSLATE_NOOP("QObject", "Guard"), QT_TRANSLATE_NOOP("QObject", "Senior Guard"),
						QT_TRANSLATE_NOOP("QObject", "Guard Captain"), QT_TRANSLATE_NOOP("QObject", "Warden")}};
				return &r;
			}
		case AuSkill::Handcraft:
			{
				static const AuSkillRanks r = {{2, 10, 40, 150, 600}, {QT_TRANSLATE_NOOP("QObject", "Tinkerer"),
						QT_TRANSLATE_NOOP("QObject", "Crafter"), QT_TRANSLATE_NOOP("QObject", "Artisan"),
						QT_TRANSLATE_NOOP("QObject", "Master Artisan"), QT_TRANSLATE_NOOP("QObject", "Grandmaster Artisan")}};
				return &r;
			}
		case AuSkill::Architect:
			{
				static const AuSkillRanks r = {{30, 150, 600, 2000, 6000}, {QT_TRANSLATE_NOOP("QObject", "Draftsman"),
						QT_TRANSLATE_NOOP("QObject", "Designer"), QT_TRANSLATE_NOOP("QObject", "Architect"),
						QT_TRANSLATE_NOOP("QObject", "Master Architect"), QT_TRANSLATE_NOOP("QObject", "Grand Architect")}};
				return &r;
			}
		case AuSkill::SpacecraftCapture:
			{
				static const AuSkillRanks r = {{1, 5, 15, 40, 100}, {QT_TRANSLATE_NOOP("QObject", "Boarder"),
						QT_TRANSLATE_NOOP("QObject", "Boarding Specialist"), QT_TRANSLATE_NOOP("QObject", "Prize Taker"),
						QT_TRANSLATE_NOOP("QObject", "Prize Master"), QT_TRANSLATE_NOOP("QObject", "Corsair")}};
				return &r;
			}
		case AuSkill::SpacecraftCombat:
			{
				static const AuSkillRanks r = {{80, 500, 2500, 10000, 40000}, {QT_TRANSLATE_NOOP("QObject", "Skirmisher"),
						QT_TRANSLATE_NOOP("QObject", "Line Fighter"), QT_TRANSLATE_NOOP("QObject", "Battle Veteran"),
						QT_TRANSLATE_NOOP("QObject", "Fleet Veteran"), QT_TRANSLATE_NOOP("QObject", "Void Warrior")}};
				return &r;
			}
		case AuSkill::SpaceExploration:
			{
				static const AuSkillRanks r = {{20, 100, 500, 2000, 7500}, {QT_TRANSLATE_NOOP("QObject", "Wanderer"),
						QT_TRANSLATE_NOOP("QObject", "Explorer"), QT_TRANSLATE_NOOP("QObject", "Wayfarer"),
						QT_TRANSLATE_NOOP("QObject", "Star Voyager"), QT_TRANSLATE_NOOP("QObject", "Trailblazer")}};
				return &r;
			}
		case AuSkill::SpacecraftOperations:
			{
				static const AuSkillRanks r = {{60, 400, 2000, 8000, 25000}, {QT_TRANSLATE_NOOP("QObject", "Spacer Recruit"),
						QT_TRANSLATE_NOOP("QObject", "Spacer"), QT_TRANSLATE_NOOP("QObject", "Able Spacer"),
						QT_TRANSLATE_NOOP("QObject", "Veteran Spacer"), QT_TRANSLATE_NOOP("QObject", "Master Spacer")}};
				return &r;
			}
		case AuSkill::Combat:
			{
				static const AuSkillRanks r = {{25, 150, 750, 3000, 12000}, {QT_TRANSLATE_NOOP("QObject", "Recruit"),
						QT_TRANSLATE_NOOP("QObject", "Fighter"), QT_TRANSLATE_NOOP("QObject", "Veteran"),
						QT_TRANSLATE_NOOP("QObject", "Elite"), QT_TRANSLATE_NOOP("QObject", "Champion")}};
				return &r;
			}
		case AuSkill::Construction:
			{
				static const AuSkillRanks r = {{1000, 6000, 30000, 120000, 450000}, {QT_TRANSLATE_NOOP("QObject", "Laborer"),
						QT_TRANSLATE_NOOP("QObject", "Builder"), QT_TRANSLATE_NOOP("QObject", "Foreman"),
						QT_TRANSLATE_NOOP("QObject", "Master Builder"), QT_TRANSLATE_NOOP("QObject", "Grand Builder")}};
				return &r;
			}
		case AuSkill::Manufacture:
			{
				static const AuSkillRanks r = {{100, 600, 3000, 12000, 45000}, {QT_TRANSLATE_NOOP("QObject", "Apprentice"),
						QT_TRANSLATE_NOOP("QObject", "Fabricator"), QT_TRANSLATE_NOOP("QObject", "Manufacturer"),
						QT_TRANSLATE_NOOP("QObject", "Production Chief"), QT_TRANSLATE_NOOP("QObject", "Industrialist")}};
				return &r;
			}
		case AuSkill::Trade:
			{
				static const AuSkillRanks r = {{10, 60, 300, 1200, 4500}, {QT_TRANSLATE_NOOP("QObject", "Peddler"),
						QT_TRANSLATE_NOOP("QObject", "Trader"), QT_TRANSLATE_NOOP("QObject", "Merchant"),
						QT_TRANSLATE_NOOP("QObject", "Merchant Prince"), QT_TRANSLATE_NOOP("QObject", "Magnate")}};
				return &r;
			}
		case AuSkill::EVSuit:
			{
				static const AuSkillRanks r = {{20, 100, 400, 1500, 5000}, {QT_TRANSLATE_NOOP("QObject", "Tethered"),
						QT_TRANSLATE_NOOP("QObject", "Spacewalker"), QT_TRANSLATE_NOOP("QObject", "EVA Specialist"),
						QT_TRANSLATE_NOOP("QObject", "Void Walker"), QT_TRANSLATE_NOOP("QObject", "Void Master")}};
				return &r;
			}
		case AuSkill::Forage:
			{
				static const AuSkillRanks r = {{5, 30, 150, 600, 2500}, {QT_TRANSLATE_NOOP("QObject", "Gatherer"),
						QT_TRANSLATE_NOOP("QObject", "Forager"), QT_TRANSLATE_NOOP("QObject", "Wildcrafter"),
						QT_TRANSLATE_NOOP("QObject", "Survivalist"), QT_TRANSLATE_NOOP("QObject", "Master Forager")}};
				return &r;
			}
		case AuSkill::CityPlanner:
			{
				static const AuSkillRanks r = {{50, 300, 1500, 5000, 18000}, {QT_TRANSLATE_NOOP("QObject", "Surveyor"),
						QT_TRANSLATE_NOOP("QObject", "Planner"), QT_TRANSLATE_NOOP("QObject", "City Planner"),
						QT_TRANSLATE_NOOP("QObject", "Urban Architect"), QT_TRANSLATE_NOOP("QObject", "Founder of Cities")}};
				return &r;
			}
		case AuSkill::BountyHunter:
			{
				static const AuSkillRanks r = {{1, 6, 20, 60, 150}, {QT_TRANSLATE_NOOP("QObject", "Tracker"),
						QT_TRANSLATE_NOOP("QObject", "Bounty Hunter"), QT_TRANSLATE_NOOP("QObject", "Manhunter"),
						QT_TRANSLATE_NOOP("QObject", "Headhunter"), QT_TRANSLATE_NOOP("QObject", "Legendary Hunter")}};
				return &r;
			}
		case AuSkill::VehicleCapture:
			{
				static const AuSkillRanks r = {{1, 5, 15, 50, 120}, {QT_TRANSLATE_NOOP("QObject", "Raider"),
						QT_TRANSLATE_NOOP("QObject", "Hijacker"), QT_TRANSLATE_NOOP("QObject", "Expert Hijacker"),
						QT_TRANSLATE_NOOP("QObject", "Master Hijacker"), QT_TRANSLATE_NOOP("QObject", "Road Pirate")}};
				return &r;
			}
		case AuSkill::VehicleCombat:
			{
				static const AuSkillRanks r = {{50, 300, 1500, 6000, 24000}, {QT_TRANSLATE_NOOP("QObject", "Crewhand"),
						QT_TRANSLATE_NOOP("QObject", "Vehicle Gunner"), QT_TRANSLATE_NOOP("QObject", "Armor Veteran"),
						QT_TRANSLATE_NOOP("QObject", "Tank Commander"), QT_TRANSLATE_NOOP("QObject", "Armor Ace")}};
				return &r;
			}
		case AuSkill::SquadLeader:
			{
				static const AuSkillRanks r = {{25, 150, 700, 2500, 9000}, {QT_TRANSLATE_NOOP("QObject", "Fireteam Leader"),
						QT_TRANSLATE_NOOP("QObject", "Squad Leader"), QT_TRANSLATE_NOOP("QObject", "Section Leader"),
						QT_TRANSLATE_NOOP("QObject", "Platoon Leader"), QT_TRANSLATE_NOOP("QObject", "Warmaster")}};
				return &r;
			}
		case AuSkill::Exobiology:
			{
				static const AuSkillRanks r = {{1, 5, 15, 40, 100}, {QT_TRANSLATE_NOOP("QObject", "Naturalist"),
						QT_TRANSLATE_NOOP("QObject", "Field Biologist"), QT_TRANSLATE_NOOP("QObject", "Xenobiologist"),
						QT_TRANSLATE_NOOP("QObject", "Senior Xenobiologist"), QT_TRANSLATE_NOOP("QObject", "Grand Naturalist")}};
				return &r;
			}
		case AuSkill::Butcher:
			{
				static const AuSkillRanks r = {{3, 15, 60, 250, 1000}, {QT_TRANSLATE_NOOP("QObject", "Skinner"),
						QT_TRANSLATE_NOOP("QObject", "Butcher"), QT_TRANSLATE_NOOP("QObject", "Head Butcher"),
						QT_TRANSLATE_NOOP("QObject", "Master Butcher"), QT_TRANSLATE_NOOP("QObject", "Grand Butcher")}};
				return &r;
			}
		case AuSkill::Invalid:
		case AuSkill::SKILL_Count:
			break;
		}
		return 0;
	}
}

quint8 AuSkill::Rank() const
{
	const AuSkillRanks* ranks = SkillRanks(m_Skill);
	if(!ranks)
		return 0;
	quint8 rank = 0;
	while(rank < MaxRank && m_Experience >= ranks->m_Xp[rank])
		rank++;
	return rank;
}

//static
quint32 AuSkill::RankXp(SKILL skill, quint8 rank)
{
	const AuSkillRanks* ranks = SkillRanks(skill);
	if(!ranks || rank == 0 || rank > MaxRank)
		return 0;
	return ranks->m_Xp[rank - 1];
}

//static
QString AuSkill::RankTitle(SKILL skill, quint8 rank)
{
	const AuSkillRanks* ranks = SkillRanks(skill);
	if(!ranks || rank == 0 || rank > MaxRank)
		return QObject::tr("Untrained");
	return QObject::tr(ranks->m_Title[rank - 1]);
}
