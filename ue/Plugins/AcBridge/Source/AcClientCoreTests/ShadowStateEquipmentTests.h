#pragma once

// Inventory placement, equipment and wield-slot scenarios for shadow_state_test.cpp.

#include "AcCore/AcInventoryGameplay.h"
#include "AcCore/AcShadowState.h"

#include <cassert>
#include <cstdint>
#include <initializer_list>
#include <variant>
#include <vector>

namespace AcCore::Tests
{
	inline void AppendWords(std::vector<uint8_t>& Bytes, std::initializer_list<uint32_t> Words)
	{
		for (const uint32_t Word : Words)
		{
			for (uint32_t Shift = 0; Shift < 32; Shift += 8)
			{
				Bytes.push_back(static_cast<uint8_t>(Word >> Shift));
			}
		}
	}

	inline void TestInventoryPlacementDecisions()
	{
		constexpr uint32_t Player = 0x50001234;
		constexpr uint32_t Pack = 0x80001000;
		constexpr uint32_t Item = 0x80002000;
		constexpr uint32_t Creature = 0x80003000;
		constexpr uint32_t GroundItem = 0x80004000;
		constexpr uint32_t LinkedDoor = 0x80005000;
		constexpr uint32_t OrdinaryDoor = 0x80006000;
		constexpr uint32_t WeaponSlot = 1u << 20;
		FShadowState State;
		FInboundMessage Message;
		const auto Apply = [&](std::initializer_list<uint32_t> Words)
		{
			std::vector<uint8_t> Bytes;
			AppendWords(Bytes, Words);
			assert(State.Consume(Bytes.data(), Bytes.size(), Message) == EInboundDecode::Decoded);
		};

		Apply({0xF7B0, Player, 1, 0x13, 0, 1, 0, Player, 0, 0, 0, 0, 0});
		assert(PlanInventoryAction(State, {EInventoryIntent::Use, Player}, 0).Refusal == EInventoryRefusal::MissingObject);
		// CreateObject with empty appearance and physics. The player has one item
		// slot, one pack slot and useability 1.
		Apply({0xF745, Player, 0x11, 0, 0, 0, 0, 0, 0, 0, 0x16, 0, 0, 0x10, 8, 0x00010101, 0});
		Apply({0xF745, Pack, 0x11, 0, 0, 0, 0, 0, 0, 0, 2, 0, 0, 0x200, 1, 0x01});
		Apply({0xF745, Item, 0x11, 0, 0, 0, 0, 0, 0, 0, 1u << 16, 0, 0, 1, 0, WeaponSlot});
		Apply({0xF745, Creature, 0x11, 0, 0, 0, 0, 0, 0, 0, 0x10, 0, 0, 0x10, 0x14, 1});
		Apply({0xF745, LinkedDoor, 0x11, 0, 0, 0, 0, 0, 0, 0, 0x10, 0, 0, 0, 0x1004, 1});
		Apply({0xF745, OrdinaryDoor, 0x11, 0, 0, 0, 0, 0, 0, 0, 0x10, 0, 0, 0, 0x1004, 0x20});
		Apply({0xF7B0, Player, 2, 0x22, Pack, Player, 0, 1});

		const FInventoryDecision SelfUse = PlanInventoryAction(State, {EInventoryIntent::Use, Player}, 0);
		assert(SelfUse.Refusal == EInventoryRefusal::None && SelfUse.LocalAction == EInventoryLocalAction::NoOp);
		assert(SelfUse.Type == EInventoryActionType::None);
		assert(PlanInventoryAction(State, {EInventoryIntent::UseOnTarget, Player, Creature}, 0).Refusal ==
			EInventoryRefusal::InvalidItem);
		assert(PlanInventoryAction(State, {EInventoryIntent::Use, Creature}, 0).Refusal == EInventoryRefusal::InvalidItem);
		const FInventoryDecision LinkedUse = PlanInventoryAction(State, {EInventoryIntent::Use, LinkedDoor}, 0);
		assert(LinkedUse.Refusal == EInventoryRefusal::DoorNotOperable && LinkedUse.Type == EInventoryActionType::None);
		const FInventoryDecision OrdinaryUse = PlanInventoryAction(State, {EInventoryIntent::Use, OrdinaryDoor}, 0);
		assert(OrdinaryUse.Refusal == EInventoryRefusal::None && OrdinaryUse.Type == EInventoryActionType::Use);

		const FInventoryDecision PickUp = PlanInventoryAction(State, {EInventoryIntent::Use, Item}, 0);
		assert(PickUp.Type == EInventoryActionType::PutInContainer);
		assert(std::get<FPutInContainer>(PickUp.Payload).ContainerId == Player);
		assert(State.GetItems().find(Item) == State.GetItems().end() || State.GetItems().at(Item).ParentId == 0);
		// A pick-up goes to the side pack the inventory window has open (unless Main Pack Preferred cleared it).
		FInventoryIntent IntoOpenPack{EInventoryIntent::Use, Item};
		IntoOpenPack.OpenPackId = Pack;
		assert(std::get<FPutInContainer>(PlanInventoryAction(State, IntoOpenPack, 0).Payload).ContainerId == Pack);
		IntoOpenPack.Kind = EInventoryIntent::PickUp;
		assert(std::get<FPutInContainer>(PlanInventoryAction(State, IntoOpenPack, 0).Payload).ContainerId == Pack);
		IntoOpenPack.OpenPackId = Creature;
		assert(std::get<FPutInContainer>(PlanInventoryAction(State, IntoOpenPack, 0).Payload).ContainerId == Player);
		assert(PlanInventoryAction(State, {EInventoryIntent::PickUp, Creature}, 0).Refusal == EInventoryRefusal::InvalidItem);
		assert(PlanInventoryAction(State, {EInventoryIntent::Drop, Item, 0, 0, 0, 1}, 0).Refusal == EInventoryRefusal::InvalidItem);

		Apply({0xF7B0, Player, 3, 0x22, Item, Player, 0, 0});
		IntoOpenPack.OpenPackId = Pack;
		const FInventoryDecision AlreadyInBackpack = PlanInventoryAction(State, IntoOpenPack, 0);
		assert(AlreadyInBackpack.Refusal == EInventoryRefusal::None);
		assert(AlreadyInBackpack.LocalAction == EInventoryLocalAction::NoOp);
		assert(AlreadyInBackpack.Type == EInventoryActionType::None);
		const FInventoryDecision Move = PlanInventoryAction(State, {EInventoryIntent::Move, Item, 0, Pack}, 0);
		assert(Move.Type == EInventoryActionType::PutInContainer && std::get<FPutInContainer>(Move.Payload).ContainerId == Pack);
		Apply({0xF7B0, Player, 4, 0x22, Item, Pack, 0, 0});
		const FInventoryDecision AlreadyInOpenPack = PlanInventoryAction(State, IntoOpenPack, 0);
		assert(AlreadyInOpenPack.Refusal == EInventoryRefusal::None);
		assert(AlreadyInOpenPack.Type == EInventoryActionType::None &&
			AlreadyInOpenPack.LocalAction == EInventoryLocalAction::NoOp);
		assert(State.GetItems().at(Item).ParentId == Pack);
		const FInventoryDecision ExplicitReturn = PlanInventoryAction(State, {EInventoryIntent::Move, Item, 0, Player}, 0);
		assert(ExplicitReturn.Type == EInventoryActionType::PutInContainer &&
			std::get<FPutInContainer>(ExplicitReturn.Payload).ContainerId == Player);
		Apply({0xF7B0, Player, 5, 0x22, Item, Player, 0, 0});
		// A new container description supplies the parent with no inventory slot metadata.
		Apply({0x24, Pack});
		Apply({0xF745, Pack, 0x11, 0, 0, 0, 0, 0, 0, 0, 2u | (1u << 14), 0, 0, 0x200, 1,
			(Player << 8) | 1u, Player >> 24});
		assert(!State.GetItems().at(Pack).IsPackSlot.has_value());
		Apply({0xF745, GroundItem, 0x11, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0});
		const FInventoryDecision SidePack = PlanInventoryAction(State, {EInventoryIntent::PickUp, GroundItem}, 0);
		assert(SidePack.Type == EInventoryActionType::PutInContainer &&
			std::get<FPutInContainer>(SidePack.Payload).ContainerId == Pack);
		assert(PlanInventoryAction(State, {EInventoryIntent::Move, Pack, 0, Pack}, 0).Type == EInventoryActionType::None);
		assert(PlanInventoryAction(State, {EInventoryIntent::Wield, Item, 0, 0, 1}, 0).Type == EInventoryActionType::None);
		const FInventoryDecision Wield = PlanInventoryAction(State, {EInventoryIntent::Wield, Item}, 0);
		assert(Wield.Type == EInventoryActionType::GetAndWield && std::get<FWieldItem>(Wield.Payload).LocationMask == WeaponSlot);
		std::vector<uint8_t> Stack;
		AppendWords(Stack, {0x197});
		Stack.push_back(1);
		AppendWords(Stack, {Item, 20, 20});
		assert(State.Consume(Stack.data(), Stack.size(), Message) == EInboundDecode::Decoded);
		const FInventoryDecision Partial =
			PlanInventoryAction(State, {EInventoryIntent::WieldSlot, Item, 0, 0, WeaponSlot, 7}, 0);
		assert(Partial.Type == EInventoryActionType::SplitToWield);
		const FSplitToWield& Split = std::get<FSplitToWield>(Partial.Payload);
		assert(Split.Wield.ItemId == Item && Split.Wield.LocationMask == WeaponSlot && Split.Amount == 7);
		const FInventoryDecision UseToWield =
			PlanInventoryAction(State, {EInventoryIntent::Use, Item, 0, 0, 0, 7}, 0);
		assert(UseToWield.Type == EInventoryActionType::SplitToWield);
		const FSplitToWield& UseSplit = std::get<FSplitToWield>(UseToWield.Payload);
		assert(UseSplit.Wield.ItemId == Item && UseSplit.Wield.LocationMask == WeaponSlot && UseSplit.Amount == 7);
		assert(PlanInventoryAction(State, {EInventoryIntent::Wield, Item, 0, 0, 0, 20}, 0).Type ==
			EInventoryActionType::GetAndWield);
		assert(PlanInventoryAction(State, {EInventoryIntent::Wield, Item, 0, 0, 0, 21}, 0).Refusal ==
			EInventoryRefusal::InvalidQuantity);
		Apply({0xF7B0, Player, 4, 0x23, Item, WeaponSlot});
		assert(PlanInventoryAction(State, {EInventoryIntent::Use, Item, 0, 0, 0, 7}, 0).Type ==
			EInventoryActionType::PutInContainer);
		const FInventoryDecision Stow = PlanInventoryAction(State, {EInventoryIntent::PickUp, Item}, 0);
		assert(Stow.Refusal == EInventoryRefusal::None && Stow.Type == EInventoryActionType::PutInContainer);
		const FPutInContainer& Put = std::get<FPutInContainer>(Stow.Payload);
		assert(Put.ItemId == Item && Put.ContainerId == Player && Put.Slot == 0);
		Stack.clear();
		AppendWords(Stack, {0x197});
		Stack.push_back(2);
		AppendWords(Stack, {Item, 2, 27});
		assert(State.Consume(Stack.data(), Stack.size(), Message) == EInboundDecode::Decoded);
		assert(State.GetItems().at(Item).StackSize == 2u && State.GetObjects().at(Item).Description.Weenie.Value == 27u);
		Apply({0x24, Item});
		assert(State.GetItems().at(Item).ParentId == 0);

		// A focus has no storage and occupies a side pack slot, even though the player is its direct parent.
		constexpr uint32_t Focus = 0x80007000;
		Apply({0xF745, Focus, 0x11, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x200, 0});
		Apply({0xF7B0, Player, 5, 0x22, Focus, Player, 0, 1});
		const FInventoryDecision FocusPickup = PlanInventoryAction(State, {EInventoryIntent::PickUp, Focus}, 0);
		assert(FocusPickup.Refusal == EInventoryRefusal::InvalidItem);
		assert(FocusPickup.LocalAction == EInventoryLocalAction::None);
	}

