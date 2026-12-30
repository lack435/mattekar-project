#pragma once

#include "UObject/WeakObjectPtr.h"

class UMattekarCursorSubsystem;
struct FPointerEvent;

/**
 * The system's pointer while a gamepad plays (#10359): not drawn over the game's window, and pointing at nothing there, so
 * that no button it was left on lights up or shows a tooltip. The input source owns it, in the shells as in the world.
 */
class ACBRIDGE_API FAcGamepadPointer final
{
public:
	/**
	 * A frame. bAway: the pad was used last and the game is the window in front. bPadHasCursor: the pad's own free cursor
	 * is on, and has Slate's.
	 */
	void Follow(bool bAway, bool bPadHasCursor, UMattekarCursorSubsystem* Cursor);
	/** Slate's cursor is off the screen; the system's stays where the mouse left it. */
	bool IsParked() const { return bParked; }
	/**
	 * The mouse or the keyboard was used: the pointer is back now, where it is. bPadHadCursor: the pad's own cursor just
	 * gave way to it. Whether Slate's had been elsewhere.
	 */
	bool Return(bool bPadHadCursor = false);
	/** Event, which came from the parked cursor, where the pointer is. */
	static FPointerEvent MoveToPointer(const FPointerEvent& Event);

private:
	/** Where the lease that hides it is held. */
	TWeakObjectPtr<UMattekarCursorSubsystem> HiddenIn;
	bool bParked = false;
};
