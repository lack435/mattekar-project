#include "AcRetailSalvagePage.h"

#include "AcBridgeInput.h"
#include "AcCraftingDomain.h"
#include "AcCraftingModel.h"
#include "AcEnvPanelRetailLayout.h"
#include "AcInventoryDomain.h"
#include "AcInventoryRetailLayout.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcStagedItemDragOperation.h"
#include "AcTargetedUseDomain.h"
#include "AcUiInventoryModel.h"
#include "Components/Widget.h"
#include "ac_bridge_protocol.h"

void FAcRetailSalvagePage::Reset()
{
	SlotItems.Reset();
	ClearQuestion();
}

void FAcRetailSalvagePage::ClearQuestion()
{
	AskedSession = 0;
	AskedItems.Reset();
	Question = FText::GetEmpty();
}

void FAcRetailSalvagePage::Sync(IAcOriginalViewRetailWindow& Window, const UAcCraftingDomain& Crafting,
	int64 SelectedIid)
{
	const UAcCraftingModel* Model = Crafting.GetModel();
	const UAcUiInventoryModel* Inventory = Crafting.GetInventoryModel();
	const UAcInventoryDomain* InventoryDomain = Crafting.GetInventoryDomain();
	TArray<FAcOriginalViewItemSlot> Slots;
	SlotItems.Reset();
	if (Model && Inventory)
	{
		for (const int64 Iid : Model->GetStagedIids())
		{
			FAcUiInventoryItem Item;
			if (Inventory->FindItem(Iid, Item))
			{
				Slots.Add(AcInventoryRetail::MakeItemSlot(Item, SelectedIid,
					InventoryDomain ? InventoryDomain->FindStackPluralName(Iid) : FString(),
					InventoryDomain ? &InventoryDomain->GetItemCooldowns() : nullptr));
				SlotItems.Add(Iid);
			}
		}
	}
	Window.SetItemList(AcSalvageRetail::ItemList, Slots);
	Window.SetGhosted(AcSalvageRetail::SubmitButton,
		Slots.IsEmpty() || !Model || Model->IsStagingOnly() || Crafting.IsOperationPending());
	if (GetQuestion(Crafting).IsEmpty())
	{
		ClearQuestion();
	}
}

void FAcRetailSalvagePage::HandleButton(uint32 ElementId, UAcCraftingDomain& Crafting)
{
	if (ElementId == AcSalvageRetail::CloseButton)
	{
		Crafting.CloseForPlayer();
		ClearQuestion();
	}
	else if (ElementId == AcSalvageRetail::SubmitButton && Question.IsEmpty())
	{
		const UAcCraftingModel* Model = Crafting.GetModel();
		FText Text;
		if (Model && Crafting.SubmitSalvage(false, Text) == EAcCraftingSubmit::NeedsConfirmation)
		{
			AskedSession = Model->GetSessionGeneration();
			AskedItems = Model->GetStagedIids();
			Question = MoveTemp(Text);
		}
	}
}

FText FAcRetailSalvagePage::GetQuestion(const UAcCraftingDomain& Crafting) const
{
	const UAcCraftingModel* Model = Crafting.GetModel();
	return !Question.IsEmpty() && Model && Model->IsSessionOpen() && !Crafting.IsOperationPending() &&
		Model->GetSessionGeneration() == AskedSession && Model->GetStagedIids() == AskedItems
		? Question : FText::GetEmpty();
}

void FAcRetailSalvagePage::Answer(bool bConfirmed, UAcCraftingDomain& Crafting)
{
	const bool bCurrent = !GetQuestion(Crafting).IsEmpty();
	ClearQuestion();
	if (bConfirmed && bCurrent)
	{
		FText Result;
		Crafting.SubmitSalvage(true, Result);
	}
}

int64 FAcRetailSalvagePage::FindSlotIid(uint32 ListId, int32 Index) const
{
	return ListId == AcSalvageRetail::ItemList && SlotItems.IsValidIndex(Index) ? SlotItems[Index] : 0;
}

void FAcRetailSalvagePage::HandleSlotPressed(uint32 ListId, int32 Index, UAcBridgeInput* Input) const
{
	const int64 Iid = FindSlotIid(ListId, Index);
	if (Input && Iid > 0)
	{
		Input->SendObjectCommand(AC_USE_VERB_SELECT, static_cast<uint32>(Iid));
	}
}

void FAcRetailSalvagePage::HandleSlotDoubleClicked(uint32 ListId, int32 Index, UAcCraftingDomain& Crafting,
	const UAcTargetedUseDomain* TargetedUse) const
{
	const int64 Iid = FindSlotIid(ListId, Index);
	const UAcCraftingModel* Model = Crafting.GetModel();
	if (TargetedUse && (TargetedUse->IsArmed() || TargetedUse->ShouldSwallowDoubleClick(Iid)))
	{
		return;
	}
	if (Iid > 0 && Model && Model->IsSessionOpen())
	{
		FString Reason;
		Crafting.SetItemStaged(Iid, false, Reason);
	}
}

UDragDropOperation* FAcRetailSalvagePage::BeginSlotDrag(UWidget& Surface, uint32 ListId, int32 Index,
	UAcCraftingDomain& Crafting) const
{
	const int64 Iid = FindSlotIid(ListId, Index);
	const UAcCraftingModel* Model = Crafting.GetModel();
	const UAcUiInventoryModel* Inventory = Crafting.GetInventoryModel();
	FAcUiInventoryItem Item;
	if (Iid <= 0 || !Model || !Model->IsSessionOpen() || !Inventory || !Inventory->FindItem(Iid, Item))
	{
		return nullptr;
	}
	const TWeakObjectPtr<UAcCraftingDomain> Weak(&Crafting);
	const int64 Session = Model->GetSessionGeneration();
	return UAcStagedItemDragOperation::Begin(Surface, Surface, Crafting.GetInventoryDomain(), Item, 32,
		FAcStagedItemTakeBack::CreateLambda([Weak, Session](int64 StagedIid)
		{
			if (UAcCraftingDomain* Domain = Weak.Get())
			{
				const UAcCraftingModel* Current = Domain->GetModel();
				if (Current && Current->IsSessionOpen() && Current->GetSessionGeneration() == Session)
				{
					FString Reason;
					Domain->SetItemStaged(StagedIid, false, Reason);
				}
			}
		}));
}
