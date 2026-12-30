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

// AIUpdate.h //
// AI interface
// Author: Michael S. Booth, 2001-2002

#pragma once

#include "GameLogic/Module/UpdateModule.h"
#include "GameLogic/AI.h"
#include "GameLogic/AIStateMachine.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/LocomotorSet.h"
#include "GameLogic/UnitStance.h"

class AIGroup;
class AIStateMachine;
class AttackPriorityInfo;
class DamageInfo;
class DozerAIInterface;
class Object;
class Path;
class PathfindServicesInterface;
class PathNode;
class PhysicsBehavior;
#ifdef ALLOW_SURRENDER
class POWTruckAIUpdateInterface;
#endif
class SupplyTruckAIInterface;
class TurretAI;
class TurretAIData;
class Waypoint;
class WorkerAIInterface;
class HackInternetAIInterface;
class AssaultTransportAIInterface;
class JetAIUpdate;

enum AIStateType CPP_11(: Int);
enum HordeActionType CPP_11(: Int);
enum ObjectID CPP_11(: Int);


//-------------------------------------------------------------------------------------------------
const Real FAST_AS_POSSIBLE = 999999.0f;

//-------------------------------------------------------------------------------------------------
//
// Note: these values are saved in save files, so you MUST NOT REMOVE OR CHANGE
// existing values!
//
enum LocomotorSetType CPP_11(: Int)
{
	LOCOMOTORSET_INVALID = -1,

	LOCOMOTORSET_NORMAL = 0,
	LOCOMOTORSET_NORMAL_UPGRADED,
	LOCOMOTORSET_FREEFALL,
	LOCOMOTORSET_WANDER,
	LOCOMOTORSET_PANIC,
	LOCOMOTORSET_TAXIING,			// set used for normally-airborne items while taxiing on ground
	LOCOMOTORSET_SUPERSONIC,	// set used for high-speed attacks
	LOCOMOTORSET_SLUGGISH,		// set used for abnormally slow (but not damaged) speeds

	LOCOMOTORSET_COUNT
};

//-------------------------------------------------------------------------------------------------
enum GuardTargetType CPP_11(: Int)
{
	GUARDTARGET_LOCATION,	// Guard a coord3d
	GUARDTARGET_OBJECT,		// Guard an object
	GUARDTARGET_AREA,			// Guard a Polygon trigger
	GUARDTARGET_NONE				// Currently not guarding
};

#ifdef DEFINE_LOCOMOTORSET_NAMES
static const char *const TheLocomotorSetNames[] =
{
	"SET_NORMAL",
	"SET_NORMAL_UPGRADED",
	"SET_FREEFALL",
	"SET_WANDER",
	"SET_PANIC",
	"SET_TAXIING",
	"SET_SUPERSONIC",
	"SET_SLUGGISH",

	nullptr
};
static_assert(ARRAY_SIZE(TheLocomotorSetNames) == LOCOMOTORSET_COUNT + 1, "Incorrect array size");
#endif

enum AutoAcquireStates CPP_11(: Int)
{
	AAS_Idle											= 0x01,
	AAS_Idle_Stealthed						= 0x02,
	AAS_Idle_No										= 0x04,
	AAS_Idle_Not_While_Attacking	= 0x08,
	AAS_Idle_Attack_Buildings			= 0x10,
};

#ifdef DEFINE_AUTOACQUIRE_NAMES
static const char *const TheAutoAcquireEnemiesNames[] =
{
	"YES",
	"STEALTHED",
	"NO",
	"NOTWHILEATTACKING",
	"ATTACK_BUILDINGS",

	nullptr
};
#endif


//-------------------------------------------------------------------------------------------------
enum MoodMatrixParameters CPP_11(: Int)
{
	// Controller_Player and Controller_AI are mutually exclusive
	MM_Controller_Player		= 0x00000001,
	MM_Controller_AI				= 0x00000002,
	MM_Controller_Bitmask		= (MM_Controller_Player | MM_Controller_AI),

	// UnitTypes are mutually exclusive, ie: you cannot be turreted and air at the same time (we do
	// not make such a distinction, so air takes precedence over turretedness)
	MM_UnitType_NonTurreted = 0x00000010,
	MM_UnitType_Turreted		= 0x00000020,
	MM_UnitType_Air					= 0x00000040,
	MM_UnitType_Bitmask			= (MM_UnitType_NonTurreted | MM_UnitType_Turreted | MM_UnitType_Air),

	// A unit can be in only one mood at a time.
	MM_Mood_Sleep						= 0x00000100,
	MM_Mood_Passive					= 0x00000200,
	MM_Mood_Normal					= 0x00000400,
	MM_Mood_Alert						= 0x00000800,
	MM_Mood_Aggressive			= 0x00001000,
	MM_Mood_Bitmask					= (MM_Mood_Sleep | MM_Mood_Passive | MM_Mood_Normal | MM_Mood_Alert | MM_Mood_Aggressive)
};

//-------------------------------------------------------------------------------------------------
enum MoodMatrixAction CPP_11(: Int)
{
	MM_Action_Idle,
	MM_Action_Move,
	MM_Action_Attack,
	MM_Action_AttackMove
};

//-------------------------------------------------------------------------------------------------
enum MoodActionAdjustment CPP_11(: Int)
{
	MAA_Action_Ok										= 0x00000001,
	MAA_Action_To_Idle							= 0x00000002,
	MAA_Action_To_AttackMove				= 0x00000004,
	MAA_Action_To_Bitmask						= (MAA_Action_Ok | MAA_Action_To_Idle | MAA_Action_To_AttackMove),

	MAA_Affect_Range_IgnoreAll			= 0x00000010,
	MAA_Affect_Range_WaitForAttack	= 0x00000020,
	// Normal doesn't affect ranges.
	MAA_Affect_Range_Alert					= 0x00000040,
	MAA_Affect_Range_Aggressive			= 0x00000080,
	MAA_Affect_Range_Bitmask				= (MAA_Affect_Range_IgnoreAll | MAA_Affect_Range_WaitForAttack | MAA_Affect_Range_Alert | MAA_Affect_Range_Aggressive)
};

//-------------------------------------------------------------------------------------------------
typedef std::vector< const LocomotorTemplate* > LocomotorTemplateVector;
typedef std::map< LocomotorSetType, LocomotorTemplateVector, std::less<LocomotorSetType>/**/> LocomotorTemplateMap;

//-------------------------------------------------------------------------------------------------
class AIUpdateModuleData : public UpdateModuleData
{
public:
	LocomotorTemplateMap	m_locomotorTemplates;					///< locomotors for object
	const TurretAIData*		m_turretData[MAX_TURRETS];
	UnsignedInt						m_moodAttackCheckRate;				///< how frequently we should recheck for enemies due to moods, when idle
  Bool        m_forbidPlayerCommands;     ///< Should isAllowedToRespondToAiCommands() filter out commands from the player, thus making it ai-controllable only?
  Bool        m_turretsLinked;						///< Turrets are linked together and attack together.
	UnsignedInt						m_autoAcquireEnemiesWhenIdle;
#ifdef ALLOW_SURRENDER
 	UnsignedInt						m_surrenderDuration;					///< when we surrender, how long we stay surrendered.
#endif


  AIUpdateModuleData();
	virtual ~AIUpdateModuleData() override;

	virtual Bool isAiModuleData() const override { return true; }

	const LocomotorTemplateVector* findLocomotorTemplateVector(LocomotorSetType t) const;
	static void buildFieldParse(MultiIniFieldParse& p);
	static void parseLocomotorSet( INI* ini, void *instance, void *store, const void* /*userData*/ );

private:
	static void parseTurret( INI* ini, void *instance, void *store, const void* /*userData*/ );


};

