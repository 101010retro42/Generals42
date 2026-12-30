/*
**	Command & Conquer Generals Zero Hour(tm)
**	Copyright 2025 Electronic Arts Inc.
**
**	This program is free software: you can redistribute it and/or modify
**	it under the terms of the GNU General Public License as published by
**	the Free Software Foundation, either version 3 of the License, or
**	(at your option) any later version.
**
**	This program is distributed in the hope that it will be useful,
**	but WITHOUT ANY WARRANTY; without even the implied warranty of
**	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
**	GNU General Public License for more details.
**
**	You should have received a copy of the GNU General Public License
**	along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

////////////////////////////////////////////////////////////////////////////////
//																																						//
//  (c) 2001-2003 Electronic Arts Inc.																				//
//																																						//
////////////////////////////////////////////////////////////////////////////////

// AI.cpp
// The Artificial Intelligence system
// Author: Michael S. Booth, November 2000
#include "PreRTS.h"
#include <algorithm>	// This must go first in EVERY cpp file in the GameEngine

#include <set>

#include "Common/CRCDebug.h"
#include "Common/GameState.h"
#include "Common/PerfTimer.h"
#include "Common/Player.h"
#include "Common/PlayerList.h"
#include "Common/ThingTemplate.h"
#include "Common/Xfer.h"
#include "Common/XferCRC.h"

#include "GameLogic/UnitStance.h"
#include "GameLogic/AI.h"
#include "GameLogic/PartitionManager.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Module/ContainModule.h"
#include "GameLogic/Module/DozerAIUpdate.h"
#include "GameLogic/ScriptEngine.h"
#include "GameLogic/SidesList.h"
#include "GameLogic/AIPathfind.h"
#include "GameLogic/Locomotor.h"
#include "GameLogic/Module/BodyModule.h"
#include "GameLogic/Module/PhysicsUpdate.h"
#include "GameLogic/TerrainLogic.h"
#include "GameLogic/Weapon.h"
#include "GameLogic/AITargetScoring.h"
#include "GameLogic/Armor.h"
#include "GameLogic/AISmartBehavior.h"

extern void channelMoveReset();   // AIChannelMove.cpp

extern void addIcon(const Coord3D *pos, Real width, Int numFramesDuration, RGBColor color);


///////////////////////////////////////////////////////////////////////////////////////////////////
// PRIVATE CLASS ///////////////////////////////////////////////////////////////////////////////////
///////////////////////////////////////////////////////////////////////////////////////////////////
void TAiData::addSideInfo(AISideInfo *infoToAdd)
{
	infoToAdd->m_next = m_sideInfo;
	m_sideInfo = infoToAdd;
}

void TAiData::addFactionBuildList(AISideBuildList *buildList)
{

	AISideBuildList *info = m_sideBuildLists;
	while (info) {
		if (buildList->m_side == info->m_side) {
			deleteInstance(info->m_buildList);
			info->m_buildList = buildList->m_buildList;
			buildList->m_buildList = nullptr;
			buildList->m_next = nullptr;
			deleteInstance(buildList);
			return;
		}
		info = info->m_next;
	}
	buildList->m_next = m_sideBuildLists;
	m_sideBuildLists = buildList;
}

TAiData::~TAiData()
{
	AISideInfo *info = m_sideInfo;
	m_sideInfo = nullptr;
	while (info) {
		AISideInfo *cur = info;
		info = info->m_next;
		deleteInstance(cur);
	}

	AISideBuildList *build = m_sideBuildLists;
	m_sideBuildLists = nullptr;
	while (build) {
		AISideBuildList *cur = build;
		build = build->m_next;
		deleteInstance(cur);
	}

}

///////////////////////////////////////////////////////////////////////////////////////////////////
// PRIVATE CLASS ///////////////////////////////////////////////////////////////////////////////////
///////////////////////////////////////////////////////////////////////////////////////////////////
AISideBuildList::AISideBuildList( AsciiString side ) :
	m_side(side),
	m_buildList(nullptr),
	m_next(nullptr)
{
}

AISideBuildList::~AISideBuildList()
{
	deleteInstance(m_buildList); // note - deletes all in the list.
	m_buildList = nullptr;
}

void AISideBuildList::addInfo(BuildListInfo *info)
{
	// Add to the end of the list.
	if (m_buildList == nullptr) {
		m_buildList = info;
	} else {
		BuildListInfo *cur = m_buildList;
		while (cur && cur->getNext()) {
			cur = cur->getNext();
		}
		DEBUG_ASSERTCRASH(cur && cur->getNext()==nullptr, ("Logic error."));
		cur->setNextBuildList(info);
	}
	info->setNextBuildList(nullptr); // should be at the end of the list.
}

///////////////////////////////////////////////////////////////////////////////////////////////////
// PRIVATE DATA ///////////////////////////////////////////////////////////////////////////////////
///////////////////////////////////////////////////////////////////////////////////////////////////
static const FieldParse TheAIFieldParseTable[] =
{

	{ "StructureSeconds",				INI::parseReal,nullptr,		offsetof( TAiData, m_structureSeconds ) },
	{ "TeamSeconds",						INI::parseReal,nullptr,		offsetof( TAiData, m_teamSeconds ) },
	{ "Wealthy",								INI::parseInt,nullptr,			offsetof( TAiData, m_resourcesWealthy ) },
	{ "Poor",										INI::parseInt,nullptr,		  offsetof( TAiData, m_resourcesPoor ) },
	{ "ForceIdleMSEC",					INI::parseDurationUnsignedInt,nullptr,offsetof( TAiData, m_forceIdleFramesCount )	},
	{ "StructuresWealthyRate",	INI::parseReal,nullptr,		offsetof( TAiData, m_structuresWealthyMod ) },
	{ "TeamsWealthyRate",				INI::parseReal,nullptr,		offsetof( TAiData, m_teamWealthyMod ) },
	{ "StructuresPoorRate",			INI::parseReal,nullptr,		offsetof( TAiData, m_structuresPoorMod ) },
	{ "TeamsPoorRate",					INI::parseReal,nullptr,		offsetof( TAiData, m_teamPoorMod ) },
	{ "TeamResourcesToStart",		INI::parseReal,nullptr,		offsetof( TAiData, m_teamResourcesToBuild ) },
	{ "GuardInnerModifierAI",		INI::parseReal,nullptr,		offsetof( TAiData, m_guardInnerModifierAI ) },
	{ "GuardOuterModifierAI",		INI::parseReal,nullptr,		offsetof( TAiData, m_guardOuterModifierAI ) },
	{ "GuardInnerModifierHuman",INI::parseReal,nullptr,		offsetof( TAiData, m_guardInnerModifierHuman ) },
	{ "GuardOuterModifierHuman",INI::parseReal,nullptr,		offsetof( TAiData, m_guardOuterModifierHuman ) },
	{ "GuardChaseUnitsDuration",				INI::parseDurationUnsignedInt,nullptr,		offsetof( TAiData, m_guardChaseUnitFrames ) },
	{ "GuardEnemyScanRate",				INI::parseDurationUnsignedInt,nullptr,		offsetof( TAiData, m_guardEnemyScanRate ) },
	{ "GuardEnemyReturnScanRate",				INI::parseDurationUnsignedInt,nullptr,		offsetof( TAiData, m_guardEnemyReturnScanRate ) },
	{ "SkirmishGroupFudgeDistance",	INI::parseReal,nullptr,		offsetof( TAiData, m_skirmishGroupFudgeValue ) },

	{ "RepulsedDistance",				INI::parseReal,nullptr,		offsetof( TAiData, m_repulsedDistance ) },
	{ "EnableRepulsors",				INI::parseBool,nullptr,		offsetof( TAiData, m_enableRepulsors ) },

	{	"AlertRangeModifier",			INI::parseReal,nullptr,		offsetof( TAiData, m_alertRangeModifier)	},
	{	"AggressiveRangeModifier",INI::parseReal,nullptr,		offsetof( TAiData, m_aggressiveRangeModifier)	},

	{ "ForceSkirmishAI",				INI::parseBool,nullptr,		offsetof( TAiData, m_forceSkirmishAI ) },
	{ "RotateSkirmishBases",		INI::parseBool,nullptr,		offsetof( TAiData, m_rotateSkirmishBases ) },

	{ "AttackUsesLineOfSight",	INI::parseBool,nullptr,		offsetof( TAiData, m_attackUsesLineOfSight ) },
	{ "AttackIgnoreInsignificantBuildings",	INI::parseBool,nullptr,		offsetof( TAiData, m_attackIgnoreInsignificantBuildings ) },


	{ "AttackPriorityDistanceModifier", INI::parseReal,nullptr, offsetof( TAiData, m_attackPriorityDistanceModifier) },
 	{ "MaxRecruitRadius",				INI::parseReal,nullptr,		offsetof( TAiData, m_maxRecruitDistance ) },
	{ "SkirmishBaseDefenseExtraDistance",	INI::parseReal,nullptr,	offsetof( TAiData, m_skirmishBaseDefenseExtraDistance ) },

 	{ "WallHeight",							INI::parseReal,nullptr,		offsetof( TAiData, m_wallHeight ) },

	{ "SideInfo",			AI::parseSideInfo,			nullptr, 0 },


	{ "SkirmishBuildList",			AI::parseSkirmishBuildList,			nullptr, 0 },


 	{ "MinInfantryForGroup",		INI::parseInt,nullptr,			offsetof( TAiData, m_minInfantryForGroup ) },
 	{ "MinVehiclesForGroup",		INI::parseInt,nullptr,			offsetof( TAiData, m_minVehiclesForGroup ) },

 	{ "MinDistanceForGroup",		INI::parseReal,nullptr,			offsetof( TAiData, m_minDistanceForGroup ) },
 	{ "DistanceRequiresGroup",	INI::parseReal,nullptr,			offsetof( TAiData, m_distanceRequiresGroup ) },
 	{ "MinClumpDensity",				INI::parseReal,nullptr,			offsetof( TAiData, m_minClumpDensity ) },

 	{ "InfantryPathfindDiameter",		INI::parseInt,nullptr,			offsetof( TAiData, m_infantryPathfindDiameter ) },
 	{ "VehiclePathfindDiameter",		INI::parseInt,nullptr,			offsetof( TAiData, m_vehiclePathfindDiameter ) },
 	{ "RebuildDelayTimeSeconds",		INI::parseInt,nullptr,			offsetof( TAiData, m_rebuildDelaySeconds ) },
 	{ "SupplyCenterSafeRadius",			INI::parseReal,nullptr,			offsetof( TAiData, m_supplyCenterSafeRadius ) },

 	{ "AIDozerBoredRadiusModifier",	INI::parseReal,nullptr,			offsetof( TAiData, m_aiDozerBoredRadiusModifier ) },
 	{ "AICrushesInfantry",	INI::parseBool,nullptr,			offsetof( TAiData, m_aiCrushesInfantry ) },

 	{ "MaxRetaliationDistance",	INI::parseReal,nullptr,			offsetof( TAiData, m_maxRetaliateDistance ) },
 	{ "RetaliationFriendsRadius",	INI::parseReal,nullptr,			offsetof( TAiData, m_retaliateFriendsRadius ) },


	{ nullptr,					nullptr,						nullptr,						0 }

};

void AI::parseSideInfo(INI *ini, void *instance, void* /*store*/, const void* /*userData*/)
{
	const char* c = ini->getNextToken();
	AsciiString side(c);

	static const FieldParse myFieldParse[] =
		{
			{ "ResourceGatherersEasy",				INI::parseInt,						nullptr, offsetof( AISideInfo, m_easy ) },
			{ "ResourceGatherersNormal",			INI::parseInt,						nullptr, offsetof( AISideInfo, m_normal ) },
      { "ResourceGatherersHard",				INI::parseInt,						nullptr, offsetof( AISideInfo, m_hard ) },
      { "BaseDefenseStructure1",				INI::parseAsciiString,		nullptr, offsetof( AISideInfo, m_baseDefenseStructure1 ) },
			{ "SkillSet1",										AI::parseSkillSet,				nullptr, offsetof( AISideInfo, m_skillSet1 ) },
			{ "SkillSet2",										AI::parseSkillSet,				nullptr, offsetof( AISideInfo, m_skillSet2 ) },
			{ "SkillSet3",										AI::parseSkillSet,				nullptr, offsetof( AISideInfo, m_skillSet3 ) },
			{ "SkillSet4",										AI::parseSkillSet,				nullptr, offsetof( AISideInfo, m_skillSet4 ) },
			{ "SkillSet5",										AI::parseSkillSet,				nullptr, offsetof( AISideInfo, m_skillSet5 ) },
			{ nullptr,							nullptr,											nullptr, 0 }
		};

	AISideInfo *resourceInfo = ((TAiData*)instance)->m_sideInfo;
	while (resourceInfo) {
		if (side == resourceInfo->m_side) {
			break;
		}
		resourceInfo = resourceInfo->m_next;
	}
	if (resourceInfo==nullptr)
	{
		resourceInfo = newInstance(AISideInfo);
		((TAiData*)instance)->addSideInfo(resourceInfo);
	}
	resourceInfo->m_side = side;
	ini->initFromINI(resourceInfo, myFieldParse);

}

