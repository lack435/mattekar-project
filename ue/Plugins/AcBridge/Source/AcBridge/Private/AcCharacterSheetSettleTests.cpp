#include "AcCharacterSheet.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCharacterSheetInternal.h"
#include "AcCharacterSheetTestAccess.h"
#include "AcNotificationsDomain.h"
#include "AcUiPresentation.h"
#include "Kit/AcUiListRow.h"
#include "Kit/AcUiTabStrip.h"
#include "Kit/AcUiWindowFrame.h"

#include "Blueprint/WidgetTree.h"
#include "Components/ScrollBox.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

#include "AcUiSettleTestHelpers.h"

// #2475: the character sheet lays out on its first paint, opened and through each tab and a row selection on
// each tab that has rows. A long title wraps in the footer.

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiSettleCharacterSheetTest,
	"Mattekar.UI.Settle.CharacterSheet",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiSettleCharacterSheetTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcCharacterSheetTestData;
	using Access = FAcCharacterSheetWidgetTestAccess;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted settle checks are skipped"));
		return true;
	}
	FHudLayoutTestViewport Viewport;
	const FScopedTestPreferences Preferences;
	UAcCharacterDomain* Domain = FAcUiModelTestAccess::MakeCharacterDomain();
	UAcTitleModel* Titles = NewObject<UAcTitleModel>(GetTransientPackage());
	UAcHousingModel* Housing = NewObject<UAcHousingModel>(GetTransientPackage());
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	UAcCharacterSheetWidget* Sheet = MakeSheet(*this, Viewport, *WindowManager, Domain, Preferences);
	if (Sheet == nullptr)
	{
		return false;
	}
	ON_SCOPE_EXIT { Sheet->RemoveFromParent(); };
	// Opened and filled with no paint between: the first step's paint is the window's first.
	Sheet->SetCharacterSheetOpen(true);
	FillCharacter(*Domain->GetModel());
	Access::SetTitleAndHousingModels(*Sheet, Titles, Housing);
	FAcUiModelTestAccess::SetTitles(*Titles, 12, { Title(1, TEXT("Adventurer"), false),
		Title(7, TEXT("Sworn Knight of the Steel Circle, Warden of the Northern Marches and Keeper of the Old Roads"),
			false),
		Title(12, TEXT("Master Alchemist"), true) });
	FillHouse(*Housing);

	const auto ClickTab = [Sheet](EAcCharacterSheetTab Tab)
	{
		if (UAcUiWindowFrame* Frame = Sheet->GetWindowFrame())
		{
			Frame->GetTabStrip()->SelectTab(AcCharacterSheetPrivate::TabStripIndex(Tab));
		}
	};
	TArray<AcUiSettleTests::FStep> Steps;
	Steps.Add({TEXT("open on the Attributes, under its header"), []() {}});
	Steps.Add({TEXT("select Strength"), [&]() { Sheet->SelectRow(EAcCharacterSheetRowKind::Primary, 1); }});
	Steps.Add({TEXT("the Skills tab"), [&]() { ClickTab(EAcCharacterSheetTab::Skills); }});
	Steps.Add({TEXT("select Arcane Lore"), [&]() { Sheet->SelectRow(EAcCharacterSheetRowKind::Skill, 14); }});
	Steps.Add({TEXT("the Augmentations tab"), [&]() { ClickTab(EAcCharacterSheetTab::Augmentations); }});
	Steps.Add({TEXT("select an augmentation"), [&]()
	{
		Sheet->SelectRow(EAcCharacterSheetRowKind::Augmentation, 21);
	}});
	Steps.Add({TEXT("the Titles tab"), [&]() { ClickTab(EAcCharacterSheetTab::Titles); }});
	Steps.Add({TEXT("select the long title"), [&]() { Sheet->SelectRow(EAcCharacterSheetRowKind::Title, 7); }});
	Steps.Add({TEXT("the Property tab"), [&]() { ClickTab(EAcCharacterSheetTab::Property); }});
	Steps.Add({TEXT("select a guest"), [&]()
	{
		if (UAcUiListRow* Row = Cast<UAcUiListRow>(Sheet->WidgetTree->FindWidget(TEXT("CharacterGuestRow0"))))
		{
			Row->OnClicked.Broadcast();
		}
	}});
	Steps.Add({TEXT("back to the Attributes"), [&]() { ClickTab(EAcCharacterSheetTab::Attributes); }});
	AcUiSettleTests::CheckSteps(*this, *Sheet, [&]()
	{
		PaintHudLayoutTestViewport(Viewport, FIntPoint(1920, 1080));
	}, Steps);
	return true;
}

