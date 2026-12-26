#include "AcFindTargetWidget.h"

#include "AcFindTargetDomain.h"
#include "AcFindTargetWidgetParts.h"
#include "AcShellGamepad.h"
#include "AcTextStyle.h"
#include "AcUiPanelRegistry.h"
#include "AcUiPresentation.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiCheckBox.h"
#include "Kit/AcUiKitStyle.h"
#include "Kit/AcUiListRow.h"
#include "Kit/AcUiSlider.h"
#include "Kit/AcUiStateBlock.h"
#include "Kit/AcUiTabStrip.h"
#include "Kit/AcUiTextField.h"
#include "Kit/AcUiWindowFrame.h"

#include "Algo/Count.h"
#include "Blueprint/WidgetTree.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/Overlay.h"
#include "Components/OverlaySlot.h"
#include "Components/ScrollBox.h"
#include "Components/ScrollBoxSlot.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Components/WidgetSwitcher.h"
#include "Components/WrapBox.h"
#include "Components/WrapBoxSlot.h"
#include "Framework/Application/SlateApplication.h"

#define LOCTEXT_NAMESPACE "MattekarFindTarget"

static const FName GAcFindTargetWidgetPanelId(TEXT("FindTarget"));
static const FVector2D GAcFindTargetFallbackSize(460.0, 476.0);
static constexpr float GAcFindTargetGap = AcFindTargetWidgetParts::Gap;
static constexpr float GAcFindTargetRowGap = AcFindTargetWidgetParts::RowGap;
static const FName GAcFindTargetTargetKey(TEXT("Target"));
static const FName GAcFindTargetWatchKey(TEXT("Watch"));

static TArray<FAcUiListColumn> DetectedColumns()
{
	TArray<FAcUiListColumn> Columns;
	Columns.SetNum(2);
	Columns[0].FillWeight = 1.0f;
	Columns[1].FixedWidth = 64.0f;
	Columns[1].Align = HAlign_Right;
	Columns[1].Kind = EAcUiCellKind::Number;
	return Columns;
}

static TArray<FAcUiListColumn> WatchColumns()
{
	TArray<FAcUiListColumn> Columns;
	Columns.SetNum(2);
	Columns[0].FillWeight = 1.0f;
	Columns[1].FixedWidth = 72.0f;
	Columns[1].Align = HAlign_Right;
	return Columns;
}

UTextBlock* AcFindTargetWidgetParts::MakeText(UWidgetTree& Tree, const TCHAR* Name, const FText& Text,
	AcTextStyle::EAcTextRole Role, bool bMuted)
{
	UTextBlock* Block = AcTextStyle::MakeText(&Tree, FName(Name), Text, Role, AcTextStyle::EAcTextSurface::Hud);
	Block->SetAutoWrapText(true);
	if (bMuted)
	{
		AcTextStyle::RegisterTextColor(Block, AcTextStyle::EAcPaletteRole::TextMuted);
	}
	return Block;
}

using AcFindTargetWidgetParts::AddStacked;
using AcFindTargetWidgetParts::MakeButton;
using AcFindTargetWidgetParts::MakeText;

void AcFindTargetWidgetParts::AddStacked(UVerticalBox& Stack, UWidget* Widget, const float Above, const bool bFill)
{
	if (UVerticalBoxSlot* Slot = Stack.AddChildToVerticalBox(Widget))
	{
		Slot->SetPadding(FMargin(0.0f, Above, 0.0f, 0.0f));
		Slot->SetHorizontalAlignment(HAlign_Fill);
		if (bFill)
		{
			Slot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
		}
	}
}

UAcUiButton* AcFindTargetWidgetParts::MakeButton(UWidgetTree& Tree, const TCHAR* Name, const FText& Label,
	EAcUiButtonRole Role)
{
	UAcUiButton* Button = Tree.ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(), FName(Name));
	Button->SetRole(Role);
	Button->SetLabel(Label);
	return Button;
}

