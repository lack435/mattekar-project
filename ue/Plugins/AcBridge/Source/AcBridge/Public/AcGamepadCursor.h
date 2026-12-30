#pragma once

#include "InputCoreTypes.h"
#include "Math/Box2D.h"
#include "Math/Vector2D.h"
#include "Misc/Optional.h"

/**
 * The gamepad's cursor for windows (#9506): while it is on, the left stick moves a pointer of its own and the buttons
 * press with it, so every window a mouse can use answers to the pad. A window that opens turns it on, the last one
 * closing turns it off, and the player can do either. It moves Slate's stand-in cursor, never the desktop's, and gives
 * Slate the real one back when it goes off.
 */
class ACBRIDGE_API FAcGamepadCursor final
{
public:
	/** A frame's facts: whether the game may show it, whether the pad was used last, and the open windows. */
	void Follow(bool bCanUse, bool bPadInUse, TConstArrayView<const void*> OpenWindows);
	/** Window counts as newly opened: the pad goes to it, wherever the player had taken it. */
	void Forget(const void* Window) { KnownWindows.Remove(Window); }
	/** The player's own on and off. */
	void Toggle();
	void Dismiss();
	/** The mouse was used: off until the pad is used again. Whether it had been on. */
	bool GiveWay();
	bool IsOn() const { return bOn; }
	/** It comes on as soon as the pad is in use. */
	bool IsWanted() const { return bWanted; }

	/** A pad button while the cursor is on: whether it is the cursor's, and so nothing else's. */
	bool Press(const FKey& Key, bool bRepeat);
	/** Key's press was acted on for the cursor by its owner: its repeats and release are the cursor's too. */
	void Take(const FKey& Key) { Taken.Add(Key); }
	/** Whether the press being let go was the cursor's. */
	bool Release(const FKey& Key);
	void NoteStick(const FKey& Key, float Value);

	/** Moves by the left stick inside View (absolute pixels) and scrolls by the right one. */
	void Move(const FBox2D& View, float StickDeadZone, float DeltaSeconds);
	/** The right stick alone, over At or where the cursor is; whether it turned the wheel. */
	bool Scroll(float StickDeadZone, float DeltaSeconds, const TOptional<FVector2D>& At = {});
	/** What the pointer does for the windows' own mark (FAcGamepadFocus). */
	void Hold(bool bDown) { SendButton(EKeys::LeftMouseButton, bDown); }
	void Click(const FKey& Button);
	void DoubleClick() { SendDoubleClick(); }
	/** Closer or up for more than 0. */
	void Wheel(float Notches) { SendWheel(Notches, Position); }
	/** Lets go of the left button without what it was on taking it as a click. */
	void HoldNoMore();
	void PlaceAt(const FVector2D& NewPosition);
	const FVector2D& GetPosition() const { return Position; }
	bool IsPressed() const { return Held.Contains(EKeys::LeftMouseButton); }
	/** Tabs to step by (LB and RB), read once. */
	int32 TakeTabStep();
	/** Tooltips show their full detail, as while Ctrl is held: the right stick's press asks for it, and the next for less. */
	bool ShowsDetail() const { return bOn && bDetail; }
	/** A was pressed and let go since the last call: a text field may have been clicked. */
	bool TakeClick();
	/** Its own pointer events are going through Slate: they are not the mouse's. */
	bool IsSending() const { return bSending; }

	/** Pixels a second for a dead-zoned push, FullSeconds after the stick was last short of its edge. */
	static double Speed(double Push, double FullSeconds, double ViewHeight, bool bOverControl);

#if WITH_DEV_AUTOMATION_TESTS
	/** A test paints no windows: the interface is this area alone. */
	void SetInterfaceForTest(const FBox2D& Area) { InterfaceForTest = Area; }
#endif

private:
	void SetOn(bool bNewOn);
	void SendButton(const FKey& Button, bool bDown);
	void SendDoubleClick();
	void SendMove();
	void SendWheel(float Notches, const FVector2D& At);
	/** On the interface: the world is not pressed with it. */
	bool IsOverInterface() const;

	bool bOn = false;
	bool bWanted = false;
	bool bSending = false;
	bool bClicked = false;
	/** Turned on by a button: a stick still walking the character moves nothing until it has come to rest. */
	bool bWaitsForRest = false;
	TSet<const void*> KnownWindows;
	/** Pad buttons whose press the cursor took, and the mouse buttons it holds down. */
	TSet<FKey> Taken;
	TSet<FKey> Held;
	FVector2D Position{FVector2D::ZeroVector};
	FVector2D SentPosition{FVector2D::ZeroVector};
	FVector2D LeftStick{FVector2D::ZeroVector};
	double RightStickY = 0.0;
	double FullSeconds = 0.0;
	double WheelNotches = 0.0;
	int32 TabStep = 0;
	bool bDetail = false;
#if WITH_DEV_AUTOMATION_TESTS
	TOptional<FBox2D> InterfaceForTest;
#endif
};