// #2533: pressing +1 or +10 never moves the sheet. A raise in flight says nothing (it once added "Raising Strength..."
// to the footer until the game answered), and what the game answers (a refusal, a paused raise) is said centre-screen:
// every painted rect is where it was before the press, while the raise is pending and after each kind of answer,
// for an attribute, a vital and a skill.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCharacterSheetRaiseKeepsLayoutTest,
	"Mattekar.UI.CharacterSheet.RaiseKeepsLayout",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCharacterSheetRaiseKeepsLayoutTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcCharacterSheetTestData;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted layout checks are skipped"));
		return true;
	}
	FHudLayoutTestViewport Viewport;
	const FScopedTestPreferences Preferences;
	UAcCharacterDomain* Domain = FAcUiModelTestAccess::MakeCharacterDomain();
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	UAcCharacterSheetWidget* Sheet = MakeSheet(*this, Viewport, *WindowManager, Domain, Preferences);
	if (!Sheet)
	{
		return false;
	}
	ON_SCOPE_EXIT { Sheet->RemoveFromParent(); };
	UAcNotificationsDomain* Notifications = NewObject<UAcNotificationsDomain>();
	FAcUiModelTestAccess::SetCharacterNotifications(*Domain, Notifications);
	FAcUiModelTestAccess::BindCharacterSheet(*Domain, *Sheet);
	Sheet->SetCharacterSheetOpen(true);
	FillCharacter(*Domain->GetModel());
	const UAcCharacterModel& Model = *Domain->GetModel();
	const auto Paint = [&Viewport]()
	{
		for (int32 Frame = 0; Frame < 3; ++Frame)
		{
			PaintHudLayoutTestViewport(Viewport, FIntPoint(1920, 1080));
		}
	};
	const auto NewestLine = [Notifications]()
	{
		const TArray<FAcNotificationLine>& Lines = Notifications->GetStack().GetLines();
		return Lines.IsEmpty() ? FString() : Lines[0].Text.ToString();
	};

	struct FCase
	{
		const TCHAR* Name;
		EAcCharacterSheetTab Tab;
		EAcCharacterSheetRowKind Kind;
		EAcCharacterAdvancementTarget Target;
		int32 Id;
	};
	const FCase Cases[] = {
		{TEXT("Strength"), EAcCharacterSheetTab::Attributes, EAcCharacterSheetRowKind::Primary,
			EAcCharacterAdvancementTarget::Primary, 1},
		{TEXT("Health"), EAcCharacterSheetTab::Attributes, EAcCharacterSheetRowKind::Vital,
			EAcCharacterAdvancementTarget::Vital, 1},
		{TEXT("Arcane Lore"), EAcCharacterSheetTab::Skills, EAcCharacterSheetRowKind::Skill,
			EAcCharacterAdvancementTarget::Skill, 14},
	};
	for (const FCase& Case : Cases)
	{
		Sheet->GetWindowFrame()->GetTabStrip()->SelectTab(AcCharacterSheetPrivate::TabStripIndex(Case.Tab));
		Sheet->SelectRow(Case.Kind, Case.Id);
		Paint();
		const AcUiSettleTests::FSnapshot Before = AcUiSettleTests::Snapshot(*Sheet);
		if (!TestTrue(FString::Printf(TEXT("%s: the sheet is laid out"), Case.Name), Before.Rects.Num() > 1))
		{
			return false;
		}
		const auto ExpectUnmoved = [&](const TCHAR* When)
		{
			Paint();
			const TArray<FString> Changes = AcUiSettleTests::Moved(Before, AcUiSettleTests::Snapshot(*Sheet));
			TestEqual(FString::Printf(TEXT("%s, %s: nothing moved (%s)"), Case.Name, When,
				*FString::Join(Changes, TEXT("; ")).Left(1500)), Changes.Num(), 0);
		};

		// Pending: nothing said, and the raise buttons are off saying why.
		uint32 Operation = FAcUiModelTestAccess::BeginCharacterRaise(*Domain, Case.Target, Case.Id);
		TestEqual(FString::Printf(TEXT("%s: pending"), Case.Name), Model.GetOperationStatus(),
			EAcCharacterOperationStatus::Pending);
		TestTrue(FString::Printf(TEXT("%s: a raise in flight says nothing"), Case.Name),
			Model.GetOperationMessage().IsEmpty() && Notifications->GetStack().IsEmpty());
		FString Reason;
		TestFalse(FString::Printf(TEXT("%s: +1 is off while it is in flight"), Case.Name),
			Model.CanRequestRaise1(Case.Target, Case.Id, Reason));
		TestEqual(FString::Printf(TEXT("%s: and says why"), Case.Name), Reason,
			FString(TEXT("Wait for the last raise to finish.")));
		ExpectUnmoved(TEXT("pending"));

		// Refused: said centre-screen, at the end of the tick that read the answer.
		FAcUiModelTestAccess::AnswerCharacterRaise(*Domain, Operation, Case.Id, AC_CHARACTER_TERMINAL_REJECTED,
			AC_CHARACTER_ERROR_NOT_AFFORDABLE);
		FAcUiModelTestAccess::TickCharacterNotices(*Domain, true);
		TestEqual(FString::Printf(TEXT("%s: a refusal says why centre-screen"), Case.Name), NewestLine(),
			FString(TEXT("You don't have enough XP.")));
		ExpectUnmoved(TEXT("refused"));

		// Succeeded: says nothing.
		Notifications->OnBridgeLost();
		Operation = FAcUiModelTestAccess::BeginCharacterRaise(*Domain, Case.Target, Case.Id);
		ExpectUnmoved(TEXT("pending again"));
		FAcUiModelTestAccess::AnswerCharacterRaise(*Domain, Operation, Case.Id, AC_CHARACTER_TERMINAL_SUCCEEDED,
			AC_CHARACTER_ERROR_NONE);
		FAcUiModelTestAccess::TickCharacterNotices(*Domain, true);
		TestEqual(FString::Printf(TEXT("%s: succeeded"), Case.Name), Model.GetOperationStatus(),
			EAcCharacterOperationStatus::Succeeded);
		TestTrue(FString::Printf(TEXT("%s: success says nothing"), Case.Name), Notifications->GetStack().IsEmpty());
		ExpectUnmoved(TEXT("succeeded"));
	}

	// An answer the game couldn't confirm pauses raising: said centre-screen, the buttons off saying why, nothing moved.
	const AcUiSettleTests::FSnapshot Before = AcUiSettleTests::Snapshot(*Sheet);
	const uint32 Operation = FAcUiModelTestAccess::BeginCharacterRaise(*Domain, EAcCharacterAdvancementTarget::Skill, 14);
	FAcUiModelTestAccess::AnswerCharacterRaise(*Domain, Operation, 14, AC_CHARACTER_TERMINAL_INDETERMINATE,
		AC_CHARACTER_ERROR_TIMEOUT);
	FAcUiModelTestAccess::TickCharacterNotices(*Domain, true);
	TestEqual(TEXT("a paused raise says so centre-screen"), NewestLine(),
		FString(TEXT("The game didn't answer in time. Raising is paused until the game confirms what happened.")));
	FString Reason;
	Model.CanRequestRaise1(EAcCharacterAdvancementTarget::Skill, 14, Reason);
	TestEqual(TEXT("and +1 says why it is off"), Reason,
		FString(TEXT("Raising is paused until the game confirms what happened.")));
	Paint();
	const TArray<FString> Changes = AcUiSettleTests::Moved(Before, AcUiSettleTests::Snapshot(*Sheet));
	TestEqual(FString::Printf(TEXT("paused: nothing moved (%s)"), *FString::Join(Changes, TEXT("; ")).Left(1500)),
		Changes.Num(), 0);
	return true;
}