static FText AddRefusal(const AcFindTarget::EAddResult Result)
{
	switch (Result)
	{
	case AcFindTarget::EAddResult::Empty:
		return LOCTEXT("AddEmpty", "Type a name to watch for first.");
	case AcFindTarget::EAddResult::TooLong:
		return LOCTEXT("AddTooLong", "A name can be at most 256 characters.");
	case AcFindTarget::EAddResult::Duplicate:
		return LOCTEXT("AddDuplicate", "That name is already on the list.");
	case AcFindTarget::EAddResult::Full:
		return LOCTEXT("AddFull", "The list holds 128 names. Remove one first.");
	default:
		return FText::GetEmpty();
	}
}

UAcFindTargetWidget::UAcFindTargetWidget(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	HudPanelId = GAcFindTargetWidgetPanelId;
}

TSharedRef<SWidget> UAcFindTargetWidget::RebuildWidget()
{
	if (!WidgetTree->RootWidget)
	{
		UWidgetTree& Tree = *WidgetTree;
		UCanvasPanel* Canvas = Tree.ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(), TEXT("FindTargetCanvas"));
		Canvas->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		Tree.RootWidget = Canvas;
		const FAcUiPanelDescriptor* Descriptor = AcUiPanels::FindDescriptor(GAcFindTargetWidgetPanelId);
		const FVector2D DefaultSize = Descriptor && Descriptor->DefaultSize.X > 0.0
			? Descriptor->DefaultSize : GAcFindTargetFallbackSize;
		const FVector2D MinSize = Descriptor && Descriptor->MinSize.X > 0.0 ? Descriptor->MinSize : DefaultSize;
		USizeBox* Frame = Tree.ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("FindTargetFrame"));
		Frame->SetWidthOverride(static_cast<float>(DefaultSize.X));
		Frame->SetHeightOverride(static_cast<float>(DefaultSize.Y));
		if (UCanvasPanelSlot* FrameSlot = Canvas->AddChildToCanvas(Frame))
		{
			FrameSlot->SetAnchors(FAnchors(0.30f, 0.16f));
			FrameSlot->SetAutoSize(true);
		}
		SetHudLayoutRoot(Frame);
		SetHudResizableRoot(Frame, MinSize);
		WindowChrome = Tree.ConstructWidget<UAcUiWindowFrame>(UAcUiWindowFrame::StaticClass(), TEXT("FindTargetWindowFrame"));
		WindowChrome->SetTitle(LOCTEXT("WindowTitle", "Find Target"));
		WindowChrome->GetTabStrip()->SetLabels({LOCTEXT("NearbyTab", "Nearby"), LOCTEXT("DetectedTab", "Detected"),
			LOCTEXT("WatchListTab", "Watch List"), LOCTEXT("OptionsTab", "Options")});
		WindowChrome->GetTabStrip()->SetSelectedIndex(ActiveTab);
		WindowChrome->GetTabStrip()->OnTabSelected.AddUniqueDynamic(this, &UAcFindTargetWidget::HandleTabSelected);
		Frame->AddChild(WindowChrome);
		Pages = Tree.ConstructWidget<UWidgetSwitcher>(UWidgetSwitcher::StaticClass(), TEXT("FindTargetPages"));
		WindowChrome->AddChild(Pages);
		Pages->AddChild(BuildNearbyPage());
		Pages->AddChild(BuildDetectedPage());
		Pages->AddChild(BuildWatchListPage());
		Pages->AddChild(BuildOptionsPage());
		Pages->SetActiveWidgetIndex(ActiveTab);
	}
	return Super::RebuildWidget();
}

