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


// FILE: AIGuard.cpp
/*---------------------------------------------------------------------------*/
/* EA Pacific                                                                */
/* Confidential Information	                                                 */
/* Copyright (C) 2001 - All Rights Reserved                                  */
/* DO NOT DISTRIBUTE                                                         */
/*---------------------------------------------------------------------------*/
/* Project:    RTS3                                                          */
/* File name:  AIGuard.cpp                                                   */
/* Created:    John K. McDonald, Jr., 3/29/2002                              */
/* Desc:       // Set up guard states for AI                                 */
/* Revision History:                                                         */
/*		3/29/2002 : Initial creation                                           */
/*---------------------------------------------------------------------------*/
#include "PreRTS.h"	// This must go first in EVERY cpp file in the GameEngine

#include "Common/PerfTimer.h"
#include "Common/Team.h"
#include "Common/Xfer.h"
#include "Common/ThingTemplate.h"
#include "GameLogic/AI.h"
#include "GameLogic/AIPathfind.h"
#include "GameLogic/AIGuard.h"
#include "GameLogic/AISmartBehavior.h"   // behaviourChangesApply — one rule for where we may act
#include "GameLogic/UnitStance.h"        // counter-battery: the rung decides whether I may leave my post
#include "GameLogic/Weapon.h"            // isTooClose — the static-siege minimum-range floor
#include "GameLogic/Locomotor.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Module/BodyModule.h"
#include "GameLogic/Module/CollideModule.h"
#include "GameLogic/Object.h"
#include "GameLogic/PartitionManager.h"
#include "GameLogic/PolygonTrigger.h"
#include "Common/Player.h"          // acquisition census logs the owning player index

const Real CLOSE_ENOUGH = (25.0f);


// Retro42 counter-battery instrumentation (GENERALS42_CBLOG=1). Off by default and free when unset.
// The whole chapter turns on one question -- how many times does a guard get told who shelled it and
// then throw the event away? -- so both halves of that path are traced: the aggressor condition that
// raises the event, and the exit radius in AIGuardAttackAggressorState that decides its fate.
static Bool cbLogEnabled()
{
	static const Bool s_on = (getenv("GENERALS42_CBLOG") != nullptr && atoi(getenv("GENERALS42_CBLOG")) != 0);
	return s_on;
}

static Real cbDist2D( const Coord3D* a, const Coord3D* b )
{
	const Real dx = a->x - b->x, dy = a->y - b->y;
	return sqrtf( dx*dx + dy*dy );
}

//--------------------------------------------------------------------------------------
// Retro42 COUNTER-BATTERY. GENERALS42_NOCOUNTERBATTERY=1 restores retail exactly.
//
// THE DEFECT. Retail already tells a guard who shot it -- hasAttackedMeAndICanReturnFire below is
// reached from AI_GUARD_INNER, AI_GUARD_RETURN and AI_GUARD_IDLE, with no radius test and no fog
// test -- and then throws the event away one function later: AIGuardAttackAggressorState::onEnter
// sets ATTACK_ExitIfOutsideRadius against the guard radius, and AIAttackState::onEnter checks that
// BEFORE firing a shot, so the guard neither shoots nor even asks for a path. It simply dies.
//
// That matters because a guard radius is derived from VISION (vision x GuardInnerModifier: 1.1 for
// an AI owner, 1.8 for the player's), and long-range units were never given sight to match their
// reach. Of 226 armed buildable templates, 96 carry a weapon that outranges their AI guard radius
// and 51 of those by 50wu or more: a Tomahawk, Scud or Nuke Cannon sees 180, guards to 198, and
// shoots 348. Measured with a scripted guard-response benchmark: three guarding Tomahawks shelled from 265wu never
// fired once and killed nothing, while the identical three shelled from 160wu wiped out all three
// attackers. Same units, same weapon, same reach -- only which side of the guard radius the shooter
// stood on.
//
// THE RULE (user's design, 2026-07-30):
//   * a guard may answer anything it can reach, not merely anything inside its guard radius;
//   * ENGAGE may leave the post to close the distance, then gives up on retail's own timer and
//     walks back (GuardChaseUnitsDuration + the existing AI_GUARD_RETURN state);
//   * HOLD stands its ground: it answers only what it can already hit from where it is, and never
//     takes a step;
//   * the event also fires when an ALLY inside my guard area is shot, not only when I am.
//
// ⚠️ The stance decides ONE thing here -- whether the unit may leave its post. Firing back is part
// of the Defend order, which overrides the stance outright (Stance::orderOverridesStance covers
// AI_GUARD). Leaving the post to chase is not something the Defend order asked for, and choosing
// that is exactly the initiative a stance governs. This is the first place a stance means anything
// inside a guard order, and it is deliberate.
//
// ⚠️ AI-owned units read as ENGAGE (Stance::stanceOf, unless GENERALS42_STANCE_AIUNITS=1), so AI
// guard teams chase. That is the user's explicit call and the largest behaviour change here.
//
// ⚠️⚠️ The Nuke Cannon is protected by construction, not by a special case: a deployed static-siege
// unit's guard radius IS its weapon range (getAdjustedVisionRangeForObject early-returns
// getLargestWeaponRange for isStaticSiege), so anything it can shoot is already inside its radius
// and the widening never engages for it. cbMayLeavePost also refuses it outright. No state change,
// no path request, so the never-fold line in DeployStyleAIUpdate keeps applying.
//--------------------------------------------------------------------------------------
static Bool counterBatteryEnabled()
{
	static const Bool s_off = (getenv("GENERALS42_NOCOUNTERBATTERY") != nullptr
														 && atoi(getenv("GENERALS42_NOCOUNTERBATTERY")) != 0);
	return !s_off && SmartAI::behaviourChangesApply();
}

/// May this unit leave its post to close on an attacker? Engage only -- and never an emplacement.
static Bool cbMayLeavePost( const Object* obj )
{
	if (obj == nullptr)
		return FALSE;

	const AIUpdateInterface* ai = obj->getAIUpdateInterface();
	// A static siege emplacement never advances on its own initiative, whatever rung it is on
	// (design decision, 2026-07-28; the same carve-out Stance::mayMoveToAttack makes). An immobile
	// object obviously cannot either -- base defenses answer from where they are bolted down.
	if (ai == nullptr || ai->isStaticSiege() || obj->isKindOf(KINDOF_IMMOBILE))
		return FALSE;

	// Deliberately NOT Stance::mayMoveToAttack: that gate answers TRUE for anything under an order,
	// and Defend IS an order, so it would hand every rung a free chase. Read the rung directly.
	return Stance::movePolicy( Stance::stanceOf(obj) ) >= MOVE_FREE;
}

