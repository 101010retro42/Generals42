/*
**  Smart Behavior common layer (unit-AI self-preservation).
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
**	The shared "read the situation, act smart"
**	plumbing. It is INERT on its own — it changes no behavior until a feature (harvester
**	flee, crush balance, ...) calls into it. Guiding rule: everything here exists to make the
**	game more FUN; a behavior that doesn't feel fun/natural in play-test gets dropped, not polished.
*/
#pragma once
#ifndef _AI_SMART_BEHAVIOR_H_
#define _AI_SMART_BEHAVIOR_H_

#include "Lib/BaseType.h"   // Bool/Real/Int/Coord3D
#include "GameLogic/PartitionManager.h"  // PartitionFilter base for the self-harm filter

class Object;
class Weapon;

namespace SmartAI
{

	// --- Config layer (menu opt-out) --------------------------------------------------------
	// Each smart behavior is one togglable feature. Resolved as:
	//     env override (GENERALS42_*, ignored in multiplayer) -> default.
	// A feature ships default-OFF until a play-test approves it, then its default flips to ON in
	// the .cpp feature table (several already have). A menu page for these is future work; today
	// the environment override is the only user-facing control.
	enum SmartFeature
	{
		FEATURE_HARVESTER_FLEE = 0,   // haulers flee lethal attackers
		FEATURE_AUTO_CRUSH,           // vehicles crush weak infantry on their own
		FEATURE_CRUSH_DODGE,          // infantry sidestep an incoming crusher
		FEATURE_SMART_TARGET,         // coordinated target picking (also gates the splash self-harm veto)
		// Builders are a SEPARATE switch from haulers on purpose: giving dozers self-preservation is a
		// much more visible change to ordinary play than the harvester one (retail dozers just stand
		// still and die), so it has to be shippable and togglable on its own. Ordinals are not
		// persisted anywhere, so entries may be added or removed freely.
		FEATURE_DOZER_FLEE,
		FEATURE_COUNT
	};
	Bool isFeatureEnabled( SmartFeature f );

	// ⚠️⚠️ ONE answer to "may a Generals42 behaviour change act here at all", for every such change --
	// the SmartAI features, the unit stances, the long-range standoff, guard settle-facing, and
	// anything added later. Today it means "not in the menu background".
	//
	// That background is a REAL simulated map: real units, real AI, real map scripts, a scripted
	// camera flying over a scripted battle. It is why our features reached it at all, and in it they
	// are pure damage -- found 2026-07-28 with all three of its Chinooks, a Helix and three supply
	// trucks abandoning their authored flight to flee the battle they exist to fly through. It is
	// decoration; nothing in it should take its own initiative.
	//
	// Keep every gate calling THIS rather than testing the game mode locally, so the rule stays one
	// rule. (Scripted units inside real missions are a separate, narrower promise: see
	// isSelfPreservationAllowed, which treats CMD_FROM_SCRIPT as an explicit order.)
	Bool behaviourChangesApply();

	// --- Threat assessment ----------------------------------------------------------------------
	// "How much danger am I in right now?" — the single primitive reused by every self-preservation
	// feature. Scans enemies near a position that can actually hurt `self`, sums their estimated
	// incoming DPS (armor-aware), and classifies the situation.
	enum ThreatLevel
	{
		THREAT_SAFE = 0,   // nothing that can hurt me
		THREAT_NUISANCE,   // annoying but survivable (e.g. a couple of crushable infantry)
		THREAT_LETHAL      // will kill me soon if I stay
	};
	struct ThreatInfo
	{
		ThreatLevel level;
		Real        incomingDps;   // estimated enemy damage-per-second focused on `self`
		Int         numThreats;    // # of enemies that can damage `self`
		Bool        allCrushable;  // `self` is a crusher AND could crush every threat found
		Coord3D     centroid;      // mean position of the threats (valid only if numThreats > 0)
	};
	// scanRange in world units. `atPos` is where to assess from (usually self's position, but can be
	// a hypothetical spot, e.g. "would I be safe over there?").
	ThreatInfo assessThreat( const Object* self, const Coord3D* atPos, Real scanRange );

