#include "AcBridgeInput.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcBridgeInputPreprocessor.h"
#include "AcBridgeInputTestAccess.h"
#include "AcHudLayoutTestViewport.h"
#include "AcHudPanel.h"
#include "AcMagicDomain.h"
#include "AcMagicWidget.h"
#include "AcUiModelTestAccess.h"
#include "AcUiWindowManager.h"
#include "Framework/Application/SlateApplication.h"
#include "Input/Events.h"
#include "InputCoreTypes.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

namespace AcInputMouseRunTests
{
	static FPointerEvent MakePointerEvent(const FVector2D& Position, const FKey& EffectingButton,
		const TSet<FKey>& PressedButtons, const FVector2D& LastPosition = FVector2D::ZeroVector)
	{
		return FPointerEvent(0, 0, Position, LastPosition.IsZero() ? Position : LastPosition,
			PressedButtons, EffectingButton, 0.0f, FModifierKeysState());
	}

	static void PaintViewport(const FHudLayoutTestViewport& Viewport)
	{
		for (int32 Frame = 0; Frame < 3; ++Frame)
		{
			PaintHudLayoutTestViewport(Viewport, FIntPoint(1920, 1080));
		}
	}
}

// #9968: holding both mouse-look and left mouse moves forward in either press order, stops when either button is
// released, follows camera.look (Modern RMB and Classic MMB), matches retail's UseMouseTurning gate in Original View,
// and never selects, uses, examines, or orbits from a press that participated in mouse-run.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInputMouseRunOrdersAndReleasesTest,
	"Mattekar.Input.MouseRun.BothOrdersAndReleases",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInputMouseRunOrdersAndReleasesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using Access = FAcBridgeInputTestAccess;
	using namespace AcInputMouseRunTests;
	if (!FSlateApplication::IsInitialized())
	{
		AddError(TEXT("Slate is not initialized"));
		return false;
	}
	FSlateApplication& Slate = FSlateApplication::Get();

	UAcBridgeInput* Input = NewObject<UAcBridgeInput>(GetTransientPackage());
	FAcInputBindingSet Modern;
	Modern.ResetToPreset(EAcInputPreset::Modern);
	Input->ApplyCommittedBindings(Modern);
	Input->SetCharacterHeadingDeg(45.0f);
	Access::SetViewportPointerBlocker(*Input, FString());
	const int32 RightLook = Access::AddBinding(*Input, TEXT("camera.look"), EKeys::RightMouseButton);
	FAcGameInputPreprocessor Preprocessor(Input);

	const FVector2D WorldPos(400.0, 300.0);
	const FPointerEvent LeftDown = MakePointerEvent(WorldPos, EKeys::LeftMouseButton,
		{EKeys::LeftMouseButton, EKeys::RightMouseButton});
	const FPointerEvent LeftUp = MakePointerEvent(WorldPos, EKeys::LeftMouseButton, {EKeys::RightMouseButton});
	const FPointerEvent LeftUpAlone = MakePointerEvent(WorldPos, EKeys::LeftMouseButton, {});

	// Order 1: Look first (RMB), then LMB.
	Access::Press(*Input, RightLook);
	TestTrue(TEXT("RMB starts mouse-look"), Input->IsMouseLookTurning());
	TestFalse(TEXT("looking alone does not move forward"), Input->IsMouseRunActive());

	TestTrue(TEXT("LMB down while looking is consumed for mouse-run"),
		Preprocessor.HandleMouseButtonDownEvent(Slate, LeftDown));
	TestTrue(TEXT("both buttons held starts mouse-run"), Input->IsMouseRunActive());
	TestTrue(TEXT("composed movement mask carries AC_IN_FORWARD"),
		(Access::ComposeMovementButtonMask(*Input) & AC_IN_FORWARD) != 0u);
	TestFalse(TEXT("mouse-run does not start an orbit gesture"), Input->IsCameraOrbitHeld());

	// Release LMB first: stops running, keeps looking, no select/use.
	TestTrue(TEXT("LMB up after mouse-run is consumed"),
		Preprocessor.HandleMouseButtonUpEvent(Slate, LeftUp));
	TestFalse(TEXT("releasing LMB stops mouse-run"), Input->IsMouseRunActive());
	TestEqual(TEXT("releasing LMB drops AC_IN_FORWARD"),
		Access::ComposeMovementButtonMask(*Input) & AC_IN_FORWARD, 0u);
	TestTrue(TEXT("mouse-look stays active while RMB is still held"), Input->IsMouseLook());
	TestFalse(TEXT("releasing LMB after mouse-run does not select"), Input->ConsumeSelectPressed());
	TestFalse(TEXT("releasing LMB after mouse-run does not use"), Input->ConsumeUsePressed());

	// Rapid second LMB press arrives as a double-click event and must also join mouse-run without use/select.
	TestTrue(TEXT("LMB double-click while looking joins mouse-run"),
		Preprocessor.HandleMouseButtonDoubleClickEvent(Slate, LeftDown));
	TestTrue(TEXT("double-click while looking activates mouse-run"), Input->IsMouseRunActive());

	// Release Look first while still holding LMB: stops running, suppresses RMB examine, LMB drag does not orbit.
	Access::Release(*Input, RightLook);
	TestFalse(TEXT("releasing Look stops mouse-run"), Input->IsMouseRunActive());
	TestEqual(TEXT("releasing Look drops AC_IN_FORWARD"),
		Access::ComposeMovementButtonMask(*Input) & AC_IN_FORWARD, 0u);
	TestFalse(TEXT("releasing Look after mouse-run does not examine"), Input->ConsumeExaminePressed());
	const FPointerEvent LeftMove = MakePointerEvent(WorldPos + FVector2D(30.0, 10.0), EKeys::Invalid,
		{EKeys::LeftMouseButton}, WorldPos);
	Preprocessor.HandleMouseMoveEvent(Slate, LeftMove);
	TestFalse(TEXT("moving mouse with LMB still down after Look release does not orbit"),
		Input->IsCameraOrbitDragging());

	// Pressing Look again while still holding LMB resumes forward movement (retail parity).
	Access::Press(*Input, RightLook);
	TestTrue(TEXT("re-pressing Look while LMB stays held resumes mouse-run"), Input->IsMouseRunActive());
	Access::Release(*Input, RightLook);
	TestFalse(TEXT("releasing Look again stops mouse-run"), Input->IsMouseRunActive());
	TestTrue(TEXT("final LMB release is consumed"),
		Preprocessor.HandleMouseButtonUpEvent(Slate, LeftUpAlone));
	TestFalse(TEXT("final LMB release does not select"), Input->ConsumeSelectPressed());
	TestFalse(TEXT("final LMB release does not use"), Input->ConsumeUsePressed());

	// Order 2: LMB down in world first, then Look (RMB).
	Access::BeginLeftWorldHoldForTest(*Input, WorldPos);
	TestTrue(TEXT("LMB alone begins pending world gesture"), Input->IsCameraOrbitHeld());
	TestFalse(TEXT("LMB alone does not move forward"), Input->IsMouseRunActive());
	Access::Press(*Input, RightLook);
	TestTrue(TEXT("pressing Look while LMB held starts mouse-run"), Input->IsMouseRunActive());
	TestFalse(TEXT("entering mouse-run cancels pending orbit"), Input->IsCameraOrbitHeld());
	TestTrue(TEXT("Order 2 adds AC_IN_FORWARD"),
		(Access::ComposeMovementButtonMask(*Input) & AC_IN_FORWARD) != 0u);
	Access::Release(*Input, RightLook);
	TestFalse(TEXT("Order 2 Look release suppresses examine"), Input->ConsumeExaminePressed());
	TestTrue(TEXT("Order 2 LMB release is consumed"),
		Preprocessor.HandleMouseButtonUpEvent(Slate, LeftUpAlone));
	TestFalse(TEXT("Order 2 LMB release does not select"), Input->ConsumeSelectPressed());
	TestFalse(TEXT("Order 2 LMB release does not use"), Input->ConsumeUsePressed());

	// Classic preset: camera.look on middle mouse button works in both orders; RMB examine never starts mouse-run.
	FAcInputBindingSet Classic;
	Classic.ResetToPreset(EAcInputPreset::Classic);
	Input->ApplyCommittedBindings(Classic);
	TestTrue(TEXT("Classic looks on middle button"), Access::IsMouseLookButton(*Input, EKeys::MiddleMouseButton));
	TestFalse(TEXT("Classic does not look on right button"), Access::IsMouseLookButton(*Input, EKeys::RightMouseButton));

	Access::BeginButtonLookForTest(*Input, EKeys::MiddleMouseButton);
	TestTrue(TEXT("LMB while holding Classic MMB joins mouse-run"),
		Preprocessor.HandleMouseButtonDownEvent(Slate, MakePointerEvent(WorldPos, EKeys::LeftMouseButton,
			{EKeys::LeftMouseButton, EKeys::MiddleMouseButton})));
	TestTrue(TEXT("Classic MMB + LMB activates mouse-run"), Input->IsMouseRunActive());
	Access::EndButtonLookForTest(*Input, EKeys::MiddleMouseButton);
	TestFalse(TEXT("releasing Classic MMB stops mouse-run"), Input->IsMouseRunActive());
	Preprocessor.HandleMouseButtonUpEvent(Slate, LeftUpAlone);

	Access::BeginLeftWorldHoldForTest(*Input, WorldPos);
	Access::BeginButtonLookForTest(*Input, EKeys::MiddleMouseButton);
	TestTrue(TEXT("Classic LMB then MMB activates mouse-run"), Input->IsMouseRunActive());
	Preprocessor.HandleMouseButtonUpEvent(Slate, MakePointerEvent(WorldPos, EKeys::LeftMouseButton,
		{EKeys::MiddleMouseButton}));
	TestFalse(TEXT("releasing LMB stops Classic mouse-run"), Input->IsMouseRunActive());
	TestTrue(TEXT("Classic MMB look remains active"), Input->IsMouseLook());
	Access::EndButtonLookForTest(*Input, EKeys::MiddleMouseButton);

	// Original View follows retail's Input.UseMouseTurning gate (DAT_00837ff4 + 0x89).
	Input->SetOriginalViewBindingsActive(true, true);
	Access::SetOriginalViewMouseTurning(*Input, false);
	Access::BeginLeftWorldHoldForTest(*Input, WorldPos);
	Access::BeginButtonLookForTest(*Input, EKeys::MiddleMouseButton);
	TestFalse(TEXT("Original View with UseMouseTurning off does not mouse-run"), Input->IsMouseRunActive());
	Access::EndButtonLookForTest(*Input, EKeys::MiddleMouseButton);
	Preprocessor.HandleMouseButtonUpEvent(Slate, LeftUpAlone);

	Access::SetOriginalViewMouseTurning(*Input, true);
	Access::BeginLeftWorldHoldForTest(*Input, WorldPos);
	Access::BeginButtonLookForTest(*Input, EKeys::MiddleMouseButton);
	TestTrue(TEXT("Original View with UseMouseTurning on activates mouse-run"), Input->IsMouseRunActive());
	Access::EndButtonLookForTest(*Input, EKeys::MiddleMouseButton);
	Preprocessor.HandleMouseButtonUpEvent(Slate, LeftUpAlone);
	Input->SetOriginalViewBindingsActive(false, false);
	return true;
}

