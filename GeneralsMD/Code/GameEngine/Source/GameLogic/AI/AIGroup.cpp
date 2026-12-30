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

// AIGroup.cpp
// Encapsulation of a simple group of AI agents
// Author: Michael S. Booth, January 2002
#include "PreRTS.h"
#include <memory>	// This must go first in EVERY cpp file in the GameEngine


#include "Common/ActionManager.h"
#include "Common/BuildAssistant.h"
#include "Common/CRCDebug.h"
#include "Common/Player.h"
#include "Common/SpecialPower.h"
#include "Common/ThingTemplate.h"
#include "Common/Upgrade.h"
#include "Common/Xfer.h"
#include "Common/XferCRC.h"

#include "GameClient/ControlBar.h"
#include "GameClient/Drawable.h"
#include "GameClient/Line2D.h"

#include "GameLogic/AI.h"
#include "GameLogic/AIPathfind.h"
#include "GameLogic/UnitStance.h"   // behaviourChangesApply
#include "GameLogic/Locomotor.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Module/BodyModule.h"
#include "GameLogic/Module/ContainModule.h"
#include "GameLogic/Module/OverchargeBehavior.h"
#include "GameLogic/Module/ProductionUpdate.h"
#include "GameLogic/Module/SpawnBehavior.h"
#include "GameLogic/Module/SpecialPowerModule.h"
#include "GameLogic/Module/StealthUpdate.h"
#include "GameLogic/Module/SpecialPowerUpdateModule.h"
#include "GameLogic/ObjectIter.h"


/**
 * NOTE: Only AI objects (ie: having an AIUpdate module) can be in
 * AIGroups.  It is ASSUMED that an object cannot morph from having
 * an AIUpdate module to not having one... (MSB)

	NOTE: This comment has been wrong for about ten years now.  Any Object can be in an AIGroup
 */

/**
 * Constructor
 */
AIGroup::AIGroup()
{
//	DEBUG_LOG(("***AIGROUP %x is being constructed.", this));
	m_groundPath = nullptr;
	m_shiftOrder = false;
	m_anchorsOnly = false;
	m_arrivalTotalHint = 0;
	m_speed = 0.0f;
	m_dirty = false;
	m_id = TheAI->getNextGroupID();
	m_memberListSize = 0;
	m_memberList.clear();
	//DEBUG_LOG(( "AIGroup #%d created", m_id ));
}

/**
 * Destructor
 */
AIGroup::~AIGroup()
{
//	DEBUG_LOG(("***AIGROUP %x is being destructed.", this));
	// disassociate each member from the group

#if RETAIL_COMPATIBLE_AIGROUP

	std::list<Object *>::iterator i;
	for( i = m_memberList.begin(); i != m_memberList.end(); /* empty */ )
	{
		Object *member = *i;
		if (member)
		{
			member->leaveGroup();
			i = m_memberList.begin();	// jump back to the beginning, cause ai->leaveGroup will remove this element.
		}
		else
		{
			i = m_memberList.erase(i);
		}
	}

#else

	removeAll();

#endif

	deleteInstance(m_groundPath);
	m_groundPath = nullptr;
	m_channel.clear();

	//DEBUG_LOG(( "AIGroup #%d destroyed", m_id ));
}

/**
 * Return this group's unique ID
 */
UnsignedInt AIGroup::getID()
{
	return m_id;
}

/**
 * Return the group IDs for every member in this group
 */
const VecObjectID& AIGroup::getAllIDs() const
{
	m_lastRequestedIDList.clear();
	for (std::list<Object *>::const_iterator cit = m_memberList.begin(); cit != m_memberList.end(); ++cit)
	{
		if ((*cit) == nullptr)
			continue;

		m_lastRequestedIDList.push_back((*cit)->getID());
	}

	return m_lastRequestedIDList;
}


/**
 * Return the speed of the group's slowest member
 */
Real AIGroup::getSpeed()
{
	if (m_dirty)
		recompute();

	return m_speed;
}

/**
 * Return true if object is in this group
 */
Bool AIGroup::isMember( Object *obj )
{
	std::list<Object *>::iterator i = std::find( m_memberList.begin(), m_memberList.end(), obj );

	if (i == m_memberList.end())
		return false;

	return true;
}

/**
 * Add object to group.
 * Only allow AI agents into the group.
 */
void AIGroup::add( Object *obj )
{
//	DEBUG_LOG(("***AIGROUP %x is adding Object %x (%s).", this, obj, obj->getTemplate()->getName().str()));
	DEBUG_ASSERTCRASH(obj != nullptr, ("trying to add null obj to AIGroup"));
	if (obj == nullptr)
		return;

	AIUpdateInterface *ai = obj->getAIUpdateInterface();

	//If this object doesn't have an AIUpdateInterface, then
	//don't add it to the group UNLESS it is a structure! Structures
	//with AIUpdateInterfaces also issue similar commands, but those
	//commands don't need AI updates... they are instant commands like
	//evacuate or triggering certain special powers...
	KindOfMaskType validNonAIKindofs;
	validNonAIKindofs.set(KINDOF_STRUCTURE);
	validNonAIKindofs.set(KINDOF_ALWAYS_SELECTABLE);
	if( ai == nullptr && !obj->isAnyKindOf( validNonAIKindofs ) )
	{
		return;
	}

	// add to group's list of objects
	m_memberList.push_back( obj );
	++m_memberListSize;
//	DEBUG_LOG(("***AIGROUP %x has size %u now.", this, m_memberListSize));

	obj->enterGroup( this );

	// list has changed, properties need recomputation
	m_dirty = true;
}

/**
 * Remove object from group
 */
Bool AIGroup::remove( Object *obj )
{
#if !RETAIL_COMPATIBLE_AIGROUP
	// Defer deletion until the end of this function.
	AIGroupPtr refThis = Create_Add_Ref(this);
#endif

//	DEBUG_LOG(("***AIGROUP %x is removing Object %x (%s).", this, obj, obj->getTemplate()->getName().str()));
	std::list<Object *>::iterator i = std::find( m_memberList.begin(), m_memberList.end(), obj );

	// make sure object is actually in the group
	if (i == m_memberList.end())
		return FALSE;

	// remove it
	m_memberList.erase( i );
	--m_memberListSize;
//	DEBUG_LOG(("***AIGROUP %x has size %u now.", this, m_memberListSize));

	// tell object to forget about group
	obj->leaveGroup();

	// list has changed, properties need recomputation
	m_dirty = true;

	if (isEmpty()) {
#if RETAIL_COMPATIBLE_AIGROUP
		// if the group is empty, no-one is using it any longer, so destroy it
		TheAI->destroyGroup( this );
#endif
		return TRUE;
	}

	return FALSE;
}

/**
 * Remove all objects from group
 */
void AIGroup::removeAll()
{
#if !RETAIL_COMPATIBLE_AIGROUP
	// Defer deletion until the end of this function.
	AIGroupPtr refThis = Create_Add_Ref(this);
#endif

	std::list<Object *> memberList;
	memberList.swap(m_memberList);
	m_memberListSize = 0;

	std::list<Object *>::iterator i;
	for ( i = memberList.begin(); i != memberList.end(); ++i )
	{
		Object *member = *i;
		if (member)
			member->leaveGroup();
	}

	m_dirty = true;
}

/**
 * If the group contains any objects not owned by ownerPlayer, return TRUE.
 */
Bool AIGroup::containsAnyObjectsNotOwnedByPlayer( const Player *ownerPlayer )
{
	ListObjectPtrIt it;

	for (it = m_memberList.begin(); it != m_memberList.end(); ++it) {
		Object *obj = (*it);
		if (!obj) {
			continue;
		}

		if (obj->getControllingPlayer() != ownerPlayer) {
			return TRUE;
		}
	}

	return FALSE;
}

/**
 * Remove any objects that aren't owned by the player, and return true if the group was destroyed due to emptiness
 */
Bool AIGroup::removeAnyObjectsNotOwnedByPlayer( const Player *ownerPlayer )
{
	ListObjectPtrIt it;

	for (it = m_memberList.begin(); it != m_memberList.end(); /* empty */) {
		Object *obj = (*it);
		if (!obj) {
			continue;
		}

		if (obj->getControllingPlayer() != ownerPlayer) {
			// Advance the iterator first, its about to become invalid.
			++it;

			if (remove(obj)) {
				return TRUE;
			}
			continue;
		}

		++it;
	}

	return FALSE;
}


/**
 * Compute the centroid of the group
 */
Bool AIGroup::getCenter( Coord3D *center )
{
	Int count = 0;
	center->x = 0.0f;
	center->y = 0.0f;
	center->z = 0.0f;

	std::list<Object *>::iterator i;
	for( i = m_memberList.begin(); i != m_memberList.end(); ++i )
	{
		if( (*i)->isDisabledByType( DISABLED_HELD) )
		{
			continue; // don't bother counting riders in the center calculation.
		}
		AIUpdateInterface *ai = (*i)->getAIUpdateInterface();
		if (ai)
		{
			const Coord3D *objPos = (*i)->getPosition();
			center->x += objPos->x;
			center->y += objPos->y;
			center->z += objPos->z;
			++count;
		}
	}

	if (count == 0 && !m_memberList.empty())
	{
		/*
			if there are no AIs (eg, the team consists of a faction bldg), we can get here.

			This was originally used to offset the centers of objects moving (still used for that) and non-ais can't move.
			So if you have a mix of ai's & not ai's, you want just the ais.
			But it seems reasonable that if there are no ai's, it returns the center of the other stuff.  Cause they won't be moving anyway.
		*/
		for( i = m_memberList.begin(); i != m_memberList.end(); ++i )
		{
			if( (*i)->isDisabledByType( DISABLED_HELD) )
			{
				continue; // don't bother counting riders in the center calculation.
			}
			const Coord3D *objPos = (*i)->getPosition();
			center->x += objPos->x;
			center->y += objPos->y;
			center->z += objPos->z;
			++count;
		}
	}

	center->x /= count;
	center->y /= count;
	center->z /= count;

	return count > 0;
}

Bool AIGroup::getMinMaxAndCenter( Coord2D *min, Coord2D *max, Coord3D *center )
{
	Int count = 0;
	min->x = 1e10f;
	max->x = -1e10f;
	min->y = 1e10f;
	max->y = -1e10f;
	center->x = 0.0f;
	center->y = 0.0f;
	center->z = 0.0f;

	std::list<Object *>::iterator i;
	FormationID id= NO_FORMATION_ID;
	for( i = m_memberList.begin(); i != m_memberList.end(); ++i )
	{
		if( (*i)->isDisabledByType( DISABLED_HELD) )
		{
			continue; // don't bother counting riders in the center calculation.
		}
		AIUpdateInterface *ai = (*i)->getAIUpdateInterface();
		if (ai)
		{
			const Coord3D *objPos = (*i)->getPosition();
			center->x += objPos->x;
			center->y += objPos->y;
			center->z += objPos->z;

			//Calculate the bounding coordinates of all units
			min->x = min->x > objPos->x ? objPos->x : min->x;
			max->x = max->x < objPos->x ? objPos->x : max->x;
			min->y = min->y > objPos->y ? objPos->y : min->y;
			max->y = max->y < objPos->y ? objPos->y : max->y;
			FormationID curID = (*i)->getFormationID() ;
			if (count==0) {
				id = curID;
			} else {
				if (id == NO_FORMATION_ID) {
					id = NO_FORMATION_ID;
				}
			}

			count++;
		}
	}

	center->x /= count;
	center->y /= count;
	center->z /= count;
	Bool isFormation = (id!=NO_FORMATION_ID);
	if (count<2) isFormation = false;
	return isFormation;
}


/**
 * Compute the speed of the team (its slowest member's speed),
 * and find the leader (closest to center of group).
 */
void AIGroup::recompute()
{
	Real closeDist = 999999999.9f;
	Real dx, dy, dist;
	const Coord3D *objPos;
	Coord3D center;

	getCenter( &center );

	deleteInstance(m_groundPath);
	m_groundPath = nullptr;
	m_channel.clear();

	m_speed = 9999999999.9f;

	std::list<Object *>::iterator i;
	for( i = m_memberList.begin(); i != m_memberList.end(); ++i )
	{
		// don't consider immobile things for leadership
		if ((*i)->isKindOf(KINDOF_IMMOBILE))
			continue;

		if( (*i)->isDisabledByType( DISABLED_HELD) )
		{
			continue; // don't bother counting riders in the max speed calculation.
		}
		Object *obj = (*i);
		AIUpdateInterface *ai = obj->getAIUpdateInterface();
		if (ai)
		{

			//
			// speed is slowest speed ... we won't consider slow speeds from objects that
			// are being penalized by their damage state, if we did the whole group would slow
			// down to that slowest penalized speed, instead only those objects that are penalized
			// will fall out of "formation" ... bummer for them!
			//
			Real maxSpeed = ai->getCurLocomotorSpeed();
			if( m_speed > maxSpeed &&
				  IS_CONDITION_BETTER( obj->getBodyModule()->getDamageState(), TheGlobalData->m_movementPenaltyDamageState ) )
				m_speed = maxSpeed;

			// leader is closest to the group's center
			objPos = obj->getPosition();
			dx = objPos->x - center.x;
			dy = objPos->y - center.y;
			dist = dx*dx + dy*dy;
			if (dist < closeDist)
			{
				closeDist = dist;
			}
		}
	}
	// clear "dirty bit" - data is up-to-date
	m_dirty = false;
}

/**
 * Return the number of objects in the group
 */
Int AIGroup::getCount()
{
	return m_memberListSize;
}

/**
 * Returns true if the group has no members
 */
Bool AIGroup::isEmpty() const
{
	return m_memberList.empty();
}

/**
 * Given a destination location, compute the destination position for
 * this object such that it keeps its relative position with the group.
 */
void AIGroup::computeIndividualDestination( Coord3D *dest, const Coord3D *groupDest,
																					 Object *obj, const Coord3D *center, Bool isFormation )
{
	Coord2D v;

	// compute vector from "group center" to self
	const Coord3D *pos = obj->getPosition();
	if (isFormation) {
		obj->getFormationOffset(&v);
	}	else {
		v.x = pos->x - center->x;
		v.y = pos->y - center->y;
	}
	Real length = v.length();
	if (length > 6*obj->getGeometryInfo().getBoundingCircleRadius()) {
		length = 6*obj->getGeometryInfo().getBoundingCircleRadius();
	}
	v.normalize();
	v.x *= length;
	v.y *= length;
	PathfindLayerEnum layer = TheTerrainLogic->getLayerForDestination(groupDest);

	// move to same offset at destination
	/// @todo use fast int->real type cast here later
	dest->x = groupDest->x + v.x;
	dest->y = groupDest->y + v.y;
	dest->z = TheTerrainLogic->getLayerHeight( dest->x, dest->y, layer );
	AIUpdateInterface *ai = obj->getAIUpdateInterface();
	if (ai && ai->isDoingGroundMovement()) {
		if (isFormation) {
			TheAI->pathfinder()->adjustDestination(obj, ai->getLocomotorSet(), dest, nullptr);
		}	else {
			TheAI->pathfinder()->adjustDestination(obj, ai->getLocomotorSet(), dest, groupDest);
		}
		TheAI->pathfinder()->updateGoal(obj, dest, LAYER_GROUND);
	}

}

static const Int PATH_DIAMETER_IN_CELLS = 6;

/// Orders by the number alone. (Compared as a pair, equal numbers would go by the address of the object, which is not the same on two machines.)
static Bool firstIsLess( const std::pair<Real, Object *> &a, const std::pair<Real, Object *> &b )
{
	return a.first < b.first;
}

// GENERALS42_GROUPDIA (clearance-centered corridor): the clearance diameter, in
// pathfind cells, for the shared GROUP corridor traced by findGroundPath. findGroundPath
// charges a soft cost (+0.6*(diameter-clearance) per cell) for stretches narrower than
// this, so a LARGER value pushes the spine to hold distance from pits/walls and sit
// centered in the free channel (the "blue line") instead of hugging the inside edge.
// It degrades gracefully at true necks (routes through paying the penalty) rather than
// failing. Only affects the corridor width; the fan's node spacing stays at
// PATH_DIAMETER_IN_CELLS. Retail's value is 6.
static Int getGroupPathDiameter()
{
	if (!Stance::behaviourChangesApply()) return PATH_DIAMETER_IN_CELLS;   // the original game's value
	// Default 10 (a centred corridor that holds distance from pits/walls). Validated a net win
	// across pinch AND open-terrain scenarios. GENERALS42_GROUPDIA overrides. 6 = retail width.
	static const Int s_dia = getenv("GENERALS42_GROUPDIA") ? atoi(getenv("GENERALS42_GROUPDIA")) : 10;
	return s_dia;
}

// GENERALS42_NOCORRIDOR: skip the shared-corridor column movers on a group move. Their
// AI_FOLLOW_PATH follower discipline makes each unit fight to rejoin its assigned lane and
// permanently freezes dense convoys (benched 6/30 frozen on the user's own plain maneuver).
// With this on, every unit paths individually instead (retail destination selection is
// unchanged). NOTE: this bypasses friend_computeGroundPath, so GENERALS42_GROUPDIA has no
// effect while NOCORRIDOR is set — the two are mutually exclusive.
static Bool groupNoCorridor()
{
	static const Bool s_nc = (getenv("GENERALS42_NOCORRIDOR") != nullptr);
	return s_nc;
}

// GENERALS42_FANWIDE: widen the corridor column fan into a group-scaled band. Retail fans
// vehicles into 2-3 columns at ~+/-15wu; this spreads them across many lanes sized to the
// group (lanes ~= sqrt(N), capped at FANWIDE), so 30 tanks travel as a wide motorway instead
// of a 3-lane queue. Each lane offset is CLAMPED to the local clear width (clearCellForDiameter)
// at every corridor node, so the band fans out in open ground and smoothly CONVERGES to
// single/double file at a bridge or wall-gap (converge, not stick) then re-fans after.
// FANWIDE = the max lane count (0 = off = retail 2-3 columns).
// GENERALS42_ARRIVE: group units settle into a filled blob and lock in place (SETTLED, no moveAllies
// shoving) instead of a 1D line with a destination scrum. REDESIGNED (far-fill): each unit aims at
// the FAR EDGE of the zone in its lane and stacks behind whoever arrives first, so the blob fills
// far-to-near with no cross-formation jockeying; a generous acceptance zone lets stalled units park
// early. Replaces the rigid per-unit slot grid that made rear units cross the formation (+20s
// settle, 1.3-1.8x wander). =0 falls back to the 1D fan spread + retail arrival.
static Bool getGroupArrival()
{
	// Default ON: the far-fill blob arrival. GENERALS42_ARRIVE=0 reverts to the
	// 1D fan spread + retail arrival.
	static const Bool s_on = !getenv("GENERALS42_ARRIVE") || atoi(getenv("GENERALS42_ARRIVE")) != 0;
	return s_on && Stance::behaviourChangesApply();
}


// GENERALS42_GROUPLOG=1 (test hook, print-only): report every corridor group move — the group
// path the pathfinder returned (raw/optimized node counts, length), the bail in the column
// movers, and the fan geometry (lanes, band half-width, the group's own lateral half-spread).
#ifdef SAGE_TEST_HOOKS
static Bool groupLogOn()
{
	static const Bool s_on = (getenv("GENERALS42_GROUPLOG") != nullptr);
	return s_on;
}
static void groupLogPath(const char* tag, Path* path, Int members, const Coord3D* center, const Coord3D* pos)
{
	if (!groupLogOn()) return;
	Int raw = 0, opt = 0;
	if (path) {
		for (PathNode* n = path->getFirstNode(); n; n = n->getNext()) raw++;
		for (PathNode* n = path->getFirstNode(); n; n = n->getNextOptimized()) opt++;
	}
	Real dist = (Real)sqrt(sqr(pos->x - center->x) + sqr(pos->y - center->y));
	fprintf(stderr, "[GROUPLOG] f%d %s members=%d from=(%.0f,%.0f) to=(%.0f,%.0f) dist=%.0f path=%d rawNodes=%d optNodes=%d\n",
		TheGameLogic->getFrame(), tag, members, center->x, center->y, pos->x, pos->y, dist, path ? 1 : 0, raw, opt);
}
#else
static inline Bool groupLogOn() { return false; }
static inline void groupLogPath(const char*, Path*, Int, const Coord3D*, const Coord3D*) {}
#endif


