// #2528 S2: the spell bar's grid. The player resizes the bar in Edit HUD (its top-right grip, whole 54-unit slots, as
// many as the screen holds; its saved `size` is the slot area) and picks its scroll (the element option `scroll`): sideways fills each
// column top to bottom, then the next (one row is the bar as it always was); up and down fills each row, then the next
// (one column is an edge bar). The tab arrows sit at a classic row's ends, else in the header, flanking the strip, or a
// compact "< n >" stepper on a bar narrower than the strip.

#include "AcActionBar.h"
#include "AcActionBarDomain.h"
#include "AcActionBarMetrics.h"
#include "AcActionBarSlotWidget.h"
#include "AcLayoutProfileStore.h"
#include "AcSpellBarCells.h"
#include "AcSpellBarWindows.h"
#include "AcTextStyle.h"
#include "AcUiSlotGrid.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/ScrollBox.h"
#include "Components/SizeBox.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiItemSlot.h"
#include "Kit/AcUiKitMetrics.h"
#include "Kit/AcUiTabStrip.h"
#include "Layout/FlowDirection.h"

#define LOCTEXT_NAMESPACE "MattekarActionBar"

static const TCHAR* const GAcSpellBarScrollKey = TEXT("scroll");
static const TCHAR* const GAcSpellBarHorizontal = TEXT("horizontal");
static const TCHAR* const GAcSpellBarVertical = TEXT("vertical");
static const TCHAR* const GAcSpellBarArrowsKey = TEXT("arrows");
static const TCHAR* const GAcSpellBarArrowsShown = TEXT("shown");
static const TCHAR* const GAcSpellBarArrowsHidden = TEXT("hidden");
static const TCHAR* const GAcSpellBarTabsKey = TEXT("tabs");
static const TCHAR* const GAcSpellBarTabsAlways = TEXT("always");
static const TCHAR* const GAcSpellBarTabsEditHud = TEXT("edit_hud");

static constexpr double GAcSpellPitch = AcActionBarMetrics::SlotSize;
/** The scroll bar's room beside the cells, across the scroll axis. */
static constexpr double GAcSpellScrollRoom = AcActionBarMetrics::ScrollBarGap + AcUiKitMetrics::ListScrollBarThickness;
/** #3209: the endowment's slot and its gap at the row's left. */
static constexpr double GAcEndowmentRoom = AcActionBarMetrics::SlotSize + AcActionBarMetrics::TabArrowGap;

// A split tab saves a spell in any cell the largest bar shows.
static_assert(AcActionBarMetrics::MaxColumns * AcActionBarMetrics::MaxRows <= AcLayoutProfileFormat::MaxSpellTabCells,
	"the largest spell bar has more cells than a split tab can save");

static FIntPoint SpellBarMaxShape()
{
	return FIntPoint(AcActionBarMetrics::MaxColumns, AcActionBarMetrics::MaxRows);
}

static EAcUiSlotFill SpellBarFill(bool bVertical)
{
	return bVertical ? EAcUiSlotFill::RowMajor : EAcUiSlotFill::ColumnMajor;
}

static void PaintInsertMarker(UBorder& Marker, EAcUiItemSlotDrop Verdict)
{
	Marker.SetVisibility(Verdict == EAcUiItemSlotDrop::None ? ESlateVisibility::Hidden : ESlateVisibility::HitTestInvisible);
	Marker.SetBrushColor(AcTextStyle::Color(Verdict == EAcUiItemSlotDrop::Reject
		? AcTextStyle::EAcPaletteRole::Negative : AcTextStyle::EAcPaletteRole::AccentStrong, 1.0f));
}

static void PlaceOnCanvas(UWidget& Widget, const FVector2D& Position, const FVector2D& Size)
{
	if (UCanvasPanelSlot* CanvasSlot = Cast<UCanvasPanelSlot>(Widget.Slot))
	{
		CanvasSlot->SetAutoSize(false);
		CanvasSlot->SetPosition(Position);
		CanvasSlot->SetSize(Size);
	}
}

FIntPoint UAcActionBarWidget::GetGridShape() const
{
	FVector2D Size = AcUiSlotGrid::SizeOfShape(FIntPoint(AcActionBarMetrics::DefaultColumns, 1), GAcSpellPitch);
	if (SpellSlotArea && SpellSlotArea->GetWidthOverride() > 0.0f && SpellSlotArea->GetHeightOverride() > 0.0f)
	{
		Size = FVector2D(SpellSlotArea->GetWidthOverride(), SpellSlotArea->GetHeightOverride());
	}
	return AcUiSlotGrid::ShapeFromSize(Size, GAcSpellPitch).ComponentMin(SpellBarMaxShape());
}

bool UAcActionBarWidget::IsVerticalScroll() const
{
	return PreviewVertical.IsSet() ? PreviewVertical.GetValue() : GetElementOptionChoice(GAcSpellBarScrollKey) == 1;
}

bool UAcActionBarWidget::AreSpellArrowsShown() const
{
	return GetElementOptionChoice(GAcSpellBarArrowsKey) != 1;
}

bool UAcActionBarWidget::AreSpellTabsShown() const
{
	return GetElementOptionChoice(GAcSpellBarTabsKey) != 1 || IsHudLayoutUnlocked();
}

