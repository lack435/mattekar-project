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
	View->bLatestInWorld = true;
	TestTrue(TEXT("ordinary entry succeeds"), View->RequestEnter());
	TestTrue(TEXT("the running game remembers Original View"), Session->IsOriginalViewSelectedForSession());
	FAcFrameContextV2 Context;
	Context.bInWorld = false;
	View->TickDomain(Context, 0.0f);
	TestTrue(TEXT("logout tears down the old in-world presentation"), View->GetMode() == EAcLegacyViewMode::Remastered);
	TestTrue(TEXT("logout preserves the chosen view"), Session->IsOriginalViewSelectedForSession());
	{
		FAcConsoleVariableOverride Disabled;
		Disabled.Apply(TEXT("ac.LegacyView.Enable"), TEXT("0"));
		View->bLatestInWorld = true;
		View->TickSessionViewChoice(true, true);
		TestTrue(TEXT("an unavailable view waits without losing the choice"),
			View->GetMode() == EAcLegacyViewMode::Remastered && Session->IsOriginalViewSelectedForSession());
		Disabled.Restore();
	}
	Context.bInWorld = true;
	View->TickDomain(Context, 0.0f);
	TestTrue(TEXT("relog restores Original View through normal entry"), View->GetMode() == EAcLegacyViewMode::Original);
	TestTrue(TEXT("the user can toggle back"), View->RequestToggle());
	TestFalse(TEXT("the toggle remembers Remastered"), Session->IsOriginalViewSelectedForSession());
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
