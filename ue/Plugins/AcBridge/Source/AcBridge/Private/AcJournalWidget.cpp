#include "AcJournalWidget.h"

#include "AcJournalDomain.h"
#include "AcJournalModel.h"
#include "AcJournalWidgetParts.h"
#include "AcServerFeatures.h"
#include "AcTextStyle.h"
#include "AcUiPanelRegistry.h"
#include "AcUiPresentation.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiConfirmation.h"
#include "Kit/AcUiKitMetrics.h"
#include "Kit/AcUiKitStyle.h"
#include "Kit/AcUiHeadedList.h"
#include "Kit/AcUiListRow.h"
#include "Kit/AcUiPage.h"
#include "Kit/AcUiStateBlock.h"
#include "Kit/AcUiTabStrip.h"
#include "Kit/AcUiTextField.h"
#include "Kit/AcUiWindowFrame.h"

#include "Blueprint/WidgetTree.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/GridPanel.h"
#include "Components/GridSlot.h"
#include "Components/HorizontalBox.h"
#include "Components/Overlay.h"
#include "Components/OverlaySlot.h"
#include "Components/ScrollBox.h"
#include "Components/ScrollBoxSlot.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Components/WidgetSwitcher.h"
#include "HAL/PlatformTime.h"

// The window's size when the registry has no row for it (it always has one; a test build may not).
static const FVector2D GAcJournalFallbackSize(540.0, 650.0);
// What a contract row's and Abandon's payload say they stand for.
static const FName GAcJournalContractKey(TEXT("Contract"));
static const FName GAcJournalAbandonKey(TEXT("Abandon"));

UAcJournalWidget::UAcJournalWidget(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	HudPanelId = TEXT("Journal");
}

void UAcJournalWidget::SetJournalDomain(UAcJournalDomain* InDomain)
{
	if (Model != nullptr)
	{
		Model->OnJournalChanged.RemoveDynamic(this, &UAcJournalWidget::HandleModelChanged);
	}
	Domain = InDomain;
	Model = Domain != nullptr ? Domain->GetModel() : nullptr;
	LastAppliedPageRevision = -1;
	LastPageOwnerObjectId = 0;
	DismissDeletePrompt();
	DismissAbandonPrompt();
	if (Model != nullptr)
	{
		Model->OnJournalChanged.AddUniqueDynamic(this, &UAcJournalWidget::HandleModelChanged);
	}
	ApplyModel();
}

