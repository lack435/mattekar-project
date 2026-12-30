#pragma once

#include "CoreMinimal.h"
#include "InputCoreTypes.h"
#include "Containers/Set.h"
#include "Framework/Application/IInputProcessor.h"

class SWidget;
class UAcBridgeInput;

/** Windows navigation keys retain their physical numpad identity before Slate drops the extended bit. */
class FAcNumPadNavigationQueue final
{
public:
	void Note(uint32 VirtualKey, bool bExtended, bool bDown, uint64 Frame);
	FKey Take(uint32 VirtualKey, bool bDown, uint64 Frame);

private:
	struct FEntry
	{
		uint32 VirtualKey = 0;
		bool bDown = false;
		FKey Key;
		uint64 Frame = 0;
	};
	TArray<FEntry, TInlineAllocator<16>> Entries;
};

/**
 * #3713: which Enter key events were Num Enter. UE reads both Enter keys as Enter; only the Windows key message's
 * extended bit tells them apart, and it never reaches Slate. A message handler notes each Enter message as it arrives,
 * and the translator below takes the notes back as the key events come through, in the same order (UE pumps the
 * messages and dispatches them in turn, within the frame).
 */
class FAcNumPadEnterQueue final
{
public:
	void Note(bool bDown, bool bNumPad, uint64 Frame);
	/**
	 * Whether the Enter key event (a press or a release) now arriving in Frame was Num Enter; false when none was
	 * noted. A note from before the previous frame is one whose event never came through, and is dropped.
	 */
	bool Take(bool bDown, uint64 Frame);

private:
	struct FEntry
	{
		bool bDown = false;
		bool bNumPad = false;
		uint64 Frame = 0;
	};
	TArray<FEntry, TInlineAllocator<4>> Entries;
};

/**
 * #3713: sends a Num Enter press and release on as AcInputKeys::NumPadEnter in place of Enter, except into a text box,
 * where it stays Enter. One for the process, however many game inputs are live (multi-client PIE), and ahead of every
 * other input preprocessor (EInputPreProcessorType::PreEngine), so every Enter key event takes its note.
 */
class FAcNumPadEnterTranslator final : public IInputProcessor
{
public:
	/** Live while any game input holds it: UAcBridgeInput's, from its bind to its shutdown. */
	static void Acquire();
	static void Release();

	/** The Windows message handler's notes (tests note their own). */
	FAcNumPadEnterQueue& GetQueue() { return Queue; }
	FAcNumPadNavigationQueue& GetNavigationQueue() { return NavigationQueue; }

	virtual void Tick(const float DeltaTime, FSlateApplication& SlateApp, TSharedRef<ICursor> Cursor) override {}
	virtual bool HandleKeyDownEvent(FSlateApplication& SlateApp, const FKeyEvent& Event) override;
	virtual bool HandleKeyUpEvent(FSlateApplication& SlateApp, const FKeyEvent& Event) override;
	virtual const TCHAR* GetDebugName() const override { return TEXT("MattekarNumPadEnter"); }

private:
	/** True: the Enter event was Num Enter's and went on as Num Enter (Enter swallowed). */
	bool Route(FSlateApplication& SlateApp, const FKeyEvent& Event, bool bDown);

	FAcNumPadEnterQueue Queue;
	FAcNumPadNavigationQueue NavigationQueue;
	TSet<FKey> TranslatedKeys;
	bool bRoutingTranslatedKey = false;
	/** A Num Enter press went on as Num Enter, so its release does too. */
	bool bNumPadEnterSent = false;
};

// Slate input preprocessor: sees raw mouse buttons BEFORE Slate routes them to the
// game viewport. Hiding the cursor here on RMB-down matters for ordering: the
// viewport decides its capture flavor at acquire time (FSceneViewport::
// AcquireFocusAndCapture) -- cursor visible selects the cursor-pin path, whose
// per-move SetCursorPos revert injects reverse deltas that cancel mouse-look;
// cursor hidden selects high-precision raw input (the FPS path, clean deltas).
// Enhanced Input's own RMB action fires later in the frame, after capture is
// already acquired, so it cannot do this. LMB orbit explicitly acquires raw capture
// after its drag threshold and consumes the drag, leaving ordinary clicks routed.
//
// It also owns the two modifier CHORDS (Shift+backtick, Shift+Esc), which do get
// consumed. Enhanced Input is the wrong layer for those: a chorded trigger still lets
// the base Tilde action fire, so Shift+backtick would open the console AND draw the
// character's weapon. A consumed key-down never reaches the viewport, so the plain-key
// action cannot see it.
//
// Kept a global class (not namespaced): UAcBridgeInput friends it by simple name.
class FAcGameInputPreprocessor : public IInputProcessor
{
public:
	explicit FAcGameInputPreprocessor(UAcBridgeInput* InOwner);
	~FAcGameInputPreprocessor() override;
	void ResetForwardedMouseButtons();

	virtual void Tick(const float DeltaTime, FSlateApplication& SlateApp, TSharedRef<ICursor> Cursor) override;
	virtual bool HandleKeyDownEvent(FSlateApplication& SlateApp, const FKeyEvent& Event) override;
	virtual bool HandleKeyUpEvent(FSlateApplication& SlateApp, const FKeyEvent& Event) override;
	virtual bool HandleAnalogInputEvent(FSlateApplication& SlateApp, const FAnalogInputEvent& Event) override;
	virtual bool HandleMouseButtonDownEvent(FSlateApplication& SlateApp, const FPointerEvent& Event) override;
	virtual bool HandleMouseButtonDoubleClickEvent(FSlateApplication& SlateApp, const FPointerEvent& Event) override;
	virtual bool HandleMouseMoveEvent(FSlateApplication& SlateApp, const FPointerEvent& Event) override;
	virtual bool HandleMouseButtonUpEvent(FSlateApplication& SlateApp, const FPointerEvent& Event) override;
	/** Notes whether the wheel is over Mattekar UI (#2430) and never consumes it: the UI under it scrolls first. */
	virtual bool HandleMouseWheelOrGestureEvent(FSlateApplication& SlateApp, const FPointerEvent& WheelEvent,
		const FPointerEvent* GestureEvent) override;

private:
	friend struct FAcBridgeInputTestAccess;
	void AddKeyboardRoot(const TSharedRef<SWidget>& Root);
	/** Suppressed input, a HUD panel or a Decal window keeps this press out of the world (and the orbit). */
	bool IsPressKeptFromWorld(const FPointerEvent& Event) const;
	/** The event is the gamepad cursor's own, for the interface alone: not the mouse's, and nothing of the world's. */
	bool IsGamepadCursorSending() const;
	/** The pointer was away for the gamepad and is back: this event of the mouse is to be sent again from where it is. */
	bool BringPointerBack();
	bool TryForwardAuxiliaryMousePress(FSlateApplication& SlateApp, const FPointerEvent& Event);
	void ForwardMouseButton(const FPointerEvent& Event, bool bPressed);
	TWeakObjectPtr<UAcBridgeInput> Owner;
	TArray<TWeakPtr<SWidget>> KeyboardRoots;
	TSet<FKey> ForwardedMouseButtons;
	/** #3699: a right press swallowed under a button look; its release is swallowed too. */
	bool bRightPressSwallowed = false;
};
