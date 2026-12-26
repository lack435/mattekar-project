#include "AcHousingContextWidget.h"

#include "AcExternalInventoryDragOperation.h"
#include "AcGamepadWindow.h"
#include "AcHousingDomain.h"
#include "AcHousingModel.h"
#include "AcHousingPaymentRules.h"
#include "AcInventoryDomain.h"
#include "AcInventoryDragOperation.h"
#include "AcInventoryHelpers.h"
#include "AcShellGamepad.h"
#include "AcInventoryItemWidget.h"
#include "AcInventoryPackDragOperation.h"
#include "AcInventoryWidgetParts.h"
#include "AcStagedItemDragOperation.h"
#include "AcTargetedUseDomain.h"
#include "AcTextStyle.h"
#include "AcTooltipWidget.h"
#include "AcUiInventoryModel.h"
#include "AcUiPanelRegistry.h"
#include "AcUiPresentation.h"
#include "AcVendorWidgetParts.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiConfirmation.h"
#include "Kit/AcUiKitMetrics.h"
#include "Kit/AcUiKitStyle.h"
#include "Kit/AcUiListRow.h"
#include "Kit/AcUiStateBlock.h"
#include "Kit/AcUiWindowFrame.h"

#include "Blueprint/WidgetTree.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/ScrollBox.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Components/WrapBox.h"
#include "Components/WrapBoxSlot.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

#define LOCTEXT_NAMESPACE "MattekarHousing"

/** Room kept for the scroll bar, so the slots never re-wrap when the bar appears. */
static constexpr float GAcHousingScrollBarAllowance = 14.0f;
/** Wider than any footer: a pending question takes all the width the frame gives its actions. */
static constexpr float GAcHousingPromptMinWidth = 4096.0f;
/** The requirement list's columns: what, how much is paid (the staging included), what is still needed. */
static constexpr int32 GAcHousingColumnName = 0;
static constexpr int32 GAcHousingColumnPaid = 1;
static constexpr int32 GAcHousingColumnOwed = 2;

static TArray<FAcUiListColumn> RequirementColumns()
{
	const auto Column = [](float FixedWidth, EAcUiCellKind Kind, EHorizontalAlignment Align)
	{
		FAcUiListColumn Result;
		Result.FixedWidth = FixedWidth;
		Result.Kind = Kind;
		Result.Align = Align;
		Result.bEllipsis = FixedWidth <= 0.0f;
		return Result;
	};
	return {
		Column(0.0f, EAcUiCellKind::Text, HAlign_Left),
		Column(96.0f, EAcUiCellKind::Currency, HAlign_Right),
		Column(110.0f, EAcUiCellKind::Currency, HAlign_Right),
	};
}

/** Retail's house types (HouseType: 1 Cottage, 2 Villa, 3 Mansion, 4 Apartment), as the Property tab names them. */
static FText HouseTypeName(int32 Type)
{
	switch (Type)
	{
	case 1: return NSLOCTEXT("MattekarCharacter", "Cottage", "Cottage");
	case 2: return NSLOCTEXT("MattekarCharacter", "Villa", "Villa");
	case 3: return NSLOCTEXT("MattekarCharacter", "Mansion", "Mansion");
	case 4: return NSLOCTEXT("MattekarCharacter", "Apartment", "Apartment");
	default: return LOCTEXT("House", "House");
	}
}

UAcHousingContextWidget::UAcHousingContextWidget(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	HudPanelId = TEXT("HousingContext");
}

void UAcHousingContextWidget::SetHousingDomain(UAcHousingDomain* InDomain)
{
	Domain = InDomain;
}

void UAcHousingContextWidget::NativeConstruct()
{
	Super::NativeConstruct();
	AcShellGamepad::FollowDevice(*this, [this]() { ApplyModel(); });
	HousingModel = Domain ? Domain->GetModel() : nullptr;
	InventoryDomain = Domain ? Domain->GetInventoryDomain() : nullptr;
	InventoryModel = Domain ? Domain->GetInventoryModel() : nullptr;
	if (Domain)
	{
		Domain->OnContextChanged().RemoveAll(this);
		Domain->OnContextChanged().AddUObject(this, &UAcHousingContextWidget::HandleContextChanged);
	}
	if (InventoryModel)
	{
		InventoryModel->OnInventoryChanged.AddUniqueDynamic(this, &UAcHousingContextWidget::HandleInventoryChanged);
	}
	if (InventoryDomain)
	{
		InventoryDomain->OnItemIconsChanged().RemoveAll(this);
		InventoryDomain->OnItemIconsChanged().AddUObject(this, &UAcHousingContextWidget::HandleItemIconsChanged);
		InventoryDomain->OnItemIconSizeChanged().RemoveAll(this);
		InventoryDomain->OnItemIconSizeChanged().AddUObject(this, &UAcHousingContextWidget::HandleItemIconSizeChanged);
	}
	ApplyTheme();
	RefreshContext();
	// The scroll bar paints through a setter the palette registries cannot reach, and the slots carry
	// the art they were built with; the kit controls repaint themselves.
	AcTextStyle::OnPresentationRefresh().RemoveAll(this);
	AcTextStyle::OnPresentationRefresh().AddWeakLambda(this, [this]()
	{
		ApplyTheme();
		RefreshContext();
	});
}

void UAcHousingContextWidget::NativeDestruct()
{
	AcTextStyle::OnPresentationRefresh().RemoveAll(this);
	if (Domain)
	{
		Domain->OnContextChanged().RemoveAll(this);
	}
	if (InventoryModel)
	{
		InventoryModel->OnInventoryChanged.RemoveDynamic(this, &UAcHousingContextWidget::HandleInventoryChanged);
	}
	if (InventoryDomain)
	{
		InventoryDomain->OnItemIconsChanged().RemoveAll(this);
		InventoryDomain->OnItemIconSizeChanged().RemoveAll(this);
	}
	HousingModel = nullptr;
	InventoryDomain = nullptr;
	InventoryModel = nullptr;
	Domain = nullptr;
	Super::NativeDestruct();
}