	inline void TestPickUpOwnedStack()
	{
		constexpr uint32_t Player = 0x50001234;
		constexpr uint32_t Pack = 0x80001000;
		constexpr uint32_t MainStack = 0x80001001;
		constexpr uint32_t Fragment = 0x80001002;
		FShadowState State;
		FInboundMessage Message{};
		const auto Apply = [&](std::initializer_list<uint32_t> Words)
		{
			std::vector<uint8_t> Bytes;
			AppendWords(Bytes, Words);
			assert(State.Consume(Bytes.data(), Bytes.size(), Message) == EInboundDecode::Decoded);
		};
		Apply({0xF7B0, Player, 1, 0x13, 0, 1, 0, Player, 0, 0, 0, 0, 0});
		Apply({0xF745, Player, 0x11, 0, 0, 0, 0, 0, 0, 0, 6, 0, 0, 0x10, 8, 0x0101});
		Apply({0xF745, Pack, 0x11, 0, 0, 0, 0, 0, 0, 0, 2, 0, 0, 0x200, 1, 0x01});
		constexpr uint32_t StackFields = (1u << 12) | (1u << 13);
		constexpr uint32_t WcidAndIcon = 300; // The packed weenie class followed by an empty icon id.
		Apply({0xF745, MainStack, 0x11, 0, 0, 0, 0, 0, 0, 0, StackFields, 0, WcidAndIcon, 1, 0, 212u | (250u << 16)});
		Apply({0xF745, Fragment, 0x11, 0, 0, 0, 0, 0, 0, 0, StackFields, 0, WcidAndIcon, 1, 0, 38u | (250u << 16)});
		Apply({0xF7B0, Player, 2, 0x22, Pack, Player, 0, 1});
		Apply({0xF7B0, Player, 3, 0x22, MainStack, Player, 0, 0});
		for (const EInventoryIntent Kind : {EInventoryIntent::Use, EInventoryIntent::PickUp})
		{
			const FInventoryDecision GroundMerge = PlanInventoryAction(State, {Kind, Fragment}, 0);
			assert(GroundMerge.Refusal == EInventoryRefusal::None && GroundMerge.Type == EInventoryActionType::MergeStacks);
			const FStackMerge& GroundStacks = std::get<FStackMerge>(GroundMerge.Payload);
			assert(GroundStacks.SourceId == Fragment && GroundStacks.DestinationId == MainStack && GroundStacks.Amount == 38);
		}
		FInventoryIntent GroundDrop{EInventoryIntent::MergeFromGround, Fragment, MainStack, 0, 0, 7};
		const FInventoryDecision GroundDropDecision = PlanInventoryAction(State, GroundDrop, 0);
		assert(GroundDropDecision.Type == EInventoryActionType::MergeStacks);
		const FStackMerge& GroundDropMerge = std::get<FStackMerge>(GroundDropDecision.Payload);
		assert(GroundDropMerge.SourceId == Fragment && GroundDropMerge.DestinationId == MainStack && GroundDropMerge.Amount == 7);
		GroundDrop.Quantity = 39;
		assert(PlanInventoryAction(State, GroundDrop, 0).Refusal == EInventoryRefusal::InvalidQuantity);
		// A Decal merge of more than the 212-of-250 stack holds sends only its 38 free places, as retail does.
		assert(FitMergeQuantity(State, MainStack, 39) == 38 && FitMergeQuantity(State, MainStack, 7) == 7);
		assert(FitMergeQuantity(State, 0x80001999, 39) == 39);
		GroundDrop.Quantity = FitMergeQuantity(State, MainStack, GroundDrop.Quantity);
		assert(PlanInventoryAction(State, GroundDrop, 0).Refusal == EInventoryRefusal::None);
		GroundDrop.Quantity = 7;
		Apply({0xF7B0, Player, 4, 0x22, Fragment, Pack, 0, 0});
		assert(PlanInventoryAction(State, GroundDrop, 0).Refusal == EInventoryRefusal::InvalidTarget);
		FInventoryIntent PickUp{EInventoryIntent::PickUp, Fragment};
		PickUp.OpenPackId = Pack;
		const FInventoryDecision Merge = PlanInventoryAction(State, PickUp, 0);
		assert(Merge.Type == EInventoryActionType::MergeStacks);
		const FStackMerge& Stacks = std::get<FStackMerge>(Merge.Payload);
		assert(Stacks.SourceId == Fragment && Stacks.DestinationId == MainStack && Stacks.Amount == 38);
		assert(State.GetItems().at(Fragment).ParentId == Pack);

		Apply({0xF7B0, Player, 5, 0x22, Fragment, Player, 1, 0});
		const FInventoryDecision CarriedMerge = PlanInventoryAction(State, PickUp, 0);
		assert(CarriedMerge.Refusal == EInventoryRefusal::None && CarriedMerge.Type == EInventoryActionType::MergeStacks);
		const FStackMerge& CarriedStacks = std::get<FStackMerge>(CarriedMerge.Payload);
		assert(CarriedStacks.SourceId == Fragment && CarriedStacks.DestinationId == MainStack && CarriedStacks.Amount == 38);

		Apply({0x24, MainStack});
		const FInventoryDecision AlreadyInBackpack = PlanInventoryAction(State, PickUp, 0);
		assert(AlreadyInBackpack.Refusal == EInventoryRefusal::None);
		assert(AlreadyInBackpack.Type == EInventoryActionType::None && AlreadyInBackpack.LocalAction == EInventoryLocalAction::NoOp);

		Apply({0xF7B0, Player, 6, 0x22, Fragment, Pack, 0, 0});
		const FInventoryDecision Move = PlanInventoryAction(State, PickUp, 0);
		assert(Move.Type == EInventoryActionType::PutInContainer);
		assert(std::get<FPutInContainer>(Move.Payload).ContainerId == Player);

		constexpr uint32_t Single = 0x80001003;
		Apply({0xF745, Single, 0x11, 0, 0, 0, 0, 0, 0, 0, 0, 0, 365, 1, 0});
		Apply({0xF7B0, Player, 7, 0x22, MainStack, Player, 0, 0});
		Apply({0xF7B0, Player, 8, 0x22, Single, Player, 1, 0});
		FInventoryIntent PickUpSingle{EInventoryIntent::PickUp, Single};
		PickUpSingle.OpenPackId = Pack;
		const FInventoryDecision MoveFirst = PlanInventoryAction(State, PickUpSingle, 0);
		assert(MoveFirst.Type == EInventoryActionType::PutInContainer);
		const FPutInContainer& FirstSlot = std::get<FPutInContainer>(MoveFirst.Payload);
		assert(FirstSlot.ItemId == Single && FirstSlot.ContainerId == Player && FirstSlot.Slot == 0);
		Apply({0xF7B0, Player, 9, 0x22, Single, Player, 0, 0});
		assert(PlanInventoryAction(State, PickUpSingle, 0).LocalAction == EInventoryLocalAction::NoOp);
		Apply({0xF7B0, Player, 10, 0x22, Single, Pack, 1, 0});
		assert(PlanInventoryAction(State, PickUpSingle, 0).LocalAction == EInventoryLocalAction::NoOp);

		constexpr uint32_t OtherPack = 0x80001004;
		Apply({0xF745, OtherPack, 0x11, 0, 0, 0, 0, 0, 0, 0, 2, 0, 0, 0x200, 1, 0x01});
		Apply({0xF7B0, Player, 11, 0x22, OtherPack, Player, 1, 1});
		Apply({0x24, Fragment});
		Apply({0xF7B0, Player, 12, 0x22, MainStack, Pack, 0, 0});
		for (const EInventoryIntent Kind : {EInventoryIntent::Use, EInventoryIntent::PickUp})
		{
			FInventoryIntent GroundPickup{Kind, Fragment};
			GroundPickup.OpenPackId = OtherPack;
			const FInventoryDecision IntoOtherStack = PlanInventoryAction(State, GroundPickup, 0);
			assert(IntoOtherStack.Type == EInventoryActionType::MergeStacks);
			const FStackMerge& IntoOtherPack = std::get<FStackMerge>(IntoOtherStack.Payload);
			assert(IntoOtherPack.SourceId == Fragment && IntoOtherPack.DestinationId == MainStack && IntoOtherPack.Amount == 38);
		}

		constexpr uint32_t OpenPackStack = 0x80001005;
		Apply({0xF745, OpenPackStack, 0x11, 0, 0, 0, 0, 0, 0, 0, StackFields, 0, WcidAndIcon, 1, 0, 3u | (250u << 16)});
		Apply({0xF7B0, Player, 13, 0x22, OpenPackStack, OtherPack, 0, 0});
		for (const EInventoryIntent Kind : {EInventoryIntent::Use, EInventoryIntent::PickUp})
		{
			FInventoryIntent GroundPickup{Kind, Fragment};
			GroundPickup.OpenPackId = OtherPack;
			const FInventoryDecision Decision = PlanInventoryAction(State, GroundPickup, 0);
			assert(Decision.Type == EInventoryActionType::MergeStacks);
			const FStackMerge& PreferredStack = std::get<FStackMerge>(Decision.Payload);
			assert(PreferredStack.SourceId == Fragment && PreferredStack.DestinationId == MainStack && PreferredStack.Amount == 38);
		}
		Apply({0xF7B0, Player, 14, 0x22, MainStack, Player, 0, 0});
		FInventoryIntent GroundPickup{EInventoryIntent::Use, Fragment};
		GroundPickup.OpenPackId = OtherPack;
		const FInventoryDecision IntoMainStack = PlanInventoryAction(State, GroundPickup, 0);
		assert(IntoMainStack.Type == EInventoryActionType::MergeStacks);
		assert(std::get<FStackMerge>(IntoMainStack.Payload).DestinationId == MainStack);
	}

