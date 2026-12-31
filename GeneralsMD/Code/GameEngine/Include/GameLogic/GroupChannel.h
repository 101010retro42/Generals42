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

// Retro42 group movement: the CHANNEL, the one shared plan a group order produces.
//
// A group route from the pathfinder is a polyline drawn for one vehicle. The channel simplifies
// it (a jog round a building vanishes), rounds every corner left with a fillet whose radius the
// inside clearance allows, moves the line off walls and inside corners to where both sides have
// room, resamples the result at fixed arc-length steps and, at every sample,
// measures how much clear ground there is to the LEFT and RIGHT of the centreline, perpendicular
// to the direction of travel. Through a fillet the lanes are concentric arcs, so the inside clear
// width there is the fillet radius: where the lanes meet. That gives a centreline c(s) and a
// half-width w(s) for the whole route, so any member can be placed at a channel coordinate
// (s, t): s = distance along the route, t = signed lateral offset in world units (positive to
// the left of travel).
//
// Width is measured between nodes and perpendicular to travel on purpose: an isotropic box probe
// centred on path nodes reads small at every turn, because optimised nodes sit on obstacle
// corners, and never sees a pinch between two nodes.
//
// Deterministic: inputs are the route, the pathfind grid and template facts; no randomness, no
// render state, fixed iteration order.

#pragma once

#include "Lib/BaseType.h"
#include "Common/GameType.h"
#include "GameLogic/LocomotorSet.h"
#include <vector>

class Path;
class Xfer;

struct GroupChannelSample
{
	Coord3D  center;      ///< centreline point
	Coord2D  dir;         ///< unit direction of travel at this sample
	Coord2D  normal;      ///< unit left-hand normal (dir rotated +90 degrees)
	Real     s;           ///< arc length from the start of the route
	Real     left;        ///< clear ground to the left of the centreline, in world units
	Real     right;       ///< clear ground to the right of the centreline, in world units
	Real     leftUse;     ///< usable width to the left: the funnel envelope (see build)
	Real     rightUse;    ///< usable width to the right
	PathfindLayerEnum layer;
};

/// A position expressed in channel coordinates.
struct ChannelCoord
{
	Int  index;   ///< sample the projection is measured from
	Real s;       ///< arc length along the route
	Real t;       ///< signed lateral offset, positive to the left of travel
	Real away = 0.0f;   ///< distance of the point from the route itself (at the outside of a bend more than t)
};

/// A stop point at the end of a channel: where one member of the order comes to rest.
struct ChannelStopPoint
{
	Real     s;        ///< arc length along the channel
	Real     t;        ///< lateral offset
	ObjectID owner;    ///< the member that claimed it, INVALID_ID while free
};

class GroupChannel
{
public:
	static const Real SAMPLE_STEP;   ///< arc length between samples: two pathfind cells

	GroupChannel();

	/// Build from a group route. unitDiameter and memberCount bound the probe: ground further out
	/// than the army's own footprint radius cannot be used, so it is not measured. The route is
	/// simplified and its corners filleted first (GENERALS42_NOFILLET=1 keeps it as laid).
	/// Returns false (and leaves the channel empty) if the route has fewer than two nodes.
	Bool build( Path *route, LocomotorSurfaceTypeMask surfaces, Bool crusher,
				Real unitDiameter, Int memberCount,
				Path *lead = nullptr, const Coord3D *leadJoin = nullptr );
	void clear();

	Bool isValid() const { return m_samples.size() >= 2; }
	Real length() const { return m_samples.empty() ? 0.0f : m_samples.back().s; }
	Int  sampleCount() const { return (Int)m_samples.size(); }
	const GroupChannelSample& sample( Int i ) const { return m_samples[i]; }
	Real probeHalfWidth() const { return m_probeHalf; }
	Real routeEndS() const { return m_routeEndS; }   ///< arc length of the route's own end (the click); the channel may extend past it
	Real footprintRadius() const { return m_footprint; }
	const Coord3D& endPoint() const { return m_samples.back().center; }

