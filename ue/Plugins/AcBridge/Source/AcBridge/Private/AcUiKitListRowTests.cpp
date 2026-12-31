#include "Kit/AcUiListRow.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcTextStyle.h"
#include "AcTooltipWidget.h"
#include "AcUiPointerTestWindow.h"
#include "AcUiContrastTestHelpers.h"
#include "AcUiPresentation.h"
#include "AcUiTextCheck.h"
#include "AcUiTheme.h"
#include "Kit/AcUiItemSlot.h"
#include "Kit/AcUiKitMetrics.h"
#include "Kit/AcUiKitStyle.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Button.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Engine/Texture2D.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/IConsoleManager.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"

#include "AcHudLayoutTestViewport.h"

// ADR 0046 P3 kit: UAcUiListRow. Rows are built on their own; the painted checks host them on a
// game viewport overlay the test owns (FHudLayoutTestViewport) and paint it offscreen.

namespace AcUiKitListRowTests
{
	UAcUiListRow* MakeRow(const TCHAR* Name, const TArray<FAcUiListColumn>& Columns)
	{
		UAcUiListRow* Row = NewObject<UAcUiListRow>(GetTransientPackage(),
			MakeUniqueObjectName(GetTransientPackage(), UAcUiListRow::StaticClass(), FName(Name)));
		Row->SetColumns(Columns);
		return Row;
	}

	/** An icon, a shared name column with an ellipsis, a fixed school, and a right-aligned number. */
	TArray<FAcUiListColumn> SampleColumns()
	{
		TArray<FAcUiListColumn> Columns;
		Columns.SetNum(4);
		Columns[0].Kind = EAcUiCellKind::Icon;
		Columns[0].FixedWidth = 24.0f;
		Columns[1].FillWeight = 2.0f;
		Columns[2].FixedWidth = 80.0f;
		Columns[2].bEllipsis = false;
		Columns[3].FillWeight = 1.0f;
		Columns[3].Kind = EAcUiCellKind::Number;
		Columns[3].Align = HAlign_Right;
		return Columns;
	}

	/** Measure the theme without a session's ac.Ui.PanelOpacity override; put the player's value back. */
	struct FScopedPanelOpacity
	{
		IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.Ui.PanelOpacity"));
		float Prior = Variable != nullptr ? Variable->GetFloat() : -1.0f;

		FScopedPanelOpacity()
		{
			if (Variable != nullptr)
			{
				Variable->Set(-1.0f, ECVF_SetByConsole);
			}
		}

		~FScopedPanelOpacity()
		{
			if (Variable != nullptr)
			{
				Variable->Set(Prior, ECVF_SetByConsole);
			}
		}
	};
}

