#include "AcBridgeInput.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcBridgeInputPreprocessor.h"
#include "AcBridgeInputTestAccess.h"
#include "AcUiSlateTestHost.h"
#include "Framework/Application/SlateApplication.h"
#include "InputCoreTypes.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Widgets/Input/SEditableText.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SViewport.h"

namespace
{
struct FNumPadRecorder final : IInputProcessor
{
public:
	void Tick(const float, FSlateApplication&, TSharedRef<ICursor>) override {}
	bool HandleKeyDownEvent(FSlateApplication&, const FKeyEvent& Event) override
	{
		Keys.Add(Event.GetKey());
		return true;
	}
	bool HandleKeyUpEvent(FSlateApplication&, const FKeyEvent& Event) override
	{
		Keys.Add(Event.GetKey());
		return true;
	}
	TArray<FKey> Keys;
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInputNumPadDispatchTest, "Mattekar.Input.NumPad.PhysicalDispatch",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInputNumPadDispatchTest::RunTest(const FString&)
{
	using Access = FAcBridgeInputTestAccess;
	FSlateApplication& Slate = FSlateApplication::Get();
	const TSharedRef<SViewport> GameViewport = SNew(SViewport);
	const TSharedRef<SButton> OtherButton = SNew(SButton);
	FAcUiSlateTestHost Host(SNew(SVerticalBox)
		+ SVerticalBox::Slot()[GameViewport] + SVerticalBox::Slot()[OtherButton]);
	Slate.SetKeyboardFocus(GameViewport);
	UAcBridgeInput* Input = NewObject<UAcBridgeInput>();
	Access::SetBoundForKeyMatching(*Input, true);
	Access::AddBinding(*Input, TEXT("camera.rotate_left"), EKeys::NumPadFour);
	Access::AddBinding(*Input, TEXT("camera.rotate_up"), EKeys::NumPadEight);
	Access::AddBinding(*Input, TEXT("camera.first_person"), EKeys::Decimal);
	Access::AddBinding(*Input, TEXT("camera.view_default"), EKeys::NumPadZero);
	const TSharedRef<FAcNumPadEnterTranslator> Translator = MakeShared<FAcNumPadEnterTranslator>();
	const TSharedRef<FAcGameInputPreprocessor> Game = MakeShared<FAcGameInputPreprocessor>(Input);
	Access::AddKeyboardRoot(*Game, GameViewport);
	const TSharedRef<FNumPadRecorder> Recorder = MakeShared<FNumPadRecorder>();
	Slate.RegisterInputPreProcessor(Translator, EInputPreProcessorType::PreEngine);
	Slate.RegisterInputPreProcessor(Game, 0);
	Slate.RegisterInputPreProcessor(Recorder, 1);
	ON_SCOPE_EXIT
	{
		Slate.UnregisterInputPreProcessor(Recorder);
		Slate.UnregisterInputPreProcessor(Game);
		Slate.UnregisterInputPreProcessor(Translator);
	};

	// The OS's NumLock-on codes enter Slate, not the action callbacks used by the older tests.
	Slate.OnKeyDown(0x64, '4', false);
	Access::TickHeldCameraKeys(*Input, 0.1f);
	float Yaw = 0.0f;
	TestTrue(TEXT("NumLock-on Num 4 orbits left and aims right before viewport delivery"),
		Input->ConsumeCameraOrbitRotation(Yaw) && Yaw > 0.0f);
	const uint64 Serial = Input->GetActionActivationSerialForDiagnostics();
	Slate.OnKeyDown(0x64, '4', true);
	TestEqual(TEXT("OS repeats do not activate the action again"), Input->GetActionActivationSerialForDiagnostics(), Serial);
	Slate.OnKeyUp(0x64, '4', false);
	Access::TickHeldCameraKeys(*Input, 0.1f);
	TestFalse(TEXT("release stops the orbit"), Input->ConsumeCameraOrbitRotation(Yaw));
	TestEqual(TEXT("one owner consumes down, repeat and up"), Recorder->Keys.Num(), 0);
	Slate.OnKeyDown(0x64, '4', false);
	Access::TickHeldCameraKeys(*Input, 0.1f);
	TestTrue(TEXT("an on-state press holds the camera"), Input->ConsumeCameraOrbitRotation(Yaw));
	Translator->GetNavigationQueue().Note(0x25, false, false, GFrameCounter);
	Slate.OnKeyUp(0x25, 0, false);
	Access::TickHeldCameraKeys(*Input, 0.1f);
	TestFalse(TEXT("an off-state release ends an on-state press"), Input->ConsumeCameraOrbitRotation(Yaw));

	Translator->GetNavigationQueue().Note(0x25, false, true, GFrameCounter);
	Slate.OnKeyDown(0x25, 0, false);
	Access::TickHeldCameraKeys(*Input, 0.1f);
	TestTrue(TEXT("non-extended Left is the same Num 4 binding"),
		Input->ConsumeCameraOrbitRotation(Yaw) && Yaw > 0.0f);
	Translator->GetNavigationQueue().Note(0x25, false, false, GFrameCounter);
	Slate.OnKeyUp(0x25, 0, false);
	Access::TickHeldCameraKeys(*Input, 0.1f);
	TestFalse(TEXT("the normalized release also stops it"), Input->ConsumeCameraOrbitRotation(Yaw));

	Translator->GetNavigationQueue().Note(0x25, true, true, GFrameCounter);
	Slate.OnKeyDown(0x25, 0, false);
	Translator->GetNavigationQueue().Note(0x25, true, false, GFrameCounter);
	Slate.OnKeyUp(0x25, 0, false);
	TestTrue(TEXT("dedicated arrows keep navigation identity"), Recorder->Keys.Num() == 2 &&
		Recorder->Keys[0] == EKeys::Left && Recorder->Keys[1] == EKeys::Left);

	Translator->GetNavigationQueue().Note(0x2E, false, true, GFrameCounter);
	Slate.OnKeyDown(0x2E, 0, false);
	TestTrue(TEXT("NumLock-off decimal enters first person"), Input->GetCameraView() == EAcCameraView::FirstPerson);
	Translator->GetNavigationQueue().Note(0x2E, false, true, GFrameCounter);
	Slate.OnKeyDown(0x2E, 0, true);
	TestTrue(TEXT("a repeated view key does not toggle back"), Input->GetCameraView() == EAcCameraView::FirstPerson);
	Translator->GetNavigationQueue().Note(0x2E, false, false, GFrameCounter);
	Slate.OnKeyUp(0x2E, 0, false);
	Translator->GetNavigationQueue().Note(0x2D, false, true, GFrameCounter);
	Slate.OnKeyDown(0x2D, 0, false);
	TestTrue(TEXT("NumLock-off zero restores the default camera"), Input->GetCameraView() == EAcCameraView::Follow);
	Translator->GetNavigationQueue().Note(0x2D, false, false, GFrameCounter);
	Slate.OnKeyUp(0x2D, 0, false);

	Input->SetModalInputBlocked(true);
	const float Pitch = Input->GetCameraPitchDeg();
	Slate.OnKeyDown(0x68, '8', false);
	Access::TickHeldCameraKeys(*Input, 0.1f);
	TestEqual(TEXT("a modal blocks numpad camera input"), Input->GetCameraPitchDeg(), Pitch);
	Slate.OnKeyUp(0x68, '8', false);
	Input->SetModalInputBlocked(false);
	Slate.OnKeyDown(0x64, '4', false);
	Input->SetModalInputBlocked(true);
	Input->SetModalInputBlocked(false);
	Slate.OnKeyDown(0x64, '4', true);
	Access::TickHeldCameraKeys(*Input, 0.1f);
	TestFalse(TEXT("a hold reset by a modal cannot restart on an OS repeat"), Input->ConsumeCameraOrbitRotation(Yaw));
	Slate.OnKeyUp(0x64, '4', false);
	Recorder->Keys.Reset();
	Slate.SetKeyboardFocus(OtherButton);
	const uint64 BeforeOtherUi = Input->GetActionActivationSerialForDiagnostics();
	Translator->GetNavigationQueue().Note(0x25, false, true, GFrameCounter);
	Slate.OnKeyDown(0x25, 0, false);
	Translator->GetNavigationQueue().Note(0x25, false, false, GFrameCounter);
	Slate.OnKeyUp(0x25, 0, false);
	Slate.OnKeyDown(0x64, '4', false);
	Slate.OnKeyUp(0x64, '4', false);
	TestEqual(TEXT("unrelated non-text UI cannot activate game bindings"),
		Input->GetActionActivationSerialForDiagnostics(), BeforeOtherUi);
	TestTrue(TEXT("that UI keeps its navigation and numeric key identities"), Recorder->Keys.Num() == 4 &&
		Recorder->Keys[0] == EKeys::Left && Recorder->Keys[1] == EKeys::Left &&
		Recorder->Keys[2] == EKeys::NumPadFour && Recorder->Keys[3] == EKeys::NumPadFour);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInputNumPadNormalizationTest, "Mattekar.Input.NumPad.NavigationIdentity",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInputNumPadNormalizationTest::RunTest(const FString&)
{
	FSlateApplication& Slate = FSlateApplication::Get();
	const TSharedRef<SViewport> GameViewport = SNew(SViewport);
	FAcUiSlateTestHost Host(GameViewport);
	Slate.SetKeyboardFocus(GameViewport);
	const TSharedRef<FAcGameInputPreprocessor> Scope = MakeShared<FAcGameInputPreprocessor>(nullptr);
	FAcBridgeInputTestAccess::AddKeyboardRoot(*Scope, GameViewport);
	const TSharedRef<FAcNumPadEnterTranslator> Translator = MakeShared<FAcNumPadEnterTranslator>();
	const TSharedRef<FNumPadRecorder> Recorder = MakeShared<FNumPadRecorder>();
	Slate.RegisterInputPreProcessor(Translator, EInputPreProcessorType::PreEngine);
	Slate.RegisterInputPreProcessor(Recorder, 0);
	ON_SCOPE_EXIT
	{
		Slate.UnregisterInputPreProcessor(Recorder);
		Slate.UnregisterInputPreProcessor(Translator);
	};
	struct FCase { uint32 VirtualKey; FKey Key; };
	const FCase Cases[] = {{0x2D, EKeys::NumPadZero}, {0x23, EKeys::NumPadOne},
		{0x28, EKeys::NumPadTwo}, {0x22, EKeys::NumPadThree}, {0x25, EKeys::NumPadFour},
		{0x0C, EKeys::NumPadFive}, {0x27, EKeys::NumPadSix}, {0x24, EKeys::NumPadSeven},
		{0x26, EKeys::NumPadEight}, {0x21, EKeys::NumPadNine}, {0x2E, EKeys::Decimal}};
	for (const FCase& Case : Cases)
	{
		Recorder->Keys.Reset();
		Translator->GetNavigationQueue().Note(Case.VirtualKey, false, true, GFrameCounter);
		Slate.OnKeyDown(Case.VirtualKey, 0, false);
		Translator->GetNavigationQueue().Note(Case.VirtualKey, false, false, GFrameCounter);
		Slate.OnKeyUp(Case.VirtualKey, 0, false);
		TestTrue(*FString::Printf(TEXT("physical %s keeps its identity on down and up"), *Case.Key.ToString()),
			Recorder->Keys.Num() == 2 && Recorder->Keys[0] == Case.Key && Recorder->Keys[1] == Case.Key);
	}
	FAcNumPadNavigationQueue Queue;
	Queue.Note(0x25, false, true, 10);
	TestFalse(TEXT("an old undelivered note cannot translate a later arrow"), Queue.Take(0x25, true, 12).IsValid());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInputNumPadTextTest, "Mattekar.Input.NumPad.TextAndRelease",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInputNumPadTextTest::RunTest(const FString&)
{
	FSlateApplication& Slate = FSlateApplication::Get();
	const TSharedRef<SEditableText> Entry = SNew(SEditableText);
	const TSharedRef<SViewport> GameViewport = SNew(SViewport);
	const TSharedRef<SVerticalBox> GameLayers = SNew(SVerticalBox)
		+ SVerticalBox::Slot()[GameViewport] + SVerticalBox::Slot()[Entry];
	FAcUiSlateTestHost Host(GameLayers);
	UAcBridgeInput* Input = NewObject<UAcBridgeInput>();
	FAcBridgeInputTestAccess::SetBoundForKeyMatching(*Input, true);
	FAcBridgeInputTestAccess::AddBinding(*Input, TEXT("camera.rotate_left"), EKeys::NumPadFour);
	const TSharedRef<FAcNumPadEnterTranslator> Translator = MakeShared<FAcNumPadEnterTranslator>();
	const TSharedRef<FAcGameInputPreprocessor> Game = MakeShared<FAcGameInputPreprocessor>(Input);
	FAcBridgeInputTestAccess::AddKeyboardRoot(*Game, GameLayers);
	const TSharedRef<FNumPadRecorder> Recorder = MakeShared<FNumPadRecorder>();
	Slate.RegisterInputPreProcessor(Translator, EInputPreProcessorType::PreEngine);
	Slate.RegisterInputPreProcessor(Game, 0);
	Slate.RegisterInputPreProcessor(Recorder, 1);
	ON_SCOPE_EXIT
	{
		Slate.UnregisterInputPreProcessor(Recorder);
		Slate.UnregisterInputPreProcessor(Game);
		Slate.UnregisterInputPreProcessor(Translator);
	};
	Slate.SetKeyboardFocus(Entry);
	Slate.OnKeyDown(0x64, '4', false);
	FAcBridgeInputTestAccess::TickHeldCameraKeys(*Input, 0.1f);
	float Yaw = 0.0f;
	TestFalse(TEXT("numeric typing does not turn the camera"), Input->ConsumeCameraOrbitRotation(Yaw));
	Slate.OnKeyUp(0x64, '4', false);
	Recorder->Keys.Reset();
	Translator->GetNavigationQueue().Note(0x25, false, true, GFrameCounter);
	Slate.OnKeyDown(0x25, 0, false);
	Translator->GetNavigationQueue().Note(0x25, false, false, GFrameCounter);
	Slate.OnKeyUp(0x25, 0, false);
	TestTrue(TEXT("a text field keeps numpad navigation"), Recorder->Keys.Num() == 2 &&
		Recorder->Keys[0] == EKeys::Left && Recorder->Keys[1] == EKeys::Left);
	Recorder->Keys.Reset();
	FAcBridgeInputTestAccess::SetBoundForKeyMatching(*Input, false);
	Slate.SetKeyboardFocus(GameViewport);
	Translator->GetNavigationQueue().Note(0x25, false, true, GFrameCounter);
	Slate.OnKeyDown(0x25, 0, false);
	Slate.SetKeyboardFocus(Entry);
	Translator->GetNavigationQueue().Note(0x25, false, false, GFrameCounter);
	Slate.OnKeyUp(0x25, 0, false);
	TestTrue(TEXT("a translated press keeps its release when text takes focus"), Recorder->Keys.Num() == 2 &&
		Recorder->Keys[0] == EKeys::NumPadFour && Recorder->Keys[1] == EKeys::NumPadFour);
	Recorder->Keys.Reset();
	Slate.SetKeyboardFocus(GameViewport);
	Translator->GetNavigationQueue().Note(0x25, false, true, GFrameCounter);
	Slate.OnKeyDown(0x25, 0, false);
	Slate.OnKeyUp(0x64, '4', false);
	TestTrue(TEXT("a release after NumLock changes is still Num 4"), Recorder->Keys.Num() == 2 &&
		Recorder->Keys[0] == EKeys::NumPadFour && Recorder->Keys[1] == EKeys::NumPadFour);
	Recorder->Keys.Reset();
	Slate.SetKeyboardFocus(Entry);
	Translator->GetNavigationQueue().Note(0x25, false, true, GFrameCounter);
	Slate.OnKeyDown(0x25, 0, false);
	Translator->GetNavigationQueue().Note(0x25, false, false, GFrameCounter);
	Slate.OnKeyUp(0x25, 0, false);
	TestTrue(TEXT("that completed hold cannot translate the next text navigation release"), Recorder->Keys.Num() == 2 &&
		Recorder->Keys[0] == EKeys::Left && Recorder->Keys[1] == EKeys::Left);
	return true;
}

#endif
