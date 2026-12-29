#include "AcPreWorldScreen.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcPreWorldScreenTestFixture.h"
#include "AcBrightnessCalibration.h"
#include "AcKeybindPresetPrompt.h"
#include "AcUiPresentation.h"
#include "AcUiTheme.h"
#include "Components/TextBlock.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "AcUiKitConformance.h"
#include "AcUiSlateTestHost.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiKitButton.h"
#include "Kit/AcUiTabStrip.h"

#include "Framework/Application/SlateApplication.h"
#include "HAL/IConsoleManager.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "Input/HittestGrid.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

// ADR 0046 P3-29: the pre-world's keyboard, pressed through Slate's own routing. The screen is hosted
// in a registered virtual window (FAcUiSlateTestHost) rather than a game viewport, so its controls
// take Slate's keyboard focus as a player's would.

namespace AcPreWorldKeyboardTests
{
	using namespace AcPreWorldScreenTests;

	/** The screen, built for a player but hosted on its own. */
	UAcPreWorldScreen* MakeHostedScreen(FAutomationTestBase& Test, FHudLayoutTestViewport& Viewport)
	{
		UAcPreWorldScreen* Screen = CreateWidget<UAcPreWorldScreen>(Viewport.World, UAcPreWorldScreen::StaticClass());
		if (Test.TestNotNull(TEXT("the pre-world screen is created"), Screen))
		{
			FAcPreWorldScreenTestAccess::Initialize(*Screen);
		}
		return Screen;
	}

	/**
	 * With ac.Ui.PreWorldPreviewDir set, paint the hosted screen as Slate draws it (focus included) and
	 * save the area around Widget as <Name>.png for the review packet.
	 */
	void SaveFocusCloseUp(FAcUiSlateTestHost& Host, const UWidget* Widget, const TCHAR* Name)
	{
		const IConsoleVariable* Dir = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.Ui.PreWorldPreviewDir"));
		const FString PreviewDir = Dir != nullptr ? Dir->GetString() : FString();
		if (PreviewDir.IsEmpty() || Widget == nullptr || !FApp::CanEverRender())
		{
			return;
		}
		const FIntPoint Size(1920, 1080);
		FWidgetRenderer* Renderer = new FWidgetRenderer(true);
		ON_SCOPE_EXIT { BeginCleanup(Renderer); };
		TStrongObjectPtr<UTextureRenderTarget2D> Target(FWidgetRenderer::CreateTargetFor(FVector2D(Size), TF_Bilinear, true));
		FHittestGrid Grid;
		TArray<FColor> Pixels;
		for (int32 Paint = 0; Paint < 2; ++Paint)
		{
			Renderer->DrawWindow(Target.Get(), Grid, Host.Window, 1.0f, FVector2D(Size), 0.0f);
			FlushRenderingCommands();
		}
		FTextureRenderTargetResource* Resource = Target->GameThread_GetRenderTargetResource();
		if (Resource == nullptr || !Resource->ReadPixels(Pixels) || Pixels.Num() != Size.X * Size.Y)
		{
			return;
		}
		const FGeometry& Geometry = Widget->GetCachedGeometry();
		const FVector2D Min = Geometry.GetAbsolutePosition();
		const FVector2D Max = Min + Geometry.GetAbsoluteSize();
		const int32 Margin = 16;
		const FIntRect Crop(FMath::Clamp(FMath::FloorToInt(Min.X) - Margin, 0, Size.X),
			FMath::Clamp(FMath::FloorToInt(Min.Y) - Margin, 0, Size.Y),
			FMath::Clamp(FMath::CeilToInt(Max.X) + Margin, 0, Size.X),
			FMath::Clamp(FMath::CeilToInt(Max.Y) + Margin, 0, Size.Y));
		if (Crop.Width() <= 0 || Crop.Height() <= 0)
		{
			return;
		}
		TArray<FColor> Cropped;
		for (int32 Y = Crop.Min.Y; Y < Crop.Max.Y; ++Y)
		{
			for (int32 X = Crop.Min.X; X < Crop.Max.X; ++X)
			{
				FColor Pixel = Pixels[Y * Size.X + X];
				Pixel.A = 255;
				Cropped.Add(Pixel);
			}
		}
		FImageUtils::SaveImageByExtension(*(PreviewDir / FString(Name) + TEXT(".png")),
			FImageView(Cropped.GetData(), Crop.Width(), Crop.Height()));
	}

