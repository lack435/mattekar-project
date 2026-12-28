#include "AcVendorWidget.h"

#include "AcBridgeInput.h"
#include "AcBridgeSubsystem.h"
#include "AcInventoryDomain.h"
#include "AcInventoryDragOperation.h"
#include "AcInventoryHelpers.h"
#include "AcUiPresentation.h"
#include "AcInventoryPackDragOperation.h"
#include "AcShellGamepad.h"
#include "AcTextStyle.h"
#include "AcTooltipWidget.h"
#include "AcUiPanelRegistry.h"
#include "AcVendorWidgetParts.h"
#include "AcExternalInventoryDragOperation.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiConfirmation.h"
#include "Kit/AcUiCurrency.h"
#include "Kit/AcUiDropdown.h"
#include "Kit/AcUiKitHeading.h"
#include "Kit/AcUiKitMetrics.h"
#include "Kit/AcUiHeadedList.h"
#include "Kit/AcUiListRow.h"
#include "Kit/AcUiStateBlock.h"
#include "Kit/AcUiStepper.h"
#include "Kit/AcUiWindowFrame.h"
#include "Kit/AcUiKitStyle.h"
#include "ac_bridge_protocol.h"

#include "Blueprint/WidgetTree.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/Image.h"
#include "Components/Overlay.h"
#include "Components/OverlaySlot.h"
#include "Components/ScrollBox.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Misc/ScopeExit.h"

#define LOCTEXT_NAMESPACE "MattekarVendor"

using AcInventoryHelpers::MakeInventoryText;

// The gaps between the window's parts, in layout units.
static constexpr float GAcVendorColumnGap = 12.0f;
static constexpr float GAcVendorSectionGap = 8.0f;
static constexpr float GAcVendorHeadingGap = 4.0f;
/** The trade list's tallest: past it the goods take the rest of the room. */
static constexpr float GAcVendorTradeMaxHeight = 196.0f;
/** The trade list's share of the body below its cap (the goods 3 : the trade 2). */
static constexpr float GAcVendorTradeShare = 2.0f / 5.0f;
/** Wider than any footer: a pending question takes all the width the frame gives its actions. */
static constexpr float GAcVendorPromptMinWidth = 4096.0f;
/** A drag's verdict mark on the trade area: retail's item art size. */
static constexpr float GAcVendorDropMarkSize = 32.0f;
/** #1989: the footer prompt's payload key while it asks how many of a stack to sell (the commit's question has none). */
static const FName GAcVendorSellQuantityKey(TEXT("VendorSellQuantity"));

UAcVendorWidget::UAcVendorWidget(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	HudPanelId = TEXT("Vendor");
}

void UAcVendorWidget::SetInventoryDomain(UAcInventoryDomain* InDomain)
{
	Domain = InDomain;
}

void UAcVendorWidget::NativeConstruct()
{
	Super::NativeConstruct();
	BoundModel = Domain ? Domain->GetModel() : nullptr;
	if (BoundModel != nullptr)
	{
		BoundModel->OnVendorChanged.AddUniqueDynamic(this, &UAcVendorWidget::HandleVendorChanged);
		BoundModel->OnOperationResult.AddUniqueDynamic(this, &UAcVendorWidget::HandleOperationResult);
	}
	if (Domain)
	{
		// #8221: the goods' and the trade list's cantrip tiers, as an appraisal or the option changes them.
		Domain->OnLootTiersChanged().RemoveAll(this);
		Domain->OnLootTiersChanged().AddWeakLambda(this, [this]() { ApplyVendor(); });
	}
	ApplyVendor();
	// The trade list's columns follow Text Scale (ArrangePlainRow); the kit controls repaint themselves.
	AcTextStyle::OnPresentationRefresh().RemoveAll(this);
	AcTextStyle::OnPresentationRefresh().AddWeakLambda(this, [this]() { ApplyVendor(); });
}

void UAcVendorWidget::NativeDestruct()
{
	AcTextStyle::OnPresentationRefresh().RemoveAll(this);
	if (BoundModel != nullptr)
	{
		BoundModel->OnVendorChanged.RemoveDynamic(this, &UAcVendorWidget::HandleVendorChanged);
		BoundModel->OnOperationResult.RemoveDynamic(this, &UAcVendorWidget::HandleOperationResult);
	}
	if (Domain)
	{
		Domain->OnLootTiersChanged().RemoveAll(this);
	}
	BoundModel = nullptr;
	Domain = nullptr;
	Super::NativeDestruct();
}

void UAcVendorWidget::NativeTick(const FGeometry& MyGeometry, float InDeltaTime)
{
	Super::NativeTick(MyGeometry, InDeltaTime);
	if (Domain == nullptr)
	{
		return;
	}
	const FAcVendorTransactionStatus Status = Domain->GetVendorTransactionStatus();
	if (static_cast<uint8>(Status.State) != AppliedState || Status.Message != AppliedMessage)
	{
		ApplyVendor();
	}
	WatchSellQuestion();
	if (bHintsGamepad != AcShellGamepad::IsLeading())
	{
		ApplyTradeHint();
	}
	const UAcBridgeSubsystem* Bridge = GetWorld() ? GetWorld()->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	const UAcBridgeInput* Input = Bridge ? Bridge->GetInputSource() : nullptr;
	const bool bSteps = Input && Input->GetGamepadFocus().IsOn();
	if (bSteps || bLineButtonsHidden)
	{
		// The pad steps to a line as one: left and right change its amount and A takes it off. Its free cursor and the
		// mouse press the buttons.
		ShowLineButtons(!bSteps);
	}
}

void UAcVendorWidget::HandleVendorChanged()
{
	ApplyVendor();
}

void UAcVendorWidget::HandleOperationResult(const FAcUiInventoryOperationResult& Result)
{
	if (Result.Action == AC_INVENTORY_ACTION_VENDOR_COMMIT)
	{
		ApplyVendor();
	}
}

void UAcVendorWidget::SetNote(const FText& Text, EAcUiTone Tone)
{
	Note = Text;
	NoteTone = Tone;
}

void UAcVendorWidget::HandleCommitClicked(UAcUiButton& Button, const FAcUiPayload& Payload)
{
	(void)Button;
	(void)Payload;
	if (Domain == nullptr)
	{
		return;
	}
	SetNote(FText::GetEmpty(), EAcUiTone::Normal);
	// A commit that should ask first waits (AwaitingConfirmation): the prompt asks in place.
	Domain->CommitVendorTransaction(false);
	ApplyVendor();
}

