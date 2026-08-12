/*
**  Smart target picking: the static per-template profile table + CSV dump, and the scorer built on it.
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
**	See the header for how the scorer is consulted.
*/

#include "PreRTS.h"	// This must go first in EVERY cpp file in the GameEngine

#include "GameLogic/AITargetScoring.h"

#include "Common/ThingFactory.h"
#include "Common/ThingTemplate.h"
#include "GameLogic/Armor.h"
#include "GameLogic/ArmorSet.h"
#include "GameLogic/Weapon.h"
#include "GameLogic/WeaponSet.h"
#include "GameLogic/AI.h"
#include "GameLogic/AISmartBehavior.h"
#include "GameLogic/Object.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Module/BodyModule.h"
#include "GameLogic/Module/PhysicsUpdate.h"
#include "Common/Player.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Damage.h"

#include <stdio.h>
#include <string.h>

// ---------------------------------------------------------------------------------------------------
// role bonuses, in priority points (see AITargetProfile for what a "point" is worth).
//
// Initial values follow Warzone 2100's shipped table, which is the spine this design borrows
// (src/ai.h): WEIGHT_SERVICE_DROIDS = 5 tiles ("we don't want them repairing while we are after
// them"), WEIGHT_WEAPON_DROIDS = 4 tiles ("we prefer to go after anything that has a gun and can
// hurt us"), WEIGHT_DERRICK_STRUCT commented "even if it's 4 tiles further away than defenses we
// still choose it". These are STARTING values to be tuned against the CSV and the play-test --
// they are not measured results.
// ---------------------------------------------------------------------------------------------------
static const Int TGT_BONUS_DOZER        = 5;   // builders: high value, zero threat -> would be invisible to a threat-driven score
static const Int TGT_BONUS_HARVESTER    = 5;   // supply collection = the economy
static const Int TGT_BONUS_SUPPLY       = 4;   // supply infrastructure
static const Int TGT_BONUS_HERO         = 6;   // Jarmen Kell / Black Lotus / Burton
static const Int TGT_BONUS_ARMED        = 2;   // it can shoot back at all
static const Int TGT_BONUS_UNARMED      = -3;  // it cannot: deprioritise unless something else pulls

// Specialists: zero DPS, very high worth. Hackers, Black Lotus, saboteurs, bio/hazmat techs and the
// Avenger (whose "weapon" is a target designator that paints for allies) all deal no damage, so a
// threat-driven score buries them -- the exact opposite of what they are worth. This cannot be derived
// from weapons, which is precisely the hole SC2 fills with its hand-set "Always a Threat to Attackers"
// flag on 5 units. Detected structurally (utility-weapon-only, or an expensive unarmed infantryman)
// rather than from a hardcoded name list, so it survives mods and the per-general template clones.
static const Int TGT_BONUS_SPECIALIST   = 8;
static const Int TGT_SPECIALIST_MIN_COST = 500;  // unarmed infantry at/above this = a specialist, not chaff

// Passenger-armed transports (ChinaVehicleTroopCrawler, GLAVehicleBattleBus): no weapon of their own,
// dangerous entirely through their cargo. You normally cannot see the cargo, so assume the usual mix
// of anti-infantry and anti-tank troops rather than peeking. These are ASSUMPTIONS, not measured
// values: roughly two riflemen plus a rocket trooper.
static const Real TGT_TRANSPORT_AI_DPS  = 30.0f;   // as DAMAGE_SMALL_ARMS
static const Real TGT_TRANSPORT_AT_DPS  = 40.0f;   // as DAMAGE_INFANTRY_MISSILE

// A weapon below this sustained DPS is not a threat in any meaningful sense, and letting it count as
// one misclassifies the unit. Found via AmericaTankAvenger and GLAVehicleBattleBus, which profiled as
// "armed" off junk weapons with ~0.00 DPS and so missed the specialist / cargo-armed paths entirely.
// Treat such a weapon like a utility weapon: it marks a specialist, it does not make a threat.
static const Real TGT_MIN_MEANINGFUL_DPS = 1.0f;

// ⚠️ And a ceiling, for the opposite failure. Contact/suicide weapons (a civilian CarAmbulance's death
// explosion, terrorists, bomb trucks) deal a large one-shot payload with a ~1-frame delay, so a naive
// damage/delay reading makes them astronomically dangerous: CarAmbulance profiled at 21000 DPS, 340x an
// Overlord. DPS is simply the wrong model for a weapon used once. Clamp so a real suicide unit still
// reads as dangerous (it is) without dwarfing every sustained-fire unit in the game.
// Reference points: Overlord 61.5, Comanche 60, Gattling Tank 37.5, burst-firing jets ~290.
static const Real TGT_MAX_MEANINGFUL_DPS = 300.0f;

// Shipped ZH gives suicide/detonation weapons a sentinel damage of 999999 ("delete whatever I touch").
// Anything at this scale is a detonator, not a gun; profiling it as DPS is nonsense.
static const Real TGT_SENTINEL_DAMAGE = 10000.0f;

// ---------------------------------------------------------------------------------------------------
// the table
// ---------------------------------------------------------------------------------------------------
static std::vector<AITargetProfile> s_profiles;
static Bool s_built = FALSE;

void AITargetProfile::clear()
{
	m_classBonus     = 0;
	m_value          = 0;
	m_numWeapons     = 0;
	for (Int i = 0; i < MAX_PROFILED_WEAPONS; ++i)
	{
		m_weaponDps[i]        = 0.0f;
		m_weaponDamageType[i] = DAMAGE_EXPLOSION;
	}
	m_bestDamage     = 0.0f;
	m_bestDps        = 0.0f;
	m_bestDamageType = DAMAGE_EXPLOSION;
	m_attackRange    = 0.0f;
	m_minAttackRange = 0.0f;
	m_armor          = nullptr;
	m_canShootBack   = FALSE;
	m_isCrusher      = FALSE;
	m_isSpecialist   = FALSE;
	m_passengerArmed = FALSE;
	m_interceptsProjectiles = FALSE;
	m_isDetonator    = FALSE;
	m_valid          = FALSE;
}

//-------------------------------------------------------------------------------------------------
Real AITargetScoring::rawDamageVsArmor( const WeaponTemplate* w, const ArmorTemplate* armor )
{
	if (w == nullptr)
		return 0.0f;

	// No bonuses: a default-constructed WeaponBonus is the identity. Veterancy/upgrade bonuses are
	// applied at scan time by the caller (hoisted once per scan), never baked into the table.
	WeaponBonus noBonus;
	const Real base = w->getPrimaryDamage( noBonus );
	if (armor == nullptr)
		return base;

	// One array read through the armor template -- ArmorTemplate::m_damageCoefficient[DAMAGE_NUM_TYPES].
	return armor->adjustDamage( w->getDamageType(), base );
}

//-------------------------------------------------------------------------------------------------
/**
	Is this a real damage-dealing weapon, or a utility weapon whose "damage" number is a sentinel?

	⚠️ Learned the hard way from the first table dump: picking a template's "best weapon" by raw damage
	made AmericaInfantryRanger's best weapon its SURRENDER (capture-building) weapon at 35.0, and made
	dozers/workers "armed" via their DISARM weapon at 1.0. Those numbers exist to make the target LEGAL
	(see the magic 1.0f returns in WeaponTemplate::estimateWeaponTemplateDamage), not to express damage.
	A threat profile built from them is garbage.
*/
static Bool isRealDamageType( DamageType dt )
{
	switch (dt)
	{
		case DAMAGE_SURRENDER:				// capture-building weapons
		case DAMAGE_DISARM:						// mine/booby-trap clearing
		case DAMAGE_DEPLOY:						// transport deploy
		case DAMAGE_HACK:							// hackers
		case DAMAGE_HAZARD_CLEANUP:		// ambulances / clean-up
		case DAMAGE_HEALING:					// healing is negative damage
		case DAMAGE_KILLPILOT:				// Jarmen Kell: lethal, but not a DPS threat
		case DAMAGE_STATUS:						// applies a status, no HP damage
			return FALSE;
		default:
			return TRUE;
	}
}

