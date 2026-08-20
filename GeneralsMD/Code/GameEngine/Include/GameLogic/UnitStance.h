/*
**  Per-unit stances (unit-AI stances chapter).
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
**	Three player-facing rungs on ONE ladder, ordered by willingness to fight. Every unit has all
**	three; for some units two rungs are behaviourally identical (a GLA Worker cannot crush, so its
**	Engage is its retreat behaviour) and that is fine — there is no per-unit rung availability and
**	no clamping.
**
**	  | rung   | combat unit                        | economy unit                                  |
**	  |--------|------------------------------------|-----------------------------------------------|
**	  | Engage | fire at will, JOIN / pursue        | keeps working; crushes a small crushable      |
**	  |        |                                    | threat, else retreats (today's behaviour)     |
**	  | Hold   | stand ground: fire in range,       | keeps working, never moves, takes the hits    |
**	  |        | never self-move (incl. no dodge)   |                                               |
**	  | Avoid  | hold fire (but still dodges)       | retreats from any lethal threat, never charges|
**
**	⭐ A STANCE GOVERNS INITIATIVE, NEVER AN ORDER. While a unit is carrying out an order that
**	includes engaging — Attack, Defend/Guard, Patrol, Attack-Move, Hunt — the stance steps aside
**	entirely and the unit behaves as it always has. The stance decides what the unit does when it is
**	IDLE or merely MOVING: whether it goes looking for a fight, walks to one, or keeps quiet.
**	See orderOverridesStance().
**
**	⚠️ ONE EXCEPTION, added by the counter-battery chapter (AIGuard.cpp, 2026-07-30): when a GUARDING
**	unit is shelled from beyond its guard radius, the rung decides whether it may LEAVE ITS POST to
**	close on the shooter (Engage yes, Hold no). Firing back is the Defend order's business and is not
**	gated; walking away from the spot you were told to hold is not something that order asked for, and
**	choosing it is exactly the initiative a stance governs. That call site reads the rung DIRECTLY
**	(movePolicy(stanceOf(obj))) rather than through mayMoveToAttack — the gate below would answer TRUE
**	for every rung, because Defend is an order.
**
**	⭐ So "advance, shoot what comes into range, never chase" is Hold + a plain Move order, not Hold +
**	attack-move. Attack-move means "stop and kill things on the way" and is honoured in full.
**
**	Internally the rung projects onto TWO ORDINALS which callers compare with >= (never ==), so a
**	future rung slots in without touching the call sites. This is Spring's cheap-gate trick
**	(`if (owner->fireState < FIRESTATE_FIREATWILL)`).
**
**	  fire:      FIRE_HOLD(0)        < FIRE_RETURN(1) < FIRE_AT_WILL(2)
**	  movement:  MOVE_STAND_GROUND(0) < MOVE_WITHDRAW(1) < MOVE_FREE(2)
**
**	FIRE_RETURN is declared but unpopulated in v1 (no rung maps to it) — it is the slot for a future
**	"return fire only" rung, which the engine already supports via the MM_Mood_Passive path.
**
**	This is deliberately NOT the AI's AttitudeType mood matrix: ATTITUDE_SLEEP converts an ORDERED
**	move into idle, the matrix is entangled with AI_VISIONFACTOR_MOOD, and WorldBuilder does index
**	arithmetic on AttitudeType. Player stances are their own layer with explicit gates.
**
**	GENERALS42_NOSTANCES=1 disables the whole layer (every gate answers "yes", every unit reads as
**	Engage) and restores exact retail behaviour.
*/
#pragma once
#ifndef _UNIT_STANCE_H_
#define _UNIT_STANCE_H_

#include "Lib/BaseType.h"

class Object;

// Note - written out in save/load xfer, don't change these numbers.
enum UnitStance CPP_11(: Int)
{
	STANCE_ENGAGE = 0,
	STANCE_HOLD   = 1,
	STANCE_AVOID  = 2,

	STANCE_COUNT
};