//-------------------------------------------------------------------------------------------------
enum AIFreeToExitType CPP_11(: Int) // Note - written out in save/load xfer, don't change these numbers.  jba.
{
	FREE_TO_EXIT=0,
	NOT_FREE_TO_EXIT=1,
	WAIT_TO_EXIT=2
};

//-------------------------------------------------------------------------------------------------
/**
 * The AIUpdateInterface module contains the interface to the AI system,
 * and performs the actual AI behaviors.
 */
class AIUpdateInterface : public UpdateModule, public AICommandInterface
{

	MEMORY_POOL_GLUE_WITH_USERLOOKUP_CREATE( AIUpdateInterface, "AIUpdateInterface" )
	MAKE_STANDARD_MODULE_MACRO_WITH_MODULE_DATA( AIUpdateInterface, AIUpdateModuleData )

protected:

	// yes, protected, NOT public.
	virtual void privateMoveToPosition( const Coord3D *pos, CommandSourceType cmdSource );			///< move to given position(s) tightening the formation.
	virtual void privateMoveToObject( Object *obj, CommandSourceType cmdSource );			///< move to given object
	virtual void privateMoveToAndEvacuate( const Coord3D *pos, CommandSourceType cmdSource );			///< move to given position(s)
	virtual void privateMoveToAndEvacuateAndExit( const Coord3D *pos, CommandSourceType cmdSource );			///< move to given position & unload transport.
	virtual void privateIdle(CommandSourceType cmdSource);						///< Enter idle state.
	virtual void privateTightenToPosition( const Coord3D *pos, CommandSourceType cmdSource );			///< move to given position(s) tightening the formation.
	virtual void privateFollowWaypointPath( const Waypoint *way, CommandSourceType cmdSource );///< start following the path from the given point
	virtual void privateFollowWaypointPathAsTeam( const Waypoint *way, CommandSourceType cmdSource );///< start following the path from the given point
	virtual void privateFollowWaypointPathExact( const Waypoint *way, CommandSourceType cmdSource );///< start following the path from the given point
	virtual void privateFollowWaypointPathAsTeamExact( const Waypoint *way, CommandSourceType cmdSource );///< start following the path from the given point
	virtual void privateFollowPath( std::vector<Coord3D>* path, Object *ignoreObject, CommandSourceType cmdSource, Bool exitProduction );///< follow the path defined by the given array of points
	virtual void privateFollowPathAppend( const Coord3D *pos, CommandSourceType cmdSource );
	virtual void privateAttackObject( Object *victim, Int maxShotsToFire, CommandSourceType cmdSource );					///< attack given object
	virtual void privateForceAttackObject( Object *victim, Int maxShotsToFire, CommandSourceType cmdSource );					///< attack given object
	virtual void privateGuardRetaliate( Object *victim, const Coord3D *pos, Int maxShotsToFire, CommandSourceType cmdSource );				///< retaliate and attack attacker -- but with guard restrictions
	virtual void privateAttackTeam( const Team *team, Int maxShotsToFire, CommandSourceType cmdSource );							///< attack the given team
	virtual void privateAttackPosition( const Coord3D *pos, Int maxShotsToFire, CommandSourceType cmdSource );						///< attack given spot
	virtual void privateAttackMoveToPosition( const Coord3D *pos, Int maxShotsToFire, CommandSourceType cmdSource );			///< attack move to the given location
	virtual void privateAttackFollowPath( std::vector<Coord3D>* path, Bool loop, CommandSourceType cmdSource );			///< Retro42 patrol: attack-follow a (looping) point path
	virtual void privateAttackFollowWaypointPath( const Waypoint *way, Int maxShotsToFire, Bool asTeam, CommandSourceType cmdSource );			///< attack move along the following waypoint path, potentially as a team
	virtual void privateHunt( CommandSourceType cmdSource );														///< begin "seek and destroy"
	virtual void privateRepair( Object *obj, CommandSourceType cmdSource );						///< repair the given object
#ifdef ALLOW_SURRENDER
	virtual void privatePickUpPrisoner( Object *prisoner, CommandSourceType cmdSource );			///< pick up prisoner
	virtual void privateReturnPrisoners( Object *prison, CommandSourceType cmdSource );			///< return picked up prisoners to the 'prison'
#endif
	virtual void privateResumeConstruction( Object *obj, CommandSourceType cmdSource );	///< resume construction of object
	virtual void privateGetHealed( Object *healDepot, CommandSourceType cmdSource );		///< get healed at heal depot
	virtual void privateGetRepaired( Object *repairDepot, CommandSourceType cmdSource );///< get repaired at repair depot
	virtual void privateEnter( Object *obj, CommandSourceType cmdSource );							///< enter the given object
	virtual void privateDock( Object *obj, CommandSourceType cmdSource );							///< get near given object and wait for enter clearance
	virtual void privateExit( Object *objectToExit, CommandSourceType cmdSource );			///< get out of this Object
	virtual void privateExitInstantly( Object *objectToExit, CommandSourceType cmdSource );			///< get out of this Object this frame
	virtual void privateEvacuate( Int exposeStealthUnits, CommandSourceType cmdSource );												///< empty its contents
	virtual void privateEvacuateInstantly( Int exposeStealthUnits, CommandSourceType cmdSource );												///< empty its contents this frame
	virtual void privateExecuteRailedTransport( CommandSourceType cmdSource );					///< execute next leg in railed transport sequence
	virtual void privateGoProne( const DamageInfo *damageInfo, CommandSourceType cmdSource );												///< life altering state change, if this AI can do it
	virtual void privateGuardTunnelNetwork( GuardMode guardMode, CommandSourceType cmdSource );			///< guard the given spot
	virtual void privateGuardPosition( const Coord3D *pos, GuardMode guardMode, CommandSourceType cmdSource );			///< guard the given spot
	virtual void privateGuardObject( Object *objectToGuard, GuardMode guardMode, CommandSourceType cmdSource );		///< guard the given object
	virtual void privateGuardArea( const PolygonTrigger *areaToGuard, GuardMode guardMode, CommandSourceType cmdSource );	///< guard the given area
	virtual void privateAttackArea( const PolygonTrigger *areaToGuard, CommandSourceType cmdSource );	///< guard the given area
	virtual void privateHackInternet( CommandSourceType cmdSource );	///< Hack money from the heavens (free money)
	virtual void privateFaceObject( Object *target, CommandSourceType cmdSource );
	virtual void privateFacePosition( const Coord3D *pos, CommandSourceType cmdSource );
	virtual void privateRappelInto( Object *target, const Coord3D& pos, CommandSourceType cmdSource );
	virtual void privateCombatDrop( Object *target, const Coord3D& pos, CommandSourceType cmdSource );
	virtual void privateCommandButton( const CommandButton *commandButton, CommandSourceType cmdSource );
	virtual void privateCommandButtonPosition( const CommandButton *commandButton, const Coord3D *pos, CommandSourceType cmdSource );
	virtual void privateCommandButtonObject( const CommandButton *commandButton, Object *obj, CommandSourceType cmdSource );
	virtual void privateWander( const Waypoint *way, CommandSourceType cmdSource );	///< Wander around the waypoint path.
	virtual void privateWanderInPlace( CommandSourceType cmdSource );	///< Wander around the current position.
	virtual void privatePanic( const Waypoint *way, CommandSourceType cmdSource );	///< Run screaming down the waypoint path.
	virtual void privateBusy( CommandSourceType cmdSource );	///< Transition to the busy state
	void privateMoveAlongChannel( UnsignedInt channelID, const Coord3D *goal, CommandSourceType cmdSource );	///< Drive as a member of a group order.
	virtual void privateMoveAwayFromUnit( Object *unit, CommandSourceType cmdSource );	///< Move out of the way of a unit.


public:
	AIUpdateInterface( Thing *thing, const ModuleData* moduleData );
	// virtual destructor prototype provided by memory pool declaration

