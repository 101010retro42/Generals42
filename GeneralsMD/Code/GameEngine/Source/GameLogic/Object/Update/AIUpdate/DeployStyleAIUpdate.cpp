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

// DeployStyleAIUpdate.cpp ////////////
// Author: Kris Morness, August 2002
// Desc:   A standard ai update that also handles units that must deploy to attack and pack before moving.

#include "PreRTS.h"	// This must go first in EVERY cpp file in the GameEngine

#include "Common/Player.h"
#include "Common/ThingFactory.h"
#include "Common/ThingTemplate.h"

#include "GameClient/Drawable.h"
#include "GameClient/InGameUI.h"

#include "GameLogic/ExperienceTracker.h"
#include "GameLogic/Locomotor.h"
#include "GameLogic/Object.h"
#include "GameLogic/PartitionManager.h"
#include "GameLogic/Weapon.h"

#include "GameLogic/Module/BodyModule.h"
#include "GameLogic/Module/ContainModule.h"
#include "GameLogic/Module/DeployStyleAIUpdate.h"
#include "GameLogic/UnitStance.h"
#include "GameLogic/Module/PhysicsUpdate.h"


//-------------------------------------------------------------------------------------------------
//-------------------------------------------------------------------------------------------------
//-------------------------------------------------------------------------------------------------

//-------------------------------------------------------------------------------------------------
DeployStyleAIUpdate::DeployStyleAIUpdate( Thing *thing, const ModuleData* moduleData ) : AIUpdateInterface( thing, moduleData )
{
	m_state = READY_TO_MOVE;
	m_frameToWaitForDeploy = 0;
	m_undeployWantedSince = 0;
}

//-------------------------------------------------------------------------------------------------
DeployStyleAIUpdate::~DeployStyleAIUpdate()
{
}

//-------------------------------------------------------------------------------------------------
// Retro42: a static siege emplacement -- deploys to fire, has a real minimum range, outranges its
// own eyes. Gated on REACH rather than on the module, because this same module also drives the
// Sentry Drone, which is a scout and must not be turned into a bunker. Today the test selects the
// Nuke Cannon variants and nothing else. GENERALS42_NOSIEGE=1 restores retail handling entirely.
//-------------------------------------------------------------------------------------------------
Bool DeployStyleAIUpdate::isStaticSiege() const
{
	static const Bool s_off = (getenv("GENERALS42_NOSIEGE") != nullptr && atoi(getenv("GENERALS42_NOSIEGE")) != 0);
	if (s_off || !Stance::behaviourChangesApply())   // real gameplay only (never the shell map / a cinematic)
		return FALSE;
	const Object* self = getObject();
	if (self == nullptr || self->isKindOf( KINDOF_AIRCRAFT ))
		return FALSE;
	static const Real s_minReach = getenv("GENERALS42_SIEGE_MINRANGE")
		? (Real)atof(getenv("GENERALS42_SIEGE_MINRANGE")) : 250.0f;
	return self->getLargestWeaponRange() >= s_minReach;
}

//-------------------------------------------------------------------------------------------------
Bool DeployStyleAIUpdate::isIdle() const
{
	return AIUpdateInterface::isIdle();
}

//-------------------------------------------------------------------------------------------------
void DeployStyleAIUpdate::aiDoCommand( const AICommandParms* parms )
{
	if (!isAllowedToRespondToAiCommands(parms))
		return;

	/*
	//Hack code to allow follow waypoint scripts to be converted to attack follow waypoint scripts
	//for simple-test-map-purposes.
	switch( parms->m_cmd )
	{
		case AICMD_FOLLOW_WAYPOINT_PATH:
			((AICommandParms*)parms)->m_cmd = AICMD_ATTACKFOLLOW_WAYPOINT_PATH;
			break;
		case AICMD_FOLLOW_WAYPOINT_PATH_AS_TEAM:
			((AICommandParms*)parms)->m_cmd = AICMD_ATTACKFOLLOW_WAYPOINT_PATH_AS_TEAM;
			break;
	}
	*/
	AIUpdateInterface::aiDoCommand( parms );
}