UWidget* UAcFindTargetWidget::BuildDetectedPage()
{
	UWidgetTree& Tree = *WidgetTree;
	UVerticalBox* Page = Tree.ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("FindTargetDetectedPage"));
	FilterField = Tree.ConstructWidget<UAcUiTextField>(UAcUiTextField::StaticClass(), TEXT("FindTargetFilter"));
	FilterField->SetRole(EAcUiTextFieldRole::Search);
	FilterField->SetPlaceholder(LOCTEXT("FilterPlaceholder", "Filter by name"));
	FilterField->OnTextChanged.AddUniqueDynamic(this, &UAcFindTargetWidget::HandleFilterChanged);
	AddStacked(*Page, FilterField, 0.0f);
	UOverlay* ListArea = Tree.ConstructWidget<UOverlay>(UOverlay::StaticClass(), TEXT("FindTargetDetectedArea"));
	AddStacked(*Page, ListArea, GAcFindTargetGap, true);
	DetectedRows = Tree.ConstructWidget<UScrollBox>(UScrollBox::StaticClass(), TEXT("FindTargetDetectedRows"));
	DetectedRows->SetScrollbarThickness(FVector2D(AcUiKitStyle::ScrollBarThickness()));
	if (UOverlaySlot* RowsSlot = ListArea->AddChildToOverlay(DetectedRows))
	{
		RowsSlot->SetHorizontalAlignment(HAlign_Fill);
		RowsSlot->SetVerticalAlignment(VAlign_Fill);
	}
	DetectedState = Tree.ConstructWidget<UAcUiStateBlock>(UAcUiStateBlock::StaticClass(), TEXT("FindTargetDetectedState"));
	if (UOverlaySlot* StateSlot = ListArea->AddChildToOverlay(DetectedState))
	{
		StateSlot->SetHorizontalAlignment(HAlign_Fill);
		StateSlot->SetVerticalAlignment(VAlign_Center);
	}
	return Page;
}

UWidget* UAcFindTargetWidget::BuildWatchListPage()
{
	UWidgetTree& Tree = *WidgetTree;
	UVerticalBox* Page = Tree.ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("FindTargetWatchPage"));
	UHorizontalBox* Entry = Tree.ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), TEXT("FindTargetEntry"));
	NameField = Tree.ConstructWidget<UAcUiTextField>(UAcUiTextField::StaticClass(), TEXT("FindTargetName"));
	NameField->SetPlaceholder(LOCTEXT("NamePlaceholder", "Name to watch for"));
	NameField->OnTextChanged.AddUniqueDynamic(this, &UAcFindTargetWidget::HandleNameChanged);
	NameField->OnTextCommitted.AddUniqueDynamic(this, &UAcFindTargetWidget::HandleNameCommitted);
	if (UHorizontalBoxSlot* NameSlot = Entry->AddChildToHorizontalBox(NameField))
	{
		NameSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
		NameSlot->SetVerticalAlignment(VAlign_Center);
		NameSlot->SetPadding(FMargin(0.0f, 0.0f, 12.0f, 0.0f));
	}
	ExactCheck = Tree.ConstructWidget<UAcUiCheckBox>(UAcUiCheckBox::StaticClass(), TEXT("FindTargetExact"));
	ExactCheck->SetLabel(LOCTEXT("ExactName", "Exact Name"));
	ExactCheck->SetToolTipText(LOCTEXT("ExactNameTooltip",
		"On, a name must match the whole name. Off, it matches any name that contains it."));
	ExactCheck->OnPayloadCheckChanged().AddUObject(this, &UAcFindTargetWidget::HandleExactChanged);
	if (UHorizontalBoxSlot* ExactSlot = Entry->AddChildToHorizontalBox(ExactCheck))
	{
		ExactSlot->SetVerticalAlignment(VAlign_Center);
	}
	AddStacked(*Page, Entry, 0.0f);

	UOverlay* ListArea = Tree.ConstructWidget<UOverlay>(UOverlay::StaticClass(), TEXT("FindTargetWatchArea"));
	AddStacked(*Page, ListArea, GAcFindTargetGap, true);
	WatchRows = Tree.ConstructWidget<UScrollBox>(UScrollBox::StaticClass(), TEXT("FindTargetWatchRows"));
	WatchRows->SetScrollbarThickness(FVector2D(AcUiKitStyle::ScrollBarThickness()));
	if (UOverlaySlot* RowsSlot = ListArea->AddChildToOverlay(WatchRows))
	{
		RowsSlot->SetHorizontalAlignment(HAlign_Fill);
		RowsSlot->SetVerticalAlignment(VAlign_Fill);
	}
	WatchState = Tree.ConstructWidget<UAcUiStateBlock>(UAcUiStateBlock::StaticClass(), TEXT("FindTargetWatchState"));
	WatchState->SetState(EAcUiStateKind::Empty, LOCTEXT("NoNamesTitle", "No names to watch for"),
		LOCTEXT("NoNamesDetail", "Add a name, or select something and add its name."));
	if (UOverlaySlot* StateSlot = ListArea->AddChildToOverlay(WatchState))
	{
		StateSlot->SetHorizontalAlignment(HAlign_Fill);
		StateSlot->SetVerticalAlignment(VAlign_Center);
	}

	UWrapBox* Actions = Tree.ConstructWidget<UWrapBox>(UWrapBox::StaticClass(), TEXT("FindTargetWatchActions"));
	Actions->SetInnerSlotPadding(FVector2D(AcUiKitStyle::ButtonGap(), GAcFindTargetGap));
	AddNameButton = MakeButton(Tree, TEXT("FindTargetAddName"), LOCTEXT("AddName", "Add Name"),
		EAcUiButtonRole::Primary);
	AddNameButton->OnPayloadClicked().AddUObject(this, &UAcFindTargetWidget::HandleAddNameClicked);
	AddSelectedButton = MakeButton(Tree, TEXT("FindTargetAddSelected"),
		LOCTEXT("AddSelected", "Add Selected Target"), EAcUiButtonRole::Secondary);
	AddSelectedButton->OnPayloadClicked().AddUObject(this, &UAcFindTargetWidget::HandleAddSelectedClicked);
	RemoveButton = MakeButton(Tree, TEXT("FindTargetRemove"), LOCTEXT("Remove", "Remove"),
		EAcUiButtonRole::Secondary);
	RemoveButton->OnPayloadClicked().AddUObject(this, &UAcFindTargetWidget::HandleRemoveClicked);
	for (UAcUiButton* Button : {AddNameButton.Get(), AddSelectedButton.Get(), RemoveButton.Get()})
	{
		if (UWrapBoxSlot* ButtonSlot = Actions->AddChildToWrapBox(Button))
		{
			ButtonSlot->SetVerticalAlignment(VAlign_Center);
		}
	}
	AddStacked(*Page, Actions, GAcFindTargetGap);
	return Page;
}

