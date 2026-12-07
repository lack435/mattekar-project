#include "MattekarSettingsSubsystem.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcSettingsModel.h"
#include "AcSettingsWidgetTestAccess.h"
#include "MattekarPlayerSettings.h"

#include "Engine/GameInstance.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

// #2502: closing the System Menu (CancelDraft) re-applied every committed setting, 2-3 ms, even when nothing was
// previewed. It re-applies only over a preview now. The player settings stand in for the runtime: a value set on
// them behind the menu's back survives a close that applies nothing, and a close that applies puts the committed
// value back. The committed values are the player's own, so every apply here writes back what was already there.

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSettingsCancelDraftAppliesOnlyOverPreviewTest,
	"Mattekar.UI.Settings.CloseAppliesOnlyOverAPreview",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSettingsCancelDraftAppliesOnlyOverPreviewTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UMattekarPlayerSettings* PlayerSettings = UMattekarPlayerSettings::Get();
	if (!TestNotNull(TEXT("the player settings exist"), PlayerSettings))
	{
		return false;
	}
	const FMattekarLocalSettingsValues Player = FMattekarLocalSettingsValues::FromSettings(*PlayerSettings);
	const bool bCommittedMotion = Player.bReduceEnvironmentalMotion;
	UGameInstance* GameInstance = NewObject<UGameInstance>();
	UMattekarSettingsSubsystem* Settings = NewObject<UMattekarSettingsSubsystem>(GameInstance);
	UAcSettingsModel* Model = NewObject<UAcSettingsModel>(Settings);
	Model->SetCommitted(Player);
	FAcSettingsWidgetTestAccess::SetSubsystemModel(*Settings, Model);
	ON_SCOPE_EXIT
	{
		FAcSettingsWidgetTestAccess::SetSubsystemModel(*Settings, nullptr);
		PlayerSettings->SetReduceEnvironmentalMotion(bCommittedMotion);
	};

	// A plain open and close: nothing previewed, so nothing is applied.
	PlayerSettings->SetReduceEnvironmentalMotion(!bCommittedMotion);
	Settings->CancelDraft();
	TestEqual(TEXT("a close with nothing previewed applies nothing"),
		PlayerSettings->GetReduceEnvironmentalMotion(), !bCommittedMotion);
	TestFalse(TEXT("and leaves the draft clean"), Model->IsDirty());
	PlayerSettings->SetReduceEnvironmentalMotion(bCommittedMotion);

	// A previewed change, then a close: the committed value comes back.
	Settings->SetDraftReduceEnvironmentalMotion(!bCommittedMotion);
	TestEqual(TEXT("the change previews"), PlayerSettings->GetReduceEnvironmentalMotion(), !bCommittedMotion);
	Settings->CancelDraft();
	TestEqual(TEXT("a close over a preview restores the committed value"),
		PlayerSettings->GetReduceEnvironmentalMotion(), bCommittedMotion);
	TestFalse(TEXT("and restores the draft"), Model->IsDirty());

	// That close put the committed values back, so the next plain close applies nothing again.
	PlayerSettings->SetReduceEnvironmentalMotion(!bCommittedMotion);
	Settings->CancelDraft();
	TestEqual(TEXT("the next plain close applies nothing"),
		PlayerSettings->GetReduceEnvironmentalMotion(), !bCommittedMotion);
	PlayerSettings->SetReduceEnvironmentalMotion(bCommittedMotion);

	// A change previewed and changed back leaves the committed values on: its close applies nothing either.
	Settings->SetDraftReduceEnvironmentalMotion(!bCommittedMotion);
	Settings->SetDraftReduceEnvironmentalMotion(bCommittedMotion);
	PlayerSettings->SetReduceEnvironmentalMotion(!bCommittedMotion);
	Settings->CancelDraft();
	TestEqual(TEXT("a close after a change and its revert applies nothing"),
		PlayerSettings->GetReduceEnvironmentalMotion(), !bCommittedMotion);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
