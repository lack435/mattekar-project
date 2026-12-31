#include "AcGamepadWheel.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcBridgeInput.h"
#include "AcBridgeInputTestAccess.h"
#include "AcGamepad.h"
#include "AcGamepadTestSwitch.h"
#include "AcInputActionCatalog.h"
#include "AcLobbyDomain.h"
#include "SAcGamepadWheel.h"

#include "Layout/ArrangedChildren.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

static constexpr int32 PlaceCount = 8;
static constexpr float DeadZone = 0.24f;

static FKeyEvent MakePress(const FKey& Key)
{
	return FKeyEvent(Key, FModifierKeysState(), 0, false, 0, 0);
}

static void Push(FAcGamepadWheel& Wheel, const FKey& X, const FKey& Y, const FVector2D& Way)
{
	Wheel.NoteStick(X, static_cast<float>(Way.X));
	Wheel.NoteStick(Y, static_cast<float>(Way.Y));
}

static void PushLeft(FAcGamepadWheel& Wheel, const FVector2D& Way)
{
	Push(Wheel, EKeys::Gamepad_LeftX, EKeys::Gamepad_LeftY, Way);
}

static void PushRight(FAcGamepadWheel& Wheel, const FVector2D& Way)
{
	Push(Wheel, EKeys::Gamepad_RightX, EKeys::Gamepad_RightY, Way);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGamepadWheelHoldTest, "Mattekar.Input.Gamepad.WheelHoldsAndTaps",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGamepadWheelHoldTest::RunTest(const FString&)
{
	const FKey View = EKeys::Gamepad_Special_Left;
	const FKey A = EKeys::Gamepad_FaceButton_Bottom;
	const FKey B = EKeys::Gamepad_FaceButton_Right;
	FAcGamepadWheel Wheel;
	const auto Tick = [&Wheel](float Seconds) { Wheel.Tick(PlaceCount, DeadZone, Seconds); };
	const auto Open = [&]()
	{
		Wheel.Hold(MakePress(View), false);
		Tick(0.3f);
		return Wheel.IsOpen();
	};

	Wheel.Hold(MakePress(View), false);
	Tick(0.1f);
	TestFalse(TEXT("a short press opens nothing"), Wheel.IsOpen());
	TestTrue(TEXT("its release is the wheel's"), Wheel.Release(View));
	const TOptional<FKeyEvent> Tap = Wheel.TakeTap();
	TestTrue(TEXT("and it goes on as the press it was"), Tap && Tap->GetKey() == View && !Wheel.TakeTap());
	TestEqual(TEXT("choosing nothing"), Wheel.TakeChosen(), int32(INDEX_NONE));

	TestTrue(TEXT("held, it opens"), Open());
	TestEqual(TEXT("with nothing marked"), Wheel.GetMarked(), int32(INDEX_NONE));
	TestTrue(TEXT("a repeat of the button stays the wheel's"), Wheel.Press(View, true));
	PushRight(Wheel, FVector2D(1.0, 0.0));
	Tick(0.02f);
	TestEqual(TEXT("a stick marks what is that way"), Wheel.GetMarked(), 2);
	PushRight(Wheel, FVector2D::ZeroVector);
	Tick(0.05f);
	TestEqual(TEXT("a moment longer than it is pushed"), Wheel.GetMarked(), 2);
	Wheel.Release(View);
	TestEqual(TEXT("letting go chooses it"), Wheel.TakeChosen(), 2);
	TestTrue(TEXT("once, and is no tap"), Wheel.TakeChosen() == INDEX_NONE && !Wheel.TakeTap() && !Wheel.IsOpen());

	Open();
	PushLeft(Wheel, FVector2D(-0.7, -0.7));
	Tick(0.02f);
	TestEqual(TEXT("either stick, between two sides"), Wheel.GetMarked(), 5);
	PushLeft(Wheel, FVector2D::ZeroVector);
	Tick(0.02f);
	Tick(0.2f);
	TestEqual(TEXT("at rest again it marks nothing"), Wheel.GetMarked(), int32(INDEX_NONE));
	Wheel.Release(View);
	TestEqual(TEXT("and letting go then opens nothing"), Wheel.TakeChosen(), int32(INDEX_NONE));

	// The character was walking when the button went down.
	PushLeft(Wheel, FVector2D(0.0, 1.0));
	Open();
	Tick(0.02f);
	TestEqual(TEXT("a stick pushed before marks nothing"), Wheel.GetMarked(), int32(INDEX_NONE));
	PushLeft(Wheel, FVector2D(0.8, 0.0));
	Tick(0.02f);
	TestEqual(TEXT("until it is turned elsewhere"), Wheel.GetMarked(), 2);
	Wheel.Release(View);
	Wheel.TakeChosen();
	Tick(0.02f);
	TestTrue(TEXT("still pushed as the wheel closes, it is nothing else's"), Wheel.HoldsSticks());
	PushLeft(Wheel, FVector2D::ZeroVector);
	Tick(0.02f);
	TestFalse(TEXT("until it has come to rest"), Wheel.HoldsSticks());

	Wheel.Hold(MakePress(View), false);
	PushRight(Wheel, FVector2D(0.0, -1.0));
	Tick(0.05f);
	TestFalse(TEXT("a stick moved in a tap is no choice"), Wheel.IsOpen());
	Tick(0.06f);
	TestEqual(TEXT("a moment later it opens the wheel at once"), Wheel.GetMarked(), 4);
	PushRight(Wheel, FVector2D::ZeroVector);
	TestTrue(TEXT("B is taken"), Wheel.Press(B, false));
	TestFalse(TEXT("and closes it"), Wheel.IsOpen());
	TestTrue(TEXT("its release and the button's still end there"), Wheel.Release(B) && Wheel.Release(View));
	TestTrue(TEXT("with nothing chosen or sent on"), Wheel.TakeChosen() == INDEX_NONE && !Wheel.TakeTap());

	Open();
	TestTrue(TEXT("the D-pad is the wheel's"), Wheel.Press(EKeys::Gamepad_DPad_Down, false));
	Tick(0.02f);
	TestEqual(TEXT("and marks"), Wheel.GetMarked(), 4);
	Wheel.Press(EKeys::Gamepad_DPad_Right, false);
	Tick(0.02f);
	TestEqual(TEXT("two of its ways, what is between"), Wheel.GetMarked(), 3);
	Wheel.Release(EKeys::Gamepad_DPad_Down);
	Wheel.Release(EKeys::Gamepad_DPad_Right);
	Tick(1.0f);
	TestTrue(TEXT("a thumb off it leaves the mark"), Wheel.GetMarked() != INDEX_NONE);
	TestTrue(TEXT("any other button does nothing"), Wheel.Press(EKeys::Gamepad_FaceButton_Left, false) && Wheel.IsOpen());
	Wheel.Press(A, false);
	TestTrue(TEXT("A opens the marked one at once"), Wheel.TakeChosen() != INDEX_NONE && !Wheel.IsOpen());
	Wheel.Release(View);
	TestTrue(TEXT("and the button's release opens nothing more"), Wheel.TakeChosen() == INDEX_NONE && !Wheel.TakeTap());

	Open();
	PushRight(Wheel, FVector2D(1.0, 0.0));
	Tick(0.02f);
	TestTrue(TEXT("Y is taken"), Wheel.Press(EKeys::Gamepad_FaceButton_Top, false));
	TestFalse(TEXT("and closes it"), Wheel.IsOpen());
	TestTrue(TEXT("for chat, once"), Wheel.TakeChat() && !Wheel.TakeChat());
	PushRight(Wheel, FVector2D::ZeroVector);
	Wheel.Release(EKeys::Gamepad_FaceButton_Top);
	Wheel.Release(View);
	TestTrue(TEXT("and no window with it"), Wheel.TakeChosen() == INDEX_NONE && !Wheel.TakeTap());

	Wheel.Hold(MakePress(View), true);
	TestTrue(TEXT("a button with nothing else to do opens it at once"), Wheel.IsOpen());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGamepadWheelInputTest, "Mattekar.Input.Gamepad.WheelTakesThePad",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGamepadWheelInputTest::RunTest(const FString&)
{
	using Access = FAcBridgeInputTestAccess;
	FScopedGamepadSwitch Switch(false);
	const FKey View = EKeys::Gamepad_Special_Left;
	const FName WheelAction(TEXT("gamepad.windows"));
	const FName MapAction(TEXT("ui.map"));
	UAcBridgeInput* Input = NewObject<UAcBridgeInput>(GetTransientPackage());
	UAcLobbyDomain* Lobby = NewObject<UAcLobbyDomain>();
	Access::SetNativeLobby(*Input, *Lobby);
	Access::SetInWorld(*Input, true);
	FAcInputBindingSet Player;
	Player.ResetToPreset(EAcInputPreset::Modern);
	Input->ApplyCommittedBindings(Player);
	TestFalse(TEXT("off, the button is nobody's"), Access::PressForWheel(*Input, View));

	Switch.Set(true);
	Input->ApplyCommittedBindings(Player);
	FAcGamepadWheel& Wheel = Input->GetGamepadWheel();
	Input->SetCharacterHeadingDeg(0.0f);
	Input->SetCameraYawDeg(0.0f);
	const int32 Move = Access::AddStickBinding(*Input, TEXT("gamepad.move"), EKeys::Gamepad_Left2D);
	const int32 Look = Access::AddStickBinding(*Input, TEXT("gamepad.look"), EKeys::Gamepad_Right2D);
	const auto Walks = [&]()
	{
		uint32 Buttons = 0;
		Access::PushStick(*Input, Move, FVector2D(0.0, 1.0));
		return Access::TickMoveStick(*Input, Buttons, 0.1f).IsSet();
	};
	TestTrue(TEXT("the stick walks"), Walks());
	TestTrue(TEXT("the press is the wheel's"), Access::PressForWheel(*Input, View));
	TestTrue(TEXT("not yet open, as the map is on the button too"), Wheel.IsHeld() && !Wheel.IsOpen() && Walks());
	Wheel.NoteStick(EKeys::Gamepad_LeftY, 1.0f);
	Wheel.Tick(PlaceCount, DeadZone, 0.3f);
	TestTrue(TEXT("open, the character stands"), Wheel.IsOpen() && !Walks());
	const float Pitch = Input->GetCameraPitchDeg();
	Access::PushStick(*Input, Look, FVector2D(0.0, 1.0));
	Access::TickLookStick(*Input, 0.1f);
	TestEqual(TEXT("and the camera rests"), Input->GetCameraPitchDeg(), Pitch);
	TestTrue(TEXT("jump is not the game's meanwhile"), Access::PressForWheel(*Input, EKeys::Gamepad_FaceButton_Top));
	Wheel.Release(View);
	Wheel.Tick(PlaceCount, DeadZone, 0.02f);
	TestFalse(TEXT("closed with the stick still pushed, no walk starts"), Walks());
	Wheel.NoteStick(EKeys::Gamepad_LeftY, 0.0f);
	Wheel.Tick(PlaceCount, DeadZone, 0.02f);
	TestTrue(TEXT("until it has been at rest"), Walks());

	TestTrue(TEXT("the button goes down again before its tap was sent on"), Access::PressForWheel(*Input, View));
	Wheel.SetSending(true);
	TestFalse(TEXT("a tap on its way is not the wheel's again"), Access::PressForWheel(*Input, View));
	Wheel.SetSending(false);
	TestTrue(TEXT("and leaves the press after it with the wheel"), Wheel.Release(View));
	Wheel.TakeTap();
	Access::SetInWorld(*Input, false);
	TestFalse(TEXT("out of the world there is none"), Access::PressForWheel(*Input, View));
	Access::SetInWorld(*Input, true);
	TestTrue(TEXT("a press whose release is lost"), Access::PressForWheel(*Input, View));
	Wheel.Close();
	Switch.Set(false);
	TestFalse(TEXT("off, the next press is the game's"), Access::PressForWheel(*Input, View));
	TestFalse(TEXT("with its release"), Wheel.Release(View));
	Switch.Set(true);

	const auto Keys = [&Input, WheelAction, MapAction]()
	{
		return Input->FindGamepadKey(MapAction).ToString() + TEXT(" ") + Input->FindGamepadKey(WheelAction).ToString();
	};
	FName ConflictAction;
	EAcInputBindingDevice ConflictDevice = EAcInputBindingDevice::Gamepad;
	EAcInputBindingSlot ConflictSlot = EAcInputBindingSlot::Primary;
	FAcInputChord Chord;
	Chord.Key = EKeys::Gamepad_RightThumbstick;
	Player.FindMutable(TEXT("camera.recenter"), EAcInputBindingDevice::Gamepad, EAcInputBindingSlot::Primary)->Key = Chord.Key;
	TestTrue(TEXT("a used button can be shared by hand"), Player.TryAssign(WheelAction, EAcInputBindingDevice::Gamepad,
		EAcInputBindingSlot::Primary, Chord, ConflictAction, ConflictDevice, ConflictSlot));
	Input->ApplyCommittedBindings(Player);
	TestEqual(TEXT("the map keeps its own"), Keys(), TEXT("Gamepad_Special_Left Gamepad_RightThumbstick"));
	TestTrue(TEXT("and the wheel waits for a hold there"), Input->IsGamepadWheelShared());
	Player.FindMutable(TEXT("camera.recenter"), EAcInputBindingDevice::Gamepad, EAcInputBindingSlot::Primary)->Key =
		EKeys::Gamepad_DPad_Up;
	Input->ApplyCommittedBindings(Player);
	TestFalse(TEXT("a button of its own opens it at once"), Input->IsGamepadWheelShared());
	Player.FindMutable(WheelAction, EAcInputBindingDevice::Gamepad, EAcInputBindingSlot::Primary)->Key = View;
	Input->ApplyCommittedBindings(Player);
	TestEqual(TEXT("put back by hand, the map stays with it"), Keys(), TEXT("Gamepad_Special_Left Gamepad_Special_Left"));

	Player.ResetToPreset(EAcInputPreset::Modern);
	FAcInputChord* const Map = Player.FindMutable(MapAction, EAcInputBindingDevice::Gamepad, EAcInputBindingSlot::Primary);
	Map->Key = View;
	Input->ApplyCommittedBindings(Player);
	TestEqual(TEXT("a map the player put on the button leaves the wheel there"), Keys(),
		TEXT("Gamepad_Special_Left Gamepad_Special_Left"));
	Map->Key = FKey();
	Player.FindMutable(TEXT("move.jump"), EAcInputBindingDevice::Gamepad, EAcInputBindingSlot::Primary)->Key = View;
	Input->ApplyCommittedBindings(Player);
	TestEqual(TEXT("anything else there has it alone"), Keys(), TEXT("None None"));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGamepadWheelPictureTest, "Mattekar.Input.Gamepad.WheelFirstFrame",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGamepadWheelPictureTest::RunTest(const FString&)
{
	const TSharedRef<SAcGamepadWheel> Wheel = SNew(SAcGamepadWheel);
	TArray<SAcGamepadWheel::FPlace> Places;
	Places.SetNum(PlaceCount);
	Wheel->Show(MoveTemp(Places), INDEX_NONE, EKeys::Gamepad_Special_Left);
	Wheel->SlatePrepass(1.0f);
	const FVector2f View(1920.0f, 1080.0f);
	FArrangedChildren Children(EVisibility::Visible, true);
	Wheel->ArrangeChildren(FGeometry::MakeRoot(View, FSlateLayoutTransform()), Children);
	if (TestEqual(TEXT("the line of buttons"), Children.Num(), 1))
	{
		const FGeometry& Line = Children[0].Geometry;
		const FVector2f Top(Line.GetAbsolutePosition());
		TestTrue(TEXT("has a size before it was ever drawn"), Line.GetLocalSize().Y > 1.0f);
		TestTrue(TEXT("and is under the wheel"), Top.Y > View.Y * 0.75f && Top.Y + Line.GetLocalSize().Y < View.Y);
	}
	TestTrue(TEXT("it comes"), Wheel->Fade(true, false, 0.02f));
	TestTrue(TEXT("and goes"), Wheel->Fade(false, false, 0.01f));
	TestFalse(TEXT("all the way"), Wheel->Fade(false, false, 0.02f));
	Wheel->Fade(true, true, 0.0f);
	TestFalse(TEXT("or at once"), Wheel->Fade(false, true, 0.0f));
	return true;
}

#endif