	virtual AIUpdateInterface* getAIUpdateInterface() override { return this; }

	// Disabled conditions to process (AI will still process held status)
	virtual DisabledMaskType getDisabledTypesToProcess() const override { return MAKE_DISABLED_MASK( DISABLED_HELD ); }

	// Some very specific, complex behaviors are used by more than one AIUpdate.  Here are their interfaces.
	virtual DozerAIInterface* getDozerAIInterface() {return nullptr;}
	virtual SupplyTruckAIInterface* getSupplyTruckAIInterface() {return nullptr;}
	virtual const DozerAIInterface* getDozerAIInterface() const {return nullptr;}
	virtual const SupplyTruckAIInterface* getSupplyTruckAIInterface() const {return nullptr;}
#ifdef ALLOW_SURRENDER
	virtual POWTruckAIUpdateInterface *getPOWTruckAIUpdateInterface() { return nullptr; }
#endif
	virtual WorkerAIInterface* getWorkerAIInterface() { return nullptr; }
	virtual const WorkerAIInterface* getWorkerAIInterface() const { return nullptr; }
	virtual HackInternetAIInterface* getHackInternetAIInterface() { return nullptr; }
	virtual const HackInternetAIInterface* getHackInternetAIInterface() const { return nullptr; }
	virtual AssaultTransportAIInterface* getAssaultTransportAIInterface() { return nullptr; }
	virtual const AssaultTransportAIInterface* getAssaultTransportAIInterface() const { return nullptr; }
	virtual JetAIUpdate* getJetAIUpdate() { return nullptr; }
	virtual const JetAIUpdate* getJetAIUpdate() const { return nullptr; }

#ifdef ALLOW_SURRENDER
	void setSurrendered( const Object *objWeSurrenderedTo, Bool surrendered );
	inline Bool isSurrendered() const { return m_surrenderedFramesLeft > 0; }
	inline Int getSurrenderedPlayerIndex() const { return m_surrenderedPlayerIndex; }
#endif

	virtual void joinTeam();			///< This unit just got added to a team & needs to catch up.

	Bool areTurretsLinked() const { return getAIUpdateModuleData()->m_turretsLinked; }

	// this is present solely for some transports to override, so that they can land before
	// allowing people to exit...
	virtual AIFreeToExitType getAiFreeToExit(const Object* exiter) const { return FREE_TO_EXIT; }

	// this is present solely to allow some special-case things to override, like landed choppers.
	virtual Bool isAllowedToAdjustDestination() const { return true; }
	virtual Bool isAllowedToMoveAwayFromUnit() const { return true; }
	// this is used for Chinooks, so the pathfinder doesn't make 'em avoid 'em... for combat drops!
	virtual ObjectID getBuildingToNotPathAround() const { return INVALID_ID; }

	// AI Interface implementation -----------------------------------------------------------------------
	// Retro42: is this a STATIC SIEGE emplacement -- a unit that must deploy to fire, has a real
	// minimum range, and outranges its own eyes? Such a unit never moves on its own initiative, so
	// every "how far will it come to you" number in the AI is meaningless for it and the guard band
	// collapses to "what can I shoot from where I am planted". False for everything by default;
	// DeployStyleAIUpdate answers it, and gates on reach so the Sentry Drone (same module, a scout)
	// is not turned into a bunker.
	virtual Bool isStaticSiege() const { return false; }

	virtual Bool isIdle() const;
	virtual Bool isAttacking() const;
	virtual Bool isClearingMines() const;
	virtual Bool isTaxiingToParking() const { return FALSE; } //only applies to jets interacting with runways.

	//Definition of busy -- when explicitly in the busy state. Moving or attacking is not considered busy!
	virtual Bool isBusy() const;

	virtual void onObjectCreated() override;
	virtual void doQuickExit( std::vector<Coord3D>* path );			///< get out of this Object

	virtual void aiDoCommand(const AICommandParms* parms) override;

	virtual const Coord3D *getGuardLocation() const { return &m_locationToGuard;	}
	virtual ObjectID getGuardObject() const { return m_objectToGuard; }
	virtual const PolygonTrigger *getAreaToGuard() const { return m_areaToGuard; }
	virtual GuardTargetType getGuardTargetType() const { return m_guardTargetType[1]; }
	virtual void clearGuardTargetType() { m_guardTargetType[1] = m_guardTargetType[0]; m_guardTargetType[0] = GUARDTARGET_NONE; }
	virtual GuardMode getGuardMode() const { return m_guardMode; }

	virtual Object* construct( const ThingTemplate *what,
														 const Coord3D *pos, Real angle,
														 Player *owningPlayer,
														 Bool isRebuild ) { return nullptr; }///< construct a building


	void ignoreObstacle( const Object *obj );			///< tell the pathfinder to ignore the given object as an obstacle
	void ignoreObstacleID( ObjectID id );			///< tell the pathfinder to ignore the given object as an obstacle

	AIStateType getAIStateType() const;							///< What general state is the AIState Machine in?

	AsciiString getCurrentStateName() const { return m_stateMachine->getCurrentStateName(); }

	virtual Object* getEnterTarget();					///< if we are trying to enter something (see enter() above), what is the thing in question? (or null)

	/**
		This exists solely to be overridden by children... the idea is that when a unit is targeted by someone else, it
		asks for an offset to add to its targeting position... if this returns true, the offset should be added to the
		true target pos. This is primarily for the Aurora Bomber, which uses this technique to make itself "unhittable"
		when in Supersonic Attack Mode -- things still target it, they just aim "behind" it!
	*/
	virtual Bool getSneakyTargetingOffset(Coord3D* offset) const { return false; }

	/**
		Exists solely to be overridden by JetAIUpdate...
	*/
	virtual void addTargeter(ObjectID id, Bool add) { return; }
	virtual Bool isTemporarilyPreventingAimSuccess() const { return false; }


	void setPriorWaypointID( UnsignedInt id )   { m_priorWaypointID = id; };
	void setCurrentWaypointID( UnsignedInt id ) { m_currentWaypointID = id; };

	// Group ----------------------------------------------------------------------------------------------
	// these three methods allow a group leader's path to be communicated to the other group members

	AIGroup *getGroup();