	// --- Crush balance --------------------------------------------------------------------------
	// Should `self` auto-crush `victim` (drive over it) instead of shooting? The engine already does
	// this for AI players (wantToSquishTarget / crush-pursuit); this EXTENDS it to human players when
	// FEATURE_AUTO_CRUSH is on. Callers have usually already checked turret; this adds the feature
	// gate + the crushable/allowed guards. Keeps it "not too good": only real crushers vs crushable,
	// non-garrisoned targets, and never units flagged DONT_AUTO_CRUSH_INFANTRY.
	Bool shouldAutoCrush( Object* self, Object* victim );

	// Would a shot of weapon `w` at `victim` do more harm to us than good? Compares the damage to the enemies
	// in the blast with the damage to our own and allied units in it, each where it will be when the shot
	// arrives. A target an ally is about to crush gains nothing. For any weapon whose blast hurts allies.
	// Artillery (range 250 and more) does not weigh: it holds as soon as an ally comes into reach of the blast
	// or of the fire, poison or radiation that follows it.
	// The unit then takes another weapon that reaches the target, or waits if it has none. Never holds back
	// an explicit player attack on this very victim. GENERALS42_HOLDFIRE=0 disables.
	Bool wouldShotCostMoreThanItGains( const Object* self, Weapon* w, const Object* victim );

	// Self-harm avoidance for SPLASH weapons (the nuke-cannon / Aurora "don't blow up your
	// own base" case). Would firing `self`'s current weapon centred at `targetPos` splash friendly
	// structures/units? "Natural" numbers: any friendly STRUCTURE in the blast vetoes; friendly UNITS
	// veto only at >= `unitThreshold` (a lone footsoldier shouldn't stop a good shot). Tunable.
	Bool wouldSplashHitFriendlies( Object* self, const Coord3D* targetPos, Real splashRadius, Int unitThreshold );

	// Splash radius of self's current weapon (0 if none / not a splasher). And the fire-time check:
	// would firing self's current weapon AT victim splash our own base/units? The universal fire-veto
	// (AIAttackFireWeaponState) uses this so it covers artillery/aircraft that bypass normal acquire.
	Real splashRadiusOf( Object* self );
	Bool wouldFireSelfHarm( Object* self, Object* victim );
	// Position variant — for aircraft that bomb a POINT (DeliverPayload), bypassing the ground fire gate.
	Bool wouldFireSelfHarmAtPos( Object* self, const Coord3D* pos );

	// A findClosestEnemy optionalFilter that drops auto-target candidates whose blast would self-harm.
	// Only active for a splash-weapon unit with the feature on (isActive()==false otherwise -> pass NULL
	// so nothing changes). Constructed cheaply; the per-candidate friendly scan runs only for splashers.
	// Applies to AUTO-acquire only -- explicit player force-fire uses a different path and is untouched.
	class SplashSelfHarmFilter : public PartitionFilter
	{
	public:
		SplashSelfHarmFilter( Object* self );
		Bool isActive() const { return m_radius > 0.0f; }
		virtual Bool allow( Object* candidate ) override;
#if defined(RTS_DEBUG)
		virtual const char* debugGetName() override { return "SplashSelfHarmFilter"; }
#endif
	private:
		Object* m_self;
		Real    m_radius;         // splash radius; 0 => inactive
		Int     m_unitThreshold;
	};

	// Crush-evade: a crushable infantry sidesteps an enemy crusher bearing down on it.
	// "Not too good" by design: it only reacts to a crusher CLOSING on it, does a short perpendicular
	// hop (then resumes), and then can't evade again until a cooldown expires (`evadeReadyFrame`),
	// so a persistent tank catches it. Caller owns `evadeReadyFrame` scratch (init 0). Returns TRUE if
	// it dodged this frame. Gated by FEATURE_CRUSH_DODGE; only touches crushable infantry.
	Bool updateCrushEvade( Object* self, UnsignedInt& evadeReadyFrame );

	// --- Self-preservation authority gate -------------------------------------------------------
	// Guardrail #2: self-preservation may act ONLY when the unit is on its own (idle / auto-acquired
	// / AI-controlled), NEVER when it is executing an explicit player order (or a Stand-Ground stance,
	// once stances land). Returns TRUE when self-preservation is permitted for this unit right now.
	Bool isSelfPreservationAllowed( const Object* self );