bool UAcHousingContextWidget::NativeSettleMeasure()
{
	// The slots wrap at the scroll box's width and the empty slots follow its height, as this paint lays it out: a
	// resize reflows them.
	FGeometry Scroll;
	if (!SlotScroll || !SlotGrid || !FindSettleGeometry(*SlotScroll, Scroll))
	{
		return false;
	}
	bool bChanged = false;
	const int32 SlotSize = GetSlotIconSize();
	const FVector2D Size(Scroll.GetLocalSize());
	if (Size.X > 0.0)
	{
		const float Wrap = FMath::Max(static_cast<float>(SlotSize), static_cast<float>(Size.X) - GAcHousingScrollBarAllowance);
		if (FMath::Abs(Wrap - SlotGrid->GetWrapSize()) > 0.5f)
		{
			SlotGrid->SetWrapSize(Wrap);
			bChanged = true;
		}
	}
	SlotViewHeight = static_cast<float>(Size.Y);
	if (ViewColumns() != CountedColumns || ViewRows() != CountedRows || SlotSize != CountedSlotSize)
	{
		ApplyEmptySlots();
		bChanged = true;
	}
	return bChanged;
}

int32 UAcHousingContextWidget::GetSlotIconSize() const
{
	return InventoryDomain ? InventoryDomain->GetItemIconSize() : AcInventoryWidgetParts::DefaultIconSize;
}

void UAcHousingContextWidget::HandleItemIconSizeChanged()
{
	RefreshContext();
}

int32 UAcHousingContextWidget::ViewColumns() const
{
	const int32 SlotSize = GetSlotIconSize();
	return SlotGrid ? FMath::Max(1, FMath::FloorToInt32((SlotGrid->GetWrapSize() + 0.5f) / SlotSize)) : 1;
}

int32 UAcHousingContextWidget::ViewRows() const
{
	const int32 SlotSize = GetSlotIconSize();
	return SlotScroll
		? FMath::Max(0, FMath::FloorToInt32(SlotViewHeight / SlotSize)) : 0;
}

void UAcHousingContextWidget::HandleContextChanged()
{
	if (!bStagingDropInProgress)
	{
		RefreshContext();
	}
}

void UAcHousingContextWidget::HandleInventoryChanged()
{
	if (Domain)
	{
		// Staged items gone from the pack (or now worn) leave; the domain's change repaints.
		Domain->PruneStaging();
	}
	RefreshContext();
}

void UAcHousingContextWidget::HandleItemIconsChanged()
{
	// The staged payment's slots and the requirement rows' Pyreal both show item art.
	RefreshContext();
}

void UAcHousingContextWidget::RefreshContext()
{
	// The grid and rows are pooled and put back: a rebuild inside a click on one of them waits a tick.
	if (ContentRebuild.DeferWhileRoutingInput(*this, [this]() { ApplyModel(); }))
	{
		return;
	}
	ApplyModel();
}

void UAcHousingContextWidget::SetNote(const FText& Text, EAcUiTone Tone)
{
	Note = Text;
	NoteTone = Tone;
	NoteStatus = Domain ? Domain->GetContextStatus().ToString() : FString();
	ApplyFooter();
}

FText UAcHousingContextWidget::GetFooterText() const
{
	return WindowChrome ? WindowChrome->GetStatus() : FText::GetEmpty();
}

void UAcHousingContextWidget::HandleClearClicked(UAcUiButton& Button, const FAcUiPayload& Payload)
{
	(void)Button;
	(void)Payload;
	ClearForTooling();
}

void UAcHousingContextWidget::ClearForTooling()
{
	if (!Domain || Domain->IsActionPending())
	{
		return;
	}
	SetNote(FText::GetEmpty(), EAcUiTone::Normal);
	Domain->ClearStaging();
}

void UAcHousingContextWidget::HandleSubmitClicked(UAcUiButton& Button, const FAcUiPayload& Payload)
{
	(void)Button;
	(void)Payload;
	SubmitForTooling();
}

bool UAcHousingContextWidget::IsConfirmationPending() const
{
	return Prompt && Prompt->IsPending();
}

void UAcHousingContextWidget::SubmitForTooling()
{
	if (!Domain || !HousingModel || !Prompt || !Domain->IsContextPresented())
	{
		return;
	}
	FString Reason;
	const FText Question = Domain->GetPaymentConfirmation();
	if (!Question.IsEmpty())
	{
		// Retail's question first: a landscape house's (gmSlumlordUI_MakeBuyHouseConfirmationDialog), or paying
		// another player's maintenance (gmSlumlordUI's rent-by-proxy dialog).
		if (!Domain->CanSubmitStaged(true, Reason))
		{
			SetNote(FText::FromString(Reason), EAcUiTone::Warning);
			return;
		}
		SetNote(FText::GetEmpty(), EAcUiTone::Normal);
		AskedStaging = Domain->GetStagedIids();
		Prompt->Ask(Question, Domain->IsBuying() ? LOCTEXT("BuyConfirm", "Buy") : LOCTEXT("PayConfirm", "Pay"),
			EAcUiButtonRole::Primary, FAcUiPayload(), EAcUiClaim::Confirmation);
		RefreshContext();
		return;
	}
	// An apartment and the owner's own maintenance go at once, as retail's do.
	if (Domain->SubmitStaged(false, Reason))
	{
		SetNote(FText::GetEmpty(), EAcUiTone::Normal);
	}
	else
	{
		SetNote(FText::FromString(Reason), EAcUiTone::Warning);
	}
	RefreshContext();
}

void UAcHousingContextWidget::HandlePromptConfirmed(UAcUiConfirmation& InPrompt, const FAcUiPayload& Payload)
{
	(void)InPrompt;
	(void)Payload;
	if (bPromptSettling || !Domain)
	{
		return;
	}
	FString Reason;
	if (Domain->SubmitStaged(true, Reason))
	{
		SetNote(FText::GetEmpty(), EAcUiTone::Normal);
	}
	else
	{
		SetNote(FText::FromString(Reason), EAcUiTone::Warning);
	}
	RefreshContext();
}

void UAcHousingContextWidget::HandlePromptDismissed(UAcUiConfirmation& InPrompt, const FAcUiPayload& Payload)
{
	(void)InPrompt;
	(void)Payload;
	// Cancel, Escape or the window closing: the payment stays staged, nothing is sent.
	RefreshContext();
}