	void Press(const FKey& Key, bool bShift = false)
	{
		FModifierKeysState Modifiers(bShift, false, false, false, false, false, false, false, false);
		FAcUiSlateTestHost::PressKey(Key, Modifiers);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPreWorldKeyboardTraversalTest,
	"Mattekar.UI.PreWorld.KeyboardTraversal",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPreWorldKeyboardTraversalTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcPreWorldKeyboardTests;
	if (!FSlateApplication::IsInitialized())
	{
		AddWarning(TEXT("No Slate application: the key checks are skipped"));
		return true;
	}
	const FOldScreens Old;
	ExpectNoPlayerFocus(*this);
	FHudLayoutTestViewport Viewport;
	UAcPreWorldScreen* Screen = MakeHostedScreen(*this, Viewport);
	if (Screen == nullptr)
	{
		return false;
	}
	FAcUiSlateTestHost Host(Screen->TakeWidget(), FVector2D(1920.0, 1080.0));
	ON_SCOPE_EXIT { static_cast<UWidget*>(Screen)->ReleaseSlateResources(true); };
	UAcPreWorldDomain* Domain = FAcUiModelTestAccess::MakePreWorldDomain();
	UAcPreWorldModel& Model = *Domain->GetModel();
	PublishRoster(Model);
	Screen->SetPreWorldDomain(Domain);
	const auto Focused = [Screen]() { return Screen->GetFocusedControlName(); };

	// The roster: Down from the last usable row hands off to the actions, Left and Right move along
	// them, and Up returns to the row focus came from (the deleted Brenna is skipped).
	if (UWidget* FirstRow = Find<UWidget>(*Screen, TEXT("PreWorldRosterRow0")))
	{
		FirstRow->SetKeyboardFocus();
	}
	TestEqual(TEXT("the roster's first row takes focus"), Focused(), FString(TEXT("PreWorldRosterRow0")));
	SaveFocusCloseUp(Host, Find<UWidget>(*Screen, TEXT("PreWorldRosterRow0")), TEXT("focus_roster_row"));
	Press(EKeys::Down);
	TestEqual(TEXT("Down past the usable rows: the first action"), Focused(), FString(TEXT("PreWorldEnter")));
	const UAcUiButton* Enter = Find<UAcUiButton>(*Screen, TEXT("PreWorldEnter"));
	TestTrue(TEXT("the action is a kit button that shows the shell focus edge"),
		Enter != nullptr && Enter->IsShowingShellFocus());
	SaveFocusCloseUp(Host, Find<UWidget>(*Screen, TEXT("PreWorldActions")), TEXT("focus_action"));
	Press(EKeys::Right);
	TestEqual(TEXT("Right: the next action"), Focused(), FString(TEXT("PreWorldCreate")));
	Press(EKeys::Up);
	TestEqual(TEXT("Up: back to the row"), Focused(), FString(TEXT("PreWorldRosterRow0")));

	// The delete confirmation: Tab and Shift+Tab ring its name, Delete (once armed) and Cancel.
	Click(*Screen, TEXT("PreWorldDelete"));
	Host.Prepass();
	TestEqual(TEXT("the confirmation opens on its name"), Focused(), FString(TEXT("PreWorldDeleteName")));
	Press(EKeys::Tab);
	TestEqual(TEXT("Tab skips Delete until the name is typed"), Focused(), FString(TEXT("PreWorldCancelDelete")));
	Press(EKeys::Tab);
	TestEqual(TEXT("and rings back to the name"), Focused(), FString(TEXT("PreWorldDeleteName")));
	Press(EKeys::Tab, true);
	TestEqual(TEXT("Shift+Tab goes back"), Focused(), FString(TEXT("PreWorldCancelDelete")));
	Click(*Screen, TEXT("PreWorldCancelDelete"));

	// The creator opens on its first tab.
	OpenCreation(Model);
	Host.Prepass();
	TestEqual(TEXT("the creator focuses its page"), Focused(), FString(TEXT("PreWorldCreationNav/Tab0")));
	const UAcUiKitButton* FirstTab = Find<UAcUiKitButton>(*Screen, PageButtons[0]);
	TestTrue(TEXT("the page tab is the kit's and shows the shell focus edge"),
		FirstTab != nullptr && FirstTab->IsShowingShellFocus());
	SaveFocusCloseUp(Host, Find<UWidget>(*Screen, TEXT("PreWorldCreationNav")), TEXT("focus_tab"));
	Press(EKeys::Down);
	TestEqual(TEXT("Down: the name"), Focused(), FString(TEXT("CreationName")));
	Press(EKeys::Down);
	TestEqual(TEXT("Down: the first row's previous arrow"), Focused(), FString(TEXT("CreationHeritage/Decrease")));
	Press(EKeys::Right);
	TestEqual(TEXT("Right: its next arrow"), Focused(), FString(TEXT("CreationHeritage/Increase")));
	SaveFocusCloseUp(Host, Find<UWidget>(*Screen, TEXT("PreWorldCreationSteps")), TEXT("focus_stepper_arrow"));
	Press(EKeys::Down);
	TestEqual(TEXT("Down keeps the side"), Focused(), FString(TEXT("CreationGender/Increase")));
	Press(EKeys::Left);
	TestEqual(TEXT("Left: its previous arrow"), Focused(), FString(TEXT("CreationGender/Decrease")));

	// The client's echo rebinds the rows in place: focus stays on the arrow.
	OpenCreation(Model);
	TestEqual(TEXT("focus survives an echo"), Focused(), FString(TEXT("CreationGender/Decrease")));
	// While an operation is pending every arrow is off; focus returns when the echo lands.
	FAcUiModelTestAccess::SetPreWorldOperation(Model, EAcPreWorldOperationStatus::Pending, TEXT("Applying..."));
	OpenCreation(Model);
	FAcUiModelTestAccess::SetPreWorldOperation(Model, EAcPreWorldOperationStatus::Idle, FString());
	OpenCreation(Model);
	TestEqual(TEXT("focus returns after a pending operation"), Focused(), FString(TEXT("CreationGender/Decrease")));

	Press(EKeys::Down);
	// Randomize shows only on Appearance (#8259) and the create action is not usable yet, so Down
	// skips both to Cancel.
	TestEqual(TEXT("Down past the rows: the first usable, shown action"), Focused(), FString(TEXT("CreationCancel")));
	Press(EKeys::Up);
	TestEqual(TEXT("Up from the actions: the last row"), Focused(), FString(TEXT("CreationGender/Decrease")));

	// PageDown moves to the next page and focuses its tab; Left and Right move across the tabs.
	Press(EKeys::PageDown);
	TestEqual(TEXT("PageDown: the next page's tab"), Screen->GetCreationPage(), 1);
	TestEqual(TEXT("which takes focus"), Focused(), FString(TEXT("PreWorldCreationNav/Tab1")));
	TestFalse(TEXT("and the tab it left clears its edge"), FirstTab != nullptr && FirstTab->IsShowingShellFocus());
	Press(EKeys::Left);
	TestTrue(TEXT("Left on a tab: the previous page"), Screen->GetCreationPage() == 0 &&
		Focused() == TEXT("PreWorldCreationNav/Tab0"));
	Press(EKeys::Left);
	TestTrue(TEXT("wrapping to the last"), Screen->GetCreationPage() == 5 &&
		Focused() == TEXT("PreWorldCreationNav/Tab5"));
	Press(EKeys::Right);
	Press(EKeys::Right);

	// A bound: Strength at 10 has only its next arrow; at 100 the focus falls back to its previous one.
	TestEqual(TEXT("the profession page"), Screen->GetCreationPage(), 1);
	{
		// Credits to spend, so only the bounds turn an attribute arrow off (no credits would turn every
		// raise off: the draft refuses what the credits cannot pay for).
		FAcPreWorldCreationStateState Funded = Model.GetCreationState();
		Funded.RemainingAttributeCredits = 100u;
		FAcUiModelTestAccess::SetPreWorldCreation(Model, FAcPreWorldCreationCatalogState(Model.GetCreationCatalog()),
			MoveTemp(Funded));
	}
	Press(EKeys::Down);
	Press(EKeys::Down);
	TestEqual(TEXT("the profession has one option, so Down passes it"), Focused(),
		FString(TEXT("CreationAttribute0/Increase")));
	FAcPreWorldCreationStateState State = Model.GetCreationState();
	State.Echo.attributes[0] = 100u;
	FAcUiModelTestAccess::SetPreWorldCreation(Model, FAcPreWorldCreationCatalogState(Model.GetCreationCatalog()),
		MoveTemp(State));
	TestEqual(TEXT("at a bound focus falls back to the sibling"), Focused(), FString(TEXT("CreationAttribute0/Decrease")));

	// Enter and Space on a focused page tab show its page, as a click does (the kit tab's own keys).
	for (const TPair<FKey, int32>& Chosen : {TPair<FKey, int32>(EKeys::Enter, 3), TPair<FKey, int32>(EKeys::SpaceBar, 4)})
	{
		if (UWidget* Tab = Find<UWidget>(*Screen, PageButtons[Chosen.Value]))
		{
			Tab->SetKeyboardFocus();
		}
		Press(Chosen.Key);
		TestEqual(FString::Printf(TEXT("%s on a focused tab: its page"), *Chosen.Key.ToString()), Screen->GetCreationPage(),
			Chosen.Value);
		const UAcUiTabStrip* Strip = Find<UAcUiTabStrip>(*Screen, TEXT("PreWorldCreationNav"));
		TestTrue(TEXT("and the strip marks it selected"), Strip != nullptr && Strip->GetSelectedIndex() == Chosen.Value);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPreWorldRestoreCreatorFocusTest,
	"Mattekar.UI.PreWorld.RestoreCreatorFocus",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPreWorldRestoreCreatorFocusTest::RunTest(const FString&)
{
	using namespace AcPreWorldKeyboardTests;
	if (!FSlateApplication::IsInitialized())
	{
		AddWarning(TEXT("No Slate application: the focus checks are skipped"));
		return true;
	}
	const FOldScreens Old;
	ExpectNoPlayerFocus(*this);
	FHudLayoutTestViewport Viewport;
	UAcPreWorldScreen* Screen = MakeHostedScreen(*this, Viewport);
	if (!Screen)
	{
		return false;
	}
	UAcPreWorldDomain* Domain = FAcUiModelTestAccess::MakePreWorldDomain();
	OpenCreation(*Domain->GetModel());
	// Returning to Remastered binds the existing draft before attaching the rebuilt screen.
	Screen->SetPreWorldDomain(Domain);
	FAcUiSlateTestHost Host(Screen->TakeWidget(), FVector2D(1920.0, 1080.0));
	ON_SCOPE_EXIT { static_cast<UWidget*>(Screen)->ReleaseSlateResources(true); };
	Host.Prepass();
	FSlateApplication::Get().ClearKeyboardFocus(EFocusCause::Cleared);
	Screen->RestoreFocusAfterModal();
	TestEqual(TEXT("Returning to the creator focuses its current tab"),
		Screen->GetFocusedControlName(), FString(PageButtons[0]));
	Press(EKeys::PageDown);
	TestEqual(TEXT("Keyboard navigation works without clicking"),
		Screen->GetFocusedControlName(), FString(PageButtons[1]));
	FSlateApplication::Get().ClearKeyboardFocus(EFocusCause::Cleared);
	Screen->RestoreFocusAfterModal();
	TestEqual(TEXT("Restoring focus honours the page already selected"),
		Screen->GetFocusedControlName(), FString(PageButtons[1]));
	return true;
}

// #2105: leaving the creator (Cancel, or the client publishing the roster) takes the keyboard from its
// collapsed controls: whichever of them held it (a page tab, a choice arrow, a preview control), the
// roster's row gets it, as on the way into the roster, and so it does when nothing held it. It never
// takes the keyboard from the brightness calibration or a waiting state.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPreWorldLeavingCreationFocusTest,
	"Mattekar.UI.PreWorld.LeavingCreationFocusesRoster",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPreWorldLeavingCreationFocusTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcPreWorldKeyboardTests;
	if (!FSlateApplication::IsInitialized())
	{
		AddWarning(TEXT("No Slate application: the focus checks are skipped"));
		return true;
	}
	const FOldScreens Old;
	ExpectNoPlayerFocus(*this);
	FHudLayoutTestViewport Viewport;
	UAcPreWorldScreen* Screen = MakeHostedScreen(*this, Viewport);
	if (Screen == nullptr)
	{
		return false;
	}
	FAcUiSlateTestHost Host(Screen->TakeWidget(), FVector2D(1920.0, 1080.0));
	ON_SCOPE_EXIT { static_cast<UWidget*>(Screen)->ReleaseSlateResources(true); };
	UAcPreWorldDomain* Domain = FAcUiModelTestAccess::MakePreWorldDomain();
	UAcPreWorldModel& Model = *Domain->GetModel();
	PublishRoster(Model);
	Screen->SetPreWorldDomain(Domain);
	Host.Prepass();
	const auto Focused = [Screen]() { return Screen->GetFocusedControlName(); };
	const FString Row(TEXT("PreWorldRosterRow0"));
	TestEqual(TEXT("the roster focuses its selected row"), Focused(), Row);

	// The creator opens on its first tab; leaving it hands the keyboard back to the row.
	OpenCreation(Model);
	Host.Prepass();
	TestEqual(TEXT("the creator focuses its page tab"), Focused(), FString(TEXT("PreWorldCreationNav/Tab0")));
	PublishRoster(Model);
	Host.Prepass();
	TestEqual(TEXT("left from a page tab: the row"), Focused(), Row);
	const UAcUiKitButton* FirstTab = Find<UAcUiKitButton>(*Screen, PageButtons[0]);
	TestTrue(TEXT("and the hidden tab keeps neither the keyboard nor its edge"),
		FirstTab != nullptr && !FirstTab->HasKeyboardFocus() && !FirstTab->IsShowingShellFocus());
	PublishRoster(Model);
	TestEqual(TEXT("a later roster keeps it there"), Focused(), Row);

	OpenCreation(Model);
	Host.Prepass();
	Press(EKeys::Down);
	Press(EKeys::Down);
	TestEqual(TEXT("a choice arrow holds the keyboard"), Focused(), FString(TEXT("CreationHeritage/Decrease")));
	PublishRoster(Model);
	TestEqual(TEXT("left from a choice arrow: the row"), Focused(), Row);

	OpenCreation(Model);
	Host.Prepass();
	UAcUiButton* PreviewReset = Find<UAcUiButton>(*Screen, TEXT("PreviewReset"));
	if (PreviewReset != nullptr)
	{
		PreviewReset->SetKeyboardFocus();
	}
	TestTrue(TEXT("a preview control holds the keyboard"), PreviewReset != nullptr && PreviewReset->HasKeyboardFocus());
	PublishRoster(Model);
	TestEqual(TEXT("left from a preview control: the row"), Focused(), Row);
	TestFalse(TEXT("which lets it go"), PreviewReset != nullptr && PreviewReset->HasKeyboardFocus());

	OpenCreation(Model);
	Host.Prepass();
	FSlateApplication::Get().ClearKeyboardFocus(EFocusCause::Cleared);
	PublishRoster(Model);
	TestEqual(TEXT("left with nothing focused: the row"), Focused(), Row);

	// The calibration opened over the creator keeps its buttons; closing it gives the row the keyboard.
	OpenCreation(Model);
	Host.Prepass();
	TestTrue(TEXT("the calibration opens over the creator"), Screen->OpenBrightnessCalibration());
	Host.Prepass();
	TestEqual(TEXT("its Continue holds the keyboard"), Focused(), FString(TEXT("PreWorldCalibrationContinue")));
	PublishRoster(Model);
	TestEqual(TEXT("leaving the creator under it leaves Continue focused"), Focused(),
		FString(TEXT("PreWorldCalibrationContinue")));
	TestTrue(TEXT("the calibration is answered"), Screen->AnswerBrightnessCalibration(false));
	Host.Prepass();
	TestEqual(TEXT("then the row"), Focused(), Row);

	// Out of the creator into a waiting state the screen holds the keyboard; the roster's return takes it.
	OpenCreation(Model);
	Host.Prepass();
	FAcUiModelTestAccess::SetPreWorldTransport(Model, false, EAcPreWorldPresentationMode::Disconnected,
		TEXT("Reconnecting to the game..."), true);
	Host.Prepass();
	TestTrue(TEXT("waiting: no hidden control keeps the keyboard"), Focused().IsEmpty() && Screen->HasKeyboardFocus());
	FAcUiModelTestAccess::SetPreWorldTransport(Model, true, EAcPreWorldPresentationMode::CharacterList, FString(), false);
	PublishRoster(Model);
	Host.Prepass();
	TestEqual(TEXT("the roster back: the row"), Focused(), Row);

	// The row it landed on is live: the delete prompt opens from it and takes the keyboard as before.
	Click(*Screen, TEXT("PreWorldDelete"));
	Host.Prepass();
	TestEqual(TEXT("the delete prompt opens on its name"), Focused(), FString(TEXT("PreWorldDeleteName")));
	Click(*Screen, TEXT("PreWorldCancelDelete"));

	// Native creation publishes the new character as selected before it reports success.
	OpenCreation(Model);
	Host.Prepass();
	FAcUiModelTestAccess::SetPreWorldOperation(Model, EAcPreWorldOperationStatus::Pending, TEXT("Creating..."));
	constexpr uint32 CreatedGid = 0x50000077u;
	FAcUiModelTestAccess::SetPreWorldRoster(Model, AC_PREWORLD_MODE_CHARACTER_LIST, CreatedGid, 5u,
		{MakeIdentity(AldricGid, TEXT("Aldric"), 0, false), MakeIdentity(BrennaGid, TEXT("Brenna"), 1, true),
			MakeIdentity(CreatedGid, TEXT("Cerys"), 2, false)}, false);
	FAcUiModelTestAccess::SetPreWorldOperation(Model, EAcPreWorldOperationStatus::Succeeded, TEXT("Character created."));
	Host.Prepass();
	TestEqual(TEXT("creation focuses the new selected row"), Focused(), FString(TEXT("PreWorldRosterRow2")));
	const UAcUiButton* Enter = Find<UAcUiButton>(*Screen, TEXT("PreWorldEnter"));
	TestTrue(TEXT("Enter world works without selecting the new row again"), Enter && Enter->GetIsEnabled());
	return true;
}

// ADR 0046 P3-30: while the screen waits (no game yet, entering the world, the roster unavailable, the
// client lost, the roster still loading) it shows the Codex block alone -- the emblem, and what it is
// waiting for in the block's status line -- with the title and controls hidden. The roster and a stale
// roster show the controls. Focus leaves a hidden control for the screen, and a roster that comes back
// after the client was lost puts it back on the selected row.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPreWorldLoadingStatesShowEmblemTest,
	"Mattekar.UI.PreWorld.LoadingStatesShowEmblem",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPreWorldLoadingStatesShowEmblemTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcPreWorldKeyboardTests;
	if (!FSlateApplication::IsInitialized())
	{
		AddWarning(TEXT("No Slate application: the loading states are skipped"));
		return true;
	}
	ExpectNoPlayerFocus(*this);
	FHudLayoutTestViewport Viewport;
	UAcPreWorldScreen* Screen = MakeHostedScreen(*this, Viewport);
	if (Screen == nullptr)
	{
		return false;
	}
	FAcUiSlateTestHost Host(Screen->TakeWidget(), FVector2D(1920.0, 1080.0));
	ON_SCOPE_EXIT { static_cast<UWidget*>(Screen)->ReleaseSlateResources(true); };
	const auto ExpectWaiting = [this, Screen](const TCHAR* When, const TCHAR* Status)
	{
		TestTrue(FString::Printf(TEXT("%s: the emblem shows"), When), IsShown(*Screen, TEXT("PreWorldEmblemPlate")) &&
			IsShown(*Screen, TEXT("PreWorldRosterBrandColumn")));
		TestTrue(FString::Printf(TEXT("%s: the title and controls are hidden"), When),
			!IsShown(*Screen, TEXT("PreWorldControlsColumn")) && !IsShown(*Screen, TEXT("PreWorldTitle")) &&
			!IsShown(*Screen, TEXT("PreWorldTitleRule")) && !IsShown(*Screen, TEXT("PreWorldStatus")) &&
			!IsShown(*Screen, TEXT("PreWorldCapacity")));
		TestTrue(FString::Printf(TEXT("%s: the block says what it waits for"), When),
			IsShown(*Screen, TEXT("PreWorldBrandStatus")) && !IsShown(*Screen, TEXT("PreWorldRosterBrandSelection")));
		TestEqual(FString::Printf(TEXT("%s: in words"), When), TextOf(*Screen, TEXT("PreWorldBrandStatus")),
			FString(Status));
	};
	const auto ExpectControls = [this, Screen](const TCHAR* When)
	{
		TestTrue(FString::Printf(TEXT("%s: the title and controls show"), When),
			IsShown(*Screen, TEXT("PreWorldControlsColumn")) && IsShown(*Screen, TEXT("PreWorldTitle")) &&
			IsShown(*Screen, TEXT("PreWorldStatus")));
		TestTrue(FString::Printf(TEXT("%s: the block names the selection, not a wait"), When),
			IsShown(*Screen, TEXT("PreWorldEmblemPlate")) && IsShown(*Screen, TEXT("PreWorldRosterBrandSelection")) &&
			!IsShown(*Screen, TEXT("PreWorldBrandStatus")));
	};

	ExpectWaiting(TEXT("no game yet"), TEXT("Waiting for the game..."));
	UAcPreWorldDomain* Domain = FAcUiModelTestAccess::MakePreWorldDomain();
	UAcPreWorldModel& Model = *Domain->GetModel();
	PublishRoster(Model);
	Screen->SetPreWorldDomain(Domain);
	ExpectControls(TEXT("the roster"));
	PublishRoster(Model, AC_PREWORLD_MODE_CHARACTER_LIST, true);
	ExpectControls(TEXT("a stale roster"));
	PublishRoster(Model);
	if (UWidget* FirstRow = Find<UWidget>(*Screen, TEXT("PreWorldRosterRow0")))
	{
		FirstRow->SetKeyboardFocus();
	}
	TestEqual(TEXT("the selected row holds focus"), Screen->GetFocusedControlName(), FString(TEXT("PreWorldRosterRow0")));

	FAcUiModelTestAccess::SetPreWorldTransport(Model, false, EAcPreWorldPresentationMode::Disconnected,
		TEXT("Reconnecting to the game..."), true);
	Host.Prepass();
	ExpectWaiting(TEXT("the client lost"), TEXT("Reconnecting to the game..."));
	TestEqual(TEXT("the roster is kept"), ChildCount(*Screen, TEXT("PreWorldRoster")), 2);
	TestTrue(TEXT("and no hidden control keeps the keyboard"), Screen->GetFocusedControlName().IsEmpty() &&
		Screen->HasKeyboardFocus());
	FAcUiModelTestAccess::SetPreWorldTransport(Model, true, EAcPreWorldPresentationMode::CharacterList, FString(), false);
	ExpectWaiting(TEXT("the roster loading"), TEXT("Loading your characters..."));
	PublishRoster(Model);
	Host.Prepass();
	ExpectControls(TEXT("the roster back"));
	TestEqual(TEXT("focus returns to the selected row"), Screen->GetFocusedControlName(),
		FString(TEXT("PreWorldRosterRow0")));

	FAcUiModelTestAccess::SetPreWorldOperation(Model, EAcPreWorldOperationStatus::Pending, TEXT("Entering the world..."));
	PublishRoster(Model, AC_PREWORLD_MODE_ENTERING);
	ExpectWaiting(TEXT("entering"), TEXT("Entering the world..."));
	FAcUiModelTestAccess::SetPreWorldOperation(Model, EAcPreWorldOperationStatus::Idle, FString());
	FAcUiModelTestAccess::SetPreWorldTransport(Model, true, EAcPreWorldPresentationMode::Unavailable,
		TEXT("Your characters are unavailable right now."), true);
	ExpectWaiting(TEXT("unavailable"), TEXT("Your characters are unavailable right now."));

	// The creator is never a waiting state: its controls show.
	OpenCreation(Model);
	TestTrue(TEXT("the creator shows its controls"), IsShown(*Screen, TEXT("PreWorldControlsColumn")) &&
		IsShown(*Screen, TEXT("PreWorldTitle")) && !IsShown(*Screen, TEXT("PreWorldRosterBrandColumn")));
	return true;
}

// The pre-world's own kit conformance, reported (it is a shell, not a window): no generated names on
// what acts, nothing left on the engine's grey, every glyph control labelled, and no complaint about
// its shell-focusable controls. Engine-class controls it still builds (the name fields, its own
// button subclasses) are logged for a later pass.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPreWorldConformanceTest,
	"Mattekar.UI.Kit.Conformance.PreWorld",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPreWorldConformanceTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcPreWorldKeyboardTests;
	ExpectNoPlayerFocus(*this);
	FHudLayoutTestViewport Viewport;
	UAcPreWorldScreen* Screen = MakeScreen(*this, Viewport);
	if (Screen == nullptr)
	{
		return false;
	}
	ON_SCOPE_EXIT { Screen->RemoveFromParent(); };
	UAcPreWorldDomain* Domain = FAcUiModelTestAccess::MakePreWorldDomain();
	UAcPreWorldModel& Model = *Domain->GetModel();
	PublishRoster(Model);
	Screen->SetPreWorldDomain(Domain);
	const auto Report = [this, Screen](const TCHAR* When)
	{
		TArray<AcUiKitConformance::FFinding> Findings;
		AcUiKitConformance::Check(*Screen, Findings);
		for (const AcUiKitConformance::FFinding& Finding : Findings)
		{
			if (Finding.Rule == FName(TEXT("engine_class")))
			{
				// The page tabs are the kit's strip now (#2073), and the brightness calibration's slider the kit's
				// (#2397): neither may fall back to an engine class.
				if (Finding.Widget.StartsWith(TEXT("PreWorldCreationNav")) ||
					Finding.Widget.EndsWith(TEXT("CalibrationSlider")))
				{
					AddError(FString::Printf(TEXT("%s: %s is an engine class"), When, *Finding.Widget));
					continue;
				}
				AddInfo(FString::Printf(TEXT("%s: %s still builds an engine class"), When, *Finding.Widget));
				continue;
			}
			AddError(FString::Printf(TEXT("%s: %s: %s"), When, *Finding.Widget, *Finding.Rule.ToString()));
		}
	};
	Report(TEXT("roster"));
	Click(*Screen, TEXT("PreWorldDelete"));
	Report(TEXT("delete confirmation"));
	Click(*Screen, TEXT("PreWorldCancelDelete"));
	OpenCreation(Model);
	for (int32 Page = 0; Page < static_cast<int32>(UE_ARRAY_COUNT(PageButtons)); ++Page)
	{
		Click(*Screen, PageButtons[Page]);
		Report(PageButtons[Page]);
	}
	PublishRoster(Model);
	Screen->OpenBrightnessCalibration();
	Report(TEXT("brightness calibration"));
	Screen->AnswerBrightnessCalibration(false);
	Screen->OpenKeybindPreset();
	Report(TEXT("keybind prompt"));
	return true;
}

