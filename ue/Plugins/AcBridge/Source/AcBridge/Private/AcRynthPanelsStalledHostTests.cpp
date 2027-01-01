#if WITH_DEV_AUTOMATION_TESTS

#include "AcCore/AcRynthLink.h"
#include "AcRynthPanelsDomain.h"
#include "Engine/UserInterfaceSettings.h"
#include "Input/Events.h"
#include "InputCoreTypes.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include <limits>

namespace RynthFrames = AcCore::RynthLink;

static FPointerEvent MakeStalledHostPointer(const FVector2D& ScreenPosition, const FKey& Button = EKeys::LeftMouseButton,
	float WheelDelta = 0.0f)
{
	return FPointerEvent(0, 0, ScreenPosition, ScreenPosition, TSet<FKey>{Button}, Button, WheelDelta, FModifierKeysState());
}

// One window: a rectangle of two triangles, clipped to Clip.
static TSharedRef<RynthFrames::FUiFrame> MakeStalledHostFrame(uint8 Flags, const FBox2f& Window, const FBox2f& Clip)
{
	RynthFrames::FUiDrawList List;
	for (const FVector2f& Corner : {Window.Min, FVector2f(Window.Max.X, Window.Min.Y), Window.Max, FVector2f(Window.Min.X, Window.Max.Y)})
	{
		RynthFrames::FUiVertex Vertex;
		Vertex.X = Corner.X;
		Vertex.Y = Corner.Y;
		List.Vertices.push_back(Vertex);
	}
	List.Indices = {0, 1, 2, 0, 2, 3};
	RynthFrames::FUiCommand Command;
	Command.ClipX0 = Clip.Min.X;
	Command.ClipY0 = Clip.Min.Y;
	Command.ClipX1 = Clip.Max.X;
	Command.ClipY1 = Clip.Max.Y;
	Command.ElementCount = 6;
	List.Commands.push_back(Command);
	const TSharedRef<RynthFrames::FUiFrame> Frame = MakeShared<RynthFrames::FUiFrame>();
	Frame->Flags = Flags;
	Frame->Lists.push_back(MoveTemp(List));
	return Frame;
}

