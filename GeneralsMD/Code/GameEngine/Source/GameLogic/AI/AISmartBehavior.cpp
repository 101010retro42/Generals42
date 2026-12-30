/*
**  Smart Behavior common layer — see AISmartBehavior.h for the design notes.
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

/*
**	Inert until a feature calls in. Deterministic: any randomness must use GameLogicRandomValue.
*/

#include "PreRTS.h"	// This must go first in EVERY cpp file in the GameEngine

#include "GameLogic/AISmartBehavior.h"
#include "GameLogic/AITargetScoring.h"

#include "Common/GameCommon.h"          // LOGICFRAMES_PER_SECOND, CommandSourceType, Relationship
#include "Common/Player.h"           // getPlayerType — crush-dodge is a human-player behaviour
#include "Common/KindOf.h"              // MAKE_KINDOF_MASK, KINDOFMASK_NONE
#include "Common/ThingTemplate.h"       // getTemplate()->getName() for the flee log
#include "GameLogic/Object.h"
#include "GameLogic/PartitionManager.h"
#include "GameLogic/ObjectIter.h"
#include "GameLogic/Weapon.h"
#include "GameLogic/Module/PhysicsUpdate.h"
#include "GameLogic/GameLogic.h"        // TheGameLogic->getFrame()
#include "GameLogic/TerrainLogic.h"     // map extent for flee clamp
#include "GameLogic/AI.h"               // aiMoveToPosition
#include "GameLogic/AIPathfind.h"       // validMovementPosition (auto-crush)
#include "GameLogic/UnitStance.h"       // behaviourChangesApply -- the one rule
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Module/BodyModule.h"
#include "GameLogic/Module/PhysicsUpdate.h"   // crusher velocity/heading for the evade

// ---------------------------------------------------------------------------------------------------
// diagnostics
// ---------------------------------------------------------------------------------------------------
Bool SmartAI::logEnabled()
{
	static const Bool s_on = (getenv("GENERALS42_AILOG") != NULL);
	return s_on;
}

Bool SmartAI::acqLogEnabled()
{
	static const Bool s_on = (getenv("GENERALS42_ACQLOG") != NULL);
	return s_on;
}

// ---------------------------------------------------------------------------------------------------
// config layer — env override -> (menu pref TODO) -> default. Features start default-OFF and
// graduate to default-ON once play-tested (env var =0 still force-disables a default-ON feature).
// ---------------------------------------------------------------------------------------------------
Bool SmartAI::behaviourChangesApply()
{
	// See the header for why. One rule, one place -- and since 2026-08-16 that place is
	// Stance::behaviourChangesApply (shared word for word with base Generals): not the menu shell
	// game, and not a scripted cinematic (input disabled / letterboxed) either.
	return Stance::behaviourChangesApply();
}

// ---------------------------------------------------------------------------------------------------
Bool SmartAI::isFeatureEnabled( SmartFeature f )
{
	struct Entry { const char* env; Bool dflt; };
	static const Entry s_table[FEATURE_COUNT] =
	{
		{ "GENERALS42_HARVFLEE",   TRUE  },   // FEATURE_HARVESTER_FLEE — play-test approved 2026-07-15/18
		{ "GENERALS42_AUTOCRUSH",  TRUE  },   // FEATURE_AUTO_CRUSH — play-test approved 2026-07-18 (with crush-guard)
		{ "GENERALS42_CRUSHDODGE", TRUE  },   // FEATURE_CRUSH_DODGE — play-test approved 2026-07-18 (range 120 / cd 0.5)
		{ "GENERALS42_SMARTTGT",   TRUE  },   // FEATURE_SMART_TARGET — default ON by project decision
		                                     // 2026-07-28. It also gates the splash self-harm veto,
		                                     // which is why Inferno Cannons were happily shelling
		                                     // each other: the guard existed but was switched off.
		{ "GENERALS42_DOZERFLEE",  TRUE  },   // FEATURE_DOZER_FLEE — dozers crush/flee (was folded into
		                                     // HARVFLEE when first added; split out for the menu)
	};
	static_assert(ARRAY_SIZE(s_table) == FEATURE_COUNT, "SmartFeature table out of step with the enum");
	if (f < 0 || f >= FEATURE_COUNT)
		return FALSE;

	// One gate here covers every SmartAI feature at once, so a feature added later cannot re-open
	// the hole.
	if (!behaviourChangesApply())
		return FALSE;

	// Retro42: resolve the env overrides ONCE (this runs per unit per frame; getenv each call was
	// measurable waste). -1 = unset, otherwise the parsed 0/1.
	static int s_envState[FEATURE_COUNT];
	static Bool s_envResolved = FALSE;
	if (!s_envResolved)
	{
		for (int i = 0; i < FEATURE_COUNT; ++i)
		{
			const char* v = getenv(s_table[i].env);
			s_envState[i] = (v != NULL) ? ((atoi(v) != 0) ? 1 : 0) : -1;
		}
		s_envResolved = TRUE;
	}

	// Retro42: in a multiplayer game every peer must compute the same simulation, so the env
	// overrides are ignored there and the shipped defaults apply for everyone. Single player and
	// replays (which are recordings of a local session) keep the overrides.
	const Bool envAllowed = !(TheGameLogic != NULL && TheGameLogic->isInMultiplayerGame());
	if (envAllowed && s_envState[f] >= 0)
		return (s_envState[f] != 0);
	return s_table[f].dflt;
}