//-------------------------------------------------------------------------------------------------
UpdateSleepTime DeployStyleAIUpdate::update()
{
	// have to call our parent's isIdle, because we override it to never return true
	// when we have a pending command...
	Object *self = getObject();
	Weapon *weapon = self->getCurrentWeapon();
	UnsignedInt now = TheGameLogic->getFrame();
	const DeployStyleAIUpdateModuleData *data = getDeployStyleAIUpdateModuleData();

	//Are we attempting to move? If so we can't do it unless we are undeployed.
	Bool isTryingToMove = isWaitingForPath() || getPath();

	//Are we trying to attack something. If so, we need to be in range before we can do so.
	Bool isTryingToAttack = getStateMachine()->isInAttackState();
	Bool isInRange = FALSE;

	//Are we in guard mode? If so, are we idle... idle guarders deploy for fastest response against attackers.
	Bool isInGuardIdleState = getStateMachine()->isInGuardIdleState();

	AIUpdateInterface *ai = self->getAI();

	if( isTryingToAttack && weapon )
	{
		Object *victim = ai->getCurrentVictim();
		if( victim )
		{
			isInRange = weapon->isWithinAttackRange( self, victim );
		}
		else
		{
			const Coord3D *pos = ai->getCurrentVictimPos();
			if( pos )
			{
				isInRange = weapon->isWithinAttackRange( self, pos );
			}
		}
	}

	// Retro42: which kind of order are we under, and does it justify staying planted?
	const StateID topState = getStateMachine()->getCurrentStateID();
	const Bool onFightingTravel = (topState == AI_ATTACK_FOLLOW_PATH
			|| topState == AI_ATTACK_MOVE_TO
			|| topState == AI_ATTACKFOLLOW_WAYPOINT_PATH_AS_TEAM
			|| topState == AI_ATTACKFOLLOW_WAYPOINT_PATH_AS_INDIVIDUALS);
	// ⚠️⚠️ On a PATROL or attack-move, only a real target in range keeps a siege unit deployed --
	// NOT isInGuardIdleState. Retail deploys idle guarders for a fast response, which is right for a
	// unit told to hold a spot and fatal for one told to travel: guard-idle never clears, so the
	// unit deploys at its first waypoint, can no longer move, and the patrol stops dead. Caught by
	// a scripted patrol benchmark -- retail walked the route, the first cut of this sat at
	// its spawn point for the entire run. Same deadlock shape as retail's own commented-out deploy
	// guards, which is exactly what this file is supposed to be avoiding.
	Bool stayPlanted = isInRange || isInGuardIdleState;
	if( isStaticSiege() && onFightingTravel )
		stayPlanted = isInRange;

	// Retro42: how long has the "pack up and go" condition held? A guard lap drops out of its idle
	// state for a handful of frames at a time; a real journey keeps asking. See the READY_TO_ATTACK
	// case below, which is the only thing that reads this.
	const Bool wantsToPackUp = !stayPlanted
			&& (isTryingToMove || (isStaticSiege() && onFightingTravel));
	if( !wantsToPackUp )
		m_undeployWantedSince = 0;
	else if( m_undeployWantedSince == 0 )
		m_undeployWantedSince = now;

	if( m_frameToWaitForDeploy != 0 && now >= m_frameToWaitForDeploy)
	{
		switch( m_state )
		{
			case DEPLOY:
				setMyState( READY_TO_ATTACK );
				break;
			case UNDEPLOY:
				setMyState( READY_TO_MOVE );
				break;
		}
	}

	if( stayPlanted )
	{
		switch( m_state )
		{
			case READY_TO_MOVE:
				//We're need to deploy before we can attack.
				setMyState( DEPLOY );
				break;
			case READY_TO_ATTACK:
				//Let the AI handle attacking.
				break;
			case DEPLOY:
				//We can't start attacking until we are fully deployed.
				break;
			case UNDEPLOY:
				if( m_frameToWaitForDeploy != 0 )
				{
					//Reverse the undeploy at it's current frame!
					setMyState( DEPLOY, TRUE );
				}
				break;
			case ALIGNING_TURRETS:
				//If turrets are aligning, we are able to attack right now.
				setMyState( READY_TO_ATTACK );
				break;
		}
	}
	// ⚠️ CHICKEN AND EGG: retail only considers packing up when a path already exists, but a DEPLOYED
	// unit cannot be given one -- so a siege unit on patrol that has nothing left in range sits there
	// forever waiting for a journey it can never be assigned. A static siege unit on a travelling
	// order therefore also folds simply because it has no target, once the dwell has elapsed.
	else if( isTryingToMove || (isStaticSiege() && onFightingTravel && !stayPlanted) )
	{
		switch( m_state )
		{
			case READY_TO_MOVE:
				//We're ready... ai will handle moving.
				break;
			case READY_TO_ATTACK:
			{
				// ⚠️ Retro42 undeploy hysteresis. Measured on a Nuke Cannon told to Defend a spot:
				// it deploys because it is guard-IDLE, the guard machine leaves idle a moment later
				// and asks for a path, and this branch packs it straight back up -- 3.3s unpacking,
				// TWO FRAMES ready, 3.3s packing, and round again every lap. It never even reached an
				// attack state. That is the play-tested "folds between every shot ... when I choose
				// guard". isTryingToMove is only `isWaitingForPath() || getPath()`, so a guard shuffle
				// and a real journey are indistinguishable at this instant -- but they differ in how
				// LONG they last, which is what this waits to find out.
				//
				// Deliberately only on THIS transition. Reversing a deploy that has not finished
				// (the DEPLOY case below) stays instant, so a move order still gets an immediate
				// response; only a unit that is already deployed and useful holds its ground briefly.
				// Bounded, so it can never deadlock the way retail's own commented-out guards could.
				// GENERALS42_DEPLOYHOLD=<frames> tunes it, 0 restores the retail flap.
				// ⭐ A static siege unit under a DEFEND order never folds at all. It was sent to that
				// spot to hold it; packing up because the guard machine fancied a walk is the whole
				// complaint. Only a direct order gets it moving again -- and a direct order arrives
				// as a new command, which takes it out of the guard state, so this test stops
				// applying on its own. (Being caught mid-fold is the one thing an emplacement must
				// never be; the trade is that an overrun cannon dies deployed, which is correct.)
				if( isStaticSiege() && getStateMachine()->getCurrentStateID() == AI_GUARD )
					break;

				// ⭐ PATROL / ATTACK-MOVE dwell. A siege unit that has stopped, unpacked and fired is
				// 3.3s into a 6.6s round trip; folding the instant its target dies throws that away,
				// and if anything else is in reach it pays the whole 6.6s again to shoot it. So on an
				// order that means "travel AND fight" it stays planted a few seconds after losing a
				// target, engages anything that turns up in that window without moving at all, and
				// only resumes driving once the window closes quietly. This is the same hysteresis as
				// below with a longer number -- no new machinery, and no new state.
				//
				// Deliberately NOT applied to a plain move: "if the user orders it to move, fold and
				// move" (user's words), so an ordinary move order still folds on the next frame.
				static const UnsignedInt s_dwell = getenv("GENERALS42_SIEGE_DWELL")
					? (UnsignedInt)atoi(getenv("GENERALS42_SIEGE_DWELL")) : 150;  // ~5s at 30 logic fps
				static const UnsignedInt s_hold = getenv("GENERALS42_DEPLOYHOLD")
					? (UnsignedInt)atoi(getenv("GENERALS42_DEPLOYHOLD")) : 30;   // ~1s at 30 logic fps
				const UnsignedInt wait = (isStaticSiege() && onFightingTravel) ? s_dwell : s_hold;
				if( m_undeployWantedSince != 0 && now - m_undeployWantedSince < wait )
					break;   // not yet -- give the lap (or the next target) a chance to turn up

				WhichTurretType tur = getWhichTurretForCurWeapon();
				if( tur != TURRET_INVALID )
				{
					if( doTurretsHaveToCenterBeforePacking() )
					{
						//Turrets need to center before we can undeploy.
						setMyState( ALIGNING_TURRETS );
						break;
					}
				}
				//Start undeploying.
				setMyState( UNDEPLOY );
				break;
			}
			case DEPLOY:
				if( m_frameToWaitForDeploy != 0 )
				{
					//Reverse the deploy at it's current frame!
					setMyState( UNDEPLOY, TRUE );
				}
				break;
			case UNDEPLOY:
				break;
			case ALIGNING_TURRETS:
			{
				WhichTurretType tur = getWhichTurretForCurWeapon();
				if( tur != TURRET_INVALID )
				{
					if( isTurretInNaturalPosition( tur ) )
					{
						//Turrets are centers, so now we can undeploy.
						setMyState( UNDEPLOY );
					}
				}
				break;
			}
		}
	}

	switch( m_state )
	{
		case READY_TO_MOVE:
			if( isTryingToMove )
			{
				self->setModelConditionState( MODELCONDITION_MOVING );
			}
			break;

		case READY_TO_ATTACK:
			// Retro42: a deployed unit must not still be driving. Every OTHER state here clears the
			// locomotor goal; this one -- the state it actually fires from -- did not, so a leftover
			// POSITION_ON_PATH goal from the approach kept feeding it along the old path right through
			// the aim and fire window. On a Nuke Cannon (DelayBetweenShots 10000) that window is many
			// seconds, which is the visible "it slides forward while it shoots".
			//
			// The approach state never clears the goal on its way out: onExit deliberately does not
			// destroy the path, and the aim state refuses to clear it too ("or else we will wiggle").
			// Retail had two guards for exactly this -- "If we're deployed, don't move!" in
			// AIInternalMoveToState::update and the same test in AIAttackApproachTargetState::onEnter
			// -- and BOTH are commented out in the shipped source, which is why retail slides too.
			// They were commented out for a good reason: both block the STATE MACHINE, and both can
			// deadlock. A deployed unit is un-deployed only when DeployStyleAIUpdate sees
			// isTryingToMove, which is `isWaitingForPath() || getPath()` -- so it takes a path to get
			// the unit to pack up. The onEnter guard returned STATE_SUCCESS before the approach could
            // request one: no path, so no un-deploy, so the unit can never reach anything outside its
			// current range, forever. The move-state guard held the move open indefinitely waiting for
			// someone else to pack the unit up (note the "units not being able to leave maps" debug
			// hook sitting right above it).
			//
			// This does neither. It touches no state and blocks nothing -- it zeroes a stale goal for
			// one frame, and anything that genuinely wants to move or turn re-sets it in that same
			// frame. Verified: the aim state re-issues its turn-in-place goal every frame while it is
			// still turning, and bench kill counts are unchanged.
			//
			// Safe because this runs BEFORE AIUpdateInterface::update() below, so a real move decision
			// taken this frame still overrides it; only the stale goal dies.
			// GENERALS42_NODEPLOYSTOP=1 restores the retail behaviour.
			//
			// The STALE PATH has to go with it, and that is the bigger half. isTryingToMove above is
			// `isWaitingForPath() || getPath()` -- the mere existence of a Path object, not any actual
			// intention to go anywhere. Since the approach state never destroys its path, the first
			// frame this unit is not in an attack state it takes the `else if (isTryingToMove)` branch
			// and packs up, for a journey it is not making. Measured on a Nuke Cannon defending a spot:
			// 3.3s unpacking, TWO FRAMES ready to attack, 3.3s packing again -- 6.6s of animation for
			// 2 frames of readiness, which is the "folds between every shot" in the play-test.
			// Once we are deployed and ready, where we used to be going is no longer information.
			{
				static const Bool s_deployStop = (getenv("GENERALS42_NODEPLOYSTOP") == nullptr);
				if (s_deployStop)
					setLocomotorGoalNone();
				// ⚠️⚠️ DO NOT destroyPath() here. An earlier cut did, to stop a stale path from making
				// isTryingToMove true forever -- but this runs EVERY FRAME, so it also destroyed the
				// path a genuine MOVE order had just requested, on the very next frame, forever. The
				// unit then ignored move orders completely and only a fresh ATTACK order could unstick
				// it (play-test 2026-07-29). The stale-path problem it was aiming at is handled
				// properly by stayPlanted above; this was redundant as well as harmful.
			}
			break;

		case DEPLOY:
			if( data->m_manualDeployAnimations )
			{
				UnsignedInt totalFrames = getPackTime();
				UnsignedInt framesLeft = m_frameToWaitForDeploy - now;
				Drawable *draw = self->getDrawable();
				if( draw )
				{
					draw->setAnimationFrame( totalFrames - framesLeft );
				}
			}
			getStateMachine()->setTemporaryState( AI_BUSY, UPDATE_SLEEP_NONE );
			setLocomotorGoalNone();
			break;
		case UNDEPLOY:
			if( data->m_manualDeployAnimations )
			{
				UnsignedInt framesLeft = m_frameToWaitForDeploy - now;
				Drawable *draw = self->getDrawable();
				if( draw )
				{
					draw->setAnimationFrame( framesLeft );
				}
			}
			getStateMachine()->setTemporaryState( AI_BUSY, UPDATE_SLEEP_NONE );
			setLocomotorGoalNone();
			break;

		case ALIGNING_TURRETS:
			getStateMachine()->setTemporaryState( AI_BUSY, UPDATE_SLEEP_NONE );
			setLocomotorGoalNone();
			break;
	}

	AIUpdateInterface::update();
	//We can't sleep the deploy AI because any new commands need to be caught and sent
	//into busy state during the update.
	return UPDATE_SLEEP_NONE;

}

