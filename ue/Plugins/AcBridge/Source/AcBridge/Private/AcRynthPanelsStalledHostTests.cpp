#if WITH_DEV_AUTOMATION_TESTS

#include "AcCore/AcRynthLink.h"
#include "AcRynthPanelsDomain.h"
#include "Input/Events.h"
#include "InputCoreTypes.h"
#include "Misc/AutomationTest.h"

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

#endif