// ---------------------------------------------------------------------------------------------------
// threat assessment
// ---------------------------------------------------------------------------------------------------
SmartAI::ThreatInfo SmartAI::assessThreat( const Object* self, const Coord3D* atPos, Real scanRange )
{
	ThreatInfo info;
	info.level = THREAT_SAFE;
	info.incomingDps = 0.0f;
	info.numThreats = 0;
	info.allCrushable = TRUE;
	info.centroid.zero();

	if (self == NULL || atPos == NULL || ThePartitionManager == NULL || scanRange <= 0.0f)
		return info;

	const Bool selfIsCrusher = (self->getCrusherLevel() > 0);

	// my max HP up front (used to cap absurd per-enemy DPS and to classify by fraction-of-HP).
	Real myMaxHp = 1.0f;
	if (self->getBodyModule() != NULL)
		myMaxHp = self->getBodyModule()->getMaxHealth();
	if (myMaxHp < 1.0f)
		myMaxHp = 1.0f;

	// enemies of `self`, alive.
	PartitionFilterRelationship fRel( self, PartitionFilterRelationship::ALLOW_ENEMIES );
	PartitionFilterAlive        fAlive;
	PartitionFilter* filters[] = { &fRel, &fAlive, NULL };

	ObjectIterator* iter = ThePartitionManager->iterateObjectsInRange( atPos, scanRange, FROM_CENTER_2D, filters );
	MemoryPoolObjectHolder hold(iter);

	Coord3D sum; sum.zero();
	for (Object* e = iter->first(); e; e = iter->next())
	{
		if (e == self || e->isEffectivelyDead())
			continue;

		// Only counts as a threat if it can actually put damage on ME (armor-aware). A supply truck
		// or a builder near me is not a "threat" even though it is an enemy.
		Weapon* w = e->getCurrentWeapon();
		Real perShot = (w != NULL) ? w->estimateWeaponDamage( e, self ) : 0.0f;
		if (perShot <= 1.0f)
			continue;

		Int frames = (w != NULL) ? w->getClipReloadTime( e ) : 0;
		Real dps = (frames > 0) ? (perShot * (Real)LOGICFRAMES_PER_SECOND / (Real)frames) : perShot;
		// Cap one enemy's contribution: a one-shot-kill weapon is still clearly lethal at 5x my HP/s,
		// but this stops a huge-damage weapon (or a weird sentinel value) from producing nonsense sums.
		if (dps > myMaxHp * 5.0f)
			dps = myMaxHp * 5.0f;

		info.incomingDps += dps;
		info.numThreats++;
		const Coord3D* ep = e->getPosition();
		sum.x += ep->x; sum.y += ep->y; sum.z += ep->z;

		// A threat is a "nuisance" only if I can just drive over it. If any threat is NOT crushable
		// by me, the group stops being a nuisance.
		if (!selfIsCrusher || !self->canCrushOrSquish( e, TEST_CRUSH_OR_SQUISH ))
			info.allCrushable = FALSE;
	}

	if (info.numThreats > 0)
	{
		info.centroid.x = sum.x / (Real)info.numThreats;
		info.centroid.y = sum.y / (Real)info.numThreats;
		info.centroid.z = sum.z / (Real)info.numThreats;
	}
	else
	{
		info.allCrushable = FALSE;   // nothing to crush; keep the flag meaningful
	}

	// Classify by TIME-TO-DIE. Fun rule (user): shrug off a weak poke, but react to anything genuinely
	// killing me. LETHAL = will kill me within ~18s -- this catches a SUSTAINED single threat like a
	// rocket soldier steadily blowing me up (which the old pack/heavy-only rule missed -> harvesters
	// "didn't care"), as well as packs and heavy hitters. A lone rifleman (time-to-die in the minutes)
	// stays a NUISANCE we shrug off. Tunable: GENERALS42_HARV_TTK (seconds).
	const Real timeToDie = (info.incomingDps > 0.1f) ? (myMaxHp / info.incomingDps) : 1.0e9f;
	static const Real s_lethalTtk = getenv("GENERALS42_HARV_TTK") ? (Real)atof(getenv("GENERALS42_HARV_TTK")) : 18.0f;

	if (info.numThreats == 0)
		info.level = THREAT_SAFE;
	else
		info.level = (timeToDie < s_lethalTtk) ? THREAT_LETHAL : THREAT_NUISANCE;

	SMARTAI_LOG("assessThreat id=%d level=%d dps=%.0f n=%d crush=%d ttk=%.1f\n",
		(Int)self->getID(), (Int)info.level, info.incomingDps, info.numThreats,
		(Int)info.allCrushable, timeToDie);

	return info;
}

// ---------------------------------------------------------------------------------------------------
// harvester-flee helpers
// ---------------------------------------------------------------------------------------------------
static Object* findNearestFriendlyBase( const Object* self, Real maxDist )
{
	if (ThePartitionManager == NULL)
		return NULL;
	PartitionFilterRelationship   fRel( self, PartitionFilterRelationship::ALLOW_ALLIES );
	PartitionFilterAcceptByKindOf fKind( MAKE_KINDOF_MASK(KINDOF_STRUCTURE), KINDOFMASK_NONE );
	PartitionFilterAlive          fAlive;
	PartitionFilter* filters[] = { &fRel, &fKind, &fAlive, NULL };
	return ThePartitionManager->getClosestObject( self, maxDist, FROM_CENTER_2D, filters );
}

// Nearest enemy within `range` that `self` can crush (drive over). NULL if none / self isn't a crusher.
static Object* findNearestCrushableEnemy( const Object* self, Real range )
{
	if (ThePartitionManager == NULL || self == NULL || self->getCrusherLevel() == 0)
		return NULL;
	PartitionFilterRelationship fRel( self, PartitionFilterRelationship::ALLOW_ENEMIES );
	PartitionFilterAlive        fAlive;
	PartitionFilter* filters[] = { &fRel, &fAlive, NULL };
	ObjectIterator* iter = ThePartitionManager->iterateObjectsInRange( self, range, FROM_CENTER_2D, filters );
	MemoryPoolObjectHolder hold(iter);
	Object* best = NULL;
	Real bestD2 = 1.0e18f;
	const Coord3D* myPos = self->getPosition();
	for (Object* e = iter->first(); e; e = iter->next())
	{
		if (e == self || e->isEffectivelyDead())
			continue;
		if (!self->canCrushOrSquish( e, TEST_CRUSH_OR_SQUISH ))
			continue;
		Real dx = e->getPosition()->x - myPos->x, dy = e->getPosition()->y - myPos->y;
		Real d2 = dx*dx + dy*dy;
		if (d2 < bestD2) { bestD2 = d2; best = e; }
	}
	return best;
}

static void clampFleeToMap( Coord3D* p )
{
	if (TheTerrainLogic == NULL || p == NULL)
		return;
	Region3D extent;
	TheTerrainLogic->getExtent( &extent );   // the playable boundary
	// Keep well INSIDE the playable edge. A 10wu margin pinned fleeing units on the boundary, i.e.
	// out in the black shroud strip at the map's rim (user: "they walk into the black shroud"). A
	// generous inset keeps them in the lit interior. Clamp the margin so it can't invert on tiny maps.
	static const Real s_margin = getenv("GENERALS42_FLEE_EDGE") ? (Real)atof(getenv("GENERALS42_FLEE_EDGE")) : 90.0f;
	Real m = s_margin;
	Real halfW = (extent.hi.x - extent.lo.x) * 0.4f;
	Real halfH = (extent.hi.y - extent.lo.y) * 0.4f;
	if (m > halfW) m = halfW;
	if (m > halfH) m = halfH;
	if (p->x < extent.lo.x + m) p->x = extent.lo.x + m;
	if (p->y < extent.lo.y + m) p->y = extent.lo.y + m;
	if (p->x > extent.hi.x - m) p->x = extent.hi.x - m;
	if (p->y > extent.hi.y - m) p->y = extent.hi.y - m;
}