void UAcVendorWidget::HandleClearClicked(UAcUiButton& Button, const FAcUiPayload& Payload)
{
	(void)Button;
	(void)Payload;
	SetNote(FText::GetEmpty(), EAcUiTone::Normal);
	if (Domain != nullptr)
	{
		Domain->ClearVendorStage();
	}
	ApplyVendor();
}

void UAcVendorWidget::HandleRowClicked(UAcUiListRow& Row, const FAcUiPayload& Payload)
{
	(void)Row;
	SelectedIid = Payload.Id;
	SetNote(FText::GetEmpty(), EAcUiTone::Normal);
	ApplyVendor();
}

void UAcVendorWidget::HandleRowDoubleClicked(UAcUiListRow& Row, const FAcUiPayload& Payload)
{
	(void)Row;
	SelectedIid = Payload.Id;
	StageRow(Payload);
}

void UAcVendorWidget::HandleRowRightPressed(UAcUiListRow& Row, const FAcUiPayload& Payload)
{
	(void)Row;
	if (Domain != nullptr && Payload.Id > 0)
	{
		Domain->ExamineItem(Payload.Id);
	}
}

void UAcVendorWidget::StageRow(const FAcUiPayload& Payload, int64 Size)
{
	if (Domain == nullptr || BoundModel == nullptr)
	{
		return;
	}
	SetNote(FText::GetEmpty(), EAcUiTone::Normal);
	const TArray<FAcUiVendorStageEntry> Stage = BoundModel->GetVendorStage();
	const FAcUiVendorStageEntry* Staged = Stage.FindByPredicate([&Payload](const FAcUiVendorStageEntry& Entry)
	{
		return Entry.Iid == Payload.Id && !Entry.bSell;
	});
	if (!Staged)
	{
		Domain->StageVendorBuy(Payload.Id, Size);
	}
	else
	{
		// One more on the line, up to what the vendor has and retail's limit for one line.
		const int64 Cap = FMath::Min(Staged->MaximumQuantity, AcVendorMaxLineQuantity);
		if (Staged->Quantity < Cap)
		{
			Domain->AdjustVendorStage(Payload.Id, false, FMath::Min((Staged->Quantity / Size + 1) * Size, Cap));
		}
		else
		{
			SetNote(Staged->Quantity >= AcVendorMaxLineQuantity
				? FText::Format(LOCTEXT("LineLimit", "You can buy at most {0} at a time."),
					FText::AsNumber(AcVendorMaxLineQuantity))
				: LOCTEXT("NoMoreStock", "The vendor has no more of those."), EAcUiTone::Warning);
		}
	}
	ApplyVendor();
}

void UAcVendorWidget::HandleRemoveClicked(UAcUiButton& Button, const FAcUiPayload& Payload)
{
	(void)Button;
	SetNote(FText::GetEmpty(), EAcUiTone::Normal);
	if (Domain != nullptr)
	{
		Domain->UnstageVendorItem(Payload.Id, Payload.Aux != 0);
	}
	ApplyVendor();
}

void UAcVendorWidget::HandleQuantityChanged(UAcUiStepper& Stepper, int32 Value)
{
	const FAcVendorStagedRow* Line = StagedRows.FindByPredicate(
		[&Stepper](const FAcVendorStagedRow& Candidate) { return Candidate.Stepper == &Stepper; });
	if (Domain == nullptr || Line == nullptr || Line->bSell)
	{
		return;
	}
	SetNote(FText::GetEmpty(), EAcUiTone::Normal);
	Domain->AdjustVendorStage(Line->Iid, false, Value);
	ApplyVendor();
}

void UAcVendorWidget::HandlePromptConfirmed(UAcUiConfirmation& Prompt, const FAcUiPayload& Payload)
{
	if (Payload.Key == GAcVendorSellQuantityKey)
	{
		AskedSellName.Reset();
		if (Domain != nullptr)
		{
			Domain->WantStackName(0);
		}
		StageSellQuantity(Payload.Id, Prompt.GetQuantity());
		return;
	}
	if (!bPromptSettling && Domain != nullptr)
	{
		Domain->CommitVendorTransaction(true);
	}
	ApplyVendor();
}

void UAcVendorWidget::HandlePromptDismissed(UAcUiConfirmation& Prompt, const FAcUiPayload& Payload)
{
	(void)Prompt;
	if (Payload.Key == GAcVendorSellQuantityKey)
	{
		// Cancel, Escape, the window closing, or its stack going: nothing is staged.
		AskedSellName.Reset();
		if (Domain != nullptr)
		{
			Domain->WantStackName(0);
		}
		if (!bPromptSettling)
		{
			ApplyVendor();
		}
		return;
	}
	if (bPromptSettling)
	{
		return;
	}
	// Answered no (Cancel, Escape, the window closing): the lists stay, nothing is sent.
	if (Domain != nullptr)
	{
		Domain->CancelVendorConfirmation();
	}
	ApplyVendor();
}

bool UAcVendorWidget::DismissForEscape()
{
	if (IsAskingSellQuantity())
	{
		CommitPrompt->Dismiss();
		return true;
	}
	if (Domain == nullptr || !Domain->CancelVendorConfirmation())
	{
		return false;
	}
	ApplyVendor();
	return true;
}

uint64 UAcVendorWidget::GetCloseBlockingOperation(FText& OutReason) const
{
	if (Domain == nullptr ||
		Domain->GetVendorTransactionStatus().State != EAcVendorTransactionState::Running)
	{
		return 0u;
	}
	OutReason = AcShellGamepad::ForDevice(LOCTEXT("TradeBlocksEscape",
		"Finishing the trade with the vendor. Press Escape again for the menu."),
		LOCTEXT("TradeBlocksBack", "Finishing the trade with the vendor. Press Start for the menu."));
	// Nonzero while one runs: each commit counts on from the last.
	return FMath::Max<uint64>(Domain->GetVendorCommitSerial(), 1u);
}

void UAcVendorWidget::ShowTradeBlocksClose()
{
	ShowCloseBlocked(LOCTEXT("TradeBlocksClose", "Finishing the trade with the vendor."));
}

void UAcVendorWidget::RefreshItemIcons()
{
	ApplyVendor();
}