// Corridor clusters (default ON; GENERALS42_NOCLUSTER=1 = one corridor from the whole group's
// centroid, the old behaviour). A group move computes ONE ground path from the group centroid and
// hands every vehicle the corridor from its first node, so a selection made of clumps far apart
// (an army gathered from three corners of the map) sends the far clumps to the corridor start
// first, the wrong way, and then back through the jam. Members are grouped by position (greedy nearest centre, join distance
// CLUSTER_JOIN_WU; clumps smaller than CLUSTER_MIN_UNITS merge into the nearest clump) and each
// cluster gets its own corridor from its own centre.
// Corridor size cap (GENERALS42_CORRIDORMAX=<n>, default 64): above this many units in the
// order (all clusters together), each vehicle keeps its far-fill anchor and arrival zone (the blob still fills in
// arrival order with the wide "good enough" zone) but gets no corridor waypoints — it paths to
// its anchor on its own instead of following its lane through every corridor node. Following a
// lane is faster up to about that size; above it the lanes stall at narrow places, and neither a
// wider band nor two corridors for one order changes that.
static Bool groupClusterOn()
{
	static const Bool s_on = (getenv("GENERALS42_NOCLUSTER") == nullptr);
	return s_on && Stance::behaviourChangesApply();
}
static Int groupCorridorMaxUnits()
{
	if (!Stance::behaviourChangesApply()) return INT_MAX;   // no cap in the original game
	static const Int s_max = getenv("GENERALS42_CORRIDORMAX") ? atoi(getenv("GENERALS42_CORRIDORMAX")) : 64;
	return s_max;
}
// The waves are there because tanks jam in narrow places. Soldiers walk through one another: an
// order of soldiers only goes at once.
static Bool onlySoldiers( const std::list<Object *>& members )
{
	for (std::list<Object *>::const_iterator i = members.begin(); i != members.end(); ++i)
		if (!(*i)->isKindOf( KINDOF_INFANTRY )) return FALSE;
	return TRUE;
}
static const Real CLUSTER_JOIN_WU = 400.0f;
static const Int  CLUSTER_MIN_UNITS = 4;

// Deterministic: walks m_memberList in order, positions only.
static void buildMoveClusters(const std::list<Object *>& members, std::vector<std::vector<Object *> >& clusters)
{
	clusters.clear();
	std::vector<Coord2D> centres;
	std::vector<Coord2D> sums;
	for (std::list<Object *>::const_iterator i = members.begin(); i != members.end(); ++i)
	{
		Object* obj = *i;
		const Coord3D* pos = obj->getPosition();
		Int best = -1;
		Real bestD = CLUSTER_JOIN_WU * CLUSTER_JOIN_WU;
		for (size_t c = 0; c < centres.size(); ++c)
		{
			Real dx = pos->x - centres[c].x, dy = pos->y - centres[c].y;
			Real d = dx * dx + dy * dy;
			if (d < bestD) { bestD = d; best = (Int)c; }
		}
		if (best < 0)
		{
			clusters.push_back(std::vector<Object *>());
			Coord2D c0 = { pos->x, pos->y };
			centres.push_back(c0);
			sums.push_back(c0);
			best = (Int)clusters.size() - 1;
		}
		else
		{
			sums[best].x += pos->x;
			sums[best].y += pos->y;
			centres[best].x = sums[best].x / (Real)(clusters[best].size() + 1);
			centres[best].y = sums[best].y / (Real)(clusters[best].size() + 1);
		}
		clusters[best].push_back(obj);
	}
	// fold small clumps into the nearest large one
	for (size_t c = 0; c < clusters.size(); )
	{
		if ((Int)clusters[c].size() >= CLUSTER_MIN_UNITS || clusters.size() == 1) { ++c; continue; }
		Int best = -1; Real bestD = 0;
		for (size_t o = 0; o < clusters.size(); ++o)
		{
			if (o == c || (Int)clusters[o].size() < CLUSTER_MIN_UNITS) continue;
			Real dx = centres[o].x - centres[c].x, dy = centres[o].y - centres[c].y;
			Real d = dx * dx + dy * dy;
			if (best < 0 || d < bestD) { bestD = d; best = (Int)o; }
		}
		if (best < 0) { ++c; continue; }   // nothing large enough to join: keep it
		clusters[best].insert(clusters[best].end(), clusters[c].begin(), clusters[c].end());
		clusters.erase(clusters.begin() + c);
		centres.erase(centres.begin() + c);
		sums.erase(sums.begin() + c);
	}
}


// Move waves (DEFAULT ON; GENERALS42_WAVES=0 turns them off, giving the whole order at once with
// far-fill anchors and no lane following). A player group move above the corridor cap is sorted
// nearest-to-goal and cut into waves of GENERALS42_WAVESIZE (40) units, released
// GENERALS42_WAVEGAP (60) frames apart; the first wave moves now as an ordinary lane group, the
// rest are queued on TheAI. A later order for any of the waiting units drops them from their wave.
// Their cost: a queued wave stands idle at first, and the order is cut by POSITION, so an army
// whose unit types stand apart gets waves sorted by type, and the fast half queues behind the
// slow half.
static Bool groupWavesOn()
{
	// default ON with lane-drop (AIStates.cpp): waves of lane groups, a jammed follower goes free
	static const Bool s_on = !(getenv("GENERALS42_WAVES") != nullptr && atoi(getenv("GENERALS42_WAVES")) == 0);
	return s_on && Stance::behaviourChangesApply();
}
static Int groupWaveSize()
{
	static const Int s_n = getenv("GENERALS42_WAVESIZE") ? atoi(getenv("GENERALS42_WAVESIZE")) : 40;
	return s_n > 1 ? s_n : 40;
}
static Int groupWaveGap()
{
	static const Int s_f = getenv("GENERALS42_WAVEGAP") ? atoi(getenv("GENERALS42_WAVEGAP")) : 60;
	return s_f > 0 ? s_f : 150;
}
// Narrow the member list for the rest of a call and put it back on every exit path.
struct MemberListScope
{
	AIGroup* g; std::list<Object *> saved; UnsignedInt savedSize;
	MemberListScope(AIGroup* group) : g(group), saved(group->m_memberList), savedSize(group->m_memberListSize) {}
	~MemberListScope() { g->m_memberList = saved; g->m_memberListSize = savedSize; g->m_dirty = true; }
};

static Int getFanWideLanes(Int numUnits)
{
	if (!Stance::behaviourChangesApply()) return 0;   // the original game's two or three columns
	static const Bool s_hasEnv = (getenv("GENERALS42_FANWIDE") != nullptr);
	static const Int  s_forced = s_hasEnv ? atoi(getenv("GENERALS42_FANWIDE")) : 0;
	if (s_hasEnv) return s_forced;   // GENERALS42_FANWIDE: 0 = off (retail 3-column), N = forced lanes
	// Auto (default): lane count scales with the group — ~5 units/lane — so 30 tanks make ~6 lanes,
	// 40 make ~8, a handful stay tight. Capped at 12 (terrain rarely holds a wider band anyway).
	Int lanes = (Int)((numUnits / 5.0f) + 0.5f);
	if (lanes < 2) lanes = 2;
	if (lanes > 12) lanes = 12;
	return lanes;
}

//-------------------------------------------------------------------------------------------------
// Internal function for moving a group of infantry as a column.
//

/**
 * Move to given position(s)
 */

Bool AIGroup::friend_computeGroundPath( const Coord3D *pos, CommandSourceType cmdSource )

{

	if (m_dirty)
		recompute();

	std::list<Object *>::iterator i;
	// compute current centroid of the team
	Coord3D center;
	Coord2D min;
	Coord2D max;
	Real dx, dy;

	if (TheGlobalData->m_debugAI==AI_DEBUG_TERRAIN) return false;

	Bool closeEnough = false;
	getMinMaxAndCenter( &min, &max, &center );
	Real distSqr = 4*sqr(TheAI->getAiData()->m_distanceRequiresGroup);

	Int numInfantry = 0;
	Int numVehicles = 0;
	Object *centerVehicle = nullptr;
	Real distSqrCenterVeh = distSqr*10;
	for( i = m_memberList.begin(); i != m_memberList.end(); ++i )
	{
		Object *obj = (*i);
		TheAI->pathfinder()->removeGoal(obj);
		if (obj->isDisabledByType( DISABLED_HELD ) )
		{
			continue; // don't bother telling the occupants to move.
		}
		if( obj->getAI()==nullptr )
		{
			continue;
		}
		if( obj->isKindOf( KINDOF_INFANTRY ) )
		{
 			numInfantry++;
		} else if (obj->isKindOf( KINDOF_VEHICLE)) {
			if (obj->isKindOf(KINDOF_AIRCRAFT)) {
				continue;
			}
			numVehicles++;
		} else {
			continue;
		}
		// Note - we are getting the closest of ANY type of unit for later testing intentionally. jba.
		Coord3D unitPos = *((*i)->getPosition());

		dx = unitPos.x-pos->x;
		dy = unitPos.y-pos->y;
		if (dx*dx+dy*dy<distSqr) {
			distSqr = dx*dx+dy*dy;
		}

		// find object closest to the center.
		dx = unitPos.x-center.x;
		dy = unitPos.y-center.y;
 		if (centerVehicle==nullptr || dx*dx+dy*dy<distSqrCenterVeh) {
			centerVehicle = (*i);
			distSqrCenterVeh = dx*dx+dy*dy;
		}
	}

	if(centerVehicle==nullptr) return false;
	// Retro42 channel move: a shift — the destination is nearer than the group is wide (see
	// friend_moveAlongChannel). Its members drive straight to their places wherever the ground
	// lets them; the route is the way of those it does not let, the members with no straight
	// line to the destination. So the route is laid for them: from the one of them nearest
	// their own middle, and carried back over them only. (Laid from the middle of the whole
	// group, which may stand on both sides of an obstacle, the route starts wherever that
	// middle happens to fall, and the members who need it stand beside it or behind it.)
	std::set<Object *> walled;
	m_shiftOrder = false;
	m_shiftWalled.clear();
	{
		static const Bool s_shift = !channelRuleOff( "shift" );
		static const Bool s_shiftRoute = !channelRuleOff( "shiftroute" );
		if (groupMovementOn() && s_shift)
		{
			Real extent2 = 0.0f;
			Int ground = 0;
			for( i = m_memberList.begin(); i != m_memberList.end(); ++i )
			{
				Object *obj = (*i);
				if (obj->isDisabledByType( DISABLED_HELD ) || obj->getAI() == nullptr)
					continue;
				if (!obj->isKindOf( KINDOF_VEHICLE ) || obj->isKindOf( KINDOF_AIRCRAFT ))
					continue;
				++ground;
				const Real e2 = sqr( obj->getPosition()->x - center.x ) + sqr( obj->getPosition()->y - center.y );
				if (e2 > extent2) extent2 = e2;
			}
			if (ground > 1 && sqr( pos->x - center.x ) + sqr( pos->y - center.y ) < 4.0f * extent2)
			{
				m_shiftOrder = true;
				Coord3D wc;
				wc.x = wc.y = wc.z = 0.0f;
				for( i = m_memberList.begin(); i != m_memberList.end(); ++i )
				{
					Object *obj = (*i);
					if (obj->isDisabledByType( DISABLED_HELD ) || obj->getAI() == nullptr)
						continue;
					if (!obj->isKindOf( KINDOF_VEHICLE ) || obj->isKindOf( KINDOF_AIRCRAFT ))
						continue;
					if (TheAI->pathfinder()->isLinePassable( obj, obj->getAI()->getLocomotorSet().getValidSurfaces(), obj->getLayer(),
							*obj->getPosition(), *pos, false, true ))
						continue;
					walled.insert( obj );
					m_shiftWalled.push_back( obj->getID() );
					wc.x += obj->getPosition()->x;
					wc.y += obj->getPosition()->y;
				}
				// (GENERALS42_CHANOFF=shiftroute: the route of any order, from the middle of the whole group)
				if (!s_shiftRoute)
					walled.clear();
				if (!walled.empty())
				{
					wc.x /= (Real)walled.size();
					wc.y /= (Real)walled.size();
					Real best2 = 1.0e30f;
					for (std::set<Object *>::iterator w = walled.begin(); w != walled.end(); ++w)
					{
						const Real d2 = sqr( (*w)->getPosition()->x - wc.x ) + sqr( (*w)->getPosition()->y - wc.y );
						// (equal distances go to the lower id: the set is ordered by address, which is not the same on every machine)
						if (d2 < best2 || (d2 == best2 && (*w)->getID() < centerVehicle->getID())) { best2 = d2; centerVehicle = *w; }
					}
				}
			}
		}
	}
	center = *centerVehicle->getPosition();

	dx = max.x - min.x;
	dy = max.y - min.y;
	if (dx*dx + dy*dy > sqr(TheAI->getAiData()->m_distanceRequiresGroup)) {
		distSqr = dx*dx+dy*dy;
	}
	if (distSqr < sqr(TheAI->getAiData()->m_minDistanceForGroup)) {
		return false;
	}
	if (distSqr>sqr(TheAI->getAiData()->m_distanceRequiresGroup)) {
		closeEnough = true;
	}
	if (numInfantry>6) {
		closeEnough = true;
	}
	if (numVehicles>4) {
		closeEnough = true;
	}

	if (!closeEnough) {
		Bool isPassable = true;
		// see if all units have an unobstructed path to the center.
		// If so, then they are close enough.
		for( i = m_memberList.begin(); i != m_memberList.end(); ++i )
		{
			Object *obj = (*i);
			if (!obj->isKindOf(KINDOF_INFANTRY)) {
				continue;
			}
			AIUpdateInterface *ai = (*i)->getAIUpdateInterface();
			if (ai)
			{
				if (!TheAI->pathfinder()->isLinePassable(obj,
								ai->getLocomotorSet().getValidSurfaces(), obj->getLayer(), *obj->getPosition(),
								center, false, true)) {
					isPassable = false;
				}
			}
		}
		if (isPassable) closeEnough = true;
	}
	if (!closeEnough) return false;

	// (Beginning the route at the member farthest from the destination instead of the centre vehicle
	// was measured: where the army stands round a building it halves the members cut off behind the
	// route's first point and the driving against the column that follows, but the route then runs
	// along one edge of the army instead of through its middle, and on three other maps units were
	// lost by the dozen and the march took a fifth to a half longer. Not kept. The members behind
	// the first point need the channel carried back over them, not the route moved to them.)
	m_groundPath = TheAI->pathfinder()->findGroundPath(&center, pos, getGroupPathDiameter(), false);
	if (m_groundPath == nullptr && groupMovementOn() && centerVehicle->getAI() != nullptr)
	{
		// a click on a building: the route goes to the nearest ground beside it
		Coord3D beside = *pos;
		if (TheAI->pathfinder()->adjustToPossibleDestination( centerVehicle, centerVehicle->getAI()->getLocomotorSet(), &beside ))
			m_groundPath = TheAI->pathfinder()->findGroundPath(&center, &beside, getGroupPathDiameter(), false);
	}
	groupLogPath("computeGroundPath", m_groundPath, (Int)m_memberList.size(), &center, pos);
	// The channel: the route resampled with its clear width measured perpendicular to travel.
	// Built for the centre vehicle's locomotor and sized to this order's footprint.
	m_channel.clear();
	if (m_groundPath != nullptr && centerVehicle->getAI() != nullptr)
	{
		m_channel.build( m_groundPath, centerVehicle->getAI()->getLocomotorSet().getValidSurfaces(),
						 centerVehicle->getCrusherLevel() > 0,
						 2.0f * centerVehicle->getGeometryInfo().getBoundingCircleRadius(),
						 numVehicles + numInfantry );
		// GENERALS42_LEADBACK (default 1, 0 = off): a member standing BEHIND the route's first node has no
		// channel under it. The channel is carried back along the first segment's direction, but
		// where that segment is a short jog round an obstacle the direction does not point at the
		// army's rear and the extension stops at the obstacle. When a ground vehicle of the order
		// still projects behind the channel's start by more than its own length, the way from the
		// rearmost such member to the centre vehicle is found and the channel is rebuilt with it in
		// front: the route itself is where it was, and it now begins behind every member. Where no
		// member is behind the start nothing changes.
		static const Bool s_leadBack = channelSwitch( "GENERALS42_LEADBACK", 1.0f ) != 0.0f;
		if (s_leadBack && m_channel.isValid())
		{
			const Real unitDia = 2.0f * centerVehicle->getGeometryInfo().getBoundingCircleRadius();
			Object *rear = nullptr;
			Real rearS = -unitDia;
			Real frontS = -1.0e30f;
			for( i = m_memberList.begin(); i != m_memberList.end(); ++i )
			{
				Object *obj = (*i);
				if (obj->isDisabledByType( DISABLED_HELD ) || obj->getAI() == nullptr)
					continue;
				if (!obj->isKindOf( KINDOF_VEHICLE ) || obj->isKindOf( KINDOF_AIRCRAFT ))
					continue;
				// (a shift: the route is the way of the members with no straight line only)
				if (!walled.empty() && walled.count( obj ) == 0)
					continue;
				const ChannelCoord cc = m_channel.project( *obj->getPosition(), -1 );
				if (cc.s < rearS)
				{
					rearS = cc.s;
					rear = obj;
				}
				if (cc.s > frontS)
					frontS = cc.s;
			}
			if (rear != nullptr)
			{
				// The lead ends on the route abreast of the army's foremost member: within the ground
				// the army covers the channel is the way from its rear to its front, and the route
				// takes over where the army ends. Ending it at the centre vehicle, the way from the
				// rear can reach that vehicle from the far side and the channel turns back on itself
				// there. (GENERALS42_CHANOFF=leadfront ends it at the centre vehicle.)
				static const Bool s_leadFront = !channelRuleOff( "leadfront" );
				Coord3D join = center;
				Bool joinAhead = false;
				const ChannelCoord c0 = m_channel.project( center, -1 );
				if (s_leadFront && frontS > c0.s + unitDia && frontS < m_channel.length() - unitDia)
				{
					PathfindLayerEnum joinLayer = LAYER_GROUND;
					m_channel.pointAt( frontS, 0.0f, &join, &joinLayer );
					join.z = TheTerrainLogic->getLayerHeight( join.x, join.y, joinLayer );
					joinAhead = true;
				}
				Path *lead = TheAI->pathfinder()->findGroundPath( rear->getPosition(), &join, getGroupPathDiameter(), false );
				if (lead != nullptr)
				{
					m_channel.clear();
					m_channel.build( m_groundPath, centerVehicle->getAI()->getLocomotorSet().getValidSurfaces(),
									 centerVehicle->getCrusherLevel() > 0, unitDia, numVehicles + numInfantry, lead, joinAhead ? &join : nullptr );
					deleteInstance( lead );
				}
			}
		}
#ifdef SAGE_TEST_HOOKS
		m_channel.log("computeGroundPath", (Int)m_memberList.size());
#endif
	}
	return m_groundPath!=nullptr;

}

// Retro42 group movement: channel move (work in progress, opt-in with GENERALS42_CHANNEL=1;
// the default is the corridor, waves and per-unit paths). One channel per order; every ground
// vehicle steers along it by the headway rule (AIChannelMove.cpp). Infantry and units the
// channel cannot take stay on the per-unit path below. Orders given in the menu's background
// battle or in a scripted cinematic keep the per-unit paths their scenes were made with.
Bool AIGroup::friend_drivesInChannel( Object *obj )
{
	AIUpdateInterface *ai = obj->getAIUpdateInterface();
	return ai != nullptr && obj->isKindOf( KINDOF_VEHICLE ) && !obj->isKindOf( KINDOF_AIRCRAFT )
		&& !obj->isKindOf( KINDOF_IMMOBILE ) && !obj->isDisabledByType( DISABLED_HELD )
		&& obj->isMobile() && ai->isDoingGroundMovement();
}

