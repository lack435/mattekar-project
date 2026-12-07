#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "Math/Color.h"

/** One Remastered spell aura look (#4742 S3; docs/spell-effects.md): the system played on whoever a family of spells
 *  lands on, in place of the retail emitters its scripts create. */
struct FAcSpellAuraLook
{
	FString Name;
	FString SystemPath;
	/** The look's sheen, an overlay material for the body it plays on (AcSpellAuraSheen); empty for none. */
	FString SheenPath;
};

/** What a script's emitters become: a look, at the spell's level (0..1, the speed threshold that picks the script)
 *  and in its colour's tint (linear, alpha 1), with its second colour where retail draws it in two (a ward's plates
 *  and its stars); Tint again where it has one. */
struct FAcSpellAuraClaim
{
	int32 Look = INDEX_NONE;
	float Level = 0.0f;
	FLinearColor Tint{FLinearColor::White};
	FLinearColor Tint2{FLinearColor::White};
	/** What retail's texture for it holds beside its colour, for a look that draws its like: the colour of what is
	 *  far off it in hue (red flecks in an acid ward's green; black for none), and how far the rest of it turns
	 *  (radians of hue, signed; 0 for a texture of one hue). */
	FLinearColor Accent{FLinearColor::Black};
	float HueDrift = 0.0f;
	/** Retail lays this one's colour over the picture instead of adding it as light (the dark panes of an Armor
	 *  ward): Tint is then a surface's colour, not a light's. */
	bool bLaidOver = false;

	bool IsClaimed() const { return Look != INDEX_NONE; }
};

/**
 * Resources/Effects/spell_auras_v1.json (written by `py -m tools.spell_effect_survey --family ... --row`): per look
 * its system, an optional sheen (kept by hand: the survey does not write it) and every PhysicsScript of its family,
 * each with a level and a tint. Claimed by the script that created an emitter (FAcNativeParticleEmitter::ScriptId,
 * protocol v166): the same emitter infos serve other effects.
 */
class FAcSpellAuraTable
{
public:
	/** False, with OutError and an empty table, when Json is not a spell aura table or names one script twice. */
	bool LoadFromString(const FString& Json, FString& OutError);

	/** What an emitter created by ScriptId becomes; unclaimed for 0 or a script no look names. */
	FAcSpellAuraClaim Classify(uint32 ScriptId) const;

	const FAcSpellAuraLook* GetLook(int32 Look) const;
	int32 GetLookCount() const { return Looks.Num(); }
	/** The look named Name, or INDEX_NONE. */
	int32 FindLook(const FString& Name) const;
	/** The look's scripts and what each becomes, in script order, for review tooling. */
	TArray<TPair<uint32, FAcSpellAuraClaim>> GetScripts(int32 Look) const;

	/** Resources/Effects/spell_auras_v1.json in the AcBridge plugin; empty if the plugin is not found. */
	static FString ShippedPath();

	/** The shipped table, read on first use; empty (every aura stays retail) when it is missing or malformed. */
	static const FAcSpellAuraTable& Shipped();

	/** Read the shipped table again (ac.SpellEffectsTableReload). False, with OutError, when it is missing or
	 *  malformed; the one in use is then kept. */
	static bool ReloadShipped(FString& OutError);

private:
	TArray<FAcSpellAuraLook> Looks;
	TMap<uint32, FAcSpellAuraClaim> Scripts;
};
