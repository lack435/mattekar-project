#include "MattekarSettingsSubsystem.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcBridgeInput.h"
#include "AcBridgeSubsystem.h"
#include "AcOverlayComposite.h"
#include "AcSettingsWidget.h"
#include "AcSettingsWidgetTestAccess.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"

// #3381: movement stayed blocked with no System Menu: the shell-modal and modal-input flags were left set
// after the menu (or an application activation edge) that set them was gone. The flags now follow the
// open menu alone, reconciled every tick, so a stale pair clears and a real open menu keeps blocking.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMattekarSettingsShellOwnershipTest,
	"Mattekar.Settings.ShellInputOwnership",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarSettingsShellOwnershipTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	// Only compared by identity: the world another menu was opened in.
	UWorld* OtherWorld = NewObject<UWorld>(GetTransientPackage());
	UAcBridgeSubsystem* Bridge = World->GetSubsystem<UAcBridgeSubsystem>();
	UAcBridgeInput* Input = Bridge != nullptr ? Bridge->GetInputSource() : nullptr;
	const UAcOverlayComposite* Overlay = Bridge != nullptr ? Bridge->GetDomain<UAcOverlayComposite>() : nullptr;
	if (!TestNotNull(TEXT("a game world has the bridge's input"), Input) ||
		!TestNotNull(TEXT("and its overlay"), Overlay))
	{
		return false;
	}
	UMattekarSettingsSubsystem* Settings = NewObject<UMattekarSettingsSubsystem>(NewObject<UGameInstance>());
	const auto Blocked = [Input, Overlay] { return Input->IsModalInputBlocked() && Overlay->IsShellModalActive(); };
	const auto Clear = [Input, Overlay] { return !Input->IsModalInputBlocked() && !Overlay->IsShellModalActive(); };

	// The reported state: both flags set, no menu.
	FAcSettingsWidgetTestAccess::SetShellInputBlocked(*Settings, World, true);
	TestTrue(TEXT("the stale pair is set"), Blocked());
	FAcSettingsWidgetTestAccess::ReconcileShellInput(*Settings, World);
	TestTrue(TEXT("with no menu, the reconcile clears both flags"), Clear());

	// An open menu in this world blocks, and keeps blocking through every reconcile.
	UAcSettingsWidget* Shell = NewObject<UAcSettingsWidget>(Settings);
	FAcSettingsWidgetTestAccess::SetOpenShell(*Settings, Shell, World);
	FAcSettingsWidgetTestAccess::ReconcileShellInput(*Settings, World);
	TestTrue(TEXT("an open menu blocks its world"), Blocked());
	FAcSettingsWidgetTestAccess::ReconcileShellInput(*Settings, World);
	TestTrue(TEXT("and stays blocking"), Blocked());

	// A menu opened in another world (a PIE or tool handoff) does not hold this one.
	FAcSettingsWidgetTestAccess::SetOpenShell(*Settings, Shell, OtherWorld);
	FAcSettingsWidgetTestAccess::ReconcileShellInput(*Settings, World);
	TestTrue(TEXT("another world's menu leaves this world's input free"), Clear());

	// The menu goes away without a close: the flags follow it.
	FAcSettingsWidgetTestAccess::SetOpenShell(*Settings, Shell, World);
	FAcSettingsWidgetTestAccess::ReconcileShellInput(*Settings, World);
	FAcSettingsWidgetTestAccess::SetOpenShell(*Settings, nullptr, nullptr);
	FAcSettingsWidgetTestAccess::ReconcileShellInput(*Settings, World);
	TestTrue(TEXT("a menu gone without a close releases the world"), Clear());
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