// Ordinals. Compare with >=, never ==.
enum StanceFirePolicy CPP_11(: Int)
{
	FIRE_HOLD    = 0,   ///< never fires on its own; still obeys force-fire
	FIRE_RETURN  = 1,   ///< reserved for v2: fires only at whoever shot us
	FIRE_AT_WILL = 2    ///< acquires targets normally
};

enum StanceMovePolicy CPP_11(: Int)
{
	MOVE_STAND_GROUND = 0,   ///< never self-moves at all, not even to dodge
	MOVE_WITHDRAW     = 1,   ///< defensive self-moves only (dodge, flee) — never moves to attack
	MOVE_FREE         = 2    ///< may also move to attack (JOIN, pursuit, guard roam, auto-crush)
};

namespace Stance
{

	/// FALSE when GENERALS42_NOSTANCES=1 — the whole layer is inert and every gate below passes.
	Bool isEnabled();
	/// The one rule for where ANY Generals42 unit-AI change may act: real gameplay only — never the
	/// menu shell game, never a scripted cinematic (input disabled / letterboxed). See the .cpp.
	/// SmartAI::behaviourChangesApply forwards here.
	Bool behaviourChangesApply();

	const char* name( UnitStance s );

	/// The rung a "cycle" press lands on. A MIXED selection unifies onto Engage first: cycling each
	/// unit from wherever it happens to be would keep a mixed group mixed forever, so the player could
	/// never tell what the next press will do. Shared by the client (which computes the rung, so it
	/// can name it on screen) and AIGroup (which resolves a -1 argument the same way).
	UnitStance nextRung( UnitStance current, Bool mixed );

	/// The rung this object sits on. STANCE_ENGAGE for objects with no AI (and when disabled).
	UnitStance stanceOf( const Object* obj );

	/// The rung a freshly built object of this template starts on, derived from its
	/// AutoAcquireEnemiesWhenIdle data so that defaults reproduce today's shipped behaviour.
	UnitStance defaultStanceFor( const Object* obj );

	StanceFirePolicy firePolicy( UnitStance s );
	StanceMovePolicy movePolicy( UnitStance s );

	// --- the gates. Each answers TRUE when the stance permits the behaviour. ------------------

	/// TRUE while the unit is carrying out an order that already means "engage" — Attack, Defend/Guard,
	/// Patrol, Attack-Move, Hunt. The order wins outright: both gates below answer TRUE and the unit
	/// fights exactly as it does today. Keyed on the unit's current top-level STATE, not on the command
	/// source, because guard and attack-move hand their sub-states a CMD_FROM_AI source mid-order.
	Bool orderOverridesStance( const Object* obj );

	/// May this unit acquire a target on its own (idle auto-acquire, mood scan, guard scan)?
	Bool mayAutoAcquire( const Object* obj );

	/// May this unit answer a retaliation call / shoot back at whoever hit it?
	Bool mayReturnFire( const Object* obj );

	/// May this unit MOVE in order to attack (JOIN an ally's fight, pursue, chase to crush, walk to
	/// something it just spotted)? FALSE for Hold and Avoid — unless an order is overriding.
	Bool mayMoveToAttack( const Object* obj );

	/// May this unit make a defensive self-move (crush-dodge, harvester flee)? FALSE only for Hold,
	/// which is the "stays exactly where I put it" rung.
	Bool maySelfPreserve( const Object* obj );

	/// Does the stance OVERRIDE the template's "don't auto-acquire while stealthed" rule? Only
	/// Engage does — the player is explicitly accepting that firing reveals the unit. Hold keeps
	/// retail behaviour (silent while cloaked, fires once detected) and Avoid never auto-fires.
	Bool mayAcquireWhileStealthed( const Object* obj );

	/// A passenger firing out of a transport is gated by BOTH its own stance and its ride's — the
	/// classic hold-fire leak (an "ambushing" crew giving away its position with small arms).
	/// `obj` is the passenger; walks up to its container.
	Bool passengerMayFire( const Object* obj );

}	// namespace Stance

#endif // _UNIT_STANCE_H_
