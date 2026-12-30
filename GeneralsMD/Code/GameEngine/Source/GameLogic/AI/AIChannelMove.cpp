/*
**  Steering one unit along the shared route of a group move.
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

// Retro42 group movement: AIChannelMoveState — steer along a group channel by the headway rule.
//
// The unit has no path of its own. Every frame it projects itself onto the channel (s, t),
// looks at the ground units ahead of it in the channel, and picks:
//   - a SPEED from the unit directly ahead in its file: v = v_leader + (gap - gap_min) / T_brake,
//     capped at its own top speed. A follower closes on a slower leader and holds a gap that
//     shrinks to gap_min at rest; there is no wait state and no per-frame decay.
//   - a FILE: when throttled, the lateral offset with the longest free run ahead; otherwise by
//     the LANE LAW (one lane over when it is faster, when it is emptier, or toward the middle
//     when nothing is lost, and only when nobody behind would have to brake hard); the move is
//     committed until reached.
//   - a GOAL POINT one braking distance plus a few unit lengths ahead at the chosen offset, so
//     the heading change of a file change stays small.
// It stops when it reaches the end of the channel, or when the unit ahead of it has stopped
// close to the destination (the destination fills from the far side backward).
//
// Every constant is a template or geometry fact: the unit's diameter, its top speed, its
// braking deceleration, the channel's clear width.
//
// Deterministic: neighbours are read from the partition manager and reduced by minimum with an
// object-id tie-break, so the result does not depend on iteration order.

#include <algorithm>
#include "PreRTS.h"	// This must go first in EVERY cpp file in the GameEngine

#include "GameLogic/AIStateMachine.h"
#include "GameLogic/AI.h"
#include "GameLogic/UnitStance.h"
#include "GameLogic/AIPathfind.h"
#include "GameLogic/GroupChannel.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/TerrainLogic.h"
#include "GameLogic/Object.h"
#include "GameLogic/PartitionManager.h"
#include "GameLogic/ObjectIter.h"
#include "GameLogic/Locomotor.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Module/BodyModule.h"
#include "GameLogic/Module/PhysicsUpdate.h"
#include "Common/ThingTemplate.h"
#include "Common/AudioHandleSpecialValues.h"
#include "Common/GameAudio.h"
#include "Common/Xfer.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <map>

Bool channelRuleOff( const char *rule )
{
#ifdef SAGE_TEST_HOOKS
	static const char *s_spec = getenv("GENERALS42_CHANOFF");
	if (s_spec == nullptr)
		return FALSE;
	const size_t len = strlen( rule );
	for (const char *p = s_spec; *p != 0; )
	{
		const char *e = strchr( p, ',' );
		if (e == nullptr) e = p + strlen( p );
		if ((size_t)(e - p) == len && strncmp( p, rule, len ) == 0)
			return TRUE;
		p = (*e != 0) ? e + 1 : e;
	}
#endif
	return FALSE;
}

Real channelSwitch( const char *name, Real dflt )
{
	const char *v = getenv( name );
	return v != nullptr ? (Real)atof( v ) : dflt;
}

namespace
{
	// Whether the channel's event log is switched on. Read once: the tests sit in per-unit,
	// per-frame code.
	inline Bool channelLogOn()
	{
		static const Bool s_on = getenv("GENERALS42_CHANLOG") != nullptr;
		return s_on;
	}

	// The lateral target is a WORLD offset. Keeping it as a fraction of the clear width (so the
	// army would spread on wide ground) was measured and withdrawn: every step in the measured
	// width moved every unit's target, and the column pivoted in place along the route.
	inline Real fracToWorld( Real t, Real, Real ) { return t; }
	inline Real worldToFrac( Real t, Real, Real ) { return t; }
}

// Group orders move on a channel. GENERALS42_CHANNEL=0: every unit on a path of its own.
Bool groupMovementOn()
{
	static const Bool s_on = channelSwitch( "GENERALS42_CHANNEL", 1.0f ) != 0.0f;
	return s_on && Stance::behaviourChangesApply();
}

// Orders that want the same ground settle it by AI::groundOfOrders. GENERALS42_CLAIM=0: the older rules
// for an order coming the other way act instead.
Bool orderClaimOn()
{
	static const Bool s_on = channelSwitch( "GENERALS42_CLAIM", 1.0f ) != 0.0f;
	return s_on;
}

// ---------------------------------------------------------------------------------------------------
AIChannelMoveState::AIChannelMoveState( StateMachine *machine ) : State( machine, "AIChannelMoveState" )
{
	m_ambientPlayingHandle = AHSV_Error;
	m_firstUpdate = TRUE;
}

// ---------------------------------------------------------------------------------------------------
static void channelStartMoveSound( Object *obj, AudioHandle *loopHandle )
{
	const BodyModuleInterface *objBody = obj->getBodyModule();
	if (objBody && IS_CONDITION_WORSE(objBody->getDamageState(), BODY_DAMAGED))
	{
		AudioEventRTS soundEventMoveDamaged = *obj->getTemplate()->getSoundMoveStartDamaged();
		if (!soundEventMoveDamaged.getEventName().isEmpty())
		{
			soundEventMoveDamaged.setObjectID(obj->getID());
			TheAudio->addAudioEvent( &soundEventMoveDamaged );
		}
		else
		{
			soundEventMoveDamaged = *obj->getTemplate()->getSoundMoveLoopDamaged();
			if (!soundEventMoveDamaged.getEventName().isEmpty())
			{
				soundEventMoveDamaged.setObjectID(obj->getID());
				*loopHandle = TheAudio->addAudioEvent( &soundEventMoveDamaged );
			}
		}
	}
	else
	{
		AudioEventRTS soundEventMove = *obj->getTemplate()->getSoundMoveStart();
		soundEventMove.setObjectID(obj->getID());
		if (!soundEventMove.getEventName().isEmpty())
		{
			TheAudio->addAudioEvent( &soundEventMove );
		}
		else
		{
			soundEventMove = *obj->getTemplate()->getSoundMoveLoop();
			soundEventMove.setObjectID(obj->getID());
			if (!soundEventMove.getEventName().isEmpty())
			{
				*loopHandle = TheAudio->addAudioEvent( &soundEventMove );
			}
		}
	}
}

// ---------------------------------------------------------------------------------------------------
// A unit on the route of its own order that will move on: it is moving, or it stands in a live
// line of that order. Seen by a unit of an allied order, it is waited for, not gone round. A
// unit that stands behind a body of another order has no place in a live line, so two units
// standing for each other each read the other as a standing body.
// (GENERALS42_CHANOFF=passing: any unit of another order that does not move along my route is a standing body.)
Bool AIUpdateInterface::isPassingOrderUnit( const Object *viewer ) const
{
	static const Bool s_noPassing = channelRuleOff( "passing" );
	if (s_noPassing || m_channelID == 0 || getAIStateType() != AI_CHANNEL_MOVE) return FALSE;
	const PhysicsBehavior *ph = getObject()->getPhysics();
	if (m_channelHeldDepth <= 0 && (ph == nullptr || ph->getVelocityMagnitude() < 0.05f)) return FALSE;
	return viewer != nullptr && viewer->getRelationship( getObject() ) == ALLIES;
}

StateReturnType AIChannelMoveState::onEnter()
{
	m_firstUpdate = TRUE;
	m_ambientPlayingHandle = AHSV_Error;
	Object *obj = getMachineOwner();
	AIUpdateInterface *ai = obj->getAI();
	if (ai == nullptr || obj->testStatus( OBJECT_STATUS_IMMOBILE ))
		return STATE_FAILURE;
	AI::MoveChannel *mc = TheAI->findMoveChannel( ai->getChannelID() );
	if (mc == nullptr || ai->getCurLocomotor() == nullptr)
		return STATE_FAILURE;

	ai->getCurLocomotor()->startMove();
	ai->friend_startingMove();
	// Whether it looks as if it moves is decided each update by its speed: a deployed unit has to fold first.
	ai->setDesiredSpeed( FAST_AS_POSSIBLE );

	// where on the channel this unit starts, searched over the whole channel once
	ChannelCoord cc = mc->channel.project( *obj->getPosition(), -1 );
	Real left, right;
	mc->channel.widthAt( cc.s, &left, &right );
	Real t = cc.t;
	if (t > left) t = left;
	if (t < -right) t = -right;
	ai->setChannelIndex( cc.index );
	ai->setChannelAim( 0.0f );
	// a target assigned at dispatch (the order spread across the width) is kept
	if (ai->getChannelPreset())
		ai->setChannelPreset( FALSE );
	else
		ai->setChannelFrac( t >= 0.0f ? (left > 0.0f ? t / left : 0.0f) : (right > 0.0f ? t / right : 0.0f) );
	ai->setChannelTarget( worldToFrac( t, left, right ) );

	channelStartMoveSound( obj, &m_ambientPlayingHandle );
	return STATE_CONTINUE;
}

// ---------------------------------------------------------------------------------------------------
void AIChannelMoveState::onExit( StateExitType status )
{
	Object *obj = getMachineOwner();
	AIUpdateInterface *ai = obj->getAI();
	TheAudio->removeAudioEvent( m_ambientPlayingHandle );
	m_ambientPlayingHandle = AHSV_Error;
	if (ai)
	{
		ai->friend_endingMove();
		ai->setLocomotorGoalNone();
		obj->clearModelConditionState( MODELCONDITION_MOVING );
		// The channel id is kept: an idle unit still carrying its order's id is a parked member,
		// which is how the units behind it know the destination blob has reached them. A unit on
		// its way back to the channel keeps its hold on it.
		if (!ai->getChannelRejoin())
			TheAI->releaseMoveChannel( ai->getChannelID() );
	}
}

// ---------------------------------------------------------------------------------------------------
namespace
{
	struct ChannelNeighbour
	{
		Real     ds;       ///< arc-length distance ahead of me (negative = behind)
		Real     gap;      ///< clear distance from my nose to its tail, measured directly (see below)
		Real     t;        ///< its lateral offset
		Real     tgt;      ///< the lateral offset it is steering toward (its own t if not a member)
		Real     v;        ///< its speed along the channel direction, never negative
		Real     along;    ///< my half-length plus its half-length: centre distance at contact, nose to tail
		Real     across;   ///< my half-width plus its half-width: centre distance at contact, side by side
		Real     off;      ///< its lateral offset from ME, measured directly (world vector on my normal)
		Real     vlat;     ///< its lateral speed across the route, signed like off
		Bool     moving;   ///< its AI says it is moving
		Bool     atStand;  ///< its body is not moving (the physical velocity, not the command)
		Bool     parkedMember;   ///< an idle unit of my own order that has already arrived
		Bool     orderMate;      ///< a unit of my own order, whatever it is doing now (on the channel, on an ordinary path, parked)
		Bool     member;         ///< a unit of my own order still moving on the channel
		Bool     holdsPoint;     ///< a member that has claimed a stop point
		Real     steer;          ///< for such a member: the offset across the route it is steering to
		Bool     sideMove;       ///< a member driving sideways to a place in a waiting row
		Real     spotAhead;      ///< ... that place from ME, along the route
		Real     spotOff;        ///< ... and across it
		Int      heldDepth;      ///< a member's place in a live line: 1 driven, more = links behind the driven member (0: none)
		Bool     passing;        ///< a unit of an allied order on its own route that is moving or in a live line there
		ObjectID id;
	};

	// A neighbour is in the file centred on tc if its body is there now, or if it is steering
	// there: two units converging on the same file where the channel narrows must see each
	// other before their positions meet, or they drive into one point together.
	// Is the place abreast of me, at the lateral distance 'off' from me, taken: a body stands there,
	// or a member is driving sideways to a place there, within the length two bodies need to stand
	// one behind the other.
	inline Bool placeTaken( const std::vector<ChannelNeighbour>& nbs, Real off, Real margin )
	{
		for (size_t i = 0; i < nbs.size(); ++i)
		{
			const ChannelNeighbour &n = nbs[i];
			if ((Real)fabs( n.off - off ) < n.across && (Real)fabs( n.gap + n.along ) < n.along + margin) return true;
			if (n.sideMove && (Real)fabs( n.spotOff - off ) < n.across && (Real)fabs( n.spotAhead ) < n.along + margin) return true;
		}
		return false;
	}

	inline Bool inFile( const ChannelNeighbour& n, Real tc )
	{
		return (Real)fabs( n.t - tc ) < n.across || (Real)fabs( n.tgt - tc ) < n.across;
	}

	// The straight way from the unit to a place (px along the route, py across it, from the unit):
	// the standing body, if any, within the width the unit sweeps on that way. A body whose centre
	// is more than half a contact length beyond the place is the next place's occupant, not a body
	// on the way; a moving body is answered by speed, not here.
	inline const ChannelNeighbour *standingOnWay( const std::vector<ChannelNeighbour>& nbs, Real px, Real py, Bool parkedOnly = false )
	{
		const Real len = (Real)sqrt( px * px + py * py );
		if (len < 1.0f) return nullptr;
		for (size_t i = 0; i < nbs.size(); ++i)
		{
			const ChannelNeighbour &n = nbs[i];
			if (!n.parkedMember && n.v >= 0.05f) continue;
			if (parkedOnly && n.member && !n.parkedMember) continue;
			const Real rx = n.gap + n.along, ry = n.off;
			const Real u = (rx * px + ry * py) / len;
			if (u <= 0.0f || u >= len + 0.5f * n.along) continue;
			if ((Real)fabs( ry * px - rx * py ) / len < n.across) return &n;
		}
		return nullptr;
	}

// The straight line from a to b with h to spare on each side: three parallel lines over ground the
// channel's locomotor can enter.
// The straight line from a to b is clear, and so is the ground h to either side of it along its
// length, the first and last 2h apart (a unit may stand beside a wall, and a place may lie beside
// one): a way with room beside it, not a line of sight that grazes a corner.
inline Bool roomyLineClear( const GroupChannel& ch, const Coord3D& a, const Coord3D& b, PathfindLayerEnum layer, Real h )
{
	if (!ch.lineClear( a, b, layer )) return false;
	const Real dx = b.x - a.x, dy = b.y - a.y;
	const Real len = (Real)sqrt( dx * dx + dy * dy );
	if (len <= 4.0f * h || h <= 0.0f) return true;
	const Real nx = -dy / len * h, ny = dx / len * h;
	for (Real u = 2.0f * h; u <= len - 2.0f * h; u += PATHFIND_CELL_SIZE_F)
	{
		Coord3D p = a;
		p.x = a.x + dx * u / len + nx; p.y = a.y + dy * u / len + ny;
		if (!ch.lineClear( p, p, layer )) return false;
		p.x -= 2.0f * nx; p.y -= 2.0f * ny;
		if (!ch.lineClear( p, p, layer )) return false;
	}
	return true;
}

inline Bool wideLineClear( const GroupChannel& ch, const Coord3D& a, const Coord3D& b, PathfindLayerEnum layer, Real h )
{
	if (!ch.lineClear( a, b, layer )) return false;
	Real nx = -(b.y - a.y), ny = b.x - a.x;
	const Real nl = (Real)sqrt( nx * nx + ny * ny );
	if (nl < 0.001f || h <= 0.0f) return true;
	nx *= h / nl; ny *= h / nl;
	Coord3D a2 = a, b2 = b;
	a2.x += nx; a2.y += ny; b2.x += nx; b2.y += ny;
	if (!ch.lineClear( a2, b2, layer )) return false;
	a2.x -= 2.0f * nx; a2.y -= 2.0f * ny; b2.x -= 2.0f * nx; b2.y -= 2.0f * ny;
	return ch.lineClear( a2, b2, layer );
}

// The way in to every stop point. via[k] is the point a unit passes last before it reaches point
// k: the next point back in the same column where there is one; none (-1) where the column is
// clear ground from behind the layout up to the point; and where the column is closed behind the
// point (it lies beyond an obstacle and is entered sideways), the neighbour in its own row that
// is itself the fewest points in. depth[k] counts the points on that way.
void buildPointAccess( const GroupChannel& ch, const std::vector<ChannelStopPoint>& pts, std::vector<Int>& via, std::vector<Int>& depth )
{
	const Int n = (Int)pts.size();
	via.assign( n, -1 );
	depth.assign( n, -1 );
	if (n < 2) { if (n == 1) depth[0] = 0; return; }
	// the layout's pitch: the smallest step between two points of one row
	Real pitch = 1.0e30f, firstS = 1.0e30f;
	for (Int k = 0; k < n; ++k)
	{
		if (pts[k].s < firstS) firstS = pts[k].s;
		for (Int j = k + 1; j < n; ++j)
		{
			const Real dt = (Real)fabs( pts[j].t - pts[k].t );
			if ((Real)fabs( pts[j].s - pts[k].s ) < 1.0f && dt > 1.0f && dt < pitch) pitch = dt;
		}
	}
	if (pitch > 1.0e29f) pitch = 2.0f * ch.probeHalfWidth();
	const Real half = 0.5f * pitch;
	std::vector<Int> behind( n, -1 );
	for (Int k = 0; k < n; ++k)
	{
		for (Int j = 0; j < n; ++j)
		{
			if ((Real)fabs( pts[j].t - pts[k].t ) > half) continue;
			if (pts[j].s > pts[k].s - half || pts[j].s < pts[k].s - 2.0f * pitch) continue;
			if (behind[k] < 0 || pts[j].s > pts[behind[k]].s) behind[k] = j;
		}
		if (behind[k] >= 0) continue;
		Bool open = true;
		for (Int i = ch.indexAt( firstS - pitch ); i < ch.sampleCount() && ch.sample( i ).s < pts[k].s - 1.0f; ++i)
		{
			const GroupChannelSample &sm = ch.sample( i );
			if (pts[k].t > sm.left - half || pts[k].t < -(sm.right - half)) { open = false; break; }
		}
		if (open) depth[k] = 0;
	}
	for (Int pass = 0; pass < n; ++pass)
	{
		Bool changed = false;
		for (Int k = 0; k < n; ++k)
		{
			if (behind[k] >= 0)
			{
				if (depth[behind[k]] >= 0 && depth[k] != depth[behind[k]] + 1)
				{
					via[k] = behind[k]; depth[k] = depth[behind[k]] + 1; changed = true;
				}
				continue;
			}
			if (depth[k] == 0) continue;
			for (Int j = 0; j < n; ++j)
			{
				if (depth[j] < 0 || (Real)fabs( pts[j].s - pts[k].s ) > half) continue;
				const Real dt = (Real)fabs( pts[j].t - pts[k].t );
				if (dt < 1.0f || dt > 1.5f * pitch) continue;
				if (depth[k] < 0 || depth[j] + 1 < depth[k])
				{
					via[k] = j; depth[k] = depth[j] + 1; changed = true;
				}
			}
		}
		if (!changed) break;
	}
	for (Int k = 0; k < n; ++k)
		if (depth[k] < 0) { depth[k] = 0; via[k] = -1; }
}

	// Longest clear run ahead in the file centred on lateral offset tc: the smallest ds of any
	// neighbour in that file. Ties by id do not matter here (a minimum).
	Real freeRunAhead( const std::vector<ChannelNeighbour>& nbs, Real tc, Real range )
	{
		Real best = range;
		for (size_t i = 0; i < nbs.size(); ++i)
		{
			const ChannelNeighbour &n = nbs[i];
			if (n.ds <= 0.0f) continue;
			if (!inFile( n, tc )) continue;
			if (n.ds < best) best = n.ds;
		}
		return best;
	}

	// (On the tie among bodies abreast — the one nearer the file's centre has the way — four other
	// answers were tried and rejected: by id alone (one total order, but the car
	// already in a lane lost half its ties to mergers: pushes threefold); by distance from the
	// channel's centreline (every outer unit yielded to every inner one); nearness for most pairs
	// and id for CROSSING pairs (two orders mixed made three-way cycles); and a time
	// limit on the standstill, the lower id going after the time the body beside it needs to pass
	// (it fired on legitimate yields too: contact up, units gave up).)
	// The nearest neighbour ahead of me in the file centred on tc. Two units at exactly the same
	// arc length (spawned on one spot) are ordered by id: the lower id drives on, the higher id
	// yields. A unit behind me never counts, however much its body overlaps mine — it sees me
	// ahead and yields itself.
	// Zipper: two units abreast (bodies overlapping along the route) both converging on file tc
	// are neither ahead of the other; the one nearer the file goes first, the other yields.
	const ChannelNeighbour *leaderAhead( const std::vector<ChannelNeighbour>& nbs, Real tc, ObjectID myID, Real myT )
	{
		const ChannelNeighbour *best = nullptr;
		const Real myOff = (Real)fabs( myT - tc );
		for (size_t i = 0; i < nbs.size(); ++i)
		{
			const ChannelNeighbour &n = nbs[i];
			if (!inFile( n, tc )) continue;
			// A body leads when it is WHOLLY ahead — its tail past my nose. Two bodies overlapping
			// along the route are abreast, whatever their lateral offsets, and the one nearer the
			// file's centre has the way (ties by id). A body a standstill gap ahead is always wholly
			// ahead, so ordinary following is untouched; what this decides is the merge: a merger
			// level with a car already in the lane yields to it, and the lane does not stop for
			// the merger. (Judged by "ahead by any amount", a merger 17 wu off the centre and 15 wu
			// ahead was the lane's leader while it waited for that same car to clear its tail.)
			// (Two softer orders were tried and rejected: "ahead by any amount" for
			// every body — the lead traded back and forth in a packed column;
			// and the same for bodies only STEERING into the file, so a unit merging in beside a
			// stream would be let in by the one it is level with — units waited for one another in rings. The strict order holds: a body leads when wholly ahead.)
			Bool ahead = n.ds > n.along;
			if (!ahead && n.ds > -n.along)
			{
				const Real off = (Real)fabs( n.t - tc );
				ahead = off < myOff || (off == myOff && n.id < myID);
				// Both bodies are already partly on the file's place and the nearer one is at a stand:
				// it cannot take the place while the other's body is beside its nose, so the way it
				// is given goes unused and both wait. The one whose nose is in front goes.
				// (GENERALS42_CHANOFF=nosefirst: the nearer one has the way whether it can use it or not.)
				static const Bool s_noseFirst = !channelRuleOff( "nosefirst" );
				if (s_noseFirst && n.atStand && off < n.across && myOff < n.across && n.ds != 0.0f)
					ahead = n.ds > 0.0f;
			}
			if (!ahead) continue;
			if (best == nullptr || n.ds < best->ds || (n.ds == best->ds && n.id < best->id))
				best = &n;
		}
		return best;
	}

	/// The soft following law of the unit being updated (rate 0 = not in use); see headwaySpeed.
	static Real s_softRate = 0.0f, s_softGap = 0.0f;

	// The speed a leader allows a follower. The standstill gap is needed only when the follower
	// is CLOSING (faster than the leader): two bodies at rest touching, not overlapping, can
	// start together at one speed without touching more. Without this a packed block starts as
	// a stop-and-go wave, each unit waiting for the one ahead to pull a gap clear first.
	inline Real hardHeadway( Real vLeader, Real gap, Real gapMin, Real braking )
	{
		// The safe-following speed (Krauss): the fastest speed from which this unit can still
		// match the leader's speed by the time the gap closes to the standstill gap, braking at
		// its own rate, with one logic frame of reaction. It is collision-free and, unlike the
		// proportional law it replaces, does not limit-cycle: the proportional form commanded
		// full speed six units out and zero at the gap, and a fast follower behind a slow leader
		// regulated its pace by lurching between the two many times a second.
		const Real b = braking > 0.0f ? braking : 0.01f;
		const Real under = b * b + vLeader * vLeader + 2.0f * b * (gap - gapMin);
		Real v = under > 0.0f ? (Real)sqrt( under ) - b : 0.0f;
		return v;
	}

	// The speed a body that will move again allows the unit behind it: the law above, and with
	// GENERALS42_SOFTGAP (opt-in) never faster than that body by more than the room allows.
	// The hard law answers a unit of distance with most of the top speed: in a queue that
	// creeps, a follower is told full speed when the leader has moved a unit and standstill
	// when it has closed that unit, several times a second, and the vehicle obeys each one
	// within a frame. Under the soft law the follower may exceed its leader's speed only in
	// proportion to the room it has beyond the standstill gap: the whole top speed at the set
	// number of body lengths of room, a tenth of it at a tenth of that. Short of the standstill
	// gap it drives a little slower than the leader, and the gap opens. Two units at rest at
	// that gap start together, at the leader's speed, and a unit of noise in the distance is a
	// few hundredths of the speed. The hard law stays as the floor, a few frames of travel
	// inside the standstill gap, so it binds only when the soft law has been overrun; the
	// distance a column follows at is the standstill gap itself. A place the unit is to stop at
	// (the end of the channel, its stop point, a parked body) is not followed: the hard law
	// alone takes the unit up to it.
	inline Real headwaySpeed( Real vLeader, Real gap, Real gapMin, Real braking, Real tBrake )
	{
		(void)tBrake;
		if (s_softRate <= 0.0f)
			return hardHeadway( vLeader, gap, gapMin, braking );
		Real v = hardHeadway( vLeader, gap, gapMin - s_softGap, braking );
		Real vS = vLeader + s_softRate * (gap - gapMin);
		if (vS < 0.0f) vS = 0.0f;
		if (vS < v) v = vS;
		return v;
	}

	// (A softer answer to a leader ABREAST — the leader's speed less a share for the overlap, so the
	// yielding unit slides in behind instead of stopping — was measured: two units abreast each
	// eased off for the other, chains of four and five waited on themselves, and a third of the
	// army never arrived. A body with the way is followed by the headway law or not at all.)
	// ---- layer 1: the body that is about to cut into my path ----
	//
	// The file rule answers one question — what is the nearest unit ahead in the lane I am filed
	// under — and it is blind to the case that puts a third of all bodies inside each other:
	// something converging from the side, which is in nobody's file until the moment it is in
	// mine. Measured on a 144-unit order, 40% of interpenetrations were the head-on case the file
	// rule covers and 35% arrived from the side.
	//
	// So, for every body currently OUTSIDE the corridor my own body sweeps: if it is closing
	// laterally, solve for when it enters, and work out the gap it will leave me at that moment.
	// That gap is what my speed has to respect now, because once it is in front of me it is too
	// late to start answering. Bodies already in the corridor are left to the file rule above —
	// answering them here as well would have this rule and that one both braking for the same
	// body, and would make two units abreast wait for each other for good.
	//
	// Only a body that will be AHEAD of my nose when it arrives counts. That is also what keeps
	// the rule free of deadlock without a tie-break: of two units converging, the gap can only be
	// positive for the one that is behind, so exactly one of them yields.
	//
	// The horizon is geometric — one body length of travel. It cannot be derived from braking:
	// these vehicles stop in 1.2 frames, so anything scaled by their stopping time is no horizon
	// at all, which is the trap that made three earlier rate limits silently do nothing.
	Real cutInCap( const std::vector<ChannelNeighbour>& nbs, Real myVlat, Real myFwd,
		Real gapMin, Real braking, Real tBrake, Real vmax, Real horizon,
		ObjectID *pWho, Real *pWhen )
	{
		Real cap = vmax;
		*pWho = INVALID_ID; *pWhen = -1.0f;
		for (size_t i = 0; i < nbs.size(); ++i)
		{
			const ChannelNeighbour &n = nbs[i];
			const Real off = (Real)fabs( n.off );
			if (off < n.across)
				continue;                          // already in my corridor: the file rule owns it
			// closing only if the lateral gap is actually shrinking
			const Real closing = (n.off > 0.0f) ? (myVlat - n.vlat) : (n.vlat - myVlat);
			if (closing <= 0.0001f)
				continue;
			const Real tIn = (off - n.across) / closing;
			if (tIn > horizon)
				continue;
			// where it will be along the route when it gets there, and what that leaves me
			const Real gapThen = n.gap + (n.v - myFwd) * tIn;
			if (gapThen <= 0.0f)
				continue;                          // it will not be ahead of my nose: not mine to yield to
			const Real v = headwaySpeed( n.v, gapThen, gapMin, braking, tBrake );
			if (v < cap)
			{
				cap = v;
				*pWho = n.id; *pWhen = tIn;
			}
		}
		if (cap < 0.0f) cap = 0.0f;
		return cap;
	}

	// Is any body in file tc within the span a file change sweeps: from just behind me to the
	// goal point of the change ahead? Such a body would be driven into diagonally.
	Bool fileBlockedForChange( const std::vector<ChannelNeighbour>& nbs, Real tc, Real span )
	{
		for (size_t i = 0; i < nbs.size(); ++i)
		{
			const ChannelNeighbour &n = nbs[i];
			if (n.ds <= -n.along || n.ds >= span + n.along) continue;
			if (!inFile( n, tc )) continue;
			return true;
		}
		return false;
	}

	// ---- the lane law: the one voluntary lane change ----
	//
	// A driver on a motorway holds no lane. He moves over when the next lane lets him go faster,
	// spreads into an empty lane, drifts toward the middle when nothing is lost by it, and does
	// none of this when the move would make the car behind brake hard. The same here, one lane at
	// a time, chosen in a fixed order so there is nothing to weigh:
	//   SAFETY: nobody abreast in the lane or steering into it; the body ahead there leaves the
	//     standstill gap plus the diagonal's run scaled by how far it is from full speed (the slot
	//     a merger needs, so the forced and the voluntary change obey one test); every MOVING body
	//     behind there would hold its gap behind me without braking harder than its own rate. A
	//     standing body behind needs nothing: it moves when I move.
	//   1. SPEED: never into a lane that allows less than mine (the headway law behind that lane's
	//      leader); a lane that allows a tenth of top speed more is taken, the fastest of them.
	//   2. SPACING: among lanes as fast as mine, one lane toward the side with the larger free gap
	//      — the distance, over the horizon ahead and behind, to the nearest body on that side or
	//      to the usable band's edge — when that gap exceeds the other by more than two lanes per
	//      lane moved. The move takes lanes from the larger gap and gives them to the smaller, so
	//      the column relaxes to even spacing across whatever width the ground allows: a lone
	//      unit settles in the middle, two files move apart, and before a narrows the band's
	//      edges close in and the column draws together with them. The margin stops two units
	//      trading lanes back and forth; one lane would be enough for that, but at one lane the
	//      column changed lanes half again as often, nodded more on big and plain, and spread no
	//      wider — the width it reaches is the envelope's, not the margin's.
	//   (A nearest-body "room" test was tried first: in a column every interior unit has a file
	//   on either side and no single-lane move gains room, so only the edges spread, slowly.)
	// Judged by speed, never by a fixed distance: the gaps a column flows at are a few units, and
	// a rule that asked for a braking distance behind found one eleven times in a 128-tank march.
	// The one constant, a tenth of top speed, is the gain below which a change is not worth its
	// diagonal; it is set here once. One decision per diagonal of travel, and a change once begun
	// is driven to its end, so two units do not trade lanes back and forth.
	struct LaneChoice { Real t; Real v; Real run; Real gapTo; Real gapFrom; Int k; Bool inward; };
	static const Int LANE_REACH = 3;   ///< lanes a single change may cross, for the law and for the merge

	Real laneSpeed( const std::vector<ChannelNeighbour>& nbs, Real tc, ObjectID myID, Real myT,
		Real remaining, Real gapMin, Real braking, Real tBrake, Real vmax, Real *run = nullptr )
	{
		Real v = hardHeadway( 0.0f, remaining, gapMin, braking );
		if (run != nullptr) *run = remaining;
		const ChannelNeighbour *lt = leaderAhead( nbs, tc, myID, myT );
		if (lt != nullptr)
		{
			const Real vl = headwaySpeed( lt->v, lt->gap, gapMin, braking, tBrake );
			if (vl < v) v = vl;
			if (run != nullptr && lt->gap < *run) *run = lt->gap;
		}
		if (v > vmax) v = vmax;
		if (v < 0.0f) v = 0.0f;
		return v;
	}

	/// Free lateral gap from myT toward one side (+1 left, -1 right): to the nearest body over the
	/// horizon on that side, bodies in my own lane (within half a width) left out, or to the usable
	/// band's edge on that side when no body is nearer.
	Real sideGap( const std::vector<ChannelNeighbour>& nbs,
		const std::vector<std::pair<Real, Real> >& behindMembers, Real myT, Real w, Int side,
		Real edge, Real horizon )
	{
		Real gap = edge;
		if (gap < 0.0f) gap = 0.0f;
		for (size_t i = 0; i < nbs.size(); ++i)
		{
			const Real dt = (nbs[i].t - myT) * (Real)side;
			if (nbs[i].ds < horizon && dt >= 0.5f * w && dt < gap) gap = dt;
		}
		for (size_t i = 0; i < behindMembers.size(); ++i)
		{
			const Real dt = (behindMembers[i].second - myT) * (Real)side;
			if (-behindMembers[i].first < horizon && dt >= 0.5f * w && dt < gap) gap = dt;
		}
		return gap;
	}

	Bool laneSafe( const std::vector<ChannelNeighbour>& nbs,
		const std::vector<std::pair<Real, Real> >& behindMembers,
		const std::vector<Real>& behindGap, const std::vector<Real>& behindV,
		Real myT, Real tc, Real w, Real myV, Real lDiag, Real gapMin, Real braking, Real tBrake, Real vmax )
	{
		(void)myT;
		for (size_t i = 0; i < nbs.size(); ++i)
		{
			const ChannelNeighbour &n = nbs[i];
			if (!inFile( n, tc )) continue;
			if (n.ds > -n.along && n.ds < n.along) return false;   // abreast, or converging on the lane beside me
			if ((Real)fabs( n.t - tc ) >= n.across) continue;      // steering there, not there yet: the gaps are judged on bodies
			if (n.gap > 0.0f)
			{
				Real slow = 1.0f - n.v / (vmax > 0.01f ? vmax : 0.01f);
				if (slow < 0.0f) slow = 0.0f;
				if (slow > 1.0f) slow = 1.0f;
				if (n.gap < gapMin + lDiag * slow) return false;
			}
			else if (!n.parkedMember && n.v > 0.05f)
			{
				const Real lg = -n.gap - 2.0f * n.along;
				if (lg < 0.0f) return false;
				if (hardHeadway( myV, lg, gapMin, braking ) < n.v - braking) return false;
			}
		}
		for (size_t i = 0; i < behindMembers.size(); ++i)
		{
			if ((Real)fabs( behindMembers[i].second - tc ) >= w || behindV[i] <= 0.05f) continue;
			if (behindGap[i] < 0.0f) return false;
			if (hardHeadway( myV, behindGap[i], gapMin, braking ) < behindV[i] - braking) return false;
		}
		return true;
	}

	/// The lane the law chooses: myT to stay. *src = 3 outward, 4 inward.
	Real laneLaw( const std::vector<ChannelNeighbour>& nbs,
		const std::vector<std::pair<Real, Real> >& behindMembers,
		const std::vector<Real>& behindGap, const std::vector<Real>& behindV,
		Real myT, Real myV, Real w, Real halfWid, Real d,
		Real left, Real right, Real leftAhead, Real rightAhead, Real leftFar, Real rightFar,
		Real lookahead, Real remaining, Real gapMin, Real braking, Real tBrake, Real vmax,
		ObjectID myID, Int *src )
	{
		*src = 0;
		const Real lDiag = w / GroupChannel::FUNNEL_SLOPE;
		const Real horizon = lookahead + d;
		Real runCur = 0.0f;
		const Real vCur = laneSpeed( nbs, myT, myID, myT, remaining, gapMin, braking, tBrake, vmax, &runCur );
		const Real eps = braking;         // one frame of braking: the law's own resolution
		const Real gain = 0.1f * vmax;    // the gain worth a diagonal
		// the band's edges: the narrowest of here, one lookahead ahead and one diagonal beyond
		Real edgeL = left; if (leftAhead < edgeL) edgeL = leftAhead; if (leftFar < edgeL) edgeL = leftFar;
		Real edgeR = right; if (rightAhead < edgeR) edgeR = rightAhead; if (rightFar < edgeR) edgeR = rightFar;
		// On a side with no body the gap is the room to the band's edge. Under the switch below it
		// is counted as one lane at most. Counted in full, the outermost unit of a column on open ground stood between a
		// neighbour one lane away and an edge hundreds of units away, and the spacing rule moved
		// it out to the middle of that, then the next one after it: a dense column with single
		// units scattered across the whole band. With one lane, a unit is moved away from an edge
		// nearer than that, is not moved out of the column for spacing (a faster lane still
		// takes it out), and one standing more than three lanes clear of the column comes back in.
		// GENERALS42_EDGEGAP=0: the room to the edge counts in full.
		static const Bool s_noEdgeGap = channelSwitch( "GENERALS42_EDGEGAP", 1.0f ) == 0.0f;
		Real roomL = edgeL - myT, roomR = edgeR + myT;
		if (!s_noEdgeGap)
		{
			if (roomL > w) roomL = w;
			if (roomR > w) roomR = w;
		}
		const Real gapL = sideGap( nbs, behindMembers, myT, w, +1, roomL, horizon );
		const Real gapR = sideGap( nbs, behindMembers, myT, w, -1, roomR, horizon );
		// Up to LANE_REACH lanes to either side, in one diagonal. A k-lane move needs every lane up
		// to k to fit the band and to be safe, lane by lane: nothing is crossed that could not be
		// entered. A wide gap on one side is then crossed in one move instead of a stop per lane,
		// and a merger does not queue for a lane with empty lanes beyond it.
		LaneChoice c[2 * LANE_REACH];
		Int nc = 0;
		for (Int side = 0; side < 2; ++side)
		{
			for (Int k = 1; k <= LANE_REACH; ++k)
			{
				const Real tc = myT + (side == 0 ? (Real)k * w : -(Real)k * w);
				if (tc + halfWid > left || tc - halfWid < -right) break;
				if (tc + halfWid > leftAhead || tc - halfWid < -rightAhead) break;
				if (tc + halfWid > leftFar || tc - halfWid < -rightFar) break;
				if (!laneSafe( nbs, behindMembers, behindGap, behindV, myT, tc, w, myV, lDiag, gapMin, braking, tBrake, vmax )) break;
				c[nc].t = tc;
				c[nc].k = k;
				c[nc].v = laneSpeed( nbs, tc, myID, myT, remaining, gapMin, braking, tBrake, vmax, &c[nc].run );
				c[nc].gapTo = (side == 0) ? gapL : gapR;     // the gap this move eats into
				c[nc].gapFrom = (side == 0) ? gapR : gapL;   // the gap it leaves behind
				c[nc].inward = (Real)fabs( tc ) < (Real)fabs( myT ) - 0.5f * w;
				++nc;
			}
		}
		Int best = -1;
		for (Int i = 0; i < nc; ++i)   // 1. speed: the fastest lane, the nearer of equals
			if (c[i].v >= vCur + gain
				&& (best < 0 || c[i].v > c[best].v + eps || (c[i].v > c[best].v - eps && c[i].k < c[best].k)))
				best = i;
		if (best < 0)
			for (Int i = 0; i < nc; ++i)   // 2. spacing: the largest shift that still leaves the larger gap larger
				if (c[i].v >= vCur - eps && c[i].gapTo - c[i].gapFrom > 2.0f * (Real)c[i].k * w
					&& (best < 0 || c[i].k > c[best].k))
					best = i;
		// (A third rule was tried and not kept: a unit close behind
		// a leader takes an empty lane beside it. It ends the file along the band's edge and costs
		// arrival time and steadiness: more lane changes, more turning of the hull.)
		if (best < 0) return myT;
		*src = c[best].inward ? 4 : 3;
		return c[best].t;
	}

	// The on-ramp target for a unit re-entering its channel from outside: the first lane OUTSIDE
	// the column on the unit's own side — the farthest member ahead on that side plus one file —
	// never nearer the centreline than the unit already is, clamped into the usable band at the
	// join point. The edge of the COLUMN, not of the ground: on an open field the ground's edge is
	// hundreds of units out and a re-entry sent there drives out and back for nothing.
	// A unit INSIDE the column's lateral span (members ahead on both sides of it) is behind the
	// column, not beside it: it re-enters its own lane. Sent to an edge it cut through the column
	// (a unit at t -3 crossed 27 members to reach -124). The test reads the neighbours, so it
	// needs the first-frame settle in update(): on the frame of the order the view is empty.
	Real onRampT( const std::vector<ChannelNeighbour>& nbs, Real myT, Real w, Real halfWid, Real leftUse, Real rightUse )
	{
		const Bool leftSide = myT > 0.0f || (myT == 0.0f && leftUse >= rightUse);
		Real edge = (Real)fabs( myT );
		Bool membersLeft = false, membersRight = false;
		for (size_t i = 0; i < nbs.size(); ++i)
		{
			const ChannelNeighbour &n = nbs[i];
			if (!n.member || n.ds <= 0.0f) continue;
			if (n.t > myT + halfWid) membersLeft = true;
			if (n.t < myT - halfWid) membersRight = true;
			if (leftSide ? (n.t < 0.0f) : (n.t > 0.0f)) continue;
			const Real out = (Real)fabs( n.t ) + w;
			if (out > edge) edge = out;
		}
		if (membersLeft && membersRight)
			edge = (Real)fabs( myT );   // inside the column: own lane
		const Real lim = (leftSide ? leftUse : rightUse) - halfWid;
		if (edge > lim) edge = lim;
		if (edge < 0.0f) edge = 0.0f;
		return leftSide ? edge : -edge;
	}
}

// ---------------------------------------------------------------------------------------------------
// GENERALS42_UNSTICK=<frames> (default 600, 0 = off): the last way out of a standstill.
// Every rule above is an order between two units, and an order between two can close into a
// ring among several: each waits, by rule, on the next, and the whole ring stands for the rest
// of the game. It happens on about one spawn position in eighty, and which rule closes the ring
// changes with every rule that is changed. So a unit that has not advanced one length of its own
// body in <frames> frames (staggered by its id, so a ring does not open all at once) stops
// asking: for the next eight seconds, or until it has advanced two lengths, it drives its own
// offset along the route at half speed, held only by the ground, and the separation pass leaves
// it alone — it passes through whatever stood in its way. An overlap for a few seconds, in a
// place where the alternative is an army that never arrives.
// A unit standing in a line is not at a standstill while the line moves: its clock is the latest
// frame at which it, or the member it stands behind, or the one that member stands behind, last
// advanced a length (lineRef, handed back along the line one link a frame). A block waiting to
// set off behind its own front rows is such a line; a ring is not, since nobody in it advances.
// The entry belongs to one order: on another channel the unit starts with a fresh clock.
namespace
{
	struct UnstickState
	{
		Real sRef; UnsignedInt frameRef;      // where and when the unit last advanced a length
		UnsignedInt passUntil; Real passFromS;
		UnsignedInt lineRef;                  // the unit's clock: its own advance, or its line's
		UnsignedInt chan;                     // the channel the entry was made on
		ObjectID holdId; Real holdS;          // a sideways move: the unit this one stood behind when it set off, and where that unit was
	};
	std::map<ObjectID, UnstickState> s_unstick;
}

/// A new or a loaded game: the ids start again, and no entry of the last game may meet them.
void channelMoveReset()
{
	s_unstick.clear();
}

/// Is this unit passing through a standstill (see GENERALS42_UNSTICK)? Read by the separation pass.
Bool channelMoveUnitIsPassing( ObjectID id )
{
	std::map<ObjectID, UnstickState>::const_iterator it = s_unstick.find( id );
	return it != s_unstick.end() && it->second.passUntil > TheGameLogic->getFrame();
}

// The long straight drive of a shift is taken only where the line has room beside it. From
// behind a corner every line to a place beyond it is a line of sight that grazes the corner:
// all of them pass the one spot, and the units on them go through in one file along the wall.
// (GENERALS42_SHIFTWIDE=<unit lengths of room>, default 2; 0: any clear line.)
Bool channelShiftLineClear( const GroupChannel& ch, const Coord3D& a, const Coord3D& b, PathfindLayerEnum layer, Real unitDiameter )
{
	static const Real s_shiftWide = getenv("GENERALS42_SHIFTWIDE") != nullptr ? (Real)atof( getenv("GENERALS42_SHIFTWIDE") ) : 2.0f;
	return roomyLineClear( ch, a, b, layer, s_shiftWide * unitDiameter );
}

// ---------------------------------------------------------------------------------------------------
// The update of one unit is a sequence of stages (see AIChannelMoveState::update). Each stage
// reads what the stages before it decided and adds its own decisions.
namespace
{
// What the stages share during one update of one unit. The stages fill it in call order: a
// field is valid from the stage that sets it. The neighbour lists are not changed after
// scanNeighbours, so the pointers into them (leaderCur, governing) hold for the whole update.
struct ChannelTick
{
	ChannelTick( Object *o, AIUpdateInterface *a, AI::MoveChannel *m )
		: obj( o ), ai( a ), mc( m ), ch( m->channel ), pos( *o->getPosition() ) {}

	// the unit, its order and its route
	Object *obj;
	AIUpdateInterface *ai;
	AI::MoveChannel *mc;
	const GroupChannel &ch;

	// the unit's body: speeds, sizes and the lengths derived from them (readBody)
	Real vmax, braking, tBrake;
	Real ownTop;   // the unit's own top speed; vmax is lower where the whole order drives at one speed
	Bool against;    // another order comes against this one and this unit has not yet passed the last of it
	Bool keepHalf;   // ... and this unit is right of the centre line
	Real wallLeft = 0.0f, wallRight = 0.0f;   // the centre limits the terrain alone leaves here (left/right also hold another order's ground)
	Real overSlope = 0.0f;                    // above 0: the diagonal this unit steers while it moves over for an order that is near
	Real groundIn = 0.0f;       // how far this unit stands into that ground (negative: clear of it by that much)
	Bool groundAcross = false;  // that ground lies across the unit's route: no side, the unit keeps its file and stops before it
	Bool groundForward = false; // the unit stands on that ground and its way off is forward: no side is taken
	Int groundSide = 0;         // which side of the ground of an order that has the way this unit keeps to (sideOfGround)
	Bool heldByOrder = false;   // stopped before such ground
	Bool heldByPassing = false; // ... in its file, before ground that lies across its route: the wait ends when the owner has passed
	Real myHalfLen, myHalfWid, d, w;
	Real gapMin, lookahead, range;

	// where the unit is on the channel, and the band there and one lookahead ahead (locate, followLeader)
	const Coord3D &pos;
	ChannelCoord cc;
	ObjectID myID;
	const GroupChannelSample *here;
	Real left, right;
	Real leftAhead, rightAhead;
	Real remaining;
	Bool nearArrival;

	// the neighbours (scanNeighbours)
	std::vector<ChannelNeighbour> nbs;
	std::vector<std::pair<Real, Real> > behindMembers;   // (ds, t) of members behind me within range
	std::vector<Real> behindGap;                          // their lag gap, their nose to my tail, measured directly
	std::vector<Real> behindV;                            // their commanded speed

	// the lane the unit is in and what it allows (followLeader)
	Real laneT;
	const ChannelNeighbour *leaderCur;
	Bool curParked;
	Real curGap, vcmdCur;
	ObjectID avoidWho;
	Real vAvoid;

	// the lateral target stored on earlier updates (readLaneChange)
	Real fracNow, halfFileFrac, target0, runCap;
	Bool midChange;

	// the stop point and the way to it (claimPlace, fillFromBack, driveToPlace)
	Real regionStart, claimWindow, pitchHere;
	Int myPoint;
	Bool ownPoint, havePoint;
	Real toPoint;
	Bool directPark;
	Coord3D directSpot;
	PathfindLayerEnum directLayer;

	// the lateral decision (chooseLane, setLateralAim)
	Real target, targetAhead;
	Bool noFreeFile, gentleChange;
	Int latSrc;
	Bool bandClamped, hereClamped, changing;

	// standstill (measureRest)
	const PhysicsBehavior *myPhys;
	Bool atRest;
	UnsignedInt restFrames;
	Bool enclosed;

	// the speed decision: the command, the rule and the body that set it, the aim distance (governSpeed and after)
	Real vcmd, vRawForLog;
#ifdef SAGE_TEST_HOOKS
	Real vPrevForLog;
#endif
	Int vsrc;
	Real la;
	const ChannelNeighbour *governing;
	Bool targetBlocked, outsiderAhead;

	// a straight drive to a place that is not the stop point (joinFromOutside)
	Bool directJoin;
	Coord3D joinSpot;
	PathfindLayerEnum joinLayer;

	// the end of the move (measureAcceptedArea, arrive)
	Real distClick;
	Bool inDiscOrEdge, held;

	// the goal point (aimGoalPoint)
	Coord3D goal;
	PathfindLayerEnum layer;
};

// Reads the unit's top speed, braking and body size, and derives the lengths every rule is
// measured in: the standstill gap, the lookahead and the range of the neighbour view.
void readBody( ChannelTick &u, Locomotor *loco )
{
	// --- the unit's own physical facts ---
	const BodyDamageType bdt = u.obj->getBodyModule()->getDamageState();
	u.vmax = loco->getMaxSpeedForCondition( bdt );
	// GENERALS42_LONESPEED (default 1, 0 = off): the top speed is the one the engine gives this vehicle when
	// it is ordered alone along the same stretch. The locomotor regulates itself on a forward-speed
	// reading that is sqrt(dx^4 + dy^4) of the truth for a heading (dx, dy), so a vehicle driving
	// alone settles at its listed speed divided by that factor: the listed speed on an axis, 1.41
	// times it on a diagonal. Without this a member of an order drives at the listed speed on every
	// heading and is outrun by the same vehicle ordered alone. The route's direction at the unit's
	// position is used, not the unit's own heading, so every member on one stretch has one top speed.
	{
		static const Bool s_lone = channelSwitch( "GENERALS42_LONESPEED", 1.0f ) != 0.0f;
		if (s_lone)
		{
			Coord3D p0, p1;
			const Real s0 = u.ai->getChannelS();
			u.ch.pointAt( s0, 0.0f, &p0 );
			u.ch.pointAt( s0 + 20.0f, 0.0f, &p1 );
			Real dx = p1.x - p0.x, dy = p1.y - p0.y;
			const Real len = (Real)sqrt( dx * dx + dy * dy );
			if (len > 0.01f)
			{
				dx /= len; dy /= len;
				const Real f = (Real)sqrt( dx * dx * dx * dx + dy * dy * dy * dy );
				if (f > 0.5f) u.vmax /= f;
			}
		}
	}
	u.ownTop = u.vmax;
	// One speed for the whole order: the slowest member's top speed is everyone's, so the gaps, the
	// waiting times and the braking of every rule are those of the speed the unit really drives at.
	// (GENERALS42_PACE=0: every member at its own top speed.)
	static const Bool s_pace = channelSwitch( "GENERALS42_PACE", 1.0f ) != 0.0f;
	if (s_pace && u.mc->commonSpeed > 0.0f && u.vmax > u.mc->commonSpeed)
		u.vmax = u.mc->commonSpeed;
	u.braking = loco->getBraking();
	if (u.braking <= 0.0f)
		u.braking = u.vmax / (Real)LOGICFRAMES_PER_SECOND;    // no braking figure: stop within a second
	u.tBrake = (u.braking > 0.0f) ? u.vmax / u.braking : 1.0f;    // frames from top speed to rest
	const Real dBrake = (u.braking > 0.0f) ? (u.vmax * u.vmax) / (2.0f * u.braking) : 0.0f;
	// Body size: half-length along the route and half-width across it. The bounding circle
	// would count the gun barrel and make side-by-side neighbours look like blockers.
	u.myHalfLen = u.obj->getGeometryInfo().getMajorRadius();
	u.myHalfWid = u.obj->getGeometryInfo().getMinorRadius();
	u.d = 2.0f * u.myHalfLen;               // unit length
	u.w = 2.0f * u.myHalfWid;               // unit width: the file pitch
	u.gapMin = 0.5f * u.myHalfLen;          // standstill gap: a quarter of a length
	u.lookahead = dBrake + 3.0f * u.d;      // where the goal point is placed
	// GENERALS42_SOFTGAP=<lengths>[,<frames>] (opt-in): the soft following law (see headwaySpeed) —
	// the room, in the unit's own lengths, at which it may exceed its leader by its whole top
	// speed, and how far inside the standstill gap the hard law stands, in frames of travel at
	// top speed (2 when not given).
	{
		static Real s_softLen = 2.0f, s_softFrames = 2.0f;
		static Bool s_softRead = false;
		if (!s_softRead)
		{
			s_softRead = true;
			const char *sg = getenv("GENERALS42_SOFTGAP");
			if (sg != nullptr)
			{
				s_softLen = (Real)atof( sg );
				const char *comma = strchr( sg, ',' );
				if (comma != nullptr) s_softFrames = (Real)atof( comma + 1 );
			}
		}
		s_softRate = (s_softLen > 0.0f && u.d > 0.01f) ? u.vmax / (s_softLen * u.d) : 0.0f;
		s_softGap = s_softFrames * u.vmax;
	}
	u.range = u.lookahead + 2.0f * u.d;       // how far ahead neighbours are considered
}

// Projects the unit onto the channel, publishes its coordinates for its neighbours, and reads
// the usable band at its position.
// Ground of an order that has the way lies inside this order's band like a wall with room on one
// side or both. A unit keeps to the side of it that it is on, or to the other side where its own
// has no room for a file. groundSide: -1 right of the ground, +1 left of it, 0 no ground in reach.
// Room for a file on the given side of the ground in stretch k of the route.
// A file at t lies in the free interval inside the ground of stretch k: between two groups of a
// strung-out order, with half a file to spare on each side.
Bool inHoleOfGround( const ChannelTick &u, Int k, Real t )
{
	const AI::MoveChannel *mc = u.mc;
	if (k < 0 || k >= (Int)mc->holeLo.size() || mc->holeHi[k] < mc->holeLo[k]) return false;
	return t - u.myHalfWid - 0.5f * u.w >= mc->holeLo[k] && t + u.myHalfWid + 0.5f * u.w <= mc->holeHi[k];
}

Bool roomBesideGround( const ChannelTick &u, Int k, Int side )
{
	const AI::MoveChannel *mc = u.mc;
	Real l, r;
	u.ch.widthAt( ((Real)k + 0.5f) * (Real)AI::MoveChannel::CLAIM_STRETCH, &l, &r );
	return (side < 0 ? mc->groundLo[k] + r : l - mc->groundHi[k]) >= u.w;
}

void sideOfGround( ChannelTick &u )
{
	u.groundSide = 0;
	u.groundForward = false;
	u.groundAcross = false;
	AI::MoveChannel *mc = u.mc;
	const Real stretch = (Real)AI::MoveChannel::CLAIM_STRETCH;
	const Int n = (Int)mc->groundLo.size();
	// (ground is looked for as far ahead as the members drive while they move over)
	const Real over = mc->overSide[0] > mc->overSide[1] ? mc->overSide[0] : mc->overSide[1];
	const Real reach = u.cc.s + 3.0f * u.lookahead + u.d + over / GroupChannel::FUNNEL_SLOPE;
	for (Int k = (Int)((u.cc.s > 0.0f ? u.cc.s : 0.0f) / stretch); k < n && (Real)k * stretch < reach; ++k)
	{
		// (the way of an order across this route, between two of its groups: no ground now, and
		// the unit decides about crossing it as it does about the ground)
		static const Bool s_acrossWay = channelSwitch( "GENERALS42_CLAIM_ACROSS", 1.0f ) != 0.0f;
		if (s_acrossWay && mc->groundWay[k] && (mc->groundHi[k] < mc->groundLo[k] || inHoleOfGround( u, k, u.cc.t ))
			&& (mc->groundFlow[k] > 0.5f || mc->groundFlow[k] < -0.5f))
		{
			u.groundSide = 1;
			u.groundAcross = true;
			u.groundIn = 0.0f;
			return;
		}
		if (mc->groundHi[k] < mc->groundLo[k] || inHoleOfGround( u, k, u.cc.t )) continue;
		const Int own = u.cc.t < 0.5f * (mc->groundLo[k] + mc->groundHi[k]) ? -1 : 1;
		// Ground that lies across this route (its owner travels more than 30 degrees off it) has
		// no side to drive along: its owner drives off it. The unit takes no side and no shift,
		// keeps its file, stops before the ground and crosses when its file is free
		// (holdBeforeGround). GENERALS42_CLAIM_ACROSS=0: a side is taken for all ground.
		static const Bool s_across = channelSwitch( "GENERALS42_CLAIM_ACROSS", 1.0f ) != 0.0f;
		if (s_across && (mc->groundFlow[k] > 0.5f || mc->groundFlow[k] < -0.5f))
		{
			u.groundSide = own;
			u.groundAcross = true;
			u.groundIn = 0.0f;
			return;
		}
		u.groundSide = (!roomBesideGround( u, k, own ) && roomBesideGround( u, k, -own )) ? -own : own;
		// how far this unit stands into the ground, with a quarter of a file to spare
		const Real in = (u.groundSide < 0 ? u.cc.t + u.myHalfWid - mc->groundLo[k] : mc->groundHi[k] - (u.cc.t - u.myHalfWid)) + 0.25f * u.w;
		// A unit that stands on the ground leaves it forward, not to its side, where both hold:
		// the way to the side goes against the owner's direction of travel (along the ground,
		// towards the owner's members still to come), and the ground ends in the unit's file
		// sooner than the unit could drive off it sideways. That is ground lying across this
		// route that has come over the unit. It then takes no side and drives on.
		// (Head-on the way to the side is across the owner's direction, and at a slant the
		// ground is long in the unit's file: there the unit moves to its side.)
		// GENERALS42_CLAIM_FORWARD=0: always to the side.
		static const Bool s_forward = channelSwitch( "GENERALS42_CLAIM_FORWARD", 1.0f ) != 0.0f;
		const Int k0 = (Int)((u.cc.s > 0.0f ? u.cc.s : 0.0f) / stretch);
		Bool forward = false;
		if (s_forward && k == k0 && in > 0.25f * u.w
			&& !(u.cc.t + u.myHalfWid < mc->groundLo[k] || u.cc.t - u.myHalfWid > mc->groundHi[k])
			&& (Real)u.groundSide * mc->groundFlow[k] < -0.5f)
		{
			// (its file further on: where the band is narrower than here, the walls bring the unit in)
			Int j = k0;
			for (; j < n; ++j)
			{
				Real tj = u.cc.t;
				if (j != k0)
				{
					Real l, r;
					u.ch.widthAt( ((Real)j + 0.5f) * stretch, &l, &r );
					if (tj > l - u.myHalfWid) tj = l - u.myHalfWid;
					if (tj < -(r - u.myHalfWid)) tj = -(r - u.myHalfWid);
				}
				if (!(mc->groundHi[j] >= mc->groundLo[j] && !inHoleOfGround( u, j, tj )
					&& !(tj + u.myHalfWid < mc->groundLo[j] || tj - u.myHalfWid > mc->groundHi[j])))
					break;
			}
			forward = j < n && (Real)j * stretch - u.cc.s < in / GroupChannel::FUNNEL_SLOPE;
		}
		if (forward)
		{
			u.groundForward = true;
			u.groundIn = 0.0f;
			return;
		}
		const Int side = u.groundSide < 0 ? 0 : 1;
		if (in > mc->overSideNext[side]) mc->overSideNext[side] = in;
		if (-in > mc->spanSideNext[side]) mc->spanSideNext[side] = -in;
		u.groundIn = in;
		return;
	}
}

// The limits for this unit's centre at s, given the band's own limits there: the ground is a wall.
void limitByGround( const ChannelTick &u, Real s, Real *left, Real *right )
{
	const AI::MoveChannel *mc = u.mc;
	// While this order's ground lies on another order's route, its units keep out of the file it
	// leaves free along its left wall in a narrow place (AI.cpp, groundOfOrders).
	if (mc->sharedFrame != 0 && TheGameLogic->getFrame() - mc->sharedFrame <= 30 && mc->extHi >= mc->extLo)
	{
		Real l, r;
		u.ch.widthAt( s, &l, &r );
		Real lo = mc->extLo - 0.5f * u.w, hi = mc->extHi + 0.5f * u.w;
		if (lo < -r) lo = -r;
		if (hi > l) hi = l;
		if (hi >= lo && l - hi < u.w && lo + r < u.w && l - 1.5f * u.w - lo >= u.w)
		{
			const Real lim = l - 1.5f * u.w - u.myHalfWid;
			if (lim < *left) *left = lim;
			if (*left < -*right) *left = -*right;
		}
	}
	if (u.groundSide == 0 || u.groundForward || u.groundAcross || mc->groundLo.empty()) return;
	Int k = (Int)((s > 0.0f ? s : 0.0f) / (Real)AI::MoveChannel::CLAIM_STRETCH);
	if (k >= (Int)mc->groundLo.size()) k = (Int)mc->groundLo.size() - 1;
	if (mc->groundHi[k] < mc->groundLo[k] || inHoleOfGround( u, k, u.cc.t )) return;
	if (u.groundSide < 0) { const Real l = mc->groundLo[k] - u.myHalfWid; if (l < *left) *left = l; }
	else                  { const Real r = -mc->groundHi[k] - u.myHalfWid; if (r < *right) *right = r; }
	if (*left < -*right) { const Real mid = 0.5f * (*left - *right); *left = mid; *right = -mid; }   // no room on this side here (holdBeforeGround)
}

// While another order comes against this unit's order, how far the order's members still have
// to move across the route: until the edge of the order that faces the other order is a quarter
// of a file on its own side of the line between the two (AI.cpp, noteOncomingOrders).
static Real overToMove( const ChannelTick &u )
{
	const AI::MoveChannel *mc = u.mc;
	return (mc->passLeft ? mc->passLine - mc->rightEdge : mc->leftEdge - mc->passLine) + 0.25f * u.w;
}

// How far ahead another order is looked for: as far as the members drive while the order moves
// over by the most it can have to, the distance of its further edge from its route's centre
// line. (Not by what it has to move over now: that is known only once the other order has been
// found, and an order that has little to move would lose sight of the other again.)
static Real leadForOncoming( const ChannelTick &u )
{
	const AI::MoveChannel *mc = u.mc;
	Real edge = mc->leftEdge > -mc->rightEdge ? mc->leftEdge : -mc->rightEdge;
	edge += 0.25f * u.w;
	return (edge > 0.0f ? edge : 0.0f) / GroupChannel::FUNNEL_SLOPE + 2.0f * u.range;
}

// The line between the two orders at a place of the route where the band reaches left and right
// (to the first impassable cell, or as far as the route looks). It is the pair's line, except
// where a wall stands closer on the other order's side than that order needs: there the other
// has its part of the ground on this side of the wall. Where the ground holds both orders, or
// this order's side is open, that part is as wide as the other's members stand; between two
// walls too close for both, an order that stands narrower than half the ground has what it
// needs and the other the rest, and two that both stand wider have half each.
// (GENERALS42_CHANOFF=passground: the pair's line everywhere.)
static Real lineAt( const ChannelTick &u, Real left, Real right )
{
	const AI::MoveChannel *mc = u.mc;
	static const Bool s_ground = !channelRuleOff( "passground" );
	if (!s_ground) return mc->passLine;
	const Real open = u.ch.probeHalfWidth() - 1.0f;
	const Real theirs = mc->passLeft ? right : left, mine = mc->passLeft ? left : right;
	if (theirs >= open) return mc->passLine;
	const Real ground = left + right;
	const Real needMe = mc->extHi > mc->extLo ? mc->extHi - mc->extLo : 0.0f, needOther = mc->passOther;
	Real part = needOther;
	if (mine < open && needMe + needOther > ground)
		part = needOther <= 0.5f * ground ? needOther : (needMe <= 0.5f * ground ? ground - needMe : 0.5f * ground);
	if (mc->passLeft) { const Real lim = -right + part; return mc->passLine > lim ? mc->passLine : lim; }
	const Real lim = left - part;
	return mc->passLine < lim ? mc->passLine : lim;
}

// The limits for the centre of a unit that keeps to its order's side of that line, at a place
// where the centre may be as far left and right as given (the band less the unit's half width).
static void keepToSide( const ChannelTick &u, Real *left, Real *right )
{
	if (!u.keepHalf) return;
	const Real line = lineAt( u, *left + u.myHalfWid, *right + u.myHalfWid );
	if (u.mc->passLeft) { const Real lim = -(line + u.myHalfWid); if (lim < *right) *right = lim; }
	else                { const Real lim = line - u.myHalfWid;    if (lim < *left) *left = lim; }
}

void locate( ChannelTick &u )
{
	// --- where I am on the channel ---
	u.cc = u.ch.project( u.pos, u.ai->getChannelIndex() );
	u.ai->setChannelIndex( u.cc.index );
	// Publish my own coordinates: neighbours read these rather than re-projecting me from their
	// own sample window, so every unit agrees on who is ahead of whom (a bend inside a packed
	// group otherwise gives two observers two answers, and the leader relation gets cycles).
	u.ai->setChannelCoord( u.cc.s, u.cc.t );
	u.ai->setChannelHeldDepth( 0 );      // published below while this unit stands in a line behind a driven member
	u.myID = u.obj->getID();
	u.here = &u.ch.sample( u.cc.index );
	u.ch.widthAt( u.cc.s, &u.left, &u.right );
	// the stretch of the route the order's members under way occupy, and their left edge
	{
		AI::MoveChannel *mc = u.mc;
		const UnsignedInt now = TheGameLogic->getFrame();
		if (mc->spanFrame != now)
		{
			mc->frontS = mc->frontNext; mc->tailS = mc->tailNext; mc->leftEdge = mc->leftNext; mc->rightEdge = mc->rightNext;
			mc->frontNext = -1.0e9f; mc->tailNext = 1.0e9f; mc->leftNext = -1.0e9f; mc->rightNext = 1.0e9f;
			mc->extLo = mc->extLoNext; mc->extHi = mc->extHiNext; mc->extLoNext = 1.0e9f; mc->extHiNext = -1.0e9f;
			mc->overSide[0] = mc->overSideNext[0]; mc->overSide[1] = mc->overSideNext[1]; mc->overSideNext[0] = mc->overSideNext[1] = 0.0f;
			mc->spanSide[0] = mc->spanSideNext[0]; mc->spanSide[1] = mc->spanSideNext[1]; mc->spanSideNext[0] = mc->spanSideNext[1] = 0.0f;
			mc->memberS.swap( mc->memberSNext ); mc->memberSNext.clear();
			mc->memberT.swap( mc->memberTNext ); mc->memberTNext.clear();
			mc->memberHeld.swap( mc->memberHeldNext ); mc->memberHeldNext.clear();
			mc->topSpeed = mc->topSpeedNext; mc->topSpeedNext = 0.0f;
			mc->lowSpeed = mc->lowSpeedNext; mc->lowSpeedNext = 0.0f;
			// (the slow members park too, and the rest is not to speed up then)
			if (mc->lowSpeed > 0.0f && (mc->parkedEdge <= 0.0f || mc->commonSpeed <= 0.0f || mc->lowSpeed < mc->commonSpeed))
				mc->commonSpeed = mc->lowSpeed;
			mc->unplaced.swap( mc->unplacedNext ); mc->unplacedNext.clear();
			mc->spanFrame = now;
		}
		mc->memberSNext.push_back( u.cc.s );
		mc->memberTNext.push_back( u.cc.t );
		mc->memberHeldNext.push_back( (u.ai->getChannelHeldBeforeGround() || u.ai->getChannelStopped() > 15) ? 1 : 0 );
		if (u.vmax > mc->topSpeedNext) mc->topSpeedNext = u.vmax;
		if (u.ownTop > 0.01f && (mc->lowSpeedNext <= 0.0f || u.ownTop < mc->lowSpeedNext)) mc->lowSpeedNext = u.ownTop;
		if (u.ai->getChannelPoint() < 0)
		{
			AI::MoveChannel::Unplaced up;
			up.s = u.cc.s; up.t = u.cc.t; up.id = u.myID;
			mc->unplacedNext.push_back( up );
		}
		if (u.cc.s > mc->frontNext) mc->frontNext = u.cc.s;
		if (u.cc.s < mc->tailNext) mc->tailNext = u.cc.s;
		if (u.cc.t - u.myHalfWid < mc->extLoNext) mc->extLoNext = u.cc.t - u.myHalfWid;
		if (u.cc.t + u.myHalfWid > mc->extHiNext) mc->extHiNext = u.cc.t + u.myHalfWid;
		// (the left edge is that of the members the other order still comes against, while one does)
		u.against = mc->oncoming && u.cc.s <= mc->oncomingToS + 2.0f * u.d;
		if ((u.against || !mc->oncoming) && u.cc.t + u.myHalfWid > mc->leftNext) mc->leftNext = u.cc.t + u.myHalfWid;
		if ((u.against || !mc->oncoming) && u.cc.t - u.myHalfWid < mc->rightNext) mc->rightNext = u.cc.t - u.myHalfWid;
		mc->spanMember = u.myID;
	}
	// the width is measured to the first impassable cell: a body must keep its half-width inside it
	u.left -= u.myHalfWid;  if (u.left < 0.0f) u.left = 0.0f;
	u.right -= u.myHalfWid; if (u.right < 0.0f) u.right = 0.0f;
	// While another order comes against this one, a member that is on the order's side of the line
	// between the two stays there: the other side is the other order's. (How it gets there:
	// chooseLane.) A member that has passed the last unit of the other order has nothing coming
	// against it and the whole band.
	{
		static const Bool s_moveOver = channelSwitch( "GENERALS42_MOVEOVER", 1.0f ) != 0.0f;
		const Real line = lineAt( u, u.left + u.myHalfWid, u.right + u.myHalfWid );
		u.keepHalf = s_moveOver && u.against
			&& (u.mc->passLeft ? u.cc.t - u.myHalfWid >= line : u.cc.t + u.myHalfWid <= line);
		keepToSide( u, &u.left, &u.right );
	}
	u.wallLeft = u.left; u.wallRight = u.right;
	if (orderClaimOn())
	{
		{
			// (first, which orders pass this one side by side: they have no ground on its route)
			TheAI->noteOncomingOrders( u.mc, leadForOncoming( u ), u.w );
		}
		TheAI->groundOfOrders( u.mc, u.w );
		sideOfGround( u );
		limitByGround( u, u.cc.s, &u.left, &u.right );
	}
}

// Collects the ground units in range: those ahead or abreast as neighbours with everything the
// rules read of them, and the members behind as the lag bodies of a lane change.
void scanNeighbours( ChannelTick &u )
{
	// --- neighbours: ground units ahead of me in the channel ---
	{
		static const Bool s_crushBlocks = channelRuleOff( "crush" );
		PartitionFilterAlive filterAlive;
		PartitionFilter *filters[] = { &filterAlive, nullptr };
		SimpleObjectIterator *iter = ThePartitionManager->iterateObjectsInRange( u.obj, u.range + u.d, FROM_CENTER_2D, filters );
		MemoryPoolObjectHolder hold( iter );
		for (Object *o = iter->first(); o != nullptr; o = iter->next())
		{
			if (o == u.obj) continue;
			if (o->getAI() == nullptr) continue;
			if (!(o->isKindOf( KINDOF_VEHICLE ) || o->isKindOf( KINDOF_INFANTRY ))) continue;
			if (o->isKindOf( KINDOF_AIRCRAFT ) || o->isKindOf( KINDOF_PROJECTILE )) continue;
			if (o->isSignificantlyAboveTerrain()) continue;
			// (a body this unit can drive over is not in its way, as on an ordinary move: see blockedBy)
			if (!s_crushBlocks && u.obj->canCrushOrSquish( o )) continue;
			ChannelNeighbour n;
			AIUpdateInterface *oai = o->getAI();
			const Bool sameChannel = oai->getChannelID() == u.ai->getChannelID();
			if (sameChannel && oai->getAIStateType() == AI_CHANNEL_MOVE)
			{
				n.ds = oai->getChannelS() - u.cc.s;
				n.t = oai->getChannelT();
				n.tgt = fracToWorld( oai->getChannelTarget(), u.left, u.right );
			}
			else
			{
				ChannelCoord oc = u.ch.project( *o->getPosition(), -1 );
				n.ds = oc.s - u.cc.s;
				n.t = oc.t;
				n.tgt = oc.t;
			}
			if (n.ds < -u.d)
			{
				// well behind: cannot govern my speed, but a member there is a lag body for a
				// certified file change (its ds and t are enough)
				if (n.ds >= -u.range && sameChannel && oai->getAIStateType() == AI_CHANNEL_MOVE)
				{
					u.behindMembers.push_back( std::make_pair( n.ds, n.t ) );
					const Coord3D *op = o->getPosition();
					const Real c = (op->x - u.pos.x) * u.here->dir.x + (op->y - u.pos.y) * u.here->dir.y;
					u.behindGap.push_back( -c - (u.myHalfLen + o->getGeometryInfo().getMajorRadius()) );
					u.behindV.push_back( oai->getChannelVcmd() > 0.0f ? oai->getChannelVcmd() : 0.0f );
				}
				continue;
			}
			n.along  = u.myHalfLen + o->getGeometryInfo().getMajorRadius();
			n.across = u.myHalfWid + o->getGeometryInfo().getMinorRadius();
			// The distance the headway law is fed.
			//
			// By default it is the two published arc lengths subtracted. That names the right
			// distance but measures it badly, in two separate ways. Each unit's s is its position
			// projected on ITS OWN sample's tangent, and the body ahead is normally two or three
			// samples further along the route, where that tangent points somewhere else; the
			// difference therefore carries both units' projection errors, taken in different
			// frames. Over consecutive frames with the same follower and the same leader it moves
			// by p90 0.83 world units against 0.49 of actual body motion, and 7% of frames carry
			// over half a world unit that no motion explains. It is also biased LOW — it reads up
			// to 0.9 short of the true separation, because a body riding wide of the centreline
			// travels further than the centreline arc it is measured against.
			//
			// That noise is most of the single-frame speed cuts, because the law's control range is
			// narrow: with braking of 1.111 per frame it commands full speed at a gap of about 9.6
			// and the standstill gap is 7.5, so two world units of gap span the entire command, at
			// a gain of 0.46 to 1.0 of speed per world unit.
			//
			// So the distance is measured directly: the world vector to the other body, projected
			// on my own direction of travel. One tangent frame instead of two and no arc-length
			// arithmetic, so second differences of the fed signal fall from p90 0.83 to 0.18 and
			// the single-frame speed cuts halve — with no filter, hence no lag.
			// This was held back at first because removing the low bias also removes the margin it
			// was accidentally providing, and the army then settles onto the law's own equilibrium
			// and bumps. Layer 0 removes that objection: bodies cannot merge whatever the spacing,
			// so the tighter column is safe and the smoothness is free.
			// GENERALS42_ARCGAP=1 restores the arc-length subtraction.
			//
			// ORDERING uses n.ds either way: who is ahead of whom has to be one answer for the
			// whole group (a bend inside a packed block otherwise gives two observers two answers
			// and the leader relation gets cycles), and that is what the published coordinates are
			// for. Only the distance handed to the headway law changes.
			static const Bool s_trueGap = getenv("GENERALS42_ARCGAP") == nullptr;
			{
				const Coord3D *op = o->getPosition();
				const Real rx = op->x - u.pos.x, ry = op->y - u.pos.y;
				if (s_trueGap)
					n.gap = rx * u.here->dir.x + ry * u.here->dir.y - n.along;
				else
					n.gap = n.ds - n.along;
				// Where it is ACROSS the route, and how fast that is changing. Both measured
				// directly from the world, for the same reason the gap is: the published lateral
				// coordinates are each taken against a different sample's normal, and layer 1
				// answers to a body's real position, not to which file it is filed under.
				n.off = -u.here->dir.y * rx + u.here->dir.x * ry;
				const PhysicsBehavior *oph = o->getPhysics();
				n.vlat = 0.0f;
				if (oph != nullptr)
				{
					const Coord3D *ov = oph->getVelocity();
					n.vlat = -u.here->dir.y * ov->x + u.here->dir.x * ov->y;
				}
			}
			// A MEMBER's speed is read as its COMMANDED speed, not its physical velocity. The
			// physical velocity carries push impulses and the locomotor's tracking error; every
			// leader is itself a follower, so following the noise amplifies it down the column —
			// each unit's command chased its leader's jitter at full braking authority and the
			// chassis nodded several times a second. The command is the leader's intent, already
			// smoothed by these rules. A non-member has no such intent to read: its physical
			// velocity is all there is.
			Real v = 0.0f;
			if (sameChannel && oai->getAIStateType() == AI_CHANNEL_MOVE)
			{
				v = oai->getChannelVcmd();
				if (v < 0.0f) v = 0.0f;
			}
			else
			{
				const PhysicsBehavior *ph = o->getPhysics();
				if (ph)
				{
					const Coord3D *vel = ph->getVelocity();
					v = vel->x * u.here->dir.x + vel->y * u.here->dir.y;
					if (v < 0.0f) v = 0.0f;
				}
			}
			n.v = v;
			n.moving = oai->isMoving();
			{
				const PhysicsBehavior *sp = o->getPhysics();
				const Coord3D *sv = sp != nullptr ? sp->getVelocity() : nullptr;
				n.atStand = sv == nullptr || sv->x * sv->x + sv->y * sv->y < 0.05f * 0.05f;
			}
			n.parkedMember = (sameChannel && oai->isIdle());
			n.orderMate = sameChannel;
			n.member = (sameChannel && oai->getAIStateType() == AI_CHANNEL_MOVE);
			n.heldDepth = n.member ? oai->getChannelHeldDepth() : 0;
			n.passing = !sameChannel && oai->isPassingOrderUnit( u.obj );
			n.holdsPoint = n.member && sameChannel && oai->getChannelPoint() >= 0;
			n.steer = n.holdsPoint ? oai->getChannelSteerT() : n.tgt;
			{
				Coord3D sp; sp.x = sp.y = sp.z = 0.0f;
				n.sideMove = n.member && oai->getChannelSideMove() && oai->getChannelBypass( &sp );
				const Real sx = sp.x - u.obj->getPosition()->x, sy = sp.y - u.obj->getPosition()->y;
				n.spotAhead = n.sideMove ? sx * u.here->dir.x + sy * u.here->dir.y : 0.0f;
				n.spotOff = n.sideMove ? -u.here->dir.y * sx + u.here->dir.x * sy : 0.0f;
			}
			n.id = o->getID();
			u.nbs.push_back( n );
		}
	}
}

// On the first update after dispatch a unit of a group that sees no member yet commands a
// standstill and ends the update.
Bool settleFirstUpdate( ChannelTick &u, StateReturnType &result, Bool &firstUpdate )
{
	// --- the first update after dispatch: a body enters the partition's cells after its first
	// update, so a unit ordered this frame sees no neighbour at all. Every rule that reads the
	// neighbours would decide on an empty view (three did, silently); the unit publishes its
	// coordinates and settles for one frame instead. ---
	if (firstUpdate)
	{
		firstUpdate = FALSE;
		Bool anyMember = false;
		for (size_t i = 0; i < u.nbs.size() && !anyMember; ++i)
			anyMember = u.nbs[i].member;
		if (!anyMember && u.mc->members > 1)
		{
			u.ai->setChannelVcmd( 0.0f );
			result = STATE_CONTINUE;
			return true;
		}
	}
	return false;
}

// Finds the unit ahead in the lane the unit is in and the speed that unit, the end of the
// channel and the bodies about to cut in allow. Also reads the band one lookahead ahead and
// whether the unit is inside the arrival's claim window.
void followLeader( ChannelTick &u )
{
	// --- the unit ahead of me in my current file, and the speed it allows ---
	u.remaining = u.ch.length() - u.cc.s;
	if (u.remaining < 0.0f) u.remaining = 0.0f;
	// The band one lookahead ahead, less my half width: the lane law and the yields test the
	// lanes they would send this unit to against it.
	u.ch.widthAt( u.cc.s + u.lookahead, &u.leftAhead, &u.rightAhead );
	u.leftAhead -= u.myHalfWid;  if (u.leftAhead < 0.0f) u.leftAhead = 0.0f;
	u.rightAhead -= u.myHalfWid; if (u.rightAhead < 0.0f) u.rightAhead = 0.0f;
	keepToSide( u, &u.leftAhead, &u.rightAhead );
	limitByGround( u, u.cc.s + u.lookahead, &u.leftAhead, &u.rightAhead );
	// The file a unit follows is the lane it is IN (clamped to the band here), not the lane the
	// width ahead squeezes it into: the squeeze is the flow target's business, and the lane it is
	// entering governs its speed through the change below. Filed by the lookahead width, a unit
	// two lanes outside the band followed a body abreast of it in a lane it had not reached, read
	// a negative gap, and stood until pushed.
	// (inside the terrain's limits: a unit that stands on another order's ground is in the file it
	// stands in, not in the file at the ground's edge)
	u.laneT = u.cc.t;
	if (u.laneT > u.wallLeft) u.laneT = u.wallLeft;
	if (u.laneT < -u.wallRight) u.laneT = -u.wallRight;
	// Inside the arrival's claim window the layout's points govern: the lane law and the joins
	// from outside the band leave a unit there alone.
	u.nearArrival = false;
	{
		Real regionStartZ = u.ch.length(), blobHalfZ = 0.0f;
		for (size_t k = 0; k < u.mc->points.size(); ++k)
		{
			if (u.mc->points[k].s < regionStartZ) regionStartZ = u.mc->points[k].s;
			if ((Real)fabs( u.mc->points[k].t ) > blobHalfZ) blobHalfZ = (Real)fabs( u.mc->points[k].t );
		}
		Real claimWindowZ = blobHalfZ / GroupChannel::FUNNEL_SLOPE;
		if (claimWindowZ < u.range) claimWindowZ = u.range;
		u.nearArrival = !u.mc->points.empty() && u.cc.s + claimWindowZ >= regionStartZ;
	}
	u.leaderCur = leaderAhead( u.nbs, u.laneT, u.myID, u.cc.t );
	// A stopped unit ahead is an obstacle to go round, whatever state it is in.
	u.curParked = u.leaderCur != nullptr && u.leaderCur->v < 0.01f;
	u.curGap = u.leaderCur ? u.leaderCur->gap : u.remaining;
	// The end of the channel is a stopped leader with its rear at the end point.
	u.vcmdCur = hardHeadway( 0.0f, u.remaining, u.gapMin, u.braking );
	if (u.leaderCur != nullptr)
	{
		const Real vLead = headwaySpeed( u.leaderCur->v, u.curGap, u.gapMin, u.braking, u.tBrake );
		if (vLead < u.vcmdCur) u.vcmdCur = vLead;
	}
	if (u.vcmdCur > u.vmax) u.vcmdCur = u.vmax;
	if (u.vcmdCur < 0.0f) u.vcmdCur = 0.0f;
	// layer 1: narrow that by what every OTHER body in my path allows. It can only ever slow the
	// unit down, never speed it up, so the file rule above keeps its meaning and this adds the
	// cases it cannot see. GENERALS42_NOAVOID=1 restores the file rule alone.
	u.avoidWho = INVALID_ID;
	Real avoidWhen = -1.0f;
	u.vAvoid = u.vmax;
	{
		static const Bool s_noAvoid = getenv("GENERALS42_NOAVOID") != nullptr;
		if (!s_noAvoid)
		{
			Real myVlat = 0.0f;
			{
				const PhysicsBehavior *mp = u.obj->getPhysics();
				if (mp != nullptr)
				{
					const Coord3D *mv = mp->getVelocity();
					myVlat = -u.here->dir.y * mv->x + u.here->dir.x * mv->y;
				}
			}
			Real myFwd = 0.0f;
			{
				const PhysicsBehavior *mp = u.obj->getPhysics();
				if (mp != nullptr)
				{
					const Coord3D *mv = mp->getVelocity();
					myFwd = mv->x * u.here->dir.x + mv->y * u.here->dir.y;
					if (myFwd < 0.0f) myFwd = 0.0f;
				}
			}
			const Real horizon = u.d / (u.vmax > 0.01f ? u.vmax : 0.01f);   // one body length of travel
			u.vAvoid = cutInCap( u.nbs, myVlat, myFwd, u.gapMin, u.braking, u.tBrake, u.vmax, horizon,
				&u.avoidWho, &avoidWhen );
			if (u.vAvoid < u.vcmdCur) u.vcmdCur = u.vAvoid;
		}
	}
}

// Reads the lateral target stored on earlier updates and whether the unit is still on its way
// to it.
void readLaneChange( ChannelTick &u )
{
	// The stored fraction is the commitment. "Am I still changing file" is asked in fraction
	// space at the CURRENT width: comparing a world target at the lookahead width with a world
	// position at the current width reads as a change wherever the width changes, and the unit
	// pivots on every step of the channel.
	u.fracNow = worldToFrac( u.cc.t, u.left, u.right );
	const Real fracTgt = u.ai->getChannelTarget();
	u.halfFileFrac = 0.5f * u.w;
	u.target0 = fracToWorld( fracTgt, u.left, u.right );
	u.midChange = (Real)fabs( fracTgt - u.fracNow ) > u.halfFileFrac;
	u.runCap = u.range;
	if (u.runCap > u.remaining + u.d) u.runCap = u.remaining + u.d;
}

// Claims a free stop point once the layout is within reach and the column is released, and
// gives up a point the unit has driven past.
void claimPlace( ChannelTick &u )
{
	// --- the stop point: where this unit comes to rest ---
	// The blob is laid out in advance (GroupChannel::buildStopPoints). A unit claims the nearest
	// free point ahead of it once the layout is within reach, and from then on its lateral
	// target is the point's, so it moves sideways and forward into the space rather than
	// queueing in the file it travelled in. Claims are made in update order and never reshuffled.
	u.regionStart = u.ch.length();
	for (size_t k = 0; k < u.mc->points.size(); ++k)
		if (u.mc->points[k].s < u.regionStart) u.regionStart = u.mc->points[k].s;
	u.myPoint = u.ai->getChannelPoint();
	if (u.myPoint >= (Int)u.mc->points.size() || (u.myPoint >= 0 && u.mc->points[u.myPoint].owner != u.myID))
		u.myPoint = -1;
	// A point is claimable when the unit can still reach it at the funnel slope (the angle at
	// which the locomotor gives half speed): the sideways distance to it, over the distance
	// still to drive, is at most that slope. So each unit peels off where its own geometry
	// allows, not on one line. Among claimable points: the farthest forward, then the nearest
	// laterally, so the blob fills from the far row backward and nobody passes a parked member.
	// Claim once the layout is within the distance the widest lateral move needs at the funnel
	// slope: a unit steering to an outer slot at 22.5 degrees needs blobHalf / slope of road, and
	// a claim later than that reaches the parked rows still in its own lane. (Filtering the
	// candidates by reachability as well was measured and withdrawn: it starved 80 of 169 units.)
	Real blobHalf = 0.0f;
	for (size_t k = 0; k < u.mc->points.size(); ++k)
		if ((Real)fabs( u.mc->points[k].t ) > blobHalf) blobHalf = (Real)fabs( u.mc->points[k].t );
	u.claimWindow = blobHalf / GroupChannel::FUNNEL_SLOPE;
	if (u.claimWindow < u.range) u.claimWindow = u.range;
	// The release line: a unit claims only once no stretch between it and the layout is narrower
	// than the column it travels in. Such a stretch passes the column fewer abreast than it is
	// now, so the units come out of it in an order that has nothing to do with where across the
	// band they were before it; a place claimed before it is held by a unit that may come out
	// last, and its place may lie beyond units that came out earlier and are at rest. Claimed
	// after it, the places are taken in the order the units come out, which is the order they
	// can drive in. The column is measured, not assumed: the extent across the route of the
	// members within one range of this unit, so a stretch the column already fits through delays
	// nothing. The last `range` before the first row is not judged: a unit there claims whatever
	// the width. GENERALS42_CHANOFF=release restores the claim at the window alone.
	static const Bool s_noRelease = channelRuleOff( "release" );
	Bool released = true;
	if (!s_noRelease && u.myPoint < 0 && !u.mc->points.empty() && u.cc.s + u.claimWindow >= u.regionStart)
	{
		Real colMax = u.cc.t, colMin = u.cc.t;
		for (size_t i = 0; i < u.nbs.size(); ++i)
		{
			if (!u.nbs[i].member || (Real)fabs( u.nbs[i].ds ) >= u.range) continue;
			if (u.nbs[i].t > colMax) colMax = u.nbs[i].t;
			if (u.nbs[i].t < colMin) colMin = u.nbs[i].t;
		}
		for (size_t i = 0; i < u.behindMembers.size(); ++i)
		{
			if ((Real)fabs( u.behindMembers[i].first ) >= u.range) continue;
			if (u.behindMembers[i].second > colMax) colMax = u.behindMembers[i].second;
			if (u.behindMembers[i].second < colMin) colMin = u.behindMembers[i].second;
		}
		const Real column = colMax - colMin + u.w;
		const Int nS = u.ch.sampleCount();
		for (Int j = u.ch.indexAt( u.cc.s ) + 1; j < nS && released; ++j)
		{
			const GroupChannelSample &sj = u.ch.sample( j );
			if (sj.s >= u.regionStart - u.range) break;
			if (sj.leftUse + sj.rightUse + u.w < column) released = false;
		}
	}
	if (u.myPoint < 0 && !u.mc->points.empty() && u.cc.s + u.claimWindow >= u.regionStart && released)
	{
		Int best = -1; Real bestS = -1.0e30f, bestT = 1.0e30f;
		for (size_t k = 0; k < u.mc->points.size(); ++k)
		{
			const ChannelStopPoint &sp = u.mc->points[k];
			if (sp.owner != INVALID_ID) continue;
			const Real dt = (Real)fabs( sp.t - u.cc.t );
			const Real ds = sp.s - u.cc.s;
			if (ds < -u.d) continue;
			if (sp.s > bestS + 0.5f || (sp.s > bestS - 0.5f && dt < bestT))
			{
				bestS = sp.s; bestT = dt; best = (Int)k;
			}
		}
		// Places are given far places first, and in the order across the route. The members that
		// arrive together are this unit and those that hold no place and are ahead of it or less
		// than its lookahead behind it: these are the ones whose way it can cut across. (Counting
		// members further behind keeps places for them: where the files of one side run ahead,
		// the other side's places are kept until the end, and the last members all have to
		// drive into that side one behind the other.) The farthest free
		// places, one for each of them, sorted across the route, are shared out to their files in
		// the same order: the members clearly left of this unit have the first of them, this
		// unit and the members in its file the next. Of its file's share the unit takes the
		// farthest place. The ways of two files to their places then do not cross, a file fills
		// its share from the back, and a member far behind finds the places that are left when it
		// comes.
		// GENERALS42_CHANOFF=orderclaim: each takes the nearest of the farthest, in update order.
		static const Bool s_noOrderClaim = channelRuleOff( "orderclaim" );
		if (!s_noOrderClaim && best >= 0)
		{
			Int n = 1, left = 0, same = 0;
			for (size_t i = 0; i < u.mc->unplaced.size(); ++i)
			{
				const AI::MoveChannel::Unplaced &up = u.mc->unplaced[i];
				if (up.id == u.myID || up.s < u.cc.s - u.lookahead) continue;
				++n;
				if (up.t < u.cc.t - 0.5f * u.w) ++left;
				else if (up.t <= u.cc.t + 0.5f * u.w) ++same;
			}
			// (one place for each such member: far places first, in a row from the middle outwards)
			std::vector< std::pair< std::pair<Real, Real>, Int > > freePts;
			for (size_t k = 0; k < u.mc->points.size(); ++k)
			{
				const ChannelStopPoint &sp = u.mc->points[k];
				if (sp.owner != INVALID_ID || sp.s - u.cc.s < -u.d) continue;
				freePts.push_back( std::make_pair( std::make_pair( -sp.s, (Real)fabs( sp.t ) + (sp.t < 0.0f ? 0.001f : 0.0f) ), (Int)k ) );
			}
			std::sort( freePts.begin(), freePts.end() );
			if ((Int)freePts.size() > n) freePts.resize( n );
			std::vector< std::pair< std::pair<Real, Real>, Int > > across;
			for (size_t i = 0; i < freePts.size(); ++i)
				across.push_back( std::make_pair( std::make_pair( u.mc->points[freePts[i].second].t, -u.mc->points[freePts[i].second].s ), freePts[i].second ) );
			std::sort( across.begin(), across.end() );
			if (!across.empty())
			{
				Int first = left, last = left + same;
				if (last >= (Int)across.size()) last = (Int)across.size() - 1;
				if (first > last) first = last;
				Int pick = across[first].second;
				for (Int i = first + 1; i <= last; ++i)
				{
					const ChannelStopPoint &sp = u.mc->points[across[i].second];
					const ChannelStopPoint &pp = u.mc->points[pick];
					if (sp.s > pp.s + 0.5f || (sp.s > pp.s - 0.5f && (Real)fabs( sp.t - u.cc.t ) < (Real)fabs( pp.t - u.cc.t ))) pick = across[i].second;
				}
				best = pick;
			}
		}
		if (best >= 0)
		{
			u.mc->points[best].owner = u.myID;
			u.myPoint = best;
			u.ai->setChannelPoint( best );
			u.ai->setChannelTarget( u.mc->points[best].t );
			for (size_t i = 0; i < u.mc->unplaced.size(); ++i)
				if (u.mc->unplaced[i].id == u.myID) { u.mc->unplaced.erase( u.mc->unplaced.begin() + i ); break; }
#ifdef SAGE_TEST_HOOKS
			// GENERALS42_CHANLOG: [CLAIM] where along the route a unit takes its place
			if (channelLogOn())
				fprintf(stderr, "[CLAIM] f%u id=%d ch=%d s=%.0f t=%.0f pt=%d ps=%.0f pt_t=%.0f first=%.0f win=%.0f\n", TheGameLogic->getFrame(),
					(Int)u.myID, (Int)u.ai->getChannelID(), u.cc.s, u.cc.t, best, u.mc->points[best].s, u.mc->points[best].t, u.regionStart, u.claimWindow);
#endif
		}
	}
	// A unit that has driven more than a pitch past its point cannot reach it without turning
	// round: the point is released for someone behind and the unit claims again next frame.
	u.pitchHere = 2.0f * u.obj->getGeometryInfo().getBoundingCircleRadius();
	static const Bool s_noReclaim = channelRuleOff( "reclaim" );
	// (In a shift the point was given at dispatch and may lie behind the unit from the start.)
	if (u.myPoint >= 0 && u.mc->points[u.myPoint].s < u.cc.s - u.pitchHere && !s_noReclaim && !u.mc->shift)
	{
		u.mc->points[u.myPoint].owner = INVALID_ID;
		u.myPoint = -1;
		u.ai->setChannelPoint( -1 );
	}
}

// Near its stop point, the unit takes a deeper point that is reached through its own and is not
// yet taken up, and hands its own point to the member that held the deeper one.
void fillFromBack( ChannelTick &u )
{
	// GENERALS42_FILLBACK=<n> (default 3, 0 = off): the layout fills from the back. A point is reached through
	// others (buildPointAccess): up its own column, or sideways along its row where an obstacle
	// closes the column behind it. A unit that parks on a point closes the way to every point
	// reached through it. So a unit within n pitches of its point, while one of those points is
	// not yet taken up — free, or held by a member further from it than this unit is — takes the
	// deepest of them instead and drives on, and the member that held it takes this unit's point.
	// Both points lie on the one way in and this unit is the one in front on it, so the two units
	// do not cross.
	static const Real s_fillBack = channelSwitch( "GENERALS42_FILLBACK", 3.0f );
	if (s_fillBack > 0.0f && u.myPoint >= 0)
	{
		const Int np = (Int)u.mc->points.size();
		if ((Int)u.mc->pointVia.size() != np)
		{
			buildPointAccess( u.ch, u.mc->points, u.mc->pointVia, u.mc->pointDepth );
#ifdef SAGE_TEST_HOOKS
			if (channelLogOn())
				for (Int k = 0; k < np; ++k)
					fprintf(stderr, "[PTVIA] k=%d s=%.0f t=%.0f via=%d depth=%d\n", k, u.mc->points[k].s, u.mc->points[k].t, u.mc->pointVia[k], u.mc->pointDepth[k]);
#endif
		}
		Coord3D mine;
		u.ch.pointAt( u.mc->points[u.myPoint].s, u.mc->points[u.myPoint].t, &mine );
		if (sqr( mine.x - u.pos.x ) + sqr( mine.y - u.pos.y ) < sqr( s_fillBack * u.pitchHere ))
		{
			Int best = -1; Real bestD2 = 0.0f; Object *bestOwner = nullptr;
			for (Int k = 0; k < np; ++k)
			{
				if (k == u.myPoint) continue;
				if (best >= 0 && u.mc->pointDepth[k] < u.mc->pointDepth[best]) continue;
				Int j = u.mc->pointVia[k];
				for (Int guard = 0; j >= 0 && j != u.myPoint && guard < np; ++guard) j = u.mc->pointVia[j];
				if (j != u.myPoint) continue;
				const ChannelStopPoint &sp = u.mc->points[k];
				Coord3D spot;
				u.ch.pointAt( sp.s, sp.t, &spot );
				const Real myD2 = sqr( spot.x - u.pos.x ) + sqr( spot.y - u.pos.y );
				if (best >= 0 && u.mc->pointDepth[k] == u.mc->pointDepth[best] && myD2 >= bestD2) continue;
				Object *owner = nullptr;
				if (sp.owner != INVALID_ID)
				{
					owner = TheGameLogic->findObjectByID( sp.owner );
					AIUpdateInterface *oai = owner ? owner->getAIUpdateInterface() : nullptr;
					if (oai == nullptr)
						owner = nullptr;   // its holder is gone: the point is free
					else
					{
						// parked on it, or on its own path to it
						if (oai->getChannelID() != u.ai->getChannelID() || oai->getAIStateType() != AI_CHANNEL_MOVE) continue;
						// Its holder clearly nearer: it gets there first. Clearly further: it is behind.
						// About as far (the two are side by side): the one nearer to THIS unit's point
						// is the one that would close the way, so that one drives on.
						const Coord3D *op = owner->getPosition();
						const Real od = (Real)sqrt( sqr( spot.x - op->x ) + sqr( spot.y - op->y ) );
						const Real md = (Real)sqrt( myD2 );
						if (od < md - 0.5f * u.pitchHere) continue;
						if (od < md + 0.5f * u.pitchHere
							&& sqr( mine.x - op->x ) + sqr( mine.y - op->y ) <= sqr( mine.x - u.pos.x ) + sqr( mine.y - u.pos.y )) continue;
					}
				}
				best = k; bestD2 = myD2; bestOwner = owner;
			}
			if (best >= 0)
			{
#ifdef SAGE_TEST_HOOKS
				// GENERALS42_CHANLOG: [FILLBACK] a unit drives on to a deeper point; who takes its own
				if (channelLogOn())
					fprintf(stderr, "[FILLBACK] f%d id=%d s=%.0f t=%.0f from=%d to=%d other=%d\n", TheGameLogic->getFrame(), (Int)u.myID, u.cc.s, u.cc.t, u.myPoint, best, bestOwner ? (Int)bestOwner->getID() : -1);
#endif
				u.mc->points[u.myPoint].owner = bestOwner ? bestOwner->getID() : INVALID_ID;
				if (bestOwner != nullptr)
				{
					AIUpdateInterface *oai = bestOwner->getAIUpdateInterface();
					oai->setChannelPoint( u.myPoint );
					oai->setChannelTarget( u.mc->points[u.myPoint].t );
				}
				u.mc->points[best].owner = u.myID;
				u.myPoint = best;
				u.ai->setChannelPoint( best );
				u.ai->setChannelTarget( u.mc->points[best].t );
			}
		}
	}
	// (Units do not exchange points so that the one in front holds the deeper one: every exchange
	// turns two units across each other's way.)
}

// Decides how a unit that holds a stop point approaches it: the straight line, the layout's way
// in, an ordinary path (which ends the update), or the lanes of the road until the point's lane
// exists. Shortens the distance left to drive to the distance to the point.
Bool driveToPlace( ChannelTick &u, StateReturnType &result )
{
	u.ownPoint = u.myPoint >= 0;   // a point is held, whether or not the unit is steering to it yet
	u.havePoint = u.ownPoint;
	u.toPoint = 0.0f;
	// GENERALS42_DIRECTPARK (default 1, 0 = off): the straight way to a stop point. The approach below steers
	// along the route's diagonal, never steeper than the funnel slope, and its speed is governed
	// file by file. Both fail at the end of the approach: a point further to the side than the
	// slope reaches in the distance left cannot be reached that way, and a unit still crossing
	// to its point's file is, by the files, behind the member already parked in the next place
	// of the same row, and stops there with its own place free in front of it. So a holder
	// drives the straight line from where it is to its point whenever that line crosses no
	// impassable ground and no standing body: it turns to face the point and goes, and its
	// speed is governed by the road in front of its own nose.
	u.directPark = false;
	u.directLayer = LAYER_GROUND;
	u.directSpot.x = u.directSpot.y = u.directSpot.z = 0.0f;
	if (u.havePoint)
	{
		// the point is the end of my channel
		u.toPoint = u.mc->points[u.myPoint].s - u.cc.s;
		static const Bool s_directPark = channelSwitch( "GENERALS42_DIRECTPARK", 1.0f ) != 0.0f;
		if (s_directPark)
		{
			Real px = u.toPoint, py = u.mc->points[u.myPoint].t - u.cc.t;
			Real len = (Real)sqrt( px * px + py * py );
			const Bool steep = (Real)fabs( py ) > GroupChannel::FUNNEL_SLOPE * (px > 1.0f ? px : 1.0f);
			// In a shift every holder drives the straight line, whatever its length or angle, and a
			// member that has not parked is not a standing body on it: it is about to drive the
			// same way, and the speed rule of the straight drive answers it.
			const ChannelNeighbour *by = (steep || len < 8.0f * u.d || u.mc->shift) ? standingOnWay( u.nbs, px, py, u.mc->shift ) : nullptr;
			Bool tryDirect = (steep || len < 8.0f * u.d || u.mc->shift) && len > 1.0f && by == nullptr;
			// The way to its own point is closed by a standing body and the unit has come to rest:
			// the point cannot be reached from here. It gives the point up for a free one it CAN
			// drive straight to — the deepest, then the nearest across — as a driver whose space
			// is boxed in takes another he can reach. The point given up stays free for a unit
			// that comes at it from an open side.
			if (by != nullptr && u.ai->getChannelStopped() > 30)
			{
				Int best = -1; Real bestS = -1.0e30f, bestT = 1.0e30f;
				for (size_t k = 0; k < u.mc->points.size(); ++k)
				{
					const ChannelStopPoint &sp = u.mc->points[k];
					if (sp.owner != INVALID_ID) continue;
					const Real kx = sp.s - u.cc.s, ky = sp.t - u.cc.t;
					if (kx < -u.d || kx * kx + ky * ky > sqr( 8.0f * u.d )) continue;
					if (!(sp.s > bestS + 0.5f || (sp.s > bestS - 0.5f && (Real)fabs( ky ) < bestT))) continue;
					if (standingOnWay( u.nbs, kx, ky ) != nullptr) continue;
					Coord3D spot; PathfindLayerEnum sl;
					u.ch.pointAt( sp.s, sp.t, &spot, &sl );
					if (!u.ch.lineClear( u.pos, spot, sl )) continue;
					bestS = sp.s; bestT = (Real)fabs( ky ); best = (Int)k;
				}
#ifdef SAGE_TEST_HOOKS
				// GENERALS42_CHANLOG: [REPOINT] a point given up for one the unit can drive straight to
				if (channelLogOn() && (best >= 0 || (TheGameLogic->getFrame() % 30) == 0))
					fprintf(stderr, "[REPOINT] f%d id=%d s=%.0f t=%.0f from=%d to=%d blockedBy=%d\n", TheGameLogic->getFrame(), (Int)u.obj->getID(), u.cc.s, u.cc.t, u.myPoint, best, (Int)by->id);
#endif
				if (best >= 0)
				{
					u.mc->points[u.myPoint].owner = INVALID_ID;
					u.mc->points[best].owner = u.myID;
					u.myPoint = best;
					u.ai->setChannelPoint( best );
					u.ai->setChannelTarget( u.mc->points[best].t );
					u.toPoint = u.mc->points[best].s - u.cc.s;
					px = u.toPoint; py = u.mc->points[best].t - u.cc.t;
					len = (Real)sqrt( px * px + py * py );
					tryDirect = len > 1.0f;
				}
			}
			if (tryDirect)
			{
				u.ch.pointAt( u.mc->points[u.myPoint].s, u.mc->points[u.myPoint].t, &u.directSpot, &u.directLayer );
				// (the long straight drive of a shift needs room beside the line: a unit on a line
				// that grazes a corner stays on the road, which has lanes there, until its line is
				// clear of the corner)
				const Bool longLine = u.mc->shift && !(steep || len < 8.0f * u.d);
				if (longLine ? channelShiftLineClear( u.ch, u.pos, u.directSpot, u.directLayer, u.d ) : u.ch.lineClear( u.pos, u.directSpot, u.directLayer ))
				{
					u.directPark = true;
					u.toPoint = (Real)sqrt( sqr( u.directSpot.x - u.pos.x ) + sqr( u.directSpot.y - u.pos.y ) );
				}
			}
			// The straight line to its point is closed — by ground, or by a standing body — and the
			// layout's way in is known: the unit drives that way instead, as a car in a car park
			// follows the lane round to its space. It makes for the furthest point on the way in to
			// its own that it can drive straight to, and from there the next leg opens. The distance
			// to its stop is then that leg plus the rest of the way, so it does not brake for the
			// corner as it would for its place.
			if (!u.directPark && (steep || len < 8.0f * u.d) && u.mc->pointVia.size() == u.mc->points.size())
			{
				// ... and only a point that is nearer to its own than the unit is now: one it has
				// already passed is no way forward (driving back to it and forward again, the unit
				// would turn on the spot between the two for good).
				const Real ownS = u.mc->points[u.myPoint].s, ownT = u.mc->points[u.myPoint].t;
				const Real ownD2 = sqr( ownS - u.cc.s ) + sqr( ownT - u.cc.t );
				Int j = u.mc->pointVia[u.myPoint];
				for (Int guard = 0; j >= 0 && guard < (Int)u.mc->points.size(); ++guard, j = u.mc->pointVia[j])
				{
					const ChannelStopPoint &wp = u.mc->points[j];
					const Real kx = wp.s - u.cc.s, ky = wp.t - u.cc.t;
					const Real kl = (Real)sqrt( kx * kx + ky * ky );
					if (kl < 0.5f * u.d || kl > 8.0f * u.d) continue;
					if (sqr( ownS - wp.s ) + sqr( ownT - wp.t ) >= ownD2) continue;
					if (standingOnWay( u.nbs, kx, ky ) != nullptr) continue;
					Coord3D spot; PathfindLayerEnum sl;
					u.ch.pointAt( wp.s, wp.t, &spot, &sl );
					if (!u.ch.lineClear( u.pos, spot, sl )) continue;
					Coord3D own;
					u.ch.pointAt( u.mc->points[u.myPoint].s, u.mc->points[u.myPoint].t, &own );
					u.directPark = true;
					u.directSpot = spot; u.directLayer = sl;
					u.toPoint = (Real)sqrt( sqr( spot.x - u.pos.x ) + sqr( spot.y - u.pos.y ) )
						+ (Real)sqrt( sqr( own.x - spot.x ) + sqr( own.y - spot.y ) );
					break;
				}
			}
		}
		// A shift has no one direction of travel: the group may stand on both sides of its new
		// place, and the route, laid from one member, is not the way of the others. A holder
		// with no straight way to its point over the ground takes an ordinary path to its own
		// point. (Each has its own destination; a path to a common point on the route would
		// bring them all to one place. And members driving the route's lanes among members on
		// ordinary paths wait for each other by two different rules.)
		if (u.mc->shift && !u.directPark && u.cc.s >= u.ch.length() - u.d)
		{
			Coord3D spot; PathfindLayerEnum sl;
			u.ch.pointAt( u.mc->points[u.myPoint].s, u.mc->points[u.myPoint].t, &spot, &sl );
			if (!u.ch.lineClear( u.pos, spot, sl ))
			{
				Coord3D own; PathfindLayerEnum ol;
				u.ch.pointAt( u.mc->points[u.myPoint].s, u.mc->points[u.myPoint].t, &own, &ol );
				own.z = TheTerrainLogic->getLayerHeight( own.x, own.y, ol );
#ifdef SAGE_TEST_HOOKS
				if (channelLogOn())
					fprintf(stderr, "[CHANFALLBACK] f%d id=%d s=%.0f t=%.0f reason=ownpath join=(%.0f,%.0f)\n", TheGameLogic->getFrame(), (Int)u.obj->getID(), u.cc.s, u.cc.t, own.x, own.y);
#endif
				u.ai->setChannelStopped( 0 );
				u.ai->friend_channelOwnMove( &own, u.ai->getLastCommandSource(), FALSE );
				result = STATE_CONTINUE;
				return true;
			}
		}
		// A holder steers to its point's lateral offset, a lane of its own. Where the usable band
		// between the unit and the point is narrower than that offset — the lane does not exist
		// there — the point cannot be approached yet: steered to its side of the band, every
		// holder of a point on that side would be in the one lane at the band's edge, and would
		// change lanes inside the narrow place. Until the point's lane exists all the way the
		// unit is a unit on the road like any other: it keeps its point, and takes its lane and
		// its speed by the rules of the road.
		// ... and no earlier than the sideways move needs: the distance the move to the point's
		// offset takes at the funnel slope, and a lookahead to begin it in. Before that the unit
		// has no reason to leave the lane the road gave it, and a group whose points lie to one
		// side of where it stands would cross to that side all at once.
		// (In a shift only, where points are held from dispatch, however far off.
		// GENERALS42_CHANOFF=pointroad: a holder always steers to its point.)
		static const Bool s_pointRoad = !channelRuleOff( "pointroad" );
		if (s_pointRoad && u.mc->shift && !u.directPark && u.mc->points[u.myPoint].s > u.cc.s + u.d)
		{
			const Real ps = u.mc->points[u.myPoint].s, pt = u.mc->points[u.myPoint].t;
			Bool inBand = ps - u.cc.s <= (Real)fabs( pt - u.cc.t ) / GroupChannel::FUNNEL_SLOPE + u.lookahead;
			for (Real si = u.cc.s; si < ps && inBand; si += 0.5f * u.d)
			{
				Real l, r;
				u.ch.widthAt( si, &l, &r );
				if (pt > l || pt < -r) inBand = false;
			}
			if (!inBand)
			{
				u.havePoint = false;
				u.toPoint = 0.0f;
			}
		}
		if (u.havePoint && u.toPoint < u.remaining) u.remaining = u.toPoint > 0.0f ? u.toPoint : 0.0f;
	}
	return false;
}

// Chooses the lateral target: the diagonal to the stop point, a free lane round a slow or
// stopped leader, the lane law's voluntary change, or the unit's share of a narrowing band.
void chooseLane( ChannelTick &u )
{
	// --- file: when my file is throttling me and I am not already changing, take the file with
	// the longest free run. A moving unit looks two files either side; a stopped one looks across
	// the whole clear width. A file counts only if there is room to drive into it and every file
	// between is clear beside me. A free run is capped at the distance to the end of the channel.
	// Where the unit ahead has stopped, every stopped file is a queue and a unit levels to the
	// shortest one across the whole width, because every queue length is time.
	u.target = u.target0;
	u.noFreeFile = false;
	u.gentleChange = false;   // a lateral move nothing forces (the lane law): a shallow diagonal, two lookaheads
	// [CHAN] lsrc: which rule commanded this frame's sideways motion — 0 none, 1 the funnel clamp,
	// 2 the lane scan, 3 the lane law outward, 4 the lane law inward, 5 the stop-point approach,
	// 6 a committed change from an earlier frame. The eye probe attributes merging pushes by it.
	u.latSrc = 0;
	if (u.havePoint)
	{
		// steer along the diagonal to the point, never steeper than the funnel slope
		const Real want = u.mc->points[u.myPoint].t - u.cc.t;
		Real step = u.lookahead * GroupChannel::FUNNEL_SLOPE;
		if ((Real)fabs( want ) < step) step = (Real)fabs( want );
		u.target = u.cc.t + (want >= 0.0f ? step : -step);
		u.ai->setChannelTarget( u.mc->points[u.myPoint].t );
		if ((Real)fabs( u.target - u.cc.t ) > 0.5f * u.w) u.latSrc = 5;
	}
	else if (!u.midChange)
	{
		u.target = u.cc.t;
		if (u.leaderCur != nullptr && u.vcmdCur < u.vmax && !u.havePoint)
		{
			Real bestT = u.cc.t;
			Real bestFree = freeRunAhead( u.nbs, u.cc.t, u.runCap );
			Int maxStep = 2;
			if (u.curParked)
			{
				const Real wider = (u.left > u.right) ? u.left : u.right;
				maxStep = (Int)(wider / u.w) + 1;
			}
			// the change is driven over one lookahead when moving, one pivot length when stopped
			// (a one-length pivot was measured: no effect on the pack, more spinning)
			const Real span = u.curParked ? 2.0f * u.d : u.lookahead;
			Bool sideOpen[2] = { true, true };
#ifdef SAGE_TEST_HOOKS
			static const Int s_scanIv = getenv("GENERALS42_CHANLOG") ? atoi(getenv("GENERALS42_CHANLOG")) : 0;
			const Bool scanLog = s_scanIv > 0 && (TheGameLogic->getFrame() % s_scanIv) == 0 && u.curParked;
#endif
			for (Int step = 1; step <= maxStep && bestT == u.cc.t; ++step)
			{
				// no side is preferred: a unit changes file only because its own is blocked, and
				// takes the nearest free file on either side (the side with more room first, so
				// equal files resolve away from a wall, never toward one)
				for (Int k = 0; k < 2; ++k)
				{
					const Int side = ((u.left - u.cc.t) >= (u.right + u.cc.t)) ? (k == 0 ? 0 : 1) : (k == 0 ? 1 : 0);
					if (!sideOpen[side]) continue;
					const Real tc = u.cc.t + (side == 0 ? (Real)step : -(Real)step) * u.w;
					if (tc + u.myHalfWid > u.left || tc - u.myHalfWid < -u.right) { sideOpen[side] = false; continue; }
					if (fileBlockedForChange( u.nbs, tc, span ))
					{
#ifdef SAGE_TEST_HOOKS
						if (scanLog && step <= 3)
						{
							// who blocks it
							for (size_t i = 0; i < u.nbs.size(); ++i)
							{
								const ChannelNeighbour &n = u.nbs[i];
								if (n.ds <= -n.along || n.ds >= span + n.along || !inFile( n, tc )) continue;
								fprintf(stderr, "[SCAN] f%d id=%d t=%.0f step=%d tc=%.0f BLOCKED by=%d ds=%.0f nt=%.0f ntgt=%.0f across=%.0f span=%.0f\n",
									TheGameLogic->getFrame(), (Int)u.obj->getID(), u.cc.t, side == 0 ? step : -step, tc, (Int)n.id, n.ds, n.t, n.tgt, n.across, span);
								break;
							}
						}
#endif
						sideOpen[side] = false; continue;
					}
					const Real f = freeRunAhead( u.nbs, tc, u.runCap );
#ifdef SAGE_TEST_HOOKS
					if (scanLog && step <= 3)
						fprintf(stderr, "[SCAN] f%d id=%d t=%.0f step=%d tc=%.0f free=%.0f cur=%.0f\n", TheGameLogic->getFrame(), (Int)u.obj->getID(), u.cc.t, side == 0 ? step : -step, tc, f, bestFree);
#endif
					// a file I could not start moving into is not free: its own leader must allow
					// a speed, by the same rule that governs mine
					{
						const ChannelNeighbour *lt = leaderAhead( u.nbs, tc, u.myID, u.cc.t );
						Real vt = hardHeadway( 0.0f, u.remaining, u.gapMin, u.braking );
						if (lt != nullptr)
						{
							const Real vl = headwaySpeed( lt->v, lt->gap, u.gapMin, u.braking, u.tBrake );
							if (vl < vt) vt = vl;
						}
						if (vt <= 0.0f) continue;
					}
					// the change must pay for itself: its gain in free run has to exceed the extra
					// length of the diagonal it is driven on, plus one unit length of hysteresis
					const Real dt = (Real)fabs( tc - u.cc.t );
					const Real extra = (Real)sqrt( span * span + dt * dt ) - span;
					if (f > bestFree + u.d + extra)
					{
						bestFree = f; bestT = tc;
					}
				}
			}
			u.target = bestT;
			u.noFreeFile = (bestT == u.cc.t);
			if (bestT != u.cc.t) u.latSrc = 2;
		}
		// --- the lane law: the voluntary change (laneLaw above) ---
		// Not for a merger (its change is forced and has its own line), not inside the arrival's
		// claim window (the layout's points govern there), not behind a stopped leader (the scan
		// above goes round it), and one decision per diagonal of travel.
		{
			const Real lDiag = u.w / GroupChannel::FUNNEL_SLOPE;
			const UnsignedInt now = TheGameLogic->getFrame();
			const UnsignedInt cool = (UnsignedInt)(lDiag / (u.vmax > 0.01f ? u.vmax : 0.01f));
			if (u.target == u.cc.t && !u.nearArrival && !u.curParked && now >= u.ai->getChannelLaneFrame() + cool)
			{
				Real leftFar, rightFar;
				u.ch.widthAt( u.cc.s + u.lookahead + lDiag, &leftFar, &rightFar );
				leftFar -= u.myHalfWid;  if (leftFar < 0.0f) leftFar = 0.0f;
				rightFar -= u.myHalfWid; if (rightFar < 0.0f) rightFar = 0.0f;
				keepToSide( u, &leftFar, &rightFar );
				limitByGround( u, u.cc.s + u.lookahead + lDiag, &leftFar, &rightFar );
				Int src = 0;
				const Real tc = laneLaw( u.nbs, u.behindMembers, u.behindGap, u.behindV, u.cc.t, u.vcmdCur, u.w, u.myHalfWid, u.d,
					u.left, u.right, u.leftAhead, u.rightAhead, leftFar, rightFar, u.lookahead, u.remaining, u.gapMin, u.braking, u.tBrake, u.vmax, u.myID, &src );
#ifdef SAGE_TEST_HOOKS
				{
					// GENERALS42_CHANLOG: [LAW] every decision taken (unsampled), and on the interval the
					// state of both candidate lanes for every moving unit that asked
					static const Int s_li = getenv("GENERALS42_CHANLOG") ? atoi(getenv("GENERALS42_CHANLOG")) : 0;
					if (s_li > 0 && (tc != u.cc.t || (TheGameLogic->getFrame() % s_li) == 0))
					{
						const Real lDiagL = u.w / GroupChannel::FUNNEL_SLOPE;
						const Real horizon = u.lookahead + u.d;
						const Real vCur = laneSpeed( u.nbs, u.cc.t, u.myID, u.cc.t, u.remaining, u.gapMin, u.braking, u.tBrake, u.vmax );
						Real eL = u.left; if (u.leftAhead < eL) eL = u.leftAhead; if (leftFar < eL) eL = leftFar;
						Real eR = u.right; if (u.rightAhead < eR) eR = u.rightAhead; if (rightFar < eR) eR = rightFar;
						const Real gL = sideGap( u.nbs, u.behindMembers, u.cc.t, u.w, +1, eL - u.cc.t, horizon );
						const Real gR = sideGap( u.nbs, u.behindMembers, u.cc.t, u.w, -1, eR + u.cc.t, horizon );
						char cand[2][96];
						for (Int k = 0; k < 2; ++k)
						{
							const Real tk = u.cc.t + (k == 0 ? u.w : -u.w);
							const Bool fit = !(tk + u.myHalfWid > u.left || tk - u.myHalfWid < -u.right || tk + u.myHalfWid > u.leftAhead || tk - u.myHalfWid < -u.rightAhead || tk + u.myHalfWid > leftFar || tk - u.myHalfWid < -rightFar);
							const Bool safe = fit && laneSafe( u.nbs, u.behindMembers, u.behindGap, u.behindV, u.cc.t, tk, u.w, u.vcmdCur, lDiagL, u.gapMin, u.braking, u.tBrake, u.vmax );
							const Real vk = laneSpeed( u.nbs, tk, u.myID, u.cc.t, u.remaining, u.gapMin, u.braking, u.tBrake, u.vmax );
							snprintf(cand[k], sizeof(cand[k]), "t=%.0f fit=%d safe=%d v=%.2f", tk, (Int)fit, (Int)safe, vk);
						}
						fprintf(stderr, "[LAW] f%d id=%d s=%.0f t=%.0f go=%.0f src=%d vcur=%.2f gapL=%.0f gapR=%.0f | %s | %s\n",
							TheGameLogic->getFrame(), (Int)u.obj->getID(), u.cc.s, u.cc.t, tc, src, vCur, gL, gR, cand[0], cand[1]);
					}
				}
#endif
				if (tc != u.cc.t)
				{
					u.target = tc;
					u.gentleChange = true;
					u.latSrc = src;
					u.ai->setChannelLaneFrame( now );
				}
			}
		}
		// --- the flow target (GENERALS42_FLOW=1): where the band ahead is narrower than here, my
		// place in it is my PROPORTION of the band, not my offset. Every unit steers inward at the
		// same shallow angle and the column compresses as one; nobody's lane dies and nobody waits
		// at a line; the file rule orders the units the compression brings side by side. The band
		// is the narrowest usable width over the next two ranges of route, so a widening that does
		// not last is not followed out and back (the raw width on open ground changes sides every
		// few hundred units; followed raw, every unit steered all the time and the file membership,
		// hence the leader, hence the speed, flipped). Widening is left to the lane law's spacing.
		if (u.target == u.cc.t)
		{
			Real bl, br, bl2, br2;
			u.ch.bandAhead( u.cc.s, 2.0f * u.range, &bl, &br );
			u.ch.bandAhead( u.cc.s + u.lookahead, 2.0f * u.range, &bl2, &br2 );
			const Real sideHere = (u.cc.t >= 0.0f ? bl : br) - u.myHalfWid;
			const Real sideAhead = (u.cc.t >= 0.0f ? bl2 : br2) - u.myHalfWid;
			// The column compresses relative to ITS OWN extent on my side, not the band's: where the
			// band narrows but the column already fits inside it, nobody moves. (Scaled to the band,
			// every one-sided obstacle the route passed squeezed the whole column and let it out again,
			// and on open ground that was most of the pushing and the nodding.)
			Real extent = (Real)fabs( u.cc.t );
			for (size_t i = 0; i < u.nbs.size(); ++i)
				if (u.nbs[i].member && (u.nbs[i].t >= 0.0f) == (u.cc.t >= 0.0f) && (Real)fabs( u.nbs[i].ds ) < u.range && (Real)fabs( u.nbs[i].t ) > extent)
					extent = (Real)fabs( u.nbs[i].t );
			for (size_t i = 0; i < u.behindMembers.size(); ++i)
				if ((u.behindMembers[i].second >= 0.0f) == (u.cc.t >= 0.0f) && (Real)fabs( u.behindMembers[i].second ) > extent)
					extent = (Real)fabs( u.behindMembers[i].second );
			Real tFlow = u.cc.t;
			if (extent > 1.0f && sideAhead < extent) tFlow = u.cc.t * (sideAhead / extent);
			// already outside the band here: the proportion is of the band's edge
			// (never further out than the unit is: where the band ahead is the wider one, its edge
			// lies beyond the unit, and sent there the unit left the column for the open ground past
			// the obstacle it had just cleared. GENERALS42_CHANOFF=edgeout: the edge ahead as it is.)
			static const Bool s_edgeOut = channelRuleOff( "edgeout" );
			if (u.cc.t > sideHere && sideHere > 0.0f) tFlow = (s_edgeOut || sideAhead < u.cc.t) ? sideAhead : u.cc.t;
			if (u.cc.t < -sideHere && sideHere > 0.0f) tFlow = (s_edgeOut || -sideAhead > u.cc.t) ? -sideAhead : u.cc.t;
			// (Not gated on the lane law's safety test, nor held while a body is abreast in the next lane:
			// a delayed compression waits until the band's hard clamp forces it at the edge, at a steep
			// angle and with no test at all. Early and gentle beats late and forced; the conflicts
			// the early move creates are yielded below.)
			if ((Real)fabs( tFlow - u.cc.t ) > 0.5f * u.w)
			{
				u.target = tFlow;
				u.gentleChange = true;
				u.latSrc = 1;
			}
		}
		u.ai->setChannelTarget( worldToFrac( u.target, u.left, u.right ) );
	}
	if (u.latSrc == 0 && u.midChange && !u.havePoint && (Real)fabs( u.target - u.cc.t ) > 0.5f * u.w) u.latSrc = 6;
	// The order moves over for an order coming against it (GENERALS42_MOVEOVER=0 turns this off).
	// A member reads a body driving against it as a standing body in its lane, so two orders that
	// meet front to front stop each other across their whole width. While another order comes
	// against this one along the same ground, every member steers to the order's side by the same
	// distance: the distance the edge of the order that faces the other order is from the order's
	// side of the line between the two. All members move over together, so no member crosses
	// another's way. The other order is looked for as far ahead as the members drive while they
	// move over.
	{
		static const Bool s_moveOver = channelSwitch( "GENERALS42_MOVEOVER", 1.0f ) != 0.0f;
		if (s_moveOver)
		{
			const Real over = overToMove( u );   // how far the order still has to move
			TheAI->noteOncomingOrders( u.mc, leadForOncoming( u ), u.w );
			// (a unit that holds a stop point moves over like any other until it has passed the last
			// unit of the other order: steering for its point it crossed that order's waiting rear.
			// GENERALS42_CHANOFF=pointmeets: a unit with a stop point steers for it.)
			static const Bool s_pointExempt = channelRuleOff( "pointmeets" );
			if (u.against && over > 0.0f && (!u.havePoint || !s_pointExempt))
			{
				u.target = u.mc->passLeft ? u.cc.t + over : u.cc.t - over;
				if (u.target < -u.right) u.target = -u.right;
				if (u.target > u.left) u.target = u.left;
				u.ai->setChannelTarget( worldToFrac( u.target, u.left, u.right ) );
				u.latSrc = 7;
				// The unit has to be over when the other order's first member reaches it: after this
				// order's first member has driven to where the two meet, and half the distance this
				// unit is behind it. Where the usual diagonal does not take the unit over in that
				// distance less two lengths, it steers a steeper one, up to 0.8 (the locomotor stalls
				// at 45 degrees off its heading). (GENERALS42_CHANOFF=oversteep: the usual one.)
				static const Bool s_steep = !channelRuleOff( "oversteep" );
				const Real room = u.mc->oncomingAhead + 0.5f * (u.mc->frontS - u.cc.s) - 2.0f * u.d;
				if (s_steep && over > room * GroupChannel::FUNNEL_SLOPE)
				{
					u.overSlope = room > 0.0f ? over / room : 0.8f;
					if (u.overSlope > 0.8f) u.overSlope = 0.8f;
				}
			}
		}
	}
	// Beside ground of an order that has the way, the members on one side of it move over
	// together, by as far as the one of them that stands furthest into the ground has to go:
	// each keeps its file, and none is sent across another's way. (Sent to the ground's edge one
	// by one, they all had the same place to go to and left in a single file.) Where the room
	// between the ground and the wall is less than the members on that side stand wide, their
	// files close up in proportion, as in a narrowing of the terrain.
	// (for ground across its route the unit's target is the file it is in; a unit that holds a
	// place at the end steers to its place)
	if (u.groundAcross && !u.havePoint)
	{
		u.target = u.cc.t;
		if (u.target > u.wallLeft) u.target = u.wallLeft;
		if (u.target < -u.wallRight) u.target = -u.wallRight;
		u.ai->setChannelTarget( worldToFrac( u.target, u.left, u.right ) );
		u.latSrc = 9;
	}
	if (u.groundForward)
		u.latSrc = 9;
	if (u.groundSide != 0 && !u.groundForward && !u.groundAcross)
	{
		const Int side = u.groundSide < 0 ? 0 : 1;
		const Real over = u.mc->overSide[side];
		if (over > 0.0f)
		{
			// (depth: how far out from the ground's edge the unit's centre is to stand)
			const Real wide = u.mc->spanSide[side] + over;
			const Real edge = u.cc.t + (Real)u.groundSide * u.groundIn;
			const Real room = u.groundSide < 0 ? edge + u.wallRight : u.wallLeft - edge;
			const Real scale = (wide > room && wide > 0.0f) ? (room > 0.0f ? room / wide : 0.0f) : 1.0f;
			u.target = edge + (Real)u.groundSide * (over - u.groundIn) * scale;
			if (u.target > u.wallLeft) u.target = u.wallLeft;
			if (u.target < -u.wallRight) u.target = -u.wallRight;
			u.ai->setChannelTarget( worldToFrac( u.target, u.left, u.right ) );
			u.latSrc = 7;
		}
	}
}

// Clamps the lateral target to the band, decides whether the unit is changing lane, and sets
// the offset of the goal point at the lookahead.
void setLateralAim( ChannelTick &u )
{
	// (Clamping a unit that holds a stop point to the CLEAR width on its point's side, instead of
	// the usable band, was measured: the band closes like a funnel toward the end of the channel
	// and steers holders of outer points off their file. Not kept: steered out of the band on the
	// way, units lost the straight line to the channel twice as often and fewer reached their
	// points, 85 of 137 against 103. The straight approach below is what takes a holder out of
	// the band, and only once the way to its point is clear.)
	u.bandClamped = false;   // the band's edge, here or at the lookahead, is what sets this unit's offset
	u.hereClamped = false;   // ... and it is the edge here, not only at the lookahead
	if (u.target > u.left) { u.target = u.left; u.bandClamped = true; u.hereClamped = true; }
	if (u.target < -u.right) { u.target = -u.right; u.bandClamped = true; u.hereClamped = true; }
	// A unit driving to its point follows the diagonal set below and takes its speed from its
	// current lane only: a target-lane leader would be the neighbour beside it, who may be
	// targeting this unit's lane in turn, and the two would wait for each other for good.
	// A unit steering to its point across the route answers the members in the file it is
	// entering like any unit that changes file: the member wholly ahead there by the headway
	// law, the member abreast that leads by the one strict order by easing back. Without it two
	// members abreast steer into one file at the same time. (One order for both units of a pair:
	// they cannot wait for each other.) GENERALS42_POINTEASE=0: its own file alone governs it.
	static const Bool s_pointEase = channelSwitch( "GENERALS42_POINTEASE", 1.0f ) != 0.0f;
	u.changing = u.havePoint ? (s_pointEase && (Real)fabs( u.target - u.cc.t ) > 1.0f)
		: (Real)fabs( u.ai->getChannelTarget() - u.fracNow ) > u.halfFileFrac;
	// A slot-holder whose lane leader has STOPPED — parked or merely waiting — and whose slot is
	// in another lane is going round it: the lane it is steering into governs its speed. Two
	// units cannot wait on each other this way: "ahead" is a strict order along the channel and
	// abreast units are ordered by the zipper, so one of any pair always has the way.
	const Bool roundParked = u.havePoint && u.curParked && (Real)fabs( u.target - u.cc.t ) > 0.5f * u.w;
	if (roundParked) u.changing = true;
	// the goal is placed at the lookahead point, where the same fraction may be a different offset
	// The goal is placed at the lookahead point, at the lateral offset the funnel-slope diagonal
	// reaches by then — never the target's full offset, which for a far target is a line steeper
	// than the locomotor turns (it stalls at 45 degrees off heading). One steering rule for every
	// lateral move: slot approach, lane change, the spread assigned at dispatch.
	u.targetAhead = u.target;
	if (!u.havePoint)
	{
		const Real want = u.target - u.cc.t;
		Real step = (u.gentleChange ? 2.0f : 1.0f) * u.lookahead * GroupChannel::FUNNEL_SLOPE * (u.gentleChange ? 0.5f : 1.0f);
		if (u.overSlope > 0.0f) step = u.lookahead * u.overSlope;   // moving over for an order that is near (chooseLane)
		if ((Real)fabs( want ) < step) step = (Real)fabs( want );
		u.targetAhead = u.cc.t + (want >= 0.0f ? step : -step);
	}
	{
		const Real before = u.targetAhead;
		if (u.targetAhead > u.leftAhead) u.targetAhead = u.leftAhead;
		if (u.targetAhead < -u.rightAhead) u.targetAhead = -u.rightAhead;
		if (u.targetAhead != before) u.bandClamped = true;
		if (u.targetAhead != before && (Real)fabs( u.targetAhead - u.cc.t ) > 0.5f * u.w) u.latSrc = 1;
	}
}

// Counts the frames the unit's body has been at rest and decides whether it is enclosed or
// waiting by rule.
void measureRest( ChannelTick &u )
{
	// Standstill is a physics fact: the headway rule closes on gap_min asymptotically and the
	// locomotor stops a little short of it, so the gap itself never reads "reached".
	u.myPhys = u.obj->getPhysics();
	// ... on the ground: a unit that is commanded to drive and is set back each frame by the body
	// it presses against keeps a vertical speed and does not move.
	// (GENERALS42_CHANOFF=restground: by the speed in all three directions.)
	static const Bool s_noRestGround = channelRuleOff( "restground" );
	u.atRest = u.myPhys != nullptr && (s_noRestGround ? u.myPhys->getVelocityMagnitude() < 0.05f
		: sqr( u.myPhys->getVelocity()->x ) + sqr( u.myPhys->getVelocity()->y ) < sqr( 0.05f ));
	// frames at rest, whatever the cause
	u.restFrames = u.atRest ? u.ai->getChannelStopped() + 1 : 0;
	u.ai->setChannelStopped( u.restFrames );
	// A unit commanded to move that has not moved for longer than its own braking time is
	// physically enclosed, whatever the rule thinks its way round allows.
	u.enclosed = u.atRest && (Real)u.restFrames > u.tBrake;
}

// Sets the commanded speed and the body that governs it: the leader of the unit's own lane, or,
// while it changes lane, the leader and the bodies abreast in the lane it is entering.
void governSpeed( ChannelTick &u )
{
	// --- speed: the governing leader ---
	// Changing file past a stopped unit: the target file governs and the unit pivots out at a
	// steep angle. Changing file otherwise: the nearer of the two leaders governs.
	u.vcmd = u.vcmdCur;
	u.vRawForLog = 0.0f;   // the law's answer before the rate limit, for [CHAN]
#ifdef SAGE_TEST_HOOKS
	u.vPrevForLog = 0.0f;  // last frame's command, for [GAP]
#endif
	u.vsrc = 1;   // 1=own lane, 2=target lane, 3=contact, 4=row wait, 5=own-lane-past-blocked
	u.la = u.lookahead;
	u.governing = u.leaderCur;
	u.targetBlocked = false;   // changing lane, and the lane steered into allows no speed either
	if (u.changing)
	{
		// The lane that governs a change is the one the unit is ENTERING — one lane
		// toward the target — not the far flow target: bodies abreast of the unit in a lane five
		// lanes away are not in its way, and read as leaders at a negative gap they stopped it dead
		// until something behind pushed. For the lane law's changes the target lane itself governs:
		// a three-lane move ends in that lane, and governed by the next lane only it drove into the
		// bodies there.
		Real tNext = u.target;
		if ((Real)fabs( u.target - u.cc.t ) > u.w) tNext = u.cc.t + (u.target > u.cc.t ? u.w : -u.w);
		const ChannelNeighbour *leaderTgt = leaderAhead( u.nbs, tNext, u.myID, u.cc.t );
		Real vcmdTgt = hardHeadway( 0.0f, u.remaining, u.gapMin, u.braking );
		// GENERALS42_FLOW=2: a body ABREAST of me in the lane I am entering does not stop me. Under
		// FLOW that body is moving inward too, at the same rate, and two bodies side by side steering
		// the same way do not meet; stopped for it, a block compressing sideways is a chain of
		// stops, each unit standing for the one diagonally beside it, and it drains from its
		// innermost file one unit at a time. So the lane being entered governs through the nearest
		// body WHOLLY ahead in it, by the headway law, and through a body abreast only when that body
		// is ahead of me by one strict order — its centre ahead of mine along the route; exactly
		// level, the one nearer the centreline; then the lower id — and I am closing on it sideways.
		// Then I ease back just fast enough to have its tail a standstill gap past my nose when our
		// sides would meet, or at a quarter of top speed below it when they already touch. The other
		// unit of the pair keeps its speed, and the sideways move is never held. One order for both
		// units is what an earlier eased yield lacked: by the abreast rule each unit of a pair read
		// the other as having the way, and both eased until neither moved.
		{
			static const Bool s_noEaseFixed = channelRuleOff( "easefixed" );
			Real myVlat2 = 0.0f;
			if (u.myPhys != nullptr)
			{
				const Coord3D *mv = u.myPhys->getVelocity();
				myVlat2 = -u.here->dir.y * mv->x + u.here->dir.x * mv->y;
			}
			leaderTgt = nullptr;
			const ChannelNeighbour *abreast = nullptr;
			Real vEase = u.vmax;
			for (size_t i = 0; i < u.nbs.size(); ++i)
			{
				const ChannelNeighbour &n = u.nbs[i];
				if ((Real)fabs( n.t - tNext ) >= n.across) continue;   // physically in the lane being entered
				// (a unit steering to its place answers the members of its order this way; a body of
				// another order beside the way to its place is not a leader of its file)
				if (u.havePoint && !u.curParked && !n.member) continue;
				if (n.ds > n.along)
				{
					if (leaderTgt == nullptr || n.ds < leaderTgt->ds || (n.ds == leaderTgt->ds && n.id < leaderTgt->id))
						leaderTgt = &n;
					continue;
				}
				if (n.ds <= -n.along) continue;                        // wholly behind: it follows me
				const Real nAbs = (Real)fabs( n.t ), myAbs = (Real)fabs( u.cc.t );
				const Bool itLeads = n.ds > 0.0f || (n.ds == 0.0f && (nAbs < myAbs || (nAbs == myAbs && n.id < u.myID)));
				if (!itLeads) continue;
				const Real sideGap2 = (Real)fabs( n.off ) - n.across;      // free ground between the two bodies
				const Real closing = (n.off > 0.0f) ? (myVlat2 - n.vlat) : (n.vlat - myVlat2);
				Real cap;
				if (sideGap2 <= 0.0f)
					cap = n.v - 0.25f * u.vmax;
				else
				{
					// Steering toward it, the closing speed is the one this unit WILL have at the speed
					// being chosen (its sideways share of that speed, less the body's own speed away), and
					// the cap is the speed at which the two agree. Taken from the sideways speed the unit
					// has now, the answer followed its own result: at rest nothing closed and the unit was
					// sent off, moving it closed and was stopped, on alternate frames.
					// (GENERALS42_CHANOFF=easefixed: from the sideways speed it has now.)
					const Bool toward = tNext != u.cc.t && (n.off > 0.0f) == (tNext > u.cc.t);
					if (!s_noEaseFixed && toward)
					{
						const Real need = (u.gapMin - n.gap) / sideGap2;
						const Real nAway = (n.off > 0.0f) ? n.vlat : -n.vlat;
						const Real share = (Real)fabs( u.targetAhead - u.cc.t ) / u.lookahead;
						cap = (n.v + need * nAway) / (1.0f + need * share);
					}
					else if (closing > 0.0001f)
						cap = n.v - (u.gapMin - n.gap) * closing / sideGap2;
					else
						continue;                                          // not closing: nothing to answer
				}
				if (cap < 0.0f) cap = 0.0f;
				if (cap < vEase) { vEase = cap; abreast = &n; }
			}
			if (leaderTgt != nullptr)
			{
				const Real vLead = headwaySpeed( leaderTgt->v, leaderTgt->gap, u.gapMin, u.braking, u.tBrake );
				if (vLead < vcmdTgt) vcmdTgt = vLead;
			}
			if (vEase < vcmdTgt) { vcmdTgt = vEase; leaderTgt = abreast; }
			// (Two additions were measured on top of this and not kept. A stop one length before the
			// unit's present offset leaves the usable band, for a unit whose way inward is taken:
			// units carried onto the bank beside a bridge mouth 32 -> 7 and reversals halved, but
			// standstills came back and 46 units were lost at the bridge over sixteen spawns. And a
			// hold of the sideways move against a body within two units that is not moving away:
			// fewer corrections at the mouth, six units lost on a long march.)
		}
		if (vcmdTgt > u.vmax) vcmdTgt = u.vmax;
		if (vcmdTgt < 0.0f) vcmdTgt = 0.0f;
		u.targetBlocked = vcmdTgt <= 0.0f;
		if (u.curParked && u.targetBlocked && u.vcmdCur > 0.0f && u.curGap > u.d)
		{
			u.vsrc = 5;
			// The lane steered into allows no speed, but my own lane has room ahead: drive on in
			// my own lane, straight, up to whatever stopped there. A slot-holder that took its
			// speed from the blocked target lane stood still with the room in front of it, and
			// the whole file behind it stood with it.
			u.vcmd = u.vcmdCur;
			u.governing = u.leaderCur;
			u.target = u.cc.t;
			u.targetAhead = u.cc.t;
		}
		else if (u.curParked)
		{
			u.vcmd = vcmdTgt;
			u.vsrc = 2;
			u.governing = leaderTgt;
			// The short aim takes the unit round the stopped body ahead. (Keeping the long aim behind
			// a member that only stands for a moment in a queue was measured in two forms: the hull
			// turned less, but one form made late tails and the other a jam at a bridge.)
			u.la = 2.0f * u.d;
		}
		else if (vcmdTgt < u.vcmd)
		{
			u.vcmd = vcmdTgt;
			u.vsrc = 2;
			u.governing = leaderTgt;
		}
		// A file change that cannot be driven is void — once the unit has actually been stuck
		// (at rest longer than its braking time), not on the frame it is dispatched into a
		// packed block with a lateral target it has not yet had the chance to drive to.
		if (u.vcmd <= 0.0f && u.enclosed)
			u.ai->setChannelTarget( u.fracNow );
	}
}

// A unit stopped for a body abreast of it moves one lane away from that body and keeps rolling,
// where that lane fits the band and is safe to enter.
void yieldAbreast( ChannelTick &u )
{
	// --- the lateral yield (FLOW): a body abreast of me has the way. Stopping dead beside it is
	// what the order asks, and it was most of the flow model's contact: the stopped unit was
	// brushed by the passer and hit from behind by the next one. A driver with room beside him
	// does not stop; he moves over. So: when the law would stop me for a body overlapping my
	// length, and the lane AWAY from it fits the band and is safe to enter, I take that lane at
	// the speed it allows and keep rolling; the compression brings me back when the way is clear.
	// No room beside: the stop stands.
	if (u.governing != nullptr && u.governing->gap <= 0.0f && u.governing->ds > -u.governing->along
		&& u.vcmd <= 0.0f && !u.havePoint)
	{
		const Real dirAway = (u.cc.t >= u.governing->t) ? 1.0f : -1.0f;
		const Real tAway = u.cc.t + dirAway * u.w;
		const Real lDiagY = u.w / GroupChannel::FUNNEL_SLOPE;
		if (tAway + u.myHalfWid <= u.left && tAway - u.myHalfWid >= -u.right
			&& tAway + u.myHalfWid <= u.leftAhead && tAway - u.myHalfWid >= -u.rightAhead
			&& laneSafe( u.nbs, u.behindMembers, u.behindGap, u.behindV, u.cc.t, tAway, u.w, u.vmax, lDiagY, u.gapMin, u.braking, u.tBrake, u.vmax ))
		{
			const Real vAway = laneSpeed( u.nbs, tAway, u.myID, u.cc.t, u.remaining, u.gapMin, u.braking, u.tBrake, u.vmax );
			if (vAway > 0.0f)
			{
				u.target = tAway;
				u.ai->setChannelTarget( worldToFrac( tAway, u.left, u.right ) );
				Real step = u.lookahead * GroupChannel::FUNNEL_SLOPE;
				if (step > u.w) step = u.w;
				u.targetAhead = u.cc.t + dirAway * step;
				u.la = 2.0f * u.lookahead;
				u.vcmd = vAway;
				u.vsrc = 6;   // the lateral yield
				u.governing = leaderAhead( u.nbs, tAway, u.myID, u.cc.t );
			}
		}
	}
}

// Publishes the offset the band's edge leaves a point holder, and slows the unit for the member
// further along the route that steers to the same place across it.
void followAhead( ChannelTick &u )
{
	// --- following ahead (GENERALS42_FOLLOWAHEAD=1, with FLOW): the unit I will be behind ---
	// Where the band narrows, every unit is steering to its own place across it. Two units steering
	// to the same place will be one behind the other when they get there, and which is in front is
	// already decided: the one further along the route (level: the lower id). So the unit behind
	// follows that one from now on, while they are still lanes apart — at the following law's
	// distance when the gap between them along the route is already there, and otherwise easing
	// back at the rate that opens it by the time it could have steered across to it. When the two
	// come together sideways the gap is waiting; neither has to stop or be let in at the place where
	// they meet. Each unit works this out every frame from the units in its view, so nothing is
	// assigned and the order re-forms at every narrowing. A unit already in my own lane is the file
	// rule's; a unit behind me by that order follows me.
	static const Bool s_followAhead = channelSwitch( "GENERALS42_FOLLOWAHEAD", 1.0f ) != 0.0f;
	// GENERALS42_FOLLOWPOINT (default 1, 0 = off): the same for units that hold a stop point. Such a unit steers
	// along the diagonal to its point, and two of them crossing to their points are not steering to
	// one place. But where the band's edge is what sets the offset of one of them, that one is
	// entering the lane beside it as any unit does where the band narrows: it publishes the offset
	// the edge leaves it, and the pair is ordered when either of the two is held by the edge.
	// Without it a unit whose lane ends inside the claim window waits at the edge for a hole in the
	// lane beside it, and the units in that lane do not open one. With it they do, and each one
	// that lets a unit in is slowed for that long.
	static const Bool s_followPoint = channelSwitch( "GENERALS42_FOLLOWPOINT", 1.0f ) != 0.0f;
	static const Real NO_STEER = AIUpdateInterface::CHANNEL_NO_STEER;
	static const Bool s_noAbreastOrder = channelRuleOff( "abreastorder" );
	const Bool squeezed = u.havePoint && !u.directPark && u.bandClamped;
	// the offset the edge leaves it: the edge here, or the edge at the lookahead where only that one holds it
	const Real steerPlace = u.hereClamped ? u.target : u.targetAhead;
	u.ai->setChannelSteerT( squeezed ? steerPlace : NO_STEER );
	if (s_followAhead && (!u.havePoint || (s_followPoint && !u.directPark)))
	{
		// The place I am steering to is the target I have PUBLISHED, not this frame's working value:
		// the escape that drives a unit on in its own lane when the lane it is entering allows no
		// speed sets the working value back to its own offset, so judged by that the unit had nobody
		// to follow on those frames and was sent off at full speed, then stopped again on the next —
		// full speed and standstill on alternate frames, its aim flipping with them.
		const Real followTgt = u.havePoint ? (squeezed ? steerPlace : u.target) : fracToWorld( u.ai->getChannelTarget(), u.left, u.right );
		const ChannelNeighbour *va = nullptr;
		for (size_t i = 0; i < u.nbs.size(); ++i)
		{
			const ChannelNeighbour &n = u.nbs[i];
			if (!n.member) continue;
			if (s_followPoint && (u.havePoint || n.holdsPoint))
			{
				// (a neighbour that holds a point publishes an offset only while the edge holds it)
				const Bool nSqueezed = n.holdsPoint && n.steer < 0.5f * NO_STEER;
				if (!squeezed && !nSqueezed) continue;
				const Real nPlace = nSqueezed ? n.steer : (n.holdsPoint ? n.t : n.tgt);
				if ((Real)fabs( nPlace - followTgt ) >= n.across) continue;
			}
			else
			if ((Real)fabs( n.tgt - followTgt ) >= n.across) continue;  // steering to the place I am steering to
			if ((Real)fabs( n.t - u.cc.t ) < n.across) continue;          // in my lane already
			if (n.ds < 0.0f || (n.ds == 0.0f && n.id > u.myID)) continue; // behind me: it follows me
			// Two bodies overlapping along the route are abreast, and the file rule gives the way to
			// the one nearer the place. Ordered here by distance along the route alone, a unit in the
			// lane read the unit entering beside it and half a length ahead as the one to follow, while
			// that unit read the first as its lane's leader: each stood for the other, and each start
			// of one was a stop of the other, on alternate frames. So a body abreast is followed only
			// by the unit that is the further of the two from the place. (GENERALS42_CHANOFF=abreastorder:
			// by distance along the route alone.)
			if (!s_noAbreastOrder && n.ds <= n.along && (Real)fabs( u.cc.t - followTgt ) < (Real)fabs( n.t - followTgt )) continue;
			if (va == nullptr || n.ds < va->ds || (n.ds == va->ds && n.id < va->id)) va = &n;
		}
		if (va != nullptr)
		{
			Real cap;
			const Real need = u.gapMin - va->gap;      // how far I have still to fall back; none when the gap is there
			if (need <= 0.0f)
				cap = headwaySpeed( va->v, va->gap, u.gapMin, u.braking, u.tBrake );
			else
			{
				Real lat = (Real)fabs( va->t - u.cc.t ) - va->across;
				if (lat < 0.0f) lat = 0.0f;
				Real tMeet = lat / (GroupChannel::FUNNEL_SLOPE * (u.vmax > 0.01f ? u.vmax : 0.01f));
				const Real tLen = u.d / (u.vmax > 0.01f ? u.vmax : 0.01f);  // one length of travel
				if (tMeet < tLen) tMeet = tLen;
				cap = va->v - need / tMeet;
			}
			if (cap < 0.0f) cap = 0.0f;
			if (cap < u.vcmd) { u.vcmd = cap; u.vsrc = 7; u.governing = va; }
		}
	}
}

// A unit of a waiting row that has waited as long as the move takes sets off sideways to its
// place in the row closed up about the middle of the band. On setting off, spot is that place
// and have is true.
void moveSidewaysInRow( ChannelTick &u, Bool heldByFollow, Coord3D &spot, Bool &have )
{
	// A waiting row closes up about the middle of the band. Units that steer to one place are
	// let in one at a time, each standing until the one ahead of it has gone; where the band
	// ahead leaves one lane on their side of the route and several on the other, a block of
	// them empties through that one lane while the ground beside them, across the route,
	// stands empty. So a unit held at a stand in this way, which has not advanced one length
	// for as long as the move takes, drives sideways first. Its row is the bodies that
	// overlap it along the route; closed up to one lane apart about the middle of the band
	// here, with each unit keeping its order across the row, the row has a place for it.
	// It takes that place, or the nearest one short of it that no body stands in and no
	// other unit is driving to, if that is more than three lanes away, and drives straight
	// to it under the clear-road rule; then it is in a lane of its own and goes on as
	// before. The time the move takes is the drive at top speed and two turns of a second
	// each. A unit that gave the move up waits that long again before the next.
	// (The clock is the one the standstill rule keeps: without GENERALS42_UNSTICK no unit
	// has one and the rule is off. GENERALS42_CHANOFF=rowmiddle: off.)
	static const Bool s_noRowMiddle = channelRuleOff( "rowmiddle" );
	static const Bool s_noRowFlankOuter = channelRuleOff( "rowflank" );
	// A unit of a line that creeps is not at a stand, and the line along the band's closing edge
	// creeps for as long as the block behind it lasts, with open ground beside it. So a unit that
	// has not advanced one length for six seconds sets off as well, when it is on the open side.
	// (GENERALS42_CHANOFF=rowslow: only a unit held at a stand.)
	static const Bool s_rowSlow = !channelRuleOff( "rowslow" );
	if (!s_noRowMiddle && !have && !u.havePoint && !u.nearArrival && ((heldByFollow && u.atRest) || (s_rowSlow && !s_noRowFlankOuter)))
	{
		Int m = 1, before = 0;
		for (size_t i = 0; i < u.nbs.size(); ++i)
		{
			const ChannelNeighbour &n = u.nbs[i];
			if ((Real)fabs( n.gap + n.along ) >= n.along) continue;
			++m;
			if (n.off > 0.0f || (n.off == 0.0f && n.id < u.myID)) ++before;
		}
		Real dest = 0.5f * (u.left - u.right) + (0.5f * (Real)(m - 1) - (Real)before) * u.w;
		if (dest + u.myHalfWid > u.left) dest = u.left - u.myHalfWid;
		if (dest - u.myHalfWid < -u.right) dest = -u.right + u.myHalfWid;
		const Real sgn = dest >= u.cc.t ? 1.0f : -1.0f;
		// One move takes the unit four lanes toward its place at most. That clears it of the
		// line it stood in, onto ground where it can drive on; a place further off is reached
		// by a later move, if the unit is still held then. (The whole way in one move took
		// single units hundreds of units across open ground, away from the block.)
		// GENERALS42_ROWSTEP=<lanes>: another limit; 0 = the whole way in one move.
		static const Real s_rowStep = getenv("GENERALS42_ROWSTEP") != nullptr ? (Real)atof( getenv("GENERALS42_ROWSTEP") ) : 4.0f;
		const Real minMove = s_rowStep > 0.0f ? 0.75f * u.w : 3.0f * u.w;
		if (s_rowStep > 0.0f && (Real)fabs( dest - u.cc.t ) > s_rowStep * u.w)
			dest = u.cc.t + sgn * s_rowStep * u.w;
		Real moveTime = (Real)fabs( dest - u.cc.t ) / (u.vmax > 0.01f ? u.vmax : 0.01f) + 2.0f * (Real)LOGICFRAMES_PER_SECOND;
		// Only a unit on the side of the block that faces its place sets off: no body abreast of
		// it within three lanes that way. Its way is open, so it arrives; the unit behind it is
		// then on that side and follows, and the block empties from that side inward. Such a unit
		// waits two seconds, not the time of the trip. (Any held unit of the block setting off
		// drove through the units between it and its place, and most gave the move up on the way.
		// GENERALS42_CHANOFF=rowflank: any held unit, after the time the trip takes.)
		static const Bool s_noRowFlank = channelRuleOff( "rowflank" );
		Bool flank = true;
		if (!s_noRowFlank)
		{
			for (size_t i = 0; i < u.nbs.size() && flank; ++i)
			{
				const ChannelNeighbour &n = u.nbs[i];
				if ((Real)fabs( n.gap + n.along ) >= n.along + 0.25f * u.d) continue;
				const Real toward = n.off * sgn;
				if (toward > 0.0f && toward < 3.0f * u.w + n.across) flank = false;
			}
			moveTime = 2.0f * (Real)LOGICFRAMES_PER_SECOND;
		}
		std::map<ObjectID, UnstickState>::const_iterator us = s_unstick.find( u.myID );
		// (the clock of this order only: an entry made on an earlier order is replaced further down, after this)
		const UnsignedInt nowR = TheGameLogic->getFrame();
		const Bool mine = us != s_unstick.end() && us->second.chan == u.ai->getChannelID() && us->second.frameRef <= nowR;
		const UnsignedInt since = mine ? us->second.frameRef : nowR;
		if (!(heldByFollow && u.atRest)) moveTime = 6.0f * (Real)LOGICFRAMES_PER_SECOND;
		// The move takes the unit no further along the route, and for its duration the line it
		// leaves may move on without it. It is worth making only out of a wait that lasts longer
		// than the move, and the one sign of that is a wait that has already lasted as long:
		// a unit sets off after it has waited the time the move will take.
		// (GENERALS42_CHANOFF=rowtrip: after the fixed time, however far the place.)
		static const Bool s_rowTrip = !channelRuleOff( "rowtrip" );
		if (s_rowTrip)
		{
			const Real trip = (Real)fabs( dest - u.cc.t ) / (u.vmax > 0.01f ? u.vmax : 0.01f);
			if (trip > moveTime) moveTime = trip;
		}
		if (flank && (Real)(nowR - since) >= moveTime)
		{
			while ((Real)fabs( dest - u.cc.t ) > minMove && placeTaken( u.nbs, dest - u.cc.t, 0.25f * u.d ))
				dest -= sgn * u.w;
			if ((Real)fabs( dest - u.cc.t ) > minMove)
			{
				Coord3D cand; PathfindLayerEnum cl;
				u.ch.pointAt( u.cc.s, dest, &cand, &cl );
				if (cl == LAYER_GROUND && wideLineClear( u.ch, u.pos, cand, cl, 0.5f * u.d ))
				{
					have = true; spot = cand;
					u.ai->setChannelBypass( TRUE, cand.x, cand.y, u.cc.s );
					u.ai->setChannelSideMove( TRUE );
					u.ai->setChannelStopped( 0 );   // the two seconds at a stand count from here
					u.ai->setChannelTarget( worldToFrac( dest, u.left, u.right ) );
					{
						std::map<ObjectID, UnstickState>::iterator hs = s_unstick.find( u.myID );
						if (hs != s_unstick.end())
						{
							hs->second.holdId = INVALID_ID;
							const Object *ho = (u.governing != nullptr && u.governing->member) ? TheGameLogic->findObjectByID( u.governing->id ) : nullptr;
							if (ho != nullptr && ho->getAI() != nullptr)
							{
								hs->second.holdId = u.governing->id;
								hs->second.holdS = ho->getAI()->getChannelS();
							}
						}
					}
#ifdef SAGE_TEST_HOOKS
					// GENERALS42_CHANLOG: [ROWMIDDLE] a unit of a waiting row sets off sideways to its place
					if (channelLogOn())
						fprintf(stderr, "[ROWMIDDLE] f%d id=%d s=%.0f t=%.0f to t=%.0f row=%d before=%d band=(%.0f,%.0f)\n", TheGameLogic->getFrame(), (Int)u.obj->getID(), u.cc.s, u.cc.t, dest, m, before, u.left, u.right);
#endif
				}
			}
		}
	}
}

// Decides whether the unit drives a straight line to a place of its own instead of along its
// lane: past an obstacle on its own side of the band, sideways to a place in a waiting row, or
// back to a channel it is cut off from. Ends such a drive where its place is reached or lost.
void joinFromOutside( ChannelTick &u )
{
	// held at a stand by a unit ahead that steers to the place this unit steers to
	const Bool heldByFollow = u.vsrc == 7 && u.vcmd < 0.05f;
	// GENERALS42_JOINDIRECT (default 1, 0 = off): a unit cut off from its channel drives to it as a member.
	// No point ahead on the channel can be reached in a straight line (the unit stands beside or
	// behind an obstacle, outside the band). The rule further down gives it an ordinary path to a
	// point on the channel, and on that path it is no member: it answers the pathfinder's own
	// blocking rules (it backs up to give way) and nothing keeps it out of the units it crosses.
	// Here it looks along the band's edge on its own side, from six lengths ahead back to two
	// behind, for the furthest point it CAN reach in a straight line, and drives that line under
	// the clear-road rule. Where there is none it is walled off and takes the path as before.
	u.directJoin = false;
	u.joinLayer = LAYER_GROUND;
	u.joinSpot.x = u.joinSpot.y = u.joinSpot.z = 0.0f;
	{
		static const Bool s_joinDirect = channelSwitch( "GENERALS42_JOINDIRECT", 1.0f ) != 0.0f;
		if (s_joinDirect && !u.directPark)
		{
			// The other side of an island. The band is what can be reached from the route without
			// crossing an obstacle, so an obstacle standing IN the ground the army covers (a
			// building the army stands round) leaves the band on one side of it only, and every
			// unit on the other side is steered across to squeeze past on the band's side. A unit
			// outside the band by more than a lane looks ahead along the route, up to
			// GENERALS42_BYPASS lengths (default 30), for the nearest place where the band has
			// opened again by two lanes beyond its narrowest and that the unit can reach in a
			// straight line over ground it can enter: the obstacle ends there. The unit keeps that
			// place and drives to it past the obstacle on its own side, under the clear-road rule,
			// until it is within two lengths of it; there it is in the band again. Where the band
			// does not open again, or no line is clear, the ground beyond the band is a wall and
			// the unit comes in as before.
			static const Int s_bypass = getenv("GENERALS42_BYPASS") ? atoi( getenv("GENERALS42_BYPASS") ) : 30;
			if (s_bypass > 0)
			{
				Coord3D spot;
				spot.x = spot.y = spot.z = 0.0f;
				Bool have = u.ai->getChannelBypass( &spot );
				Bool countedPast = false;
				if (have && u.ai->getChannelSideMove())
				{
					// A sideways move to a place in the row (see below) ends at the place. It is given up
					// where a body has taken the place or another unit is driving to it, where the unit
					// has stood for two seconds on the way (the row ahead of it has closed up as far as
					// the bodies allow), and where the ground closes the line.
					const Bool taken = placeTaken( u.nbs, -u.here->dir.y * (spot.x - u.pos.x) + u.here->dir.x * (spot.y - u.pos.y), 0.25f * u.d );
					const Bool stands = u.restFrames > 2 * LOGICFRAMES_PER_SECOND;
					// It is given up as well where the unit it stood behind has driven on a length and is
					// at more than half speed: the wait the move was made out of is over, and every frame
					// more of the move is ground lost to the line it left.
					// (GENERALS42_CHANOFF=rowmoved: the move is finished whatever the line does.)
					static const Bool s_rowMoved = !channelRuleOff( "rowmoved" );
					Bool moved = false;
					std::map<ObjectID, UnstickState>::iterator us = s_unstick.find( u.myID );
					if (s_rowMoved && us != s_unstick.end() && us->second.holdId != INVALID_ID)
					{
						const Object *ho = TheGameLogic->findObjectByID( us->second.holdId );
						const AIUpdateInterface *hai = ho != nullptr ? ho->getAI() : nullptr;
						if (hai != nullptr && hai->getAIStateType() == AI_CHANNEL_MOVE && hai->getChannelID() == u.ai->getChannelID())
							moved = hai->getChannelS() - us->second.holdS >= u.d && hai->getChannelVcmd() > 0.5f * u.vmax;
					}
					if (taken || stands || moved)
					{
						// (given up: the unit's standstill clock starts again, so it waits as long before the next)
						if (us != s_unstick.end())
							us->second.frameRef = TheGameLogic->getFrame();
					}
					if (u.havePoint || taken || stands || moved || sqr( spot.x - u.pos.x ) + sqr( spot.y - u.pos.y ) < sqr( 0.5f * u.d ) || !u.ch.lineClear( u.pos, spot, LAYER_GROUND ))
					{
#ifdef SAGE_TEST_HOOKS
						// GENERALS42_CHANLOG: [ROWEND] a sideways move to a place in the row ends, and why
						if (channelLogOn())
							fprintf(stderr, "[ROWEND] f%d id=%d why=%s rest=%u left=%.0f\n", TheGameLogic->getFrame(), (Int)u.obj->getID(),
								u.havePoint ? "point" : taken ? "taken" : stands ? "stands" : moved ? "moved" : !u.ch.lineClear( u.pos, spot, LAYER_GROUND ) ? "line" : "arrived",
								u.restFrames, (Real)sqrt( sqr( spot.x - u.pos.x ) + sqr( spot.y - u.pos.y ) ));
#endif
						u.ai->setChannelBypass( FALSE );
						have = false;
					}
				}
				else
				if (have && (u.havePoint || sqr( spot.x - u.pos.x ) + sqr( spot.y - u.pos.y ) < sqr( 2.0f * u.d ) || !u.ch.lineClear( u.pos, spot, LAYER_GROUND )))
				{
					// At its place the unit is counted where the place lies on the route. The search
					// that follows a unit from frame to frame looks a fixed distance ahead of where
					// the unit was counted last, and takes the nearer of two stretches. Past an
					// obstacle inside a turn of the route the place lies on the stretch after the
					// turn, as far from the unit as the stretch before it or further along than the
					// search looks: left to it, the unit stays counted before the turn, outside the
					// band there, and is sent to the same place again every frame. So the unit is
					// looked for round the place, and where it is inside the band there and outside
					// it where it was counted, it is counted there from the next frame on. (For
					// this frame it is still described from the old place, so it keeps the straight
					// drive to its place.)
					// (GENERALS42_CHANOFF=bypasscount: counted as before.)
					static const Bool s_bypassCount = !channelRuleOff( "bypasscount" );
					if (s_bypassCount && !u.havePoint && sqr( spot.x - u.pos.x ) + sqr( spot.y - u.pos.y ) < sqr( 2.0f * u.d )
						&& (u.cc.t > u.wallLeft - u.myHalfWid + u.w || u.cc.t < -(u.wallRight - u.myHalfWid) - u.w))
					{
						Int hint = u.ch.indexAt( u.ai->getChannelBypassS() ) - 6;      // the search covers one sample behind its hint and twelve ahead
						if (hint < 0) hint = 0;
						const ChannelCoord at = u.ch.project( u.pos, hint );
						Real al, ar;
						u.ch.widthAt( at.s, &al, &ar );
						if (at.index > u.cc.index && at.t <= al - u.myHalfWid + u.w && at.t >= -(ar - u.myHalfWid) - u.w)
						{
							u.ai->setChannelIndex( at.index );
							countedPast = true;
#ifdef SAGE_TEST_HOOKS
							// GENERALS42_CHANLOG: [BYPASSAT] a unit at the end of its way past an obstacle is counted further along the route
							if (channelLogOn())
								fprintf(stderr, "[BYPASSAT] f%d id=%d s=%.0f t=%.0f counted at s=%.0f t=%.0f\n", TheGameLogic->getFrame(), (Int)u.obj->getID(), u.cc.s, u.cc.t, at.s, at.t);
#endif
						}
					}
					u.ai->setChannelBypass( FALSE );
					have = countedPast;
				}
				// (outside the band the terrain leaves: beside another order's ground the unit is in the band and steers over)
				const Bool outsideL = u.cc.t > u.wallLeft - u.myHalfWid + u.w, outsideR = u.cc.t < -(u.wallRight - u.myHalfWid) - u.w;
				if (!have && !u.havePoint && !u.nearArrival && (outsideL || outsideR))
				{
					Real narrow = outsideL ? u.wallLeft : u.wallRight;
					for (Int k = 2; k <= s_bypass && !have; ++k)
					{
						const Real sj = u.cc.s + (Real)k * u.d;
						if (sj > u.ch.length()) break;
						Real jl2, jr2;
						u.ch.widthAt( sj, &jl2, &jr2 );
						const Real side = outsideL ? jl2 : jr2;
						if (side < narrow) narrow = side;
						if (side < narrow + 2.0f * u.w) continue;                      // not past the narrowest yet
						if ((outsideL ? u.cc.t : -u.cc.t) <= narrow - u.myHalfWid) break;   // the narrowest takes my lane: nothing to go round
						Real tj = u.cc.t;
						if (tj > jl2 - u.myHalfWid) tj = jl2 - u.myHalfWid;
						if (tj < -(jr2 - u.myHalfWid)) tj = -(jr2 - u.myHalfWid);
						Coord3D cand; PathfindLayerEnum cl;
						u.ch.pointAt( sj, tj, &cand, &cl );
						if (cl != LAYER_GROUND || !wideLineClear( u.ch, u.pos, cand, cl, 0.5f * u.d )) continue;   // with half a length to spare: a line that only just passes is lost again a frame later
						have = true; spot = cand;
						u.ai->setChannelBypass( TRUE, cand.x, cand.y, sj );
#ifdef SAGE_TEST_HOOKS
						// GENERALS42_CHANLOG: [BYPASS] a unit outside the band sets off past an obstacle on its own side
						if (channelLogOn())
							fprintf(stderr, "[BYPASS] f%d id=%d s=%.0f t=%.0f band=(%.0f,%.0f) to s=%.0f t=%.0f (%.0f,%.0f)\n", TheGameLogic->getFrame(), (Int)u.obj->getID(), u.cc.s, u.cc.t, u.left, u.right, sj, tj, cand.x, cand.y);
#endif
					}
				}
				moveSidewaysInRow( u, heldByFollow, spot, have );
				if (have)
				{
					u.directJoin = true; u.joinSpot = spot; u.joinLayer = LAYER_GROUND;
					u.joinSpot.z = TheTerrainLogic->getLayerHeight( spot.x, spot.y, LAYER_GROUND );
				}
			// (the way past an island comes first: a unit beside one is cut off from the near
			// channel as well, and the rule below would bring it in sideways)
			Coord3D near1; PathfindLayerEnum nl;
			u.ch.pointAt( u.cc.s + u.d, u.target, &near1, &nl );
			if (!u.directJoin && !u.ch.lineClear( u.pos, near1, nl ) && !u.ch.lineClear( u.pos, u.ch.sample( u.ch.indexAt( u.cc.s + u.d ) ).center, nl ))
			{
				for (Int k = 6; k >= -2 && !u.directJoin; --k)
				{
					const Real sj = u.cc.s + (Real)k * u.d;
					if (sj < 0.0f || sj > u.ch.length()) continue;
					Real jl2, jr2;
					u.ch.widthAt( sj, &jl2, &jr2 );
					Real tj = u.cc.t;
					if (tj > jl2 - u.myHalfWid) tj = jl2 - u.myHalfWid;
					if (tj < -(jr2 - u.myHalfWid)) tj = -(jr2 - u.myHalfWid);
					// ... and where the line to the band's edge is closed (the unit stands before the
					// face of the obstacle that narrows the band, and every line along the edge
					// grazes its corner), the next lanes inward at the same distance, up to four:
					// a place ahead and further in is driven to forward; without it the only place
					// found was the one behind the unit, and it turned round on the spot.
					for (Int lane = 0; lane <= 4 && !u.directJoin; ++lane)
					{
						Real tl = tj;
						if (lane > 0)
						{
							if ((Real)fabs( tj ) <= (Real)lane * u.w) break;      // not across the centre
							tl = tj > 0.0f ? tj - (Real)lane * u.w : tj + (Real)lane * u.w;
						}
						Coord3D cand; PathfindLayerEnum cl;
						u.ch.pointAt( sj, tl, &cand, &cl );
						if (sqr( cand.x - u.pos.x ) + sqr( cand.y - u.pos.y ) < sqr( 0.5f * u.d )) continue;
						if (!u.ch.lineClear( u.pos, cand, cl )) continue;
						u.directJoin = true; u.joinSpot = cand; u.joinLayer = cl;
					}
				}
			}
			}
		}
	}
}

// Sets the speed of a straight drive, drops a wait for a unit that stands behind this one, and
// slows the unit for the body in front of its own nose.
void keepRoadClear( ChannelTick &u )
{
	// GENERALS42_NOPUSH (default 1, 0 = off): clear road ahead of the nose. Every rule above measures along
	// the ROUTE and asks about bodies in the unit's file; a unit steering across the route, or
	// one whose way to its place runs past bodies that are in no file of its own, is commanded
	// into them, and the separation pass moves the two apart again every frame for as long as
	// the command stands: that is the pushing. Here the question is asked in the unit's own
	// frame: a body in front of its nose, within the width its own body sweeps, governs its
	// speed by the following law on the clear distance between them, whatever lane or state
	// that body is in. A body beside or behind does not.
	// A parked member of the unit's own order is not answered on the march: the units still
	// arriving pack in round the parked ones, and held clear of them the last of the army ends
	// outside the destination. On the straight way to its own stop point the unit answers every
	// body, parked or not, and nothing else: the files do not describe that drive.
	{
		static const Bool s_noPush = channelSwitch( "GENERALS42_NOPUSH", 1.0f ) != 0.0f;
		if (u.directPark)
		{
			u.vcmd = hardHeadway( 0.0f, u.toPoint, u.gapMin, u.braking );
			if (u.vcmd > u.vmax) u.vcmd = u.vmax;
			u.vsrc = 6;
			u.governing = nullptr;
		}
		if (u.directJoin)
		{
			// the files do not describe this drive either: its own top speed, and the road ahead
			u.vcmd = u.vmax;
			u.vsrc = 6;
			u.governing = nullptr;
		}
		// Who waits for whom is settled by the ground, not by an order: where this unit stands
		// in front of the nose of the unit it has been told to wait for, and that unit is at
		// rest, that unit cannot move before this one does (this same rule holds it). Any
		// order that makes this unit wait for it — which of two is further along the route,
		// which is nearer its lane — would hold both for good. So that wait is dropped here,
		// and the unit answers only what is in front of its own nose.
		if (s_noPush && u.governing != nullptr && u.governing->member && u.governing->v < 0.05f && u.vcmd < 0.5f * u.vmax)
		{
			const Object *go = TheGameLogic->findObjectByID( u.governing->id );
			const Coord3D *hd = u.obj->getUnitDirectionVector2D();
			if (go != nullptr)
			{
				const Coord3D *gd = go->getUnitDirectionVector2D();
				const Real rx = u.pos.x - go->getPosition()->x, ry = u.pos.y - go->getPosition()->y;
				const Real gAhead = rx * gd->x + ry * gd->y, gSide = -rx * gd->y + ry * gd->x;
				const Real mx = -rx * hd->x - ry * hd->y, my = rx * hd->y - ry * hd->x;   // it, in my own frame
				const Bool iBlockIt = gAhead > 0.0f && (Real)fabs( gSide ) < u.governing->across && gAhead - u.governing->along <= 3.0f * u.d;
				const Bool itBlocksMe = mx > 0.0f && (Real)fabs( my ) < u.governing->across;
				if (iBlockIt && !itBlocksMe)
				{
					u.vcmd = u.vmax;
					u.vsrc = 10;
					u.governing = nullptr;
				}
			}
		}
		if ((s_noPush || u.directPark || u.directJoin) && u.vcmd > 0.0f)
		{
			const Coord3D *hd = u.obj->getUnitDirectionVector2D();
			const Real cf = hd->x * u.here->dir.x + hd->y * u.here->dir.y;        // my facing in the route's frame
			const Real sf = -hd->x * u.here->dir.y + hd->y * u.here->dir.x;
			// A unit facing more than 45 degrees away from the way it is about to drive does not
			// advance: the locomotor gives it no forward speed until it has turned. What stands in
			// front of its nose now is not in its way, and a unit stopped for it would never turn
			// (two units facing each other's sides would each wait for the other for good).
			Real wx = u.lookahead, wy = u.target - u.cc.t;                         // the way it is about to drive, route frame
			if (u.directPark || u.directJoin)
			{
				const Coord3D &to = u.directPark ? u.directSpot : u.joinSpot;
				const Real ddx = to.x - u.pos.x, ddy = to.y - u.pos.y;
				wx = ddx * u.here->dir.x + ddy * u.here->dir.y;
				wy = -ddx * u.here->dir.y + ddy * u.here->dir.x;
			}
			const Real wl = (Real)sqrt( wx * wx + wy * wy );
			const Bool pivoting = wl > 1.0f && (cf * wx + sf * wy) < 0.7071f * wl;
			Real cap = u.vcmd;
			const ChannelNeighbour *front = nullptr;
			for (size_t i = 0; i < u.nbs.size() && !pivoting; ++i)
			{
				const ChannelNeighbour &n = u.nbs[i];
				if (n.parkedMember && !u.directPark) continue;
				const Real rx = n.gap + n.along, ry = n.off;                   // its centre from mine, route frame
				const Real ahead = rx * cf + ry * sf;                        // ... and in my own frame
				const Real side = -rx * sf + ry * cf;
				if (ahead <= 0.0f || (Real)fabs( side ) >= n.across) continue;
				const Real clear = ahead - n.along;
				if (clear > 3.0f * u.d) continue;
				Real vn = n.v * cf;                                          // its speed along my facing
				if (vn < 0.0f) vn = 0.0f;
				// A settled member whose centre lies beyond this unit's own stop is in its place of the
				// layout, and the unit's place is short of it by the layout's pitch: the unit closes up
				// to it and no nearer, without the following gap that would leave it short of its place.
				const Real standGap = (u.directPark && n.parkedMember && ahead > u.toPoint) ? 0.25f * u.gapMin : u.gapMin;
				const Real v = n.parkedMember ? hardHeadway( vn, clear, standGap, u.braking ) : headwaySpeed( vn, clear, standGap, u.braking, u.tBrake );
				if (v < cap) { cap = v; front = &n; }
			}
			if (cap < 0.0f) cap = 0.0f;
			if (cap < u.vcmd)
			{
				u.vcmd = cap; u.vsrc = 9;
				if (front != nullptr)
					u.governing = front;
			}
		}
	}
}
// The ground of an order that has the way is a stopped body where this unit's own file runs into
// it: the unit stops one standstill gap before it. Where the ground leaves room on the unit's
// side, the band's limits steer the unit over while it drives up, its file comes clear and it
// does not stop; where it cannot get beside the ground in the distance it has, it waits there
// until the other order's last member has gone by.
// A unit that stands on the ground drives off it to its side, and stops before a stretch where
// that side has no room. One that stands where its side has no room already drives on: its only
// way off the ground is forward.
// The unit's file at stretch k of the route: its own offset, brought in by the walls where the
// band is narrower there than at the unit.
static Real fileAtStretch( const ChannelTick &u, Int k, Int k0 )
{
	Real tk = u.cc.t;
	if (k != k0)
	{
		Real l, r;
		u.ch.widthAt( ((Real)k + 0.5f) * (Real)AI::MoveChannel::CLAIM_STRETCH, &l, &r );
		if (tk > l - u.myHalfWid) tk = l - u.myHalfWid;
		if (tk < -(r - u.myHalfWid)) tk = -(r - u.myHalfWid);
	}
	return tk;
}

void holdBeforeGround( ChannelTick &u )
{
	const AI::MoveChannel *mc = u.mc;
	if (u.groundSide == 0 || mc == nullptr || !u.groundAcross)
	{
		// (A new order knows the ground on its route only once its members have reported where
		// they are. Until then a unit keeps what it decided under its last order: one that was
		// stopped before the ground is still stopped before it when the ground is known again.
		// GENERALS42_CHANOFF=keepheld: the decision is dropped with the old order.)
		static const Bool s_drop = channelRuleOff( "keepheld" );
		if (s_drop || mc == nullptr || mc->groundKnown)
		{
			u.ai->setChannelHeldBeforeGround( false );
			u.ai->setChannelCrossingGround( false );
		}
		else if (u.ai->getChannelHeldBeforeGround())
		{
			// ... and stays where it stands meanwhile
			if (u.vcmd > 0.0f) { u.vcmd = 0.0f; u.vsrc = 11; u.heldByOrder = true; u.heldByPassing = true; u.mc->heldFrame = TheGameLogic->getFrame(); }
			return;
		}
	}
	if (u.groundSide == 0 || mc == nullptr) return;
	const Real stretch = (Real)AI::MoveChannel::CLAIM_STRETCH;
	const Int n = (Int)mc->groundLo.size();
	const Int k0 = (Int)((u.cc.s > 0.0f ? u.cc.s : 0.0f) / stretch);
	const Real reach = u.cc.s + 3.0f * u.lookahead + u.d;
	// Ground across the route. The unit stops before the first stretch where the ground is in its
	// file, and stays stopped while it is, also when the ground's edge comes over it. Where its
	// file is free all the way over, it starts to cross only if it is over before the ground
	// reaches its file: the way to the far side, against the distance the owner's members have to
	// its file, at the part of their travel that goes across this route. Once it has started it
	// drives to the far side whatever closes ahead of it: forward is its way off.
	if (u.groundAcross)
	{
		const Bool held = u.ai->getChannelHeldBeforeGround();
		const Bool in0 = mc->groundWay[k0] != 0;   // on the owner's way
		// (the decision to start is kept from the frame it is made, before the unit is on the first
		// stretch of the ground, to the frame the ground is behind it)
		Bool crossing = u.ai->getChannelCrossingGround() && in0 && !held;
		// (a unit on the ground or in a free interval of it that was not stopped before it is crossing)
		if (in0 && !held && mc->groundHi[k0] >= mc->groundLo[k0] && !(u.cc.t + u.myHalfWid < mc->groundLo[k0] || u.cc.t - u.myHalfWid > mc->groundHi[k0]))
			crossing = true;
		if (crossing)
		{
			u.ai->setChannelCrossingGround( true );
			return;
		}
		// The way of the owner, stretch by stretch in the unit's file. The unit crosses it only if
		// it is over before the owner's ground reaches any part of its path: for every stretch of
		// the way in its file, the distance it drives until it has left that stretch, against the
		// distance the owner's members drive until the front of their ground reaches it there, each
		// at its top speed (GENERALS42_CHANOFF=wayspeed: both taken as equal). A piece of ground with lateral room g to the unit's file at stretch j has
		// g times the across part of the owner's travel to go to that file there, and along the
		// file the along part of its travel brings it nearer (it comes towards the unit) or takes
		// it away. Otherwise the unit stops before the first stretch where the way is in its file,
		// or where it stands if it is on the way already.
		// GENERALS42_CHANOFF=waytest: the test at a right angle only, by stretches, not by files.
		static const Bool s_oldTest = channelRuleOff( "waytest" );
		if (!s_oldTest)
		{
			const Real margin = u.myHalfWid + 0.5f * u.w;
			Int k1 = -1, k2 = -1;
			Bool groundInFile = false;
			for (Int k = k0; k < n && ((Real)k * stretch < reach || k1 >= 0); ++k)
			{
				const Real tk = fileAtStretch( u, k, k0 );
				const Bool wayIn = mc->groundWay[k] && !(tk + margin < mc->wayLo[k] || tk - margin > mc->wayHi[k]);
				if (!wayIn)
				{
					if (k1 >= 0) break;
					continue;
				}
				if (k1 < 0) k1 = k;
				k2 = k;
				if (mc->groundHi[k] >= mc->groundLo[k] && !(tk + margin < mc->groundLo[k] || tk - margin > mc->groundHi[k]) && !inHoleOfGround( u, k, tk ))
					groundInFile = true;
			}
			if (k1 < 0)
			{
				u.ai->setChannelHeldBeforeGround( false );
				u.ai->setChannelCrossingGround( false );
				return;
			}
			Bool go = !groundInFile;
			if (go)
			{
				const Int span = (Int)((reach - u.cc.s) / stretch) + 1;
				const Int j0 = k0 - span > 0 ? k0 - span : 0;
				const Int j1 = k2 + span < n - 1 ? k2 + span : n - 1;
				for (Int j = j0; j <= j1 && go; ++j)
				{
					if (mc->groundHi[j] < mc->groundLo[j]) continue;
					const Real tj = fileAtStretch( u, j, k0 );
					const Real flow = mc->groundFlow[j], along = mc->groundAlong[j];
					const Bool beside = tj + margin < mc->groundLo[j] || tj - margin > mc->groundHi[j];
					// (the ground on the side the owner's members come from; ground whose members have left the file's side does not come back)
					Real g = -1.0f;
					if (flow > 0.0f)
					{
						if (!beside) g = tj - u.myHalfWid - mc->holeLo[j];
						else if (tj > mc->groundHi[j]) g = tj - u.myHalfWid - mc->groundHi[j];
					}
					else
					{
						if (!beside) g = mc->holeHi[j] - (tj + u.myHalfWid);
						else if (tj < mc->groundLo[j]) g = mc->groundLo[j] - (tj + u.myHalfWid);
					}
					if (g < 0.0f) continue;
					// (how far the owner drives while the unit drives one length)
					static const Bool s_equalSpeed = channelRuleOff( "wayspeed" );
					const Real pace = (!s_equalSpeed && mc->waySpeed[j] > 0.0f && u.vmax > 0.01f) ? mc->waySpeed[j] / u.vmax : 1.0f;
					for (Int k = k1; k <= k2 && go; ++k)
					{
						// (the nearest pair of points of the two stretches, as the owner travels)
						const Real ds = along < 0.0f ? (Real)(k + 1 - j) * stretch : (Real)(k - j - 1) * stretch;
						const Real have = ds * along + g * (Real)fabs( flow );
						if (have < -2.0f * stretch) continue;   // the front of this ground has passed that stretch of the file
						const Real need = (Real)(k + 1) * stretch + u.myHalfLen - u.cc.s;
						if (need * pace > have) go = false;
					}
				}
			}
			if (go)
			{
				u.ai->setChannelHeldBeforeGround( false );
				u.ai->setChannelCrossingGround( true );
				return;
			}
			const Real gap = (Real)k1 * stretch - u.cc.s - u.myHalfLen;
			Real v = hardHeadway( 0.0f, gap, u.gapMin, u.braking );
			if (v < 0.0f) v = 0.0f;
			if (v < u.vcmd) { u.vcmd = v; u.vsrc = 11; u.heldByOrder = true; u.heldByPassing = true; u.mc->heldFrame = TheGameLogic->getFrame(); }
			u.ai->setChannelHeldBeforeGround( true );
			u.ai->setChannelCrossingGround( false );
			return;
		}
		if (in0 || held)
			u.ai->setChannelCrossingGround( false );
		Int first = -1;      // the first stretch with ground ahead of the unit
		Real room = 1.0e9f;  // how far the owner's members have to the unit's file, over the stretches up to the far side
		Real across = 0.0f;  // the part of their travel that goes across this route
		for (Int k = k0; k < n && ((Real)k * stretch < reach || first >= 0); ++k)
		{
			if (mc->groundHi[k] < mc->groundLo[k] && mc->groundWay[k])
			{
				// the owner's way with no ground on it now
				if (first < 0) first = k;
				continue;
			}
			if (mc->groundHi[k] < mc->groundLo[k])
			{
				if (first >= 0)
				{
					// the file is free to the far side at stretch k
					const Real way = (Real)k * stretch - u.cc.s + u.myHalfLen;
					// (a unit that stands on the first stretch of the way decides like one before
					// it; GENERALS42_CHANOFF=onwaytest: it starts whenever its file is free)
					static const Bool s_onWayGoes = channelRuleOff( "onwaytest" );
					if ((s_onWayGoes && in0) || way * across <= room)
					{
						u.ai->setChannelHeldBeforeGround( false );
						if (!in0 || !s_onWayGoes) u.ai->setChannelCrossingGround( true );
						return;
					}
					u.ai->setChannelCrossingGround( false );
					const Real gap = (Real)first * stretch - u.cc.s - u.myHalfLen;
					Real v = hardHeadway( 0.0f, gap, u.gapMin, u.braking );
					if (v < 0.0f) v = 0.0f;
					if (v < u.vcmd) { u.vcmd = v; u.vsrc = 11; u.heldByOrder = true; u.heldByPassing = true; u.mc->heldFrame = TheGameLogic->getFrame(); }
					u.ai->setChannelHeldBeforeGround( true );
					return;
				}
				continue;
			}
			if (first < 0) first = k;
			Real tk = u.cc.t;
			if (k != k0)
			{
				Real l, r;
				u.ch.widthAt( ((Real)k + 0.5f) * stretch, &l, &r );
				if (tk > l - u.myHalfWid) tk = l - u.myHalfWid;
				if (tk < -(r - u.myHalfWid)) tk = -(r - u.myHalfWid);
			}
			// (half a file to spare: a unit stopped beside the ground stands clear of the file of the owner's outermost member)
			const Bool beside = tk + u.myHalfWid + 0.5f * u.w < mc->groundLo[k] || tk - u.myHalfWid - 0.5f * u.w > mc->groundHi[k];
			if (!beside && !inHoleOfGround( u, k, tk ))
			{
				const Real gap = (Real)k * stretch - u.cc.s - u.myHalfLen;
				Real v = hardHeadway( 0.0f, gap, u.gapMin, u.braking );
				if (v < 0.0f) v = 0.0f;
				if (v < u.vcmd) { u.vcmd = v; u.vsrc = 11; u.heldByOrder = true; u.heldByPassing = true; u.mc->heldFrame = TheGameLogic->getFrame(); }
				u.ai->setChannelHeldBeforeGround( true );
				u.ai->setChannelCrossingGround( false );
				return;
			}
			// the ground on the side the owner's members come from
			const Real flow = mc->groundFlow[k];
			if ((Real)fabs( flow ) > across) across = (Real)fabs( flow );
			Real g = 1.0e9f;
			if (flow > 0.0f)
			{
				if (!beside) g = tk - u.myHalfWid - mc->holeLo[k];
				else if (tk > mc->groundHi[k]) g = tk - u.myHalfWid - mc->groundHi[k];
			}
			else
			{
				if (!beside) g = mc->holeHi[k] - (tk + u.myHalfWid);
				else if (tk < mc->groundLo[k]) g = mc->groundLo[k] - (tk + u.myHalfWid);
			}
			if (g < room) room = g;
		}
		u.ai->setChannelHeldBeforeGround( false );
		u.ai->setChannelCrossingGround( false );
		return;
	}
	Bool onGround = false;
	Bool forward = u.groundForward;
	for (Int k = k0; k < n && (Real)k * stretch < reach; ++k)
	{
		if (mc->groundHi[k] < mc->groundLo[k]) continue;
		// (its file there: where the band is narrower than here, the walls bring the unit in)
		Real tk = u.cc.t;
		if (k != k0)
		{
			Real l, r;
			u.ch.widthAt( ((Real)k + 0.5f) * stretch, &l, &r );
			if (tk > l - u.myHalfWid) tk = l - u.myHalfWid;
			if (tk < -(r - u.myHalfWid)) tk = -(r - u.myHalfWid);
		}
		const Bool inFile = !(tk + u.myHalfWid < mc->groundLo[k] || tk - u.myHalfWid > mc->groundHi[k]) && !inHoleOfGround( u, k, tk );
		// (a unit whose way off the ground is forward drives on to where the ground ends in its
		// file; ground further on is ground like any)
		if (forward)
		{
			if (inFile) continue;
			forward = false;
			continue;
		}
		const Bool room = roomBesideGround( u, k, u.groundSide );
		if (k == k0)
		{
			if (inFile && !room) return;
			onGround = inFile;
			continue;
		}
		if (onGround ? room : !inFile) continue;
		const Real gap = (Real)k * stretch - u.cc.s - u.myHalfLen;
		Real v = hardHeadway( 0.0f, gap, u.gapMin, u.braking );
		if (v < 0.0f) v = 0.0f;
		if (v < u.vcmd) { u.vcmd = v; u.vsrc = 11; u.heldByOrder = true; }
		return;
	}
}

// Decides whether a standing body that is not of the order is ahead, and caps the speed at the
// speed of such a body that the unit has touched.
void answerContact( ChannelTick &u )
{
	// A body ahead touches mine: I stop for it this frame and follow (separation by stopping,
	// not by force). The flag is set by processCollision during physics and consumed here.
	// ... or, where units keep clear road ahead of the nose, a standing body that is no member of
	// the order and that this unit has stopped short of: the same obstacle as one touched, though
	// the unit never reaches it.
	static const Bool s_noPushOut = channelSwitch( "GENERALS42_NOPUSH", 1.0f ) != 0.0f;
	u.outsiderAhead = u.ai->getChannelContactOutsider()
		|| (s_noPushOut && u.vcmd < 0.05f && u.governing != nullptr && !u.governing->member && !u.governing->passing && !u.governing->parkedMember && !u.governing->orderMate && u.governing->v < 0.01f);
	if (u.ai->getChannelContact())
	{
#ifdef SAGE_TEST_HOOKS
		// GENERALS42_CHANLOG: [CBUMP] a contact stop taken while changing file — the bumping at a choke
		static const Bool s_cb = getenv("GENERALS42_CHANLOG") != nullptr;
		if (s_cb && u.changing && u.myPhys != nullptr)
		{
			const Coord3D *vel = u.myPhys->getVelocity();
			const Real lat = -u.here->dir.y * vel->x + u.here->dir.x * vel->y;
			fprintf(stderr, "[CBUMP] f%d id=%d s=%.0f t=%.0f tgt=%.0f lat=%.2f\n", TheGameLogic->getFrame(), (Int)u.obj->getID(), u.cc.s, u.cc.t, u.target, lat);
		}
#endif
		// a touch is a follow, not a halt: cap at the touched body's speed (zero for one at rest)
		{
			// Between two members of the same order this cap is redundant now. It existed to stop
			// bodies merging, and layer 0 (BodySeparation) makes that impossible whatever the
			// speed; what was left of it was a discontinuous jump in the command every time two
			// bodies touched, which the chassis renders as a nod. A touch with an OUTSIDER still
			// caps, because nothing else knows about that body.
			if (u.outsiderAhead)
			{
				const Real cap = u.ai->getChannelContactSpeed();
				if (cap < u.vcmd) { u.vcmd = cap > 0.0f ? cap : 0.0f; u.vsrc = 3; }
			}
		}
		u.ai->setChannelContact( FALSE );
		u.ai->setChannelContactOutsider( FALSE );
	}
}
// Is the unit's order waiting before ground that lies across its route? True for the unit that is
// stopped there itself, and for every member while one of them was stopped there in the last
// `frames` frames: the lines behind the stopped members wait with them. A standstill in that time
// is a wait for the other order to pass, not a block: the rules that take a standing unit off its
// route (round a body, out of the order, through a standstill) all ask here first.
static Bool orderWaits( const ChannelTick &u, Real frames = 30.0f )
{
	if (u.heldByPassing) return true;
	return u.mc != nullptr && u.mc->heldFrame != 0 && (Real)(TheGameLogic->getFrame() - u.mc->heldFrame) <= frames;
}

// A unit at rest behind a stopped body that is not of the order takes an ordinary path round it
// to its own side of the column further on, which ends the update.
Bool goRoundOutsider( ChannelTick &u, StateReturnType &result )
{
	// --- a stopped outsider in my file: an obstacle, not a queue ---
	// The channel knows only its members; a stopped body of any other kind directly ahead will
	// not move for this unit however long it waits. Once the unit has come to rest behind it
	// (its own braking time, so a touch while still slowing does not count) it takes a short
	// ordinary path to its own file two lookaheads ahead — the pathfinder routes it round the
	// body — and resumes the channel move there. Counted as [CHANFALLBACK] reason=outsider.
	static const Bool s_noOutsider = channelRuleOff( "outsider" );
	// (while the order waits, the bodies the unit sees ahead are the other order's members under way)
	if (u.outsiderAhead && u.enclosed && !orderWaits( u ) && !u.ai->getChannelRejoin() && !s_noOutsider)
	{
		Coord3D join;
		PathfindLayerEnum jl;
		// the on-ramp: the first lane outside the column on the unit's own side, approached along the
		// route over the steering diagonal (see the cut-off case below)
		Real jl2, jr2;
		Real sJoin = u.cc.s + 2.0f * u.lookahead;
		u.ch.widthAt( sJoin, &jl2, &jr2 );
		Real tJoin = onRampT( u.nbs, u.cc.t, u.w, u.myHalfWid, jl2, jr2 );
		const Real ramp = (Real)fabs( tJoin - u.cc.t ) / GroupChannel::FUNNEL_SLOPE;
		if (ramp > 2.0f * u.lookahead) sJoin = u.cc.s + ramp;
		u.ch.widthAt( sJoin, &jl2, &jr2 );
		if (tJoin > jl2 - u.myHalfWid) tJoin = jl2 - u.myHalfWid;
		// while another order comes against this one the unit joins on its order's side of the line
		// between the two: joining where it stands on the other side, it would drive down the other
		// order's file
		static const Bool s_noJoinHalf = channelRuleOff( "joinhalf" );
		if (u.against && !s_noJoinHalf)
		{
			if (u.mc->passLeft) { if (tJoin < u.mc->passLine + u.myHalfWid) tJoin = u.mc->passLine + u.myHalfWid; }
			else                { if (tJoin > u.mc->passLine - u.myHalfWid) tJoin = u.mc->passLine - u.myHalfWid; }
		}
		if (tJoin < -(jr2 - u.myHalfWid)) tJoin = -(jr2 - u.myHalfWid);
		u.ch.pointAt( sJoin, tJoin, &join, &jl );
		join.z = TheTerrainLogic->getLayerHeight( join.x, join.y, jl );
#ifdef SAGE_TEST_HOOKS
		if (channelLogOn())
		{
			// (the body: the one that governs the speed, or none when the stop came from a touch)
			const Object *b = u.governing != nullptr ? TheGameLogic->findObjectByID( u.governing->id ) : nullptr;
			const AIUpdateInterface *bai = b != nullptr ? b->getAI() : nullptr;
			fprintf(stderr, "[CHANFALLBACK] f%d id=%d s=%.0f t=%.0f reason=outsider join=(%.0f,%.0f) body=%d bodyorder=%d bodystate=%d bodyidle=%d touched=%d\n", TheGameLogic->getFrame(), (Int)u.obj->getID(), u.cc.s, u.cc.t, join.x, join.y,
				b ? (Int)b->getID() : 0, bai ? (Int)bai->getChannelID() : -1, bai ? (Int)bai->getAIStateType() : -1, bai ? (Int)bai->isIdle() : -1, (Int)u.ai->getChannelContactOutsider());
		}
#endif
		u.ai->friend_channelOwnMove( &join, CMD_FROM_AI, TRUE );
		result = STATE_CONTINUE;
		return true;
	}

	return false;
}

// Decides whether the unit is inside the area in which a blocked unit may park: the disc of the
// layout and the tail behind it.
void measureAcceptedArea( ChannelTick &u )
{
	// --- the accepted area: the disc, plus a bounded tail behind it ---
	const Real discR = GroupChannel::footprintRadiusFor( u.pitchHere, u.mc->members ) + u.pitchHere;
	u.distClick = (Real)sqrt( sqr( u.pos.x - u.mc->goal.x ) + sqr( u.pos.y - u.mc->goal.y ) );
	// Beyond the disc a TAIL is accepted: the members not yet parked need a depth behind the
	// disc of their own lengths at the local width, and a unit at rest against a parked member
	// within disc + that depth is the army's tail, not a queue away from it. The allowance
	// shrinks as the tail parks, so it cannot grow a wall back along the route.
	// GENERALS42_NOTAIL=1 reverts to the disc alone.
	static const Bool s_noTail = getenv("GENERALS42_NOTAIL") != nullptr;
	Real tailDepth = 0.0f;
	if (!s_noTail)
	{
		Real files = (u.left + u.right) / (u.w > 1.0f ? u.w : 1.0f);
		if (files < 1.0f) files = 1.0f;
		const Int notParked = u.mc->refs > 0 ? u.mc->refs : 0;
		tailDepth = (Real)notParked * (u.d + u.gapMin) / files;
	}
	u.inDiscOrEdge = u.distClick <= discR + tailDepth;
}

// Publishes the unit's place in a live line. A unit stopped for the time the whole order needs
// to pass parks as the army's tail or leaves the channel on an ordinary path; both end the
// update.
Bool parkOrLeave( ChannelTick &u, StateReturnType &result )
{
	// --- escalation: stopped behind something that is not a moving member ---
	// A member ahead will move or park; a stopped non-member (another order, a wreck, a unit
	// wedged on an obstacle) may never. After the time the whole order needs to pass one point
	// in single file, this unit leaves the channel and takes an ordinary path to the goal.
	// Counted under GENERALS42_CHANLOG as [CHANFALLBACK]; the count is a defect measure.
	{
		// (a command below the speed that counts as moving is a standstill: the following law
		// answers a thousandth of a unit a frame at the standstill gap, and judged by "not above
		// zero" such a unit was never stopped, never parked and never left, with the unit behind
		// it queued on it for good)
		// ... and so is a unit that is commanded to drive and has not moved for longer than its
		// braking time: it is held by a body no rule of its own names. Counted as driven, it stayed
		// so for good, and the line behind it was a live line for good.
		// (GENERALS42_CHANOFF=standheld: by the command alone.)
		static const Bool s_noStandHeld = channelRuleOff( "standheld" );
		const Bool standing = u.vcmd < 0.05f || (!s_noStandHeld && u.enclosed);
		// Stopped by an outsider: the body that governs is a standing non-member, or nothing governs
		// and a foreign body ahead has been touched or stopped short of. Standing with nothing
		// governing is not that by itself: the rules that answer a member cutting in, or a turn on
		// the spot, stop a unit in its own queue without naming a body, and a unit sent round its
		// own queue on a path crosses the column. (GENERALS42_CHANOFF=outsiderbody: any standstill
		// with nothing governing counts.)
		static const Bool s_noOutsiderBody = channelRuleOff( "outsiderbody" );
		const Bool stoppedByOutsider = standing && ((u.governing == nullptr && (s_noOutsiderBody || u.outsiderAhead)) || (u.governing != nullptr && !u.governing->member && !u.governing->passing && u.governing->v < 0.01f && !u.governing->parkedMember));
#ifdef SAGE_TEST_HOOKS
		// GENERALS42_CHANLOG: [OUTSIDER] the standing body, no member of the order, this unit is stopped behind
		if (stoppedByOutsider && u.governing != nullptr && channelLogOn() && (TheGameLogic->getFrame() % 30) == 0)
		{
			const Object *o = TheGameLogic->findObjectByID( u.governing->id );
			fprintf(stderr, "[OUTSIDER] f%d id=%d s=%.0f t=%.0f behind id=%d %s at (%.0f,%.0f) ai=%d moving=%d\n", TheGameLogic->getFrame(), (Int)u.obj->getID(), u.cc.s, u.cc.t,
				(Int)u.governing->id, o ? o->getTemplate()->getName().str() : "?", o ? o->getPosition()->x : 0.0f, o ? o->getPosition()->y : 0.0f,
				(Int)(o && o->getAI() != nullptr), (Int)u.governing->moving);
		}
#endif
		// the time the whole order needs to pass: single file, divided by the files the NARROWEST
		// clear width between here and the layout holds — a queue under a wide spot is made by
		// the narrowing ahead of it, and judged by the width under it a five-second wait at a
		// wide spot read as a dead end
		Real narrow = u.left + u.right;
		if (u.restFrames > 0)
		{
			const Real sEnd = u.regionStart > u.cc.s ? u.regionStart : u.cc.s;
			for (Real sp = u.cc.s; sp <= sEnd; sp += GroupChannel::SAMPLE_STEP)
			{
				Real nl, nr;
				u.ch.widthAt( sp, &nl, &nr );
				nl -= u.myHalfWid; if (nl < 0.0f) nl = 0.0f;
				nr -= u.myHalfWid; if (nr < 0.0f) nr = 0.0f;
				if (nl + nr < narrow) narrow = nl + nr;
			}
		}
		Real files = narrow / (u.w > 1.0f ? u.w : 1.0f);
		if (files < 1.0f) files = 1.0f;
		const Real tPass = (Real)u.mc->members * (u.d + u.gapMin) / (u.vmax > 0.01f ? u.vmax : 0.01f) / files;
		// enclosed by members for that long on the APPROACH to the disc (inside the claim window)
		// is the same dead end as enclosed by anything else; a pause en route is not
		const Bool onApproach = !u.mc->points.empty() && u.cc.s + u.claimWindow >= u.regionStart;
		// ... but not while the body this unit stands behind is a member that is itself being
		// driven: that one is held up, not parked, and moves on when it is free. Parked behind it
		// this unit would stand in the way of everyone still to arrive; sent round it on a path it
		// would drive through the units already at rest.
		// The same holds down a line of standing members. Every member publishes its place in a
		// live line: 1 when it is driven itself (commanded to go), otherwise one more than the
		// member it stands behind. The driven member publishes its own place because the member
		// behind it reads its command after the rate limit, which can still be below the speed
		// that counts as moving on the frames it starts: without a place of its own the line
		// behind it would have none on those frames, and would park or leave. A line that ends
		// at a parked member or a foreign body has no place to hand back, and the count of a ring
		// of units waiting for each other is cut at the order's size.
		const Bool govDriven = u.governing != nullptr && u.governing->member && u.governing->v >= 0.05f;
		Int heldDepth = 0;
		if (!standing)
			heldDepth = 1;
		else if (!stoppedByOutsider && u.governing != nullptr && u.governing->member)
		{
			if (govDriven) heldDepth = 2;
			else if (u.governing->heldDepth > 0 && u.governing->heldDepth < (Int)u.mc->members) heldDepth = u.governing->heldDepth + 1;
		}
		// A unit stopped in its file before ground across its route is the head of such a line.
		if (u.heldByPassing && heldDepth == 0)
			heldDepth = 1;
		static const Bool s_noHeldLine = channelRuleOff( "heldline" );
		if (s_noHeldLine) heldDepth = 0;
		u.ai->setChannelHeldDepth( heldDepth );
		const Bool behindDriven = !stoppedByOutsider && u.governing != nullptr && u.governing->member
			&& (s_noHeldLine ? u.governing->v >= 0.05f : (govDriven || heldDepth > 0));
		// While members of the order stand before ground across its route, the members standing in
		// line behind members are waiting with them, whatever the line between them looks like.
		// (the time a unit stood while the order waited does not count: it has the pass time again
		// from the frame the order's last member was let go)
		const Bool orderHeld = orderWaits( u, tPass > 30.0f ? tPass : 30.0f );
		if (((stoppedByOutsider && !orderHeld) || (standing && onApproach && !behindDriven && !orderHeld)) && (Real)u.restFrames > tPass)
		{
			// Inside the accepted area (the disc plus the bounded tail) a unit blocked for the pass
			// time is the army's tail, not a queue: it parks where it stands. Leaving the channel
			// there made a straggler standing in a moving state for good (a street with no way
			// round), and waiting for a parked leader that a blocked chain never gives is a
			// standstill for good.
			// ... but the tail is what stands behind units that have PARKED. A unit held by a member
			// that is itself still waiting is in a queue: it waits with it, and parks or goes on when
			// that member does. A unit held by a body that is not of the order goes round it. (Parked
			// at once, the first units to meet a standing stranger before the destination made a
			// wall there, with the destination empty behind it.)
			// (GENERALS42_CHANOFF=tailparked: any blocked unit inside the area parks.)
			static const Bool s_tailParked = !channelRuleOff( "tailparked" );
			const Bool govParked = u.governing == nullptr || u.governing->parkedMember;
			if (s_tailParked && u.inDiscOrEdge && !stoppedByOutsider && !govParked && u.governing->member)
			{
				// in a queue behind a waiting member: neither parks nor leaves
			}
			else
			if (u.inDiscOrEdge && !stoppedByOutsider && (!s_tailParked || govParked))
			{
				if (u.distClick > u.mc->parkedEdge) u.mc->parkedEdge = u.distClick;
#ifdef SAGE_TEST_HOOKS
				if (channelLogOn())
					fprintf(stderr, "[CHANPARK] f%d id=%d s=%.0f t=%.0f why=tail pt=%d toPoint=%.0f remaining=%.0f dist=%.0f\n", TheGameLogic->getFrame(), (Int)u.obj->getID(),
						u.cc.s, u.cc.t, u.myPoint, u.toPoint, u.remaining, u.distClick);
#endif
				result = STATE_SUCCESS;
				return true;
			}
			static const Bool s_noEscalate = channelRuleOff( "escalate" );
			if (!s_noEscalate)
			{
#ifdef SAGE_TEST_HOOKS
			if (channelLogOn())
				fprintf(stderr, "[CHANFALLBACK] f%d id=%d s=%.0f t=%.0f blocker=%d stopped=%u dist=%.0f discR=%.0f edge=%.0f curParked=%d leadParked=%d curGap=%.0f pt=%d tb=%d\n",
					TheGameLogic->getFrame(), (Int)u.obj->getID(), u.cc.s, u.cc.t, u.governing ? (Int)u.governing->id : 0, u.restFrames,
					(Real)sqrt( sqr( u.pos.x - u.mc->goal.x ) + sqr( u.pos.y - u.mc->goal.y ) ), GroupChannel::footprintRadiusFor( 2.0f * u.obj->getGeometryInfo().getBoundingCircleRadius(), u.mc->members ) + 2.0f * u.obj->getGeometryInfo().getBoundingCircleRadius(), u.mc->parkedEdge,
					(Int)u.curParked, (Int)(u.leaderCur && u.leaderCur->parkedMember), u.curGap, u.myPoint, (Int)u.targetBlocked);
#endif
			// to my own slot if I have one (an ordinary path to the click ends wherever the
			// destination adjuster puts it, often outside the disc); otherwise to the click
			Coord3D goalP = u.mc->goal;
			if (u.ownPoint)
			{
				PathfindLayerEnum gl;
				u.ch.pointAt( u.mc->points[u.myPoint].s, u.mc->points[u.myPoint].t, &goalP, &gl );
				goalP.z = TheTerrainLogic->getLayerHeight( goalP.x, goalP.y, gl );
			}
			u.ai->setChannelStopped( 0 );   // the give-up clock for the ordinary move starts now
			u.ai->friend_channelOwnMove( &goalP, u.ai->getLastCommandSource(), FALSE );
			result = STATE_CONTINUE;   // the state machine has already been switched by the command
			return true;
			}
		}
	}
	return false;
}

// Ends the move where the unit is at its stop point, at the end of the channel, or held at rest
// against a parked member inside the accepted area.
Bool arrive( ChannelTick &u, StateReturnType &result )
{
	// (There was a "way around" here: a unit standing longer than a local pass time, with an empty
	// file somewhere across the width, took an ordinary path to that file two lookaheads ahead.
	// Written for a block queued two files wide with an empty middle, it fired on every flank of a
	// departing block and sent tens of units across the moving column on the pathfinder's path,
	// where only the position correction kept them apart: it was the pushing. With the lane law
	// and the zipper a standing unit is in a queue or a merge, and the escapes below remain.)
	// --- arrival ---
	// The destination fills from the far end backward. A unit stops at the end of the channel,
	// or when it is enclosed — no file across the whole width can be reached — behind a member
	// of its own order that has already parked. The blob is contiguous to the end by
	// construction, so no distance figure is needed.
	// At the point (within half a pitch along and across), at the channel end, or held at rest
	// against a parked member with the point beyond it: done.
	Bool atPoint = false;
	if (u.havePoint)
	{
		const ChannelStopPoint &sp = u.mc->points[u.myPoint];
		const Real half = u.obj->getGeometryInfo().getBoundingCircleRadius();
		// within half a pitch before it, or up to a pitch past it (the locomotor's stop is not exact)
		atPoint = (sp.s - u.cc.s) <= half && (sp.s - u.cc.s) >= -u.pitchHere && (Real)fabs( sp.t - u.cc.t ) <= half;
		if (u.directPark) atPoint = atPoint || u.toPoint <= half;
	}
	// (In a shift a holder is done at its point only: the end of the short route is not its place.)
	const Bool atEnd = u.remaining <= 2.0f * u.gapMin && !(u.mc->shift && u.ownPoint);
	// held: at rest against a parked member of the order, with no point of its own ahead — the
	// space ahead is used; the unit is inside the blob and stops where it is
	// held: at rest against a parked member, with no slot of its own or its slot in THIS lane
	// beyond the parked unit; a slot in another lane is still reachable round it
	// held: at rest against a parked member, and enclosed — no slot of its own, or its slot in
	// THIS lane beyond the parked unit, or the lane it would go round through blocked as well
	// ... and only inside the accepted area: the disc of the layout plus one pitch. Outside it a
	// blocked unit waits for the disc to fill (parking there would grow a wall backward).
	// (A unit that holds a point but is not steering to it yet has a point all the same: it is
	// not held for want of one.)
	u.held = !u.directPark && u.curParked && u.atRest && u.leaderCur->parkedMember && u.curGap <= u.d && u.inDiscOrEdge
		&& (!u.ownPoint || u.targetBlocked || u.enclosed
			|| ((Real)fabs( u.mc->points[u.myPoint].t - u.cc.t ) <= u.w && u.mc->points[u.myPoint].s > u.leaderCur->ds + u.cc.s));
	if (atPoint || atEnd || u.held)
	{
		if (u.distClick > u.mc->parkedEdge) u.mc->parkedEdge = u.distClick;
#ifdef SAGE_TEST_HOOKS
		// GENERALS42_CHANLOG: [CHANPARK] which rule ended this unit's move, and where
		if (channelLogOn())
			fprintf(stderr, "[CHANPARK] f%d id=%d s=%.0f t=%.0f why=%s pt=%d toPoint=%.0f remaining=%.0f dist=%.0f\n", TheGameLogic->getFrame(), (Int)u.obj->getID(),
				u.cc.s, u.cc.t, atPoint ? "point" : atEnd ? "end" : "held", u.myPoint, u.toPoint, u.remaining, u.distClick);
#endif
		result = STATE_SUCCESS;
		return true;
	}
	return false;
}

// Places the goal point: the aim distance, the straight line of a drive to a place, and a
// shorter or more inward aim where the line crosses ground the unit cannot enter. A unit cut off
// from its channel takes an ordinary path back to it, which ends the update.
Bool aimGoalPoint( ChannelTick &u, StateReturnType &result )
{
	// A unit inside the region that levels to a free file drives on; one outside the region
	// that is stopped behind the region's parked wall keeps looking for a file every frame.

	if (u.gentleChange && u.vcmd > 0.0f)
		u.la = 2.0f * u.lookahead;
	// --- goal point and speed to the locomotor ---
	// The aim distance is set by rules that switch: short behind a standing body, long for a
	// change nothing forces, the ordinary lookahead otherwise. Each switch moves the goal point by
	// up to a lookahead along the route in one frame and the hull turns to the new line; where a
	// rule's condition holds on one frame and not the next the hull swings with it. So the distance
	// moves toward the rule's answer by no more than the unit's top speed a frame. (The shortening
	// for a line that is not passable, below, is not limited.) GENERALS42_CHANOFF=aimrate: unlimited.
	{
		static const Bool s_noAimRate = channelRuleOff( "aimrate" );
		const Real prevAim = u.ai->getChannelAim();
		if (!s_noAimRate && prevAim > 0.0f)
		{
			if (u.la > prevAim + u.vmax) u.la = prevAim + u.vmax;
			if (u.la < prevAim - u.vmax) u.la = prevAim - u.vmax;
		}
	}
	if (u.la > u.remaining) u.la = u.remaining;
	// (Limiting how fast the goal's lateral offset may change to twice the distance driven in the
	// frame was measured against the hulls swinging in a creeping queue: the turning at a start
	// fell from 406 to 351 degrees a unit, against 203 where units keep lanes, for 5% more time.
	// Not kept: the swing is not mainly the offset's jumps.)
	u.ch.pointAt( u.cc.s + u.la, u.targetAhead, &u.goal, &u.layer );
	if (u.directPark)
	{
		u.goal = u.directSpot;
		u.layer = u.directLayer;
	}
	else if (u.directJoin)
	{
		u.goal = u.joinSpot;
		u.layer = u.joinLayer;
	}
	// The unit drives a straight line to the goal point. Across a bend that line can cut the
	// inside corner through ground it cannot enter; shorten the lookahead until the line is
	// passable, so the unit follows the channel round the corner instead of into it.
	if (!u.directPark && !u.directJoin)
	{
		// The lookahead taken is the longest one whose line is passable, found by halving the interval
		// between one length and the full lookahead. It grows evenly as the unit comes round the
		// corner. (Halving the lookahead itself until the line was passable gave two answers a factor
		// of two apart on alternate frames while the full line grazed the corner, and the hull swung
		// between the two aims. GENERALS42_CHANOFF=aimslide: that rule.)
		static const Bool s_noAimSlide = channelRuleOff( "aimslide" );
		if (s_noAimSlide)
		{
			Int tries = 0;
			while (u.la > u.d && tries < 6 && !u.ch.lineClear( u.pos, u.goal, u.layer ))
			{
				u.la *= 0.5f;
				if (u.la < u.d) u.la = u.d;
				u.ch.pointAt( u.cc.s + u.la, u.targetAhead, &u.goal, &u.layer );
				++tries;
			}
		}
		else if (u.la > u.d && !u.ch.lineClear( u.pos, u.goal, u.layer ))
		{
			Real lo = u.d, hi = u.la;
			for (Int tries = 0; tries < 6; ++tries)
			{
				const Real mid = 0.5f * (lo + hi);
				u.ch.pointAt( u.cc.s + mid, u.targetAhead, &u.goal, &u.layer );
				if (u.ch.lineClear( u.pos, u.goal, u.layer )) lo = mid; else hi = mid;
			}
			u.la = lo;
			u.ch.pointAt( u.cc.s + u.la, u.targetAhead, &u.goal, &u.layer );
		}
		u.ai->setChannelAim( u.la );
		// The line to the goal is closed even at the shortest lookahead, but the route's centre can
		// be reached: the unit's own lane ahead is closed by ground (it stands at the band's edge
		// before an obstacle that narrows it). It steers for the nearest lane inward, at that
		// lookahead, that it can drive straight to; aimed at the closed lane it would drive into
		// the obstacle's face and stand there.
		if (!u.ch.lineClear( u.pos, u.goal, u.layer ) && u.ch.lineClear( u.pos, u.ch.sample( u.ch.indexAt( u.cc.s + u.d ) ).center, u.layer ))
		{
			for (Int lane = 1; lane <= 8; ++lane)
			{
				if ((Real)fabs( u.targetAhead ) <= (Real)lane * 0.5f * u.w) break;
				const Real tl = u.targetAhead > 0.0f ? u.targetAhead - (Real)lane * 0.5f * u.w : u.targetAhead + (Real)lane * 0.5f * u.w;
				Coord3D g2; PathfindLayerEnum l2;
				u.ch.pointAt( u.cc.s + u.la, tl, &g2, &l2 );
				if (!u.ch.lineClear( u.pos, g2, l2 )) continue;
				u.goal = g2; u.layer = l2; u.targetAhead = tl;
				break;
			}
		}
		// No point on the channel can be reached in a straight line: this unit is cut off from
		// its channel by an obstacle (it started on the far side of a wall, or was pushed off).
		// Driving on would take it into the terrain; it takes a short ordinary path to the
		// channel's centreline two lookaheads ahead and resumes the channel move there. Counted.
		static const Bool s_noCutoff = channelRuleOff( "cutoff" );
		if (!u.ch.lineClear( u.pos, u.goal, u.layer ) && !u.ch.lineClear( u.pos, u.ch.sample( u.ch.indexAt( u.cc.s + u.d ) ).center, u.layer ) && !s_noCutoff)
		{
			// in a shift the unit has its own point: the ordinary path goes there
			if (u.mc->shift && u.ownPoint)
			{
				Coord3D own; PathfindLayerEnum ol;
				u.ch.pointAt( u.mc->points[u.myPoint].s, u.mc->points[u.myPoint].t, &own, &ol );
				own.z = TheTerrainLogic->getLayerHeight( own.x, own.y, ol );
#ifdef SAGE_TEST_HOOKS
				if (channelLogOn())
					fprintf(stderr, "[CHANFALLBACK] f%d id=%d s=%.0f t=%.0f reason=ownpath join=(%.0f,%.0f)\n", TheGameLogic->getFrame(), (Int)u.obj->getID(), u.cc.s, u.cc.t, own.x, own.y);
#endif
				u.ai->setChannelStopped( 0 );
				u.ai->friend_channelOwnMove( &own, u.ai->getLastCommandSource(), FALSE );
				result = STATE_CONTINUE;
				return true;
			}
			Coord3D join;
			PathfindLayerEnum jl;
			// The on-ramp: the join point is the first lane OUTSIDE the column on the unit's own side
			// (onRampT; the side with more room when it sits on the centreline), far enough ahead that the
			// approach runs along the route — the lateral shift over the steering diagonal, never
			// less than two lookaheads. The unit arrives parallel to the flow at its outside and
			// moves inward from there only as the gaps allow (the inward drift), so the lane it ends
			// in is decided at the merge, by what is free, not before the join. It used to be the
			// centreline, and 28% of an army spawned round a building re-entered the busiest lane
			// sideways after a 9-40 s detour.
			Real tJoin = 0.0f;
			Real sJoin = u.cc.s + 2.0f * u.lookahead;
			{
				Real jl2, jr2;
				u.ch.widthAt( sJoin, &jl2, &jr2 );
				tJoin = onRampT( u.nbs, u.cc.t, u.w, u.myHalfWid, jl2, jr2 );
				const Real ramp = (Real)fabs( tJoin - u.cc.t ) / GroupChannel::FUNNEL_SLOPE;
				if (ramp > 2.0f * u.lookahead) sJoin = u.cc.s + ramp;
				u.ch.widthAt( sJoin, &jl2, &jr2 );
				if (tJoin > jl2 - u.myHalfWid) tJoin = jl2 - u.myHalfWid;
				if (tJoin < -(jr2 - u.myHalfWid)) tJoin = -(jr2 - u.myHalfWid);
			}
			u.ch.pointAt( sJoin, tJoin, &join, &jl );
			join.z = TheTerrainLogic->getLayerHeight( join.x, join.y, jl );
#ifdef SAGE_TEST_HOOKS
			if (channelLogOn())
				fprintf(stderr, "[CHANFALLBACK] f%d id=%d s=%.0f t=%.0f reason=cutoff join=(%.0f,%.0f)\n", TheGameLogic->getFrame(), (Int)u.obj->getID(), u.cc.s, u.cc.t, join.x, join.y);
#endif
			u.ai->friend_channelOwnMove( &join, CMD_FROM_AI, TRUE );
			result = STATE_CONTINUE;
			return true;
		}
	}
	return false;
}

// Applies the escape from a standstill, limits how fast the commanded speed rises and falls,
// and publishes it.
void commandSpeed( ChannelTick &u )
{
	// The command may change no faster than the vehicle itself can accelerate or brake: every
	// rule above switches its output the frame its condition flips, and a command that jumps
	// full-scale renders as a lurch however sound the rule. A descent at the braking rate is
	// what the vehicle would do with any lower command, so nothing is less safe.
	{
		// The command rises no faster than the vehicle brakes, not as fast as it can accelerate:
		// a tank's acceleration is large enough to jump half its top speed in one frame, so an
		// accel-bounded command still lurches. Braking is the vehicle's own gentler scale, and a
		// command that rises gently is always achievable; only the DOWN direction must be able
		// to demand everything the brakes have, and it still can.
		// Slowing down is urgent and stays immediate (bounded only by the brakes). Speeding up is
		// never urgent, so it is a first-order approach over the vehicle's own braking time
		// instead of a step: the target still carries frame-to-frame noise from gaps and
		// neighbours, and chasing it at full authority makes the acceleration reverse several
		// times a second — which the chassis renders as nodding.
		// (A start gap was measured twice — a unit at rest held until the body governing it was half
		// a length, then one and two lengths, beyond the standstill gap. The units started and stopped
		// as often as before, the start took up to twice as long, and without the escape below
		// units were lost. Not kept.)
		{
			static const Int s_unstickFrames = (Int)channelSwitch( "GENERALS42_UNSTICK", 600.0f );
			if (s_unstickFrames > 0)
			{
				const UnsignedInt nowU = TheGameLogic->getFrame();
				std::map<ObjectID, UnstickState>::iterator it = s_unstick.find( u.myID );
				if (it == s_unstick.end() || it->second.chan != u.ai->getChannelID())
				{
					UnstickState st;
					st.sRef = u.cc.s; st.frameRef = nowU; st.passUntil = 0; st.passFromS = u.cc.s; st.lineRef = nowU; st.holdId = INVALID_ID; st.holdS = 0.0f;
					st.chan = u.ai->getChannelID();
					if (it == s_unstick.end())
						it = s_unstick.insert( std::make_pair( u.myID, st ) ).first;
					else
						it->second = st;
				}
				UnstickState &us = it->second;
				if ((Real)fabs( u.cc.s - us.sRef ) >= u.d)
				{
					us.sRef = u.cc.s;
					us.frameRef = nowU;
				}
				// (a unit driving sideways to its place in a waiting row is moving, though not along the route)
				if (u.ai->getChannelSideMove() && !u.atRest)
				{
					us.sRef = u.cc.s;
					us.frameRef = nowU;
				}
				// (a wait for the other order to pass is not a standstill: the last way out is not for it)
				if (orderWaits( u ))
				{
					us.sRef = u.cc.s;
					us.frameRef = nowU;
				}
				static const Bool s_unstickLine = !channelRuleOff( "unstickline" );
				us.lineRef = us.frameRef;
				if (s_unstickLine && u.governing != nullptr && u.governing->member && u.governing->id != u.myID)
				{
					std::map<ObjectID, UnstickState>::const_iterator gi = s_unstick.find( u.governing->id );
					if (gi != s_unstick.end() && gi->second.lineRef > us.lineRef && gi->second.lineRef <= nowU)
						us.lineRef = gi->second.lineRef;
				}
				if (us.passUntil > nowU)
				{
					if (u.cc.s - us.passFromS >= 2.0f * u.d)
					{
						us.passUntil = 0;       // through: back under the rules
						us.sRef = u.cc.s; us.frameRef = nowU;
					}
					else if (!u.havePoint)
					{
						if (u.vcmd < 0.5f * u.vmax) u.vcmd = 0.5f * u.vmax;
						u.vsrc = 8;
					}
				}
				else if (!u.havePoint && nowU - us.lineRef > (UnsignedInt)s_unstickFrames + 30u * ((UnsignedInt)u.myID % 8u))
				{
					us.passUntil = nowU + 240;
					us.passFromS = u.cc.s;
					us.sRef = u.cc.s; us.frameRef = nowU; us.lineRef = nowU;
				}
			}
		}
		u.vRawForLog = u.vcmd;
		const Real prev = u.ai->getChannelVcmd();
#ifdef SAGE_TEST_HOOKS
		u.vPrevForLog = prev;
#endif
		if (u.vcmd > prev)
		{
			const Real tau = u.tBrake > 1.0f ? u.tBrake : 1.0f;
			u.vcmd = prev + (u.vcmd - prev) / tau;
		}
		// The command falls no faster than the rate that brings top speed to rest within the
		// standstill gap. The vehicle's own brakes stop it in about a frame, so at their rate a rule
		// whose condition holds for one frame is a full stop and a start. A body that is in the way
		// is there on the next frame too, and at this rate the unit is at rest before it has used
		// the gap it keeps behind that body; an answer that lasts one frame takes a small part of
		// the speed. (GENERALS42_CHANOFF=easebrake: the vehicle's own braking rate.)
		static const Bool s_noEaseBrake = channelRuleOff( "easebrake" );
		Real fall = u.braking;
		if (!s_noEaseBrake && u.gapMin > 0.01f)
		{
			const Real ease = u.vmax * u.vmax / (2.0f * u.gapMin);
			if (ease < fall) fall = ease;
		}
		if (u.vcmd < prev - fall) u.vcmd = prev - fall;
		if (u.vcmd < 0.0f) u.vcmd = 0.0f;
		u.ai->setChannelVcmd( u.vcmd );
	}
}

// Hands the goal point and the speed to the locomotor and sets the moving model condition.
void driveLocomotor( ChannelTick &u )
{
	u.goal.z = TheTerrainLogic->getLayerHeight( u.goal.x, u.goal.y, u.layer );
	// The locomotor is never allowed to brake on its own: the headway rule owns the speed all
	// the way to the stop, so the distance handed over is always beyond its braking threshold.
	// GENERALS42_CALM=1 also: the goal point is never behind the unit. Where the channel's centreline
	// turns sharply (the joint of a lead path and the route), a unit's projection can jump along it
	// from one frame to the next, and for that frame the point a lookahead further on lies behind
	// the unit: it begins to turn round and snaps back. A goal that is not ahead of the unit along
	// the route's direction is replaced by the point a lookahead ahead of the unit itself, at the
	// same sideways offset.
	{
		static const Bool s_calmAhead = channelSwitch( "GENERALS42_CALM", 1.0f ) != 0.0f;
		if (s_calmAhead && !u.havePoint && !u.directJoin)
		{
			const Real ahead = (u.goal.x - u.pos.x) * u.here->dir.x + (u.goal.y - u.pos.y) * u.here->dir.y;
			if (ahead <= 0.0f)
			{
				const Real off = u.targetAhead - u.cc.t;
				u.goal.x = u.pos.x + u.here->dir.x * u.la - u.here->dir.y * off;
				u.goal.y = u.pos.y + u.here->dir.y * u.la + u.here->dir.x * off;
				u.goal.z = TheTerrainLogic->getLayerHeight( u.goal.x, u.goal.y, u.layer );
			}
		}
	}
	// GENERALS42_CALM (default 1, 0 = off): a standing unit does not turn. The goal point moves sideways with
	// every change of the lateral target, and a unit that is not advancing answers by pivoting toward
	// it: a queue of hulls swinging on the spot. While the command is zero and the unit is at rest
	// the goal is placed straight ahead of its present facing; it turns again as it starts to move.
	// (A start threshold was measured with it and not kept: a unit at rest held until the governing
	// body was half a length beyond the standstill gap. Speed reversals at a start fell by a third,
	// but the units started as often, the start took a fifth longer and three units were lost over
	// sixteen spawns.)
	{
		static const Bool s_calmFacing = channelSwitch( "GENERALS42_CALM", 1.0f ) != 0.0f;
		if (s_calmFacing && u.atRest && u.ai->getChannelVcmd() <= 0.0f && !u.havePoint && !u.directJoin)
		{
			const Coord3D *hd = u.obj->getUnitDirectionVector2D();
			u.goal.x = u.pos.x + hd->x * u.la;
			u.goal.y = u.pos.y + hd->y * u.la;
			u.goal.z = TheTerrainLogic->getLayerHeight( u.goal.x, u.goal.y, u.layer );
		}
	}
	u.ai->setLocomotorGoalPositionCruise( u.goal, u.havePoint ? u.remaining : u.remaining + u.lookahead + u.d, u.layer );
	// The locomotor regulates itself by PhysicsBehavior::getForwardSpeed2D(), which returns
	// sqrt((vx*dx)^2 + (vy*dy)^2) instead of the projection: correct on an axis, 1/sqrt(2) of the
	// truth at 45 degrees. It therefore settles at a TRUE speed of goal / that factor — up to
	// 1.41x what was asked. A follower that outruns its own command closes the gap it was told to
	// hold and is cut hard, over and over. Ask for a goal scaled by the same factor, so the loop
	// settles at the speed this rule actually chose. Only this order's movers are affected; the
	// engine-wide reading is left alone (GENERALS42_TRUESPEED=1 corrects that instead).
	{
		static const Bool s_true = getenv("GENERALS42_TRUESPEED") != nullptr;
		if (!s_true)
		{
			const Coord3D *hd = u.obj->getUnitDirectionVector2D();
			const Real cx2 = hd->x * hd->x, cy2 = hd->y * hd->y;
			const Real factor = (Real)sqrt( cx2 * cx2 + cy2 * cy2 );
			if (factor > 0.01f) u.vcmd *= factor;
		}
	}
	u.ai->setDesiredSpeed( u.vcmd );
	if (u.vcmd > 0.01f)
		u.obj->setModelConditionState( MODELCONDITION_MOVING );
	else
		u.obj->clearModelConditionState( MODELCONDITION_MOVING );
}

// Writes the per-unit log lines of this update.
void logTick( ChannelTick &u )
{
#ifdef SAGE_TEST_HOOKS
	// GENERALS42_UNITLOG=<id>[,<id>...]: one line a frame for the named units — where the unit is
	// across the route, where the rules steer it, where its goal point stands, its facing against the
	// route's direction, and the speed rule in force. For reading what turns or stops a single unit.
	{
		static const char *s_unitLog = getenv("GENERALS42_UNITLOG");
		if (s_unitLog != nullptr)
		{
			Bool mine = false;
			for (const char *q = s_unitLog; q != nullptr && *q; )
			{
				if (atoi( q ) == (Int)u.myID) { mine = true; break; }
				q = strchr( q, ',' );
				if (q != nullptr) ++q;
			}
			if (mine)
			{
				const Coord3D *hd = u.obj->getUnitDirectionVector2D();
				const Real face = WWMath::Atan2( -u.here->dir.y * hd->x + u.here->dir.x * hd->y, u.here->dir.x * hd->x + u.here->dir.y * hd->y );
				const Real gx = u.goal.x - u.pos.x, gy = u.goal.y - u.pos.y;
				const Real aim = WWMath::Atan2( -u.here->dir.y * gx + u.here->dir.x * gy, u.here->dir.x * gx + u.here->dir.y * gy );
				fprintf(stderr, "[UNIT] f%d id=%d s=%.1f t=%.2f tgt=%.1f ahead=%.1f la=%.0f aim=%.1f face=%.1f vcmd=%.3f vsrc=%d lsrc=%d pt=%d rest=%d gov=%d\n",
					TheGameLogic->getFrame(), (Int)u.myID, u.cc.s, u.cc.t, u.target, u.targetAhead, u.la,
					aim * 57.2958f, face * 57.2958f, u.ai->getChannelVcmd(), u.vsrc, u.latSrc, u.myPoint, (Int)u.atRest,
					u.governing ? (Int)u.governing->id : 0);
			}
		}
	}
#endif
#ifdef SAGE_TEST_HOOKS
	// GENERALS42_GAPLOG=1: the following law's INPUT and OUTPUT at full precision, every frame.
	// [CHAN]'s s and gap are printed as integers, which cannot resolve the sub-world-unit noise
	// the projection carries. Joining a follower's line with its leader's line of the same frame
	// gives the channel gap and the plain world distance side by side, which is what separates
	// real closing from projection artefact.
	{
		static const Bool s_gap = getenv("GENERALS42_GAPLOG") != nullptr;
		if (s_gap)
			fprintf(stderr, "[GAP] f%d id=%d px=%.3f py=%.3f s=%.4f t=%.3f idx=%d dx=%.5f dy=%.5f lead=%d lds=%.4f along=%.2f gap=%.4f lv=%.4f vraw=%.4f vprev=%.4f vcmd=%.4f vsrc=%d fwd=%.4f vmax=%.4f\n",
				TheGameLogic->getFrame(), (Int)u.myID, u.pos.x, u.pos.y, u.cc.s, u.cc.t, u.cc.index, u.here->dir.x, u.here->dir.y,
				u.leaderCur ? (Int)u.leaderCur->id : 0,
				u.leaderCur ? u.leaderCur->ds : 0.0f,
				u.leaderCur ? u.leaderCur->along : 0.0f,
				u.leaderCur ? u.curGap : -1.0f,
				u.leaderCur ? u.leaderCur->v : 0.0f,
				u.vRawForLog, u.vPrevForLog, u.ai->getChannelVcmd(), u.vsrc,
				u.myPhys ? (u.myPhys->getVelocity()->x * u.obj->getUnitDirectionVector2D()->x + u.myPhys->getVelocity()->y * u.obj->getUnitDirectionVector2D()->y) : 0.0f,
				u.vmax);
	}
	// GENERALS42_CHANLOG: a channel mover leaving the ground. Every frame (not on the interval),
	// because a launch is short. [AIR] carries height above terrain and vertical velocity.
	{
		static const Bool s_air = getenv("GENERALS42_CHANLOG") != nullptr;
		if (s_air && u.myPhys != nullptr)
		{
			const Real h = u.obj->getHeightAboveTerrain();
			const Real vz = u.myPhys->getVelocity()->z;
			if (h > 2.0f || vz > 0.3f)
				fprintf(stderr, "[AIR] f%d id=%d s=%.0f t=%.0f pos=(%.0f,%.0f) h=%.1f vz=%.2f\n",
					TheGameLogic->getFrame(), (Int)u.obj->getID(), u.cc.s, u.cc.t, u.pos.x, u.pos.y, h, vz);
		}
	}
	// GENERALS42_CHANLOG=<interval>: per-unit channel state.
	{
		static const Int s_iv = getenv("GENERALS42_CHANLOG") ? atoi(getenv("GENERALS42_CHANLOG")) : 0;
		{
			// is the unit's own cell ground its locomotor can enter?
			PathfindCell *myCell = TheAI->pathfinder()->getCell( u.obj->getLayer(), &u.pos );
			const Bool inv = myCell == nullptr || !TheAI->pathfinder()->validMovementPosition( u.obj->getCrusherLevel() > 0, u.ai->getLocomotorSet().getValidSurfaces(), myCell );
			// every frame while invalid, on the interval otherwise: the entry into the cliff is short
			if (inv || (s_iv > 0 && (TheGameLogic->getFrame() % s_iv) == 0))
			{
				const Coord3D *dirv = u.obj->getUnitDirectionVector2D();
				const Bool goalClear = u.ch.lineClear( u.pos, u.goal, u.layer );
				fprintf(stderr, "[CELL] f%d id=%d s=%.0f t=%.0f inv=%d rest=%d pos=(%.2f,%.2f) hd=(%.2f,%.2f) goal=(%.0f,%.0f) la=%.0f gclear=%d v=%.2f tgt=%.0f lane=%.0f L=%.0f R=%.0f\n",
					TheGameLogic->getFrame(), (Int)u.obj->getID(), u.cc.s, u.cc.t, (Int)inv, (Int)u.atRest, u.pos.x, u.pos.y, dirv->x, dirv->y, u.goal.x, u.goal.y, u.la, (Int)goalClear, u.vcmd, u.target, u.laneT, u.left, u.right);
			}
		}
		if (s_iv > 0 && (TheGameLogic->getFrame() % s_iv) == 0 && u.vcmd <= 0.05f)
		{
			// [WAIT]: what a stopped tank waits on, so a jam names its cycle
			const char *why = u.vsrc == 3 ? "contact" : u.vsrc == 4 ? "row" : (u.governing != nullptr ? "leader" : (u.remaining <= u.d ? "end" : "none"));
			const PhysicsBehavior *wp = u.obj->getPhysics();
			fprintf(stderr, "[WAIT] f%d id=%d s=%.0f t=%.0f why=%s on=%d lead=0 need=0 lag=0 line=-1 leadmv=0 speed=%.2f laneT=%.1f la=%.0f/%.0f\n",
				TheGameLogic->getFrame(), (Int)u.obj->getID(), u.cc.s, u.cc.t, why, u.governing ? (Int)u.governing->id : 0,
				wp ? wp->getVelocityMagnitude() : 0.0f, u.laneT, u.leftAhead, u.rightAhead);
		}
		if (s_iv > 0 && (TheGameLogic->getFrame() % s_iv) == 0)
			fprintf(stderr, "[CHAN] f%d id=%d ch=%u s=%.0f t=%.0f tgt=%.0f L=%.0f R=%.0f v=%.2f lead=%d gap=%.0f lv=%.2f nbs=%d lane=%.0f lc=%d lcds=%.0f la=%.0f reg=%.0f q=%d%d%d%d%d%d pt=%d dp=%.0f held=%d vsrc=%d av=%.3f fwd=%.3f lat=%.3f vraw=%.3f lsrc=%d mh=0 aw=%d va=%.2f\n",
				TheGameLogic->getFrame(), (Int)u.obj->getID(), u.ai->getChannelID(), u.cc.s, u.cc.t, u.target, u.left, u.right, u.vcmd,
				u.governing ? (Int)u.governing->id : 0, u.governing ? u.governing->gap : -1.0f, u.governing ? u.governing->v : 0.0f, (Int)u.nbs.size(),
				u.laneT, u.leaderCur ? (Int)u.leaderCur->id : 0, u.leaderCur ? u.leaderCur->ds : 0.0f, u.la, 0.0f,
				0, (Int)u.curParked, (Int)!u.changing, (Int)u.noFreeFile, (Int)u.atRest, (Int)(u.leaderCur && u.leaderCur->parkedMember),
				u.myPoint, u.toPoint, (Int)u.held, u.vsrc,
				u.myPhys ? u.myPhys->getVelocityMagnitude() : -1.0f,
				u.myPhys ? (u.myPhys->getVelocity()->x * u.obj->getUnitDirectionVector2D()->x + u.myPhys->getVelocity()->y * u.obj->getUnitDirectionVector2D()->y) : 0.0f,
				u.myPhys ? (-u.obj->getUnitDirectionVector2D()->y * u.myPhys->getVelocity()->x + u.obj->getUnitDirectionVector2D()->x * u.myPhys->getVelocity()->y) : 0.0f,
				u.vRawForLog, u.latSrc, (Int)u.avoidWho, u.vAvoid);
	}
#endif
}
}

// ---------------------------------------------------------------------------------------------------
// A vehicle without a turret cannot fire as it drives. Held up on the way it would stand before an
// enemy and be shot at; on an ordinary move a unit that comes to a stand fights. So one that has
// been ordered to (nearly) stop for a second fights an enemy in its range for a short time, and
// drives on. The order's speed counts, not the vehicle's, and the second begins anew after each
// fight: it stands then in any case, and where the way is clear again it is to go.
static const Int HELD_FIGHT_FRAMES = 3 * LOGICFRAMES_PER_SECOND;

static Object *enemyWhileHeldUp( ChannelTick &u )
{
	static const Bool s_off = channelRuleOff( "heldfight" );
	const Bool held = u.ai->getChannelVcmd() < 0.25f * u.vmax;
	u.ai->setChannelHeldUp( held ? u.ai->getChannelHeldUp() + 1 : 0 );
	if (s_off || u.ai->getChannelHeldUp() < LOGICFRAMES_PER_SECOND || u.ai->getWhichTurretForCurWeapon() != TURRET_INVALID)
		return nullptr;
	if (u.ai->getMoodMatrixActionAdjustment( MM_Action_Idle ) & MAA_Affect_Range_IgnoreAll)
		return nullptr;
	return u.ai->getNextMoodTarget( true, true );
}

// ---------------------------------------------------------------------------------------------------
StateReturnType AIChannelMoveState::update()
{
	Object *obj = getMachineOwner();
	AIUpdateInterface *ai = obj->getAI();
	if (ai == nullptr)
		return STATE_FAILURE;
	AI::MoveChannel *mc = TheAI->findMoveChannel( ai->getChannelID() );
	Locomotor *loco = ai->getCurLocomotor();
	if (mc == nullptr || loco == nullptr)
		return STATE_FAILURE;

	// A stage that returns true has ended the update, and result is what the state returns.
	ChannelTick u( obj, ai, mc );
	StateReturnType result = STATE_CONTINUE;

	// what the unit is, where it is, and who is round it
	readBody( u, loco );
	locate( u );
	scanNeighbours( u );
	if (settleFirstUpdate( u, result, m_firstUpdate )) return result;
	followLeader( u );
	readLaneChange( u );

	// its stop point
	claimPlace( u );
	fillFromBack( u );
	if (driveToPlace( u, result )) return result;

	// its lane
	chooseLane( u );
	setLateralAim( u );
	measureRest( u );

	// its speed
	governSpeed( u );
	yieldAbreast( u );
	followAhead( u );
	joinFromOutside( u );
	keepRoadClear( u );
	holdBeforeGround( u );
	answerContact( u );

	// the ends of the channel move
	if (goRoundOutsider( u, result )) return result;
	measureAcceptedArea( u );
	if (parkOrLeave( u, result )) return result;
	if (arrive( u, result )) return result;

	// the command to the locomotor
	if (aimGoalPoint( u, result )) return result;
	commandSpeed( u );
	driveLocomotor( u );
	logTick( u );
	if (Object *enemy = enemyWhileHeldUp( u ))
	{
		ai->setChannelHeldUp( 0 );
		getMachine()->setGoalObject( enemy );
		static_cast<AIStateMachine *>( getMachine() )->setTemporaryState( AI_ATTACK_OBJECT, HELD_FIGHT_FRAMES );
	}
	return STATE_CONTINUE;
}

// ---------------------------------------------------------------------------------------------------
void AIChannelMoveState::crc( Xfer *xfer )
{
}

void AIChannelMoveState::xfer( Xfer *xfer )
{
	XferVersion cv = 2;
	XferVersion v = cv;
	xfer->xferVersion( &v, cv );
	// the per-unit channel state lives in AIUpdateInterface and is xferred there
	if (v >= 2)
		xfer->xferBool( &m_firstUpdate );
	else if (xfer->getXferMode() == XFER_LOAD)
		m_firstUpdate = FALSE;
}

void AIChannelMoveState::loadPostProcess()
{
}