	inline void TestExternalStackPlacement()
	{
		constexpr uint32_t Player = 0x50001234;
		constexpr uint32_t Root = 0x80001100;
		constexpr uint32_t Pack = 0x80001101;
		constexpr uint32_t Source = 0x80001102;
		constexpr uint32_t MainStack = 0x80001103;
		constexpr uint32_t SideStack = 0x80001104;
		FShadowState State;
		FInboundMessage Message{};
		const auto Apply = [&](std::initializer_list<uint32_t> Words)
		{
			std::vector<uint8_t> Bytes;
			AppendWords(Bytes, Words);
			assert(State.Consume(Bytes.data(), Bytes.size(), Message) == EInboundDecode::Decoded);
		};
		Apply({0xF7B0, Player, 1, 0x13, 0, 1, 0, Player, 0, 0, 0, 0, 0});
		Apply({0xF745, Player, 0x11, 0, 0, 0, 0, 0, 0, 0, 6, 0, 0, 0x10, 8, 0x0104});
		for (uint32_t Container : {Root, Pack})
		{
			Apply({0xF745, Container, 0x11, 0, 0, 0, 0, 0, 0, 0, 2, 0, 0, 0x200, 1, 4});
		}
		constexpr uint32_t StackFields = (1u << 12) | (1u << 13);
		for (uint32_t Stack : {Source, MainStack, SideStack})
		{
			Apply({0xF745, Stack, 0x11, 0, 0, 0, 0, 0, 0, 0, StackFields, 0, 273, 1, 0,
				5000u | (25000u << 16)});
		}
		Apply({0xF7B0, Player, 2, 0x22, Pack, Player, 0, 1});
		Apply({0xF7B0, Player, 3, 0x22, MainStack, Player, 0, 0});
		Apply({0xF7B0, Player, 4, 0x22, SideStack, Pack, 0, 0});
		Apply({0xF7B0, Player, 5, 0x196, Root, 1, Source, 0});
		FInventoryIntent Partial{EInventoryIntent::SplitToContainer, Source, 0, Player, 1, 7};
		const FInventoryDecision Merge = PlanInventoryAction(State, Partial, Root);
		assert(Merge.Type == EInventoryActionType::MergeStacks);
		const FStackMerge& Stacks = std::get<FStackMerge>(Merge.Payload);
		assert(Stacks.SourceId == Source && Stacks.DestinationId == MainStack && Stacks.Amount == 7);
		assert(State.GetItems().at(Source).ParentId == Root);
		assert(State.GetItems().at(MainStack).StackSize.value_or(5000) == 5000);
		const FInventoryDecision Whole = PlanInventoryAction(State, {EInventoryIntent::Move, Source, 0, Player}, Root);
		assert(Whole.Type == EInventoryActionType::MergeStacks && std::get<FStackMerge>(Whole.Payload).Amount == 5000);
		const FInventoryDecision Pickup = PlanInventoryAction(State, {EInventoryIntent::PickUp, Source}, Root);
		assert(Pickup.Type == EInventoryActionType::MergeStacks && std::get<FStackMerge>(Pickup.Payload).Amount == 5000);
		const FInventoryDecision Use = PlanInventoryAction(State, {EInventoryIntent::Use, Source, 0, 0, 0, 7}, Root);
		assert(Use.Type == EInventoryActionType::MergeStacks && std::get<FStackMerge>(Use.Payload).Amount == 5000);
		FInventoryIntent UseIntoPack{EInventoryIntent::Use, Source};
		UseIntoPack.OpenPackId = Pack;
		assert(std::get<FStackMerge>(PlanInventoryAction(State, UseIntoPack, Root).Payload).DestinationId == SideStack);
		// A merge does not need an empty item place in the main pack.
		Apply({0xF745, Player, 0x11, 0, 0, 0, 0, 0, 0, 0, 6, 0, 0, 0x10, 8, 0x0101});
		assert(PlanInventoryAction(State, {EInventoryIntent::PickUp, Source}, Root).Type == EInventoryActionType::MergeStacks);
		Apply({0xF745, Player, 0x11, 0, 0, 0, 0, 0, 0, 0, 6, 0, 0, 0x10, 8, 0x0104});
		Partial.DestinationId = Pack;
		const FInventoryDecision IntoPack = PlanInventoryAction(State, Partial, Root);
		assert(IntoPack.Type == EInventoryActionType::MergeStacks &&
			std::get<FStackMerge>(IntoPack.Payload).DestinationId == SideStack);
		assert(PlanInventoryAction(State, Partial, 0).Refusal == EInventoryRefusal::InvalidItem);
		Partial.Quantity = 5001;
		assert(PlanInventoryAction(State, Partial, Root).Refusal == EInventoryRefusal::InvalidQuantity);
		Partial.Quantity = 7;
		Partial.DestinationId = Player;
		Apply({0x24, MainStack});
		const FInventoryDecision SidePickup = PlanInventoryAction(State, {EInventoryIntent::PickUp, Source}, Root);
		assert(SidePickup.Type == EInventoryActionType::MergeStacks);
		const FStackMerge& SideMerge = std::get<FStackMerge>(SidePickup.Payload);
		assert(SideMerge.SourceId == Source && SideMerge.DestinationId == SideStack && SideMerge.Amount == 5000);
		assert(PlanInventoryAction(State, {EInventoryIntent::PickUp, Source}, 0).Refusal == EInventoryRefusal::InvalidItem);
		const FInventoryDecision Split = PlanInventoryAction(State, Partial, Root);
		assert(Split.Type == EInventoryActionType::SplitToContainer);
		const FSplitToContainer& Fragment = std::get<FSplitToContainer>(Split.Payload);
		assert(Fragment.Amount == 7 && Fragment.Placement.ContainerId == Player);
		Partial.Quantity = 5000;
		assert(PlanInventoryAction(State, Partial, Root).Type == EInventoryActionType::PutInContainer);
	}