// (only: the members that move, where not all are to)
Bool AIGroup::friend_moveAlongChannel( const Coord3D *pos, CommandSourceType cmdSource, std::set<Object *>& handled, const std::set<Object *> *only )
{
	std::vector<Object *> movers;
	for (std::list<Object *>::iterator i = m_memberList.begin(); i != m_memberList.end(); ++i)
	{
		Object *obj = *i;
		if (friend_drivesInChannel( obj ) && (only == nullptr || only->count( obj ) != 0))
			movers.push_back( obj );
	}
	if (movers.size() < 2)
		return false;
	// The same order again: every mover is a member of one order that is still under way (it
	// moves on it, is on its way back to it, or stands parked as its member), that order has no
	// other members, and its goal is within one place of the new one. Then nothing is new: the
	// route, the places and what each member has decided stay as they are. An order that is laid
	// again deals its places out again, and members already steering to a place get another.
	// (GENERALS42_SAMEORDER=0: every order is a new order.)
	{
		static const Bool s_same = getenv("GENERALS42_SAMEORDER") == nullptr || atoi( getenv("GENERALS42_SAMEORDER") ) != 0;
		const UnsignedInt id = movers[0]->getAIUpdateInterface()->getChannelID();
		Bool same = s_same && id != 0;
		Int underWay = 0;
		Real pitch = 0.0f;
		for (size_t m = 0; same && m < movers.size(); ++m)
		{
			AIUpdateInterface *ai = movers[m]->getAIUpdateInterface();
			if (ai->getChannelID() != id) same = false;
			else if (ai->getAIStateType() == AI_CHANNEL_MOVE || ai->getChannelRejoin()) ++underWay;
			else if (!ai->isIdle()) same = false;
			const Real dia = 2.0f * movers[m]->getGeometryInfo().getBoundingCircleRadius();
			if (dia > pitch) pitch = dia;
		}
		AI::MoveChannel *mc = (same && underWay > 0) ? TheAI->findMoveChannel( id ) : nullptr;
		if (mc != nullptr && mc->members == (Int)movers.size()
				&& sqr( mc->goal.x - pos->x ) + sqr( mc->goal.y - pos->y ) <= sqr( pitch ))
		{
			// Given again within a second, the order is urgent (AI.cpp, orderHasWay).
			// (GENERALS42_URGENT_FRAMES: the time, in logic frames; default 30.)
			static const Int s_urgentFrames = getenv("GENERALS42_URGENT_FRAMES") != nullptr ? atoi( getenv("GENERALS42_URGENT_FRAMES") ) : 30;
			const UnsignedInt now = TheGameLogic->getFrame();
			if ((Int)(now - mc->orderFrame) <= s_urgentFrames && !mc->urgent)
			{
				mc->urgent = true;
				TheAI->orderBecameUrgent( mc );
			}
			mc->orderFrame = now;
#ifdef SAGE_TEST_HOOKS
			if (getenv("GENERALS42_CHANLOG") != nullptr)
				fprintf(stderr, "[SAMEORDER] f%d ch=%u members=%d under way %d urgent %d\n", (Int)now, id, mc->members, underWay, mc->urgent ? 1 : 0);
#endif
			for (size_t m = 0; m < movers.size(); ++m)
				handled.insert( movers[m] );
			return true;
		}
	}
	if (!friend_computeGroundPath( pos, cmdSource ))
		return false;
	if (!m_channel.isValid())
		return false;
	const UnsignedInt id = TheAI->registerMoveChannel( m_channel, *pos, (Int)movers.size() );
	{
		// stop points: one per mover, spaced by the largest mover's visible size
		Real pitch = 0.0f;
		for (size_t m = 0; m < movers.size(); ++m)
		{
			const Real dia = 2.0f * movers[m]->getGeometryInfo().getBoundingCircleRadius();
			if (dia > pitch) pitch = dia;
		}
		AI::MoveChannel *mc = TheAI->findMoveChannel( id );
		if (mc != nullptr)
		{
			m_channel.buildStopPoints( (Int)movers.size(), pitch, mc->points );
#ifdef SAGE_TEST_HOOKS
			if (groupLogOn())
				for (size_t k = 0; k < mc->points.size(); ++k)
					fprintf(stderr, "[STOPPT] ch=%u k=%d s=%.0f t=%.0f\n", id, (Int)k, mc->points[k].s, mc->points[k].t);
#endif
		}
	}
	// Each member's PREFERRED file for the move: a fraction of the usable width on its side of
	// the route (-1..1) from its lateral rank in the order. A unit moves to that file whenever
	// it is empty ahead, so the order spreads over whatever width the channel has instead of
	// platooning in the files the start squeezed it into; a blocked file is still left by the
	// ordinary file scan.
	std::vector<std::pair<Real, Object *> > byT;
	Real widest = 0.0f;
	for (size_t m = 0; m < movers.size(); ++m)
	{
		const ChannelCoord cc = m_channel.project( *movers[m]->getPosition(), -1 );
		byT.push_back( std::make_pair( cc.t, movers[m] ) );
		const Real wm = 2.0f * movers[m]->getGeometryInfo().getMinorRadius();
		if (wm > widest) widest = wm;
	}
	std::stable_sort( byT.begin(), byT.end(), firstIsLess );   // by lateral position, then list order
	(void)widest;
	for (size_t m = 0; m < byT.size(); ++m)
	{
		Object *obj = byT[m].second;
		const Real frac = -1.0f + (2.0f * (Real)m + 1.0f) / (Real)byT.size();
		TheAI->pathfinder()->removeGoal( obj );
		obj->setFormationID( NO_FORMATION_ID );
		obj->getAIUpdateInterface()->aiMoveAlongChannel( id, pos, cmdSource, frac, TRUE );
		if (obj->getAIUpdateInterface()->getChannelID() != id)
			continue;   // it did not take the order
		// where it starts: the exit rule holds a tank that has not yet moved a length from here
		obj->getAIUpdateInterface()->setChannelStartS( m_channel.project( *obj->getPosition(), -1 ).s );
	}
	// A shift: the destination is nearer than the group is wide. No member has a road to drive
	// before the layout — the layout is beside or among them — so the order is not a column
	// arriving at a destination but a body changing its place. Every member gets its stop point
	// now, by the one assignment that is nearest to moving the whole group by one vector (the
	// least total squared difference between where a member stands in the group and where its
	// point lies in the layout), and drives straight to it (AIChannelMove.cpp). Neighbours stay
	// neighbours and the ways run side by side. (Claimed one by one as on a road, the points go
	// to whoever updates first, the ways cross, and members beside or beyond the short route
	// have no place on it at all.)
	// (GENERALS42_CHANOFF=shift: every order is a road.)
	{
		static const Bool s_shift = !channelRuleOff( "shift" );
		AI::MoveChannel *mc = TheAI->findMoveChannel( id );
		const Int n = (Int)byT.size();
		if (s_shift && mc != nullptr && n > 1 && (Int)mc->points.size() == n)
		{
			std::vector<Coord3D> up( n ), pp( n );
			Coord3D uc, pc;
			uc.x = uc.y = uc.z = pc.x = pc.y = pc.z = 0.0f;
			for (Int k = 0; k < n; ++k)
			{
				up[k] = *byT[k].second->getPosition();
				m_channel.pointAt( mc->points[k].s, mc->points[k].t, &pp[k] );
				uc.x += up[k].x; uc.y += up[k].y; pc.x += pp[k].x; pc.y += pp[k].y;
			}
			uc.x /= (Real)n; uc.y /= (Real)n; pc.x /= (Real)n; pc.y /= (Real)n;
			Real extent2 = 0.0f;
			for (Int k = 0; k < n; ++k)
			{
				const Real e2 = sqr( up[k].x - uc.x ) + sqr( up[k].y - uc.y );
				if (e2 > extent2) extent2 = e2;
			}
			if (m_shiftOrder)
			{
				// the assignment problem, by the Hungarian method with potentials (1-based arrays)
				std::vector<Real> pu( n + 1, 0.0f ), pv( n + 1, 0.0f ), minv( n + 1 );
				std::vector<Int> match( n + 1, 0 ), way( n + 1, 0 );
				std::vector<char> used( n + 1 );
				for (Int i = 1; i <= n; ++i)
				{
					match[0] = i;
					Int j0 = 0;
					std::fill( minv.begin(), minv.end(), 1.0e30f );
					std::fill( used.begin(), used.end(), 0 );
					do
					{
						used[j0] = 1;
						const Int i0 = match[j0];
						Real delta = 1.0e30f;
						Int j1 = 0;
						for (Int j = 1; j <= n; ++j)
						{
							if (used[j]) continue;
							const Real cost = sqr( (up[i0 - 1].x - uc.x) - (pp[j - 1].x - pc.x) ) + sqr( (up[i0 - 1].y - uc.y) - (pp[j - 1].y - pc.y) );
							const Real cur = cost - pu[i0] - pv[j];
							if (cur < minv[j]) { minv[j] = cur; way[j] = j0; }
							if (minv[j] < delta) { delta = minv[j]; j1 = j; }
						}
						for (Int j = 0; j <= n; ++j)
						{
							if (used[j]) { pu[match[j]] += delta; pv[j] -= delta; }
							else minv[j] -= delta;
						}
						j0 = j1;
					} while (match[j0] != 0);
					do
					{
						const Int j1 = way[j0];
						match[j0] = match[j1];
						j0 = j1;
					} while (j0 != 0);
				}
				// ... and the point is the member's from now only where the member has a straight
				// line over the ground to the destination. A member without one takes the road, and
				// arrives at the layout in the order of the road, not in the order it stood in:
				// given its point now, it would find the way to it closed by members that came off
				// the road before it and parked. Its point stays free, and it claims one when it
				// arrives, the farthest first, as on any road.
				// (GENERALS42_CHANOFF=shiftclaim: every member keeps the point given here.)
				static const Bool s_shiftClaim = !channelRuleOff( "shiftclaim" );
				Int kept = 0;
				for (Int j = 1; j <= n; ++j)
				{
					Object *obj = byT[match[j] - 1].second;
					if (obj->getAIUpdateInterface()->getChannelID() != id) continue;
					if (s_shiftClaim && std::find( m_shiftWalled.begin(), m_shiftWalled.end(), obj->getID() ) != m_shiftWalled.end())
						continue;
					++kept;
					mc->points[j - 1].owner = obj->getID();
					obj->getAIUpdateInterface()->setChannelPoint( j - 1 );
					obj->getAIUpdateInterface()->setChannelTarget( mc->points[j - 1].t );
				}
				mc->shift = true;
#ifdef SAGE_TEST_HOOKS
				if (groupLogOn())
					fprintf(stderr, "[SHIFT] f%d ch=%u members=%d straight=%d trip=%.0f extent=%.0f\n", (Int)TheGameLogic->getFrame(), id, n, kept,
						(Real)sqrt( sqr( pc.x - uc.x ) + sqr( pc.y - uc.y ) ), (Real)sqrt( extent2 ));
#endif
			}
		}
	}
	for (size_t m = 0; m < byT.size(); ++m)
		handled.insert( byT[m].second );
#ifdef SAGE_TEST_HOOKS
	if (groupLogOn())
		fprintf(stderr, "[GROUPLOG] f%d channelMove id=%u members=%d of %d to=(%.0f,%.0f) len=%.0f\n",
			TheGameLogic->getFrame(), id, (Int)movers.size(), (Int)m_memberList.size(), pos->x, pos->y, m_channel.length());
#endif
	return true;
}

static void clampToMap(Coord3D *dest, PlayerType pt)
// Clamps to the player's current visible map area. jba. [8/28/2003]
{
	Region3D extent;
	if (pt==PLAYER_COMPUTER) {
		// AI gets to operate inside the pathable shrouded area. [8/28/2003]
		TheTerrainLogic->getMaximumPathfindExtent(&extent);
	} else {
		// Human player has to stay within the visible map.
		TheTerrainLogic->getExtent(&extent);
	}

	extent.hi.x -= PATHFIND_CELL_SIZE_F;
	extent.hi.y -= PATHFIND_CELL_SIZE_F;
	extent.lo.x += PATHFIND_CELL_SIZE_F;
	extent.lo.y += PATHFIND_CELL_SIZE_F;
	if (!extent.isInRegionNoZ(*dest)) {
		// clamp to in region. [8/28/2003]
		if (dest->x < extent.lo.x) {
			dest->x = extent.lo.x;
		}
		if (dest->y < extent.lo.y) {
			dest->y = extent.lo.y;
		}
		if (dest->x > extent.hi.x) {
			dest->x = extent.hi.x;
		}
		if (dest->y > extent.hi.y) {
			dest->y = extent.hi.y;
		}
	}
}

//-------------------------------------------------------------------------------------------------
// Internal function for moving a group of infantry as a column.
//

/**
 * Move to given position(s)
 */
Bool AIGroup::friend_moveInfantryToPos( const Coord3D *pos, CommandSourceType cmdSource )

{
	if (m_groundPath==nullptr) return false;

	Int numColumns = 3;
	Int halfNumColumns = numColumns/2;
	Real dx, dy;
	Coord3D center;
	if (!getCenter( &center )) return false;

	// Get the start & end vectors for the path.
	Coord3D startPoint = *m_groundPath->getFirstNode()->getPosition();
	Real farEnoughSqr = sqr(PATH_DIAMETER_IN_CELLS*PATHFIND_CELL_SIZE_F);
	PathNode *startNode = nullptr;
	PathNode *node;
	for (node = m_groundPath->getFirstNode(); node; node=node->getNextOptimized()) {
		dx = node->getPosition()->x - startPoint.x;
		dy = node->getPosition()->y - startPoint.y;
		if (dx*dx+dy*dy>farEnoughSqr) {
			startNode = node;
			break;
		}
	}
	Coord3D endPoint = *m_groundPath->getLastNode()->getPosition();
	PathNode *endNode = nullptr;
	for (node = m_groundPath->getFirstNode(); node; node=node->getNextOptimized()) {
		Real dx = node->getPosition()->x - endPoint.x;
		Real dy = node->getPosition()->y - endPoint.y;
		if (dx*dx+dy*dy>farEnoughSqr) {
			endNode = node;
		}
	}
	if (startNode==nullptr || endNode==nullptr) {
		groupLogPath(startNode == nullptr ? "infantryBail(noStartNode)" : "infantryBail(noEndNode)", m_groundPath, (Int)m_memberList.size(), &center, pos);
		deleteInstance(m_groundPath);
		m_groundPath = nullptr;
		return false;
	}

	Coord2D startVector;
	startVector.x = startNode->getPosition()->x - startPoint.x;
	startVector.y = startNode->getPosition()->y - startPoint.y;
	startVector.normalize();

	Coord2D endVector;
	endVector.x = endPoint.x - endNode->getPosition()->x;
	endVector.y = endPoint.y - endNode->getPosition()->y;
	endVector.normalize();

	Coord2D startVectorNormal;
	startVectorNormal.x = -startVector.y;
	startVectorNormal.y = startVector.x;
	startVectorNormal.normalize();

	Coord2D endVectorNormal;
	endVectorNormal.x = -endVector.y;
	endVectorNormal.y = endVector.x;
	endVectorNormal.normalize();

	Bool useEndVector = false;
	Int unitsToPath = 0;
	// Move.
	MemoryPoolObjectHolder iterHolder;
	SimpleObjectIterator *iter = newInstance(SimpleObjectIterator);
	iterHolder.hold(iter);
	MemoryPoolObjectHolder iterHolder2;
	SimpleObjectIterator *iter2 = newInstance(SimpleObjectIterator);
	iterHolder2.hold(iter2);
	std::list<Object *>::iterator i;
	PlayerType controllingPlayerType = PLAYER_COMPUTER;
	for( i = m_memberList.begin(); i != m_memberList.end(); ++i )
	{
		if ((*i)->isDisabledByType( DISABLED_HELD ) )
		{
			continue; // don't bother telling the occupants to move.
		}
		if( !(*i)->isKindOf( KINDOF_INFANTRY ) )
		{
			continue;
		}
		if( (*i)->getAI()==nullptr )
		{
			continue;
		}
		if ( (*i)->isKindOf( KINDOF_MOB_NEXUS ) )
		{
			return FALSE;// means I did NOT do a column group pathfind,
			//so the nexus will have a far-away goal position for the mobsters to aim at
		}
		if ((*i)->getControllingPlayer()) {
			controllingPlayerType = (*i)->getControllingPlayer()->getPlayerType();
		}
		Coord3D unitPos = *((*i)->getPosition());
		TheAI->pathfinder()->removeGoal(*i);
		dx = unitPos.x - center.x;
		dy = unitPos.y - center.y;
		// Sort by the dot product of normal.
		iter->insert((*i), dx*startVectorNormal.x+dy*startVectorNormal.y);
		unitsToPath++;

		// If units are closer to the end vector than the start vector, use the end vector.
		Real distToEndSqr;
		Real distToStartSqr;
		dx = unitPos.x - endPoint.x;
		dy = unitPos.y - endPoint.y;
		distToEndSqr = dx*dx + dy*dy;
		dx = unitPos.x - startPoint.x;
		dy = unitPos.y - startPoint.y;
		distToStartSqr = dx*dx + dy*dy;
		if (distToStartSqr>distToEndSqr) {
			useEndVector = true;
		}

	}
	if (unitsToPath<TheAI->getAiData()->m_minInfantryForGroup) {
		return false;
	}

	Object *theUnit;
	if (useEndVector) {
		// resort using the end vector.
		startVector = endVector;
		startVectorNormal =	endVectorNormal;
		for (theUnit = iter->first(); theUnit; theUnit = iter->next()) iter2->insert(theUnit);
		iter->makeEmpty();
		for (theUnit = iter2->first(); theUnit; theUnit = iter2->next())
		{
			Coord3D unitPos = *(theUnit->getPosition());
			dx = unitPos.x - center.x;
			dy = unitPos.y - center.y;
			// Sort by the dot product of normal.
			iter->insert(theUnit, dx*startVectorNormal.x+dy*startVectorNormal.y);
		}
		iter2->makeEmpty();
	}


	iter->sort(ITER_SORTED_FAR_TO_NEAR);
	Int curIndex = 0;
	for (theUnit = iter->first(); theUnit; theUnit = iter->next())
	{
		AIUpdateInterface *ai = theUnit->getAIUpdateInterface();
		Int divisor = ((unitsToPath+1)/numColumns);
		if (divisor<1) divisor=1;
		Int columnDelta = 1-(curIndex/divisor);  // 1, 0, -1 from left to right across column. jba.
		if (columnDelta<-halfNumColumns) columnDelta=-halfNumColumns;
		divisor = ((unitsToPath+3)/5);
		if (divisor<1) divisor=1;
		Int fiveColumnDelta = 2-(curIndex/divisor);  // 2, 1, 0, -1, -2 from left to right across column. jba.
		if (fiveColumnDelta<-2) fiveColumnDelta=-2;
		if (unitsToPath<16) {
			fiveColumnDelta = columnDelta;
		}

		ai->setTmpValue( (fiveColumnDelta<<16)|(columnDelta&0x00ffff));
		// Sort next pass by the dot product of start vector.
		dx, dy;
		dx = theUnit->getPosition()->x - center.x;
		dy = theUnit->getPosition()->y - center.y;
		Int adjust = 0;
		LocomotorPriority movePriority = LOCO_MOVES_FRONT;
		if (ai->getCurLocomotor()) {
			movePriority = ai->getCurLocomotor()->getMovePriority();
			if (movePriority == LOCO_MOVES_MIDDLE) {
				adjust = -100*PATHFIND_CELL_SIZE_F;
			} else if (movePriority == LOCO_MOVES_BACK) {
				adjust = -200*PATHFIND_CELL_SIZE_F;
			}
		}
		iter2->insert(theUnit, adjust + dx*startVector.x + dy*startVector.y);
		curIndex++;

	}

	iter2->sort(ITER_SORTED_FAR_TO_NEAR);
	// Even out columns by priority.
	Int group;
	Int column3[3] = {0,0,0};
	Int column5[5] = {0,0,0,0,0};
	for (group = LOCO_MOVES_FRONT; group>=LOCO_MOVES_BACK; group--) {
		for (theUnit = iter2->first(); theUnit; theUnit = iter2->next())
		{
			AIUpdateInterface *ai = theUnit->getAIUpdateInterface();
			Int tmp = ai->getTmpValue();
			LocomotorPriority movePriority = LOCO_MOVES_MIDDLE;
			if (ai->getCurLocomotor()) {
				movePriority = ai->getCurLocomotor()->getMovePriority();
			}
			if (group!=movePriority) continue;
			Int fiveColumnDelta = tmp>>16;
			Int columnDelta = (Short)(tmp & 0xFFFF);

			Int i;
			Int min3 = 10000;
			Int min5 = 10000;
			for (i=0; i<3; i++) if (column3[i]<min3) min3 = column3[i];
			for (i=0; i<5; i++) if (column5[i]<min5) min5 = column5[i];
			Int delta = 10000;
			Int best = -1;
			for (i=0; i<3; i++) {
				if (column3[i]==min3) {
					Int dx = (1+columnDelta)-i;
					if (dx<0) dx = -dx;
					if (dx<delta) {
						delta = dx;
						best = i;
					}
				}
			}
			if (best >= 0) {
				column3[best]++;
				columnDelta = best-1;
			}

			delta = 10000;
			best = -1;
			for (i=0; i<5; i++) {
				if (column5[i]==min5) {
					Int dx = (2+fiveColumnDelta)-i;
					if (dx<0) dx = -dx;
					if (dx<delta) {
						delta = dx;
						best = i;
					}
				}
			}
			if (best >= 0) {
				column5[best]++;
				fiveColumnDelta = best-2;
			}

			if (unitsToPath<16) {
				fiveColumnDelta = columnDelta;
			}
			ai->setTmpValue( (fiveColumnDelta<<16)|(columnDelta&0x00ffff));
		}
	}

	curIndex = 0;
	Int columnFactor[5] = {0,0,0,0,0};
	PathfindLayerEnum layer = TheTerrainLogic->getLayerForDestination(pos);
	for (theUnit = iter2->first(); theUnit; theUnit = iter2->next())
	{
		AIUpdateInterface *ai = theUnit->getAIUpdateInterface();
		Int tmp = ai->getTmpValue();
		Int fiveColumnDelta = tmp>>16;
		Int columnDelta = (Short)(tmp & 0xFFFF);
 		Int factor = columnFactor[fiveColumnDelta+2];
		columnFactor[fiveColumnDelta+2] = factor+1;

		std::vector<Coord3D> path;
		PathNode *node = startNode;
		PathNode *previousNode = m_groundPath->getFirstNode();
		Coord3D prevPos = *theUnit->getPosition();
		while (node) {
			Coord3D dest = *node->getPosition();
			PathNode *tmpNode;
			PathNode *nextNode=nullptr;
			for (tmpNode = node->getNextOptimized(); tmpNode; tmpNode=tmpNode->getNextOptimized()) {
				Real dx = tmpNode->getPosition()->x - dest.x;
				Real dy = tmpNode->getPosition()->y - dest.y;
				if (dx*dx+dy*dy>farEnoughSqr) {
					nextNode = tmpNode;
					break;
				}
			}
			if (nextNode==nullptr) break;
			Coord2D cornerVectorNormal;
			cornerVectorNormal.y = nextNode->getPosition()->x - previousNode->getPosition()->x;
			cornerVectorNormal.x = -(nextNode->getPosition()->y - previousNode->getPosition()->y);
			cornerVectorNormal.normalize();

			Coord2D cornerVector;
			cornerVector.x = nextNode->getPosition()->x - previousNode->getPosition()->x;
			cornerVector.y = nextNode->getPosition()->y - previousNode->getPosition()->y;

			Real offset = PATHFIND_CELL_SIZE_F*2.1f/halfNumColumns;
			dest.x += offset * columnDelta * cornerVectorNormal.x;
			dest.y += offset * columnDelta * cornerVectorNormal.y;
 			if (factor&1) {
				dest.x += 0.5f*PATHFIND_CELL_SIZE_F * cornerVectorNormal.x;
				dest.y += 0.5f*PATHFIND_CELL_SIZE_F * cornerVectorNormal.y;
			} else {
				dest.x -= 0.5f*PATHFIND_CELL_SIZE_F * cornerVectorNormal.x;
				dest.y -= 0.5f*PATHFIND_CELL_SIZE_F * cornerVectorNormal.y;
			}

			Coord2D curVector;
			curVector.x = dest.x-prevPos.x;
			curVector.y = dest.y-prevPos.y;

			clampToMap(&dest, controllingPlayerType);
			// Make sure that this dest is going in the same direction as the vector.
			if (cornerVector.x*curVector.x + cornerVector.y*curVector.y > 0) {
				path.push_back( dest );
				prevPos = dest;
			}
			node=node->getNextOptimized();

			for (tmpNode = previousNode->getNextOptimized(); tmpNode && tmpNode!=node; tmpNode=tmpNode->getNextOptimized()) {
				Real dx = tmpNode->getPosition()->x - node->getPosition()->x;
				Real dy = tmpNode->getPosition()->y - node->getPosition()->y;
				if (dx*dx+dy*dy>farEnoughSqr) {
					previousNode = tmpNode;
				}
			}
		}

		Coord3D dest = *pos;
		if (fiveColumnDelta<-2) fiveColumnDelta=-2;
		if (fiveColumnDelta>2) fiveColumnDelta=2;
		Real offset = PATHFIND_CELL_SIZE_F*2.2f;

		// Five columns make a big group stop in a long file. Each column splits into as many as it
		// takes for the group to stand about as deep as it is wide.
		Int split = 1;
		if (Stance::behaviourChangesApply())
			split = max( 1, (Int)(sqrt( (Real)unitsToPath ) / 5.0f + 0.5f) );
		const Real across = offset * (fiveColumnDelta*split + factor%split - 0.5f*(split-1));
		factor /= split;
		dest.x += across * endVectorNormal.x;
		dest.y += across * endVectorNormal.y;
		if (factor&1) {
			dest.x += PATHFIND_CELL_SIZE_F * endVectorNormal.x;
			dest.y += PATHFIND_CELL_SIZE_F * endVectorNormal.y;
		}

		LocomotorPriority movePriority = LOCO_MOVES_MIDDLE;
		if (ai->getCurLocomotor()) {
			movePriority = ai->getCurLocomotor()->getMovePriority();
		}
		Int delta = movePriority - LOCO_MOVES_FRONT;
		dest.x += delta*PATHFIND_CELL_SIZE_F*endVector.x;
		dest.y += delta*PATHFIND_CELL_SIZE_F*endVector.y;

		dest.x -= factor*offset*endVector.x;
		dest.y -= factor*offset*endVector.y;
		dest.z = TheTerrainLogic->getLayerHeight( dest.x, dest.y, layer );

		while (!path.empty()) {
			Coord2D curVector;
			prevPos = path[path.size()-1];
			curVector.x = dest.x-prevPos.x;
			curVector.y = dest.y-prevPos.y;

			// Make sure that this dest is going in the same direction as the vector.
			if (endVector.x*curVector.x + endVector.y*curVector.y <= 0) {
				path.pop_back();
			}	else {
				break;
			}
		}
		clampToMap(&dest, controllingPlayerType);
		TheAI->pathfinder()->adjustDestination(theUnit, ai->getLocomotorSet(), &dest, nullptr);
		TheAI->pathfinder()->updateGoal(theUnit, &dest, LAYER_GROUND);
		path.push_back(dest);
		ai->aiFollowPath( &path, nullptr, cmdSource );
	}
	return true;
}