	// Retro42 group movement: this unit moves along TheAI's move channel channelID (0 = none).
	void aiMoveAlongChannel( UnsignedInt channelID, const Coord3D *goal, CommandSourceType cmdSource, Real initialT = 0.0f, Bool hasInitialT = FALSE );
	Bool getChannelPreset() const { return m_channelPreset; }
	void setChannelPreset( Bool b ) { m_channelPreset = b; }
	UnsignedInt getChannelID() const { return m_channelID; }
	void setChannelID( UnsignedInt id ) { m_channelID = id; }
	Int getChannelIndex() const { return m_channelIndex; }
	void setChannelIndex( Int i ) { m_channelIndex = i; }
	Real getChannelTarget() const { return m_channelTarget; }
	Real getChannelFrac() const { return m_channelFrac; }
	Int  getChannelRow() const { return m_channelRow; }
	void setChannelRow( Int r ) { m_channelRow = r; }
	Real getChannelStartS() const { return m_channelStartS; }
	void setChannelStartS( Real s ) { m_channelStartS = s; }
	void setChannelFrac( Real f ) { m_channelFrac = f; }
	void setChannelTarget( Real t ) { m_channelTarget = t; }
	Bool getChannelContact() const { return m_channelContact; }
	void setChannelContact( Bool b ) { m_channelContact = b; }
	Bool getChannelContactOutsider() const { return m_channelContactOutsider; }
	Bool getChannelHeldBeforeGround() const { return m_channelHeldBeforeGround; }
	void setChannelHeldBeforeGround( Bool b ) { m_channelHeldBeforeGround = b; }
	Bool getChannelCrossingGround() const { return m_channelCrossingGround; }
	void setChannelCrossingGround( Bool b ) { m_channelCrossingGround = b; }
	Bool isPassingOrderUnit( const Object *viewer ) const;   ///< on another order's route and going to move on (see AIChannelMove.cpp)
	Real getChannelContactSpeed() const { return m_channelContactSpeed; }
	Real getChannelVcmd() const { return m_channelVcmd; }
	Int  getChannelVcmdDir() const { return m_channelVcmdDir; }
	void setChannelVcmdDir( Int d ) { m_channelVcmdDir = d; }
	void setChannelVcmd( Real v ) { m_channelVcmd = v; }
	Real getChannelAim() const { return m_channelAim; }
	void setChannelAim( Real a ) { m_channelAim = a; }
	void setChannelContactOutsider( Bool b ) { m_channelContactOutsider = b; }
	Int  getChannelPoint() const { return m_channelPoint; }
	void setChannelPoint( Int i ) { m_channelPoint = i; }
	Bool getChannelRejoin() const { return m_channelRejoin; }
	void setChannelRejoin( Bool b ) { m_channelRejoin = b; }
	Bool getChannelOwnPath() const { return m_channelOwnPath; }
	Bool friend_carriesOutChannelOrder() const;		///< Retro42 channel move: the unit has not finished the group order whose id it has
	UnsignedInt getChannelAsideFor() const { return m_channelAsideFor; }	///< the group order whose way this unit was told to leave (0: none)
	void setChannelAsideFor( UnsignedInt id ) { m_channelAsideFor = id; }
	void friend_channelOwnMove( const Coord3D *pos, CommandSourceType cmdSource, Bool rejoin );	///< a move the unit's order gives it: back to its route, or on its own path to its place
	void friend_channelActivityDropped();	///< the unit's current activity is dropped (a new command)
	UnsignedInt getChannelStopped() const { return m_channelStopped; }
	void setChannelStopped( UnsignedInt f ) { m_channelStopped = f; }
	Bool isPathLostToMakingWay() const { return m_pathLostToMakingWay; }	///< it made way for another unit since its last path search, and has no path now for that reason
	void setPathLostToMakingWay( Bool b ) { m_pathLostToMakingWay = b; }
	UnsignedInt getChannelHeldUp() const { return m_channelHeldUp; }
	void setChannelHeldUp( UnsignedInt f ) { m_channelHeldUp = f; }
	UnsignedInt getChannelLaneFrame() const { return m_channelLaneFrame; }
	void setChannelLaneFrame( UnsignedInt f ) { m_channelLaneFrame = f; }
	Real getChannelS() const { return m_channelS; }       ///< this unit's own projection, published for its neighbours
	Real getChannelT() const { return m_channelT; }
	void setChannelCoord( Real s, Real t ) { m_channelS = s; m_channelT = t; }
	Real getChannelSteerT() const { return m_channelSteerT; }   ///< the offset across the route this unit is steering to this frame, published for its neighbours
	void setChannelSteerT( Real t ) { m_channelSteerT = t; }
	Int  getChannelHeldDepth() const { return m_channelHeldDepth; }   ///< this unit's place in a live line: 1 when it is driven, more = links behind the driven head; 0 when it stands behind nothing that will move on
	void setChannelHeldDepth( Int n ) { m_channelHeldDepth = n; }
	static constexpr Real CHANNEL_NO_STEER = 1.0e9f;   ///< getChannelSteerT: no offset published
	Bool getChannelBypass( Coord3D *spot ) const { if (m_channelBypass) { spot->x = m_channelBypassX; spot->y = m_channelBypassY; } return m_channelBypass; }   ///< the place beyond an obstacle this unit is driving to on its own side of it
	void setChannelBypass( Bool on, Real x = 0.0f, Real y = 0.0f, Real s = 0.0f ) { m_channelBypass = on; m_channelBypassX = x; m_channelBypassY = y; m_channelBypassS = s; m_channelSideMove = FALSE; }
	Real getChannelBypassS() const { return m_channelBypassS; }   ///< where along the route that place lies
	Bool getChannelSideMove() const { return m_channelBypass && m_channelSideMove; }   ///< the place it is driving to is one abreast of it (a waiting row closing up)
	void setChannelSideMove( Bool on ) { m_channelSideMove = on; }

	// it's VERY RARE you want to call this function; you should normally use Object::isEffectivelyDead()
	// instead. the exception would be for things that need to know whether to call markIsDead or not.
	Bool isAiInDeadState() const { return m_isAiDead; }				///< return true if we are dead
	void markAsDead();

	Bool isRecruitable() const {return m_isRecruitable;}
	void setIsRecruitable(Bool isRecruitable) {m_isRecruitable = isRecruitable;}

	Real getDesiredSpeed() const { return m_desiredSpeed; }
	void setDesiredSpeed( Real speed ) { m_desiredSpeed = speed; }	///< how fast we want to go

	// these are virtual because subclasses might need to override them. (srj)
	virtual void setLocomotorGoalPositionOnPath();
	virtual void setLocomotorGoalPositionExplicit(const Coord3D& newPos);
	void setLocomotorGoalPositionCruise(const Coord3D& newPos, Real distRemaining, PathfindLayerEnum layer);   ///< Retro42 channel move
	virtual void setLocomotorGoalOrientation(Real angle);
	virtual void setLocomotorGoalNone();
	// Retro42: lets guardSettleFacing clear ONLY a leftover facing goal (isMoving() reports TRUE for
	// any non-NONE goal, so a stale ANGLE goal makes an idle guard read as "moving" forever).
	Bool isLocomotorGoalAngle() const { return m_locomotorGoalType == ANGLE; }
	virtual Bool isDoingGroundMovement() const;  ///< True if moving along ground.

	Bool isValidLocomotorPosition(const Coord3D* pos) const;
	Bool isAircraftThatAdjustsDestination() const;  ///< True if is aircraft that doesn't stack destinations (missles for example do stack destinations.)
	Real getCurLocomotorSpeed() const;
	Real getLocomotorDistanceToGoal();
	const Locomotor *getCurLocomotor() const {return m_curLocomotor;}
	Locomotor *getCurLocomotor() { return m_curLocomotor; }
	LocomotorSetType getCurLocomotorSetType() const { return m_curLocomotorSet; }
	Bool hasLocomotorForSurface(LocomotorSurfaceType surfaceType);

	// turret stuff.
	WhichTurretType getWhichTurretForWeaponSlot(WeaponSlotType wslot, Real* turretAngle, Real* turretPitch = nullptr) const;
	WhichTurretType getWhichTurretForCurWeapon() const;
	/**
		return true iff the weapon is on a turret, that turret is trying to aim at the victim,
		BUT is not yet pointing in the right dir.
	*/
	Bool isWeaponSlotOnTurretAndAimingAtTarget(WeaponSlotType wslot, const Object* victim) const;
	Bool getTurretRotAndPitch(WhichTurretType tur, Real* turretAngle, Real* turretPitch) const;
	Real getTurretTurnRate(WhichTurretType tur) const;
	void setTurretTargetObject(WhichTurretType tur, Object* o, Bool isForceAttacking = FALSE);
	Object *getTurretTargetObject( WhichTurretType tur, Bool clearDeadTargets = TRUE );
	void setTurretTargetPosition(WhichTurretType tur, const Coord3D* pos);
	void setTurretEnabled(WhichTurretType tur, Bool enabled);
	void recenterTurret(WhichTurretType tur);
	Bool isTurretEnabled( WhichTurretType tur ) const;
	Bool isTurretInNaturalPosition(WhichTurretType tur) const;