// A selected row is the selection plate with its 2 px selection edge, an idle row the raised
// plate in a 1 px muted hairline (the high-contrast plate holds still under the pointer). In both
// variants, on the panel and on the inset ground:
// every edge stands 3:1 against its plate and the ground, a selected plate 2:1 above the ground
// in high contrast, and a row's text in every tone reads at 4.5:1 on every plate state. A built
// row repaints when the contrast changes.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitListRowSelectedPlateTest,
	"Mattekar.UI.Kit.ListRow.SelectedPlate",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitListRowSelectedPlateTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using AcUiContrastTest::Contrast;
	using AcUiContrastTest::FSrgb;
	using AcUiContrastTest::Over;
	const AcUiKitListRowTests::FScopedPanelOpacity Opacity;
	const TOptional<bool> PriorOverride = AcUiPresentation::GetHighContrastOverride();
	ON_SCOPE_EXIT { AcUiPresentation::SetHighContrastOverride(PriorOverride); };
	const TSharedRef<const FAcUiResolvedTheme> Theme = AcUiTheme::GetShared();
	auto Tint = [](const FSlateBrush& Brush) { return Brush.TintColor.GetSpecifiedColor(); };
	auto Edge = [](const FSlateBrush& Brush) { return Brush.OutlineSettings.Color.GetSpecifiedColor(); };
	const EAcUiTone Tones[] = {EAcUiTone::Normal, EAcUiTone::Muted, EAcUiTone::Positive, EAcUiTone::Warning,
		EAcUiTone::Negative};
	UAcUiListRow* Built = AcUiKitListRowTests::MakeRow(TEXT("KitTestRowBuilt"), AcUiKitListRowTests::SampleColumns());
	Built->SetSelected(true);
	Built->TakeWidget();
	ON_SCOPE_EXIT { Built->ReleaseSlateResources(true); };
	for (const bool bHighContrast : {false, true})
	{
		AcUiPresentation::SetHighContrastOverride(bHighContrast);
		const TCHAR* Variant = AcUiContrastTest::VariantName(bHighContrast);
		auto Get = [&Theme, bHighContrast](const TCHAR* Token) { return Theme->Get(Token, bHighContrast); };
		TestEqual(FString::Printf(TEXT("%s: a built row repaints its selected plate on a contrast change"), Variant),
			Tint(Built->GetStyle().Normal), Get(TEXT("color.selection")));

		UAcUiListRow* Idle = AcUiKitListRowTests::MakeRow(TEXT("KitTestRowIdle"), AcUiKitListRowTests::SampleColumns());
		UAcUiListRow* Selected = AcUiKitListRowTests::MakeRow(TEXT("KitTestRowSelected"),
			AcUiKitListRowTests::SampleColumns());
		Selected->SetSelected(true);
		const FButtonStyle& IdleStyle = Idle->GetStyle();
		const FButtonStyle& SelectedStyle = Selected->GetStyle();
		TestEqual(FString::Printf(TEXT("%s: a selected row is the selection plate"), Variant), Tint(SelectedStyle.Normal),
			Get(TEXT("color.selection")));
		TestEqual(FString::Printf(TEXT("%s: with the selection edge"), Variant), Edge(SelectedStyle.Normal),
			Get(TEXT("color.selectionEdge")));
		TestEqual(FString::Printf(TEXT("%s: 2 px"), Variant), SelectedStyle.Normal.OutlineSettings.Width, 2.0f);
		TestEqual(FString::Printf(TEXT("%s: an idle row is the raised plate"), Variant), Tint(IdleStyle.Normal),
			Get(TEXT("color.panelRaised")));
		TestEqual(FString::Printf(TEXT("%s: in a 1 px hairline"), Variant), IdleStyle.Normal.OutlineSettings.Width, 1.0f);
		const bool bHolds = Tint(SelectedStyle.Hovered).Equals(Tint(SelectedStyle.Normal), 0.001f);
		TestEqual(FString::Printf(TEXT("%s: a selected plate holds under the pointer only in high contrast"), Variant),
			bHolds, bHighContrast);
		TestFalse(FString::Printf(TEXT("%s: while its edge answers the pointer"), Variant),
			Edge(SelectedStyle.Hovered).Equals(Edge(SelectedStyle.Normal), 0.001f));

		FLinearColor InsetFill = Get(TEXT("color.panelInset"));
		InsetFill.A = FMath::Min(InsetFill.A, 0.96f);
		const TPair<const TCHAR*, FSrgb> Grounds[] = {
			{TEXT("the panel"), Over(FSrgb(), Get(TEXT("color.panel")))}, {TEXT("the inset"), Over(FSrgb(), InsetFill)},
		};
		struct FPlate
		{
			const TCHAR* What;
			const FSlateBrush* Brush;
			bool bSelected;
		};
		const FPlate Plates[] = {
			{TEXT("idle"), &IdleStyle.Normal, false}, {TEXT("idle hovered"), &IdleStyle.Hovered, false},
			{TEXT("idle pressed"), &IdleStyle.Pressed, false}, {TEXT("selected"), &SelectedStyle.Normal, true},
			{TEXT("selected hovered"), &SelectedStyle.Hovered, true},
			{TEXT("selected pressed"), &SelectedStyle.Pressed, true},
		};
		double LowestText = 21.0;
		double LowestEdge = 21.0;
		for (const TPair<const TCHAR*, FSrgb>& Ground : Grounds)
		{
			for (const FPlate& Plate : Plates)
			{
				const FSrgb PlateColor = Over(Ground.Value, Tint(*Plate.Brush));
				for (const EAcUiTone Tone : Tones)
				{
					const double Ratio = Contrast(Over(PlateColor, AcUiKitStyle::ToneColor(Tone, bHighContrast)), PlateColor);
					LowestText = FMath::Min(LowestText, Ratio);
					TestTrue(FString::Printf(TEXT("%s: tone %d on the %s plate on %s is %.2f:1 (needs 4.5)"), Variant,
						static_cast<int32>(Tone), Plate.What, Ground.Key, Ratio), Ratio >= 4.5);
				}
				const FSrgb Line = Over(Ground.Value, Edge(*Plate.Brush));
				const double OnPlate = Contrast(Line, PlateColor);
				const double OnGround = Contrast(Line, Ground.Value);
				LowestEdge = FMath::Min(LowestEdge, FMath::Min(OnPlate, OnGround));
				TestTrue(FString::Printf(TEXT("%s: the %s edge on %s is %.2f:1 on its plate, %.2f:1 on the ground "
					"(needs 3)"), Variant, Plate.What, Ground.Key, OnPlate, OnGround), OnPlate >= 3.0 && OnGround >= 3.0);
				if (bHighContrast && Plate.bSelected)
				{
					const double Step = Contrast(PlateColor, Ground.Value);
					TestTrue(FString::Printf(TEXT("highContrast: the %s plate is %.2f:1 above %s (needs 2)"), Plate.What,
						Step, Ground.Key), Step >= 2.0);
				}
			}
		}
		AddInfo(FString::Printf(TEXT("%s: lowest row text %.2f:1, lowest row edge %.2f:1"), Variant, LowestText,
			LowestEdge));
		// A header's labels are muted captions on the panel.
		const FSrgb Panel = Grounds[0].Value;
		const double Header = Contrast(Over(Panel, AcUiKitStyle::ListHeaderLabel(bHighContrast)), Panel);
		TestTrue(FString::Printf(TEXT("%s: a header label is %.2f:1 on the panel (needs 4.5)"), Variant, Header),
			Header >= 4.5);
	}
	return true;
}

