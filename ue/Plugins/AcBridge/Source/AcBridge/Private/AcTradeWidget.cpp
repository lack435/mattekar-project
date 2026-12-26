#include "AcTradeWidget.h"

#include "AcGamepadWindow.h"
#include "AcInventoryDomain.h"
#include "AcInventoryDragOperation.h"
#include "AcInventoryHelpers.h"
#include "AcInventoryItemWidget.h"
#include "AcInventoryPackDragOperation.h"
#include "AcInventoryWidgetParts.h"
#include "AcShellGamepad.h"
#include "AcTextStyle.h"
#include "AcTooltipWidget.h"
#include "AcTradeDomain.h"
#include "AcUiInventoryModel.h"
#include "AcUiPanelRegistry.h"
#include "AcUiPresentation.h"
#include "AcUiTheme.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiKitMetrics.h"
#include "Kit/AcUiKitStyle.h"
#include "Kit/AcUiWindowFrame.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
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

#define LOCTEXT_NAMESPACE "MattekarTrade"

static const FName GAcTradeWidgetPanelId(TEXT("Trade"));
/** The registry's sizes when its row is missing (never in practice). */
static const FVector2D GAcTradeFallbackSize(420.0, 520.0);
static const FVector2D GAcTradeFallbackMinimum(340.0, 400.0);
static constexpr float GAcTradeHeadingGap = 6.0f;
static constexpr float GAcTradeSectionGap = 10.0f;
/** A section's plate: its padding (the same accepted or not, so accepting never moves the slots) and edge. */
static constexpr float GAcTradePlatePadding = 6.0f;
static constexpr float GAcTradePlateEdge = 2.0f;
static constexpr float GAcTradePlateRadius = 3.0f;
/** The accepted plate's fill: the positive tone, faint enough that the slots and their art read through it. */
static constexpr float GAcTradeAcceptedFillAlpha = 0.16f;

UAcTradeWidget::UAcTradeWidget(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	HudPanelId = GAcTradeWidgetPanelId;
}

UWidget* UAcTradeWidget::BuildSection(const TCHAR* Prefix, TObjectPtr<UBorder>& OutPlate, TObjectPtr<UTextBlock>& OutTitle,
	TObjectPtr<UTextBlock>& OutAccepted, TObjectPtr<UScrollBox>& OutScroll, TObjectPtr<UWrapBox>& OutGrid)
{
	UWidgetTree& Tree = *WidgetTree;
	OutPlate = Tree.ConstructWidget<UBorder>(UBorder::StaticClass(), *FString::Printf(TEXT("%sSection"), Prefix));
	OutPlate->SetPadding(FMargin(GAcTradePlatePadding));
	OutPlate->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	UVerticalBox* Column = Tree.ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(),
		*FString::Printf(TEXT("%sColumn"), Prefix));
	OutPlate->SetContent(Column);

	UHorizontalBox* Heading = Tree.ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(),
		*FString::Printf(TEXT("%sHeading"), Prefix));
	if (UVerticalBoxSlot* HeadingSlot = Column->AddChildToVerticalBox(Heading))
	{
		HeadingSlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, GAcTradeHeadingGap));
	}
	OutTitle = AcInventoryHelpers::MakeInventoryText(&Tree, *FString::Printf(TEXT("%sTitle"), Prefix), FText::GetEmpty(), 0,
		AcTextStyle::Accent(), AcTextStyle::EAcTextRole::Heading);
	// A long name wraps beside the "Accepted" mark rather than run under it or past the frame; unbroken names
	// (e.g. long player names without spaces) break by character inside the column so Accepted stays visible.
	OutTitle->SetAutoWrapText(true);
	OutTitle->SetWrappingPolicy(ETextWrappingPolicy::AllowPerCharacterWrapping);
	if (UHorizontalBoxSlot* TitleSlot = Heading->AddChildToHorizontalBox(OutTitle))
	{
		TitleSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
		TitleSlot->SetVerticalAlignment(VAlign_Center);
	}
	OutAccepted = AcInventoryHelpers::MakeInventoryText(&Tree, *FString::Printf(TEXT("%sAccepted"), Prefix),
		LOCTEXT("Accepted", "Accepted"), 0, AcTextStyle::Positive(), AcTextStyle::EAcTextRole::Heading);
	OutAccepted->SetVisibility(ESlateVisibility::Collapsed);
	if (UHorizontalBoxSlot* AcceptedSlot = Heading->AddChildToHorizontalBox(OutAccepted))
	{
		AcceptedSlot->SetVerticalAlignment(VAlign_Center);
		AcceptedSlot->SetPadding(FMargin(GAcTradeHeadingGap, 0.0f, 0.0f, 0.0f));
	}

	OutScroll = Tree.ConstructWidget<UScrollBox>(UScrollBox::StaticClass(), *FString::Printf(TEXT("%sScroll"), Prefix));
	OutGrid = Tree.ConstructWidget<UWrapBox>(UWrapBox::StaticClass(), *FString::Printf(TEXT("%sItems"), Prefix));
	OutGrid->SetInnerSlotPadding(FVector2D::ZeroVector);
	OutScroll->AddChild(OutGrid);
	if (UVerticalBoxSlot* GridSlot = Column->AddChildToVerticalBox(OutScroll))
	{
		GridSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
	}
	return OutPlate;
}