	// "Planning Mode" -----------------------------------------------------------------------------------
	Bool queueWaypoint( const Coord3D *pos );				///< add waypoint to end of move list. return true if success, false if queue was full and those the waypoint not added
	void clearWaypointQueue();								///< reset the waypoint queue to empty
	void executeWaypointQueue();							///< start moving along queued waypoints

	// Pathfinding ---------------------------------------------------------------------------------------
private:
	Bool computePath( PathfindServicesInterface *pathfinder, Coord3D *destination );	///< computes path to destination, returns false if no path
	Bool computeAttackPath(PathfindServicesInterface *pathfinder,  const Object *victim, const Coord3D* victimPos );	///< computes path to attack the current target, returns false if no path
#ifdef ALLOW_SURRENDER
	void doSurrenderUpdateStuff();
#endif

public:
	void doPathfind( PathfindServicesInterface *pathfinder );
	void requestPath( Coord3D *destination, Bool isGoalDestination );	///< Queues a request to pathfind to destination.
	void requestAttackPath( ObjectID victimID, const Coord3D* victimPos );	///< computes path to attack the current target, returns false if no path
	void requestApproachPath( Coord3D *destination );	///< computes path to attack the current target, returns false if no path
	void requestSafePath( ObjectID repulsor1 );	///< computes path to attack the current target, returns false if no path

	Bool isWaitingForPath() const {return m_waitingForPath;}
	Bool isAttackPath() const {return m_isAttackPath;} ///< True if we have a path to an attack location.
	void cancelPath(); ///< Called if we no longer need the path.
	Path* getPath() { return m_path; }				///< return the agent's current path
	const Path* getPath() const { return m_path; }				///< return the agent's current path
	void destroyPath();												///< destroy the current path, setting it to null
	UnsignedInt getPathAge() const { return TheGameLogic->getFrame() - m_pathTimestamp; }	///< return the "age" of the path
	Bool isPathAvailable( const Coord3D *destination ) const; ///< does a path exist between us and the destination
	Bool isQuickPathAvailable( const Coord3D *destination ) const;  ///< does a path (using quick pathfind) exist between us and the destination
	Int getNumFramesBlocked() const {return m_blockedFrames;}
	Bool isBlockedAndStuck() const {return m_isBlockedAndStuck;}
	Bool canComputeQuickPath(); ///< Returns true if we can quickly comput a path.  Usually missiles & the like that just move straight to the destination.
	Bool computeQuickPath(const Coord3D *destination); ///< Computes a quick path to the destination.
	Bool stepAside( const Coord3D &spot );	///< walk to a spot close by, then go on with the current order

	Bool isUpdateFrozenByDisable() const;	///< disable reasons outside the tolerated mask freeze this module
	Bool isMoving() const;
	Bool isMovingAwayFrom(Object *obj) const;

	// the following routines should only be called by the AIInternalMoveToState.
	// They are used to determine when we are really through moving.  Due to the nature of the beast,
	// we often exit one move state & immediately enter another.  This should not cause a "stop start".
	// jba.
	void friend_startingMove();
	void friend_endingMove();

	void friend_setPath(Path *newPath);
	Path* friend_getPath() { return m_path; }

	void friend_setGoalObject(Object *obj);

	virtual Bool processCollision(PhysicsBehavior *physics, Object *other); ///< Returns true if the physics collide should apply the force.  Normally not.  jba.
	ObjectID getIgnoredObstacleID() const;

	// "Waypoint Mode" -----------------------------------------------------------------------------------
	const Waypoint *getCompletedWaypoint() const {return m_completedWaypoint;}
	void setCompletedWaypoint(const Waypoint *pWay) {m_completedWaypoint = pWay;}

	const LocomotorSet& getLocomotorSet() const {return m_locomotorSet;}
	void setPathExtraDistance(Real dist) {m_pathExtraDistance = dist;}
	Real getPathExtraDistance() const { return m_pathExtraDistance; }

	virtual Bool chooseLocomotorSet(LocomotorSetType wst);

	virtual CommandSourceType getLastCommandSource() const { return m_lastCommandSource; }

	// Retro42 crush heartbeat (2026-08-16): stamped every frame the crush DECISION is live
	// (wantToSquishTarget returning true), so the crush-guard can tell "this ally is on a crush run"
	// across the retarget gaps between kills, when its current victim is momentarily null. Not
	// saved: a loaded game re-stamps on its next frame.
	void noteCrushErrand() { m_lastCrushErrandFrame = TheGameLogic->getFrame(); }
	UnsignedInt getLastCrushErrandFrame() const { return m_lastCrushErrandFrame; }

	const AttackPriorityInfo *getAttackInfo() {return m_attackInfo;}
	void setAttackInfo(const AttackPriorityInfo *info) {m_attackInfo = info;}

	void setCurPathfindCell(const ICoord2D &cell) {m_pathfindCurCell = cell;}
	void setPathfindGoalCell(const ICoord2D &cell) {m_pathfindGoalCell = cell;}

	void setPathFromWaypoint(const Waypoint *way, const Coord2D *offset);

	const ICoord2D *getCurPathfindCell() const {return &m_pathfindCurCell;}
	const ICoord2D *getPathfindGoalCell() const {return &m_pathfindGoalCell;}

	/// Return true if our path has higher priority.
	Bool hasHigherPathPriority(AIUpdateInterface *otherAI) const;
	void setFinalPosition(const Coord3D *pos) { m_finalPosition = *pos; m_doFinalPosition = false;}

	virtual UpdateSleepTime update() override;	///< update this object's AI

	/// if we are attacking "fromID", stop that and attack "toID" instead
	void transferAttack(ObjectID fromID, ObjectID toID);

	void setCurrentVictim( const Object *nemesis );			///<  Current victim.
	Object *getCurrentVictim() const;
	virtual void notifyVictimIsDead() { }

	// if we are attacking a position (and NOT an object), return it. otherwise return null.
	const Coord3D *getCurrentVictimPos() const;

	void setLocomotorUpgrade(Bool set);

	// This function is used to notify the unit that it may have a target of opportunity to attack.
	void wakeUpAndAttemptToTarget();

	void resetNextMoodCheckTime();

	//Specifically set a frame to check next mood time -- added for the purpose of ordering a stealth combat unit that can't
	//autoacquire while stealthed, but isn't stealthed and can stealth and is not detected, and the player specifically orders
	//that unit to stop. In this case, instead of the unit autoacquiring another unit, and preventing him from stealthing,
	//we will instead delay the autoacquire until later to give him enough time to stealth properly.
	void setNextMoodCheckTime( UnsignedInt frame );

	///< States should call this with calledByAI set true to prevent them from checking every frame
	///< States that are doing idle checks should call with calledDuringIdle set true so that they check their

	Object *getNextMoodTarget( Bool calledByAI, Bool calledDuringIdle );
	UnsignedInt getNextMoodCheckTime() const { return m_nextMoodCheckTime; }

