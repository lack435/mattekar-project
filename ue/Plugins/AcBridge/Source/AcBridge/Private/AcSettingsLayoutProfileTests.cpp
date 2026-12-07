#include "AcSettingsWidget.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcConfirmationFocusScope.h"
#include "AcLayoutProfileStore.h"
#include "AcLocalSettingsScope.h"
#include "AcTooltipWidget.h"
#include "AcUiPointerTestWindow.h"
#include "AcUiWindowManager.h"
#include "AcUiZBands.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiConfirmation.h"
#include "Kit/AcUiDropdown.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Button.h"
#include "Components/TextBlock.h"
#include "HAL/FileManager.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

#include "AcHudLayoutTestViewport.h"
#include "AcSettingsWidgetTestAccess.h"

// ADR 0046 P5-4 (#2304): Settings > Interface's layout profile rows. Each action asks first on the kit's inline
// confirmation and runs only on its answer, through the window manager; out of the world each is off with the
// window manager's refusal; Save as Account Default is off while the account default is a newer version's.

namespace AcSettingsLayoutProfileTests
{
	constexpr uint32 GidA = 0x50000011u;
	constexpr uint32 GidB = 0x50000012u;

	struct FRoot
	{
		FString Path = FPaths::Combine(FPaths::AutomationTransientDir(), TEXT("SettingsLayoutProfile"),
			FGuid::NewGuid().ToString(EGuidFormats::Digits));
		~FRoot() { IFileManager::Get().DeleteDirectory(*Path, false, true); }
	};

	static FAcLocalAccountScope WritableScope()
	{
		FAcLocalAccountScope Scope;
		Scope.Token = TEXT("v1-00000000000000cc");
		Scope.bWritable = true;
		return Scope;
	}

	static FString LayoutFile(const FString& Root, const TCHAR* Name)
	{
		return FPaths::Combine(Root, TEXT("Accounts"), TEXT("v1-00000000000000cc"), TEXT("Layout"), Name);
	}

	static FString CharacterFile(const FString& Root, uint32 Gid)
	{
		return LayoutFile(Root, *FString::Printf(TEXT("%08X.json"), Gid));
	}