void UAcJournalWidget::SetJournalOpen(bool bOpen)
{
	if (!bOpen && bJournalOpen)
	{
		CommitJournalEdits();
	}
	bJournalOpen = bOpen;
	// Only the frame takes clicks; the viewport-sized root passes the rest through (ADR 0046 P2).
	// Closing answers a pending question no (the window manager's SyncWindow).
	SetVisibility(bOpen ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
	if (bOpen)
	{
		RefreshOfferedTabs();
		LastAppliedPageRevision = -1;
		ApplyModel();
	}
}

void UAcJournalWidget::ActivateContract(int64 ContractId)
{
	if (SelectedContractId != ContractId)
	{
		DismissAbandonPrompt();
	}
	SelectedContractId = ContractId;
	RequestLayoutSettle();
	for (UAcUiListRow* Row : ContractRowPool)
	{
		Row->SetSelected(Row->IsVisible() && Row->GetPayload().Id == SelectedContractId);
	}
	UpdateContractDetail();
}

void UAcJournalWidget::SetActiveTabForVerification(int32 Index)
{
	SetActiveTab(FMath::Clamp(Index, 0, 2));
}

void UAcJournalWidget::NativeConstruct()
{
	Super::NativeConstruct();
	// #2475: the lists and the contract's detail keep their scroll bar's room, so one growing past its view moves
	// nothing.
	for (UScrollBox* Scroll : {ContractRows.Get(), ContractDetail.Get(), PageRows.Get()})
	{
		if (Scroll != nullptr)
		{
			KeepScrollBarRoom(*Scroll);
		}
	}
	SetJournalDomain(Domain);
	SetJournalOpen(bJournalOpen);
}

void UAcJournalWidget::NativeDestruct()
{
	SetJournalOpen(false);
	SetJournalDomain(nullptr);
	Super::NativeDestruct();
}

void UAcJournalWidget::NativeTick(const FGeometry& MyGeometry, float InDeltaTime)
{
	Super::NativeTick(MyGeometry, InDeltaTime);
	if (!bJournalOpen)
	{
		return;
	}
	const int32 CurrentSecond = FMath::FloorToInt(FPlatformTime::Seconds());
	if (CurrentSecond == LastTimerRefreshSecond)
	{
		return;
	}
	LastTimerRefreshSecond = CurrentSecond;
	if (ActiveTab == 0)
	{
		if (Model)
		{
			const TArray<FAcContractValue>& Contracts = Model->GetContractValues();
			for (int32 Index = 0; Index < FMath::Min(Contracts.Num(), ContractRowPool.Num()); ++Index)
			{
				ContractRowPool[Index]->SetCells({FText::FromString(Contracts[Index].Name),
					FText::FromString(Model->GetContractStatus(Contracts[Index]))});
			}
		}
		if (SelectedContractId != 0)
		{
			UpdateContractDetail();
		}
	}
	else
	{
		UpdatePageTimers();
	}
}

TSharedRef<SWidget> UAcJournalWidget::RebuildWidget()
{
	if (WidgetTree->RootWidget == nullptr)
	{
		UCanvasPanel* Canvas = WidgetTree->ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(),
			TEXT("JournalCanvas"));
		WidgetTree->RootWidget = Canvas;
		// ADR 0046 P3: the registry gives the window's size, and its minimum (today's size).
		const FAcUiPanelDescriptor* Descriptor = AcUiPanels::FindDescriptor(TEXT("Journal"));
		const FVector2D DefaultSize = Descriptor != nullptr && Descriptor->DefaultSize.X > 0.0
			? Descriptor->DefaultSize : GAcJournalFallbackSize;
		const FVector2D MinSize = Descriptor != nullptr && Descriptor->MinSize.X > 0.0
			? Descriptor->MinSize : DefaultSize;
		USizeBox* Frame = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("JournalFrame"));
		Frame->SetWidthOverride(static_cast<float>(DefaultSize.X));
		Frame->SetHeightOverride(static_cast<float>(DefaultSize.Y));
		if (UCanvasPanelSlot* CanvasSlot = Canvas->AddChildToCanvas(Frame))
		{
			// Only where the window manager has no placement for it: inside a 1280x720 layout (UI
			// Scale 1.5 at 1080p) at its registry size.
			CanvasSlot->SetAnchors(FAnchors(0.56f, 0.08f));
			CanvasSlot->SetAutoSize(true);
		}
		SetHudLayoutRoot(Frame);
		// The frame draws the grip; a resize never goes below the registry's minimum.
		SetHudResizableRoot(Frame, MinSize);
		// The kit's window frame carries the title, the close control, the tabs and the status
		// line; the panel adopts it (UAcHudPanel::RebuildWidget) and drags by its title bar.
		WindowChrome = WidgetTree->ConstructWidget<UAcUiWindowFrame>(UAcUiWindowFrame::StaticClass(),
			TEXT("JournalWindowFrame"));
		WindowChrome->SetTitle(NSLOCTEXT("MattekarJournal", "WindowTitle", "Journal"));
		WindowChrome->GetTabStrip()->SetLabels({
			NSLOCTEXT("MattekarJournal", "ContractsTab", "Contracts"),
			NSLOCTEXT("MattekarJournal", "JournalTab", "Journal"),
			NSLOCTEXT("MattekarJournal", "PagesTab", "Pages")});
		WindowChrome->GetTabStrip()->SetSelectedIndex(ActiveTab);
		WindowChrome->GetTabStrip()->OnTabSelected.AddUniqueDynamic(this, &UAcJournalWidget::HandleTabSelected);
		Frame->AddChild(WindowChrome);
		UVerticalBox* Root = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(),
			TEXT("JournalRoot"));
		WindowChrome->AddChild(Root);
		TabSwitcher = WidgetTree->ConstructWidget<UWidgetSwitcher>(UWidgetSwitcher::StaticClass(),
			TEXT("JournalSwitcher"));
		if (UVerticalBoxSlot* SwitcherSlot = Root->AddChildToVerticalBox(TabSwitcher))
		{
			SwitcherSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
		}
		TabSwitcher->AddChild(BuildContractsPage());
		TabSwitcher->AddChild(BuildJournalPage());
		TabSwitcher->AddChild(BuildPagesPage());
		TabSwitcher->SetActiveWidgetIndex(ActiveTab);
	}
	if (!IsDesignTime() && !PresentationRefreshHandle.IsValid())
	{
		// A contrast, Text Scale or theme change repaints what the kit controls leave to the window.
		PresentationRefreshHandle = AcTextStyle::OnPresentationRefresh().AddWeakLambda(this,
			[this]() { ApplyTheme(); });
	}
	ApplyTheme();
	return Super::RebuildWidget();
}

