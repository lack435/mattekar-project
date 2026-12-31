#include "Kit/AcUiHeadedList.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcUiPresentation.h"
#include "AcUiSkin.h"
#include "AcUiTheme.h"
#include "Kit/AcUiKitMetrics.h"
#include "Kit/AcUiKitStyle.h"
#include "Kit/AcUiListRow.h"
#include "Kit/AcUiSkinScrollBar.h"
#include "Kit/AcUiTextWrap.h"

#include "Blueprint/WidgetTree.h"
#include "Components/ScrollBox.h"
#include "Components/SizeBox.h"
#include "HAL/IConsoleManager.h"
#include "Input/HittestGrid.h"
#include "Layout/ArrangedChildren.h"
#include "Layout/Geometry.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Rendering/DrawElements.h"
#include "Types/PaintArgs.h"
#include "UObject/Package.h"
#include "Widgets/SVirtualWindow.h"

// #8779: a table's head row stands over its rows outside a list_box frame (as a vertical box of the two) and sits
// inside the frame under ACUI's kit, at its top, with the rows starting under it and the frame running its full height.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiHeadedListLayoutTest, "Mattekar.UI.Kit.HeadedList.Layout",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace AcUiHeadedListTests
{
	static const FVector2D Size(400.0, 300.0);

	/** Lay Root out at Size and return each widget's rect (in Root's space) among Root's descendants. */
	static void Arrange(const TSharedRef<SWidget>& Widget, const FGeometry& Geometry, const FGeometry& RootGeometry,
		TMap<const SWidget*, FSlateRect>& OutRects)
	{
		FArrangedChildren Arranged(EVisibility::All);
		Widget->ArrangeChildren(Geometry, Arranged);
		for (int32 Index = 0; Index < Arranged.Num(); ++Index)
		{
			const FArrangedWidget& Child = Arranged[Index];
			const FVector2D TopLeft = RootGeometry.AbsoluteToLocal(Child.Geometry.GetAbsolutePosition());
			OutRects.Add(&Child.Widget.Get(), FSlateRect(TopLeft, TopLeft + Child.Geometry.GetLocalSize()));
			Arrange(Child.Widget, Child.Geometry, RootGeometry, OutRects);
		}
	}

	static TMap<const SWidget*, FSlateRect> LayOut(const TSharedRef<SWidget>& Root, float Scale = 1.0f)
	{
		// Two passes: the scroll box's head room reads the head row's desired height from the pass before.
		TMap<const SWidget*, FSlateRect> Rects;
		for (int32 Pass = 0; Pass < 2; ++Pass)
		{
			Root->SlatePrepass(Scale);
			Rects.Reset();
			const FGeometry Geometry = FGeometry::MakeRoot(Size, FSlateLayoutTransform(Scale));
			Arrange(Root, Geometry, Geometry, Rects);
		}
		return Rects;
	}

	static void Near(FAutomationTestBase& Test, const FString& What, double Actual, double Expected)
	{
		Test.TestEqual(What, Actual, Expected, 0.01);
	}

	/** The first descendant of Root of Type, depth first. */
	static const SWidget* FindOfType(const TSharedRef<SWidget>& Root, const FName Type)
	{
		FChildren* Children = Root->GetChildren();
		for (int32 Index = 0; Children && Index < Children->Num(); ++Index)
		{
			const TSharedRef<SWidget> Child = Children->GetChildAt(Index);
			if (Child->GetType() == Type)
			{
				return &Child.Get();
			}
			if (const SWidget* Found = FindOfType(Child, Type))
			{
				return Found;
			}
		}
		return nullptr;
	}

	// Below 1:1 the layout still reserves one unit, but the painted rule must cover a whole pixel.
	static void CheckFractionalRule(FAutomationTestBase& Test, const TSharedRef<SWidget>& Header)
	{
		constexpr float Scale = 0.6f;
		const TMap<const SWidget*, FSlateRect> Rects = LayOut(Header, Scale);
		const SWidget* Rule = FindOfType(Header, TEXT("SAcUiHeaderRule"));
		if (!Test.TestNotNull(TEXT("the unframed header has a rule"), Rule))
		{
			return;
		}
		const FVector2D RuleSize = Rects.FindRef(Rule).GetSize();
		Near(Test, TEXT("the rule keeps one unit in the layout"), RuleSize.Y, 1.0);
		Near(Test, TEXT("the unframed rule spans the header"), RuleSize.X, Size.X);
		const TSharedRef<SVirtualWindow> Window = SNew(SVirtualWindow).Size(Size);
		FHittestGrid Grid;
		const FPaintArgs Args(nullptr, Grid, FVector2D::ZeroVector, 0.0, 0.0f);
		FSlateWindowElementList Elements(Window);
		Rule->Paint(Args, FGeometry::MakeRoot(RuleSize, FSlateLayoutTransform(Scale)), FSlateRect(0, 0, 400, 300),
			Elements, 0, FWidgetStyle(), true);
		const auto& Boxes = Elements.GetUncachedDrawElements().Get<static_cast<uint8>(EElementType::ET_Box)>();
		if (Test.TestEqual(TEXT("the rule paints a solid box"), Boxes.Num(), 1))
		{
			const FSlateBoxElement& Box = Boxes[0];
			Near(Test, TEXT("the rule paints one screen pixel"),
				Box.GetRenderTransform().TransformVector(Box.GetLocalSize()).Y, 1.0);
		}
	}
}

bool FAcUiHeadedListLayoutTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiHeadedListTests;
	IConsoleVariable* SkinVariable = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.Ui.Skin"));
	if (!TestNotNull(TEXT("the skin switch exists"), SkinVariable))
	{
		return false;
	}
	const FString SkinBefore = SkinVariable->GetString();
	const TOptional<EAcUiStyle> OverrideBefore = AcUiPresentation::GetUiStyleOverride();
	ON_SCOPE_EXIT
	{
		SkinVariable->Set(*SkinBefore, ECVF_SetByConsole);
		AcUiPresentation::SetUiStyleOverride(OverrideBefore);
		AcUiTheme::Reload();
	};
	SkinVariable->Set(TEXT(""), ECVF_SetByConsole);
	AcUiPresentation::SetUiStyleOverride(EAcUiStyle::Mattekar);
	AcUiTheme::Reload();

	UPackage* Package = GetTransientPackage();
	UWidgetTree* Tree = NewObject<UWidgetTree>(Package);
	TArray<FAcUiListColumn> Columns;
	Columns.AddDefaulted();
	UAcUiListRow* Header = UAcUiListRow::MakeHeader(*Tree, TEXT("HeadedListHeader"), Columns, {FText::FromString(TEXT("Name"))});
	UScrollBox* Rows = Tree->ConstructWidget<UScrollBox>(UScrollBox::StaticClass(), TEXT("HeadedListRows"));
	UAcUiListRow* Row = Tree->ConstructWidget<UAcUiListRow>(UAcUiListRow::StaticClass(), TEXT("HeadedListRow"));
	Row->SetColumns(Columns);
	Row->SetCells({FText::FromString(TEXT("Holtburg"))});
	Rows->AddChild(Row);
	constexpr float Gap = 4.0f;
	UAcUiHeadedList* Table = UAcUiHeadedList::Make(*Tree, TEXT("HeadedList"), *Header, *Rows, Gap, false);
	USizeBox* State = Tree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("HeadedListState"));
	State->SetHeightOverride(10.0f);
	const FMargin StatePadding(0.0f, 5.0f, 0.0f, 0.0f);
	Table->AddOverlay(*State, StatePadding);
	// A pane below the table that splits the height left under the head row by fill shares (Journal's sheet).
	USizeBox* Below = Tree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("HeadedListBelow"));
	Below->SetHeightOverride(20.0f);
	constexpr float BelowGap = 6.0f;
	Table->SetBelow(*Below, 1.0f, 1.0f, BelowGap);
	const TSharedRef<SWidget> TableSlate = Table->TakeWidget();
	ON_SCOPE_EXIT { AcUiSkinScrollBar::Unwatch(*Rows); Table->ReleaseSlateResources(true); };
	AcUiKitStyle::ApplyScrollBar(*Rows, false, EAcUiSurface::Panel, EAcUiScrollLook::Standard);
	const SWidget* HeaderSlate = Header->GetCachedWidget().Get();
	const SWidget* RowsSlate = Rows->GetCachedWidget().Get();
	const SWidget* StateSlate = State->GetCachedWidget().Get();
	const SWidget* BelowSlate = Below->GetCachedWidget().Get();
	double MattekarBelowTop = 0.0;
	const SWidget* PanelSlate = FindOfType(Rows->GetCachedWidget().ToSharedRef(), TEXT("SScrollPanel"));
	if (!TestNotNull(TEXT("the rows' scroll panel exists"), PanelSlate))
	{
		return false;
	}

	// Mattekar: the header over the rows, Gap between them, the state block over the rows' area.
	{
		TestFalse(TEXT("Mattekar: the head row is not in a list_box"), Table->IsHeadInListBox());
		const TMap<const SWidget*, FSlateRect> Rects = LayOut(TableSlate);
		const FSlateRect HeaderRect = Rects.FindRef(HeaderSlate);
		const FSlateRect RowsRect = Rects.FindRef(RowsSlate);
		TestTrue(TEXT("Mattekar: the head row has height"), HeaderRect.GetSize().Y > 0.0);
		Near(*this, TEXT("Mattekar: the head row is at the top"), HeaderRect.Top, 0.0);
		Near(*this, TEXT("Mattekar: the head row is full width"), HeaderRect.GetSize().X, Size.X);
		Near(*this, TEXT("Mattekar: the rows start Gap under the head row"), RowsRect.Top, HeaderRect.Bottom + Gap);
		// The head row and its gap stay outside the split: the rows and Below share what is left under them.
		MattekarBelowTop = Rects.FindRef(BelowSlate).Top;
		Near(*this, TEXT("Mattekar: the rows take their share"), RowsRect.GetSize().Y, (Size.Y - RowsRect.Top - BelowGap) / 2.0);
		Near(*this, TEXT("Mattekar: Below stands BelowGap under the rows"), MattekarBelowTop, RowsRect.Bottom + BelowGap);
		Near(*this, TEXT("Mattekar: the state block lies on the rows' area"), Rects.FindRef(StateSlate).Top,
			RowsRect.Top + StatePadding.Top);
		Near(*this, TEXT("Mattekar: the rows start at their box's top"), Rects.FindRef(PanelSlate).Top, RowsRect.Top);
	}

	SkinVariable->Set(TEXT("acui"), ECVF_SetByConsole);
	AcUiTheme::Reload();
	if (!AcUiSkin::Find(TEXT("list_box")) || !AcUiSkinScrollBar::HasPieces(EAcUiScrollLook::Standard))
	{
		AddWarning(TEXT("ACUI's kit is not imported here: the list_box checks are skipped"));
		return true;
	}
	AcUiKitStyle::ApplyScrollBar(*Rows, false, EAcUiSurface::Panel, EAcUiScrollLook::Standard);

	// ACUI: the frame runs the whole height; the head row lies inside it at its top, the rows start under it.
	const double Inset = AcUiKitMetrics::ListBoxContentInset;
	const auto CheckInFrame = [&](const TCHAR* When)
	{
		TestTrue(FString::Printf(TEXT("ACUI %s: the head row is in the list_box"), When), Table->IsHeadInListBox());
		const TMap<const SWidget*, FSlateRect> Rects = LayOut(TableSlate);
		const FSlateRect HeaderRect = Rects.FindRef(HeaderSlate);
		const FSlateRect RowsRect = Rects.FindRef(RowsSlate);
		Near(*this, FString::Printf(TEXT("ACUI %s: the rows' box takes the whole height"), When), RowsRect.Top, 0.0);
		Near(*this, FString::Printf(TEXT("ACUI %s: Below stands where it does outside the frame"), When),
			Rects.FindRef(BelowSlate).Top, MattekarBelowTop);
		Near(*this, FString::Printf(TEXT("ACUI %s: the rows' box runs down to Below"), When), RowsRect.Bottom,
			MattekarBelowTop - BelowGap);
		Near(*this, FString::Printf(TEXT("ACUI %s: the head row sits inside the rim"), When), HeaderRect.Top, Inset);
		Near(*this, FString::Printf(TEXT("ACUI %s: the head row starts at the rows' left"), When), HeaderRect.Left, Inset);
		Near(*this, FString::Printf(TEXT("ACUI %s: the head row spans the box's inner width"), When),
			HeaderRect.GetSize().X, Size.X - Inset * 2.0);
		Near(*this, FString::Printf(TEXT("ACUI %s: the rows start under the head row"), When),
			Rects.FindRef(PanelSlate).Top, HeaderRect.Bottom);
		Near(*this, FString::Printf(TEXT("ACUI %s: the state block lies under the head row"), When),
			Rects.FindRef(StateSlate).Top, HeaderRect.Bottom + StatePadding.Top);
		// gvbz 05_controls: the head rule runs from the box's rim to the bar (or the far rim with no bar).
		const SWidget* RuleSlate = FindOfType(Header->GetCachedWidget().ToSharedRef(), TEXT("SAcUiHeaderRule"));
		if (TestNotNull(FString::Printf(TEXT("ACUI %s: the head row has a rule"), When), RuleSlate))
		{
			const FSlateRect RuleRect = Rects.FindRef(RuleSlate);
			const float BarRoom = AcUiTextWrap::ScrollBarRoomNow(*Rows);
			const double BarLeft = HeaderRect.Right - (BarRoom > 0.0f ? BarRoom - Rows->GetScrollbarPadding().Left : 0.0f);
			Near(*this, FString::Printf(TEXT("ACUI %s: the rule starts at the rim"), When), RuleRect.Left, HeaderRect.Left);
			Near(*this, FString::Printf(TEXT("ACUI %s: the rule ends at the bar"), When), RuleRect.Right, BarLeft);
		}
	};
	CheckInFrame(TEXT("with rows"));
	// gvbz's empty table keeps its frame and head row (layouts/windows/quests/contracts).
	Rows->ClearChildren();
	AcUiKitStyle::ApplyScrollBar(*Rows, false, EAcUiSurface::Panel, EAcUiScrollLook::Standard);
	CheckInFrame(TEXT("without rows"));

	// Back on Mattekar the table stacks again and the rows lose the head row's room.
	SkinVariable->Set(TEXT(""), ECVF_SetByConsole);
	AcUiTheme::Reload();
	AcUiKitStyle::ApplyScrollBar(*Rows, false, EAcUiSurface::Panel, EAcUiScrollLook::Standard);
	{
		TestFalse(TEXT("leaving ACUI: the head row leaves the list_box"), Table->IsHeadInListBox());
		const TMap<const SWidget*, FSlateRect> Rects = LayOut(TableSlate);
		const FSlateRect RowsRect = Rects.FindRef(RowsSlate);
		Near(*this, TEXT("leaving ACUI: the rows start Gap under the head row"), RowsRect.Top,
			Rects.FindRef(HeaderSlate).Bottom + Gap);
		Near(*this, TEXT("leaving ACUI: the rows start at their box's top"), Rects.FindRef(PanelSlate).Top, RowsRect.Top);
	}
	if (FApp::CanEverRender())
	{
		AcUiPresentation::SetUiStyleOverride(EAcUiStyle::Acui);
		AcUiTheme::Reload();
		UAcUiListRow* Unframed = UAcUiListRow::MakeHeader(*Tree, TEXT("UnframedHeader"), Columns,
			{FText::FromString(TEXT("Requirement"))});
		CheckFractionalRule(*this, Unframed->TakeWidget());
		Unframed->ReleaseSlateResources(true);
	}
	return true;
}

#endif