Bool SmartAI::updateEconomyFlee( Object* self, Bool& fleeing, UnsignedInt& nextCheckFrame,
																 Bool isBuilding )
{
	if (self == NULL)
		return FALSE;
	// A build order is a commitment -> never abandon it (same rule updateWorkerFlee applies to GLA
	// workers; dozers reach this function too, since they crush as well as flee).
	if (isBuilding)
	{
		fleeing = FALSE;
		return FALSE;
	}
	// Never issue a move to a dying/dead unit: a fresh move command keeps MODELCONDITION_MOVING set and
	// drives the AI state machine, which stops the death state from taking over -> the corpse freezes in
	// its last walk pose instead of playing its death animation. (Matches the base "do nothing if we're
	// dead" gate the AIUpdate callers apply after us.)
	if (self->isEffectivelyDead())
	{
		fleeing = FALSE;
		return FALSE;
	}
	// ⚠️⚠️ ECONOMY UNITS ONLY. This helper is reached from SupplyTruckAIUpdate, and the module is
	// not the same thing as the role: ChinookAIUpdate derives from it, and the China HELIX uses
	// ChinookAIUpdate while being a troop TRANSPORT with no harvest role at all. So every Helix
	// variant -- base, Boss, Infantry, Nuke and Tank General, 5 templates -- was quietly given
	// harvester self-preservation and would run away on its own. Play-test 2026-07-28: "some units
	// like china helix have flee as part of engage". Gating on the ROLE rather than on which module
	// happens to call us is what keeps the two from drifting apart again; the other 12 templates on
	// this module are genuine harvesters and are unaffected.
	const Bool isHauler  = self->isKindOf( KINDOF_HARVESTER );
	const Bool isBuilder = self->isKindOf( KINDOF_DOZER );
	if (!isHauler && !isBuilder)
	{
		fleeing = FALSE;
		return FALSE;
	}

	// Which switch governs this unit? Asked of the OBJECT rather than the call site, so the answer
	// cannot drift apart from what the player sees in the menu. A pure builder (dozer, no harvest
	// role) is on the dozer switch; haulers -- supply trucks, the Chinook -- stay on the harvester
	// one. (The GLA Worker is BOTH kinds and never arrives here -- it flees through updateWorkerFlee,
	// which picks its switch from the JOB it is currently doing rather than from KindOf.)
	const Bool pureBuilder = isBuilder && !isHauler;
	if (!isFeatureEnabled( pureBuilder ? FEATURE_DOZER_FLEE : FEATURE_HARVESTER_FLEE ))
	{
		fleeing = FALSE;
		return FALSE;
	}

	AIUpdateInterface* ai = self->getAIUpdateInterface();
	if (ai == NULL)
		return FALSE;

	// Never hijack a harvester the player is hand-driving.
	if (!isSelfPreservationAllowed( self ))
	{
		fleeing = FALSE;
		return FALSE;
	}

	const UnsignedInt now = (TheGameLogic != NULL) ? TheGameLogic->getFrame() : 0;
	// ~0.2s between threat scans. Was 15 (0.5s) -- too slow, the player could land several shots
	// before the harvester reacted at all (user report). 6 frames is a snappy but still cheap poll.
	static const UnsignedInt CHECK_INTERVAL = getenv("GENERALS42_HARV_REACT") ? (UnsignedInt)atoi(getenv("GENERALS42_HARV_REACT")) : 6;
	if (now < nextCheckFrame)
		return fleeing;                       // between checks: keep last decision, don't re-scan
	nextCheckFrame = now + CHECK_INTERVAL;

	const Real scanRange = 250.0f;
	ThreatInfo threat = assessThreat( self, self->getPosition(), scanRange );

	// Nothing that can actually hurt me -> resume normal work.
	if (threat.level == THREAT_SAFE)
	{
		if (fleeing)
		{
			fleeing = FALSE;
			SMARTAI_LOG("harvester id=%d threat cleared -> resume work\n", (Int)self->getID());
		}
		return FALSE;
	}

	const Coord3D* myPos = self->getPosition();
	const Bool isAir = self->isKindOf( KINDOF_AIRCRAFT );

	Object* base = findNearestFriendlyBase( self, 2500.0f );
	Real distToBase2 = 1.0e18f;
	if (base != NULL)
	{
		Real dbx = base->getPosition()->x - myPos->x, dby = base->getPosition()->y - myPos->y;
		distToBase2 = dbx*dbx + dby*dby;
	}
	const Real HOME_RADIUS = 220.0f;
	const Bool atBase = (distToBase2 < HOME_RADIUS * HOME_RADIUS);

	// (A) CRUSH a close crushable attacker (drive over it) -- encouraged ANY time we're attacked, not
	//     just at the depot (user). Short leash (120wu) + only-crushable targets (= slow infantry, which
	//     a harvester outruns) keeps it from being teased far into a trap. EXCEPTION: a genuinely LETHAL
	//     threat out in the OPEN is a pack / heavy hitter -- driving INTO it is suicide, so we flee
	//     instead (below). At a DEFENDED base we still crush even a lethal attacker (base guns cover us).
	//     A crushable attacker WITHIN the leash is crushed even under a lethal threat -- driving over it
	//     is an instant kill that removes the threat. A LETHAL threat that is NOT reachable to crush
	//     (a ranged rocket soldier, or too far) falls through to flee below.
	// Crush leash: how far a harvester will drive out to squish a crushable attacker. The common
	// ground rocket units that harass a base fire from 150-175wu (ChinaInfantryTankHunter=175,
	// rocket Humvee=150), so a short 120wu leash left the harvester unable to reach the very unit
	// shooting it -> it fell through to "endure" and just died (the user's "they never come to me").
	// 200wu reaches those attackers with a small overrun margin, still under HOME_RADIUS(220) so it
	// stays a doorstep-squish, not a cross-map chase into a trap. Tunable: GENERALS42_HARV_CRUSHLEASH.
	static const Real s_crushLeash = getenv("GENERALS42_HARV_CRUSHLEASH") ? (Real)atof(getenv("GENERALS42_HARV_CRUSHLEASH")) : 200.0f;
	// "Crush weak infantry, flee rocket PACKS" (project rule). If the ONLY things able to hurt me are a
	// lone/few crushable attackers, they're weak infantry -> HUNT them across my whole sensor range and
	// drive over them; never flee a single rocket soldier (that was the "escape first, then squish"
	// strangeness -- it fled while the soldier sat just past the 200wu leash, then flipped to crush when
	// it closed). A real PACK (>s_crushMax crushable) or ANY non-crushable threat (tank/aircraft) is not
	// worth charging -> fall back to the doorstep leash + flee below. The count gate self-corrects the
	// trap worry: if a soldier kites me toward more units, numThreats climbs past the cap and I break off
	// and flee. Tunable: GENERALS42_HARV_CRUSHMAX (pack threshold).
	static const Int s_crushMax = getenv("GENERALS42_HARV_CRUSHMAX") ? atoi(getenv("GENERALS42_HARV_CRUSHMAX")) : 2;
	const Bool huntable  = threat.allCrushable && (threat.numThreats <= s_crushMax);
	const Real crushRange = huntable ? scanRange : s_crushLeash;
	// Stances, economy movement axis: Engage is today's behaviour (crush what's crushable, flee what
	// isn't); Avoid drops the charge and only ever retreats. Hold never gets here at all -- it fails
	// the maySelfPreserve gate in isSelfPreservationAllowed above and just keeps working.
	const Bool crusher = !isAir && (self->getCrusherLevel() > 0) && Stance::mayMoveToAttack( self );
	SMARTAI_LOG("harvester id=%d %s crusherLevel=%d isAir=%d level=%d atBase=%d dps=%.0f n=%d hunt=%d range=%.0f\n",
		(Int)self->getID(), self->getTemplate()->getName().str(), (Int)self->getCrusherLevel(),
		(Int)isAir, (Int)threat.level, (Int)atBase, threat.incomingDps, threat.numThreats,
		(Int)huntable, crushRange);
	if (crusher)
	{
		Object* squish = findNearestCrushableEnemy( self, crushRange );
		SMARTAI_LOG("harvester id=%d crush-search: found=%d\n", (Int)self->getID(), (Int)(squish != NULL));
		if (squish != NULL)
		{
			// Drive THROUGH the target, not AT it. Moving to the target's exact cell makes the
			// pathfinder route ADJACENT and stop short (unit collision avoidance) -> the truck veers
			// off and only clips the infantry after several passes, which reads on screen as
			// "escapes first, then comes back to run it over". Aiming at a point PAST the target along
			// our approach vector makes the path cross the target's cell (crushers pathfind through
			// crushable cells), so the truck ploughs straight over it on the first pass -- decisive,
			// "drive over right away". Tunable overrun: GENERALS42_HARV_OVERRUN.
			static const Real s_overrun = getenv("GENERALS42_HARV_OVERRUN") ? (Real)atof(getenv("GENERALS42_HARV_OVERRUN")) : 70.0f;
			const Coord3D* mp = self->getPosition();
			const Coord3D* tp = squish->getPosition();
			Coord3D through = *tp;
			Real dx = tp->x - mp->x, dy = tp->y - mp->y;
			Real len = (Real)sqrt( dx*dx + dy*dy );
			if (len > 1.0f)
			{
				through.x = tp->x + (dx / len) * s_overrun;
				through.y = tp->y + (dy / len) * s_overrun;
			}
			ai->aiMoveToPosition( &through, CMD_FROM_AI );   // plough through it
			if (!fleeing)
				SMARTAI_LOG("harvester id=%d CRUSH attacker id=%d (atBase=%d) through=(%.0f,%.0f)\n",
					(Int)self->getID(), (Int)squish->getID(), (Int)atBase, through.x, through.y);
			fleeing = TRUE;   // override active (skip the harvest machine while ramming)
			return TRUE;
		}
	}

	// (B) Only a NUISANCE (and nothing crushed above) -> shrug it off, keep working. Exception,
	// HUMAN-owned AIR haulers: every threat the scan can even see on an air unit is an anti-air
	// weapon genuinely hitting it (nothing else may target aircraft), and the time-to-die estimate
	// under-reads sustained autocannon fire (clip reload time as the fire rate) -- a Chinook under
	// two Quad Cannons read "nuisance" and sat there. Fragile, cannot crush, cannot tank AA: any
	// threat flees. Human-only so the computer AI keeps its established behaviour (an AI change is
	// a difficulty change, decided separately).
	const Player* fleeOwner = self->getControllingPlayer();
	const Bool humanAirFlees = isAir && fleeOwner != NULL && fleeOwner->getPlayerType() == PLAYER_HUMAN;
	if (threat.level != THREAT_LETHAL && !humanAirFlees)
	{
		if (fleeing)
		{
			fleeing = FALSE;
			SMARTAI_LOG("harvester id=%d nuisance -> keep working\n", (Int)self->getID());
		}
		return FALSE;
	}

	// (C) LETHAL. A ground harvester at a defended base with nothing crushable ENDURES (base raid is the
	//     player's fight; "flee to base" is a no-op when standing on it). Everyone else -- ground caught
	//     in the OPEN, or ANY air harvester (fragile, can't crush or tank AA) -- FLEES (below).
	if (atBase && !isAir)
	{
		if (fleeing)
		{
			fleeing = FALSE;
			SMARTAI_LOG("harvester id=%d at base lethal, nothing to crush -> endure\n", (Int)self->getID());
		}
		return FALSE;
	}

	// (B) flee. Prefer base only if it's far enough to be a real destination (not where I'm standing).
	const Real fleeDist = 260.0f;
	Coord3D fleeDest;
	Bool toBase = FALSE;
	if (base != NULL && distToBase2 > HOME_RADIUS * HOME_RADIUS)
	{
		const Coord3D* bp = base->getPosition();
		Real bx = bp->x - myPos->x, by = bp->y - myPos->y;
		Real segLen2 = bx*bx + by*by;
		Bool blocked = FALSE;
		if (segLen2 > 1.0f)
		{
			// project the threat centroid onto the me->base segment; blocked if it sits on the road home
			Real tx = threat.centroid.x - myPos->x, ty = threat.centroid.y - myPos->y;
			Real t = (tx*bx + ty*by) / segLen2;
			if (t > 0.0f && t < 1.0f)
			{
				Real projx = myPos->x + t*bx, projy = myPos->y + t*by;
				Real dperp = (Real)sqrt( sqr(threat.centroid.x - projx) + sqr(threat.centroid.y - projy) );
				if (dperp < 120.0f)
					blocked = TRUE;
			}
		}
		if (!blocked)
		{
			fleeDest = *bp;
			toBase = TRUE;
		}
	}

	if (!toBase)
	{
		Real dx = myPos->x - threat.centroid.x, dy = myPos->y - threat.centroid.y;
		Real len = (Real)sqrt( dx*dx + dy*dy );
		if (len < 1.0f) { dx = 1.0f; dy = 0.0f; len = 1.0f; }
		fleeDest.x = myPos->x + (dx/len) * fleeDist;
		fleeDest.y = myPos->y + (dy/len) * fleeDist;
		fleeDest.z = myPos->z;
		clampFleeToMap( &fleeDest );
	}

	ai->aiMoveToPosition( &fleeDest, CMD_FROM_AI );
	if (!fleeing)
		SMARTAI_LOG("harvester id=%d %s (%s) FLEE %s dest=(%.0f,%.0f) dps=%.0f\n",
			(Int)self->getID(), self->getTemplate()->getName().str(), isAir ? "AIR" : "ground",
			toBase ? "toBase" : "away", fleeDest.x, fleeDest.y, threat.incomingDps);
	fleeing = TRUE;
	return TRUE;
}

