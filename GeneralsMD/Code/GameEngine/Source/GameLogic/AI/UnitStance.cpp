/*
**  Per-unit stances (unit-AI stances chapter) — see GameLogic/UnitStance.h for the model.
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
**	This file owns the rung -> ordinal projection, the per-template default derivation, and the
**	gate helpers. It holds no state: the rung itself lives on AIUpdateInterface (one byte per
**	object, xfer'd) so map scripts and the skirmish AI can opt in later at zero runtime cost.
*/

#include "PreRTS.h"

#include "GameLogic/UnitStance.h"

#include "Common/Player.h"     // getPlayerType — the stance is a HUMAN player's control (see stanceOf)
#include "Common/ThingTemplate.h"
#include "GameLogic/GameLogic.h"          // isInShellGame — see behaviourChangesApply()
#include "GameClient/Display.h"           // isLetterBoxed — a scripted cinematic
#include "GameClient/InGameUI.h"          // getInputEnabled — a scripted intro (DISABLE_INPUT)
#include "GameLogic/Object.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Module/ContainModule.h"
#include "GameLogic/Module/StealthUpdate.h"

// ---------------------------------------------------------------------------------------------------
// Master switch
// ---------------------------------------------------------------------------------------------------
// ---------------------------------------------------------------------------------------------------
// ⚠️⚠️ ONE answer to "may a Generals42 unit-AI change act here at all" -- stances, retaliation (base),
// auto-crush and its crush-guard, the standoff, the guard chapter, capture-sparing, static siege,
// and anything added later. Project rule (2026-08-16): unit AI and stances apply to ACTUAL GAMEPLAY
// only, never to the scripted menu background nor to a mission's scripted intro/outro.
//   (1) not in the menu shell game -- a REAL simulated map with real units and map scripts, pure
//       decoration; nothing in it may take its own initiative (2026-07-28: its Chinooks fled the
//       battle they exist to fly through);
//   (2) not inside a scripted cinematic: mission intros/outros disable player input
//       (ScriptAction DISABLE_INPUT) and/or letterbox the camera (CAMERA_LETTERBOX_BEGIN). Both are
//       set by script actions running IN the simulation, so every peer and every replay sees the
//       same value -- safe to read from logic. The pause path also clears input, but the sim does
//       not run while paused, so it cannot matter.
// Keep every gate calling THIS rather than testing game state locally, so the rule stays one rule.
// ---------------------------------------------------------------------------------------------------
Bool Stance::behaviourChangesApply()
{
	Bool result = TRUE;
	if (TheGameLogic != NULL && TheGameLogic->isInShellGame())
		result = FALSE;
	else if (TheInGameUI != NULL && !TheInGameUI->getInputEnabled())
		result = FALSE;
	else if (TheDisplay != NULL && TheDisplay->isLetterBoxed())
		result = FALSE;
	static const Bool s_probe = getenv("GENERALS42_GATEPROBE") != nullptr;   // (asked several times a frame)
	if (s_probe)
	{
		static Bool s_last = TRUE; static Bool s_first = TRUE;
		if (s_first || result != s_last)
			fprintf(stderr, "[GATEPROBE] f%d behaviourChangesApply=%d (shell=%d input=%d letterbox=%d)\n",
				TheGameLogic ? TheGameLogic->getFrame() : -1, (Int)result,
				TheGameLogic ? (Int)TheGameLogic->isInShellGame() : -1,
				TheInGameUI ? (Int)TheInGameUI->getInputEnabled() : -1,
				TheDisplay ? (Int)TheDisplay->isLetterBoxed() : -1);
		s_first = FALSE; s_last = result;
	}
	return result;
}

Bool Stance::isEnabled()
{
	static const Bool s_on = !(getenv("GENERALS42_NOSTANCES") != NULL && atoi(getenv("GENERALS42_NOSTANCES")) != 0);
	if (!s_on)
		return FALSE;
	return behaviourChangesApply();
}

