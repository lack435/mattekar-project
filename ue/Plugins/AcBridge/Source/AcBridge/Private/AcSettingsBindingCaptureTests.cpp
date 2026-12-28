#include "AcSettingsWidget.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcBridgeInputPreprocessor.h"
#include "AcGamepad.h"
#include "AcGamepadTestSwitch.h"
#include "AcInputActionCatalog.h"
#include "AcSettingsBindingButton.h"
#include "AcSettingsModel.h"
#include "AcUiSlateTestHost.h"
#include "AcUiPointerTestWindow.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiButtonPrompt.h"
#include "MattekarSettingsSubsystem.h"

#include "Blueprint/WidgetTree.h"
#include "Engine/GameInstance.h"
#include "Framework/Application/SlateApplication.h"
#include "InputCoreTypes.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

#include "AcHudLayoutTestViewport.h"
#include "AcSettingsWidgetTestAccess.h"

// #2637: Settings > Controls' binding capture takes every key, Delete and Backspace too (retail's spell-selection
// keys are Delete, Page Down and End, #2590 PR6), so clearing is an explicit control: the capture prompt's Clear, or
// Delete or Backspace on a binding button that holds the keyboard outside a capture. Escape still cancels.

namespace AcSettingsBindingCaptureTests
{
	const FName SelectPrevious(TEXT("spell.select_previous"));
	const FName SelectNext(TEXT("spell.select_next"));
	const FName SlotKey(TEXT("spell_bar.1.1"));

	/** The System Menu on Controls, its settings model holding the default bindings and a writable binding scope. */
	struct FShell
	{
		FHudLayoutTestViewport Viewport;
		UAcSettingsWidget* Widget = nullptr;
		UMattekarSettingsSubsystem* Settings = nullptr;
		UAcSettingsModel* Model = nullptr;

		explicit FShell(FAutomationTestBase& Test)
		{
			Test.AddExpectedMessage(TEXT("is not a valid local player"), ELogVerbosity::Error,
				EAutomationExpectedMessageFlags::Contains, -1, false);
			Widget = CreateWidget<UAcSettingsWidget>(Viewport.World, UAcSettingsWidget::StaticClass());
			if (Widget == nullptr)
			{
				return;
			}
			FAcSettingsWidgetTestAccess::Initialize(*Widget);
			UGameInstance* GameInstance = NewObject<UGameInstance>();
			Settings = NewObject<UMattekarSettingsSubsystem>(GameInstance);
			Model = NewObject<UAcSettingsModel>(Settings);
			Model->SetCommitted(FMattekarLocalSettingsValues{});
			FAcInputBindingSet Defaults;
			Defaults.ResetToDefaults();
			Model->SetBindingsCommitted(Defaults);
			FAcSettingsWidgetTestAccess::SetSubsystemModel(*Settings, Model);
			FAcSettingsWidgetTestAccess::SetBindingsWritable(*Settings);
			Widget->SetSettingsSubsystem(Settings);
			Widget->ShowSettings(false, TEXT("Controls"));
		}

		~FShell()
		{
			if (Widget != nullptr)
			{
				FAcSettingsWidgetTestAccess::SetSubsystemModel(*Settings, nullptr);
				Widget->SetSettingsSubsystem(nullptr);
			}
		}

		/** The draft chord of Action's keyboard and mouse primary binding ("<none>" when unbound). */
		FString Draft(FName Action) const
		{
			const FAcInputChord* Chord = Model->GetDraftBindings().Find(
				Action, EAcInputBindingDevice::KeyboardMouse, EAcInputBindingSlot::Primary);
			return Chord != nullptr && Chord->IsValid() ? Chord->ToDisplayString() : FString(TEXT("<none>"));
		}

		/** Capture Action's keyboard and mouse primary binding from Key, as the shell's preview sees it. */
		void Capture(FName Action, const FKey& Key) const
		{
			Widget->BeginBindingCapture(Action, EAcInputBindingDevice::KeyboardMouse, EAcInputBindingSlot::Primary);
			FAcSettingsWidgetTestAccess::PreviewKey(*Widget, Key);
		}

		UAcUiButton* Button(const TCHAR* Name) const
		{
			return Cast<UAcUiButton>(Widget->WidgetTree->FindWidget(Name));
		}