/// Is an ALLY inside my guard area being shot by something I could answer? Returns the shooter.
/// Throttled to the engine's own guard scan cadence (GuardEnemyScanRate, 0.5s), because the
/// condition that calls this is evaluated every frame -- including while the idle state sleeps.
static ObjectID cbFindAreaAggressor( Object* obj, AIGuardMachine* machine )
{
	static const Bool s_noAlly = (getenv("GENERALS42_NOCBALLY") != nullptr
																&& atoi(getenv("GENERALS42_NOCBALLY")) != 0);
	static const UnsignedInt CB_RECENT_FRAMES = 60;   // 2s: "it is being shelled NOW", same window as
																										// the B1 retaliation term in AITargetScoring

	if (s_noAlly || !counterBatteryEnabled() || obj == nullptr || machine == nullptr)
		return INVALID_ID;

	const UnsignedInt now = TheGameLogic->getFrame();
	if (now < machine->getNextAreaScanFrame())
		return INVALID_ID;
	machine->setNextAreaScanFrame( now + TheAI->getAiData()->m_guardEnemyScanRate );

	// my area: the same centre and radius the inner scan uses, so "my area" means one thing
	Object* guardee = machine->findTargetToGuardByID();
	Coord3D center = guardee ? *guardee->getPosition() : *machine->getPositionToGuard();
	Real areaRadius = AIGuardMachine::getStdGuardRange( obj );
	const PolygonTrigger* area = machine->getAreaToGuard();
	if (area != nullptr)
	{
		areaRadius = area->getRadius();
		area->getCenterPoint( &center );
	}
	if (areaRadius <= 0.0f)
		return INVALID_ID;

	// A unit that will not leave its post has no use for an attacker it cannot already hit -- it
	// would transition, fail the range test and drop straight back, once per scan forever.
	const Bool mayLeave = cbMayLeavePost( obj );

	PartitionFilterRelationship  fAllies( obj, PartitionFilterRelationship::ALLOW_ALLIES );
	PartitionFilterSameMapStatus fMapStatus( obj );
	PartitionFilter* filters[] = { &fAllies, &fMapStatus, nullptr };

	ObjectIterator* iter = ThePartitionManager->iterateObjectsInRange(
		&center, areaRadius, FROM_CENTER_2D, filters, ITER_FASTEST );
	MemoryPoolObjectHolder hold( iter );

	// ⚠️ ITER_FASTEST is unordered, so "the first ally I trip over" would make the pick depend on
	// partition iteration order -- exactly the kind of thing that turns into a replay divergence
	// nobody can reproduce. Iterate the lot and choose on stated criteria instead: the FRESHEST
	// damage (answer what is happening now), tie-broken by lowest ObjectID. Same shape as the
	// tie-break chain in AI::findClosestEnemy, and the same reason.
	Object*     best        = nullptr;
	Object*     bestAlly    = nullptr;
	UnsignedInt bestStamp   = 0;

	for (Object* ally = iter->first(); ally != nullptr; ally = iter->next())
	{
		if (ally == obj || ally->isEffectivelyDead())
			continue;                                    // my own damage is the caller's business

		const BodyModuleInterface* ab = ally->getBodyModule();
		if (ab == nullptr)
			continue;
		const UnsignedInt stamp = ab->getLastDamageTimestamp();
		if (stamp + CB_RECENT_FRAMES < now)
			continue;
		if (best != nullptr && (stamp < bestStamp || (stamp == bestStamp && ally->getID() > bestAlly->getID())))
			continue;                                    // already have a fresher (or equal-and-lower-ID) one

		const DamageInfo* di = ab->getLastDamageInfo();
		if (di == nullptr || di->in.m_damageType == DAMAGE_HEALING)
			continue;                                    // a medic is not an aggressor

		Object* shooter = TheGameLogic->findObjectByID( di->in.m_sourceID );
		if (shooter == nullptr || shooter->isEffectivelyDead())
			continue;
		if (obj->getRelationship( shooter ) != ENEMIES)
			continue;

		const CanAttackResult can = obj->getAbleToAttackSpecificObject( ATTACK_NEW_TARGET, shooter, CMD_FROM_AI );
		const Bool ok = mayLeave ? (can == ATTACKRESULT_POSSIBLE || can == ATTACKRESULT_POSSIBLE_AFTER_MOVING)
														 : (can == ATTACKRESULT_POSSIBLE);
		if (!ok)
			continue;

		best      = shooter;
		bestAlly  = ally;
		bestStamp = stamp;
	}

	if (best == nullptr)
		return INVALID_ID;

	if (cbLogEnabled())
		fprintf(stderr, "[CB] f%d AREA id=%d %s answers for ally id=%d %s, shooter id=%d %s at %.0fwu\n",
			(Int)now, (Int)obj->getID(), obj->getTemplate()->getName().str(),
			(Int)bestAlly->getID(), bestAlly->getTemplate()->getName().str(),
			(Int)best->getID(), best->getTemplate()->getName().str(),
			cbDist2D( obj->getPosition(), best->getPosition() ));

	if (machine != nullptr)
		machine->setPendingVictimID( bestAlly->getID() );
	return best->getID();
}

static Bool hasAttackedMeAndICanReturnFire( State *thisState, void* /*userData*/ )
{
	Object *obj = thisState->getMachineOwner();
	BodyModuleInterface *bmi = obj ? obj->getBodyModule() : nullptr;

	if (!(obj && bmi)) {
		return FALSE;
	}

	AIGuardMachine* guardMachine = (AIGuardMachine*)thisState->getMachine();

	// Retro42: my own damage first (retail's rule, unchanged), then -- only if nothing hit ME --
	// an ally being shelled inside my area. Fold, so the whole validation chain below runs once for
	// either source and the state that follows attacks exactly what was validated here.
	ObjectID aggressorID = bmi->getClearableLastAttacker();
	if (aggressorID != INVALID_ID)
	{
		bmi->clearLastAttacker();
		if (guardMachine != nullptr)
			guardMachine->setPendingVictimID( INVALID_ID );   // it was me, not a friend found by an earlier scan
	}
	else
		aggressorID = cbFindAreaAggressor( obj, guardMachine );

	if (aggressorID == INVALID_ID) {
		return FALSE;
	}

	if (cbLogEnabled())
	{
		const Object* aggr = TheGameLogic->findObjectByID( aggressorID );
		if (aggr != nullptr)
			fprintf(stderr, "[CB] f%d AGGRESSOR id=%d %s hit by id=%d %s at %.0fwu (myRange=%.0f guardR=%.0f)\n",
				(Int)TheGameLogic->getFrame(), (Int)obj->getID(), obj->getTemplate()->getName().str(),
				(Int)aggr->getID(), aggr->getTemplate()->getName().str(),
				cbDist2D( obj->getPosition(), aggr->getPosition() ),
				obj->getLargestWeaponRange(), AIGuardMachine::getStdGuardRange( obj ));
	}

	// K. It appears we have a valid aggressor. Find it, and determine if we can attack it, etc.
	Object *target = TheGameLogic->findObjectByID(aggressorID);

	// We use the clearable last attacker because we should continue attacking the guy. But if he
	// stops attacking us, then we want our timer to kick us off of him and make us go attack
	// other units instead.


	if (!target) {
		if (cbLogEnabled())
			fprintf(stderr, "[CB] f%d DROP id=%d reason=aggressor-gone\n",
				(Int)TheGameLogic->getFrame(), (Int)obj->getID());
		return FALSE;
	}

	if (obj->getRelationship(target) != ENEMIES) {
		if (cbLogEnabled())
			fprintf(stderr, "[CB] f%d DROP id=%d reason=not-enemy\n",
				(Int)TheGameLogic->getFrame(), (Int)obj->getID());
		return FALSE;
	}

	// This is a quick test on the target. It will be duplicated in getAbleToAttackSpecificObject,
	// but the payoff is worth the duplication.
	if (target->isEffectivelyDead()) {
		if (cbLogEnabled())
			fprintf(stderr, "[CB] f%d DROP id=%d reason=aggressor-dead\n",
				(Int)TheGameLogic->getFrame(), (Int)obj->getID());
		return FALSE;
	}

	//@todo: Get this out of here. Move it into the declaration of calling this function, or figure
	// out some way to call it less often.

	if (!obj->isAbleToAttack()) {
		if (cbLogEnabled())
			fprintf(stderr, "[CB] f%d DROP id=%d reason=cannot-attack-at-all\n",
				(Int)TheGameLogic->getFrame(), (Int)obj->getID());
		return FALSE;
	}

	CanAttackResult result = obj->getAbleToAttackSpecificObject(ATTACK_NEW_TARGET, target, CMD_FROM_AI);
	if( result == ATTACKRESULT_POSSIBLE || result == ATTACKRESULT_POSSIBLE_AFTER_MOVING )
	{
		// Retro42: hand the aggressor STATE the object this condition just validated. For my own
		// damage that is the same ObjectID it would have re-derived (getClearableLastAttacker and
		// getLastDamageInfo().m_sourceID are literally the same field), so nothing changes there --
		// it matters only for the ally case, where my own last-damage names something else entirely.
		if (guardMachine != nullptr)
			guardMachine->setPendingAggressorID( target->getID() );
		return TRUE;
	}
	if (cbLogEnabled())
		fprintf(stderr, "[CB] f%d CANTATTACK id=%d %s cannot answer id=%d (result=%d)\n",
			(Int)TheGameLogic->getFrame(), (Int)obj->getID(), obj->getTemplate()->getName().str(),
			(Int)target->getID(), (Int)result);
	return FALSE;
}

//-- ExitConditions -------------------------------------------------------------------------------
/**
 * This returns true if the conditions specified have been met, false otherwise.
 */
Bool ExitConditions::shouldExit(const StateMachine* machine) const
{
	if (!machine->getGoalObject())
	{
		if (m_conditionsToConsider & ATTACK_ExitIfNoUnitFound)
		{
			return true;
		}
		else
		{
			return false;
		}
	}

	if (m_conditionsToConsider & ATTACK_ExitIfExpiredDuration)
	{
		if (TheGameLogic->getFrame() >= m_attackGiveUpFrame)
		{
			return true;
		}
	}

	if (m_conditionsToConsider & ATTACK_ExitIfOutsideRadius)
	{
		Coord3D deltaAggressor;
		Coord3D objPos = *machine->getGoalObject()->getPosition();
		deltaAggressor.x = objPos.x - m_center.x;
		deltaAggressor.y = objPos.y - m_center.y;
//	deltaAggressor.z = objPos.z - m_center.z;
		deltaAggressor.z = 0; // BGC - when we search for a target we don't account for Z, so why should we here?
													// changing this fixed a crash where a GLARebelInfantry would be in GuardReturnState, find
													// a target that is within range, then not be able to attack because its actually out of range.
													// then it would look for a new target, get the same one, and proceed in an infinite recursive
													// loop that eventually blew the stack.

		if (deltaAggressor.lengthSqr() > m_radiusSqr)
		{
			return true;
		}
	}

	return false;
}