void UAcJournalWidget::ApplyTheme()
{
	const bool bHighContrast = AcUiPresentation::IsHighContrast();
	// The lists' scroll bars on the panel, the contract text's on its vellum page.
	for (UScrollBox* List : {ContractRows.Get(), PageRows.Get()})
	{
		if (List != nullptr)
		{
			AcUiKitStyle::ApplyScrollBar(*List, bHighContrast);
		}
	}
	if (ContractDetail != nullptr)
	{
		AcUiKitStyle::ApplyScrollBar(*ContractDetail, bHighContrast, EAcUiSurface::Sheet);
	}
	// #8689: the theme sets the coordinates' decimals; the open page's location line follows it.
	if (ActiveTab == 1)
	{
		ApplyPageLocation();
	}
}

UWidget* UAcJournalWidget::BuildContractsPage()
{
	using namespace AcJournalWidgetParts;
	UWidgetTree& Tree = *WidgetTree;
	UVerticalBox* Page = Tree.ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("ContractsPage"));
	UAcUiListRow* Header = UAcUiListRow::MakeHeader(Tree, TEXT("JournalContractHeader"), ContractColumns(),
		{NSLOCTEXT("MattekarJournal", "ContractColumn", "Contract"),
			NSLOCTEXT("MattekarJournal", "StatusColumn", "Status")});
	ContractRows = Tree.ConstructWidget<UScrollBox>(UScrollBox::StaticClass(), TEXT("ContractRows"));
	ContractRows->SetScrollbarThickness(FVector2D(AcUiKitStyle::ScrollBarThickness()));
	// #8779: the header stands over its rows, inside their list_box under ACUI, following the bar there (#8689 F04).
	UAcUiHeadedList* ListArea = UAcUiHeadedList::Make(Tree, TEXT("ContractListArea"), *Header, *ContractRows,
		HeaderGap, false);
	if (UVerticalBoxSlot* AreaSlot = Page->AddChildToVerticalBox(ListArea))
	{
		AreaSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
	}
	ContractState = Tree.ConstructWidget<UAcUiStateBlock>(UAcUiStateBlock::StaticClass(), TEXT("JournalContractState"));
	ListArea->AddOverlay(*ContractState);
	// The sheet shares the height the header leaves with the list (the header is not part of either share).
	ListArea->SetBelow(*BuildContractSheet(), ContractListFill, ContractSheetFill, ControlGap);
	// ADR 0046 P3 kit: Abandon asks first, in place (JournalAbandonPrompt/Confirm answers it).
	AbandonPrompt = Tree.ConstructWidget<UAcUiConfirmation>(UAcUiConfirmation::StaticClass(),
		TEXT("JournalAbandonPrompt"));
	AbandonPrompt->SetCancelLabel(NSLOCTEXT("MattekarJournal", "KeepContract", "Keep"));
	AbandonPrompt->OnPayloadConfirmed().AddUObject(this, &UAcJournalWidget::HandlePromptConfirmed);
	UHorizontalBox* AbandonRow = Tree.ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(),
		TEXT("JournalAbandonRow"));
	AbandonButton = MakeButton(Tree, TEXT("JournalAbandon"), NSLOCTEXT("MattekarJournal", "Abandon", "Abandon"),
		EAcUiButtonRole::Destructive);
	AbandonButton->OnClicked.AddUniqueDynamic(this, &UAcJournalWidget::HandleAbandonContract);
	AbandonRow->AddChildToHorizontalBox(AbandonButton);
	AbandonPrompt->SetContent(AbandonRow);
	if (UVerticalBoxSlot* PromptSlot = Page->AddChildToVerticalBox(AbandonPrompt))
	{
		PromptSlot->SetPadding(FMargin(0.0f, ControlGap, 0.0f, 0.0f));
	}
	return Page;
}