/**
 * Move to given position(s)
 */
void AIGroup::friend_moveFormationToPos( const Coord3D *pos, CommandSourceType cmdSource )
{
	Real dx, dy;
	Coord3D center;
	if (!getCenter( &center )) return;


	PathNode *startNode = nullptr;
	PathNode *endNode = nullptr;
	Coord3D endPoint = *pos;
	if (m_groundPath) {
		// Get the start & end vectors for the path.
		Coord3D startPoint = *m_groundPath->getFirstNode()->getPosition();
		Real farEnoughSqr = sqr(PATH_DIAMETER_IN_CELLS*PATHFIND_CELL_SIZE_F);
		PathNode *node;
		for (node = m_groundPath->getFirstNode(); node; node=node->getNextOptimized()) {
			dx = node->getPosition()->x - startPoint.x;
			dy = node->getPosition()->y - startPoint.y;
			if (dx*dx+dy*dy>farEnoughSqr) {
				startNode = node;
				break;
			}
		}
		endPoint = *m_groundPath->getLastNode()->getPosition();
		for (node = m_groundPath->getFirstNode(); node; node=node->getNextOptimized()) {
			dx = node->getPosition()->x - endPoint.x;
			dy = node->getPosition()->y - endPoint.y;
			if (dx*dx+dy*dy>farEnoughSqr) {
				endNode = node;
			}
		}
		PathNode *tmpNode = endNode;
		while (tmpNode) {
			if (tmpNode == startNode) {
				endNode = nullptr;
			}
			tmpNode = tmpNode->getNextOptimized();
		}
		if (startNode==nullptr || endNode==nullptr) {
			deleteInstance(m_groundPath);
			m_groundPath = nullptr;
			startNode = nullptr;
			endNode = nullptr;
		}
	}


	// Move.
	std::list<Object *>::iterator i;
	for( i = m_memberList.begin(); i != m_memberList.end(); ++i )
	{
		if ((*i)->isDisabledByType( DISABLED_HELD ) )
		{
			continue; // don't bother telling the occupants to move.
		}
		Object *theUnit = (*i);
		AIUpdateInterface *ai = theUnit->getAIUpdateInterface();
		if (ai == nullptr)
		{
			continue;
		}

		Bool isDifferentFormation = false;
		Coord2D offset;
		if (isDifferentFormation) {
			Coord3D pos = *theUnit->getPosition();
			offset.x = pos.x - center.x;
			offset.y = pos.y - center.y;
			theUnit->setFormationOffset(offset);
		}
		theUnit->getFormationOffset(&offset);
		if (startNode) {
			std::vector<Coord3D> path;
			PathNode *node = startNode;
			while (node) {
				Coord3D dest = *node->getPosition();
				dest.x += offset.x;
				dest.y += offset.y;

				path.push_back( dest );
				if (node==endNode) break;
				node=node->getNextOptimized();
			}

			Coord3D dest = endPoint;
			dest.x += offset.x;
			dest.y += offset.y;

			TheAI->pathfinder()->adjustDestination(theUnit, ai->getLocomotorSet(), &dest, nullptr);
			TheAI->pathfinder()->updateGoal(theUnit, &dest, LAYER_GROUND);
			path.push_back(dest);
			ai->aiFollowPath( &path, nullptr, cmdSource );
		}	else {
			Coord3D dest = endPoint;
			dest.x += offset.x;
			dest.y += offset.y;
			ai->aiMoveToPosition( &dest, cmdSource );
		}

	}
}
//-------------------------------------------------------------------------------------------------
// Internal function for moving a group of vehicles as a column.
//

/**
 * Move to given position(s)
 */
Bool AIGroup::friend_moveVehicleToPos( const Coord3D *pos, CommandSourceType cmdSource )

