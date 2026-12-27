#if WITH_DEV_AUTOMATION_TESTS

#include "AcLegacyViewDomain.h"
#include "AcPresentationFrame.h"
#include "Engine/GameInstance.h"
#include "MattekarSettingsSubsystem.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Util/AcConsoleVariableOverride.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewSessionChoiceTest,
	"Mattekar.OriginalView.SessionChoiceSurvivesRelog",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewSessionChoiceTest::RunTest(const FString&)
{
	FAcConsoleVariableOverride Source;
	FAcConsoleVariableOverride Enabled;
	ON_SCOPE_EXIT
	{
		Enabled.Restore();
		Source.Restore();
	};
	if (!Source.Apply(TEXT("ac.OriginalView.Emulation"), TEXT("2")) ||
		!Enabled.Apply(TEXT("ac.LegacyView.Enable"), TEXT("1")))
	{
		AddError(TEXT("Original View controls are unavailable"));
		return false;
	}
	UGameInstance* Game = NewObject<UGameInstance>();
	UMattekarSettingsSubsystem* Session = NewObject<UMattekarSettingsSubsystem>(Game);
	UAcLegacyViewDomain* View = NewObject<UAcLegacyViewDomain>();
	View->SessionSettings = Session;
	TestFalse(TEXT("a fresh game selects Remastered"), Session->IsOriginalViewSelectedForSession());
	TestTrue(TEXT("a fresh presentation is Remastered"), View->GetMode() == EAcLegacyViewMode::Remastered);
	TestFalse(TEXT("so the theme plays before the world"), View->IsOriginalViewStanding());
	View->bLatestInWorld = true;
	TestTrue(TEXT("ordinary entry succeeds"), View->RequestEnter());
	TestTrue(TEXT("the running game remembers Original View"), Session->IsOriginalViewSelectedForSession());
	FAcFrameContextV2 Context;
	Context.bInWorld = false;
	View->TickDomain(Context, 0.0f);
	TestTrue(TEXT("logout tears down the old in-world presentation"), View->GetMode() == EAcLegacyViewMode::Remastered);
	TestTrue(TEXT("logout preserves the chosen view"), Session->IsOriginalViewSelectedForSession());
	TestTrue(TEXT("so no theme plays at character select"), View->IsOriginalViewStanding());
	{
		FAcConsoleVariableOverride Disabled;
		Disabled.Apply(TEXT("ac.LegacyView.Enable"), TEXT("0"));
		View->bLatestInWorld = true;
		View->TickSessionViewChoice(true, true);
		TestTrue(TEXT("an unavailable view waits without losing the choice"),
			View->GetMode() == EAcLegacyViewMode::Remastered && Session->IsOriginalViewSelectedForSession());
		TestFalse(TEXT("and silences nothing in the world meanwhile"), View->IsOriginalViewStanding());
		Disabled.Restore();
		TestTrue(TEXT("the way back into Original View is silent"), View->IsOriginalViewStanding());
	}
	Context.bInWorld = true;
	View->TickDomain(Context, 0.0f);
	TestTrue(TEXT("relog restores Original View through normal entry"), View->GetMode() == EAcLegacyViewMode::Original);
	View->Mode = EAcLegacyViewMode::WaitingForFreshFrame;
	TestTrue(TEXT("silent too while that entry waits for its first retail frame"), View->IsOriginalViewStanding());
	View->Mode = EAcLegacyViewMode::Original;
	TestTrue(TEXT("the user can toggle back"), View->RequestToggle());
	TestFalse(TEXT("the toggle remembers Remastered"), Session->IsOriginalViewSelectedForSession());
	TestFalse(TEXT("with its music"), View->IsOriginalViewStanding());
	// A character-list round trip does not resurrect an earlier Original choice.
	View->TickSessionViewChoice(false, false);
	View->TickSessionViewChoice(true, true);
	TestTrue(TEXT("relog after toggling back stays Remastered"), View->GetMode() == EAcLegacyViewMode::Remastered);
	TestTrue(TEXT("select Original again"), View->RequestEnter());
	View->SuspendPresentation(TEXT("world_owner_recreated"));
	UAcLegacyViewDomain* NextWorld = NewObject<UAcLegacyViewDomain>();
	NextWorld->SessionSettings = Session;
	NextWorld->bLatestInWorld = true;
	NextWorld->TickSessionViewChoice(true, true);
	TestTrue(TEXT("a new world owner keeps the running game's choice"), NextWorld->GetMode() == EAcLegacyViewMode::Original);
	UGameInstance* NextGame = NewObject<UGameInstance>();
	UMattekarSettingsSubsystem* FreshGame = NewObject<UMattekarSettingsSubsystem>(NextGame);
	TestFalse(TEXT("the next game starts Remastered again"), FreshGame->IsOriginalViewSelectedForSession());
	TestTrue(TEXT("the previous running game still selects Original"), Session->IsOriginalViewSelectedForSession());
	NextWorld->RequestExit(TEXT("test_cleanup"));
	return true;
}

#endif