UWidget* UAcJournalWidget::BuildContractSheet()
{
	using namespace AcJournalWidgetParts;
	UWidgetTree& Tree = *WidgetTree;
	// ADR 0046 section 3: contract text is a document, so the selected contract sits on its sheet: vellum, or the
	// window's inset under ACUI (#8689).
	ContractSheet = Tree.ConstructWidget<UAcUiPage>(UAcUiPage::StaticClass(), TEXT("JournalContractSheet"));
	UOverlay* SheetArea = Tree.ConstructWidget<UOverlay>(UOverlay::StaticClass(), TEXT("JournalContractSheetArea"));
	ContractSheet->SetSurface(EAcUiSurface::Sheet);
	ContractSheet->SetContent(SheetArea);
	ContractDetail = Tree.ConstructWidget<UScrollBox>(UScrollBox::StaticClass(), TEXT("JournalContractDetail"));
	ContractDetail->SetScrollbarThickness(FVector2D(AcUiKitMetrics::ListScrollBarThickness));
	if (UOverlaySlot* DetailSlot = SheetArea->AddChildToOverlay(ContractDetail))
	{
		DetailSlot->SetHorizontalAlignment(HAlign_Fill);
		DetailSlot->SetVerticalAlignment(VAlign_Fill);
	}
	ContractName = UAcUiPage::MakeText(Tree, TEXT("JournalContractName"), FText::GetEmpty(),
		AcTextStyle::EAcTextRole::Heading, false, true, AcTextStyle::EAcTextSurface::Hud, EAcUiSurface::Sheet);
	ContractDetail->AddChild(ContractName);
	// Its facts, a caption beside each value (the retail detail's fields).
	UGridPanel* Facts = Tree.ConstructWidget<UGridPanel>(UGridPanel::StaticClass(), TEXT("JournalContractFacts"));
	Facts->SetColumnFill(1, 1.0f);
	const auto AddFact = [&Tree, Facts](int32 Row, FName Name, const FText& Caption)
	{
		UTextBlock* CaptionText = UAcUiPage::MakeText(Tree, FName(*(Name.ToString() + TEXT("Caption"))), Caption,
			AcTextStyle::EAcTextRole::Body, true, false, AcTextStyle::EAcTextSurface::Hud, EAcUiSurface::Sheet);
		if (UGridSlot* CaptionSlot = Facts->AddChildToGrid(CaptionText, Row, 0))
		{
			CaptionSlot->SetPadding(FMargin(0.0f, RowGap, CaptionGap, RowGap));
		}
		UTextBlock* Value = UAcUiPage::MakeText(Tree, Name, FText::GetEmpty(), AcTextStyle::EAcTextRole::Body, false, true,
			AcTextStyle::EAcTextSurface::Hud, EAcUiSurface::Sheet);
		if (UGridSlot* ValueSlot = Facts->AddChildToGrid(Value, Row, 1))
		{
			ValueSlot->SetPadding(FMargin(0.0f, RowGap));
		}
		return Value;
	};
	ContractStatusValue = AddFact(0, TEXT("JournalContractStatus"), NSLOCTEXT("MattekarJournal", "StatusCaption", "Status"));
	ContractContactValue = AddFact(1, TEXT("JournalContractContact"),
		NSLOCTEXT("MattekarJournal", "ContactCaption", "Contact"));
	ContractContactLocationValue = AddFact(2, TEXT("JournalContractContactLocation"),
		NSLOCTEXT("MattekarJournal", "ContactLocationCaption", "Contact Location"));
	ContractQuestLocationValue = AddFact(3, TEXT("JournalContractQuestLocation"),
		NSLOCTEXT("MattekarJournal", "QuestLocationCaption", "Quest Location"));
	ContractTimerValue = AddFact(4, TEXT("JournalContractTimer"), NSLOCTEXT("MattekarJournal", "TimerCaption", "Timer"));
	if (UScrollBoxSlot* FactsSlot = Cast<UScrollBoxSlot>(ContractDetail->AddChild(Facts)))
	{
		FactsSlot->SetPadding(FMargin(0.0f, HeaderGap * 2.0f, 0.0f, 0.0f));
	}
	if (UScrollBoxSlot* RuleSlot = Cast<UScrollBoxSlot>(ContractDetail->AddChild(
		UAcUiPage::MakeRule(Tree, TEXT("JournalContractRule"), EAcUiSurface::Sheet))))
	{
		RuleSlot->SetPadding(FMargin(0.0f, ControlGap));
	}
	ContractText = UAcUiPage::MakeText(Tree, TEXT("JournalContractText"), FText::GetEmpty(),
		AcTextStyle::EAcTextRole::Lore, false, true, AcTextStyle::EAcTextSurface::Hud, EAcUiSurface::Sheet);
	ContractDetail->AddChild(ContractText);
	ContractNone = Tree.ConstructWidget<UAcUiStateBlock>(UAcUiStateBlock::StaticClass(), TEXT("JournalContractNone"));
	ContractNone->SetSurface(EAcUiSurface::Sheet);
	ContractNone->SetState(EAcUiStateKind::Empty, NSLOCTEXT("MattekarJournal", "NoContractSelected",
		"No contract selected"), NSLOCTEXT("MattekarJournal", "SelectContract", "Select a contract to see its details."));
	if (UOverlaySlot* NoneSlot = SheetArea->AddChildToOverlay(ContractNone))
	{
		NoneSlot->SetHorizontalAlignment(HAlign_Fill);
		NoneSlot->SetVerticalAlignment(VAlign_Top);
	}
	return ContractSheet;
}