// #9968: forward key held alongside mouse-run survives mouse release; walk modifier and strafe coexist;
// presses starting on a HUD panel never enter mouse-run.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInputMouseRunKeysAndHudTest,
	"Mattekar.Input.MouseRun.MovementKeysAndHud",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInputMouseRunKeysAndHudTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using Access = FAcBridgeInputTestAccess;
	using namespace AcInputMouseRunTests;
	if (!FSlateApplication::IsInitialized())
	{
		AddError(TEXT("Slate is not initialized"));
		return false;
	}
	FSlateApplication& Slate = FSlateApplication::Get();

	UAcBridgeInput* Input = NewObject<UAcBridgeInput>(GetTransientPackage());
	FAcInputBindingSet Modern;
	Modern.ResetToPreset(EAcInputPreset::Modern);
	Input->ApplyCommittedBindings(Modern);
	Input->SetCharacterHeadingDeg(0.0f);
	Access::SetViewportPointerBlocker(*Input, FString());
	const int32 RightLook = Access::AddBinding(*Input, TEXT("camera.look"), EKeys::RightMouseButton);
	const int32 Forward = Access::AddBinding(*Input, TEXT("move.forward"), EKeys::W);
	const int32 WalkMod = Access::AddBinding(*Input, TEXT("move.run"), EKeys::LeftShift);
	const int32 StrafeLeft = Access::AddBinding(*Input, TEXT("move.strafe_left"), EKeys::Q);
	FAcGameInputPreprocessor Preprocessor(Input);

	const FVector2D WorldPos(400.0, 300.0);
	const FPointerEvent LeftDown = MakePointerEvent(WorldPos, EKeys::LeftMouseButton,
		{EKeys::LeftMouseButton, EKeys::RightMouseButton});
	const FPointerEvent LeftUp = MakePointerEvent(WorldPos, EKeys::LeftMouseButton, {});

	// Forward key held alongside mouse-run keeps moving forward when both mouse buttons are released.
	Access::Press(*Input, Forward);
	Access::Press(*Input, WalkMod);
	Access::Press(*Input, StrafeLeft);
	Access::Press(*Input, RightLook);
	Preprocessor.HandleMouseButtonDownEvent(Slate, LeftDown);
	TestTrue(TEXT("mouse-run active with W, Shift, and strafe held"), Input->IsMouseRunActive());
	const uint32 Combined = Access::ComposeMovementButtonMask(*Input);
	TestEqual(TEXT("forward, walk modifier, and strafe are all preserved"),
		Combined & (AC_IN_FORWARD | AC_IN_RUN | AC_IN_STRAFE_LEFT),
		static_cast<uint32>(AC_IN_FORWARD | AC_IN_RUN | AC_IN_STRAFE_LEFT));

	Preprocessor.HandleMouseButtonUpEvent(Slate, LeftUp);
	Access::Release(*Input, RightLook);
	TestFalse(TEXT("mouse-run ended"), Input->IsMouseRunActive());
	TestTrue(TEXT("held forward key keeps AC_IN_FORWARD after mouse release"),
		(Access::ComposeMovementButtonMask(*Input) & AC_IN_FORWARD) != 0u);
	Access::Release(*Input, Forward);
	Access::Release(*Input, WalkMod);
	Access::Release(*Input, StrafeLeft);
	TestEqual(TEXT("releasing W clears AC_IN_FORWARD"),
		Access::ComposeMovementButtonMask(*Input) & AC_IN_FORWARD, 0u);

	// A press outside the game viewport (editor chrome / non-viewport Slate captor) never enters mouse-run even while looking.
	Access::SetViewportPointerBlocker(*Input, FString(TEXT("Slate hit SButton outside the game viewport")));
	Access::Press(*Input, RightLook);
	TestFalse(TEXT("blocked viewport left press is not consumed for mouse-run"),
		Preprocessor.HandleMouseButtonDownEvent(Slate, LeftDown));
	TestFalse(TEXT("blocked viewport left press does not mark world left hold"), Access::IsMouseLeftWorldHeld(*Input));
	TestFalse(TEXT("blocked viewport left press does not start mouse-run"), Input->IsMouseRunActive());
	TestEqual(TEXT("blocked viewport left press adds no AC_IN_FORWARD"),
		Access::ComposeMovementButtonMask(*Input) & AC_IN_FORWARD, 0u);
	Access::Release(*Input, RightLook);
	Access::SetViewportPointerBlocker(*Input, FString());

	// A left press over a HUD panel belongs to the HUD and never triggers mouse-run in either button order.
	if (FApp::CanEverRender())
	{
		FHudLayoutTestViewport Viewport;
		UAcMagicDomain* Domain = FAcUiModelTestAccess::MakeMagicDomain();
		UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
		UAcMagicWidget* Magic = CreateWidget<UAcMagicWidget>(Viewport.World, UAcMagicWidget::StaticClass());
		if (!TestNotNull(TEXT("magic HUD window created"), Magic))
		{
			return false;
		}
		ON_SCOPE_EXIT { Magic->RemoveFromParent(); };
		WindowManager->Present(Magic);
		Magic->SetMagicDomain(Domain);
		Magic->SetMagicOpen(true);
		PaintViewport(Viewport);
		const FGeometry PanelGeometry = Magic->GetCachedGeometry();
		const FVector2D HudPoint(PanelGeometry.LocalToAbsolute(PanelGeometry.GetLocalSize() * 0.5));
		if (TestTrue(TEXT("test point sits over the HUD panel"), UAcHudPanel::IsPointerOverHud(HudPoint)))
		{
			const FPointerEvent HudLeftDown = MakePointerEvent(HudPoint, EKeys::LeftMouseButton, {EKeys::LeftMouseButton});
			TestFalse(TEXT("HUD left press is left for Slate"),
				Preprocessor.HandleMouseButtonDownEvent(Slate, HudLeftDown));
			TestFalse(TEXT("HUD left press does not mark world left hold"), Access::IsMouseLeftWorldHeld(*Input));
			Access::Press(*Input, RightLook);
			TestFalse(TEXT("pressing Look after a HUD left press does not start mouse-run"),
				Input->IsMouseRunActive());
			TestEqual(TEXT("no AC_IN_FORWARD from a HUD press"),
				Access::ComposeMovementButtonMask(*Input) & AC_IN_FORWARD, 0u);

			// Order 2: Look already active, then LMB press or double-click over a HUD panel must not steal the click.
			const FPointerEvent HudLeftWithLook = MakePointerEvent(HudPoint, EKeys::LeftMouseButton,
				{EKeys::LeftMouseButton, EKeys::RightMouseButton});
			TestFalse(TEXT("HUD left press while looking is left for Slate"),
				Preprocessor.HandleMouseButtonDownEvent(Slate, HudLeftWithLook));
			TestFalse(TEXT("HUD left press while looking does not mark world left hold"),
				Access::IsMouseLeftWorldHeld(*Input));
			TestFalse(TEXT("HUD left press while looking does not start mouse-run"), Input->IsMouseRunActive());
			TestFalse(TEXT("HUD left double-click while looking is left for Slate"),
				Preprocessor.HandleMouseButtonDoubleClickEvent(Slate, HudLeftWithLook));
			TestFalse(TEXT("HUD left double-click while looking does not start mouse-run"), Input->IsMouseRunActive());
			TestEqual(TEXT("no AC_IN_FORWARD from a HUD press while looking"),
				Access::ComposeMovementButtonMask(*Input) & AC_IN_FORWARD, 0u);
			Access::Release(*Input, RightLook);
		}
	}
	return true;
}

