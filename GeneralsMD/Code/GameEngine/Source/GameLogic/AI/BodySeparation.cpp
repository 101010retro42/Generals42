/*
**  Keeping two vehicles from occupying the same ground.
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

// Retro42 group movement, layer 0: no two vehicles occupy the same ground.
//
// Nothing else in this engine guarantees that. PhysicsUpdate returns before its separation force
// for anything with an AI ("AI objects move under their own initiative, not by getting bounced"),
// and what both movement paths do on contact is cap SPEED — which cannot undo an overlap that has
// already happened, and says nothing at all about a body arriving from the side. The pathfinder's
// cell reservation is a constraint on where a PATH may be planned, on a grid coarser than a tank;
// two bodies in legally reserved cells still overlap. Measured on a 144-unit order, bodies were
// inside each other on most frames in every configuration, up to two tanks one world unit apart.
//
// So this runs once a frame, after every module has moved its object and before the partition is
// rebuilt, and moves overlapping bodies apart. It is a POSITION correction, not a force: the
// locomotor cannot overpower it, and it adds no velocity for the chassis to react to. A steering
// rule that fails now costs a scrape instead of two tanks merging, which is what lets the rules
// above it be judged on how they look rather than on whether they are safe.
//
// Deterministic: the object list is walked in its own order, the grid buckets in index order, and
// corrections are accumulated and applied in one pass (so no body sees another's correction
// half-applied). No clock, no RNG, no partition query.

#include "PreRTS.h"	// This must go first in EVERY cpp file in the GameEngine

#include "GameLogic/BodySeparation.h"
#include "GameLogic/UnitStance.h"       // behaviourChangesApply: the one rule for where unit behaviour may change
#include "GameLogic/GameLogic.h"
#include "GameLogic/Object.h"
#include "GameLogic/AI.h"
#include "GameLogic/AIPathfind.h"
#include "GameLogic/Locomotor.h"
#include "GameLogic/TerrainLogic.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Module/PhysicsUpdate.h"
#include "Common/ThingTemplate.h"

#include <math.h>
#include <stdlib.h>
#include <vector>

extern Bool channelMoveUnitIsPassing( ObjectID id );   // AIChannelMove.cpp

namespace
{
	// One body, flattened out of the object list so the resolve pass touches no game state.
	struct SepBody
	{
		Object  *obj;
		Real     x, y;         ///< centre now
		Real     ux, uy;       ///< heading (the box's long axis)
		Real     maj, min;     ///< half length along the heading, half width across it
		Real     reach;        ///< bounding circle: the broad-phase radius
		Real     step;         ///< the furthest this body may be moved in one frame
		Real     invMass;      ///< share of a correction this body takes
		UnsignedInt chan;      ///< the move channel this body belongs to (0: none); same channel = same order
		Real     dx, dy;       ///< accumulated correction
		Int      hits;
		ObjectID partner;   ///< the body of the deepest overlap this frame (probe only)
		Real     deepest;
	};

	// Half-width of a box along an arbitrary direction: the support function of a rectangle.
	inline Real boxReach( const SepBody& b, Real nx, Real ny )
	{
		return b.maj * (Real)fabs( b.ux * nx + b.uy * ny )
		     + b.min * (Real)fabs( -b.uy * nx + b.ux * ny );
	}

	// The smallest push that separates two oriented rectangles (the separating axis theorem: for
	// two boxes it is enough to test the four face normals). Returns false when they are already
	// clear. A circle body is carried as a square box, which over-separates it slightly at the
	// corners; ground vehicles, the case this exists for, are boxes.
	Bool separatingPush( const SepBody& a, const SepBody& b, Real *pnx, Real *pny, Real *pdepth )
	{
		const Real dx = b.x - a.x, dy = b.y - a.y;
		Real bestDepth = 1.0e30f, bestNx = 0.0f, bestNy = 0.0f;
		const Real axes[4][2] = { { a.ux, a.uy }, { -a.uy, a.ux }, { b.ux, b.uy }, { -b.uy, b.ux } };
		for (Int i = 0; i < 4; ++i)
		{
			const Real nx = axes[i][0], ny = axes[i][1];
			const Real proj = dx * nx + dy * ny;
			const Real depth = boxReach( a, nx, ny ) + boxReach( b, nx, ny ) - (Real)fabs( proj );
			if (depth <= 0.0f)
				return false;                     // a gap on this axis: the bodies are clear
			if (depth < bestDepth)
			{
				bestDepth = depth;
				// always point from a to b, so the push signs are unambiguous
				const Real s = (proj < 0.0f) ? -1.0f : 1.0f;
				bestNx = nx * s; bestNy = ny * s;
			}
		}
		*pnx = bestNx; *pny = bestNy; *pdepth = bestDepth;
		return true;
	}

	// Is this body one the separation applies to? Ground vehicles under their own power only: a
	// projectile, an aircraft, a body in a transport or one that is already wreckage has no
	// business being shoved, and an immobile object is not moved by anything. Soldiers walk
	// through one another by the game's own rules, and stand inside one another at a door, a
	// crate or a supply pile.
	// Nor does it apply to a unit the game lets through other units at the moment
	// (canPathThroughUnits: docking at a supply centre or a repair pad, leaving a factory). Several
	// of them are sent to one spot; held apart, they push against one another for good and none
	// of them reaches it.
	Bool separable( const Object *o )
	{
		if (o == nullptr || o->isDestroyed() || o->isEffectivelyDead())
			return false;
		if (!o->isKindOf( KINDOF_VEHICLE ) || o->isKindOf( KINDOF_INFANTRY ))
			return false;
		const AIUpdateInterface *ai = o->getAI();
		if (ai != nullptr && ai->canPathThroughUnits())
			return false;
		if (o->isKindOf( KINDOF_AIRCRAFT ) || o->isKindOf( KINDOF_PROJECTILE ) || o->isKindOf( KINDOF_IMMOBILE ))
			return false;
		if (o->getContainedBy() != nullptr)
			return false;
		if (o->isSignificantlyAboveTerrain())
			return false;
		if (o->testStatus( OBJECT_STATUS_PARACHUTING ))
			return false;
		return true;
	}
}

void separateGroundBodies()
{
	// GENERALS42_NOSEPARATE=1 restores the old behaviour, where nothing kept two bodies apart.
	static const Bool s_off = getenv("GENERALS42_NOSEPARATE") != nullptr;
	if (s_off)
		return;
	// The menu's background battle and the scripted cinematics place their actors where the scene
	// needs them, soldiers inside one another included; moving them apart drags them through it.
	if (!Stance::behaviourChangesApply())
		return;

	std::vector<SepBody> bodies;
	bodies.reserve( 256 );
	Real maxReach = 1.0f;
	for (Object *o = TheGameLogic->getFirstObject(); o != nullptr; o = o->getNextObject())
	{
		if (!separable( o ))
			continue;
		SepBody b;
		b.obj = o;
		const Coord3D *p = o->getPosition();
		const Coord3D *d = o->getUnitDirectionVector2D();
		b.x = p->x; b.y = p->y;
		b.ux = d->x; b.uy = d->y;
		const Real len = (Real)sqrt( b.ux * b.ux + b.uy * b.uy );
		if (len > 0.001f) { b.ux /= len; b.uy /= len; }
		else { b.ux = 1.0f; b.uy = 0.0f; }
		const GeometryInfo &g = o->getGeometryInfo();
		b.maj = g.getMajorRadius();
		b.min = (g.getGeomType() == GEOMETRY_BOX) ? g.getMinorRadius() : g.getMajorRadius();
		b.reach = g.getBoundingCircleRadius();
		// A body is never moved further in one frame than it could have driven there itself: a
		// correction that outruns the vehicle reads as a jump, and a deep overlap (a spawn block,
		// a merge that closed) is better unwound over several frames than snapped apart in one.
		const AIUpdateInterface *ai = o->getAI();
		const Locomotor *loco = ai ? ai->getCurLocomotor() : nullptr;
		b.step = loco ? loco->getMaxSpeedForCondition( o->getBodyModule()->getDamageState() ) : 1.0f;
		if (b.step < 0.1f) b.step = 0.1f;
		// Share by mass, so a tank moves a scout more than the scout moves the tank. A body at
		// rest is not anchored: two units that ended up inside each other both give ground.
		const PhysicsBehavior *ph = o->getPhysics();
		const Real mass = (ph != nullptr && ph->getMass() > 0.01f) ? ph->getMass() : 1.0f;
		b.invMass = 1.0f / mass;
		b.chan = ai ? ai->getChannelID() : 0;
		b.dx = 0.0f; b.dy = 0.0f; b.hits = 0; b.partner = INVALID_ID; b.deepest = 0.0f;
		if (b.reach > maxReach) maxReach = b.reach;
		bodies.push_back( b );
	}
	const Int n = (Int)bodies.size();
	if (n < 2)
		return;

	// Broad phase: a uniform grid whose cell holds any body that could reach into a neighbour.
	// Walked in bucket order so the accumulation order does not depend on where units happen to
	// be; within a bucket the object list's own order is kept.
	const Real cell = 2.0f * maxReach;
	Real minX = bodies[0].x, minY = bodies[0].y, maxX = minX, maxY = minY;
	for (Int i = 1; i < n; ++i)
	{
		if (bodies[i].x < minX) minX = bodies[i].x;
		if (bodies[i].y < minY) minY = bodies[i].y;
		if (bodies[i].x > maxX) maxX = bodies[i].x;
		if (bodies[i].y > maxY) maxY = bodies[i].y;
	}
	const Int cols = (Int)((maxX - minX) / cell) + 1;
	const Int rows = (Int)((maxY - minY) / cell) + 1;
	std::vector< std::vector<Int> > grid;
	grid.resize( (size_t)cols * (size_t)rows );
	for (Int i = 0; i < n; ++i)
	{
		const Int cx = (Int)((bodies[i].x - minX) / cell);
		const Int cy = (Int)((bodies[i].y - minY) / cell);
		grid[(size_t)cy * (size_t)cols + (size_t)cx].push_back( i );
	}

	Int pairs = 0;
	for (Int cy = 0; cy < rows; ++cy)
	{
		for (Int cx = 0; cx < cols; ++cx)
		{
			const std::vector<Int> &here = grid[(size_t)cy * (size_t)cols + (size_t)cx];
			if (here.empty())
				continue;
			// this cell and the four after it in reading order: every pair is visited once
			for (Int k = 0; k < 5; ++k)
			{
				static const Int OX[5] = { 0, 1, -1, 0, 1 };
				static const Int OY[5] = { 0, 0,  1, 1, 1 };
				const Int nx = cx + OX[k], ny = cy + OY[k];
				if (nx < 0 || ny < 0 || nx >= cols || ny >= rows)
					continue;
				const std::vector<Int> &there = grid[(size_t)ny * (size_t)cols + (size_t)nx];
				if (there.empty())
					continue;
				const Bool sameCell = (k == 0);
				for (size_t ai = 0; ai < here.size(); ++ai)
				{
					for (size_t bi = sameCell ? ai + 1 : 0; bi < there.size(); ++bi)
					{
						SepBody &A = bodies[here[ai]];
						SepBody &B = bodies[there[bi]];
						const Real ddx = B.x - A.x, ddy = B.y - A.y;
						const Real reach = A.reach + B.reach;
						if (ddx * ddx + ddy * ddy >= reach * reach)
							continue;
						// A pair the game means to overlap is left alone: a tank driving over
						// infantry is a crush, and holding the two apart would stop it happening
						// at all. This is the same test the physics uses before its own bounce.
						if (A.obj->canCrushOrSquish( B.obj, TEST_CRUSH_ONLY )
							|| B.obj->canCrushOrSquish( A.obj, TEST_CRUSH_ONLY ))
							continue;
						// A unit passing through a standstill (GENERALS42_UNSTICK) is left alone, and so is
						// whatever it passes through.
						if (channelMoveUnitIsPassing( A.obj->getID() ) || channelMoveUnitIsPassing( B.obj->getID() ))
							continue;
						Real pnx, pny, depth;
						if (!separatingPush( A, B, &pnx, &pny, &depth ))
							continue;
						// Coincident centres have no direction to push along; fall back to the
						// long axis of the first body so the pair still comes apart.
						if (depth > reach)
							depth = reach;
						// (A skin was measured here: an overlap up to 1, 2 or 3 units deep left alone and a
						// deeper one corrected only down to that. The units that are moved back and forth
						// in a standing queue were as many as before, and more units ended outside the
						// destination's radius. Not kept: that movement is not made of small overlaps.)
						const Real share = A.invMass + B.invMass;
						Real fa = (share > 0.0f) ? (A.invMass / share) : 0.5f;
						// Two members of the same order follow the road: an overlap IN LINE (the
						// separating axis lies along the pair's travel) is resolved by the body
						// BEHIND alone, moved away from the one ahead — a tank that caught up gives
						// way, the one ahead is not shoved forward. Only a pair ABREAST (the axis
						// lies across the travel) splits the correction. The symmetric split moved
						// a third of all corrections sideways and shoved the front body forward in
						// another third, and two thirds of the contact the eye reads as "merging"
						// was that displacement, commanded by no rule. Pairs with an outsider, or
						// across orders, keep the split. Pushes fall by up to half, but the rear
						// bodies' yielding runs back through a packed block as a compression wave
						// that the eye sees as tanks sliding backwards. GENERALS42_SEPROAD=1 turns
						// it on; the default is the split.
						static const Bool s_road = getenv("GENERALS42_SEPROAD") != nullptr;
						if (s_road && A.chan != 0 && A.chan == B.chan)
						{
							Real ux = A.ux + B.ux, uy = A.uy + B.uy;
							const Real ul = (Real)sqrt( ux * ux + uy * uy );
							if (ul > 0.001f)
							{
								ux /= ul; uy /= ul;
								const Real along = pnx * ux + pny * uy;      // the axis points from A to B
								const Real across = -pnx * uy + pny * ux;
								if ((Real)fabs( along ) >= (Real)fabs( across ))
									fa = (along > 0.0f) ? 1.0f : 0.0f;       // B ahead: A yields; else B yields
							}
						}
						A.dx -= pnx * depth * fa;       A.dy -= pny * depth * fa;
						B.dx += pnx * depth * (1.0f - fa); B.dy += pny * depth * (1.0f - fa);
						++A.hits; ++B.hits;
						if (depth > A.deepest) { A.deepest = depth; A.partner = B.obj->getID(); }
						if (depth > B.deepest) { B.deepest = depth; B.partner = A.obj->getID(); }
						++pairs;
					}
				}
			}
		}
	}

	Int moved = 0;
	Pathfinder *pf = TheAI->pathfinder();
	for (Int i = 0; i < n; ++i)
	{
		SepBody &b = bodies[i];
		if (b.hits == 0)
			continue;
		// The corrections from several neighbours are AVERAGED, not added. A body wedged between
		// three others is asked by each of them to move the whole way clear of that one; adding
		// those answers moves it three times as far as any of them wanted and it shoots out the
		// far side, to be pushed back next frame. The average is the compromise all three are
		// asking for, and it converges in a few frames instead of ringing.
		Real mx = b.dx / (Real)b.hits, my = b.dy / (Real)b.hits;
		const Real m = (Real)sqrt( mx * mx + my * my );
		if (m < 0.0001f)
			continue;
		if (m > b.step)
		{
			mx *= b.step / m;
			my *= b.step / m;
		}
		// Take away the part of the velocity that drives straight back into the body we just moved
		// clear of. Without this the correction and the locomotor fight every frame — pushed out,
		// drives back in, pushed out again — and the chassis reads that as nodding. This is what
		// an inelastic contact does: it removes the approach, it does not add a bounce. Nothing
		// else about the velocity is touched, so a body squeezed sideways keeps driving forward.
		// GENERALS42_NOSEPVEL=1 leaves the velocity alone (the position correction only).
		Real vBefore = 0.0f;
		{
			static const Bool s_noVel = getenv("GENERALS42_NOSEPVEL") != nullptr;
			PhysicsBehavior *ph = b.obj->getPhysics();
			if (ph != nullptr)
				vBefore = ph->getVelocityMagnitude();
			if (!s_noVel && ph != nullptr)
			{
				const Real nx = mx / m, ny = my / m;      // unit vector out of the neighbour
				const Coord3D *v = ph->getVelocity();
				const Real into = v->x * nx + v->y * ny;
				if (into < 0.0f)
				{
					Coord3D dv;
					dv.x = -into * nx; dv.y = -into * ny; dv.z = 0.0f;
					ph->addVelocityAndRefresh( &dv );   // the cached magnitude must follow the change
				}
			}
		}
		Coord3D np = *b.obj->getPosition();
		np.x += mx;
		np.y += my;
		// Never pushed into ground the unit could not have driven into: better a body that stays
		// overlapped for a frame than one standing inside a cliff.
		const AIUpdateInterface *ai = b.obj->getAI();
		if (ai != nullptr)
		{
			PathfindCell *c = pf ? pf->getCell( b.obj->getLayer(), &np ) : nullptr;
			if (c == nullptr || !pf->validMovementPosition( b.obj->getCrusherLevel() > 0,
					ai->getLocomotorSet().getValidSurfaces(), c ))
				continue;
		}
		np.z = TheTerrainLogic->getLayerHeight( np.x, np.y, b.obj->getLayer() );
		b.obj->setPosition( &np );
		++moved;
#ifdef SAGE_TEST_HOOKS
		// GENERALS42_SEPLOG: every body the pass moved, with its speed before the pass — a body at
		// rest that keeps being moved is being shoved by something that drives into it.
		{
			static const Bool s_sm = getenv("GENERALS42_SEPLOG") != nullptr;
			if (s_sm)
			{
				// the move's direction against the body's own heading: along = the share pushed
				// back or forward, across = the share pushed sideways
				const Coord3D *hd = b.obj->getUnitDirectionVector2D();
				fprintf(stderr, "[SEPMOVE] f%d id=%d m=%.2f v=%.2f hits=%d along=%.2f across=%.2f with=%d\n", TheGameLogic->getFrame(), (Int)b.obj->getID(), m, vBefore, b.hits,
					mx * hd->x + my * hd->y, -mx * hd->y + my * hd->x, (Int)b.partner);
			}
		}
#endif
	}

#ifdef SAGE_TEST_HOOKS
	// GENERALS42_SEPLOG=<interval>: how much work the pass is doing, on the interval.
	{
		static const Int s_iv = getenv("GENERALS42_SEPLOG") ? atoi(getenv("GENERALS42_SEPLOG")) : 0;
		if (s_iv > 0 && (TheGameLogic->getFrame() % s_iv) == 0)
			fprintf(stderr, "[SEP] f%d bodies=%d overlapping=%d moved=%d\n",
				TheGameLogic->getFrame(), n, pairs, moved);
	}
#endif
}