// ColumnWidth: a fixed text column grows with Text Scale and an icon column does not, and the
// shared columns split the rest by weight after the gaps. A painted row lays its cells out exactly
// so, and a header built for the same columns puts each label over its cell. A cell with an
// ellipsis is reported elided when its text is too long (not cut off); one without is cut off.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitListRowColumnsTest,
	"Mattekar.UI.Kit.ListRow.ColumnsAndEllipsis",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitListRowColumnsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const TArray<FAcUiListColumn> Columns = AcUiKitListRowTests::SampleColumns();
	// 500 wide: 24 + 80 fixed and three 8-unit gaps leave 372, split 2:1.
	TestEqual(TEXT("an icon column keeps its width"), UAcUiListRow::ColumnWidthAt(Columns, 0, 500.0f, 1.0f), 24.0f);
	TestEqual(TEXT("a fixed text column its width at Text Scale 1"), UAcUiListRow::ColumnWidthAt(Columns, 2, 500.0f, 1.0f),
		80.0f);
	TestEqual(TEXT("a shared column takes its weight of the rest"), UAcUiListRow::ColumnWidthAt(Columns, 1, 500.0f, 1.0f),
		248.0f);
	TestEqual(TEXT("and the other its share"), UAcUiListRow::ColumnWidthAt(Columns, 3, 500.0f, 1.0f), 124.0f);
	TestEqual(TEXT("at Text Scale 1.5 the text column grows"), UAcUiListRow::ColumnWidthAt(Columns, 2, 500.0f, 1.5f),
		120.0f);
	TestEqual(TEXT("the icon column does not"), UAcUiListRow::ColumnWidthAt(Columns, 0, 500.0f, 1.5f), 24.0f);
	TestEqual(TEXT("and the shared columns give up the difference"), UAcUiListRow::ColumnWidthAt(Columns, 1, 500.0f, 1.5f),
		(500.0f - 24.0f - 120.0f - 24.0f) * 2.0f / 3.0f);
	TestEqual(TEXT("a row too narrow for its fixed columns gives the shared ones nothing"),
		UAcUiListRow::ColumnWidthAt(Columns, 1, 100.0f, 1.0f), 0.0f);
	TestEqual(TEXT("a column past the last is nothing"), UAcUiListRow::ColumnWidthAt(Columns, 4, 500.0f, 1.0f), 0.0f);
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted column checks are skipped"));
		return true;
	}
	const TOptional<float> PriorScale = AcUiPresentation::GetTextScaleOverride();
	ON_SCOPE_EXIT { AcUiPresentation::SetTextScaleOverride(PriorScale); };
	AcUiPresentation::SetTextScaleOverride(1.0f);
	FHudLayoutTestViewport Viewport;
	UWidgetTree* Tree = NewObject<UWidgetTree>(GetTransientPackage());
	UAcUiListRow* Header = UAcUiListRow::MakeHeader(*Tree, TEXT("KitTestHeader"), Columns,
		{FText::GetEmpty(), FText::FromString(TEXT("Name")), FText::FromString(TEXT("School")),
			FText::FromString(TEXT("Count"))});
	UAcUiListRow* Row = AcUiKitListRowTests::MakeRow(TEXT("KitTestColumnsRow"), Columns);
	const FString LongName = TEXT("A name far too long for the column it has to sit in, which ends in an ellipsis");
	const FString LongSchool = TEXT("A school far too long for its fixed column");
	Row->SetCells({FText::GetEmpty(), FText::FromString(LongName), FText::FromString(LongSchool),
		FText::AsNumber(1234)});
	TestTrue(TEXT("MakeHeader makes a header"), Header->IsHeader() && !Row->IsHeader());
	TestTrue(TEXT("which takes no clicks"), Header->GetVisibility() == ESlateVisibility::HitTestInvisible);
	TestEqual(TEXT("labelled per column"), Header->GetCellText(1).ToString(), FString(TEXT("Name")));
	constexpr float BoxWidth = 500.0f;
	Viewport.Layer->AddSlot()
		.HAlign(HAlign_Left)
		.VAlign(VAlign_Top)
		[
			SNew(SBox)
			.WidthOverride(BoxWidth)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()[Header->TakeWidget()]
				+ SVerticalBox::Slot().AutoHeight()[Row->TakeWidget()]
			]
		];
	ON_SCOPE_EXIT
	{
		Header->ReleaseSlateResources(true);
		Row->ReleaseSlateResources(true);
	};
	for (int32 Frame = 0; Frame < 3; ++Frame)
	{
		PaintHudLayoutTestViewport(Viewport, FIntPoint(800, 600));
	}
	// The cells share the row's width inside its padding and its 1 px hairline's room.
	const TSharedPtr<SWidget> FirstCell = Row->GetCellWidget(0);
	const TSharedPtr<SWidget> LastCell = Row->GetCellWidget(3);
	if (!TestTrue(TEXT("the row is built with a box per cell"), FirstCell.IsValid() && LastCell.IsValid()))
	{
		return false;
	}
	const double Left = FirstCell->GetTickSpaceGeometry().GetAbsolutePosition().X;
	const double Right = LastCell->GetTickSpaceGeometry().GetAbsolutePosition().X +
		LastCell->GetTickSpaceGeometry().GetAbsoluteSize().X;
	const float CellsWidth = static_cast<float>(Right - Left);
	for (int32 Column = 0; Column < Columns.Num(); ++Column)
	{
		const TSharedPtr<SWidget> Cell = Row->GetCellWidget(Column);
		const TSharedPtr<SWidget> Label = Header->GetCellWidget(Column);
		const float Expected = UAcUiListRow::ColumnWidth(Columns, Column, CellsWidth);
		const double Width = Cell->GetTickSpaceGeometry().GetLocalSize().X;
		TestTrue(FString::Printf(TEXT("column %d is %.1f wide as ColumnWidth says (%.1f)"), Column, Width, Expected),
			FMath::IsNearlyEqual(Width, static_cast<double>(Expected), 1.0));
		TestTrue(FString::Printf(TEXT("the header's column %d lines up over it"), Column), Label.IsValid() &&
			FMath::IsNearlyEqual(Label->GetTickSpaceGeometry().GetAbsolutePosition().X,
				Cell->GetTickSpaceGeometry().GetAbsolutePosition().X, 0.5) &&
			FMath::IsNearlyEqual(Label->GetTickSpaceGeometry().GetLocalSize().X, Width, 0.5));
	}
	TArray<FAcUiTextRun> Runs;
	bool bTruncated = false;
	AcUiTextCheck::CollectSlateRuns(Viewport.Layer.Get(), FVector2D::ZeroVector, Runs, bTruncated);
	const FAcUiTextRun* Name = Runs.FindByPredicate([&LongName](const FAcUiTextRun& Run) { return Run.Text == LongName; });
	const FAcUiTextRun* School = Runs.FindByPredicate([&LongSchool](const FAcUiTextRun& Run) { return Run.Text == LongSchool; });
	if (!TestTrue(TEXT("the check reads both long cells"), Name != nullptr && School != nullptr))
	{
		return false;
	}
	TestTrue(TEXT("the long name ends in its ellipsis: elided"), Name->bElided);
	// Slate draws an ellipsis only where text meets a clip: the cell's text clips to its column.
	FChildren* NameChildren = Row->GetCellWidget(1)->GetChildren();
	TestTrue(TEXT("and its text clips to its column, where Slate draws the ellipsis"), NameChildren != nullptr &&
		NameChildren->Num() == 1 && NameChildren->GetChildAt(0)->GetClipping() == EWidgetClipping::ClipToBounds);
	TestEqual(TEXT("which is not overflow"), Name->OverflowPx, 0);
	TestFalse(TEXT("the long school has no ellipsis"), School->bElided);
	TestTrue(FString::Printf(TEXT("so it is cut off (%d px)"), School->OverflowPx), School->OverflowPx > 0);
	TestTrue(TEXT("and the report says elided"), AcUiTextCheck::RunToJson(*Name)->HasField(TEXT("elided")));
	return true;
}