bool UAcActionBarWidget::IsSpellHeaderShown() const
{
	return SpellHeader != nullptr && SpellHeader->GetVisibility() != ESlateVisibility::Collapsed;
}

void UAcActionBarWidget::GetElementOptions(TArray<FAcHudElementOption>& OutOptions) const
{
	FAcHudElementOption& Scroll = OutOptions.AddDefaulted_GetRef();
	Scroll.Key = GAcSpellBarScrollKey;
	Scroll.Caption = LOCTEXT("ScrollCaption", "Scroll");
	Scroll.Choices.Add({GAcSpellBarHorizontal, LOCTEXT("ScrollHorizontal", "Horizontal")});
	Scroll.Choices.Add({GAcSpellBarVertical, LOCTEXT("ScrollVertical", "Vertical")});
	// #2536 (review 28): "an option to disable the scroll arrows on the edit hud settings".
	FAcHudElementOption& Arrows = OutOptions.AddDefaulted_GetRef();
	Arrows.Key = GAcSpellBarArrowsKey;
	Arrows.Caption = LOCTEXT("ArrowsCaption", "Spell Arrows");
	Arrows.Choices.Add({GAcSpellBarArrowsShown, LOCTEXT("ArrowsShown", "Shown")});
	Arrows.Choices.Add({GAcSpellBarArrowsHidden, LOCTEXT("ArrowsHidden", "Hidden")});
	// #2655 (review 31): "an option to hide spell tabs outside of edit mode, that lets players make sleeker bars".
	FAcHudElementOption& Tabs = OutOptions.AddDefaulted_GetRef();
	Tabs.Key = GAcSpellBarTabsKey;
	Tabs.Caption = LOCTEXT("TabsCaption", "Show Tabs");
	Tabs.Choices.Add({GAcSpellBarTabsAlways, LOCTEXT("TabsAlways", "Always")});
	Tabs.Choices.Add({GAcSpellBarTabsEditHud, LOCTEXT("TabsEditHud", "Only in Edit HUD")});
}

void UAcActionBarWidget::OnElementOptionsChanged()
{
	ApplyGridShape();
}

FVector2D UAcActionBarWidget::SnapResizeSize(const FVector2D& Desired, const FVector2D& Maximum) const
{
	return AcUiSlotGrid::SnapSizeWithin(Desired, GAcSpellPitch, SpellBarMaxShape(), Maximum);
}

bool UAcActionBarWidget::IsResizeOffered() const
{
	// The grip is the spell bar's: in melee and missile stance the combat pane keeps its 720.
	return SpellPane != nullptr && SpellPane->GetVisibility() != ESlateVisibility::Collapsed;
}

bool UAcActionBarWidget::ReshapeForResize()
{
	// The arrows may leave or join the row at any shape, so the frame is always measured again.
	ApplyGridShape();
	return true;
}

bool UAcActionBarWidget::NativeSettleMeasure()
{
	// A resize, a profile's size or Reset changed the slot area: the grid follows in the paint that shows it.
	return ApplyGridShape();
}

void UAcActionBarWidget::MeasureTabStrip()
{
	TabStripWidth = 0.0;
	if (SpellTabs == nullptr)
	{
		return;
	}
	// Its own desired width (one line of segments), measured even while the compact stepper hides it.
	const TSharedRef<SWidget> Strip = SpellTabs->TakeWidget();
	Strip->SlatePrepass(1.0f);
	TabStripWidth = Strip->GetDesiredSize().X;
}

UAcActionBarWidget::FSpellBarLayout UAcActionBarWidget::ComputeGridLayout() const
{
	FSpellBarLayout Layout;
	Layout.Shape = GetGridShape();
	Layout.bVertical = IsVerticalScroll();
	Layout.bSpellArrows = AreSpellArrowsShown();
	Layout.bTabs = AreSpellTabsShown();
	Layout.bEndowment = IsEndowmentShown();
	// #2655: with the tabs hidden the header holds no strip, so the strip's width decides nothing.
	const double StripWidth = Layout.bTabs ? TabStripWidth : 0.0;
	const double ViewWidth = Layout.Shape.X * GAcSpellPitch +
		(Layout.bVertical ? GAcSpellScrollRoom : AcActionBarMetrics::GridSlack) +
		(Layout.bEndowment ? GAcEndowmentRoom : 0.0);
	const double RowArrows = Layout.bSpellArrows
		? 2.0 * (AcActionBarMetrics::TabArrowWidth + AcActionBarMetrics::TabArrowGap) : 0.0;
	const double HeaderArrows = Layout.bSpellArrows
		? 2.0 * (AcActionBarMetrics::HeaderArrowWidth + AcActionBarMetrics::TabArrowGap) : 0.0;
	Layout.bClassic = !Layout.bVertical && Layout.Shape.Y == 1 && ViewWidth + RowArrows >= StripWidth;
	Layout.bCompact = Layout.bTabs && !Layout.bClassic && ViewWidth < StripWidth + HeaderArrows;
	return Layout;
}