//-------------------------------------------------------------------------------------------------
void DeployStyleAIUpdate::setMyState( DeployStateTypes stateID, Bool reverseDeploy )
{
	Object *self = getObject();
	UnsignedInt now = TheGameLogic->getFrame();

	// Retro42 (GENERALS42_DEPLOYLOG=1): every pack/unpack transition. A deploying unit that flaps
	// costs 3.3s each way on a Nuke Cannon, so "how many times did it fold" is the measurement --
	// counting transitions is the only honest way to tell a fix from an impression. Zero cost unset.
	static const Bool s_deployLog = (getenv("GENERALS42_DEPLOYLOG") != nullptr);
	if (s_deployLog && stateID != m_state)
	{
		// Order MUST match enum DeployStateTypes in DeployStyleAIUpdate.h exactly. The first cut had
		// DEPLOY and READY_TO_ATTACK swapped, which mislabelled every trace read from it.
		static const char* s_names[] = { "READY_TO_MOVE", "DEPLOY", "READY_TO_ATTACK", "UNDEPLOY", "ALIGNING_TURRETS" };
		const Int oldS = (Int)m_state, newS = (Int)stateID;
		// The four inputs the decision block actually branches on. Printing the transition alone was
		// not enough to fix this twice over -- the question is always WHICH of these was true.
		fprintf(stderr, "[DEPLOY] f%d id=%d %s %s -> %s pos=(%.1f,%.1f) inRange=%d guardIdle=%d path=%d waitPath=%d attackState=%d\n",
			(Int)now, (Int)self->getID(), self->getTemplate()->getName().str(),
			(oldS >= 0 && oldS < 5) ? s_names[oldS] : "?", (newS >= 0 && newS < 5) ? s_names[newS] : "?",
			self->getPosition()->x, self->getPosition()->y,
			-1, (Int)getStateMachine()->isInGuardIdleState(), (Int)(getPath() != nullptr),
			(Int)isWaitingForPath(), (Int)getStateMachine()->isInAttackState());
	}

	m_state = stateID;
	const DeployStyleAIUpdateModuleData *data = getDeployStyleAIUpdateModuleData();

	switch( stateID )
	{
		case DEPLOY:
		{
			//Tell our object to deploy (so it can continue the same attack later).
			self->clearAndSetModelConditionFlags( MAKE_MODELCONDITION_MASK( MODELCONDITION_PACKING ),
																						 MAKE_MODELCONDITION_MASK( MODELCONDITION_UNPACKING ) );

			if( reverseDeploy )
			{
				//This is a zero to max animation.
				UnsignedInt totalFrames = getUnpackTime();
				UnsignedInt framesLeft = m_frameToWaitForDeploy - now;
				m_frameToWaitForDeploy = now + totalFrames - framesLeft;
				if( data->m_manualDeployAnimations )
				{
					Drawable *draw = self->getDrawable();
					if( draw )
					{
						draw->setAnimationFrame( totalFrames - framesLeft );
					}
				}
			}
			else
			{
				m_frameToWaitForDeploy = getUnpackTime() + now;
			}

			//Play deploy sound
			const ThingTemplate *thing = self->getTemplate();
			const AudioEventRTS* soundToPlayPtr = thing->getPerUnitSound( "Deploy" );
			if( soundToPlayPtr )
			{
				AudioEventRTS soundToPlay = *soundToPlayPtr;
				soundToPlay.setObjectID( self->getID() );
				TheAudio->addAudioEvent( &soundToPlay );
			}

			break;
		}
		case UNDEPLOY:
		{
			//This status will tell the approach AI state to succeed automatically. This prevents
			//twitching on deploy. Make sure we clear it now so when it goes into that state, it'll
			//actually move.
			self->clearStatus( MAKE_OBJECT_STATUS_MASK( OBJECT_STATUS_DEPLOYED ) );

			//Tell our object to pack up (so it can continue the same move later).
			self->clearAndSetModelConditionFlags( MAKE_MODELCONDITION_MASK2( MODELCONDITION_UNPACKING, MODELCONDITION_DEPLOYED ),
																						 MAKE_MODELCONDITION_MASK( MODELCONDITION_PACKING ) );

			if( reverseDeploy )
			{
				//This is a max to zero animation.
				UnsignedInt totalFrames = getUnpackTime();
				UnsignedInt framesLeft = m_frameToWaitForDeploy - now;
				m_frameToWaitForDeploy = now + totalFrames - framesLeft;
				if( data->m_manualDeployAnimations )
				{
					Drawable *draw = self->getDrawable();
					if( draw )
					{
						draw->setAnimationFrame( framesLeft );
					}
				}
			}
			else
			{
				m_frameToWaitForDeploy = getPackTime() + now;
			}

			if( doTurretsFunctionOnlyWhenDeployed() )
			{
				WhichTurretType tur = getWhichTurretForCurWeapon();
				if( tur != TURRET_INVALID )
				{
					setTurretEnabled( tur, false );
				}
			}

			//Play undeploy sound
			const ThingTemplate *thing = self->getTemplate();
			const AudioEventRTS* soundToPlayPtr = thing->getPerUnitSound( "Undeploy" );
			if( soundToPlayPtr )
			{
				AudioEventRTS soundToPlay = *soundToPlayPtr;
				soundToPlay.setObjectID( self->getID() );
				TheAudio->addAudioEvent( &soundToPlay );
			}

			break;
		}
		case READY_TO_MOVE:
		{
			m_frameToWaitForDeploy = 0;

			self->clearModelConditionFlags( MAKE_MODELCONDITION_MASK( MODELCONDITION_PACKING ) );
			break;
		}
		case READY_TO_ATTACK:
		{
			//This status will tell the approach AI state to succeed automatically. This prevents
			//twitching on deploy.
			self->setStatus( MAKE_OBJECT_STATUS_MASK( OBJECT_STATUS_DEPLOYED ) );

			m_frameToWaitForDeploy = 0;

			self->clearAndSetModelConditionFlags( MAKE_MODELCONDITION_MASK( MODELCONDITION_UNPACKING ),
																						 MAKE_MODELCONDITION_MASK( MODELCONDITION_DEPLOYED) );

			if( doTurretsFunctionOnlyWhenDeployed() )
			{
				WhichTurretType tur = getWhichTurretForCurWeapon();
				if( tur != TURRET_INVALID )
				{
					setTurretEnabled( tur, true );
				}
			}

			break;
		}
		case ALIGNING_TURRETS:
		{
			m_frameToWaitForDeploy = 0;
			WhichTurretType tur = getWhichTurretForCurWeapon();
			if( tur != TURRET_INVALID )
			{
				recenterTurret( tur );
			}
			break;
		}
	}

}