// #9968: focus loss, opening a menu, entering a portal, or death lets go of mouse-run so the character never keeps
// running by itself.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInputMouseRunInterruptionsTest,
	"Mattekar.Input.MouseRun.Interruptions",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInputMouseRunInterruptionsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using Access = FAcBridgeInputTestAccess;
	using namespace AcInputMouseRunTests;
	if (!FSlateApplication::IsInitialized())
	{
		AddError(TEXT("Slate is not initialized"));
		return false;
	}
	FSlateApplication& Slate = FSlateApplication::Get();

	UAcBridgeInput* Input = NewObject<UAcBridgeInput>(GetTransientPackage());
	FAcInputBindingSet Modern;
	Modern.ResetToPreset(EAcInputPreset::Modern);
	Input->ApplyCommittedBindings(Modern);
	Input->SetCharacterHeadingDeg(0.0f);
	Access::SetViewportPointerBlocker(*Input, FString());
	const int32 RightLook = Access::AddBinding(*Input, TEXT("camera.look"), EKeys::RightMouseButton);
	FAcGameInputPreprocessor Preprocessor(Input);

	const FVector2D WorldPos(400.0, 300.0);
	const FPointerEvent LeftDown = MakePointerEvent(WorldPos, EKeys::LeftMouseButton,
		{EKeys::LeftMouseButton, EKeys::RightMouseButton});
	const FPointerEvent LeftUp = MakePointerEvent(WorldPos, EKeys::LeftMouseButton, {});

	const auto StartMouseRun = [&]()
	{
		Access::Press(*Input, RightLook);
		Preprocessor.HandleMouseButtonDownEvent(Slate, LeftDown);
		return Input->IsMouseRunActive() && (Access::ComposeMovementButtonMask(*Input) & AC_IN_FORWARD) != 0u;
	};

	// Focus loss.
	TestTrue(TEXT("mouse-run starts before focus loss"), StartMouseRun());
	Access::SetApplicationActive(*Input, false);
	TestFalse(TEXT("focus loss stops mouse-run"), Input->IsMouseRunActive());
	TestFalse(TEXT("focus loss clears left hold"), Access::IsMouseLeftWorldHeld(*Input));
	TestEqual(TEXT("focus loss clears AC_IN_FORWARD"),
		Access::ComposeMovementButtonMask(*Input) & AC_IN_FORWARD, 0u);
	Access::SetApplicationActive(*Input, true);
	TestFalse(TEXT("regaining focus does not resume mouse-run on its own"), Input->IsMouseRunActive());

	// Opening a modal menu.
	TestTrue(TEXT("mouse-run starts before menu open"), StartMouseRun());
	Input->SetModalInputBlocked(true);
	TestFalse(TEXT("opening a menu stops mouse-run"), Input->IsMouseRunActive());
	TestFalse(TEXT("opening a menu clears left hold"), Access::IsMouseLeftWorldHeld(*Input));
	Input->SetModalInputBlocked(false);
	TestFalse(TEXT("closing the menu does not resume mouse-run on its own"), Input->IsMouseRunActive());

	// Entering a portal or death.
	TestTrue(TEXT("mouse-run starts before portal/death interruption"), StartMouseRun());
	Access::SetWorldMovementInterrupted(*Input, true);
	Access::ReconcileWorldInterruptions(*Input);
	TestFalse(TEXT("portal or death stops mouse-run"), Input->IsMouseRunActive());
	TestFalse(TEXT("portal or death clears left hold"), Access::IsMouseLeftWorldHeld(*Input));
	TestEqual(TEXT("portal or death clears AC_IN_FORWARD"),
		Access::ComposeMovementButtonMask(*Input) & AC_IN_FORWARD, 0u);
	// Ending the interruption (leaving portal space / respawning) must not resume running by itself.
	Access::SetWorldMovementInterrupted(*Input, false);
	Access::ReconcileWorldInterruptions(*Input);
	TestFalse(TEXT("exiting portal or respawning does not resume mouse-run by itself"), Input->IsMouseRunActive());
	// Releasing the left button afterward does not select or use anything.
	TestTrue(TEXT("left release after interrupted mouse-run is consumed"),
		Preprocessor.HandleMouseButtonUpEvent(Slate, LeftUp));
	TestFalse(TEXT("left release after interrupted mouse-run does not select"), Input->ConsumeSelectPressed());
	TestFalse(TEXT("left release after interrupted mouse-run does not use"), Input->ConsumeUsePressed());
	Access::Release(*Input, RightLook);
	Access::SetWorldMovementInterrupted(*Input, {});
	return true;
}

#endif
