/*
**  Smart target picking: per-template profile table + the scoring pass.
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
**	The profile table precomputes the expensive-to-derive,
**	never-changing part of a target score once per game (role/class bonus, value, and the template's
**	own weapon threat profile) so the scoring pass costs a table read instead of a virtual call and
**	a branch chain per candidate. AI::getClosestEnemy consults it when the feature is enabled
**	(GENERALS42_SMARTTGT, see AISmartBehavior feature table for the default).
**
**	⚠️ RANKING ONLY, NEVER LEGALITY. Weapon::estimateWeaponDamage() returns a magic 1.0f for shrubbery,
**	garrisoned buildings, DISARM, DEPLOY and KILL_PILOT purely to make those targets *legal*. Those
**	quirks are deliberately NOT reproduced here. Legality stays with PartitionFilterPossibleToAttack,
**	which already runs before any scoring.
*/

#pragma once

#include "Common/GameCommon.h"
#include "Common/KindOf.h"
#include "GameLogic/Damage.h"

class ThingTemplate;
class ArmorTemplate;
class WeaponTemplate;
class AsciiString;

//-------------------------------------------------------------------------------------------------
/**
	Everything about a ThingTemplate that a target score needs and that never changes at runtime.
	One entry per template, indexed by ThingTemplate::getTemplateID().

	Scores are denominated in "priority points", the same currency retail already uses:
	AI::findClosestEnemy subtracts (distance / AiData::m_attackPriorityDistanceModifier), so ONE point
	is worth m_attackPriorityDistanceModifier world-units of distance. This is deliberately the same
	trick Warzone 2100 uses (WEIGHT_DIST_TILE = 13 "points ... used in weaponmodifier.txt"), and it is
	what keeps scripted campaign AttackPriorityInfo values meaningful alongside our terms.
*/
struct AITargetProfile
{
	// --- role / value (the "preference" half of the score) ---
	Int							m_classBonus;			///< role bonus in priority points (economy, support, ...)
	Int							m_value;					///< compressed build cost, priority points

	// --- this template's own offensive profile (used to score it as a THREAT to someone else) ---
	//
	// ⚠️ Several ZH units carry weapons with very different damage types (the Comanche has a vulcan
	// AND anti-tank missiles; the Overlord takes bolt-on turrets). Which one is most dangerous depends
	// entirely on the armor being asked about -- TankArmor resists COMANCHE_VULCAN at 25% but takes
	// JET_MISSILES in full -- so a single "best weapon" cannot express threat. Keep the few real
	// weapons and let the asker take the max against its OWN armor.
	enum { MAX_PROFILED_WEAPONS = 4 };
	Int							m_numWeapons;										///< entries used in the arrays below
	Real						m_weaponDps[MAX_PROFILED_WEAPONS];			///< base DPS, no bonuses
	DamageType			m_weaponDamageType[MAX_PROFILED_WEAPONS];	///< -> index into the asker's armor coefficients

	Real						m_bestDamage;			///< highest-DPS weapon's base per-shot damage (summary/dump only)
	Real						m_bestDps;				///< that weapon's base damage-per-second (summary/dump only)
	DamageType			m_bestDamageType;	///< that weapon's damage type (summary/dump only)
	Real						m_attackRange;		///< best weapon's base attack range
	Real						m_minAttackRange;	///< best weapon's minimum range (0 for most)

	// --- static classification ---
	const ArmorTemplate*	m_armor;			///< default armor set (NULL if the template has none)
	Bool						m_canShootBack;		///< has a real damaging weapon (or synthesized cargo, see m_passengerArmed)
	Bool						m_isCrusher;			///< nonzero crusher level -> can flatten things
	Bool						m_isSpecialist;		///< zero DPS but high worth (hacker, Black Lotus, saboteur, Avenger)
	Bool						m_passengerArmed;	///< transport whose threat is its assumed mixed cargo

	/**
		Carries a point-defense weapon that shoots down incoming missiles/projectiles (Paladin, Avenger,
		the Superweapon general's defense drone). Such a unit negates the damage of every missile-armed
		attacker around it, so a missile unit should weight it up -- but ONLY if its own shots are
		actually interceptable (projectile is KINDOF_SMALL_MISSILE). Detected from the engine's own
		WEAPON_ANTI_PROJECTILE / WEAPON_ANTI_SMALL_MISSILE masks, i.e. exactly the test the engine uses
		to decide whether the laser really stops the shot.

		Precedent: FAF's priority rework points missile launchers at "static shield -> TMD -> PD" first.
	*/
	Bool						m_interceptsProjectiles;