// A row is named by its slot and carries its data in its payload: a click delivers the payload
// once (however often the row was built), a rebound row carries its new payload under the same
// name, and a rebind with no icon clears the old one. It never takes keyboard focus.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitListRowPayloadTest,
	"Mattekar.UI.Kit.ListRow.PayloadAndSlotName",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitListRowPayloadTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UWidgetTree* Tree = NewObject<UWidgetTree>(GetTransientPackage());
	TArray<UAcUiListRow*> Rows;
	for (int32 Slot = 0; Slot < 3; ++Slot)
	{
		UAcUiListRow* Row = Tree->ConstructWidget<UAcUiListRow>(UAcUiListRow::StaticClass(),
			FName(*FString::Printf(TEXT("KitTestRow%d"), Slot)));
		Row->SetColumns(AcUiKitListRowTests::SampleColumns());
		Rows.Add(Row);
	}
	UAcUiListRow* Row = Rows[1];
	TestEqual(TEXT("a pooled row is named by its slot"), Row->GetFName(), FName(TEXT("KitTestRow1")));
	TestFalse(TEXT("a row is not focusable"), Row->GetIsFocusable());
	FAcUiPayload Payload;
	Payload.Key = TEXT("Spell");
	Payload.Id = 1234;
	Row->SetPayload(Payload);
	Row->SetCells({FText::GetEmpty(), FText::FromString(TEXT("Flame Bolt I")), FText::FromString(TEXT("War")),
		FText::AsNumber(1)});
	Row->SetRowTooltip(FText::FromString(TEXT("Flame Bolt I")));
	UTexture2D* Icon = NewObject<UTexture2D>(GetTransientPackage());
	Row->SetCellIcon(0, Icon);
	const TSharedRef<SWidget> Slate = Row->TakeWidget();
	TestFalse(TEXT("nor is its Slate button"), Slate->SupportsKeyboardFocus());
	Row->ReleaseSlateResources(true);
	Row->TakeWidget();
	ON_SCOPE_EXIT { Row->ReleaseSlateResources(true); };
	int32 Clicks = 0;
	FAcUiPayload Delivered;
	const UAcUiListRow* From = nullptr;
	Row->OnPayloadClicked().AddLambda([&Clicks, &Delivered, &From](UAcUiListRow& Clicked, const FAcUiPayload& Carried)
	{
		++Clicks;
		Delivered = Carried;
		From = &Clicked;
	});
	Row->OnClicked.Broadcast();
	TestEqual(TEXT("a click delivers the payload once"), Clicks, 1);
	TestTrue(TEXT("from the clicked row, with its data"), From == Row && Delivered.Key == Payload.Key &&
		Delivered.Id == Payload.Id);
	TestTrue(TEXT("the icon cell shows its picture"), Row->GetCellIcon(0) == Icon);
	TestEqual(TEXT("and the tooltip its words"), UAcTooltipWidget::GetText(Row).ToString(), FString(TEXT("Flame Bolt I")));

	// Rebound to other data, as a window's pool does when its list changes.
	FAcUiPayload Rebound;
	Rebound.Key = TEXT("Spell");
	Rebound.Id = 5678;
	Row->SetPayload(Rebound);
	Row->SetCells({FText::GetEmpty(), FText::FromString(TEXT("Heal Self I")), FText::FromString(TEXT("Life")),
		FText::AsNumber(1)});
	Row->SetCellIcon(0, nullptr);
	Row->SetRowTooltip(FText::FromString(TEXT("Heal Self I")));
	Row->OnClicked.Broadcast();
	TestTrue(TEXT("the next click carries the new payload"), Clicks == 2 && Delivered.Id == 5678);
	TestEqual(TEXT("under the same slot name"), Row->GetFName(), FName(TEXT("KitTestRow1")));
	TestEqual(TEXT("showing the new text"), Row->GetCellText(1).ToString(), FString(TEXT("Heal Self I")));
	TestNull(TEXT("with no icon left from the old data"), Row->GetCellIcon(0));
	TestEqual(TEXT("and the new tooltip"), UAcTooltipWidget::GetText(Row).ToString(), FString(TEXT("Heal Self I")));
	Row->SetUnavailable(true);
	TestTrue(TEXT("an unavailable row keeps its tone for when it is available again"), Row->IsUnavailable() &&
		Row->GetCellTone(1) == EAcUiTone::Normal);
	return true;
}