void AI::parseSkillSet(INI *ini, void *instance, void* store, const void* /*userData*/)
{
	static const FieldParse myFieldParse[] =
		{
			{ "Science",											AI::parseScience,					nullptr, 0 },
			{ nullptr,							nullptr,											nullptr, 0 }
		};

	TSkillSet *skillset = ((TSkillSet*)store);
	skillset->m_numSkills = 0;
	ini->initFromINI(store, myFieldParse);
}

void AI::parseScience(INI *ini, void *instance, void* /*store*/, const void* /*userData*/)
{
	TSkillSet *skillset = ((TSkillSet*)instance);
	if (skillset->m_numSkills>=MAX_AI_UPGRADES) {
#ifdef DEBUG_CRASHING
		const char* c = ini->getNextToken();
		DEBUG_CRASH(("Too many SCIENCE skills in skillset. Skill = %s, max is %d", c, MAX_AI_UPGRADES));
#endif
		return;
	}
	skillset->m_skills[skillset->m_numSkills] = SCIENCE_INVALID;
	INI::parseScience(ini, instance, skillset->m_skills+skillset->m_numSkills, nullptr);
	ScienceType science = skillset->m_skills[skillset->m_numSkills];
	if (science != SCIENCE_INVALID) {
		if (TheScienceStore->getSciencePurchaseCost(science)==0) {
			DEBUG_CRASH(("Science %s is not purchaseable, can't be bought.",
				TheScienceStore->getInternalNameForScience(science).str()));
			return;
		}
		skillset->m_numSkills++;
	}
}

void AI::parseSkirmishBuildList(INI *ini, void *instance, void* /*store*/, const void* /*userData*/)
{
	const char* c = ini->getNextToken();
	AsciiString faction(c);

	static const FieldParse myFieldParse[] =
		{
			{ "Structure",			BuildListInfo::parseStructure,			nullptr, 0 },
			{ nullptr,							nullptr,											nullptr, 0 }
		};

	AISideBuildList *build = newInstance(AISideBuildList)(faction);
	ini->initFromINI(build, myFieldParse);
	((TAiData*)instance)->addFactionBuildList(build);

}

//--------------------------------------------------------------------------------------------------------

/// The AI system singleton
AI *TheAI = nullptr;


/**
 * Constructor for the AI system
 */
AI::AI()
{
	m_aiData = NEW TAiData;
	m_pathfinder = NEW Pathfinder;
	m_nextMoveChannelID = 1;
	m_nextFormationID = NO_FORMATION_ID;
}

/**
 * Initialize the AI system
 */
void AI::init()
{
	m_nextGroupID = 0;
}

/**
 * Reset the AI system in preparation for a new map
 */
void AI::reset()
{
	m_moveWaves.clear();
	m_pathfinder->reset();
	while (m_aiData && m_aiData->m_next) {
		TAiData *cur = m_aiData;
		m_aiData = m_aiData->m_next;
		delete cur;
	}

#if RETAIL_COMPATIBLE_AIGROUP
	while (!m_groupList.empty())
	{
		AIGroup *groupToRemove = m_groupList.front();
		if (groupToRemove)
		{
			destroyGroup(groupToRemove);
		}
		else
		{
			m_groupList.pop_front(); // nullptr group, just kill from list.  Shouldn't really happen, but just in case.
		}
	}
#else
	DEBUG_ASSERTCRASH(m_groupList.empty(), ("AI::m_groupList is expected empty already"));

	m_groupList.clear(); // Clear just in case...
#endif

	m_nextGroupID = 0;
	m_nextFormationID = NO_FORMATION_ID;
	getNextFormationID(); // increment once past NO_FORMATION_ID.  jba.
	for (size_t c = 0; c < m_moveChannels.size(); ++c)
		delete m_moveChannels[c];
	m_moveChannels.clear();
	channelMoveReset();
	m_nextMoveChannelID = 1;
}

/**
 * Update the AI system
 */
void AI::update()
{
	freeFinishedMoveChannels();
	issueDueMoveWaves();

	// Do pathfinding.
	m_pathfinder->processPathfindQueue();

	// run player updates
	{
		ThePlayerList->UPDATE();
	}

}

/**
 * Destroy the AI system
 */
AI::~AI()
{
	delete m_pathfinder;
	m_pathfinder = nullptr;

	while (m_aiData)
	{
		TAiData *cur = m_aiData;
		m_aiData = m_aiData->m_next;
		delete cur;
	}
}


void AI::newOverride()
{
	TAiData *cur = m_aiData;
	m_aiData = NEW TAiData;
	*m_aiData = *cur;
	m_aiData->m_sideInfo = nullptr;
	AISideInfo *info = cur->m_sideInfo;
	while (info) {
		AISideInfo *newInfo = newInstance(AISideInfo);
		*newInfo = *info;
		newInfo->m_next = nullptr;
		addSideInfo(newInfo);
		info = info->m_next;
	}
	m_aiData->m_sideBuildLists = nullptr;
	AISideBuildList *build = cur->m_sideBuildLists;
	while (build) {
		AISideBuildList *newbuild = newInstance(AISideBuildList)(build->m_side);
		newbuild->m_next = nullptr;
		newbuild->m_buildList = build->m_buildList->duplicate();
		m_aiData->addFactionBuildList(newbuild);
		build = build->m_next;
	}
	m_aiData->m_next = cur;
}

void AI::addSideInfo(AISideInfo *infoToAdd)
{
	m_aiData->addSideInfo(infoToAdd);

}

//-------------------------------------------------------------------------------------------------
/** Parse GameData entry */
//-------------------------------------------------------------------------------------------------
void AI::parseAiDataDefinition( INI* ini )
{
	if( TheAI )
	{

		//
		// if the type of loading we're doing creates override data, we need to
		// be loading into a new override item
		//
		if( ini->getLoadType() == INI_LOAD_CREATE_OVERRIDES )
			TheAI->newOverride();

		// parse the ini weapon definition
		ini->initFromINI( TheAI->m_aiData, TheAIFieldParseTable );

	}
}




//--------------------------------------------------------------------------------------------------------
/**
 * Create a new AI Group
 */
AIGroupPtr AI::createGroup()
{
	// create a new instance
#if RETAIL_COMPATIBLE_AIGROUP
	AIGroup *group = newInstance(AIGroup);
#else
	AIGroupPtr group;
	group.Assign_No_Add_Ref(newInstance(AIGroup));
#endif

	// add it to the list
//	DEBUG_LOG(("***AIGROUP %x is being added to m_groupList.", group ));
#if RETAIL_COMPATIBLE_AIGROUP
	m_groupList.push_back( group );
#else
	m_groupList.push_back( group.Peek() );
#endif

	return group;
}

/**
 * Destroy the given AI Group
 */
void AI::destroyGroup( AIGroup *group )
{
	std::list<AIGroup *>::iterator i = std::find( m_groupList.begin(), m_groupList.end(), group );

	// make sure group is actually in the list
	if (i == m_groupList.end())
		return;

	DEBUG_ASSERTCRASH(group != nullptr, ("A null group made its way into the AIGroup list.. jkmcd"));

	// remove it
//	DEBUG_LOG(("***AIGROUP %x is being removed from m_groupList.", group ));
	m_groupList.erase( i );

	// destroy group
	deleteInstance(group);
}

/**
 * Given an ID, return the associated AIGroup
 */
AIGroup *AI::findGroup( UnsignedInt id )
{
	/// @todo Optimize this (MSB)
	std::list<AIGroup *>::iterator i;
	for( i=m_groupList.begin(); i!=m_groupList.end(); ++i )
		if ((*i)->getID() == id)
			return (*i);

	return nullptr;
}

//--------------------------------------------------------------------------------------------------------
/**
 * Get the next formation id.
 */
FormationID AI::getNextFormationID()
{
	FormationID nextVal = m_nextFormationID;
	m_nextFormationID = (FormationID) (nextVal+1);
	return nextVal;
}

//-----------------------------------------------------------------------------
class PartitionFilterLiveMapEnemies : public PartitionFilter
{
private:
	const Object *m_obj;
public:
	PartitionFilterLiveMapEnemies(const Object *obj) : m_obj(obj) { }

	virtual Bool allow(Object *objOther) override
	{
		// this is way fast (bit test) so do it first.
		if (objOther->isEffectivelyDead())
			return false;

		// this is also way fast (bit test) so do it next.
		if (objOther->isOffMap() != m_obj->isOffMap())
			return false;

		Relationship r = m_obj->getRelationship(objOther);
		if (r != ENEMIES)
			return false;

		return true;
	}

#if defined(RTS_DEBUG)
	virtual const char* debugGetName() override { return "PartitionFilterLiveMapEnemies"; }
#endif
};

//-----------------------------------------------------------------------------
class PartitionFilterWithinAttackRange : public PartitionFilter
{
private:
	const Object* m_obj;
public:
	PartitionFilterWithinAttackRange(const Object* obj) : m_obj(obj) { }

	/**
		Retro42: a small buffer past weapon range (GENERALS42_TGT_RANGEBUFFER, 1.0 = retail).

		Retail clamps a HUMAN player's auto-acquire to exactly weapon range, which produces the
		annoyance the player described: you have a whole army in contact and only the one unit whose
		range just reaches is firing, while everyone else stands there. A hard cut-off at exactly
		maxRange is also arbitrary -- a step forward would put them in range. Buffering the ACQUIRE
		test (not the firing test -- the weapon still has to close to shoot) lets the rest of the line
		commit to the same engagement instead of idling a few world-units short.

		Only active while the smart-target feature is on, so retail behaviour stays untouched.
	*/
	static Real rangeBuffer()
	{
		static const Real s_buf = getenv("GENERALS42_TGT_RANGEBUFFER")
			? (Real)atof(getenv("GENERALS42_TGT_RANGEBUFFER")) : 1.15f;
		return (s_buf < 1.0f) ? 1.0f : s_buf;
	}

	virtual Bool allow(Object* objOther) override
	{
		const Bool useBuffer = AITargetScoring::isEnabledFor( m_obj );
		const Real buf = useBuffer ? rangeBuffer() : 1.0f;

		for (Int i = 0; i < WEAPONSLOT_COUNT;	i++ )
		{
			// ignore empty slots.
			const Weapon* w = m_obj->getWeaponInWeaponSlot((WeaponSlotType)i);
			if (w == nullptr)
				continue;

			if (w->isWithinAttackRange(m_obj, objOther))
				return true;

			if (buf > 1.0f)
			{
				const Real reach = w->getAttackRange(m_obj) * buf;
				if (ThePartitionManager->getDistanceSquared(m_obj, objOther, FROM_BOUNDINGSPHERE_2D)
				    <= reach * reach)
					return true;
			}
		}
		return false;
	}

#if defined(RTS_DEBUG)
	virtual const char* debugGetName() override { return "PartitionFilterWithinAttackRange"; }
#endif
};


typedef struct
{
	Int priority;
	const AttackPriorityInfo *info;
} TPriorityInfo;

static void priorityFunc(Object *obj, void *userData)
{
	TPriorityInfo *dp;
	dp = (TPriorityInfo*)userData;
	Int curPriority = dp->info->getPriority(obj->getTemplate());
	if (curPriority>dp->priority) {
		dp->priority = curPriority;
	}
}


//-----------------------------------------------------------------------------
/**
 * Retro42 research probe -- see the declaration in AI.h. What would a WIDER acquisition radius
 * newly find? Deliberately hand-rolled rather than routed through findClosestEnemy: that function
 * books a claim in the smart-target claim ledger, which would perturb the sim this is measuring.
 */
/*static*/ void AI::probeAcquireBand( const Object *me, Real narrowRange, Real wideRange,
	Int& outInBand, Int& outLosClear, Real& outNearest )
{
	outInBand   = 0;
	outLosClear = 0;
	outNearest  = 0.0f;

	if (me == nullptr || wideRange <= narrowRange)
		return;

	PartitionFilterLiveMapEnemies    filterObvious(me);
	PartitionFilterPossibleToAttack  filterAttack(ATTACK_NEW_TARGET, me, CMD_FROM_AI);
	PartitionFilterStealthedAndUndetected filterStealth(me, false);
	PartitionFilter* filters[] = { &filterObvious, &filterAttack, &filterStealth, nullptr };

	PartitionFilterLineOfSight filterLOS(me);

	ObjectIterator* iter = ThePartitionManager->iterateObjectsInRange(
		me, wideRange, FROM_BOUNDINGSPHERE_2D, filters, ITER_FASTEST );
	MemoryPoolObjectHolder holder(iter);

	for (Object* cand = iter->first(); cand != nullptr; cand = iter->next())
	{
		const Real d = sqrtf( ThePartitionManager->getDistanceSquared( me, cand, FROM_BOUNDINGSPHERE_2D ) );
		if (d <= narrowRange)
			continue;                       // the narrow scan already had this one -- not a gain

		++outInBand;
		if (outNearest == 0.0f || d < outNearest)
			outNearest = d;
		if (filterLOS.allow( cand ))
			++outLosClear;
	}
}

//-----------------------------------------------------------------------------
/**
 * Return the closest enemy, according to the qualifiers.
 */