	/**
		Suicide / detonation unit (terrorist, bomb truck, demo bike). Their weapon carries a SENTINEL
		damage value (999999 in shipped ZH data) because it is meant to delete whatever it touches, so
		treating it as sustained DPS is meaningless -- it produced a Combat Bike rated 12x more dangerous
		to infantry than a Gattling Tank. These are genuinely lethal but ONE-SHOT and must approach you
		first, so they belong with the crush-danger rule (bonus scaling with imminence), not with the
		sustained-threat term.
	*/
	Bool						m_isDetonator;
	Bool						m_valid;					///< false = template had nothing worth profiling

	void clear();
};

//-------------------------------------------------------------------------------------------------
/**
	Everything about the SHOOTER that is constant for one partition scan. Built once per scan, never
	per candidate -- this is Zero-K's "memoise per scan-tick, not per candidate" rule, and it is what
	keeps a 9-term score down to a couple of array reads per candidate.
*/
struct AITargetScanContext
{
	const Object*					m_self;
	const AITargetProfile*		m_myProfile;
	const ArmorTemplate*			m_myArmor;				///< my armor -> used to ask "can IT hurt ME"

	// my current weapon, resolved and bonus-applied ONCE
	Real									m_myDamage;				///< per-shot damage, bonuses applied
	DamageType						m_myDamageType;
	Real									m_myMinRangeSqr;
	Real									m_myShotsPerClaim;		///< shots I will land during one claim window
	Bool									m_myShotsInterceptable;	///< my projectile is KINDOF_SMALL_MISSILE

	Coord3D								m_myPos;
	Coord3D								m_myDir;					///< unit facing vector (2D)
	Real									m_distanceModifier;		///< AiData::m_attackPriorityDistanceModifier
	Bool									m_valid;
};

//-------------------------------------------------------------------------------------------------
/**
	The table itself. Built once, lazily, after INI load; rebuilt if asked.

	⚠️ ThingTemplate has an override mechanism (map INI can replace a template), so the table is
	rebuilt per game start rather than cached across games.
*/
class AITargetScoring
{
public:

	/// Base priority used when no map script supplies an AttackPriorityInfo table. Mid-range, so our
	/// terms can move a candidate either way; shared so AI.cpp and the retarget check agree.
	enum { TGT_DEFAULT_BASE_PRIORITY = 10 };

	/// Build (or rebuild) the profile table by walking every ThingTemplate. Safe to call repeatedly.
	static void buildTables();

	/// Discard the table (next lookup rebuilds).
	static void invalidateTables();

	/// Profile for a template, or NULL. Builds the table on first use.
	static const AITargetProfile* getProfile( const ThingTemplate* tmpl );

	/**
		Called at game start. If GENERALS42_TGTTABLE is set, builds the table and writes the CSVs, then
		returns. Does nothing otherwise -- the profile table itself has no other hook into the engine.

		GENERALS42_TGTTABLE=dump          -> profiles CSV only
		GENERALS42_TGTTABLE=<substring>   -> profiles CSV + a matchup matrix for every attacker template
		                                    whose name contains <substring> (case-insensitive)
	*/
	static void maybeDumpAtStartup();

	/**
		How much sustained damage-per-second this template can put on the given armor -- the max over
		its real weapons, each scaled by that armor's coefficient for its damage type. This is the
		"will it hurt ME" term, and it is the mirror of the effectiveness term (same lookup, opposite
		direction). Base values only; the caller applies any bonus scalar.
	*/
	static Real threatDpsVsArmor( const AITargetProfile* attacker, const ArmorTemplate* myArmor );

	/// Hoist everything about the shooter that does not vary per candidate. Call once per scan.
	static void buildScanContext( const Object* self, AITargetScanContext& out );

	/**
		Score one candidate, in retail's own priority-point currency (higher = better), so that a
		scripted AttackPriorityInfo value passed in as `basePriority` keeps exactly the meaning it has
		today. Returns the score; `outDistSqr` receives the 2D distance for tie-breaking.
	*/
	static Int scoreTarget( const AITargetScanContext& ctx, Object* cand, Int basePriority, Real& outDistSqr );

	/// True when the smart scorer should run at all (GENERALS42_SMARTTGT / FEATURE_SMART_TARGET).
	static Bool isEnabled();

	/**
		Per-shooter gate, for HEAD-TO-HEAD benching.

		With a single global flag both armies change at once, so a bench can only show that the fight
		CHANGED -- not that the new targeting is better. `GENERALS42_SMARTTGT_PLAYER=<index>` restricts
		the scorer to one player so smart can be played directly against retail, in both directions.
		Unset = every player uses whatever GENERALS42_SMARTTGT says.
	*/
	static Bool isEnabledFor( const Object* shooter );

