#pragma once

#include "Containers/UnrealString.h"
#include "UObject/ObjectMacros.h"
#include "AcUiInventoryTypes.generated.h"

/**
 * What UAcUiInventory hands to and accepts from mods (UiModelVersion 21+). These are published
 * (docs/ui-mods.md): enum values and struct fields are only ever added, and a mod must not have
 * to know internal inventory models or domains.
 */

/** Why an open world container closed (FAcUiContainerClosedEvent::Reason). */
UENUM(BlueprintType)
enum class EAcUiContainerCloseReason : uint8
{
	None,
	/** Closed explicitly by the player or a mod. */
	Closed,
	/** Closed because the character moved out of range or the container despawned. */
	OutOfRange,
	/** Closed by the server (e.g. a corpse rotted or a chest reset). */
	Server,
	/** Closed because another container was opened in its place. */
	Replaced,
	/** Closed because the character portaled, logged off, or changed worlds. */
	LeftWorld
};

/** What kind of mod inventory/container request finished (FAcUiItemActionResult::Kind). */
UENUM(BlueprintType)
enum class EAcUiItemActionKind : uint8
{
	None,
	OpenContainer,
	CloseContainer,
	TakeItem,
	MoveItem,
	SplitStack,
	MergeStacks,
	UseItem,
	UseItemOnTarget,
	DropItem,
	GiveItem
};

/** Terminal status for every accepted mod inventory/container request (FAcUiItemActionResult::Status). */
UENUM(BlueprintType)
enum class EAcUiItemActionStatus : uint8
{
	/** Completed and confirmed by the game. */
	Done,
	/** Refused by client checks, protection policy, or the server (see Reason and ServerError). */
	Refused,
	/** No confirmation arrived within the response timeout. */
	TimedOut,
	/** The container, item, or target vanished or closed, or the character portaled or left the world. */
	Gone,
	/** Preempted because the player acted first (e.g. opened another container) or the request was cancelled. */
	Interrupted
};

/** Currently open (or opening) external container in the world (corpse, chest, storage, hook). */
USTRUCT(BlueprintType)
struct FAcUiOpenContainer
{
	GENERATED_BODY()

	/** AC object id of the container (0 when none is open). */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Containers") int64 Iid = 0;
	/** Weenie class id (0 while still opening if unknown). */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Containers") int64 Wcid = 0;
	/** Display name (empty while still opening if unknown). Display only. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Containers") FString Name;
	/** AC item type mask. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Containers") int64 ItemType = 0;
	/** True while opening or waiting for late item descriptions; GetContainerContents returns false until false. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Containers") bool bLoading = false;
	/** True when this container is housing storage. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Containers") bool bHouseStorage = false;
	/** True when this container is a housing hook. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Containers") bool bHouseHook = false;
	/** Item slot capacity (-1 when unlimited, such as a corpse or housing storage). */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Containers") int32 ItemCapacity = 0;
	/** Sub-pack slot capacity (-1 when unlimited). */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Containers") int32 ContainerCapacity = 0;
	/** Direct children (items and packs directly inside the container root). 0 while bLoading is true. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Containers") int32 DirectCount = 0;
	/** Total entries including items inside sub-packs. 0 while bLoading is true. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Containers") int32 TotalCount = 0;
};

/** One item or sub-pack inside the currently open external container. */
USTRUCT(BlueprintType)
struct FAcUiContainerItem
{
	GENERATED_BODY()

	/** AC object id of this item or sub-pack. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Containers") int64 Iid = 0;
	/** Weenie class id. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Containers") int64 Wcid = 0;
	/** Display name. Display only. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Containers") FString Name;
	/** AC item type mask. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Containers") int64 ItemType = 0;
	/** Parent container id: the open container's Iid for direct children, or a sub-pack's Iid for nested items. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Containers") int64 ParentIid = 0;
	/** True when this entry is itself a pack/container inside the open container. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Containers") bool bContainer = false;
	/** Slot index within ParentIid (items and packs each start at 0). */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Containers") int32 Ordinal = 0;
	/** Nesting depth: 0 directly inside the container root, 1 inside a sub-pack, etc. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Containers") int32 Depth = 0;
	/** Stack count (1 for non-stackable items). */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Containers") int32 StackSize = 1;
	/** Maximum stack size (1 for non-stackable items). */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Containers") int32 MaxStackSize = 1;
	/** Uses or units remaining (e.g. kit uses, salvage units); MaxUses 0 when none. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Containers") int32 Uses = 0;
	/** Maximum uses or units; 0 for items without uses. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Containers") int32 MaxUses = 0;
	/** Item slot capacity when bContainer is true (0 otherwise). */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Containers") int32 ItemCapacity = 0;
	/** Sub-container slot capacity when bContainer is true (0 otherwise). */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Containers") int32 ContainerCapacity = 0;
};

/** Payload for UAcUiInventory::OnContainerClosed. */
USTRUCT(BlueprintType)
struct FAcUiContainerClosedEvent
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Containers") int64 ContainerIid = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Containers") EAcUiContainerCloseReason Reason = EAcUiContainerCloseReason::None;
};

/** Terminal completion record fired via UAcUiInventory::OnActionFinished. */
USTRUCT(BlueprintType)
struct FAcUiItemActionResult
{
	GENERATED_BODY()

	/** Matches the OutRequestId returned when the request was accepted. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Inventory") int64 RequestId = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Inventory") EAcUiItemActionKind Kind = EAcUiItemActionKind::None;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Inventory") EAcUiItemActionStatus Status = EAcUiItemActionStatus::Done;
	/** Container id (Open/Close) or item id (Take and item actions). */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Inventory") int64 ItemIid = 0;
	/** Destination pack id, target stack/object id, or recipient id (0 when unused). */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Inventory") int64 TargetIid = 0;
	/** Requested quantity (0 when whole item or not applicable). */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Inventory") int32 Quantity = 0;
	/** Raw AC WeenieError code when the server gave one; 0 otherwise. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Inventory") int32 ServerError = 0;
	/** Human-readable reason on refusal, timeout, gone, or interruption (display only; may be empty on Done). */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Inventory") FString Reason;
};
