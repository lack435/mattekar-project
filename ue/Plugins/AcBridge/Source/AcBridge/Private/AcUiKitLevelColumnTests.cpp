#include "Kit/AcUiLevelColumn.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Components/TextBlock.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiScrollIntoView.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"

// ADR 0046 kit, the level column (ADR 0058's elevator): one button per level from the top, named Level0...,
// showing "1"...; the shown level lit, the player's level said in its accessible label, a click choosing its
// level; a selection or mark out of range is none.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitLevelColumnTest, "Mattekar.UI.Kit.LevelColumn.Choose",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitLevelColumnTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UAcUiLevelColumn* Column = NewObject<UAcUiLevelColumn>();
	Column->SetLevels(4, 1, 2);
	Column->TakeWidget(); // built, as in a window: a kit button answers clicks once its Slate exists
	int32 Controls = 0;
	Column->ForEachKitControl([&Controls](UWidget&) { ++Controls; });
	TestEqual(TEXT("a button per level"), Controls, 4);
	UAcUiButton* Top = Column->GetLevelButton(0);
	UAcUiButton* Shown = Column->GetLevelButton(1);
	UAcUiButton* Marked = Column->GetLevelButton(2);
	if (!TestTrue(TEXT("the buttons are built"), Top && Shown && Marked))
	{
		return false;
	}
	TestEqual(TEXT("named from the top"), Top->GetName(), FString(TEXT("Level0")));
	TestEqual(TEXT("level 1 is the highest"), Top->GetLabel().ToString(), FString(TEXT("1")));
	TestTrue(TEXT("the shown level is lit"), Shown->IsToggled() && !Top->IsToggled() && !Marked->IsToggled());
	TestEqual(TEXT("the player's level says so"), Marked->GetAccessibleLabel().ToString(),
		FString(TEXT("Level 3 of 4, where you are")));
	TestEqual(TEXT("another level does not"), Top->GetAccessibleLabel().ToString(), FString(TEXT("Level 1 of 4")));

	int32 Chosen = INDEX_NONE;
	Column->OnLevelChosen().AddLambda([&Chosen](int32 Level) { Chosen = Level; });
	Marked->OnClicked.Broadcast();
	TestEqual(TEXT("a click chooses its level"), Chosen, 2);

	Column->SetLevels(2, 5, INDEX_NONE);
	TestEqual(TEXT("a selection past the levels is none"), Column->GetSelectedLevel(), static_cast<int32>(INDEX_NONE));
	TestNull(TEXT("and fewer levels hide the rest"), Column->GetLevelButton(3));
	return true;
}

// #10148: a dungeon with more levels than the column has room for. The column keeps to its room and scrolls to the
// level newly shown, leaves the player's own scrolling alone, and draws two digits as large as one.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitLevelColumnScrollTest, "Mattekar.UI.Kit.LevelColumn.Scroll",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitLevelColumnScrollTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UAcUiLevelColumn* Column = NewObject<UAcUiLevelColumn>();
	Column->SetLevels(21, 12, 12);
	const TSharedRef<SBox> Room = SNew(SBox)[Column->TakeWidget()];
	ON_SCOPE_EXIT { Column->ReleaseSlateResources(true); };
	const FGeometry RoomGeometry = FGeometry::MakeRoot(FVector2f(100.0f, 300.0f), FSlateLayoutTransform());
	const TSharedPtr<SScrollBox> Scroll = AcUiScrollIntoView::FindScrollBox(Column->GetLevelButton(0)->GetCachedWidget());
	if (!TestTrue(TEXT("the levels are in a scroll box"), Scroll.IsValid()))
	{
		return false;
	}
	FGeometry ScrollGeometry;
	const auto Settle = [&]()
	{
		for (int32 Frame = 0; Frame < 3; ++Frame)
		{
			Room->SlatePrepass(1.0f);
			AcUiScrollIntoView::FindArrangedGeometry(*Room, RoomGeometry, *Scroll, ScrollGeometry);
			Scroll->Tick(ScrollGeometry, 0.0, 0.016f);
		}
	};
	const auto IsInView = [&](int32 Level)
	{
		FGeometry Button;
		const float RoomEnd = 300.0f;
		return AcUiScrollIntoView::FindArrangedGeometry(*Room, RoomGeometry,
			*Column->GetLevelButton(Level)->GetCachedWidget(), Button) && Button.GetAbsolutePosition().Y >= -0.5f &&
			Button.GetAbsolutePosition().Y + Button.GetAbsoluteSize().Y <= RoomEnd + 0.5f;
	};
	Settle();
	TestTrue(TEXT("the column keeps to its room"), ScrollGeometry.GetLocalSize().Y <= 300.5f);
	TestTrue(TEXT("and draws nothing outside it"), Scroll->GetClipping() == EWidgetClipping::ClipToBounds);
	TestTrue(TEXT("it opens with the level shown in view"), IsInView(12));
	TestFalse(TEXT("which is not where it starts"), IsInView(0));
	Column->SetLevels(21, 20, 12);
	Settle();
	TestTrue(TEXT("the last level comes into view when shown"), IsInView(20));
	Column->SetLevels(21, 0, 12);
	Settle();
	TestTrue(TEXT("and the first"), IsInView(0));

	Scroll->SetScrollOffset(200.0f);
	Column->SetLevels(21, 0, 13); // the player walks down while looking at the others
	Settle();
	TestFalse(TEXT("a change of the player's level alone does not scroll back"), IsInView(0));

	for (const int32 Level : {0, 9, 20})
	{
		const TSharedPtr<SWidget> Label = Column->GetLevelButton(Level)->GetLabelText()->GetCachedWidget();
		FGeometry Drawn;
		if (TestTrue(TEXT("its number is laid out"), Label && AcUiScrollIntoView::FindArrangedGeometry(*Room, RoomGeometry, *Label, Drawn)))
		{
			TestEqual(FString::Printf(TEXT("level %d's number is not shrunk"), Level + 1), Drawn.Scale, 1.0f, 0.001f);
		}
	}
	return true;
}

#endif
