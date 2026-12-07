#include "AcCore/AcCrafting.h"

#include <cassert>
#include <limits>

using AcCore::BuildCraftSuccessPrompt;
using AcCore::CheckTargetedItemUse;
using AcCore::ConfirmLocalCraftUse;
using AcCore::ConfirmationDoneEventType;
using AcCore::ConfirmationRequestEventType;
using AcCore::DecodeInventoryAction;
using AcCore::ECraftTargetRefusal;
using AcCore::EInventoryActionType;
using AcCore::EncodeConfirmationResponse;
using AcCore::EncodeInventoryAction;
using AcCore::ESalvageRefusal;
using AcCore::FConfirmationEvent;
using AcCore::FCraftTargetObject;
using AcCore::FCreateTinkeringTool;
using AcCore::FInventoryAction;
using AcCore::FLocalCraftConfirmation;
using AcCore::FPublicWeenieDesc;
using AcCore::FSalvageItemView;
using AcCore::FSalvagePanel;
using AcCore::FUseWithTarget;
using AcCore::PlanCraftTarget;

static void CheckTargetedUse()
{
	constexpr uint32_t Player = 42;
	FPublicWeenieDesc Tool{};
	Tool.Useability = 0x00080008;
	Tool.TargetType = 0x6;
	Tool.Name.Text = "Iron Salvage (100) (100)";
	FPublicWeenieDesc Item{};
	Item.ItemType = 0x2;
	Item.Name.Text = "Breastplate";
	FCraftTargetObject Source{17, &Tool, true};
	FCraftTargetObject Target{18, &Item, true};

	const FUseWithTarget Use = std::get<FUseWithTarget>(PlanCraftTarget(Player, Source, Target, false));
	assert(Use.ToolId == Source.Id && Use.TargetId == Target.Id);
	assert((EncodeInventoryAction(7, EInventoryActionType::UseWithTarget, Use) == std::vector<uint8_t>{
		0xB1, 0xF7, 0, 0, 7, 0, 0, 0, 0x35, 0, 0, 0, 17, 0, 0, 0, 18, 0, 0, 0}));
	assert(CheckTargetedItemUse(Player, {}, Target) == ECraftTargetRefusal::MissingObject);
	assert(CheckTargetedItemUse(Player, Source, {18, nullptr, true}) == ECraftTargetRefusal::MissingObject);
	Source.bOwned = false;
	assert(CheckTargetedItemUse(Player, Source, Target) == ECraftTargetRefusal::MustOwnSource);
	Tool.Useability = 0x00080004;
	assert(CheckTargetedItemUse(Player, Source, Target) == ECraftTargetRefusal::MustWieldSource);
	Tool.Useability = 0x0008001C;
	assert(CheckTargetedItemUse(Player, Source, Target) == ECraftTargetRefusal::None);
	Target.bInTrade = true;
	assert(CheckTargetedItemUse(Player, Source, Target) == ECraftTargetRefusal::TargetInTrade);
	Target.bInTrade = false;
	Target.bOwned = false;
	assert(CheckTargetedItemUse(Player, Source, Target) == ECraftTargetRefusal::MustOwnTarget);
	Tool.Useability = 0x0004001C;
	assert(CheckTargetedItemUse(Player, Source, Target) == ECraftTargetRefusal::MustWieldTarget);
	Tool.Useability = 0x002C001C;
	assert(CheckTargetedItemUse(Player, Source, Target) == ECraftTargetRefusal::None);
	Target.Id = Player;
	assert(CheckTargetedItemUse(Player, Source, Target) == ECraftTargetRefusal::CannotTargetSelf);
	Tool.Useability = 0x000A001C;
	assert(CheckTargetedItemUse(Player, Source, Target) == ECraftTargetRefusal::None);
	Tool.Useability = 0x0006001C;
	assert(CheckTargetedItemUse(Player, Source, Target) == ECraftTargetRefusal::MustWieldTarget);
	Tool.Useability = 0x002A001C;
	Item.ItemType = 0x8;
	assert(CheckTargetedItemUse(Player, Source, Target) == ECraftTargetRefusal::IncompatibleType);

	Tool.ItemType = 0x40000000;
	Tool.Useability = 0x00080008;
	Tool.Name.Text = "Iron Salvage (100) (100)";
	Source.bOwned = true;
	Target.Id = 18;
	Target.bOwned = true;
	Item.ItemType = 0x2;
	Item.DescriptionFlags = 0x01000000;
	const FLocalCraftConfirmation Prompt =
		std::get<FLocalCraftConfirmation>(PlanCraftTarget(Player, Source, Target, false));
	assert(Prompt.Prompt ==
		"\nAre you sure you want to apply the Iron Salvage to the Breastplate? The Breastplate may be destroyed.");
	assert(!ConfirmLocalCraftUse(Prompt, false));
	assert(!ConfirmLocalCraftUse({{0, Target.Id}, {}}, true));
	assert(!ConfirmLocalCraftUse({{Source.Id, 0}, {}}, true));
	const std::optional<FUseWithTarget> Accepted = ConfirmLocalCraftUse(Prompt, true);
	assert(Accepted && Accepted->ToolId == Source.Id && Accepted->TargetId == Target.Id);
	assert(std::holds_alternative<FUseWithTarget>(PlanCraftTarget(Player, Source, Target, true)));
	Tool.ItemType |= 0x00080000;
	assert(std::get<ECraftTargetRefusal>(PlanCraftTarget(Player, Source, Target, false)) ==
		ECraftTargetRefusal::CannotDrainRetained);
	Item.DescriptionFlags = 0;
	assert(std::get<FLocalCraftConfirmation>(PlanCraftTarget(Player, Source, Target, true)).Prompt ==
		"\nAre you sure you want to attempt to destroy your Breastplate and drain its mana into this stone?");
	Tool.Effects = 1;
	assert(std::holds_alternative<FUseWithTarget>(PlanCraftTarget(Player, Source, Target, true)));
}