Object *AI::findClosestEnemy( const Object *me, Real range, UnsignedInt qualifiers,
														 const AttackPriorityInfo *info, PartitionFilter *optionalFilter)
{

	if ((qualifiers & CAN_ATTACK) && !me->isAbleToAttack())
	{
		/*
			PartitionFilterPossibleToAttack would filter out everything anyway,
			so just punt here.
		*/
		return nullptr;
	}

	// only consider live, on-map enemies.
	// since this gets called a ton, I made a special custom filter to
	// combine several canned ones, in the name of speed (srj)
	PartitionFilterLiveMapEnemies filterObvious(me);

	PartitionFilterWithinAttackRange filterWithinAttackRange(me);

	// never target buildings (unless they can attack)
	PartitionFilterRejectBuildings filterBldgs(me);

	// Retro42: never auto-acquire the building an ally is capturing (see the filter). Applied
	// whatever the qualifiers say about buildings -- an attack-move must spare it too.
	PartitionFilterRejectBeingCaptured filterCapture(me);

	// and only stuff that isn't stealthed (and not detected)
	// (note that stealthed allies aren't hidden from us, but we're only looking for enemies here)
	// *** This doesn't cut it anymore. Bombtrucks can be disguised as an enemy member meaning we
	//     still want to acquire it -- however this old filter fails because the unit is stealthed.
	//PartitionFilterRejectByObjectStatus filterStealth(OBJECT_STATUS_STEALTHED, OBJECT_STATUS_DETECTED);
	// *** Use this new filter
	PartitionFilterStealthedAndUndetected filterStealth( me, false );

	// (optional) only stuff we can see.
	PartitionFilterLineOfSight	filterLOS(me);

	// (optional) only stuff we can attack
	PartitionFilterPossibleToAttack filterAttack(ATTACK_NEW_TARGET, me, CMD_FROM_AI);

	// (optional) only stuff that is significant
	PartitionFilterInsignificantBuildings filterInsignificant(true, false);

	// (optional) only stuff clear of fog
	PartitionFilterFreeOfFog filterFogged(me->getControllingPlayer()->getPlayerIndex());

	PartitionFilter *filters[16];
	Int numFilters = 0;

	// Important note: the filters are called in order, and once one rejects an object,
	// the remaining ones are not called, so you should endeavor to
	// arrange them such that the most-coarse (ie, the ones that will usually REJECT
	// the most objects) should come first.
	//
	// srj sez: I actually did profiling on USA04 (enabling FILTER_PROFILING in partition mgr)
	// to determine the order of these. some observations:
	//
	// -- filterTeam is BY FAR the best to put first (since most things near you tend to be nonenemies).
	// -- filterLOS tends to reject a very large number, but is computationally expensive
	// -- filterStealth is BY FAR the least common to be useful, so it goes last.
	// GS Fog check used to be inside can attack, so it feels right to be right after it

	filters[numFilters++] = &filterObvious;

	if( !(qualifiers & ATTACK_BUILDINGS) )
		filters[numFilters++] = &filterBldgs;

	filters[numFilters++] = &filterCapture;

	if (qualifiers & WITHIN_ATTACK_RANGE)
		filters[numFilters++] = &filterWithinAttackRange;

	if (qualifiers & CAN_SEE)
		filters[numFilters++] = &filterLOS;

	if (qualifiers & CAN_ATTACK)
		filters[numFilters++] = &filterAttack;

	if (qualifiers & UNFOGGED)
		filters[numFilters++] = &filterFogged;

	if (qualifiers & IGNORE_INSIGNIFICANT_BUILDINGS)
		filters[numFilters++] = &filterInsignificant;

	filters[numFilters++] = &filterStealth;

	if (optionalFilter)
	{
		filters[numFilters++] = optionalFilter;
	}

	filters[numFilters] = nullptr;

	// Retro42 smart target picking (GENERALS42_SMARTTGT=0 reverts to retail on both paths below).
	// This is THE chokepoint: idle mood scans, attack-move, patrol, guard and turrets/base defenses all
	// funnel here, so one insertion covers the whole game.
	//
	// PERF: retail's fast path early-outs on distance; the scored path cannot. We deliberately iterate
	// UNSORTED (ITER_FASTEST) and track a running best -- O(n) with no sort -- instead of borrowing
	// retail's ITER_SORTED_NEAR_TO_FAR, whose sort is the real cost at 100+ units. That loses the
	// near-to-far early exit, so ties must be broken explicitly (below) rather than by arrival order.
	if (AITargetScoring::isEnabledFor( me ))
	{
		const Bool haveScriptInfo = (info != nullptr && info != TheScriptEngine->getDefaultAttackInfo());

		AITargetScanContext ctx;
		AITargetScoring::buildScanContext( me, ctx );

		Object* bestObj      = nullptr;
		Int     bestScore    = 0;
		Int     bestBasePri  = 0;
		Real    bestDistSqr  = 0.0f;
		ObjectID bestID      = INVALID_ID;

		ObjectIterator* it = ThePartitionManager->iterateObjectsInRange(me, range, FROM_BOUNDINGSPHERE_2D, filters, ITER_FASTEST);
		MemoryPoolObjectHolder hold(it);
		for (Object* cand = it->first(); cand; cand = it->next())
		{
			// Scripted per-map priorities keep their retail meaning and still dominate: our terms are
			// added on top of this number, in the same units. Campaign behaviour must not change.
			Int basePriority = AITargetScoring::TGT_DEFAULT_BASE_PRIORITY;
			if (haveScriptInfo)
			{
				basePriority = info->getPriority( cand->getTemplate() );
				if (basePriority == 0)
					continue;   // retail rule: never attack a 0-priority target

				// retail's garrison peek -- a building inherits the highest priority of who is inside
				ContainModuleInterface* contain = cand->getContain();
				if (contain)
				{
					TPriorityInfo pi;
					pi.priority = basePriority;
					pi.info     = info;
					contain->iterateContained( priorityFunc, &pi, false );
					if (pi.priority > basePriority)
						basePriority = pi.priority;
				}
			}

			Real distSqr = 0.0f;
			const Int score = AITargetScoring::scoreTarget( ctx, cand, basePriority, distSqr );

			// Tie-break chain, in order: score, then raw priority (retail's own secondary rule), then
			// NEAREST, then ObjectID. Distance is the meaningful tiebreak -- the distance term is
			// integer-quantised, so many candidates share a score -- and resolving it by distance is
			// what retail did implicitly via sorted iteration. The ObjectID step is purely a
			// determinism backstop for exact ties (symmetric spawns in the test scenarios).
			Bool better = FALSE;
			if (bestObj == nullptr)
				better = TRUE;
			else if (score != bestScore)
				better = (score > bestScore);
			else if (basePriority != bestBasePri)
				better = (basePriority > bestBasePri);
			else if (distSqr != bestDistSqr)
				better = (distSqr < bestDistSqr);
			else
				better = (cand->getID() < bestID);

			if (better)
			{
				bestObj     = cand;
				bestScore   = score;
				bestBasePri = basePriority;
				bestDistSqr = distSqr;
				bestID      = cand->getID();
			}
		}

		if (bestObj != nullptr)
		{
			// Committed-damage ledger: book what I am about to commit to this target, so the next unit to scan sees it
			// and spreads instead of piling on. A CRUSHER books the target's full health -- a committed
			// crush is lethal on arrival, and the point is to stop everyone else wasting shots on
			// infantry that is about to be flattened (tank guns do 10% to infantry: a slow, pointless
			// kill when a crush is instant).
			Real committing = 0.0f;
			Bool crushClaim = FALSE;
			const AITargetProfile* bp = AITargetScoring::getProfile( bestObj->getTemplate() );
			if (bp != nullptr && bp->m_armor != nullptr && ctx.m_myDamage > 0.0f)
				committing = bp->m_armor->adjustDamage( ctx.m_myDamageType, ctx.m_myDamage ) * ctx.m_myShotsPerClaim;

			if (me->getCrusherLevel() > 0 && me->canCrushOrSquish( bestObj, TEST_CRUSH_OR_SQUISH )
			    && bestObj->getBodyModule() != nullptr)
			{
				committing = bestObj->getBodyModule()->getHealth();
				crushClaim = TRUE;
			}

			AITargetScoring::claimTarget( bestObj->getID(), committing, me->getID(), crushClaim );

			SMARTAI_LOG("SMARTTGT %s id=%d picks %s id=%d score=%d dist=%.0f\n",
				me->getTemplate()->getName().str(), (Int)me->getID(),
				bestObj->getTemplate()->getName().str(), (Int)bestObj->getID(),
				bestScore, (Real)sqrt(bestDistSqr));
		}
		return bestObj;
	}

	if (info == nullptr || info == TheScriptEngine->getDefaultAttackInfo())
	{
		// No additional attack info, so just return the closest one.
		Object* o = ThePartitionManager->getClosestObject( me, range, FROM_BOUNDINGSPHERE_2D, filters );

		// Log retail's pick too, so the two targeting modes can be compared decision-by-decision and
		// not just by who survives. Same line shape as SMARTTGT; costs nothing when AILOG is unset.
		if (o != nullptr)
		{
			SMARTAI_LOG("RETAILTGT %s id=%d picks %s id=%d\n",
				me->getTemplate()->getName().str(), (Int)me->getID(),
				o->getTemplate()->getName().str(), (Int)o->getID());
		}
		return o;
	}

	Object *bestEnemy = nullptr;
	Int			effectivePriority=0;
	Int			actualPriority=0;
	ObjectIterator *iter = ThePartitionManager->iterateObjectsInRange(me, range, FROM_BOUNDINGSPHERE_2D, filters, ITER_SORTED_NEAR_TO_FAR);
	MemoryPoolObjectHolder holder(iter);
	for (Object *theEnemy = iter->first(); theEnemy; theEnemy = iter->next())
	{
		Int curPriority = info->getPriority(theEnemy->getTemplate());
		if (curPriority == 0)
			continue; // don't attack 0 priority targets.

		/* check for garrisoned buildings/vehicles & see if a higher priority unit is inside. */
		ContainModuleInterface* contain = theEnemy->getContain();
		if (contain) {
			TPriorityInfo priorityInfo;
			priorityInfo.priority = curPriority;
			priorityInfo.info = info;
			contain->iterateContained( priorityFunc, &priorityInfo, false ) ;
			if (priorityInfo.priority > curPriority) {
				curPriority = priorityInfo.priority;
			}
		}

		Real distSqr = ThePartitionManager->getDistanceSquared(me, theEnemy, FROM_BOUNDINGSPHERE_2D);
		Real dist = WWMath::SqrtOrigin(distSqr);
		Int modifier = (Int)WWMath::Div_FixNaN(dist, getAiData()->m_attackPriorityDistanceModifier, 0.0f);
		Int modPriority = curPriority-modifier;
		if (modPriority < 1)
			modPriority = 1;
		if (modPriority > effectivePriority)
		{
			effectivePriority = modPriority;
			actualPriority = curPriority;
			bestEnemy = theEnemy;
		}
		if (modPriority == effectivePriority && curPriority > actualPriority)
		{
			effectivePriority = modPriority;
			actualPriority = curPriority;
			bestEnemy = theEnemy;
		}
	}
	if (bestEnemy) {
		//DEBUG_LOG(("Find closest found %s, hunter %s, info %s", bestEnemy->getTemplate()->getName().str(),
		//	me->getTemplate()->getName().str(), info->getName().str()));
	}
	return bestEnemy;
}




 /////////////////////////////
/**
 * Return the closest ally, according to the qualifiers.
 */
Object *AI::findClosestAlly( const Object *me, Real range, UnsignedInt qualifiers)
{
	// never target buildings (unless they can attack)
	PartitionFilterRejectBuildings		filterBldgs(me);

	// only consider allies.
	PartitionFilterRelationship	filterTeam(me, PartitionFilterRelationship::ALLOW_ALLIES);

	// and only stuff that is not dead
	PartitionFilterAlive filterAlive;

	// and on map (or not)
	PartitionFilterSameMapStatus filterMapStatus(me);

	// (optional) only stuff we can see.
	PartitionFilterLineOfSight	filterLOS(me);

	PartitionFilter *filters[16];
	Int numFilters = 0;

	filters[numFilters++] = &filterBldgs;
	filters[numFilters++] = &filterTeam;
	filters[numFilters++] = &filterAlive;
	filters[numFilters++] = &filterMapStatus;

	if (qualifiers & CAN_SEE)
		filters[numFilters++] = &filterLOS;

	filters[numFilters] = nullptr;

	return ThePartitionManager->getClosestObject( me, range, FROM_BOUNDINGSPHERE_2D, filters );
}
/////////////////////////////



 /////////////////////////////
/**
 * Return the closest repulsor.
 */
Object *AI::findClosestRepulsor( const Object *me, Real range)
{

	if (!getAiData()->m_enableRepulsors) {
		return nullptr;
	}

	// never target buildings (unless they can attack)
	PartitionFilterRepulsor		filter(me);

	// and only stuff that isn't stealthed (and not detected)
	// (note that stealthed allies aren't hidden from us, but that's ok. jba.)
	PartitionFilterRejectByObjectStatus filterStealth( MAKE_OBJECT_STATUS_MASK( OBJECT_STATUS_STEALTHED ),
																										 MAKE_OBJECT_STATUS_MASK2( OBJECT_STATUS_DETECTED, OBJECT_STATUS_DISGUISED ) );

	PartitionFilter *filters[16];
	Int numFilters = 0;

	filters[numFilters++] = &filter;
	filters[numFilters++] = &filterStealth;
	filters[numFilters] = nullptr;

	return ThePartitionManager->getClosestObject( me, range, FROM_BOUNDINGSPHERE_2D, filters );
}
/////////////////////////////

