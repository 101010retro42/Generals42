/*
**  The channel: the shared route of a group move.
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

// Retro42 group movement: the channel builder. See GroupChannel.h for what a channel is.

#include "PreRTS.h"	// This must go first in EVERY cpp file in the GameEngine

#include "GameLogic/GroupChannel.h"
#include "GameLogic/AI.h"
#include "GameLogic/AIPathfind.h"
#include "GameLogic/GameLogic.h"
#include "Common/Xfer.h"

#include <algorithm>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

const Real GroupChannel::SAMPLE_STEP = 2.0f * PATHFIND_CELL_SIZE_F;
const Real GroupChannel::FUNNEL_SLOPE = 0.41421356f;   // tan(PI/8)

// Packing density of a resting army relative to a perfect hexagonal packing (pi / (2*sqrt(3)) of
// the plane). Units brake onto a 10wu grid and stop short of contact, so they never reach the
// ideal; 0.7 of it is the observed density of a settled blob.
static const Real PACKING_OF_HEX = 0.7f;
static const Real HEX_DENSITY    = 0.9069f;   // pi / (2*sqrt(3))

GroupChannel::GroupChannel() : m_probeHalf(0.0f), m_footprint(0.0f), m_surfaces(0), m_crusher(false), m_routeEndS(0.0f)
{
}

void GroupChannel::clear()
{
	m_samples.clear();
	m_spans.clear();
	m_probeHalf = 0.0f;
	m_footprint = 0.0f;
}

Real GroupChannel::footprintRadiusFor( Real unitDiameter, Int memberCount )
{
	if (memberCount < 1 || unitDiameter <= 0.0f)
		return 0.0f;
	// area of N discs of diameter d, divided by the achieved packing density, as one disc
	const Real discArea = (Real)PI * 0.25f * unitDiameter * unitDiameter;
	const Real blobArea = discArea * (Real)memberCount / (HEX_DENSITY * PACKING_OF_HEX);
	return (Real)sqrt( blobArea / (Real)PI );
}

Real GroupChannel::probeSide( const Coord3D *from, Real nx, Real ny, PathfindLayerEnum layer,
							  LocomotorSurfaceTypeMask surfaces, Bool crusher, Real maxDist ) const
{
	Pathfinder *pf = TheAI->pathfinder();
	// Step one cell at a time along the normal; the first cell the locomotor cannot enter ends
	// the clear ground. The centre cell itself is not counted (it is the route).
	Real clearDist = 0.0f;
	for (Real d = PATHFIND_CELL_SIZE_F; d <= maxDist; d += PATHFIND_CELL_SIZE_F)
	{
		Coord3D p;
		p.x = from->x + nx * d;
		p.y = from->y + ny * d;
		p.z = from->z;
		PathfindCell *cell = pf->getCell( layer, &p );
		if (cell == nullptr || !pf->validMovementPosition( crusher, surfaces, cell ))
			break;
		clearDist = d;
	}
	return clearDist;
}

// A vertex of the route after simplification.
struct RouteVertex
{
	Coord3D pos;
	PathfindLayerEnum layer;
	Bool gentle = false;   ///< a point of a shift's slope on a straight run, not a corner of the route
};

// One piece of the centreline: a straight run, or the arc of a fillet.
struct CentrePiece
{
	Bool    arc;
	Real    len;        ///< arc length of the piece
	Coord3D a;          ///< straight: start point. arc: the centre of the circle
	Coord2D dir;        ///< straight: unit direction. arc: unit direction of travel where the arc starts
	Coord2D rad;        ///< arc: vector from the centre to the point where the arc starts
	Real    sign;       ///< arc: +1 turning left, -1 turning right
	Real    radius;     ///< arc: the fillet radius
	Int     vert;       ///< the route vertex the piece runs to (straight) or rounds (arc)
	PathfindLayerEnum layerA, layerB;
};

static void piecePoint( const CentrePiece &pc, Real along, Coord3D *pos, Coord2D *dir )
{
	if (!pc.arc)
	{
		pos->x = pc.a.x + pc.dir.x * along;
		pos->y = pc.a.y + pc.dir.y * along;
		pos->z = pc.a.z;
		*dir = pc.dir;
		return;
	}
	const Real phi = pc.sign * along / pc.radius;
	const Real c = WWMath::CosTrig( phi ), s = WWMath::SinTrig( phi );
	pos->x = pc.a.x + pc.rad.x * c - pc.rad.y * s;
	pos->y = pc.a.y + pc.rad.x * s + pc.rad.y * c;
	pos->z = pc.a.z;
	dir->x = pc.dir.x * c - pc.dir.y * s;
	dir->y = pc.dir.x * s + pc.dir.y * c;
}

// A chord is clear when the locomotor can drive it with half a unit's width to spare on each side.
static Bool chordClear( const GroupChannel &ch, const Coord3D &a, const Coord3D &b, PathfindLayerEnum layer, Real h )
{
	if (!ch.lineClear( a, b, layer ))
		return false;
	Real nx = -(b.y - a.y), ny = b.x - a.x;
	const Real nl = (Real)sqrt( nx * nx + ny * ny );
	if (nl < 0.001f || h <= 0.0f)
		return true;
	nx *= h / nl; ny *= h / nl;
	Coord3D a2 = a, b2 = b;
	a2.x += nx; a2.y += ny; b2.x += nx; b2.y += ny;
	if (!ch.lineClear( a2, b2, layer )) return false;
	a2.x -= 2.0f * nx; a2.y -= 2.0f * ny; b2.x -= 2.0f * nx; b2.y -= 2.0f * ny;
	return ch.lineClear( a2, b2, layer );
}

// The narrowest clear ground to the left and right of the polyline v[a..b], measured perpendicular
// to each segment every SAMPLE_STEP, the way the channel measures its samples.
static void minClearAlong( const GroupChannel &ch, const std::vector<RouteVertex> &v, Int a, Int b,
						   Real *minLeft, Real *minRight )
{
	*minLeft = 1.0e9f; *minRight = 1.0e9f;
	for (Int i = a; i < b; ++i)
	{
		const Coord3D &A = v[i].pos, &B = v[i + 1].pos;
		Coord2D d; d.x = B.x - A.x; d.y = B.y - A.y;
		const Real len = (Real)sqrt( d.x * d.x + d.y * d.y );
		if (len < 0.001f) continue;
		d.x /= len; d.y /= len;
		for (Real along = 0.0f; along <= len; along += GroupChannel::SAMPLE_STEP)
		{
			Coord3D p; p.x = A.x + d.x * along; p.y = A.y + d.y * along; p.z = A.z;
			Real l, r;
			ch.probeClear( p, d, v[i].layer, &l, &r );
			if (l < *minLeft) *minLeft = l;
			if (r < *minRight) *minRight = r;
		}
	}
}

// Ramer-Douglas-Peucker over verts[a..b], all on one layer: the vertices between a and b are dropped
// when none is further than eps from the chord, the chord is clear ground, and the chord is as clear
// on each side as the route it replaces, within one probe cell (the probe's own resolution), so that
// simplifying never makes a narrows where the pathfinder's route had none. Otherwise the furthest
// vertex is kept and both halves are simplified in turn.
static void simplifyRange( const GroupChannel &ch, const std::vector<RouteVertex> &v, Int a, Int b,
						   Real eps, Real h, std::vector<Bool> &keep )
{
	if (b - a < 2)
		return;
	const Coord3D &A = v[a].pos, &B = v[b].pos;
	const Real ex = B.x - A.x, ey = B.y - A.y;
	const Real el = (Real)sqrt( ex * ex + ey * ey );
	Int farAt = a + 1;
	Real farD = -1.0f;
	for (Int i = a + 1; i < b; ++i)
	{
		const Real dx = v[i].pos.x - A.x, dy = v[i].pos.y - A.y;
		const Real d = (el < 0.001f) ? (Real)sqrt( dx * dx + dy * dy ) : (Real)fabs( dx * ey - dy * ex ) / el;
		if (d > farD) { farD = d; farAt = i; }
	}
	if (farD <= eps && chordClear( ch, A, B, v[a].layer, h ))
	{
		std::vector<RouteVertex> chord( 2 );
		chord[0] = v[a]; chord[1] = v[b]; chord[1].layer = v[a].layer;
		Real routeL, routeR, chordL, chordR;
		minClearAlong( ch, v, a, b, &routeL, &routeR );
		minClearAlong( ch, chord, 0, 1, &chordL, &chordR );
		const Bool drop = chordL + PATHFIND_CELL_SIZE_F >= routeL && chordR + PATHFIND_CELL_SIZE_F >= routeR;
#ifdef SAGE_TEST_HOOKS
		if (getenv("GENERALS42_GROUPLOG"))
			fprintf(stderr, "[RDP] a=%d b=%d n=%d farD=%.0f route=%.0f/%.0f chord=%.0f/%.0f %s\n", a, b, b - a - 1, farD, routeL, routeR, chordL, chordR, drop ? "DROP" : "keep");
#endif
		if (drop)
			return;   // every vertex between a and b is dropped
	}
	keep[farAt] = true;
	simplifyRange( ch, v, a, farAt, eps, h, keep );
	simplifyRange( ch, v, farAt, b, eps, h, keep );
}

static void simplifyRoute( const GroupChannel &ch, std::vector<RouteVertex> &verts, Real eps, Real h )
{
	const Int n = (Int)verts.size();
	if (n < 3)
		return;
	// The ends stay, and so does every vertex at a layer change (the segment that climbs onto a
	// bridge is kept as the pathfinder laid it).
	std::vector<Bool> keep( n, false );
	keep[0] = true; keep[n - 1] = true;
	for (Int i = 1; i < n; ++i)
		if (verts[i].layer != verts[i - 1].layer) { keep[i - 1] = true; keep[i] = true; }
	Int a = 0;
	for (Int i = 1; i < n; ++i)
	{
		if (!keep[i]) continue;
		simplifyRange( ch, verts, a, i, eps, h, keep );
		a = i;
	}
	std::vector<RouteVertex> out;
	out.reserve( n );
	for (Int i = 0; i < n; ++i)
		if (keep[i]) out.push_back( verts[i] );
	verts.swap( out );
}

// How far the route is to be moved sideways at each of its samples, up to the route's end, so
// that the army has room on both sides (positive: to the left). Each sample asks for a shift
// (below); the shifts are smoothed over a few samples, and are zero at the route's end, which
// stays on the click, and up to sStart, the ground the army stands on when the order is given:
// its members are placed in the channel where they stand. Returns false when no sample asks for
// a shift of a cell or more.
static Bool routeShifts( const GroupChannel &ch, Real sStart, std::vector<Real> &off )
{
	const Int n = ch.sampleCount();
	const Real probeHalf = ch.probeHalfWidth();
	Int endI = n - 1;
	for (Int i = 0; i < n; ++i)
		if (ch.sample( i ).s >= ch.routeEndS() - 0.01f) { endI = i; break; }
	if (endI < 2)
		return false;
	const Int m = endI + 1;
	// The room wanted on each side. A column on the march is about as wide as the settled army's
	// radius, and no wider than the narrowest ground it has come through: its members keep their
	// lanes, so past a narrows the column stays as narrow as that, and room beyond it is not used.
	std::vector<Real> want( m, 0.0f );
	{
		Real least = 0.5f * ch.footprintRadius();
		for (Int i = 0; i < m; ++i)
		{
			const Real half = 0.5f * (ch.sample( i ).left + ch.sample( i ).right);
			if (half < least) least = half;
			want[i] = least;
		}
	}
	// The free ground across the route over a stretch of it, as one straight strip: from the
	// nearest wall on the right to the nearest wall on the left within the stretch. Obstacles that
	// alternate from side to side leave a strip round the route itself and ask for nothing; a wall
	// that stays on one side leaves a strip beside the route, and the line is asked into it until
	// the near wall is the wanted room away, or to the strip's middle if it is narrower.
	const Int reach = (Int)(ch.footprintRadius() / GroupChannel::SAMPLE_STEP) + 1;
	off.assign( m, 0.0f );
	Bool any = false;
	for (Int i = 0; i < m; ++i)
	{
		Real hi = probeHalf, lo = -probeHalf;
		for (Int k = -reach; k <= reach; ++k)
		{
			const Int j = i + k;
			if (j < 0 || j >= n) continue;
			if (ch.sample( j ).left < hi)   hi = ch.sample( j ).left;
			if (-ch.sample( j ).right > lo) lo = -ch.sample( j ).right;
		}
		Real o = 0.0f;
		if (lo + want[i] <= hi - want[i])
		{
			if (o < lo + want[i]) o = lo + want[i];
			if (o > hi - want[i]) o = hi - want[i];
		}
		else
			o = 0.5f * (lo + hi);
		off[i] = o;
		if ((Real)fabs( o ) >= PATHFIND_CELL_SIZE_F) any = true;
	}
	if (!any)
		return false;
	// A shift is reached and left at a gentle slope, half the steering slope, so the line stays
	// close to straight: it begins ahead of the wall that asks for it, is bounded by the room on
	// the side it moves into, and where that bound cuts it short it is given up at the same slope.
	const Real slope = 0.5f * GroupChannel::FUNNEL_SLOPE;
	std::vector<Real> part[2];
	for (Int side = 0; side < 2; ++side)
	{
		std::vector<Real> &v = part[side];
		v.assign( m, 0.0f );
		for (Int i = 0; i < m; ++i)
			v[i] = side == 0 ? (off[i] > 0.0f ? off[i] : 0.0f) : (off[i] < 0.0f ? -off[i] : 0.0f);
		for (Int i = 1; i < m; ++i)
		{
			const Real fall = (ch.sample( i ).s - ch.sample( i - 1 ).s) * slope;
			if (v[i - 1] - fall > v[i]) v[i] = v[i - 1] - fall;
		}
		for (Int i = m - 2; i >= 0; --i)
		{
			const Real fall = (ch.sample( i + 1 ).s - ch.sample( i ).s) * slope;
			if (v[i + 1] - fall > v[i]) v[i] = v[i + 1] - fall;
		}
		// The room on the side moved into bounds the shift. Ground narrower than the army's
		// footprint radius allows none: a bend there, however slight, costs width where there
		// is least of it. The tightest bound within the smoothing's reach holds on both sides
		// of it, so the line is the route itself in a narrows and up to it.
		std::vector<Real> most( m, 0.0f );
		for (Int i = 0; i < m; ++i)
		{
			const GroupChannelSample &p = ch.sample( i );
			if (p.left + p.right < ch.footprintRadius())
				continue;
			Real half = 0.5f * (p.left + p.right);
			if (half > want[i]) half = want[i];
			most[i] = (side == 0 ? p.left : p.right) - half;
			if (most[i] < 0.0f) most[i] = 0.0f;
		}
		for (Int i = 0; i < m; ++i)
		{
			Real least = most[i];
			for (Int k = -8; k <= 8; ++k)
			{
				const Int j = i + k;
				if (j >= 0 && j < m && most[j] < least) least = most[j];
			}
			if (v[i] > least) v[i] = least;
		}
		for (Int i = 1; i < m; ++i)
		{
			const Real rise = (ch.sample( i ).s - ch.sample( i - 1 ).s) * slope;
			if (v[i] > v[i - 1] + rise) v[i] = v[i - 1] + rise;
		}
		for (Int i = m - 2; i >= 0; --i)
		{
			const Real rise = (ch.sample( i + 1 ).s - ch.sample( i ).s) * slope;
			if (v[i] > v[i + 1] + rise) v[i] = v[i + 1] + rise;
		}
	}
	for (Int i = 0; i < m; ++i)
		off[i] = part[0][i] - part[1][i];
	const Real sEnd = ch.sample( endI ).s;
	const Real easeLen = 4.0f * GroupChannel::SAMPLE_STEP;
	for (Int pass = 0; pass < 2; ++pass)
	{
		std::vector<Real> sm( m, 0.0f );
		for (Int i = 0; i < m; ++i)
		{
			Real sum = 0.0f;
			for (Int k = -4; k <= 4; ++k)
			{
				Int j = i + k;
				if (j < 0) j = 0;
				sum += (j < m) ? off[j] : 0.0f;
			}
			sm[i] = sum / 9.0f;
		}
		off.swap( sm );
	}
	for (Int i = 0; i < m; ++i)
	{
		// zero at the route's end and over the ground the army stands on, reached with no kink
		Real d = sEnd - ch.sample( i ).s;
		if (ch.sample( i ).s - sStart < d) d = ch.sample( i ).s - sStart;
		if (d < 0.0f) d = 0.0f;
		const Real lim = slope * d * d / (d + easeLen);
		if (off[i] > lim)  off[i] = lim;
		if (off[i] < -lim) off[i] = -lim;
	}
	return true;
}

Bool GroupChannel::build( Path *route, LocomotorSurfaceTypeMask surfaces, Bool crusher,
						  Real unitDiameter, Int memberCount, Path *lead, const Coord3D *leadJoin )
{
	clear();
	if (route == nullptr)
		return false;
	m_surfaces = surfaces;
	m_crusher = crusher;
	Pathfinder *pf = TheAI->pathfinder();

	// The optimised chain is the line-of-sight polyline; the raw chain is one node per cell.
	std::vector<RouteVertex> verts;
	// A lead path, when given, is the way from the army's rearmost member to the route's first
	// node; its vertices come first, so the channel begins behind every member and runs through
	// the route's first node as before. The corner where the two meet is filleted like any other.
	if (lead != nullptr)
	{
		for (const PathNode *n = lead->getFirstNode(); n != nullptr; n = n->getNextOptimized())
		{
			RouteVertex v;
			v.pos = *n->getPosition();
			v.layer = n->getLayer();
			if (!verts.empty())
			{
				const Real dx = v.pos.x - verts.back().pos.x, dy = v.pos.y - verts.back().pos.y;
				if (dx * dx + dy * dy < 0.001f * 0.001f)
					continue;
			}
			verts.push_back( v );
		}
	}
	// Where the lead ends at a place ON the route beyond its first node (leadJoin), the route is
	// taken from that place on: its nodes up to the segment the place lies on are left out. The
	// lead to the first node, followed by the route out of it, turns back on itself wherever the
	// way from the rear reaches that node from the far side.
	const PathNode *firstRouteNode = route->getFirstNode();
	if (lead != nullptr && leadJoin != nullptr && !verts.empty())
	{
		const PathNode *bestEnd = nullptr;
		Real bestD2 = 1.0e30f;
		for (const PathNode *n = route->getFirstNode(); n != nullptr && n->getNextOptimized() != nullptr; n = n->getNextOptimized())
		{
			const Coord3D &a = *n->getPosition();
			const Coord3D &b = *n->getNextOptimized()->getPosition();
			const Real ex = b.x - a.x, ey = b.y - a.y;
			const Real el2 = ex * ex + ey * ey;
			Real u = el2 > 0.0001f ? ((leadJoin->x - a.x) * ex + (leadJoin->y - a.y) * ey) / el2 : 0.0f;
			if (u < 0.0f) u = 0.0f;
			if (u > 1.0f) u = 1.0f;
			const Real px = a.x + u * ex - leadJoin->x, py = a.y + u * ey - leadJoin->y;
			const Real d2 = px * px + py * py;
			if (d2 < bestD2) { bestD2 = d2; bestEnd = n->getNextOptimized(); }
		}
		if (bestEnd != nullptr)
			firstRouteNode = bestEnd;
	}
	for (const PathNode *n = firstRouteNode; n != nullptr; n = n->getNextOptimized())
	{
		RouteVertex v;
		v.pos = *n->getPosition();
		v.layer = n->getLayer();
		if (!verts.empty())
		{
			const Real dx = v.pos.x - verts.back().pos.x, dy = v.pos.y - verts.back().pos.y;
			if (dx * dx + dy * dy < 0.001f * 0.001f)
				continue;
		}
		verts.push_back( v );
	}
	if (verts.size() < 2)
		return false;

	m_footprint = footprintRadiusFor( unitDiameter, memberCount );
	// Probe to twice the footprint: ground beyond that cannot be used by this army, and a
	// channel reported as "at least 2R" is already known to be unconstrained.
	m_probeHalf = 2.0f * m_footprint;
	if (m_probeHalf < 5.0f * PATHFIND_CELL_SIZE_F)
		m_probeHalf = 5.0f * PATHFIND_CELL_SIZE_F;
	const Real h = 0.5f * unitDiameter;

	// The pathfinder's chain is drawn for ONE vehicle: it skirts a building by a cell or two, and
	// its corners sit on obstacle corners. Sampled as it is, each kink of such a jog reads as a
	// corner and caps the inside width to the sample step over 2 sin(theta/2), which is not the
	// ground but the sampling. The route is simplified first: a vertex is dropped when the chord
	// that replaces it stays within the army's own footprint of the original and is clear ground
	// a unit's width wide, so a jog vanishes and a real corner, whose chord cuts the inside wall,
	// stays. GENERALS42_NOFILLET=1 keeps the chain and its kinks as the pathfinder laid them.
	static const Bool s_noFillet = getenv("GENERALS42_NOFILLET") != nullptr;
	if (!s_noFillet)
		simplifyRoute( *this, verts, m_footprint, h );

	// The route is the shortest way for one vehicle, so it runs along the inside of every corner
	// and along every wall it passes: the army's lanes then exist on one side of it only. The
	// channel is laid on the route first; where its samples show a wall that stays on one side,
	// the route's corners are moved off it and the channel is laid again on the moved route.
	static const Bool s_noCentre = channelRuleOff( "centre" );
	std::vector<Real> capL, capR;   // per-sample caps on the clear width (the fillet's inside radius)
	for (Int pass = 0; pass < 2; ++pass)
	{
		m_samples.clear();
		capL.clear();
		capR.clear();
		// The route starts at the centre vehicle, but the army stands around and behind it. Extend
		// the channel backward from the first node, along the first segment's direction, by the
		// order's footprint diameter (as far as the ground allows), so every member starts inside it.
		Real sTotal = 0.0f;
		{
			const Coord3D &a = verts[0].pos;
			const Coord3D &b = verts[1].pos;
			Real ux = b.x - a.x, uy = b.y - a.y;
			const Real len0 = (Real)sqrt( ux * ux + uy * uy );
			if (len0 > 0.001f)
			{
				ux /= len0; uy /= len0;
				const PathfindLayerEnum layer = verts[0].layer;
				Int back = 0;
				const Int maxBack = (Int)(2.0f * m_footprint / SAMPLE_STEP);
				for (Int k = 1; k <= maxBack; ++k)
				{
					Coord3D c;
					c.x = a.x - ux * SAMPLE_STEP * (Real)k;
					c.y = a.y - uy * SAMPLE_STEP * (Real)k;
					c.z = a.z;
					PathfindCell *cell = pf->getCell( layer, &c );
					if (cell == nullptr || !pf->validMovementPosition( crusher, surfaces, cell ))
						break;
					back = k;
				}
				for (Int k = back; k >= 1; --k)
				{
					GroupChannelSample smp;
					smp.center.x = a.x - ux * SAMPLE_STEP * (Real)k;
					smp.center.y = a.y - uy * SAMPLE_STEP * (Real)k;
					smp.center.z = a.z;
					smp.dir.x = ux;      smp.dir.y = uy;
					smp.normal.x = -uy;  smp.normal.y = ux;
					smp.s = sTotal;
					smp.layer = layer;
					smp.left  = probeSide( &smp.center,  smp.normal.x,  smp.normal.y, layer, surfaces, crusher, m_probeHalf );
					smp.right = probeSide( &smp.center, -smp.normal.x, -smp.normal.y, layer, surfaces, crusher, m_probeHalf );
					m_samples.push_back( smp );
					capL.push_back( m_probeHalf ); capR.push_back( m_probeHalf );
					sTotal += SAMPLE_STEP;
				}
			}
		}

		const Real sRouteStart = sTotal;   // arc length of the route's first vertex
		const Int firstSample = (Int)m_samples.size();
		// The centreline: straight runs between the vertices, and at each corner a FILLET, the
		// circular arc tangent to both segments. Its radius is bound by the ground: the inside
		// clearance c_in is probed from the vertex along the inside bisector, and the centre of the
		// arc is put half a unit short of the obstacle on that line, R_f = (c_in - h) cos(theta/2),
		// never above the army's footprint radius and never taking more than half of either
		// adjacent segment (tangent length R_f tan(theta/2)). Every lateral line of the arc passes
		// through the centre, so the lanes converge at t = -R_f on the inside, whatever the sample
		// step; that is the inside cap, by construction. A corner whose arc would cross impassable
		// ground is tried at half the radius, twice, then left as a kink for the fold clamp below.
		std::vector<CentrePiece> pieces;
		std::vector<Real> tanLen( verts.size(), 0.0f );   // per vertex, the tangent length of its fillet
		{
			const Int n = (Int)verts.size();
			Coord3D cursor = verts[0].pos;
			PathfindLayerEnum cursorLayer = verts[0].layer;
			for (Int i = 1; i < n; ++i)
			{
				const Coord3D &V = verts[i].pos;
				Bool filleted = false;
				if (!s_noFillet && i + 1 < n && verts[i - 1].layer == verts[i].layer && verts[i + 1].layer == verts[i].layer)
				{
					Real d1x = V.x - verts[i - 1].pos.x, d1y = V.y - verts[i - 1].pos.y;
					Real d2x = verts[i + 1].pos.x - V.x, d2y = verts[i + 1].pos.y - V.y;
					const Real len1 = (Real)sqrt( d1x * d1x + d1y * d1y );
					const Real len2 = (Real)sqrt( d2x * d2x + d2y * d2y );
					d1x /= len1; d1y /= len1; d2x /= len2; d2y /= len2;
					const Real dot = d1x * d2x + d1y * d2y;
					const Real cross = d1x * d2y - d1y * d2x;
					if (dot < 0.9999f && dot > -0.9999f)
					{
						const Real theta = WWMath::ACosTrig( dot );
						const Real cosHalf = WWMath::CosTrig( 0.5f * theta );
						const Real tanHalf = WWMath::TanTrig( 0.5f * theta );
						Real bx = d2x - d1x, by = d2y - d1y;
						const Real bl = (Real)sqrt( bx * bx + by * by );
						bx /= bl; by /= bl;
						const Real cIn = probeSide( &V, bx, by, verts[i].layer, surfaces, crusher, m_probeHalf );
						Real rf = (cIn - h) * cosHalf;
						// A point of a shift's slope is a bend of a few degrees, and its arc is as wide as
						// the ground allows: held to the footprint radius it would cap the inside width
						// there and close lanes.
						if (!verts[i].gentle && rf > m_footprint) rf = m_footprint;
						// the straight run from the previous fillet's end to this one's start must exist
						const Real prevUsed = (Real)sqrt( (cursor.x - verts[i - 1].pos.x) * (cursor.x - verts[i - 1].pos.x) + (cursor.y - verts[i - 1].pos.y) * (cursor.y - verts[i - 1].pos.y) );
						Real tMax = len1 - prevUsed;
						if (0.5f * len1 < tMax) tMax = 0.5f * len1;
						if (0.5f * len2 < tMax) tMax = 0.5f * len2;
						if (rf * tanHalf > tMax) rf = tMax / tanHalf;
						for (Int attempt = 0; attempt < 3 && rf >= PATHFIND_CELL_SIZE_F; ++attempt, rf *= 0.5f)
						{
							CentrePiece arc;
							arc.arc = true;
							arc.radius = rf;
							arc.len = rf * theta;
							arc.sign = cross > 0.0f ? 1.0f : -1.0f;
							arc.a.x = V.x + bx * (rf / cosHalf);
							arc.a.y = V.y + by * (rf / cosHalf);
							arc.a.z = V.z;
							const Real t = rf * tanHalf;
							arc.rad.x = (V.x - d1x * t) - arc.a.x;
							arc.rad.y = (V.y - d1y * t) - arc.a.y;
							arc.dir.x = d1x; arc.dir.y = d1y;
							arc.layerA = arc.layerB = verts[i].layer;
							arc.vert = i;
							Bool clear = true;
							for (Real along = 0.0f; along <= arc.len && clear; along += PATHFIND_CELL_SIZE_F)
							{
								Coord3D p; Coord2D d;
								piecePoint( arc, along, &p, &d );
								PathfindCell *cell = pf->getCell( arc.layerA, &p );
								if (cell == nullptr || !pf->validMovementPosition( crusher, surfaces, cell ))
									clear = false;
							}
							if (!clear)
								continue;
							// the straight run up to the arc, then the arc; the cursor moves to its end
							CentrePiece run;
							run.arc = false;
							run.a = cursor;
							run.dir.x = d1x; run.dir.y = d1y;
							run.len = len1 - prevUsed - t;
							run.layerA = cursorLayer; run.layerB = verts[i].layer;
							run.vert = i;
							if (run.len > 0.001f)
								pieces.push_back( run );
							pieces.push_back( arc );
							tanLen[i] = t;
							cursor.x = V.x + d2x * t;
							cursor.y = V.y + d2y * t;
							cursor.z = V.z;
							cursorLayer = verts[i].layer;
							filleted = true;
							break;
						}
					}
				}
				if (filleted)
					continue;
				CentrePiece run;
				run.arc = false;
				run.a = cursor;
				Real ux = V.x - cursor.x, uy = V.y - cursor.y;
				run.len = (Real)sqrt( ux * ux + uy * uy );
				if (run.len < 0.001f)
					continue;
				run.dir.x = ux / run.len; run.dir.y = uy / run.len;
				run.layerA = cursorLayer; run.layerB = verts[i].layer;
				run.vert = i;
				pieces.push_back( run );
				cursor = V;
				cursorLayer = verts[i].layer;
			}
		}

		// Walk the centreline, emitting a sample every SAMPLE_STEP of arc length. The last sample is
		// always the route end so the channel covers the whole route.
		std::vector<Int> sampRun;   // per sample of the walk: the vertex its straight run leads to, -1 on an arc
		Real carry = 0.0f;   // distance already covered toward the next sample
		for (size_t i = 0; i < pieces.size(); ++i)
		{
			const CentrePiece &pc = pieces[i];
			// first sample of the route at the first vertex; afterwards continue the spacing across pieces
			Real along = (i == 0) ? 0.0f : (SAMPLE_STEP - carry);
			for (; along <= pc.len; along += SAMPLE_STEP)
			{
				GroupChannelSample smp;
				piecePoint( pc, along, &smp.center, &smp.dir );
				smp.normal.x = -smp.dir.y;  smp.normal.y = smp.dir.x;
				smp.s = sTotal + along;
				// A segment can run from the ground onto a bridge: the layer changes somewhere along it.
				// Each sample takes the layer of the nearer end, and the other end's layer if the
				// centre cell is not passable on that one.
				PathfindLayerEnum layer = (along * 2.0f < pc.len) ? pc.layerA : pc.layerB;
				if (pc.layerA != pc.layerB)
				{
					PathfindCell *c = pf->getCell( layer, &smp.center );
					if (c == nullptr || !pf->validMovementPosition( crusher, surfaces, c ))
						layer = (layer == pc.layerA) ? pc.layerB : pc.layerA;
				}
				smp.layer = layer;
				smp.left  = probeSide( &smp.center,  smp.normal.x,  smp.normal.y, layer, surfaces, crusher, m_probeHalf );
				smp.right = probeSide( &smp.center, -smp.normal.x, -smp.normal.y, layer, surfaces, crusher, m_probeHalf );
				m_samples.push_back( smp );
				sampRun.push_back( pc.arc ? -1 : pc.vert );
				capL.push_back( (pc.arc && pc.sign > 0.0f) ? pc.radius : m_probeHalf );
				capR.push_back( (pc.arc && pc.sign < 0.0f) ? pc.radius : m_probeHalf );
			}
			// how far past the last emitted sample this piece ended
			carry = pc.len - (along - SAMPLE_STEP);
			sTotal += pc.len;
		}

		// Close the channel on the route end.
		const RouteVertex &last = verts.back();
		if (m_samples.empty() || sTotal - m_samples.back().s > 0.5f * SAMPLE_STEP)
		{
			GroupChannelSample smp = m_samples.empty() ? GroupChannelSample() : m_samples.back();
			smp.center = last.pos;
			smp.s = sTotal;
			smp.layer = last.layer;
			smp.left  = probeSide( &smp.center,  smp.normal.x,  smp.normal.y, smp.layer, surfaces, crusher, m_probeHalf );
			smp.right = probeSide( &smp.center, -smp.normal.x, -smp.normal.y, smp.layer, surfaces, crusher, m_probeHalf );
			m_samples.push_back( smp );
			capL.push_back( m_probeHalf ); capR.push_back( m_probeHalf );
		}
		m_routeEndS = m_samples.back().s;
		// The army settles in a disc centred on the click, so half of it comes to rest beyond the
		// route's end: extend the channel forward along the last direction by the footprint diameter,
		// as far as the ground allows, the mirror of the backward extension over the army.
		{
			const GroupChannelSample end = m_samples.back();
			const Int maxFwd = (Int)(2.0f * m_footprint / SAMPLE_STEP);
			for (Int k = 1; k <= maxFwd; ++k)
			{
				GroupChannelSample smp = end;
				smp.center.x = end.center.x + end.dir.x * SAMPLE_STEP * (Real)k;
				smp.center.y = end.center.y + end.dir.y * SAMPLE_STEP * (Real)k;
				PathfindCell *cell = pf->getCell( end.layer, &smp.center );
				if (cell == nullptr || !pf->validMovementPosition( crusher, surfaces, cell ))
					break;
				smp.s = end.s + SAMPLE_STEP * (Real)k;
				smp.left  = probeSide( &smp.center,  smp.normal.x,  smp.normal.y, smp.layer, surfaces, crusher, m_probeHalf );
				smp.right = probeSide( &smp.center, -smp.normal.x, -smp.normal.y, smp.layer, surfaces, crusher, m_probeHalf );
				m_samples.push_back( smp );
				capL.push_back( m_probeHalf ); capR.push_back( m_probeHalf );
			}
		}
		if (pass > 0 || s_noCentre)
			break;
		std::vector<Real> off;
		if (!routeShifts( *this, sRouteStart + 2.0f * m_footprint, off ))
			break;
		// The route's own corners are moved, each along the bisector of its two legs by the shift
		// at the sample nearest to it, and a straight run along which the shift changes gets points
		// of its own, clear of the fillets at its ends. Where nothing is shifted the route is the
		// same chain as before, and is rounded and sampled to the same line.
		const Int nv = (Int)verts.size();
		const Int lastS = (Int)off.size() - 1;
		std::vector<RouteVertex> moved, from;   // from: each moved point before its shift
		moved.push_back( verts[0] );
		from.push_back( verts[0] );
		for (Int i = 1; i < nv; ++i)
		{
			Int a = -1, b = -1;
			Real most = 0.0f;
			for (Int k = 0; k < (Int)sampRun.size(); ++k)
			{
				const Int j = firstSample + k;
				if (j > lastS) break;
				if (sampRun[k] != i) continue;
				if (a < 0) a = j;
				b = j;
				if ((Real)fabs( off[j] ) > most) most = (Real)fabs( off[j] );
			}
			if (a >= 0 && most >= PATHFIND_CELL_SIZE_F && verts[i - 1].layer == verts[i].layer)
			{
				for (Int j = a + 5; j <= b - 5; j += 10)
				{
					const GroupChannelSample &p = m_samples[j];
					const Real ax = p.center.x - verts[i - 1].pos.x, ay = p.center.y - verts[i - 1].pos.y;
					const Real bx = p.center.x - verts[i].pos.x, by = p.center.y - verts[i].pos.y;
					if ((Real)sqrt( ax * ax + ay * ay ) < 2.0f * tanLen[i - 1] + SAMPLE_STEP) continue;
					if ((Real)sqrt( bx * bx + by * by ) < 2.0f * tanLen[i] + SAMPLE_STEP) continue;
					RouteVertex v;
					v.pos = p.center;
					v.layer = p.layer;
					v.gentle = true;
					from.push_back( v );
					v.pos.x += p.normal.x * off[j];
					v.pos.y += p.normal.y * off[j];
					moved.push_back( v );
				}
			}
			RouteVertex v = verts[i];
			from.push_back( v );
			if (i + 1 < nv)
			{
				Int nearest = -1;
				Real nearD2 = 1.0e30f;
				for (Int j = firstSample; j <= lastS; ++j)
				{
					const Real dx = m_samples[j].center.x - v.pos.x, dy = m_samples[j].center.y - v.pos.y;
					if (dx * dx + dy * dy < nearD2) { nearD2 = dx * dx + dy * dy; nearest = j; }
				}
				Real d1x = v.pos.x - verts[i - 1].pos.x, d1y = v.pos.y - verts[i - 1].pos.y;
				Real d2x = verts[i + 1].pos.x - v.pos.x, d2y = verts[i + 1].pos.y - v.pos.y;
				const Real l1 = (Real)sqrt( d1x * d1x + d1y * d1y ), l2 = (Real)sqrt( d2x * d2x + d2y * d2y );
				if (nearest >= 0 && l1 > 0.001f && l2 > 0.001f)
				{
					d1x /= l1; d1y /= l1; d2x /= l2; d2y /= l2;
					Real nx = -(d1y + d2y), ny = d1x + d2x;
					const Real nl = (Real)sqrt( nx * nx + ny * ny );
					// both legs move sideways by the shift: their corner moves by it over cos(theta/2)
					Real cosHalf2 = 0.5f * (1.0f + d1x * d2x + d1y * d2y);
					if (cosHalf2 < 0.25f) cosHalf2 = 0.25f;
					if (nl > 0.001f)
					{
						const Real by = off[nearest] / (Real)sqrt( cosHalf2 );
						v.pos.x += nx / nl * by;
						v.pos.y += ny / nl * by;
					}
				}
			}
			moved.push_back( v );
		}
		// A moved point, and the run between two points of which one has moved, must be ground a
		// unit can drive with half its width to spare; where it is not, both ends go back.
		for (Int tries = 0; tries < 8; ++tries)
		{
			Bool undone = false;
			for (size_t k = 0; k + 1 < moved.size(); ++k)
			{
				const Bool movedA = moved[k].pos.x != from[k].pos.x || moved[k].pos.y != from[k].pos.y;
				const Bool movedB = moved[k + 1].pos.x != from[k + 1].pos.x || moved[k + 1].pos.y != from[k + 1].pos.y;
				if (!movedA && !movedB)
					continue;
				if (moved[k].layer == moved[k + 1].layer
					&& lineClear( moved[k].pos, moved[k].pos, moved[k].layer )
					&& chordClear( *this, moved[k].pos, moved[k + 1].pos, moved[k].layer, h ))
					continue;
				moved[k].pos = from[k].pos;
				moved[k + 1].pos = from[k + 1].pos;
				undone = true;
			}
			if (!undone)
				break;
			if (tries == 7)
				moved = from;
		}
		Bool anyMoved = false;
		for (size_t k = 0; k < moved.size() && !anyMoved; ++k)
			anyMoved = moved[k].pos.x != from[k].pos.x || moved[k].pos.y != from[k].pos.y;
		if (!anyMoved)
			break;
		verts.swap( moved );
	}
	// At a corner the perpendicular of either segment points into the inside cliff and reads the
	// passage narrower than it is. The first sample after a direction change is re-measured along
	// the BISECTOR of the two segments' normals, which is the passage's real cross-section.
	for (Int i = 1; i + 1 < (Int)m_samples.size(); ++i)
	{
		GroupChannelSample &p = m_samples[i];
		const GroupChannelSample &q = m_samples[i - 1];
		const Real dot = p.dir.x * q.dir.x + p.dir.y * q.dir.y;
		if (dot > 0.9999f) continue;
		Real nx = p.normal.x + q.normal.x, ny = p.normal.y + q.normal.y;
		const Real nl = (Real)sqrt( nx * nx + ny * ny );
		if (nl < 0.001f) continue;
		nx /= nl; ny /= nl;
		const Real l = probeSide( &p.center,  nx,  ny, p.layer, surfaces, crusher, m_probeHalf );
		const Real r = probeSide( &p.center, -nx, -ny, p.layer, surfaces, crusher, m_probeHalf );
		if (l > p.left)  p.left  = l;
		if (r > p.right) p.right = r;
	}
	// On a fillet arc the lanes converge at the centre: the inside clear width is the radius.
	for (Int i = 0; i < (Int)m_samples.size(); ++i)
	{
		if (m_samples[i].left  > capL[i]) m_samples[i].left  = capL[i];
		if (m_samples[i].right > capR[i]) m_samples[i].right = capR[i];
	}
	// Inside a kink the lateral lines of neighbouring samples cross, and beyond the crossing the
	// (s, t) coordinates fold: a point one lookahead ahead at a large inside offset lands beside
	// the unit, whose goal is then at its own feet. The inside usable width at a kink is capped
	// where the neighbours' lateral lines meet: step / (2 sin(theta/2)) for a turn of theta. On a
	// fillet arc this is never below the radius, so it only acts on corners left unfilleted.
	const Int n = (Int)m_samples.size();
	for (Int i = 0; i + 1 < n; ++i)
	{
		GroupChannelSample &p = m_samples[i];
		const GroupChannelSample &q = m_samples[i + 1];
		const Real cross = p.dir.x * q.dir.y - p.dir.y * q.dir.x;   // > 0: turning left
		const Real dot   = p.dir.x * q.dir.x + p.dir.y * q.dir.y;
		if (dot > 0.9999f) continue;
		const Real theta = WWMath::ACosTrig( dot < -1.0f ? -1.0f : dot );
		const Real halfSin = WWMath::SinTrig( 0.5f * theta );
		if (halfSin < 0.001f) continue;
		const Real fold = (q.s - p.s) / (2.0f * halfSin);
		if (cross > 0.0f) { if (p.left > fold) p.left = fold; }
		else              { if (p.right > fold) p.right = fold; }
	}
	// The usable width: the clear width, minus what every narrows ahead takes away at the steering
	// slope. The envelope reaches back from a narrows without limit, so the band narrows at the
	// slope all the way: lanes end one at a time, each at its own diagonal upstream, and no wall
	// takes several lanes at once.
	for (Int i = (Int)m_samples.size() - 1; i >= 0; --i)
	{
		GroupChannelSample &p = m_samples[i];
		p.leftUse = p.left;
		p.rightUse = p.right;
		for (Int j = i + 1; j < (Int)m_samples.size(); ++j)
		{
			const GroupChannelSample &q = m_samples[j];
			const Real reach = (q.s - p.s) * FUNNEL_SLOPE;
			if (reach >= m_probeHalf) break;
			if (q.left + reach < p.leftUse)  p.leftUse = q.left + reach;
			if (q.right + reach < p.rightUse) p.rightUse = q.right + reach;
		}
	}
	buildSpans();
	return isValid();
}

void GroupChannel::buildSpans()
{
	m_spans.clear();
	const Int segments = (Int)m_samples.size() - 1;
	for (Int from = 0; from < segments; from += SPAN_SEGMENTS)
	{
		const Int to = from + SPAN_SEGMENTS < segments ? from + SPAN_SEGMENTS : segments;   // segments [from, to): samples from .. to
		Span sp;
		sp.x = 0.5f * (m_samples[from].center.x + m_samples[to].center.x);
		sp.y = 0.5f * (m_samples[from].center.y + m_samples[to].center.y);
		sp.radius = 0.0f;
		for (Int i = from; i <= to; ++i)
		{
			const Real dx = m_samples[i].center.x - sp.x, dy = m_samples[i].center.y - sp.y;
			const Real r = (Real)sqrt( dx * dx + dy * dy );
			if (r > sp.radius) sp.radius = r;
		}
		sp.radius += 1.0f;   // rounding
		m_spans.push_back( sp );
	}
}


ChannelCoord GroupChannel::project( const Coord3D& pos, Int hintIndex ) const
{
	ChannelCoord cc;
	cc.index = 0; cc.s = 0.0f; cc.t = 0.0f;
	const Int n = (Int)m_samples.size();
	if (n == 0)
		return cc;
	if (n == 1)
	{
		const GroupChannelSample &p = m_samples[0];
		const Real dx = pos.x - p.center.x, dy = pos.y - p.center.y;
		cc.s = p.s + dx * p.dir.x + dy * p.dir.y;
		cc.t = dx * p.normal.x + dy * p.normal.y;
		return cc;
	}
	// A member advances at most a few samples per frame, so a window round the hint finds it;
	// with no hint, the whole channel is searched (a unit joining from off the route).
	// One sample back at most: a unit cannot move backward a sample's length in a frame, and
	// a wider window lets the projection jump back across a width step and swing the goal.
	Int lo = 0, hi = n - 2;             // segments [i, i+1]
	if (hintIndex >= 0)
	{
		lo = hintIndex - 1; if (lo < 0) lo = 0;
		hi = hintIndex + 12; if (hi > n - 2) hi = n - 2;
	}
	// The closest point on the polyline of sample centres. Each segment is clamped to its ends,
	// so a body in the wedge outside a corner maps to the corner itself and its s is continuous
	// as it drives round: judged by the sample directions instead, a body there is beside no
	// sample and two samples on the two legs tie about 200wu apart in s, and the projection
	// flips between them on sub-unit movements — with it the unit's neighbours, leader, yield
	// and command. The first and last segments extend as half-lines, so a body behind the start
	// or past the end keeps its order along the route. Ties break toward the earlier segment.
	Int best = lo;
	Real bestS = 0.0f, bestT = 0.0f, bestD2 = 1.0e30f;
	// Searching the whole channel: some point of the span whose far side is nearest is no farther
	// than that, and a span that begins farther off cannot hold the closest one. The result is the
	// same as without this. (The half-lines at both ends reach out of their spans: always looked at.)
	const Bool whole = hintIndex < 0 && !m_spans.empty();
	Real nearest = 1.0e15f;
	if (whole)
		for (size_t k = 0; k < m_spans.size(); ++k)
		{
			const Real dx = pos.x - m_spans[k].x, dy = pos.y - m_spans[k].y;
			const Real farSide = (Real)sqrt( dx * dx + dy * dy ) + m_spans[k].radius;
			if (farSide < nearest) nearest = farSide;
		}
	for (Int i = lo; i <= hi; ++i)
	{
		if (whole && i % SPAN_SEGMENTS == 0 && i > 0 && i + SPAN_SEGMENTS <= n - 2)
		{
			const Span &sp = m_spans[i / SPAN_SEGMENTS];
			const Real dx = pos.x - sp.x, dy = pos.y - sp.y;
			const Real within = nearest + sp.radius;
			if (dx * dx + dy * dy > within * within) { i += SPAN_SEGMENTS - 1; continue; }
		}
		const GroupChannelSample &a = m_samples[i];
		const GroupChannelSample &b = m_samples[i + 1];
		Real ex = b.center.x - a.center.x, ey = b.center.y - a.center.y;
		const Real len = (Real)sqrt( ex * ex + ey * ey );
		if (len < 0.01f)
			continue;
		ex /= len; ey /= len;
		const Real dx = pos.x - a.center.x, dy = pos.y - a.center.y;
		Real along = dx * ex + dy * ey;
		if (along < 0.0f && i > 0) along = 0.0f;
		if (along > len && i < n - 2) along = len;
		const Real px = dx - along * ex, py = dy - along * ey;
		const Real d2 = px * px + py * py;
		if (d2 < bestD2)
		{
			bestD2 = d2;
			best = i;
			bestS = a.s + along * ((b.s - a.s) / len);
			bestT = -dx * ey + dy * ex;     // left of the direction of travel is positive, as a.normal
		}
	}
	// the index handed back is the sample the point is at or past, for the window next frame
	cc.index = best;
	if (bestS >= m_samples[best + 1].s) cc.index = best + 1;
	cc.s = bestS;
	cc.away = bestD2 < 1.0e29f ? (Real)sqrt( bestD2 ) : 0.0f;
	cc.t = bestT;
	return cc;
}

Int GroupChannel::indexAt( Real s ) const
{
	const Int n = (Int)m_samples.size();
	if (n == 0) return 0;
	if (s <= 0.0f) return 0;
	// samples are SAMPLE_STEP apart except across corners, so the estimate is exact or one off
	Int i = (Int)(s / SAMPLE_STEP);
	if (i > n - 1) i = n - 1;
	while (i > 0 && m_samples[i].s > s) --i;
	while (i < n - 1 && m_samples[i + 1].s <= s) ++i;
	return i;
}

void GroupChannel::widthAt( Real s, Real *left, Real *right ) const
{
	if (m_samples.empty()) { *left = 0.0f; *right = 0.0f; return; }
	const GroupChannelSample &p = m_samples[indexAt( s )];
	*left = p.leftUse; *right = p.rightUse;
}

void GroupChannel::bandAhead( Real s, Real ahead, Real *left, Real *right ) const
{
	if (m_samples.empty()) { *left = 0.0f; *right = 0.0f; return; }
	const Int n = (Int)m_samples.size();
	Int i = indexAt( s );
	*left = m_samples[i].leftUse; *right = m_samples[i].rightUse;
	for (++i; i < n && m_samples[i].s <= s + ahead; ++i)
	{
		if (m_samples[i].leftUse < *left) *left = m_samples[i].leftUse;
		if (m_samples[i].rightUse < *right) *right = m_samples[i].rightUse;
	}
}

void GroupChannel::clearWidthAt( Real s, Real *left, Real *right ) const
{
	if (m_samples.empty()) { *left = 0.0f; *right = 0.0f; return; }
	const GroupChannelSample &p = m_samples[indexAt( s )];
	*left = p.left; *right = p.right;
}

void GroupChannel::probeClear( const Coord3D& p, const Coord2D& dir, PathfindLayerEnum layer, Real *left, Real *right ) const
{
	*left  = probeSide( &p, -dir.y,  dir.x, layer, m_surfaces, m_crusher, m_probeHalf );
	*right = probeSide( &p,  dir.y, -dir.x, layer, m_surfaces, m_crusher, m_probeHalf );
}

Bool GroupChannel::lineClear( const Coord3D& a, const Coord3D& b, PathfindLayerEnum layer ) const
{
	Pathfinder *pf = TheAI->pathfinder();
	const Real dx = b.x - a.x, dy = b.y - a.y;
	const Real len = (Real)sqrt( dx * dx + dy * dy );
	const Int steps = (Int)(len / PATHFIND_CELL_SIZE_F) + 1;
	for (Int i = 1; i <= steps; ++i)
	{
		const Real f = (Real)i / (Real)steps;
		Coord3D p;
		p.x = a.x + dx * f;
		p.y = a.y + dy * f;
		p.z = a.z;
		PathfindCell *cell = pf->getCell( layer, &p );
		if (cell == nullptr || !pf->validMovementPosition( m_crusher, m_surfaces, cell ))
			return false;
	}
	return true;
}

void GroupChannel::buildStopPoints( Int memberCount, Real pitch, std::vector<ChannelStopPoint>& out ) const
{
	out.clear();
	if (m_samples.size() < 2 || pitch <= 0.0f || memberCount < 1)
		return;
	// A DISC centred on the click: its radius is what N units of this size need when packed at
	// the density a settled army reaches (footprintRadiusFor). Rows are chords of the disc, one
	// per pitch of arc length, from the far edge backward; slots centre outward, each fully on
	// clear ground. No shape number of taste remains: only the packing density.
	const Real half = 0.5f * pitch;
	const Real R = footprintRadiusFor( pitch, memberCount );
	const Real sc = m_routeEndS;
	Real nextRowS = sc + R - half;
	for (Int i = (Int)m_samples.size() - 1; i >= 0 && (Int)out.size() < memberCount; --i)
	{
		const GroupChannelSample &p = m_samples[i];
		if (p.s > nextRowS)
			continue;
		if (p.s < sc - R - half)
			break;
		nextRowS = p.s - pitch;
		const Real dRow = p.s - sc;
		Real chordHalf = R * R - dRow * dRow;
		chordHalf = chordHalf > 0.0f ? (Real)sqrt( chordHalf ) : 0.0f;
		Real left  = p.left  - half; if (left  > chordHalf) left  = chordHalf;
		Real right = p.right - half; if (right > chordHalf) right = chordHalf;
		for (Int k = 0; (Int)out.size() < memberCount; ++k)
		{
			const Real off = (Real)k * pitch;
			Bool any = false;
			if (off <= left)
			{
				ChannelStopPoint sp; sp.s = p.s; sp.t = off; sp.owner = INVALID_ID; out.push_back( sp ); any = true;
				if ((Int)out.size() >= memberCount) break;
			}
			if (k > 0 && off <= right)
			{
				ChannelStopPoint sp; sp.s = p.s; sp.t = -off; sp.owner = INVALID_ID; out.push_back( sp ); any = true;
			}
			if (!any) break;
		}
	}
	// The ground was narrower than the disc: an obstacle took part of it. The places it took are
	// found beside the disc, in the same rows, on ground that is clear beyond the disc's edge:
	// the nearest to the click first. The area is then the disc bent round the obstacle, and
	// no place lies on the way in to the others. (GENERALS42_CHANOFF=parkside: none beside.)
	static const Bool s_noParkSide = channelRuleOff( "parkside" );
	if (!s_noParkSide && (Int)out.size() < memberCount)
	{
		struct Beside { Real s, t, d2, x, y; };
		std::vector<Beside> cands;
		Real rowS = sc + R - half;
		for (Int i = (Int)m_samples.size() - 1; i >= 0; --i)
		{
			const GroupChannelSample &p = m_samples[i];
			if (p.s > rowS)
				continue;
			if (p.s < sc - R - half)
				break;
			rowS = p.s - pitch;
			const Real dRow = p.s - sc;
			Real chordHalf = R * R - dRow * dRow;
			chordHalf = chordHalf > 0.0f ? (Real)sqrt( chordHalf ) : 0.0f;
			for (Int side = 0; side < 2; ++side)
			{
				const Real room = (side == 0 ? p.left : p.right) - half;
				for (Int k = 1; (Real)k * pitch <= room; ++k)
				{
					const Real off = (Real)k * pitch;
					if (off <= chordHalf)
						continue;   // inside the disc: laid out above
					Beside c;
					c.s = p.s;
					c.t = side == 0 ? off : -off;
					c.d2 = dRow * dRow + off * off;
					c.x = p.center.x + p.normal.x * c.t;
					c.y = p.center.y + p.normal.y * c.t;
					cands.push_back( c );
				}
			}
		}
		std::sort( cands.begin(), cands.end(), []( const Beside &a, const Beside &b )
		{
			if (a.d2 != b.d2) return a.d2 < b.d2;
			if (a.s != b.s) return a.s > b.s;
			return a.t > b.t;
		} );
		// on the inside of a bend the rows close up: a place nearer than most of a pitch to one
		// already laid out is left out
		std::vector<Coord2D> placed;
		for (size_t k = 0; k < out.size(); ++k)
		{
			const GroupChannelSample &p = m_samples[indexAt( out[k].s )];
			Coord2D w;
			w.x = p.center.x + p.normal.x * out[k].t;
			w.y = p.center.y + p.normal.y * out[k].t;
			placed.push_back( w );
		}
		const Real apart2 = 0.85f * pitch * 0.85f * pitch;
		for (size_t c = 0; c < cands.size() && (Int)out.size() < memberCount; ++c)
		{
			Bool clash = false;
			for (size_t k = 0; k < placed.size() && !clash; ++k)
			{
				const Real dx = cands[c].x - placed[k].x, dy = cands[c].y - placed[k].y;
				clash = dx * dx + dy * dy < apart2;
			}
			if (clash)
				continue;
			ChannelStopPoint sp; sp.s = cands[c].s; sp.t = cands[c].t; sp.owner = INVALID_ID;
			out.push_back( sp );
			Coord2D w; w.x = cands[c].x; w.y = cands[c].y;
			placed.push_back( w );
		}
	}
	// whatever is still left goes in rows behind the disc
	Real s2 = sc - R - half;
	for (Int i = (Int)m_samples.size() - 1; i >= 0 && (Int)out.size() < memberCount; --i)
	{
		const GroupChannelSample &p = m_samples[i];
		if (p.s > s2) continue;
		s2 = p.s - pitch;
		Real left  = p.left  - half; if (left  > R) left  = R;
		Real right = p.right - half; if (right > R) right = R;
		for (Int k = 0; (Int)out.size() < memberCount; ++k)
		{
			const Real off = (Real)k * pitch; Bool any = false;
			if (off <= left) { ChannelStopPoint sp; sp.s = p.s; sp.t = off; sp.owner = INVALID_ID; out.push_back( sp ); any = true; if ((Int)out.size() >= memberCount) break; }
			if (k > 0 && off <= right) { ChannelStopPoint sp; sp.s = p.s; sp.t = -off; sp.owner = INVALID_ID; out.push_back( sp ); any = true; }
			if (!any) break;
		}
	}
}

void GroupChannel::pointAt( Real s, Real t, Coord3D *out, PathfindLayerEnum *layer ) const
{
	if (m_samples.empty()) { out->zero(); if (layer) *layer = LAYER_GROUND; return; }
	const Int i = indexAt( s );
	const GroupChannelSample &p = m_samples[i];
	Real along = s - p.s;
	if (along < 0.0f) along = 0.0f;
	// do not run past the next sample: the direction may change there
	if (i < (Int)m_samples.size() - 1)
	{
		const Real seg = m_samples[i + 1].s - p.s;
		if (along > seg) along = seg;
	}
	else
		along = 0.0f;
	if (t > p.left) t = p.left;
	if (t < -p.right) t = -p.right;
	Pathfinder *pf = TheAI->pathfinder();
#ifdef SAGE_TEST_HOOKS
	const Real tAsked = t;
#endif
	for (;;)
	{
		out->x = p.center.x + p.dir.x * along + p.normal.x * t;
		out->y = p.center.y + p.dir.y * along + p.normal.y * t;
		out->z = p.center.z;
		PathfindCell *cell = pf->getCell( p.layer, out );
		if (cell != nullptr && pf->validMovementPosition( m_crusher, m_surfaces, cell ))
			break;
		if ((Real)fabs( t ) < PATHFIND_CELL_SIZE_F)
		{
			// the centreline itself: the route is valid there by construction
			t = 0.0f;
			out->x = p.center.x + p.dir.x * along;
			out->y = p.center.y + p.dir.y * along;
			break;
		}
		t += (t > 0.0f) ? -PATHFIND_CELL_SIZE_F : PATHFIND_CELL_SIZE_F;
	}
#ifdef SAGE_TEST_HOOKS
	// A point inside the clear width that still had to be pulled toward the centreline: the
	// lateral line from this sample crosses ground the probe did not see (a corner's inside).
	static const Bool s_log = getenv("GENERALS42_CHANLOG") != nullptr;
	if (s_log && t != tAsked)
		fprintf(stderr, "[PULLBACK] f%d i=%d s=%.0f asked=%.0f got=%.0f\n", TheGameLogic->getFrame(), i, s, tAsked, t);
#endif
	if (layer) *layer = p.layer;
}

void GroupChannel::xfer( Xfer *xfer )
{
	XferVersion currentVersion = 3;
	XferVersion version = currentVersion;
	xfer->xferVersion( &version, currentVersion );
	xfer->xferReal( &m_probeHalf );
	xfer->xferReal( &m_footprint );
	xfer->xferUser( &m_surfaces, sizeof(m_surfaces) );
	xfer->xferBool( &m_crusher );
	xfer->xferReal( &m_routeEndS );
	UnsignedShort count = (UnsignedShort)m_samples.size();
	xfer->xferUnsignedShort( &count );
	if (xfer->getXferMode() == XFER_LOAD)
		m_samples.resize( count );
	for (UnsignedShort i = 0; i < count; ++i)
	{
		GroupChannelSample &p = m_samples[i];
		xfer->xferCoord3D( &p.center );
		xfer->xferReal( &p.dir.x );    xfer->xferReal( &p.dir.y );
		xfer->xferReal( &p.normal.x ); xfer->xferReal( &p.normal.y );
		xfer->xferReal( &p.s );
		xfer->xferReal( &p.left );
		xfer->xferReal( &p.right );
		xfer->xferReal( &p.leftUse );
		xfer->xferReal( &p.rightUse );
		xfer->xferUser( &p.layer, sizeof(p.layer) );
	}
	if (xfer->getXferMode() == XFER_LOAD)
		buildSpans();
}

#ifdef SAGE_TEST_HOOKS
void GroupChannel::log( const char *tag, Int members ) const
{
	static const Bool s_on = (getenv("GENERALS42_GROUPLOG") != nullptr);
	if (!s_on)
		return;
	// Summary: how much of the route is narrower than the army's own footprint (2R), and the
	// narrowest point. Width here is left+right, i.e. the full clear band at the sample.
	Int narrow = 0;
	Real minWidth = 1.0e9f;
	Real minAt = 0.0f;
	for (size_t i = 0; i < m_samples.size(); ++i)
	{
		const Real w = m_samples[i].left + m_samples[i].right;
		if (w < 2.0f * m_footprint) narrow++;
		if (w < minWidth) { minWidth = w; minAt = m_samples[i].s; }
	}
	fprintf(stderr, "[CHANNEL] f%d %s members=%d len=%.0f samples=%d footprintR=%.0f probeHalf=%.0f narrowerThanBlob=%d minWidth=%.0f at s=%.0f\n",
		TheGameLogic->getFrame(), tag, members, length(), (Int)m_samples.size(), m_footprint, m_probeHalf,
		narrow, m_samples.empty() ? 0.0f : minWidth, minAt);
	for (size_t i = 0; i < m_samples.size(); ++i)
	{
		const GroupChannelSample &p = m_samples[i];
		fprintf(stderr, "[CHSAMP] i=%d s=%.0f pos=(%.0f,%.0f) dir=(%.2f,%.2f) L=%.0f R=%.0f Lu=%.0f Ru=%.0f\n",
			(Int)i, p.s, p.center.x, p.center.y, p.dir.x, p.dir.y, p.left, p.right, p.leftUse, p.rightUse);
		// the cells along the probe line, to see what a narrow reading stops on:
		// . clear  W water  K cliff  R rubble  O obstacle  I impassable  (upper case = not enterable)
		if (p.left < m_probeHalf || p.right < m_probeHalf)
		{
			Pathfinder *pf = TheAI->pathfinder();
			char line[2][64];
			for (Int side = 0; side < 2; ++side)
			{
				const Real sx = side == 0 ? p.normal.x : -p.normal.x, sy = side == 0 ? p.normal.y : -p.normal.y;
				Int n = 0;
				for (Real dd = PATHFIND_CELL_SIZE_F; dd <= m_probeHalf && n < 60; dd += PATHFIND_CELL_SIZE_F, ++n)
				{
					Coord3D c; c.x = p.center.x + sx * dd; c.y = p.center.y + sy * dd; c.z = p.center.z;
					PathfindCell *cell = pf->getCell( p.layer, &c );
					char ch = '?';
					if (cell)
					{
						switch (cell->getType())
						{
							case PathfindCell::CELL_CLEAR: ch = '.'; break;
							case PathfindCell::CELL_WATER: ch = 'W'; break;
							case PathfindCell::CELL_CLIFF: ch = 'K'; break;
							case PathfindCell::CELL_RUBBLE: ch = 'R'; break;
							case PathfindCell::CELL_OBSTACLE: ch = 'O'; break;
							case PathfindCell::CELL_IMPASSABLE: ch = 'I'; break;
							default: ch = 'x'; break;
						}
						if (pf->validMovementPosition( m_crusher, m_surfaces, cell ) && ch != '.') ch = (char)(ch + 32);
					}
					line[side][n] = ch;
				}
				line[side][n] = 0;
			}
			fprintf(stderr, "[CHCELLS] i=%d L:%s R:%s\n", (Int)i, line[0], line[1]);
		}
	}
}
#endif