void UAcVendorWidget::ApplyPrompt(const FAcVendorTransactionStatus& Transaction)
{
	const bool bAwaiting = Transaction.State == EAcVendorTransactionState::AwaitingConfirmation;
	// #1989: "Sell how many" is the window's own question: the trade's state leaves it be, but a commit that
	// asks (from the tooling) takes its place, answered no.
	const bool bAskingSale = IsAskingSellQuantity();
	if (bAwaiting && bAskingSale)
	{
		TGuardValue<bool> Settling(bPromptSettling, true);
		CommitPrompt->Dismiss();
	}
	if (bAwaiting && !CommitPrompt->IsPending() && BoundModel != nullptr)
	{
		// The question is the trade's (the domain's words), asked in place of Clear and the commit.
		const TArray<FAcUiVendorStageEntry> Stage = BoundModel->GetVendorStage();
		const bool bGivesUp = AcInventoryHelpers::VendorSaleGivesUpMarked(Stage);
		const bool bSells = Stage.ContainsByPredicate([](const FAcUiVendorStageEntry& Entry) { return Entry.bSell; });
		const bool bBuys = Stage.ContainsByPredicate([](const FAcUiVendorStageEntry& Entry) { return !Entry.bSell; });
		CommitPrompt->SetCancelLabel(bGivesUp ? LOCTEXT("Keep", "Keep") : LOCTEXT("Cancel", "Cancel"));
		CommitPrompt->Ask(FText::FromString(Transaction.Message), AcVendorWidgetParts::CommitLabel(bSells, bBuys),
			bGivesUp ? EAcUiButtonRole::Destructive : EAcUiButtonRole::Primary, FAcUiPayload(), EAcUiClaim::Confirmation);
		// As wide as the footer allows (the frame holds it to the footer's width).
		FooterBox->SetMinDesiredWidth(GAcVendorPromptMinWidth);
	}
	else if (!bAwaiting && CommitPrompt->IsPending() && !bAskingSale)
	{
		// The trade stopped waiting (answered from the tooling, the lists cleared, the session
		// ended): the prompt goes without answering again.
		TGuardValue<bool> Settling(bPromptSettling, true);
		CommitPrompt->Dismiss();
	}
	if (!CommitPrompt->IsPending())
	{
		FooterBox->ClearMinDesiredWidth();
	}
}

void UAcVendorWidget::ApplyFooter(const FAcVendorTransactionStatus& Transaction, bool bAffordable, bool bBuying)
{
	if (Transaction.State == EAcVendorTransactionState::Running)
	{
		// No progress line; why a close waits (ShowCloseBlocked) stays while the trade runs.
		return;
	}
	if (Transaction.State == EAcVendorTransactionState::AwaitingConfirmation || IsAskingSellQuantity())
	{
		// The question has the footer to itself.
		WindowChrome->SetStatus(FText::GetEmpty());
		return;
	}
	const bool bMessage = !Transaction.Message.IsEmpty();
	if (Transaction.State == EAcVendorTransactionState::Failed && bMessage)
	{
		// A sale the vendor only partly took is a warning: some of it went.
		WindowChrome->SetStatus(FText::FromString(Transaction.Message),
			Transaction.bPartly ? EAcUiTone::Warning : EAcUiTone::Negative);
	}
	else if (Transaction.State == EAcVendorTransactionState::Idle && bMessage)
	{
		// Part of a stack being split off for the sell list says so plainly; otherwise it is a refusal
		// before anything was sent (a split that failed, a close the client refused).
		const bool bSplitting = Domain != nullptr && Domain->IsVendorSplitSalePending();
		WindowChrome->SetStatus(FText::FromString(Transaction.Message),
			bSplitting ? EAcUiTone::Normal : EAcUiTone::Warning);
	}
	else if (!Note.IsEmpty())
	{
		WindowChrome->SetStatus(Note, NoteTone);
	}
	else if (bBuying && !bAffordable)
	{
		WindowChrome->SetStatus(LOCTEXT("NotEnoughMoney", "You don't have enough money."), EAcUiTone::Warning);
	}
	else if (Transaction.State == EAcVendorTransactionState::Completed && bMessage)
	{
		// The game says nothing of a trade: the footer names it whole ("Sold 12 items for 3,420 pyreals.").
		WindowChrome->SetStatus(FText::FromString(Transaction.Message), EAcUiTone::Positive);
	}
	else
	{
		WindowChrome->SetStatus(FText::GetEmpty());
	}
}

