#pragma once

#include "AcWeaponElement.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "Math/Color.h"

/** What a retail emitter on a Setup becomes: the element effect that draws it instead, how strongly, and in what
 *  colour. */
struct FAcWeaponElementClaim
{
	EAcWeaponElement Element = EAcWeaponElement::None;
	/** User.Strength, 0..1: 1 for the full effect, less where the element's glow card is the weapon's whole retail
	 *  effect (retail's minor Atlan and Isparian weapons). */
	float Strength = 0.0f;
	/** User.Tint: the colour the claiming emitter's row names (linear, alpha 1), or transparent where it names none
	 *  and the system keeps its own (#3366). */
	FLinearColor Tint = FLinearColor::Transparent;
};

/**
 * Which retail emitters the Remastered weapon element effects take over (#3248): the shipped
 * Resources/Effects/weapon_elements_v1.json, surveyed offline by tools/weapon_element_survey.py, which applies the same
 * rule. Each named emitter belongs to one element in a role. A core emitter claims its weapon on its own, at full
 * strength. A glow (the element's steady retail card) is claimed at full strength beside a core emitter of its element,
 * at its own strength when everything its Setup runs belongs to that element, and not at all beside another effect (a
 * crystal orb's gem, a sparkler). A companion is claimed beside its element's core at full strength, or beside a glow
 * that carries its Setup at that glow's strength (an elemental bow's motes); elsewhere (a creature, a lantern) it stays
 * retail. An excluded Setup runs an element's emitters but is not a weapon, and keeps every one of them retail. A
 * claimed Setup gives every emitter it runs to one element at full strength, whatever the emitter rows say: a family
 * that shares another element's emitters (the Frozen Weeping weapons run nether's 0x32000781) but draws as one
 * effect (#3297). An emitter row may name a colour ("tint": "#RRGGBB", sRGB), which the claims it makes carry: one
 * system draws the Quiddity, Chimeric Quiddity and Assault weapons each in its set's colour (#3366).
 */
class FAcWeaponElementTable
{
public:
	/** False, with OutError and an empty table, when Json is not a weapon element table. */
	bool LoadFromString(const FString& Json, FString& OutError);

	/** Resources/Effects/weapon_elements_v1.json in the AcBridge plugin; empty if the plugin is not found. */
	static FString ShippedPath();

	/** The shipped table, read on first use; empty (every emitter stays retail) when it is missing or malformed. */
	static const FAcWeaponElementTable& Shipped();

	/** Read the shipped element registry (FAcWeaponElementRegistry) and table again (ac.WeaponElementTableReload,
	 *  #3571). False, with OutError, when either is missing or malformed; both in use are then kept. */
	static bool ReloadShipped(FString& OutError);

	/** What EmitterInfoId on SetupId becomes, given SetupEmitters: every emitter the Setup runs (its DefaultScript's). A
	 *  glow needs EmitterInfoId among them to stand alone, so a Setup whose emitters are unknown never claims one. */
	FAcWeaponElementClaim Classify(uint32 EmitterInfoId, uint32 SetupId, TConstArrayView<uint32> SetupEmitters) const;

private:
	enum class ERole : uint8
	{
		Core,
		Companion,
		Glow,
	};

	struct FRow
	{
		EAcWeaponElement Element = EAcWeaponElement::None;
		ERole Role = ERole::Core;
		float Strength = 1.0f;
		FLinearColor Tint = FLinearColor::Transparent;
	};

	/** A Setup drawn as one element whatever its emitters' rows say, in the colour its row names (transparent for
	 *  none): a Sword of Lost Light's bane. */
	struct FClaimedSetup
	{
		EAcWeaponElement Element = EAcWeaponElement::None;
		FLinearColor Tint = FLinearColor::Transparent;
	};

	TMap<uint32, FRow> Emitters;
	TSet<uint32> ExcludedSetups;
	TMap<uint32, FClaimedSetup> ClaimedSetups;
};