void UAcFindTargetWidget::NativeConstruct()
{
	Super::NativeConstruct();
	AcShellGamepad::FollowDevice(*this, [this]() { Refresh(); });
	KeepScrollBarRoom(*NearbyRows);
	KeepScrollBarRoom(*DetectedRows);
	KeepScrollBarRoom(*WatchRows);
	AcTextStyle::OnPresentationRefresh().RemoveAll(this);
	AcTextStyle::OnPresentationRefresh().AddWeakLambda(this, [this]()
	{
		for (UScrollBox* List : {NearbyRows.Get(), DetectedRows.Get(), WatchRows.Get(), OptionsScroll.Get()})
		{
			if (List)
			{
				AcUiKitStyle::ApplyScrollBar(*List, AcUiPresentation::IsHighContrast());
			}
		}
		Refresh();
	});
	for (UScrollBox* List : {NearbyRows.Get(), DetectedRows.Get(), WatchRows.Get(), OptionsScroll.Get()})
	{
		AcUiKitStyle::ApplyScrollBar(*List, AcUiPresentation::IsHighContrast());
	}
	SetWindowOpen(bWindowOpen);
}

void UAcFindTargetWidget::NativeDestruct()
{
	AcTextStyle::OnPresentationRefresh().RemoveAll(this);
	Super::NativeDestruct();
}

void UAcFindTargetWidget::NativeTick(const FGeometry& MyGeometry, float InDeltaTime)
{
	Super::NativeTick(MyGeometry, InDeltaTime);
	if (!bWindowOpen || !Domain)
	{
		return;
	}
	if (Domain->GetChangeSerial() != ShownSerial)
	{
		Refresh();
	}
	else if (ActiveTab == WatchListTab && Domain->GetSelectedName() != ShownSelectedName)
	{
		RefreshWatchButtons();
	}
}