//--------------------------------------------------------------------------------------
// Retro42 static siege: reject anything inside our MINIMUM attack range. A Nuke Cannon cannot
// shoot what is within 150wu of it, but nothing in the guard scan knew that -- so it would acquire
// a target it could never fire on, deploy for it, fail, pack up and try again. That oscillation is
// the "folds between every shot" from the play-test. A planted emplacement simply ignores anything
// that has got under its guns; it has no answer to it and pretending otherwise is what looked mad.
//--------------------------------------------------------------------------------------
class PartitionFilterOutsideMinimumRange : public PartitionFilter
{
public:
	PartitionFilterOutsideMinimumRange( const Object* self ) : m_self(self) {}
	virtual Bool allow( Object* candidate ) override
	{
		if (m_self == nullptr || candidate == nullptr)
			return TRUE;
		const Weapon* w = m_self->getCurrentWeapon();
		if (w == nullptr)
			return TRUE;
		return !w->isTooClose( m_self, candidate );
	}
#if defined(RTS_DEBUG)
	virtual const char* debugGetName() override { return "PartitionFilterOutsideMinimumRange"; }
#endif
private:
	const Object* m_self;
};

//--------------------------------------------------------------------------------------
// Retro42 settle-facing (GENERALS42_NOGUARDFACE=1 restores retail): after a fight and the drive
// back to post, a guarding unit used to keep whatever heading the return left it with — often
// rear-on to the direction enemies come from. Turn back toward where the last engaged enemy
// stood at fight start. Turn-in-place units only (same gate as AIFaceState).
//--------------------------------------------------------------------------------------
static Bool guardFaceEnabled()
{
	static const Bool s_off = (getenv("GENERALS42_NOGUARDFACE") != nullptr && atoi(getenv("GENERALS42_NOGUARDFACE")) != 0);
	return !s_off && SmartAI::behaviourChangesApply();
}

void AIGuardMachine::setLastEnemyPos( const Coord3D& pos )
{
	m_lastEnemyPos = pos;
	m_hasLastEnemyPos = TRUE;
	// 10 seconds from the LAST sighting to finish the eventual settle turn.
	m_settleFacingDeadline = TheGameLogic->getFrame() + 10 * LOGICFRAMES_PER_SECOND;
}

static void guardSettleFacing( Object* owner, AIGuardMachine* machine )
{
	if (!guardFaceEnabled())
		return;
	const Coord3D* threat = machine->getLastEnemyPos();
	if (threat == nullptr)
		return;
	// Retro42 @bugfix 20/08/2026 The settle turn gets a deadline. Two shapes can never finish on
	// their own: a unit resting INSIDE its locomotor's stop tolerance but OUTSIDE the 2-degree
	// release below re-asserts the goal forever, and a unit whose turn never runs repeats the same
	// angle wake after wake. In both, the ANGLE goal stays set, isMoving() stays TRUE, and the walk
	// animation plays at a standstill indefinitely. After the deadline, release the goal and stop
	// re-asserting.
	if (TheGameLogic->getFrame() > machine->getSettleFacingDeadline())
	{
		AIUpdateInterface* lateAi = owner->getAIUpdateInterface();
		if (lateAi && lateAi->isLocomotorGoalAngle())
			lateAi->setLocomotorGoalNone();
		return;
	}
	AIUpdateInterface* ai = owner->getAIUpdateInterface();
	Locomotor* loco = ai ? ai->getCurLocomotor() : nullptr;
	if (loco == nullptr || loco->getMinSpeed() != 0.0f)
		return;
	Real relAngle = ThePartitionManager->getRelativeAngle2D( owner, threat );
	if (fabs(relAngle) < 0.035f)	// aligned (~2 degrees, AIFaceState's threshold)
	{
		// Retro42 @bugfix: the turn is done — release the ANGLE goal we set below on an earlier
		// tick. Nothing else clears it in guard idle (the aim state's onExit does the equivalent
		// with setLocomotorGoalNone), so it stayed set forever and isMoving() reported TRUE for a
		// unit standing at its post: walk-in-place animation, and everything keyed off isMoving()
		// (pathfinding around the unit, guard cadence) treated it as in motion.
		if (ai->isLocomotorGoalAngle())
			ai->setLocomotorGoalNone();
		return;
	}
	static const Bool s_log = (getenv("GENERALS42_AILOG") != nullptr);
	if (s_log)
		fprintf(stderr, "[AILOG] guardface f%d id=%d turn %.2frad toward (%.0f,%.0f)\n",
			TheGameLogic->getFrame(), (Int)owner->getID(), relAngle, threat->x, threat->y);
	ai->setLocomotorGoalOrientation( owner->getOrientation() + relAngle );
}

//-- AIGuardMachine -------------------------------------------------------------------------------
//--------------------------------------------------------------------------------------
AIGuardMachine::AIGuardMachine( Object *owner ) :
	StateMachine(owner, "AIGuardMachine"),
	m_targetToGuard(INVALID_ID),
	m_areaToGuard(nullptr),
	m_nemesisToAttack(INVALID_ID),
	m_guardMode(GUARDMODE_NORMAL),
	m_hasLastEnemyPos(FALSE),
	m_settleFacingDeadline(0),
	m_pendingAggressorID(INVALID_ID),
	m_pendingVictimID(INVALID_ID),
	m_nextAreaScanFrame(0)
{
	m_positionToGuard.zero();
	m_lastEnemyPos.zero();

	static const StateConditionInfo attackAggressors[] =
	{
		StateConditionInfo(hasAttackedMeAndICanReturnFire, AI_GUARD_ATTACK_AGGRESSOR, nullptr),
		StateConditionInfo(nullptr, INVALID_STATE_ID, nullptr)
	};

	// order matters: first state is the default state.
// srj sez: I made "return" the start state, so that if ordered to guard a position
// that isn't the unit's current position, it moves to that position first.
	//Kris: Except that guard return is more like an attack move, and will acquire targets while moving there.
	//This breaks deployAI units because they have to completely unpack before realizing that there is a target in range.
	//So I'm making AI_GUARD_INNER the first state.
	// Project decision: the attack aggressors condition stays on this state. It is the
	// re-acquisition path that lets a guarding unit answer a new attacker while returning,
	// which the retaliation and counter battery behavior depends on. Upstream removed the
	// condition to stop conflicting move and fire orders in guard mode; that conflict is
	// handled here by the guard settle deadline instead.
	defineState( AI_GUARD_INNER,						newInstance(AIGuardInnerState)( this ), AI_GUARD_OUTER, AI_GUARD_OUTER, attackAggressors );
	defineState( AI_GUARD_RETURN,						newInstance(AIGuardReturnState)( this ), AI_GUARD_IDLE, AI_GUARD_INNER, attackAggressors );
	defineState( AI_GUARD_IDLE,							newInstance(AIGuardIdleState)( this ), AI_GUARD_INNER, AI_GUARD_RETURN, attackAggressors );
	defineState( AI_GUARD_OUTER,						newInstance(AIGuardOuterState)( this ), AI_GUARD_GET_CRATE, AI_GUARD_GET_CRATE );
	defineState( AI_GUARD_GET_CRATE,				newInstance(AIGuardPickUpCrateState)( this ), AI_GUARD_RETURN, AI_GUARD_RETURN );
	defineState( AI_GUARD_ATTACK_AGGRESSOR, newInstance(AIGuardAttackAggressorState)( this ), AI_GUARD_INNER, AI_GUARD_INNER );
}

//--------------------------------------------------------------------------------------
AIGuardMachine::~AIGuardMachine()
{
}

//--------------------------------------------------------------------------------------
/*static*/ Real AIGuardMachine::getStdGuardRange(const Object* obj)
{
	Real visionRange = TheAI->getAdjustedVisionRangeForObject(obj,
		AI_VISIONFACTOR_OWNERTYPE | AI_VISIONFACTOR_MOOD | AI_VISIONFACTOR_GUARDINNER);

	return visionRange;
}