	static void WriteText(const FString& Path, const FString& Text)
	{
		FFileHelper::SaveStringToFile(Text, *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
	}

	static FString ReadText(const FString& Path)
	{
		FString Text;
		FFileHelper::LoadFileToString(Text, *Path);
		return Text;
	}

	static bool ParseFile(const FString& Path, FAcLayoutDocument& OutDocument)
	{
		const FTCHARToUTF8 Utf8(*ReadText(Path));
		FString Error;
		return AcLayoutProfileFormat::Parse(TArrayView<const uint8>(reinterpret_cast<const uint8*>(Utf8.Get()),
			Utf8.Length()), OutDocument, Error);
	}

	/** Every file under the account's layout directory and its text, to prove nothing was written. */
	static TMap<FString, FString> Snapshot(const FString& Root)
	{
		TArray<FString> Files;
		IFileManager::Get().FindFilesRecursive(Files, *Root, TEXT("*"), true, false);
		TMap<FString, FString> Texts;
		for (const FString& File : Files)
		{
			Texts.Add(File, ReadText(File));
		}
		return Texts;
	}

	static bool SameFiles(const TMap<FString, FString>& A, const TMap<FString, FString>& B)
	{
		if (A.Num() != B.Num())
		{
			return false;
		}
		for (const TPair<FString, FString>& Pair : A)
		{
			const FString* Other = B.Find(Pair.Key);
			if (Other == nullptr || *Other != Pair.Value)
			{
				return false;
			}
		}
		return true;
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

		/** A click on the row's button, as the player's (its OnClicked). */
		void Click(const TCHAR* Name) const
		{
			if (UButton* Button = Find<UButton>(Name))
			{
				Button->OnClicked.Broadcast();
			}
		}
	};

	static FString Named(const TCHAR* Name, double RadarX)
	{
		return FString::Printf(TEXT("{\"schema\":\"mattekar.ui.layout\",\"version\":1,\"panels\":")
			TEXT("{\"Radar\":{\"anchor\":[%.2f,0.8]}},\"character\":\"%s\"}"), RadarX, Name);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSettingsLayoutProfileAsksFirstTest,
	"Mattekar.UI.Settings.LayoutProfile.EachActionAsksFirst",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSettingsLayoutProfileAsksFirstTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcSettingsLayoutProfileTests;
	FRoot Root;
	WriteText(CharacterFile(Root.Path, GidA), Named(TEXT("Ander"), 0.3));
	WriteText(CharacterFile(Root.Path, GidB), Named(TEXT("Bel"), 0.6));
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	WindowManager->GetLayoutProfiles().SetRoot(Root.Path);
	WindowManager->ActivateLayoutProfile(WritableScope(), GidB);
	WindowManager->GetLayoutProfiles().SetCharacterName(TEXT("Bel"), 0.0);
	ON_SCOPE_EXIT { WindowManager->OnBridgeLost(); };
	FShell Shell(*WindowManager);
	if (!TestNotNull(TEXT("the Settings shell is built"), Shell.Widget) ||
		!TestNotNull(TEXT("with the Copy Layout From row"), Shell.Find<UAcUiConfirmation>(TEXT("CopyLayoutPrompt"))))
	{
		return false;
	}
	const UAcUiDropdown* Source = Shell.Find<UAcUiDropdown>(TEXT("CopyLayoutSource"));
	if (TestNotNull(TEXT("the copy source dropdown is built"), Source))
	{
		const TArray<FAcUiDropdownOption> Options = Source->GetDropdownOptions();
		TestTrue(TEXT("it offers the other character by name"), Options.Num() == 1 &&
			Options[0].Label.ToString() == TEXT("Ander"));
	}
	const UTextBlock* Note = Shell.Find<UTextBlock>(TEXT("LayoutProfileNote"));
	TestTrue(TEXT("in the world every action is on"), Note != nullptr &&
		!Note->GetText().ToString().Contains(TEXT("Enter the world")));

	struct FStep
	{
		const TCHAR* Button;
		const TCHAR* Prompt;
	};
	// Save first (it needs nothing), then Copy (it makes B's own file Ander's), Revert (it deletes it), Reset.
	const FStep Steps[] = {
		{TEXT("SaveDefaultLayout"), TEXT("SaveDefaultLayoutPrompt")},
		{TEXT("CopyLayout"), TEXT("CopyLayoutPrompt")},
		{TEXT("RevertLayout"), TEXT("RevertLayoutPrompt")},
		{TEXT("ResetHudLayout"), TEXT("ResetHudLayoutPrompt")},
	};
	for (const FStep& Step : Steps)
	{
		UAcUiConfirmation* Prompt = Shell.Find<UAcUiConfirmation>(Step.Prompt);
		if (!TestNotNull(FString::Printf(TEXT("%s has its confirmation"), Step.Button), Prompt))
		{
			continue;
		}
		const TMap<FString, FString> Before = Snapshot(Root.Path);
		const int32 Generation = WindowManager->GetLayoutGeneration();
		Shell.Click(Step.Button);
		TestTrue(FString::Printf(TEXT("%s asks first"), Step.Button), Prompt->IsPending());
		TestTrue(FString::Printf(TEXT("%s's question is in words"), Step.Button), !Prompt->GetQuestion().IsEmpty() &&
			!Prompt->GetQuestion().ToString().Contains(TEXT("5000001")));
		TestTrue(FString::Printf(TEXT("%s changes nothing while it asks"), Step.Button), SameFiles(Before, Snapshot(Root.Path)));
		TestTrue(FString::Printf(TEXT("%s: Escape answers no first"), Step.Button), Shell.Widget->HandleShellEscape());
		TestTrue(FString::Printf(TEXT("%s: and Settings stays open"), Step.Button),
			!Prompt->IsPending() && Shell.Widget->IsShowingSettings());
		TestTrue(FString::Printf(TEXT("%s: a no changes nothing"), Step.Button), SameFiles(Before, Snapshot(Root.Path)) &&
			WindowManager->GetLayoutGeneration() == Generation);
		Shell.Click(Step.Button);
		TestTrue(FString::Printf(TEXT("%s: confirmed"), Step.Button), Prompt->Confirm());
	}
	// Each answer ran its action through the window manager, on this character's profile.
	FAcLayoutDocument Default;
	TestTrue(TEXT("Save wrote the account default from Bel's layout"),
		ParseFile(LayoutFile(Root.Path, TEXT("default.json")), Default) && Default.Panels.Contains(TEXT("Radar")) &&
		FMath::IsNearlyEqual(Default.Panels.FindChecked(TEXT("Radar")).Anchor.X, 0.6) && Default.Character.IsEmpty());
	FAcLayoutDocument Reset;
	TestTrue(TEXT("Reset (last) left Bel at the game default, named"), ParseFile(CharacterFile(Root.Path, GidB), Reset) &&
		!Reset.bInherits && Reset.Panels.IsEmpty() && Reset.Character == TEXT("Bel"));
	TestEqual(TEXT("and said so"), FAcSettingsWidgetTestAccess::LastLayoutResult(*Shell.Widget).ToString(),
		FString(TEXT("HUD layout reset to the game default for this character.")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSettingsLayoutProfileCopyRevertTest,
	"Mattekar.UI.Settings.LayoutProfile.CopyAndRevertDoWhatTheySay",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSettingsLayoutProfileCopyRevertTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcSettingsLayoutProfileTests;
	FRoot Root;
	WriteText(CharacterFile(Root.Path, GidA), Named(TEXT("Ander"), 0.3));
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	WindowManager->GetLayoutProfiles().SetRoot(Root.Path);
	WindowManager->ActivateLayoutProfile(WritableScope(), GidB);
	WindowManager->GetLayoutProfiles().SetCharacterName(TEXT("Bel"), 0.0);
	ON_SCOPE_EXIT { WindowManager->OnBridgeLost(); };
	FShell Shell(*WindowManager);
	UAcUiConfirmation* Copy = Shell.Find<UAcUiConfirmation>(TEXT("CopyLayoutPrompt"));
	UAcUiConfirmation* Revert = Shell.Find<UAcUiConfirmation>(TEXT("RevertLayoutPrompt"));
	const UButton* RevertButton = Shell.Find<UButton>(TEXT("RevertLayout"));
	if (!TestNotNull(TEXT("Copy is built"), Copy) || !TestNotNull(TEXT("Revert is built"), Revert) ||
		!TestNotNull(TEXT("its button too"), RevertButton))
	{
		return false;
	}
	TestFalse(TEXT("with no layout of its own, Revert is off"), RevertButton->GetIsEnabled());
	Shell.Click(TEXT("RevertLayout"));
	TestFalse(TEXT("and asks nothing"), Revert->IsPending());

	Shell.Click(TEXT("CopyLayout"));
	TestTrue(TEXT("Copy names its source in its question"), Copy->GetQuestion().ToString().Contains(TEXT("Ander")));
	Copy->Confirm();
	FAcLayoutDocument Copied;
	TestTrue(TEXT("Bel now has Ander's layout, under Bel's name"), ParseFile(CharacterFile(Root.Path, GidB), Copied) &&
		Copied.Panels.Contains(TEXT("Radar")) && Copied.Character == TEXT("Bel"));
	TestEqual(TEXT("and it said so by name"), FAcSettingsWidgetTestAccess::LastLayoutResult(*Shell.Widget).ToString(),
		FString(TEXT("This character's layout is copied from Ander.")));
	TestTrue(TEXT("now Revert is on"), RevertButton->GetIsEnabled());
	Shell.Click(TEXT("RevertLayout"));
	Revert->Confirm();
	TestFalse(TEXT("Revert deleted Bel's own layout"), FPaths::FileExists(CharacterFile(Root.Path, GidB)));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSettingsLayoutProfileOutOfWorldTest,
	"Mattekar.UI.Settings.LayoutProfile.OffOutOfWorld",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSettingsLayoutProfileOutOfWorldTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcSettingsLayoutProfileTests;
	FRoot Root;
	WriteText(CharacterFile(Root.Path, GidA), Named(TEXT("Ander"), 0.3));
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	WindowManager->GetLayoutProfiles().SetRoot(Root.Path);
	ON_SCOPE_EXIT { WindowManager->OnBridgeLost(); };
	FShell Shell(*WindowManager);
	const TMap<FString, FString> Before = Snapshot(Root.Path);
	const UTextBlock* Note = Shell.Find<UTextBlock>(TEXT("LayoutProfileNote"));
	TestTrue(TEXT("out of the world the rows say why they are off"), Note != nullptr &&
		Note->GetText().ToString() == TEXT("Enter the world to change this character's layout."));
	const TCHAR* const Buttons[] = {TEXT("EditHudRow"), TEXT("ResetHudLayout"), TEXT("RevertLayout"),
		TEXT("SaveDefaultLayout"), TEXT("CopyLayout")};
	for (const TCHAR* Name : Buttons)
	{
		const UButton* Button = Shell.Find<UButton>(Name);
		TestTrue(FString::Printf(TEXT("%s is off"), Name), Button != nullptr && !Button->GetIsEnabled());
		Shell.Click(Name);
	}
	for (const TCHAR* Prompt : {TEXT("ResetHudLayoutPrompt"), TEXT("RevertLayoutPrompt"), TEXT("SaveDefaultLayoutPrompt"),
		TEXT("CopyLayoutPrompt")})
	{
		const UAcUiConfirmation* Confirmation = Shell.Find<UAcUiConfirmation>(Prompt);
		TestTrue(FString::Printf(TEXT("%s asks nothing out of the world"), Prompt),
			Confirmation != nullptr && !Confirmation->IsPending());
	}
	TestTrue(TEXT("a click says the world refusal"),
		FAcSettingsWidgetTestAccess::LastLayoutResult(*Shell.Widget).ToString().StartsWith(TEXT("Enter the world")));
	TestTrue(TEXT("and nothing is written"), SameFiles(Before, Snapshot(Root.Path)));

	// A question asked in the world is answered no when the world goes.
	WindowManager->ActivateLayoutProfile(WritableScope(), GidB);
	FAcSettingsWidgetTestAccess::RefreshLayoutRows(*Shell.Widget);
	UAcUiConfirmation* Reset = Shell.Find<UAcUiConfirmation>(TEXT("ResetHudLayoutPrompt"));
	Shell.Click(TEXT("ResetHudLayout"));
	TestTrue(TEXT("in the world Reset asks"), Reset != nullptr && Reset->IsPending());
	WindowManager->OnBridgeLost();
	FAcSettingsWidgetTestAccess::RefreshLayoutRows(*Shell.Widget);
	TestTrue(TEXT("leaving the world answers it no"), Reset != nullptr && !Reset->IsPending());
	TestTrue(TEXT("and still nothing is written"), SameFiles(Before, Snapshot(Root.Path)));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSettingsLayoutProfileNewerDefaultTest,
	"Mattekar.UI.Settings.LayoutProfile.SaveOffWhileDefaultNewer",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSettingsLayoutProfileNewerDefaultTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcSettingsLayoutProfileTests;
	FRoot Root;
	const FString Newer = TEXT(R"({"schema":"mattekar.ui.layout","version":2,"panels":{"Radar":{"anchor":[0.5,0.5]}}})");
	WriteText(LayoutFile(Root.Path, TEXT("default.json")), Newer);
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	WindowManager->GetLayoutProfiles().SetRoot(Root.Path);
	WindowManager->ActivateLayoutProfile(WritableScope(), GidB);
	ON_SCOPE_EXIT { WindowManager->OnBridgeLost(); };
	FShell Shell(*WindowManager);
	const UButton* Save = Shell.Find<UButton>(TEXT("SaveDefaultLayout"));
	const UAcUiConfirmation* Prompt = Shell.Find<UAcUiConfirmation>(TEXT("SaveDefaultLayoutPrompt"));
	TestTrue(TEXT("Save as Account Default is off over a newer default"), Save != nullptr && !Save->GetIsEnabled());
	const UTextBlock* Note = Shell.Find<UTextBlock>(TEXT("LayoutProfileNote"));
	TestTrue(TEXT("and the rows say why"), Note != nullptr && Note->GetText().ToString().Contains(TEXT("newer version")));
	Shell.Click(TEXT("SaveDefaultLayout"));
	TestTrue(TEXT("a click asks nothing"), Prompt != nullptr && !Prompt->IsPending());
	TestTrue(TEXT("and says why"),
		FAcSettingsWidgetTestAccess::LastLayoutResult(*Shell.Widget).ToString().Contains(TEXT("newer version")));
	TestEqual(TEXT("the newer default is untouched"), ReadText(LayoutFile(Root.Path, TEXT("default.json"))), Newer);
	const UButton* Reset = Shell.Find<UButton>(TEXT("ResetHudLayout"));
	TestTrue(TEXT("the other actions stay on"), Reset != nullptr && Reset->GetIsEnabled());
	return true;
}

// #2317 (review 23, the user's words: "all of the buttons in settings that have the same tooltip as their button
// text should just not have a tooltp"): on every Settings page, no button's tooltip repeats its label; an off
// layout row still says why on its tooltip.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSettingsNoEchoTooltipsTest,
	"Mattekar.UI.Settings.NoEchoTooltips",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSettingsNoEchoTooltipsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcSettingsLayoutProfileTests;
	FRoot Root;
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	WindowManager->GetLayoutProfiles().SetRoot(Root.Path);
	WindowManager->ActivateLayoutProfile(WritableScope(), GidB);
	ON_SCOPE_EXIT { WindowManager->OnBridgeLost(); };
	FShell Shell(*WindowManager);
	if (!TestNotNull(TEXT("the Settings shell is built"), Shell.Widget))
	{
		return false;
	}
	int32 Labelled = 0;
	// Every page. The preview world has no game instance, so no settings subsystem: Controls builds in its
	// read-only state (#2327), its binding buttons disabled.
	for (const TCHAR* Category : {TEXT("Presentation"), TEXT("Graphics"), TEXT("Controls"), TEXT("Interface"),
		TEXT("Accessibility"), TEXT("Audio"), TEXT("Gameplay")})
	{
		Shell.Widget->ShowSettings(true, Category);
		Shell.Widget->WidgetTree->ForEachWidget([this, Category, &Labelled](UWidget* Widget)
		{
			const UButton* Button = Cast<UButton>(Widget);
			if (Button == nullptr)
			{
				return;
			}
			const UAcUiButton* KitButton = Cast<UAcUiButton>(Button);
			const UTextBlock* Label = KitButton != nullptr ? KitButton->GetLabelText() : Cast<UTextBlock>(Button->GetContent());
			if (Label == nullptr || Label->GetText().IsEmpty())
			{
				return;
			}
			++Labelled;
			const FString Tooltip = UAcTooltipWidget::GetText(Button).ToString();
			TestFalse(FString::Printf(TEXT("%s: %s's tooltip is not its label (\"%s\")"), Category, *Button->GetName(),
				*Tooltip), Tooltip.Equals(Label->GetText().ToString(), ESearchCase::IgnoreCase));
		});
	}
	TestTrue(FString::Printf(TEXT("the pages' labelled buttons were all checked (%d)"), Labelled), Labelled > 30);
	Shell.Widget->ShowSettings(true, TEXT("Controls"));
	TestNotNull(TEXT("Controls without a settings subsystem says bindings cannot be changed"),
		Shell.Find<UTextBlock>(TEXT("BindingScope")));
	TestTrue(TEXT("Escape from the directly entered page, with nothing to close the menu, is still handled"),
		Shell.Widget->HandleShellEscape());
	Shell.Widget->ShowSettings(true, TEXT("Interface"));
	TestTrue(TEXT("Reset HUD Layout, on, has no tooltip"),
		UAcTooltipWidget::GetText(Shell.Find<UButton>(TEXT("ResetHudLayout"))).IsEmpty());
	TestTrue(TEXT("the Interface category has none"),
		UAcTooltipWidget::GetText(Shell.Find<UButton>(TEXT("CategoryInterface"))).IsEmpty());
	TestTrue(TEXT("Revert, off with no layout of its own, says why"),
		UAcTooltipWidget::GetText(Shell.Find<UButton>(TEXT("RevertLayout"))).ToString().Contains(TEXT("already follows")));
	return true;
}

// #2317 (review 23: "its all the way to the far right instead of near where the Copy Layout From button was"):
// a layout row's question takes the asking button's place, from its leading edge, as wide as it needs; Copy's
// character choice stays where it was, held while the question names it. Painted in a 1920 x 1080 window.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSettingsLayoutProfileConfirmAtButtonTest,
	"Mattekar.UI.Settings.LayoutProfile.ConfirmAtTheAskingButton",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSettingsLayoutProfileConfirmAtButtonTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcSettingsLayoutProfileTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted placement checks are skipped"));
		return true;
	}
	AddExpectedMessage(TEXT("is not a valid local player"), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains,
		-1, false);
	FRoot Root;
	WriteText(CharacterFile(Root.Path, GidA), Named(TEXT("Ander"), 0.3));
	WriteText(CharacterFile(Root.Path, GidB), Named(TEXT("Bel"), 0.6));
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	WindowManager->GetLayoutProfiles().SetRoot(Root.Path);
	WindowManager->ActivateLayoutProfile(WritableScope(), GidB);
	ON_SCOPE_EXIT { WindowManager->OnBridgeLost(); };
	FShell Shell(*WindowManager);
	if (!TestNotNull(TEXT("the Settings shell is built"), Shell.Widget))
	{
		return false;
	}
	Shell.Widget->SetAnchorsInViewport(FAnchors(0.0f, 0.0f, 1.0f, 1.0f));
	Shell.Widget->AddToViewport(AcUiZBands::SystemMenu);
	const AcUiPointerTests::FUiPointerTestWindow Window(Shell.Viewport.Layer, FIntPoint(1920, 1080));
	const auto Paint = [&Window]()
	{
		for (int32 Frame = 0; Frame < 3; ++Frame)
		{
			Window.Paint();
		}
	};
	const auto Left = [](const UWidget& Widget) { return Widget.GetCachedGeometry().GetAbsolutePosition().X; };
	const auto Right = [](const UWidget& Widget)
	{
		const FGeometry& Geometry = Widget.GetCachedGeometry();
		return Geometry.GetAbsolutePosition().X + Geometry.GetAbsoluteSize().X;
	};
	struct FRow
	{
		const TCHAR* Button;
		const TCHAR* Prompt;
		const TCHAR* Controls;
	};
	for (const FRow& Row : {FRow{TEXT("RevertLayout"), TEXT("RevertLayoutPrompt"), TEXT("RevertLayoutControls")},
		FRow{TEXT("CopyLayout"), TEXT("CopyLayoutPrompt"), TEXT("CopyLayoutControls")}})
	{
		const UButton* Button = Shell.Find<UButton>(Row.Button);
		UAcUiConfirmation* Prompt = Shell.Find<UAcUiConfirmation>(Row.Prompt);
		const UWidget* Controls = Shell.Find<UWidget>(Row.Controls);
		if (!TestNotNull(FString::Printf(TEXT("%s is built"), Row.Button), Button) || !TestNotNull(TEXT("its prompt"), Prompt) ||
			!TestNotNull(TEXT("its row"), Controls))
		{
			continue;
		}
		// Laid out once, then scrolled to the row (below the fold at 1080), as the player would.
		Paint();
		FString Error;
		const FString Scroll = FString::Printf(TEXT("scroll SystemMenu %s"), Row.Button);
		TestEqual(FString::Printf(TEXT("%s scrolls into view"), Row.Button), AcUiPointerTests::ReadUiPointerTestField(
			AcUiPointerTests::ExecuteUiPointerTestLine(*Shell.Viewport.World, *Scroll, Error), TEXT("result")),
			FString(TEXT("scrolled")));
		Paint();
		const double ButtonLeft = Left(*Button);
		TestTrue(FString::Printf(TEXT("%s is laid out (%.1f wide)"), Row.Button, Right(*Button) - ButtonLeft),
			Right(*Button) - ButtonLeft > 20.0);
		Shell.Click(Row.Button);
		Paint();
		const UAcConfirmationFocusScope* Asked = Prompt->GetFocusScope();
		if (!TestTrue(FString::Printf(TEXT("%s asks"), Row.Button), Prompt->IsPending()) || !TestNotNull(TEXT("its prompt"), Asked))
		{
			continue;
		}
		TestTrue(FString::Printf(TEXT("%s: the question starts at the button's leading edge (%.1f, button %.1f)"), Row.Button,
			Left(*Asked), ButtonLeft), FMath::Abs(Left(*Asked) - ButtonLeft) <= 1.0);
		TestTrue(FString::Printf(TEXT("%s: its answers sit beside the question, short of the row's far end (%.1f < %.1f)"),
			Row.Button, Right(*Prompt->GetCancelButton()), Right(*Controls)),
			Right(*Prompt->GetCancelButton()) < Right(*Controls) - 24.0);
		if (FCString::Strcmp(Row.Button, TEXT("CopyLayout")) == 0)
		{
			const UAcUiDropdown* Source = Shell.Find<UAcUiDropdown>(TEXT("CopyLayoutSource"));
			TestTrue(TEXT("Copy: the character choice stays before the question, held while it asks"), Source != nullptr &&
				Right(*Source) <= Left(*Asked) && !Source->GetIsEnabled());
			Prompt->Dismiss();
			TestTrue(TEXT("Copy: a no frees the choice again"), Source != nullptr && Source->GetIsEnabled());
		}
		else
		{
			Prompt->Dismiss();
		}
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