//-------------------------------------------------------------------------------------------------
/**
	Sustained DPS including clip mechanics.

	⚠️ Also from the first dump: using getDelayBetweenShots alone rated the Scud Launcher at 12000 DPS
	(400 damage / 1-frame shot delay). Clip weapons fire a burst then reload for a long time, so the
	real cadence is (clipSize shots at shotDelay) + clipReloadTime.
*/
static Real sustainedDps( const WeaponTemplate* w, const WeaponBonus& bonus )
{
	if (w == nullptr)
		return 0.0f;

	const Real damage    = w->getPrimaryDamage( bonus );
	const Int  shotDelay = w->getDelayBetweenShots( bonus );
	const Int  clipSize  = w->getClipSize();
	const Int  clipReload= w->getClipReloadTime( bonus );

	// clipSize 0 means "infinite clip" -> pure shot cadence.
	const Int shots      = (clipSize > 0) ? clipSize : 1;
	const Int cycleFrames= shots * (shotDelay > 0 ? shotDelay : 1)
	                     + ((clipSize > 0) ? clipReload : 0);

	if (cycleFrames <= 0)
		return damage;

	const Real dps = (damage * (Real)shots * (Real)LOGICFRAMES_PER_SECOND) / (Real)cycleFrames;
	return (dps > TGT_MAX_MEANINGFUL_DPS) ? TGT_MAX_MEANINGFUL_DPS : dps;
}

//-------------------------------------------------------------------------------------------------
void AITargetScoring::profileTemplate( const ThingTemplate* tmpl, AITargetProfile& out )
{
	out.clear();
	if (tmpl == nullptr)
		return;

	// --- armor (default armor set) ---
	ArmorSetFlags armorFlags;   // cleared == the default set
	const ArmorTemplateSet* armorSet = tmpl->findArmorTemplateSet( armorFlags );
	out.m_armor = (armorSet != nullptr) ? armorSet->getArmorTemplate() : nullptr;

	// --- offensive profile: the most dangerous REAL weapon across all weapon sets/slots ---
	// ⚠️ Gate on CAN_ATTACK first. Civilian props carry death-explosion "weapons" (CarAmbulance: 700
	// damage at range 2.5) and were profiling as among the most dangerous objects in the game. If the
	// engine does not consider it able to attack, it has no threat profile, full stop.
	const Bool canEverAttack = tmpl->isKindOf( KINDOF_CAN_ATTACK );
	// Ranked by sustained DPS, not raw per-shot damage: a 400-damage Scud that reloads for 15s is a
	// smaller ongoing threat than a Gattling that never stops.
	WeaponBonus noBonus;
	const WeaponTemplate* best = nullptr;
	Real bestDps = 0.0f;
	Bool hasUtilityWeapon = FALSE;   // carries a weapon, but one that deals no damage (HACK, capture, ...)

	// ⚠️ DEFAULT weapon set only -- not every set the template owns. Weapon sets are CONDITIONAL
	// states: CarAmbulance's own set is "Weapon = PRIMARY None", but it also carries a 700-damage
	// EXPLOSION set for when a GLA terrorist turns it into a car bomb. Iterating every set profiles
	// units in states they are not in, which is how a civilian traffic prop became one of the most
	// dangerous objects in the game. The armor side already asks for the default set; match it.
	WeaponSetFlags weaponFlags;   // cleared == the default set
	const WeaponTemplateSet* defSet = tmpl->findWeaponTemplateSet( weaponFlags );
	{
		for (Int slot = 0; defSet != nullptr && slot < WEAPONSLOT_COUNT; ++slot)
		{
			const WeaponTemplate* w = defSet->getNth( (WeaponSlotType)slot );
			if (w == nullptr || !canEverAttack)
				continue;

			// ⚠️ Do this FIRST: point-defense lasers are low-DPS utility-shaped weapons, so every skip
			// path below would hide them.
			if (w->getAntiMask() & (WEAPON_ANTI_PROJECTILE | WEAPON_ANTI_SMALL_MISSILE))
				out.m_interceptsProjectiles = TRUE;

			// utility weapons carry sentinel "damage" -- never let them define a threat profile,
			// but DO remember that this template is a specialist rather than a helpless bystander.
			if (!isRealDamageType( w->getDamageType() ))
			{
				hasUtilityWeapon = TRUE;
				continue;
			}

			// sentinel-damage weapons are detonators: record the fact, never the DPS
			if (w->getPrimaryDamage( noBonus ) >= TGT_SENTINEL_DAMAGE)
			{
				out.m_isDetonator = TRUE;
				continue;
			}

			const Real dps = sustainedDps( w, noBonus );
			if (dps < TGT_MIN_MEANINGFUL_DPS)
			{
				hasUtilityWeapon = TRUE;   // it has *something*, but nothing that hurts
				continue;
			}

			if (dps > bestDps)
			{
				bestDps = dps;
				best = w;
			}

			// Record it for the per-armor threat max. Weapon sets repeat the same weapon across
			// upgrade variants, so collapse by damage type and keep the strongest of each.
			const DamageType dt = w->getDamageType();
			Int found = -1;
			for (Int k = 0; k < out.m_numWeapons; ++k)
			{
				if (out.m_weaponDamageType[k] == dt) { found = k; break; }
			}

			if (found >= 0)
			{
				if (dps > out.m_weaponDps[found])
					out.m_weaponDps[found] = dps;
			}
			else if (out.m_numWeapons < AITargetProfile::MAX_PROFILED_WEAPONS)
			{
				out.m_weaponDamageType[out.m_numWeapons] = dt;
				out.m_weaponDps[out.m_numWeapons]        = dps;
				++out.m_numWeapons;
			}
			else
			{
				// full: replace the weakest entry if this one is stronger
				Int weakest = 0;
				for (Int k = 1; k < out.m_numWeapons; ++k)
				{
					if (out.m_weaponDps[k] < out.m_weaponDps[weakest])
						weakest = k;
				}
				if (dps > out.m_weaponDps[weakest])
				{
					out.m_weaponDamageType[weakest] = dt;
					out.m_weaponDps[weakest]        = dps;
				}
			}
		}
	}

	if (best != nullptr)
	{
		out.m_canShootBack   = TRUE;
		out.m_bestDamage     = best->getPrimaryDamage( noBonus );
		out.m_bestDps        = bestDps;
		out.m_bestDamageType = best->getDamageType();
		out.m_attackRange    = best->getAttackRange( noBonus );
		out.m_minAttackRange = best->getMinimumAttackRange();
	}

	// --- passenger-armed transports: assume the usual mixed cargo ---
	// A transport with no weapon of its own is not harmless; it is a Humvee-with-troops. Synthesize
	// the mix so the threat term rates it honestly. Vehicles only -- garrisonable STRUCTURES are a
	// different case (retail already peeks inside them for priority in AI::findClosestEnemy, and the
	// Internet Center's occupants are hackers, who genuinely deal no damage).
	const Bool passengerArmed = (!out.m_canShootBack)
	                         && tmpl->isKindOf( KINDOF_TRANSPORT )
	                         && tmpl->isKindOf( KINDOF_VEHICLE )
	                         && tmpl->isKindOf( KINDOF_CAN_ATTACK );
	if (passengerArmed)
	{
		out.m_numWeapons = 0;
		out.m_weaponDamageType[out.m_numWeapons] = DAMAGE_SMALL_ARMS;
		out.m_weaponDps[out.m_numWeapons]        = TGT_TRANSPORT_AI_DPS;
		++out.m_numWeapons;
		out.m_weaponDamageType[out.m_numWeapons] = DAMAGE_INFANTRY_MISSILE;
		out.m_weaponDps[out.m_numWeapons]        = TGT_TRANSPORT_AT_DPS;
		++out.m_numWeapons;

		out.m_canShootBack   = TRUE;
		out.m_bestDamage     = 0.0f;                      // no weapon of its own -- summary only
		out.m_bestDps        = TGT_TRANSPORT_AT_DPS;
		out.m_bestDamageType = DAMAGE_INFANTRY_MISSILE;
	}
	out.m_passengerArmed = passengerArmed;

	// --- role / class bonus ---
	Int bonus = 0;
	if (tmpl->isKindOf( KINDOF_DOZER ))              bonus += TGT_BONUS_DOZER;
	if (tmpl->isKindOf( KINDOF_HARVESTER ))          bonus += TGT_BONUS_HARVESTER;
	if (tmpl->isKindOf( KINDOF_SUPPLY_SOURCE ))      bonus += TGT_BONUS_SUPPLY;
	if (tmpl->isKindOf( KINDOF_HERO ))               bonus += TGT_BONUS_HERO;

	// A specialist deals no damage but is worth killing first: utility-weapon-only (hackers, Black
	// Lotus, bio techs, the Avenger's target designator) or an expensive unarmed infantryman
	// (saboteurs). Cheap unarmed chaff (Secret Police / Secret Service at cost 100) stays cheap.
	const Bool isSpecialist = (!out.m_canShootBack)
	                       && ( hasUtilityWeapon
	                         || (tmpl->isKindOf( KINDOF_INFANTRY ) && tmpl->friend_getBuildCost() >= TGT_SPECIALIST_MIN_COST) );
	out.m_isSpecialist = isSpecialist;

	if (out.m_canShootBack)      bonus += TGT_BONUS_ARMED;
	else if (isSpecialist)       bonus += TGT_BONUS_SPECIALIST;
	else                         bonus += TGT_BONUS_UNARMED;

	out.m_classBonus = bonus;

	// --- value: compressed build cost ---
	// Zero-K compresses the tail of its value table ("if priority > 12 then priority = 12 + 0.1*priority")
	// so that one very expensive unit cannot dominate every other term. Same idea, integer: cost/500,
	// capped, so an Overlord outranks a Humvee but does not outrank "it is shooting me".
	const Int cost = tmpl->friend_getBuildCost();
	Int value = cost / 500;
	if (value > 6)
		value = 6 + (value - 6) / 4;
	out.m_value = value;

	// --- projectile interception ---
	// ⚠️ ZH implements point defense as a BEHAVIOR MODULE (`PointDefenseLaserUpdate`, 23 uses in
	// shipped INI), NOT as a weapon in a weapon set -- so scanning weapon anti-masks finds nothing.
	// Walk the template's module list instead. (The anti-mask check in the weapon loop above is kept
	// as well: it catches anything wired the other way, e.g. AntiBallisticMissile base defenses.)
	{
		const ModuleInfo& mods = tmpl->getBehaviorModuleInfo();
		for (Int i = 0; i < mods.getCount(); ++i)
		{
			if (strcmp( mods.getNthName( i ).str(), "PointDefenseLaserUpdate" ) == 0)
			{
				out.m_interceptsProjectiles = TRUE;
				break;
			}
		}
	}

	out.m_isCrusher = (tmpl->getCrusherLevel() > 0);
	out.m_valid     = TRUE;
}