void UAcVendorWidget::ApplyVendor()
{
	// A line's remove button unstages inside Slate's routing of its click, and the trade list then
	// takes out and adds back the pooled line rows under that path (#1928).
	if (ContentRebuild.DeferWhileRoutingInput(*this, [this]() { ApplyVendor(); }))
	{
		return;
	}
	const float BottomPad = AcUiKitStyle::FooterBottomExtra();
	if (ClearButton != nullptr)
	{
		if (UHorizontalBoxSlot* ClearSlot = Cast<UHorizontalBoxSlot>(ClearButton->Slot))
		{
			ClearSlot->SetPadding(FMargin(0.0f, 0.0f, AcUiKitStyle::ButtonGap(), BottomPad));
		}
	}
	if (CommitButton != nullptr)
	{
		if (UHorizontalBoxSlot* CommitSlot = Cast<UHorizontalBoxSlot>(CommitButton->Slot))
		{
			CommitSlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, BottomPad));
		}
	}
	// The theme's scroll bar, its width included (#7636): a presentation refresh lands here.
	for (UScrollBox* Scroll : {StockList.Get(), TradeScroll.Get()})
	{
		if (Scroll)
		{
			AcUiKitStyle::ApplyScrollBar(*Scroll, AcUiPresentation::IsHighContrast(), EAcUiSurface::Panel,
				EAcUiScrollLook::Chain);
		}
	}
	// #2475: the next paint lays the change out (a question or a footer line changes the body's height).
	RequestLayoutSettle();
	const FAcVendorTransactionStatus Transaction =
		Domain != nullptr ? Domain->GetVendorTransactionStatus() : FAcVendorTransactionStatus{};
	const bool bWasRunning = AppliedState == static_cast<uint8>(EAcVendorTransactionState::Running);
	AppliedState = static_cast<uint8>(Transaction.State);
	AppliedMessage = Transaction.Message;
	if (BoundModel == nullptr || Frame == nullptr || WindowChrome == nullptr || CommitPrompt == nullptr)
	{
		SetVisibility(ESlateVisibility::Collapsed);
		return;
	}
	const FAcUiVendor Vendor = BoundModel->GetVendor();
	SetVisibility(Vendor.bActive ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
	if (!Vendor.bActive)
	{
		// The session ended: its question, note and picked row go with it.
		if (IsAskingSellQuantity())
		{
			TGuardValue<bool> Settling(bPromptSettling, true);
			CommitPrompt->Dismiss();
		}
		ApplyPrompt(FAcVendorTransactionStatus{});
		ClearDropPreview();
		SetNote(FText::GetEmpty(), EAcUiTone::Normal);
		SelectedIid = 0;
		// The category is remembered for this vendor only.
		ChosenCategory = AcVendorWidgetParts::AllCategoryKey;
		return;
	}
	const bool bRunning = Transaction.State == EAcVendorTransactionState::Running;
	if (bRunning && !bWasRunning)
	{
		// A commit started (here or from the tooling): what the footer said before is done with.
		WindowChrome->SetStatus(FText::GetEmpty());
	}
	NameText->SetText(FText::FromString(Vendor.VendorName));
	AcVendorWidgetParts::MarkEliding(*NameText);
	NameText->SetVisibility(Vendor.VendorName.IsEmpty()
		? ESlateVisibility::Hidden : ESlateVisibility::HitTestInvisible);
	ApplyCurrency(*Purse, Vendor.AvailableCurrency, false, Vendor);

	// For sale: the vendor's stock, then what it bought back (retail's one Items list).
	// The player's items are sold from the Inventory (#2403), so the window lists only the goods.
	TArray<FAcUiVendorItem> ForSale;
	if (Vendor.bComplete)
	{
		ForSale = BoundModel->GetVendorStock();
		ForSale.Append(BoundModel->GetRecentlySold());
	}
	// The chosen category's goods (#2403); recently sold ones are filtered as the stock is.
	ApplyListRows(Vendor, FilterByCategory(Vendor, ForSale));
	if (!Vendor.bComplete)
	{
		StockState->SetState(EAcUiStateKind::Loading, LOCTEXT("Loading", "Getting the vendor's goods..."), FText::GetEmpty());
	}
	else if (ForSale.IsEmpty())
	{
		StockState->SetState(EAcUiStateKind::Empty, LOCTEXT("NothingForSale", "This vendor has nothing for sale."),
			FText::GetEmpty());
	}
	StockState->SetVisibility(!Vendor.bComplete || ForSale.IsEmpty()
		? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);

	const TArray<FAcUiVendorStageEntry> Stage = BoundModel->GetVendorStage();
	ApplyStagedRows(Vendor, Stage);
	const bool bSells = Stage.ContainsByPredicate([](const FAcUiVendorStageEntry& Entry) { return Entry.bSell; });
	const bool bBuys = Stage.ContainsByPredicate([](const FAcUiVendorStageEntry& Entry) { return !Entry.bSell; });
	const int64 Buying = BoundModel->GetVendorBuyTotal();
	const int64 Selling = BoundModel->GetVendorSellTotal();
	// A sale pays pyreals: it pays for a purchase only where the vendor takes pyreals too.
	const int64 Spendable = Vendor.bAlternateCurrency ? Vendor.AvailableCurrency
		: Vendor.AvailableCurrency + FMath::Min(Selling, MAX_int64 - Vendor.AvailableCurrency);
	const bool bAffordable = Buying <= Spendable;
	ApplyCurrency(*SellTotal, Selling, true, Vendor);
	ApplyCurrency(*BuyTotal, Buying, false, Vendor);
	BuyTotal->SetTone(bAffordable ? EAcUiTone::Normal : EAcUiTone::Warning);
	// Each total in the trade list's header while its list has lines.
	SellTotalGroup->SetVisibility(bSells ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
	BuyTotalGroup->SetVisibility(bBuys ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
	TradeState->SetVisibility(Stage.IsEmpty() ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);

	CommitButton->SetLabel(AcVendorWidgetParts::CommitLabel(bSells, bBuys));
	const bool bSplitting = Domain != nullptr && Domain->IsVendorSplitSalePending();
	CommitButton->SetIsEnabled(Vendor.bComplete && !Stage.IsEmpty() && !bRunning && !bSplitting && bAffordable);
	ClearButton->SetIsEnabled(!Stage.IsEmpty() && !bRunning);
	ApplyPrompt(Transaction);
	ApplyFooter(Transaction, bAffordable, bBuys);
}

UWidget* UAcVendorWidget::BuildGoods()
{
	UWidgetTree& Tree = *WidgetTree;
	UVerticalBox* Column = Tree.ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("VendorStockColumn"));
	// The heading row: "For sale", then the category filter (#2403) at its end.
	UHorizontalBox* HeadingRow = Tree.ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), TEXT("VendorStockHeadingRow"));
	if (UVerticalBoxSlot* HeadingSlot = Column->AddChildToVerticalBox(HeadingRow))
	{
		HeadingSlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, GAcVendorHeadingGap));
	}
	UTextBlock* Heading = MakeInventoryText(&Tree, TEXT("VendorStockHeading"), LOCTEXT("ForSale", "For Sale"), 0,
		AcTextStyle::Accent(), AcTextStyle::EAcTextRole::Heading);
	if (UHorizontalBoxSlot* TitleSlot = HeadingRow->AddChildToHorizontalBox(Heading))
	{
		TitleSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
		TitleSlot->SetVerticalAlignment(VAlign_Center);
	}
	// #8689: ACUI's heading marker and line (05_controls.md "Headings and rules").
	AcUiKitHeading::Dress(Tree, *HeadingRow, *Heading);
	CategoryDropdown =Tree.ConstructWidget<UAcUiDropdown>(UAcUiDropdown::StaticClass(), TEXT("VendorCategory"));
	// #8689: ACUI 05_controls uses the green dropdown set for the vendor's category filter.
	CategoryDropdown->SetSkinFamilies(FName(TEXT("drop_green")), FName(TEXT("drop_green_list")),
		FName(TEXT("drop_green_row")));
	CategoryDropdown->SetAccessibleLabel(LOCTEXT("CategoryLabel", "Show Category"));
	CategoryDropdown->SetOptions(AcVendorWidgetParts::PresentCategories({}));
	CategoryDropdown->OnDropdownKeyChanged().AddUObject(this, &UAcVendorWidget::HandleCategoryChanged);
	if (UHorizontalBoxSlot* CategorySlot = HeadingRow->AddChildToHorizontalBox(CategoryDropdown))
	{
		CategorySlot->SetVerticalAlignment(VAlign_Center);
		CategorySlot->SetPadding(FMargin(GAcVendorColumnGap, 0.0f, 0.0f, 0.0f));
	}
	UAcUiListRow* Header = UAcUiListRow::MakeHeader(Tree, TEXT("VendorStockHeader"), AcVendorWidgetParts::ListColumns(),
		{FText::GetEmpty(), LOCTEXT("ItemColumn", "Item"), LOCTEXT("PriceColumn", "Price")});
	StockList = Tree.ConstructWidget<UScrollBox>(UScrollBox::StaticClass(), TEXT("VendorStockList"));
	StockList->SetScrollbarThickness(FVector2D(AcUiKitStyle::ScrollBarThickness()));
	// #8779: the header stands over the goods, inside their list_box under ACUI, following the bar there (#8689 F04).
	UAcUiHeadedList* Area = UAcUiHeadedList::Make(Tree, TEXT("VendorStockArea"), *Header, *StockList, 2.0f, false);
	if (UVerticalBoxSlot* AreaSlot = Column->AddChildToVerticalBox(Area))
	{
		AreaSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
	}
	StockState = Tree.ConstructWidget<UAcUiStateBlock>(UAcUiStateBlock::StaticClass(), TEXT("VendorStockState"));
	Area->AddOverlay(*StockState);
	return Column;
}