// A double-click is the row's while its window listens: the pointer's press and release click once,
// the double-click is delivered once, and nothing holds the mouse afterwards. A row nobody listens to
// takes the double-click as a second press, as a plain button does (the Magic and Journal rows).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitListRowDoubleClickTest,
	"Mattekar.UI.Kit.ListRow.DoubleClick",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitListRowDoubleClickTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted pointer checks are skipped"));
		return true;
	}
	const auto DoubleClick = [](bool bListen, TArray<FString>& Seen)
	{
		UAcUiListRow* Row = AcUiKitListRowTests::MakeRow(TEXT("KitTestDoubleClickRow"), AcUiKitListRowTests::SampleColumns());
		FAcUiPayload Payload;
		Payload.Id = 7;
		Row->SetPayload(Payload);
		Row->OnPayloadClicked().AddLambda([&Seen](UAcUiListRow&, const FAcUiPayload&) { Seen.Add(TEXT("click")); });
		if (bListen)
		{
			Row->OnPayloadDoubleClicked().AddLambda([&Seen](UAcUiListRow&, const FAcUiPayload& Carried)
			{
				Seen.Add(Carried.Id == 7 ? TEXT("double") : TEXT("double(wrong payload)"));
			});
		}
		const TSharedRef<SWidget> Slate = Row->TakeWidget();
		const AcUiPointerTests::FUiPointerTestWindow Window(AcUiPointerTests::MakeUiPointerTestContent(
			SNew(SBox).WidthOverride(300.0f).HeightOverride(40.0f)[Slate]), FIntPoint(600, 300));
		Window.Paint();
		AcUiPointer::FPlan Plan;
		Plan.Count = 2;
		Plan.Target = Slate;
		Plan.Captor = Slate;
		Plan.Points.Add(AcUiPointerTests::UiPointerTestCentre(*Slate));
		const AcUiPointer::FDelivery Delivery = AcUiPointer::Inject(Plan, Window.PathAt(Plan.Points[0]), Window.Locate());
		Row->ReleaseSlateResources(true);
		return Delivery;
	};
	TArray<FString> Seen;
	const AcUiPointer::FDelivery Delivery = DoubleClick(true, Seen);
	TestEqual(TEXT("a listened-to row: one click, then one double-click"), FString::Join(Seen, TEXT(",")),
		FString(TEXT("click,double")));
	TestTrue(TEXT("the double-click was handled"), Delivery.bDoubleClickHandled);
	TestTrue(TEXT("and nothing holds the mouse after it"), Delivery.bCaptorReleased &&
		!FSlateApplication::Get().HasAnyMouseCaptor());
	TArray<FString> PlainSeen;
	DoubleClick(false, PlainSeen);
	TestEqual(TEXT("a row nobody listens to: two clicks, as a plain button"), FString::Join(PlainSeen, TEXT(",")),
		FString(TEXT("click,click")));
	return true;
}