// The footer under Attributes and Skills never moves when a row is chosen: +1 over +10 are always there, off with
// nothing selected and saying why, and Train takes their place for an untrained skill, so the lines beside them keep
// their place.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCharacterSheetSelectionKeepsFooterTest,
	"Mattekar.UI.CharacterSheet.SelectionKeepsFooter",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCharacterSheetSelectionKeepsFooterTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcCharacterSheetTestData;
	using Access = FAcCharacterSheetWidgetTestAccess;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted layout checks are skipped"));
		return true;
	}
	FHudLayoutTestViewport Viewport;
	const FScopedTestPreferences Preferences;
	UAcCharacterDomain* Domain = FAcUiModelTestAccess::MakeCharacterDomain();
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	UAcCharacterSheetWidget* Sheet = MakeSheet(*this, Viewport, *WindowManager, Domain, Preferences);
	if (!Sheet)
	{
		return false;
	}
	ON_SCOPE_EXIT { Sheet->RemoveFromParent(); };
	Sheet->SetCharacterSheetOpen(true);
	FillCharacter(*Domain->GetModel());
	const auto Paint = [&Viewport]()
	{
		for (int32 Frame = 0; Frame < 3; ++Frame)
		{
			PaintHudLayoutTestViewport(Viewport, FIntPoint(1920, 1080));
		}
	};
	const auto Button = [Sheet](const TCHAR* Name) { return Cast<UWidget>(Sheet->WidgetTree->FindWidget(FName(Name))); };
	const auto Rect = [](const UWidget* Widget)
	{
		const FGeometry& Geometry = Widget->GetCachedGeometry();
		const FVector2D Position(Geometry.GetAbsolutePosition());
		return FBox2D(Position, Position + FVector2D(Geometry.GetAbsoluteSize()));
	};
	const auto ExpectUnmoved = [&](const FString& When, const TArray<FBox2D>& Before, double ValueRight0,
		double ValueRight1)
	{
		const FBox2D Raise1 = Rect(Button(TEXT("CharacterRaise1")));
		const FBox2D Raise10 = Rect(Button(TEXT("CharacterRaise10")));
		TestTrue(FString::Printf(TEXT("%s: +1 and +10 keep their place"), *When),
			Raise1.Min.Equals(Before[0].Min, 0.5) && Raise1.Max.Equals(Before[0].Max, 0.5) &&
			Raise10.Min.Equals(Before[1].Min, 0.5) && Raise10.Max.Equals(Before[1].Max, 0.5));
		TestTrue(FString::Printf(TEXT("%s: and the values beside them stay put"), *When),
			FMath::IsNearlyEqual(Rect(Access::FooterValue(*Sheet, 0)).Max.X, ValueRight0, 0.5) &&
			FMath::IsNearlyEqual(Rect(Access::FooterValue(*Sheet, 1)).Max.X, ValueRight1, 0.5));
	};
	for (const EAcCharacterSheetTab Tab : {EAcCharacterSheetTab::Attributes, EAcCharacterSheetTab::Skills})
	{
		const bool bSkills = Tab == EAcCharacterSheetTab::Skills;
		const FString Name = bSkills ? TEXT("Skills") : TEXT("Attributes");
		Sheet->GetWindowFrame()->GetTabStrip()->SelectTab(AcCharacterSheetPrivate::TabStripIndex(Tab));
		Paint();
		TArray<FBox2D> Before;
		for (const TCHAR* Raise : {TEXT("CharacterRaise1"), TEXT("CharacterRaise10")})
		{
			const UWidget* Widget = Button(Raise);
			if (!TestTrue(FString::Printf(TEXT("%s: %s is there with nothing selected"), *Name, Raise),
				Widget != nullptr && Widget->IsVisible()))
			{
				return false;
			}
			TestFalse(FString::Printf(TEXT("%s: and off"), *Name), Widget->GetIsEnabled());
			Before.Add(Rect(Widget));
		}
		TestFalse(FString::Printf(TEXT("%s: no Train with nothing selected"), *Name), Button(TEXT("CharacterTrain"))->IsVisible());
		TestTrue(FString::Printf(TEXT("%s: +10 is under +1, as wide"), *Name),
			Before[1].Min.Y >= Before[0].Max.Y - 0.5 && FMath::IsNearlyEqual(Before[1].Max.X - Before[1].Min.X,
				Before[0].Max.X - Before[0].Min.X, 0.5));
		const double ValueRight0 = Rect(Access::FooterValue(*Sheet, 0)).Max.X;
		const double ValueRight1 = Rect(Access::FooterValue(*Sheet, 1)).Max.X;

		Sheet->SelectRow(bSkills ? EAcCharacterSheetRowKind::Skill : EAcCharacterSheetRowKind::Vital, bSkills ? 14 : 1);
		Paint();
		ExpectUnmoved(Name + TEXT(", a selection"), Before, ValueRight0, ValueRight1);
		TestFalse(FString::Printf(TEXT("%s: still no Train"), *Name), Button(TEXT("CharacterTrain"))->IsVisible());
		if (bSkills)
		{
			// Alchemy, untrained: nothing to raise, so Train shows in their place, and nothing moves.
			Sheet->SelectRow(EAcCharacterSheetRowKind::Skill, 34);
			Paint();
			TestTrue(TEXT("Skills, an untrained skill: Train shows"), Button(TEXT("CharacterTrain"))->IsVisible());
			TestFalse(TEXT("in place of +1 and +10"), Button(TEXT("CharacterSheetFooterRaise"))->IsVisible());
			ExpectUnmoved(TEXT("Skills, an untrained skill"), Before, ValueRight0, ValueRight1);
		}
	}
	return true;
}