Real AI::getAdjustedVisionRangeForObject(const Object *object, Int factorsToConsider)
{
	Real originalRange = object->getVisionRange();
	const AIUpdateInterface *ai = object->getAI();
	const TAiData *aiData = TheAI->getAiData();

	if (!ai)
	{
		DEBUG_CRASH(("Unit without AI ('%s') calling AI::getAdjustedVisionRangeForObject. Notify jkmcd.", object->getTemplate()->getName().str()));
		return 0.0f;
	}

	UnsignedInt moodMatrixVal = ai->getMoodMatrixValue();

	// ⚠️ Retro42 static siege: for a unit that never moves on its own, "how far will I come to
	// you" is not a meaningful number, so the inner (acquire) and outer (chase) radii collapse into
	// ONE: what can I shoot from where I am planted. Retail derives both from VISION -- for a Nuke
	// Cannon that is acquire at 180x1.8=324 and chase to 180x2.2=396, i.e. it hunts 46wu past its own
	// reach while refusing to acquire the last 26wu of it. Both wrong, and in opposite directions.
	// (This mirrors the retail rule immediately below, where a CONTAINED unit also swaps its scaled
	// vision for its weapon range -- same idea, for a unit that likewise cannot reposition.)
	if (ai->isStaticSiege())
		return object->getLargestWeaponRange();

	if (factorsToConsider & AI_VISIONFACTOR_OWNERTYPE)
	{
		Bool playerIsHuman = (moodMatrixVal & MM_Controller_Player) != 0;

		if (playerIsHuman)
		{
			if (factorsToConsider & AI_VISIONFACTOR_GUARDINNER)
				originalRange *= aiData->m_guardInnerModifierHuman;
			else
				originalRange *= aiData->m_guardOuterModifierHuman;
		}
		else
		{
			if (factorsToConsider & AI_VISIONFACTOR_GUARDINNER)
				originalRange *= aiData->m_guardInnerModifierAI;
			else
				originalRange *= aiData->m_guardOuterModifierAI;
		}
	}

	if (object->getContainedBy() != nullptr)
	{
		originalRange = object->getLargestWeaponRange();
	}
	else
	{
		if ((factorsToConsider & AI_VISIONFACTOR_MOOD) && ((moodMatrixVal & MM_Controller_Player) == 0) )
		{
			switch(moodMatrixVal & MM_Mood_Bitmask)
			{
				case MM_Mood_Sleep:
					return 0.0f;

				case MM_Mood_Passive:
				case MM_Mood_Normal:
					break;

				case MM_Mood_Alert:
					originalRange *= TheAI->getAiData()->m_alertRangeModifier;
					break;

				case MM_Mood_Aggressive:
					originalRange *= TheAI->getAiData()->m_aggressiveRangeModifier;
					break;
			}
		}
	}

#if defined(RTS_DEBUG)
	if (TheGlobalData->m_debugVisibility)
	{
		// ICK. This really nasty statement is used so that we only initialize this color once.
		// It should be exactly double the intensity of its targettable brother.
		static RGBColor theAdjustedVisionColor = {
			(TheGlobalData->m_debugVisibilityTargettableColor.red * 2 <= 1.0f ?
				TheGlobalData->m_debugVisibilityTargettableColor.red * 2 :
				1.0f),
			(TheGlobalData->m_debugVisibilityTargettableColor.green * 2 <= 1.0f ?
				TheGlobalData->m_debugVisibilityTargettableColor.green * 2 :
				1.0f),
			(TheGlobalData->m_debugVisibilityTargettableColor.blue * 2 <= 1.0f ?
				TheGlobalData->m_debugVisibilityTargettableColor.blue * 2 :
				1.0f)
		};

		Vector3 pos(originalRange, 0, 0);
		for (int i = 0; i < TheGlobalData->m_debugVisibilityTileCount; ++i)
		{
			pos.Rotate_Z(1.0f * i / TheGlobalData->m_debugVisibilityTileCount * 2 * PI);
			Coord3D coord = { pos.X + object->getPosition()->x, pos.Y + object->getPosition()->y, pos.Z + object->getPosition()->z };

			addIcon(&coord, TheGlobalData->m_debugVisibilityTileWidth,
											TheGlobalData->m_debugVisibilityTileDuration,
											theAdjustedVisionColor);
		}
	}
#endif
	return originalRange;
}

//-------------------------------------------------------------------------------------------------
TAiData::TAiData() :
m_next(nullptr),
m_sideInfo(nullptr),
m_attackIgnoreInsignificantBuildings(false),
m_skirmishGroupFudgeValue(0.0f),
m_structureSeconds(0),
m_teamSeconds(0),
m_resourcesWealthy(0),
m_resourcesPoor(0),
m_forceIdleFramesCount(1),
m_structuresWealthyMod(0),
m_teamPoorMod(0),
m_teamResourcesToBuild(0),
m_guardInnerModifierAI(0),
m_guardOuterModifierAI(0),
m_guardInnerModifierHuman(0),
m_guardOuterModifierHuman(0),
m_guardChaseUnitFrames(0),
m_guardEnemyScanRate(LOGICFRAMES_PER_SECOND/2),
m_guardEnemyReturnScanRate(LOGICFRAMES_PER_SECOND),
m_wallHeight(0),
m_alertRangeModifier(0),
m_aggressiveRangeModifier(0),
m_attackPriorityDistanceModifier(0),
m_maxRecruitDistance(0),
m_skirmishBaseDefenseExtraDistance(0),
m_repulsedDistance(0),
m_enableRepulsors(false),
m_forceSkirmishAI(false),
m_rotateSkirmishBases(false),
m_attackUsesLineOfSight(true),
m_minInfantryForGroup(3),
m_minVehiclesForGroup(4),
m_minDistanceForGroup(100),
m_minClumpDensity(0.5f),
m_infantryPathfindDiameter(6),
m_vehiclePathfindDiameter(6),
m_supplyCenterSafeRadius(250),
m_rebuildDelaySeconds(10),
m_distanceRequiresGroup(0.0f),
m_sideBuildLists(nullptr),
m_structuresPoorMod(0.0f),
m_teamWealthyMod(0.0f),
m_aiDozerBoredRadiusModifier(2.0),
m_aiCrushesInfantry(true),
m_maxRetaliateDistance(210.0f),
m_retaliateFriendsRadius(120.0f)
{
}

//-------------------------------------------------------------------------------------------------
void TAiData::crc( Xfer *xfer )
{
	xfer->xferReal( &m_structureSeconds );
	xfer->xferReal( &m_teamSeconds );
	xfer->xferInt( &m_resourcesWealthy );
	xfer->xferInt( &m_resourcesPoor );
	xfer->xferUnsignedInt( &m_forceIdleFramesCount );
	xfer->xferReal( &m_structuresWealthyMod );
	xfer->xferReal( &m_teamWealthyMod );
	xfer->xferReal( &m_structuresPoorMod );
	xfer->xferReal( &m_teamPoorMod );
	xfer->xferReal( &m_teamResourcesToBuild );
	xfer->xferReal( &m_guardInnerModifierAI );
	xfer->xferReal( &m_guardOuterModifierAI );
	xfer->xferReal( &m_guardInnerModifierHuman );
	xfer->xferReal( &m_guardOuterModifierHuman );
	xfer->xferUnsignedInt( &m_guardChaseUnitFrames );
	xfer->xferUnsignedInt( &m_guardEnemyScanRate );
	xfer->xferUnsignedInt( &m_guardEnemyReturnScanRate );
	xfer->xferReal( &m_alertRangeModifier );
	xfer->xferReal( &m_aggressiveRangeModifier );
	xfer->xferReal( &m_attackPriorityDistanceModifier );
	xfer->xferReal( &m_maxRecruitDistance );
	xfer->xferReal( &m_skirmishBaseDefenseExtraDistance );
	xfer->xferReal( &m_repulsedDistance );
	xfer->xferBool( &m_enableRepulsors );
	CRCGEN_LOG(("CRC after AI TAiData for frame %d is 0x%8.8X", TheGameLogic->getFrame(), ((XferCRC *)xfer)->getCRC()));

}

//-----------------------------------------------------------------------------
void TAiData::xfer( Xfer *xfer )
{

	// version
	XferVersion currentVersion = 1;
	XferVersion version = currentVersion;
	xfer->xferVersion( &version, currentVersion );

}

//-----------------------------------------------------------------------------
void TAiData::loadPostProcess()
{

}

//-----------------------------------------------------------------------------
void AI::crc( Xfer *xfer )
{

	xfer->xferSnapshot( m_pathfinder );
	CRCGEN_LOG(("CRC after AI pathfinder for frame %d is 0x%8.8X", TheGameLogic->getFrame(), ((XferCRC *)xfer)->getCRC()));

	AsciiString marker;
	TAiData *aiData = m_aiData;
	while (aiData)
	{
		marker = "MARKER:TAiData";
		xfer->xferAsciiString(&marker);
		xfer->xferSnapshot( aiData );
		aiData = aiData->m_next;
	}

	for (std::list<AIGroup *>::iterator groupIt = m_groupList.begin(); groupIt != m_groupList.end(); ++groupIt)
	{
		if (*groupIt)
		{
			marker = "MARKER:AIGroup";
			xfer->xferAsciiString(&marker);
			xfer->xferSnapshot( (*groupIt) );
		}
	}

}

//-----------------------------------------------------------------------------
void AI::xfer( Xfer *xfer )
{

	// version
	XferVersion currentVersion = 8;
	XferVersion version = currentVersion;
	xfer->xferVersion( &version, currentVersion );

	// v2: pending move waves
	if (version >= 2)
	{
		UnsignedShort count = (UnsignedShort)m_moveWaves.size();
		xfer->xferUnsignedShort( &count );
		if (xfer->getXferMode() == XFER_LOAD)
			m_moveWaves.resize( count );
		for (UnsignedShort w = 0; w < count; ++w)
		{
			MoveWave& mw = m_moveWaves[w];
			xfer->xferUnsignedInt( &mw.frame );
			xfer->xferCoord3D( &mw.goal );
			xfer->xferInt( &mw.cmdSource );
			xfer->xferInt( &mw.orderTotal );
			UnsignedShort n = (UnsignedShort)mw.ids.size();
			xfer->xferUnsignedShort( &n );
			if (xfer->getXferMode() == XFER_LOAD)
				mw.ids.resize( n );
			for (UnsignedShort i = 0; i < n; ++i)
				xfer->xferObjectID( &mw.ids[i] );
		}
	}
	// v3: move channels
	if (version >= 3)
	{
		xfer->xferUnsignedInt( &m_nextMoveChannelID );
		UnsignedShort count = (UnsignedShort)m_moveChannels.size();
		xfer->xferUnsignedShort( &count );
		if (xfer->getXferMode() == XFER_LOAD)
		{
			for (size_t c = 0; c < m_moveChannels.size(); ++c)
				delete m_moveChannels[c];
			m_moveChannels.clear();
			for (UnsignedShort c = 0; c < count; ++c)
			{
				MoveChannel *lc = new MoveChannel();
				// not saved: collected again by the members on their next update
				lc->frontS = lc->frontNext = -1.0e9f;
				lc->tailS = lc->tailNext = 1.0e9f;
				lc->leftEdge = lc->leftNext = -1.0e9f;
				lc->rightEdge = lc->rightNext = 1.0e9f;
				lc->spanFrame = 0;
				lc->spanMember = INVALID_ID;
				lc->meetCheckFrame = 0;
				lc->oncoming = FALSE;
				lc->oncomingToS = -1.0e9f;
				m_moveChannels.push_back( lc );
			}
		}
		for (UnsignedShort c = 0; c < count; ++c)
		{
			MoveChannel *mc = m_moveChannels[c];
			xfer->xferUnsignedInt( &mc->id );
			xfer->xferCoord3D( &mc->goal );
			xfer->xferInt( &mc->members );
			xfer->xferInt( &mc->refs );
			xfer->xferReal( &mc->parkedEdge );
			xfer->xferReal( &mc->paceVmax );
			if (version >= 4)
			{
				Int rowsReleased = 0;   // v4 saved the dispatch rows' release; the rows are gone
				xfer->xferInt( &rowsReleased );
			}
			mc->channel.xfer( xfer );
			UnsignedShort np = (UnsignedShort)mc->points.size();
			xfer->xferUnsignedShort( &np );
			if (xfer->getXferMode() == XFER_LOAD)
				mc->points.resize( np );
			for (UnsignedShort k = 0; k < np; ++k)
			{
				xfer->xferReal( &mc->points[k].s );
				xfer->xferReal( &mc->points[k].t );
				xfer->xferObjectID( &mc->points[k].owner );
			}
			// v5: which of two orders has the way, as decided when the younger one started
			if (version >= 5)
			{
				UnsignedShort nw = (UnsignedShort)mc->wayOver.size();
				xfer->xferUnsignedShort( &nw );
				if (xfer->getXferMode() == XFER_LOAD)
					mc->wayOver.resize( nw );
				for (UnsignedShort k = 0; k < nw; ++k)
				{
					xfer->xferUnsignedInt( &mc->wayOver[k].other );
					xfer->xferBool( &mc->wayOver[k].mine );
				}
			}
			// v6: when the order was last given, and whether it is urgent
			if (version >= 6)
			{
				xfer->xferUnsignedInt( &mc->orderFrame );
				xfer->xferBool( &mc->urgent );
				for (size_t k = 0; k < mc->wayOver.size(); ++k)
					xfer->xferBool( &mc->wayOver[k].clearing );
			}
			// v7: which orders this one passes side by side, as decided when one first came against the other
			if (version >= 7)
			{
				UnsignedShort nb = (UnsignedShort)mc->beside.size();
				xfer->xferUnsignedShort( &nb );
				if (xfer->getXferMode() == XFER_LOAD)
					mc->beside.resize( nb );
				for (UnsignedShort k = 0; k < nb; ++k)
				{
					xfer->xferUnsignedInt( &mc->beside[k].other );
					xfer->xferBool( &mc->beside[k].yes );
					// v8: the side the two pass on and the line between them
					if (version >= 8)
					{
						xfer->xferBool( &mc->beside[k].left );
						xfer->xferReal( &mc->beside[k].lineYoung );
						xfer->xferReal( &mc->beside[k].lineOld );
					}
				}
			}
		}
	}
}