//-------------------------------------------------------------------------------------------------
Real AITargetScoring::threatDpsVsArmor( const AITargetProfile* attacker, const ArmorTemplate* myArmor )
{
	if (attacker == nullptr || attacker->m_numWeapons <= 0)
		return 0.0f;

	Real worst = 0.0f;
	for (Int i = 0; i < attacker->m_numWeapons; ++i)
	{
		const Real dps = (myArmor != nullptr)
			? myArmor->adjustDamage( attacker->m_weaponDamageType[i], attacker->m_weaponDps[i] )
			: attacker->m_weaponDps[i];

		if (dps > worst)
			worst = dps;
	}
	return (worst > TGT_MAX_MEANINGFUL_DPS) ? TGT_MAX_MEANINGFUL_DPS : worst;
}

//-------------------------------------------------------------------------------------------------
void AITargetScoring::buildTables()
{
	s_profiles.clear();

	if (TheThingFactory == nullptr)
		return;

	// Pass 1: find the highest template ID so we can index directly by it.
	UnsignedShort maxID = 0;
	for (const ThingTemplate* t = TheThingFactory->firstTemplate(); t != nullptr; t = t->friend_getNextTemplate())
	{
		if (t->getTemplateID() > maxID)
			maxID = t->getTemplateID();
	}

	s_profiles.resize( (size_t)maxID + 1 );
	for (size_t i = 0; i < s_profiles.size(); ++i)
		s_profiles[i].clear();

	// Pass 2: profile everything.
	for (const ThingTemplate* t = TheThingFactory->firstTemplate(); t != nullptr; t = t->friend_getNextTemplate())
	{
		const UnsignedShort id = t->getTemplateID();
		if (id >= s_profiles.size())
			continue;   // shouldn't happen; pass 1 sized for the max

		profileTemplate( t, s_profiles[id] );
	}

	s_built = TRUE;
}

//-------------------------------------------------------------------------------------------------
void AITargetScoring::invalidateTables()
{
	s_profiles.clear();
	s_built = FALSE;
}

//-------------------------------------------------------------------------------------------------
const AITargetProfile* AITargetScoring::getProfile( const ThingTemplate* tmpl )
{
	if (tmpl == nullptr)
		return nullptr;

	if (!s_built)
		buildTables();

	const UnsignedShort id = tmpl->getTemplateID();
	if (id >= s_profiles.size())
		return nullptr;

	const AITargetProfile* p = &s_profiles[id];
	return p->m_valid ? p : nullptr;
}

// ---------------------------------------------------------------------------------------------------
// diagnostics
// ---------------------------------------------------------------------------------------------------

/// case-insensitive substring test
static Bool nameContains( const AsciiString& name, const char* needle )
{
	if (needle == nullptr || *needle == 0)
		return TRUE;

	const char* hay = name.str();
	const size_t nlen = strlen( needle );
	for (const char* p = hay; *p; ++p)
	{
		size_t i = 0;
		while (i < nlen && p[i] && tolower((unsigned char)p[i]) == tolower((unsigned char)needle[i]))
			++i;
		if (i == nlen)
			return TRUE;
	}
	return FALSE;
}