//--------------------------------------------------------------------------------------
Bool AIGuardMachine::lookForInnerTarget()
{
	Object* owner = getOwner();
	if (!owner->isAbleToAttack())
	{
		return false;	// my, that was easy
	}

	// Retro42 stances: NO gate here on purpose. Defend is an order to engage, and an order outranks
	// the stance outright (Stance::orderOverridesStance covers AI_GUARD), so a unit told to defend a
	// spot defends it exactly as it always has -- scan radius, roam and all -- whatever rung it is on.

	// Check if team auto targets same victim.
	Object *teamVictim = nullptr;
	if (owner->getTeam()->getPrototype()->getTemplateInfo()->m_attackCommonTarget)
	{
		teamVictim = owner->getTeam()->getTeamTargetObject();
		if (teamVictim)
		{
			setNemesisID(teamVictim->getID());
			return true;	// Transitions to AIGuardInnerState.
		}
	}

	Object* targetToGuard = findTargetToGuardByID();
	Coord3D pos = targetToGuard ? *targetToGuard->getPosition() : *getPositionToGuard();

	const PolygonTrigger*								area = getAreaToGuard();
	PartitionFilterRelationship					f1(owner, PartitionFilterRelationship::ALLOW_ENEMIES);
	PartitionFilterPossibleToAttack			f2(ATTACK_NEW_TARGET, owner, CMD_FROM_AI);
	PartitionFilterSameMapStatus				filterMapStatus(owner);
	PartitionFilterPolygonTrigger				f3(area);
	PartitionFilterIsFlying							f4;
	PartitionFilterRejectBeingCaptured	fCapture(owner);   // Retro42: spare the building an ally is capturing
	PartitionFilterRelationship					f5(owner, PartitionFilterRelationship::ALLOW_NEUTRAL);
	PartitionFilterPossibleToEnter			f6(owner, CMD_FROM_AI);
	PartitionFilterPossibleToHijack			f7(owner, CMD_FROM_AI);

	PartitionFilter *filters[16];
	Int count = 0;

	// Enter Guard state
	if (owner->getTemplate()->isEnterGuard())
	{
		filters[count++] = &f6;

		// Hijack Guard state
		if (owner->getTemplate()->isHijackGuard())
		{
			filters[count++] = &f1;
			filters[count++] = &f7;
		}
		else
		{
			filters[count++] = &f5;
		}
	}
	// Attack Guard state
	else
	{
		filters[count++] = &f1;
		filters[count++] = &f2;
	}

	filters[count++] = &fCapture;
	filters[count++] = &filterMapStatus;

	// Retro42 static siege: never acquire what we cannot shoot (see the filter above).
	PartitionFilterOutsideMinimumRange fMinRange(owner);
	if (owner->getAI() != nullptr && owner->getAI()->isStaticSiege())
		filters[count++] = &fMinRange;

	Real visionRange = AIGuardMachine::getStdGuardRange(owner);

	// Retro42 acquisition census: the GUARD scan is one of the few limited by the acquisition radius
	// (vision x GuardInnerModifier here), so widening that radius to the primary weapon range would
	// actually change what it sees -- unlike hunt, attack-area and squad attack, which all search at 9999.
	const Real cbAcqRadius = visionRange;

	if (area)
	{
		UnsignedInt checkFrame = TheGameLogic->getFrameObjectsChangedTriggerAreas()+TheAI->getAiData()->m_guardEnemyScanRate;
		if (TheGameLogic->getFrame()>checkFrame) {
			return false;
		}
		filters[count++] = &f3;
		visionRange = area->getRadius();
		area->getCenterPoint(&pos);
	}

	if (getGuardMode() == GUARDMODE_GUARD_FLYING_UNITS_ONLY)
	{
		// only consider flying targets
		filters[count++] = &f4;
	}

	filters[count++] = nullptr;

//	SimpleObjectIterator* iter = ThePartitionManager->iterateObjectsInRange(
//					&pos, visionRange, FROM_CENTER_2D, filters, ITER_SORTED_NEAR_TO_FAR);
//	MemoryPoolObjectHolder hold(iter);
//	Object* target = iter->first();
//
// srj sez: the above code is stupid and slow. since we only want the closest object,
// just ask for that; the above has to find ALL objects in range, but we ignore all
// but the first (closest).
//
	Object* target = ThePartitionManager->getClosestObject(&pos, visionRange, FROM_CENTER_2D, filters);

	// Retro42 acquisition census. band/bLOS = what a radius widened to the PRIMARY weapon range would
	// newly put in front of this guard, and how much of that survives terrain line-of-sight.
	if (SmartAI::acqLogEnabled())
	{
		const Weapon* primary = owner->getWeaponInWeaponSlot(PRIMARY_WEAPON);
		const Real reach = (primary != nullptr) ? primary->getAttackRange(owner) : 0.0f;
		Int inBand = 0, losClear = 0;
		Real nearest = 0.0f;
		if (reach > cbAcqRadius && area == nullptr)
			AI::probeAcquireBand( owner, cbAcqRadius, reach, inBand, losClear, nearest );

		ACQ_LOG("f%d p=%d id=%d %s path=guard found=%d radius=%.0f reach=%.0f band=%d bLOS=%d nearest=%.0f\n",
			(Int)TheGameLogic->getFrame(),
			(Int)(owner->getControllingPlayer() ? owner->getControllingPlayer()->getPlayerIndex() : -1),
			(Int)owner->getID(), owner->getTemplate()->getName().str(),
			(Int)(target != nullptr), visionRange, reach, inBand, losClear, nearest);
	}

	if (target)
	{
		setNemesisID(target->getID());
		return true;	// Transitions to AIGuardInnerState.
	}
	else
	{
		return false;
	}
}

// ------------------------------------------------------------------------------------------------
/** CRC */
// ------------------------------------------------------------------------------------------------
void AIGuardMachine::crc( Xfer *xfer )
{
}

// ------------------------------------------------------------------------------------------------
/** Xfer Method */
// ------------------------------------------------------------------------------------------------
void AIGuardMachine::xfer( Xfer *xfer )
{
  // version
  // 3: Retro42 settle-facing (m_lastEnemyPos)
  // 4: Retro42 counter-battery (m_pendingAggressorID, m_nextAreaScanFrame)
  //    ⭐ Written UNCONDITIONALLY, not behind the feature switch. Both fields are simulation state
  //    that decides what a guard shoots at next, so they ride in the same stream as the rest of the
  //    machine; parking them in a side block is how a save reloads into a different fight (the
  //    AIUpdate v6 rule from the unit-stances chapter). Bumping one machine's version costs no
  //    behaviour. Note retail leaves this machine's crc() empty -- even m_nemesisToAttack is absent
  //    from it -- so this changes the save format only, never the replay CRC.
  // 5: Retro42 settle-facing deadline (m_settleFacingDeadline)
  XferVersion currentVersion = 6;
  XferVersion version = currentVersion;
  xfer->xferVersion( &version, currentVersion );

	if (version>=2) {
		StateMachine::xfer(xfer);	// Forgot this in initial implementation.  jba.
	}

	xfer->xferObjectID(&m_targetToGuard);
	xfer->xferObjectID(&m_nemesisToAttack);
	xfer->xferCoord3D(&m_positionToGuard);

	if (version>=3) {
		xfer->xferCoord3D(&m_lastEnemyPos);
		xfer->xferBool(&m_hasLastEnemyPos);
	}

	if (version>=4) {
		xfer->xferObjectID(&m_pendingAggressorID);
		xfer->xferUnsignedInt(&m_nextAreaScanFrame);
	}
	if (version>=6) {
		xfer->xferObjectID(&m_pendingVictimID);
	}

	if (version>=5) {
		xfer->xferUnsignedInt(&m_settleFacingDeadline);
	}

	AsciiString triggerName;
	if (m_areaToGuard) triggerName = m_areaToGuard->getTriggerName();
	xfer->xferAsciiString(&triggerName);
	if (xfer->getXferMode() == XFER_LOAD)
	{
		if (triggerName.isNotEmpty()) {
			m_areaToGuard = TheTerrainLogic->getTriggerAreaByName(triggerName);
		}
	}

}

// ------------------------------------------------------------------------------------------------
/** Load post process */
// ------------------------------------------------------------------------------------------------
void AIGuardMachine::loadPostProcess()
{
}

//-- AIGuardInnerState ----------------------------------------------------------------------------
// ------------------------------------------------------------------------------------------------
/** CRC */
// ------------------------------------------------------------------------------------------------
void AIGuardInnerState::crc( Xfer *xfer )
{
}