void UAcFindTargetWidget::SetWindowOpen(const bool bOpen)
{
	if (bOpen && !bWindowOpen)
	{
		// Each open starts on Nearby, with the Name field and Exact name cleared (find_target.md "Watch List").
		ActiveTab = NearbyTab;
		SelectedWatchIndex = INDEX_NONE;
		if (NameField)
		{
			NameField->SetText(FText::GetEmpty());
		}
		if (ExactCheck)
		{
			ExactCheck->SetIsChecked(false);
		}
		if (WindowChrome)
		{
			WindowChrome->GetTabStrip()->SetSelectedIndex(ActiveTab);
		}
		if (Pages)
		{
			Pages->SetActiveWidgetIndex(ActiveTab);
		}
	}
	if (!bOpen && bWindowOpen && FSlateApplication::IsInitialized())
	{
		// A field still typing gives the keyboard back to the game.
		for (UAcUiTextField* Field : {NearbyFilterField.Get(), FilterField.Get(), NameField.Get()})
		{
			if (Field && Field->HasKeyboardFocus())
			{
				FSlateApplication::Get().SetAllUserFocusToGameViewport();
			}
		}
	}
	bWindowOpen = bOpen;
	SyncNearbyInFront();
	// Only the frame takes clicks; the viewport-sized root passes the rest through (ADR 0046 P2).
	SetVisibility(bWindowOpen ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
	if (bWindowOpen)
	{
		Refresh();
		RequestLayoutSettle();
	}
}

void UAcFindTargetWidget::ShowTab(const int32 Tab)
{
	if (Tab < 0 || Tab >= TabCount)
	{
		return;
	}
	ActiveTab = Tab;
	if (WindowChrome)
	{
		WindowChrome->GetTabStrip()->SetSelectedIndex(Tab);
	}
	if (Pages)
	{
		Pages->SetActiveWidgetIndex(Tab);
	}
	SyncNearbyInFront();
	Refresh();
	RequestLayoutSettle();
}

void UAcFindTargetWidget::HandleTabSelected(const int32 Index)
{
	ShowTab(Index);
}

void UAcFindTargetWidget::Refresh()
{
	if (!Domain || !Pages)
	{
		return;
	}
	TGuardValue<bool> Guard(bRefreshing, true);
	ShownSerial = Domain->GetChangeSerial();
	RefreshNearby();
	RefreshDetected();
	RefreshWatchList();
	RefreshOptions();
}

//~ Detected

UAcUiListRow* UAcFindTargetWidget::AcquireDetectedRow(const int32 Index)
{
	while (DetectedRowPool.Num() <= Index)
	{
		UAcUiListRow* Row = WidgetTree->ConstructWidget<UAcUiListRow>(UAcUiListRow::StaticClass(),
			FName(*FString::Printf(TEXT("FindTargetDetectedRow%d"), DetectedRowPool.Num())));
		Row->SetColumns(DetectedColumns());
		Row->SetCellTone(1, EAcUiTone::Positive);
		Row->SetActionCursor(true);
		Row->OnPayloadClicked().AddUObject(this, &UAcFindTargetWidget::HandleDetectedRowClicked);
		if (UScrollBoxSlot* RowSlot = Cast<UScrollBoxSlot>(DetectedRows->AddChild(Row)))
		{
			RowSlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, GAcFindTargetRowGap));
		}
		DetectedRowPool.Add(Row);
	}
	return DetectedRowPool[Index];
}