//-------------------------------------------------------------------------------------------------
void AITargetScoring::dumpProfilesCsv( const char* path )
{
	FILE* f = fopen( path, "w" );
	if (f == nullptr)
	{
		DEBUG_LOG(("AITargetScoring: could not open %s for writing", path));
		return;
	}

	// dpsVsInfantry / dpsVsTank: the same profile asked about two reference armors. These are the
	// numbers the THREAT term will actually use, so they are what to sanity-check.
	const ArmorTemplate* humanArmor = (TheArmorStore != nullptr) ? TheArmorStore->findArmorTemplate( "HumanArmor" ) : nullptr;
	const ArmorTemplate* tankArmor  = (TheArmorStore != nullptr) ? TheArmorStore->findArmorTemplate( "TankArmor" )  : nullptr;
	// ⚠️ vsAir matters as much as the other two: the Avenger's AA lasers live on spawned helper objects,
	// not in its WeaponSet, so it profiles as harmless -- a hole that stayed invisible precisely because
	// the dump only reported vsInfantry and vsTank.
	const ArmorTemplate* airArmor   = (TheArmorStore != nullptr) ? TheArmorStore->findArmorTemplate( "AirplaneArmor" ) : nullptr;

	// vision + the four guard radii it derives: this is the table behind "can a guard even answer the
	// thing shelling it". A guard's acquire radius is vision x GuardInnerModifier and its chase radius
	// is vision x GuardOuterModifier, and BOTH modifiers differ by owner -- the AI's are much smaller
	// (1.1 / 1.333) than the player's (1.8 / 2.2). Wherever attackRange exceeds guardInner*, the unit
	// carries a weapon it cannot bring to bear while guarding.
	const TAiData* aid = (TheAI != nullptr) ? TheAI->getAiData() : nullptr;

	fprintf( f, "template,templateID,buildCost,value,classBonus,armed,crusher,"
	            "bestWeaponDamage,bestDamageType,bestDps,attackRange,minAttackRange,"
	            "numWeapons,dpsVsInfantry,dpsVsTank,dpsVsAir,specialist,cargoArmed,intercepts,detonator,"
	            "visionRange,guardInnerAI,guardInnerHuman,guardOuterAI,guardOuterHuman,"
	            "reachBeyondGuardAI,reachBeyondGuardHuman\n" );

	for (const ThingTemplate* t = TheThingFactory->firstTemplate(); t != nullptr; t = t->friend_getNextTemplate())
	{
		const AITargetProfile* p = getProfile( t );
		if (p == nullptr)
			continue;

		// skip pure scenery/projectile clutter: nothing to shoot and nothing to shoot with
		if (!p->m_canShootBack && p->m_armor == nullptr && t->friend_getBuildCost() == 0)
			continue;

		const Real vision   = t->friend_calcVisionRange();
		const Real gInnerAI = vision * (aid ? aid->m_guardInnerModifierAI    : 1.0f);
		const Real gInnerHu = vision * (aid ? aid->m_guardInnerModifierHuman : 1.0f);
		const Real gOuterAI = vision * (aid ? aid->m_guardOuterModifierAI    : 1.0f);
		const Real gOuterHu = vision * (aid ? aid->m_guardOuterModifierHuman : 1.0f);

		fprintf( f, "%s,%d,%d,%d,%d,%d,%d,%.1f,%s,%.3f,%.1f,%.1f,%d,%.3f,%.3f,%.3f,%d,%d,%d,%d,"
		            "%.1f,%.1f,%.1f,%.1f,%.1f,%.1f,%.1f\n",
			t->getName().str(),
			(Int)t->getTemplateID(),
			t->friend_getBuildCost(),
			p->m_value,
			p->m_classBonus,
			p->m_canShootBack ? 1 : 0,
			p->m_isCrusher ? 1 : 0,
			p->m_bestDamage,
			DamageTypeFlags::s_bitNameList[ p->m_bestDamageType ],
			p->m_bestDps,
			p->m_attackRange,
			p->m_minAttackRange,
			p->m_numWeapons,
			threatDpsVsArmor( p, humanArmor ),
			threatDpsVsArmor( p, tankArmor ),
			threatDpsVsArmor( p, airArmor ),
			p->m_isSpecialist ? 1 : 0,
			p->m_passengerArmed ? 1 : 0,
			p->m_interceptsProjectiles ? 1 : 0,
			p->m_isDetonator ? 1 : 0,
			vision, gInnerAI, gInnerHu, gOuterAI, gOuterHu,
			p->m_attackRange - gInnerAI, p->m_attackRange - gInnerHu );
	}

	fclose( f );
	DEBUG_LOG(("AITargetScoring: wrote %s", path));

	// --- self-audit ---------------------------------------------------------------------------
	// A template flagged KINDOF_CAN_ATTACK that profiles with zero real weapons would be rated as
	// harmless by the threat term. Most such templates are legitimate "shell" entries that are
	// swapped for a variant at spawn (GLAVehicleTechnical -> ...ChassisOne/Two/Three), but this is
	// exactly the class of data hole that would silently produce wrong threat scores, so surface it.
	// Written to a file, not DEBUG_LOG: release builds compile DEBUG_LOG out, and an audit you
	// cannot see in the build you actually run is worthless.
	FILE* a = fopen( "tgt_audit.txt", "w" );
	if (a == nullptr)
		return;

	Int suspect = 0;
	for (const ThingTemplate* t = TheThingFactory->firstTemplate(); t != nullptr; t = t->friend_getNextTemplate())
	{
		const AITargetProfile* p = getProfile( t );
		if (p == nullptr || p->m_canShootBack)
			continue;
		if (!t->isKindOf( KINDOF_CAN_ATTACK ) || t->friend_getBuildCost() <= 0)
			continue;

		// Handled: a specialist is *meant* to have no DPS (its worth comes from the class bonus), and a
		// cargo-armed transport gets a synthesized mixed-troop profile. Only list what is unexplained,
		// so this file stays an actionable problem list rather than a census.
		if (p->m_isSpecialist || p->m_passengerArmed)
			continue;

		if (suspect == 0)
		{
			fprintf( a, "AUDIT: buildable CAN_ATTACK templates with NO real weapon that are NOT explained\n"
			            "by the specialist or cargo-armed rules. These would be rated harmless by the\n"
			            "threat term. Expected residue: shell templates swapped for a variant at spawn\n"
			            "(GLAVehicleTechnical -> ...ChassisOne/Two/Three) and garrisonable structures,\n"
			            "whose threat is whoever is inside. Anything else here is a real gap.\n\n" );
		}
		++suspect;
		fprintf( a, "  %-40s cost=%d\n", t->getName().str(), t->friend_getBuildCost() );
	}

	fprintf( a, "\ntotal suspect templates: %d\n", suspect );
	fclose( a );
	DEBUG_LOG(("AITargetScoring AUDIT: %d buildable CAN_ATTACK templates with no real weapon", suspect));
}

