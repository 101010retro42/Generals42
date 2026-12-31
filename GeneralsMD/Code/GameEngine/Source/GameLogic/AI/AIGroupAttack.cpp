/*
**  Group attack: an army drives to a far target together.
**  Part of Generals42, a GPL source port of Command & Conquer: Generals — Zero Hour.
**  Copyright 2026 Retro42
**
**  This program is free software: you can redistribute it and/or modify
**  it under the terms of the GNU General Public License as published by
**  the Free Software Foundation, either version 3 of the License, or
**  (at your option) any later version.
**
**  This program is distributed in the hope that it will be useful,
**  but WITHOUT ANY WARRANTY; without even the implied warranty of
**  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
**  GNU General Public License for more details.
**
**  You should have received a copy of the GNU General Public License
**  along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

// Retro42 group movement: an army ordered to attack something far away drives there together.
//
// Given one by one, the attack orders send every vehicle off at its own speed on its own path, and
// the fast ones reach the target alone. So the vehicles drive to the target as one group order
// (AIChannelMove.cpp), and when the first of them is near, all attack. They do so too when the target
// has moved away; when it is gone, all stop, as units with an attack order do. A member whose drive
// has ended attacks. One that gets another command from its player or a script has left the attack.
//
// The drive is an ordinary group order that knows nothing of the attack; what is kept here is the
// target and the members that have not attacked yet.
//
// GENERALS42_GROUPATTACK=0: every unit attacks from where it is.

#include "PreRTS.h"	// This must go first in EVERY cpp file in the GameEngine

#include "GameLogic/AI.h"
#include "GameLogic/AIStateMachine.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/GroupChannel.h"
#include "GameLogic/Object.h"
#include "GameLogic/TerrainLogic.h"
#include "GameLogic/WeaponSet.h"
#include "GameLogic/Module/AIUpdate.h"
#include "Common/Xfer.h"

#include <algorithm>
#include <set>
#include <stdio.h>
#include <stdlib.h>
#include <vector>

// how far from the edge of the target the first vehicle is when all attack: outside the range of
// most weapons (sent one by one as they come near, they would be destroyed one by one)
static const Real ATTACK_REACH = 300.0f;

static Real distance2D( const Coord3D &a, const Coord3D &b )
{
	return (Real)sqrt( sqr( a.x - b.x ) + sqr( a.y - b.y ) );
}

//-----------------------------------------------------------------------------
// Sends the vehicles of the group that are far from the target there as one group order. The units in
// driving have their orders; every other unit of the group is to attack at once.
void AIGroup::friend_driveToAttack( Bool forced, Object *victim, Int maxShotsToFire, CommandSourceType cmdSource, std::set<Object *> &driving )
{
	static const Bool s_groupAttack = channelSwitch( "GENERALS42_GROUPATTACK", 1.0f ) != 0.0f;
	if (!s_groupAttack || cmdSource != CMD_FROM_PLAYER || !groupMovementOn() || victim->isAirborneTarget())
		return;

	const Coord3D target = *victim->getPosition();
	const Real reach = ATTACK_REACH + victim->getGeometryInfo().getBoundingCircleRadius();
	std::set<Object *> distant;
	for (std::list<Object *>::iterator i = m_memberList.begin(); i != m_memberList.end(); ++i)
	{
		Object *obj = *i;
		if (obj == victim || !friend_drivesInChannel( obj ) || distance2D( *obj->getPosition(), target ) <= 2.0f * reach)
			continue;
		const CanAttackResult can = obj->getAbleToAttackSpecificObject( forced ? ATTACK_NEW_TARGET_FORCED : ATTACK_NEW_TARGET, victim, cmdSource );
		if (can == ATTACKRESULT_POSSIBLE || can == ATTACKRESULT_POSSIBLE_AFTER_MOVING)
			distant.insert( obj );
	}
	if (distant.size() < 2)
		return;

	if (m_dirty)
		recompute();
	TheAI->cancelMoveWavesFor( m_memberList );
	if (!friend_computeGroundPath( &target, cmdSource ) || !friend_moveAlongChannel( &target, cmdSource, driving, &distant ))
	{
		driving.clear();
		return;
	}

	AI::GroupAttack a;
	a.victim = victim->getID();
	a.victimPos = target;
	a.reach = reach;
	a.forced = forced;
	a.maxShots = maxShotsToFire;
	for (std::list<Object *>::iterator i = m_memberList.begin(); i != m_memberList.end(); ++i)
		if (driving.count( *i ) != 0)
			a.members.push_back( (*i)->getID() );
	TheAI->addGroupAttack( a );
}

//-----------------------------------------------------------------------------
void AI::addGroupAttack( const GroupAttack &a )
{
	m_groupAttacks.push_back( a );
}

//-----------------------------------------------------------------------------
void AI::leaveGroupAttack( ObjectID id )
{
	for (size_t g = 0; g < m_groupAttacks.size(); ++g)
	{
		std::vector<ObjectID> &m = m_groupAttacks[g].members;
		m.erase( std::remove( m.begin(), m.end(), id ), m.end() );
	}
}

//-----------------------------------------------------------------------------
void AI::updateGroupAttacks()
{
	for (size_t g = 0; g < m_groupAttacks.size(); )
	{
		GroupAttack &a = m_groupAttacks[g];
		Object *victim = TheGameLogic->findObjectByID( a.victim );
		if (victim != nullptr && victim->isEffectivelyDead())
			victim = nullptr;
		Bool all = victim != nullptr && distance2D( *victim->getPosition(), a.victimPos ) > a.reach;

		std::vector<Object *> attack, driving;
		for (size_t k = 0; k < a.members.size(); ++k)
		{
			Object *obj = TheGameLogic->findObjectByID( a.members[k] );
			if (obj == nullptr || obj->isEffectivelyDead() || obj->getAIUpdateInterface() == nullptr)
				continue;
			// (a target that is no enemy any more, a building taken over on the way, is gone too)
			if (victim != nullptr && !a.forced && obj->getRelationship( victim ) != ENEMIES)
				victim = nullptr;
			const AIUpdateInterface *ai = obj->getAIUpdateInterface();
			const Bool drives = ai->getAIStateType() == AI_CHANNEL_MOVE || ai->getChannelRejoin() || (ai->getChannelOwnPath() && !ai->isIdle());
			if (drives)
				driving.push_back( obj );
			else
				attack.push_back( obj );
			if (victim != nullptr && distance2D( *obj->getPosition(), *victim->getPosition() ) <= a.reach)
				all = true;
		}
		if (victim == nullptr)
			driving.insert( driving.end(), attack.begin(), attack.end() );
		else if (all)
		{
			attack.insert( attack.end(), driving.begin(), driving.end() );
			driving.clear();
		}

		// (a command takes the unit out of the members, so they are renewed before any is given)
		const Bool forced = a.forced;
		const Int maxShots = a.maxShots;
		a.members.clear();
		if (victim != nullptr)
			for (size_t k = 0; k < driving.size(); ++k)
				a.members.push_back( driving[k]->getID() );
		if (a.members.empty())
			m_groupAttacks.erase( m_groupAttacks.begin() + g );
		else
			++g;

		if (victim == nullptr)
		{
			for (size_t k = 0; k < driving.size(); ++k)
				driving[k]->getAIUpdateInterface()->aiIdle( CMD_FROM_AI );
			continue;
		}
#ifdef SAGE_TEST_HOOKS
		static const Bool s_log = getenv("GENERALS42_CHANLOG") != nullptr;
		if (s_log && !attack.empty())
			fprintf(stderr, "[GROUPATTACK] f%d victim=%d attack now: %d, still driving %d\n",
				(Int)TheGameLogic->getFrame(), (Int)victim->getID(), (Int)attack.size(), (Int)driving.size());
#endif
		for (size_t k = 0; k < attack.size(); ++k)
		{
			AIUpdateInterface *ai = attack[k]->getAIUpdateInterface();
			if (forced)
				ai->aiForceAttackObject( victim, maxShots, CMD_FROM_PLAYER );
			else
				ai->aiAttackObject( victim, maxShots, CMD_FROM_PLAYER );
		}
	}
}

//-----------------------------------------------------------------------------
void AI::xferGroupAttacks( Xfer *xfer )
{
	UnsignedShort count = (UnsignedShort)m_groupAttacks.size();
	xfer->xferUnsignedShort( &count );
	if (xfer->getXferMode() == XFER_LOAD)
	{
		m_groupAttacks.clear();
		m_groupAttacks.resize( count );
	}
	for (UnsignedShort g = 0; g < count; ++g)
	{
		GroupAttack &a = m_groupAttacks[g];
		xfer->xferObjectID( &a.victim );
		xfer->xferCoord3D( &a.victimPos );
		xfer->xferReal( &a.reach );
		xfer->xferBool( &a.forced );
		xfer->xferInt( &a.maxShots );
		UnsignedShort n = (UnsignedShort)a.members.size();
		xfer->xferUnsignedShort( &n );
		if (xfer->getXferMode() == XFER_LOAD)
			a.members.resize( n );
		for (UnsignedShort k = 0; k < n; ++k)
			xfer->xferObjectID( &a.members[k] );
	}
}
