#pragma once

#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"

/** The wake a spell projectile leaves in the wind (#4951; AcWindField.ush "Spell wakes"). */
struct FAcSpellWake
{
	/** About a strong gust front's push at the path; above 0. */
	float Strength = 0.0f;
	/** How far off the path it is felt, cm, falling to nothing there. */
	float ReachCm = 0.0f;
	/** 0 pushes along the flight, 1 straight out from the path (a pressure ring). */
	float Spread = 0.0f;
};

/**
 * Resources/Effects/spell_wakes_v1.json (written by `py -m tools.spell_effect_survey --wakes`): each element's wake,
 * tuned by hand there, and every projectile weenie by its element. A projectile is told by its weenie, which the bridge
 * publishes for every object (AcObject.weenie_class_id), whether or not a Remastered look draws it.
 */
class FAcSpellWakeTable
{
public:
	/** False, with OutError and an empty table, when Json is not a spell wake table, an element's wake is out of range
	 *  or a projectile names an element the table does not tune. */
	bool LoadFromString(const FString& Json, FString& OutError);

	/** WeenieClassId's wake, or null for a weenie that leaves none (anything but a spell projectile). */
	const FAcSpellWake* Find(uint32 WeenieClassId) const { return Projectiles.Find(WeenieClassId); }
	int32 Num() const { return Projectiles.Num(); }

	/** The shipped table, read on first use; empty (no projectile stirs the wind) when it is missing or malformed. */
	static const FAcSpellWakeTable& Shipped();
	/** Read it again (ac.SpellWakesTableReload). False, with OutError, when it is missing or malformed: the one in use
	 *  is then kept. */
	static bool ReloadShipped(FString& OutError);

private:
	TMap<uint32, FAcSpellWake> Projectiles;
};