//-------------------------------------------------------------------------------------------------
void AITargetScoring::dumpMatchupsCsv( const char* path, const char* attackerFilter )
{
	FILE* f = fopen( path, "w" );
	if (f == nullptr)
	{
		DEBUG_LOG(("AITargetScoring: could not open %s for writing", path));
		return;
	}

	// Collect victims once: anything with armor (i.e. anything shootable).
	std::vector<const ThingTemplate*> victims;
	for (const ThingTemplate* t = TheThingFactory->firstTemplate(); t != nullptr; t = t->friend_getNextTemplate())
	{
		const AITargetProfile* p = getProfile( t );
		if (p != nullptr && p->m_armor != nullptr && t->friend_getBuildCost() > 0)
			victims.push_back( t );
	}

	// header row
	fprintf( f, "attacker\\victim,weapon,damageType,baseDamage" );
	for (size_t v = 0; v < victims.size(); ++v)
		fprintf( f, ",%s", victims[v]->getName().str() );
	fprintf( f, "\n" );

	// one row per (attacker template, weapon slot) that matches the filter
	WeaponBonus noBonus;
	for (const ThingTemplate* t = TheThingFactory->firstTemplate(); t != nullptr; t = t->friend_getNextTemplate())
	{
		if (!nameContains( t->getName(), attackerFilter ))
			continue;

		const WeaponTemplateSetVector& sets = t->getWeaponTemplateSets();
		for (WeaponTemplateSetVector::const_iterator it = sets.begin(); it != sets.end(); ++it)
		{
			for (Int slot = 0; slot < WEAPONSLOT_COUNT; ++slot)
			{
				const WeaponTemplate* w = it->getNth( (WeaponSlotType)slot );
				if (w == nullptr)
					continue;

				fprintf( f, "%s,%s,%s,%.1f",
					t->getName().str(),
					w->getName().str(),
					DamageTypeFlags::s_bitNameList[ w->getDamageType() ],
					w->getPrimaryDamage( noBonus ) );

				for (size_t v = 0; v < victims.size(); ++v)
				{
					const AITargetProfile* vp = getProfile( victims[v] );
					fprintf( f, ",%.1f", rawDamageVsArmor( w, vp ? vp->m_armor : nullptr ) );
				}
				fprintf( f, "\n" );
			}
		}
	}

	fclose( f );
	DEBUG_LOG(("AITargetScoring: wrote %s (%d victim columns)", path, (Int)victims.size()));
}

//-------------------------------------------------------------------------------------------------
void AITargetScoring::maybeDumpAtStartup()
{
	const char* mode = getenv( "GENERALS42_TGTTABLE" );
	if (mode == nullptr || *mode == 0)
		return;

	buildTables();

	dumpProfilesCsv( "tgt_profiles.csv" );

	// "dump" == profiles only; anything else is an attacker-name filter for the matchup matrix.
	if (strcmp( mode, "dump" ) != 0)
		dumpMatchupsCsv( "tgt_matchups.csv", mode );
}

// ---------------------------------------------------------------------------------------------------
// The scorer.
//
// Shape and currency follow Warzone 2100 (the spine: all-ranged C&C-lineage engine with armor tables),
// which is also the algebra ZH retail already uses -- AI::findClosestEnemy computes
// max(1, priority - dist/AttackPriorityDistanceModifier). Every term below is denominated in those
// same "priority points", so a scripted campaign AttackPriorityInfo value keeps its exact meaning.
//
// Weight ordering is NOT invented: the two ordered priority lists ZH players actually wrote down are
// both THREAT-first, not damage-efficiency-first (King Raptor: "Comanches -> Dozers -> Power -> ...";
// Comanche vs Stealth: "Most Dangerous: Quads, Tunnels, Stingers..." because "Quads can shoot down
// comanches scaringly fast... So remove them first"). See docs/investigations/zh-community-counter-
// knowledge.md. Hence W_THREAT > W_TTK.
// ---------------------------------------------------------------------------------------------------

/// env-overridable weight, read once. GENERALS42_TGTW_<NAME>.
static Int tgtWeight( const char* name, Int dflt )
{
	char buf[64];
	snprintf( buf, sizeof(buf), "GENERALS42_TGTW_%s", name );
	const char* v = getenv( buf );
	return (v != nullptr) ? atoi( v ) : dflt;
}

// Reference scales: what counts as "maximally" threatening / slow to kill. Overlord ~61 DPS, Gattling
// Tank ~37, Ranger ~15, so 60 puts a main battle tank near the top of the threat range.
// How far ahead a claim looks. Deliberately shorter than the claim's lifetime: we book what the
// attacker plausibly lands soon, not everything it could ever do, so the ledger spreads fire without
// one attacker reserving a target outright.
static const Int  TGT_CLAIM_WINDOW_FRAMES = 45;   // 1.5s at 30Hz

// Committed damage above this multiple of remaining health = the target is already dead and further
// shots are waste. Below it, piling on is CORRECT -- killing a unit fast removes its damage output.
// WZ2100 uses ~120% (structures ~106.7%).
static const Real TGT_DOOMED_RATIO = 1.2f;

static const Real TGT_THREAT_REF_DPS   = 60.0f;
static const Real TGT_TTK_REF_SHOTS    = 20.0f;   // 20+ shots to kill == "this is a slog"

// Shots-to-kill at which I count as "the right unit for this job". Efficiency falls off as 1/shots,
// so a tank needing 50 shots to kill infantry gets ~20% of the threat bonus and goes back to
// fighting tanks, while a rocket needing 15 to kill a Gattling Tank keeps most of it.
static const Real TGT_EFFICIENT_SHOTS  = 10.0f;

// Same radius FEATURE_CRUSH_DODGE reacts at, deliberately: dodging a crusher and prioritising it should
// begin at the same distance, or the two systems disagree about when danger starts.
static const Real TGT_CRUSH_DANGER_RANGE = 120.0f;

/// GENERALS42_TGTDEBUG=<substring>: dump EVERY candidate's per-term breakdown for shooters whose
/// template name matches. This is the tuning instrument -- when a unit picks something you dislike,
/// it shows WHICH TERM did it instead of leaving you to guess at weights.
static const char* tgtDebugFilter()
{
	static const char* s_f = getenv( "GENERALS42_TGTDEBUG" );
	return s_f;
}

Bool AITargetScoring::isEnabled()
{
	return SmartAI::isFeatureEnabled( SmartAI::FEATURE_SMART_TARGET );
}

Bool AITargetScoring::isEnabledFor( const Object* shooter )
{
	if (!isEnabled())
		return FALSE;

	static const char* s_onlyPlayer = getenv( "GENERALS42_SMARTTGT_PLAYER" );
	if (s_onlyPlayer == nullptr)
		return TRUE;

	if (shooter == nullptr || shooter->getControllingPlayer() == nullptr)
		return FALSE;

	return (shooter->getControllingPlayer()->getPlayerIndex() == atoi( s_onlyPlayer ));
}