// GLA worker: scatter away from the attacker (random-ish, deterministic) when not building.
Bool SmartAI::updateWorkerFlee( Object* self, Bool& fleeing, UnsignedInt& nextCheckFrame, Bool isBuilding,
																SmartFeature feature )
{
	if (self == NULL)
		return FALSE;
	// See updateEconomyFlee: never move a dying/dead worker, or its death animation is clobbered by a
	// stale scatter move and the corpse freezes mid-stride. This was the GLA-worker "frozen in last move
	// pose then vanishes" glitch -- the worker went idle on death, so we re-issued the scatter move.
	if (self->isEffectivelyDead())
	{
		fleeing = FALSE;
		return FALSE;
	}
	if (!isFeatureEnabled( feature ))
	{
		fleeing = FALSE;
		return FALSE;
	}
	// A build order is a commitment -> never flee mid-build (project rule).
	if (isBuilding)
	{
		fleeing = FALSE;
		return FALSE;
	}

	AIUpdateInterface* ai = self->getAIUpdateInterface();
	if (ai == NULL)
		return FALSE;
	if (!isSelfPreservationAllowed( self ))
	{
		fleeing = FALSE;
		return FALSE;
	}

	const UnsignedInt now = (TheGameLogic != NULL) ? TheGameLogic->getFrame() : 0;
	static const UnsignedInt CHECK_INTERVAL = getenv("GENERALS42_HARV_REACT") ? (UnsignedInt)atoi(getenv("GENERALS42_HARV_REACT")) : 6;
	if (now < nextCheckFrame)
		return fleeing;
	nextCheckFrame = now + CHECK_INTERVAL;

	ThreatInfo threat = assessThreat( self, self->getPosition(), 250.0f );
	if (threat.level != THREAT_LETHAL)
	{
		if (fleeing)
		{
			fleeing = FALSE;
			SMARTAI_LOG("worker id=%d threat cleared -> resume work\n", (Int)self->getID());
		}
		return FALSE;
	}

	// Scatter: head directly away from the attacker centroid, plus a per-worker angular bias so a
	// group scatters APART (each worker fans a slightly different way) while each COMMITS to one
	// direction (no zigzag). The bias is derived from the unit id -> deterministic by construction
	// (lockstep-safe) and stable across the whole flee, so the worker actually gets away.
	// COMMIT to a scatter destination and run to it -- only (re)pick a new one when we START fleeing, or
	// when we've gone idle (reached the last dest but the threat persists). Previously this re-issued a
	// fresh move EVERY 0.5s; since the flee direction is measured against the (moving) attacker, the
	// target kept shifting and the worker oscillated in place -- the "moving in one place, kinda stuck"
	// glitch the user saw. Now it picks once, runs, and only re-scatters on arrival.
	if (!fleeing || ai->isIdle())
	{
		const Coord3D* myPos = self->getPosition();
		Real dx = myPos->x - threat.centroid.x, dy = myPos->y - threat.centroid.y;
		Real awayAngle = (Real)atan2( dy, dx );
		Real bias = (((Real)((Int)self->getID() % 90)) / 90.0f - 0.5f) * 1.4f;   // ~ +/-40 deg, stable per worker
		Real ang = awayAngle + bias;
		const Real fleeDist = 240.0f;

		Coord3D fleeDest;
		fleeDest.x = myPos->x + (Real)cos( ang ) * fleeDist;
		fleeDest.y = myPos->y + (Real)sin( ang ) * fleeDist;
		fleeDest.z = myPos->z;
		clampFleeToMap( &fleeDest );

		// Cornered: if clamping the away-vector against the map edge collapsed the destination back
		// onto (nearly) our own position, there's nowhere left to run. Issuing that ~0-length move is
		// what made a trapped worker jitter in place in the corner (user report). Hold still instead --
		// stopping is better than the glitch (the worker is trapped either way). It re-checks each
		// interval, so the instant a lane opens (attacker moves, clamp no longer collapses) it runs again.
		Real mdx = fleeDest.x - myPos->x, mdy = fleeDest.y - myPos->y;
		if ((mdx*mdx + mdy*mdy) < (45.0f * 45.0f))
		{
			SMARTAI_LOG("worker id=%d cornered -> hold (no room to flee)\n", (Int)self->getID());
		}
		else
		{
			ai->aiMoveToPosition( &fleeDest, CMD_FROM_AI );
			if (!fleeing)
				SMARTAI_LOG("worker id=%d SCATTER dest=(%.0f,%.0f) dps=%.0f\n",
					(Int)self->getID(), fleeDest.x, fleeDest.y, threat.incomingDps);
		}
	}
	fleeing = TRUE;
	return TRUE;
}