	inline void TestWeaponReadyReplacement()
	{
		constexpr uint32_t Player = 0x50001234;
		constexpr uint32_t OldItem = 0x80000001;
		constexpr uint32_t NewItem = 0x80000002;
		// Bow -> caster, caster -> melee, melee -> bow use distinct bits but
		// share retail's weapon-ready slot.
		const uint32_t Locations[] = {0x00400000, 0x01000000, 0x00100000, 0x00400000};
		for (size_t Index = 0; Index < 3; ++Index)
		{
			FShadowState State;
			FInboundMessage Message;
			uint32_t Sequence = 0;
			const auto Apply = [&](std::initializer_list<uint32_t> Words)
			{
				std::vector<uint8_t> Bytes;
				AppendWords(Bytes, Words);
				assert(State.Consume(Bytes.data(), Bytes.size(), Message) == EInboundDecode::Decoded);
			};
			Apply({0xF7B0, Player, ++Sequence, 0x13, 0, 1, 0, Player, 0, 0, 0, 0, 0});
			Apply({0xF745, Player, 0x11, 0, 0, 0, 0, 0, 0, 0, 2, 0, 0, 0x10, 8, 16});
			Apply({0xF745, OldItem, 0x11, 0, 0, 0, 0, 0, 0, 0, 1u << 16, 0, 0, 1, 0, Locations[Index]});
			Apply({0xF745, NewItem, 0x11, 0, 0, 0, 0, 0, 0, 0, 1u << 16, 0, 0, 1, 0, Locations[Index + 1]});
			Apply({0xF7B0, Player, ++Sequence, 0x22, OldItem, Player, 0, 0});
			Apply({0xF7B0, Player, ++Sequence, 0x22, NewItem, Player, 1, 0});
			Apply({0xF7B0, Player, ++Sequence, 0x23, OldItem, Locations[Index]});
			for (EInventoryIntent Kind : {EInventoryIntent::Use, EInventoryIntent::Wield, EInventoryIntent::WieldSlot})
			{
				const FInventoryDecision First = PlanInventoryAction(State,
					{Kind, NewItem, 0, 0, Locations[Index + 1]}, 0);
				assert(First.Refusal == EInventoryRefusal::None && First.Type == EInventoryActionType::PutInContainer);
				const FPutInContainer& Stow = std::get<FPutInContainer>(First.Payload);
				assert(Stow.ItemId == OldItem && Stow.ContainerId == Player);
				assert(State.GetItems().at(OldItem).bWielded); // Planning does not predict a move.
			}
			Apply({0xF7B0, Player, ++Sequence, 0x22, OldItem, Player, 0, 0});
			const FInventoryDecision Next = PlanInventoryAction(State, {EInventoryIntent::Wield, NewItem}, 0);
			assert(Next.Type == EInventoryActionType::GetAndWield);
			assert(std::get<FWieldItem>(Next.Payload).ItemId == NewItem);
			assert(std::get<FWieldItem>(Next.Payload).LocationMask == Locations[Index + 1]);
			Apply({0x24, NewItem});
			assert(PlanInventoryAction(State, {EInventoryIntent::Wield, NewItem}, 0).Refusal != EInventoryRefusal::None);
		}
	}

	inline void TestPairedJewellery()
	{
		constexpr uint32_t Player = 0x50001234;
		constexpr uint32_t Bracelet = 0x80000001;
		constexpr uint32_t SecondBracelet = 0x80000002;
		constexpr uint32_t Ring = 0x80000003;
		constexpr uint32_t SecondRing = 0x80000004;
		constexpr uint32_t ThirdBracelet = 0x80000005;
		constexpr uint32_t LeftWrist = 0x00010000;
		constexpr uint32_t RightWrist = 0x00020000;
		constexpr uint32_t LeftFinger = 0x00040000;
		constexpr uint32_t RightFinger = 0x00080000;
		FShadowState State;
		FInboundMessage Message;
		uint32_t Sequence = 0;
		const auto Apply = [&](std::initializer_list<uint32_t> Words)
		{
			std::vector<uint8_t> Bytes;
			AppendWords(Bytes, Words);
			assert(State.Consume(Bytes.data(), Bytes.size(), Message) == EInboundDecode::Decoded);
		};
		const auto Carry = [&](uint32_t Id, uint32_t Locations)
		{
			Apply({0xF745, Id, 0x11, 0, 0, 0, 0, 0, 0, 0, 0x14000, 0, 0, 8, 0, Player, Locations});
		};
		const auto ExpectWield = [&](FInventoryIntent Intent, uint32_t Location)
		{
			const FInventoryDecision Decision = PlanInventoryAction(State, Intent, 0);
			assert(Decision.Refusal == EInventoryRefusal::None && Decision.Type == EInventoryActionType::GetAndWield);
			std::vector<uint8_t> Expected;
			AppendWords(Expected, {0xF7B1, 1, 0x001A, Intent.ItemId, Location});
			assert(EncodeInventoryAction(1, Decision.Type, Decision.Payload) == Expected);
		};
		Apply({0xF7B0, Player, ++Sequence, 0x13, 0, 1, 0, Player, 0, 0, 0, 0, 0});
		Apply({0xF745, Player, 0x11, 0, 0, 0, 0, 0, 0, 0, 2, 0, 0, 0x10, 8, 16});
		Carry(Bracelet, LeftWrist | RightWrist);
		Carry(SecondBracelet, LeftWrist | RightWrist);
		Carry(Ring, LeftFinger | RightFinger);
		Carry(SecondRing, LeftFinger | RightFinger);
		Carry(ThirdBracelet, LeftWrist | RightWrist);
		ExpectWield({EInventoryIntent::WieldSlot, Bracelet, 0, 0, LeftWrist}, LeftWrist);
		ExpectWield({EInventoryIntent::Use, Bracelet}, RightWrist);
		ExpectWield({EInventoryIntent::Wield, Ring}, RightFinger);
		Apply({0xF7B0, Player, ++Sequence, 0x23, Bracelet, RightWrist});
		ExpectWield({EInventoryIntent::Use, SecondBracelet}, LeftWrist);
		assert(State.GetItems().at(Bracelet).WieldLocation == RightWrist);
		Apply({0xF7B0, Player, ++Sequence, 0x23, Ring, RightFinger});
		ExpectWield({EInventoryIntent::Use, SecondRing}, LeftFinger);
		assert(State.GetItems().at(Ring).WieldLocation == RightFinger);

		Apply({0xF7B0, Player, ++Sequence, 0x23, Bracelet, LeftWrist});
		const FInventoryDecision Swap = PlanInventoryAction(State,
			{EInventoryIntent::WieldSlot, SecondBracelet, 0, 0, LeftWrist}, 0);
		assert(Swap.Type == EInventoryActionType::PutInContainer && Swap.bChooseWieldSlotAfterStow);
		const FPutInContainer& Stow = std::get<FPutInContainer>(Swap.Payload);
		assert(Stow.ItemId == Bracelet && Stow.ContainerId == Player && Stow.Slot == 0);
		assert(State.GetItems().at(Bracelet).WieldLocation == LeftWrist);
		Apply({0xF7B0, Player, ++Sequence, 0x22, Bracelet, Player, 0, 0});
		ExpectWield({EInventoryIntent::Wield, SecondBracelet}, RightWrist);
		Apply({0xF7B0, Player, ++Sequence, 0x23, SecondBracelet, RightWrist});
		Apply({0xF7B0, Player, ++Sequence, 0x23, Bracelet, LeftWrist});
		const FInventoryDecision Full = PlanInventoryAction(State, {EInventoryIntent::Use, ThirdBracelet}, 0);
		assert(Full.Type == EInventoryActionType::None && Full.Refusal == EInventoryRefusal::JewellerySlotsOccupied);
		assert(State.GetItems().at(Bracelet).WieldLocation == LeftWrist &&
			State.GetItems().at(SecondBracelet).WieldLocation == RightWrist);
	}

