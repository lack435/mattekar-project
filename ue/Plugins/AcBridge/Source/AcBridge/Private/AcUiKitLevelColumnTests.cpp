#include "Kit/AcUiLevelColumn.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Kit/AcUiButton.h"
#include "Misc/AutomationTest.h"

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

#endif