//-----------------------------------------------------------------------------
UnsignedInt AI::registerMoveChannel( const GroupChannel& channel, const Coord3D& goal, Int members )
{
	MoveChannel *mc = new MoveChannel();
	mc->id = m_nextMoveChannelID++;
	if (m_nextMoveChannelID == 0) m_nextMoveChannelID = 1;
	mc->channel = channel;
	mc->goal = goal;
	mc->members = members;
	mc->refs = members;
	mc->orderFrame = TheGameLogic->getFrame();
	mc->parkedEdge = 0.0f;
	mc->shift = false;
	mc->paceVmax = 0.0f;
	mc->frontS = mc->frontNext = -1.0e9f;
	mc->tailS = mc->tailNext = 1.0e9f;
	mc->leftEdge = mc->leftNext = -1.0e9f;
	mc->rightEdge = mc->rightNext = 1.0e9f;
	mc->spanFrame = 0;
	mc->spanMember = INVALID_ID;
	mc->meetCheckFrame = 0;
	mc->oncoming = FALSE;
	mc->oncomingToS = -1.0e9f;
	m_moveChannels.push_back( mc );
	return mc->id;
}

//-----------------------------------------------------------------------------
// Where another order that comes against this one passes it, seen across this order's route:
// the offset of the other's route at the place where the first members of the two meet (the
// first place on the other's route ahead of its first member that lies in this order's band
// and that its first member does not reach sooner than this order's, both taken at one speed:
// halfway for two orders on one line, where the routes cross for two at an angle), and with it
// the stretch across this route that the other's members stand on (its own left is this
// order's right).
static void otherAcrossRoute( const AI::MoveChannel *me, const AI::MoveChannel *other, Real *lo, Real *hi )
{
	Coord3D p;
	other->channel.pointAt( other->frontS, 0.0f, &p );
	Real at = me->channel.project( p, -1 ).t;
	for (Real s = other->frontS; s <= other->channel.length(); s += 40.0f)
	{
		other->channel.pointAt( s, 0.0f, &p );
		const ChannelCoord c = me->channel.project( p, -1 );
		Real l, r;
		me->channel.widthAt( c.s, &l, &r );
		if (c.t > l || c.t < -r) continue;
		const Real mine = c.s - me->frontS;
		if (mine > 0.0f && s - other->frontS < mine) continue;
		at = c.t;
		break;
	}
	*lo = at - other->extHi;
	*hi = at - other->extLo;
}

//-----------------------------------------------------------------------------
// Another order comes against this one when the stretch of its route that its members occupy,
// extended forward by the lead, lies inside this order's band between this order's rear and its
// front extended by the lead, with the two routes pointing against each other there. Compared
// every half second. While one does, and the two are a pair that passes side by side (below),
// each keeps to one side of a line between them (AIChannelMove.cpp, chooseLane and lineAt) and
// the two have no ground for each other (groundOfOrders).
// The side and the line are decided once for the pair, when one first comes against the other,
// and kept in the younger order's record. Each passes on the side it is on already: where this
// order's members stand to the left of the other's by more than a quarter of the narrower
// order's width, both pass on their left, otherwise on their right. The line lies midway between
// the two edges that face each other, so each order moves over by half of what the two overlap,
// and not at all where they do not.
void AI::noteOncomingOrders( MoveChannel *mc, Real lead, Real file )
{
	const UnsignedInt now = TheGameLogic->getFrame();
	if (mc->meetCheckFrame != 0 && now - mc->meetCheckFrame < 15) return;
	mc->meetCheckFrame = now;
	Bool found = FALSE;
	Real toS = -1.0e9f;
	Real aheadMin = 1.0e9f;
	mc->oncomingWith.clear();
	for (size_t k = 0; k < m_moveChannels.size() && mc->frontS >= mc->tailS; ++k)
	{
		const MoveChannel *o = m_moveChannels[k];
		if (o == mc || o->frontS < o->tailS) continue;
		if (now - o->spanFrame > 1) continue;   // no member of it has moved on its route since: its stretch is out of date
		// way is made for an order of the same player or of an ally, never for an enemy's
		const Object *mine = TheGameLogic->findObjectByID( mc->spanMember );
		const Object *theirs = TheGameLogic->findObjectByID( o->spanMember );
		if (mine == nullptr || theirs == nullptr || mine->getRelationship( theirs ) != ALLIES) continue;
		Real s1 = o->frontS + lead;
		if (s1 > o->channel.length()) s1 = o->channel.length();
		Bool foundO = FALSE;
		// (Keeping right parts two routes that run along one line. The further the two are from
		// that, the more of each order's way still crosses the other's after both have moved over,
		// and one order going first parts them better. With the rule of the ground between
		// orders the two count as coming against each other from 127 degrees between the routes
		// on; without that rule, which has no order going first, from 120 degrees on.)
		static const Bool s_claimOn = getenv("GENERALS42_CLAIM") != nullptr && atoi( getenv("GENERALS42_CLAIM") ) != 0;
		const Real against = s_claimOn ? -0.61f : -0.5f;
		Real toSO = -1.0e9f;
		for (Real s = o->tailS; s <= s1; s += 40.0f)
		{
			Coord3D p;
			o->channel.pointAt( s, 0.0f, &p );
			const ChannelCoord c = mc->channel.project( p, -1 );
			if (c.s < mc->tailS || c.s > mc->frontS + lead) continue;
			Real l, r;
			mc->channel.widthAt( c.s, &l, &r );
			if (c.t > l || c.t < -r) continue;
			const Coord2D &da = mc->channel.sample( c.index ).dir;
			const Coord2D &db = o->channel.sample( o->channel.indexAt( s ) ).dir;
			if (da.x * db.x + da.y * db.y >= against) continue;
			foundO = TRUE;
			if (c.s > toSO) toSO = c.s;
		}
		if (!foundO) continue;
		// With the rule of the ground between orders (groundOfOrders) one of two orders has the way and
		// the other keeps off its ground. That needs ground for the other to wait on or part to.
		// Two orders against each other that stand about as wide have none: each is headed for
		// where the other comes from, and the one that waits stands on the other's way to its end.
		// Those two pass side by side, each on its part of the ground (lineAt in AIChannelMove.cpp),
		// wherever the narrowest place between their first members holds a file of each. An order
		// that stands less than half as wide as the other takes little ground: there one of them
		// has the way, as between any two orders, and so do two at a place too narrow for two files.
		// Decided once for the pair, when one first comes against the other, and kept in the
		// younger order's record.
		// (GENERALS42_CLAIM_BESIDE=0: one of two orders always has the way.
		//  GENERALS42_CLAIM_BESIDE=2: side by side only where the ground holds both with less than a
		//  fifth to spare and without closing up by more than a quarter, whatever their widths.)
		static const Bool s_claim = getenv("GENERALS42_CLAIM") != nullptr && atoi( getenv("GENERALS42_CLAIM") ) != 0;
		static const Int s_besideMode = getenv("GENERALS42_CLAIM_BESIDE") == nullptr ? 1 : atoi( getenv("GENERALS42_CLAIM_BESIDE") );
		static const Bool s_beside = s_besideMode != 0;
		if (s_claim && !s_beside) continue;
		MoveChannel *young = o->id > mc->id ? const_cast<MoveChannel *>( o ) : mc;
		const UnsignedInt oldId = young == mc ? o->id : mc->id;
		Int rec = -1;
		for (size_t i = 0; i < young->beside.size(); ++i)
			if (young->beside[i].other == oldId) rec = (Int)i;
		if (rec < 0)
		{
			if (mc->extHi < mc->extLo || o->extHi < o->extLo) continue;   // not known yet how wide both stand
			Coord3D fp;
			o->channel.pointAt( o->frontS, 0.0f, &fp );
			const Real toFront = mc->channel.project( fp, -1 ).s;
			Real room = 1.0e9f;
			for (Real s = mc->frontS; ; s += 40.0f)
			{
				Real l, r;
				mc->channel.widthAt( s < toFront ? s : (toFront > mc->frontS ? toFront : mc->frontS), &l, &r );
				if (l + r < room) room = l + r;
				if (s >= toFront) break;
			}
			const Real wide = (mc->extHi - mc->extLo) + (o->extHi - o->extLo);
			MoveChannel::Beside b;
			b.other = oldId;
			const Real wMine = mc->extHi - mc->extLo, wTheirs = o->extHi - o->extLo;
			const Bool alike = wMine < wTheirs ? wMine >= 0.5f * wTheirs : wTheirs >= 0.5f * wMine;
			b.yes = !s_claim || (s_besideMode == 2 ? room >= 0.75f * wide && room < 1.2f * wide : room >= 2.0f * file && alike);
			// (GENERALS42_PASSSIDE=0: always on the right of the own route's centre line)
			static const Bool s_side = getenv("GENERALS42_PASSSIDE") == nullptr || atoi( getenv("GENERALS42_PASSSIDE") ) != 0;
			Real mineLine = 0.0f, theirLine = 0.0f;
			if (s_side)
			{
				Real oLo, oHi, mLo, mHi;
				otherAcrossRoute( mc, o, &oLo, &oHi );
				otherAcrossRoute( o, mc, &mLo, &mHi );
				const Real narrow = (mc->extHi - mc->extLo) < (o->extHi - o->extLo) ? (mc->extHi - mc->extLo) : (o->extHi - o->extLo);
				b.left = 0.5f * (mc->extLo + mc->extHi) - 0.5f * (oLo + oHi) > 0.25f * narrow;
				mineLine = b.left ? 0.5f * (mc->extLo + oHi) : 0.5f * (mc->extHi + oLo);
				theirLine = b.left ? 0.5f * (o->extLo + mHi) : 0.5f * (o->extHi + mLo);
			}
			b.lineYoung = young == mc ? mineLine : theirLine;
			b.lineOld = young == mc ? theirLine : mineLine;
			young->beside.push_back( b );
			rec = (Int)young->beside.size() - 1;
#ifdef SAGE_TEST_HOOKS
			if (getenv("GENERALS42_CHANLOG") != nullptr)
				fprintf(stderr, "[BESIDE] f%d orders %d and %d: room %.0f for %.0f: %s; each on its %s, line %.0f across the route of %d, %.0f across that of %d\n", (Int)now, (Int)mc->id, (Int)o->id, room, wide,
					b.yes ? "side by side" : "one has the way", b.left ? "left" : "right", mineLine, (Int)mc->id, theirLine, (Int)o->id);
#endif
		}
		if (!young->beside[rec].yes) continue;
		if (!found)
		{
			mc->passLeft = young->beside[rec].left;
			mc->passLine = young == mc ? young->beside[rec].lineYoung : young->beside[rec].lineOld;
			mc->passOther = o->extHi > o->extLo ? o->extHi - o->extLo : 0.0f;
		}
		found = TRUE;
		if (toSO > toS) toS = toSO;
		mc->oncomingWith.push_back( o->id );
		// How far this order's first member drives before it meets the other order's first member:
		// to the first place on the other's route ahead of its first member that lies in this
		// order's band and that the other's first member does not reach sooner than this one's
		// (both taken at one speed): two orders on one line meet halfway. Taken only where the two
		// routes run against each other within 10 degrees there: at a wider angle the place where
		// the first members meet is not where the two orders' ways come clear of each other, and
		// a steeper diagonal up to that place sends the members across each other's files.
		for (Real s = o->frontS; s <= o->channel.length(); s += 40.0f)
		{
			Coord3D p;
			o->channel.pointAt( s, 0.0f, &p );
			const ChannelCoord c = mc->channel.project( p, -1 );
			Real l, r;
			mc->channel.widthAt( c.s, &l, &r );
			if (c.t > l || c.t < -r) continue;
			const Real mine = c.s - mc->frontS;
			if (mine > 0.0f && s - o->frontS < mine) continue;
			const Coord2D &da = mc->channel.sample( c.index ).dir;
			const Coord2D &db = o->channel.sample( o->channel.indexAt( s ) ).dir;
			if (da.x * db.x + da.y * db.y < -0.985f && mine < aheadMin) aheadMin = mine > 0.0f ? mine : 0.0f;
			break;
		}
	}
#ifdef SAGE_TEST_HOOKS
	if (found != mc->oncoming && getenv("GENERALS42_CHANLOG") != nullptr)
		fprintf(stderr, "[ONCOMING] f%d ch=%d %s front=%.0f tail=%.0f left=%.0f lead=%.0f\n", (Int)now, (Int)mc->id, found ? "on" : "off", mc->frontS, mc->tailS, mc->leftEdge, lead);
#endif
	mc->oncoming = found;
	if (!found) { mc->passLeft = false; mc->passLine = 0.0f; mc->passOther = 0.0f; }
	mc->oncomingToS = toS;
	mc->oncomingAhead = found ? aheadMin : 1.0e9f;
}