	inline void TestClothingCoverage()
	{
		constexpr uint32_t Player = 0x50001234;
		constexpr uint32_t Doublet = 0x80000001;
		constexpr uint32_t Shirt = 0x80000002;
		constexpr uint32_t Pants = 0x80000003;
		constexpr uint32_t Pauldrons = 0x80000004;
		constexpr uint32_t Hauberk = 0x80000005;
		constexpr uint32_t Abdomen = 0x04;
		constexpr uint32_t ShirtLocations = 0x1E;
		constexpr uint32_t PantsLocations = 0xC4;
		constexpr uint32_t PauldronsLocation = 0x0800;
		constexpr uint32_t HauberkLocations = 0x1E00;
		FShadowState State;
		FInboundMessage Message;
		uint32_t Sequence = 0;
		const auto Apply = [&](std::initializer_list<uint32_t> Words)
		{
			std::vector<uint8_t> Bytes;
			AppendWords(Bytes, Words);
			assert(State.Consume(Bytes.data(), Bytes.size(), Message) == EInboundDecode::Decoded);
		};
		const auto Carry = [&](uint32_t Id, uint32_t ItemType, uint32_t Locations, uint32_t Priority)
		{
			constexpr uint32_t PlacementFields = (1u << 14) | (1u << 16) | (1u << 18);
			Apply({0xF745, Id, 0x11, 0, 0, 0, 0, 0, 0, 0, PlacementFields, 0, 0,
				ItemType, 0, Player, Locations, Priority});
		};
		Apply({0xF7B0, Player, ++Sequence, 0x13, 0, 1, 0, Player, 0, 0, 0, 0, 0});
		Carry(Doublet, 4, 0x06, 0x08);
		Carry(Shirt, 4, ShirtLocations, 0x08);
		Carry(Pants, 4, PantsLocations, 0x16);
		Carry(Pauldrons, 2, PauldronsLocation, 0x0800);
		Carry(Hauberk, 2, HauberkLocations, 0x3C00);
		Apply({0xF7B0, Player, ++Sequence, 0x23, Doublet, 0x06});
		const FInventoryDecision RefusedShirt = PlanInventoryAction(State, {EInventoryIntent::Use, Shirt}, 0);
		assert(RefusedShirt.Type == EInventoryActionType::None);
		assert(RefusedShirt.Refusal == EInventoryRefusal::ClothingOverlap && RefusedShirt.BlockingItemId == Doublet);
		assert(State.GetItems().at(Doublet).bWielded && !State.GetItems().at(Shirt).bWielded);

		const FInventoryDecision WearPants = PlanInventoryAction(State,
			{EInventoryIntent::WieldSlot, Pants, 0, 0, Abdomen}, 0);
		assert(WearPants.Type == EInventoryActionType::GetAndWield);
		assert(std::get<FWieldItem>(WearPants.Payload).LocationMask == PantsLocations);
		Apply({0xF7B0, Player, ++Sequence, 0x23, Pants, PantsLocations});
		assert(State.GetItems().at(Doublet).WieldLocation & Abdomen);
		assert(State.GetItems().at(Pants).WieldLocation & Abdomen);

		Apply({0xF7B0, Player, ++Sequence, 0x23, Pauldrons, PauldronsLocation});
		const FInventoryDecision RefusedHauberk = PlanInventoryAction(State, {EInventoryIntent::Use, Hauberk}, 0);
		assert(RefusedHauberk.Refusal == EInventoryRefusal::ClothingOverlap &&
			RefusedHauberk.BlockingItemId == Pauldrons);
		const FInventoryDecision ShoulderDrop = PlanInventoryAction(State,
			{EInventoryIntent::WieldSlot, Hauberk, 0, 0, PauldronsLocation}, 0);
		assert(ShoulderDrop.Type == EInventoryActionType::None &&
			ShoulderDrop.Refusal == EInventoryRefusal::ClothingOverlap && ShoulderDrop.BlockingItemId == Pauldrons);
		Apply({0xF7B0, Player, ++Sequence, 0x22, Pauldrons, Player, 0, 0});
		const FInventoryDecision WearHauberk = PlanInventoryAction(State, {EInventoryIntent::Use, Hauberk}, 0);
		assert(WearHauberk.Type == EInventoryActionType::GetAndWield);
		assert(std::get<FWieldItem>(WearHauberk.Payload).LocationMask == HauberkLocations);
		Apply({0xF7B0, Player, ++Sequence, 0x23, Hauberk, HauberkLocations});
		assert(State.GetItems().at(Hauberk).WieldLocation == HauberkLocations);
	}