void UAcJournalWidget::HandleModelChanged()
{
	if (bJournalOpen)
	{
		ApplyModel();
	}
}

void UAcJournalWidget::HandleTabSelected(int32 TabIndex)
{
	// A click on the tab already showing changes nothing (SetActiveTab keeps the strip in step).
	if (TabIndex != ActiveTab)
	{
		SetActiveTab(TabIndex);
	}
}

void UAcJournalWidget::RefreshOfferedTabs()
{
	if (WindowChrome == nullptr)
	{
		return;
	}
	UAcUiTabStrip& Strip = *WindowChrome->GetTabStrip();
	Strip.SetTabShown(0, AcServerFeatures::IsSupportedIn(*this, AcCore::EServerFeature::Contracts));
	if (!Strip.IsTabShown(ActiveTab))
	{
		SetActiveTab(1);
	}
}

void UAcJournalWidget::SetActiveTab(int32 Index)
{
	int32 NextTab = FMath::Clamp(Index, 0, 2);
	if (WindowChrome != nullptr && !WindowChrome->GetTabStrip()->IsTabShown(NextTab))
	{
		NextTab = 1;
	}
	const bool bChangingTabs = NextTab != ActiveTab;
	// Leaving the Journal tab saves its edits; when they cannot be saved (the status line says
	// why) the tab stays, and so does the strip, which a click had already moved.
	if (ActiveTab == 1 && NextTab != 1 && !CommitJournalEdits())
	{
		if (WindowChrome != nullptr)
		{
			WindowChrome->GetTabStrip()->SetSelectedIndex(ActiveTab);
		}
		return;
	}
	if (ActiveTab == 0 && NextTab != 0)
	{
		DismissAbandonPrompt();
	}
	if (ActiveTab == 2 && NextTab != 2)
	{
		DismissDeletePrompt();
	}
	ActiveTab = NextTab;
	// #2475: the tab's next paint lays it out.
	RequestLayoutSettle();
	if (TabSwitcher != nullptr)
	{
		TabSwitcher->SetActiveWidgetIndex(ActiveTab);
	}
	// A tab shown by a hook, the search shortcut or verification is marked on the strip too.
	if (WindowChrome != nullptr)
	{
		WindowChrome->GetTabStrip()->SetSelectedIndex(ActiveTab);
	}
	ApplyStatus();
	if (ActiveTab == 0)
	{
		RebuildContractRows();
	}
	else if (ActiveTab == 1)
	{
		if (bChangingTabs || Model == nullptr || Model->GetPageRevision() != LastAppliedPageRevision)
		{
			ApplyJournalPage();
		}
	}
	else
	{
		if (Model != nullptr)
		{
			SelectedPageNumber = Model->GetCurrentPageNumber();
		}
		RebuildPageList();
	}
}