// Going back and forth between Attributes and Skills (to weigh where to spend experience) keeps each tab's place: the
// list's scroll and the selected row come back with the tab.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCharacterSheetTabKeepsPlaceTest,
	"Mattekar.UI.CharacterSheet.TabKeepsPlace",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCharacterSheetTabKeepsPlaceTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcCharacterSheetTestData;
	using Access = FAcCharacterSheetWidgetTestAccess;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted scroll checks are skipped"));
		return true;
	}
	const TOptional<float> PriorScale = AcUiPresentation::GetTextScaleOverride();
	ON_SCOPE_EXIT { AcUiPresentation::SetTextScaleOverride(PriorScale); };
	// Large text, so the test's few skills overflow the list.
	AcUiPresentation::SetTextScaleOverride(1.5f);
	FHudLayoutTestViewport Viewport;
	const FScopedTestPreferences Preferences;
	UAcCharacterDomain* Domain = FAcUiModelTestAccess::MakeCharacterDomain();
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	UAcCharacterSheetWidget* Sheet = MakeSheet(*this, Viewport, *WindowManager, Domain, Preferences);
	if (!Sheet)
	{
		return false;
	}
	ON_SCOPE_EXIT { Sheet->RemoveFromParent(); };
	Sheet->SetCharacterSheetOpen(true);
	FillCharacter(*Domain->GetModel());
	const auto Paint = [&Viewport]()
	{
		for (int32 Frame = 0; Frame < 3; ++Frame)
		{
			PaintHudLayoutTestViewport(Viewport, FIntPoint(1920, 1080));
		}
	};
	const auto ClickTab = [Sheet](EAcCharacterSheetTab Tab)
	{
		Sheet->GetWindowFrame()->GetTabStrip()->SelectTab(AcCharacterSheetPrivate::TabStripIndex(Tab));
	};
	UScrollBox* Scroll = Access::Scroll(*Sheet);
	ClickTab(EAcCharacterSheetTab::Skills);
	Paint();
	const float End = Scroll->GetScrollOffsetOfEnd();
	if (!TestTrue(FString::Printf(TEXT("the skills overflow the list (%.1f to scroll)"), End), End > 10.0f))
	{
		return false;
	}
	Scroll->SetScrollOffset(End);
	Sheet->SelectRow(EAcCharacterSheetRowKind::Skill, 34);
	Paint();

	ClickTab(EAcCharacterSheetTab::Attributes);
	Paint();
	TestEqual(TEXT("Attributes opens with nothing selected"), Sheet->GetSelectedRowId(), 0);
	Sheet->SelectRow(EAcCharacterSheetRowKind::Primary, 1);
	Paint();

	ClickTab(EAcCharacterSheetTab::Skills);
	Paint();
	TestTrue(FString::Printf(TEXT("Skills comes back scrolled where it was left (%.1f, was %.1f)"),
		Scroll->GetScrollOffset(), End), FMath::IsNearlyEqual(Scroll->GetScrollOffset(), End, 1.0f));
	TestEqual(TEXT("with its skill selected"), Sheet->GetSelectedRowId(), 34);

	ClickTab(EAcCharacterSheetTab::Attributes);
	Paint();
	TestEqual(TEXT("and Attributes with its own"), Sheet->GetSelectedRowId(), 1);
	return true;
}