void UAcHousingContextWidget::SettlePrompt()
{
	if (!Prompt || !Prompt->IsPending() || !Domain)
	{
		return;
	}
	if (Domain->IsContextPresented() && !Domain->IsActionPending() && Domain->GetStagedIids() == AskedStaging)
	{
		return;
	}
	// The staging or the marker moved on under the question: it goes without an answer.
	TGuardValue<bool> Settling(bPromptSettling, true);
	Prompt->Dismiss();
}

bool UAcHousingContextWidget::RemoveStagedItem(int64 Iid)
{
	if (!Domain || Iid <= 0 || !Domain->GetStagedIids().Contains(Iid))
	{
		return false;
	}
	FString Reason;
	const bool bRemoved = Domain->SetItemStaged(Iid, false, Reason);
	SetNote(bRemoved ? FText::GetEmpty() : FText::FromString(Reason), EAcUiTone::Warning);
	return bRemoved;
}

void UAcHousingContextWidget::HandleStagedDoubleClicked(UAcUiItemSlot& Tile, const FAcUiPayload& Payload)
{
	(void)Tile;
	// Target mode keeps a double-click (its pick), as the Inventory's slots do.
	if (const UAcTargetedUseDomain* TargetedUse = InventoryDomain ? InventoryDomain->GetTargetedUse() : nullptr;
		TargetedUse && (TargetedUse->IsArmed() || TargetedUse->ShouldSwallowDoubleClick(Payload.Id)))
	{
		return;
	}
	RemoveStagedItem(Payload.Id);
}

UDragDropOperation* UAcHousingContextWidget::HandleStagedDrag(UAcUiItemSlot& Tile, const FPointerEvent& Event)
{
	(void)Event;
	FAcUiInventoryItem Item;
	if (!Domain || Domain->IsActionPending() || !InventoryModel || !InventoryModel->FindItem(Tile.GetPayload().Id, Item) ||
		!Domain->GetStagedIids().Contains(Item.Iid))
	{
		return nullptr;
	}
	// #2009: retail's payment list gives an item back when it is dragged out (gmSlumlordUI's
	// ItemListBeginDrag); nothing in the pack moves.
	return UAcStagedItemDragOperation::Begin(Tile, *this, InventoryDomain, Item, GetSlotIconSize(),
		FAcStagedItemTakeBack::CreateUObject(this, &UAcHousingContextWidget::HandleStagedTakeBack));
}

void UAcHousingContextWidget::HandleStagedTakeBack(int64 Iid)
{
	RemoveStagedItem(Iid);
}

bool UAcHousingContextWidget::HandleEmptySlotDrop(UAcUiItemSlot& Tile, UDragDropOperation* Operation,
	const FVector2D& ScreenPosition)
{
	(void)Tile;
	(void)ScreenPosition;
	return HandleInventoryDrop(Operation);
}

bool UAcHousingContextWidget::NativeOnDrop(const FGeometry& InGeometry,
	const FDragDropEvent& InDragDropEvent, UDragDropOperation* InOperation)
{
	return HandleInventoryDrop(InOperation) || Super::NativeOnDrop(InGeometry, InDragDropEvent, InOperation);
}

bool UAcHousingContextWidget::DropOwnedItemsForTooling(const TArray<int64>& Iids)
{
	if (Iids.IsEmpty())
	{
		return false;
	}
	UAcInventoryDragOperation* Drag = NewObject<UAcInventoryDragOperation>(this);
	Drag->PrimaryIid = Iids[0];
	Drag->SourceIids = Iids;
	return HandleInventoryDrop(Drag);
}

TOptional<FText> UAcHousingContextWidget::GetDoubleClickedItemLabel() const
{
	if (!IsEffectivelyShown() || !Domain || !Domain->IsContextPresented())
	{
		return {};
	}
	return IsAnythingOwed() ? LOCTEXT("GamepadPay", "Add to Payment") : FText::GetEmpty();
}

bool UAcHousingContextWidget::IsAnythingOwed() const
{
	const TArray<FAcHousingPaymentValue>& Payments = Domain->IsBuying()
		? HousingModel->GetContextPurchaseRequirements() : HousingModel->GetContextMaintenanceRequirements();
	return Payments.ContainsByPredicate([](const FAcHousingPaymentValue& Payment) { return Payment.Remaining() > 0; });
}

void UAcHousingContextWidget::DescribeForGamepad(FAcGamepadWindow& Out)
{
	Out.OpensOn = TEXT("Inventory");
	if (SlotScroll)
	{
		Out.Panes = {{SlotScroll->GetCachedWidget()}};
	}
	if (SubmitButton && SubmitButton->GetIsEnabled() && Domain)
	{
		Out.MainLabel = SubmitButton->GetLabel();
		Out.Main = [this]() { SubmitForTooling(); };
		// What is paid is gone, and an apartment or the player's own maintenance is paid at once.
		Out.bMainHeld = Domain->GetPaymentConfirmation().IsEmpty();
	}
	Out.ItemPress = [](const UAcUiItemSlot&) { return FAcGamepadWindow::FItemPress{LOCTEXT("GamepadTakeOut", "Take Out")}; };
}

bool UAcHousingContextWidget::TakeDoubleClickedItem(int64 Iid)
{
	if (Iid <= 0 || !IsEffectivelyShown() || !Domain || !Domain->IsContextPresented())
	{
		return false;
	}
	// Review S1 (a Mattekar extension): as a drop of the one item; a refusal stays in this footer and
	// the item is not used.
	DropOwnedItemsForTooling(TArray<int64>{Iid});
	return true;
}

