#pragma once

#include "AcCore/AcInventoryEvents.h"

#include <optional>

namespace AcCore
{
	class FShadowState;
	class FSalvagePanel;

	enum class EInventoryIntent : uint8_t
	{
		Use,
		UseOnTarget,
		PickUp,
		Stow,
		Move,
		Wield,
		WieldSlot,
		Drop,
		Give,
		Merge,
		SplitToContainer,
		CloseContainer,
		UseEndowment,
		PlaceOnHook,
		MergeFromGround
	};

	enum class EInventoryPresentation : uint8_t
	{
		Default,
		OriginalViewToolbarUse,
		OriginalViewExternalClose,
		DecalUseItem
	};

	struct FInventoryIntent
	{
		EInventoryIntent Kind = EInventoryIntent::Use;
		uint32_t ItemId = 0;
		uint32_t TargetId = 0;
		uint32_t DestinationId = 0;
		uint32_t Slot = 0;
		uint32_t Quantity = 0;
		uint32_t EndowmentSpellId = 0;
		// The side pack the inventory window has open, which a pick-up tries first (CPlayerSystem::PlaceInBackpack);
		// 0, or the player, for the main pack (Main Pack Preferred, player option 41, clears it).
		uint32_t OpenPackId = 0;
		EInventoryPresentation Presentation = EInventoryPresentation::Default;
	};

	struct FWieldedSpellEndowment
	{
		uint32_t ItemId = 0;
		uint32_t SpellId = 0;
	};

	// A container outside the pack that a use will not open: the use is sent, and the player told it is locked.
	AC_CORE_API bool IsLockedContainer(const FShadowState& State, uint32_t ItemId);
	AC_CORE_API FWieldedSpellEndowment FindWieldedSpellEndowment(const FShadowState& State);

	enum class EInventoryRefusal : uint8_t
	{
		None,
		MissingObject,
		InvalidItem,
		InvalidDestination,
		ContainerFull,
		InvalidQuantity,
		RequiresTarget,
		InvalidTarget,
		Unsupported,
		HookIncompatible,
		DoorNotOperable,
		OffHandBlockedByReadyWeapon,
		ClothingOverlap,
		JewellerySlotsOccupied,
		AmmoIncompatibleWithLauncher,
		UsingOwnTradeOffer,
		PartnerTradeOfferNotUseable,
		PlacingOwnTradeOffer,
		PlacingPartnerTradeOffer,
		// Neither the object nor a target of it can be used.
		NotUseable,
		MustWield,
		DroppingOwnTradeOffer
	};

	enum class EInventoryLocalAction : uint8_t
	{
		None,
		OpenSalvage,
		BeginChess,
		NoOp
	};

	struct FInventoryDecision
	{
		EInventoryRefusal Refusal = EInventoryRefusal::None;
		EInventoryActionType Type = EInventoryActionType::None;
		FInventoryActionPayload Payload;
		EInventoryLocalAction LocalAction = EInventoryLocalAction::None;
		uint32_t BlockingItemId = 0;
		bool bChooseWieldSlotAfterStow = false;
		bool bAnnounceWieldStow = false;
		// The wield that follows this stow goes to the off hand, not the place an ordinary wield would choose.
		bool bWieldOffHandAfterStow = false;
	};

	AC_CORE_API uint32_t FindEquippedWeaponBlockingOffHand(const FShadowState& State);
	AC_CORE_API uint32_t FindStackForAutoMerge(const FShadowState& State, uint32_t ItemId,
		uint32_t ContainerId, uint32_t Quantity, const FSalvagePanel* Salvage = nullptr);
	// Retail's ItemHolder::AttemptMerge: a merge moves no more than the target stack has room for, so a whole
	// stack dropped on a partial one fills it and the rest stays. Quantity unchanged for an unknown or full target.
	AC_CORE_API uint32_t FitMergeQuantity(const FShadowState& State, uint32_t TargetId, uint32_t Quantity);

	// No free item slot directly on the player; the side packs do not count.
	AC_CORE_API bool IsMainPackFull(const FShadowState& State);

	// Retail's target-cursor question (ItemHolder::TargetCompatibleWithObject asked quietly) for a source
	// already in target mode over Target; nullopt when either object is unknown, as the retail check
	// cannot be asked then.
	AC_CORE_API std::optional<bool> IsUseTargetCompatible(const FShadowState& State, uint32_t SourceId,
		uint32_t TargetId, const FSalvagePanel* Salvage = nullptr);

	// #9506: whether a gamepad offers Target, the player or something in the world, for a source in target mode: what the
	// check above takes, less what only fits by its type. A healing kit is for players, a key or a lockpick for doors and
	// chests; the server refuses the rest.
	AC_CORE_API bool IsAimTarget(const FShadowState& State, uint32_t SourceId, uint32_t TargetId,
		const FSalvagePanel* Salvage = nullptr);

	// #9506: whether a gamepad offers Target as someone to give an item to: another player, a vendor or townsfolk. The
	// game itself lets any creature be offered an item, and says why one won't have it.
	AC_CORE_API bool IsGiveTarget(const FShadowState& State, uint32_t TargetId);

	// #10470: whether Target can be offered an item at all: a creature or person other than the player, never an item.
	AC_CORE_API bool CanBeOfferedItems(const FShadowState& State, uint32_t TargetId);

	// Select a retail wire request using the latest server-confirmed model.
	AC_CORE_API FInventoryDecision PlanInventoryAction(const FShadowState& State,
		const FInventoryIntent& Intent, uint32_t ExternalContainerId,
		const FSalvagePanel* Salvage = nullptr);
}