	// This function will return a combination of MoodMatrixParameter flags.
	UnsignedInt getMoodMatrixValue() const;
	UnsignedInt getMoodMatrixActionAdjustment( MoodMatrixAction action ) const;
	void setAttitude( AttitudeType tude );	///< set the behavior modifier for this agent

	// Common AI "status" effects -------------------------------------------------------------------
	Bool hasNationalism() const;
	Bool hasFanaticism() const;
	void evaluateMoraleBonus( Bool inHorde, Bool allowNationalism, HordeActionType type );
	void evaluateNationalismBonusClassic( Bool inHorde, Bool allowNationalism );
	void evaluateNationalismBonus( Bool inHorde, Bool allowNationalism );

#ifdef ALLOW_DEMORALIZE
	// demoralization ... what a nifty word to write.
	Bool isDemoralized() const { return m_demoralizedFramesLeft > 0; }
	void setDemoralized( UnsignedInt durationInFrames );
#endif

	Bool canPathThroughUnits() const { return m_canPathThroughUnits; }
	void setCanPathThroughUnits( Bool canPath ) { m_canPathThroughUnits = canPath; if (canPath) m_isBlockedAndStuck=false;}

	// Notify the ai that it has caused a crate to be created (usually by killing something.)
	void notifyCrate(ObjectID id) { m_crateCreated = id; }
	ObjectID getCrateID() const { return m_crateCreated; }
	Object* checkForCrateToPickup();

	void setIgnoreCollisionTime(Int frames) { m_ignoreCollisionsUntil = TheGameLogic->getFrame() + frames; }

	void setQueueForPathTime(Int frames);

	// For the attack move, that switches from move to attack, and the attack is CMD_FROM_AI,
	// while the move is the original command source.  John A.
	void friend_setLastCommandSource( CommandSourceType source ) {m_lastCommandSource = source;}

	Bool canAutoAcquire() const { return getAIUpdateModuleData()->m_autoAcquireEnemiesWhenIdle; }
	UnsignedInt getAutoAcquireBits() const { return getAIUpdateModuleData()->m_autoAcquireEnemiesWhenIdle; }

  Bool canAutoAcquireWhileStealthed() const ;

	// Retro42 per-unit stances (see GameLogic/UnitStance.h). Every object carries a rung, including
	// AI- and script-owned ones, so map scripts can opt in later at zero runtime cost. Read through
	// Stance::stanceOf()/the gate helpers rather than here — they honour GENERALS42_NOSTANCES.
	UnitStance getStance() const { return (UnitStance)m_stance; }
	void setStance( UnitStance s ) { m_stance = (UnsignedByte)s; }

protected:

	/*
		AIUpdates run in the initial phase.

		It's actually quite important that AI (the thing that drives Locomotors) and Physics
		run in the same order, relative to each other, for a given object; otherwise,
		interesting oscillations can occur in some situations, with friction being applied
		either before or after the locomotive force, making for huge stuttery messes. (srj)
	*/
	virtual SleepyUpdatePhase getUpdatePhase() const override { return PHASE_INITIAL; }

	void setGoalPositionClipped(const Coord3D* in, CommandSourceType cmdSource);

	virtual Bool isAllowedToRespondToAiCommands(const AICommandParms* parms) const;

	// getAttitude is protected because other places should call getMoodMatrixValue to get all the facts they need to consider.
	AttitudeType getAttitude() const;				///< get the current behavior modifier state.

	Bool blockedBy(Object *other); ///< Returns true if we are blocked by "other"
	Bool needToRotate(); ///< Returns true if we are not pointing in the right direction for movement.
	Real calculateMaxBlockedSpeed(Object *other) const;

	virtual UpdateSleepTime doLocomotor();	// virtual so subclasses can override
	void chooseGoodLocomotorFromCurrentSet();

	void setLastCommandSource( CommandSourceType source );

	// subclasses may want to override this, to use a subclass of AIStateMachine.
	virtual AIStateMachine* makeStateMachine();

	virtual Bool getTreatAsAircraftForLocoDistToGoal() const;

	// yes, protected, NOT public... try to avoid exposing the state machine directly, please
	AIStateMachine* getStateMachine() { return m_stateMachine; }
	const AIStateMachine* getStateMachine() const { return m_stateMachine; }

	void wakeUpNow();

public:

	StateID getCurrentStateID() const { return getStateMachine()->getCurrentStateID(); }	///< return the id of the current state of the machine
/// @ todo -- srj sez: JBA NUKE THIS CODE, IT IS EVIL
	void friend_addToWaypointGoalPath( const Coord3D *pathPoint ) { getStateMachine()->addToGoalPath(pathPoint); }

	// this is intended for use ONLY by W3dWaypointBuffer and AIFollowPathState.
	const Coord3D* friend_getGoalPathPosition( Int index ) const { return getStateMachine()->getGoalPathPosition( index ); }

	// this is intended for use ONLY by W3dWaypointBuffer.
	Int friend_getWaypointGoalPathSize() const;

	// this is intended for use ONLY by W3dWaypointBuffer.
	Int friend_getCurrentGoalPathIndex() const { return m_nextGoalPathIndex; }

	// this is intended for use ONLY by AIFollowPathState.
	void friend_setCurrentGoalPathIndex( Int index ) { m_nextGoalPathIndex = index; }
#ifdef DEBUG_LOGGING
	inline const Coord3D *friend_getRequestedDestination() const { return &m_requestedDestination; }
	inline const Coord3D *friend_getRequestedDestination2() const { return &m_requestedDestination2; }
#endif

	Object* getGoalObject() { return getStateMachine()->getGoalObject(); }	///< return the id of the current state of the machine
	const Coord3D* getGoalPosition() const { return getStateMachine()->getGoalPosition(); }	///< return the id of the current state of the machine

	WhichTurretType friend_getTurretSync() const { return m_turretSyncFlag; }
	void friend_setTurretSync(WhichTurretType t) { m_turretSyncFlag = t; }

	UnsignedInt getPriorWaypointID () { return m_priorWaypointID; };
	UnsignedInt getCurrentWaypointID () { return m_currentWaypointID; };

	void clearMoveOutOfWay() {m_moveOutOfWay1 = INVALID_ID; m_moveOutOfWay2 = INVALID_ID;}

	void setTmpValue(Int val) {m_tmpInt = val;}
	Int getTmpValue() {return m_tmpInt;}

	Bool getRetryPath() {return m_retryPath;}

	// Retro42 arrival: a group-move arrival member that has come to rest at its slot is SETTLED
	// (moveAllies must not shove it — that is the destination scrum). Set at fan dispatch, cleared
	// on any fresh individual order.
	void setGroupArrivalMember( Bool b ) { m_groupArrival = b; if (!b) m_laneBiasOn = FALSE; }
	// Lane preference for a unit pathing on its own inside a big group move: the pathfinder
	// charges a small, capped cost per cell for being off this unit's lateral lane, so a crowd
	// spreads into a band on open ground and still converges at a pinch (AIPathfind.cpp).
	void setLaneBias( const Coord2D& origin, const Coord2D& normal, Real offset ) { m_laneOrigin = origin; m_laneNormal = normal; m_laneOffset = offset; m_laneBiasOn = TRUE; }
	void clearLaneBias() { m_laneBiasOn = FALSE; }
	Bool getLaneBias( Coord2D& origin, Coord2D& normal, Real& offset ) const { if (!m_laneBiasOn) return FALSE; origin = m_laneOrigin; normal = m_laneNormal; offset = m_laneOffset; return TRUE; }
	Bool isGroupArrivalMember() const { return m_groupArrival; }
	Bool isSettled() const { return m_groupArrival && isIdle(); }
	// Retro42 arrival zone: the group destination centre + a generous acceptance radius. A member
	// that has stalled ANYWHERE inside this zone settles "good enough" instead of grinding toward
	// its exact far-anchor slot — this is what fills the blob far-to-near without cross-formation
	// jockeying. m_arrivalFwd is the approach heading (fill grows from the far edge back toward it).
	void setArrivalZone( const Coord3D& center, Real radius, const Coord2D& fwd )
		{ m_arrivalCenter = center; m_arrivalRadius = radius; m_arrivalFwd = fwd; }
	const Coord3D& getArrivalCenter() const { return m_arrivalCenter; }
	Real getArrivalRadius() const { return m_arrivalRadius; }
	const Coord2D& getArrivalForward() const { return m_arrivalFwd; }
	// Retro42 arrival stall timer: consecutive frames the member has been at rest inside the zone.
	// A member that has come to rest (any reason) inside the zone for a sustained spell settles
	// "good enough" — this is what locks the followers that stack behind the leaders (the exact
	// packed/blocked probes miss them). Reset whenever the unit is moving or outside the zone.
	void bumpArrivalStall() { ++m_arrivalStallFrames; }
	void resetArrivalStall() { m_arrivalStallFrames = 0; }
	UnsignedInt getArrivalStall() const { return m_arrivalStallFrames; }

