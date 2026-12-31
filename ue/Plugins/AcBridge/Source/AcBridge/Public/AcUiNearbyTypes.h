#pragma once

#include "Containers/UnrealString.h"
#include "Math/Vector.h"
#include "UObject/ObjectMacros.h"
#include "AcUiNearbyTypes.generated.h"

/**
 * What UAcUiNearby hands to mods. These are published (docs/ui-mods.md): values and fields are only ever added, and a
 * mod must not have to know the internal models they are filled from.
 */

/** What kind of world object an entry in UAcUiNearby is. */
UENUM(BlueprintType)
enum class EAcUiNearbyKind : uint8
{
	/** Anything not listed below (a lever, an altar, a house hook, or a retail radar contact whose kind is not known). */
	Other,
	/** Another player character. A member of the player's fellowship has bFellow true. */
	Player,
	Corpse,
	Portal,
	Lifestone,
	Vendor,
	/** An attackable creature. */
	Monster,
	/** A non-attackable creature other than a vendor or player. */
	Npc,
	Door,
	Sign,
	/** A placed container in the world (a chest, vault, or urn), apart from corpses. */
	Container,
	/** A loose item on the ground that can be picked up. */
	Item
};

/** One named object the session knows near the character. */
USTRUCT(BlueprintType)
struct FAcUiNearbyObject
{
	GENERATED_BODY()

	/** This object's id, for UAcUiModel::Select, Examine and other actions. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Nearby") int64 Iid = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Nearby") FString Name;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Nearby") EAcUiNearbyKind Kind = EAcUiNearbyKind::Other;
	/** The object's class id (weenie class id): the same for every object of that kind on one server; 0 when unknown. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Nearby") int64 Wcid = 0;
	/** The game's item type mask; 0 when unknown. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Nearby") int64 ItemType = 0;
	/** Stack count; 1 for an object that does not stack or when unknown. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Nearby") int32 StackSize = 1;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Nearby") bool bAttackable = false;
	/** A creature owned by someone (a pet). */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Nearby") bool bPet = false;
	/** A member of the player's fellowship. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Nearby") bool bFellow = false;
	/** Distance from the character in AC meters as of the call (or when the event fired). */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Nearby") float Distance = 0.0f;
	/**
	 * Offset from the character in its own frame, in AC meters: +X right, +Y ahead, +Z up (same frame and unit as
	 * FAcUiRadarContact::Relative).
	 */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Nearby") FVector Relative = FVector::ZeroVector;
};