//-------------------------------------------------------------------------------------------------
Object* AITargetScoring::findAllyEngagement( Object* self )
{
	static const Bool s_on = (getenv("GENERALS42_TGT_JOIN") == nullptr
	                          || atoi(getenv("GENERALS42_TGT_JOIN")) != 0);
	if (!s_on || !isEnabledFor( self ) || self == nullptr || ThePartitionManager == nullptr)
		return nullptr;

	// Retro42 stances: joining an ally's fight is a step INTO it -- self-initiated movement to
	// attack, which is exactly what Hold and Avoid switch off.
	if (!Stance::mayMoveToAttack( self ))
		return nullptr;

	static const Real s_allyRadius = getenv("GENERALS42_TGT_JOINRADIUS")
		? (Real)atof(getenv("GENERALS42_TGT_JOINRADIUS")) : 250.0f;
	static const Real s_reach = getenv("GENERALS42_TGT_JOINREACH")
		? (Real)atof(getenv("GENERALS42_TGT_JOINREACH")) : 2.0f;
	// A unit that already outranges the fight has no business walking into it.
	static const Real s_maxRange = getenv("GENERALS42_TGT_JOINMAXRANGE")
		? (Real)atof(getenv("GENERALS42_TGT_JOINMAXRANGE")) : 250.0f;

	const Weapon* w = self->getCurrentWeapon();
	if (w == nullptr)
		return nullptr;

	const Real myRange = w->getAttackRange( self );
	if (myRange <= 0.0f || myRange > s_maxRange)
		return nullptr;                                   // artillery / long-range: stay put

	const Real reachSqr = (myRange * s_reach) * (myRange * s_reach);

	AITargetScanContext ctx;
	buildScanContext( self, ctx );
	if (!ctx.m_valid)
		return nullptr;

	// what are my neighbours shooting at?
	PartitionFilterRelationship fRel( self, PartitionFilterRelationship::ALLOW_ALLIES );
	PartitionFilterAlive        fAlive;
	PartitionFilter* filters[] = { &fRel, &fAlive, nullptr };

	ObjectIterator* iter = ThePartitionManager->iterateObjectsInRange( self->getPosition(), s_allyRadius,
		FROM_CENTER_2D, filters );
	MemoryPoolObjectHolder hold( iter );

	Object* best      = nullptr;
	Int     bestScore = 0;

	for (Object* ally = iter->first(); ally; ally = iter->next())
	{
		if (ally == self)
			continue;

		const AIUpdateInterface* allyAI = ally->getAIUpdateInterface();
		if (allyAI == nullptr)
			continue;

		Object* victim = allyAI->getCurrentVictim();
		if (victim == nullptr || victim->isEffectivelyDead())
			continue;

		// close enough that joining is a step, not a march
		if (ThePartitionManager->getDistanceSquared( self, victim, FROM_BOUNDINGSPHERE_2D ) > reachSqr)
			continue;

		// and something I could actually engage (after moving -- that is the point)
		const CanAttackResult can = self->getAbleToAttackSpecificObject( ATTACK_NEW_TARGET, victim, CMD_FROM_AI );
		if (can != ATTACKRESULT_POSSIBLE && can != ATTACKRESULT_POSSIBLE_AFTER_MOVING)
			continue;

		Real d = 0.0f;
		const Int sc = scoreTarget( ctx, victim, TGT_DEFAULT_BASE_PRIORITY, d );
		if (best == nullptr || sc > bestScore || (sc == bestScore && victim->getID() < best->getID()))
		{
			best      = victim;
			bestScore = sc;
		}
	}

	if (best != nullptr)
	{
		SMARTAI_LOG("JOIN %s id=%d joins ally engagement on %s id=%d score=%d\n",
			self->getTemplate()->getName().str(), (Int)self->getID(),
			best->getTemplate()->getName().str(), (Int)best->getID(), bestScore);
	}
	return best;
}

//-------------------------------------------------------------------------------------------------
Object* AITargetScoring::considerRetarget( Object* self, Object* currentVictim )
{
	static const Int  s_margin      = tgtWeight( "RETARGETMARGIN", 6 );   // how much better it must be
	static const Int  RECENT_FRAMES = 60;                                 // 2s: "it is shooting me NOW"

	if (!isEnabledFor( self ) || self == nullptr || currentVictim == nullptr)
		return nullptr;

	const BodyModuleInterface* body = self->getBodyModule();
	if (body == nullptr)
		return nullptr;

	// recency -- only react to damage that is actually still happening
	const UnsignedInt now = (TheGameLogic != nullptr) ? TheGameLogic->getFrame() : 0;
	if (body->getLastDamageTimestamp() + RECENT_FRAMES < now)
		return nullptr;

	const DamageInfo* di = body->getLastDamageInfo();
	if (di == nullptr || di->in.m_damageType == DAMAGE_HEALING)
		return nullptr;                                   // never "retaliate" against a healer

	Object* attacker = TheGameLogic->findObjectByID( di->in.m_sourceID );
	if (attacker == nullptr || attacker == currentVictim || attacker->isEffectivelyDead())
		return nullptr;
	if (self->getRelationship( attacker ) != ENEMIES)
		return nullptr;                                   // ignore friendly fire

	// must actually be able to shoot it
	const CanAttackResult can = self->getAbleToAttackSpecificObject( ATTACK_NEW_TARGET, attacker, CMD_FROM_AI );
	if (can != ATTACKRESULT_POSSIBLE)
		return nullptr;                                   // note: in-range only -- no chasing

	// score both and require a clear margin, so a near-tie cannot start a flip-flop
	AITargetScanContext ctx;
	buildScanContext( self, ctx );
	if (!ctx.m_valid)
		return nullptr;

	Real d0 = 0.0f, d1 = 0.0f;
	const Int curScore = scoreTarget( ctx, currentVictim, TGT_DEFAULT_BASE_PRIORITY, d0 );
	const Int newScore = scoreTarget( ctx, attacker,      TGT_DEFAULT_BASE_PRIORITY, d1 );

	if (newScore <= curScore + s_margin)
		return nullptr;

	SMARTAI_LOG("RETARGET %s id=%d drops %s id=%d (score %d) for its ATTACKER %s id=%d (score %d)\n",
		self->getTemplate()->getName().str(), (Int)self->getID(),
		currentVictim->getTemplate()->getName().str(), (Int)currentVictim->getID(), curScore,
		attacker->getTemplate()->getName().str(), (Int)attacker->getID(), newScore);

	return attacker;
}

//-------------------------------------------------------------------------------------------------
void AITargetScoring::buildScanContext( const Object* self, AITargetScanContext& out )
{
	out.m_self                 = self;
	out.m_myProfile            = nullptr;
	out.m_myArmor              = nullptr;
	out.m_myDamage             = 0.0f;
	out.m_myDamageType         = DAMAGE_EXPLOSION;
	out.m_myMinRangeSqr        = 0.0f;
	out.m_myShotsPerClaim      = 1.0f;
	out.m_myShotsInterceptable = FALSE;
	out.m_distanceModifier     = 1.0f;
	out.m_valid                = FALSE;
	out.m_myPos.zero();
	out.m_myDir.zero();

	if (self == nullptr)
		return;

	out.m_myProfile = getProfile( self->getTemplate() );
	out.m_myPos     = *self->getPosition();

	const Coord3D* dir = self->getUnitDirectionVector2D();
	if (dir != nullptr)
		out.m_myDir = *dir;

	// my armor, for the "can IT hurt ME" direction (default armor set, same source as the table)
	if (out.m_myProfile != nullptr)
		out.m_myArmor = out.m_myProfile->m_armor;

	// my weapon, resolved ONCE (this is the expensive part we are hoisting out of the candidate loop:
	// Weapon::estimateWeaponDamage recomputes its WeaponBonus on every single call).
	const Weapon* w = self->getCurrentWeapon();
	const WeaponTemplate* wt = (w != nullptr) ? w->getTemplate() : nullptr;
	if (wt != nullptr)
	{
		// Base damage, no veterancy/upgrade bonus. That is deliberate and costs us nothing: a weapon
		// bonus is a scalar on MY damage, so it scales identically against every candidate and cannot
		// reorder them. Keeping it out avoids recomputing a WeaponBonus per scan for no benefit.
		WeaponBonus noBonus;
		out.m_myDamage     = wt->getPrimaryDamage( noBonus );
		out.m_myDamageType = wt->getDamageType();

		const Real minR    = wt->getMinimumAttackRange();
		out.m_myMinRangeSqr = minR * minR;

		// A unit that commits to a target keeps firing until it dies -- so a claim must book what it
		// will actually DELIVER while committed, not a single shot. Booking one shot made the ledger
		// almost inert (a 20-damage rocket against a 300hp tank contributes nothing).
		const Int delay = wt->getDelayBetweenShots( noBonus );
		const Real windowFrames = (Real)TGT_CLAIM_WINDOW_FRAMES;
		out.m_myShotsPerClaim = (delay > 0) ? (windowFrames / (Real)delay) : 1.0f;
		if (out.m_myShotsPerClaim < 1.0f) out.m_myShotsPerClaim = 1.0f;
		if (out.m_myShotsPerClaim > 20.0f) out.m_myShotsPerClaim = 20.0f;   // sanity cap

		// Only a missile-firing unit cares that a candidate can shoot missiles down.
		{
			const ThingTemplate* proj = wt->getProjectileTemplate();
			if (proj != nullptr && proj->isKindOf( KINDOF_SMALL_MISSILE ))
				out.m_myShotsInterceptable = TRUE;
		}
	}

	if (TheAI != nullptr && TheAI->getAiData() != nullptr)
	{
		out.m_distanceModifier = TheAI->getAiData()->m_attackPriorityDistanceModifier;
		if (out.m_distanceModifier < 1.0f)
			out.m_distanceModifier = 1.0f;
	}

	out.m_valid = TRUE;
}