		/** How many binding buttons of Device the shown page has. */
		int32 CountBindings(EAcInputBindingDevice Device) const
		{
			int32 Count = 0;
			UWidgetTree::ForWidgetAndChildren(FAcSettingsWidgetTestAccess::Rows(*Widget), [&Count, Device](UWidget* Child)
			{
				const UAcSettingsBindingButton* const Button = Cast<UAcSettingsBindingButton>(Child);
				Count += Button && Button->GetDevice() == Device ? 1 : 0;
			});
			return Count;
		}

		/** Action's primary binding button on the page, the keyboard and mouse's unless told. */
		UAcSettingsBindingButton* Binding(FName Action, EAcInputBindingDevice Device = EAcInputBindingDevice::KeyboardMouse) const
		{
			UAcSettingsBindingButton* Found = nullptr;
			Widget->WidgetTree->ForEachWidget([&Found, Action, Device](UWidget* Child)
			{
				UAcSettingsBindingButton* Candidate = Cast<UAcSettingsBindingButton>(Child);
				if (Candidate != nullptr && Candidate->GetActionId() == Action &&
					Candidate->GetDevice() == Device &&
					Candidate->GetBindingSlot() == EAcInputBindingSlot::Primary)
				{
					Found = Candidate;
				}
			});
			return Found;
		}
	};

	/** How a binding of Key alone reads (as Draft reports it). */
	FString Display(const FKey& Key)
	{
		FAcInputChord Chord;
		Chord.Key = Key;
		return Chord.ToDisplayString();
	}

