#include "AcSettingsWidget.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcLayoutProfileStore.h"
#include "AcLocalSettingsScope.h"
#include "AcUiWindowManager.h"
#include "Kit/AcUiConfirmation.h"
#include "Kit/AcUiStepper.h"

#include "Blueprint/WidgetTree.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

#include "AcHudLayoutTestViewport.h"
#include "AcSettingsWidgetTestAccess.h"

// #2590 PR2: Settings > Interface > HUD Layout's Spell Bar Mode. Per character (the layout profile), applied at once:
// Single -> Split asks first under the row and a no keeps Single; Split -> Single asks nothing and keeps the
// arrangement; out of the world the row is off.

namespace AcSettingsSpellBarModeTests
{
	constexpr uint32 Gid = 0x50000031u;

	struct FRoot
	{
		FString Path = FPaths::Combine(FPaths::AutomationTransientDir(), TEXT("SettingsSpellBarMode"),
			FGuid::NewGuid().ToString(EGuidFormats::Digits));
		~FRoot() { IFileManager::Get().DeleteDirectory(*Path, false, true); }
	};

	static FAcLocalAccountScope WritableScope()
	{
		FAcLocalAccountScope Scope;
		Scope.Token = TEXT("v1-00000000000000ee");
		Scope.bWritable = true;
		return Scope;
	}

	static FString CharacterFile(const FString& Root)
	{
		return FPaths::Combine(Root, TEXT("Accounts"), TEXT("v1-00000000000000ee"), TEXT("Layout"),
			FString::Printf(TEXT("%08X.json"), Gid));
	}

	static FString ReadText(const FString& Path)
	{
		FString Text;
		FFileHelper::LoadFileToString(Text, *Path);
		return Text;
	}

	/** The Settings shell on its Interface page, its layout rows acting on WindowManager. */
	struct FShell
	{
		FHudLayoutTestViewport Viewport;
		UAcSettingsWidget* Widget = nullptr;

		explicit FShell(UAcUiWindowManager& WindowManager)
		{
			Widget = CreateWidget<UAcSettingsWidget>(Viewport.World, UAcSettingsWidget::StaticClass());
			if (Widget != nullptr)
			{
				FAcSettingsWidgetTestAccess::Initialize(*Widget);
				FAcSettingsWidgetTestAccess::SetLayoutWindowManager(*Widget, &WindowManager);
				Widget->ShowSettings(true, TEXT("Interface"));
			}
		}

		~FShell()
		{
			if (Widget != nullptr)
			{
				Widget->RemoveFromParent();
			}
		}

		template <typename WidgetType>
		WidgetType* Find(const TCHAR* Name) const
		{
			return Widget != nullptr && Widget->WidgetTree != nullptr
				? Cast<WidgetType>(Widget->WidgetTree->FindWidget(Name)) : nullptr;
		}