// #1961 part 2: the first-run brightness calibration at character select. The editor never opens it by
// itself; opened, it covers the frame with six symbols, Continue holds the keyboard, Left and Right step
// the brightness by 0.05 (every symbol brightening), Up and Down move between Continue and Skip and never
// reach the roster, Enter presses the focused button, and Escape is Skip. Without a game instance nothing
// is saved (the test never reaches the player's settings).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPreWorldBrightnessCalibrationTest,
	"Mattekar.UI.PreWorld.BrightnessCalibration",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPreWorldBrightnessCalibrationTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcPreWorldKeyboardTests;
	if (!FSlateApplication::IsInitialized())
	{
		AddWarning(TEXT("No Slate application: the calibration's keys are skipped"));
		return true;
	}
	ExpectNoPlayerFocus(*this);
	FHudLayoutTestViewport Viewport;
	UAcPreWorldScreen* Screen = MakeHostedScreen(*this, Viewport);
	if (!Screen)
	{
		return false;
	}
	FAcUiSlateTestHost Host(Screen->TakeWidget(), FVector2D(1920.0, 1080.0));
	ON_SCOPE_EXIT { static_cast<UWidget*>(Screen)->ReleaseSlateResources(true); };
	UAcPreWorldDomain* Domain = FAcUiModelTestAccess::MakePreWorldDomain();
	UAcPreWorldModel& Model = *Domain->GetModel();
	PublishRoster(Model);
	Screen->SetPreWorldDomain(Domain);
	Host.Prepass();
	const auto Focused = [Screen]() { return Screen->GetFocusedControlName(); };
	const auto Levels = [Screen]()
	{
		TArray<float> Result;
		FString Text = Screen->DescribeBrightnessCalibration();
		FString Values;
		if (Text.Split(TEXT("levels="), nullptr, &Values))
		{
			TArray<FString> Parts;
			Values.ParseIntoArray(Parts, TEXT(","));
			for (const FString& Part : Parts)
			{
				Result.Add(FCString::Atof(*Part));
			}
		}
		return Result;
	};

	TestFalse(TEXT("the editor does not open it by itself"), Screen->IsBrightnessCalibrationOpen());
	if (UWidget* FirstRow = Find<UWidget>(*Screen, TEXT("PreWorldRosterRow0")))
	{
		FirstRow->SetKeyboardFocus();
	}
	TestTrue(TEXT("it opens for tooling"), Screen->OpenBrightnessCalibration());
	Host.Prepass();
	TestTrue(TEXT("over the frame"), IsShown(*Screen, TEXT("PreWorldCalibration")) && !IsShown(*Screen, TEXT("PreWorldFrame")));
	for (int32 Index = 0; Index < AcBrightnessCalibration::SymbolCount; ++Index)
	{
		TestNotNull(FString::Printf(TEXT("symbol %d"), Index),
			Find<UWidget>(*Screen, *FString::Printf(TEXT("PreWorldCalibrationSymbol%d"), Index)));
	}
	TestEqual(TEXT("Continue holds the keyboard"), Focused(), FString(TEXT("PreWorldCalibrationContinue")));
	const UAcUiButton* Continue = Find<UAcUiButton>(*Screen, TEXT("PreWorldCalibrationContinue"));
	TestTrue(TEXT("and shows the shell focus edge"), Continue && Continue->IsShowingShellFocus());
	SaveFocusCloseUp(Host, Find<UWidget>(*Screen, TEXT("PreWorldCalibrationPlate")), TEXT("focus_calibration"));

	const TArray<float> Start = Levels();
	TestEqual(TEXT("six levels"), Start.Num(), AcBrightnessCalibration::SymbolCount);
	Press(EKeys::Right);
	Press(EKeys::Right);
	const TArray<float> Brighter = Levels();
	TestTrue(TEXT("Right twice: +0.10"), Screen->DescribeBrightnessCalibration().Contains(TEXT("ev=0.10")));
	for (int32 Index = 0; Index < Start.Num() && Index < Brighter.Num(); ++Index)
	{
		TestTrue(FString::Printf(TEXT("symbol %d is brighter"), Index), Brighter[Index] > Start[Index]);
	}
	Press(EKeys::Left);
	TestTrue(TEXT("Left: back a step"), Screen->DescribeBrightnessCalibration().Contains(TEXT("ev=0.05")));
	TestEqual(TEXT("the arrows keep focus on Continue"), Focused(), FString(TEXT("PreWorldCalibrationContinue")));
	Press(EKeys::Down);
	TestEqual(TEXT("Down: Skip"), Focused(), FString(TEXT("PreWorldCalibrationSkip")));
	Press(EKeys::Down);
	TestEqual(TEXT("Down again: Continue, never the roster"), Focused(), FString(TEXT("PreWorldCalibrationContinue")));
	Press(EKeys::Up);
	TestEqual(TEXT("Up: Skip"), Focused(), FString(TEXT("PreWorldCalibrationSkip")));
	Press(EKeys::Up);
	Press(EKeys::Enter);
	TestFalse(TEXT("Enter on Continue closes it"), Screen->IsBrightnessCalibrationOpen());
	TestTrue(TEXT("as Continue"), Screen->DescribeBrightnessCalibration().Contains(TEXT("answer=continue")));
	TestTrue(TEXT("the frame is back"), IsShown(*Screen, TEXT("PreWorldFrame")) && !IsShown(*Screen, TEXT("PreWorldCalibration")));
	Host.Prepass();
	TestEqual(TEXT("focus returns to the roster"), Focused(), FString(TEXT("PreWorldRosterRow0")));

	TestTrue(TEXT("it reopens for tooling"), Screen->OpenBrightnessCalibration());
	Host.Prepass();
	Press(EKeys::Escape);
	TestFalse(TEXT("Escape closes it"), Screen->IsBrightnessCalibrationOpen());
	TestTrue(TEXT("as Skip"), Screen->DescribeBrightnessCalibration().Contains(TEXT("answer=skip")));
	return true;
}