TSharedRef<SWidget> UAcTradeWidget::RebuildWidget()
{
	if (!WidgetTree->RootWidget)
	{
		UWidgetTree& Tree = *WidgetTree;
		UCanvasPanel* Canvas = Tree.ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(), TEXT("TradeCanvas"));
		Canvas->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		Tree.RootWidget = Canvas;
		// ADR 0046 P3: the registry gives the window's outer size and its minimum.
		const FAcUiPanelDescriptor* Descriptor = AcUiPanels::FindDescriptor(GAcTradeWidgetPanelId);
		const FVector2D DefaultSize = Descriptor && Descriptor->DefaultSize.X > 0.0
			? Descriptor->DefaultSize : GAcTradeFallbackSize;
		const FVector2D MinSize = Descriptor && Descriptor->MinSize.X > 0.0 ? Descriptor->MinSize : GAcTradeFallbackMinimum;
		Frame = Tree.ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("TradeFrame"));
		Frame->SetWidthOverride(static_cast<float>(DefaultSize.X));
		Frame->SetHeightOverride(static_cast<float>(DefaultSize.Y));
		if (UCanvasPanelSlot* FrameSlot = Canvas->AddChildToCanvas(Frame))
		{
			// Only where the window manager has no placement for it (it docks beside the Inventory).
			FrameSlot->SetAnchors(FAnchors(0.3f, 0.2f));
			FrameSlot->SetAlignment(FVector2D(0.0, 0.0));
			FrameSlot->SetAutoSize(true);
		}
		SetHudLayoutRoot(Frame);
		SetHudResizableRoot(Frame, MinSize);
		WindowChrome = Tree.ConstructWidget<UAcUiWindowFrame>(UAcUiWindowFrame::StaticClass(), TEXT("TradeWindowFrame"));
		WindowChrome->SetTitle(LOCTEXT("WindowTitle", "Trade"));
		Frame->AddChild(WindowChrome);

		UVerticalBox* Body = Tree.ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("TradeBody"));
		WindowChrome->AddChild(Body);
		if (UVerticalBoxSlot* SelfSlot = Body->AddChildToVerticalBox(
			BuildSection(TEXT("TradeSelf"), SelfPlate, SelfTitle, SelfAccepted, SelfScroll, SelfGrid)))
		{
			SelfSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
		}
		if (UVerticalBoxSlot* PartnerSlot = Body->AddChildToVerticalBox(
			BuildSection(TEXT("TradePartner"), PartnerPlate, PartnerTitle, PartnerAccepted, PartnerScroll, PartnerGrid)))
		{
			PartnerSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
			PartnerSlot->SetPadding(FMargin(0.0f, GAcTradeSectionGap, 0.0f, 0.0f));
		}

		// The footer: Clear and Accept.
		UHorizontalBox* Actions = Tree.ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), TEXT("TradeFooterActions"));
		ClearButton = Tree.ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(), TEXT("TradeClear"));
		ClearButton->SetRole(EAcUiButtonRole::Secondary);
		ClearButton->SetLabel(LOCTEXT("Clear", "Clear"));
		ClearButton->OnPayloadClicked().AddUObject(this, &UAcTradeWidget::HandleClearClicked);
		const float BottomPad = AcUiKitStyle::FooterBottomExtra();
		if (UHorizontalBoxSlot* ClearSlot = Actions->AddChildToHorizontalBox(ClearButton))
		{
			ClearSlot->SetPadding(FMargin(0.0f, 0.0f, AcUiKitStyle::ButtonGap(), BottomPad));
			ClearSlot->SetVerticalAlignment(VAlign_Center);
		}
		AcceptButton = Tree.ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(), TEXT("TradeAccept"));
		AcceptButton->SetRole(EAcUiButtonRole::Primary);
		AcceptButton->SetLabel(LOCTEXT("Accept", "Accept"));
		AcceptButton->OnPayloadClicked().AddUObject(this, &UAcTradeWidget::HandleAcceptClicked);
		if (UHorizontalBoxSlot* AcceptSlot = Actions->AddChildToHorizontalBox(AcceptButton))
		{
			AcceptSlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, BottomPad));
			AcceptSlot->SetVerticalAlignment(VAlign_Center);
		}
		WindowChrome->SetFooterActions(Actions);
		ShownSelf.Reset();
		ShownPartner.Reset();
		bShownOpen = false;
	}
	return Super::RebuildWidget();
}