bool UAcHousingContextWidget::HandleInventoryDrop(UDragDropOperation* Operation)
{
	ClearDropPreview();
	if (UAcStagedItemDragOperation* Staged = Cast<UAcStagedItemDragOperation>(Operation))
	{
		// #2009: one of this list's own items, dropped back on it, stays where it is. Another window's
		// staged item is not this window's to take.
		if (!Staged->IsFrom(*this))
		{
			return false;
		}
		Staged->KeepStaged();
		return true;
	}
	if (Cast<UAcExternalInventoryDragOperation>(Operation))
	{
		// Retail's own refusal (gmSlumlordUI::DragItemAcceptable).
		SetNote(LOCTEXT("NotCarried", "You can only trade items you are carrying."), EAcUiTone::Warning);
		return true;
	}
	TArray<int64> SourceIids;
	// A pack's drag is an owned item's drag too (#3484), so it is asked for first.
	if (const UAcInventoryPackDragOperation* PackDrag = Cast<UAcInventoryPackDragOperation>(Operation))
	{
		// A pack from the Inventory's column (the main pack too): its contents stage.
		SourceIids.Add(PackDrag->PackIid);
	}
	else if (const UAcInventoryDragOperation* Drag = Cast<UAcInventoryDragOperation>(Operation))
	{
		SourceIids = Drag->SourceIids;
	}
	else
	{
		return false;
	}
	if (!Domain || !Domain->IsContextPresented())
	{
		return true;
	}
	// Staged in the order dragged; each item is judged against what is staged by then, and a pack's
	// contents as retail's AddContainer judges them (UAcHousingDomain::SetItemStaged).
	TSet<int64> Seen;
	int32 Dragged = 0;
	int32 Refused = 0;
	FString FirstReason;
	FAcHousingStageSkips Skips;
	bool bPack = false;
	const int32 Before = Domain->GetStagedIids().Num();
	{
		TGuardValue<bool> Dropping(bStagingDropInProgress, true);
		for (const int64 Iid : SourceIids)
		{
			if (Iid <= 0 || Seen.Contains(Iid))
			{
				continue;
			}
			Seen.Add(Iid);
			++Dragged;
			FAcUiInventoryItem Item;
			bPack |= InventoryModel && (Iid == static_cast<int64>(InventoryModel->GetPlayerIid()) ||
				(InventoryModel->FindItem(Iid, Item) && Item.bContainerSlot));
			FString Reason;
			if (!Domain->SetItemStaged(Iid, true, Reason, &Skips))
			{
				++Refused;
				if (FirstReason.IsEmpty())
				{
					FirstReason = Reason;
				}
			}
		}
	}
	const int32 Added = Domain->GetStagedIids().Num() - Before;
	const FText LeftOut = UAcHousingDomain::DescribeSkips(Skips);
	if (Added == 0)
	{
		// Nothing went: why (one item's reason, or what a pack left out).
		SetNote(Dragged == 1 || LeftOut.IsEmpty() ? FText::FromString(FirstReason) : LeftOut, EAcUiTone::Warning);
	}
	else if (!bPack && Refused == 0)
	{
		// Every item went: the slots show it.
		SetNote(FText::GetEmpty(), EAcUiTone::Normal);
	}
	else
	{
		// One summary: how many went, and why any were left out.
		const FText AddedText = FText::Format(LOCTEXT("DropAdded", "Added {0}|plural(one=1 item,other={0} items)."), Added);
		const FText Why = bPack && !LeftOut.IsEmpty() ? LeftOut : FText::FromString(FirstReason);
		SetNote(Why.IsEmpty() ? AddedText : FText::Format(LOCTEXT("DropAddedWhy", "{0} {1}"), AddedText, Why),
			Why.IsEmpty() ? EAcUiTone::Normal : EAcUiTone::Warning);
	}
	RefreshContext();
	return true;
}

EAcUiItemSlotDrop UAcHousingContextWidget::DropVerdictFor(const UDragDropOperation* Operation) const
{
	if (!Domain)
	{
		return EAcUiItemSlotDrop::None;
	}
	if (const UAcInventoryPackDragOperation* PackDrag = Cast<UAcInventoryPackDragOperation>(Operation))
	{
		return Domain->CanStage(PackDrag->PackIid) ? EAcUiItemSlotDrop::Accept : EAcUiItemSlotDrop::Reject;
	}
	if (const UAcInventoryDragOperation* Drag = Cast<UAcInventoryDragOperation>(Operation))
	{
		// A selection shows Accept when any of it would stage (the drop's footer names what didn't).
		return Domain->CanStageAny(Drag->SourceIids) ? EAcUiItemSlotDrop::Accept : EAcUiItemSlotDrop::Reject;
	}
	// Retail's rule: only items the player carries pay.
	return Cast<UAcExternalInventoryDragOperation>(Operation) ? EAcUiItemSlotDrop::Reject : EAcUiItemSlotDrop::None;
}

bool UAcHousingContextWidget::NativeOnDragOver(const FGeometry& InGeometry, const FDragDropEvent& InDragDropEvent,
	UDragDropOperation* InOperation)
{
	// The slot under the pointer, filled or empty, shows what a drop would do (retail's accept ring or
	// reject slash); the window's ground takes it the same way.
	const EAcUiItemSlotDrop Verdict = DropVerdictFor(InOperation);
	UTexture2D* const Art = InventoryDomain ? InventoryDomain->ResolveDropVerdictArt(Verdict) : nullptr;
	const FVector2D Point = InDragDropEvent.GetScreenSpacePosition();
	const auto Show = [Verdict, Art, &Point](UAcUiItemSlot& Tile)
	{
		const bool bUnder = Tile.IsVisible() && Tile.GetCachedGeometry().IsUnderLocation(Point);
		Tile.SetDropFeedback(bUnder ? Verdict : EAcUiItemSlotDrop::None, bUnder ? Art : nullptr);
	};
	for (int32 Index = 0; Index < ActiveEmptySlots && Index < EmptySlotPool.Num(); ++Index)
	{
		Show(*EmptySlotPool[Index]);
	}
	for (UAcInventoryItemWidget* Widget : StagedWidgets)
	{
		if (UAcUiItemSlot* Tile = Widget ? Widget->GetTile() : nullptr)
		{
			Show(*Tile);
		}
	}
	return Verdict != EAcUiItemSlotDrop::None || Super::NativeOnDragOver(InGeometry, InDragDropEvent, InOperation);
}

void UAcHousingContextWidget::NativeOnDragLeave(const FDragDropEvent& InDragDropEvent, UDragDropOperation* InOperation)
{
	ClearDropPreview();
	Super::NativeOnDragLeave(InDragDropEvent, InOperation);
}