void UAcVendorWidget::ApplyTradeHint()
{
	bHintsGamepad = AcShellGamepad::IsLeading();
	if (!TradeState)
	{
		return;
	}
	if (bHintsGamepad)
	{
		TradeState->SetState(EAcUiStateKind::Empty,
			LOCTEXT("TradeEmptyGamepad", "Press A on an item for sale to add it, then Y to buy."),
			LOCTEXT("TradeEmptyDetailGamepad",
				"To sell, press A on items in your inventory (for a stack, choose how many), then hold Y."));
		return;
	}
	// A double-click only puts an item on the Buying or Selling list; the trade button completes the trade (#7166).
	TradeState->SetState(EAcUiStateKind::Empty,
		LOCTEXT("TradeEmpty", "Double-click an item for sale to add it, then select Buy."),
		LOCTEXT("TradeEmptyDetail",
			"To sell, drag items here from your inventory or double-click them there (for a stack, choose how many and "
			"select Add to Sale), then select Sell."));
}

UWidget* UAcVendorWidget::BuildTrade()
{
	UWidgetTree& Tree = *WidgetTree;
	// The window's bottom part at a fixed height (NativeSettleMeasure): its header and totals stay put, and
	// its lines scroll under them, so staging never moves the goods.
	TradeBox = Tree.ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("VendorTrade"));
	TradeBox->SetHeightOverride(GAcVendorTradeMaxHeight);
	UVerticalBox* Section = Tree.ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("VendorTradeSection"));
	TradeBox->AddChild(Section);

	// The header: its title, then what the sale pays and what the purchase costs.
	UHorizontalBox* Header = Tree.ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), TEXT("VendorTradeHeader"));
	if (UVerticalBoxSlot* HeaderSlot = Section->AddChildToVerticalBox(Header))
	{
		HeaderSlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, GAcVendorHeadingGap));
	}
	UTextBlock* Title = MakeInventoryText(&Tree, TEXT("VendorTradeTitle"), LOCTEXT("TradeTitle", "Trade"), 0,
		AcTextStyle::Accent(), AcTextStyle::EAcTextRole::Heading);
	if (UHorizontalBoxSlot* TitleSlot = Header->AddChildToHorizontalBox(Title))
	{
		TitleSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
		TitleSlot->SetVerticalAlignment(VAlign_Center);
	}
	AcUiKitHeading::Dress(Tree, *Header, *Title);
	const auto MakeTotal = [&Tree, Header](const TCHAR* Name, const FText& Label, const TCHAR* TotalName,
		TObjectPtr<UAcUiCurrency>& OutTotal, float TrailingPadding)
	{
		UHorizontalBox* Group = Tree.ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), FName(Name));
		if (UHorizontalBoxSlot* GroupSlot = Header->AddChildToHorizontalBox(Group))
		{
			GroupSlot->SetVerticalAlignment(VAlign_Center);
			GroupSlot->SetPadding(FMargin(GAcVendorColumnGap, 0.0f, TrailingPadding, 0.0f));
		}
		UTextBlock* Text = MakeInventoryText(&Tree, FName(FString(Name) + TEXT("Label")), Label, 0, AcTextStyle::TextMuted());
		if (UHorizontalBoxSlot* LabelSlot = Group->AddChildToHorizontalBox(Text))
		{
			LabelSlot->SetVerticalAlignment(VAlign_Center);
			LabelSlot->SetPadding(FMargin(0.0f, 0.0f, 6.0f, 0.0f));
		}
		OutTotal = Tree.ConstructWidget<UAcUiCurrency>(UAcUiCurrency::StaticClass(), FName(TotalName));
		if (UHorizontalBoxSlot* TotalSlot = Group->AddChildToHorizontalBox(OutTotal))
		{
			TotalSlot->SetVerticalAlignment(VAlign_Center);
		}
		return Group;
	};
	SellTotalGroup = MakeTotal(TEXT("VendorSellTotalGroup"), LOCTEXT("YouGet", "You Get"), TEXT("VendorSellTotal"),
		SellTotal, 0.0f);
	// The last total ends where the lines' prices do.
	BuyTotalGroup = MakeTotal(TEXT("VendorBuyTotalGroup"), LOCTEXT("YouPay", "You Pay"), TEXT("VendorBuyTotal"),
		BuyTotal, AcUiKitMetrics::ListRowPaddingX);

	UOverlay* Area = Tree.ConstructWidget<UOverlay>(UOverlay::StaticClass(), TEXT("VendorTradeArea"));
	if (UVerticalBoxSlot* AreaSlot = Section->AddChildToVerticalBox(Area))
	{
		AreaSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
	}
	TradeScroll = Tree.ConstructWidget<UScrollBox>(UScrollBox::StaticClass(), TEXT("VendorTradeScroll"));
	TradeScroll->SetScrollbarThickness(FVector2D(AcUiKitStyle::ScrollBarThickness()));
	TradeScroll->SetConsumeMouseWheel(EConsumeMouseWheel::WhenScrollingPossible);
	if (UOverlaySlot* ScrollSlot = Area->AddChildToOverlay(TradeScroll))
	{
		ScrollSlot->SetHorizontalAlignment(HAlign_Fill);
		ScrollSlot->SetVerticalAlignment(VAlign_Fill);
	}
	TradeList = Tree.ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("VendorTradeList"));
	TradeScroll->AddChild(TradeList);
	TradeState = Tree.ConstructWidget<UAcUiStateBlock>(UAcUiStateBlock::StaticClass(), TEXT("VendorTradeState"));
	ApplyTradeHint();
	if (UOverlaySlot* StateSlot = Area->AddChildToOverlay(TradeState))
	{
		StateSlot->SetHorizontalAlignment(HAlign_Fill);
		StateSlot->SetVerticalAlignment(VAlign_Top);
	}
	// A drag's verdict over the window, on top of the trade list: retail's accept ring or reject slash.
	USizeBox* MarkBox = Tree.ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("VendorDropVerdictBox"));
	MarkBox->SetWidthOverride(GAcVendorDropMarkSize);
	MarkBox->SetHeightOverride(GAcVendorDropMarkSize);
	MarkBox->SetVisibility(ESlateVisibility::HitTestInvisible);
	DropVerdict = Tree.ConstructWidget<UImage>(UImage::StaticClass(), TEXT("VendorDropVerdict"));
	DropVerdict->SetVisibility(ESlateVisibility::Collapsed);
	MarkBox->AddChild(DropVerdict);
	if (UOverlaySlot* MarkSlot = Area->AddChildToOverlay(MarkBox))
	{
		MarkSlot->SetHorizontalAlignment(HAlign_Center);
		MarkSlot->SetVerticalAlignment(VAlign_Center);
	}
	return TradeBox;
}