void UAcTradeWidget::NativeConstruct()
{
	Super::NativeConstruct();
	InventoryDomain = Domain ? Domain->GetInventoryDomain() : nullptr;
	if (InventoryDomain)
	{
		InventoryDomain->OnItemIconSizeChanged().RemoveAll(this);
		InventoryDomain->OnItemIconSizeChanged().AddUObject(this, &UAcTradeWidget::HandleItemIconSizeChanged);
	}
	for (UScrollBox* Scroll : {SelfScroll.Get(), PartnerScroll.Get()})
	{
		if (Scroll)
		{
			// A side can fill and overflow as items arrive: the bar's room is kept either way.
			KeepScrollBarRoom(*Scroll);
		}
	}
	// The headings' and plates' colours and the scroll bars follow the theme and contrast.
	AcTextStyle::OnPresentationRefresh().RemoveAll(this);
	AcTextStyle::OnPresentationRefresh().AddWeakLambda(this, [this]() { Refresh(); });
	AcShellGamepad::FollowDevice(*this, [this]() { Refresh(); });
	Refresh();
}

void UAcTradeWidget::NativeDestruct()
{
	AcTextStyle::OnPresentationRefresh().RemoveAll(this);
	if (InventoryDomain)
	{
		InventoryDomain->OnItemIconSizeChanged().RemoveAll(this);
		InventoryDomain = nullptr;
	}
	ClearDropPreview();
	Super::NativeDestruct();
}

int32 UAcTradeWidget::GetSlotIconSize() const
{
	const UAcInventoryDomain* Inventory = Domain ? Domain->GetInventoryDomain() : InventoryDomain.Get();
	return Inventory ? Inventory->GetItemIconSize() : AcInventoryWidgetParts::DefaultIconSize;
}

void UAcTradeWidget::HandleItemIconSizeChanged()
{
	Refresh();
}

bool UAcTradeWidget::NativeSettleMeasure()
{
	// Each side's empty slots fill its item view as this paint lays it out: its columns from the grid's own width (the
	// scroll box keeps its bar's room beside it), its rows from the scroll box's height. A resize refills them.
	FGeometry SelfView;
	FGeometry PartnerView;
	FGeometry SelfItems;
	FGeometry PartnerItems;
	if (!SelfScroll || !PartnerScroll || !SelfGrid || !PartnerGrid || !FindSettleGeometry(*SelfScroll, SelfView) ||
		!FindSettleGeometry(*PartnerScroll, PartnerView) || !FindSettleGeometry(*SelfGrid, SelfItems) ||
		!FindSettleGeometry(*PartnerGrid, PartnerItems))
	{
		return false;
	}
	const FVector2D SelfSize(SelfItems.GetLocalSize().X, SelfView.GetLocalSize().Y);
	const FVector2D PartnerSize(PartnerItems.GetLocalSize().X, PartnerView.GetLocalSize().Y);
	if (SelfSize.Equals(SelfViewSize, 0.5) && PartnerSize.Equals(PartnerViewSize, 0.5))
	{
		return false;
	}
	SelfViewSize = SelfSize;
	PartnerViewSize = PartnerSize;
	Refresh();
	return true;
}