bool UAcActionBarWidget::ApplyGridShape()
{
	if (SpellScroll == nullptr || SpellRow == nullptr || SpellRowBox == nullptr || SpellHeader == nullptr)
	{
		return false;
	}
	const FSpellBarLayout Layout = ComputeGridLayout();
	if (Layout == AppliedLayout)
	{
		return false;
	}
	const bool bArrangementChanged = AppliedLayout.Shape == FIntPoint::ZeroValue || Layout.bClassic != AppliedLayout.bClassic ||
		Layout.bCompact != AppliedLayout.bCompact || Layout.bSpellArrows != AppliedLayout.bSpellArrows ||
		Layout.bTabs != AppliedLayout.bTabs || Layout.bEndowment != AppliedLayout.bEndowment;
	if (Layout.bVertical != AppliedLayout.bVertical || AppliedLayout.Shape == FIntPoint::ZeroValue)
	{
		// The scroll bar's room on the side the bar scrolls along; a new scroll starts at the first spell.
		SpellScroll->SetOrientation(Layout.bVertical ? Orient_Vertical : Orient_Horizontal);
		SpellScroll->SetScrollbarPadding(Layout.bVertical
			? FMargin(AcActionBarMetrics::ScrollBarGap, 0.0f, 0.0f, 0.0f)
			: FMargin(0.0f, AcActionBarMetrics::ScrollBarGap, 0.0f, 0.0f));
		SpellScroll->ScrollToStart();
	}
	// The view: the cells the bar shows, the slack a drop past the last spell marks its place in, the scroll bar's room;
	// a classic row holds its arrows too.
	const FVector2D Cells = AcUiSlotGrid::SizeOfShape(Layout.Shape, GAcSpellPitch);
	FVector2D View = Layout.bVertical
		? Cells + FVector2D(GAcSpellScrollRoom, AcActionBarMetrics::GridSlack)
		: Cells + FVector2D(AcActionBarMetrics::GridSlack, GAcSpellScrollRoom);
	if (Layout.bClassic && Layout.bSpellArrows)
	{
		View.X += 2.0 * (AcActionBarMetrics::TabArrowWidth + AcActionBarMetrics::TabArrowGap);
	}
	if (Layout.bEndowment)
	{
		View.X += GAcEndowmentRoom;
	}
	SpellRow->SetWidthOverride(View.X);
	SpellRow->SetHeightOverride(View.Y);
	if (bArrangementChanged)
	{
		ArrangeTabControls(Layout);
	}
	AppliedLayout = Layout;
	LayoutCells();
	FitSpellTip();
	return true;
}