	inline void TestOccupiedEquipmentDrop()
	{
		constexpr uint32_t Player = 0x50001234;
		constexpr uint32_t Worn = 0x80000001;
		constexpr uint32_t Incoming = 0x80000002;
		constexpr uint32_t Launcher = 0x80000003;
		constexpr uint32_t Quarrels = 0x80000004;
		constexpr uint32_t AmmoSlot = 0x00800000;
		constexpr uint32_t MissileSlot = 0x00400000;
		FShadowState State;
		FInboundMessage Message{};
		uint32_t Sequence = 0;
		const auto Apply = [&](std::initializer_list<uint32_t> Words)
		{
			std::vector<uint8_t> Bytes;
			AppendWords(Bytes, Words);
			assert(State.Consume(Bytes.data(), Bytes.size(), Message) == EInboundDecode::Decoded);
		};
		const auto Enter = [&]()
		{
			State.Reset();
			Apply({0xF7B0, Player, ++Sequence, 0x13, 0, 1, 0, Player, 0, 0, 0, 0, 0});
			Apply({0xF745, Player, 0x11, 0, 0, 0, 0, 0, 0, 0, 2, 0, 0, 0x10, 8, 16});
		};
		for (uint32_t Slot : {0x00008000u, 0x04000000u, 0x10000000u})
		{
			Enter();
			for (uint32_t Id : {Worn, Incoming})
			{
				Apply({0xF745, Id, 0x11, 0, 0, 0, 0, 0, 0, 0, 1u << 16, 0, 0, 8, 0, Slot});
			}
			Apply({0xF7B0, Player, ++Sequence, 0x23, Worn, Slot});
			Apply({0xF7B0, Player, ++Sequence, 0x22, Incoming, Player, 1, 0});
			const FInventoryIntent Drop{EInventoryIntent::WieldSlot, Incoming, 0, 0, Slot};
			const FInventoryDecision Stow = PlanInventoryAction(State, Drop, 0);
			assert(Stow.Type == EInventoryActionType::PutInContainer && Stow.bAnnounceWieldStow &&
				!Stow.bChooseWieldSlotAfterStow);
			const FPutInContainer& Move = std::get<FPutInContainer>(Stow.Payload);
			assert(Move.ItemId == Worn && Move.ContainerId == Player && Move.Slot == 0);
			assert(State.GetItems().at(Worn).WieldLocation == Slot);
			Apply({0xF7B0, Player, ++Sequence, 0x22, Worn, Player, 0, 0});
			const FInventoryDecision Wield = PlanInventoryAction(State, Drop, 0);
			assert(Wield.Type == EInventoryActionType::GetAndWield);
			const FWieldItem& Item = std::get<FWieldItem>(Wield.Payload);
			assert(Item.ItemId == Incoming && Item.LocationMask == Slot);
		}

		Enter();
		constexpr uint32_t StackFields = (1u << 8) | (1u << 12) | (1u << 13) | (1u << 16);
		const auto DescribeAmmo = [&](uint32_t Id, uint32_t Class, uint32_t Type, uint32_t Count)
		{
			Apply({0xF745, Id, 0x11, 0, 0, 0, 0, 0, 0, 0, StackFields, 0, Class, 0x100, 0,
				Type | (Count << 16), 250u | (AmmoSlot << 16), AmmoSlot >> 16});
		};
		DescribeAmmo(Worn, 123, 1, 47);
		DescribeAmmo(Incoming, 123, 1, 7);
		DescribeAmmo(Quarrels, 124, 2, 12);
		constexpr uint32_t LauncherFields = (1u << 8) | (1u << 9) | (1u << 16);
		Apply({0xF745, Launcher, 0x11, 0, 0, 0, 0, 0, 0, 0, LauncherFields, 0, 0, 0x100, 0,
			1u | (2u << 16), MissileSlot >> 8});
		Apply({0xF7B0, Player, ++Sequence, 0x23, Launcher, MissileSlot});
		Apply({0xF7B0, Player, ++Sequence, 0x23, Worn, AmmoSlot});
		Apply({0xF7B0, Player, ++Sequence, 0x22, Incoming, Player, 1, 0});
		Apply({0xF7B0, Player, ++Sequence, 0x22, Quarrels, Player, 2, 0});
		const FInventoryDecision Merge = PlanInventoryAction(State, {EInventoryIntent::WieldSlot, Incoming, 0, 0, AmmoSlot}, 0);
		assert(Merge.Type == EInventoryActionType::MergeStacks);
		const FStackMerge& Stacks = std::get<FStackMerge>(Merge.Payload);
		assert(Stacks.SourceId == Incoming && Stacks.DestinationId == Worn && Stacks.Amount == 7);
		const FInventoryDecision Mismatch = PlanInventoryAction(State, {EInventoryIntent::WieldSlot, Quarrels, 0, 0, AmmoSlot}, 0);
		assert(Mismatch.Type == EInventoryActionType::None &&
			Mismatch.Refusal == EInventoryRefusal::AmmoIncompatibleWithLauncher && Mismatch.BlockingItemId == Launcher);
		assert(State.GetItems().at(Worn).WieldLocation == AmmoSlot && !State.GetItems().at(Incoming).bWielded);

		// MATTEKAR-17: using arrows of another kind that fit the launcher moves the worn stack to the
		// backpack and then wields them, as retail's AutoWield does. Virindi Tank equips its arrows this way.
		constexpr uint32_t Broadheads = 0x80000005;
		DescribeAmmo(Broadheads, 125, 1, 30);
		Apply({0xF7B0, Player, ++Sequence, 0x22, Broadheads, Player, 3, 0});
		const FInventoryIntent UseBroadheads{EInventoryIntent::Use, Broadheads};
		const FInventoryDecision Swap = PlanInventoryAction(State, UseBroadheads, 0);
		assert(Swap.Type == EInventoryActionType::PutInContainer && Swap.bAnnounceWieldStow);
		const FPutInContainer& StowWorn = std::get<FPutInContainer>(Swap.Payload);
		assert(StowWorn.ItemId == Worn && StowWorn.ContainerId == Player);
		Apply({0xF7B0, Player, ++Sequence, 0x22, Worn, Player, 0, 0});
		const FInventoryDecision WieldBroadheads =
			PlanInventoryAction(State, {EInventoryIntent::Wield, Broadheads}, 0);
		assert(WieldBroadheads.Type == EInventoryActionType::GetAndWield);
		assert(std::get<FWieldItem>(WieldBroadheads.Payload).ItemId == Broadheads &&
			std::get<FWieldItem>(WieldBroadheads.Payload).LocationMask == AmmoSlot);
	}

	inline void TestOffHandSlotPlacement()
	{
		constexpr uint32_t Player = 0x50001234;
		constexpr uint32_t MainDagger = 0x80000001;
		constexpr uint32_t OffHandDagger = 0x80000002;
		constexpr uint32_t Shield = 0x80000003;
		constexpr uint32_t Ammo = 0x80000004;
		constexpr uint32_t Axe = 0x80000005;
		constexpr uint32_t MeleeSlot = 0x00100000;
		constexpr uint32_t OffHandSlot = 0x00200000;
		constexpr uint32_t AmmoSlot = 0x00800000;
		constexpr uint32_t TwoHandedSlot = 0x02000000;
		FShadowState State;
		FInboundMessage Message;
		uint32_t Sequence = 0;
		const auto Apply = [&](std::initializer_list<uint32_t> Words)
		{
			std::vector<uint8_t> Bytes;
			AppendWords(Bytes, Words);
			assert(State.Consume(Bytes.data(), Bytes.size(), Message) == EInboundDecode::Decoded);
		};
		Apply({0xF7B0, Player, ++Sequence, 0x13, 0, 1, 0, Player, 0, 0, 0, 0, 0});
		Apply({0xF745, Player, 0x11, 0, 0, 0, 0, 0, 0, 0, 2, 0, 0, 0x10, 8, 16});
		Apply({0xF745, MainDagger, 0x11, 0, 0, 0, 0, 0, 0, 0, 1u << 16, 0, 0, 1, 0, MeleeSlot});
		Apply({0xF745, OffHandDagger, 0x11, 0, 0, 0, 0, 0, 0, 0, 1u << 16, 0, 0, 1, 0, MeleeSlot});
		Apply({0xF745, Shield, 0x11, 0, 0, 0, 0, 0, 0, 0, 1u << 16, 0, 0, 2, 0, OffHandSlot});
		Apply({0xF745, Ammo, 0x11, 0, 0, 0, 0, 0, 0, 0, 1u << 16, 0, 0, 0x100, 0, AmmoSlot});
		Apply({0xF745, Axe, 0x11, 0, 0, 0, 0, 0, 0, 0, 1u << 16, 0, 0, 1, 0, TwoHandedSlot});
		Apply({0xF7B0, Player, ++Sequence, 0x23, MainDagger, MeleeSlot});
		Apply({0xF7B0, Player, ++Sequence, 0x23, Shield, OffHandSlot});
		Apply({0xF7B0, Player, ++Sequence, 0x23, Ammo, AmmoSlot});
		Apply({0xF7B0, Player, ++Sequence, 0x22, OffHandDagger, Player, 1, 0});

		const FInventoryIntent EquipDagger{EInventoryIntent::WieldSlot, OffHandDagger, 0, 0, OffHandSlot};
		const FInventoryDecision StowShield = PlanInventoryAction(State, EquipDagger, 0);
		assert(StowShield.Type == EInventoryActionType::PutInContainer);
		assert(std::get<FPutInContainer>(StowShield.Payload).ItemId == Shield);
		assert(State.GetItems().at(Shield).bWielded);
		Apply({0xF7B0, Player, ++Sequence, 0x22, Shield, Player, 0, 0});
		const FInventoryDecision WieldDagger = PlanInventoryAction(State, EquipDagger, 0);
		assert(WieldDagger.Type == EInventoryActionType::GetAndWield);
		assert(std::get<FWieldItem>(WieldDagger.Payload).LocationMask == OffHandSlot);
		Apply({0xF7B0, Player, ++Sequence, 0x23, OffHandDagger, OffHandSlot});
		const FInventoryDecision WieldShield = PlanInventoryAction(State,
			{EInventoryIntent::WieldSlot, Shield, 0, 0, OffHandSlot}, 0);
		assert(WieldShield.Type == EInventoryActionType::PutInContainer);
		assert(std::get<FPutInContainer>(WieldShield.Payload).ItemId == OffHandDagger);
		assert(State.GetItems().at(MainDagger).WieldLocation == MeleeSlot);
		assert(State.GetItems().at(Ammo).WieldLocation == AmmoSlot);
		const FInventoryDecision Incompatible = PlanInventoryAction(State,
			{EInventoryIntent::WieldSlot, Ammo, 0, 0, OffHandSlot}, 0);
		assert(Incompatible.Refusal == EInventoryRefusal::InvalidDestination);

		Apply({0xF7B0, Player, ++Sequence, 0x22, MainDagger, Player, 0, 0});
		Apply({0xF7B0, Player, ++Sequence, 0x22, OffHandDagger, Player, 1, 0});
		Apply({0xF7B0, Player, ++Sequence, 0x23, Axe, TwoHandedSlot});
		for (uint32_t Item : {OffHandDagger, Shield})
		{
			const FInventoryDecision Blocked = PlanInventoryAction(State,
				{EInventoryIntent::WieldSlot, Item, 0, 0, OffHandSlot}, 0);
			assert(Blocked.Refusal == EInventoryRefusal::OffHandBlockedByReadyWeapon);
			assert(Blocked.Type == EInventoryActionType::None);
		}
		assert(State.GetItems().at(Axe).WieldLocation == TwoHandedSlot);

		constexpr uint32_t FlexibleDagger = 0x80000006;
		Apply({0xF745, FlexibleDagger, 0x11, 0, 0, 0, 0, 0, 0, 0, 1u << 16, 0, 0, 1, 0, MeleeSlot | OffHandSlot});
		Apply({0xF7B0, Player, ++Sequence, 0x22, FlexibleDagger, Player, 3, 0});
		const FInventoryIntent AutoWield{EInventoryIntent::Wield, FlexibleDagger};
		const FInventoryDecision StowAxe = PlanInventoryAction(State, AutoWield, 0);
		assert(StowAxe.Type == EInventoryActionType::PutInContainer);
		assert(std::get<FPutInContainer>(StowAxe.Payload).ItemId == Axe);
		Apply({0xF7B0, Player, ++Sequence, 0x22, Axe, Player, 2, 0});
		Apply({0xF7B0, Player, ++Sequence, 0x23, Shield, OffHandSlot});
		const FInventoryDecision WieldMainHand = PlanInventoryAction(State, AutoWield, 0);
		assert(WieldMainHand.Type == EInventoryActionType::GetAndWield);
		assert(std::get<FWieldItem>(WieldMainHand.Payload).LocationMask == MeleeSlot);
		assert(State.GetItems().at(Shield).WieldLocation == OffHandSlot);
	}