//-------------------------------------------------------------------------------------------------
Int AITargetScoring::scoreTarget( const AITargetScanContext& ctx, Object* cand, Int basePriority, Real& outDistSqr )
{
	outDistSqr = 0.0f;
	if (!ctx.m_valid || cand == nullptr)
		return basePriority;

	static const Int W_THREAT    = tgtWeight( "THREAT",    12 );  // > W_TTK: threat-first (see header)
	static const Int W_TTK       = tgtWeight( "TTK",        8 );
	static const Int W_ATTACKER  = tgtWeight( "ATTACKER",   6 );  // it is shooting me right now
	static const Int W_CRUSH     = tgtWeight( "CRUSH",      8 );  // it is about to flatten me
	static const Int W_INTERCEPT = tgtWeight( "INTERCEPT",  4 );  // it deletes my missiles
	static const Int W_FACING    = tgtWeight( "FACING",     3 );  // turret turn cost
	static const Int W_MINRANGE  = tgtWeight( "MINRANGE",  30 );  // inside my minimum range = near-veto
	static const Int W_OVERKILL  = tgtWeight( "OVERKILL",  10 );  // damage already committed to it

	const AITargetProfile* cp = getProfile( cand->getTemplate() );

	Int score = basePriority;

	// ---- distance (retail's own term, unchanged) ----
	const Coord3D* cpos = cand->getPosition();
	const Real dx = cpos->x - ctx.m_myPos.x;
	const Real dy = cpos->y - ctx.m_myPos.y;
	const Real distSqr = dx*dx + dy*dy;
	outDistSqr = distSqr;
	const Real dist = (Real)sqrt( distSqr );
	score -= (Int)(dist / ctx.m_distanceModifier);

	// ---- inside my minimum range: I cannot shoot it from here ----
	if (ctx.m_myMinRangeSqr > 0.0f && distSqr < ctx.m_myMinRangeSqr)
		score -= W_MINRANGE;

	if (cp == nullptr)
		return score;

	// ---- role / value (the "preference" half) ----
	score += cp->m_classBonus;
	score += cp->m_value;

	// ---- how fast can I kill it: shots-to-kill, using CURRENT health (so finish-the-wounded is
	// subsumed rather than needing its own term) ----
	Real shotsToKill = TGT_TTK_REF_SHOTS;
	Real efficiency  = 0.0f;              // 1 = I delete it quickly, ~0 = I can barely scratch it
	if (ctx.m_myDamage > 0.0f && cp->m_armor != nullptr)
	{
		const Real perShot = cp->m_armor->adjustDamage( ctx.m_myDamageType, ctx.m_myDamage );
		if (perShot > 0.01f)
		{
			Real hp = 1.0f;
			if (cand->getBodyModule() != nullptr)
				hp = cand->getBodyModule()->getHealth();

			shotsToKill = hp / perShot;
			efficiency  = TGT_EFFICIENT_SHOTS / shotsToKill;
			if (efficiency > 1.0f) efficiency = 1.0f;
		}
	}

	// ---- threat: can IT hurt ME -- but GATED BY WHETHER I CAN REMOVE IT. ----
	// ⚠️ Ungated threat is why a Scorpion drove at a Missile Defender it kills at 2 damage a shot
	// (50 shots) while an enemy Crusader stood next to it. "Biggest threat" is only actionable if I
	// am the right unit to answer it; otherwise the correct move is to shoot what I AM good against
	// and let the Quad Cannons handle the infantry. Same rule kills "Humvee shoots the Overlord while
	// rocket infantry are standing right there".
	const Real threat = threatDpsVsArmor( cp, ctx.m_myArmor );
	if (threat > 0.0f)
	{
		Real t = threat / TGT_THREAT_REF_DPS;
		if (t > 1.0f) t = 1.0f;
		score += (Int)(W_THREAT * t * efficiency);
	}

	// ---- ...and the cost of a slog, independent of threat ----
	{
		Real shots = shotsToKill;
		if (shots > TGT_TTK_REF_SHOTS) shots = TGT_TTK_REF_SHOTS;
		score -= (Int)(W_TTK * (shots / TGT_TTK_REF_SHOTS));
	}

	// ---- READER 1: overkill -- but ONLY past the point of waste. ----
	// ⚠️ HARD-WON: the first version penalised progressively from zero, so the 2nd and 3rd shooter on
	// a target were already discouraged. That is damage DILUTION, not overkill avoidance: nothing
	// dies, the enemy keeps firing at full strength, and you lose the fight. Measured in the GLA-vs-USA
	// bench it turned a 15-survivor win into a 1-survivor wipeout.
	// Focus fire is correct play; only WASTE is not. WZ2100 (the spine) uses exactly this shape --
	// "doomed" is incoming damage above ~120% of remaining health, not any incoming damage at all.
	{
		const Real committed = claimedDamage( cand->getID(),
			(ctx.m_self != nullptr) ? ctx.m_self->getID() : INVALID_ID );
		if (committed > 0.0f && cand->getBodyModule() != nullptr)
		{
			const Real hp = cand->getBodyModule()->getHealth();
			if (hp > 0.0f)
			{
				const Real ratio = committed / hp;
				if (ratio >= TGT_DOOMED_RATIO)
				{
					// already lethally booked: every further shot is thrown away
					Real over = (ratio - TGT_DOOMED_RATIO) + 1.0f;
					if (over > 2.0f) over = 2.0f;
					score -= (Int)(W_OVERKILL * 0.5f * over);
				}
			}
		}
	}

	// ---- B1: it is shooting me right now (SC1 shape -- a candidate in the same pass, not an
	// override; the range guard lives at the acquire site) ----
	const AIUpdateInterface* candAI = cand->getAIUpdateInterface();
	if (candAI != nullptr && candAI->getCurrentVictim() == ctx.m_self)
		score += W_ATTACKER;

	// ---- crush / detonation danger, scaled by imminence. Crush is NOT a weapon, so the threat term
	// above cannot see it -- yet HumanArmor takes 200% from CRUSH, the most lethal multiplier there is.
	// A bonus, never an override: hopeless-TTK targets (a Ranger vs an Overlord) must still lose. ----
	if ((cp->m_isCrusher || cp->m_isDetonator) && dist < TGT_CRUSH_DANGER_RANGE)
	{
		Bool dangerous = cp->m_isDetonator;
		if (!dangerous && ctx.m_self != nullptr)
			dangerous = cand->canCrushOrSquish( (Object*)ctx.m_self, TEST_CRUSH_OR_SQUISH );

		if (dangerous)
		{
			// closing? only worry about something actually coming at me.
			Bool closing = TRUE;
			const PhysicsBehavior* ph = cand->getPhysics();
			if (ph != nullptr)
			{
				const Coord3D* v = ph->getVelocity();
				closing = ((v->x * -dx + v->y * -dy) > 0.0f);
			}
			if (closing)
			{
				const Real imminence = 1.0f - (dist / TGT_CRUSH_DANGER_RANGE);
				score += (Int)(W_CRUSH * imminence);
			}
		}
	}

	// ---- it shoots my missiles down (only matters if my shots are interceptable at all) ----
	if (ctx.m_myShotsInterceptable && cp->m_interceptsProjectiles)
		score += W_INTERCEPT;

	// ---- facing: quadratic, per Spring's note that a linear term lets distance too easily pick a
	// target you must turn around for. Matters most for slow turrets. ----
	if (dist > 0.01f && (ctx.m_myDir.x != 0.0f || ctx.m_myDir.y != 0.0f))
	{
		const Real cosA = (ctx.m_myDir.x * dx + ctx.m_myDir.y * dy) / dist;
		const Real off  = 1.0f - cosA;          // 0 = dead ahead, 2 = directly behind
		score -= (Int)(W_FACING * off * off * 0.25f);
	}

	const char* dbg = tgtDebugFilter();
	if (dbg != nullptr && ctx.m_self != nullptr
	    && nameContains( ctx.m_self->getTemplate()->getName(), dbg ))
	{
		Real perShotDbg = 0.0f;
		if (ctx.m_myDamage > 0.0f && cp->m_armor != nullptr)
			perShotDbg = cp->m_armor->adjustDamage( ctx.m_myDamageType, ctx.m_myDamage );
		Real hpDbg = (cand->getBodyModule() != nullptr) ? cand->getBodyModule()->getHealth() : 0.0f;

		SMARTAI_LOG("  TGTDBG %-28s -> %-28s score=%-5d base=%-3d dist=%-5.0f threat=%-6.1f myDmg/shot=%-6.1f hp=%-6.0f cls=%-3d val=%-2d%s%s\n",
			ctx.m_self->getTemplate()->getName().str(),
			cand->getTemplate()->getName().str(),
			score, basePriority, dist,
			threatDpsVsArmor( cp, ctx.m_myArmor ),
			perShotDbg, hpDbg,
			cp->m_classBonus, cp->m_value,
			(candAI != nullptr && candAI->getCurrentVictim() == ctx.m_self) ? " ATTACKING-ME" : "",
			cp->m_isDetonator ? " DETONATOR" : "");
	}

	return score;
}