// #2533: what came of a raise is said centre-screen, and out of world those lines are cleared every frame. The bridge
// lost under a pending raise (the game gone, the world with it) holds the paused raise's line until the world shows
// again; a later state replaces a held line, so one that no longer holds never shows.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCharacterSheetPausedRaiseSaidInWorldTest,
	"Mattekar.UI.CharacterSheet.PausedRaiseSaidInWorld",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCharacterSheetPausedRaiseSaidInWorldTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcCharacterSheetTestData;
	UAcCharacterDomain* Domain = FAcUiModelTestAccess::MakeCharacterDomain();
	FillCharacter(*Domain->GetModel());
	UAcNotificationsDomain* Notifications = NewObject<UAcNotificationsDomain>();
	FAcUiModelTestAccess::SetCharacterNotifications(*Domain, Notifications);
	const auto Lines = [Notifications]() { return Notifications->GetStack().GetLines().Num(); };

	FAcUiModelTestAccess::BeginCharacterRaise(*Domain, EAcCharacterAdvancementTarget::Primary, 1);
	FAcUiModelTestAccess::LoseCharacterBridge(*Domain);
	TestEqual(TEXT("the raise is paused"), Domain->GetModel()->GetOperationStatus(),
		EAcCharacterOperationStatus::Indeterminate);
	TestEqual(TEXT("its line is held while the world is gone"), Lines(), 0);
	FAcUiModelTestAccess::TickCharacterNotices(*Domain, false);
	TestEqual(TEXT("and stays held out of world"), Lines(), 0);
	FAcUiModelTestAccess::TickCharacterNotices(*Domain, true);
	const TArray<FAcNotificationLine>& Shown = Notifications->GetStack().GetLines();
	TestTrue(TEXT("the world back, it is said once"), Shown.Num() == 1 && Shown[0].Text.ToString() ==
		TEXT("The game disconnected after the request went out. Raising is paused until the game confirms what happened."));
	FAcUiModelTestAccess::TickCharacterNotices(*Domain, true);
	TestEqual(TEXT("only once"), Lines(), 1);

	// A held line the next state replaces is never said.
	Notifications->OnBridgeLost();
	FAcUiModelTestAccess::BeginCharacterRaise(*Domain, EAcCharacterAdvancementTarget::Primary, 1);
	FAcUiModelTestAccess::LoseCharacterBridge(*Domain);
	FAcUiModelTestAccess::BeginCharacterRaise(*Domain, EAcCharacterAdvancementTarget::Primary, 1);
	FAcUiModelTestAccess::TickCharacterNotices(*Domain, true);
	TestEqual(TEXT("a line that no longer holds never shows"), Lines(), 0);

	// The game's answer to a paused raise read in the tick the world comes back (before that tick's TickNotices,
	// as the domain's tick orders them) replaces the paused line: only the answer is said.
	FAcUiModelTestAccess::LoseCharacterBridge(*Domain);
	FAcUiModelTestAccess::AnswerCharacterRaise(*Domain, AC_CHARACTER_OPERATION_RAISE_ATTRIBUTE_1, 1,
		AC_CHARACTER_TERMINAL_REJECTED, AC_CHARACTER_ERROR_NOT_AFFORDABLE);
	FAcUiModelTestAccess::TickCharacterNotices(*Domain, true);
	const TArray<FAcNotificationLine>& Answered = Notifications->GetStack().GetLines();
	TestTrue(TEXT("the answer, not the paused line"), Answered.Num() == 1 &&
		Answered[0].Text.ToString() == TEXT("You don't have enough XP."));

	// #2559: in world, then the game's answer read on the first frame out of world. The Notifications domain (ticked
	// before this one) clears its lines every frame out of world, so the answer is held by that tick's own world state,
	// not posted by the last frame's and cleared unseen; it is said once the world shows again.
	Notifications->OnBridgeLost();
	const uint32 Operation = FAcUiModelTestAccess::BeginCharacterRaise(*Domain, EAcCharacterAdvancementTarget::Primary, 1);
	FAcUiModelTestAccess::TickCharacterNotices(*Domain, true);
	FAcUiModelTestAccess::AnswerCharacterRaise(*Domain, Operation, 1, AC_CHARACTER_TERMINAL_REJECTED,
		AC_CHARACTER_ERROR_NOT_AFFORDABLE);
	FAcUiModelTestAccess::TickCharacterNotices(*Domain, false);
	TestEqual(TEXT("an answer read on the first frame out of world is held"), Lines(), 0);
	Notifications->OnBridgeLost();
	FAcUiModelTestAccess::TickCharacterNotices(*Domain, false);
	FAcUiModelTestAccess::TickCharacterNotices(*Domain, true);
	const TArray<FAcNotificationLine>& Returned = Notifications->GetStack().GetLines();
	TestTrue(TEXT("and said when the world returns"), Returned.Num() == 1 &&
		Returned[0].Text.ToString() == TEXT("You don't have enough XP."));
	return true;
}

