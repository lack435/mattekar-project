#include "MattekarSettingsSubsystem.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcHudLayoutTestViewport.h"
#include "AcSettingsModel.h"
#include "AcSettingsWidget.h"
#include "AcSettingsWidgetTestAccess.h"

#include "Engine/GameInstance.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

// #2974: Settings opened from the System Menu or character select (no category named) always landed on Interface.
// A general open now returns to the page last shown this session -- the page a rail switch left, or the one a deep
// link opened -- with Interface only the first time. A deep link keeps the page it names.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSettingsRememberCategoryTest,
	"Mattekar.UI.Settings.GeneralOpenRemembersCategory",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSettingsRememberCategoryTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	AddExpectedMessage(TEXT("is not a valid local player"), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains,
		-1, false);
	FHudLayoutTestViewport Viewport;
	UAcSettingsWidget* Widget = CreateWidget<UAcSettingsWidget>(Viewport.World, UAcSettingsWidget::StaticClass());
	if (!TestNotNull(TEXT("the Settings shell is built"), Widget))
	{
		return false;
	}
	ON_SCOPE_EXIT { Widget->RemoveFromParent(); };
	FAcSettingsWidgetTestAccess::Initialize(*Widget);

	UGameInstance* GameInstance = NewObject<UGameInstance>();
	UMattekarSettingsSubsystem* Settings = NewObject<UMattekarSettingsSubsystem>(GameInstance);
	UAcSettingsModel* Model = NewObject<UAcSettingsModel>(Settings);
	FAcSettingsWidgetTestAccess::SetSubsystemModel(*Settings, Model);
	Settings->SetPreviewSuspended(true);
	Widget->SetSettingsSubsystem(Settings);
	ON_SCOPE_EXIT
	{
		Widget->SetSettingsSubsystem(nullptr);
		FAcSettingsWidgetTestAccess::SetSubsystemModel(*Settings, nullptr);
		Settings->SetPreviewSuspended(false);
	};
	const FName Interface(TEXT("Interface"));
	const FName Graphics(TEXT("Graphics"));
	const FName Accessibility(TEXT("Accessibility"));

	TestEqual(TEXT("the first general open shows Interface"),
		FAcSettingsWidgetTestAccess::ResolveOpenCategory(*Settings, NAME_None, NAME_None), Interface);

	// The player opens Settings and switches to Graphics on the rail, then closes the menu.
	Widget->ShowSettings(false, Interface);
	FAcSettingsWidgetTestAccess::SetCategory(*Widget, Graphics);
	TestEqual(TEXT("the next general open returns to Graphics"),
		FAcSettingsWidgetTestAccess::ResolveOpenCategory(*Settings, NAME_None, NAME_None), Graphics);

	TestEqual(TEXT("a deep link keeps the page it names"),
		FAcSettingsWidgetTestAccess::ResolveOpenCategory(*Settings, Accessibility, TEXT("CursorSize")), Accessibility);
	TestEqual(TEXT("an unknown deep link is still refused"),
		FAcSettingsWidgetTestAccess::ResolveOpenCategory(*Settings, TEXT("Retired"), NAME_None), FName());

	// A deep link whose menu cannot open (this test's subsystem has no world) never showed its page, so it is not
	// remembered.
	TestFalse(TEXT("a deep link with no player viewport does not open"),
		Settings->OpenSettings(Accessibility, TEXT("CursorSize")));
	TestEqual(TEXT("and the next general open still returns to Graphics"),
		FAcSettingsWidgetTestAccess::ResolveOpenCategory(*Settings, NAME_None, NAME_None), Graphics);

	// A page shown by a deep link is the page last shown, too.
	Model->SetDeepLink(Accessibility, TEXT("CursorSize"));
	TestEqual(TEXT("a general open after a deep link returns to its page"),
		FAcSettingsWidgetTestAccess::ResolveOpenCategory(*Settings, NAME_None, NAME_None), Accessibility);

	// A remembered page this build no longer has falls back to Interface rather than refusing the open.
	Model->SetDeepLink(TEXT("Retired"), NAME_None);
	TestEqual(TEXT("a remembered page no longer known opens Interface"),
		FAcSettingsWidgetTestAccess::ResolveOpenCategory(*Settings, NAME_None, NAME_None), Interface);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