static void CheckServerPrompt()
{
	FConfirmationEvent Confirmation{};
	Confirmation.Envelope.EventType = ConfirmationRequestEventType;
	Confirmation.Type = 5;
	Confirmation.Context = 0x5678;
	Confirmation.Prompt = "You determine that you have a 37 percent chance to succeed.";
	assert(BuildCraftSuccessPrompt(Confirmation) ==
		"You determine that you have a 37 percent chance to succeed. Continue?");
	assert((EncodeConfirmationResponse(8, Confirmation.Type, Confirmation.Context, false) == std::array<uint8_t, 24>{
		0xB1, 0xF7, 0, 0, 8, 0, 0, 0, 0x75, 2, 0, 0, 5, 0, 0, 0, 0x78, 0x56, 0, 0, 0, 0, 0, 0}));
	assert(EncodeConfirmationResponse(8, Confirmation.Type, Confirmation.Context, true)[20] == 1);
	Confirmation.Type = 4;
	assert(!BuildCraftSuccessPrompt(Confirmation));
	Confirmation.Type = 5;
	Confirmation.Envelope.EventType = ConfirmationDoneEventType;
	assert(!BuildCraftSuccessPrompt(Confirmation));
}

static void CheckSalvage()
{
	std::map<uint32_t, FSalvageItemView> Items{
		{1, {4, 0, true, false, {}}},
		{2, {5, 99, true, false, {}}},
		{3, {3, 0, true, false, {}}},
		{4, {4, 100, true, false, {}}},
		{5, {4, 0, true, true, {}}},
		{6, {4, 0, false, false, {}}},
		{7, {0, 999, true, true, {3, 6, 8, 99}}},
		{8, {0, 0, false, false, {2, 7}}},
		{9, {0, 0, true, false, {3, 99}}},
		{10, {77, 0, true, false, {}}},
	};
	FSalvagePanel Panel{};
	assert(Panel.Stage(1, Items, false) == ESalvageRefusal::PanelClosed);
	assert(!Panel.TakeRequest());
	Panel.Open(0x11223344);
	assert(!Panel.TakeRequest());
	assert(Panel.Stage(0, Items, false) == ESalvageRefusal::MissingObject);
	assert(Panel.Stage(99, Items, false) == ESalvageRefusal::MissingObject);
	assert(Panel.Stage(6, Items, false) == ESalvageRefusal::NotOwned);
	for (const uint32_t Invalid : {0u, 3u, 9u, 56u, 65u, 72u, 78u, std::numeric_limits<uint32_t>::max()})
	{
		Items.at(3).Material = Invalid;
		assert(Panel.Stage(3, Items, false) == ESalvageRefusal::InvalidMaterial);
	}
	Items.at(3).Material = 3;
	assert(Panel.Stage(4, Items, false) == ESalvageRefusal::StructureLimit);
	assert(Panel.Stage(5, Items, false) == ESalvageRefusal::Retained);
	assert(Panel.Stage(9, Items, false) == ESalvageRefusal::None && !Panel.TakeRequest());
	assert(Panel.Stage(1, Items, false) == ESalvageRefusal::None);
	assert(Panel.Stage(1, Items, false) == ESalvageRefusal::AlreadyStaged);
	assert(Panel.Stage(2, Items, false) == ESalvageRefusal::DifferentMaterial);
	assert(Panel.Stage(7, Items, true) == ESalvageRefusal::None);
	assert(!Panel.IsStaged(7) && Panel.IsStaged(6) && Panel.IsStaged(2) && !Panel.IsStaged(3));
	assert(!Panel.Remove(0) && !Panel.Remove(7) && Panel.Remove(1));
	assert(Panel.Stage(10, Items, false) == ESalvageRefusal::DifferentMaterial);
	assert(Panel.Stage(1, Items, false) == ESalvageRefusal::None);

	const std::optional<FCreateTinkeringTool> Request = Panel.TakeRequest();
	assert(Request && Request->ToolId == 0x11223344);
	assert((Request->Items == std::vector<uint32_t>{1, 2, 6}));
	assert(!Panel.TakeRequest() && !Panel.IsStaged(1));
	const std::vector<uint8_t> Bytes = EncodeInventoryAction(17, EInventoryActionType::CreateTinkeringTool, *Request);
	assert((Bytes == std::vector<uint8_t>{
		0xB1, 0xF7, 0, 0, 17, 0, 0, 0, 0x7D, 2, 0, 0, 0x44, 0x33, 0x22, 0x11,
		3, 0, 0, 0, 1, 0, 0, 0, 2, 0, 0, 0, 6, 0, 0, 0}));
	FInventoryAction Action{};
	for (size_t Length = 0; Length < Bytes.size(); ++Length)
	{
		Action.Type = EInventoryActionType::Use;
		assert(!DecodeInventoryAction(Bytes.data(), Length, Action));
		assert(Action.Type == EInventoryActionType::None);
	}
	assert(DecodeInventoryAction(Bytes.data(), Bytes.size(), Action));
	assert(std::get<FCreateTinkeringTool>(Action.Payload).Items == Request->Items);
	for (const FCreateTinkeringTool& Invalid : {FCreateTinkeringTool{0, {1}}, {1, {}}, {1, {0}}})
	{
		assert(EncodeInventoryAction(17, EInventoryActionType::CreateTinkeringTool, Invalid).empty());
	}
	assert(EncodeInventoryAction(17, EInventoryActionType::CreateTinkeringTool, 1u).empty());
	assert(Panel.Stage(10, Items, false) == ESalvageRefusal::None && Panel.Remove(10));
	assert(Panel.Stage(1, Items, false) == ESalvageRefusal::None);
	Panel.Open(27);
	assert(!Panel.IsStaged(1) && !Panel.TakeRequest());
	assert(Panel.Stage(10, Items, false) == ESalvageRefusal::None);
	assert(Panel.TakeRequest()->ToolId == 27);
	Panel.Close();
	assert(Panel.Stage(1, Items, false) == ESalvageRefusal::PanelClosed);
}

int main()
{
	CheckTargetedUse();
	CheckServerPrompt();
	CheckSalvage();
}