bool UAcVendorWidget::NativeSettleMeasure()
{
	FGeometry BodyGeometry;
	if (!Body || !TradeBox || !FindSettleGeometry(*Body, BodyGeometry))
	{
		return false;
	}
	const float Room = static_cast<float>(BodyGeometry.GetLocalSize().Y) - GAcVendorSectionGap;
	if (Room <= 0.0f)
	{
		return false;
	}
	// The goods take the rest; staging, a line's removal or a commit never moves them.
	const float Height = FMath::RoundToFloat(FMath::Min(GAcVendorTradeMaxHeight, Room * GAcVendorTradeShare));
	if (FMath::IsNearlyEqual(TradeBox->GetHeightOverride(), Height, 0.5f))
	{
		return false;
	}
	TradeBox->SetHeightOverride(Height);
	return true;
}

UWidget* UAcVendorWidget::BuildFooterActions()
{
	UWidgetTree& Tree = *WidgetTree;
	// The commit asks in place of these buttons (a Confirmation claim while it asks).
	// The footer's actions: while the commit asks, the question takes the footer's width (it wraps
	// there); otherwise the buttons keep to their own.
	FooterBox = Tree.ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("VendorFooter"));
	CommitPrompt = Tree.ConstructWidget<UAcUiConfirmation>(UAcUiConfirmation::StaticClass(), TEXT("VendorCommitPrompt"));
	FooterBox->AddChild(CommitPrompt);
	CommitPrompt->OnPayloadConfirmed().AddUObject(this, &UAcVendorWidget::HandlePromptConfirmed);
	CommitPrompt->OnPayloadDismissed().AddUObject(this, &UAcVendorWidget::HandlePromptDismissed);
	UHorizontalBox* Actions = Tree.ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), TEXT("VendorFooterActions"));
	CommitPrompt->AddChild(Actions);
	ClearButton = Tree.ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(), TEXT("VendorClear"));
	ClearButton->SetRole(EAcUiButtonRole::Secondary);
	ClearButton->SetLabel(LOCTEXT("Clear", "Clear"));
	ClearButton->OnPayloadClicked().AddUObject(this, &UAcVendorWidget::HandleClearClicked);
	const float BottomPad = AcUiKitStyle::FooterBottomExtra();
	if (UHorizontalBoxSlot* ClearSlot = Actions->AddChildToHorizontalBox(ClearButton))
	{
		ClearSlot->SetPadding(FMargin(0.0f, 0.0f, AcUiKitStyle::ButtonGap(), BottomPad));
		ClearSlot->SetVerticalAlignment(VAlign_Center);
	}
	CommitButton = Tree.ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(), TEXT("VendorCommit"));
	CommitButton->SetRole(EAcUiButtonRole::Primary);
	CommitButton->SetLabel(AcVendorWidgetParts::CommitLabel(false, true));
	CommitButton->OnPayloadClicked().AddUObject(this, &UAcVendorWidget::HandleCommitClicked);
	if (UHorizontalBoxSlot* CommitSlot = Actions->AddChildToHorizontalBox(CommitButton))
	{
		CommitSlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, BottomPad));
		CommitSlot->SetVerticalAlignment(VAlign_Center);
	}
	return FooterBox;
}

TSharedRef<SWidget> UAcVendorWidget::RebuildWidget()
{
	if (WidgetTree->RootWidget == nullptr)
	{
		UWidgetTree& Tree = *WidgetTree;
		UCanvasPanel* Canvas = Tree.ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(), TEXT("VendorRootCanvas"));
		Canvas->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		Tree.RootWidget = Canvas;
		// ADR 0046 P3-18: the registry gives the window's outer size and its minimum.
		const FAcUiPanelDescriptor* Descriptor = AcUiPanels::FindDescriptor(TEXT("Vendor"));
		const FVector2D DefaultSize = Descriptor != nullptr && Descriptor->DefaultSize.X > 0.0
			? Descriptor->DefaultSize : FVector2D(840.0, 620.0);
		const FVector2D MinSize = Descriptor != nullptr && Descriptor->MinSize.X > 0.0
			? Descriptor->MinSize : DefaultSize;
		Frame = Tree.ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("VendorFrame"));
		Frame->SetWidthOverride(static_cast<float>(DefaultSize.X));
		Frame->SetHeightOverride(static_cast<float>(DefaultSize.Y));
		if (UCanvasPanelSlot* FrameSlot = Canvas->AddChildToCanvas(Frame))
		{
			// The undocked frame can fill a small viewport. Center it across and keep its title in reach.
			FrameSlot->SetAnchors(FAnchors(0.5f, 0.0f));
			FrameSlot->SetAlignment(FVector2D(0.5, 0.0));
			FrameSlot->SetAutoSize(true);
		}
		SetHudLayoutRoot(Frame);
		SetHudResizableRoot(Frame, MinSize);
		// The kit's frame carries the fixed title, the close (the session's end through the client),
		// the footer's status line and the footer's actions; the panel adopts it and drags by its title.
		WindowChrome = Tree.ConstructWidget<UAcUiWindowFrame>(UAcUiWindowFrame::StaticClass(), TEXT("VendorWindowFrame"));
		WindowChrome->SetTitle(LOCTEXT("WindowTitle", "Vendor"));
		Frame->AddChild(WindowChrome);
		UVerticalBox* Root = Tree.ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("VendorRoot"));
		WindowChrome->AddChild(Root);

		// The vendor's name (as the game spells it) and the player's purse.
		UHorizontalBox* Top = Tree.ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), TEXT("VendorTop"));
		if (UVerticalBoxSlot* TopSlot = Root->AddChildToVerticalBox(Top))
		{
			TopSlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, GAcVendorSectionGap));
		}
		NameText = MakeInventoryText(&Tree, TEXT("VendorName"), FText::GetEmpty(), 0, AcTextStyle::Text(),
			AcTextStyle::EAcTextRole::Body);
		if (UHorizontalBoxSlot* NameSlot = Top->AddChildToHorizontalBox(NameText))
		{
			NameSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
			NameSlot->SetVerticalAlignment(VAlign_Center);
		}
		UTextBlock* PurseLabel = MakeInventoryText(&Tree, TEXT("VendorPurseLabel"), LOCTEXT("YouHave", "You Have"), 0,
			AcTextStyle::TextMuted());
		if (UHorizontalBoxSlot* LabelSlot = Top->AddChildToHorizontalBox(PurseLabel))
		{
			LabelSlot->SetVerticalAlignment(VAlign_Center);
			LabelSlot->SetPadding(FMargin(GAcVendorColumnGap, 0.0f, 6.0f, 0.0f));
		}
		Purse = Tree.ConstructWidget<UAcUiCurrency>(UAcUiCurrency::StaticClass(), TEXT("VendorPurse"));
		if (UHorizontalBoxSlot* PurseSlot = Top->AddChildToHorizontalBox(Purse))
		{
			PurseSlot->SetVerticalAlignment(VAlign_Center);
		}

		// The goods over the trade list, full width; the trade list takes its share of this room.
		Body = Tree.ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("VendorBody"));
		if (UVerticalBoxSlot* BodySlot = Root->AddChildToVerticalBox(Body))
		{
			BodySlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
		}
		if (UVerticalBoxSlot* GoodsSlot = Body->AddChildToVerticalBox(BuildGoods()))
		{
			GoodsSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
		}
		if (UVerticalBoxSlot* TradeSlot = Body->AddChildToVerticalBox(BuildTrade()))
		{
			TradeSlot->SetPadding(FMargin(0.0f, GAcVendorSectionGap, 0.0f, 0.0f));
		}
		WindowChrome->SetFooterActions(BuildFooterActions());
	}
	return Super::RebuildWidget();
}

