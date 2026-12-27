// UAcInventoryWidget for a gamepad that steps through it (#9506, AcGamepadWindow.h).

#include "AcInventoryWidget.h"

#include "AcGamepadWindow.h"
#include "AcInventoryDomain.h"
#include "AcTargetedUseDomain.h"
#include "AcUiInventoryModel.h"
#include "AcUiWindowManager.h"
#include "AcVendorWidget.h"
#include "Components/ScrollBox.h"
#include "Kit/AcUiItemSlot.h"
#include "Kit/AcUiSection.h"

#define LOCTEXT_NAMESPACE "AcInventory"

/** DescribeForGamepad's panes. */
static constexpr int32 DollPane = 0;
static constexpr int32 ItemPane = 1;

void UAcInventoryWidget::DescribeForGamepad(FAcGamepadWindow& Out)
{
	if (!DollSection || !ItemScroll || !PackScroll || !BoundModel)
	{
		return;
	}
	Out.Panes = {{DollSection->GetCachedWidget()}, {ItemScroll->GetCachedWidget(), SelectedContainerIid}, {PackScroll->GetCachedWidget()}};
	Out.StartPane = ItemPane;
	Out.ShoulderLabel = LOCTEXT("GamepadPack", "Pack");
	Out.Shoulder = [this](int32 Way) { StepPack(Way); };
	Out.ItemPress = [this](const UAcUiItemSlot& Place) { return DescribeItemPress(Place); };
}

FAcGamepadWindow::FItemPress UAcInventoryWidget::DescribeItemPress(const UAcUiItemSlot& Place) const
{
	const int64 Iid = Place.GetPayload().Id;
	if (UAcTargetedUseDomain* TargetedUse = Domain ? Domain->GetTargetedUse() : nullptr; TargetedUse && TargetedUse->IsArmed())
	{
		// The main pack is the player; carried items are eligible targets in the Inventory.
		const bool bPlayer = BoundModel && Iid == static_cast<int64>(BoundModel->GetPlayerIid());
		FAcGamepadWindow::FItemPress Press = Iid == TargetedUse->GetSourceIid() || !TargetedUse->IsGamepadTarget(static_cast<uint32>(Iid), true)
			? TargetedUse->DescribeRefusedPress() : FAcGamepadWindow::FItemPress{bPlayer ? LOCTEXT("GamepadTargetMe", "Use on Me")
			: LOCTEXT("GamepadTarget", "Use on This"), PackSlots.Contains(&Place)};
		if (TargetedUse->CanAimAtPlayer())
		{
			Press.OptionsLabel = LOCTEXT("GamepadOnMe", "On Me");
			Press.Options = [Aim = TWeakObjectPtr<UAcTargetedUseDomain>(TargetedUse)]()
			{
				if (Aim.IsValid())
				{
					Aim->AimAtPlayer();
				}
			};
		}
		return Press;
	}
	if (PackSlots.Contains(&Place))
	{
		FAcGamepadWindow::FItemPress Press{Place.GetPayload().Aux != 0 ? LOCTEXT("GamepadOpenPack", "Open")
			: LOCTEXT("GamepadSelect", "Select"), true};
		Press.bNoMenu = true;
		return Press;
	}
	FAcUiInventoryItem Item;
	if (!BoundModel || !BoundModel->FindItem(Iid, Item))
	{
		return {LOCTEXT("ItemUse", "Use")};
	}
	if (Item.bWielded)
	{
		return {LOCTEXT("GamepadTakeOff", "Take Off")};
	}
	if (const UAcUiWindowManager* Windows = Item.bContainerSlot ? nullptr : GetPresentingWindowManager())
	{
		// SendDoubleClickToOpenWindow's rule: the topmost window that takes items has it. Straight to that window: while
		// it can't take one just now (Loot All is running), a double click would use or wear the item instead.
		const TArray<UAcHudPanel*> BottomFirst = Windows->GetStack();
		for (int32 Index = BottomFirst.Num() - 1; Index >= 0; --Index)
		{
			UAcHudPanel* const Window = BottomFirst[Index];
			if (const TOptional<FText> Label = Window != this ? Window->GetDoubleClickedItemLabel() : TOptional<FText>())
			{
				// Nothing is promised for what the vendor is known not to buy; a press still has the window say why.
				const bool bRefused = Window->IsA<UAcVendorWidget>() && IsRefusedByVendor(Item);
				FAcGamepadWindow::FItemPress Press{bRefused ? FText::GetEmpty() : *Label};
				Press.Act = [Taker = TWeakObjectPtr<UAcHudPanel>(Window), Iid]()
				{
					if (Taker.IsValid())
					{
						Taker->TakeDoubleClickedItem(Iid);
					}
				};
				return Press;
			}
		}
	}
	return {IsItemActionEnabled(Iid, EAcInventoryItemAction::EquipStow) ? LOCTEXT("ItemEquip", "Equip") : LOCTEXT("ItemUse", "Use")};
}

void UAcInventoryWidget::StepPack(int32 Way)
{
	const int32 Now = PackItems.IndexOfByPredicate([this](const FAcUiInventoryItem& Pack) { return Pack.Iid == SelectedContainerIid; });
	const int32 Count = FMath::Min(ActivePackCount, PackSlots.Num());
	for (int32 Tried = 1; Tried < Count; ++Tried)
	{
		const UAcUiItemSlot* Pack = PackSlots[(FMath::Max(Now, 0) + Way * Tried + Count * Tried) % Count];
		// A focus holds nothing to open.
		if (Pack && Pack->GetPayload().Aux != 0)
		{
			SelectContainer(Pack->GetPayload().Id);
			return;
		}
	}
}

void UAcInventoryWidget::SetGamepadPane(int32 Pane)
{
	const bool bInDoll = Pane == DollPane;
	if (bGamepadInDoll != bInDoll)
	{
		const bool bShown = AreDollSlotsShown();
		bGamepadInDoll = bInDoll;
		if (AreDollSlotsShown() != bShown)
		{
			ApplyDollMode();
		}
	}
}

#undef LOCTEXT_NAMESPACE