void UAcHousingContextWidget::ClearDropPreview()
{
	for (UAcUiItemSlot* Tile : EmptySlotPool)
	{
		if (Tile)
		{
			Tile->SetDropFeedback(EAcUiItemSlotDrop::None);
		}
	}
	for (UAcInventoryItemWidget* Widget : StagedPool)
	{
		if (UAcUiItemSlot* Tile = Widget ? Widget->GetTile() : nullptr)
		{
			Tile->SetDropFeedback(EAcUiItemSlotDrop::None);
		}
	}
}

EAcUiItemSlotDrop UAcHousingContextWidget::PreviewDropForTooling(const UDragDropOperation* Operation)
{
	ClearDropPreview();
	if (ActiveEmptySlots <= 0 || EmptySlotPool.IsEmpty())
	{
		return EAcUiItemSlotDrop::None;
	}
	const EAcUiItemSlotDrop Verdict = DropVerdictFor(Operation);
	EmptySlotPool[0]->SetDropFeedback(Verdict, InventoryDomain ? InventoryDomain->ResolveDropVerdictArt(Verdict) : nullptr);
	return Verdict;
}

UTexture2D* UAcHousingContextWidget::ResolvePyrealIcon() const
{
	// The Pyreal's own art (the player's coins), as the Vendor shows its currency.
	const int64 Did = InventoryModel ? AcVendorWidgetParts::FindCurrencyIconDid(*InventoryModel, AcHousingPaymentRules::PyrealClass()) : 0;
	return InventoryDomain && Did > 0 && Did <= 0xFFFFFFFFll
		? InventoryDomain->ResolveItemIcon(static_cast<uint32>(Did), false) : nullptr;
}

void UAcHousingContextWidget::ApplyModel()
{
	// #2475: what the window shows changed; its next paint lays it out.
	RequestLayoutSettle();
	if (!Domain || !HousingModel || !Domain->IsContextPresented())
	{
		SettlePrompt();
		SetVisibility(ESlateVisibility::Collapsed);
		return;
	}
	// The widget owns a viewport-sized canvas: it stays out of the hit-test path so the windows around
	// it keep the pointer outside the painted frame.
	SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	SettlePrompt();
	const bool bPending = Domain->IsActionPending();
	const bool bAsking = IsConfirmationPending();
	const bool bStaged = !Domain->GetStagedIids().IsEmpty();
	ApplyHeader();
	ApplyRequirements();

	// A house with nothing owed has nothing to pay: its state shows in place of the payment. Another player's
	// house takes maintenance like the owner's (retail's IsPaymentAllowed), asking first.
	const bool bNothingOwed = !IsAnythingOwed();
	const bool bShowState = bNothingOwed && !bPending;
	if (StateBlock && PaymentArea)
	{
		PaymentArea->SetVisibility(bShowState ? ESlateVisibility::Collapsed : ESlateVisibility::SelfHitTestInvisible);
		StateBlock->SetVisibility(bShowState ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
		if (bNothingOwed)
		{
			StateBlock->SetState(EAcUiStateKind::Empty, LOCTEXT("NothingOwedTitle", "Nothing to pay"),
				Domain->IsBuying() ? FText::GetEmpty()
					: LOCTEXT("NothingOwedDetail", "This house's maintenance is paid."));
		}
	}
	if (HintText)
	{
		HintText->SetText(!bStaged
			? AcShellGamepad::ForDevice(LOCTEXT("HintEmpty", "Drag items from your pack here to pay with them."),
				LOCTEXT("HintEmptyPad", "Press A on items in your inventory to pay with them."))
			: AcShellGamepad::ForDevice(LOCTEXT("HintTakeOut", "Double-click an item to take it out."),
				LOCTEXT("HintTakeOutPad", "Press A on an item to take it out.")));
	}
	ApplyStaged();
	FString Reason;
	const bool bReady = Domain->CanSubmitStaged(true, Reason);
	if (ClearButton)
	{
		ClearButton->SetIsEnabled(bStaged && !bPending && !bAsking);
	}
	if (SubmitButton)
	{
		SubmitButton->SetLabel(Domain->IsBuying() ? LOCTEXT("Buy", "Buy") : LOCTEXT("Pay", "Pay"));
		SubmitButton->SetIsEnabled(bReady && !bAsking && !bShowState);
		// A disabled Buy says why in its tooltip (the footer carries only what happened).
		UAcTooltipWidget::Apply(SubmitButton, bReady || !bStaged ? FText::GetEmpty() : FText::FromString(Reason));
	}
	if (FooterBox)
	{
		if (bAsking)
		{
			FooterBox->SetMinDesiredWidth(GAcHousingPromptMinWidth);
		}
		else
		{
			FooterBox->ClearMinDesiredWidth();
		}
	}
	ApplyFooter();
}

void UAcHousingContextWidget::ApplyHeader()
{
	const bool bBuying = Domain->IsBuying();
	const int32 Type = HousingModel->GetContextHouseType();
	const FText TypeName = HouseTypeName(Type);
	if (HeaderText)
	{
		HeaderText->SetText(bBuying ? FText::Format(LOCTEXT("ForSale", "{0} for Sale"), TypeName)
			: HousingModel->GetContextOwnerIid() == HousingModel->GetPlayerIid()
				? FText::Format(LOCTEXT("OwnedByYou", "{0} Owned by You"), TypeName)
				: HousingModel->GetContextOwnerName().IsEmpty()
					? FText::Format(LOCTEXT("OwnedByOther", "{0} Owned by Another Player"), TypeName)
					// Retail's slumlord window names the owner (#2086); the name is the game's own.
					: FText::Format(LOCTEXT("OwnedByNamed", "{0} Owned by {1}"), TypeName,
						FText::FromString(HousingModel->GetContextOwnerName())));
	}
	if (RulesText)
	{
		// ADR 0038's purchase rules, muted: the level, and a landscape house's 30 days.
		TArray<FText> Rules;
		if (bBuying && HousingModel->GetMinimumLevel() > 0)
		{
			Rules.Add(FText::Format(LOCTEXT("RequiresLevel", "Requires level {0}."),
				FText::AsNumber(HousingModel->GetMinimumLevel())));
		}
		if (bBuying && Type != 4)
		{
			Rules.Add(LOCTEXT("LandscapeRule", "Buying a landscape house stops you buying another for 30 days."));
		}
		RulesText->SetText(FText::Join(FText::FromString(TEXT(" ")), Rules));
		RulesText->SetVisibility(Rules.IsEmpty() ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
	}
}

UAcUiListRow* UAcHousingContextWidget::AcquireRequirementRow(int32 SlotIndex)
{
	while (RequirementRows.Num() <= SlotIndex)
	{
		UAcUiListRow* Row = WidgetTree->ConstructWidget<UAcUiListRow>(UAcUiListRow::StaticClass(),
			FName(*FString::Printf(TEXT("HousingRequirementRow%d"), RequirementRows.Num())));
		Row->SetColumns(RequirementColumns());
		if (UVerticalBoxSlot* RowSlot = RequirementList->AddChildToVerticalBox(Row))
		{
			RowSlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, 2.0f));
		}
		RequirementRows.Add(Row);
	}
	return RequirementRows[SlotIndex];
}