// ---------------------------------------------------------------------------------------------------
// The committed-damage ledger (GENERALS42_TGTLEDGER=0 disables, scorer otherwise unchanged).
// ---------------------------------------------------------------------------------------------------

struct TgtClaim
{
	Real          m_damage;    ///< damage committed by this attacker
	UnsignedInt   m_expiry;    ///< logic frame at which the claim lapses
	Bool          m_isCrush;   ///< this attacker intends to CRUSH it (lethal on arrival)
};

// targetID -> (attackerID -> claim). Keyed per attacker so one unit re-acquiring the same target
// REPLACES its own claim instead of stacking a second one on top of it.
typedef std::map< ObjectID, TgtClaim >                 TgtClaimMap;
typedef std::map< ObjectID, TgtClaimMap >              TgtLedger;
static TgtLedger s_ledger;

// How long an intent-to-shoot stays on the books. Long enough to cover the acquisition burst that
// causes the visible pile-on; short enough that a distracted or dead attacker stops reserving a
// target it is never going to kill.
static const UnsignedInt TGT_CLAIM_FRAMES = 90;   // 3s at 30Hz

static Bool ledgerEnabled()
{
	static const Bool s_on = (getenv("GENERALS42_TGTLEDGER") == nullptr
	                          || atoi(getenv("GENERALS42_TGTLEDGER")) != 0);
	return s_on;
}

static UnsignedInt nowFrame()
{
	return (TheGameLogic != nullptr) ? TheGameLogic->getFrame() : 0;
}

//-------------------------------------------------------------------------------------------------
void AITargetScoring::claimTarget( ObjectID targetID, Real damage, ObjectID attackerID, Bool isCrush )
{
	if (!ledgerEnabled() || targetID == INVALID_ID || damage <= 0.0f)
		return;

	TgtClaim& c = s_ledger[targetID][attackerID];
	c.m_damage  = damage;
	c.m_expiry  = nowFrame() + TGT_CLAIM_FRAMES;
	c.m_isCrush = isCrush;
}

//-------------------------------------------------------------------------------------------------
Real AITargetScoring::claimedDamage( ObjectID targetID, ObjectID excludeAttacker )
{
	if (!ledgerEnabled() || targetID == INVALID_ID)
		return 0.0f;

	TgtLedger::iterator it = s_ledger.find( targetID );
	if (it == s_ledger.end())
		return 0.0f;

	const UnsignedInt now = nowFrame();
	Real total = 0.0f;
	for (TgtClaimMap::const_iterator c = it->second.begin(); c != it->second.end(); ++c)
	{
		if (c->second.m_expiry > now && c->first != excludeAttacker)
			total += c->second.m_damage;
	}
	return total;
}

//-------------------------------------------------------------------------------------------------
Bool AITargetScoring::isDoomed( const Object* target, ObjectID excludeAttacker )
{
	if (!ledgerEnabled() || target == nullptr || target->getBodyModule() == nullptr)
		return FALSE;

	return claimedDamage( target->getID(), excludeAttacker ) >= target->getBodyModule()->getHealth();
}

//-------------------------------------------------------------------------------------------------
Bool AITargetScoring::isCrushClaimedByOther( ObjectID targetID, ObjectID excludeAttacker )
{
	if (!ledgerEnabled() || targetID == INVALID_ID)
		return FALSE;

	TgtLedger::iterator it = s_ledger.find( targetID );
	if (it == s_ledger.end())
		return FALSE;

	const UnsignedInt now = nowFrame();
	for (TgtClaimMap::const_iterator c = it->second.begin(); c != it->second.end(); ++c)
	{
		if (c->second.m_isCrush && c->second.m_expiry > now && c->first != excludeAttacker)
			return TRUE;
	}
	return FALSE;
}

//-------------------------------------------------------------------------------------------------
void AITargetScoring::tickLedger()
{
	if (!ledgerEnabled() || s_ledger.empty())
		return;

	const UnsignedInt now = nowFrame();
	for (TgtLedger::iterator it = s_ledger.begin(); it != s_ledger.end(); )
	{
		for (TgtClaimMap::iterator c = it->second.begin(); c != it->second.end(); )
		{
			if (c->second.m_expiry <= now)
				it->second.erase( c++ );
			else
				++c;
		}

		if (it->second.empty())
			s_ledger.erase( it++ );
		else
			++it;
	}
}

//-------------------------------------------------------------------------------------------------
void AITargetScoring::clearLedger()
{
	// Retro42 @bugfix: without this, a second match in the same process started with the previous
	// match's claims still live — expiry frames are absolute and the frame counter restarts, and
	// object IDs are re-issued from the low range, so fresh units inherited stale committed damage
	// (score penalties and crush-claim vetoes against the wrong targets).
	s_ledger.clear();
}