void UAcFindTargetWidget::RefreshDetected()
{
	int32 Shown = 0;
	const FString Filter = FilterText.TrimStartAndEnd();
	for (const AcFindTarget::FTarget& Target : Domain->GetDetected())
	{
		if (!Filter.IsEmpty() && !Target.Name.Contains(Filter, ESearchCase::IgnoreCase))
		{
			continue;
		}
		UAcUiListRow* Row = AcquireDetectedRow(Shown++);
		Row->SetCells({FText::FromString(Target.Name), FText::FromString(AcFindTarget::FormatDistance(Target.DistanceMeters))});
		FAcUiPayload Payload;
		Payload.Key = GAcFindTargetTargetKey;
		Payload.Id = Target.ObjectIid;
		Row->SetPayload(Payload);
		Row->SetRowTooltip(LOCTEXT("DetectedRowTooltip", "Select it and make where it is now your destination."));
		Row->SetVisibility(ESlateVisibility::Visible);
	}
	for (int32 Index = Shown; Index < DetectedRowPool.Num(); ++Index)
	{
		DetectedRowPool[Index]->SetVisibility(ESlateVisibility::Collapsed);
	}
	const bool bAnyName = Domain->GetWatchList().ContainsByPredicate(
		[](const AcFindTarget::FWatchName& Name) { return Name.bEnabled; });
	if (Shown > 0)
	{
		DetectedState->SetVisibility(ESlateVisibility::Collapsed);
		return;
	}
	if (!Domain->GetOptions().bWatch)
	{
		DetectedState->SetState(EAcUiStateKind::Empty, LOCTEXT("WatchOffTitle", "Not watching"),
			LOCTEXT("WatchOffDetail", "Turn on Watch for Targets on the Options tab."));
	}
	else if (!bAnyName)
	{
		DetectedState->SetState(EAcUiStateKind::Empty, LOCTEXT("NothingWatchedTitle", "No names to watch for"),
			LOCTEXT("NothingWatchedDetail", "Add names on the Watch List tab."));
	}
	else if (!Filter.IsEmpty() && !Domain->GetDetected().IsEmpty())
	{
		DetectedState->SetState(EAcUiStateKind::Empty, LOCTEXT("NoMatchTitle", "No match"),
			LOCTEXT("NoMatchDetail", "No detected target has that in its name."));
	}
	else
	{
		DetectedState->SetState(EAcUiStateKind::Empty, LOCTEXT("NoneDetectedTitle", "Nothing detected"),
			FText::Format(LOCTEXT("NoneDetectedDetail", "Nothing on your list is within {0}."),
				FText::FromString(AcFindTarget::FormatDistance(Domain->GetOptions().DetectionRange))));
	}
	DetectedState->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
}

void UAcFindTargetWidget::HandleFilterChanged(const FText& Text)
{
	FilterText = Text.ToString();
	if (Domain && !bRefreshing)
	{
		RefreshDetected();
	}
}

void UAcFindTargetWidget::HandleDetectedRowClicked(UAcUiListRow& Row, const FAcUiPayload& Payload)
{
	(void)Row;
	if (Domain && Payload.Key == GAcFindTargetTargetKey)
	{
		Domain->ActivateTarget(Payload.Id);
	}
}

//~ Watch List

int32 UAcFindTargetWidget::AcquireWatchRow(const int32 Index)
{
	while (WatchRowPool.Num() <= Index)
	{
		const int32 RowIndex = WatchRowPool.Num();
		UHorizontalBox* Line = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(),
			FName(*FString::Printf(TEXT("FindTargetWatchLine%d"), RowIndex)));
		UAcUiCheckBox* Check = WidgetTree->ConstructWidget<UAcUiCheckBox>(UAcUiCheckBox::StaticClass(),
			FName(*FString::Printf(TEXT("FindTargetWatchOn%d"), RowIndex)));
		Check->OnPayloadCheckChanged().AddUObject(this, &UAcFindTargetWidget::HandleWatchRowChecked);
		if (UHorizontalBoxSlot* CheckSlot = Line->AddChildToHorizontalBox(Check))
		{
			CheckSlot->SetVerticalAlignment(VAlign_Center);
			CheckSlot->SetPadding(FMargin(2.0f, 0.0f, 6.0f, 0.0f));
		}
		UAcUiListRow* Row = WidgetTree->ConstructWidget<UAcUiListRow>(UAcUiListRow::StaticClass(),
			FName(*FString::Printf(TEXT("FindTargetWatchRow%d"), RowIndex)));
		Row->SetColumns(WatchColumns());
		Row->SetCellTone(1, EAcUiTone::Muted);
		Row->OnPayloadClicked().AddUObject(this, &UAcFindTargetWidget::HandleWatchRowClicked);
		if (UHorizontalBoxSlot* RowSlot = Line->AddChildToHorizontalBox(Row))
		{
			RowSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
		}
		if (UScrollBoxSlot* LineSlot = Cast<UScrollBoxSlot>(WatchRows->AddChild(Line)))
		{
			LineSlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, GAcFindTargetRowGap));
		}
		WatchLinePool.Add(Line);
		WatchCheckPool.Add(Check);
		WatchRowPool.Add(Row);
	}
	return Index;
}