void UAcHousingContextWidget::ApplyRequirements()
{
	if (!RequirementList)
	{
		return;
	}
	const TArray<FAcHousingPaymentValue> Requirements = Domain->IsBuying()
		? HousingModel->GetContextPurchaseRequirements() : HousingModel->GetContextMaintenanceRequirements();
	// Paid includes the staging (retail's AddPayment counts a listed item as paid).
	TMap<int32, int64> Owed;
	if (InventoryModel)
	{
		Owed = AcHousingPaymentRules::ComputeOwed(Requirements, *InventoryModel, Domain->GetStagedIids());
	}
	UTexture2D* PyrealIcon = ResolvePyrealIcon();
	for (int32 Index = 0; Index < Requirements.Num(); ++Index)
	{
		const FAcHousingPaymentValue& Payment = Requirements[Index];
		UAcUiListRow* Row = AcquireRequirementRow(Index);
		const int64 StillOwed = Owed.Contains(Payment.Wcid) ? Owed[Payment.Wcid] : Payment.Remaining();
		const int64 Paid = FMath::Max<int64>(0, Payment.Required - StillOwed);
		const FString Name = Payment.DisplayName();
		Row->SetCellText(GAcHousingColumnName, Name.IsEmpty() ? LOCTEXT("UnnamedItem", "Unnamed item") : FText::FromString(Name));
		if (Payment.Wcid == AcHousingPaymentRules::PyrealClass())
		{
			Row->SetCellCurrency(GAcHousingColumnPaid, Paid, PyrealIcon);
			Row->SetCellCurrency(GAcHousingColumnOwed, StillOwed, PyrealIcon);
		}
		else
		{
			Row->SetCellText(GAcHousingColumnPaid, FText::AsNumber(Paid));
			Row->SetCellText(GAcHousingColumnOwed, FText::AsNumber(StillOwed));
		}
		Row->SetCellTone(GAcHousingColumnOwed, StillOwed <= 0 ? EAcUiTone::Positive : EAcUiTone::Normal);
		Row->SetRowTooltip(FText::Format(LOCTEXT("RequirementTip", "{0}: {1} of {2} paid."),
			Name.IsEmpty() ? LOCTEXT("UnnamedItem", "Unnamed item") : FText::FromString(Name),
			FText::AsNumber(Paid), FText::AsNumber(Payment.Required)));
		Row->SetVisibility(ESlateVisibility::Visible);
	}
	for (int32 Index = Requirements.Num(); Index < RequirementRows.Num(); ++Index)
	{
		RequirementRows[Index]->SetVisibility(ESlateVisibility::Collapsed);
	}
}

void UAcHousingContextWidget::ApplyFooter()
{
	if (!WindowChrome || !Domain)
	{
		return;
	}
	if (IsConfirmationPending())
	{
		// The question has the footer to itself.
		WindowChrome->SetStatus(FText::GetEmpty());
		return;
	}
	const FText& Status = Domain->GetContextStatus();
	if (!Note.IsEmpty() && Status.ToString() != NoteStatus)
	{
		// The domain has something newer to say (the payment's progress or result).
		Note = FText::GetEmpty();
	}
	if (!Note.IsEmpty())
	{
		WindowChrome->SetStatus(Note, NoteTone);
		return;
	}
	WindowChrome->SetStatus(Status, Domain->GetContextStatusTone());
}

void UAcHousingContextWidget::ApplyStaged()
{
	if (!SlotGrid)
	{
		return;
	}
	SlotGrid->ClearChildren();
	ActiveEmptySlots = 0;
	StagedWidgets.Reset();
	const bool bPending = Domain->IsActionPending();
	// A payment in flight shows what it sent, as it was (the game may already have taken it from the
	// pack); otherwise the staging, in staging order.
	TArray<FAcUiInventoryItem> Shown;
	if (bPending && !Domain->GetSubmittedItems().IsEmpty())
	{
		Shown = Domain->GetSubmittedItems();
	}
	else
	{
		for (const int64 Iid : Domain->GetStagedIids())
		{
			FAcUiInventoryItem Item;
			if (InventoryModel && InventoryModel->FindItem(Iid, Item))
			{
				Shown.Add(MoveTemp(Item));
			}
		}
	}
	// Pooled and named by place (HousingPayment0, ...): tooling reaches a slot by name.
	for (const FAcUiInventoryItem& Item : Shown)
	{
		const int32 Index = StagedWidgets.Num();
		if (!StagedPool.IsValidIndex(Index))
		{
			StagedPool.Add(CreateWidget<UAcInventoryItemWidget>(this, UAcInventoryItemWidget::StaticClass(),
				*FString::Printf(TEXT("HousingPayment%d"), Index)));
		}
		UAcInventoryItemWidget* Widget = StagedPool[Index];
		// Read-only: the item's art and its canonical tooltip; the drop and the double-click are the window's.
		Widget->InitializeReadOnlyItem(InventoryDomain, Item, false, GetSlotIconSize());
		StagedWidgets.Add(Widget);
		if (UWrapBoxSlot* ItemSlot = SlotGrid->AddChildToWrapBox(Widget))
		{
			ItemSlot->SetHorizontalAlignment(HAlign_Left);
			ItemSlot->SetVerticalAlignment(VAlign_Top);
		}
		if (UAcUiItemSlot* Tile = Widget->GetTile())
		{
			Tile->OnSlotDoubleClicked().RemoveAll(this);
			Tile->OnSlotDoubleClicked().AddUObject(this, &UAcHousingContextWidget::HandleStagedDoubleClicked);
			Tile->SetDropFeedback(EAcUiItemSlotDrop::None);
			// The payment in flight shows on its tiles until it settles (#2043).
			Tile->SetPending(bPending);
		}
		// #2009: dragged out, it comes back out of the payment (not while one is in flight).
		Widget->SetReadOnlyDragProvider(bPending ? FAcUiItemSlotDragProvider()
			: FAcUiItemSlotDragProvider::CreateUObject(this, &UAcHousingContextWidget::HandleStagedDrag));
	}
	ApplyEmptySlots();
}