// #2550, as #2533 for raises: "Set as title" never moves the sheet. A change in flight says nothing (it once added
// "Changing your title..." to the footer until the game answered), and a refusal or an unconfirmed change is said
// centre-screen: every painted rect of the Titles tab is where it was before, while the change is pending, after a
// refusal and after a success (the game's answer, then the snapshot naming the new title).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCharacterSheetTitleChangeKeepsLayoutTest,
	"Mattekar.UI.CharacterSheet.TitleChangeKeepsLayout",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCharacterSheetTitleChangeKeepsLayoutTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcCharacterSheetTestData;
	using Access = FAcCharacterSheetWidgetTestAccess;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted layout checks are skipped"));
		return true;
	}
	FHudLayoutTestViewport Viewport;
	const FScopedTestPreferences Preferences;
	UAcCharacterDomain* Domain = FAcUiModelTestAccess::MakeCharacterDomain();
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	UAcCharacterSheetWidget* Sheet = MakeSheet(*this, Viewport, *WindowManager, Domain, Preferences);
	if (!Sheet)
	{
		return false;
	}
	ON_SCOPE_EXIT { Sheet->RemoveFromParent(); };
	UAcNotificationsDomain* Notifications = NewObject<UAcNotificationsDomain>();
	UAcTitleDomain* TitleDomain = FAcUiModelTestAccess::MakeTitleDomain(Notifications);
	UAcTitleModel* Titles = TitleDomain->GetModel();
	UAcHousingModel* Housing = NewObject<UAcHousingModel>(GetTransientPackage());
	Sheet->SetCharacterSheetOpen(true);
	FillCharacter(*Domain->GetModel());
	Access::SetTitleAndHousingModels(*Sheet, Titles, Housing);
	const auto SetCurrent = [Titles](int32 CurrentId)
	{
		FAcUiModelTestAccess::SetTitles(*Titles, CurrentId, { Title(1, TEXT("Adventurer"), CurrentId == 1),
			Title(7, TEXT("Sworn Knight of the Steel Circle, Warden of the Northern Marches and Keeper of the Old Roads"),
				CurrentId == 7),
			Title(12, TEXT("Master Alchemist"), CurrentId == 12) });
	};
	SetCurrent(12);
	Sheet->GetWindowFrame()->GetTabStrip()->SelectTab(AcCharacterSheetPrivate::TabStripIndex(EAcCharacterSheetTab::Titles));
	Sheet->SelectRow(EAcCharacterSheetRowKind::Title, 7);
	const auto Paint = [&Viewport]()
	{
		for (int32 Frame = 0; Frame < 3; ++Frame)
		{
			PaintHudLayoutTestViewport(Viewport, FIntPoint(1920, 1080));
		}
	};
	const auto NewestLine = [Notifications]()
	{
		const TArray<FAcNotificationLine>& Lines = Notifications->GetStack().GetLines();
		return Lines.IsEmpty() ? FString() : Lines[0].Text.ToString();
	};
	Paint();
	const AcUiSettleTests::FSnapshot Before = AcUiSettleTests::Snapshot(*Sheet);
	if (!TestTrue(TEXT("the Titles tab is laid out"), Before.Rects.Num() > 1))
	{
		return false;
	}
	const auto ExpectUnmoved = [&](const TCHAR* When)
	{
		Paint();
		const TArray<FString> Changes = AcUiSettleTests::Moved(Before, AcUiSettleTests::Snapshot(*Sheet));
		TestEqual(FString::Printf(TEXT("%s: nothing moved (%s)"), When,
			*FString::Join(Changes, TEXT("; ")).Left(1500)), Changes.Num(), 0);
	};
	FString Reason;
	TestTrue(TEXT("the long title can be set"), Titles->CanSelectTitle(7, Reason));

	// Pending: nothing said, and "Set as title" is off saying why.
	FAcUiModelTestAccess::BeginTitleChange(*TitleDomain);
	TestTrue(TEXT("pending"), Titles->IsOperationPending());
	TestTrue(TEXT("a change in flight says nothing"),
		Titles->GetOperationMessage().IsEmpty() && Notifications->GetStack().IsEmpty());
	TestFalse(TEXT("Set as title is off while it is in flight"), Titles->CanSelectTitle(7, Reason));
	TestEqual(TEXT("and says why"), Reason, FString(TEXT("Wait for the last title change to finish.")));
	ExpectUnmoved(TEXT("pending"));

	// Refused: said centre-screen (at the end of the tick that read the answer), the model keeping the words for
	// ac_character status.
	FAcUiModelTestAccess::AnswerTitleChange(*TitleDomain, AC_TITLE_TERMINAL_REJECTED, AC_TITLE_ERROR_NOT_EARNED);
	FAcUiModelTestAccess::TickTitleNotices(*TitleDomain, true);
	TestEqual(TEXT("a refusal says why centre-screen"), NewestLine(), FString(TEXT("You no longer have that title.")));
	TestEqual(TEXT("the model keeps it"), Titles->GetOperationMessage(), FString(TEXT("You no longer have that title.")));
	ExpectUnmoved(TEXT("refused"));

	// Succeeded: says nothing; the snapshot naming the new title moves nothing either.
	Notifications->OnBridgeLost();
	FAcUiModelTestAccess::BeginTitleChange(*TitleDomain);
	ExpectUnmoved(TEXT("pending again"));
	FAcUiModelTestAccess::AnswerTitleChange(*TitleDomain, AC_TITLE_TERMINAL_SUCCEEDED, AC_TITLE_ERROR_NONE);
	FAcUiModelTestAccess::TickTitleNotices(*TitleDomain, true);
	TestEqual(TEXT("succeeded"), Titles->GetOperationStatus(), EAcTitleOperationStatus::Succeeded);
	TestTrue(TEXT("success says nothing"), Notifications->GetStack().IsEmpty());
	ExpectUnmoved(TEXT("succeeded"));
	SetCurrent(7);
	ExpectUnmoved(TEXT("the new title shown"));

	// Unconfirmed: said centre-screen, nothing moved.
	FAcUiModelTestAccess::BeginTitleChange(*TitleDomain);
	FAcUiModelTestAccess::AnswerTitleChange(*TitleDomain, AC_TITLE_TERMINAL_INDETERMINATE, AC_TITLE_ERROR_NONE);
	FAcUiModelTestAccess::TickTitleNotices(*TitleDomain, true);
	TestEqual(TEXT("an unconfirmed change says so centre-screen"), NewestLine(),
		FString(TEXT("The game didn't confirm the title change.")));
	ExpectUnmoved(TEXT("unconfirmed"));
	return true;
}