	void setAllowedToChase( Bool allow ) { m_allowedToChase = allow; }
	Bool isAllowedToChase() const { return m_allowedToChase; }

	// Retro42 patrol: loop flag handed from privateAttackFollowPath to AIAttackFollowPathState::onEnter
	// (synchronous — setState enters the state in the same call). The state xfers its own copy, so this
	// member is transient and deliberately NOT xfer'd.
	Bool friend_getAttackFollowPathLoop() const { return m_attackFollowPathLoop; }

	// only for AIStateMachine.
	virtual void friend_notifyStateMachineChanged();

private:
	// this should only be called by load/save, or by chooseLocomotorSet.
	// it does no sanity checking; it just jams it in.
	Bool chooseLocomotorSetExplicit(LocomotorSetType wst);

private:
	UnsignedInt					m_priorWaypointID;						///< ID of the path we followed to before the most recent one
	UnsignedInt					m_currentWaypointID;					///< ID of the most recent one...

	AIStateMachine*			m_stateMachine;							///< the state machine
	UnsignedInt					m_nextEnemyScanTime;				///< how long until the next enemy scan
	ObjectID						m_currentVictimID;					///< if not INVALID_ID, this agent's current victim.
	Real								m_desiredSpeed;							///< the desired speed of the tank
	UnsignedInt					m_lastCrushErrandFrame;		///< Retro42 crush heartbeat, see noteCrushErrand()
	CommandSourceType		m_lastCommandSource;			/**< Keep track of the source of the last command we got.
																									This is set immediately before the SetState that goes
																									to the state machine, so onEnter in there can know where
																									the command came from.
																								*/

	GuardMode							m_guardMode;
	GuardTargetType				m_guardTargetType[2];
	Coord3D								m_locationToGuard;
	ObjectID							m_objectToGuard;
	const PolygonTrigger*	m_areaToGuard;

	// Attack Info --------------------------------------------------------------------------------------------
	const AttackPriorityInfo*	m_attackInfo;

	// "Planning Mode" -----------------------------------------------------------------------------------------
	enum { MAX_WAYPOINTS = 16 };
	Coord3D						m_waypointQueue[ MAX_WAYPOINTS ];		///< the waypoint queue
	Int								m_waypointCount;										///< number of waypoints in the queue
	Int								m_waypointIndex;										///< current waypoint we are moving to
	const Waypoint*		m_completedWaypoint;								///< Set to the last waypoint in a path when the FollowWaypointPath is complete.

	// Pathfinding ---------------------------------------------------------------------------------------------
	Path*				m_path;											///< current path to follow (for moving)
	ObjectID		m_requestedVictimID;
	Coord3D			m_requestedDestination;
	Coord3D			m_requestedDestination2;
	UnsignedInt	m_pathTimestamp;						///< time of path construction
	ObjectID		m_ignoreObstacleID;					///< ignore this obstacle when pathfinding
	Real				m_pathExtraDistance;				///< If we are following a waypoint path, there will be extra distance beyond the current path.
	ICoord2D		m_pathfindGoalCell;					///< Cell we are moving towards.
	ICoord2D		m_pathfindCurCell;					///< Cell we are currently occupying.
	Int					m_blockedFrames;						///< Number of frames we've been blocked.
	ObjectID		m_blockedBy;								///< Retro42: the body the last block was reported against (derived, not saved)
	Real				m_curMaxBlockedSpeed;				///< Max speed we can have and not run into blocking things.
	Real				m_bumpSpeedLimit;						///< Max speed after bumping a unit.
	UnsignedInt	m_ignoreCollisionsUntil;		///< Timer to cheat if we get stuck.
	/**
		If nonzero and >= now, frame when we should queueForPath.

		NEVER EVER EVER set this directly. you must call setQueueForPathTime() in ALL CASES.
		NEVER EVER EVER set this directly. you must call setQueueForPathTime() in ALL CASES.
		NEVER EVER EVER set this directly. you must call setQueueForPathTime() in ALL CASES.
		NEVER EVER EVER set this directly. you must call setQueueForPathTime() in ALL CASES.
	*/
	UnsignedInt	m_queueForPathFrame;
	Coord3D			m_finalPosition;						///< Final position for the moveto states.
	ObjectID		m_repulsor1;								///< First object we are running away from.
	ObjectID		m_repulsor2;								///< Second object we are running away from.
	Int					m_nextGoalPathIndex;				///< The simple goal path index we are moving to next.
	ObjectID		m_moveOutOfWay1;
	ObjectID		m_moveOutOfWay2;