// ------------------------------------------------------------------------------------------------
/** CRC */
// ------------------------------------------------------------------------------------------------
void DeployStyleAIUpdate::crc( Xfer *xfer )
{
	// extend base class
	AIUpdateInterface::crc(xfer);
}

// ------------------------------------------------------------------------------------------------
/** Xfer method
	* Version Info:
	* 1: Initial version
	* 2: Added support for attack move
	* 3: Added improved support for guard, and support for hunt AI
 **/
// ------------------------------------------------------------------------------------------------
void DeployStyleAIUpdate::xfer( Xfer *xfer )
{
  // version
  XferVersion currentVersion = 5;
  XferVersion version = currentVersion;
  xfer->xferVersion( &version, currentVersion );

 // extend base class
	AIUpdateInterface::xfer(xfer);

	if( version >= 4 )
	{
		xfer->xferUser(&m_state, sizeof(m_state));
		xfer->xferUnsignedInt(&m_frameToWaitForDeploy);
	}
	// Retro42 undeploy hysteresis. Sim state -> it goes IN the xfer, not in a side block, so it
	// stays inside the CRC. Version bumped 4 -> 5; older saves just start the timer clear.
	if( version >= 5 )
	{
		xfer->xferUnsignedInt(&m_undeployWantedSince);
	}
	else if( xfer->getXferMode() == XFER_LOAD )
	{
		m_undeployWantedSince = 0;
	}
	else if( xfer->getXferMode() == XFER_LOAD )
	{
		//Good riddance!!!
		Bool obsoleteBool;
		UnsignedInt obsoleteUnsignedInt;
		ObjectID obsoleteObjectID;
		Coord3D obsoleteCoord3D;
   	AICommandParmsStorage	obsoleteAICommandParmsStorage;

		xfer->xferBool( &obsoleteBool );
		xfer->xferUnsignedInt( &obsoleteUnsignedInt );
		xfer->xferUser(&m_state, sizeof(m_state));

		if( version >= 2 )
		{
			xfer->xferObjectID( &obsoleteObjectID );
			xfer->xferObjectID( &obsoleteObjectID );
			xfer->xferCoord3D( &obsoleteCoord3D );
			xfer->xferBool( &obsoleteBool );
			xfer->xferBool( &obsoleteBool );
			xfer->xferBool( &obsoleteBool );
		}
		if( version >= 3 )
		{
			xfer->xferBool( &obsoleteBool );
			xfer->xferBool( &obsoleteBool );
		}

		obsoleteAICommandParmsStorage.doXfer( xfer );

		if( version < 2 )
		{
			obsoleteAICommandParmsStorage.doXfer(xfer);
		}

		//Initialize unit to able to move.
		m_state = READY_TO_MOVE;
	}

}

// ------------------------------------------------------------------------------------------------
/** Load post process */
// ------------------------------------------------------------------------------------------------
void DeployStyleAIUpdate::loadPostProcess()
{
 // extend base class
	AIUpdateInterface::loadPostProcess();
}