// #9331: a RynthHost that stopped sending frames must not keep the player's clicks and keys.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRynthPanelsStalledHostTest,
	"Mattekar.UI.RynthPanels.StalledHost",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRynthPanelsStalledHostTest::RunTest(const FString&)
{
	const FBox2f Window(FVector2f(100.0f, 100.0f), FVector2f(400.0f, 300.0f));
	const FBox2f Area(FVector2f::ZeroVector, FVector2f(1280.0f, 720.0f));
	const FVector2D Inside(200.0, 200.0);
	const FVector2D Outside(800.0, 500.0);
	constexpr uint8 Pointer = RynthFrames::Ui::PointerCaptured;
	constexpr uint8 Typing = RynthFrames::Ui::KeyboardCaptured | RynthFrames::Ui::TextWanted;
	const FKeyEvent KeyW(EKeys::W, FModifierKeysState(), 0, false, 'w', 'W');

	UAcRynthPanelsDomain* Panels = NewObject<UAcRynthPanelsDomain>();
	Panels->bShowing = true;
	Panels->TestAreaOrigin = FVector2D::ZeroVector;
	Panels->TestAreaSize = FVector2D(Area.Max);
	Panels->Brushes.Add(0, FSlateBrush());

	// The host's last frame: the pointer over its window and a text box with the keyboard. It never sends another.
	Panels->Frame = MakeStalledHostFrame(Pointer | Typing, Window, Window);
	TestTrue(TEXT("a key goes to Rynth's text box"), Panels->HandleKey(KeyW, true));
	TestTrue(TEXT("and so does its release"), Panels->HandleKey(KeyW, false));
	TestFalse(TEXT("a press where Rynth drew nothing is the game's"), Panels->HandleMouseButton(MakeStalledHostPointer(Outside), true));
	TestFalse(TEXT("and so is its release"), Panels->HandleMouseButton(MakeStalledHostPointer(Outside), false));
	TestFalse(TEXT("a wheel there is the game's"), Panels->HandleWheel(MakeStalledHostPointer(Outside, EKeys::Invalid, 1.0f)));
	TestFalse(TEXT("after a press outside, the next key is the game's"), Panels->HandleKey(KeyW, true));

	// The frame Rynth had on its way when the player pressed outside still has the text box: it takes no key back.
	Panels->TakeFrame(MakeStalledHostFrame(Pointer | Typing, Window, Window));
	TestFalse(TEXT("a late frame does not take the keyboard back"), Panels->HandleKey(KeyW, true));
	Panels->TakeFrame(MakeStalledHostFrame(0, Window, Window));
	Panels->TakeFrame(MakeStalledHostFrame(Typing, Window, Window));
	TestTrue(TEXT("a text box opened since does"), Panels->HandleKey(KeyW, true));
	Panels->HandleKey(KeyW, false);

	// Where a window is: its contents' clip, or the triangles of what is clipped to the whole area, as ImGui clips a
	// window's own frame and background.
	Panels->TakeFrame(MakeStalledHostFrame(Pointer, Window, Area));
	TestTrue(TEXT("a press on a window's background is Rynth's"), Panels->HandleMouseButton(MakeStalledHostPointer(Inside), true));
	TestTrue(TEXT("its release follows it out of the window"), Panels->HandleMouseButton(MakeStalledHostPointer(Outside), false));
	TestTrue(TEXT("a press on its resize border is Rynth's"),
		Panels->TakesPointerPressAt(FVector2D(403.0, 200.0), EKeys::LeftMouseButton));
	TestFalse(TEXT("a press elsewhere in the area is not"), Panels->TakesPointerPressAt(Outside, EKeys::LeftMouseButton));

	// A Rynth that has nothing new to draw is asked for a frame, and keeps its input when it answers.
	Panels->TakeFrame(MakeStalledHostFrame(Pointer | Typing, Window, Window));
	Panels->bInputTaken = false;
	TestFalse(TEXT("no input, no question"), Panels->UpdateStall(5.0));
	TestTrue(TEXT("a press goes to Rynth"), Panels->HandleMouseButton(MakeStalledHostPointer(Inside), true));
	TestTrue(TEXT("and its release"), Panels->HandleMouseButton(MakeStalledHostPointer(Inside), false));
	TestFalse(TEXT("not asked at once"), Panels->UpdateStall(10.0));
	TestTrue(TEXT("asked after half a second"), Panels->UpdateStall(10.5));
	TestFalse(TEXT("asked once"), Panels->UpdateStall(10.6));
	Panels->TakeFrame(MakeStalledHostFrame(Pointer | Typing, Window, Window));
	TestFalse(TEXT("the answer settles it"), Panels->UpdateStall(20.0));
	TestTrue(TEXT("and Rynth still takes its press"), Panels->TakesPointerPressAt(Inside, EKeys::LeftMouseButton));

	// No answer: the game has the mouse and keys, over the window too, until Rynth draws again.
	TestTrue(TEXT("a key goes to Rynth"), Panels->HandleKey(KeyW, true));
	TestTrue(TEXT("with its release"), Panels->HandleKey(KeyW, false));
	Panels->UpdateStall(30.0);
	TestTrue(TEXT("Rynth is asked"), Panels->UpdateStall(30.5));
	Panels->UpdateStall(31.0);
	TestFalse(TEXT("a stuck Rynth takes no key"), Panels->HandleKey(KeyW, true));
	TestFalse(TEXT("no press on its window"), Panels->HandleMouseButton(MakeStalledHostPointer(Inside), true));
	TestFalse(TEXT("and no wheel"), Panels->HandleWheel(MakeStalledHostPointer(Inside, EKeys::Invalid, 1.0f)));
	Panels->TakeFrame(MakeStalledHostFrame(0, Window, Window));
	Panels->TakeFrame(MakeStalledHostFrame(Pointer | Typing, Window, Window));
	TestTrue(TEXT("a Rynth that draws again takes keys"), Panels->HandleKey(KeyW, true));
	TestTrue(TEXT("and presses"), Panels->HandleMouseButton(MakeStalledHostPointer(Inside), true));

	// A frame may want text without the keyboard: a typed character alone starts the wait too.
	Panels->TakeFrame(MakeStalledHostFrame(RynthFrames::Ui::TextWanted, Window, Window));
	Panels->bInputTaken = false;
	Panels->HandleCharacter(FCharacterEvent('w', FModifierKeysState(), 0, false));
	Panels->UpdateStall(40.0);
	TestTrue(TEXT("a typed character waits for a frame"), Panels->UpdateStall(40.5));
	// A command whose texture has no brush is skipped by OnPaint and must not capture pointer presses (#9338).
	const TSharedRef<RynthFrames::FUiFrame> MissingBrushFrame = MakeStalledHostFrame(Pointer, Window, Window);
	MissingBrushFrame->Lists[0].Commands[0].Texture = 999;
	Panels->TakeFrame(MissingBrushFrame);
	TestFalse(TEXT("a command with no brush does not capture clicks"),
		Panels->TakesPointerPressAt(Inside, EKeys::LeftMouseButton));
	TestFalse(TEXT("and its press goes to the game"),
		Panels->HandleMouseButton(MakeStalledHostPointer(Inside), true));
	return true;
}

