#include "AcRetailOptionsDomain.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcOptionsRetailLayout.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

// Retail's Options window (re/wire/ui-options.md). F11 opens on Gameplay the first time and remembers the tab
// on reopen. The Gameplay buttons reach Mattekar's exits and Controls settings when the action is supported.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailOptionsWindowTest,
	"Mattekar.UI.OriginalView.RetailUiHost.Options",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailOptionsWindowTest::RunTest(const FString& Parameters)
{
	UAcRetailOptionsDomain* Options = NewObject<UAcRetailOptionsDomain>(GetTransientPackage());
	Options->Toggle();
	TestTrue(TEXT("F11 first opens the Gameplay tab"),
		Options->IsOpen() && Options->GetActiveTab() == AcOptionsRetail::GameplayTab);
	TestTrue(TEXT("the Chat tab shows its page"),
		Options->ShowTab(AcOptionsRetail::ChatTab) && Options->GetActiveTab() == AcOptionsRetail::ChatTab);
	TestFalse(TEXT("there are four tabs"), Options->ShowTab(UE_ARRAY_COUNT(AcOptionsRetail::Tabs)));
	Options->Toggle();
	TestFalse(TEXT("F11 again closes it from any tab"), Options->IsOpen());
	Options->Toggle();
	TestTrue(TEXT("F11 reopens on the Chat tab"),
		Options->IsOpen() && Options->GetActiveTab() == AcOptionsRetail::ChatTab);
	TestTrue(TEXT("the Character tab can be active during shutdown"), Options->ShowTab(AcOptionsRetail::CharacterTab));
	Options->Deinitialize();
	Options->OnBridgeLost();
	TestTrue(TEXT("a late disconnect closes Character after deinitialization"),
		!Options->IsOpen() && Options->GetActiveTab() == AcOptionsRetail::GameplayTab);

	using namespace AcOptionsRetail::Gameplay;
	using ECommand = EAcRetailOptionsCommand;
	TestTrue(TEXT("Exit to Character Selection"),
		UAcRetailOptionsDomain::FindGameplayCommand(LeaveWorld) == ECommand::ReturnToCharacterSelect);
	TestTrue(TEXT("Exit Game"), UAcRetailOptionsDomain::FindGameplayCommand(Quit) == ECommand::QuitGame);
	TestTrue(TEXT("Configure Keyboard opens the independent retail keyboard window"),
		UAcRetailOptionsDomain::FindGameplayCommand(Keyboard) == ECommand::OpenKeyboard);
	TestTrue(TEXT("Use Mouse Turning Settings applies the preset from the Gameplay page"),
		UAcRetailOptionsDomain::FindGameplayCommand(MouseTurning) == ECommand::ApplyMouseTurningPreset);
	TestTrue(TEXT("Help, Urgent Assistance and Report Abuse do nothing"),
		UAcRetailOptionsDomain::FindGameplayCommand(Help) == ECommand::None &&
		UAcRetailOptionsDomain::FindGameplayCommand(UrgentAssistance) == ECommand::None &&
		UAcRetailOptionsDomain::FindGameplayCommand(ReportAbuse) == ECommand::None);
	return true;
}

#endif