void UAcHousingContextWidget::ApplyEmptySlots()
{
	if (!SlotGrid || !Domain)
	{
		return;
	}
	for (int32 Index = 0; Index < ActiveEmptySlots && Index < EmptySlotPool.Num(); ++Index)
	{
		EmptySlotPool[Index]->SetDropFeedback(EAcUiItemSlotDrop::None);
		SlotGrid->RemoveChild(EmptySlotPool[Index]);
	}
	const int32 SlotSize = GetSlotIconSize();
	CountedColumns = ViewColumns();
	CountedRows = ViewRows();
	CountedSlotSize = SlotSize;
	// The Inventory grid's rule (P3-20b): enough to fill the view, one more past a full one, never more
	// than a payment holds. None while a payment is in flight.
	const int32 Room = Domain->IsActionPending() ? 0
		: FMath::Max(0, Domain->GetMaxStagedItems() - Domain->GetStagedIids().Num());
	ActiveEmptySlots = AcInventoryWidgetParts::EmptyCellCount(StagedWidgets.Num(), CountedColumns, CountedRows, Room, false);
	for (int32 Index = 0; Index < ActiveEmptySlots; ++Index)
	{
		if (!EmptySlotPool.IsValidIndex(Index))
		{
			UAcUiItemSlot* Created = WidgetTree->ConstructWidget<UAcUiItemSlot>(UAcUiItemSlot::StaticClass(),
				*FString::Printf(TEXT("HousingPaymentEmpty%d"), Index));
			Created->SetDropHandler(FAcUiItemSlotDropHandler::CreateUObject(this, &UAcHousingContextWidget::HandleEmptySlotDrop));
			EmptySlotPool.Add(Created);
		}
		UAcUiItemSlot* Cell = EmptySlotPool[Index];
		UAcTooltipWidget::Apply(Cell, AcShellGamepad::ForDevice(LOCTEXT("EmptySlot", "Drag an item here to pay with it."),
			LOCTEXT("EmptySlotPad", "Move an item here to pay with it.")));
		Cell->SetTileSize(SlotSize);
		Cell->ClearArt();
		Cell->SetDropFeedback(EAcUiItemSlotDrop::None);
		if (UWrapBoxSlot* CellSlot = SlotGrid->AddChildToWrapBox(Cell))
		{
			CellSlot->SetHorizontalAlignment(HAlign_Left);
			CellSlot->SetVerticalAlignment(VAlign_Top);
		}
	}
}

void UAcHousingContextWidget::ApplyTheme()
{
	if (SlotScroll)
	{
		AcUiKitStyle::ApplyScrollBar(*SlotScroll, AcUiPresentation::IsHighContrast());
	}
	const float BottomPad = AcUiKitStyle::FooterBottomExtra();
	if (ClearButton)
	{
		if (UHorizontalBoxSlot* ClearSlot = Cast<UHorizontalBoxSlot>(ClearButton->Slot))
		{
			ClearSlot->SetPadding(FMargin(0.0f, 0.0f, AcUiKitStyle::ButtonGap(), BottomPad));
		}
	}
	if (SubmitButton)
	{
		if (UHorizontalBoxSlot* SubmitSlot = Cast<UHorizontalBoxSlot>(SubmitButton->Slot))
		{
			SubmitSlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, BottomPad));
		}
	}
}