// ---------------------------------------------------------------------------------------------------
const char* Stance::name( UnitStance s )
{
	switch (s)
	{
		case STANCE_ENGAGE: return "Engage";
		case STANCE_HOLD:   return "Hold";
		case STANCE_AVOID:  return "Avoid";
		default:            return "?";
	}
}

// ---------------------------------------------------------------------------------------------------
// Rung -> ordinals. The whole model is these two tables; every gate is a >= against them.
// ---------------------------------------------------------------------------------------------------
StanceFirePolicy Stance::firePolicy( UnitStance s )
{
	switch (s)
	{
		case STANCE_HOLD:   return FIRE_AT_WILL;      // fires — it just never walks to do it
		case STANCE_AVOID:  return FIRE_HOLD;
		default:            return FIRE_AT_WILL;
	}
}

StanceMovePolicy Stance::movePolicy( UnitStance s )
{
	switch (s)
	{
		case STANCE_HOLD:   return MOVE_STAND_GROUND; // "stays exactly where I put it" — no dodge either
		case STANCE_AVOID:  return MOVE_WITHDRAW;     // may still dodge/flee, never advances to attack
		default:            return MOVE_FREE;
	}
}

// ---------------------------------------------------------------------------------------------------
UnitStance Stance::nextRung( UnitStance current, Bool mixed )
{
	if (mixed)
		return STANCE_ENGAGE;
	return (UnitStance)(((Int)current + 1) % (Int)STANCE_COUNT);
}

// ---------------------------------------------------------------------------------------------------
/**	Cloaked BY NATURE (Kell, Burton, Hijacker, Saboteur, Sentry Drone, GLA Agent) as opposed to
	conditionally: a Rebel's camouflage is an upgrade that only holds while it stands still, and a
	special-power cloak is temporary. The distinction matters twice below -- it picks the Hold default,
	and it scopes the Engage stealth override -- and both times the point is the same: only a unit
	whose whole identity is "hidden" should have its cloak discipline governed by the stance.
*/
// ---------------------------------------------------------------------------------------------------
static Bool hasInnateStealth( const Object* obj )
{
	StealthUpdate* stealth = obj->getStealth();
	return (stealth != NULL && stealth->isInnateStealth() && !stealth->isGrantedBySpecialPower());
}

// ---------------------------------------------------------------------------------------------------
UnitStance Stance::stanceOf( const Object* obj )
{
	if (!isEnabled() || obj == NULL)
		return STANCE_ENGAGE;

	const AIUpdateInterface* ai = obj->getAIUpdateInterface();
	if (ai == NULL)
		return STANCE_ENGAGE;

	// ⚠️⚠️ The stance is a control the PLAYER holds. Nothing can ever move an AI player's or a map
	// script's unit off the rung it was stamped with at creation -- the `;` key and the cameo badge
	// are the only ways to change one, and both are the human's. So a rung applied to a unit the
	// human cannot reach is all cost and no benefit: it is a restraint nobody chose and nobody can
	// lift. Play-test 2026-07-28: "AI units don't engage me at all outside of where they are placed".
	//
	// It bit hardest through defaultStanceFor: of 692 AIUpdate templates, 297 carry no
	// AutoAcquireEnemiesWhenIdle line at all and fall through to Avoid, and 24 innately-stealthed
	// ones start on Hold -- including the Stealth General's entire line army. An Avoid unit will not
	// even return fire, and orderOverridesStance did not rescue them either: it recognises an attack
	// order only from CMD_FROM_PLAYER, while every scripted attack is CMD_FROM_SCRIPT and every AI
	// one is CMD_FROM_AI. Human-owned units got the override; the identical AI unit never did.
	// GENERALS42_STANCE_AIUNITS=1 puts AI-owned units back under the stance (for A/B only).
	static const Bool s_aiUnits = (getenv("GENERALS42_STANCE_AIUNITS") != NULL
																 && atoi(getenv("GENERALS42_STANCE_AIUNITS")) != 0);
	if (!s_aiUnits)
	{
		const Player* owner = obj->getControllingPlayer();
		if (owner == NULL || owner->getPlayerType() != PLAYER_HUMAN)
			return STANCE_ENGAGE;
	}

	return ai->getStance();
}