// Nearest enemy crusher within `range` that can crush `self` AND is CLOSING on it (moving toward it).
static Object* findNearestApproachingCrusher( const Object* self, Real range )
{
	if (ThePartitionManager == NULL || self == NULL)
		return NULL;
	// Include NEUTRAL as well as ENEMIES: a crusher that can crush me is a threat regardless of the
	// exact Player relationship (scenario hostiles can read NEUTRAL); canCrushOrSquish below is the
	// real gate, and allies won't pass it.
	PartitionFilterRelationship fRel( self, PartitionFilterRelationship::ALLOW_ENEMIES | PartitionFilterRelationship::ALLOW_NEUTRAL );
	PartitionFilterAlive        fAlive;
	PartitionFilter* filters[] = { &fRel, &fAlive, NULL };
	ObjectIterator* iter = ThePartitionManager->iterateObjectsInRange( self, range, FROM_CENTER_2D, filters );
	MemoryPoolObjectHolder hold(iter);
	Object* best = NULL;
	Real bestD2 = 1.0e18f;
	const Coord3D* myPos = self->getPosition();
	for (Object* e = iter->first(); e; e = iter->next())
	{
		if (e == self || e->isEffectivelyDead())
			continue;
		if (e->getCrusherLevel() == 0)
			continue;
		if (!e->canCrushOrSquish( (Object*)self, TEST_CRUSH_OR_SQUISH ))
			continue;                                   // allies / non-crushing-matchups drop here
		PhysicsBehavior* ph = e->getPhysics();
		if (ph == NULL || ph->getVelocityMagnitude() < 0.5f)
			continue;                                   // not moving -> not "bearing down"
		// closing? velocity must point roughly toward me.
		const Coord3D* v = ph->getVelocity();
		Real toMeX = myPos->x - e->getPosition()->x, toMeY = myPos->y - e->getPosition()->y;
		if (v->x * toMeX + v->y * toMeY <= 0.0f)
			continue;                                   // moving away / across -> ignore
		Real d2 = toMeX*toMeX + toMeY*toMeY;
		if (d2 < bestD2) { bestD2 = d2; best = e; }
	}
	return best;
}

Bool SmartAI::updateCrushEvade( Object* self, UnsignedInt& evadeReadyFrame )
{
	if (!isFeatureEnabled( FEATURE_CRUSH_DODGE ))
		return FALSE;
	if (self == NULL)
		return FALSE;
	// Don't move a dying/dead unit (see updateEconomyFlee): a stale evade hop clobbers the death anim.
	if (self->isEffectivelyDead())
		return FALSE;
	// Don't yank a unit out of a committed special ability (capturing/sabotaging a building, etc.) to
	// dodge — the hop would cancel the capture and it would neither stop nor finish. A SpecialAbility
	// (capture-building, etc.) sets OBJECT_STATUS_IS_USING_ABILITY for its whole duration; stay put.
	if (self->testStatus( OBJECT_STATUS_IS_USING_ABILITY ))
		return FALSE;
	// Only foot infantry evade. (Whether a given tank can actually crush THIS infantry is checked
	// per-crusher in findNearestApproachingCrusher via canCrushOrSquish — note crushableLevel==0
	// means MOST crushable, so we must NOT gate it out here.)
	if (!self->isKindOf( KINDOF_INFANTRY ))
		return FALSE;
	// ⚠️ HUMAN-owned infantry only (design decision, play-test 2026-07-28: "disable our version of evade
	// for AI infantry, it seems to play against normal orders which can also be evade"). The AI and
	// map scripts already move their infantry out of the way in their own ways, and our dodge
	// fights those instead of adding to them. The player's
	// own infantry keep it, because the player has no other mechanism doing the same job for them.
	// GENERALS42_CRUSHDODGE_AI=1 re-enables it for AI units (A/B only).
	static const Bool s_dodgeForAI = (getenv("GENERALS42_CRUSHDODGE_AI") != NULL
																		&& atoi(getenv("GENERALS42_CRUSHDODGE_AI")) != 0);
	if (!s_dodgeForAI)
	{
		const Player* owner = self->getControllingPlayer();
		if (owner == NULL || owner->getPlayerType() != PLAYER_HUMAN)
			return FALSE;
	}
	AIUpdateInterface* ai = self->getAIUpdateInterface();
	if (ai == NULL)
		return FALSE;

	const UnsignedInt now = (TheGameLogic != NULL) ? TheGameLogic->getFrame() : 0;
	// Stagger the (cheap-but-not-free) scan across units by id so we don't scan every infantry every
	// frame; each infantry looks ~ every 8 frames.
	if (((now + (UnsignedInt)self->getID()) % 8) != 0)
		return FALSE;
	// Evade cooldown (the main balance dial): can't dodge again until this frame.
	if (now < evadeReadyFrame)
		return FALSE;

	static const Real react = getenv("GENERALS42_EVADE_RANGE") ? (Real)atof(getenv("GENERALS42_EVADE_RANGE")) : 120.0f;   // 70->85->120: play-test verdict "good, still crushable" (2026-07-18)
	Object* crusher = findNearestApproachingCrusher( self, react );
	if (crusher == NULL)
		return FALSE;

	// Sidestep perpendicular to the tank's heading, toward the side I'm already on (shortest way out
	// of its path). Short hop, then resume.
	PhysicsBehavior* cph = crusher->getPhysics();
	const Coord3D* cv = (cph != NULL) ? cph->getVelocity() : NULL;
	Real hx = (cv != NULL) ? cv->x : 1.0f, hy = (cv != NULL) ? cv->y : 0.0f;
	Real hlen = (Real)sqrt( hx*hx + hy*hy );
	if (hlen < 0.01f) { hx = 1.0f; hy = 0.0f; hlen = 1.0f; }
	hx /= hlen; hy /= hlen;
	const Coord3D* myPos = self->getPosition();
	Real toMeX = myPos->x - crusher->getPosition()->x, toMeY = myPos->y - crusher->getPosition()->y;
	Real cross = hx * toMeY - hy * toMeX;               // which side of the tank's line I'm on
	Real side = (cross >= 0.0f) ? 1.0f : -1.0f;
	Real perpX = -hy * side, perpY = hx * side;

	static const Real dodgeDist = getenv("GENERALS42_EVADE_DIST") ? (Real)atof(getenv("GENERALS42_EVADE_DIST")) : 55.0f;
	Coord3D dodge;
	dodge.x = myPos->x + perpX * dodgeDist;
	dodge.y = myPos->y + perpY * dodgeDist;
	dodge.z = myPos->z;
	clampFleeToMap( &dodge );

	if (!ai->stepAside( dodge ))
		return FALSE;
	static const Real cooldownSec = getenv("GENERALS42_EVADE_CD") ? (Real)atof(getenv("GENERALS42_EVADE_CD")) : 0.5f;   // 2.0->1.5->0.5: play-test verdict "good, still crushable" (2026-07-18)
	evadeReadyFrame = now + (UnsignedInt)(cooldownSec * (Real)LOGICFRAMES_PER_SECOND);
	SMARTAI_LOG("infantry id=%d EVADE crusher id=%d dest=(%.0f,%.0f)\n",
		(Int)self->getID(), (Int)crusher->getID(), dodge.x, dodge.y);
	return TRUE;
}