// ------------------------------------------------------------------------------------------------
/** Xfer Method */
// ------------------------------------------------------------------------------------------------
void AIGuardInnerState::xfer( Xfer *xfer )
{
  // version
  XferVersion currentVersion = 1;
  XferVersion version = currentVersion;
  xfer->xferVersion( &version, currentVersion );

}

// ------------------------------------------------------------------------------------------------
/** Load post process */
// ------------------------------------------------------------------------------------------------
void AIGuardInnerState::loadPostProcess()
{
	onEnter();
}

// ------------------------------------------------------------------------------------------------
AIGuardInnerState::~AIGuardInnerState()
{
	deleteInstance(m_attackState);
	deleteInstance(m_enterState);
}

//--------------------------------------------------------------------------------------
StateReturnType AIGuardInnerState::onEnter()
{
	// See if we try to enter the target
	if (getMachineOwner()->getTemplate()->isEnterGuard())
	{
		Object* nemesis = TheGameLogic->findObjectByID(getGuardMachine()->getNemesisID()) ;
		if (nemesis == nullptr)
		{
			DEBUG_LOG(("Unexpected null nemesis in AIGuardInnerState."));
			return STATE_SUCCESS;
		}
		m_enterState = newInstance(AIEnterState)(getMachine());

		m_enterState->getMachine()->setGoalObject(nemesis);

		StateReturnType returnVal = m_enterState->onEnter();
		if (returnVal == STATE_CONTINUE) {
			return STATE_CONTINUE;
		}
	}
	// Or try to destroy the target
	else
	{
		Object* targetToGuard = getGuardMachine()->findTargetToGuardByID();
		Coord3D pos = targetToGuard ? *targetToGuard->getPosition() : *getGuardMachine()->getPositionToGuard();
		Object* nemesis = TheGameLogic->findObjectByID(getGuardMachine()->getNemesisID()) ;
		if (nemesis == nullptr)
		{
			DEBUG_LOG(("Unexpected null nemesis in AIGuardInnerState."));
			return STATE_SUCCESS;
		}
		getGuardMachine()->setLastEnemyPos(*nemesis->getPosition());	// Retro42 settle-facing

		// ⚠️⚠️ Retro42: the SAME area-guard hole as AIGuardAttackAggressorState, in the state that
		// does the actual guard fighting. m_positionToGuard is zero for a GUARDTARGET_AREA guard
		// (AIGuardState::onEnter sets only setAreaToGuard), so this measured every target against
		// (0,0) -- the map corner -- with a radius that did not cover the area either.
		//
		// The consequence is worse here than in the aggressor state, because of how INNER and OUTER
		// divide the work. INNER is the UNTIMED fight; OUTER is the leashed chase, and its give-up
		// clock is reset by AIGuardOuterState::update only while the target sits within the INNER
		// radius of the centre. An area guard failed out of INNER at once (INNER exits to OUTER on
		// both success and failure), so it only ever fought in OUTER -- on a clock that, in a
		// 2270wu scripted area, essentially never got reset, because the fight is nowhere near the
		// area's centre point. It engaged, the clock ran out, it walked home, whatever was happening.
		//
		// Fix is EA's own line from AIGuardOuterState, which is the one state of the three that got
		// this right. lookForInnerTarget already acquires across the whole area, so without this the
		// unit acquires a target it is then forbidden to fight.
		// GENERALS42_NOAREAGUARD=1 reverts (separate from GENERALS42_NOCOUNTERBATTERY: this is guard
		// COMBAT, that one is the answer-who-shot-me path, and the play-test should be able to A/B
		// them independently).
		static const Bool s_noAreaGuard = (getenv("GENERALS42_NOAREAGUARD") != nullptr
																			 && atoi(getenv("GENERALS42_NOAREAGUARD")) != 0);
		Real innerRadius = AIGuardMachine::getStdGuardRange(getMachineOwner());
		const PolygonTrigger* innerArea = getGuardMachine()->getAreaToGuard();
		if (!s_noAreaGuard && SmartAI::behaviourChangesApply()
				&& innerArea != nullptr && targetToGuard == nullptr)
		{
			if (innerRadius < innerArea->getRadius())
				innerRadius = innerArea->getRadius();
			innerArea->getCenterPoint( &pos );
		}

		m_exitConditions.m_center = pos;
		m_exitConditions.m_radiusSqr = sqr(innerRadius);
		m_exitConditions.m_conditionsToConsider = (ExitConditions::ATTACK_ExitIfOutsideRadius |
																								ExitConditions::ATTACK_ExitIfNoUnitFound);

		m_attackState = newInstance(AIAttackState)(getMachine(), false, true, false, &m_exitConditions);

		m_attackState->getMachine()->setGoalObject(nemesis);

		StateReturnType returnVal = m_attackState->onEnter();

		// The measurement for the fix above: did the UNTIMED inner fight actually start, or did the
		// exit radius throw it out before a shot? "failed" here means the unit drops to OUTER and
		// fights on a clock instead.
		if (cbLogEnabled())
			fprintf(stderr, "[CB] f%d INNER id=%d %s area=%d dist=%.0f radius=%.0f %s\n",
				(Int)TheGameLogic->getFrame(), (Int)getMachineOwner()->getID(),
				getMachineOwner()->getTemplate()->getName().str(),
				(Int)(innerArea != nullptr), cbDist2D( nemesis->getPosition(), &pos ), innerRadius,
				(returnVal == STATE_CONTINUE) ? "fighting" : "FAILED-OUT");

		if (returnVal == STATE_CONTINUE) {
			return STATE_CONTINUE;
		}
	}

	// if we had no one to attack, we were successful, so go to the next state.
	return STATE_SUCCESS;
}

//--------------------------------------------------------------------------------------
StateReturnType AIGuardInnerState::update()
{
	if (m_attackState)
	{
		// if the position has moved (IE we're guarding an object), move with it.
		Object* targetToGuard = getGuardMachine()->findTargetToGuardByID();
		if (targetToGuard)
		{
			m_exitConditions.m_center = *targetToGuard->getPosition();
		}

		return m_attackState->update();
	}
	else if (m_enterState)
	{
		return m_enterState->update();
	}

	return STATE_SUCCESS;
}

//--------------------------------------------------------------------------------------
void AIGuardInnerState::onExit( StateExitType status )
{
	Object *obj = getMachineOwner();
	if (m_attackState)
	{
		m_attackState->onExit(status);
		deleteInstance(m_attackState);
		m_attackState = nullptr;
	}
	else if (m_enterState)
	{
		m_enterState->onExit(status);
		deleteInstance(m_enterState);
		m_enterState = nullptr;
	}

	if (obj->getTeam())
	{
		obj->getTeam()->setTeamTargetObject(nullptr); // clear the target.
	}
}

//-- AIGuardOuterState ----------------------------------------------------------------------------
// ------------------------------------------------------------------------------------------------
/** CRC */
// ------------------------------------------------------------------------------------------------
void AIGuardOuterState::crc( Xfer *xfer )
{
}

// ------------------------------------------------------------------------------------------------
/** Xfer Method */
// ------------------------------------------------------------------------------------------------
void AIGuardOuterState::xfer( Xfer *xfer )
{
  // version
  XferVersion currentVersion = 1;
  XferVersion version = currentVersion;
  xfer->xferVersion( &version, currentVersion );

}

// ------------------------------------------------------------------------------------------------
/** Load post process */
// ------------------------------------------------------------------------------------------------
void AIGuardOuterState::loadPostProcess()
{
	// Retro42 @bugfix: a stray "AIGuardOuterState" token here made this line parse as a local
	// function DECLARATION (`AIGuardOuterState onEnter();`), so onEnter() was never called after
	// loading a save — a game saved mid-outer-chase skipped state re-entry.
	onEnter();
}

// ------------------------------------------------------------------------------------------------
AIGuardOuterState::~AIGuardOuterState()
{
	deleteInstance(m_attackState);
}