// ---------------------------------------------------------------------------------------------------
/**	The rung a fresh object starts on. The rule is "pick the rung that reproduces what this template
	already does today", read off its AutoAcquireEnemiesWhenIdle data, so turning stances on changes
	nothing until the player touches the control.

	INI survey of every shipped object (2026-07-27):
	  Yes                    267  most combat units                      -> Engage
	  Yes Stealthed           28  Pathfinder, Stinger Soldier, Boss units-> Engage (they are DESIGNED
	                              to snipe from stealth; Hold would downgrade them)
	  No NotWhileAttacking    17  Tomahawk, Scud, Inferno                -> Engage (the INI flag still
	                              restricts underneath, and Avoid would also kill their attack-move
	                              acquisition, which artillery needs)
	  No                      62  Black Lotus, Medic, Spy Drone, Spectre -> Avoid (they never
	  No ATTACK_BUILDINGS     11  Bomb Truck, Battle Bus                     auto-acquire anyway)

	Two refinements on top of the table:

	1. A unit that is stealthed BY DEFAULT but is not flagged `Stealthed` (Jarmen Kell, Colonel
	   Burton, Hijacker, Saboteur, Sentry Drone, GLA Agent) starts on Hold, not Engage. Retail already
	   keeps these silent while cloaked and lets them fire once detected — which is exactly Hold —
	   and Engage would newly let them auto-acquire while cloaked and give themselves away.
	   The test is INNATE stealth: a Rebel's camo (conditional, upgrade-driven) does not count.

	2. A CONTAINER never defaults to Avoid, because a container's stance gates its passengers'
	   fire (passengerMayFire) and silencing them would be a plain regression. The overlap is real:
	   Battle Bus, Combat Bike, Listening Outpost and the Chinook are all `No`-family transports
	   whose passengers shoot out today.
*/
// ---------------------------------------------------------------------------------------------------
UnitStance Stance::defaultStanceFor( const Object* obj )
{
	if (!isEnabled() || obj == NULL)
		return STANCE_ENGAGE;

	const AIUpdateInterface* ai = obj->getAIUpdateInterface();
	if (ai == NULL)
		return STANCE_ENGAGE;

	// Test hook: start EVERY object on one rung (0/1/2). No UI needed, so a headless scenario can
	// answer "what does an army of stand-ground tanks actually do?" before the control exists.
	static const char* s_forceAll = getenv("GENERALS42_STANCE_ALL");
	if (s_forceAll != NULL)
	{
		const Int f = atoi(s_forceAll);
		if (f >= 0 && f < STANCE_COUNT)
			return (UnitStance)f;
	}

	const UnsignedInt bits = ai->getAutoAcquireBits();

	if (bits & AAS_Idle)
	{
		// (1) innately-stealthed-but-not-flagged: Hold reproduces retail exactly. Only for units that
		// can actually shoot -- the rung exists to stop a unit revealing itself by firing, which says
		// nothing about a cloaked GLA worker (and Hold would newly stop it fleeing).
		if ((bits & AAS_Idle_Stealthed) == 0 && hasInnateStealth(obj) &&
				obj->getTemplate() != NULL && obj->getTemplate()->canPossiblyHaveAnyWeapon())
		{
			return STANCE_HOLD;
		}
		return STANCE_ENGAGE;
	}

	// Artillery et al: the template already refuses to acquire while attacking; leave the rung open.
	if (bits & AAS_Idle_Not_While_Attacking)
		return STANCE_ENGAGE;

	// (2) don't silence a transport's passengers.
	if (obj->getContain() != NULL)
		return STANCE_ENGAGE;

	// (3) ⚠️⚠️ THE FALLBACK IS ENGAGE, NOT AVOID. Engage is the safe answer for a template we have
	// not reasoned about, because it ADDS nothing: the template's own AutoAcquireEnemiesWhenIdle
	// flag still restricts underneath, so a `No` unit still will not auto-acquire while idle. Avoid
	// is what added something -- it stops the unit RETURNING FIRE and stops it moving to attack,
	// neither of which retail ever did. Getting this backwards is a silent regression that only
	// shows up as "why is this thing not fighting", and it did, twice:
	//   * every harvester and dozer landed here (no AutoAcquire line at all), and because the
	//     smart-harvester CRUSH branch is gated on mayMoveToAttack, the whole "drive over the
	//     infantry harassing me" path was dead code. Play-test: "China harvesters start as flee
	//     instead of crush" -- they start as flee because crush was unreachable.
	//   * so did 148 armed templates that simply omit the line: every fighter jet, the Spectre
	//     gunship, the Battleship, the Radar Van, the Nuke Cannon, the ECM Tank.
	// The original survey only counted the 385 templates that CARRY the line; 297 do not.
	// Anything that should genuinely start silent needs its own case above, argued explicitly.
	return STANCE_ENGAGE;
}