void UAcActionBarWidget::ArrangeTabControls(const FSpellBarLayout& Layout)
{
	// Rebuilt in order: UPanelWidget::InsertChildAt does not reorder a live Slate box.
	SpellHeader->ClearChildren();
	SpellRowBox->ClearChildren();
	if (SpellArrowRow)
	{
		SpellArrowRow->ClearChildren();
	}
	// An arrow left out of the layout keeps its last geometry: collapsed, so it never takes a press as a HUD blocker.
	for (USizeBox* ArrowBox : {PreviousSpellBox.Get(), NextSpellBox.Get(), PreviousTabBox.Get(), NextTabBox.Get()})
	{
		if (UWidget* Arrow = ArrowBox ? ArrowBox->GetContent() : nullptr)
		{
			Arrow->SetVisibility(ESlateVisibility::Collapsed);
		}
	}
	const auto AddArrow = [](UHorizontalBox* Box, USizeBox* ArrowBox, const FMargin& ArrowPadding, bool bInRow)
	{
		if (Box == nullptr || ArrowBox == nullptr)
		{
			return;
		}
		ArrowBox->SetWidthOverride(bInRow ? AcActionBarMetrics::TabArrowWidth : AcActionBarMetrics::HeaderArrowWidth);
		if (bInRow)
		{
			ArrowBox->SetHeightOverride(AcActionBarMetrics::SlotSize);
		}
		else
		{
			ArrowBox->ClearHeightOverride();
		}
		if (UWidget* Arrow = ArrowBox->GetContent())
		{
			Arrow->SetVisibility(ESlateVisibility::Visible);
		}
		if (UHorizontalBoxSlot* ArrowSlot = Box->AddChildToHorizontalBox(ArrowBox))
		{
			ArrowSlot->SetPadding(ArrowPadding);
			ArrowSlot->SetVerticalAlignment(bInRow ? VAlign_Top : VAlign_Fill);
		}
	};
	const FMargin BeforeGap(0.0f, 0.0f, AcActionBarMetrics::TabArrowGap, 0.0f);
	const FMargin AfterGap(AcActionBarMetrics::TabArrowGap, 0.0f, 0.0f, 0.0f);
	// The spell arrows (#2536): at a classic row's ends; flanking the strip in the header; on a compact bar, whose header
	// is the tab stepper, on their own line under it.
	UHorizontalBox* const SpellArrowsIn = !Layout.bSpellArrows ? nullptr
		: Layout.bClassic ? SpellRowBox.Get() : Layout.bCompact ? SpellArrowRow.Get() : SpellHeader.Get();
	if (Layout.bCompact)
	{
		AddArrow(SpellHeader, PreviousTabBox, BeforeGap, false);
		if (UHorizontalBoxSlot* NumberSlot = SpellHeader->AddChildToHorizontalBox(TabNumberBox))
		{
			NumberSlot->SetVerticalAlignment(VAlign_Center);
		}
		AddArrow(SpellHeader, NextTabBox, AfterGap, false);
		AddArrow(SpellArrowsIn, PreviousSpellBox, BeforeGap, false);
		AddArrow(SpellArrowsIn, NextSpellBox, AfterGap, false);
	}
	else
	{
		if (SpellArrowsIn == SpellHeader)
		{
			AddArrow(SpellHeader, PreviousSpellBox, BeforeGap, false);
		}
		if (Layout.bTabs)
		{
			if (UHorizontalBoxSlot* StripSlot = SpellHeader->AddChildToHorizontalBox(TabIndicators))
			{
				StripSlot->SetVerticalAlignment(VAlign_Center);
			}
		}
		if (SpellArrowsIn == SpellHeader)
		{
			AddArrow(SpellHeader, NextSpellBox, AfterGap, false);
		}
	}
	// #3209: the endowment's slot first, at the very left of the row (before a classic row's arrow), fixed while the
	// grid scrolls.
	if (Layout.bEndowment && EndowmentBox != nullptr)
	{
		if (UHorizontalBoxSlot* EndowmentSlotInRow = SpellRowBox->AddChildToHorizontalBox(EndowmentBox))
		{
			EndowmentSlotInRow->SetPadding(BeforeGap);
			EndowmentSlotInRow->SetVerticalAlignment(VAlign_Top);
		}
	}
	if (SpellArrowsIn == SpellRowBox)
	{
		AddArrow(SpellRowBox, PreviousSpellBox, BeforeGap, true);
	}
	if (UHorizontalBoxSlot* ScrollSlot = SpellRowBox->AddChildToHorizontalBox(SpellScroll))
	{
		ScrollSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
		ScrollSlot->SetVerticalAlignment(VAlign_Fill);
	}
	if (SpellArrowsIn == SpellRowBox)
	{
		AddArrow(SpellRowBox, NextSpellBox, AfterGap, true);
	}
	if (TabIndicators)
	{
		TabIndicators->SetVisibility(Layout.bCompact || !Layout.bTabs ? ESlateVisibility::Collapsed
			: ESlateVisibility::SelfHitTestInvisible);
	}
	if (TabNumberBox)
	{
		// #2590: in the split view a right press on the number opens its tab's menu (NativeOnMouseButtonDown).
		TabNumberBox->SetVisibility(!Layout.bCompact ? ESlateVisibility::Collapsed
			: IsSplitView() ? ESlateVisibility::Visible : ESlateVisibility::HitTestInvisible);
	}
	if (SpellArrowRow)
	{
		SpellArrowRow->SetVisibility(SpellArrowsIn == SpellArrowRow ? ESlateVisibility::SelfHitTestInvisible
			: ESlateVisibility::Collapsed);
	}
	// A classic row keeps its strip at the left, as ever; a header with the arrows sits over the middle of the grid.
	if (UVerticalBoxSlot* HeaderSlot = Cast<UVerticalBoxSlot>(SpellHeader->Slot))
	{
		HeaderSlot->SetHorizontalAlignment(Layout.bClassic ? HAlign_Fill : HAlign_Center);
	}
	// #2655: a header left with nothing in it (the tabs hidden, the arrows in the row or hidden) takes no room, and
	// neither does the gap under it.
	const bool bHeader = SpellHeader->GetChildrenCount() > 0;
	SpellHeader->SetVisibility(bHeader ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
	if (UVerticalBoxSlot* BodySlot = SpellRow->GetParent() != nullptr ? Cast<UVerticalBoxSlot>(SpellRow->GetParent()->Slot)
		: nullptr)
	{
		BodySlot->SetPadding(FMargin(0.0f, bHeader || SpellArrowsIn == SpellArrowRow ? 4.0f : 0.0f, 0.0f, 0.0f));
	}
}

void UAcActionBarWidget::StepSpellSelection(bool bNext)
{
	// #2536: the domain asks for the spell, as a slot's click does; the selection shows when a snapshot does, and the
	// bar scrolls it into view now. #2588: the arrows step in reading order whatever the fill: across the grid's row
	// (every column the tab's spells take), then the next row's first cell, mirrored right to left.
	if (ActionBarDomain == nullptr)
	{
		return;
	}
	const FSpellBarLayout& Layout = AppliedLayout;
	const FIntPoint Shape = Layout.Shape == FIntPoint::ZeroValue ? GetGridShape() : Layout.Shape;
	const EAcUiSlotFill Fill = SpellBarFill(Layout.Shape == FIntPoint::ZeroValue ? IsVerticalScroll() : Layout.bVertical);
	const bool bRightToLeft = FLayoutLocalization::GetLocalizedLayoutDirection() == EFlowDirection::RightToLeft;
	if (IsEndowmentShown())
	{
		StepSpellSelectionWithEndowment(Shape, Fill == EAcUiSlotFill::RowMajor, bNext, bRightToLeft);
		return;
	}
	if (bSplitViewShown)
	{
		// #2590: the split view's own tab, selected through the dispatch (its tab opens first when it is not open).
		const FAcUiActionBarTab* Tab = SplitView.Tabs.IsValidIndex(SplitView.ActiveTab) ? &SplitView.Tabs[SplitView.ActiveTab]
			: nullptr;
		if (Tab == nullptr)
		{
			return;
		}
		if (bShownCellsValid)
		{
			// #2590 PR5: over the tab's cells, gaps skipped.
			const int32 Cell = AcSpellBarCells::StepSelection(ShownCells, Tab->SelectedSpellId, Shape, Fill, bNext,
				bRightToLeft);
			const int32 SlotIndex = Cell != INDEX_NONE ? SlotCells.IndexOfByKey(Cell) : INDEX_NONE;
			if (Tab->Spells.IsValidIndex(SlotIndex) && SelectSplitSlot(SlotIndex))
			{
				ScrollSpellIntoView(Cell);
			}
			return;
		}
		const int32 Selected = Tab->Spells.IndexOfByPredicate([Tab](const FAcUiActionBarSpell& Spell)
		{
			return Spell.SpellId > 0 && Spell.SpellId == Tab->SelectedSpellId;
		});
		const int32 Target = AcUiSlotGrid::StepInReadingOrder(Selected, Tab->Spells.Num(), Shape, Fill, bNext, bRightToLeft);
		if (Tab->Spells.IsValidIndex(Target) && SelectSplitSlot(Target))
		{
			ScrollSpellIntoView(Target);
		}
		return;
	}
	ScrollSpellIntoView(ActionBarDomain->StepSpellSelection([&Shape, Fill, bNext, bRightToLeft](int32 Selected, int32 Count)
	{
		return AcUiSlotGrid::StepInReadingOrder(Selected, Count, Shape, Fill, bNext, bRightToLeft);
	}));
}

void UAcActionBarWidget::SelectEndSpell(bool bLast)
{
	// #3698: retail's FirstSpellSelection / LastSpellSelection: the ends of the order the arrows step through.
	if (ActionBarDomain == nullptr)
	{
		return;
	}
	if (!bLast && IsEndowmentShown())
	{
		// The endowment sits before the tab's first spell.
		SelectEndowment();
		return;
	}
	const FSpellBarLayout& Layout = AppliedLayout;
	const FIntPoint Shape = Layout.Shape == FIntPoint::ZeroValue ? GetGridShape() : Layout.Shape;
	const EAcUiSlotFill Fill = SpellBarFill(Layout.Shape == FIntPoint::ZeroValue ? IsVerticalScroll() : Layout.bVertical);
	const bool bRightToLeft = FLayoutLocalization::GetLocalizedLayoutDirection() == EFlowDirection::RightToLeft;
	auto EndOf = [bLast](TConstArrayView<int32> Order)
	{
		return Order.IsEmpty() ? INDEX_NONE : bLast ? Order.Last() : Order[0];
	};
	if (bSplitViewShown)
	{
		const FAcUiActionBarTab* Tab = SplitView.Tabs.IsValidIndex(SplitView.ActiveTab) ? &SplitView.Tabs[SplitView.ActiveTab]
			: nullptr;
		if (Tab == nullptr)
		{
			return;
		}
		if (bShownCellsValid)
		{
			// Over the tab's cells, gaps skipped.
			TArray<int32> Order = AcUiSlotGrid::ReadingOrder(ShownCells.Num(), Shape, Fill, bRightToLeft);
			Order.RemoveAll([this](int32 Cell) { return !ShownCells.IsValidIndex(Cell) || ShownCells[Cell] == 0; });
			const int32 Cell = EndOf(Order);
			const int32 SlotIndex = Cell != INDEX_NONE ? SlotCells.IndexOfByKey(Cell) : INDEX_NONE;
			if (Tab->Spells.IsValidIndex(SlotIndex) && SelectSplitSlot(SlotIndex))
			{
				ScrollSpellIntoView(Cell);
			}
			return;
		}
		const int32 Target = EndOf(AcUiSlotGrid::ReadingOrder(Tab->Spells.Num(), Shape, Fill, bRightToLeft));
		if (Tab->Spells.IsValidIndex(Target) && SelectSplitSlot(Target))
		{
			ScrollSpellIntoView(Target);
		}
		return;
	}
	ScrollSpellIntoView(ActionBarDomain->StepSpellSelection([&Shape, Fill, bRightToLeft, &EndOf](int32 /*Selected*/, int32 Count)
	{
		return EndOf(AcUiSlotGrid::ReadingOrder(Count, Shape, Fill, bRightToLeft));
	}));
}

TArray<int64> UAcActionBarWidget::ReadSpells(const FAcUiActionBarState& Bar, int32 Tab) const
{
	TArray<int64> Read;
	if (!Bar.Tabs.IsValidIndex(Tab))
	{
		return Read;
	}
	TArray<int32> Cells;
	const UAcSpellBarWindows* Windows = IsSplitView() ? GetSpellBarWindows() : nullptr;
	if (!Windows || !Windows->GetTabCells(Tab, Bar.Tabs[Tab], Cells))
	{
		Cells.Reset();
		for (const FAcUiActionBarSpell& Spell : Bar.Tabs[Tab].Spells)
		{
			Cells.Add(static_cast<int32>(Spell.SpellId));
		}
	}
	const FSpellBarLayout& Layout = AppliedLayout;
	const bool bUnshaped = Layout.Shape == FIntPoint::ZeroValue;
	for (const int32 Cell : AcUiSlotGrid::ReadingOrder(Cells.Num(), bUnshaped ? GetGridShape() : Layout.Shape,
		SpellBarFill(bUnshaped ? IsVerticalScroll() : Layout.bVertical),
		FLayoutLocalization::GetLocalizedLayoutDirection() == EFlowDirection::RightToLeft))
	{
		if (Cells.IsValidIndex(Cell) && Cells[Cell] != 0)
		{
			Read.Add(Cells[Cell]);
		}
	}
	return Read;
}

void UAcActionBarWidget::ScrollSelectionIntoView()
{
	const FAcUiActionBarState* Bar = GetShownBar();
	const FAcUiActionBarTab* Tab = Bar && Bar->Tabs.IsValidIndex(Bar->ActiveTab) ? &Bar->Tabs[Bar->ActiveTab] : nullptr;
	if (!Tab || Tab->SelectedSpellId <= 0)
	{
		return;
	}
	ScrollSpellIntoView(bSplitViewShown && bShownCellsValid ? ShownCells.IndexOfByKey(static_cast<int32>(Tab->SelectedSpellId))
		: Tab->Spells.IndexOfByPredicate([Tab](const FAcUiActionBarSpell& Each) { return Each.SpellId == Tab->SelectedSpellId; }));
}

void UAcActionBarWidget::StepSpellSelectionWithEndowment(const FIntPoint& Shape, bool bVertical, bool bNext,
	bool bRightToLeft)
{
	const EAcUiSlotFill Fill = SpellBarFill(bVertical);
	// #3209: the endowment comes before the tab's first spell in the step (retail's); the step is over the split view's
	// cells (gaps skipped) or the dense bar's spells, in reading order.
	const FAcUiActionBarState* Bar = GetShownBar();
	if (Bar == nullptr || !Bar->Tabs.IsValidIndex(Bar->ActiveTab))
	{
		return;
	}
	const FAcUiActionBarTab& Tab = Bar->Tabs[Bar->ActiveTab];
	const bool bEndowmentSelected = Bar->Endowment.IsSelectedOn(Bar->ActiveTab);
	const bool bCells = bSplitViewShown && bShownCellsValid;
	TArray<int32> Order = AcUiSlotGrid::ReadingOrder(bCells ? ShownCells.Num() : Tab.Spells.Num(), Shape, Fill, bRightToLeft);
	if (bCells)
	{
		Order.RemoveAll([this](int32 Cell) { return ShownCells[Cell] == 0; });
	}
	const int32 Current = bCells
		? (Tab.SelectedSpellId > 0 ? ShownCells.IndexOfByKey(static_cast<int32>(Tab.SelectedSpellId)) : INDEX_NONE)
		: Tab.Spells.IndexOfByPredicate([&Tab](const FAcUiActionBarSpell& Spell)
		{
			return Spell.SpellId > 0 && Spell.SpellId == Tab.SelectedSpellId;
		});
	const int32 Target = StepWithEndowment(Order, Current, bEndowmentSelected, bNext);
	if (Target == UAcActionBarSlotWidget::EndowmentSlotIndex)
	{
		SelectEndowment();
		return;
	}
	if (bCells)
	{
		const int32 SlotIndex = SlotCells.IndexOfByKey(Target);
		if (Tab.Spells.IsValidIndex(SlotIndex) && SelectSplitSlot(SlotIndex))
		{
			ScrollSpellIntoView(Target);
		}
		return;
	}
	if (!Tab.Spells.IsValidIndex(Target))
	{
		return;
	}
	const bool bSent = bSplitViewShown ? SelectSplitSlot(Target)
		: ActionBarDomain != nullptr && ActionBarDomain->SendSpellSelection(Tab.Spells[Target].SpellId);
	if (bSent)
	{
		ScrollSpellIntoView(Target);
	}
}

void UAcActionBarWidget::ScrollSpellIntoView(int32 Index)
{
	const FSpellBarLayout& Layout = AppliedLayout;
	if (SpellScroll == nullptr || Index == INDEX_NONE || Layout.Shape == FIntPoint::ZeroValue)
	{
		return;
	}
	// The spell's line along the scroll axis, and the lines the view shows from the scroll offset.
	const FIntPoint Cell = AcUiSlotGrid::CellOfIndex(Index, Layout.Shape, SpellBarFill(Layout.bVertical));
	const int32 Line = Layout.bVertical ? Cell.Y : Cell.X;
	const int32 VisibleLines = FMath::Max(1, Layout.bVertical ? Layout.Shape.Y : Layout.Shape.X);
	const float Offset = SpellScroll->GetScrollOffset();
	const float Start = static_cast<float>(Line * GAcSpellPitch);
	const float End = static_cast<float>((Line + 1) * GAcSpellPitch);
	const float Shown = static_cast<float>(VisibleLines * GAcSpellPitch);
	if (Start < Offset)
	{
		SpellScroll->SetScrollOffset(Start);
	}
	else if (End > Offset + Shown)
	{
		SpellScroll->SetScrollOffset(End - Shown);
	}
}

void UAcActionBarWidget::LayoutCells()
{
	const FSpellBarLayout& Layout = AppliedLayout;
	if (SpellSlots == nullptr || SpellGridBox == nullptr || Layout.Shape == FIntPoint::ZeroValue)
	{
		return;
	}
	const EAcUiSlotFill Fill = SpellBarFill(Layout.bVertical);
	// Fixed: the cells across the scroll axis; the lines (columns sideways, rows up and down) run along it.
	const int32 Fixed = FMath::Max(1, Layout.bVertical ? Layout.Shape.X : Layout.Shape.Y);
	const int32 VisibleLines = FMath::Max(1, Layout.bVertical ? Layout.Shape.Y : Layout.Shape.X);
	const int32 Count = SlotWidgets.Num();
	// #2590 PR5: the split view's spells sit in their cells, its gaps among them; the dense bar's in order.
	// #9506: a free place after the last while a gamepad puts spells on the bar.
	const int32 FreePlaces = ActionBarDomain && ActionBarDomain->IsShownForPlacing() ? 1 : 0;
	LaidOutLines = FMath::Max(VisibleLines, FMath::DivideAndRoundUp(GetFilledCellCount() + FreePlaces, Fixed));
	const int32 TotalCells = LaidOutLines * Fixed;
	TArray<bool> Taken;
	Taken.Init(false, TotalCells);
	const FVector2D CellSize(GAcSpellPitch, GAcSpellPitch);
	for (int32 Index = 0; Index < Count; ++Index)
	{
		const int32 Cell = GetSlotCell(Index);
		if (Taken.IsValidIndex(Cell))
		{
			Taken[Cell] = true;
		}
		if (SlotWidgets[Index])
		{
			PlaceOnCanvas(*SlotWidgets[Index], FVector2D(AcUiSlotGrid::CellOfIndex(Cell, Layout.Shape, Fill)) * GAcSpellPitch,
				CellSize);
		}
	}
	// #2248: empty wells fill the block the bar shows, and the rest of a scrolled-to last line; PR5: and the gaps.
	WellCells.Reset();
	for (int32 Cell = 0; Cell < TotalCells; ++Cell)
	{
		if (!Taken[Cell])
		{
			WellCells.Add(Cell);
		}
	}
	const int32 WellCount = WellCells.Num();
	while (EmptyWells.Num() < WellCount)
	{
		// The kit's empty well; the pointer passes through to the bar, whose drop lands by the cell under it.
		UAcUiItemSlot* Well = WidgetTree->ConstructWidget<UAcUiItemSlot>(UAcUiItemSlot::StaticClass(),
			*FString::Printf(TEXT("SpellSlotEmpty%d"), EmptyWells.Num()));
		Well->SetTileSize(static_cast<int32>(GAcSpellPitch));
		Well->SetRepaintThrough(SpellSlots);
		Well->SetVisibility(ESlateVisibility::HitTestInvisible);
		EmptyWells.Add(Well);
		SpellSlots->AddChildToCanvas(Well);
	}
	for (int32 Index = 0; Index < EmptyWells.Num(); ++Index)
	{
		UAcUiItemSlot* Well = EmptyWells[Index];
		if (Index < WellCount)
		{
			PlaceOnCanvas(*Well, FVector2D(AcUiSlotGrid::CellOfIndex(WellCells[Index], Layout.Shape, Fill)) * GAcSpellPitch,
				CellSize);
			Well->SetVisibility(ESlateVisibility::HitTestInvisible);
			// A gap drop's verdict stays on its cell's well (the wells are handed out again on each layout).
			Well->SetDropFeedback(WellCells[Index] == ShownGapCell ? ShownInsertVerdict : EAcUiItemSlotDrop::None);
		}
		else
		{
			Well->SetVisibility(ESlateVisibility::Collapsed);
		}
	}
	ShownWellCount = WellCount;
	// The cells laid out, and the room a marker past the last one takes along the scroll axis (inside the view's slack,
	// so a bar its spells fill does not scroll).
	const double Along = LaidOutLines * GAcSpellPitch + AcActionBarMetrics::InsertMarkerWidth;
	const double Across = Fixed * GAcSpellPitch;
	SpellGridBox->SetWidthOverride(Layout.bVertical ? Across : Along);
	SpellGridBox->SetHeightOverride(Layout.bVertical ? Along : Across);
	PlaceInsertMarker();
}

void UAcActionBarWidget::PlaceInsertMarker()
{
	if (InsertMarker == nullptr)
	{
		return;
	}
	const FSpellBarLayout& Layout = AppliedLayout;
	const EAcUiItemSlotDrop Verdict = ShownInsertIndex != INDEX_NONE ? ShownInsertVerdict : EAcUiItemSlotDrop::None;
	PaintInsertMarker(*InsertMarker, Verdict);
	if (Verdict == EAcUiItemSlotDrop::None || Layout.Shape == FIntPoint::ZeroValue)
	{
		return;
	}
	const EAcUiSlotFill Fill = SpellBarFill(Layout.bVertical);
	const int32 Fixed = FMath::Max(1, Layout.bVertical ? Layout.Shape.X : Layout.Shape.Y);
	// The marker runs across the fill: a bar down a cell's left edge where the fill runs across (one sideways row, a
	// block filled across its rows), along its top edge where it runs down (a block filled down its columns, an edge bar).
	const bool bAlongX = Fill == EAcUiSlotFill::RowMajor ? Layout.Shape.X > 1 : Layout.Shape.Y <= 1;
	const double Width = AcActionBarMetrics::InsertMarkerWidth;
	const FVector2D Size = bAlongX ? FVector2D(Width, GAcSpellPitch) : FVector2D(GAcSpellPitch, Width);
	const int32 Index = FMath::Clamp(ShownInsertIndex, 0, GetFilledCellCount());
	FVector2D Position;
	if (Index < LaidOutLines * Fixed || Fixed == 1 || Index == 0)
	{
		// At the leading edge of the cell it goes in (a one-line bar's slack holds the one past its last cell).
		Position = FVector2D(AcUiSlotGrid::CellOfIndex(Index, Layout.Shape, Fill)) * GAcSpellPitch;
	}
	else
	{
		// A full block has no cell past its last spell: the far edge of the last one, inside it.
		const FVector2D Last = FVector2D(AcUiSlotGrid::CellOfIndex(Index - 1, Layout.Shape, Fill)) * GAcSpellPitch;
		Position = Last + (bAlongX ? FVector2D(GAcSpellPitch - Width, 0.0) : FVector2D(0.0, GAcSpellPitch - Width));
	}
	PlaceOnCanvas(*InsertMarker, Position, Size);
}

int32 UAcActionBarWidget::GetSpellInsertIndexAt(const FVector2D& ScreenPosition) const
{
	if (SpellSlots == nullptr)
	{
		return 0;
	}
	// The cells abut at their pitch from the grid's top-left (#2335), in the grid's own space, which follows the scroll.
	// Never a slot's cached geometry: a slot scrolled out of view is culled from the paint, and its geometry stays where
	// it was last painted, over the slots now in view (#2347).
	const FVector2D Local = FVector2D(SpellSlots->GetCachedGeometry().AbsoluteToLocal(ScreenPosition));
	return AcUiSlotGrid::FindInsertIndex(Local, GAcSpellPitch, AppliedLayout.Shape, SpellBarFill(AppliedLayout.bVertical),
		SlotWidgets.Num());
}

void UAcActionBarWidget::ScrollSpellBarForDrag(const FVector2D& ScreenPosition)
{
	if (SpellScroll == nullptr || SpellScroll->GetScrollOffsetOfEnd() <= 0.0f)
	{
		return;
	}
	// #2248: a spell dragged near either end of a bar that scrolls brings the hidden slots in, a step per move, along
	// the axis it scrolls (#2528 S2).
	const FGeometry& Geometry = SpellScroll->GetCachedGeometry();
	const bool bVertical = SpellScroll->GetOrientation() == Orient_Vertical;
	const FVector2D Local = FVector2D(Geometry.AbsoluteToLocal(ScreenPosition));
	const FVector2D Size = FVector2D(Geometry.GetLocalSize());
	const double Along = bVertical ? Local.Y : Local.X;
	const double Extent = bVertical ? Size.Y : Size.X;
	constexpr double EdgeBand = GAcSpellPitch * 0.5;
	constexpr float Step = 12.0f;
	float Offset = SpellScroll->GetScrollOffset();
	if (Along < EdgeBand)
	{
		Offset -= Step;
	}
	else if (Along > Extent - EdgeBand)
	{
		Offset += Step;
	}
	else
	{
		return;
	}
	SpellScroll->SetScrollOffset(FMath::Clamp(Offset, 0.0f, SpellScroll->GetScrollOffsetOfEnd()));
}

void UAcActionBarWidget::PreviewGridForTooling(const FIntPoint& Shape, bool bVertical)
{
	if (!SpellSlotArea)
	{
		return;
	}
	if (!bHasPreviewRestoreSize)
	{
		PreviewRestoreSize = FVector2D(SpellSlotArea->GetWidthOverride(), SpellSlotArea->GetHeightOverride());
		bHasPreviewRestoreSize = true;
	}
	const FVector2D Size = AcUiSlotGrid::SnapSizeWithin(AcUiSlotGrid::SizeOfShape(Shape, GAcSpellPitch), GAcSpellPitch,
		SpellBarMaxShape());
	SpellSlotArea->SetWidthOverride(Size.X);
	SpellSlotArea->SetHeightOverride(Size.Y);
	PreviewVertical = bVertical;
	ApplyGridShape();
}

void UAcActionBarWidget::ClearGridPreview()
{
	PreviewVertical.Reset();
	if (SpellSlotArea && bHasPreviewRestoreSize)
	{
		SpellSlotArea->SetWidthOverride(PreviewRestoreSize.X);
		SpellSlotArea->SetHeightOverride(PreviewRestoreSize.Y);
		bHasPreviewRestoreSize = false;
	}
	ApplyGridShape();
}

#undef LOCTEXT_NAMESPACE
