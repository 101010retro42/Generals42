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

#include "Common/CRCDebug.h"
#include "Common/GameState.h"
#include "Common/PerfTimer.h"
#include "Common/Player.h"
#include "Common/PlayerList.h"
#include "Common/ThingTemplate.h"
#include "Common/Xfer.h"
#include "Common/XferCRC.h"

#include "GameLogic/AI.h"
#include "GameLogic/PartitionManager.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Module/ContainModule.h"
#include "GameLogic/ScriptEngine.h"
#include "GameLogic/SidesList.h"
#include "GameLogic/AIPathfind.h"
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
	XferVersion currentVersion = 4;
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
				m_moveChannels.push_back( new MoveChannel() );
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
	mc->parkedEdge = 0.0f;
	mc->shift = false;
	mc->paceVmax = 0.0f;
	m_moveChannels.push_back( mc );
	return mc->id;
}

//-----------------------------------------------------------------------------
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
	if (id == 0) return;
	for (size_t c = 0; c < m_moveChannels.size(); ++c)
	{
		MoveChannel *mc = m_moveChannels[c];
		if (mc->id != id) continue;
		--mc->refs;
#ifdef SAGE_TEST_HOOKS
		if (getenv("GENERALS42_CHANLOG"))
			fprintf(stderr, "[CHANREF] f%d ch=%u refs=%d\n", TheGameLogic->getFrame(), id, mc->refs);
#endif
		if (mc->refs <= 0)
		{
			// The count is bookkeeping; the truth is the objects. A channel is destroyed only when
			// no unit is still moving or rejoining on it (a unit whose channel vanishes under it
			// fails its move and goes idle in the open). Once per order, over the object list.
			Int still = 0;
			for (Object *o = TheGameLogic->getFirstObject(); o != nullptr; o = o->getNextObject())
			{
				AIUpdateInterface *oai = o->getAI();
				if (oai == nullptr || oai->getChannelID() != id) continue;
				if (oai->getAIStateType() == AI_CHANNEL_MOVE || oai->getChannelRejoin())
					++still;
			}
			if (still > 0)
			{
				mc->refs = still;
				return;
			}
			delete mc;
			m_moveChannels.erase( m_moveChannels.begin() + c );
		}
		return;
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