//-----------------------------------------------------------------------------
// Does a member of order m stand on the way of order o: inside the width o's members stand on,
// between o's last member and the end of its route? (moving: where along m's route each such
// member is that is not stopped before another order's ground and has not stood for a while)
static Bool standsOnWay( const AI::MoveChannel *m, const AI::MoveChannel *o, Real file, std::vector<Real> *moving = nullptr )
{
	if (o->extHi < o->extLo || o->frontS < o->tailS) return false;
	Bool any = false;
	for (size_t i = 0; i < m->memberS.size() && i < m->memberT.size(); ++i)
	{
		Coord3D p;
		m->channel.pointAt( m->memberS[i], m->memberT[i], &p );
		const ChannelCoord c = o->channel.project( p, -1 );
		if (c.s < o->tailS || c.s >= o->channel.length()) continue;
		Real l, r;
		o->channel.widthAt( c.s, &l, &r );
		Real lo = o->extLo - 0.5f * file, hi = o->extHi + 0.5f * file;
		if (lo < -r) lo = -r;
		if (hi > l) hi = l;
		if (c.t < lo || c.t > hi) continue;
		if (moving == nullptr) return true;
		any = true;
		if (i >= m->memberHeld.size() || !m->memberHeld[i]) moving->push_back( m->memberS[i] );
	}
	return any;
}

//-----------------------------------------------------------------------------
// Do the routes of two orders come as near to each other as their members reach, on the part
// that members of both still drive? (Generous on purpose, by a stretch for each: the width the
// members stand on changes on the way.)
static Bool routesMeet( const AI::MoveChannel *a, const AI::MoveChannel *b )
{
	const Real stretch = (Real)AI::MoveChannel::CLAIM_STRETCH;
	Real reach = 2.0f * stretch;
	if (a->extHi >= a->extLo) reach += (Real)max( fabs( a->extLo ), fabs( a->extHi ) );
	if (b->extHi >= b->extLo) reach += (Real)max( fabs( b->extLo ), fabs( b->extHi ) );
	for (Real s = a->tailS; s < a->channel.length() + stretch; s += stretch)
	{
		Coord3D p;
		a->channel.pointAt( s < a->channel.length() ? s : a->channel.length(), 0.0f, &p );
		const ChannelCoord c = b->channel.project( p, -1 );
		if (c.away <= reach && c.s >= b->tailS - reach) return true;
	}
	return false;
}

//-----------------------------------------------------------------------------
// Has the first order the way over the second through others: over one that has the way over
// another, and so on to the second? Which of two orders goes first is decided pair by pair, and
// three such decisions can close a ring in which each order waits for the next for good. So a
// pair is never decided against the order that already comes first in this way. (A decision
// recorded between the two themselves is not looked at.) Two orders whose routes do not meet
// never wait for each other, whichever has the way.
Bool AI::orderComesBefore( const MoveChannel *first, const MoveChannel *second ) const
{
	const UnsignedInt now = TheGameLogic->getFrame();
	std::vector<const MoveChannel *> reached( 1, first );
	for (size_t k = 0; k < reached.size(); ++k)
	{
		const MoveChannel *x = reached[k];
		const Object *xo = TheGameLogic->findObjectByID( x->spanMember );
		for (size_t q = 0; q < m_moveChannels.size(); ++q)
		{
			const MoveChannel *y = m_moveChannels[q];
			if (y == x || (x == first && y == second) || y->frontS < y->tailS) continue;
			if (now - y->spanFrame > 1) continue;   // none of its members is under way
			if (std::find( reached.begin(), reached.end(), y ) != reached.end()) continue;
			const Object *yo = TheGameLogic->findObjectByID( y->spanMember );
			if (xo == nullptr || yo == nullptr) continue;
			Bool before = false;
			if (xo->getControllingPlayer() != yo->getControllingPlayer())
				before = xo->getRelationship( yo ) == ALLIES && x->id < y->id;
			else
			{
				const MoveChannel *young = x->id > y->id ? x : y;
				const MoveChannel *old = young == x ? y : x;
				for (size_t i = 0; i < young->wayOver.size(); ++i)
					if (young->wayOver[i].other == old->id) before = young->wayOver[i].mine == (young == x);
			}
			if (!before || !routesMeet( x, y )) continue;
			if (y == second) return true;
			reached.push_back( y );
		}
	}
	return false;
}

//-----------------------------------------------------------------------------
// An order was given again within a short time: its player wants it through first. It gets the
// way over every other order of that player that is under way and not urgent itself, from now
// on. Where that takes the way from an order, the members of that order that are on the way
// leave it first (clearing; groundOfOrders). Decided once, now, and kept like the first decision.
// (GENERALS42_CLAIM_URGENT=0: an order given again is no different from any other.)
void AI::orderBecameUrgent( MoveChannel *mc )
{
	static const Bool s_urgent = getenv("GENERALS42_CLAIM_URGENT") == nullptr || atoi( getenv("GENERALS42_CLAIM_URGENT") ) != 0;
	const Object *mine = TheGameLogic->findObjectByID( mc->spanMember );
	if (!s_urgent || mine == nullptr) return;
	// (an order that comes before this one through a third keeps the way, until that third has
	// yielded: so the orders are gone through again after one has)
	std::vector<const MoveChannel *> yielded;
	for (size_t q = 0; q < m_moveChannels.size(); ++q)
	{
		MoveChannel *o = m_moveChannels[q];
		if (std::find( yielded.begin(), yielded.end(), o ) != yielded.end()) continue;
		if (o == mc || o->urgent || o->frontS < o->tailS) continue;
		const Object *theirs = TheGameLogic->findObjectByID( o->spanMember );
		if (theirs == nullptr || theirs->getControllingPlayer() != mine->getControllingPlayer()) continue;
		if (orderComesBefore( o, mc )) continue;
		MoveChannel *young = o->id > mc->id ? o : mc;
		MoveChannel *old = young == o ? mc : o;
		size_t i = 0;
		for (; i < young->wayOver.size(); ++i)
			if (young->wayOver[i].other == old->id) break;
		if (i == young->wayOver.size())
		{
			MoveChannel::WayOver w;
			w.other = old->id;
			w.mine = young != mc;
			w.clearing = false;
			young->wayOver.push_back( w );
		}
		if (young->wayOver[i].mine != (young == mc))
		{
			young->wayOver[i].mine = young == mc;
			young->wayOver[i].clearing = true;
		}
		// (both lay their ground again now, not at their next turn)
		o->groundFrame = 0;
		mc->groundFrame = 0;
#ifdef SAGE_TEST_HOOKS
		if (getenv("GENERALS42_CHANLOG") != nullptr)
			fprintf(stderr, "[URGENT] f%d order %d is urgent: order %d yields to it from now on\n", (Int)TheGameLogic->getFrame(), (Int)mc->id, (Int)o->id);
#endif
		yielded.push_back( o );
		q = (size_t)-1;
	}
}

//-----------------------------------------------------------------------------
// Which of two orders that want the same ground has the way.
// - Between orders of two different players the older one: first come, first served. A player
//   cannot take the way from another player's order by ordering again.
//   (GENERALS42_CLAIM_PLAYERS=0: as between orders of one player.)
// Otherwise it is decided once, the first time both have members under way, and kept (in the
// younger order's record; an order that becomes urgent later can change it, orderBecameUrgent):
// - An order whose members stand on the other's way, while the other's members stand clear of its
//   own way, has the way: it cannot keep off ground it stands on, and the other can wait before
//   its way. (GENERALS42_CLAIM_STANDS=0: not looked at.)
// - Otherwise the order with fewer members (it takes the least from the other), of two equal
//   ones the older.
// An urgent order (given again within a short time) comes before all of that against an order
// that is not urgent.
// None of these closes a ring of orders that wait for one another (orderComesBefore).
Bool AI::orderHasWay( MoveChannel *o, MoveChannel *mc, Real file )
{
	{
		static const Bool s_players = getenv("GENERALS42_CLAIM_PLAYERS") == nullptr || atoi( getenv("GENERALS42_CLAIM_PLAYERS") ) != 0;
		const Object *theirs = TheGameLogic->findObjectByID( o->spanMember );
		const Object *mine = TheGameLogic->findObjectByID( mc->spanMember );
		const Bool onePlayer = theirs == nullptr || mine == nullptr || theirs->getControllingPlayer() == mine->getControllingPlayer();
		if (s_players && !onePlayer) return o->id < mc->id;
	}
	MoveChannel *young = o->id > mc->id ? o : mc;
	MoveChannel *old = young == o ? mc : o;
	Int youngHas = -1;
	for (size_t i = 0; i < young->wayOver.size(); ++i)
		if (young->wayOver[i].other == old->id) youngHas = young->wayOver[i].mine ? 1 : 0;
	if (youngHas < 0)
	{
		static const Bool s_stands = getenv("GENERALS42_CLAIM_STANDS") == nullptr || atoi( getenv("GENERALS42_CLAIM_STANDS") ) != 0;
		const Bool youngOn = s_stands && standsOnWay( young, old, file );
		const Bool oldOn = s_stands && standsOnWay( old, young, file );
		MoveChannel::WayOver w;
		w.other = old->id;
		w.clearing = false;
		static const Bool s_urgent = getenv("GENERALS42_CLAIM_URGENT") == nullptr || atoi( getenv("GENERALS42_CLAIM_URGENT") ) != 0;
		w.mine = (s_urgent && young->urgent != old->urgent) ? young->urgent : (youngOn != oldOn ? youngOn : young->members < old->members);
		if (orderComesBefore( w.mine ? old : young, w.mine ? young : old ))
			w.mine = !w.mine;
		young->wayOver.push_back( w );
		youngHas = w.mine ? 1 : 0;
#ifdef SAGE_TEST_HOOKS
		if (getenv("GENERALS42_CHANLOG") != nullptr)
			fprintf(stderr, "[WAYOVER] f%d young=%d (%d members, on the other's way %d) old=%d (%d members, on the other's way %d): %s has the way\n", (Int)TheGameLogic->getFrame(),
				(Int)young->id, young->members, youngOn ? 1 : 0, (Int)old->id, old->members, oldOn ? 1 : 0, w.mine ? "young" : "old");
#endif
	}
	return (young == o) == (youngHas != 0);
}