bool UAcVendorWidget::NativeOnDrop(const FGeometry& InGeometry,
	const FDragDropEvent& InDragDropEvent, UDragDropOperation* InOperation)
{
	(void)InGeometry;
	(void)InDragDropEvent;
	ClearDropPreview();
	if (const UAcInventoryPackDragOperation* PackDrag = Cast<UAcInventoryPackDragOperation>(InOperation))
	{
		// #3484: a pack puts what it holds on the sell list, each whole (gmVendorUI::AddItem; an empty pack goes
		// itself). The main pack is never sold from: the drop ends here.
		const TArray<int64> Iids = BoundModel ? PackDrag->ItemsForSaleOrTrade(*BoundModel) : TArray<int64>();
		if (!Iids.IsEmpty())
		{
			StageSellDrop(Iids, true);
		}
		return true;
	}
	const UAcInventoryDragOperation* Drag = Cast<UAcInventoryDragOperation>(InOperation);
	if (Drag == nullptr)
	{
		return false;
	}
	StageSellDrop(Drag->SourceIids);
	return true;
}

TOptional<FText> UAcVendorWidget::GetDoubleClickedItemLabel() const
{
	return IsEffectivelyShown() && BoundModel && BoundModel->GetVendor().bActive
		? LOCTEXT("GamepadSell", "Sell") : TOptional<FText>();
}

bool UAcVendorWidget::TakeDoubleClickedItem(int64 Iid)
{
	const FAcUiVendor Vendor = BoundModel != nullptr ? BoundModel->GetVendor() : FAcUiVendor{};
	if (Iid <= 0 || !IsEffectivelyShown() || !Vendor.bActive)
	{
		return false;
	}
	// Review S1 (a Mattekar extension): as a drop of the one item; a refusal stays in this footer.
	StageSellDrop(TArray<int64>{Iid});
	return true;
}

bool UAcVendorWidget::IsAskingSellQuantity() const
{
	return CommitPrompt && CommitPrompt->IsPending() && CommitPrompt->GetPayload().Key == GAcVendorSellQuantityKey;
}

int64 UAcVendorWidget::FindSellableCount(int64 Iid) const
{
	FAcUiVendorItem Offer;
	if (!BoundModel || !BoundModel->GetVendor().bActive || !BoundModel->FindVendorItem(Iid, true, Offer) ||
		!BoundModel->CanStageVendorItem(Iid, true))
	{
		return 0;
	}
	return BoundModel->IsStagedForSale(Iid) ? 0 : Offer.MaximumQuantity;
}

void UAcVendorWidget::AskSellQuantity(int64 Iid, int64 Count, const FString& Name)
{
	if (!CommitPrompt || !FooterBox)
	{
		return;
	}
	SetNote(FText::GetEmpty(), EAcUiTone::Normal);
	AskedSellName = Name;
	if (Domain)
	{
		// The stack's plural (the client's), once the world-name query has it, as Take Some asks (#2301).
		Domain->WantStackName(Iid);
	}
	FAcUiPayload Payload;
	Payload.Key = GAcVendorSellQuantityKey;
	Payload.Id = Iid;
	const int32 Maximum = static_cast<int32>(FMath::Clamp<int64>(Count, 1, MAX_int32));
	CommitPrompt->SetCancelLabel(LOCTEXT("Cancel", "Cancel"));
	// All of it by default: a whole stack is the common sale, and Enter keeps it one keystroke.
	CommitPrompt->AskQuantity(MakeSellQuestion(Iid), LOCTEXT("AddToSale", "Add to Sale"), 1, Maximum, Maximum,
		LOCTEXT("QuantityName", "quantity"), EAcUiButtonRole::Primary, Payload, EAcUiClaim::Confirmation);
	FooterBox->SetMinDesiredWidth(GAcVendorPromptMinWidth);
	ApplyVendor();
}

FText UAcVendorWidget::MakeSellQuestion(int64 Iid) const
{
	const FString Plural = Domain ? Domain->FindStackPluralName(Iid) : FString();
	const FString& Name = !Plural.IsEmpty() ? Plural : AskedSellName;
	return Name.IsEmpty() ? LOCTEXT("SellHowManyUnnamed", "Sell how many of that stack?")
		: FText::Format(LOCTEXT("SellHowMany", "Sell how many {0}?"), FText::FromString(Name));
}

void UAcVendorWidget::WatchSellQuestion()
{
	if (!IsAskingSellQuantity())
	{
		return;
	}
	const int64 Iid = CommitPrompt->GetPayload().Id;
	const int64 Count = FindSellableCount(Iid);
	if (Count < 2)
	{
		// The player moved, sold or staged it meanwhile: answering no stages nothing, silently.
		CommitPrompt->Dismiss();
		return;
	}
	UAcUiStepper* Stepper = CommitPrompt->GetQuantityStepper();
	if (Stepper && Count < Stepper->GetMaximum())
	{
		// Only a drop in count re-clamps (the value comes down with it); a stack that grows keeps what was shown.
		Stepper->SetRange(Stepper->GetMinimum(), static_cast<int32>(Count));
	}
	const FText Question = MakeSellQuestion(Iid);
	if (!CommitPrompt->GetQuestion().EqualTo(Question))
	{
		CommitPrompt->Reword(Question);
	}
}