//--------------------------------------------------------------------------------------
StateReturnType AIGuardOuterState::onEnter()
{
	if (getGuardMachine()->getGuardMode() == GUARDMODE_GUARD_WITHOUT_PURSUIT)
	{
		// "patrol" mode does not follow targets outside the guard area.
		return STATE_SUCCESS;
	}

	Object* targetToGuard = getGuardMachine()->findTargetToGuardByID();
	Coord3D pos = targetToGuard ? *targetToGuard->getPosition() : *getGuardMachine()->getPositionToGuard();

	Object* nemesis = TheGameLogic->findObjectByID(getGuardMachine()->getNemesisID()) ;
	if (nemesis == nullptr)
	{
		DEBUG_LOG(("Unexpected null nemesis in AIGuardInnerState."));
		return STATE_SUCCESS;
	}
	getGuardMachine()->setLastEnemyPos(*nemesis->getPosition());	// Retro42 settle-facing
	Object *obj = getMachineOwner();

	Real range = TheAI->getAdjustedVisionRangeForObject(obj, AI_VISIONFACTOR_OWNERTYPE | AI_VISIONFACTOR_MOOD);

	const PolygonTrigger *area = getGuardMachine()->getAreaToGuard();
	if (area)
	{
		if (range < area->getRadius())
			range = area->getRadius();
		area->getCenterPoint(&pos);
	}
	m_exitConditions.m_center = pos;
	m_exitConditions.m_radiusSqr = sqr(range);
	m_exitConditions.m_attackGiveUpFrame = TheGameLogic->getFrame() + TheAI->getAiData()->m_guardChaseUnitFrames;
	m_exitConditions.m_conditionsToConsider = (ExitConditions::ATTACK_ExitIfExpiredDuration |
																								ExitConditions::ATTACK_ExitIfOutsideRadius |
																								ExitConditions::ATTACK_ExitIfNoUnitFound);

	m_attackState = newInstance(AIAttackState)(getMachine(), false, true, false, &m_exitConditions);
	m_attackState->getMachine()->setGoalObject(nemesis);

	StateReturnType returnVal = m_attackState->onEnter();
	if (returnVal == STATE_CONTINUE) {
		return STATE_CONTINUE;
	}

	// if we had no one to attack, we were successful, so go to the next state.
	return STATE_SUCCESS;
}

//--------------------------------------------------------------------------------------
StateReturnType AIGuardOuterState::update()
{
	if (m_attackState==nullptr) return STATE_SUCCESS;

	// if the position has moved (IE we're guarding an object), move with it.
	Object* targetToGuard = getGuardMachine()->findTargetToGuardByID();
	if (targetToGuard)
	{
		m_exitConditions.m_center = *targetToGuard->getPosition();
	}

	Object* goalObj = m_attackState->getMachineGoalObject();
	if (goalObj)
	{
		Coord3D deltaAggr;
		deltaAggr.x = m_exitConditions.m_center.x - goalObj->getPosition()->x;
		deltaAggr.y = m_exitConditions.m_center.y - goalObj->getPosition()->y;
		deltaAggr.z = m_exitConditions.m_center.z - goalObj->getPosition()->z;
		Real visionSqr = sqr(AIGuardMachine::getStdGuardRange(getMachineOwner()));
		if (deltaAggr.lengthSqr() <= visionSqr)
		{
			// reset the counter
			m_exitConditions.m_attackGiveUpFrame = TheGameLogic->getFrame() + TheAI->getAiData()->m_guardChaseUnitFrames;
		}
	}

	return m_attackState->update();
}

//--------------------------------------------------------------------------------------
void AIGuardOuterState::onExit( StateExitType status )
{
	if (m_attackState)
	{
		m_attackState->onExit(status);
		deleteInstance(m_attackState);
		m_attackState = nullptr;
	}
}

//-- AIGuardReturnState ----------------------------------------------------------------------------
// ------------------------------------------------------------------------------------------------
/** CRC */
// ------------------------------------------------------------------------------------------------
void AIGuardReturnState::crc( Xfer *xfer )
{
}

// ------------------------------------------------------------------------------------------------
/** Xfer Method */
// ------------------------------------------------------------------------------------------------
void AIGuardReturnState::xfer( Xfer *xfer )
{
  // version
  XferVersion currentVersion = 1;
  XferVersion version = currentVersion;
  xfer->xferVersion( &version, currentVersion );

	xfer->xferUnsignedInt(&m_nextReturnScanTime);
}

// ------------------------------------------------------------------------------------------------
/** Load post process */
// ------------------------------------------------------------------------------------------------
void AIGuardReturnState::loadPostProcess()
{
}

//--------------------------------------------------------------------------------------
StateReturnType AIGuardReturnState::onEnter()
{
	UnsignedInt now = TheGameLogic->getFrame();
	m_nextReturnScanTime = now + GameLogicRandomValue(0, TheAI->getAiData()->m_guardEnemyReturnScanRate);

// no, no, no, don't do this in onEnter, unless you like really slow maps. (srj)
//	if (getGuardMachine()->lookForInnerTarget())
//		return STATE_FAILURE; // early termination because we found a target.

	Object* targetToGuard = getGuardMachine()->findTargetToGuardByID();
	m_goalPosition = targetToGuard ? *targetToGuard->getPosition() : *getGuardMachine()->getPositionToGuard();

	const PolygonTrigger *area = getGuardMachine()->getAreaToGuard();
	if (area)
	{
		area->getCenterPoint(&m_goalPosition);
	}
	AIUpdateInterface *ai = getMachineOwner()->getAIUpdateInterface();
	if (ai && ai->isDoingGroundMovement())
	{
		TheAI->pathfinder()->adjustDestination(getMachineOwner(), ai->getLocomotorSet(), &m_goalPosition);
	}
	setAdjustsDestination(true);
	return AIInternalMoveToState::onEnter();
}

//--------------------------------------------------------------------------------------
StateReturnType AIGuardReturnState::update()
{
	UnsignedInt now = TheGameLogic->getFrame();
	if (now >= m_nextReturnScanTime)
	{
		m_nextReturnScanTime = now + TheAI->getAiData()->m_guardEnemyReturnScanRate;
		if (getGuardMachine()->lookForInnerTarget())
			return STATE_FAILURE; // early termination because we found a target.
	}

	// Just let the return movement finish.
	return AIInternalMoveToState::update();
}

//--------------------------------------------------------------------------------------
void AIGuardReturnState::onExit( StateExitType status )
{
	if (cbLogEnabled())
	{
		const Object* o = getMachineOwner();
		const Coord3D* gp = getGuardMachine()->getPositionToGuard();
		fprintf(stderr, "[CB] f%d RETURN-END id=%d status=%d me=(%.0f,%.0f) post=(%.0f,%.0f) dist=%.0f\n",
			(Int)TheGameLogic->getFrame(), (Int)o->getID(), (Int)status, o->getPosition()->x, o->getPosition()->y, gp->x, gp->y,
			(Real)sqrt(sqr(o->getPosition()->x - gp->x) + sqr(o->getPosition()->y - gp->y)));
	}
	AIInternalMoveToState::onExit( status );
}

//-- AIGuardIdleState ----------------------------------------------------------------------------
// ------------------------------------------------------------------------------------------------
/** CRC */
// ------------------------------------------------------------------------------------------------
void AIGuardIdleState::crc( Xfer *xfer )
{
}

// ------------------------------------------------------------------------------------------------
/** Xfer Method */
// ------------------------------------------------------------------------------------------------
void AIGuardIdleState::xfer( Xfer *xfer )
{
  // version
  XferVersion currentVersion = 1;
  XferVersion version = currentVersion;
  xfer->xferVersion( &version, currentVersion );

	xfer->xferUnsignedInt(&m_nextEnemyScanTime);
}

// ------------------------------------------------------------------------------------------------
/** Load post process */
// ------------------------------------------------------------------------------------------------
void AIGuardIdleState::loadPostProcess()
{
}

//--------------------------------------------------------------------------------------
StateReturnType AIGuardIdleState::onEnter()
{
	// first time thru, use a random amount so that everyone doesn't scan on the same frame,
	// to avoid "spikes".
	UnsignedInt now = TheGameLogic->getFrame();
	m_nextEnemyScanTime = now + GameLogicRandomValue(0, TheAI->getAiData()->m_guardEnemyScanRate);

	guardSettleFacing( getMachineOwner(), getGuardMachine() );

	return STATE_CONTINUE;
}