	/// Project a world position into channel coordinates. The search starts at hintIndex and
	/// looks a bounded window ahead and behind, so a member advancing along the route costs O(1)
	/// per frame; pass -1 to search the whole channel.
	ChannelCoord project( const Coord3D& pos, Int hintIndex ) const;

	/// The sample at arc length s (the nearest sample at or before s), clamped to the channel.
	Int indexAt( Real s ) const;

	/// World point at (s, t), with t clamped to the clear width at that s and then pulled back
	/// toward the centreline until the point is on ground the channel's locomotor can enter
	/// (the lateral line from a bend sample can cross an obstacle between samples).
	void pointAt( Real s, Real t, Coord3D *out, PathfindLayerEnum *layer = nullptr ) const;

	/// True if every cell on the straight line from a to b is ground the channel's locomotor can
	/// enter. Terrain only: units are not obstacles here (the headway rule handles them).
	Bool lineClear( const Coord3D& a, const Coord3D& b, PathfindLayerEnum layer ) const;
	/// Clear ground to the left and right of p, perpendicular to dir, as build measures it.
	void probeClear( const Coord3D& p, const Coord2D& dir, PathfindLayerEnum layer, Real *left, Real *right ) const;

	/// USABLE width to the left (t > 0) and right (t < 0) at arc length s: the funnel envelope.
	/// A unit may only be as far out as it can still get back in before the next narrows at a
	/// shallow angle: usable(s) = min over s' >= s of clear(s') + (s' - s) * FUNNEL_SLOPE.
	void widthAt( Real s, Real *left, Real *right ) const;
	/// The narrowest USABLE width over [s, s + ahead]: the band a column may spread into without
	/// having to draw in again before `ahead` units of route have passed.
	void bandAhead( Real s, Real ahead, Real *left, Real *right ) const;
	/// The measured clear width, before the envelope (for logs and for goal validity).
	void clearWidthAt( Real s, Real *left, Real *right ) const;
	/// tan(22.5 degrees): the lateral slope at which the locomotor still gives half speed
	/// (Locomotor: goal speed = (1 - |angle| / 45 degrees) * desired).
	static const Real FUNNEL_SLOPE;


	/// Footprint radius of memberCount non-overlapping units of the given diameter, packed at the
	/// density the locomotor's braking slop allows (0.7 of a perfect hexagonal packing).
	static Real footprintRadiusFor( Real unitDiameter, Int memberCount );

	/// Lay out memberCount stop points over the end of the channel: rows across the clear width
	/// at `pitch` spacing (centre outward), filling from the far end backward, one row per
	/// `pitch` of arc length. The blob is as wide as the ground allows and as shallow as that
	/// width lets it be. pitch is the unit's bounding-circle diameter — the visible tank, not
	/// its collision box — so the blob is loose by construction.
	void buildStopPoints( Int memberCount, Real pitch, std::vector<ChannelStopPoint>& out ) const;

	void xfer( Xfer *xfer );

#ifdef SAGE_TEST_HOOKS
	/// Print the channel under GENERALS42_GROUPLOG: one [CHANNEL] summary line and one [CHSAMP]
	/// line per sample.
	void log( const char *tag, Int members ) const;
#endif

private:
	/// Clear ground along one side of the normal, in world units, up to maxDist.
	Real probeSide( const Coord3D *from, Real nx, Real ny, PathfindLayerEnum layer,
					LocomotorSurfaceTypeMask surfaces, Bool crusher, Real maxDist ) const;

	/// For a search of the whole channel: a circle round every SPAN_SEGMENTS segments of it, so that
	/// spans too far off to hold the nearest point are passed over. Derived from the samples, not saved.
	enum { SPAN_SEGMENTS = 8 };
	struct Span { Real x, y, radius; };
	void buildSpans();

	std::vector<GroupChannelSample> m_samples;
	std::vector<Span> m_spans;
	Real m_probeHalf;      ///< how far each side was probed
	Real m_footprint;      ///< footprintRadiusFor(unitDiameter, memberCount) at build time
	LocomotorSurfaceTypeMask m_surfaces;   ///< the locomotor the channel was measured for
	Bool m_crusher;
	Real m_routeEndS;      ///< arc length of the route's last node
};