TSharedRef<SWidget> UAcHousingContextWidget::RebuildWidget()
{
	if (!WidgetTree->RootWidget)
	{
		UWidgetTree& Tree = *WidgetTree;
		UCanvasPanel* Canvas = Tree.ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(), TEXT("HousingCanvas"));
		Canvas->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		Tree.RootWidget = Canvas;
		// ADR 0046: the registry gives the window's outer size and its minimum.
		const FAcUiPanelDescriptor* Descriptor = AcUiPanels::FindDescriptor(TEXT("HousingContext"));
		const FVector2D DefaultSize = Descriptor && Descriptor->DefaultSize.X > 0.0
			? Descriptor->DefaultSize : FVector2D(500.0, 560.0);
		const FVector2D MinSize = Descriptor && Descriptor->MinSize.X > 0.0 ? Descriptor->MinSize : DefaultSize;
		// The size box keeps its name: the docking tests find the window by it.
		Frame = Tree.ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("HousingFrame"));
		Frame->SetWidthOverride(static_cast<float>(DefaultSize.X));
		Frame->SetHeightOverride(static_cast<float>(DefaultSize.Y));
		if (UCanvasPanelSlot* FrameSlot = Canvas->AddChildToCanvas(Frame))
		{
			// Only where the window manager has no placement for it (docked, it sits left of the Inventory).
			FrameSlot->SetAnchors(FAnchors(0.58f, 0.12f));
			FrameSlot->SetAlignment(FVector2D::ZeroVector);
			FrameSlot->SetAutoSize(true);
		}
		SetHudLayoutRoot(Frame);
		SetHudResizableRoot(Frame, MinSize);
		WindowChrome = Tree.ConstructWidget<UAcUiWindowFrame>(UAcUiWindowFrame::StaticClass(), TEXT("HousingWindowFrame"));
		WindowChrome->SetTitle(LOCTEXT("WindowTitle", "Housing"));
		Frame->AddChild(WindowChrome);

		UVerticalBox* Root = Tree.ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("HousingRoot"));
		WindowChrome->AddChild(Root);
		HeaderText = AcTextStyle::MakeText(WidgetTree, TEXT("HousingHeader"), FText::GetEmpty(),
			AcTextStyle::EAcTextRole::Body, AcTextStyle::EAcTextSurface::Hud);
		HeaderText->SetAutoWrapText(true);
		Root->AddChildToVerticalBox(HeaderText);
		RulesText = AcTextStyle::MakeText(WidgetTree, TEXT("HousingRules"), FText::GetEmpty(),
			AcTextStyle::EAcTextRole::Caption, AcTextStyle::EAcTextSurface::Hud);
		AcTextStyle::RegisterTextColor(RulesText, AcTextStyle::EAcPaletteRole::TextMuted);
		RulesText->SetAutoWrapText(true);
		if (UVerticalBoxSlot* RulesSlot = Root->AddChildToVerticalBox(RulesText))
		{
			RulesSlot->SetPadding(FMargin(0.0f, 2.0f, 0.0f, 0.0f));
		}
		// What the house asks: a row per requirement under its header.
		UAcUiListRow* Header = UAcUiListRow::MakeHeader(Tree, TEXT("HousingRequirementHeader"), RequirementColumns(),
			{LOCTEXT("RequirementColumn", "Requirement"), LOCTEXT("PaidColumn", "Paid"),
				LOCTEXT("OwedColumn", "Still Needed")});
		if (UVerticalBoxSlot* HeaderSlot = Root->AddChildToVerticalBox(Header))
		{
			HeaderSlot->SetPadding(FMargin(0.0f, 8.0f, 0.0f, 2.0f));
		}
		RequirementList = Tree.ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("HousingRequirements"));
		Root->AddChildToVerticalBox(RequirementList);

		// The payment: a hint, then the staged items and the empty slots a drag lands in.
		PaymentArea = Tree.ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("HousingPaymentArea"));
		if (UVerticalBoxSlot* AreaSlot = Root->AddChildToVerticalBox(PaymentArea))
		{
			AreaSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
			AreaSlot->SetPadding(FMargin(0.0f, 8.0f, 0.0f, 0.0f));
		}
		HintText = AcTextStyle::MakeText(WidgetTree, TEXT("HousingHint"), FText::GetEmpty(),
			AcTextStyle::EAcTextRole::Caption, AcTextStyle::EAcTextSurface::Hud);
		AcTextStyle::RegisterTextColor(HintText, AcTextStyle::EAcPaletteRole::TextMuted);
		HintText->SetAutoWrapText(true);
		if (UVerticalBoxSlot* HintSlot = PaymentArea->AddChildToVerticalBox(HintText))
		{
			HintSlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, 6.0f));
		}
		SlotScroll = Tree.ConstructWidget<UScrollBox>(UScrollBox::StaticClass(), TEXT("HousingPaymentScroll"));
		if (UVerticalBoxSlot* ScrollSlot = PaymentArea->AddChildToVerticalBox(SlotScroll))
		{
			ScrollSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
		}
		SlotGrid = Tree.ConstructWidget<UWrapBox>(UWrapBox::StaticClass(), TEXT("HousingPaymentSlots"));
		SlotGrid->SetExplicitWrapSize(true);
		SlotGrid->SetWrapSize(FMath::Max(static_cast<float>(AcInventoryWidgetParts::DefaultIconSize),
			static_cast<float>(DefaultSize.X) - 40.0f - GAcHousingScrollBarAllowance));
		SlotGrid->SetInnerSlotPadding(FVector2D::ZeroVector);
		SlotScroll->AddChild(SlotGrid);
		StateBlock = Tree.ConstructWidget<UAcUiStateBlock>(UAcUiStateBlock::StaticClass(), TEXT("HousingState"));
		StateBlock->SetVisibility(ESlateVisibility::Collapsed);
		if (UVerticalBoxSlot* StateSlot = Root->AddChildToVerticalBox(StateBlock))
		{
			StateSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
			StateSlot->SetPadding(FMargin(0.0f, 8.0f, 0.0f, 0.0f));
		}

		// The footer's actions: Clear and Buy (Pay), which on a landscape house asks in their place.
		FooterBox = Tree.ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("HousingFooter"));
		Prompt = Tree.ConstructWidget<UAcUiConfirmation>(UAcUiConfirmation::StaticClass(), TEXT("HousingPrompt"));
		FooterBox->AddChild(Prompt);
		Prompt->OnPayloadConfirmed().AddUObject(this, &UAcHousingContextWidget::HandlePromptConfirmed);
		Prompt->OnPayloadDismissed().AddUObject(this, &UAcHousingContextWidget::HandlePromptDismissed);
		UHorizontalBox* Actions = Tree.ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), TEXT("HousingFooterActions"));
		Prompt->AddChild(Actions);
		ClearButton = Tree.ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(), TEXT("HousingClear"));
		ClearButton->SetRole(EAcUiButtonRole::Secondary);
		ClearButton->SetLabel(LOCTEXT("Clear", "Clear"));
		ClearButton->OnPayloadClicked().AddUObject(this, &UAcHousingContextWidget::HandleClearClicked);
		const float BottomPad = AcUiKitStyle::FooterBottomExtra();
		if (UHorizontalBoxSlot* ClearSlot = Actions->AddChildToHorizontalBox(ClearButton))
		{
			ClearSlot->SetPadding(FMargin(0.0f, 0.0f, AcUiKitStyle::ButtonGap(), BottomPad));
			ClearSlot->SetVerticalAlignment(VAlign_Center);
		}
		SubmitButton = Tree.ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(), TEXT("HousingBuy"));
		SubmitButton->SetRole(EAcUiButtonRole::Primary);
		SubmitButton->SetLabel(LOCTEXT("Buy", "Buy"));
		SubmitButton->OnPayloadClicked().AddUObject(this, &UAcHousingContextWidget::HandleSubmitClicked);
		if (UHorizontalBoxSlot* SubmitSlot = Actions->AddChildToHorizontalBox(SubmitButton))
		{
			SubmitSlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, BottomPad));
			SubmitSlot->SetVerticalAlignment(VAlign_Center);
		}
		WindowChrome->SetFooterActions(FooterBox);
	}
	return Super::RebuildWidget();
}

#undef LOCTEXT_NAMESPACE
