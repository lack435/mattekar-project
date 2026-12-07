#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "Math/Color.h"

/** One Remastered spell projectile look (#4742 S1; docs/spell-effects.md): the system drawn along the flight, and the
 *  one played where it strikes (empty: the impact keeps its retail emitters). */
struct FAcSpellProjectileLook
{
	FString Name;
	FString SystemPath;
	FString ImpactSystemPath;
	/** The spell's colour (linear), which the caster's windup flushes to as it hands over to the bolt. */
	FLinearColor Colour{FLinearColor::White};
	bool bHasColour = false;
};

/** Which part of a projectile's life a retail emitter draws: its table's Launch script (the flight) or Explode (the
 *  impact). */
enum class EAcSpellProjectilePhase : uint8
{
	None,
	Flight,
	Impact,
};

/** What a retail emitter on a projectile becomes: a look's flight or impact, at the spell's level (0..1, the speed
 *  threshold of the script that creates it). */
struct FAcSpellProjectileClaim
{
	int32 Look = INDEX_NONE;
	EAcSpellProjectilePhase Phase = EAcSpellProjectilePhase::None;
	float Level = 0.0f;

	bool IsClaimed() const { return Look != INDEX_NONE; }
};

/**
 * Resources/Effects/spell_projectiles_v1.json (written by `py -m tools.spell_effect_survey --projectile ... --row`): per
 * look its systems, the Setups its projectiles draw and the emitters their flight and impact scripts create. A
 * projectile is told by an emitter on its own Setup, not by the Setup alone: many projectile weenies share one carrier
 * Setup and differ only by script table.
 */
class FAcSpellProjectileTable
{
public:
	/** False, with OutError and an empty table, when Json is not a spell projectile table or names one Setup and
	 *  emitter twice. */
	bool LoadFromString(const FString& Json, FString& OutError);

	/** What EmitterInfoId on an object drawing SetupId becomes; unclaimed when no look names the pair. */
	FAcSpellProjectileClaim Classify(uint32 SetupId, uint32 EmitterInfoId) const;

	const FAcSpellProjectileLook* GetLook(int32 Look) const;
	/** The look named Name, or INDEX_NONE. */
	int32 FindLook(const FString& Name) const;
	int32 GetLookCount() const { return Looks.Num(); }

	/** Resources/Effects/spell_projectiles_v1.json in the AcBridge plugin; empty if the plugin is not found. */
	static FString ShippedPath();

	/** The shipped table, read on first use; empty (every projectile stays retail) when it is missing or malformed. */
	static const FAcSpellProjectileTable& Shipped();

	/** Read the shipped table again (ac.SpellEffectsTableReload). False, with OutError, when it is missing or
	 *  malformed; the one in use is then kept. */
	static bool ReloadShipped(FString& OutError);

private:
	struct FRow
	{
		int32 Look = INDEX_NONE;
		EAcSpellProjectilePhase Phase = EAcSpellProjectilePhase::None;
		float Level = 0.0f;
	};

	TArray<FAcSpellProjectileLook> Looks;
	/** Keyed by Setup << 32 | emitter info. */
	TMap<uint64, FRow> Rows;
};