{

	if (m_groundPath==nullptr) return false;

	Real dx, dy;
	Coord3D center;
	if (!getCenter( &center )) return false;

	if (!m_groundPath) {
		return false;
	}

	Int numColumns = 2;


	// Get the start & end vectors for the path.
	Coord3D startPoint = *m_groundPath->getFirstNode()->getPosition();
	Real farEnoughSqr = sqr(PATH_DIAMETER_IN_CELLS*PATHFIND_CELL_SIZE_F);
	PathNode *startNode = nullptr;
	PathNode *node;
	for (node = m_groundPath->getFirstNode(); node; node=node->getNextOptimized()) {
		Real dx = node->getPosition()->x - startPoint.x;
		Real dy = node->getPosition()->y - startPoint.y;
		if (dx*dx+dy*dy>farEnoughSqr) {
			startNode = node;
			break;
		}
	}
	Coord3D endPoint = *m_groundPath->getLastNode()->getPosition();
	PathNode *endNode = nullptr;
	for (node = m_groundPath->getFirstNode(); node; node=node->getNextOptimized()) {
		Real dx = node->getPosition()->x - endPoint.x;
		Real dy = node->getPosition()->y - endPoint.y;
		if (dx*dx+dy*dy>farEnoughSqr) {
			endNode = node;
		}
	}
	if (endNode == m_groundPath->getFirstNode()) {
		endNode = nullptr;
	}
	if (startNode==nullptr || endNode==nullptr) {
		groupLogPath(startNode == nullptr ? "vehicleBail(noStartNode)" : "vehicleBail(noEndNode)", m_groundPath, (Int)m_memberList.size(), &center, pos);
		deleteInstance(m_groundPath);
		m_groundPath = nullptr;
		return false;
	}

	Coord2D startVector;
	startVector.x = startNode->getPosition()->x - startPoint.x;
	startVector.y = startNode->getPosition()->y - startPoint.y;
	startVector.normalize();

	Coord2D endVector;
	endVector.x = endPoint.x - endNode->getPosition()->x;
	endVector.y = endPoint.y - endNode->getPosition()->y;
	endVector.normalize();

	Coord2D startVectorNormal;
	startVectorNormal.x = -startVector.y;
	startVectorNormal.y = startVector.x;
	startVectorNormal.normalize();

	Coord2D endVectorNormal;
	endVectorNormal.x = -endVector.y;
	endVectorNormal.y = endVector.x;
	endVectorNormal.normalize();

	Int unitsToPath = 0;
	Bool useEndVector = false;
	// Move.
	MemoryPoolObjectHolder iterHolder;
	SimpleObjectIterator *iter = newInstance(SimpleObjectIterator);
	iterHolder.hold(iter);
	MemoryPoolObjectHolder iterHolder2;
	SimpleObjectIterator *iter2 = newInstance(SimpleObjectIterator);
	iterHolder2.hold(iter2);
	PlayerType controllingPlayerType = PLAYER_COMPUTER;
	std::list<Object *>::iterator i;
	for( i = m_memberList.begin(); i != m_memberList.end(); ++i )
	{
		if ((*i)->isDisabledByType( DISABLED_HELD ) )
		{
			continue; // don't bother telling the occupants to move.
		}
		if( !(*i)->isKindOf( KINDOF_VEHICLE ) )
		{
			continue;
		}
		if( (*i)->getAI()==nullptr )
		{
			continue;
		}
		if( !(*i)->getAI()->isDoingGroundMovement() )
		{
			continue;
		}
		if ((*i)->getControllingPlayer()) {
			controllingPlayerType = (*i)->getControllingPlayer()->getPlayerType();
		}
		Coord3D unitPos = *((*i)->getPosition());
		TheAI->pathfinder()->removeGoal(*i);
		Real dx, dy;
		dx = unitPos.x - center.x;
		dy = unitPos.y - center.y;
		// Sort by the dot product of normal.
		iter->insert((*i), dx*startVectorNormal.x+dy*startVectorNormal.y);
		unitsToPath++;

		// If units are closer to the end vector than the start vector, use the end vector.
		Real distToEndSqr;
		Real distToStartSqr;
		dx = unitPos.x - endPoint.x;
		dy = unitPos.y - endPoint.y;
		distToEndSqr = dx*dx + dy*dy;
		dx = unitPos.x - startPoint.x;
		dy = unitPos.y - startPoint.y;
		distToStartSqr = dx*dx + dy*dy;
		if (distToStartSqr>distToEndSqr) {
			useEndVector = true;
		}
	}

	if (unitsToPath<TheAI->getAiData()->m_minVehiclesForGroup) {
		return false;
	}

	Object *theUnit;
	if (useEndVector) {
		// resort using the end vector.
		startVector = endVector;
		startVectorNormal =	endVectorNormal;
		for (theUnit = iter->first(); theUnit; theUnit = iter->next()) iter2->insert(theUnit);
		iter->makeEmpty();
		for (theUnit = iter2->first(); theUnit; theUnit = iter2->next())
		{
			Coord3D unitPos = *(theUnit->getPosition());
			dx = unitPos.x - center.x;
			dy = unitPos.y - center.y;
			// Sort by the dot product of normal.
			iter->insert(theUnit, dx*startVectorNormal.x+dy*startVectorNormal.y);
		}
		iter2->makeEmpty();
	}

	iter->sort(ITER_SORTED_FAR_TO_NEAR);
	Int curIndex = 0;
	for (theUnit = iter->first(); theUnit; theUnit = iter->next())
	{
		AIUpdateInterface *ai = theUnit->getAIUpdateInterface();
		Int divisor = ((unitsToPath+1)/numColumns);
		if (divisor<1) divisor=1;
		Int columnDelta = 1-(curIndex/divisor);  // 0, 1 from left to right across column. jba.
		if (columnDelta==0) columnDelta=-1;
		divisor = ((unitsToPath+1)/3);
		if (divisor<1) divisor=1;
		Int threeColumnDelta = (curIndex/divisor);  // 0, 1, 2 from left to right across column. jba.
		threeColumnDelta = 1-threeColumnDelta; // 1, 0, -1
		if (threeColumnDelta<-1) threeColumnDelta=-1;
		if (unitsToPath<5) {
			threeColumnDelta = columnDelta;
		}

		ai->setTmpValue( (threeColumnDelta<<16)|(columnDelta&0x00ffff));
		// Sort next pass by the dot product of start vector.
		Real dx, dy;
		dx = theUnit->getPosition()->x - center.x;
		dy = theUnit->getPosition()->y - center.y;
		Int adjust = 0;
#if 0
		LocomotorPriority movePriority = LOCO_MOVES_FRONT;
		if (ai->getCurLocomotor()) {
			movePriority = ai->getCurLocomotor()->getMovePriority();
			if (movePriority == LOCO_MOVES_MIDDLE) {
				adjust = -100*PATHFIND_CELL_SIZE_F;
			} else if (movePriority == LOCO_MOVES_BACK) {
				adjust = -200*PATHFIND_CELL_SIZE_F;
			}
		}
#endif
		iter2->insert(theUnit, adjust + dx*startVector.x + dy*startVector.y);
		curIndex++;

	}

	iter2->sort(ITER_SORTED_FAR_TO_NEAR);
	// Even out columns by priority.
	Int group;
	Int column2[3] = {0,0,0};
	Int column3[3] = {0,0,0};
	for (group = LOCO_MOVES_FRONT; group>=LOCO_MOVES_BACK; group--) {
		for (theUnit = iter2->first(); theUnit; theUnit = iter2->next())
		{
			AIUpdateInterface *ai = theUnit->getAIUpdateInterface();
			Int tmp = ai->getTmpValue();
#if 0
			LocomotorPriority movePriority = LOCO_MOVES_MIDDLE;
			if (ai->getCurLocomotor()) {
				movePriority = ai->getCurLocomotor()->getMovePriority();
			}
			if (group!=movePriority) continue;
#endif
			Int threeColumnDelta = tmp>>16;
			Int columnDelta = (Short)(tmp & 0xFFFF);

			Int i;
			Int min2 = 10000;
			Int min3 = 10000;
			for (i=0; i<3; i+=2) if (column2[i]<min2) min2 = column2[i];
			for (i=0; i<3; i++) if (column3[i]<min3) min3 = column3[i];
			Int delta = 10000;
			Int best = -1;
			for (i=0; i<3; i+=2) {
				if (column2[i]==min2) {
					Int dx = (1+columnDelta)-i;
					if (dx<0) dx = -dx;
					if (dx<delta) {
						delta = dx;
						best = i;
					}
				}
			}
			if (best >= 0) {
				column2[best]++;
				columnDelta = best-1;
			}

			delta = 10000;
			best = -1;
			for (i=0; i<3; i++) {
				if (column3[i]==min3) {
					Int dx = (1+threeColumnDelta)-i;
					if (dx<0) dx = -dx;
					if (dx<delta) {
						delta = dx;
						best = i;
					}
				}
			}
			if (best >= 0) {
				column3[best]++;
				threeColumnDelta = best-1;
			}

			if (unitsToPath<5) {
				threeColumnDelta = columnDelta;
			}
			ai->setTmpValue( (threeColumnDelta<<16)|(columnDelta&0x00ffff));
		}
	}




	// GENERALS42_FANWIDE: size the band from the group and (re)store each vehicle's lateral lane
	// offset in tmpValue, keyed by its cross-normal rank (iter is sorted along the band normal),
	// AFTER retail's column balancing above. Continuous fraction -> a filled band rather than a
	// few discrete columns; the clamp to local clear width happens per node in the loop below.
	const Int fanLanes = getFanWideLanes(unitsToPath);
	Real fanHalfWidth = 0.0f;
	Real fanPackHalf = 1.0f;
	Int  fanMaxDia = PATH_DIAMETER_IN_CELLS;
	// Retro42 arrival (FAR-FILL): the old design pre-assigned each unit a rigid 2D slot, so rear
	// units had to cross the whole formation to reach an assigned cell (+20s settle, 1.3-1.8x
	// wander, the "reshuffling" the user saw). Instead, every member now aims at the FAR EDGE of
	// the zone in its OWN lane and stacks up behind whoever got there first — the blob fills
	// far-to-near, back-to-front, and nobody crosses a settled unit. arrivalDepth pushes the aim
	// point forward along the approach heading (so the blob centres on the click); arrivalRadius is
	// the generous "good enough, stop here" zone. Both set once the lane count is known.
	Real arrivalDepth = 0.0f;
	Real arrivalRadius = 0.0f;
	// FANRAMP: distance (wu) over which the band widens from the group's current width to full,
	// so a tightly-staged pack spreads GRADUALLY as it rolls forward instead of every unit
	// lunging sideways to its lane at once (which makes them cross + block while unpacking).
	static const Real fanRampDist = getenv("GENERALS42_FANRAMP") ? (Real)atoi(getenv("GENERALS42_FANRAMP")) : 150.0f;
	if (fanLanes > 0) {
		// FANWIDE is the requested lane count directly (capped at the unit count). Previously it
		// was min(sqrt(N), FANWIDE), which forced a SQUARE formation — a 200-unit group got only
		// 14 lanes no matter how high FANWIDE was, so the wide pack had to converge into a narrow
		// band and jammed. Now the user can request a wide, shallow motorway for big groups.
		Int lanes = fanLanes;
		if (lanes > unitsToPath) lanes = unitsToPath;
		if (lanes < 2) lanes = 2;
		const Real laneSpacing = 2.0f * PATHFIND_CELL_SIZE_F;   // ~20wu between lane centres
		fanHalfWidth = (lanes - 1) * 0.5f * laneSpacing;
		// Position-based lanes: store each unit's CURRENT lateral offset along the band normal,
		// so it keeps its lateral ORDER and flows straight into its lane (no crossing). packHalf
		// = the group's current lateral half-spread, used to normalise the offsets to [-1,+1].
		fanMaxDia = lanes * 2 + 2;                              // clearance to probe for the band
		for (Object *u = iter->first(); u; u = iter->next()) {
			Real l = (u->getPosition()->x - center.x)*startVectorNormal.x
			       + (u->getPosition()->y - center.y)*startVectorNormal.y;
			if ((Real)fabs(l) > fanPackHalf) fanPackHalf = (Real)fabs(l);
		}
		// GENERALS42_BANDMUL=<fraction of the pack's own half-width> (0 = off): the band is a FIXED
		// (lanes-1)*10 wu, with lanes = clamp(round(N/5), 2, 12): 30 wu at N=20, 70 at N=40, 110 at
		// N>=58. In practice it is nearly always 70, because the wave split caps a group at 40. An
		// army arrives 300-480 wu wide and is funnelled into that, so it queues; measured on five
		// maps, 40-95% of every order then drops its lane nodes and paths alone. This widens the
		// band to a fraction of the pack's own width instead, capped by GENERALS42_BANDCAP (default
		// 250 wu half). The per-node clearance clamp still applies.
		{
			static const Real s_bandMul = getenv("GENERALS42_BANDMUL") ? (Real)atof(getenv("GENERALS42_BANDMUL")) : 0.0f;
			static const Real s_bandCap = getenv("GENERALS42_BANDCAP") ? (Real)atof(getenv("GENERALS42_BANDCAP")) : 250.0f;
			if (s_bandMul > 0.0f) {
				Real w = s_bandMul * fanPackHalf;
				if (w > s_bandCap) w = s_bandCap;
				if (w > fanHalfWidth) fanHalfWidth = w;
			}
		}

		for (Object *u = iter->first(); u; u = iter->next()) {
			Real l = (u->getPosition()->x - center.x)*startVectorNormal.x
			       + (u->getPosition()->y - center.y)*startVectorNormal.y;
			if (u->getAIUpdateInterface())
				u->getAIUpdateInterface()->setTmpValue( (Int)l );   // current lateral offset, wu
		}
		// Far-fill zone geometry: depth pushes the per-lane aim point forward to the FAR edge so the
		// blob seeds there and fills back toward the near edge (centred on the click); radius is the
		// generous acceptance zone (a stalled unit anywhere inside it parks "good enough"). Scales
		// with the group: deeper/wider for bigger groups. Tunable: GENERALS42_ARRDEPTH / ARRZONE.
		if (getGroupArrival()) {
			const Real slotSpacing = 24.0f;
			static const Real depthMul = getenv("GENERALS42_ARRDEPTH") ? (Real)atof(getenv("GENERALS42_ARRDEPTH")) : 1.0f;
			static const Real zoneMul  = getenv("GENERALS42_ARRZONE")  ? (Real)atof(getenv("GENERALS42_ARRZONE"))  : 1.0f;
			// Push the far anchor forward by ~one blob RADIUS (slotSpacing*sqrt(N/pi)), so the blob —
			// which grows BACKWARD from the far anchor — ends up CENTRED on the click rather than
			// settling short of it. Self-centres for any group size / lane count.
			// a wave of a bigger order parks for the WHOLE order: same far edge and zone for every
			// wave, so later waves settle by the zone rules against the earlier blob instead of
			// retrying and shuffling (measured +50% post-arrival travel with per-wave zones)
			const Int zoneUnits = (m_arrivalTotalHint > unitsToPath) ? m_arrivalTotalHint : unitsToPath;
			arrivalDepth  = slotSpacing * (Real)sqrt((Real)zoneUnits / 3.14159f) * depthMul;
			arrivalRadius = ((Real)sqrt(fanHalfWidth*fanHalfWidth + arrivalDepth*arrivalDepth) + 1.5f*slotSpacing) * zoneMul;
		}
	}
	if (groupLogOn())
		fprintf(stderr, "[GROUPLOG] f%d vehicleFan units=%d lanes=%d halfWidth=%.0f packHalf=%.0f arrivalDepth=%.0f arrivalRadius=%.0f\n",
			TheGameLogic->getFrame(), unitsToPath, fanLanes, fanHalfWidth, fanPackHalf, arrivalDepth, arrivalRadius);

	curIndex = 0;
	Int columnFactor[5] = {0,0,0,0,0};
	PathfindLayerEnum layer = TheTerrainLogic->getLayerForDestination(pos);
	std::vector<Int> anchorRows(fanLanes > 0 ? fanLanes : 1, 0);   // no-lane big order: units already placed per lane
	for (theUnit = iter2->first(); theUnit; theUnit = iter2->next())
	{
		AIUpdateInterface *ai = theUnit->getAIUpdateInterface();
		Int tmp = ai->getTmpValue();
		Real fanLateralWU = 0.0f;
		Int threeColumnDelta = 0, columnDelta = 0, factor = 0;
		if (fanLanes > 0) {
			fanLateralWU = (Real)tmp;   // stored lateral band offset, world units
			// Aircraft are excluded from the far-fill arrival: the blob settle rules are 2D/ground
			// logic, and a lingering membership broke jet LANDING paths (which reuse
			// AIFollowPathState) — MiGs settled "close enough" mid-glide and dropped vertically.
			if (getGroupArrival() && !theUnit->isKindOf(KINDOF_AIRCRAFT)) {
				ai->setGroupArrivalMember(true);   // settle in the zone, no shoving (no scrum)
				ai->setArrivalZone(*pos, arrivalRadius, endVector);   // far-fill zone (centre + radius + approach heading)
			}
		} else {
			threeColumnDelta = tmp>>16;
			columnDelta = (Short)(tmp & 0xFFFF);
			factor = columnFactor[threeColumnDelta+2];
			columnFactor[threeColumnDelta+2] = factor+1;
		}

		std::vector<Coord3D> path;
		// big order: no corridor waypoints, the unit paths to its far-fill anchor by itself (with
		// the lane preference, see setLaneBias). Keeping only the first fan node was tried to
		// spread the departure (it does: 160 tanks over 187wu instead of 108 within 30wu) but the
		// second leg is then a straight quick path with no lane preference and the crowd re-merges
		// into one line further on, slower overall — so no node at all.
		PathNode *node = m_anchorsOnly ? nullptr : startNode;
		PathNode *previousNode = m_groundPath->getFirstNode();
		Coord3D prevPos = *theUnit->getPosition();
		while (node) {
			Coord3D dest = *node->getPosition();
			PathNode *tmpNode;
			PathNode *nextNode=nullptr;
			for (tmpNode = node->getNextOptimized(); tmpNode; tmpNode=tmpNode->getNextOptimized()) {
				Real dx = tmpNode->getPosition()->x - dest.x;
				Real dy = tmpNode->getPosition()->y - dest.y;
				if (dx*dx+dy*dy>farEnoughSqr) {
					nextNode = tmpNode;
					break;
				}
			}
			if (nextNode==nullptr) break;
			Coord2D cornerVectorNormal;
			cornerVectorNormal.y = nextNode->getPosition()->x - previousNode->getPosition()->x;
			cornerVectorNormal.x = -(nextNode->getPosition()->y - previousNode->getPosition()->y);
			cornerVectorNormal.normalize();

			Coord2D cornerVector;
			cornerVector.x = nextNode->getPosition()->x - previousNode->getPosition()->x;
			cornerVector.y = nextNode->getPosition()->y - previousNode->getPosition()->y;

			if (fanLanes > 0) {
				// Gradual spread: the band widens from the pack's current half-width to the full
				// band, and each unit keeps its normalised lateral position, so units diverge into
				// their lanes smoothly (no crossing at the packed start). The ramp is keyed to
				// PROGRESS TOWARD THE GOAL, not raw distance travelled: while the corridor is
				// detouring sideways (e.g. east around a wall-end), the group makes little goal
				// progress, so the band stays tight and does NOT spread units backward into the
				// wall — it only fans out once they are actually heading toward the goal. Then
				// clamp to the local clear width so it converges at a bridge/gap and re-fans.
				Real gdStart = (Real)sqrt((startPoint.x-pos->x)*(startPoint.x-pos->x) + (startPoint.y-pos->y)*(startPoint.y-pos->y));
				Real gdHere  = (Real)sqrt((node->getPosition()->x-pos->x)*(node->getPosition()->x-pos->x) + (node->getPosition()->y-pos->y)*(node->getPosition()->y-pos->y));
				Real progress = gdStart - gdHere;
				if (progress < 0.0f) progress = 0.0f;
				Real ramp = progress / fanRampDist;
				if (ramp > 1.0f) ramp = 1.0f;
				Real halfHere = fanPackHalf + (fanHalfWidth - fanPackHalf) * ramp;
				Real lat = (fanLateralWU / fanPackHalf) * halfHere;
				ICoord2D nc;
				TheAI->pathfinder()->worldToCell(node->getPosition(), &nc);
				Int cd = TheAI->pathfinder()->clearCellForDiameter(false, nc.x, nc.y, layer, fanMaxDia);
				Real m = (cd * PATHFIND_CELL_SIZE_F) * 0.5f - PATHFIND_CELL_SIZE_F;
				if (m < 0.0f) m = 0.0f;
#ifdef SAGE_TEST_HOOKS
				// GENERALS42_GROUPLOG: what the per-node clamp does to the band. The probe is a SQUARE
				// centred on a path node, and optimised path nodes sit ON obstacle corners, so it reads
				// small exactly at turns - which is where the column is seen to converge to a point.
				{
					static const Bool s_clampLog = (getenv("GENERALS42_GROUPLOG") != nullptr);
					if (s_clampLog && curIndex == 0)
						fprintf(stderr, "[CLAMP] node=(%.0f,%.0f) probeDia=%d clearCells=%d clampHalf=%.0f bandHalf=%.0f -> %s\n",
							node->getPosition()->x, node->getPosition()->y, fanMaxDia, cd, m, fanHalfWidth,
							(m < fanHalfWidth ? "SQUEEZED" : "ok"));
				}
#endif
				if (lat >  m) lat =  m;
				if (lat < -m) lat = -m;
				dest.x += lat * cornerVectorNormal.x;
				dest.y += lat * cornerVectorNormal.y;
			} else {
			Real offset = PATHFIND_CELL_SIZE_F*1.5f;
			dest.x += offset * columnDelta * cornerVectorNormal.x;
			dest.y += offset * columnDelta * cornerVectorNormal.y;
 			if (factor&1) {
				dest.x += 0.5f*PATHFIND_CELL_SIZE_F * cornerVectorNormal.x;
				dest.y += 0.5f*PATHFIND_CELL_SIZE_F * cornerVectorNormal.y;
			} else {
				dest.x -= 0.5f*PATHFIND_CELL_SIZE_F * cornerVectorNormal.x;
				dest.y -= 0.5f*PATHFIND_CELL_SIZE_F * cornerVectorNormal.y;
			}
			}

			Coord2D curVector;
			curVector.x = dest.x-prevPos.x;
			curVector.y = dest.y-prevPos.y;
			clampToMap(&dest, controllingPlayerType);
			// Make sure that this dest is going in the same direction as the vector.
			if (cornerVector.x*curVector.x + cornerVector.y*curVector.y > 0) {
				path.push_back( dest );
				prevPos = dest;
			}

			node=node->getNextOptimized();

			for (tmpNode = previousNode->getNextOptimized(); tmpNode && tmpNode!=node; tmpNode=tmpNode->getNextOptimized()) {
				Real dx = tmpNode->getPosition()->x - node->getPosition()->x;
				Real dy = tmpNode->getPosition()->y - node->getPosition()->y;
				if (dx*dx+dy*dy>farEnoughSqr) {
					previousNode = tmpNode;
				}
			}
		}

		Coord3D dest = *pos;
		Real offset = PATHFIND_CELL_SIZE_F*3.2f;
		if (unitsToPath<5) {
			offset = PATHFIND_CELL_SIZE_F*1.5f;
		}
		if (fanLanes > 0) {
			// Lane lateral offset (same for arrival and ARRIVE=0): the unit keeps its lateral order
			// and flows straight into its lane, clamped to the local clear width at the goal.
			Real lat = (fanLateralWU / fanPackHalf) * fanHalfWidth;
			ICoord2D nc; TheAI->pathfinder()->worldToCell(pos, &nc);
			Int cd = TheAI->pathfinder()->clearCellForDiameter(false, nc.x, nc.y, layer, fanMaxDia);
			Real mm = (cd * PATHFIND_CELL_SIZE_F) * 0.5f - PATHFIND_CELL_SIZE_F;
			if (mm < 0.0f) mm = 0.0f;
			if (lat >  mm) lat =  mm;
			if (lat < -mm) lat = -mm;
			dest.x += lat * endVectorNormal.x;
			dest.y += lat * endVectorNormal.y;
			// arrival FAR-FILL: push the aim point to the far edge along the approach heading, so the
			// lane leader drives deep and the rest stack behind it (fills far-to-near, no crossing).
			// The generous arrival zone (see AIFollowPathState) lets each stack member park early.
			if (getGroupArrival()) {
				dest.x += arrivalDepth * endVector.x;
				dest.y += arrivalDepth * endVector.y;
				// No-lane big order: every vehicle paths to its anchor by itself, so the anchor
				// must be a goal cell of its own. Shared far-edge anchors overflow the destination
				// adjustment (400 cells for 160 goals), later paths to a cell another unit reserved
				// fail, and the closest-path fallback stops the tank wherever its 2000-cell search
				// ended — measured: 32 of 160 tanks idle mid-map on a corner-to-corner order. Stack
				// the anchors back from the far edge, one row per unit already assigned to the lane;
				// where the tank actually parks is still decided by the arrival-zone rules.
				if (m_anchorsOnly) {
					Int lanes = fanLanes;
					if (lanes > unitsToPath) lanes = unitsToPath;
					if (lanes < 2) lanes = 2;
					Int laneIdx = REAL_TO_INT_FLOOR(((fanLateralWU / fanPackHalf) + 1.0f) * 0.5f * (Real)lanes);
					if (laneIdx < 0) laneIdx = 0;
					if (laneIdx >= lanes) laneIdx = lanes - 1;
					const Real slotSpacing = 24.0f;
					Real back = (Real)anchorRows[laneIdx] * slotSpacing;
					anchorRows[laneIdx]++;
					dest.x -= back * endVector.x;
					dest.y -= back * endVector.y;
				}
			}
		} else {
			if (threeColumnDelta<-3) threeColumnDelta=-3;
			if (threeColumnDelta>3) threeColumnDelta=3;
			dest.x += offset * threeColumnDelta * endVectorNormal.x;
			dest.y += offset * threeColumnDelta * endVectorNormal.y;
			if (factor&1) {
				dest.x += PATHFIND_CELL_SIZE_F * endVectorNormal.x;
				dest.y += PATHFIND_CELL_SIZE_F * endVectorNormal.y;
			}
		}
#if 0
		LocomotorPriority movePriority = LOCO_MOVES_MIDDLE;
		if (ai->getCurLocomotor()) {
			movePriority = ai->getCurLocomotor()->getMovePriority();
		}
		Int delta = movePriority - LOCO_MOVES_FRONT;
		dest.x += delta*PATHFIND_CELL_SIZE_F*endVector.x;
		dest.y += delta*PATHFIND_CELL_SIZE_F*endVector.y;
#endif
		dest.x -= factor*offset*endVector.x;
		dest.y -= factor*offset*endVector.y;
		dest.z = TheTerrainLogic->getLayerHeight( dest.x, dest.y, layer );

		while (!path.empty()) {
			Coord2D curVector;
			prevPos = path[path.size()-1];
			curVector.x = dest.x-prevPos.x;
			curVector.y = dest.y-prevPos.y;

			// Make sure that this dest is going in the same direction as the vector.
			if (endVector.x*curVector.x + endVector.y*curVector.y <= 0) {
				path.pop_back();
			}	else {
				break;
			}
		}
		clampToMap(&dest, controllingPlayerType);
		// arrival blob: the default 400-cell search (200x200wu) cannot hold a big group's goals
		// (160 goals gave 115 distinct cells, the rest failed their paths); search a blob-sized area
		Int adjustCells = (fanLanes > 0 && getGroupArrival()) ? unitsToPath * 16 : 0;
		if (adjustCells > 0 && adjustCells < 400) adjustCells = 400;
		TheAI->pathfinder()->adjustDestination(theUnit, ai->getLocomotorSet(), &dest, nullptr, adjustCells);
		TheAI->pathfinder()->updateGoal(theUnit, &dest, LAYER_GROUND);
		path.push_back(dest);
		ai->aiFollowPath( &path, nullptr, cmdSource );
		// no-lane big order: the unit paths by itself, so give it a lane PREFERENCE instead —
		// its own lateral offset (kept in order, spread over twice the band) along the straight
		// line from the cluster centre to the click; the pathfinder charges a little for leaving it.
		if (fanLanes > 0 && getGroupArrival()) {   // lane followers too: it steers them if they drop their lanes
			Coord2D origin = { center.x, center.y };
			Coord2D dir = { pos->x - center.x, pos->y - center.y };
			dir.normalize();
			Coord2D normal = { -dir.y, dir.x };
			Real off = (fanLateralWU / fanPackHalf) * (2.0f * fanHalfWidth);
			ai->setLaneBias(origin, normal, off);
		}
	}
	return true;
}

//-------------------------------------------------------------------------------------------------
// AI Command Interface implementation for AIGroup
//
const Int STD_WAYPOINT_CLAMP_MARGIN = ( PATHFIND_CELL_SIZE_F * 4.0f );
const Int STD_AIRCRAFT_EXTRA_MARGIN = ( PATHFIND_CELL_SIZE_F * 10.0f );

void clampWaypointPosition( Coord3D &position, Int margin )
{
	Region3D mapExtent;
	TheTerrainLogic->getExtent(&mapExtent);

  // trim some fat off of all sides,
  mapExtent.hi.x -= margin;
  mapExtent.hi.y -= margin;
  mapExtent.lo.x += margin;
  mapExtent.lo.y += margin;

	if ( mapExtent.isInRegionNoZ( position ) == FALSE )
  {
    if ( position.x > mapExtent.hi.x )
      position.x = mapExtent.hi.x;
    else if ( position.x < mapExtent.lo.x )
      position.x = mapExtent.lo.x;

    if ( position.y > mapExtent.hi.y )
      position.y = mapExtent.hi.y;
    else if ( position.y < mapExtent.lo.y )
      position.y = mapExtent.lo.y;

    position.z = TheTerrainLogic->getGroundHeight( position.x, position.y );
  }
}


/**
 * Move to given position(s)
 */