void UAcJournalWidget::ApplyModel()
{
	ApplyStatus();
	if (Model == nullptr)
	{
		RebuildContractRows();
		return;
	}
	if (Model->GetPageOwnerObjectId() != LastPageOwnerObjectId)
	{
		// Another character's pages: the selection and the search belong to the last one.
		LastPageOwnerObjectId = Model->GetPageOwnerObjectId();
		SelectedPageNumber = Model->GetCurrentPageNumber();
		DismissDeletePrompt();
		if (SearchEdit != nullptr && !SearchEdit->GetText().IsEmpty())
		{
			bApplyingPage = true;
			SearchEdit->SetText(FText::GetEmpty());
			bApplyingPage = false;
		}
	}
	if (ActiveTab == 0)
	{
		// A question asked of a contract table that has since changed is no longer the question.
		if (AbandonPrompt != nullptr && AbandonPrompt->IsPending() &&
			Model->GetGeneration() != AbandonPromptGeneration)
		{
			DismissAbandonPrompt();
		}
		RebuildContractRows();
		return;
	}
	if (Model->GetPageRevision() == LastAppliedPageRevision)
	{
		return;
	}
	SelectedPageNumber = Model->GetCurrentPageNumber();
	DismissDeletePrompt();
	if (ActiveTab == 1)
	{
		ApplyJournalPage();
	}
	else
	{
		RebuildPageList();
	}
}

void UAcJournalWidget::ApplyStatus()
{
	if (WindowChrome == nullptr)
	{
		return;
	}
	if (Model == nullptr)
	{
		WindowChrome->SetStatus(FText::GetEmpty(), EAcUiTone::Muted);
		return;
	}
	if (ActiveTab != 0)
	{
		// The page store's news (restored from its backup, a change not saved), or why the pages are
		// read-only, which the Journal tab's page says itself.
		const bool bSaidOnPage = ActiveTab == 1 && !Model->ArePagesWritable();
		WindowChrome->SetStatus(bSaidOnPage ? FText::GetEmpty() : FText::FromString(Model->GetPageStatusMessage()),
			EAcUiTone::Warning);
		return;
	}
	if (!Model->IsValid())
	{
		// The list's state block says why; the status line has nothing to count.
		WindowChrome->SetStatus(FText::GetEmpty(), EAcUiTone::Muted);
		return;
	}
	if (!Model->GetContractOperationMessage().IsEmpty())
	{
		EAcUiTone Tone = EAcUiTone::Muted;
		switch (Model->GetContractOperationStatus())
		{
		case EAcContractOperationStatus::Succeeded: Tone = EAcUiTone::Positive; break;
		case EAcContractOperationStatus::Failed: Tone = EAcUiTone::Negative; break;
		case EAcContractOperationStatus::Indeterminate: Tone = EAcUiTone::Warning; break;
		default: break;
		}
		WindowChrome->SetStatus(FText::FromString(Model->GetContractOperationMessage()), Tone);
		return;
	}
	const int32 Count = Model->GetContractValues().Num();
	if (Model->IsOverflowed())
	{
		WindowChrome->SetStatus(FText::Format(NSLOCTEXT("MattekarJournal", "ContractsOverflow",
			"{0} {0}|plural(one=contract,other=contracts) shown; more could not be listed"), Count),
			EAcUiTone::Warning);
		return;
	}
	WindowChrome->SetStatus(FText::Format(NSLOCTEXT("MattekarJournal", "ContractCount",
		"{0} {0}|plural(one=contract,other=contracts)"), Count), EAcUiTone::Muted);
}

UAcUiListRow* UAcJournalWidget::AcquireContractRow(int32 SlotIndex)
{
	while (ContractRowPool.Num() <= SlotIndex)
	{
		// Named by slot; the payload says which contract the row shows now.
		UAcUiListRow* Row = WidgetTree->ConstructWidget<UAcUiListRow>(UAcUiListRow::StaticClass(),
			FName(*FString::Printf(TEXT("JournalContractRow%d"), ContractRowPool.Num())));
		Row->SetColumns(AcJournalWidgetParts::ContractColumns());
		Row->SetCellTone(AcJournalWidgetParts::ContractStatus, EAcUiTone::Muted);
		Row->OnPayloadClicked().AddUObject(this, &UAcJournalWidget::HandleContractRowClicked);
		if (UScrollBoxSlot* RowSlot = Cast<UScrollBoxSlot>(ContractRows->AddChild(Row)))
		{
			RowSlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, AcJournalWidgetParts::RowGap));
		}
		ContractRowPool.Add(Row);
	}
	return ContractRowPool[SlotIndex];
}