	// --- Economy self-preservation (harvester flee) ---------------------------------------------
	// Runs one frame of "should this economy unit flee?" for a harvester. Returns TRUE if the unit is
	// fleeing THIS frame — the caller must then SKIP its normal harvest/dock logic and just run the
	// base AI update (which carries out the flee move). `fleeing` + `nextCheckFrame` are per-unit
	// persistent scratch owned by the caller (init both to FALSE / 0). Gated by FEATURE_HARVESTER_FLEE
	// and isSelfPreservationAllowed, so it never hijacks a hand-driven harvester. Flee destination is
	// the nearest friendly base UNLESS the route there runs through the threat, in which case it flees
	// to open ground away from the enemy (project rule). Deterministic (no wall-clock).
	// `isBuilding` = committed to a build/repair task; such a unit never flees (the worker rule,
	// extended to dozers). Harvesters pass FALSE -- hauling supplies is not a commitment.
	Bool updateEconomyFlee( Object* self, Bool& fleeing, UnsignedInt& nextCheckFrame,
													Bool isBuilding = FALSE );

	// GLA worker variant (project rule): a worker that is NOT building scatters in a random-ish
	// direction AWAY from the attacker when in lethal danger — no base preference, no crush, no
	// at-base endure (doesn't matter where it is). `isBuilding` = caller says "committed to a build
	// order" (then it never flees). Random direction uses the synced GameLogic RNG (deterministic).
	// Returns TRUE if fleeing this frame (caller skips its normal work + runs the base AI).
	// `feature` picks which menu switch governs this unit. The GLA Worker is the GLA's dozer AND its
	// harvester, so KindOf cannot answer it -- but the hat it is currently WEARING can, and its own
	// state machine already tracks that (AS_DOZER vs AS_SUPPLY_TRUCK). Building or idle -> the dozer
	// switch; out hauling supplies -> the harvester switch.
	Bool updateWorkerFlee( Object* self, Bool& fleeing, UnsignedInt& nextCheckFrame, Bool isBuilding,
												 SmartFeature feature = FEATURE_HARVESTER_FLEE );

	// --- Finishing GLA rebuild holes -------------------------------------------------------------
	// A destroyed GLA structure leaves an unarmed hole that rebuilds it. The engine transfers the
	// units that were shooting the structure onto the hole (RebuildHoleExposeDie), but nothing ever
	// RE-acquires a hole: any live threat pulls a unit off it (retaliation, mood targeting) and the
	// hole then rebuilds the defence in front of an idle army. When an idle scan finds no armed
	// victim, this returns an
	// enemy rebuild hole inside the unit's CURRENT weapon range -- the unit finishes the job it
	// started without walking anywhere. Human-controlled units only (the computer AI keeps its
	// retail behaviour); GENERALS42_NOHOLETHREAT=1 restores retail.
	Object* findRebuildHoleToFinish( Object* self );

	// --- Answering fire ---------------------------------------------------------------------------
	// The enemy that damaged this unit within the last ~2 seconds (GENERALS42_ANSWER_WINDOW frames)
	// and that this unit is able to attack; NULL otherwise. Used to put a live attacker ahead of a
	// harmless structure: the attack state drops an auto-acquired unarmed-structure target when
	// this returns someone, and the idle scan then answers the attacker.
	Object* findRecentArmedAttacker( Object* self );

	// --- Diagnostics ----------------------------------------------------------------------------
	// GENERALS42_AILOG: per-decision trace to stderr (zero cost when unset). Use SMARTAI_LOG(...).
	Bool logEnabled();

	// GENERALS42_ACQLOG: acquisition-path census, a research probe for the counter-battery / AI-range work.
	// Every path that hands a unit a target logs one line, so "which route does AI combat actually
	// take" is a count rather than a guess. It matters because the vision x GuardOuterModifier radius
	// limits only the mood/attack-move/guard/turret scans — hunt, attack-area and squad attack all
	// search at 9999 and are not constrained by it at all. Use ACQ_LOG(...).
	Bool acqLogEnabled();

}  // namespace SmartAI

// Lightweight logging macro — evaluates args only when GENERALS42_AILOG is set.
#define SMARTAI_LOG(...) do { if (SmartAI::logEnabled()) { fprintf(stderr, "[AILOG] " __VA_ARGS__); } } while(0)

// Same shape, separate switch: the acquisition census is a whole-skirmish count and would drown
// GENERALS42_AILOG.
#define ACQ_LOG(...) do { if (SmartAI::acqLogEnabled()) { fprintf(stderr, "[ACQ] " __VA_ARGS__); } } while(0)

#endif // _AI_SMART_BEHAVIOR_H_