void AIGroup::groupMoveToPosition( const Coord3D *p_posIn, Bool addWaypoint, CommandSourceType cmdSource )
{

  Coord3D position = *p_posIn;
  Coord3D *pos = &position;

	// compute current centroid of the team
	Coord3D center;
	Coord2D min;
	Coord2D max;
	Coord3D dest;
	Bool tightenGroup = FALSE;

	Bool isFormation = getMinMaxAndCenter( &min, &max, &center );
#ifdef SAGE_TEST_HOOKS
	// GENERALS42_ORDERLOG=1: one line per group move order (who, where from, where to)
	{
		static const Bool s_orderLog = getenv("GENERALS42_ORDERLOG") != nullptr;
		if (s_orderLog && cmdSource == CMD_FROM_PLAYER)
			fprintf(stderr, "[GROUPORDER] f%d members=%d box=(%.0f,%.0f)-(%.0f,%.0f) center=(%.0f,%.0f) to=(%.0f,%.0f) waypoint=%d\n",
				(Int)TheGameLogic->getFrame(), (Int)m_memberList.size(), min.x, min.y, max.x, max.y, center.x, center.y, pos->x, pos->y, (Int)addWaypoint);
	}
#endif
	if (addWaypoint)
  {
    isFormation = false;
  }

	// Retro42 arrival: a fresh group order clears every member's "settled" state; the vehicle fan
	// re-sets it for units it dispatches. So re-ordering un-settles them, and only the current
	// fan arrival is protected from moveAllies shoving.
	if (!addWaypoint) {
		for (std::list<Object *>::iterator si = m_memberList.begin(); si != m_memberList.end(); ++si)
			if ((*si)->getAIUpdateInterface()) (*si)->getAIUpdateInterface()->setGroupArrivalMember(false);
	}

	// a new order for these units cancels any wave still waiting for them
	TheAI->cancelMoveWavesFor(m_memberList);
	// Channel move: one channel for the whole order, no waves and no corridor.
	std::set<Object *> channelHandled;
	Bool channelDispatched = false;
	if (groupMovementOn() && !addWaypoint && !isFormation)
	{
		if (m_dirty)
			recompute();
		channelDispatched = friend_moveAlongChannel( pos, cmdSource, channelHandled );
	}

	// Move waves: above the corridor cap, only the nearest wave moves now; the rest queue up.
	MemberListScope* waveScope = nullptr;
	std::list<Object *> waveMembers;
	if (!channelDispatched && !addWaypoint && !isFormation && !groupNoCorridor() && groupWavesOn() && cmdSource == CMD_FROM_PLAYER
			&& (Int)m_memberList.size() > groupCorridorMaxUnits() && !onlySoldiers( m_memberList ))
	{
		std::vector<std::pair<Real, Object *> > byDist;
		std::vector<Object *> others;   // aircraft, immobile, no AI: go with the first wave
		for (std::list<Object *>::iterator si = m_memberList.begin(); si != m_memberList.end(); ++si)
		{
			Object* o = *si;
			AIUpdateInterface* oai = o->getAIUpdateInterface();
			if (oai == nullptr || o->isKindOf(KINDOF_AIRCRAFT) || o->isKindOf(KINDOF_IMMOBILE) || !oai->isDoingGroundMovement())
			{
				others.push_back(o);
				continue;
			}
			Real dx = o->getPosition()->x - pos->x, dy = o->getPosition()->y - pos->y;
			byDist.push_back(std::make_pair(dx*dx + dy*dy, o));
		}
		std::stable_sort( byDist.begin(), byDist.end(), firstIsLess );   // by distance, then list order
		const Int waveSize = groupWaveSize();
		for (size_t i = 0; i < byDist.size(); ++i)
		{
			Int wave = (Int)(i / waveSize);
			if (wave == 0)
				waveMembers.push_back(byDist[i].second);
		}
		for (size_t i = 0; i < others.size(); ++i)
			waveMembers.push_back(others[i]);
		// A waiting wave stops where it is (GENERALS42_WAVEHOLD=0 keeps the old behaviour: it carried
		// on with whatever it was doing until its wave fired, so a re-ordered army answered group by
		// group and felt out of control).
		static const Bool s_waveHold = !(getenv("GENERALS42_WAVEHOLD") != nullptr && atoi(getenv("GENERALS42_WAVEHOLD")) == 0);
		for (size_t start = waveSize; start < byDist.size(); start += waveSize)
		{
			std::vector<ObjectID> ids;
			for (size_t i = start; i < byDist.size() && i < start + waveSize; ++i)
			{
				ids.push_back(byDist[i].second->getID());
				AIUpdateInterface* wai = byDist[i].second->getAIUpdateInterface();
				if (s_waveHold && wai && !wai->isIdle())
					wai->aiIdle( cmdSource );
			}
			Coord3D g = *pos;
			TheAI->queueMoveWave(TheGameLogic->getFrame() + (UnsignedInt)(groupWaveGap() * (Int)(start / waveSize)), ids, g, (Int)cmdSource, (Int)byDist.size());
		}
		if (waveMembers.size() < m_memberList.size())
		{
			m_arrivalTotalHint = (Int)byDist.size();   // the first wave parks for the whole order too
			waveScope = new MemberListScope(this);
			m_memberList = waveMembers;
			m_memberListSize = (UnsignedInt)waveMembers.size();
			m_dirty = true;
			isFormation = getMinMaxAndCenter( &min, &max, &center );
			if (addWaypoint)
				isFormation = false;
		}
	}
	std::unique_ptr<MemberListScope> waveScopeOwner(waveScope);


	// units the corridor movers dispatched; the per-unit loop below skips them
	std::set<Object *> corridorHandled;
	if (!channelDispatched && !addWaypoint && !isFormation && !groupNoCorridor()) {
		std::vector<std::vector<Object *> > clusters;
		if (groupClusterOn())
			buildMoveClusters(m_memberList, clusters);
		else
			clusters.push_back(std::vector<Object *>(m_memberList.begin(), m_memberList.end()));
		// the corridor functions read m_memberList: run them on each cluster in turn by narrowing
		// the list (membership itself is untouched — removing members would delete an emptied
		// group under RETAIL_COMPATIBLE_AIGROUP), then restore it.
		const std::list<Object *> fullList = m_memberList;
		const UnsignedInt fullSize = m_memberListSize;
		// the cap counts the whole order: clusters of one big order share the same passes, and
		// two lane-following bands crossing at a pass jam like one oversized band
		m_anchorsOnly = ((Int)m_memberList.size() > groupCorridorMaxUnits());
		for (size_t c = 0; c < clusters.size(); ++c)
		{
			m_memberList.assign(clusters[c].begin(), clusters[c].end());
			m_memberListSize = (UnsignedInt)clusters[c].size();
			m_dirty = true;
			friend_computeGroundPath(pos, cmdSource);
			Bool inf = friend_moveInfantryToPos(pos, cmdSource);
			Bool veh = friend_moveVehicleToPos(pos, cmdSource);
			for (size_t u = 0; u < clusters[c].size(); ++u)
			{
				Object* obj = clusters[c][u];
				if ((inf && obj->isKindOf(KINDOF_INFANTRY)) || (veh && obj->isKindOf(KINDOF_VEHICLE)))
					corridorHandled.insert(obj);
			}
		}
		m_memberList = fullList;
		m_memberListSize = fullSize;
		m_anchorsOnly = false;
		m_arrivalTotalHint = 0;
		m_dirty = true;
	}
	if (m_dirty)
		recompute();

	std::list<Object *>::iterator i;
	if( !isFormation && cmdSource == CMD_FROM_PLAYER && TheGlobalData->m_groupMoveClickToGatherFactor > 0.0f )
	{
		ScaleRect2D( &min, &max, TheGlobalData->m_groupMoveClickToGatherFactor );

		if( Coord3DInsideRect2D( pos, &min, &max ) )
		{
			tightenGroup = TRUE;
		}
	}

  Real extraMargin = 0.0f;

	for( i = m_memberList.begin(); i != m_memberList.end(); ++i )
	{
    const Object *groupMember = (*i);

    if ( groupMember->isKindOf( KINDOF_PRODUCED_AT_HELIPAD ) )//helicopter
    {
      isFormation = FALSE;
      extraMargin = MAX( extraMargin, groupMember->getGeometryInfo().getMajorRadius() );
    }
    else if ( groupMember->isKindOf( KINDOF_AIRCRAFT ) )// fixed wing aircraft only
    {
			if ( groupMember->getAI() && groupMember->getAI()->isDoingGroundMovement() == FALSE ) //if unit is airborne
      {
				tightenGroup = FALSE;	// Don't tighten aircraft.  It is a bad idea. jba.
				isFormation = FALSE;//then keep spread formation after move
      }

      extraMargin = MAX( extraMargin, STD_AIRCRAFT_EXTRA_MARGIN );
		}
	}

  Int margin = STD_WAYPOINT_CLAMP_MARGIN + extraMargin;
  clampWaypointPosition( position, margin );




	if (tightenGroup)
	{
		isFormation = false;
		if (!addWaypoint) {
			Int dx = (max.x-min.x)/PATHFIND_CELL_SIZE_F;
			Int dy = (max.x-min.x)/PATHFIND_CELL_SIZE_F;
			Int cells = (dx*dy);
			if (cells<2000) {
				groupTightenToPosition(pos, false, cmdSource);
				return;
			}
		}
	}

	if (isFormation) {
		friend_computeGroundPath(pos, cmdSource);
		friend_moveFormationToPos(pos, cmdSource);
		return;
	}

	// Move.
	MemoryPoolObjectHolder iterHolder;
	SimpleObjectIterator *iter = newInstance(SimpleObjectIterator);
	iterHolder.hold(iter);
	for( i = m_memberList.begin(); i != m_memberList.end(); ++i )
	{
		Real dx, dy;
		if ((*i)->isDisabledByType( DISABLED_HELD ) )
		{
			continue; // don't bother telling the occupants to move.
		}
		if( (*i)->isKindOf( KINDOF_IMMOBILE ) )
		{
			continue;
		}
		if( (*i)->getAI()==nullptr )
		{
			continue;
		}
		if (channelHandled.count(*i)) {
			continue;
		}
		if ((*i)->isKindOf(KINDOF_INFANTRY) && corridorHandled.count(*i)) {
			continue;
		}
		if ((*i)->isKindOf(KINDOF_VEHICLE) && corridorHandled.count(*i))
		{
			if( (*i)->getAI()->isDoingGroundMovement() )
			{
				Object *obj = (*i);
				if( !obj->isKindOf( KINDOF_CLIFF_JUMPER ) )
				{
					//Not a cliff-jumper-offer unit.
					continue;
				}
			}
		}
		Coord3D unitPos = *((*i)->getPosition());
		TheAI->pathfinder()->removeGoal(*i);
		dx = unitPos.x - pos->x;
		dy = unitPos.y - pos->y;
		// adjust so units are sorted first by move priority.
		Real adjust = 0;
#if 0	 // Nope.  jba.
		LocomotorPriority movePriority = LOCO_MOVES_FRONT;
		AIUpdateInterface *ai = (*i)->getAIUpdateInterface();
		if (ai->getCurLocomotor()) {
			movePriority = ai->getCurLocomotor()->getMovePriority();
			if (movePriority == LOCO_MOVES_MIDDLE) {
				adjust = 100*100*PATHFIND_CELL_SIZE_F*PATHFIND_CELL_SIZE_F;
			} else if (movePriority == LOCO_MOVES_BACK) {
				adjust = 200*200*PATHFIND_CELL_SIZE_F*PATHFIND_CELL_SIZE_F;
			}
		}
#endif
		iter->insert((*i), adjust + dx*dx+dy*dy);
	}

	Coord3D goalPos = *pos;
	iter->sort(ITER_SORTED_NEAR_TO_FAR);
	// Works better if you let the near units get the first paths... jba.
	// Move the ones nearest the goal first.  Reduces collision problems later.
	Object *theUnit;
	Bool firstUnit = true;
	for (theUnit = iter->first(); theUnit; theUnit = iter->next())
	{
		theUnit->setFormationID(NO_FORMATION_ID);
		AIUpdateInterface *ai = theUnit->getAIUpdateInterface();
		if (firstUnit) {
			if (isFormation) {
				Coord2D v;
				theUnit->getFormationOffset(&v);
				goalPos.x -= v.x;
				goalPos.y -= v.y;
			}	else {
				center = *theUnit->getPosition();
			}
			firstUnit = false;
		}
		computeIndividualDestination( &dest, &goalPos, theUnit, &center, isFormation );

		if( cmdSource == CMD_FROM_PLAYER && theUnit->getStatusBits().test( OBJECT_STATUS_CAN_STEALTH ) && ai->canAutoAcquire() )
		{
			//When ordering a combat stealth unit to move, there is a single special case we want to handle.
			//When a stealth unit is currently not stealthed and doesn't autoacquire while stealthed,
			//then when the player specifically orders the unit to stop, we want to not autoacquire until
			//he is able to stealth again. Of course, if he's detected, then don't bother trying.
			if( !theUnit->getStatusBits().test( OBJECT_STATUS_STEALTHED ) && !theUnit->getStatusBits().test( OBJECT_STATUS_DETECTED ) )
			{
				//Not stealthed, not detected -- so do auto-acquire while stealthed?
				if( !ai->canAutoAcquireWhileStealthed() )
				{
          StealthUpdate *stealth = theUnit->getStealth();
					if( stealth )
					{
						//Delay the mood check time (for autoacquire) until after the unit can stealth again.
						UnsignedInt stealthFrames = stealth->getStealthDelay();
						//Skew it a little due to having a large group selected.
						UnsignedInt randomFrames = GameLogicRandomValue( 0, LOGICFRAMES_PER_SECOND );
						ai->setNextMoodCheckTime( TheGameLogic->getFrame() + stealthFrames + randomFrames );
					}
				}
			}
		}

		if( !addWaypoint )
		{
			ai->aiMoveToPosition( &dest, cmdSource );
		}
		else
		{
			ai->aiFollowPathAppend(&dest, cmdSource);
		}
	}
}

//-------------------------------------------------------------------------------------------------
// AI Command Interface implementation for AIGroup
//

/**
 * Scatter
 */
void AIGroup::groupScatter( CommandSourceType cmdSource )
{
	if (m_dirty)
		recompute();

	std::list<Object *>::iterator i;
	// compute current centroid of the team
	Coord3D center;
	Coord2D min;
	Coord2D max;
	Coord3D dest;

	getMinMaxAndCenter( &min, &max, &center );

	// Move.
	MemoryPoolObjectHolder iterHolder;
	SimpleObjectIterator *iter = newInstance(SimpleObjectIterator);
	iterHolder.hold(iter);
	for( i = m_memberList.begin(); i != m_memberList.end(); ++i )
	{
		Real dx, dy;
		if ((*i)->isDisabledByType( DISABLED_HELD ) )
		{
			continue; // don't bother telling the occupants to move.
		}
		if( (*i)->isKindOf( KINDOF_IMMOBILE ) )
		{
			continue;
		}
		if( (*i)->getAI()==nullptr )
		{
			continue;
		}
		Coord3D unitPos = *((*i)->getPosition());
		TheAI->pathfinder()->removeGoal(*i);
		dx = unitPos.x - center.x;
		dy = unitPos.y - center.y;
		iter->insert((*i), dx*dx+dy*dy);
	}

	iter->sort(ITER_SORTED_FAR_TO_NEAR);
	Object *theUnit;
	for (theUnit = iter->first(); theUnit; theUnit = iter->next())
	{
		center.x -= 0.01f;
		AIUpdateInterface *ai = theUnit->getAIUpdateInterface();
		Coord3D unitPos = *theUnit->getPosition();
		Coord2D delta;
		dest = unitPos;
		delta.x = unitPos.x - center.x;
		delta.y = unitPos.y - center.y;
		delta.normalize();
		dest.x += delta.x*4*theUnit->getGeometryInfo().getBoundingCircleRadius();
		dest.y += delta.y*4*theUnit->getGeometryInfo().getBoundingCircleRadius();
		ai->aiMoveToPosition( &dest, cmdSource );
	}
}


const Real CIRCLE = ( 2.0f * PI );

void getHelicopterOffset( Coord3D& posOut, Int idx )
{
  if (idx == 0)
    return;

  Real assumedHeliDiameter = 70.0f;
  Real radius = assumedHeliDiameter;
  Real circumference = radius * CIRCLE;
  Real angle = 0;
  Real angleBetweenEachChopper = assumedHeliDiameter / circumference * CIRCLE;
  for (Int h = 1; h < idx; ++h )
  {
    angle += angleBetweenEachChopper;

    if ( angle > CIRCLE )
    {
      radius += assumedHeliDiameter;
      circumference = radius * CIRCLE;
      angleBetweenEachChopper = assumedHeliDiameter / circumference * CIRCLE;
      angle -= CIRCLE;
    }
  }

  Coord3D tempCtr = posOut;
  posOut.x = tempCtr.x + (WWMath::SinTrig(angle) * radius);
  posOut.y = tempCtr.y + (WWMath::CosTrig(angle) * radius);

}


/**
 * Move to given position(s), tightening the formation
 */
void AIGroup::groupTightenToPosition( const Coord3D *pos, Bool addWaypoint, CommandSourceType cmdSource )
{
	//Kris: Disabled (because its not used to make a logical difference)
	//Bool outsideOfBounds = true;
	Coord3D center;
	Coord2D min;
	Coord2D max;
	if( cmdSource == CMD_FROM_PLAYER && TheGlobalData->m_groupMoveClickToGatherFactor > 0.0f )
	{
		getMinMaxAndCenter( &min, &max, &center );
		//Kris: Disabled (because its not used to make a logical difference)
		//if( Coord3DInsideRect2D( pos, &min, &max ) )
		//{
		//	outsideOfBounds = FALSE;
		//}
	}
	// Tighten.
	MemoryPoolObjectHolder iterHolder;
	SimpleObjectIterator *iter = newInstance(SimpleObjectIterator);
	iterHolder.hold(iter);

	std::list<Object *>::iterator i;
	for( i = m_memberList.begin(); i != m_memberList.end(); ++i )	{
		Real dx, dy;
		Coord3D unitPos = *((*i)->getPosition());
		if ((*i)->isDisabledByType( DISABLED_HELD ) )
		{
			continue; // don't bother telling the occupants to move.
		}
		if( (*i)->isKindOf( KINDOF_IMMOBILE ) )
		{
			continue;
		}
		if( (*i)->getAI()==nullptr )
		{
			continue;
		}
		dx = unitPos.x - pos->x;
		dy = unitPos.y - pos->y;
		iter->insert((*i), dx*dx+dy*dy);
	}

	iter->sort(ITER_SORTED_NEAR_TO_FAR);
	// Works better if you let the near units get the first paths... jba.

  // Need a special case for helicopters, which do tighten when in groups
  // but who do not reserve ground when they pathfind
  // so we will send each new helicopter found in this list to a discrete
  // offset from 'pos' from the s_helicopterFormation table
  // a more elegant solution should have been added to AIPathfind, but given
  // the late date, this is much safer.

  Int heliIdx = 0;
	Object *theUnit;
	for (theUnit = iter->first(); theUnit; theUnit = iter->next())
	{
		AIUpdateInterface *ai = theUnit->getAIUpdateInterface();
		if( !addWaypoint )
		{
      if ( theUnit->isKindOf( KINDOF_PRODUCED_AT_HELIPAD ) ) //NEW
      {
        Coord3D heliOffs = *pos;
        getHelicopterOffset( heliOffs, heliIdx++ );
        ai->aiTightenToPosition( &heliOffs, CMD_FROM_AI );//NEW
      }
      else
  			ai->aiTightenToPosition( pos, cmdSource );
		}
		else
		{
			ai->aiFollowPathAppend(pos, cmdSource);
		}
	}

	for (theUnit = iter->first(); theUnit; theUnit = iter->next())
	{
		Coord3D unitPos = *theUnit->getPosition();
		TheAI->pathfinder()->updatePos(theUnit, &unitPos);
	}
}




/**
 * Start following the path from the given point
 */
void AIGroup::groupFollowWaypointPath( const Waypoint *way, CommandSourceType cmdSource )
{
	std::list<Object *>::iterator i;
	for( i = m_memberList.begin(); i != m_memberList.end(); ++i )
	{
		AIUpdateInterface *ai = (*i)->getAIUpdateInterface();
		if (ai)
		{
			ai->aiFollowWaypointPath( way, cmdSource );
		}
	}
}

/**
 * Start following the path from the given point
 */
void AIGroup::groupFollowWaypointPathExact( const Waypoint *way, CommandSourceType cmdSource )
{
	std::list<Object *>::iterator i;
	for( i = m_memberList.begin(); i != m_memberList.end(); ++i )
	{
		AIUpdateInterface *ai = (*i)->getAIUpdateInterface();
		if (ai)
		{
			ai->aiFollowWaypointPathExact( way, cmdSource );
		}
	}
}

/**
 * Move to given position and unload transports.
 */
void AIGroup::groupMoveToAndEvacuate( const Coord3D *pos, CommandSourceType cmdSource )
{
	std::list<Object *>::iterator i;
	for( i = m_memberList.begin(); i != m_memberList.end(); ++i )
	{
		AIUpdateInterface *ai = (*i)->getAIUpdateInterface();
		if (ai)
		{
			ai->aiMoveToAndEvacuate( pos, cmdSource );
		}
	}
}

/**
 * Move to given position and unload transports.
 * transport returns and deletes itself.
 */
void AIGroup::groupMoveToAndEvacuateAndExit( const Coord3D *pos, CommandSourceType cmdSource )
{
	std::list<Object *>::iterator i;
	for( i = m_memberList.begin(); i != m_memberList.end(); ++i )
	{
		AIUpdateInterface *ai = (*i)->getAIUpdateInterface();
		if (ai)
		{
			ai->aiMoveToAndEvacuateAndExit( pos, cmdSource );
		}
	}
}

/**
 * Start following the path from the given point
 */
void AIGroup::groupFollowWaypointPathAsTeam( const Waypoint *way, CommandSourceType cmdSource )
{
	std::list<Object *>::iterator i;
	for( i = m_memberList.begin(); i != m_memberList.end(); ++i )
	{
		AIUpdateInterface *ai = (*i)->getAIUpdateInterface();
		if (ai)
		{
			ai->aiFollowWaypointPathAsTeam( way, cmdSource );
		}
	}
}

/**
 * Start following the path from the given point
 */
void AIGroup::groupFollowWaypointPathAsTeamExact( const Waypoint *way, CommandSourceType cmdSource )
{
	std::list<Object *>::iterator i;
	for( i = m_memberList.begin(); i != m_memberList.end(); ++i )
	{
		AIUpdateInterface *ai = (*i)->getAIUpdateInterface();
		if (ai)
		{
			ai->aiFollowWaypointPathExactAsTeam( way, cmdSource );
		}
	}
}

//Callback for groupIdle -- contained buildings.
void makeMemberStop( Object *obj, void* userData )
{
	CommandSourceType cmdSource = *((CommandSourceType*)userData);
	if( obj )
	{
		AIUpdateInterface *ai = obj->getAI();
		if( ai )
		{
			ai->aiIdle( cmdSource );
		}
	}
}

/**
 * Enter the idle state.
 */
void AIGroup::groupIdle(CommandSourceType cmdSource)
{
	std::list<Object *>::iterator i;
	for( i = m_memberList.begin(); i != m_memberList.end(); ++i )
	{
		Object *obj = *i;

		AIUpdateInterface *ai = obj->getAIUpdateInterface();
		if (ai)
		{
			ai->aiIdle(cmdSource);

			if( cmdSource == CMD_FROM_PLAYER && obj->getStatusBits().test( OBJECT_STATUS_CAN_STEALTH ) && ai->canAutoAcquire() )
			{
				//When ordering a combat stealth unit to stop, there is a single special case we want to handle.
				//When a stealth unit is currently not stealthed and doesn't autoacquire while stealthed,
				//then when the player specifically orders the unit to stop, we want to not autoacquire until
				//he is able to stealth again. Of course, if he's detected, then don't bother trying.
				if( !obj->getStatusBits().test( OBJECT_STATUS_STEALTHED ) && !obj->getStatusBits().test( OBJECT_STATUS_DETECTED ) )
				{
					//Not stealthed, not detected -- so do auto-acquire while stealthed?
					if( !ai->canAutoAcquireWhileStealthed() )
					{
            StealthUpdate *stealth = obj->getStealth();
						if( stealth )
						{
							//Delay the mood check time (for autoacquire) until after the unit can stealth again.
							UnsignedInt stealthFrames = stealth->getStealthDelay();
							//Skew it a little due to having a large group selected.
							UnsignedInt randomFrames = GameLogicRandomValue( 0, LOGICFRAMES_PER_SECOND );
							ai->setNextMoodCheckTime( TheGameLogic->getFrame() + stealthFrames + randomFrames );
						}
					}
				}
			}
		}
		else
		{
			//Handle garrisoned buildings.
			ContainModuleInterface *contain = obj->getContain();
			if( contain )
			{
				contain->iterateContained( makeMemberStop, &cmdSource, false );
			}
		}

		//Also handle slaves. If we have slaves, then order them to stop too!
		SpawnBehaviorInterface *spawnInterface = obj->getSpawnBehaviorInterface();
		if( spawnInterface )
		{
			spawnInterface->orderSlavesToGoIdle( cmdSource );
			//Do we need to delay mood check?
		}

	}
}

/**
 * Follow the path defined by the given array of points
 */
void AIGroup::groupFollowPath( const std::vector<Coord3D>* path, Object *ignoreObject, CommandSourceType cmdSource )
{
}

/**
 * Attack given object
 */
/**
 * Attack given object
 */