// #2550: what came of a title change is said at the end of a tick that shows the world, never into the out-of-world
// frames that clear centre-screen lines: a change the bridge lost mid-flight, or one the game answers on the first
// frame out of world, is said once the world shows again; a later state replaces a held line.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCharacterSheetLostTitleChangeSaidInWorldTest,
	"Mattekar.UI.CharacterSheet.LostTitleChangeSaidInWorld",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCharacterSheetLostTitleChangeSaidInWorldTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UAcNotificationsDomain* Notifications = NewObject<UAcNotificationsDomain>();
	UAcTitleDomain* Domain = FAcUiModelTestAccess::MakeTitleDomain(Notifications);
	const auto Lines = [Notifications]() { return Notifications->GetStack().GetLines().Num(); };

	FAcUiModelTestAccess::BeginTitleChange(*Domain);
	FAcUiModelTestAccess::LoseTitleBridge(*Domain);
	TestEqual(TEXT("the change is unconfirmed"), Domain->GetModel()->GetOperationStatus(),
		EAcTitleOperationStatus::Indeterminate);
	FAcUiModelTestAccess::TickTitleNotices(*Domain, false);
	TestEqual(TEXT("its line is held while the world is gone"), Lines(), 0);
	FAcUiModelTestAccess::TickTitleNotices(*Domain, true);
	const TArray<FAcNotificationLine>& Shown = Notifications->GetStack().GetLines();
	TestTrue(TEXT("the world back, it is said once"), Shown.Num() == 1 &&
		Shown[0].Text.ToString() == TEXT("The game disconnected before it confirmed the title change."));
	FAcUiModelTestAccess::TickTitleNotices(*Domain, true);
	TestEqual(TEXT("only once"), Lines(), 1);

	Notifications->OnBridgeLost();
	FAcUiModelTestAccess::TickTitleNotices(*Domain, false);
	FAcUiModelTestAccess::BeginTitleChange(*Domain);
	FAcUiModelTestAccess::LoseTitleBridge(*Domain);
	FAcUiModelTestAccess::BeginTitleChange(*Domain);
	FAcUiModelTestAccess::TickTitleNotices(*Domain, true);
	TestEqual(TEXT("a line that no longer holds never shows"), Lines(), 0);

	// In world, then the game's refusal read on the first frame out of world: held, not posted to be cleared.
	FAcUiModelTestAccess::AnswerTitleChange(*Domain, AC_TITLE_TERMINAL_REJECTED, AC_TITLE_ERROR_NONE);
	TestEqual(TEXT("an answer is never said mid-tick"), Lines(), 0);
	FAcUiModelTestAccess::TickTitleNotices(*Domain, false);
	TestEqual(TEXT("an answer read out of world is held"), Lines(), 0);
	FAcUiModelTestAccess::TickTitleNotices(*Domain, true);
	const TArray<FAcNotificationLine>& Refused = Notifications->GetStack().GetLines();
	TestTrue(TEXT("and said once the world is back"), Refused.Num() == 1 &&
		Refused[0].Text.ToString() == TEXT("The game refused the title change."));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