//--------------------------------------------------------------------------------------
StateReturnType AIGuardIdleState::update()
{
	//DEBUG_LOG(("AIGuardIdleState frame %d: %08lx",TheGameLogic->getFrame(),getMachineOwner()));

	UnsignedInt now = TheGameLogic->getFrame();
	if (now < m_nextEnemyScanTime)
		return STATE_SLEEP(m_nextEnemyScanTime - now);

	m_nextEnemyScanTime = now + TheAI->getAiData()->m_guardEnemyScanRate;

#ifdef STATE_MACHINE_DEBUG
	//getMachine()->setDebugOutput(true);
#endif
	Object *owner = getMachineOwner();
	AIUpdateInterface *ai = owner->getAIUpdateInterface();
	// Check to see if we have created a crate we need to pick up.
	if (ai->getCrateID() != INVALID_ID)
	{
		getMachine()->setState(AI_GUARD_GET_CRATE);
		return STATE_SLEEP(m_nextEnemyScanTime - now);
	}

	// if anyone is in the inner area, return success.
	if (getGuardMachine()->lookForInnerTarget())
	{
		return STATE_SUCCESS;	// Transitions to AIGuardInnerState.
	}

	// See if the object we are guarding moved.
	Object* targetToGuard = getGuardMachine()->findTargetToGuardByID();
	if (targetToGuard)
	{
		Coord3D pos = *targetToGuard->getPosition();
		Real delta = m_guardeePos.x-pos.x;
		if (delta*delta > 4*PATHFIND_CELL_SIZE_F*PATHFIND_CELL_SIZE_F) {
			m_guardeePos = pos;
			return STATE_FAILURE; // goes to AIGuardReturnState.
		}
		delta = m_guardeePos.y-pos.y;
		if (delta*delta > 4*PATHFIND_CELL_SIZE_F*PATHFIND_CELL_SIZE_F) {
			m_guardeePos = pos;
			return STATE_FAILURE; // goes to AIGuardReturnState.
		}
	}

	// re-assert the settle-facing each scan wake: a big chassis (Overlord) may still be mid-turn,
	// and anything that cleared the locomotor's angle goal in between gets topped back up here.
	guardSettleFacing( owner, getGuardMachine() );

	return STATE_SLEEP(m_nextEnemyScanTime - now);
}

//--------------------------------------------------------------------------------------
void AIGuardIdleState::onExit( StateExitType status )
{

}

//-- AIGuardPickUpCrateState ----------------------------------------------------------------------
//-------------------------------------------------------------------------------------------------
AIGuardPickUpCrateState::AIGuardPickUpCrateState( StateMachine *machine )	: AIPickUpCrateState(machine)
{
#ifdef STATE_MACHINE_DEBUG
		setName("AIGuardPickUpCrateState");
#endif
}
//--------------------------------------------------------------------------------------
StateReturnType AIGuardPickUpCrateState::onEnter()
{
	Object *owner = getMachineOwner();
	AIUpdateInterface *ai = owner->getAIUpdateInterface();

	// Check to see if we have created a crate we need to pick up.
	Object* crate = ai->checkForCrateToPickup();
	if (crate)
	{
		getMachine()->setGoalObject(crate);
		return AIPickUpCrateState::onEnter();
	}

	return STATE_SUCCESS; // no crate, so we're done.
}

//--------------------------------------------------------------------------------------
StateReturnType AIGuardPickUpCrateState::update()
{
	return AIPickUpCrateState::update();
}

//--------------------------------------------------------------------------------------
void AIGuardPickUpCrateState::onExit( StateExitType status )
{

}

//-- AIGuardAttackAggressorState ------------------------------------------------------------------
//-------------------------------------------------------------------------------------------------
AIGuardAttackAggressorState::AIGuardAttackAggressorState( StateMachine *machine ) :
	State( machine, "AIGuardAttackAggressorState" )
{
	m_attackState = nullptr;
}

// ------------------------------------------------------------------------------------------------
AIGuardAttackAggressorState::~AIGuardAttackAggressorState()
{
	deleteInstance(m_attackState);
}