void AIGroup::groupAttackObjectPrivate( Bool forced, Object *victim, Int maxShotsToFire, CommandSourceType cmdSource )
{
	if (!victim) {
		// Hard to kill em if they're already dead.  jba
		return;
	}
	// Retro42: vehicles far from the target drive there as one group
	std::set<Object *> driving;
	friend_driveToAttack( forced, victim, maxShotsToFire, cmdSource, driving );
	Coord3D victimPos = *victim->getPosition();
	MemoryPoolObjectHolder iterHolder;
	SimpleObjectIterator *iter = newInstance(SimpleObjectIterator);
	iterHolder.hold(iter);

	std::list<Object *>::iterator i;
	for( i = m_memberList.begin(); i != m_memberList.end(); ++i )	{
		Real dx, dy;
		Coord3D unitPos = *((*i)->getPosition());
		dx = unitPos.x - victimPos.x;
		dy = unitPos.y - victimPos.y;
		iter->insert((*i), dx*dx+dy*dy);
	}

	iter->sort(ITER_SORTED_NEAR_TO_FAR);
	// Works better if you let the near units get the first paths... jba.
	Object *theUnit;
	for (theUnit = iter->first(); theUnit; theUnit = iter->next())
	{
		//Determine if this object is a garrisoned container capable of firing!
		//If so, order everyone inside to attack as well!
		ContainModuleInterface *contain = theUnit->getContain();
		if( contain && contain->isPassengerAllowedToFire() )
		{
			//Loop through each member and order them to attack the same target (if possible)
			const ContainedItemsList* items = contain->getContainedItemsList();
			if (items)
			{
				for( ContainedItemsList::const_iterator it = items->begin(); it != items->end(); ++it )
				{
					Object* garrisonedMember = *it;
					CanAttackResult result = garrisonedMember->getAbleToAttackSpecificObject( forced ? ATTACK_NEW_TARGET_FORCED : ATTACK_NEW_TARGET, victim, cmdSource );
					if( result == ATTACKRESULT_POSSIBLE || result == ATTACKRESULT_POSSIBLE_AFTER_MOVING )
					{
						AIUpdateInterface *memberAI = garrisonedMember->getAI();
						if( memberAI )
						{
							if (forced)
								memberAI->aiForceAttackObject( victim, maxShotsToFire, cmdSource );
							else
								memberAI->aiAttackObject( victim, maxShotsToFire, cmdSource );
						}
					}
				}
			}
		}

		//Do a check to see if we have a hive object that has slaved objects.
		SpawnBehaviorInterface *spawnInterface = theUnit->getSpawnBehaviorInterface();
		if( spawnInterface && !spawnInterface->doSlavesHaveFreedom() )
		{
			spawnInterface->orderSlavesToAttackTarget( victim, maxShotsToFire, cmdSource );
		}

		//Order the specific group object to attack!
		AIUpdateInterface *ai = theUnit->getAIUpdateInterface();
		if( ai && theUnit != victim && driving.count( theUnit ) == 0 )
		{
			if (forced)
				ai->aiForceAttackObject( victim, maxShotsToFire, cmdSource );
			else
				ai->aiAttackObject( victim, maxShotsToFire, cmdSource );
		}
	}
}

/**
 * Attack the given team
 */
void AIGroup::groupAttackTeam( const Team *team, Int maxShotsToFire, CommandSourceType cmdSource )
{
	if (!team) {
		// Hard to kill em if they're already dead.  jba
		return;
	}
	std::list<Object *>::iterator i;
	for( i = m_memberList.begin(); i != m_memberList.end(); ++i )
	{
		AIUpdateInterface *ai = (*i)->getAIUpdateInterface();
		if (ai)
		{
			ai->aiAttackTeam( team, maxShotsToFire, cmdSource );
		}
	}
}

/**
 * Attack given spot
 */
void AIGroup::groupAttackPosition( const Coord3D *pos, Int maxShotsToFire, CommandSourceType cmdSource )
{
	Coord3D attackPos;
	if( pos )
	{
		attackPos = *pos;
	}
	std::list<Object *>::iterator i;
	for( i = m_memberList.begin(); i != m_memberList.end(); ++i )
	{
		if( !pos )
		{
			//If you specify a nullptr position, it means you are attacking your own location.
			attackPos.set( *(*i)->getPosition() );
		}

		//This code allows garrisoned buildings to force attack a ground position
		//-----------------------------------------------------------------------
		//Determine if this object is a garrisoned container capable of firing!
		//If so, order everyone inside to attack as well!
		ContainModuleInterface *contain = (*i)->getContain();
		if( contain && contain->isPassengerAllowedToFire() )
		{
			//Loop through each member and order them to attack the same target (if possible)
			const ContainedItemsList* items = contain->getContainedItemsList();
			if (items)
			{
				for( ContainedItemsList::const_iterator it = items->begin(); it != items->end(); ++it )
				{
					Object* garrisonedMember = *it;
					CanAttackResult result = garrisonedMember->getAbleToUseWeaponAgainstTarget( ATTACK_NEW_TARGET, nullptr, &attackPos, cmdSource ) ;
					if( result == ATTACKRESULT_POSSIBLE || result == ATTACKRESULT_POSSIBLE_AFTER_MOVING )
					{
						AIUpdateInterface *memberAI = garrisonedMember->getAI();
						if( memberAI )
						{
							memberAI->aiAttackPosition( &attackPos, maxShotsToFire, cmdSource );
						}
					}
				}
			}
		}

		//Also handle slaves. If we have slaves, then order them to stop too!
		SpawnBehaviorInterface *spawnInterface = (*i)->getSpawnBehaviorInterface();
		if( spawnInterface && !spawnInterface->doSlavesHaveFreedom() )
		{
			spawnInterface->orderSlavesToAttackPosition( &attackPos, maxShotsToFire, cmdSource );
		}

		AIUpdateInterface *ai = (*i)->getAIUpdateInterface();
		if (ai)
		{
			ai->aiAttackPosition( &attackPos, maxShotsToFire, cmdSource );
		}
	}
}

/**
 * Attack move to a location
 */
void AIGroup::groupAttackMoveToPosition( const Coord3D *pos, Int maxShotsToFire, CommandSourceType cmdSource )
{
	std::list<Object *>::iterator i;
	for( i = m_memberList.begin(); i != m_memberList.end(); ++i )
	{
		AIUpdateInterface *ai = (*i)->getAIUpdateInterface();
		if (ai)
		{
			if ((*i)->isAbleToAttack())
				ai->aiAttackMoveToPosition( pos, maxShotsToFire, cmdSource );
			else
				ai->aiMoveToPosition( pos, cmdSource );
		}
	}
}

/**
 * Retro42 patrol: each member independently attack-follows the clicked point path (looping).
 */
void AIGroup::groupAttackFollowPath( const std::vector<Coord3D>* path, Bool loop, CommandSourceType cmdSource )
{
	std::list<Object *>::iterator i;
	for( i = m_memberList.begin(); i != m_memberList.end(); ++i )
	{
		AIUpdateInterface *ai = (*i)->getAIUpdateInterface();
		if (ai)
		{
			std::vector<Coord3D> memberPath = *path;	// the ai command consumes the vector
			ai->aiAttackFollowPath( &memberPath, loop, cmdSource );
		}
	}
}

/**
 * Retro42 stances: put the whole selection on one rung. `stance` is an absolute UnitStance, or -1
 * to cycle.
 *
 * The cycle rule itself lives in Stance::nextRung so the client can name the resulting rung on
 * screen without a second copy of it.
 *
 * There is no per-unit-class filtering here on purpose: every unit has all three rungs. For some
 * units two rungs happen to mean the same thing (a GLA Worker cannot crush, so its Engage is its
 * retreat behaviour) and that is fine -- it beats a control that silently does nothing for half of
 * a mixed selection.
 */
void AIGroup::groupSetStance( Int stance, CommandSourceType cmdSource )
{
	std::list<Object *>::iterator i;

	if (stance < 0)
	{
		Int common = -1;
		Bool mixed = FALSE;
		for( i = m_memberList.begin(); i != m_memberList.end(); ++i )
		{
			AIUpdateInterface *ai = (*i)->getAIUpdateInterface();
			if (!ai)
				continue;
			const Int s = (Int)ai->getStance();
			if (common < 0)
				common = s;
			else if (common != s)
			{
				mixed = TRUE;
				break;
			}
		}
		if (common < 0)
			return;										// nothing in the group has an AI to put on a rung
		stance = (Int)Stance::nextRung( (UnitStance)common, mixed );
	}

	if (stance < 0 || stance >= (Int)STANCE_COUNT)
		return;

	for( i = m_memberList.begin(); i != m_memberList.end(); ++i )
	{
		AIUpdateInterface *ai = (*i)->getAIUpdateInterface();
		if (ai)
			ai->setStance( (UnitStance)stance );
	}
}

/**
 * Begin "seek and destroy"
 */
void AIGroup::groupHunt( CommandSourceType cmdSource )
{
	std::list<Object *>::iterator i;
	for( i = m_memberList.begin(); i != m_memberList.end(); ++i )
	{
		AIUpdateInterface *ai = (*i)->getAIUpdateInterface();
		if (ai)
		{
			ai->aiHunt( cmdSource );
		}
	}
}


/**
 * Repair the given object
 */
void AIGroup::groupRepair( Object *obj, CommandSourceType cmdSource )
{
	std::list<Object *>::iterator i;
	for( i = m_memberList.begin(); i != m_memberList.end(); ++i )
	{
		AIUpdateInterface *ai = (*i)->getAIUpdateInterface();
		if (ai)
		{
			ai->aiRepair( obj, cmdSource );
		}
	}
}

/**
	* Resume construction on object
	*/
void AIGroup::groupResumeConstruction( Object *obj, CommandSourceType cmdSource )
{
	std::list<Object *>::iterator i;
	for( i = m_memberList.begin(); i != m_memberList.end(); ++i )
	{
		AIUpdateInterface *ai = (*i)->getAIUpdateInterface();
		if (ai)
		{
			ai->aiResumeConstruction( obj, cmdSource );
		}
	}
}

/**
 * Get healed at the heal depot
 */
void AIGroup::groupGetHealed( Object *healDepot, CommandSourceType cmdSource )
{
	std::list<Object *>::iterator i;
	for( i = m_memberList.begin(); i != m_memberList.end(); ++i )
	{
		AIUpdateInterface *ai = (*i)->getAIUpdateInterface();
		if (ai)
		{
			ai->aiGetHealed( healDepot, cmdSource );
		}
	}
}

/**
 * Get repaired at the repair depot
 */
void AIGroup::groupGetRepaired( Object *repairDepot, CommandSourceType cmdSource )
{
	std::list<Object *>::iterator i;
	for( i = m_memberList.begin(); i != m_memberList.end(); ++i )
	{
		AIUpdateInterface *ai = (*i)->getAIUpdateInterface();
		if (ai)
		{
			ai->aiGetRepaired( repairDepot, cmdSource );
		}
	}
}

/**
 * Enter the given object
 */
void AIGroup::groupEnter( Object *obj, CommandSourceType cmdSource )
{
	std::list<Object *>::iterator i;
	for( i = m_memberList.begin(); i != m_memberList.end(); ++i )
	{
		AIUpdateInterface *ai = (*i)->getAIUpdateInterface();
		if (ai)
		{
			ai->aiEnter( obj, cmdSource );
		}
	}
}

/**
 * Get near given object and wait for enter clearance
 */
void AIGroup::groupDock( Object *obj, CommandSourceType cmdSource )
{
	std::list<Object *>::iterator i;
	for( i = m_memberList.begin(); i != m_memberList.end(); ++i )
	{
		AIUpdateInterface *ai = (*i)->getAIUpdateInterface();
		if (ai)
		{
			ai->aiDock( obj, cmdSource );
		}
	}
}

/**
 * Get out of whatever it is inside of
 */
void AIGroup::groupExit( Object *objectToExit,  CommandSourceType cmdSource )
{
	std::list<Object *>::iterator i;
	for( i = m_memberList.begin(); i != m_memberList.end(); ++i )
	{
		AIUpdateInterface *ai = (*i)->getAIUpdateInterface();
		if (ai)
		{
			ai->aiExit( objectToExit, cmdSource );
		}
	}
}

/**
 * Empty its contents
 */
void AIGroup::groupEvacuate( CommandSourceType cmdSource )
{
	std::list<Object *>::iterator i;
	for( i = m_memberList.begin(); i != m_memberList.end(); ++i )
	{
		AIUpdateInterface *ai = (*i)->getAIUpdateInterface();
		if (ai)
		{
			if( (*i)->isKindOf( KINDOF_AIRCRAFT ) && (*i)->isAirborneTarget() )
			{
				//Calculate the highest point on the ground to drop off troops (chinook or other air transports)
				Coord3D pos = *((*i)->getPosition());
				PathfindLayerEnum layerAtDest = TheTerrainLogic->getHighestLayerForDestination( &pos );
				pos.z = TheTerrainLogic->getLayerHeight( pos.x, pos.y, layerAtDest );
				ai->aiMoveToAndEvacuate( &pos, cmdSource );
			}
			else
			{
				ai->aiEvacuate( FALSE, cmdSource );
			}
		}
		else if( (*i)->isKindOf( KINDOF_STRUCTURE ) )
		{
			//Buildings don't normally have AIUpdateInterfaces. In this special
			//case, simple call the function directly. Special powers work in a similar
			//manner.
			ContainModuleInterface *contain = (*i)->getContain();
			if( contain )
			{
				contain->orderAllPassengersToExit( cmdSource, FALSE );
			}
		}
	}
}

/**
	* Execute railed transport behavior
	*/
void AIGroup::groupExecuteRailedTransport( CommandSourceType cmdSource )
{
	std::list<Object *>::iterator i;

	for( i = m_memberList.begin(); i != m_memberList.end(); ++i )
	{
		AIUpdateInterface *ai = (*i)->getAIUpdateInterface();

		if( ai )
			ai->aiExecuteRailedTransport( cmdSource );

	}

}

///< life altering state change, if this AI can do it
void AIGroup::groupGoProne( const DamageInfo *damageInfo, CommandSourceType cmdSource )
{
	std::list<Object *>::iterator i;
	for( i = m_memberList.begin(); i != m_memberList.end(); ++i )
	{
		AIUpdateInterface *ai = (*i)->getAIUpdateInterface();
		if (ai)
		{
			ai->aiGoProne( damageInfo, cmdSource );
		}
	}
}

/**
 * Guard the given spot
 */
void AIGroup::groupGuardPosition( const Coord3D *pos, GuardMode guardMode, CommandSourceType cmdSource )
{
	if (!pos) {
		return;
	}

	std::list<Object *>::iterator i;
	for( i = m_memberList.begin(); i != m_memberList.end(); ++i )
	{
		AIUpdateInterface *ai = (*i)->getAIUpdateInterface();
		if (ai)
		{
			ai->aiGuardPosition( pos, guardMode, cmdSource );
		}
	}
}

/**
 * Guard the given object
 */
void AIGroup::groupGuardObject( Object *objToGuard, GuardMode guardMode, CommandSourceType cmdSource )
{
	if (!objToGuard) {
		return;
	}

	std::list<Object *>::iterator i;
	for( i = m_memberList.begin(); i != m_memberList.end(); ++i )
	{
		AIUpdateInterface *ai = (*i)->getAIUpdateInterface();
		if (ai)
		{
			ai->aiGuardObject( objToGuard, guardMode, cmdSource );
		}
	}
}

/**
 * Guard the given area
 */
void AIGroup::groupGuardArea( const PolygonTrigger *areaToGuard, GuardMode guardMode, CommandSourceType cmdSource )
{
	if (!areaToGuard) {
		return;
	}

	std::list<Object *>::iterator i;
	for( i = m_memberList.begin(); i != m_memberList.end(); ++i )
	{
		AIUpdateInterface *ai = (*i)->getAIUpdateInterface();
		if (ai)
		{
			ai->aiGuardArea( areaToGuard, guardMode, cmdSource );
		}
	}
}

/**
 * Attack the given area
 */
void AIGroup::groupAttackArea( const PolygonTrigger *areaToGuard, CommandSourceType cmdSource )
{
	if (!areaToGuard) {
		return;
	}

	std::list<Object *>::iterator i;
	for( i = m_memberList.begin(); i != m_memberList.end(); ++i )
	{
		AIUpdateInterface *ai = (*i)->getAIUpdateInterface();
		if (ai)
		{
			ai->aiAttackArea( areaToGuard, cmdSource );
		}
	}
}

void AIGroup::groupHackInternet( CommandSourceType cmdSource )				///< Begin hacking the internet for free cash from the heavens.
{
	std::list<Object *>::iterator i;
	for( i = m_memberList.begin(); i != m_memberList.end(); ++i )
	{
		AIUpdateInterface *ai = (*i)->getAIUpdateInterface();
		if (ai)
		{
			ai->aiHackInternet( cmdSource );
		}
	}
}


void AIGroup::groupCreateFormation( CommandSourceType cmdSource )				///< Create a formation.
{
	Coord3D center;
	Coord2D min;
	Coord2D max;
	Bool isFormation = getMinMaxAndCenter( &min, &max, &center );
	std::list<Object *>::iterator i;
	FormationID id = TheAI->getNextFormationID();

	Int count = 0;
	FormationID countID = NO_FORMATION_ID;
	for( i = m_memberList.begin(); i != m_memberList.end(); ++i )
	{
		count++;
		countID = (*i)->getFormationID();
	}
	if (count==1 && countID!=NO_FORMATION_ID) {
		isFormation = true;
	}

	if (isFormation) {
		id = NO_FORMATION_ID;
	}

	for( i = m_memberList.begin(); i != m_memberList.end(); ++i )
	{
		Object *obj = (*i);
		AIUpdateInterface *ai = (*i)->getAIUpdateInterface();
		if (ai)
		{
			Coord3D pos = *obj->getPosition();
			Coord2D offset;
			offset.x = pos.x - center.x;
			offset.y = pos.y - center.y;
			obj->setFormationID(id);
			obj->setFormationOffset(offset);
		}
	}
}

/**
 * The unit(s)/structure will perform it's special power -- special powers triggered by buildings
 * don't use AIUpdateInterfaces!!! No special power uses an AIUpdateInterface immediately, but special
 * abilities, which are derived from special powers do... and are unit triggered. Those do have AI.
 */
void AIGroup::groupDoSpecialPower( UnsignedInt specialPowerID, UnsignedInt commandOptions )
{
	//This is the no target, no position version.
	std::list<Object *>::iterator i;
	for( i = m_memberList.begin(); i != m_memberList.end(); ++i )
	{
		//Special powers do a lot of different things, but the top level stuff doesn't use
		//ai interface code. It finds the special power module and calls it directly for each object.
		Object *object = (*i);
		const SpecialPowerTemplate *spTemplate = TheSpecialPowerStore->findSpecialPowerTemplateByID( specialPowerID );
		if( spTemplate )
		{
			// Have to justify the execution in case someone changed their button
			if( spTemplate->getRequiredScience() != SCIENCE_INVALID )
			{
				if( !object->getControllingPlayer()->hasScience(spTemplate->getRequiredScience()) )
					continue;// Nice try, smacktard.
			}

			SpecialPowerModuleInterface *mod = object->getSpecialPowerModule( spTemplate );
			if( mod )
			{
				if( TheActionManager->canDoSpecialPower( object, spTemplate, CMD_FROM_PLAYER, commandOptions ) )
				{
					mod->doSpecialPower( commandOptions );

					object->friend_setUndetectedDefector( FALSE );// My secret is out
				}
			}
		}
	}
}

/**
 * The unit(s)/structure will perform it's special power -- special powers triggered by buildings
 * don't use AIUpdateInterfaces!!! No special power uses an AIUpdateInterface immediately, but special
 * abilities, which are derived from special powers do... and are unit triggered. Those do have AI.
 */
void AIGroup::groupDoSpecialPowerAtLocation( UnsignedInt specialPowerID, const Coord3D *location, Real angle, const Object *objectInWay, UnsignedInt commandOptions )
{


	//This one requires a position
	std::list<Object *>::iterator i;
	for( i = m_memberList.begin(); i != m_memberList.end(); )
	{
		//Special powers do a lot of different things, but the top level stuff doesn't use
		//ai interface code. It finds the special power module and calls it directly for each object.

		Object *object = (*i);

    ++i; // just in case the act of specialpowering changes this list,
         // like when the rebelambush happens over the ocean, and all the rebels drown
         // and, of course, their slowdeath behavior calls deselect(), which naturally
         // destroys the AIGroup list, in order to keep the selection sync'ed with the group.
         // M Lorenzen... 8/23/03

    const SpecialPowerTemplate *spTemplate = TheSpecialPowerStore->findSpecialPowerTemplateByID( specialPowerID );
		if( spTemplate )
		{
			// Have to justify the execution in case someone changed their button
			if( spTemplate->getRequiredScience() != SCIENCE_INVALID )
			{
				if( !object->getControllingPlayer()->hasScience(spTemplate->getRequiredScience()) )
					continue;// Nice try, smacktard.
			}

			SpecialPowerModuleInterface *mod = object->getSpecialPowerModule( spTemplate );
			if( mod )
			{
				if( TheActionManager->canDoSpecialPowerAtLocation( object, location, CMD_FROM_PLAYER, spTemplate, objectInWay, commandOptions ) )
				{
					mod->doSpecialPowerAtLocation( location, angle, commandOptions );

					object->friend_setUndetectedDefector( FALSE );// My secret is out
				}
			}
		}

	}
}