// ---------------------------------------------------------------------------------------------------
// self-harm avoidance for splash weapons
// ---------------------------------------------------------------------------------------------------
Bool SmartAI::wouldSplashHitFriendlies( Object* self, const Coord3D* targetPos, Real splashRadius, Int unitThreshold )
{
	if (ThePartitionManager == NULL || self == NULL || targetPos == NULL || splashRadius <= 0.0f)
		return FALSE;

	PartitionFilterRelationship fRel( self, PartitionFilterRelationship::ALLOW_ALLIES );
	PartitionFilterAlive        fAlive;
	PartitionFilter* filters[] = { &fRel, &fAlive, NULL };
	ObjectIterator* iter = ThePartitionManager->iterateObjectsInRange( targetPos, splashRadius, FROM_CENTER_2D, filters );
	MemoryPoolObjectHolder hold(iter);

	Int structs = 0, units = 0;
	for (Object* e = iter->first(); e; e = iter->next())
	{
		if (e == self || e->isEffectivelyDead())
			continue;
		if (e->isKindOf( KINDOF_STRUCTURE ))
			structs++;
		else
			units++;
	}
	// Any friendly building in the blast -> never (blowing up your own base is always bad). Friendly
	// mobile units veto only once a real CLUSTER is caught -- trading a stray unit or two for a good
	// hit on an enemy is fine; wiping out your own squad is not. `unitThreshold` is the "natural" dial.
	return (structs >= 1) || (units >= unitThreshold);
}

Real SmartAI::splashRadiusOf( Object* self )
{
	if (self == NULL)
		return 0.0f;
	Weapon* w = self->getCurrentWeapon();
	if (w == NULL)
		return 0.0f;
	return w->getPrimaryDamageRadius( self );
}

Bool SmartAI::wouldFireSelfHarmAtPos( Object* self, const Coord3D* pos )
{
	if (!isFeatureEnabled( FEATURE_SMART_TARGET ) || self == NULL || pos == NULL)
		return FALSE;
	Real r = splashRadiusOf( self );
	if (r < 15.0f)
		return FALSE;                                   // not a meaningful splash weapon
	// Was 3, i.e. "a stray unit or two is a fair trade". Play-test 2026-07-28: Inferno Cannons
	// "happily shoot next to other inferno canons even next to each other" -- one neighbour in the
	// blast, which a threshold of 3 waves straight through. 1 is the setting that matches the report,
	// and it is affordable because the veto covers AUTO-fire only: an explicit player attack order is
	// exempt at the fire gate (AIStates.cpp, CMD_FROM_PLAYER), so ordering the shot still takes it.
	// ⚠ AI-owned units are never CMD_FROM_PLAYER, so they get the strict treatment on every shot --
	// if AI artillery goes quiet in play, this is the dial (GENERALS42_SELFHARM_UNITS=3 = the old one).
	static const Int s_thresh = getenv("GENERALS42_SELFHARM_UNITS") ? atoi(getenv("GENERALS42_SELFHARM_UNITS")) : 1;
	return wouldSplashHitFriendlies( self, pos, r, (s_thresh < 1) ? 1 : s_thresh );
}

Bool SmartAI::wouldFireSelfHarm( Object* self, Object* victim )
{
	if (self == NULL || victim == NULL)
		return FALSE;
	return wouldFireSelfHarmAtPos( self, victim->getPosition() );
}

SmartAI::SplashSelfHarmFilter::SplashSelfHarmFilter( Object* self )
	: m_self(self), m_radius(0.0f), m_unitThreshold(3)
{
	if (!isFeatureEnabled( FEATURE_SMART_TARGET ) || self == NULL)
		return;
	Weapon* w = self->getCurrentWeapon();
	if (w == NULL)
		return;
	Real r = splashRadiusOf( self );
	if (r < 15.0f)
		return;                                         // not a meaningful splash weapon -> inactive
	m_radius = r;
	static const Int s_thresh = getenv("GENERALS42_SELFHARM_UNITS") ? atoi(getenv("GENERALS42_SELFHARM_UNITS")) : 1;
	m_unitThreshold = (s_thresh < 1) ? 1 : s_thresh;
}

Bool SmartAI::SplashSelfHarmFilter::allow( Object* candidate )
{
	if (m_radius <= 0.0f || candidate == NULL)
		return TRUE;
	// Reject (return FALSE) if firing at this candidate would splash our own stuff.
	Bool selfHarm = wouldSplashHitFriendlies( m_self, candidate->getPosition(), m_radius, m_unitThreshold );
	if (selfHarm)
		SMARTAI_LOG("selfharm id=%d REJECT target=%d splashR=%.0f\n",
			(Int)m_self->getID(), (Int)candidate->getID(), m_radius);
	return !selfHarm;
}

// ---------------------------------------------------------------------------------------------------
// auto-crush (extend the engine's AI-only crush-pursuit to human players)
// ---------------------------------------------------------------------------------------------------
Bool SmartAI::shouldAutoCrush( Object* self, Object* victim )
{
	if (!isFeatureEnabled( FEATURE_AUTO_CRUSH ))
		return FALSE;
	if (self == NULL || victim == NULL)
		return FALSE;
	if (victim->getContainedBy() != NULL)
		return FALSE;                                   // can't crush garrisoned/loaded units
	if (self->isKindOf( KINDOF_DONT_AUTO_CRUSH_INFANTRY ))
		return FALSE;                                   // e.g. units we never want charging in
	if (self->getCrusherLevel() == 0)
		return FALSE;
	// Stances: crushing means driving INTO the victim. Acting on their own, Hold and Avoid shoot (or
	// don't) from where they stand; under an engage order they still charge.
	if (!Stance::mayMoveToAttack( self ))
		return FALSE;
	if (!self->canCrushOrSquish( victim, TEST_CRUSH_OR_SQUISH ))
		return FALSE;
	// Retro42 (2026-08-16): never decide to crush something standing where I cannot drive. Found
	// by the base-Generals patrol bench: Rangers on a rock patch were "crushable" by every rule
	// above, so four tanks 40wu away kept choosing the crush, failed the approach, dropped back to
	// idle, re-acquired and chose it again -- 90 engagements and 35 seconds before one of them
	// shot. The destination cell's passability for MY locomotor is one grid lookup; if it fails,
	// the retail path (shoot it) is what happens next. Same check in base's shouldAutoCrush.
	const AIUpdateInterface* selfAI = self->getAI();
	if (selfAI != NULL && TheAI != NULL && TheAI->pathfinder() != NULL
			&& !TheAI->pathfinder()->validMovementPosition( self->getCrusherLevel() > 0, victim->getLayer(),
					selfAI->getLocomotorSet(), victim->getPosition() ))
		return FALSE;

	// committed-damage ledger reader: don't charge a victim ANOTHER CRUSHER has already committed to -- two tanks
	// driving at the same infantryman is pure waste. Note this deliberately ignores shooters' claims:
	// crushing is instant and tank guns do 10% to infantry, so the crush should win and the SHOOTERS
	// should retarget (which they do -- a crush books lethal damage, see the claim site in AI.cpp).
	if (AITargetScoring::isCrushClaimedByOther( victim->getID(), self->getID() ))
	{
		SMARTAI_LOG("autocrush id=%d SKIPS victim id=%d (another crusher has it)\n", (Int)self->getID(), (Int)victim->getID());
		return FALSE;
	}

	return TRUE;
}