//-------------------------------------------------------------------------------------------------
StateReturnType AIGuardAttackAggressorState::onEnter()
{
	Object *obj = getMachineOwner();
	ObjectID nemID = INVALID_ID;

	// Retro42: prefer the aggressor the state CONDITION validated. Identical to retail's own
	// derivation whenever I was the one hit, and the only correct answer when the event came from an
	// ally in my area being shelled -- my last-damage would name whatever grazed me last, or nothing.
	const ObjectID pending = getGuardMachine()->getPendingAggressorID();
	getGuardMachine()->setPendingAggressorID( INVALID_ID );
	const ObjectID pendingVictim = (pending != INVALID_ID) ? getGuardMachine()->getPendingVictimID() : INVALID_ID;
	getGuardMachine()->setPendingVictimID( INVALID_ID );
	if (pending != INVALID_ID && counterBatteryEnabled()) {
		nemID = pending;
		getGuardMachine()->setNemesisID(nemID);
	}
	else if (obj->getBodyModule() && obj->getBodyModule()->getLastDamageInfo()->in.m_sourceID) {
		nemID = obj->getBodyModule()->getLastDamageInfo()->in.m_sourceID;
		getGuardMachine()->setNemesisID(nemID);
	}

	Object *nemesis = TheGameLogic->findObjectByID(getGuardMachine()->getNemesisID());
	if (nemesis == nullptr)
	{
		DEBUG_LOG(("Unexpected null nemesis in AIGuardAttackAggressorState."));
		return STATE_SUCCESS;
	}
	getGuardMachine()->setLastEnemyPos(*nemesis->getPosition());	// Retro42 settle-facing

	Object* targetToGuard = getGuardMachine()->findTargetToGuardByID();
	Coord3D pos = targetToGuard ? *targetToGuard->getPosition() : *getGuardMachine()->getPositionToGuard();
	//Don't allow guarding units to leave their guard radius!
	Real guardRadius = AIGuardMachine::getStdGuardRange(getMachineOwner());

	// ⚠️⚠️ Retro42: AN AREA GUARD HAS NO POSITION. AIGuardState::onEnter sets ONLY setAreaToGuard()
	// for GUARDTARGET_AREA, so m_positionToGuard stays at the constructor's zero -- and this state
	// measures the aggressor against that (0,0), i.e. the corner of the map. The distance is then
	// always larger than any radius, so the response is discarded every single time. Retail has the
	// same hole (its m_exitConditions.m_center is this same value), which is why an area-guarding
	// unit has never counter-attacked anything. lookForInnerTarget got this right all along --
	// it calls area->getCenterPoint() -- and this state simply never learned the trick.
	//
	// It matters because the ZH skirmish AI guards through SCRIPTS, and the script action is
	// TEAM_GUARD_AREA: the AI's guards are exactly the ones with no position. Measured in a brutal
	// SuperWeapon vs China-Nuke match: 1342 of 1407 responses discarded, median "distance" 1997wu,
	// with a Gattling Cannon (222 reach) named as the shooter -- a number that can only be the
	// distance from the map origin.
	//
	// Gated with the rest of counter-battery so GENERALS42_NOCOUNTERBATTERY=1 stays an exact revert.
	const PolygonTrigger* guardArea = getGuardMachine()->getAreaToGuard();
	const Real visionGuardRadius = guardRadius;   // before the area substitution below
	if (counterBatteryEnabled() && guardArea != nullptr && targetToGuard == nullptr)
	{
		guardArea->getCenterPoint( &pos );

		// The AREA is the leash -- the same substitution lookForInnerTarget makes when it swaps
		// visionRange for area->getRadius(). Fixing only the centre is not enough: in a large area a
		// guard can stand 800wu from the centre, so an aggressor 20wu from its nose still measures as
		// 800 and is refused. Taking the max keeps a tiny area from making the response TIGHTER than
		// the same unit would get guarding a plain position.
		if (guardArea->getRadius() > guardRadius)
			guardRadius = guardArea->getRadius();
	}

	Real responseRadius = guardRadius;

	// ------------------------------------------------------------------------------------------
	// Retro42 counter-battery: this radius is the whole defect. See the block above
	// hasAttackedMeAndICanReturnFire. The rule is per-rung and both arms are bounded:
	//
	//   ENGAGE  may close on the shooter, but the radius is capped at (guard radius + my reach).
	//           Since the approach stops the moment the weapon bears, the unit ends up at most ONE
	//           GUARD RADIUS from its post -- the leash is a consequence of the arithmetic, not a
	//           number picked by feel. A shooter beyond that cap (a superweapon three screens away,
	//           an aircraft that already left) is ignored, exactly as retail ignores it today.
	//           Retail's give-up timer below is untouched, so the chase still ends on its own and
	//           the machine walks back through AI_GUARD_RETURN.
	//
	//   HOLD    answers only what it can already hit, and the radius becomes the shooter's CURRENT
	//           distance -- so the instant the shooter opens the range, shouldExit fires (it is
	//           tested at the top of AIAttackState::update, before any path can be requested) and
	//           the unit has provably not moved. Stand your ground means stand.
	//
	// ⚠️ Aircraft aggressors are excluded from the CHASE only. Retail's own ally retaliation never
	// answers aircraft at all, and a ground unit walking toward where a jet was is pure loss. An AA
	// unit answering a plane it can already hit is not a chase and stays allowed.
	// ------------------------------------------------------------------------------------------
	const Real distFromPost = cbDist2D( nemesis->getPosition(), &pos );
	Real reportDist = distFromPost;   // what the ANSWER line compares against responseR
	const char* cbVerdict = "retail";
	if (counterBatteryEnabled() && distFromPost > guardRadius)
	{
		const Weapon* primary = obj->getWeaponInWeaponSlot(PRIMARY_WEAPON);
		// ⚠️ PRIMARY, never getLargestWeaponRange(): the Gattling Tank hides a 350-range anti-air gun
		// in its secondary slot behind a 150-range ground gun, and "largest" swept it in with the
		// siege units once before (the attack-move standoff chapter).
		const Real reach = (primary != nullptr) ? primary->getAttackRange(obj) : 0.0f;
		const CanAttackResult can = obj->getAbleToAttackSpecificObject( ATTACK_NEW_TARGET, nemesis, CMD_FROM_AI );

		// ⚠️ ONLY a NORMAL guard may be talked into leaving its post. GUARDMODE_GUARD_WITHOUT_PURSUIT
		// is a player command button (GUI_COMMAND_GUARD_WITHOUT_PURSUIT) whose entire meaning is "do
		// not follow targets outside the guard area" -- AIGuardOuterState refuses to run at all in
		// that mode -- and GUARDMODE_GUARD_FLYING_UNITS_ONLY means "ground targets are not my job".
		// The aggressor state never consulted the mode (retail did not need to: its radius kept the
		// unit home anyway), so widening the radius without this check would have handed both modes
		// a pursuit they were explicitly told not to do.
		// Answering IN PLACE stays allowed in every mode: that is firing, not pursuing, and retail
		// already answers an aggressor inside the guard radius whatever the mode.
		const Bool normalMode = (getGuardMachine()->getGuardMode() == GUARDMODE_NORMAL);

		if (normalMode && cbMayLeavePost(obj) && !nemesis->isKindOf(KINDOF_AIRCRAFT)
				&& distFromPost <= guardRadius + reach)
		{
			responseRadius = distFromPost;
			cbVerdict = "chase";
		}
		else if (can == ATTACKRESULT_POSSIBLE)
		{
			responseRadius = distFromPost;
			cbVerdict = "answer-in-place";
		}
		else
		{
			cbVerdict = "ignored";           // out of reach and not allowed to close: retail behaviour
		}
	}

	// Area-guard leash (default ON; GENERALS42_NOAREALEASH=1 restores the area radius). The skirmish
	// AI's guard areas are map-sized, so the exit radius above never fires and an AI guard team
	// chases a shooter across the whole map for the chase timer, then walks back — a yo-yo any
	// unit can pull from anywhere. The TRIGGER stays the area (a shooter hitting me or any friend
	// or structure inside it); the CHASE is bounded from where the unit stands: its own guard
	// radius plus weapon reach, extended so it can reach the friend that was hit.
	static const Bool s_areaLeash = (getenv("GENERALS42_NOAREALEASH") == nullptr);
	if (s_areaLeash && counterBatteryEnabled() && guardArea != nullptr && targetToGuard == nullptr)
	{
		const Weapon* primaryW = obj->getWeaponInWeaponSlot(PRIMARY_WEAPON);
		const Real reachW = (primaryW != nullptr) ? primaryW->getAttackRange(obj) : 0.0f;
		Real lim = visionGuardRadius + reachW;
		// a friend counts only within four times the unit's own guard radius: it defends its part of
		// the base, and a friend hit farther away has nearer defenders of its own
		static const Real s_friendK = getenv("GENERALS42_AREALEASHK") ? (Real)atof(getenv("GENERALS42_AREALEASHK")) : 4.0f;
		const Object* victim = TheGameLogic->findObjectByID(pendingVictim);
		if (victim != nullptr)
		{
			const Real distVictim = cbDist2D(obj->getPosition(), victim->getPosition());
			if (distVictim <= s_friendK * visionGuardRadius && distVictim + reachW > lim)
				lim = distVictim + reachW;
		}
		if (responseRadius > lim)
		{
			responseRadius = lim;
			cbVerdict = "area-leash";
		}
		pos = *obj->getPosition();
		reportDist = cbDist2D(nemesis->getPosition(), &pos);
	}
	m_exitConditions.m_center = pos;
	m_exitConditions.m_radiusSqr = sqr(responseRadius);
	m_exitConditions.m_attackGiveUpFrame = TheGameLogic->getFrame() + TheAI->getAiData()->m_guardChaseUnitFrames;
	m_exitConditions.m_conditionsToConsider = (ExitConditions::ATTACK_ExitIfExpiredDuration |
																						 ExitConditions::ATTACK_ExitIfNoUnitFound |
																						 ExitConditions::ATTACK_ExitIfOutsideRadius );

	if (cbLogEnabled())
	{
		const Coord3D* gp = getGuardMachine()->getPositionToGuard();
		fprintf(stderr, "[CB] f%d ANSWER id=%d %s -> id=%d %s area=%d distFromPost=%.0f guardR=%.0f myRange=%.0f responseR=%.0f %s post=(%.0f,%.0f) me=(%.0f,%.0f)\n",
			(Int)TheGameLogic->getFrame(), (Int)obj->getID(), obj->getTemplate()->getName().str(),
			(Int)nemesis->getID(), nemesis->getTemplate()->getName().str(),
			(Int)(guardArea != nullptr),
			reportDist, guardRadius, obj->getLargestWeaponRange(), responseRadius,
			(reportDist > responseRadius) ? "DISCARDED-OUTSIDE-GUARD-RADIUS" : cbVerdict,
			gp->x, gp->y, obj->getPosition()->x, obj->getPosition()->y);
	}

	// Retro42 @bugfix: follow=false, matching AIGuardInnerState/OuterState and all three
	// GuardRetaliate sites. Retail's follow=true here deadlocks the approach state: the follow
	// override coerces every finished move back to CONTINUE while the victim lives, so the machine
	// never advances to AIM — the guard walks in place at weapon range for the whole chase timer and
	// never fires (diagnosed frame-by-frame on a replay: 300 frames in range, zero shots). Retail
	// rarely entered this state; counter-battery routes guards through it constantly, so the broken
	// arm defeated the feature. With follow=false the AIM state's own out-of-range condition still
	// re-chases a fleeing target, the way every other guard attack state does it.
	m_attackState = newInstance(AIAttackState)(getMachine(), false, true, false, &m_exitConditions);
	m_attackState->getMachine()->setGoalObject(nemesis);

	StateReturnType returnVal = m_attackState->onEnter();
	if (returnVal == STATE_CONTINUE) {
		return STATE_CONTINUE;
	}

	// if we had no one to attack, we were successful, so go to the next state.
	return STATE_SUCCESS;
}

//-------------------------------------------------------------------------------------------------
StateReturnType AIGuardAttackAggressorState::update()
{
	if (m_attackState==nullptr) return STATE_SUCCESS;
	// if the position has moved (IE we're guarding an object), move with it.
	Object* targetToGuard = getGuardMachine()->findTargetToGuardByID();
	if (targetToGuard)
	{
		m_exitConditions.m_center = *targetToGuard->getPosition();
	}

	return m_attackState->update();
}

//-------------------------------------------------------------------------------------------------
void AIGuardAttackAggressorState::onExit( StateExitType status )
{
	Object *obj = getMachineOwner();
	if (cbLogEnabled())
	{
		const Coord3D* gp = getGuardMachine()->getPositionToGuard();
		fprintf(stderr, "[CB] f%d CHASE-END id=%d status=%d me=(%.0f,%.0f) post=(%.0f,%.0f) dist=%.0f\n",
			(Int)TheGameLogic->getFrame(), (Int)obj->getID(), (Int)status, obj->getPosition()->x, obj->getPosition()->y, gp->x, gp->y,
			(Real)sqrt(sqr(obj->getPosition()->x - gp->x) + sqr(obj->getPosition()->y - gp->y)));
	}
	if (m_attackState)
	{
		m_attackState->onExit(status);
		deleteInstance(m_attackState);
		m_attackState = nullptr;
	}

	if (obj->getTeam())
	{
		obj->getTeam()->setTeamTargetObject(nullptr); // clear the target.
	}
}

//-------------------------------------------------------------------------------------------------
void AIGuardAttackAggressorState::crc( Xfer *xfer )
{

}

//-------------------------------------------------------------------------------------------------
void AIGuardAttackAggressorState::xfer( Xfer *xfer )
{
  // version
  XferVersion currentVersion = 1;
  XferVersion version = currentVersion;
  xfer->xferVersion( &version, currentVersion );

}

//-------------------------------------------------------------------------------------------------
void AIGuardAttackAggressorState::loadPostProcess()
{
	onEnter();
}