/**
 * The unit(s)/structure will perform it's special power -- special powers triggered by buildings
 * don't use AIUpdateInterfaces!!! No special power uses an AIUpdateInterface immediately, but special
 * abilities, which are derived from special powers do... and are unit triggered. Those do have AI.
 */
void AIGroup::groupDoSpecialPowerAtObject( UnsignedInt specialPowerID, Object *target, UnsignedInt commandOptions )
{
	//This one requires a target
	std::list<Object *>::iterator i;
	for( i = m_memberList.begin(); i != m_memberList.end(); ++i )
	{
		//Special powers do a lot of different things, but the top level stuff doesn't use
		//ai interface code. It finds the special power module and calls it directly for each object.

		Object *object = (*i);
		const SpecialPowerTemplate *spTemplate = TheSpecialPowerStore->findSpecialPowerTemplateByID( specialPowerID );
		if( spTemplate )
		{
			// Have to justify the execution in case someone changed their button
			if( spTemplate->getRequiredScience() != SCIENCE_INVALID )
			{
				if( !object->getControllingPlayer()->hasScience(spTemplate->getRequiredScience()) )
					continue;// Nice try, smacktard.
			}

			SpecialPowerModuleInterface *mod = object->getSpecialPowerModule( spTemplate );
			if( mod )
			{
				if( TheActionManager->canDoSpecialPowerAtObject( object, target, CMD_FROM_PLAYER, spTemplate, commandOptions ) )
				{
					mod->doSpecialPowerAtObject( target, commandOptions );

					object->friend_setUndetectedDefector( FALSE );// My secret is out
				}
			}
		}
	}
}

#ifdef ALLOW_SURRENDER
void AIGroup::groupSurrender( const Object *objWeSurrenderedTo, Bool surrender, CommandSourceType cmdSource )
{
	//This is currently only activated via test key
	std::list<Object *>::iterator i;
	for( i = m_memberList.begin(); i != m_memberList.end(); ++i )
	{
		AIUpdateInterface *ai = (*i)->getAIUpdateInterface();
		if (ai)
		{
			ai->setSurrendered(objWeSurrenderedTo, surrender);
		}
	}
}
#endif

void AIGroup::groupCheer( CommandSourceType cmdSource )
{
	//This is currently only activated via test key
	std::list<Object *>::iterator i;
	for( i = m_memberList.begin(); i != m_memberList.end(); ++i )
	{
		Object *object = (*i);
		//This allows all special conditions states to reset after a specified delay. Assume
		//only one works at a time (it'll clear any others).
		object->setSpecialModelConditionState( MODELCONDITION_SPECIAL_CHEERING, LOGICFRAMES_PER_SECOND * 3 );
	}
}

/**
	* Sell all things in the group ... if possible
	*/
void AIGroup::groupSell( CommandSourceType cmdSource )
{
#if !RETAIL_COMPATIBLE_AIGROUP
	// Defer deletion until the end of this function.
	AIGroupPtr refThis = Create_Add_Ref(this);
#endif

	std::list<Object *>::iterator i;
	std::vector<Object *> groupObjectsCopy;
	groupObjectsCopy.reserve(m_memberListSize);

	// TheSuperHackers @bugfix Mauller 26/06/2025 when sellObject is called, the member list objects in this AIGroup get removed from it. This happens within the Object::deselectObject() function.
	// This deletes the local AIGroup object from under the call to groupSell, therefore we need to make a local copy of the objects that need selling.
	for( i = m_memberList.begin(); i != m_memberList.end(); /*empty*/ )
	{
		groupObjectsCopy.push_back( *i++ );
	}

	for( size_t j = 0; j < groupObjectsCopy.size(); ++j )
	{
		TheBuildAssistant->sellObject( groupObjectsCopy[j] );
	}

}

/**
	* Tell all things in the group to toggle overcharge ... if possible
	*/
void AIGroup::groupToggleOvercharge( CommandSourceType cmdSource )
{
	std::list<Object *>::iterator i;
	Object *obj;

	// Retro42 @bugfix 20/08/2026 one state for the whole group. Retail could only ever have a
	// single building selected here, so a per-member toggle() was the same thing. With building
	// multiselect a mixed group INVERTED itself: the plant that was already overcharging switched
	// off while the rest switched on. One click now drives every member to the same state --
	// if any member is off, everything turns on; only when all are on does the click turn all off.
	Bool anyOff = FALSE;
	for( i = m_memberList.begin(); i != m_memberList.end(); ++i )
	{
		obj = *i;
		for( BehaviorModule **bmi = obj->getBehaviorModules(); *bmi; ++bmi )
		{
			OverchargeBehaviorInterface *obi = (*bmi)->getOverchargeBehaviorInterface();
			if( obi && !obi->isOverchargeActive() )
				anyOff = TRUE;
		}
	}
	const Bool target = anyOff;   // mixed or all-off -> all on; all-on -> all off

	for( i = m_memberList.begin(); i != m_memberList.end(); ++i )
	{

		// get object
		obj = *i;

		OverchargeBehaviorInterface *obi;
		for( BehaviorModule **bmi = obj->getBehaviorModules(); *bmi; ++bmi )
		{

			obi = (*bmi)->getOverchargeBehaviorInterface();
			if( obi && obi->isOverchargeActive() != target )
				obi->toggle();

		}

	}

}

#ifdef ALLOW_SURRENDER
/**
	* Pick up prisoners of war
	*/
void AIGroup::groupPickUpPrisoner( Object *prisoner, enum CommandSourceType cmdSource )
{
	std::list<Object *>::iterator i;
	Object *obj;

	for( i = m_memberList.begin(); i != m_memberList.end(); ++i )
	{

		// get object
		obj = *i;

		AIUpdateInterface *ai = obj->getAIUpdateInterface();
		if( ai )
			ai->aiPickUpPrisoner( prisoner, cmdSource );

	}

}
#endif

#ifdef ALLOW_SURRENDER
/**
	* Return to prison
	*/
void AIGroup::groupReturnToPrison( Object *prison, enum CommandSourceType cmdSource )
{
	std::list<Object *>::iterator i;
	Object *obj;

	for( i = m_memberList.begin(); i != m_memberList.end(); ++i )
	{

		// get object
		obj = *i;

		AIUpdateInterface *ai = obj->getAIUpdateInterface();
		if( ai )
			ai->aiReturnPrisoners( prison, cmdSource );

	}
}
#endif

/**
	* Combat drop
	*/
void AIGroup::groupCombatDrop( Object *target, const Coord3D &pos, CommandSourceType cmdSource )
{
	std::list<Object *>::iterator i;
	Object *obj;

	for( i = m_memberList.begin(); i != m_memberList.end(); ++i )
	{

		// get object
		obj = *i;

		// do action
		AIUpdateInterface *ai = obj->getAIUpdateInterface();
		if( ai )
			ai->aiCombatDrop( target, pos, cmdSource );

	}

}

//-------------------------------------------------------------------------------------
// Used by scripts to issue a command button order - Note that it's possible that some
// commands are not AI commands!
//-------------------------------------------------------------------------------------
void AIGroup::groupDoCommandButton( const CommandButton *commandButton, CommandSourceType cmdSource )
{
	std::list<Object *>::iterator i;
	Object *source;

	for( i = m_memberList.begin(); i != m_memberList.end(); ++i )
	{

		// get object
		source = *i;

		source->doCommandButton( commandButton, cmdSource );
	}
}


//-------------------------------------------------------------------------------------
// Used by scripts to issue a command button order - Note that it's possible that some
// commands are not AI commands!
//-------------------------------------------------------------------------------------
void AIGroup::groupDoCommandButtonAtPosition( const CommandButton *commandButton, const Coord3D *pos, CommandSourceType cmdSource )
{
	std::list<Object *>::iterator i;
	Object *source;

	for( i = m_memberList.begin(); i != m_memberList.end(); ++i )
	{

		// get object
		source = *i;

		source->doCommandButtonAtPosition( commandButton, pos, cmdSource );
	}
}

//-------------------------------------------------------------------------------------
// Used by scripts to issue a command button order - Note that it's possible that some
// commands are not AI commands!
//-------------------------------------------------------------------------------------
void AIGroup::groupDoCommandButtonUsingWaypoints( const CommandButton *commandButton, const Waypoint *way, CommandSourceType cmdSource )
{
	std::list<Object *>::iterator i;
	Object *source;

	for( i = m_memberList.begin(); i != m_memberList.end(); ++i )
	{

		// get object
		source = *i;

		source->doCommandButtonUsingWaypoints( commandButton, way, cmdSource );
	}
}

//-------------------------------------------------------------------------------------
// Used by scripts to issue a command button order - Note that it's possible that some
// commands are not AI commands!
//-------------------------------------------------------------------------------------
void AIGroup::groupDoCommandButtonAtObject( const CommandButton *commandButton, Object *obj, CommandSourceType cmdSource )
{
	std::list<Object *>::iterator i;
	Object *source;

	for( i = m_memberList.begin(); i != m_memberList.end(); ++i )
	{

		// get object
		source = *i;

		source->doCommandButtonAtObject( commandButton, obj, cmdSource );
	}
}


/**
 * Set the behavior modifier for this agent
 */
void AIGroup::setAttitude( AttitudeType tude )
{
	std::list<Object *>::iterator i;
	for( i = m_memberList.begin(); i != m_memberList.end(); ++i )
	{
		AIUpdateInterface *ai = (*i)->getAIUpdateInterface();
		if (ai)
		{
			ai->setAttitude( tude );
		}
	}
}

/**
 * Get the current behavior modifier state
 */
AttitudeType AIGroup::getAttitude() const
{
	return ATTITUDE_PASSIVE;
}

void AIGroup::setMineClearingDetail( Bool set )
{
	std::list<Object *>::iterator i;
	for( i = m_memberList.begin(); i != m_memberList.end(); ++i )
	{
		if (set)
			(*i)->setWeaponSetFlag(WEAPONSET_MINE_CLEARING_DETAIL);
		else
			(*i)->clearWeaponSetFlag(WEAPONSET_MINE_CLEARING_DETAIL);
	}
}

Bool AIGroup::setWeaponLockForGroup( WeaponSlotType weaponSlot, WeaponLockType lockType )
{
	Bool any = false;
	std::list<Object *>::iterator i;
	for( i = m_memberList.begin(); i != m_memberList.end(); ++i )
	{
		if ((*i)->setWeaponLock( weaponSlot, lockType ))
			any = true;
	}
	return any;
}

void AIGroup::releaseWeaponLockForGroup(WeaponLockType lockType)
{
	std::list<Object *>::iterator i;
	for( i = m_memberList.begin(); i != m_memberList.end(); ++i )
	{
		(*i)->releaseWeaponLock(lockType);
	}
}

//This function loops through the AIGroup setting the weaponset only for those units that
//have the specified weaponset. If a member doesn't have the weaponset, nothing happens for
//that unit.
void AIGroup::setWeaponSetFlag( WeaponSetType wst )
{
	std::list<Object *>::iterator i;
	for( i = m_memberList.begin(); i != m_memberList.end(); ++i )
	{
		Object *obj = (*i);
		//First check to see if our object even has the specified weaponset. It's very
		//likely that a selected group won't all have the same weaponset options, so
		//only set it for those members that have it.
		WeaponSetFlags flags;
		flags.set( wst );
		const WeaponTemplateSet* set = obj->getTemplate()->findWeaponTemplateSet( flags );
		if( set )
		{
			obj->setWeaponSetFlag( wst );
		}
	}
}

void AIGroup::queueUpgrade( const UpgradeTemplate *upgrade )
{
	if (!upgrade)
		return;

	// Retro42: object upgrades are per-building, so queue on EVERY eligible member (each building
	// gets its own, e.g. Control Rods on each power plant). Player upgrades are player-wide — one
	// research upgrades your whole army — so queue on just ONE member, chosen as the least-loaded
	// eligible building (ties broken by lowest ObjectID so it stays deterministic across clients).
	// That way successive player upgrades spread across idle production buildings and research in
	// parallel, instead of all piling onto the first barracks while the others sit idle.
	const Bool isObjectUpgrade = ( upgrade->getUpgradeType() == UPGRADE_TYPE_OBJECT );
	Object *bestPlayerTarget = nullptr;
	UnsignedInt bestCount = 0;

	std::list<Object *>::iterator i;
	for( i = m_memberList.begin(); i != m_memberList.end(); ++i )
	{
		Object *thisMember = (*i);
		// make sure that the this object can actually build the upgrade
		// There is an extra check for Object type only.  These are the same checks as in
		// ControlCommandProcessing when the message was going out.  We are just revalidating on the
		// way in to stop cheaters.
		if( ! TheUpgradeCenter->canAffordUpgrade( thisMember->getControllingPlayer(), upgrade, FALSE ) )
		{
			continue;
		}
		if( isObjectUpgrade )
		{
			if( thisMember->hasUpgrade( upgrade )  || !thisMember->affectedByUpgrade( upgrade ) )
				continue;
		}
		else
		{
			// player-wide upgrade already researched or in production — nothing to queue
			Player *owner = thisMember->getControllingPlayer();
			if( owner && ( owner->hasUpgradeComplete( upgrade ) || owner->hasUpgradeInProduction( upgrade ) ) )
				return;
		}

		// Ever think to check if this thing can actually build the upgrade to "stop cheaters"?
		if( !thisMember->canProduceUpgrade(upgrade) )
			continue;// They have faked their button; go out of sync. (Cheater will execute it, non cheater will not execute it.)

		// producer must have a production update
		ProductionUpdateInterface *pu = thisMember->getProductionUpdateInterface();
		if( pu == nullptr )
			continue;

		if ( pu->canQueueUpgrade( upgrade ) == CANMAKE_QUEUE_FULL )
			continue;//So we don't charge them for something that we can't build... happy happy

		if( isObjectUpgrade )
		{
			// per-building: queue the upgrade "research" on each eligible member
			pu->queueUpgrade( upgrade );
		}
		else
		{
			// player-wide: remember the least-loaded eligible building; queue once after the loop
			UnsignedInt count = pu->getProductionCount();
			if( bestPlayerTarget == nullptr || count < bestCount ||
					( count == bestCount && thisMember->getID() < bestPlayerTarget->getID() ) )
			{
				bestPlayerTarget = thisMember;
				bestCount = count;
			}
		}
	}

	// player-wide upgrade: queue it on the single least-loaded building we chose above
	if( !isObjectUpgrade && bestPlayerTarget != nullptr )
	{
		ProductionUpdateInterface *pu = bestPlayerTarget->getProductionUpdateInterface();
		if( pu != nullptr )
			pu->queueUpgrade( upgrade );
	}
}

//------------------------------------------------------------------------------------------------------------
Bool AIGroup::isIdle() const
{
	Bool isIdle = true;
	std::list<Object *>::const_iterator i;
	for( i = m_memberList.begin(); i != m_memberList.end(); ++i )
	{
		Object *obj = *i;
		if (!obj) {
			continue;
		}

		const AIUpdateInterface *ai = obj->getAIUpdateInterface();
		if (!ai) {
			continue;
		}

		//Kris: Optimization
		isIdle = ai->isIdle() || obj->isEffectivelyDead();
		if( !isIdle )
		{
			//Don't bother continuing if even one of our members is not idle.
			return false;
		}
	}

	return isIdle;
}

//------------------------------------------------------------------------------------------------------------
//Definition of busy -- when explicitly in the busy state. Moving or attacking is not considered busy!
//------------------------------------------------------------------------------------------------------------
Bool AIGroup::isBusy() const
{
	Bool isBusy = true;
	std::list<Object *>::const_iterator i;
	for( i = m_memberList.begin(); i != m_memberList.end(); ++i )
	{
		Object *obj = *i;
		if( !obj )
		{
			continue;
		}

		const AIUpdateInterface *ai = obj->getAIUpdateInterface();
		if( !ai )
		{
			continue;
		}


		//Kris: Optimization
		isBusy = ai->isBusy() && !obj->isEffectivelyDead();
		if( !isBusy )
		{
			//Don't bother continuing if even one of our members is not busy.
			return false;
		}
	}

	return isBusy;
}

//------------------------------------------------------------------------------------------------------------
// return true iff all group members are dead
//------------------------------------------------------------------------------------------------------------
Bool AIGroup::isGroupAiDead() const
{
	Bool isDead = true;
	std::list<Object *>::const_iterator i;
	for( i = m_memberList.begin(); i != m_memberList.end(); ++i )
	{
		Object *obj = *i;
		if (!obj) {
			continue;
		}

		isDead = (isDead && obj->isEffectivelyDead());
	}

	return isDead;
}

// Returns an object that can perform the special power. Useful for making queries on the Action Manager
//------------------------------------------------------------------------------------------------------------
Object *AIGroup::getSpecialPowerSourceObject( UnsignedInt specialPowerID )
{
	std::list<Object *>::iterator i;
	const SpecialPowerTemplate *spTemplate = TheSpecialPowerStore->findSpecialPowerTemplateByID( specialPowerID );
	if( spTemplate )
	{
		for( i = m_memberList.begin(); i != m_memberList.end(); ++i )
		{
			Object *object = (*i);
			SpecialPowerModuleInterface *mod = object->getSpecialPowerModule( spTemplate );
			if( mod )
				return object;
		}
	}
	return nullptr;
}

// Returns an object that has a command button for the GUI command type.
//------------------------------------------------------------------------------------------------------------
Object *AIGroup::getCommandButtonSourceObject( GUICommandType type )
{
	std::list<Object *>::iterator it;

	for( it = m_memberList.begin(); it != m_memberList.end(); ++it )
	{
		Object *object = (*it);
		if (!object) {
			continue;
		}

		const CommandSet *commandSet = TheControlBar->findCommandSet( object->getCommandSetString() );
		if (!commandSet) {
			continue;
		}

		const CommandButton *commandButton;
		for(Int i = 0; i < MAX_COMMANDS_PER_SET; ++i)
		{
			commandButton = commandSet->getCommandButton(i);
			if(commandButton && (commandButton->getCommandType() == type)) {
				return object;
			}
		}
	}

	return nullptr;
}

//------------------------------------------------------------------------------------------------------------
void AIGroup::groupSetEmoticon( const AsciiString &name, Int duration )
{
	std::list<Object *>::iterator i;
	for( i = m_memberList.begin(); i != m_memberList.end(); ++i )
	{
		Object *object = (*i);
		Drawable *draw = object->getDrawable();
		if( draw )
		{
			draw->setEmoticon( name, duration );
		}
	}
}

//-----------------------------------------------------------------------------
void AIGroup::groupOverrideSpecialPowerDestination( SpecialPowerType spType, const Coord3D *loc, CommandSourceType cmdSource )
{
	std::list<Object *>::iterator i;
	for( i = m_memberList.begin(); i != m_memberList.end(); ++i )
	{
		Object *object = (*i);
		if( object )
		{
			SpecialPowerUpdateInterface *spuInterface = object->findSpecialPowerWithOverridableDestinationActive( spType );
			if( spuInterface )
			{
				spuInterface->setSpecialPowerOverridableDestination( loc );
			}
		}
	}
}

//-----------------------------------------------------------------------------
void AIGroup::crc( Xfer *xfer )
{
	ObjectID id = INVALID_ID;
	for (std::list<Object *>::iterator it = m_memberList.begin(); it != m_memberList.end(); ++it)
	{
		if (*it)
			id = (*it)->getID();
		xfer->xferUser(&id, sizeof(ObjectID));
		CRCGEN_LOG(("CRC after AI AIGroup m_memberList for frame %d is 0x%8.8X", TheGameLogic->getFrame(), ((XferCRC *)xfer)->getCRC()));
	}

	xfer->xferUnsignedInt( &m_memberListSize );
	CRCGEN_LOG(("CRC after AI AIGroup m_memberListSize for frame %d is 0x%8.8X", TheGameLogic->getFrame(), ((XferCRC *)xfer)->getCRC()));

	id = INVALID_ID;	// Used to be leader id, unused now. jba.
	xfer->xferObjectID( &id );
	CRCGEN_LOG(("CRC after AI AIGroup m_leader for frame %d is 0x%8.8X", TheGameLogic->getFrame(), ((XferCRC *)xfer)->getCRC()));
	xfer->xferReal( &m_speed );
	CRCGEN_LOG(("CRC after AI AIGroup m_speed for frame %d is 0x%8.8X", TheGameLogic->getFrame(), ((XferCRC *)xfer)->getCRC()));
	xfer->xferBool( &m_dirty );
	CRCGEN_LOG(("CRC after AI AIGroup m_dirty for frame %d is 0x%8.8X", TheGameLogic->getFrame(), ((XferCRC *)xfer)->getCRC()));

	xfer->xferUnsignedInt( &m_id );
	CRCGEN_LOG(("CRC after AI AIGroup m_id (%d) for frame %d is 0x%8.8X", m_id, TheGameLogic->getFrame(), ((XferCRC *)xfer)->getCRC()));

}

//-----------------------------------------------------------------------------
void AIGroup::xfer( Xfer *xfer )
{

	// version
	XferVersion currentVersion = 1;
	XferVersion version = currentVersion;
	xfer->xferVersion( &version, currentVersion );

}

//-----------------------------------------------------------------------------
void AIGroup::loadPostProcess()
{

}