// The damage a shot of `w` does on average to a unit whose hull ends `hull` from its middle, which is `away`
// from the point aimed at. A shot that scatters lands up to `scatter` off, any distance and side alike.
static Real averageBlastDamage( const Object* self, const Weapon* w, const Object* hurt, Real away, Real scatter )
{
	const Real hull = hurt->getGeometryInfo().getBoundingSphereRadius();
	if (scatter <= 0.0f)
		return w->estimateBlastDamage( self, hurt, max( 0.0f, away - hull ) );
	const Int RINGS = 3, SIDES = 4;                         // half a circle: the other half is its mirror image
	Real sum = 0.0f;
	for (Int r = 0; r < RINGS; ++r)
	{
		const Real off = scatter * (r + 0.5f) / RINGS;
		for (Int i = 0; i < SIDES; ++i)
		{
			const Real between = sqrtf( max( 0.0f, away*away + off*off - 2.0f*away*off*Cos( PI * (i + 0.5f) / SIDES ) ) );
			sum += w->estimateBlastDamage( self, hurt, max( 0.0f, between - hull ) );
		}
	}
	return sum / (RINGS * SIDES);
}

Bool SmartAI::wouldShotCostMoreThanItGains( const Object* self, Weapon* w, const Object* victim )
{
	static const Bool s_off = (getenv("GENERALS42_HOLDFIRE") != NULL && atoi(getenv("GENERALS42_HOLDFIRE")) == 0);
	if (s_off || !behaviourChangesApply())
		return FALSE;
	if (self == NULL || w == NULL || victim == NULL || ThePartitionManager == NULL)
		return FALSE;

	// An explicit player attack on this very victim is obeyed. "Explicit" is the top AI state (a direct
	// attack order whose goal IS this victim), not getLastCommandSource() alone: a turret firing at its
	// own target while the hull walks a player's move order also reads CMD_FROM_PLAYER.
	AIUpdateInterface* ai = const_cast<Object*>( self )->getAI();
	if (ai != NULL && ai->getLastCommandSource() == CMD_FROM_PLAYER)
	{
		const AIStateType top = ai->getAIStateType();
		if ((top == AI_ATTACK_OBJECT || top == AI_FORCE_ATTACK_OBJECT || top == AI_ATTACK_AND_FOLLOW_OBJECT)
				&& ai->getGoalObject() == victim)
			return FALSE;
	}

	const WeaponTemplate* wt = w->getTemplate();
	const Real blast = w->getBlastRadius( self );
	if (blast <= 0.0f || wt->getDamageDealtAtSelfPosition() || (wt->getAffectsMask() & WEAPON_AFFECTS_ALLIES) == 0)
		return FALSE;                                   // hurts nothing but its target, or no ally at all

	if (victim->isSignificantlyAboveTerrain())
		return FALSE;                                   // the blast is up there, our own units are on the ground

	const Coord3D at = *victim->getPosition();              // shells and missiles make for the middle of the target
	const Real gapX = at.x - self->getPosition()->x, gapY = at.y - self->getPosition()->y;
	const Real gap = sqrtf( gapX*gapX + gapY*gapY );
	const Real halfHull = 0.5f * victim->getGeometryInfo().getBoundingCircleRadius();
	const Real MAX_FLIGHT = 4.0f * LOGICFRAMES_PER_SECOND;  // further ahead a unit's present motion says nothing
	const Real flight = min( MAX_FLIGHT, w->estimateFlightTime( gap ) );

	const Real scatter = wt->getScatterRadius() + (victim->isKindOf( KINDOF_INFANTRY ) ? wt->getInfantryInaccuracyDist() : 0.0f);
	// a shot that scatters goes to a place on the ground, any other one follows the target
	const PhysicsBehavior* victimPhysics = scatter > 0.0f ? NULL : victim->getPhysics();
	const Real victimVX = victimPhysics ? victimPhysics->getVelocity()->x : 0.0f;
	const Real victimVY = victimPhysics ? victimPhysics->getVelocity()->y : 0.0f;

	// Artillery fires from afar into a fight its own side is closing in on. Its shots are seconds in the air and
	// what they leave behind burns on, so it holds as soon as an ally comes into reach of the shot at any moment of it.
	const Real ARTILLERY_RANGE = 250.0f;
	const Bool artillery = w->getAttackRange( self ) >= ARTILLERY_RANGE;
	const Real danger = artillery ? max( blast + scatter, wt->getAftermathRadius() ) : blast + scatter;
	const Real BIGGEST_HULL = 48.0f, FASTEST_UNIT = 4.0f;    // wu, wu/frame
	PartitionFilterRelationship fRel( self, PartitionFilterRelationship::ALLOW_ALLIES | PartitionFilterRelationship::ALLOW_ENEMIES );
	PartitionFilterAlive        fAlive;
	PartitionFilter* filters[] = { &fRel, &fAlive, NULL };
	ObjectIterator* iter = ThePartitionManager->iterateObjectsInRange( &at, danger + BIGGEST_HULL + FASTEST_UNIT * flight,
			FROM_CENTER_2D, filters );
	MemoryPoolObjectHolder hold(iter);
	Real gain = 0.0f, cost = 0.0f;                          // damage to enemies around the target, and to allies
	Bool crushed = FALSE;                                   // an ally drives over the target in the meantime
	for (Object* a = iter->first(); a; a = iter->next())
	{
		const PhysicsBehavior* physics = a->getPhysics();
		if (a == self || a == victim || a->getAI() == NULL || physics == NULL || a->isKindOf( KINDOF_PROJECTILE )
				|| a->isSignificantlyAboveTerrain())
			continue;
		const Bool ally = self->getRelationship( a ) == ALLIES;
		const Bool spared = ally && (wt->getAffectsMask() & WEAPON_DOESNT_AFFECT_SIMILAR) && a->getTemplate()->isEquivalentTo( self->getTemplate() );
		if (spared && !(artillery && wt->getAftermathRadius() > 0.0f))
			continue;
		const Real vx = physics->getVelocity()->x, vy = physics->getVelocity()->y;

		// how far it is from the target when the shot arrives, and the nearest it comes until then
		const Real px = a->getPosition()->x - at.x, py = a->getPosition()->y - at.y;
		const Real rx = vx - victimVX, ry = vy - victimVY;
		const Real thenX = px + rx*flight, thenY = py + ry*flight;
		const Real rr = rx*rx + ry*ry;
		const Real t = rr > 0.0f ? max( 0.0f, min( flight, -(px*rx + py*ry) / rr ) ) : 0.0f;
		const Real nx = px + rx*t, ny = py + ry*t;
		const Real nearest = sqrtf( nx*nx + ny*ny );
		const Real hull = a->getGeometryInfo().getBoundingSphereRadius();
		if (artillery && ally && nearest <= hull + (spared ? wt->getAftermathRadius() : danger))
			return TRUE;
		const Real away = sqrtf( thenX*thenX + thenY*thenY );
		if (away <= hull + blast + scatter)
			(ally ? cost : gain) += averageBlastDamage( self, w, a, away, scatter );
		if (ally && !crushed && a->canCrushOrSquish( const_cast<Object*>( victim ) ))
			crushed = nearest <= a->getGeometryInfo().getBoundingCircleRadius() + halfHull;
	}
	if (cost <= 0.0f)
		return FALSE;
	// a target that is about to be crushed is dead without the shot
	if (!crushed)
		gain += w->estimateWeaponDamage( self, victim );
	const Real OWN_LOSS_WEIGHT = 5.0f;                      // a shot must be worth far more than it costs its own side
	return cost * OWN_LOSS_WEIGHT >= gain;
}