	// #9547: a Left-hand Tether sets the wield-left description flag and leaves the main-hand location alone.
	inline void TestTetheredWeaponUse()
	{
		constexpr uint32_t Player = 0x50001234;
		constexpr uint32_t Sword = 0x80000001;
		constexpr uint32_t Tethered = 0x80000002;
		constexpr uint32_t SecondTethered = 0x80000003;
		constexpr uint32_t Shield = 0x80000004;
		constexpr uint32_t Ammo = 0x80000005;
		constexpr uint32_t Axe = 0x80000006;
		constexpr uint32_t MeleeSlot = 0x00100000;
		constexpr uint32_t OffHandSlot = 0x00200000;
		constexpr uint32_t AmmoSlot = 0x00800000;
		constexpr uint32_t TwoHandedSlot = 0x02000000;
		constexpr uint32_t WieldLeft = 0x40000000;
		FShadowState State;
		FInboundMessage Message;
		uint32_t Sequence = 0;
		const auto Apply = [&](std::initializer_list<uint32_t> Words)
		{
			std::vector<uint8_t> Bytes;
			AppendWords(Bytes, Words);
			assert(State.Consume(Bytes.data(), Bytes.size(), Message) == EInboundDecode::Decoded);
		};
		const auto Describe = [&](uint32_t Id, uint32_t ItemType, uint32_t Flags, uint32_t Location)
		{
			Apply({0xF745, Id, 0x11, 0, 0, 0, 0, 0, 0, 0, 1u << 16, 0, 0, ItemType, Flags, Location});
		};
		const auto Carry = [&](uint32_t Id) { Apply({0xF7B0, Player, ++Sequence, 0x22, Id, Player, 0, 0}); };
		const auto Hold = [&](uint32_t Id, uint32_t Location) { Apply({0xF7B0, Player, ++Sequence, 0x23, Id, Location}); };
		const auto ExpectWield = [&](const FInventoryIntent& Intent, uint32_t Location)
		{
			const FInventoryDecision Decision = PlanInventoryAction(State, Intent, 0);
			assert(Decision.Type == EInventoryActionType::GetAndWield && !Decision.bWieldOffHandAfterStow);
			const FWieldItem& Wield = std::get<FWieldItem>(Decision.Payload);
			assert(Wield.ItemId == Intent.ItemId && Wield.LocationMask == Location);
		};
		const auto ExpectStow = [&](const FInventoryIntent& Intent, uint32_t Blocker, bool bOffHand)
		{
			const FInventoryDecision Decision = PlanInventoryAction(State, Intent, 0);
			assert(Decision.Type == EInventoryActionType::PutInContainer && Decision.bWieldOffHandAfterStow == bOffHand);
			assert(std::get<FPutInContainer>(Decision.Payload).ItemId == Blocker);
		};
		Apply({0xF7B0, Player, ++Sequence, 0x13, 0, 1, 0, Player, 0, 0, 0, 0, 0});
		Apply({0xF745, Player, 0x11, 0, 0, 0, 0, 0, 0, 0, 2, 0, 0, 0x10, 8, 16});
		Describe(Sword, 1, 0, MeleeSlot);
		Describe(Tethered, 1, WieldLeft, MeleeSlot);
		Describe(SecondTethered, 1, WieldLeft, MeleeSlot);
		Describe(Shield, 2, 0, OffHandSlot);
		Describe(Ammo, 0x100, 0, AmmoSlot);
		Describe(Axe, 1, 0, TwoHandedSlot);
		for (uint32_t Id : {Sword, Tethered, SecondTethered, Shield, Axe})
		{
			Carry(Id);
		}

		// Empty hands, then a full main hand: the off hand either way.
		const FInventoryIntent UseTethered{EInventoryIntent::Use, Tethered};
		const FInventoryIntent UseSecond{EInventoryIntent::Use, SecondTethered};
		ExpectWield(UseTethered, OffHandSlot);
		Hold(Sword, MeleeSlot);
		Hold(Ammo, AmmoSlot);
		ExpectWield(UseTethered, OffHandSlot);

		// An off hand holding a weapon, then a shield, is stowed first; the main hand and ammunition stay.
		Hold(Tethered, OffHandSlot);
		ExpectStow(UseSecond, Tethered, true);
		Carry(Tethered);
		ExpectWield({EInventoryIntent::WieldSlot, SecondTethered, 0, 0, OffHandSlot}, OffHandSlot);
		Hold(Shield, OffHandSlot);
		ExpectStow(UseSecond, Shield, true);
		assert(State.GetItems().at(Sword).WieldLocation == MeleeSlot && State.GetItems().at(Ammo).WieldLocation == AmmoSlot);

		// A plugin's side 0 wield names no use, so retail leaves the tether out of it. Removing the tether restores the main hand.
		ExpectStow({EInventoryIntent::Wield, SecondTethered}, Sword, false);
		Describe(SecondTethered, 1, 0, MeleeSlot);
		ExpectStow(UseSecond, Sword, false);
		Carry(Sword);
		ExpectWield(UseSecond, MeleeSlot);

		// The flag on an item that fits neither hand (ammunition) leaves its ordinary wield alone.
		Describe(Ammo, 0x100, WieldLeft, AmmoSlot);
		Carry(Ammo);
		ExpectWield({EInventoryIntent::Use, Ammo}, AmmoSlot);

		// A two-handed weapon leaves no off hand to fill.
		Carry(Shield);
		Hold(Axe, TwoHandedSlot);
		assert(PlanInventoryAction(State, UseTethered, 0).Refusal == EInventoryRefusal::OffHandBlockedByReadyWeapon);
	}