//-----------------------------------------------------------------------------
// Two orders of one player or of allies that want the same ground: one has the way and keeps its
// ground, the other treats that ground as a wall (which of the two: orderHasWay). Its ground runs
// from its last member under way to the end of its route, as wide as its members stand plus half
// a file each side, inside its own band. The rule has no sides and no angles: the ground is laid
// onto this order's route point by point, whatever way the two routes run. What a member does
// about ground on its route: AIChannelMove.cpp, sideOfGround and holdBeforeGround.
// Where the way has changed hands (orderBecameUrgent), a member of the order that had it and
// is on the other's way where the two routes cross has one way off it, forward. It keeps its
// own ground, laid the same way, while it drives: the order that has the way now waits for it.
// That ends for good when no such member is on the way and driving.
// (GENERALS42_CLAIM_CLEAR=0: only the order with the way has ground.)
void AI::groundOfOrders( MoveChannel *mc, Real file )
{
	const UnsignedInt now = TheGameLogic->getFrame();
	if (mc->groundFrame != 0 && now - mc->groundFrame < 15) return;
	mc->groundFrame = now;
	const Real stretch = (Real)MoveChannel::CLAIM_STRETCH;
	const size_t n = (size_t)(mc->channel.length() / stretch) + 2;
	mc->groundLo.assign( n, 1.0e9f );
	mc->groundHi.assign( n, -1.0e9f );
	mc->groundFlow.assign( n, 0.0f );
	mc->groundWay.assign( n, 0 );
	mc->groundAlong.assign( n, 0.0f );
	mc->waySpeed.assign( n, 0.0f );
	mc->wayLo.assign( n, 1.0e9f );
	mc->wayHi.assign( n, -1.0e9f );
	mc->holeLo.assign( n, 1.0e9f );
	mc->holeHi.assign( n, -1.0e9f );
	std::vector< std::vector<Real> > landed( n );
	const Object *mine = TheGameLogic->findObjectByID( mc->spanMember );
	// (a new order whose members have not reported where they are yet: nothing is known about
	// the ground on its route until the next time it is laid)
	mc->groundKnown = false;
	if (mine == nullptr || mc->frontS < mc->tailS) return;
	mc->groundKnown = true;
	parkedLeaveWay( mc, file );
	for (size_t q = 0; q < m_moveChannels.size(); ++q)
	{
		MoveChannel *o = m_moveChannels[q];
		if (o == mc || o->frontS < o->tailS || o->extHi < o->extLo) continue;
		if (now - o->spanFrame > 1) continue;   // none of its members is under way
		const Object *theirs = TheGameLogic->findObjectByID( o->spanMember );
		if (theirs == nullptr || mine->getRelationship( theirs ) != ALLIES) continue;
		if (mc->extHi < mc->extLo) continue;
		// two orders that pass side by side (noteOncomingOrders) have no ground for each other: each keeps to its right
		if (std::find( mc->oncomingWith.begin(), mc->oncomingWith.end(), o->id ) != mc->oncomingWith.end()
			|| std::find( o->oncomingWith.begin(), o->oncomingWith.end(), mc->id ) != o->oncomingWith.end()) continue;
		const Bool owner = orderHasWay( o, mc, file );
		std::vector<Real> leaving;   // the other order has no way over this one: its members that are on this order's way
		if (!owner)
		{
			static const Bool s_clear = getenv("GENERALS42_CLAIM_CLEAR") == nullptr || atoi( getenv("GENERALS42_CLAIM_CLEAR") ) != 0;
			MoveChannel *young = o->id > mc->id ? o : mc;
			MoveChannel::WayOver *rec = nullptr;
			for (size_t i = 0; i < young->wayOver.size(); ++i)
				if (young->wayOver[i].other == (young == o ? mc->id : o->id)) rec = &young->wayOver[i];
			if (!s_clear || rec == nullptr || !rec->clearing) continue;
			standsOnWay( o, mc, file, &leaving );
			if (leaving.empty())
			{
				rec->clearing = false;
				continue;
			}
		}
		const std::vector<Real> &memberS = owner ? o->memberS : leaving;
		// A stretch of its route that no member is near is not its ground: a member's ground
		// reaches from two files behind it to as far ahead of it as it drives while the slowest
		// unit of the other order crosses in front of it, the width the order stands on (each at
		// its top speed; GENERALS42_CHANOFF=wayspeed: both taken as equal). Another order
		// crosses a strung-out order between its groups, and crosses the way of an order whose
		// first member is still far off.
		// (GENERALS42_CLAIM_HOLES=0: all of the route from the last member on.)
		// (GENERALS42_CLAIM_AHEAD=0: all of the route from the first member on.)
		static const Bool s_holes = getenv("GENERALS42_CLAIM_HOLES") == nullptr || atoi( getenv("GENERALS42_CLAIM_HOLES") ) != 0;
		static const Bool s_ahead = getenv("GENERALS42_CLAIM_AHEAD") == nullptr || atoi( getenv("GENERALS42_CLAIM_AHEAD") ) != 0;
		static const Bool s_equalSpeed = getenv("GENERALS42_CHANOFF") != nullptr && strstr( getenv("GENERALS42_CHANOFF"), "wayspeed" ) != nullptr;
		const Real pace = (!s_equalSpeed && o->topSpeed > 0.0f && mc->lowSpeed > 0.0f) ? o->topSpeed / mc->lowSpeed : 1.0f;
		const Real ahead = ((o->extHi - o->extLo + file) + 2.0f * file) * pace;
		for (Real s = o->tailS; s <= o->channel.length(); s += 0.5f * stretch)
		{
			Bool lay = true;   // false: no member near, where this route crosses: the way, but not ground now
			if (!owner || (s_holes && !memberS.empty() && (s_ahead || s < o->frontS)))
			{
				Bool near = false;
				for (size_t i = 0; i < memberS.size() && !near; ++i)
					near = s >= memberS[i] - 2.0f * file && s <= memberS[i] + ahead;
				if (!owner)
				{
					// (only near a member that is leaving, and only where the routes cross)
					if (!near) continue;
					Coord3D p;
					o->channel.pointAt( s, 0.0f, &p );
					const ChannelCoord c = mc->channel.project( p, -1 );
					const Coord2D &od = o->channel.sample( o->channel.indexAt( s ) ).dir;
					const Coord2D &md = mc->channel.sample( c.index ).dir;
					const Real cross = od.y * md.x - od.x * md.y;
					if (cross <= 0.5f && cross >= -0.5f) continue;
				}
				else if (!near)
				{
					// ... where this route crosses it. On a route that runs along it, a unit in
					// the free stretch would drive along it towards the next group.
					Coord3D p;
					o->channel.pointAt( s, 0.0f, &p );
					const ChannelCoord c = mc->channel.project( p, -1 );
					const Coord2D &od = o->channel.sample( o->channel.indexAt( s ) ).dir;
					const Coord2D &md = mc->channel.sample( c.index ).dir;
					// (GENERALS42_CLAIM_HOLEDEG=60: only within 30 degrees of a right angle; default:
					// wherever the ground counts as lying across the route, more than 30 degrees off it)
					static const Bool s_narrow = getenv("GENERALS42_CLAIM_HOLEDEG") != nullptr && atoi( getenv("GENERALS42_CLAIM_HOLEDEG") ) == 60;
					const Real along = od.x * md.x + od.y * md.y;
					const Real cross = od.y * md.x - od.x * md.y;
					if (s_narrow ? (along > -0.5f && along < 0.5f) : (cross > 0.5f || cross < -0.5f)) lay = false;
				}
			}
			Real l, r;
			o->channel.widthAt( s, &l, &r );
			Real lo = o->extLo - 0.5f * file, hi = o->extHi + 0.5f * file;
			if (lo < -r) lo = -r;
			if (hi > l) hi = l;
			if (hi < lo) { lo = -r; hi = l; }
			// Where the terrain leaves less than a file beside the ground on both sides, the order
			// keeps right and leaves one file free along its left wall, if the place holds two
			// files: the other order then has a file to stand in or to drive through. (Its own
			// units keep out of that file: AIChannelMove.cpp, limitByGround.)
			if (l - hi < file && lo + r < file && l - 1.5f * file - lo >= file) hi = l - 1.5f * file;
			for (Real t = lo; ; t += 12.0f)
			{
				const Real tt = t < hi ? t : hi;
				Coord3D p;
				o->channel.pointAt( s, tt, &p );
				const ChannelCoord c = mc->channel.project( p, -1 );
				Real ml, mr;
				mc->channel.widthAt( c.s, &ml, &mr );
				if (c.s >= 0.0f && c.s <= mc->channel.length() && c.t <= ml && c.t >= -mr)
				{
					const size_t k = (size_t)(c.s / stretch);
					if (k < n)
					{
						mc->groundWay[k] = 1;
						if (o->topSpeed > mc->waySpeed[k]) mc->waySpeed[k] = o->topSpeed;
						if (c.t < mc->wayLo[k]) mc->wayLo[k] = c.t;
						if (c.t > mc->wayHi[k]) mc->wayHi[k] = c.t;
						{
							const Coord2D &od = o->channel.sample( o->channel.indexAt( s ) ).dir;
							const Coord2D &md = mc->channel.sample( c.index ).dir;
							if (lay || mc->groundHi[k] < mc->groundLo[k])
							{
								mc->groundFlow[k] = od.y * md.x - od.x * md.y;
								mc->groundAlong[k] = od.x * md.x + od.y * md.y;
							}
						}
					}
					if (k < n && lay)
					{
						if (c.t < mc->groundLo[k]) mc->groundLo[k] = c.t;
						if (c.t > mc->groundHi[k]) mc->groundHi[k] = c.t;
						landed[k].push_back( c.t );
						const Coord2D &od = o->channel.sample( o->channel.indexAt( s ) ).dir;
						const Coord2D &md = mc->channel.sample( c.index ).dir;
						mc->groundFlow[k] = od.y * md.x - od.x * md.y;
						mc->groundAlong[k] = od.x * md.x + od.y * md.y;
						o->sharedFrame = now;
					}
				}
				if (tt >= hi) break;
			}
		}
	}
	// the widest free interval inside the ground of each stretch, where it holds a file with room
	for (size_t k = 0; k < n; ++k)
	{
		std::vector<Real> &t = landed[k];
		if (t.size() < 2) continue;
		std::sort( t.begin(), t.end() );
		Real best = 3.0f * file;
		for (size_t i = 1; i < t.size(); ++i)
			if (t[i] - t[i - 1] > best) { best = t[i] - t[i - 1]; mc->holeLo[k] = t[i - 1] + 0.5f * file; mc->holeHi[k] = t[i] - 0.5f * file; }
	}
#ifdef SAGE_TEST_HOOKS
	// GENERALS42_CHANLOG: [GROUND] the stretches of this route that ground of another order lies on
	if (getenv("GENERALS42_CHANLOG") != nullptr && now % 150 < 15)
	{
		Int cnt = 0, first = -1, last = -1;
		for (size_t k = 0; k < n; ++k)
			if (mc->groundHi[k] >= mc->groundLo[k]) { ++cnt; if (first < 0) first = (Int)k; last = (Int)k; }
		if (cnt > 0)
			fprintf(stderr, "[GROUND] f%d ch=%d members=%d tail=%.0f front=%.0f stretches=%d s=%d..%d\n", (Int)now, (Int)mc->id, mc->members, mc->tailS, mc->frontS,
				cnt, first * MoveChannel::CLAIM_STRETCH, (last + 1) * MoveChannel::CLAIM_STRETCH);
		// GENERALS42_CHANLOG_GROUND: every stretch, with the band's own limits and the free interval
		if (cnt > 0 && getenv("GENERALS42_CHANLOG_GROUND") != nullptr)
			for (size_t k = 0; k < n; ++k)
			{
				Real l, r;
				mc->channel.widthAt( ((Real)k + 0.5f) * (Real)MoveChannel::CLAIM_STRETCH, &l, &r );
				Coord3D at;
				at.zero();
				mc->channel.pointAt( (Real)k * (Real)MoveChannel::CLAIM_STRETCH, 0.0f, &at, nullptr );
				fprintf(stderr, "[GROUNDK] f%d ch=%d s=%d ground=%.0f..%.0f band=%.0f..%.0f hole=%.0f..%.0f flow=%.2f way=%d %.0f..%.0f at=(%.0f,%.0f)\n", (Int)now, (Int)mc->id,
					(Int)k * MoveChannel::CLAIM_STRETCH, mc->groundLo[k], mc->groundHi[k], -r, l, mc->holeLo[k], mc->holeHi[k], mc->groundFlow[k],
					(Int)mc->groundWay[k], mc->wayLo[k], mc->wayHi[k], at.x, at.y);
			}
	}
#endif
}

//-----------------------------------------------------------------------------
// A vehicle of the order's player that stands idle on the order's way, ahead of its first
// member, moves off it: to the nearest free place beside the way, on the side it is nearer to,
// or on the other where that side has none within twelve files. It is told twice as far ahead
// of the first member as that member drives while the vehicle drives across the width of the
// way, each at its top speed: it has to turn first, and the vehicles of a block leave one
// behind the other. A vehicle that finds no place stays (a narrow place), and is a standing
// body to the order as before. Not asked: a parked member of this order, a unit that holds its
// ground (stance), a dozer at work, other players' units, and vehicles where the order's members come to rest.
// (GENERALS42_CLAIM_PARKED=0: nothing is asked to move.)
void AI::parkedLeaveWay( MoveChannel *mc, Real file )
{
	static const Bool s_on = getenv("GENERALS42_CLAIM_PARKED") == nullptr || atoi( getenv("GENERALS42_CLAIM_PARKED") ) != 0;
	const Object *mine = TheGameLogic->findObjectByID( mc->spanMember );
	if (!s_on || mine == nullptr || mc->extHi < mc->extLo || mc->frontS < mc->tailS) return;
	const Real width = mc->extHi - mc->extLo + file;
	// (where the order's own members come to rest is not its way: they take their places there
	// among whatever stands there)
	Real restS = mc->channel.length();
	for (size_t k = 0; k < mc->points.size(); ++k)
		if (mc->points[k].s < restS) restS = mc->points[k].s;
	for (Object *obj = TheGameLogic->getFirstObject(); obj != nullptr; obj = obj->getNextObject())
	{
		AIUpdateInterface *ai = obj->getAIUpdateInterface();
		if (ai == nullptr || !obj->isKindOf( KINDOF_VEHICLE ) || obj->isKindOf( KINDOF_AIRCRAFT ) || obj->isKindOf( KINDOF_IMMOBILE )) continue;
		if (obj->getControllingPlayer() != mine->getControllingPlayer()) continue;
		if (!ai->isIdle() || ai->getChannelID() == mc->id || !obj->isMobile() || obj->isEffectivelyDead()) continue;
		if (ai->isAiInDeadState() || ai->isUpdateFrozenByDisable() || obj->isDisabledByType( DISABLED_HELD ) || obj->getContainedBy() != nullptr) continue;
		// (a dozer at work stands idle beside the building: sent away, it would go on building from afar)
		if (ai->getDozerAIInterface() != nullptr && ai->getDozerAIInterface()->getCurrentTask() != DOZER_TASK_INVALID) continue;
		if (obj->isSignificantlyAboveTerrain() || Stance::movePolicy( Stance::stanceOf( obj ) ) == MOVE_STAND_GROUND) continue;
		const ChannelCoord c = mc->channel.project( *obj->getPosition(), -1 );
		const Locomotor *loco = ai->getCurLocomotor();
		const Real vmax = loco != nullptr ? loco->getMaxSpeedForCondition( obj->getBodyModule()->getDamageState() ) : 0.0f;
		const Real pace = (vmax > 0.01f && mc->topSpeed > 0.0f) ? mc->topSpeed / vmax : 1.0f;
		if (c.s <= mc->frontS || c.s > mc->frontS + 2.0f * (width + 2.0f * file) * pace || c.s > restS - file) continue;
		Real l, r;
		mc->channel.widthAt( c.s, &l, &r );
		Real lo = mc->extLo - 0.5f * file, hi = mc->extHi + 0.5f * file;
		if (lo < -r) lo = -r;
		if (hi > l) hi = l;
		const Real rad = obj->getGeometryInfo().getBoundingCircleRadius();
		if (c.t + rad < lo || c.t - rad > hi) continue;
		// (the place: beside the way at the vehicle's own distance along it, a file further out at each try)
		const Int near = c.t >= 0.5f * (lo + hi) ? 1 : -1;
		Bool found = false;
		Coord3D dest;
		for (Int side = 0; side < 2 && !found; ++side)
		{
			const Int sd = side == 0 ? near : -near;
			for (Int step = 0; step < 12 && !found; ++step)
			{
				const Real t = (sd > 0 ? hi : lo) + (Real)sd * (rad + (0.5f + (Real)step) * file);
				PathfindLayerEnum layer;
				mc->channel.pointAt( c.s, t, &dest, &layer );
				dest.z = TheTerrainLogic->getLayerHeight( dest.x, dest.y, layer );
				if (!pathfinder()->validMovementPosition( obj->getCrusherLevel() > 0, layer, ai->getLocomotorSet(), &dest )) continue;
				// (the nearest place to it that no unit stands on or is going to; that may be back on the way)
				if (!pathfinder()->adjustDestination( obj, ai->getLocomotorSet(), &dest, nullptr )) continue;
				const ChannelCoord d = mc->channel.project( dest, -1 );
				if (d.t - rad > hi || d.t + rad < lo)
					found = pathfinder()->clientSafeQuickDoesPathExist( ai->getLocomotorSet(), obj->getPosition(), &dest );
			}
		}
		if (!found) continue;
#ifdef SAGE_TEST_HOOKS
		if (getenv("GENERALS42_CHANLOG") != nullptr)
			fprintf(stderr, "[PARKEDLEAVE] f%d id=%d order=%d s=%.0f t=%.0f way=%.0f..%.0f to=(%.0f,%.0f)\n", (Int)TheGameLogic->getFrame(), (Int)obj->getID(), (Int)mc->id,
				c.s, c.t, lo, hi, dest.x, dest.y);
#endif
		ai->aiMoveToPosition( &dest, CMD_FROM_AI );
		ai->setChannelAsideFor( mc->id );   // (it does not wait for this order on its way out: freeMoverWaits)
	}
}

