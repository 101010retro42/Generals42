/*
**  Per-unit stances (unit-AI stances chapter) — base Generals.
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
**	The stance layer is LIVE in base Generals. UnitStance.cpp is implemented, every unit carries a
**	stance byte, the `;` hotkey cycles the rung and the cameo badges draw. GENERALS42_NOSTANCES=1
**	makes isEnabled() answer FALSE, which passes every gate below and restores retail behaviour.
**
**	This header also exists because the stance UI and its message dispatch live in shared Core/ code
**	(ControlBarStance.cpp, CommandXlat.cpp, GameLogicDispatch.cpp) which has to compile for both
**	games. Declaring the same API here, rather than guarding those shared files, keeps Core/ free of
**	per-game #ifs.
**
**	⭐ The declarations below are deliberately identical to Zero Hour's copy. Read
**	GeneralsMD/Code/GameEngine/Include/GameLogic/UnitStance.h for what each rung and gate MEANS; the
**	model is documented there and is not repeated here, so the two cannot drift apart.
**
**	⚠️ A gate only means something where something CONSULTS it. That is the bug class this chapter
**	kept hitting: the permission layer ported, the machine that reads it left behind. Measured
**	2026-08-15, base against Zero Hour: mayMoveToAttack 5 call sites vs 11, mayReturnFire 0 vs 1,
**	maySelfPreserve 0 vs 1, orderOverridesStance 0 vs 2. Zero Hour's only mayReturnFire consumer is
**	the retaliation path in ActiveBody, which is why AIGuardRetaliate was backported alongside this
**	file — without it Engage is a no-op and Avoid is indistinguishable from Hold.
**
**	Still Zero Hour only, so the matching gates here have no consumer in base (2026-08-16):
**	  * AISmartBehavior (smart targeting, self-preservation — maySelfPreserve's only consumer).
**	    isEnabled() inlines the one rule it needed — never change behaviour in the menu shell game.
**	Backported on 2026-08-16 and consulted here now: retaliation, auto-crush, the counter-battery /
**	settle-facing guard chapter (cbMayLeavePost reads movePolicy directly) and patrol
**	(AI_ATTACK_FOLLOW_PATH in orderOverridesStance).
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

	/// FALSE in base Generals: the whole layer is inert and every gate below passes.
	Bool isEnabled();
	/// The one rule for where ANY Generals42 unit-AI change may act: real gameplay only — never the
	/// menu shell game, never a scripted cinematic (input disabled / letterboxed). See the .cpp.
	Bool behaviourChangesApply();

	const char* name( UnitStance s );

	/// The rung a "cycle" press lands on. A MIXED selection unifies onto Engage first.
	UnitStance nextRung( UnitStance current, Bool mixed );

	/// The rung this object sits on. Always STANCE_ENGAGE while the layer is inert.
	UnitStance stanceOf( const Object* obj );

	/// The rung a freshly built object of this template starts on.
	UnitStance defaultStanceFor( const Object* obj );

	StanceFirePolicy firePolicy( UnitStance s );
	StanceMovePolicy movePolicy( UnitStance s );

	// --- the gates. Each answers TRUE when the stance permits the behaviour. ------------------

	/// TRUE while the unit is carrying out an order that already means "engage".
	Bool orderOverridesStance( const Object* obj );

	/// May this unit acquire a target on its own (idle auto-acquire, mood scan, guard scan)?
	Bool mayAutoAcquire( const Object* obj );

	/// May this unit answer a retaliation call / shoot back at whoever hit it?
	Bool mayReturnFire( const Object* obj );

	/// May this unit MOVE in order to attack?
	Bool mayMoveToAttack( const Object* obj );

	/// May this unit make a defensive self-move (crush-dodge, harvester flee)?
	Bool maySelfPreserve( const Object* obj );

	/// Does the stance OVERRIDE the template's "don't auto-acquire while stealthed" rule?
	Bool mayAcquireWhileStealthed( const Object* obj );

	/// A passenger firing out of a transport is gated by BOTH its own stance and its ride's.
	Bool passengerMayFire( const Object* obj );

}	// namespace Stance

#endif // _UNIT_STANCE_H_