void UAcTradeWidget::SetViewSizeForTesting(const FVector2D& Self, const FVector2D& Partner)
{
	SelfViewSize = Self;
	PartnerViewSize = Partner;
	Refresh();
}

void UAcTradeWidget::Refresh()
{
	const float BottomPad = AcUiKitStyle::FooterBottomExtra();
	if (ClearButton)
	{
		if (UHorizontalBoxSlot* ClearSlot = Cast<UHorizontalBoxSlot>(ClearButton->Slot))
		{
			ClearSlot->SetPadding(FMargin(0.0f, 0.0f, AcUiKitStyle::ButtonGap(), BottomPad));
		}
	}
	if (AcceptButton)
	{
		if (UHorizontalBoxSlot* AcceptSlot = Cast<UHorizontalBoxSlot>(AcceptButton->Slot))
		{
			AcceptSlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, BottomPad));
		}
	}
	const UAcUiInventoryModel* Model = Domain && Domain->GetInventoryDomain() ? Domain->GetInventoryDomain()->GetModel() : nullptr;
	if (!Domain || !Domain->IsWindowShown() || !Model)
	{
		ClearDropPreview();
		SetVisibility(ESlateVisibility::Collapsed);
		bShownOpen = false;
		return;
	}
	// The widget owns a viewport-sized canvas: it stays out of the hit-test path outside the painted frame.
	SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	if (!SelfGrid || !PartnerGrid || !WindowChrome)
	{
		return;
	}
	// An ended trade (the other side or the server closed it) shows here empty, its partner still named, until the
	// player closes the window: the model has no trade then.
	const FAcUiTrade& Trade = Model->GetTrade();
	const FString& PartnerName = Domain->GetPartnerName();
	const bool bHighContrast = AcUiPresentation::IsHighContrast();
	SelfTitle->SetText(LOCTEXT("SelfTitle", "Your Offer"));
	PartnerTitle->SetText(PartnerName.IsEmpty() ? LOCTEXT("PartnerTitleUnnamed", "Their Offer")
		: FText::Format(LOCTEXT("PartnerTitle", "{0}'s Offer"), FText::FromString(PartnerName)));
	for (UTextBlock* Title : {SelfTitle.Get(), PartnerTitle.Get()})
	{
		Title->SetColorAndOpacity(FSlateColor(AcTextStyle::Accent()));
	}
	for (UTextBlock* Mark : {SelfAccepted.Get(), PartnerAccepted.Get()})
	{
		Mark->SetColorAndOpacity(FSlateColor(AcTextStyle::Positive()));
	}
	SelfAccepted->SetVisibility(Trade.bAccepted ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
	PartnerAccepted->SetVisibility(Trade.bPartnerAccepted ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
	ApplyPlate(*SelfPlate, Trade.bAccepted);
	ApplyPlate(*PartnerPlate, Trade.bPartnerAccepted);
	bSelfPlateAccepted = Trade.bAccepted;
	bPartnerPlateAccepted = Trade.bPartnerAccepted;
	for (UScrollBox* Scroll : {SelfScroll.Get(), PartnerScroll.Get()})
	{
		AcUiKitStyle::ApplyScrollBar(*Scroll, bHighContrast, EAcUiSurface::Panel, EAcUiScrollLook::Chain);
	}

	SelfEmptyShown = ApplyGrid(*SelfGrid, SelfPool, SelfEmptyPool, TEXT("TradeSelf"), Trade.SelfItems, SelfViewSize, true);
	PartnerEmptyShown = ApplyGrid(*PartnerGrid, PartnerPool, PartnerEmptyPool, TEXT("TradePartner"), Trade.PartnerItems,
		PartnerViewSize, false);
	ApplyFooter();

	// #2475: a new trade, or a list that changed, lays the window out on its next paint.
	TArray<int64> Self;
	TArray<int64> Partner;
	for (const FAcUiInventoryItem& Item : Trade.SelfItems)
	{
		Self.Add(Item.Iid);
	}
	for (const FAcUiInventoryItem& Item : Trade.PartnerItems)
	{
		Partner.Add(Item.Iid);
	}
	const int32 SlotSize = GetSlotIconSize();
	if (!bShownOpen || Self != ShownSelf || Partner != ShownPartner || SlotSize != ShownSlotSize)
	{
		RequestLayoutSettle();
	}
	bShownOpen = true;
	ShownSlotSize = SlotSize;
	ShownSelf = MoveTemp(Self);
	ShownPartner = MoveTemp(Partner);
}

void UAcTradeWidget::ApplyPlate(UBorder& Plate, bool bAccepted) const
{
	// The accepted side is the offer on the table: its whole section on the positive tone, edged in it.
	const FLinearColor Positive = AcUiTheme::Get().Get(TEXT("color.positive"), AcUiPresentation::IsHighContrast());
	FSlateBrush Brush;
	Brush.DrawAs = ESlateBrushDrawType::RoundedBox;
	Brush.TintColor = FSlateColor(bAccepted ? FLinearColor(Positive.R, Positive.G, Positive.B, GAcTradeAcceptedFillAlpha)
		: FLinearColor::Transparent);
	Brush.OutlineSettings.Width = bAccepted ? GAcTradePlateEdge : 0.0f;
	Brush.OutlineSettings.Color = FSlateColor(bAccepted ? Positive : FLinearColor::Transparent);
	Brush.OutlineSettings.RoundingType = ESlateBrushRoundingType::FixedRadius;
	Brush.OutlineSettings.CornerRadii = FVector4(GAcTradePlateRadius, GAcTradePlateRadius, GAcTradePlateRadius,
		GAcTradePlateRadius);
	Plate.SetBrush(Brush);
}

int32 UAcTradeWidget::ApplyGrid(UWrapBox& Grid, TArray<TObjectPtr<UAcInventoryItemWidget>>& ItemPool,
	TArray<TObjectPtr<UAcUiItemSlot>>& EmptyPool, const TCHAR* Prefix, const TArray<FAcUiInventoryItem>& Items,
	const FVector2D& ViewSize, bool bDropTarget)
{
	UAcInventoryDomain* Inventory = Domain ? Domain->GetInventoryDomain() : nullptr;
	// Pooled and named by place (TradeSelfItem0, ...): tooling reaches a slot by name, and a slot is made once.
	while (ItemPool.Num() < Items.Num())
	{
		ItemPool.Add(CreateWidget<UAcInventoryItemWidget>(this, UAcInventoryItemWidget::StaticClass(),
			*FString::Printf(TEXT("%sItem%d"), Prefix, ItemPool.Num())));
	}
	const int32 SlotSize = GetSlotIconSize();
	for (int32 Index = 0; Index < Items.Num(); ++Index)
	{
		ItemPool[Index]->InitializeTradeItem(Inventory, Items[Index], SlotSize);
	}
	// The Inventory grid's rule: enough empty slots to fill the view, one more past a full one (the scroll bar
	// reaches it), never past the list's room. Before the first paint, one row.
	const int32 Columns = FMath::Max(1, FMath::FloorToInt32((ViewSize.X + 0.5) / SlotSize));
	const int32 Rows = ViewSize.Y > 0.0 ? FMath::Max(1, FMath::FloorToInt32((ViewSize.Y + 0.5) / SlotSize)) : 1;
	const int32 Room = (Domain ? Domain->GetMaxItems() : static_cast<int32>(AC_TRADE_MAX_ITEMS)) - Items.Num();
	const int32 Empty = AcInventoryWidgetParts::EmptyCellCount(Items.Num(), Columns, Rows, Room, false);
	while (EmptyPool.Num() < Empty)
	{
		UAcUiItemSlot* Cell = WidgetTree->ConstructWidget<UAcUiItemSlot>(UAcUiItemSlot::StaticClass(),
			*FString::Printf(TEXT("%sSlotEmpty%d"), Prefix, EmptyPool.Num()));
		Cell->SetTileSize(SlotSize);
		if (bDropTarget)
		{
			Cell->SetDropHandler(FAcUiItemSlotDropHandler::CreateUObject(this, &UAcTradeWidget::HandleDropCellDrop));
		}
		else
		{
			// A well: what they may add lands here; nothing to act on.
			Cell->SetVisibility(ESlateVisibility::HitTestInvisible);
		}
		EmptyPool.Add(Cell);
	}
	// The grid holds the shown slots in order, then the empty ones; a slot already in place stays (no rebuild).
	TArray<UWidget*> Wanted;
	for (int32 Index = 0; Index < Items.Num(); ++Index)
	{
		Wanted.Add(ItemPool[Index]);
	}
	for (int32 Index = 0; Index < Empty; ++Index)
	{
		EmptyPool[Index]->SetTileSize(SlotSize);
		if (bDropTarget)
		{
			UAcTooltipWidget::Apply(EmptyPool[Index], AcShellGamepad::ForDevice(
				LOCTEXT("DropCellTooltip", "Drag an item here from your inventory to offer it."),
				LOCTEXT("DropCellTooltipPad", "Press A on an item in your inventory to offer it.")));
		}
		EmptyPool[Index]->ClearArt();
		Wanted.Add(EmptyPool[Index]);
	}
	bool bSame = Grid.GetChildrenCount() == Wanted.Num();
	for (int32 Index = 0; bSame && Index < Wanted.Num(); ++Index)
	{
		bSame = Grid.GetChildAt(Index) == Wanted[Index];
	}
	if (!bSame)
	{
		Grid.ClearChildren();
		for (UWidget* Child : Wanted)
		{
			if (UWrapBoxSlot* ChildSlot = Grid.AddChildToWrapBox(Child))
			{
				ChildSlot->SetHorizontalAlignment(HAlign_Left);
				ChildSlot->SetVerticalAlignment(VAlign_Top);
			}
		}
	}
	return Empty;
}

void UAcTradeWidget::ApplyFooter()
{
	const UAcUiInventoryModel* Model = Domain->GetInventoryDomain() ? Domain->GetInventoryDomain()->GetModel() : nullptr;
	const FAcUiTrade& Trade = Model->GetTrade();
	const bool bEnded = !Domain->IsTradeOpen();
	const bool bBusy = Domain->IsBusy();
	const bool bEmpty = Trade.SelfItems.IsEmpty() && Trade.PartnerItems.IsEmpty();
	AcceptButton->SetLabel(Trade.bAccepted ? LOCTEXT("Withdraw", "Withdraw Acceptance") : LOCTEXT("Accept", "Accept"));
	AcceptButton->SetRole(Trade.bAccepted ? EAcUiButtonRole::Secondary : EAcUiButtonRole::Primary);
	// Retail's trade button is off while both lists are empty (gmSecureTradeUI state 0xD); ours also while a list holds
	// more than the window shows (never accept what can't be seen).
	const bool bOverflow = Domain->IsOverflowing();
	AcceptButton->SetIsEnabled(!bEnded && !bBusy && (Trade.bAccepted || (!bEmpty && !bOverflow)));
	AcceptButton->SetTooltip(bEnded ? LOCTEXT("NotTrading", "The trade has ended.")
		: bBusy ? LOCTEXT("Busy", "Waiting for the game.")
		: (!Trade.bAccepted && bEmpty) ? LOCTEXT("AcceptEmpty", "Nothing is offered yet.")
		: (!Trade.bAccepted && bOverflow) ? LOCTEXT("AcceptOverflow",
			"More items are offered than this window can show. Clear the trade to go on.")
		: Trade.bAccepted ? LOCTEXT("WithdrawTooltip", "Take back your acceptance.")
		: LOCTEXT("AcceptTooltip", "Accept the trade as it stands. Any change takes both acceptances back."), true);
	ClearButton->SetIsEnabled(!bEnded && !bBusy && !bEmpty);
	ClearButton->SetTooltip(bEnded ? LOCTEXT("NotTrading", "The trade has ended.")
		: bBusy ? LOCTEXT("Busy", "Waiting for the game.")
		: bEmpty ? LOCTEXT("ClearEmpty", "Nothing to clear.")
		: LOCTEXT("ClearTooltip", "Take everything off both sides."), true);
	WindowChrome->SetStatus(Domain->GetStatus(), Domain->GetStatusTone());
}

TArray<int64> UAcTradeWidget::GetShownSelfIids() const
{
	return ShownSelf;
}

TArray<int64> UAcTradeWidget::GetShownPartnerIids() const
{
	return ShownPartner;
}

TArray<int64> UAcTradeWidget::DraggedIids(const UDragDropOperation* Operation) const
{
	if (const UAcInventoryPackDragOperation* PackDrag = Cast<UAcInventoryPackDragOperation>(Operation))
	{
		// #3484: a pack adds what it holds, one item at a time (gmSecureTradeUI::AddItem; an empty pack goes itself).
		// The main pack adds nothing.
		const UAcUiInventoryModel* Model = Domain && Domain->GetInventoryDomain() ? Domain->GetInventoryDomain()->GetModel() : nullptr;
		return Model ? PackDrag->ItemsForSaleOrTrade(*Model) : TArray<int64>();
	}
	const UAcInventoryDragOperation* Drag = Cast<UAcInventoryDragOperation>(Operation);
	if (!Drag)
	{
		return {};
	}
	if (!Drag->SourceIids.IsEmpty())
	{
		return Drag->SourceIids;
	}
	return Drag->PrimaryIid > 0 ? TArray<int64>{Drag->PrimaryIid} : TArray<int64>{};
}

EAcUiItemSlotDrop UAcTradeWidget::DropVerdict(const UDragDropOperation* Operation) const
{
	const TArray<int64> Iids = DraggedIids(Operation);
	if (!Domain)
	{
		return EAcUiItemSlotDrop::None;
	}
	if (Iids.IsEmpty())
	{
		// The main pack (it adds nothing) is refused; another kind of drag shows nothing.
		return Cast<UAcInventoryPackDragOperation>(Operation) ? EAcUiItemSlotDrop::Reject : EAcUiItemSlotDrop::None;
	}
	for (const int64 Iid : Iids)
	{
		FText Reason;
		if (Domain->CanAdd(Iid, Reason))
		{
			return EAcUiItemSlotDrop::Accept;
		}
	}
	return EAcUiItemSlotDrop::Reject;
}

bool UAcTradeWidget::DropOwnedItemsForTooling(const TArray<int64>& Iids)
{
	ClearDropPreview();
	if (!Domain || !Domain->IsWindowShown() || Iids.IsEmpty())
	{
		return false;
	}
	// On an ended trade's window too: refused and kept here, never let fall through to the world (where it would drop
	// the item on the ground).
	Domain->AddItems(Iids);
	return true;
}

TOptional<FText> UAcTradeWidget::GetDoubleClickedItemLabel() const
{
	return IsEffectivelyShown() && Domain && Domain->IsWindowShown()
		? LOCTEXT("GamepadOffer", "Offer") : TOptional<FText>();
}

void UAcTradeWidget::DescribeForGamepad(FAcGamepadWindow& Out)
{
	Out.OpensOn = TEXT("Inventory");
	if (SelfScroll && PartnerScroll)
	{
		Out.Panes = {{SelfScroll->GetCachedWidget()}, {PartnerScroll->GetCachedWidget()}};
	}
	const UAcUiInventoryModel* Model = Domain && Domain->GetInventoryDomain() ? Domain->GetInventoryDomain()->GetModel() : nullptr;
	if (Model && AcceptButton && AcceptButton->GetIsEnabled())
	{
		Out.MainLabel = AcceptButton->GetLabel();
		Out.Main = [this]() { HandleAcceptClicked(*AcceptButton, FAcUiPayload()); };
		// The trade is done once both have accepted.
		Out.bMainHeld = !Model->GetTrade().bAccepted;
	}
	Out.ItemPress = [](const UAcUiItemSlot&)
	{
		// An offered item is only looked at: neither side can take one back out.
		FAcGamepadWindow::FItemPress Press{FText::GetEmpty(), true};
		Press.bOnlyPress = true;
		return Press;
	};
}

bool UAcTradeWidget::TakeDoubleClickedItem(int64 Iid)
{
	if (Iid <= 0 || !IsEffectivelyShown() || !Domain || !Domain->IsWindowShown())
	{
		return false;
	}
	// As a drop of the one item; a refusal stays in this footer.
	DropOwnedItemsForTooling(TArray<int64>{Iid});
	return true;
}

bool UAcTradeWidget::HandleDropCellDrop(UAcUiItemSlot& Cell, UDragDropOperation* Operation, const FVector2D& ScreenPosition)
{
	(void)Cell;
	(void)ScreenPosition;
	return DropOwnedItemsForTooling(DraggedIids(Operation));
}

bool UAcTradeWidget::NativeOnDrop(const FGeometry& InGeometry, const FDragDropEvent& InDragDropEvent,
	UDragDropOperation* InOperation)
{
	const TArray<int64> Iids = DraggedIids(InOperation);
	if (!Iids.IsEmpty() && DropOwnedItemsForTooling(Iids))
	{
		return true;
	}
	// Any item dragged onto the window stays here, whatever it carries: nothing on it lets a drop through to the world.
	if (Cast<UAcInventoryDragOperation>(InOperation) && Domain && Domain->IsWindowShown())
	{
		ClearDropPreview();
		return true;
	}
	return Super::NativeOnDrop(InGeometry, InDragDropEvent, InOperation);
}

bool UAcTradeWidget::NativeOnDragOver(const FGeometry& InGeometry, const FDragDropEvent& InDragDropEvent,
	UDragDropOperation* InOperation)
{
	// A drop anywhere on the window adds to your list: the verdict shows on your first empty slot, where it lands.
	const EAcUiItemSlotDrop Verdict = DropVerdict(InOperation);
	if (SelfEmptyShown > 0 && SelfEmptyPool.IsValidIndex(0))
	{
		UAcInventoryDomain* Inventory = Domain ? Domain->GetInventoryDomain() : nullptr;
		SelfEmptyPool[0]->SetDropFeedback(Verdict, Inventory ? Inventory->ResolveDropVerdictArt(Verdict) : nullptr);
	}
	return Verdict != EAcUiItemSlotDrop::None || Super::NativeOnDragOver(InGeometry, InDragDropEvent, InOperation);
}

void UAcTradeWidget::NativeOnDragLeave(const FDragDropEvent& InDragDropEvent, UDragDropOperation* InOperation)
{
	ClearDropPreview();
	Super::NativeOnDragLeave(InDragDropEvent, InOperation);
}

void UAcTradeWidget::ClearDropPreview()
{
	for (UAcUiItemSlot* Cell : SelfEmptyPool)
	{
		if (Cell)
		{
			Cell->SetDropFeedback(EAcUiItemSlotDrop::None);
		}
	}
}

void UAcTradeWidget::HandleAcceptClicked(UAcUiButton& Button, const FAcUiPayload& Payload)
{
	(void)Button;
	(void)Payload;
	const UAcUiInventoryModel* Model = Domain && Domain->GetInventoryDomain() ? Domain->GetInventoryDomain()->GetModel() : nullptr;
	if (!Model)
	{
		return;
	}
	if (Model->GetTrade().bAccepted)
	{
		Domain->WithdrawAcceptance();
	}
	else
	{
		Domain->Accept();
	}
}

void UAcTradeWidget::HandleClearClicked(UAcUiButton& Button, const FAcUiPayload& Payload)
{
	(void)Button;
	(void)Payload;
	if (Domain)
	{
		Domain->Clear();
	}
}

#undef LOCTEXT_NAMESPACE
