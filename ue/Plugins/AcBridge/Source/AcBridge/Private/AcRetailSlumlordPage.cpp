#include "AcRetailSlumlordPage.h"

#include "AcBridgeInput.h"
#include "AcEnvPanelRetailLayout.h"
#include "AcHousingDomain.h"
#include "AcHousingModel.h"
#include "AcInventoryDomain.h"
#include "AcInventoryRetailLayout.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcStagedItemDragOperation.h"
#include "AcUiInventoryModel.h"
#include "Components/Widget.h"
#include "Math/IntRect.h"
#include "ac_bridge_protocol.h"

static FString DescribeSlumlordRequirements(TConstArrayView<FAcHousingPaymentValue> Requirements, bool bMaintenance)
{
	TArray<FString> Rows;
	for (const FAcHousingPaymentValue& Payment : Requirements)
	{
		const FString Required = AcEnvPanelRetail::FormatAmount(Payment.Required);
		const FString Quantity = bMaintenance
			? AcEnvPanelRetail::FormatAmount(Payment.Paid) + TEXT("/") + Required : Required;
		FString Name = Payment.DisplayName();
		if (Name.IsEmpty() && Payment.Required != 1 && !Payment.SingularName.IsEmpty())
		{
			Name = Payment.SingularName;
			Name += Name.EndsWith(TEXT("s")) || Name.EndsWith(TEXT("x")) ? TEXT("es") : TEXT("s");
		}
		Rows.Add(Quantity + TEXT(" ") + Name);
	}
	return FString::Join(Rows, TEXT(", "));
}

void FAcRetailSlumlordPage::Reset()
{
	ShownMarker = 0;
	bMaintenance = false;
	SlotItems.Reset();
	ShownList = 0;
	ClearQuestion();
}

void FAcRetailSlumlordPage::ClearQuestion()
{
	AskedProfile = 0;
	AskedItems.Reset();
	Question = FText::GetEmpty();
}

void FAcRetailSlumlordPage::Sync(IAcOriginalViewRetailWindow& Window, const UAcHousingDomain& Housing, int64 SelectedIid)
{
	namespace Retail = AcSlumlordRetail;
	const UAcHousingModel* Model = Housing.GetModel();
	if (!Model)
	{
		return;
	}
	if (ShownMarker != Model->GetMarkerIid())
	{
		Reset();
		ShownMarker = Model->GetMarkerIid();
	}
	const FString OwnerName = Model->GetContextOwnerName();
	const FString Owner = TEXT("Owner: ") + (OwnerName.IsEmpty() ? FString(TEXT("None")) : OwnerName);
	const UAcUiInventoryModel* Inventory = Housing.GetInventoryModel();
	const UAcInventoryDomain* InventoryDomain = Housing.GetInventoryDomain();
	TArray<FAcOriginalViewItemSlot> Slots;
	SlotItems.Reset();
	const auto AddSlot = [&](const FAcUiInventoryItem& Item)
	{
		Slots.Add(AcInventoryRetail::MakeItemSlot(Item, SelectedIid,
			InventoryDomain ? InventoryDomain->FindStackPluralName(Item.Iid) : FString(),
			InventoryDomain ? &InventoryDomain->GetItemCooldowns() : nullptr));
		SlotItems.Add(Item.Iid);
	};
	if (Housing.IsActionPending())
	{
		for (const FAcUiInventoryItem& Item : Housing.GetSubmittedItems())
		{
			AddSlot(Item);
		}
	}
	else if (Inventory)
	{
		for (const int64 Iid : Housing.GetStagedIids())
		{
			FAcUiInventoryItem Item;
			if (Inventory->FindItem(Iid, Item))
			{
				AddSlot(Item);
			}
		}
	}
	FString Reason;
	const bool bCanSubmit = Housing.CanSubmitStaged(true, Reason);
	const bool bBuying = Housing.IsBuying();
	const TArray<FAcOriginalViewItemSlot> EmptySlots;
	const auto FillTab = [&](const Retail::FTab& Tab, bool bSelected, bool bEligible,
		const TArray<FAcHousingPaymentValue>& Requirements)
	{
		Window.SetVisible(Tab.PageId, bSelected);
		Window.SetState(Tab.TabId, bSelected ? Retail::SelectedTab : Retail::UnselectedTab);
		Window.SetWrappedText(Tab.RequirementsId,
			DescribeSlumlordRequirements(Requirements, Tab.ListId == Retail::Maintenance.ListId));
		Window.SetText(Tab.OwnerId, Owner);
		Window.SetItemList(Tab.ListId, bEligible ? Slots : EmptySlots);
		Window.SetGhosted(Tab.SubmitId, !bEligible || !bCanSubmit);
	};
	FillTab(Retail::Buy, !bMaintenance, bBuying, Model->GetContextPurchaseRequirements());
	FillTab(Retail::Maintenance, bMaintenance, !bBuying, Model->GetContextMaintenanceRequirements());
	ShownList = bBuying ? Retail::Buy.ListId : Retail::Maintenance.ListId;
	if (GetQuestion(Housing).IsEmpty())
	{
		ClearQuestion();
	}
}