// ---------------------------------------------------------------------------------------------------
// self-preservation authority gate
// ---------------------------------------------------------------------------------------------------
Bool SmartAI::isSelfPreservationAllowed( const Object* self )
{
	if (self == NULL)
		return FALSE;

	const AIUpdateInterface* ai = self->getAIUpdateInterface();
	if (ai == NULL)
		return FALSE;

	// (The menu background is handled once for every feature in isFeatureEnabled.)

	// If the unit is actively executing a fresh explicit order, obey it — do not self-preserve.
	// Idle units (and units auto-acquiring / on AI orders) are fair game.
	//
	// CMD_FROM_SCRIPT counts as explicit. A map script's order is a designer driving the unit, and
	// hijacking it breaks authored sequences: found 2026-07-28 in the MENU BACKGROUND, which is a
	// real simulated map -- all three of its Chinooks (haulers, so they ride the harvester switch),
	// a Helix and three supply trucks were abandoning their scripted flight to "flee toBase" from
	// the scripted battle they are supposed to fly through. The same gate governs campaign and
	// Challenge missions, where a scripted supply run under fire would do the same.
	// The !isIdle() clause still applies, so a unit whose scripted order has completed is fair game
	// again -- exactly the rule the player's own orders get.
	const CommandSourceType src = ai->getLastCommandSource();
	if ((src == CMD_FROM_PLAYER || src == CMD_FROM_SCRIPT) && !ai->isIdle())
		return FALSE;

	// Stances: Hold is the "stays exactly where I put it" rung and gives up the crush-dodge and the
	// harvester flee to keep that promise — the unit eats the tank. Avoid keeps both: in ZH moving
	// does not break stealth but FIRING does, so a hold-fire Jarmen Kell should still step out from
	// under a tank.
	if (!Stance::maySelfPreserve( self ))
		return FALSE;

	return TRUE;
}

// ---------------------------------------------------------------------------------------------------
// Who shot me just now, that I could shoot back? Retro42 @feature 20/08/2026
// ---------------------------------------------------------------------------------------------------
Object* SmartAI::findRecentArmedAttacker( Object* self )
{
	if (self == NULL || TheGameLogic == NULL)
		return NULL;
	const BodyModuleInterface* body = self->getBodyModule();
	if (body == NULL || body->getLastDamageTimestamp() == 0)
		return NULL;
	// Damage older than the window is history, not an ongoing fight.
	static const UnsignedInt WINDOW = getenv("GENERALS42_ANSWER_WINDOW")
			? (UnsignedInt)atoi(getenv("GENERALS42_ANSWER_WINDOW")) : 2 * LOGICFRAMES_PER_SECOND;
	if (TheGameLogic->getFrame() > body->getLastDamageTimestamp() + WINDOW)
		return NULL;
	const DamageInfo* info = body->getLastDamageInfo();
	if (info == NULL)
		return NULL;
	Object* attacker = TheGameLogic->findObjectByID( info->in.m_sourceID );
	if (attacker == NULL || attacker->isEffectivelyDead())
		return NULL;
	if (self->getRelationship( attacker ) != ENEMIES)
		return NULL;
	CanAttackResult r = self->getAbleToAttackSpecificObject( ATTACK_NEW_TARGET, attacker, CMD_FROM_AI );
	if (r != ATTACKRESULT_POSSIBLE && r != ATTACKRESULT_POSSIBLE_AFTER_MOVING)
		return NULL;
	return attacker;
}

// ---------------------------------------------------------------------------------------------------
// Finishing GLA rebuild holes (see the header). Retro42 @feature 20/08/2026
// ---------------------------------------------------------------------------------------------------
Object* SmartAI::findRebuildHoleToFinish( Object* self )
{
	static const Bool s_off = (getenv("GENERALS42_NOHOLETHREAT") != NULL && atoi(getenv("GENERALS42_NOHOLETHREAT")) != 0);
	if (s_off)
		return NULL;
	if (self == NULL || !SmartAI::behaviourChangesApply())
		return NULL;

	// Human-controlled units only: the computer AI keeps its retail acquisition, so this is not a
	// difficulty change.
	const Player* owner = self->getControllingPlayer();
	if (owner == NULL || owner->getPlayerType() != PLAYER_HUMAN)
		return NULL;

	// A stance that forbids opening fire on the unit's own initiative forbids this too. No movement
	// happens (in-range only), so the move permission is not required.
	if (!Stance::mayAutoAcquire( self ))
		return NULL;

	// Someone armed is shooting me RIGHT NOW: that is the important target, not the hole.
	// (Reached when the idle mood scan returned nothing, which can happen when the attacker sits
	// beyond acquire range -- a base defence firing from its own longer range.)
	if (Object* attacker = findRecentArmedAttacker( self ))
	{
		SMARTAI_LOG("holethreat f%d id=%d answers attacker id=%d instead\n",
			TheGameLogic->getFrame(), (Int)self->getID(), (Int)attacker->getID());
		return attacker;
	}

	Weapon* w = self->getCurrentWeapon();
	if (w == NULL)
		return NULL;
	Real range = w->getAttackRange( self );
	if (range <= 0.0f)
		return NULL;

	PartitionFilterRelationship   fRel( self, PartitionFilterRelationship::ALLOW_ENEMIES );
	PartitionFilterAcceptByKindOf fKind( MAKE_KINDOF_MASK(KINDOF_REBUILD_HOLE), KINDOFMASK_NONE );
	PartitionFilterAlive          fAlive;
	PartitionFilter* filters[] = { &fRel, &fKind, &fAlive, NULL };

	// FROM_BOUNDINGSPHERE_2D matches how weapon range treats a large footprint (the hole keeps the
	// dead structure's geometry).
	Object* hole = ThePartitionManager->getClosestObject( self, range, FROM_BOUNDINGSPHERE_2D, filters );
	if (hole == NULL)
		return NULL;

	CanAttackResult result = self->getAbleToAttackSpecificObject( ATTACK_NEW_TARGET, hole, CMD_FROM_AI );
	if (result != ATTACKRESULT_POSSIBLE && result != ATTACKRESULT_POSSIBLE_AFTER_MOVING)
		return NULL;

	SMARTAI_LOG("holethreat f%d id=%d finishes hole id=%d\n", TheGameLogic->getFrame(), (Int)self->getID(), (Int)hole->getID());
	return hole;
}