void UAcJournalWidget::RebuildContractRows()
{
	RequestLayoutSettle();
	if (ContractRows == nullptr)
	{
		return;
	}
	const bool bAvailable = Model != nullptr && Model->IsValid();
	static const TArray<FAcContractValue> None;
	const TArray<FAcContractValue>& Contracts = bAvailable ? Model->GetContractValues() : None;
	bool bSelectionListed = false;
	for (int32 Index = 0; Index < Contracts.Num(); ++Index)
	{
		const FAcContractValue& Contract = Contracts[Index];
		UAcUiListRow* Row = AcquireContractRow(Index);
		Row->SetCells({FText::FromString(Contract.Name), FText::FromString(Model->GetContractStatus(Contract))});
		FAcUiPayload Payload;
		Payload.Key = GAcJournalContractKey;
		Payload.Id = Contract.ContractId;
		Row->SetPayload(Payload);
		Row->SetSelected(Contract.ContractId == SelectedContractId);
		Row->SetRowTooltip(Contract.Detail.IsEmpty() ? FText::FromString(Contract.Name)
			: FText::FromString(Contract.Name + TEXT("\n") + Contract.Detail));
		Row->SetVisibility(ESlateVisibility::Visible);
		bSelectionListed |= Contract.ContractId == SelectedContractId;
	}
	for (int32 SlotIndex = Contracts.Num(); SlotIndex < ContractRowPool.Num(); ++SlotIndex)
	{
		ContractRowPool[SlotIndex]->SetSelected(false);
		ContractRowPool[SlotIndex]->SetVisibility(ESlateVisibility::Collapsed);
	}
	// A selection whose contract left the table is cleared, and so is a question about it.
	if (SelectedContractId != 0 && !bSelectionListed)
	{
		SelectedContractId = 0;
		DismissAbandonPrompt();
	}
	if (ContractState != nullptr)
	{
		if (!bAvailable)
		{
			const FText Title = NSLOCTEXT("MattekarJournal", "ContractsUnavailable", "Contracts are unavailable");
			// The game's reason, unless it only says the title again ("Contracts are unavailable.").
			FString Reason = Model != nullptr ? Model->GetStatusMessage() : FString();
			Reason.TrimEndInline();
			Reason.RemoveFromEnd(TEXT("."));
			ContractState->SetState(EAcUiStateKind::Unavailable, Title,
				Reason.Equals(Title.ToString(), ESearchCase::IgnoreCase) || Reason.IsEmpty()
					? FText::GetEmpty() : FText::FromString(Model->GetStatusMessage()));
		}
		else if (Contracts.IsEmpty())
		{
			ContractState->SetState(EAcUiStateKind::Empty, NSLOCTEXT("MattekarJournal", "NoContracts", "No contracts"),
				NSLOCTEXT("MattekarJournal", "NoContractsDetail", "Contracts you take on appear here."));
		}
		ContractState->SetVisibility(!bAvailable || Contracts.IsEmpty()
			? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
	}
	// With nothing listed there is nothing to select, so no sheet: the list's state block says why.
	if (ContractSheet != nullptr)
	{
		ContractSheet->SetVisibility(bAvailable && !Contracts.IsEmpty()
			? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
	}
	UpdateContractDetail();
}

void UAcJournalWidget::HandleContractRowClicked(UAcUiListRow& Row, const FAcUiPayload& Payload)
{
	(void)Row;
	ActivateContract(Payload.Id);
}

void UAcJournalWidget::UpdateContractDetail()
{
	if (ContractDetail == nullptr || ContractNone == nullptr)
	{
		return;
	}
	const FAcContractValue* Selected = Model != nullptr ? Model->GetContractValues().FindByPredicate(
		[this](const FAcContractValue& Contract) { return Contract.ContractId == SelectedContractId; }) : nullptr;
	ContractDetail->SetVisibility(Selected != nullptr ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
	ContractNone->SetVisibility(Selected != nullptr ? ESlateVisibility::Collapsed
		: ESlateVisibility::SelfHitTestInvisible);
	if (Selected == nullptr)
	{
		UpdateAbandonButton();
		return;
	}
	FText Timer = NSLOCTEXT("MattekarJournal", "NotTimed", "None");
	if (Selected->bTimed)
	{
		// #2384: from when the client took the timers, not from this widget's read of them.
		const double Elapsed = FMath::Max(0.0, FPlatformTime::Seconds() - Model->GetObservedSeconds());
		const double Remaining = FMath::Max(0.0, Selected->TimerRemainingSeconds - Elapsed);
		Timer = Selected->bTimerFinished || Remaining <= 0.0
			? NSLOCTEXT("MattekarJournal", "TimerFinished", "Finished") : AcJournalWidgetParts::DurationText(Remaining);
	}
	const FText Unknown = NSLOCTEXT("MattekarJournal", "Unknown", "Unknown");
	const auto OrUnknown = [&Unknown](const FString& Value) { return Value.IsEmpty() ? Unknown : FText::FromString(Value); };
	ContractName->SetText(FText::FromString(Selected->Name));
	ContractStatusValue->SetText(FText::FromString(Model->GetContractStatus(*Selected)));
	ContractContactValue->SetText(OrUnknown(Selected->ContactName));
	ContractContactLocationValue->SetText(OrUnknown(Selected->ContactLocation));
	ContractQuestLocationValue->SetText(OrUnknown(Selected->QuestLocation));
	ContractTimerValue->SetText(Timer);
	ContractText->SetText(Selected->Detail.IsEmpty()
		? NSLOCTEXT("MattekarJournal", "NoDescription", "No description is available.")
		: FText::FromString(Selected->Detail));
	UpdateAbandonButton();
}

void UAcJournalWidget::UpdateAbandonButton()
{
	if (AbandonButton == nullptr)
	{
		return;
	}
	if (Model != nullptr && Model->GetContractOperationStatus() == EAcContractOperationStatus::Pending)
	{
		AbandonButton->SetIsEnabled(false);
		AbandonButton->SetLabel(NSLOCTEXT("MattekarJournal", "Abandoning", "Abandoning..."));
		return;
	}
	FString Reason;
	AbandonButton->SetIsEnabled(Domain != nullptr && SelectedContractId != 0 &&
		Domain->CanAbandonContract(SelectedContractId, Reason));
	AbandonButton->SetLabel(NSLOCTEXT("MattekarJournal", "Abandon", "Abandon"));
}

void UAcJournalWidget::HandleAbandonContract()
{
	if (Domain == nullptr || Model == nullptr || AbandonPrompt == nullptr || SelectedContractId == 0)
	{
		return;
	}
	FString Reason;
	const FAcContractValue* Contract = Model->GetContractValues().FindByPredicate(
		[this](const FAcContractValue& Candidate) { return Candidate.ContractId == SelectedContractId; });
	if (Contract == nullptr || !Domain->CanAbandonContract(SelectedContractId, Reason))
	{
		UpdateAbandonButton();
		return;
	}
	FAcUiPayload Payload;
	Payload.Key = GAcJournalAbandonKey;
	Payload.Id = SelectedContractId;
	AbandonPromptGeneration = Model->GetGeneration();
	AbandonPrompt->Ask(FText::Format(NSLOCTEXT("MattekarJournal", "AbandonQuestion",
		"Abandon {0}? You lose its progress."), FText::FromString(Contract->Name)),
		NSLOCTEXT("MattekarJournal", "Abandon", "Abandon"), EAcUiButtonRole::Destructive, Payload);
}

void UAcJournalWidget::HandlePromptConfirmed(UAcUiConfirmation& Prompt, const FAcUiPayload& Payload)
{
	if (&Prompt == AbandonPrompt)
	{
		// Asked of this contract in this contract table: the answer still stands.
		if (Domain != nullptr && Model != nullptr && Payload.Id == SelectedContractId &&
			Model->GetGeneration() == AbandonPromptGeneration)
		{
			Domain->AbandonContract(Payload.Id);
		}
		UpdateAbandonButton();
	}
	else if (&Prompt == DeletePrompt)
	{
		const int32 PageNumber = static_cast<int32>(Payload.Id);
		if (Domain != nullptr && Model != nullptr && Domain->DeletePage(PageNumber))
		{
			SelectedPageNumber = Model->GetCurrentPageNumber();
		}
		RebuildPageList();
	}
}

void UAcJournalWidget::DismissAbandonPrompt()
{
	if (AbandonPrompt != nullptr)
	{
		AbandonPrompt->Dismiss();
	}
}