	inline void TestTwoHandedWeaponReplacement()
	{
		constexpr uint32_t Player = 0x50001234;
		constexpr uint32_t Dagger = 0x80000001;
		constexpr uint32_t Shield = 0x80000002;
		constexpr uint32_t Axe = 0x80000003;
		constexpr uint32_t Ammo = 0x80000004;
		constexpr uint32_t MeleeSlot = 0x00100000;
		constexpr uint32_t ShieldSlot = 0x00200000;
		constexpr uint32_t TwoHandedSlot = 0x02000000;
		constexpr uint32_t AmmoSlot = 0x00800000;
		FShadowState State;
		FInboundMessage Message;
		uint32_t Sequence = 0;
		const auto Apply = [&](std::initializer_list<uint32_t> Words)
		{
			std::vector<uint8_t> Bytes;
			AppendWords(Bytes, Words);
			assert(State.Consume(Bytes.data(), Bytes.size(), Message) == EInboundDecode::Decoded);
		};
		Apply({0xF7B0, Player, ++Sequence, 0x13, 0, 1, 0, Player, 0, 0, 0, 0, 0});
		Apply({0xF745, Player, 0x11, 0, 0, 0, 0, 0, 0, 0, 2, 0, 0, 0x10, 8, 16});
		Apply({0xF745, Dagger, 0x11, 0, 0, 0, 0, 0, 0, 0, 1u << 16, 0, 0, 1, 0, MeleeSlot});
		Apply({0xF745, Shield, 0x11, 0, 0, 0, 0, 0, 0, 0, 1u << 16, 0, 0, 2, 0, ShieldSlot});
		Apply({0xF745, Axe, 0x11, 0, 0, 0, 0, 0, 0, 0, 1u << 16, 0, 0, 1, 0, TwoHandedSlot});
		Apply({0xF745, Ammo, 0x11, 0, 0, 0, 0, 0, 0, 0, 1u << 16, 0, 0, 0x100, 0, AmmoSlot});
		Apply({0xF7B0, Player, ++Sequence, 0x22, Axe, Player, 0, 0});
		Apply({0xF7B0, Player, ++Sequence, 0x23, Dagger, MeleeSlot});
		Apply({0xF7B0, Player, ++Sequence, 0x23, Shield, ShieldSlot});
		Apply({0xF7B0, Player, ++Sequence, 0x23, Ammo, AmmoSlot});

		const FInventoryDecision First = PlanInventoryAction(State, {EInventoryIntent::Use, Axe}, 0);
		assert(First.Type == EInventoryActionType::PutInContainer);
		assert(std::get<FPutInContainer>(First.Payload).ItemId == Dagger);
		Apply({0xF7B0, Player, ++Sequence, 0x22, Dagger, Player, 0, 0});
		const FInventoryDecision Second = PlanInventoryAction(State, {EInventoryIntent::Wield, Axe}, 0);
		assert(Second.Type == EInventoryActionType::PutInContainer);
		const FPutInContainer& ShieldMove = std::get<FPutInContainer>(Second.Payload);
		assert(ShieldMove.ItemId == Shield && ShieldMove.ContainerId == Player);
		assert(State.GetItems().at(Shield).bWielded);
		Apply({0xF7B0, Player, ++Sequence, 0x22, Shield, Player, 0, 0});
		const FInventoryDecision Final = PlanInventoryAction(State, {EInventoryIntent::Wield, Axe}, 0);
		assert(Final.Type == EInventoryActionType::GetAndWield);
		assert(std::get<FWieldItem>(Final.Payload).LocationMask == TwoHandedSlot);
		assert(State.GetItems().at(Ammo).bWielded);
	}

	inline void TestLauncherShieldReplacement()
	{
		constexpr uint32_t Player = 0x50001234;
		constexpr uint32_t Ammo = 0x80000001;
		constexpr uint32_t Shield = 0x80000002;
		constexpr uint32_t Launcher = 0x80000003;
		constexpr uint32_t ShieldSlot = 0x00200000;
		constexpr uint32_t MissileSlot = 0x00400000;
		constexpr uint32_t AmmoSlot = 0x00800000;
		constexpr uint32_t AmmoAndCombatUseMask = (1u << 16) | (1u << 9) | (1u << 8);
		for (uint32_t AmmoType : {0u, 1u, 2u, 4u})
		{
			FShadowState State;
			FInboundMessage Message;
			uint32_t Sequence = 0;
			const auto Apply = [&](std::initializer_list<uint32_t> Words)
			{
				std::vector<uint8_t> Bytes;
				AppendWords(Bytes, Words);
				assert(State.Consume(Bytes.data(), Bytes.size(), Message) == EInboundDecode::Decoded);
			};
			Apply({0xF7B0, Player, ++Sequence, 0x13, 0, 1, 0, Player, 0, 0, 0, 0, 0});
			Apply({0xF745, Player, 0x11, 0, 0, 0, 0, 0, 0, 0, 2, 0, 0, 0x10, 8, 16});
			Apply({0xF745, Shield, 0x11, 0, 0, 0, 0, 0, 0, 0, 1u << 16, 0, 0, 2, 0, ShieldSlot});
			// AmmoType (u16) and CombatUse (u8) precede the unaligned u32 location.
			Apply({0xF745, Launcher, 0x11, 0, 0, 0, 0, 0, 0, 0, AmmoAndCombatUseMask, 0, 0, 0x100, 0,
				AmmoType | (2u << 16), MissileSlot >> 8});
			const uint32_t ReadiedAmmoType = AmmoType == 1 ? 2 : AmmoType;
			Apply({0xF745, Ammo, 0x11, 0, 0, 0, 0, 0, 0, 0, AmmoAndCombatUseMask, 0, 0, 0x100, 0,
				ReadiedAmmoType, AmmoSlot >> 8});
			Apply({0xF7B0, Player, ++Sequence, 0x22, Shield, Player, 1, 0});
			Apply({0xF7B0, Player, ++Sequence, 0x23, Launcher, MissileSlot});
			Apply({0xF7B0, Player, ++Sequence, 0x23, Ammo, AmmoSlot});
			for (EInventoryIntent Kind : {EInventoryIntent::Use, EInventoryIntent::Wield, EInventoryIntent::WieldSlot})
			{
				const FInventoryDecision Blocked = PlanInventoryAction(State, {Kind, Shield, 0, 0, ShieldSlot}, 0);
				if (AmmoType == 0)
				{
					assert(Blocked.Type == EInventoryActionType::GetAndWield);
				}
				else
				{
					assert(Blocked.Type == EInventoryActionType::None);
					assert(Blocked.Refusal == EInventoryRefusal::OffHandBlockedByReadyWeapon);
					assert(FindEquippedWeaponBlockingOffHand(State) == Launcher);
				}
			}
			assert(State.GetItems().at(Launcher).bWielded && State.GetItems().at(Ammo).bWielded);
			if (AmmoType == 0)
			{
				continue;
			}

			Apply({0xF7B0, Player, ++Sequence, 0x22, Launcher, Player, 0, 0});
			Apply({0xF7B0, Player, ++Sequence, 0x23, Shield, ShieldSlot});
			const FInventoryDecision Stow = PlanInventoryAction(State, {EInventoryIntent::Wield, Launcher}, 0);
			assert(Stow.Type == EInventoryActionType::PutInContainer);
			assert(std::get<FPutInContainer>(Stow.Payload).ItemId == Shield);
			Apply({0xF7B0, Player, ++Sequence, 0x22, Shield, Player, 1, 0});
			if (ReadiedAmmoType != AmmoType)
			{
				const FInventoryDecision StowAmmo = PlanInventoryAction(State, {EInventoryIntent::Wield, Launcher}, 0);
				assert(StowAmmo.Type == EInventoryActionType::PutInContainer);
				assert(std::get<FPutInContainer>(StowAmmo.Payload).ItemId == Ammo);
				Apply({0xF7B0, Player, ++Sequence, 0x22, Ammo, Player, 2, 0});
			}
			const FInventoryDecision Wield = PlanInventoryAction(State, {EInventoryIntent::Wield, Launcher}, 0);
			assert(Wield.Type == EInventoryActionType::GetAndWield);
			assert(State.GetItems().at(Ammo).bWielded == (ReadiedAmmoType == AmmoType));
		}
	}
}