// #3699: the first-run keybind prompt at character select, after the calibration. The editor never opens it by
// itself; opened, it covers the frame with Modern and Classic, each with its line, Modern holds the keyboard, the
// arrows move between them and never reach the roster, Keep is not offered for bindings that are a preset's, Enter
// presses the focused button, and Escape is the default answer. Without a game instance nothing is saved (the test
// never reaches the player's settings).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPreWorldKeybindPresetTest,
	"Mattekar.UI.PreWorld.KeybindPreset",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPreWorldKeybindPresetTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcPreWorldKeyboardTests;
	if (!FSlateApplication::IsInitialized())
	{
		AddWarning(TEXT("No Slate application: the keybind prompt's keys are skipped"));
		return true;
	}
	ExpectNoPlayerFocus(*this);
	FHudLayoutTestViewport Viewport;
	UAcPreWorldScreen* Screen = MakeHostedScreen(*this, Viewport);
	if (!Screen)
	{
		return false;
	}
	FAcUiSlateTestHost Host(Screen->TakeWidget(), FVector2D(1920.0, 1080.0));
	ON_SCOPE_EXIT { static_cast<UWidget*>(Screen)->ReleaseSlateResources(true); };
	UAcPreWorldDomain* Domain = FAcUiModelTestAccess::MakePreWorldDomain();
	UAcPreWorldModel& Model = *Domain->GetModel();
	PublishRoster(Model);
	Screen->SetPreWorldDomain(Domain);
	Host.Prepass();
	const auto Focused = [Screen]() { return Screen->GetFocusedControlName(); };
	// #3700: the keymaps it may offer to import come from a folder of the test's own, empty until the last part.
	const FString KeymapDirectory = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Automation"), TEXT("KeybindPrompt"),
		FGuid::NewGuid().ToString());
	IConsoleVariable* KeymapDirectoryVar = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.Keybinds.KeymapDirectory"));
	const FString PreviousKeymapDirectory = KeymapDirectoryVar ? KeymapDirectoryVar->GetString() : FString();
	if (KeymapDirectoryVar)
	{
		KeymapDirectoryVar->Set(*KeymapDirectory);
	}
	ON_SCOPE_EXIT
	{
		if (KeymapDirectoryVar)
		{
			KeymapDirectoryVar->Set(*PreviousKeymapDirectory);
		}
		IFileManager::Get().DeleteDirectory(*KeymapDirectory, false, true);
	};

	TestFalse(TEXT("the editor does not open it by itself"), Screen->IsKeybindPresetOpen());
	if (UWidget* FirstRow = Find<UWidget>(*Screen, TEXT("PreWorldRosterRow0")))
	{
		FirstRow->SetKeyboardFocus();
	}
	Screen->OpenBrightnessCalibration();
	TestFalse(TEXT("not over the open calibration"), Screen->OpenKeybindPreset());
	Screen->AnswerBrightnessCalibration(false);
	TestTrue(TEXT("it opens for tooling"), Screen->OpenKeybindPreset());
	Host.Prepass();
	TestTrue(TEXT("over the frame"), IsShown(*Screen, TEXT("PreWorldKeybinds")) && !IsShown(*Screen, TEXT("PreWorldFrame")));
	TestTrue(TEXT("each choice says what it is"), IsShown(*Screen, TEXT("PreWorldKeybindsModernLine")) &&
		IsShown(*Screen, TEXT("PreWorldKeybindsClassicLine")));
	TestTrue(TEXT("Modern is the recommended one"), IsShown(*Screen, TEXT("PreWorldKeybindsModernRecommended")) &&
		!Find<UWidget>(*Screen, TEXT("PreWorldKeybindsClassicRecommended")));
	TestFalse(TEXT("Keep is not offered for a preset's bindings"), IsShown(*Screen, TEXT("PreWorldKeybindsKeepRow")));
	TestFalse(TEXT("nor Import without a keymap"), IsShown(*Screen, TEXT("PreWorldKeybindsImportRow")));
	TestFalse(TEXT("nor taken"), Screen->AnswerKeybindPreset(AcKeybindPresetPrompt::EAnswer::Keep));
	TestEqual(TEXT("Modern holds the keyboard"), Focused(), FString(TEXT("PreWorldKeybindsModern")));
	const UAcUiButton* Modern = Find<UAcUiButton>(*Screen, TEXT("PreWorldKeybindsModern"));
	TestTrue(TEXT("and shows the shell focus edge"), Modern && Modern->IsShowingShellFocus());
	SaveFocusCloseUp(Host, Find<UWidget>(*Screen, TEXT("PreWorldKeybindsPlate")), TEXT("focus_keybinds"));

	Press(EKeys::Down);
	TestEqual(TEXT("Down: Classic"), Focused(), FString(TEXT("PreWorldKeybindsClassic")));
	Press(EKeys::Down);
	TestEqual(TEXT("Down again: Modern, never the roster"), Focused(), FString(TEXT("PreWorldKeybindsModern")));
	Press(EKeys::Up);
	TestEqual(TEXT("Up: Classic"), Focused(), FString(TEXT("PreWorldKeybindsClassic")));
	Press(EKeys::Enter);
	TestFalse(TEXT("Enter on Classic closes it"), Screen->IsKeybindPresetOpen());
	TestTrue(TEXT("as Classic"), Screen->DescribeKeybindPreset().Contains(TEXT("answer=classic")));
	TestTrue(TEXT("the frame is back"), IsShown(*Screen, TEXT("PreWorldFrame")) && !IsShown(*Screen, TEXT("PreWorldKeybinds")));
	Host.Prepass();
	TestEqual(TEXT("focus returns to the roster"), Focused(), FString(TEXT("PreWorldRosterRow0")));

	TestTrue(TEXT("it reopens for tooling"), Screen->OpenKeybindPreset());
	Host.Prepass();
	Press(EKeys::Escape);
	TestFalse(TEXT("Escape closes it"), Screen->IsKeybindPresetOpen());
	TestTrue(TEXT("as Modern, the default"), Screen->DescribeKeybindPreset().Contains(TEXT("answer=modern")));

	// #3700: with a retail keymap in the folder, Import is offered after Classic and names the file.
	FFileHelper::SaveStringToFile(FString(TEXT("\"User Defined Keymap\" [ 1 ]\nDevices [ Keyboard [ GUID_SysKeyboard ] ]\n")
		TEXT("MetaKeys [ 1 [ 0 DIK_LSHIFT ] ]\nBindings [ MovementCommands [ MovementJump [ \"\" [ 0 DIK_SPACE ] ] ] ]\n")),
		*FPaths::Combine(KeymapDirectory, TEXT("acclient.keymap")));
	TestTrue(TEXT("it reopens with a keymap to import"), Screen->OpenKeybindPreset());
	Host.Prepass();
	TestTrue(TEXT("Import is offered"), IsShown(*Screen, TEXT("PreWorldKeybindsImportRow")) &&
		Screen->DescribeKeybindPreset().Contains(TEXT("import=1")));
	const UTextBlock* ImportLine = Find<UTextBlock>(*Screen, TEXT("PreWorldKeybindsImportLine"));
	TestTrue(TEXT("naming the keymap"), ImportLine && ImportLine->GetText().ToString().Contains(TEXT("acclient.keymap")));
	Press(EKeys::Down);
	Press(EKeys::Down);
	TestEqual(TEXT("Down twice: Import"), Focused(), FString(TEXT("PreWorldKeybindsImport")));
	Press(EKeys::Enter);
	TestTrue(TEXT("Enter imports"), !Screen->IsKeybindPresetOpen() &&
		Screen->DescribeKeybindPreset().Contains(TEXT("answer=import")));
	return true;
}