// ---------------------------------------------------------------------------------------------------
// The gates.
// ---------------------------------------------------------------------------------------------------
Bool Stance::mayAutoAcquire( const Object* obj )
{
	if (!isEnabled() || orderOverridesStance(obj))
		return TRUE;
	return firePolicy( stanceOf(obj) ) >= FIRE_AT_WILL;
}

Bool Stance::mayReturnFire( const Object* obj )
{
	if (!isEnabled() || orderOverridesStance(obj))
		return TRUE;
	return firePolicy( stanceOf(obj) ) >= FIRE_RETURN;
}

Bool Stance::mayMoveToAttack( const Object* obj )
{
	if (!isEnabled() || orderOverridesStance(obj))
		return TRUE;
	// A static siege emplacement never advances on its OWN initiative, whatever rung it is on --
	// Engage and Hold are the same thing for it (design decision, 2026-07-28). It is meant to be placed,
	// and a unit that must spend 3.3s deploying before it can fire has no business wandering off to
	// find work. An ORDER still moves it: orderOverridesStance above returns first.
	if (obj != NULL && obj->getAIUpdateInterface() != NULL && obj->getAIUpdateInterface()->isStaticSiege())
		return FALSE;
	return movePolicy( stanceOf(obj) ) >= MOVE_FREE;
}