	/**
		Re-evaluate an ALREADY-ENGAGED unit that is being shot by something other than its target.

		ZH never re-acquires while its current target lives (the attack sub-machine only picks again
		when it falls idle, AIStates.cpp:3799/4018/4945) -- so a Quad Cannon that locked onto a tank
		keeps shooting it while rocket infantry kill it from the side. That is the retail complaint
		players actually voice ("units ignore the thing shooting them"), and a scorer that only votes
		at acquire time cannot fix it.

		Returns the attacker to switch to, or NULL to stay put. Gated by:
		 - order PROVENANCE (0 A.D.'s rule): never override a target the PLAYER chose;
		 - recency: only damage within the last ~2s counts;
		 - an incumbent MARGIN, so a marginally better attacker cannot start a flip-flop.
	*/
	static Object* considerRetarget( Object* self, Object* currentVictim );

	/**
		"Someone next to me is fighting -- join in."

		Retail clamps a human player's auto-acquire to exactly weapon range, so in a contact you get
		one unit firing while the rest of the line stands a few world-units short doing nothing. This
		lets a unit adopt a target a NEARBY ALLY is already engaging, even slightly out of its own
		range, and close the gap.

		Bounded deliberately, because this is the one rule here that makes units MOVE:
		 - only considers what allies within `TGT_JOIN_ALLY_RADIUS` are actually shooting;
		 - only targets within `reach x my own weapon range` -- never a march across the map;
		 - LONG-RANGE units are exempt (artillery must not walk into the brawl to help);
		 - only when the normal in-range scan found nothing, so it never overrides a closer target.

		Returns the best-scoring joinable target, or NULL.
	*/
	static Object* findAllyEngagement( Object* self );

	// ---------------------------------------------------------------------------------------------
	// The committed-damage ledger.
	//
	// Retail ZH has NO attacker/claimant bookkeeping of any kind, which is why twenty tanks happily
	// dump a full volley into one Ranger. No engine in the survey solved this either: SupCom shipped
	// without it for 19 years and it is still a top community complaint; Warzone 2100 is the sole
	// exception and its mechanism is what this borrows.
	//
	// The community wants BOTH behaviours, and they conflict under any simple rule: spread fire
	// ("if you have 6 Buggies, make sure to only fire 1 rocket at each Buggy") AND finish the wounded
	// ("pick a Quad in red health"). A ledger satisfies both -- keep committing damage to a target
	// until it is lethally booked, then spill to the next one.
	//
	// ⚠️ APPROXIMATION, stated honestly: we book at ACQUIRE time (a claim), not per projectile.
	// A claim is an intent to shoot, not a guaranteed hit, and it EXPIRES. That is enough to break
	// the acquisition-burst pile-on, which is what actually looks stupid on screen.
	// ⚠️ Claims are transient sim state and are NOT serialized; loading a save mid-fight simply
	// starts with an empty ledger, which self-heals within a second.
	// ---------------------------------------------------------------------------------------------

	/// Record that `attacker` intends to put `damage` on `targetID`. Called once per acquire.
	static void claimTarget( ObjectID targetID, Real damage, ObjectID attackerID, Bool isCrush = FALSE );

	/**
		True when ANOTHER CRUSHER has already committed to flattening this target.

		⚠️ Deliberately NOT "anyone has claimed it". A crush is the efficient kill -- instant, and tank
		guns only do 10% to infantry -- so shooters' claims must never cancel a crush. The influence
		runs the other way: a committed crush books lethal damage, which makes the SHOOTERS retarget.
		This check exists only to stop two tanks charging the same victim.
	*/
	static Bool isCrushClaimedByOther( ObjectID targetID, ObjectID excludeAttacker );

	/**
		Damage currently committed to this target (expired claims dropped).

		⚠️ `excludeAttacker` matters: an asker must never be deterred by its OWN booking. Without it a
		crusher books the victim's full health, reads that back next frame, concludes the target is
		doomed and cancels its own crush -- a self-defeating loop that fired 794 times in one run.
	*/
	static Real claimedDamage( ObjectID targetID, ObjectID excludeAttacker = INVALID_ID );

	/// True when damage committed by OTHERS already meets/exceeds the target's current health.
	static Bool isDoomed( const Object* target, ObjectID excludeAttacker = INVALID_ID );

	/// Drop expired claims. Cheap; call once per logic frame.
	static void tickLedger();

	/// Drop ALL claims. Called from GameLogic::reset() — claims store absolute expiry frames
	/// and object IDs, and both restart with the next game, so a match must start with an
	/// empty ledger or early units inherit the previous match's committed damage.
	static void clearLedger();

private:

	static void profileTemplate( const ThingTemplate* tmpl, AITargetProfile& out );
	static void dumpProfilesCsv( const char* path );
	static void dumpMatchupsCsv( const char* path, const char* attackerFilter );

	/// Base per-shot damage this weapon does to that armor, ignoring all bonuses. Ranking only.
	static Real rawDamageVsArmor( const WeaponTemplate* w, const ArmorTemplate* armor );
};