// #10611: UI Scale must leave Rynth's scale untouched; Rynth Window Size scales it from UI Scale 100%'s baseline.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRynthPanelsIndependentOfUiScaleTest,
	"Mattekar.UI.RynthPanels.IndependentOfUiScale",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRynthPanelsIndependentOfUiScaleTest::RunTest(const FString&)
{
	UUserInterfaceSettings* UiSettings = GetMutableDefault<UUserInterfaceSettings>();
	const float PriorApplicationScale = UiSettings->ApplicationScale;
	ON_SCOPE_EXIT { UiSettings->ApplicationScale = PriorApplicationScale; };

	const FIntPoint Screens[] = {FIntPoint(1280, 720), FIntPoint(1920, 1080), FIntPoint(2560, 1440), FIntPoint(3840, 2160)};
	for (const FIntPoint& Screen : Screens)
	{
		UiSettings->ApplicationScale = 1.0f;
		const float BaselineAt100 = UiSettings->GetDPIScaleBasedOnSize(Screen);
		for (const float UiScale : {0.75f, 1.0f, 1.25f, 1.50f})
		{
			UiSettings->ApplicationScale = UiScale;
			TestEqual(FString::Printf(TEXT("%dx%d at UI Scale %.2f keeps 100%% baseline"), Screen.X, Screen.Y, UiScale),
				UAcRynthPanelsDomain::ComputeUiScale(Screen, 1.0f), BaselineAt100, 0.001f);
			TestEqual(FString::Printf(TEXT("%dx%d at UI Scale %.2f scales by Rynth 200%%"), Screen.X, Screen.Y, UiScale),
				UAcRynthPanelsDomain::ComputeUiScale(Screen, 2.0f), BaselineAt100 * 2.0f, 0.001f);
			TestEqual(FString::Printf(TEXT("%dx%d at UI Scale %.2f scales by Rynth 50%%"), Screen.X, Screen.Y, UiScale),
				UAcRynthPanelsDomain::ComputeUiScale(Screen, 0.5f), BaselineAt100 * 0.5f, 0.001f);
			TestEqual(FString::Printf(TEXT("%dx%d at UI Scale %.2f scales by Rynth 300%%"), Screen.X, Screen.Y, UiScale),
				UAcRynthPanelsDomain::ComputeUiScale(Screen, 3.0f), BaselineAt100 * 3.0f, 0.001f);
		}
	}
	UiSettings->ApplicationScale = 0.75f;
	const float Base1080 = UAcRynthPanelsDomain::ComputeUiScale(FIntPoint(1920, 1080), 1.0f);
	TestEqual(TEXT("below 50% clamps to 50%"),
		UAcRynthPanelsDomain::ComputeUiScale(FIntPoint(1920, 1080), 0.10f), Base1080 * 0.50f, 0.001f);
	TestEqual(TEXT("above 300% clamps to 300%"),
		UAcRynthPanelsDomain::ComputeUiScale(FIntPoint(1920, 1080), 5.00f), Base1080 * 3.00f, 0.001f);
	TestEqual(TEXT("NaN falls back to 100%"),
		UAcRynthPanelsDomain::ComputeUiScale(FIntPoint(1920, 1080), std::numeric_limits<float>::quiet_NaN()), Base1080, 0.001f);
	return true;
}