void FAcRetailSlumlordPage::HandleButton(uint32 ElementId, UAcHousingDomain& Housing)
{
	namespace Retail = AcSlumlordRetail;
	if (ElementId == Retail::Buy.TabId || ElementId == Retail::Maintenance.TabId)
	{
		bMaintenance = ElementId == Retail::Maintenance.TabId;
		return;
	}
	if (ElementId == Retail::CloseButton)
	{
		Housing.CloseForPlayer();
		ClearQuestion();
		return;
	}
	const Retail::FTab& Tab = bMaintenance ? Retail::Maintenance : Retail::Buy;
	const UAcHousingModel* Model = Housing.GetModel();
	FString Reason;
	if (ElementId != Tab.SubmitId || Tab.ListId != ShownList || !Question.IsEmpty() ||
		!Model || !Housing.CanSubmitStaged(true, Reason))
	{
		return;
	}
	Question = Housing.GetPaymentConfirmation();
	if (Question.IsEmpty())
	{
		Housing.SubmitStaged(false, Reason);
		return;
	}
	AskedProfile = Model->GetProfileGeneration();
	AskedItems = Housing.GetStagedIids();
}

FText FAcRetailSlumlordPage::GetQuestion(const UAcHousingDomain& Housing) const
{
	const UAcHousingModel* Model = Housing.GetModel();
	return !Question.IsEmpty() && Model && Housing.IsContextPresented() && !Housing.IsActionPending() &&
		Model->GetMarkerIid() == ShownMarker && Model->GetProfileGeneration() == AskedProfile &&
		Housing.GetStagedIids() == AskedItems ? Question : FText::GetEmpty();
}

void FAcRetailSlumlordPage::Answer(bool bConfirmed, UAcHousingDomain& Housing)
{
	const bool bCurrent = !GetQuestion(Housing).IsEmpty();
	ClearQuestion();
	if (bConfirmed && bCurrent)
	{
		FString Reason;
		Housing.SubmitStaged(true, Reason);
	}
}

int64 FAcRetailSlumlordPage::FindSlotIid(uint32 ListId, int32 Index) const
{
	return ListId == ShownList && SlotItems.IsValidIndex(Index) ? SlotItems[Index] : 0;
}

void FAcRetailSlumlordPage::HandleSlotPressed(uint32 ListId, int32 Index, UAcBridgeInput* Input) const
{
	const int64 Iid = FindSlotIid(ListId, Index);
	if (Input && Iid > 0)
	{
		Input->SendObjectCommand(AC_USE_VERB_SELECT, static_cast<uint32>(Iid));
	}
}

bool FAcRetailSlumlordPage::IsOnEligibleList(const IAcOriginalViewRetailWindow& Window, const UAcHousingDomain& Housing,
	const FIntPoint& Pixel) const
{
	const uint32 ActiveList = bMaintenance ? AcSlumlordRetail::Maintenance.ListId : AcSlumlordRetail::Buy.ListId;
	FIntRect Bounds{0, 0, 0, 0};
	return Housing.IsContextPresented() && ActiveList == ShownList &&
		Window.FindElementRect(ActiveList, Bounds) && Bounds.Contains(Pixel);
}

UDragDropOperation* FAcRetailSlumlordPage::BeginSlotDrag(UWidget& Surface, uint32 ListId, int32 Index,
	UAcHousingDomain& Housing) const
{
	const int64 Iid = FindSlotIid(ListId, Index);
	const UAcHousingModel* Model = Housing.GetModel();
	const UAcUiInventoryModel* Inventory = Housing.GetInventoryModel();
	FAcUiInventoryItem Item;
	if (Iid <= 0 || !Model || !Housing.IsContextPresented() || Housing.IsActionPending() ||
		!Inventory || !Inventory->FindItem(Iid, Item))
	{
		return nullptr;
	}
	const TWeakObjectPtr<UAcHousingDomain> Weak(&Housing);
	const int64 Profile = Model->GetProfileGeneration();
	return UAcStagedItemDragOperation::Begin(Surface, Surface, Housing.GetInventoryDomain(), Item, 32,
		FAcStagedItemTakeBack::CreateLambda([Weak, Profile](int64 StagedIid)
		{
			if (UAcHousingDomain* Domain = Weak.Get())
			{
				const UAcHousingModel* Current = Domain->GetModel();
				if (Current && Domain->IsContextPresented() && Current->GetProfileGeneration() == Profile)
				{
					FString Reason;
					Domain->SetItemStaged(StagedIid, false, Reason);
				}
			}
		}));
}