//-----------------------------------------------------------------------------
// A ground vehicle on an ordinary path (a single unit, a patrol, an attack-move, a team of a
// computer player) is no member of a group order and has no way of its own. It stops before
// the way of a group order of its own player or an ally while ground of that order lies on the
// stretch of the way it would cross, and crosses when that stretch is free: the order's ground
// reaches as far ahead of each member as the member drives while the vehicle crosses the
// width of the way. A vehicle that is on the way already drives on: forward is its way off.
// towards: the point on its path the vehicle is steering to.
// (GENERALS42_CLAIM_FREE=0: vehicles on ordinary paths take no notice of group orders.)
Bool AI::freeMoverWaits( const Object *obj, const Coord3D &towards )
{
	static const Bool s_on = getenv("GENERALS42_CLAIM") != nullptr && atoi( getenv("GENERALS42_CLAIM") ) != 0
		&& (getenv("GENERALS42_CLAIM_FREE") == nullptr || atoi( getenv("GENERALS42_CLAIM_FREE") ) != 0);
	if (!s_on || m_moveChannels.empty()) return false;
	const AIUpdateInterface *ai = obj->getAIUpdateInterface();
	if (ai == nullptr || !obj->isKindOf( KINDOF_VEHICLE ) || obj->isKindOf( KINDOF_AIRCRAFT )) return false;
	// (a member on a path its order gave it is the order's business)
	if (ai->getChannelRejoin() || ai->getChannelOwnPath()) return false;
	const UnsignedInt ownOrder = ai->getChannelID();   // (the order it was last a member of: it does not wait for its own)
	const Locomotor *loco = ai->getCurLocomotor();
	if (loco == nullptr) return false;
	const Coord3D pos = *obj->getPosition();
	Coord2D dir;
	dir.x = towards.x - pos.x;
	dir.y = towards.y - pos.y;
	const Real dl = (Real)sqrt( dir.x * dir.x + dir.y * dir.y );
	if (dl < 1.0f) return false;
	dir.x /= dl; dir.y /= dl;
	const Real rad = obj->getGeometryInfo().getBoundingCircleRadius();
	const Real file = 2.0f * obj->getGeometryInfo().getMinorRadius();
	const Real vmax = loco->getMaxSpeedForCondition( obj->getBodyModule()->getDamageState() );
	const PhysicsBehavior *phys = obj->getPhysics();
	const Real v = phys != nullptr ? phys->getVelocityMagnitude() : 0.0f;
	const Real brake = loco->getBraking();
	const Real stop = brake > 0.001f ? v * v / (2.0f * brake) : 0.0f;
	const Real step = 0.5f * (Real)MoveChannel::CLAIM_STRETCH;
	const UnsignedInt now = TheGameLogic->getFrame();
	for (size_t q = 0; q < m_moveChannels.size(); ++q)
	{
		const MoveChannel *o = m_moveChannels[q];
		if (o->frontS < o->tailS || o->extHi < o->extLo || now - o->spanFrame > 1 || o->memberS.empty()) continue;
		const Object *theirs = TheGameLogic->findObjectByID( o->spanMember );
		if (theirs == nullptr || obj->getRelationship( theirs ) != ALLIES) continue;
		if (ai->getChannelAsideFor() == o->id || ownOrder == o->id) continue;   // on its way off this order's way, at the order's request
		const Real pace = (vmax > 0.01f && o->topSpeed > 0.0f) ? o->topSpeed / vmax : 1.0f;
		const Real ahead = ((o->extHi - o->extLo + file) + 2.0f * file) * pace;
		// where the vehicle's line of travel enters the way, if it does within the distance it
		// needs to stop before it; then the stretch of that line that lies on the way
		Bool wasOn = false, entered = false, waits = false;
		const Real decide = stop + rad + file;
		const Real reach = decide + (Real)max( fabs( o->extLo ), fabs( o->extHi ) ) + 0.5f * file + rad;
		for (Real d = 0.0f; d <= decide + 2.0f * (o->extHi - o->extLo + 2.0f * file) && !waits; d += step)
		{
			if (d > decide && !entered) break;   // too far off to decide
			Coord3D p = pos;
			p.x += dir.x * d;
			p.y += dir.y * d;
			const ChannelCoord c = o->channel.project( p, -1 );
			Real l, r;
			o->channel.widthAt( c.s, &l, &r );
			Real lo = o->extLo - 0.5f * file - rad, hi = o->extHi + 0.5f * file + rad;
			if (lo < -r) lo = -r;
			if (hi > l) hi = l;
			const Bool on = c.s >= o->tailS && c.s < o->channel.length() && c.t >= lo && c.t <= hi;
			if (d == 0.0f)
			{
				if (on || c.away > reach) break;   // on the way already, or nowhere near it
				continue;
			}
			if (on) entered = true;
			if (entered && !on && wasOn) break;   // across
			wasOn = on;
			if (!on) continue;
			for (size_t i = 0; i < o->memberS.size() && !waits; ++i)
				waits = c.s >= o->memberS[i] - 2.0f * file && c.s <= o->memberS[i] + ahead;
		}
		if (waits)
		{
#ifdef SAGE_TEST_HOOKS
			// GENERALS42_CHANLOG: [FREEWAIT] a vehicle on an ordinary path waits before an order's way
			if (getenv("GENERALS42_CHANLOG") != nullptr && now % 30 == 0)
				fprintf(stderr, "[FREEWAIT] f%d id=%d order=%d pos=(%.0f,%.0f) state=%d\n", (Int)now, (Int)obj->getID(), (Int)o->id, pos.x, pos.y, (Int)ai->getAIStateType());
#endif
			return true;
		}
	}
	return false;
}

Bool AI::sameMoveOrder( UnsignedInt a, UnsignedInt b )
{
	if (a == 0 || b == 0) return FALSE;
	return a == b;
}

//-----------------------------------------------------------------------------
AI::MoveChannel* AI::findMoveChannel( UnsignedInt id )
{
	if (id == 0) return nullptr;
	for (size_t c = 0; c < m_moveChannels.size(); ++c)
		if (m_moveChannels[c]->id == id)
			return m_moveChannels[c];
	return nullptr;
}

//-----------------------------------------------------------------------------
void AI::releaseMoveChannel( UnsignedInt id )
{
	MoveChannel *mc = findMoveChannel( id );
	if (mc == nullptr) return;
	--mc->refs;
#ifdef SAGE_TEST_HOOKS
	if (getenv("GENERALS42_CHANLOG"))
		fprintf(stderr, "[CHANREF] f%d ch=%u refs=%d\n", TheGameLogic->getFrame(), id, mc->refs);
#endif
	if (mc->refs > 0) return;
	// The count is bookkeeping; the truth is the objects. (The unit that calls this from the end
	// of its move is still counted. The order itself is deleted by freeFinishedMoveChannels.)
	mc->refs = 0;
	for (Object *o = TheGameLogic->getFirstObject(); o != nullptr; o = o->getNextObject())
	{
		AIUpdateInterface *oai = o->getAI();
		if (oai != nullptr && oai->getChannelID() == id && (oai->getAIStateType() == AI_CHANNEL_MOVE || oai->getChannelRejoin()))
			++mc->refs;
	}
}

//-----------------------------------------------------------------------------
// An order is finished when no unit drives on its channel, is on its way back to it, or is on an
// ordinary path to its place. (A parked member keeps the order's id, and needs nothing else of
// it.) Looked at once a second, between the updates of the units: none of them holds a pointer
// to an order then.
void AI::freeFinishedMoveChannels()
{
	if (m_moveChannels.empty() || TheGameLogic->getFrame() % LOGICFRAMES_PER_SECOND != 0) return;
	std::set<UnsignedInt> inUse;
	for (Object *o = TheGameLogic->getFirstObject(); o != nullptr; o = o->getNextObject())
	{
		AIUpdateInterface *oai = o->getAI();
		if (oai == nullptr || oai->getChannelID() == 0) continue;
		if (oai->friend_carriesOutChannelOrder()) inUse.insert( oai->getChannelID() );
	}
	for (size_t c = m_moveChannels.size(); c-- > 0; )
	{
		if (inUse.find( m_moveChannels[c]->id ) != inUse.end()) continue;
		delete m_moveChannels[c];
		m_moveChannels.erase( m_moveChannels.begin() + c );
	}
}

//-----------------------------------------------------------------------------
void AI::queueMoveWave( UnsignedInt frame, const std::vector<ObjectID>& ids, const Coord3D& goal, Int cmdSource, Int orderTotal )
{
	MoveWave mw;
	mw.frame = frame;
	mw.ids = ids;
	mw.goal = goal;
	mw.cmdSource = cmdSource;
	mw.orderTotal = orderTotal;
	m_moveWaves.push_back( mw );
}

//-----------------------------------------------------------------------------
void AI::cancelMoveWavesFor( const std::list<Object *>& members )
{
	if (m_moveWaves.empty())
		return;
	for (size_t w = 0; w < m_moveWaves.size(); )
	{
		std::vector<ObjectID>& ids = m_moveWaves[w].ids;
		for (std::list<Object *>::const_iterator it = members.begin(); it != members.end(); ++it)
		{
			std::vector<ObjectID>::iterator f = std::find( ids.begin(), ids.end(), (*it)->getID() );
			if (f != ids.end())
				ids.erase( f );
		}
		if (ids.empty())
			m_moveWaves.erase( m_moveWaves.begin() + w );
		else
			++w;
	}
}

//-----------------------------------------------------------------------------
void AI::issueDueMoveWaves()
{
	const UnsignedInt now = TheGameLogic->getFrame();
	for (size_t w = 0; w < m_moveWaves.size(); )
	{
		if (now < m_moveWaves[w].frame) { ++w; continue; }
		// take the wave out first: groupMoveToPosition cancels pending waves for its members
		MoveWave mw = m_moveWaves[w];
		m_moveWaves.erase( m_moveWaves.begin() + w );
		AIGroupPtr group = createGroup();
		Int members = 0;
		for (size_t i = 0; i < mw.ids.size(); ++i)
		{
			Object* obj = TheGameLogic->findObjectByID( mw.ids[i] );
			if (obj == nullptr || obj->isEffectivelyDead() || obj->getAI() == nullptr)
				continue;
			group->add( obj );
			++members;
		}
		if (members > 0)
		{
			group->friend_setArrivalTotalHint( mw.orderTotal );
			group->groupMoveToPosition( &mw.goal, false, (CommandSourceType)mw.cmdSource );
		}
	}
}

//-----------------------------------------------------------------------------
void AI::loadPostProcess()
{

}