void UAcVendorWidget::StageSellQuantity(int64 Iid, int64 Quantity)
{
	SetNote(FText::GetEmpty(), EAcUiTone::Normal);
	const int64 Count = FindSellableCount(Iid);
	if (Count < 2)
	{
		// Gone, or down to one, between the watch and the answer: as the watch would have, nothing goes on the
		// list and nothing is said (the player moved it themselves).
		ApplyVendor();
		return;
	}
	if (Quantity >= Count)
	{
		StageSellDrop(TArray<int64>{Iid}, true);
		return;
	}
	// The part is split off into a stack of its own, then staged whole (the footer says "Splitting off 5 to
	// sell."); a refusal is the domain's line in the footer.
	if (!Domain || (!Domain->StageVendorSell(Iid, FMath::Max<int64>(1, Quantity)) &&
		Domain->GetVendorTransactionStatus().Message.IsEmpty()))
	{
		SetNote(LOCTEXT("SellPartRefused", "Couldn't put part of that stack on your sell list."), EAcUiTone::Warning);
	}
	ApplyVendor();
}

void UAcVendorWidget::StageSellDrop(const TArray<int64>& SourceIids, bool bWhole)
{
	if (!bWhole && SourceIids.Num() == 1 && Domain && BoundModel && Domain->CanStageVendorSellSelection(SourceIids))
	{
		const int64 Count = FindSellableCount(SourceIids[0]);
		FAcUiVendorItem Offer;
		if (Count > 1 && BoundModel->FindVendorItem(SourceIids[0], true, Offer))
		{
			AskSellQuantity(SourceIids[0], Count, Offer.Name);
			return;
		}
	}
	const int32 Dropped = SourceIids.Num();
	const int32 Staged = Domain != nullptr ? Domain->StageVendorSellSelection(SourceIids) : 0;
	// All of them on the sell list says nothing (it shows them); the rest is what the vendor refused.
	if (Staged == 0)
	{
		// One item the vendor refuses says why (no list of the player's items shows it any more, #2403).
		FAcUiVendorItem Refused;
		const bool bWhy = Dropped == 1 && BoundModel &&
			BoundModel->FindVendorItem(SourceIids[0], true, Refused) && AcVendorWidgetParts::IsRefused(Refused);
		SetNote(bWhy ? AcVendorWidgetParts::RefusalDetail(Refused.Flags, BoundModel->GetVendor())
			: FText::Format(LOCTEXT("DropNone", "The vendor won't buy {0}|plural(one=that,other=those)."),
				FText::AsNumber(Dropped)), EAcUiTone::Warning);
	}
	else if (Staged < Dropped)
	{
		SetNote(FText::Format(LOCTEXT("DropSome",
			"Added {0} of {1} items to your sell list. The vendor won't buy the rest."),
			FText::AsNumber(Staged), FText::AsNumber(Dropped)), EAcUiTone::Warning);
	}
	else
	{
		SetNote(FText::GetEmpty(), EAcUiTone::Normal);
	}
	ApplyVendor();
}

EAcUiItemSlotDrop UAcVendorWidget::DropVerdictFor(const UDragDropOperation* Operation) const
{
	if (!Domain)
	{
		return EAcUiItemSlotDrop::None;
	}
	if (const UAcInventoryPackDragOperation* PackDrag = Cast<UAcInventoryPackDragOperation>(Operation))
	{
		// A pack shows Accept when anything it holds would go (the main pack: never).
		const TArray<int64> Iids = BoundModel ? PackDrag->ItemsForSaleOrTrade(*BoundModel) : TArray<int64>();
		return !Iids.IsEmpty() && Domain->CanStageVendorSellSelection(Iids) ? EAcUiItemSlotDrop::Accept : EAcUiItemSlotDrop::Reject;
	}
	if (const UAcInventoryDragOperation* Drag = Cast<UAcInventoryDragOperation>(Operation))
	{
		// A selection shows Accept when any of it would go (the drop's footer names what the vendor refused).
		return Domain->CanStageVendorSellSelection(Drag->SourceIids) ? EAcUiItemSlotDrop::Accept : EAcUiItemSlotDrop::Reject;
	}
	// A loot item is not the player's to sell.
	return Cast<UAcExternalInventoryDragOperation>(Operation) ? EAcUiItemSlotDrop::Reject : EAcUiItemSlotDrop::None;
}

void UAcVendorWidget::ShowDropVerdict(EAcUiItemSlotDrop Verdict)
{
	if (!DropVerdict)
	{
		return;
	}
	UTexture2D* const Art = Domain && Verdict != EAcUiItemSlotDrop::None
		? Domain->ResolveDropVerdictArt(Verdict) : nullptr;
	// Repainted only when it changes (a drag over the window asks every frame; the art may arrive mid-drag).
	if (Verdict == ShownDropVerdict && Art == ShownDropArt)
	{
		return;
	}
	ShownDropVerdict = Verdict;
	ShownDropArt = Art;
	AcInventoryHelpers::ApplyDropVerdictMark(*DropVerdict, Verdict, Art);
	if (TradeState)
	{
		// The empty trade list's hint gives way to the mark while a drag is over the window (it keeps its room).
		TradeState->SetRenderOpacity(DropVerdict->IsVisible() ? 0.0f : 1.0f);
	}
}

bool UAcVendorWidget::NativeOnDragOver(const FGeometry& InGeometry, const FDragDropEvent& InDragDropEvent,
	UDragDropOperation* InOperation)
{
	const EAcUiItemSlotDrop Verdict = DropVerdictFor(InOperation);
	ShowDropVerdict(Verdict);
	return Verdict != EAcUiItemSlotDrop::None || Super::NativeOnDragOver(InGeometry, InDragDropEvent, InOperation);
}

void UAcVendorWidget::NativeOnDragLeave(const FDragDropEvent& InDragDropEvent, UDragDropOperation* InOperation)
{
	ClearDropPreview();
	Super::NativeOnDragLeave(InDragDropEvent, InOperation);
}

void UAcVendorWidget::ClearDropPreview()
{
	ShowDropVerdict(EAcUiItemSlotDrop::None);
}

EAcUiItemSlotDrop UAcVendorWidget::PreviewDropForTooling(const UDragDropOperation* Operation)
{
	const EAcUiItemSlotDrop Verdict = DropVerdictFor(Operation);
	ShowDropVerdict(Verdict);
	return Verdict;
}

#undef LOCTEXT_NAMESPACE