		FString Shown() const
		{
			const UAcUiStepper* Stepper = Find<UAcUiStepper>(TEXT("SpellBarModeChoice"));
			return Stepper != nullptr ? Stepper->GetChoiceText().ToString() : FString();
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSettingsSpellBarModeConfirmTest,
	"Mattekar.UI.Settings.SpellBarMode.SplitAsksFirst",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSettingsSpellBarModeConfirmTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcSettingsSpellBarModeTests;
	FRoot Root;
	// The character already has a split arrangement from an earlier Split, unused in Single.
	FFileHelper::SaveStringToFile(TEXT(R"({"schema":"mattekar.ui.layout","version":1,"panels":{"ActionBar":)")
		TEXT(R"({"spellTabs":[{"tab":1,"cells":[1330,0]},{"tab":2}]},"ActionBar.2":{"detached":true}}})"),
		*CharacterFile(Root.Path), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	WindowManager->GetLayoutProfiles().SetRoot(Root.Path);
	WindowManager->ActivateLayoutProfile(WritableScope(), Gid);
	ON_SCOPE_EXIT { WindowManager->OnBridgeLost(); };
	FShell Shell(*WindowManager);
	UAcUiStepper* Stepper = Shell.Find<UAcUiStepper>(TEXT("SpellBarModeChoice"));
	UAcUiConfirmation* Prompt = Shell.Find<UAcUiConfirmation>(TEXT("SpellBarModePrompt"));
	if (!TestNotNull(TEXT("the Spell Bar Mode row is built"), Stepper) || !TestNotNull(TEXT("with its question"), Prompt))
	{
		return false;
	}
	TestEqual(TEXT("it shows the character's mode"), Shell.Shown(), FString(TEXT("Single")));
	const FString Before = ReadText(CharacterFile(Root.Path));

	// Single -> Split asks first, and a no (Escape) keeps Single.
	Stepper->Step(1);
	TestTrue(TEXT("Split asks first"), Prompt->IsPending());
	TestTrue(TEXT("in the player's words"), Prompt->GetQuestion().ToString().Contains(TEXT("at most 8 tabs")));
	TestEqual(TEXT("the row shows the choice it asks about"), Shell.Shown(), FString(TEXT("Split")));
	TestTrue(TEXT("nothing changes while it asks"), WindowManager->GetSpellBarMode() == EAcSpellBarMode::Single);
	TestTrue(TEXT("Escape answers no first"), Shell.Widget->HandleShellEscape());
	TestTrue(TEXT("and Settings stays open"), !Prompt->IsPending() && Shell.Widget->IsShowingSettings());
	TestEqual(TEXT("a no restores Single on the row"), Shell.Shown(), FString(TEXT("Single")));
	TestTrue(TEXT("and in the profile"), WindowManager->GetSpellBarMode() == EAcSpellBarMode::Single);
	WindowManager->GetLayoutProfiles().Flush();
	TestEqual(TEXT("and nothing was written"), ReadText(CharacterFile(Root.Path)), Before);

	// A yes switches, for this character.
	Stepper->Step(-1);
	TestTrue(TEXT("either arrow asks"), Prompt->IsPending());
	TestTrue(TEXT("a yes"), Prompt->Confirm());
	TestTrue(TEXT("switches to Split"), WindowManager->GetSpellBarMode() == EAcSpellBarMode::Split);
	TestEqual(TEXT("the row shows it"), Shell.Shown(), FString(TEXT("Split")));
	TestTrue(TEXT("the profile has the window, now that it is Split"), WindowManager->GetSpellBarWindowIds().Num() == 1);

	// Split -> Single asks nothing and keeps the arrangement, unused.
	Stepper->Step(1);
	TestFalse(TEXT("Single asks nothing"), Prompt->IsPending());
	TestTrue(TEXT("and applies at once"), WindowManager->GetSpellBarMode() == EAcSpellBarMode::Single);
	TestEqual(TEXT("the row shows Single"), Shell.Shown(), FString(TEXT("Single")));
	TArray<FAcLayoutSpellTab> Tabs;
	const FAcLayoutEntry* Bar = WindowManager->GetLayoutProfiles().Find(TEXT("ActionBar"));
	TestTrue(TEXT("the spell tabs and the window's entry are kept"), Bar && Bar->FindSpellTabs(Tabs) && Tabs.Num() == 2 &&
		WindowManager->GetLayoutProfiles().Find(TEXT("ActionBar.2")) != nullptr);
	TestEqual(TEXT("and no window is shown in Single"), WindowManager->GetSpellBarWindowIds().Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSettingsSpellBarModeOutOfWorldTest,
	"Mattekar.UI.Settings.SpellBarMode.OffOutOfWorld",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSettingsSpellBarModeOutOfWorldTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcSettingsSpellBarModeTests;
	FRoot Root;
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	WindowManager->GetLayoutProfiles().SetRoot(Root.Path);
	ON_SCOPE_EXIT { WindowManager->OnBridgeLost(); };
	FShell Shell(*WindowManager);
	UAcUiStepper* Stepper = Shell.Find<UAcUiStepper>(TEXT("SpellBarModeChoice"));
	const UAcUiConfirmation* Prompt = Shell.Find<UAcUiConfirmation>(TEXT("SpellBarModePrompt"));
	if (!TestNotNull(TEXT("the row is built"), Stepper) || !TestNotNull(TEXT("with its question"), Prompt))
	{
		return false;
	}
	TestEqual(TEXT("out of the world it says why"), Shell.Shown(), FString(TEXT("In the world only")));
	Shell.Widget->HandleChoiceAdjustment(TEXT("SpellBarMode"), 1);
	TestFalse(TEXT("and asks nothing"), Prompt->IsPending());
	TestFalse(TEXT("nor writes anything"), FPaths::DirectoryExists(FPaths::Combine(Root.Path, TEXT("Accounts"))));

	// A question asked in the world is answered no when the world goes.
	WindowManager->ActivateLayoutProfile(WritableScope(), Gid);
	FAcSettingsWidgetTestAccess::RefreshLayoutRows(*Shell.Widget);
	TestEqual(TEXT("in the world it shows the mode"), Shell.Shown(), FString(TEXT("Single")));
	Stepper->Step(1);
	TestTrue(TEXT("in the world Split asks"), Prompt->IsPending());
	WindowManager->OnBridgeLost();
	FAcSettingsWidgetTestAccess::RefreshLayoutRows(*Shell.Widget);
	TestFalse(TEXT("leaving the world answers it no"), Prompt->IsPending());
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