// #7127: a right press is the row's while its window listens (handled once, with the payload), and leaves the
// button neither pressed nor holding the mouse; a row nobody listens to leaves it to the button, as before.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitListRowRightPressTest,
	"Mattekar.UI.Kit.ListRow.RightPress",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitListRowRightPressTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const auto RightPress = [this](bool bListen, int32& OutSeen) -> FReply
	{
		UAcUiListRow* Row = AcUiKitListRowTests::MakeRow(TEXT("KitTestRightPressRow"), AcUiKitListRowTests::SampleColumns());
		FAcUiPayload Payload;
		Payload.Id = 7;
		Row->SetPayload(Payload);
		if (bListen)
		{
			Row->OnPayloadRightPressed().AddLambda([&OutSeen](UAcUiListRow&, const FAcUiPayload& Carried)
			{
				OutSeen += Carried.Id == 7 ? 1 : 100;
			});
		}
		const TSharedRef<SButton> Button = StaticCastSharedRef<SButton>(Row->TakeWidget());
		const FGeometry Geometry = FGeometry::MakeRoot(FVector2D(300.0, 40.0), FSlateLayoutTransform());
		const FPointerEvent Down(0, FVector2D(10.0, 10.0), FVector2D(10.0, 10.0), TSet<FKey>{EKeys::RightMouseButton},
			EKeys::RightMouseButton, 0.0f, FModifierKeysState());
		const FReply Reply = Button->OnMouseButtonDown(Geometry, Down);
		TestFalse(TEXT("the button is not left pressed"), Button->IsPressed());
		Row->ReleaseSlateResources(true);
		return Reply;
	};
	int32 Seen = 0;
	const FReply Listened = RightPress(true, Seen);
	TestTrue(TEXT("a listened-to row takes the right press"), Listened.IsEventHandled());
	TestEqual(TEXT("once, with its payload"), Seen, 1);
	TestFalse(TEXT("and captures nothing"), Listened.GetMouseCaptor().IsValid());
	int32 PlainSeen = 0;
	const FReply Plain = RightPress(false, PlainSeen);
	TestFalse(TEXT("a row nobody listens to leaves the right press to the button (unhandled)"), Plain.IsEventHandled());
	TestEqual(TEXT("and fires nothing"), PlainSeen, 0);
	return true;
}

