#include "AcShellGamepadTestLayer.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCharacterCreateStage.h"
#include "AcPreWorldScreenTestFixture.h"
#include "AcUiSlateTestHost.h"
#include "Util/AcConsoleVariableOverride.h"

#include "Framework/Application/SlateApplication.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

// #10354: in the creator a gamepad stops once a row, whatever stands in the row, and a trigger leads to its own panel and
// back to the row left there. The keyboard keeps its arrows and colors, and takes over where the pad was.

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPreWorldPadRowTest, "Mattekar.UI.PreWorld.GamepadStopsOnceARow",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPreWorldPadRowTest::RunTest(const FString&)
{
	using namespace AcShellGamepadTests;
	using namespace AcPreWorldScreenTests;
	if (!FSlateApplication::IsInitialized())
	{
		AddWarning(TEXT("No Slate application: the creator's pad is skipped"));
		return true;
	}
	const FScopedPad Pad(true);
	FAcConsoleVariableOverride Switch;
	ON_SCOPE_EXIT { Switch.Restore(); };
	Switch.Apply(TEXT("ac.CharacterScreens"), TEXT("1"));
	ExpectNoPlayerFocus(*this);
	FHudLayoutTestViewport Viewport;
	UAcPreWorldScreen* Screen = CreateWidget<UAcPreWorldScreen>(Viewport.World, UAcPreWorldScreen::StaticClass());
	if (!TestNotNull(TEXT("the screen"), Screen))
	{
		return false;
	}
	FAcPreWorldScreenTestAccess::Initialize(*Screen);
	const FVector2D Size(1920.0, 1080.0);
	FAcUiSlateTestHost Host(Screen->TakeWidget(), Size);
	ON_SCOPE_EXIT { static_cast<UWidget*>(Screen)->ReleaseSlateResources(true); };
	UAcPreWorldDomain* Domain = FAcUiModelTestAccess::MakePreWorldDomain();
	Screen->SetPreWorldDomain(Domain);
	FAcPreWorldScreenTestAccess::SetAppearance(*Screen, MakeAppearance());
	PublishSkillDefinitions(*Domain);
	OpenAppearance(*Domain->GetModel());
	FTestLayer Layer;
	const auto Settle = [&]()
	{
		Layer.Frame();
		FAcPreWorldScreenTestAccess::Tick(*Screen);
		Host.Prepass();
		Host.Paint(Size);
	};
	const auto Press = [&](const FKey& Key)
	{
		Layer.Press(Key);
		Settle();
		return Screen->GetFocusedControlName();
	};
	const auto OpenPage = [&](int32 Page)
	{
		Click(*Screen, PageButtons[Page]);
		Settle();
	};
	const auto Draft = [Domain]() -> const AcPreWorldCreationProposal& { return Domain->GetPresentedCreation(); };
	const FKey Up = EKeys::Gamepad_DPad_Up;
	const FKey Down = EKeys::Gamepad_DPad_Down;
	const FKey Left = EKeys::Gamepad_DPad_Left;
	const FKey Right = EKeys::Gamepad_DPad_Right;
	Settle();

	// The two genders are one stop, and left and right choose at once.
	Find<UWidget>(*Screen, TEXT("CreationHeritageRow0"))->SetKeyboardFocus();
	TestEqual(TEXT("Up from the first heritage: the genders"), Press(Up), FString(TEXT("CreationGenders")));
	const uint32 Gender = Draft().gender_key;
	TestEqual(TEXT("Right stays on them"), Press(Right), FString(TEXT("CreationGenders")));
	TestEqual(TEXT("and chooses the other"), Draft().gender_key, Gender + 1u);
	Press(Right);
	TestEqual(TEXT("a press at the end stays there"), Draft().gender_key, Gender + 1u);
	Press(Left);
	TestEqual(TEXT("and Left goes back"), Draft().gender_key, Gender);

	// A row with arrows, a row of colors: one stop each.
	OpenPage(3);
	Find<UWidget>(*Screen, TEXT("CreationEyes/Increase"))->SetKeyboardFocus();
	Settle();
	TestEqual(TEXT("an arrow under the pad gives way to its row"), Screen->GetFocusedControlName(), FString(TEXT("CreationEyes")));
	const int32 Eyes = Draft().eyes_index;
	TestEqual(TEXT("Right stays on the row"), Press(Right), FString(TEXT("CreationEyes")));
	TestEqual(TEXT("and changes it"), Draft().eyes_index, Eyes + 1);
	TestEqual(TEXT("Down: the next row, not the next arrow"), Press(Down), FString(TEXT("CreationEyeColor")));
	const int32 EyeColor = Draft().eye_color_index;
	Press(Right);
	Press(Right);
	Press(Right);
	TestTrue(TEXT("along the colors to the last"), EyeColor < 1 && Draft().eye_color_index == 1);

	// The triggers: each to its own panel, and back to the row left there.
	const UAcCharacterCreateStage* const Stage = FAcPreWorldScreenTestAccess::GetCreateStage(*Screen);
	Press(EKeys::Gamepad_LeftTrigger);
	TestEqual(TEXT("LT on the left stays"), Screen->GetFocusedControlName(), FString(TEXT("CreationEyeColor")));
	Press(EKeys::Gamepad_RightTrigger);
	TestEqual(TEXT("RT: the clothing"), Stage->FindFocusedPanel(), 1);
	Press(Down);
	const FString Garment = Screen->GetFocusedControlName();
	TestEqual(TEXT("LT comes back to the row left there"), Press(EKeys::Gamepad_LeftTrigger), FString(TEXT("CreationEyeColor")));
	TestEqual(TEXT("and so does RT"), Press(EKeys::Gamepad_RightTrigger), Garment);

	// Past the last row are the buttons, and up from them the rows again.
	FString Last;
	for (int32 Step = 0; Step < 20 && Stage->FindFocusedPanel() == 1; ++Step)
	{
		Last = Screen->GetFocusedControlName();
		Press(Down);
	}
	TestEqual(TEXT("Down past the last row leaves the panel"), Stage->FindFocusedPanel(), 0);
	TestEqual(TEXT("and Up comes back to it"), Press(Up), Last);

	// The keyboard takes over in the row the pad was on, and has its two arrows there.
	Press(EKeys::Gamepad_LeftTrigger);
	TestEqual(TEXT("up to the eyes"), Press(Up), FString(TEXT("CreationEyes")));
	const int32 EyesBefore = Draft().eyes_index;
	FAcUiSlateTestHost::PressKey(EKeys::Right, FModifierKeysState());
	TestEqual(TEXT("its first key only hands over"), Screen->GetFocusedControlName(), FString(TEXT("CreationEyes")));
	TestEqual(TEXT("and changes nothing"), Draft().eyes_index, EyesBefore);
	Layer.Device = EAcInputDevice::MouseKeyboard;
	Settle();
	Settle();
	TestTrue(FString::Printf(TEXT("the keyboard has one of the row's arrows (%s)"), *Screen->GetFocusedControlName()),
		Screen->GetFocusedControlName().StartsWith(TEXT("CreationEyes/")));
	FAcUiSlateTestHost::PressKey(EKeys::Down, FModifierKeysState());
	TestTrue(FString::Printf(TEXT("and goes down to a color (%s)"), *Screen->GetFocusedControlName()),
		Screen->GetFocusedControlName().StartsWith(TEXT("CreationEyeColorSwatch")));
	Layer.Device = EAcInputDevice::Gamepad;
	Settle();
	TestEqual(TEXT("the pad's turn: the whole row again"), Screen->GetFocusedControlName(), FString(TEXT("CreationEyeColor")));

	// A skill is one stop too, whichever of its buttons are on.
	OpenPage(2);
	Find<UWidget>(*Screen, TEXT("CreationSkill1Lower"))->SetKeyboardFocus();
	Settle();
	TestEqual(TEXT("a skill's button gives way to its row"), Screen->GetFocusedControlName(), FString(TEXT("CreationSkill1")));
	TestEqual(TEXT("Left lowers it and stays"), Press(Left), FString(TEXT("CreationSkill1")));
	TestEqual(TEXT("untrained"), TextOf(*Screen, TEXT("CreationSkill1State")), FString(TEXT("Untrained")));
	TestEqual(TEXT("Right raises it and stays"), Press(Right), FString(TEXT("CreationSkill1")));
	TestEqual(TEXT("trained"), TextOf(*Screen, TEXT("CreationSkill1State")), FString(TEXT("Trained")));
	TestEqual(TEXT("Down: the next skill"), Press(Down), FString(TEXT("CreationSkill3")));

	// The keyboard's first key only hands over here too: to one of the skill's buttons.
	Press(Up);
	FAcUiSlateTestHost::PressKey(EKeys::Down, FModifierKeysState());
	TestEqual(TEXT("the first key stays on the skill"), Screen->GetFocusedControlName(), FString(TEXT("CreationSkill1")));
	Layer.Device = EAcInputDevice::MouseKeyboard;
	Settle();
	Settle();
	const UWidget* const Lower = Find<UWidget>(*Screen, TEXT("CreationSkill1Lower"));
	const UWidget* const Raise = Find<UWidget>(*Screen, TEXT("CreationSkill1Raise"));
	TestTrue(FString::Printf(TEXT("and gives the keyboard a button of it (%s)"), *Screen->GetFocusedControlName()),
		(Lower && Lower->HasKeyboardFocus()) || (Raise && Raise->HasKeyboardFocus()));
	// A row the keyboard is on by a click is not the pad's: it stays there.
	Find<UWidget>(*Screen, TEXT("CreationSkill1"))->SetKeyboardFocus();
	Settle();
	TestEqual(TEXT("a clicked row keeps the keyboard"), Screen->GetFocusedControlName(), FString(TEXT("CreationSkill1")));
	// So does the row the pad was on, when it is the mouse that takes over there.
	Layer.Device = EAcInputDevice::Gamepad;
	Settle();
	Find<UWidget>(*Screen, TEXT("CreationSkill1"))->TakeWidget()->OnMouseEnter(FGeometry(), FPointerEvent());
	Layer.Device = EAcInputDevice::MouseKeyboard;
	Settle();
	Settle();
	TestEqual(TEXT("a click on the pad's own row stays there too"), Screen->GetFocusedControlName(), FString(TEXT("CreationSkill1")));
	return true;
}

#endif