// #7636: the first-run theme picker at character select, after the keybind prompt. The editor never opens it by
// itself; opened, it covers the frame with a card per theme and the live preview, the theme it opened on holds the
// keyboard, the arrows move between the cards and buttons and a card takes its theme as it takes the focus (the
// whole screen shows it through the session override), Escape is Skip, which puts the theme it opened on back, and
// Use this theme keeps the picked one. Without a game instance nothing is saved (the test never reaches the player's
// settings), so the override ends with each answer.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPreWorldThemePickerTest,
	"Mattekar.UI.PreWorld.ThemePicker",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPreWorldThemePickerTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcPreWorldScreenTests;
	using namespace AcPreWorldKeyboardTests;
	if (!FSlateApplication::IsInitialized())
	{
		AddWarning(TEXT("No Slate application: the theme picker's keys are skipped"));
		return true;
	}
	ExpectNoPlayerFocus(*this);
	IConsoleVariable* Forced = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.Ui.Style"));
	const int32 ForcedBefore = Forced ? Forced->GetInt() : -1;
	if (Forced)
	{
		Forced->Set(-1, ECVF_SetByConsole);
	}
	ON_SCOPE_EXIT
	{
		AcUiPresentation::SetUiStyleOverride(TOptional<EAcUiStyle>());
		if (Forced)
		{
			Forced->Set(ForcedBefore, ECVF_SetByConsole);
		}
	};
	FHudLayoutTestViewport Viewport;
	UAcPreWorldScreen* Screen = MakeHostedScreen(*this, Viewport);
	if (!Screen)
	{
		return false;
	}
	FAcUiSlateTestHost Host(Screen->TakeWidget(), FVector2D(1920.0, 1080.0));
	ON_SCOPE_EXIT { static_cast<UWidget*>(Screen)->ReleaseSlateResources(true); };
	UAcPreWorldDomain* Domain = FAcUiModelTestAccess::MakePreWorldDomain();
	UAcPreWorldModel& Model = *Domain->GetModel();
	PublishRoster(Model);
	Screen->SetPreWorldDomain(Domain);
	Host.Prepass();
	const auto Focused = [Screen]() { return Screen->GetFocusedControlName(); };
	const EAcUiStyle Saved = AcUiTheme::GetStyle();

	TestFalse(TEXT("the editor does not open it by itself"), Screen->IsThemePickerOpen());
	Screen->OpenKeybindPreset();
	TestFalse(TEXT("not over the open keybind prompt"), Screen->OpenThemePicker());
	Screen->AnswerKeybindPreset(AcKeybindPresetPrompt::EAnswer::Modern);
	if (UWidget* FirstRow = Find<UWidget>(*Screen, TEXT("PreWorldRosterRow0")))
	{
		FirstRow->SetKeyboardFocus();
	}
	TestTrue(TEXT("it opens for tooling"), Screen->OpenThemePicker());
	Host.Prepass();
	TestTrue(TEXT("over the frame"), IsShown(*Screen, TEXT("PreWorldTheme")) && !IsShown(*Screen, TEXT("PreWorldFrame")));
	// #8689: gvbz's ACUI is offered on every channel, its card after Classic's.
	TestTrue(TEXT("a card for each theme, each saying what it is"), IsShown(*Screen, TEXT("PreWorldThemeCard0Line")) &&
		IsShown(*Screen, TEXT("PreWorldThemeCard1Line")) && IsShown(*Screen, TEXT("PreWorldThemeCard2Line")));
	TestTrue(TEXT("beside the preview's windows and vitals"), IsShown(*Screen, TEXT("PreWorldThemeCharacterWindow")) &&
		IsShown(*Screen, TEXT("PreWorldThemeMagicWindow")) && IsShown(*Screen, TEXT("PreWorldThemeVital0Bar")));
	const FString SavedCard = Saved == EAcUiStyle::Classic ? TEXT("PreWorldThemeCard1")
		: Saved == EAcUiStyle::Acui ? TEXT("PreWorldThemeCard2") : TEXT("PreWorldThemeCard0");
	TestEqual(TEXT("the theme in effect holds the keyboard"), Focused(), SavedCard);

	// From Mattekar's card, Down is Classic's: the screen shows it at once, and nothing is saved.
	Screen->SelectThemePickerStyle(EAcUiStyle::Mattekar);
	if (UWidget* Card = Find<UWidget>(*Screen, TEXT("PreWorldThemeCard0")))
	{
		Card->SetKeyboardFocus();
	}
	Press(EKeys::Down);
	TestEqual(TEXT("Down: Classic"), Focused(), FString(TEXT("PreWorldThemeCard1")));
	TestEqual(TEXT("which the screen shows"), AcUiTheme::GetStyle(), EAcUiStyle::Classic);
	TestTrue(TEXT("through the session override"), AcUiPresentation::GetUiStyleOverride().IsSet());
	const UAcUiButton* Classic = Find<UAcUiButton>(*Screen, TEXT("PreWorldThemeCard1"));
	TestTrue(TEXT("its card shows as chosen"), Classic && Classic->GetRole() == EAcUiButtonRole::Primary);
	Press(EKeys::Down);
	TestEqual(TEXT("Down from Classic: ACUI"), Focused(), FString(TEXT("PreWorldThemeCard2")));
	TestEqual(TEXT("which the screen shows"), AcUiTheme::GetStyle(), EAcUiStyle::Acui);
	Press(EKeys::Down);
	TestEqual(TEXT("past ACUI: Use this theme"), Focused(), FString(TEXT("PreWorldThemeUse")));
	TestEqual(TEXT("leaving ACUI shown"), AcUiTheme::GetStyle(), EAcUiStyle::Acui);
	Press(EKeys::Escape);
	TestFalse(TEXT("Escape closes it"), Screen->IsThemePickerOpen());
	TestTrue(TEXT("as Skip"), Screen->DescribeThemePicker().Contains(TEXT("answer=decline")));
	TestEqual(TEXT("putting the theme it opened on back"), AcUiTheme::GetStyle(), Saved);
	TestTrue(TEXT("the frame is back"), IsShown(*Screen, TEXT("PreWorldFrame")) && !IsShown(*Screen, TEXT("PreWorldTheme")));

	TestTrue(TEXT("it reopens for tooling"), Screen->OpenThemePicker());
	Host.Prepass();
	TestTrue(TEXT("a pick for tooling"), Screen->SelectThemePickerStyle(EAcUiStyle::Classic));
	if (UWidget* Use = Find<UWidget>(*Screen, TEXT("PreWorldThemeUse")))
	{
		Use->SetKeyboardFocus();
	}
	Press(EKeys::Enter);
	TestFalse(TEXT("Enter on Use this theme closes it"), Screen->IsThemePickerOpen());
	TestTrue(TEXT("with the picked theme"), Screen->DescribeThemePicker().Contains(TEXT("selected=classic answer=use")));
	TestFalse(TEXT("unsaved without a game instance, so the preview ends"), AcUiPresentation::GetUiStyleOverride().IsSet());
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