/**	An order that already means "engage" outranks the stance completely -- Attack, Defend/Guard,
	Patrol, Attack-Move, Hunt. Told to defend a spot, a Hold unit defends it the way it always has,
	roam and all; told to patrol, an Avoid unit fights along the route. The stance is what the unit
	does on its OWN initiative: idle, or merely moving somewhere.

	Keyed on the current top-level STATE rather than on getLastCommandSource(). The command source
	looks like the obvious test and is the wrong one: guard and attack-move deliberately stamp their
	inner attack sub-states with CMD_FROM_AI (friend_setLastCommandSource, see AIUpdate.h), so an
	order would appear to stop being the player's exactly when it started fighting.

	AI_GUARD_RETALIATE is NOT here on purpose -- that state is entered by the retaliation broadcast on
	the unit's own behalf, not by an order, and the stance is meant to subsume that feature. It cannot
	be reached against the stance anyway: shouldRetaliate() gates entry.
*/
Bool Stance::orderOverridesStance( const Object* obj )
{
	if (obj == NULL)
		return FALSE;

	const AIUpdateInterface* ai = obj->getAIUpdateInterface();
	if (ai == NULL)
		return FALSE;

	switch (ai->getCurrentStateID())
	{
		// ⚠️ Attack, in all its forms -- and ONLY when the player aimed it. Auto-acquire drops the unit
		// into exactly the same AI_ATTACK_OBJECT state (wakeUpAndAttemptToTarget -> aiAttackObject with
		// CMD_FROM_AI), so a state-only test hands every Hold unit a free override the moment it spots
		// anything, and it walks off after it -- which is the precise opposite of the rung. Here the
		// command source IS the right discriminator: these states are entered directly by the order,
		// so nothing has had a chance to re-stamp it. (Guard/patrol below are different: their INNER
		// attack sub-states deliberately stamp CMD_FROM_AI mid-order, which is why they must not
		// consult it.)
		case AI_ATTACK_OBJECT:
		case AI_FORCE_ATTACK_OBJECT:
		case AI_ATTACK_AND_FOLLOW_OBJECT:
		case AI_ATTACK_POSITION:
		case AI_ATTACK_SQUAD:
		case AI_ATTACK_AREA:
			// CMD_FROM_SCRIPT counts too: a map script's attack order is a designer aiming the unit,
			// every bit as explicit as a click, and it is the only way a campaign or Challenge mission
			// ever tells anything to attack. It is also safe against the concern above -- auto-acquire
			// stamps CMD_FROM_AI, never CMD_FROM_SCRIPT -- so admitting it hands out no free override.
			// (Matters for the HUMAN player's own units under script control; AI-owned units are off
			// the stance entirely, see stanceOf.)
			return ai->getLastCommandSource() == CMD_FROM_PLAYER
					|| ai->getLastCommandSource() == CMD_FROM_SCRIPT;

		// Defend / Guard.
		case AI_GUARD:
		case AI_GUARD_TUNNEL_NETWORK:
		// Attack-move, and patrol -- which IS an attack-move, around a loop. Both are "go there AND
		// fight what you meet", so both are orders to attack. Note attack-move picks its target
		// through getNextMoodTarget: gating it does not merely stop the chase, it stops the unit
		// engaging at all, quietly turning the order into a plain move.
		case AI_ATTACK_MOVE_TO:
		case AI_ATTACKFOLLOW_WAYPOINT_PATH_AS_INDIVIDUALS:
		case AI_ATTACKFOLLOW_WAYPOINT_PATH_AS_TEAM:
		case AI_ATTACK_FOLLOW_PATH:
		// Seek and destroy: restraint is meaningless when the order IS "go find things and kill them".
		case AI_HUNT:
			return TRUE;

		default:
			return FALSE;
	}
}

Bool Stance::maySelfPreserve( const Object* obj )
{
	if (!isEnabled())
		return TRUE;
	return movePolicy( stanceOf(obj) ) >= MOVE_WITHDRAW;
}

Bool Stance::mayAcquireWhileStealthed( const Object* obj )
{
	// An OVERRIDE, not a gate: FALSE means "no opinion, use the template rule", so it must stay
	// FALSE when the layer is off.
	if (!isEnabled() || obj == NULL)
		return FALSE;

	// Scoped to innately-stealthed units on purpose. Raising Jarmen Kell to Engage should mean "snipe
	// from cover, I accept being revealed" -- but an ordinary unit that merely picked up conditional
	// camouflage sits on Engage by DEFAULT, and having that silently cancel the upgrade the player
	// just bought would be a regression, not a feature.
	return stanceOf(obj) == STANCE_ENGAGE && hasInnateStealth(obj);
}

// ---------------------------------------------------------------------------------------------------
/**	Hold-fire leaks if any path is missed, and firing out of a transport is one of the two known
	addresses (the other is TurretAI's separate acquire). Documented failure mode elsewhere: an
	"ambushing" AT crew that keeps answering with rifles and gives away the position. So a passenger
	needs BOTH its own stance and its ride's to permit fire.
*/
// ---------------------------------------------------------------------------------------------------
Bool Stance::passengerMayFire( const Object* obj )
{
	if (!isEnabled() || obj == NULL)
		return TRUE;

	if (!mayAutoAcquire(obj))
		return FALSE;

	const Object* container = obj->getContainedBy();
	if (container != NULL && !mayAutoAcquire(container))
		return FALSE;

	return TRUE;
}