// A Currency cell shows the grouped amount with its icon (text there shows no icon); an Item cell holds
// the row's own item slot (32 units, whatever the Text Scale), which takes no pointer and is reached as
// <Row>/Item; ArrangePlainRow lays a plain container out in the same columns.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitListRowCurrencyAndItemCellsTest,
	"Mattekar.UI.Kit.ListRow.CurrencyAndItemCells",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitListRowCurrencyAndItemCellsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const TOptional<float> PriorScale = AcUiPresentation::GetTextScaleOverride();
	ON_SCOPE_EXIT { AcUiPresentation::SetTextScaleOverride(PriorScale); };
	AcUiPresentation::SetTextScaleOverride(1.0f);
	TArray<FAcUiListColumn> Columns;
	Columns.SetNum(3);
	Columns[0].Kind = EAcUiCellKind::Item;
	Columns[0].FixedWidth = 32.0f;
	Columns[1].FillWeight = 1.0f;
	Columns[2].Kind = EAcUiCellKind::Currency;
	Columns[2].FixedWidth = 84.0f;
	Columns[2].Align = HAlign_Right;
	TestEqual(TEXT("an item column keeps its width at Text Scale 1.5"), UAcUiListRow::FixedColumnWidth(Columns[0], 1.5f), 32.0f);
	TestEqual(TEXT("a currency column grows with it"), UAcUiListRow::FixedColumnWidth(Columns[2], 1.5f), 126.0f);

	UAcUiListRow* Row = AcUiKitListRowTests::MakeRow(TEXT("KitTestMoneyRow"), Columns);
	UTexture2D* Coin = NewObject<UTexture2D>(GetTransientPackage());
	Row->SetCellCurrency(2, 1234567, Coin);
	TestEqual(TEXT("a currency cell reads grouped"), Row->GetCellText(2).ToString(), FString(TEXT("1,234,567")));
	TestTrue(TEXT("with its icon"), Row->GetCellIcon(2) == Coin);
	Row->SetCellText(2, FText::FromString(TEXT("Not bought here")));
	TestTrue(TEXT("text there has no icon"), Row->GetCellIcon(2) == nullptr &&
		Row->GetCellText(2).ToString() == TEXT("Not bought here"));
	FAcUiItemArt Art;
	Art.Base = Coin;
	Row->SetCellItem(0, Art, true, false);
	UAcUiItemSlot* ItemSlot = Row->GetCellItemSlot(0);
	if (!TestTrue(TEXT("an item cell holds a slot showing the item"), ItemSlot != nullptr && !ItemSlot->IsEmpty() &&
		ItemSlot->IsFavoriteMarked() && !ItemSlot->IsProtectedMarked()))
	{
		return false;
	}
	TestTrue(TEXT("32 units, taking no pointer"), ItemSlot->GetTileSize() == AcUiKitMetrics::ListItemTileSize &&
		ItemSlot->GetVisibility() == ESlateVisibility::HitTestInvisible);
	TestTrue(TEXT("the row's own control, named Item"), ItemSlot->GetName() == TEXT("Item") &&
		Row->FindKitControl(TEXT("Item")) == ItemSlot);
	TestNull(TEXT("no slot for another column"), Row->GetCellItemSlot(1));
	Row->SetCellItem(0, FAcUiItemArt(), false, false);
	TestTrue(TEXT("no art empties it"), ItemSlot->IsEmpty());

	UWidgetTree* Tree = NewObject<UWidgetTree>(GetTransientPackage());
	UHorizontalBox* Plain = Tree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), TEXT("KitTestPlainRow"));
	USizeBox* ItemBox = Tree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("KitTestItemBox"));
	UTextBlock* Name = Tree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass(), TEXT("KitTestName"));
	USizeBox* PriceBox = Tree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("KitTestPriceBox"));
	UAcUiListRow::ArrangePlainRow(*Plain, Columns, {ItemBox, Name, PriceBox});
	TestEqual(TEXT("ArrangePlainRow puts each cell in its column"), Plain->GetChildrenCount(), 3);
	const UHorizontalBoxSlot* NameSlot = Cast<UHorizontalBoxSlot>(Name->Slot);
	const UHorizontalBoxSlot* PriceSlot = Cast<UHorizontalBoxSlot>(PriceBox->Slot);
	const UHorizontalBoxSlot* ItemBoxSlot = Cast<UHorizontalBoxSlot>(ItemBox->Slot);
	TestTrue(TEXT("fixed columns at their widths"), ItemBox->GetWidthOverride() == 32.0f && PriceBox->GetWidthOverride() == 84.0f);
	TestTrue(TEXT("the shared column fills"), NameSlot != nullptr && NameSlot->GetSize().SizeRule == ESlateSizeRule::Fill);
	TestTrue(TEXT("with the row's padding at the ends and the gap between"), PriceSlot != nullptr && ItemBoxSlot != nullptr &&
		PriceSlot->GetPadding().Left == AcUiKitMetrics::ListColumnGap &&
		PriceSlot->GetPadding().Right == AcUiKitMetrics::ListRowPaddingX &&
		ItemBoxSlot->GetPadding().Left == AcUiKitMetrics::ListRowPaddingX);
	AcUiPresentation::SetTextScaleOverride(1.5f);
	UAcUiListRow::ArrangePlainRow(*Plain, Columns, {ItemBox, Name, PriceBox});
	TestTrue(TEXT("again at Text Scale 1.5: the price grows, the item does not"),
		ItemBox->GetWidthOverride() == 32.0f && PriceBox->GetWidthOverride() == 126.0f && Plain->GetChildrenCount() == 3);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