// #10611: multi-frame drag (press, move over several frames, release) at 200% magnification keeps ownership and
// maps every frame's pointer coordinates back to Rynth's logical space without disturbing button events.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRynthPanelsDragAt200PercentTest,
	"Mattekar.UI.RynthPanels.DragAt200Percent",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRynthPanelsDragAt200PercentTest::RunTest(const FString&)
{
	constexpr uint8 Pointer = RynthFrames::Ui::PointerCaptured;
	const FBox2f Area(FVector2f::ZeroVector, FVector2f(1920.0f, 1080.0f));
	const FBox2f Window0(FVector2f(200.0f, 160.0f), FVector2f(600.0f, 440.0f));

	UAcRynthPanelsDomain* Panels = NewObject<UAcRynthPanelsDomain>();
	Panels->bShowing = true;
	Panels->TestAreaOrigin = FVector2D::ZeroVector;
	Panels->TestAreaSize = FVector2D(Area.Max);
	Panels->Brushes.Add(0, FSlateBrush());
	Panels->TakeFrame(MakeStalledHostFrame(Pointer, Window0, Window0));

	const auto ReadMousePos = [](const std::vector<uint8_t>& Bytes, size_t Offset, float& OutX, float& OutY)
	{
		if (Offset + 9 > Bytes.size() || Bytes[Offset] != RynthFrames::Ui::MousePosition)
		{
			return false;
		}
		FMemory::Memcpy(&OutX, Bytes.data() + Offset + 1, sizeof(float));
		FMemory::Memcpy(&OutY, Bytes.data() + Offset + 5, sizeof(float));
		return true;
	};

	// Frame 1: press on the magnified window's title bar at (260, 180) -> Rynth (130, 90) + left down.
	TestTrue(TEXT("press inside magnified window is Rynth's"),
		Panels->HandleMouseButton(MakeStalledHostPointer(FVector2D(260.0, 180.0)), true));
	TestEqual(TEXT("left button owned during drag"), Panels->OwnedButtons, static_cast<uint8>(1u));
	std::vector<uint8_t> Scaled = Panels->PendingInput;
	Panels->PendingInput.clear();
	RynthFrames::ScaleUiPointer(Scaled, 0.5f);
	float X = 0.0f;
	float Y = 0.0f;
	TestEqual(TEXT("press frame has MousePosition + MouseButton"), static_cast<int32>(Scaled.size()), 12);
	TestTrue(TEXT("press position decoded"), ReadMousePos(Scaled, 0, X, Y));
	TestEqual(TEXT("press X at 200% maps to 130"), X, 130.0f, 0.01f);
	TestEqual(TEXT("press Y at 200% maps to 90"), Y, 90.0f, 0.01f);
	if (Scaled.size() == 12)
	{
		TestEqual(TEXT("press button opcode"), Scaled[9], RynthFrames::Ui::MouseButton);
		TestEqual(TEXT("press button index"), Scaled[10], static_cast<uint8>(0));
		TestEqual(TEXT("press button down"), Scaled[11], static_cast<uint8>(1));
	}

	// Frames 2-4: drag moves over several frames, including past the current window rect while Rynth redraws.
	const FVector2D DragPoints[] = {FVector2D(340.0, 220.0), FVector2D(500.0, 320.0), FVector2D(760.0, 500.0)};
	for (int32 Step = 0; Step < UE_ARRAY_COUNT(DragPoints); ++Step)
	{
		const FVector2D& Point = DragPoints[Step];
		Panels->HandlePointerMove(MakeStalledHostPointer(Point));
		TestEqual(TEXT("button stays owned while moving"), Panels->OwnedButtons, static_cast<uint8>(1u));
		Scaled = Panels->PendingInput;
		Panels->PendingInput.clear();
		RynthFrames::ScaleUiPointer(Scaled, 0.5f);
		TestEqual(TEXT("move frame has MousePosition"), static_cast<int32>(Scaled.size()), 9);
		TestTrue(TEXT("move position decoded"), ReadMousePos(Scaled, 0, X, Y));
		TestEqual(FString::Printf(TEXT("move %d X maps by 0.5"), Step + 1), X, static_cast<float>(Point.X * 0.5), 0.01f);
		TestEqual(FString::Printf(TEXT("move %d Y maps by 0.5"), Step + 1), Y, static_cast<float>(Point.Y * 0.5), 0.01f);
		if (Step < 2)
		{
			const FVector2f Delta(static_cast<float>(Point.X - 260.0), static_cast<float>(Point.Y - 180.0));
			const FBox2f Shifted(Window0.Min + Delta, Window0.Max + Delta);
			Panels->TakeFrame(MakeStalledHostFrame(Pointer, Shifted, Shifted));
		}
	}

	// Frame 5: release at (800, 520) outside the drawn rect -> Rynth gets (400, 260) + left up, ownership clears.
	TestTrue(TEXT("release follows drag to Rynth"),
		Panels->HandleMouseButton(MakeStalledHostPointer(FVector2D(800.0, 520.0)), false));
	TestEqual(TEXT("button ownership cleared on release"), Panels->OwnedButtons, static_cast<uint8>(0u));
	Scaled = Panels->PendingInput;
	Panels->PendingInput.clear();
	RynthFrames::ScaleUiPointer(Scaled, 0.5f);
	TestEqual(TEXT("release frame has MousePosition + MouseButton"), static_cast<int32>(Scaled.size()), 12);
	TestTrue(TEXT("release position decoded"), ReadMousePos(Scaled, 0, X, Y));
	TestEqual(TEXT("release X at 200% maps to 400"), X, 400.0f, 0.01f);
	TestEqual(TEXT("release Y at 200% maps to 260"), Y, 260.0f, 0.01f);
	if (Scaled.size() == 12)
	{
		TestEqual(TEXT("release button opcode"), Scaled[9], RynthFrames::Ui::MouseButton);
		TestEqual(TEXT("release button index"), Scaled[10], static_cast<uint8>(0));
		TestEqual(TEXT("release button up"), Scaled[11], static_cast<uint8>(0));
	}

	TestFalse(TEXT("after drag release, press outside window returns to the game"),
		Panels->HandleMouseButton(MakeStalledHostPointer(FVector2D(1200.0, 800.0)), true));
	return true;
}

#endif
