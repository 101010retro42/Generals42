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
**	⚠️ INERT. isEnabled() is FALSE, so base Generals behaves exactly as retail: every gate passes,
**	every unit reads as Engage, and the shared stance UI has nothing to show. See UnitStance.h for
**	why the layer is declared here at all and what a real backport would have to add.
**
**	⭐ The gates keep the same SHAPE as Zero Hour's — "if the layer is off, or an order is running,
**	the answer is yes; otherwise consult the rung" — so filling them in later is a matter of
**	replacing the bodies, not rearranging the call sites.
*/

#include "PreRTS.h"

#include "GameLogic/UnitStance.h"

// ---------------------------------------------------------------------------------------------------
// Master switch. FALSE until the stance layer is actually backported to base Generals; the
// declarations exist so shared Core/ code compiles for both games.
// ---------------------------------------------------------------------------------------------------
Bool Stance::isEnabled()
{
	return FALSE;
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
// Rung -> ordinals. Identical to Zero Hour's tables; harmless while nothing reads a rung but Engage.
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
// No unit carries a rung here — there is no stance byte on AIUpdateInterface in base Generals.
// ---------------------------------------------------------------------------------------------------
UnitStance Stance::stanceOf( const Object* obj )
{
	return STANCE_ENGAGE;
}

UnitStance Stance::defaultStanceFor( const Object* obj )
{
	return STANCE_ENGAGE;
}

// ---------------------------------------------------------------------------------------------------
// The gates. All open while the layer is inert.
// ---------------------------------------------------------------------------------------------------
Bool Stance::orderOverridesStance( const Object* obj )		{ return TRUE; }
Bool Stance::mayAutoAcquire( const Object* obj )			{ return TRUE; }
Bool Stance::mayReturnFire( const Object* obj )				{ return TRUE; }
Bool Stance::mayMoveToAttack( const Object* obj )			{ return TRUE; }
Bool Stance::maySelfPreserve( const Object* obj )			{ return TRUE; }
Bool Stance::passengerMayFire( const Object* obj )			{ return TRUE; }

// ⚠️ NOT a gate — an OVERRIDE of the template's "don't auto-acquire while stealthed" rule. FALSE
// means "no opinion, use the template rule", so this is the one that must answer FALSE when the
// layer is off. Answering TRUE here would newly let cloaked units give themselves away.
Bool Stance::mayAcquireWhileStealthed( const Object* obj )	{ return FALSE; }