	// Locomotors -------------------------------------------------------------------------------------------------
	enum LocoGoalType	 // Note - written out in save/load xfer, don't change these numbers.  jba.
	{
		NONE = 0,
		POSITION_ON_PATH = 1,
		POSITION_EXPLICIT = 2,
		ANGLE = 3,
		POSITION_CRUISE = 4      ///< Retro42 channel move: a goal point plus the true distance remaining, so braking only starts near the end
	};
	LocomotorSet			m_locomotorSet;
	Locomotor*				m_curLocomotor;
	LocomotorSetType	m_curLocomotorSet;
	LocoGoalType			m_locomotorGoalType;
	Real				m_locomotorGoalDist;					///< POSITION_CRUISE: distance remaining to the stop point
	PathfindLayerEnum	m_locomotorGoalLayer;				///< POSITION_CRUISE: layer of the goal point
	UnsignedInt			m_channelID;							///< Retro42 channel move: the channel this unit steers along (0 = none)
	Int					m_channelIndex;							///< Retro42 channel move: last projection sample, the search hint
	Real				m_channelTarget;						///< Retro42 channel move: lateral offset this unit is steering toward
	Real				m_channelSteerT;							///< Retro42 channel move: the offset across the route steered to this frame (recomputed every update; not saved)
	Int					m_channelHeldDepth;						///< Retro42 channel move: place in a live line, 1 = driven (recomputed every update; not saved)
	Bool				m_channelBypass;						///< Retro42 channel move: driving past an obstacle on the far side of it from the band (not saved)
	Real				m_channelBypassX, m_channelBypassY;		///< ... to this place, where the band takes it in again
	Real				m_channelBypassS;						///< ... which lies this far along the route
	Bool				m_channelSideMove;						///< Retro42 channel move: that place is abreast of the unit, in a waiting row closing up (not saved)
	Bool				m_channelPreset;						///< Retro42 channel move: the lateral target was assigned at dispatch; onEnter keeps it (not saved)
	Int					m_channelRow;								///< Retro42 channel move: dispatch row (0 = front), -1 once released; a row leaves when the row ahead has moved one length
	Real				m_channelStartS;							///< Retro42 channel move: arc length at dispatch, for the row release
	UnsignedInt			m_channelLaneFrame;							///< Retro42 channel move: frame of the last voluntary lane-change decision (one per diagonal of travel)
	Real				m_channelFrac;								///< Retro42 channel move: the file this unit prefers, as a fraction of the usable width on its side (-1..1), from its lateral rank in the order at dispatch
	Int					m_channelVcmdDir;							///< Retro42 channel move: sign of the last command change, for the reversal deadband
	Real				m_channelVcmd;								///< Retro42 channel move: last commanded speed, for the rate limit (saved with the unit)
	Real				m_channelAim;								///< Retro42 channel move: last frame's aim distance along the route, for its rate limit (0: none yet)
	Real				m_channelContactSpeed;						///< Retro42 channel move: the touched body's speed along my heading (derived each frame, not saved)
	Bool				m_channelCrossingGround;		///< Retro42 channel move: crossing such ground, to its far side whatever closes ahead
	Bool				m_channelHeldBeforeGround;	///< Retro42 channel move: stopped in my file before ground of another order that lies across my route
	Bool				m_channelContactOutsider;		///< Retro42 channel move: the body I stop for is a STOPPED non-member — an obstacle to path round, not a queue to wait in (derived each frame, not saved)
	Bool				m_channelContact;						///< Retro42 channel move: this frame my body touches a body ahead of me; I stop for it (derived each frame, not saved)
	Int					m_channelPoint;							///< Retro42 channel move: index of the claimed stop point, -1 while none
	Bool				m_channelRejoin;						///< Retro42 channel move: on a short path back to the channel; re-enter the channel move when it ends
	UnsignedInt			m_channelStopped;						///< Retro42 channel move: frames stopped behind something that is not a moving member
	Bool						m_pathLostToMakingWay;			///< Retro42: see isPathLostToMakingWay
	UnsignedInt			m_channelHeldUp;						///< Retro42 channel move: frames its order has had it (nearly) stopped on the way
	Bool				m_channelOwnPath;						///< Retro42 channel move: the unit is on an ordinary path its order gave it, to its place
	UnsignedInt			m_channelAsideFor;					///< Retro42 channel move: the group order whose way this unit is leaving on that order's request
	Bool				m_channelOwnCommand;				///< Retro42 channel move: the command being given now comes from the unit's order (not saved)
	Real				m_channelS;								///< Retro42 channel move: own arc length this frame (derived, not saved)
	Real				m_channelT;								///< Retro42 channel move: own lateral offset this frame (derived, not saved)
	Coord3D						m_locomotorGoalData;

	// Turrets -------------------------------------------------------------------------------------------------
	TurretAI*					m_turretAI[MAX_TURRETS];		// ai for our turret (or null if no turret)
	WhichTurretType		m_turretSyncFlag;						///< for private use by multiturreted units where the turrets must sync with each other

	// AI -------------------------------------------------------------------------------------------
	AttitudeType	m_attitude;
	UnsignedInt		m_nextMoodCheckTime;
	UnsignedByte	m_stance;										///< Retro42 per-unit stance (UnitStance). Set from the template in onObjectCreated; xfer'd from version 6.

	// Common AI "status" effects -------------------------------------------------------------------
#ifdef ALLOW_DEMORALIZE
	UnsignedInt   m_demoralizedFramesLeft;
#endif
#ifdef ALLOW_SURRENDER
	UnsignedInt		m_surrenderedFramesLeft;				///< Non-zero when in a surrendered state
	Int						m_surrenderedPlayerIndex;				///< if surrendered, the playerindex to whom we are surrendered, or -1 if available for everyone
#endif

	// Note the id of a crate we caused to be created.
	ObjectID			m_crateCreated;

	Int						m_tmpInt;

	// -------------------------------------------------------------------
	Bool				m_doFinalPosition;					///< True if we are moving towards final position in a non-physics kind of way.
	Bool				m_waitingForPath;						///< True if we have a pathfind request outstanding.
	Bool				m_isAttackPath;							///< True if we have an attack path.
	Bool				m_isFinalGoal;							///< True if this path ends at our destination (as opposed to an intermediate point on a waypoint path).
	Bool				m_isApproachPath;						///< True if we are just approaching to tighten.
	Bool				m_isSafePath;								///< True if we are just approaching to tighten.
	Bool				m_movementComplete;					///< True if we finished an AIInternalMoveToState.
	Bool				m_isMoving;									///< True if we are in an AIInternalMoveToState.
	Bool				m_isBlocked;
	Bool				m_isBlockedAndStuck;				///< True if we are stuck & need to recompute path.
	Bool				m_upgradedLocomotors;
	Bool				m_canPathThroughUnits;			///< Can path through units.
	Bool				m_randomlyOffsetMoodCheck;	///< If true, randomly offset the mood check rate next time, to avoid "spiking" of ai checks
	UnsignedByte	m_moodScanBackoffShift;			///< Retro42: idle auto-acquire scan backoff — now default OFF (GENERALS42_IDLEBACKOFF re-enables for A/B; it cost up to 8s of reaction time and measured no faster). Transient pacing state — deliberately NOT xfer'd (self-corrects within seconds).
	Bool				m_isAiDead;									///< TRUE if dead
	Bool				m_isRecruitable;						///< TRUE if recruitable by the ai.
	Bool				m_executingWaypointQueue;						///< if true, we are moving thru the waypoints
	Bool				m_retryPath;								///< If true, we need to try the path a second time.  jba.
	// The arrival members below are deliberately NOT xfer'd: they describe one group order in flight,
	// and the next group order recomputes all of them. A game loaded mid-move therefore comes back
	// un-settled and settles again on its own within a few seconds -- accepted, because the
	// alternative is versioning six fields to save state that is stale the moment anything is ordered.
	Bool				m_groupArrival;							///< Retro42 arrival: this unit is a group-move arrival member; once idle at its slot it is SETTLED and moveAllies won't shove it.
	Bool				m_laneBiasOn;								///< lane preference active (see setLaneBias)
	Coord2D			m_laneOrigin;
	Coord2D			m_laneNormal;
	Real				m_laneOffset;
	Coord3D			m_arrivalCenter;						///< Retro42 arrival: group destination centre (zone centre for the "stalled-in-zone => settle" test).
	Real				m_arrivalRadius;						///< Retro42 arrival: generous acceptance radius; a stalled member inside it settles good-enough.
	Coord2D			m_arrivalFwd;								///< Retro42 arrival: approach heading; the blob fills from the far edge back toward this.
	UnsignedInt	m_arrivalStallFrames;				///< Retro42 arrival: consecutive at-rest frames inside the zone (settle when sustained).
	UnsignedInt	m_smartEvadeReadyFrame;			///< Retro42 crush-evade: frame this infantry may next dodge a crusher (cooldown). Transient pacing state -- deliberately NOT xfer'd; the worst a load can cost is one extra dodge.
	Bool				m_attackFollowPathLoop;			///< Retro42 patrol: transient command→state handoff (see friend_getAttackFollowPathLoop).
	Bool				m_allowedToChase;						///< Allowed to pursue targets.
	Bool				m_isInUpdate;								///< If true, we are inside our update method.
	Bool				m_fixLocoInPostProcess;
};

//------------------------------------------------------------------------------------------------------------
// Inlines
//