	/** A key no default binding uses, so a capture of it lands without a conflict. */
	FKey UnusedKey(const UAcSettingsModel& Model)
	{
		for (const FKey& Key : {EKeys::F7, EKeys::F8, EKeys::F9, EKeys::F10, EKeys::NumPadSeven, EKeys::NumPadNine})
		{
			const bool bUsed = Model.GetDraftBindings().Entries.ContainsByPredicate(
				[&Key](const FAcInputBindingEntry& Entry) { return Entry.Chord.IsValid() && Entry.Chord.Key == Key; });
			if (!bUsed)
			{
				return Key;
			}
		}
		return FKey();
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSettingsBindingCaptureDeleteTest,
	"Mattekar.UI.Settings.Bindings.CaptureTakesDeleteAndClearClears",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

/**
 * Select Previous Spell rebound, then captured back to Delete; Backspace binds too; Escape cancels and changes
 * nothing; the prompt's Clear clears; a key already in use still asks to Replace (Clear hidden there).
 */
bool FAcSettingsBindingCaptureDeleteTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcSettingsBindingCaptureTests;
	FShell Shell(*this);
	if (!TestNotNull(TEXT("the Settings shell is built"), Shell.Widget))
	{
		return false;
	}
	TestEqual(TEXT("Select Previous Spell starts on Delete"), Shell.Draft(SelectPrevious), Display(EKeys::Delete));
	const FKey Other = UnusedKey(*Shell.Model);
	if (!TestTrue(TEXT("a key no default uses"), Other.IsValid()))
	{
		return false;
	}

	// Rebound away from Delete, then captured back to it: Delete is a key like any other.
	Shell.Capture(SelectPrevious, Other);
	TestEqual(TEXT("rebound to another key"), Shell.Draft(SelectPrevious), Display(Other));
	Shell.Capture(SelectPrevious, EKeys::Delete);
	TestEqual(TEXT("Delete captured binds Delete"), Shell.Draft(SelectPrevious), Display(EKeys::Delete));
	TestFalse(TEXT("the capture ended"), FAcSettingsWidgetTestAccess::IsCapturingBinding(*Shell.Widget));
	Shell.Capture(SlotKey, EKeys::BackSpace);
	TestEqual(TEXT("Backspace captured binds Backspace"), Shell.Draft(SlotKey),
		Display(EKeys::BackSpace));

	// Escape cancels: the binding is unchanged and the capture is over.
	Shell.Capture(SelectPrevious, EKeys::Escape);
	TestFalse(TEXT("Escape ends the capture"), FAcSettingsWidgetTestAccess::IsCapturingBinding(*Shell.Widget));
	TestEqual(TEXT("Escape changes nothing"), Shell.Draft(SelectPrevious), Display(EKeys::Delete));

	// The prompt's Clear: shown while a capture waits, it clears the binding being captured.
	Shell.Widget->BeginBindingCapture(SelectPrevious, EAcInputBindingDevice::KeyboardMouse,
		EAcInputBindingSlot::Primary);
	UAcUiButton* Clear = Shell.Button(TEXT("ClearBinding"));
	if (!TestNotNull(TEXT("the capture prompt has Clear"), Clear))
	{
		return false;
	}
	TestTrue(TEXT("Clear shows while the capture waits"), Clear->GetVisibility() == ESlateVisibility::Visible);
	// The prompt is the page's footer, not a row: it shows however far down the captured row is.
	UWidget* Prompt = Shell.Widget->WidgetTree->FindWidget(TEXT("BindingConflictPanel"));
	UWidget* Rows = FAcSettingsWidgetTestAccess::Rows(*Shell.Widget);
	TestTrue(TEXT("the prompt sits outside the scrolled rows"), Prompt != nullptr && Rows != nullptr &&
		!Prompt->IsChildOf(Rows));
	Clear->OnClicked.Broadcast();
	TestEqual(TEXT("Clear clears the binding"), Shell.Draft(SelectPrevious), FString(TEXT("<none>")));
	TestFalse(TEXT("and ends the capture"), FAcSettingsWidgetTestAccess::IsCapturingBinding(*Shell.Widget));
	TestTrue(TEXT("the draft is dirty until Apply"), Shell.Model->IsDirty() ||
		!Shell.Model->GetDraftBindings().Equals(Shell.Model->GetCommittedBindings()));
	Shell.Capture(SelectPrevious, EKeys::Delete);
	TestEqual(TEXT("a cleared binding takes Delete back"), Shell.Draft(SelectPrevious), Display(EKeys::Delete));

	// A key in use asks first: Replace shows, Clear does not, and Replace moves it.
	Shell.Capture(SelectPrevious, EKeys::PageDown);
	TestEqual(TEXT("a conflict changes nothing yet"), Shell.Draft(SelectPrevious), Display(EKeys::Delete));
	UAcUiButton* Replace = Shell.Button(TEXT("ReplaceBinding"));
	Clear = Shell.Button(TEXT("ClearBinding"));
	if (!TestNotNull(TEXT("the conflict prompt has Replace"), Replace) || !TestNotNull(TEXT("and Clear"), Clear))
	{
		return false;
	}
	TestTrue(TEXT("Replace shows on a conflict"), Replace->GetVisibility() == ESlateVisibility::Visible);
	TestFalse(TEXT("Clear does not"), Clear->GetVisibility() == ESlateVisibility::Visible);
	Replace->OnClicked.Broadcast();
	TestEqual(TEXT("Replace binds the key"), Shell.Draft(SelectPrevious), Display(EKeys::PageDown));
	TestEqual(TEXT("and clears it from the other action"), Shell.Draft(SelectNext), FString(TEXT("<none>")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSettingsBindingShortLabelTest,
	"Mattekar.UI.Settings.Bindings.ButtonsShowShortKeyNames",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

/**
 * #3718: a binding button's label is the key's short words, so a long key name is not shrunk to fit the column; its
 * tooltip (its accessible label) still names the key in full.
 */
bool FAcSettingsBindingShortLabelTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcSettingsBindingCaptureTests;
	FShell Shell(*this);
	if (!TestNotNull(TEXT("the Settings shell is built"), Shell.Widget))
	{
		return false;
	}
	const FName Zoom(TEXT("camera.zoom"));
	UAcSettingsBindingButton* Binding = Shell.Binding(Zoom);
	if (!TestNotNull(TEXT("Camera Zoom's Key 1 button"), Binding))
	{
		return false;
	}
	TestEqual(TEXT("Camera Zoom starts on the wheel"), Shell.Draft(Zoom), Display(EKeys::MouseWheelAxis));
	TestEqual(TEXT("its button reads Wheel"), Binding->GetLabel().ToString(), FString(TEXT("Wheel")));
	TestTrue(TEXT("its tooltip names the key in full"),
		Binding->GetAccessibleLabel().ToString().Contains(Display(EKeys::MouseWheelAxis)));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSettingsBindingNumPadCaptureTest,
	"Mattekar.UI.Settings.Bindings.CapturePhysicalNumPad",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSettingsBindingNumPadCaptureTest::RunTest(const FString&)
{
	using namespace AcSettingsBindingCaptureTests;
	FShell Shell(*this);
	if (!TestNotNull(TEXT("the Settings shell is built"), Shell.Widget))
	{
		return false;
	}
	FAcUiSlateTestHost Host(Shell.Widget->TakeWidget(), FVector2D(1920.0, 1080.0));
	FSlateApplication& Slate = FSlateApplication::Get();
	const TSharedRef<FAcNumPadEnterTranslator> Translator = MakeShared<FAcNumPadEnterTranslator>();
	Slate.RegisterInputPreProcessor(Translator, EInputPreProcessorType::PreEngine);
	ON_SCOPE_EXIT
	{
		Slate.UnregisterInputPreProcessor(Translator);
		static_cast<UWidget*>(Shell.Widget)->ReleaseSlateResources(true);
	};
	const FName RotateRight(TEXT("camera.rotate_right"));
	const FName RotateLeft(TEXT("camera.rotate_left"));
	Host.Prepass();
	UAcSettingsBindingButton* Binding = Shell.Binding(RotateRight);
	if (!TestNotNull(TEXT("Rotate Camera Right has a binding button"), Binding))
	{
		return false;
	}
	Binding->SetKeyboardFocus();
	Host.Prepass();
	FAcUiSlateTestHost::PressEnter();
	TestTrue(TEXT("Enter starts capture"), Shell.Widget->IsCapturingBinding());
	// With NumLock off the physical keypad key arrives as non-extended VK_LEFT.
	Translator->GetNavigationQueue().Note(0x25, false, true, GFrameCounter);
	Slate.OnKeyDown(0x25, 0, false);
	Translator->GetNavigationQueue().Note(0x25, false, false, GFrameCounter);
	Slate.OnKeyUp(0x25, 0, false);
	UAcUiButton* Replace = Shell.Button(TEXT("ReplaceBinding"));
	if (!TestNotNull(TEXT("the conflict has a Replace button"), Replace))
	{
		return false;
	}
	TestTrue(TEXT("Num 4 conflicts with its existing camera binding"), Replace->GetVisibility() == ESlateVisibility::Visible);
	Replace->OnClicked.Broadcast();
	TestEqual(TEXT("the draft binds the keypad key"), Shell.Draft(RotateRight), Display(EKeys::NumPadFour));
	TestEqual(TEXT("the old owner of Num 4 is cleared"), Shell.Draft(RotateLeft), FString(TEXT("<none>")));
	Binding = Shell.Binding(RotateRight);
	if (TestNotNull(TEXT("the rebound button"), Binding))
	{
		TestEqual(TEXT("the draft keycap reads Num 4"), Binding->GetLabel().ToString(), FString(TEXT("Num 4")));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSettingsBindingAuxiliaryMouseCaptureTest,
	"Mattekar.UI.Settings.Bindings.CaptureAuxiliaryMouse",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSettingsBindingAuxiliaryMouseCaptureTest::RunTest(const FString&)
{
	using namespace AcSettingsBindingCaptureTests;
	FShell Shell(*this);
	if (!TestNotNull(TEXT("the Settings shell is built"), Shell.Widget))
	{
		return false;
	}
	const FName Autorun(TEXT("move.autorun"));
	const auto CaptureButton = [&Shell, Autorun](const FKey& Button)
	{
		Shell.Widget->BeginBindingCapture(Autorun, EAcInputBindingDevice::KeyboardMouse, EAcInputBindingSlot::Primary);
		return FAcSettingsWidgetTestAccess::PreviewPress(*Shell.Widget, Button, FVector2D(4.0, 4.0));
	};
	for (EAcInputPreset Preset : {EAcInputPreset::Modern, EAcInputPreset::Classic})
	{
		FAcInputBindingSet Defaults;
		Defaults.ResetToPreset(Preset);
		Shell.Model->SetBindingsCommitted(Defaults);
		TestTrue(TEXT("capture receives Mouse 4"), CaptureButton(EKeys::ThumbMouseButton));
		TestEqual(TEXT("Mouse 4 binds to Autorun"), Shell.Draft(Autorun), Display(EKeys::ThumbMouseButton));
		TestTrue(TEXT("capture receives Mouse 5"), CaptureButton(EKeys::ThumbMouseButton2));
		TestEqual(TEXT("Mouse 5 binds to Autorun"), Shell.Draft(Autorun), Display(EKeys::ThumbMouseButton2));
	}
	TestTrue(TEXT("capture receives the Classic preset's middle button"), CaptureButton(EKeys::MiddleMouseButton));
	UAcUiButton* Replace = Shell.Button(TEXT("ReplaceBinding"));
	if (!TestNotNull(TEXT("the conflict has a Replace button"), Replace))
	{
		return false;
	}
	TestTrue(TEXT("the Classic Mouse Look conflict can be replaced"), Replace->GetVisibility() == ESlateVisibility::Visible);
	Replace->OnClicked.Broadcast();
	TestEqual(TEXT("the middle button now binds to Autorun"), Shell.Draft(Autorun), Display(EKeys::MiddleMouseButton));
	TestEqual(TEXT("the old Mouse Look binding is clear"), Shell.Draft(TEXT("camera.look")), FString(TEXT("<none>")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSettingsBindingPromptPressTest,
	"Mattekar.UI.Settings.Bindings.PromptButtonsTakeTheirPress",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

/** While a capture waits, a press on the prompt's Clear is Clear's (never a binding); a press elsewhere binds. */
bool FAcSettingsBindingPromptPressTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcSettingsBindingCaptureTests;
	if (!FSlateApplication::IsInitialized() || !FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted checks are skipped"));
		return true;
	}
	FShell Shell(*this);
	if (!TestNotNull(TEXT("the Settings shell is built"), Shell.Widget))
	{
		return false;
	}
	AcUiPointerTests::FUiPointerTestWindow Window(Shell.Widget->TakeWidget(), FIntPoint(1920, 1080));
	ON_SCOPE_EXIT { static_cast<UWidget*>(Shell.Widget)->ReleaseSlateResources(true); };
	Shell.Widget->BeginBindingCapture(SelectPrevious, EAcInputBindingDevice::KeyboardMouse,
		EAcInputBindingSlot::Primary);
	Window.Paint();
	Window.Paint();
	Window.Paint();
	const UAcUiButton* Clear = Shell.Button(TEXT("ClearBinding"));
	if (!TestNotNull(TEXT("the capture prompt has Clear"), Clear) ||
		!TestTrue(TEXT("Clear is painted"), Clear->GetCachedWidget().IsValid()))
	{
		return false;
	}
	const FVector2D Centre = AcUiPointerTests::UiPointerTestCentre(*Clear->GetCachedWidget());
	TestTrue(FString::Printf(TEXT("Clear is scrolled into the window (%s)"), *Centre.ToString()),
		Centre.Y > 0.0 && Centre.Y < 1080.0);
	TestFalse(TEXT("a press on Clear is left to Clear"),
		FAcSettingsWidgetTestAccess::PreviewPress(*Shell.Widget, EKeys::LeftMouseButton, Centre));
	TestTrue(TEXT("the capture still waits"), FAcSettingsWidgetTestAccess::IsCapturingBinding(*Shell.Widget));
	TestEqual(TEXT("and the binding is unchanged"), Shell.Draft(SelectPrevious), Display(EKeys::Delete));
	TestTrue(TEXT("a press elsewhere is the capture's"), FAcSettingsWidgetTestAccess::PreviewPress(
		*Shell.Widget, EKeys::LeftMouseButton, FVector2D(4.0, 4.0)));
	TestFalse(TEXT("which ends it"), FAcSettingsWidgetTestAccess::IsCapturingBinding(*Shell.Widget));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSettingsBindingKeyboardClearTest,
	"Mattekar.UI.Settings.Bindings.KeyboardClearsAndCapturesDelete",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

/**
 * The keyboard's path, through Slate: Delete on a focused binding button clears it; Enter on it starts a capture, in
 * which Delete binds Delete.
 */
bool FAcSettingsBindingKeyboardClearTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcSettingsBindingCaptureTests;
	if (!FSlateApplication::IsInitialized())
	{
		AddWarning(TEXT("No Slate application: the focus checks are skipped"));
		return true;
	}
	FShell Shell(*this);
	if (!TestNotNull(TEXT("the Settings shell is built"), Shell.Widget))
	{
		return false;
	}
	FAcUiSlateTestHost Host(Shell.Widget->TakeWidget(), FVector2D(1920.0, 1080.0));
	ON_SCOPE_EXIT { static_cast<UWidget*>(Shell.Widget)->ReleaseSlateResources(true); };
	Host.Prepass();
	UAcSettingsBindingButton* Binding = Shell.Binding(SelectPrevious);
	if (!TestNotNull(TEXT("Select Previous Spell's Key 1 button"), Binding))
	{
		return false;
	}
	Binding->SetKeyboardFocus();
	Host.Prepass();
	TestTrue(TEXT("the binding button holds the keyboard"), Binding->HasKeyboardFocus());
	FAcUiSlateTestHost::PressKey(EKeys::Delete);
	TestEqual(TEXT("Delete on the focused button clears it"), Shell.Draft(SelectPrevious), FString(TEXT("<none>")));
	TestFalse(TEXT("without starting a capture"), FAcSettingsWidgetTestAccess::IsCapturingBinding(*Shell.Widget));

	// The rebuild after a change hands the keyboard back to the same binding's new button.
	Host.Prepass();
	Binding = Shell.Binding(SelectPrevious);
	if (!TestNotNull(TEXT("the button after the rebuild"), Binding))
	{
		return false;
	}
	TestTrue(TEXT("which holds the keyboard again"), Binding->HasKeyboardFocus());
	FAcUiSlateTestHost::PressEnter();
	TestTrue(TEXT("Enter on it starts a capture"), FAcSettingsWidgetTestAccess::IsCapturingBinding(*Shell.Widget));
	FAcUiSlateTestHost::PressKey(EKeys::Delete);
	TestEqual(TEXT("in which Delete binds Delete"), Shell.Draft(SelectPrevious), Display(EKeys::Delete));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSettingsGamepadPageOffTest, "Mattekar.UI.Settings.Gamepad.OffChangesNothing",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

/** #9506: off, there is no page, no way to it, and Controls keeps the pad's columns. */
bool FAcSettingsGamepadPageOffTest::RunTest(const FString&)
{
	using namespace AcSettingsBindingCaptureTests;
	const FScopedGamepadSwitch Switch(false);
	FShell Shell(*this);
	if (!TestNotNull(TEXT("the Settings shell is built"), Shell.Widget))
	{
		return false;
	}
	const auto IsShown = [&Shell](const TCHAR* Name)
	{
		const UWidget* Widget = Shell.Button(Name);
		for (; Widget && Widget->GetVisibility() != ESlateVisibility::Collapsed; Widget = Widget->GetParent())
		{
			if (Widget->GetParent() == nullptr)
			{
				return true;
			}
		}
		return false;
	};
	TestTrue(TEXT("the rail has Controls"), IsShown(TEXT("CategoryControls")));
	TestFalse(TEXT("and no Gamepad"), IsShown(TEXT("CategoryGamepad")));
	TestTrue(TEXT("nor has the menu its picture"), Shell.Button(TEXT("SystemGamepadControls"))->GetVisibility() ==
		ESlateVisibility::Collapsed);
	TestTrue(TEXT("a link to the page is refused"), FAcSettingsWidgetTestAccess::ResolveOpenCategory(*Shell.Settings,
		TEXT("Gamepad"), NAME_None).IsNone());
	TestEqual(TEXT("Controls has two pad buttons an action"), Shell.CountBindings(EAcInputBindingDevice::Gamepad),
		Shell.CountBindings(EAcInputBindingDevice::KeyboardMouse));
	TestNull(TEXT("and none of the pad's own actions"), Shell.Binding(TEXT("gamepad.use")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSettingsGamepadPageTest, "Mattekar.UI.Settings.Gamepad.RebindsAndResets",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

/** #9506: the page's buttons: the defaults show, a binding takes the button, clearing and Reset put them back. */
bool FAcSettingsGamepadPageTest::RunTest(const FString&)
{
	using namespace AcSettingsBindingCaptureTests;
	constexpr EAcInputBindingDevice Pad = EAcInputBindingDevice::Gamepad;
	FScopedGamepadSwitch Switch(true);
	FShell Shell(*this);
	if (!TestNotNull(TEXT("the Settings shell is built"), Shell.Widget))
	{
		return false;
	}
	TestEqual(TEXT("Controls leaves the pad to its page"), Shell.CountBindings(Pad), 0);
	Shell.Widget->ShowSettings(false, TEXT("Gamepad"));
	int32 Listed = 0;
	for (const FAcInputActionDefinition& Definition : AcInputActionCatalog::Definitions())
	{
		Listed += AcInputActionCatalog::IsListedInSettings(Definition) && AcGamepad::TakesButton(Definition) ? 1 : 0;
	}
	TestEqual(TEXT("every action a button can do has its two"), Shell.CountBindings(Pad), Listed * 2);
	TestNull(TEXT("the mouse wheel's zoom is not one"), Shell.Binding(TEXT("camera.zoom"), Pad));
	TestNotNull(TEXT("Move Camera In is"), Shell.Binding(TEXT("camera.move_toward"), Pad));
	const FName Jump(TEXT("move.jump"));
	const FName Previous(TEXT("gamepad.target_previous"));
	const auto Shown = [&Shell](FName Action)
	{
		const UAcSettingsBindingButton* const Button = Shell.Binding(Action, EAcInputBindingDevice::Gamepad);
		return Button && Button->GetPicture() ? Button->GetPicture()->GetPadKey() : FKey();
	};
	const auto Capture = [&Shell](FName Action, const FKey& Key)
	{
		Shell.Widget->BeginBindingCapture(Action, EAcInputBindingDevice::Gamepad, EAcInputBindingSlot::Primary);
		FAcSettingsWidgetTestAccess::PreviewKey(*Shell.Widget, Key);
	};
	TestEqual(TEXT("Jump shows the button it has"), Shown(Jump), EKeys::Gamepad_FaceButton_Top);
	Capture(Jump, EKeys::Gamepad_LeftStick_Up);
	TestEqual(TEXT("a push of the stick is no button for it"), Shown(Jump), EKeys::Gamepad_FaceButton_Top);
	TestEqual(TEXT("and leaves Move its stick"), Shown(TEXT("gamepad.move")), EKeys::Gamepad_Left2D);
	Capture(Previous, EKeys::Gamepad_FaceButton_Top);
	TestEqual(TEXT("Y goes to another action"), Shown(Previous), EKeys::Gamepad_FaceButton_Top);
	TestFalse(TEXT("and Jump is without"), Shown(Jump).IsValid());
	const FString Jumps = AcInputActionCatalog::Find(Jump)->DisplayName.ToString();
	TestTrue(TEXT("which the page says"), Shell.Model->GetStatusText().ToString().Contains(Jumps));

	Shell.Widget->BeginBindingCapture(Previous, Pad, EAcInputBindingSlot::Primary);
	Shell.Button(TEXT("ClearBinding"))->OnClicked.Broadcast();
	TestEqual(TEXT("cleared, its own button is back"), Shown(Previous), EKeys::Gamepad_LeftShoulder);
	TestEqual(TEXT("and Jump's"), Shown(Jump), EKeys::Gamepad_FaceButton_Top);

	const FKey Other = UnusedKey(*Shell.Model);
	Shell.Capture(SelectPrevious, Other);
	Capture(Previous, EKeys::Gamepad_FaceButton_Top);
	FAcGamepadSettings Sticks;
	Sticks.LookSensitivity = 2.0f;
	Sticks.VibrationStrength = 0.0f;
	Sticks.bLockOnInCombat = true;
	Sticks.bLightPushWalks = true;
	Sticks.bShowUse = false;
	Shell.Settings->SetDraftGamepad(Sticks);
	Shell.Button(TEXT("ResetGamepad"))->OnClicked.Broadcast();
	TestEqual(TEXT("Reset gives Jump its button"), Shown(Jump), EKeys::Gamepad_FaceButton_Top);
	TestEqual(TEXT("and the stick its speed"), Shell.Model->GetDraft().Gamepad.LookSensitivity,
		FAcGamepadSettings().LookSensitivity);
	TestEqual(TEXT("and the vibration its strength"), Shell.Model->GetDraft().Gamepad.VibrationStrength,
		FAcGamepadSettings::DefaultVibrationStrength);
	TestFalse(TEXT("and the lock waits for its button again"), Shell.Model->GetDraft().Gamepad.bLockOnInCombat);
	TestFalse(TEXT("and the stick only runs again"), Shell.Model->GetDraft().Gamepad.bLightPushWalks);
	TestTrue(TEXT("and what the use button uses shows again"), Shell.Model->GetDraft().Gamepad.bShowUse);
	TestEqual(TEXT("and leaves the keys"), Shell.Draft(SelectPrevious), Display(Other));

	Switch.Set(false);
	FAcSettingsWidgetTestAccess::FollowGamepadSwitch(*Shell.Widget);
	TestEqual(TEXT("switched off, the menu is on Controls"), Shell.Model->GetSelectedCategory(), FName(TEXT("Controls")));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