void UAcFindTargetWidget::RefreshWatchList()
{
	const TConstArrayView<AcFindTarget::FWatchName> List = Domain->GetWatchList();
	if (!List.IsValidIndex(SelectedWatchIndex))
	{
		SelectedWatchIndex = INDEX_NONE;
	}
	for (int32 Index = 0; Index < List.Num(); ++Index)
	{
		AcquireWatchRow(Index);
		const AcFindTarget::FWatchName& Name = List[Index];
		FAcUiPayload Payload;
		Payload.Key = GAcFindTargetWatchKey;
		Payload.Id = Index;
		UAcUiListRow* Row = WatchRowPool[Index];
		Row->SetCells({FText::FromString(Name.Text),
			Name.bExact ? LOCTEXT("KindExact", "Exact") : LOCTEXT("KindContains", "Contains")});
		Row->SetPayload(Payload);
		Row->SetSelected(Index == SelectedWatchIndex);
		// An off name is drawn dimmed (find_target.md "Watch List").
		Row->SetUnavailable(!Name.bEnabled);
		UAcUiCheckBox* Check = WatchCheckPool[Index];
		Check->SetPayload(Payload);
		Check->SetIsChecked(Name.bEnabled);
		Check->SetToolTipText(Name.bEnabled ? LOCTEXT("WatchRowOnTooltip", "Watching for this name. Untick to pause it.")
			: LOCTEXT("WatchRowOffTooltip", "Paused. Tick to watch for this name again."));
		WatchLinePool[Index]->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	}
	for (int32 Index = List.Num(); Index < WatchLinePool.Num(); ++Index)
	{
		WatchLinePool[Index]->SetVisibility(ESlateVisibility::Collapsed);
	}
	WatchState->SetVisibility(List.IsEmpty() ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
	RefreshWatchButtons();
}

void UAcFindTargetWidget::RefreshWatchButtons()
{
	if (!Domain || !AddNameButton)
	{
		return;
	}
	const bool bExact = ExactCheck && ExactCheck->IsChecked();
	const TConstArrayView<AcFindTarget::FWatchName> List = Domain->GetWatchList();
	const AcFindTarget::EAddResult NameResult = AcFindTarget::CanAdd(List, NameField ? NameField->GetText().ToString()
		: FString(), bExact);
	AddNameButton->SetIsEnabled(NameResult == AcFindTarget::EAddResult::Added);
	AddNameButton->SetTooltip(NameResult == AcFindTarget::EAddResult::Added
		? LOCTEXT("AddNameTooltip", "Add this name to the list.") : AddRefusal(NameResult), true);
	ShownSelectedName = Domain->GetSelectedName();
	const AcFindTarget::EAddResult SelectedResult = AcFindTarget::CanAdd(List, ShownSelectedName, bExact);
	AddSelectedButton->SetIsEnabled(SelectedResult == AcFindTarget::EAddResult::Added);
	AddSelectedButton->SetTooltip(ShownSelectedName.IsEmpty()
		? LOCTEXT("AddSelectedNone", "Select something in the world first.")
		: SelectedResult == AcFindTarget::EAddResult::Added
			? FText::Format(LOCTEXT("AddSelectedTooltip", "Add \"{0}\" to the list."), FText::FromString(ShownSelectedName))
			: AddRefusal(SelectedResult), true);
	RemoveButton->SetIsEnabled(SelectedWatchIndex != INDEX_NONE);
	RemoveButton->SetTooltip(SelectedWatchIndex != INDEX_NONE
		? LOCTEXT("RemoveTooltip", "Remove the selected name from the list.")
		: LOCTEXT("RemoveNone", "Select a name on the list first."), true);
}

void UAcFindTargetWidget::AddFromNameField()
{
	if (!Domain || !NameField)
	{
		return;
	}
	if (Domain->AddWatchName(NameField->GetText().ToString(), ExactCheck && ExactCheck->IsChecked()) ==
		AcFindTarget::EAddResult::Added)
	{
		NameField->SetText(FText::GetEmpty());
	}
	Refresh();
}

void UAcFindTargetWidget::HandleNameChanged(const FText& Text)
{
	(void)Text;
	if (!bRefreshing)
	{
		RefreshWatchButtons();
	}
}

void UAcFindTargetWidget::HandleNameCommitted(const FText& Text, const ETextCommit::Type CommitMethod)
{
	(void)Text;
	if (CommitMethod == ETextCommit::OnEnter)
	{
		AddFromNameField();
	}
}

void UAcFindTargetWidget::HandleExactChanged(UAcUiCheckBox& CheckBox, const bool bChecked, const FAcUiPayload& Payload)
{
	(void)CheckBox;
	(void)bChecked;
	(void)Payload;
	RefreshWatchButtons();
}

void UAcFindTargetWidget::HandleWatchRowClicked(UAcUiListRow& Row, const FAcUiPayload& Payload)
{
	(void)Row;
	if (Payload.Key != GAcFindTargetWatchKey)
	{
		return;
	}
	SelectedWatchIndex = static_cast<int32>(Payload.Id);
	for (int32 Index = 0; Index < WatchRowPool.Num(); ++Index)
	{
		WatchRowPool[Index]->SetSelected(Index == SelectedWatchIndex);
	}
	RefreshWatchButtons();
}

void UAcFindTargetWidget::HandleWatchRowChecked(UAcUiCheckBox& CheckBox, const bool bChecked, const FAcUiPayload& Payload)
{
	(void)CheckBox;
	if (!bRefreshing && Domain && Payload.Key == GAcFindTargetWatchKey)
	{
		Domain->SetWatchNameEnabled(static_cast<int32>(Payload.Id), bChecked);
	}
}

void UAcFindTargetWidget::HandleAddNameClicked(UAcUiButton& Button, const FAcUiPayload& Payload)
{
	(void)Button;
	(void)Payload;
	AddFromNameField();
}

void UAcFindTargetWidget::HandleAddSelectedClicked(UAcUiButton& Button, const FAcUiPayload& Payload)
{
	(void)Button;
	(void)Payload;
	if (Domain)
	{
		Domain->AddWatchName(Domain->GetSelectedName(), ExactCheck && ExactCheck->IsChecked());
		Refresh();
	}
}

void UAcFindTargetWidget::HandleRemoveClicked(UAcUiButton& Button, const FAcUiPayload& Payload)
{
	(void)Button;
	(void)Payload;
	if (Domain && SelectedWatchIndex != INDEX_NONE)
	{
		Domain->RemoveWatchName(SelectedWatchIndex);
		SelectedWatchIndex = INDEX_NONE;
		Refresh();
	}
}

//~ Tests

int32 UAcFindTargetWidget::GetShownDetectedRows() const
{
	return static_cast<int32>(Algo::CountIf(DetectedRowPool, [](const UAcUiListRow* Row)
	{
		return Row && Row->GetVisibility() != ESlateVisibility::Collapsed;
	}));
}

int32 UAcFindTargetWidget::GetShownWatchRows() const
{
	return static_cast<int32>(Algo::CountIf(WatchLinePool, [](const UHorizontalBox* Line)
	{
		return Line && Line->GetVisibility() != ESlateVisibility::Collapsed;
	}));
}

UAcUiListRow* UAcFindTargetWidget::GetDetectedRow(const int32 Index) const
{
	return DetectedRowPool.IsValidIndex(Index) ? DetectedRowPool[Index].Get() : nullptr;
}

UAcUiListRow* UAcFindTargetWidget::GetWatchRow(const int32 Index) const
{
	return WatchRowPool.IsValidIndex(Index) ? WatchRowPool[Index].Get() : nullptr;
}

UAcUiCheckBox* UAcFindTargetWidget::GetWatchRowCheck(const int32 Index) const
{
	return WatchCheckPool.IsValidIndex(Index) ? WatchCheckPool[Index].Get() : nullptr;
}

#undef LOCTEXT_NAMESPACE
