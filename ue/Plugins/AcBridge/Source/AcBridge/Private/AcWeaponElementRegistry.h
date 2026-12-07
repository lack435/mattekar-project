#pragma once

#include "AcWeaponElement.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"

/** One Remastered weapon element as the registry names it. */
struct FAcWeaponElementEntry
{
	/** Lower case, as the table rows, Item Studio and the review tools name it ("fire", "lostlight"). */
	FString Name;
	/** The element's Niagara system (an object path). */
	FString SystemPath;
	/** The overlay material on the weapon's own meshes; empty for none. */
	FString OverlayPath;
	/** A second system presented beside the first on the same weapon, with the same parameters, activated and retired
	 *  with it (#3276): the layers that touch the world, when one system cannot hold them under the repository's
	 *  large-file limit. Empty for none. */
	FString WorldSystemPath;
	AcWeaponElement::EBladeExtent Extent = AcWeaponElement::EBladeExtent::Hooks;
	/** Drawn on a crystal weapon's crystal alone (AcWeaponElement::FollowCrystal). */
	bool bDrawnOnCrystal = false;
	/** The system draws the weapon's light, so its retail lights go dark while it presents. */
	bool bReplacesWeaponLights = false;
	/** How see-through the weapon draws at least while the effect presents, on AC's scale (0 opaque). */
	float WeaponTranslucency = 0.0f;
};

/**
 * The Remastered weapon elements (#3570): the shipped Resources/Effects/weapon_element_systems_v1.json, which names
 * each element, its system and overlay, and how it is placed. EAcWeaponElement is an index into it, 1 for its first
 * entry, so a new element is an entry there and its assets, with no code change. The weapon element table
 * (FAcWeaponElementTable) names its rows' elements against it.
 */
class FAcWeaponElementRegistry
{
public:
	/** False, with OutError and an empty registry, when Json is not a weapon element registry. */
	bool LoadFromString(const FString& Json, FString& OutError);

	/** The element Name names (any case); None for one it does not have. */
	EAcWeaponElement Find(const FString& Name) const;

	/** Element's entry; null for None or an element it does not have. */
	const FAcWeaponElementEntry* Get(EAcWeaponElement Element) const;

	/** One more than the elements it has: the bound of an array indexed by EAcWeaponElement, None included. */
	int32 GetIndexCount() const { return Entries.Num() + 1; }

	/** The elements' names, in order. */
	TArray<FString> GetNames() const;

	/** Resources/Effects/weapon_element_systems_v1.json in the AcBridge plugin; empty if the plugin is not found. */
	static FString ShippedPath();

	/** The shipped registry, read on first use; empty (every weapon keeps its retail effect) when it is missing or
	 *  malformed. */
	static const FAcWeaponElementRegistry& Shipped();

	/** Read the shipped registry into OutRegistry; false, with OutError, when it is missing or malformed. */
	static bool LoadShipped(FAcWeaponElementRegistry& OutRegistry, FString& OutError);

	/** Put Registry in use as the shipped one, returning the one it replaces (FAcWeaponElementTable::ReloadShipped). */
	static FAcWeaponElementRegistry ReplaceShipped(FAcWeaponElementRegistry&& Registry);

private:
	/** Entries[0] is element 1. */
	TArray<FAcWeaponElementEntry> Entries;
};
