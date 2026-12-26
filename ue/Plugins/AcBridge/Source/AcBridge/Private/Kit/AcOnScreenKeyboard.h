#pragma once

#include "InputCoreTypes.h"
#include "Layout/SlateRect.h"
#include "Internationalization/Text.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"

class FSlateApplication;
class SWidget;
class UGameViewportClient;
struct FKeyEvent;

/**
 * The gamepad's on-screen keyboard (#9506). The text field keeps the keyboard focus and its own rules (its limit, its
 * dots for a password, the caret in view on a long line): this types into it, so it never holds what was typed. The pad
 * layer (FAcShellGamepad) opens it on a shell's field and feeds it the pad's keys, UAcGamepadTypingDomain opens it in the
 * world; the mouse or a real keyboard closes it.
 *
 * D-pad or left stick moves, A types, X deletes, Y is a space, LB and RB move the caret, LT is shift, RT the symbols,
 * Start is done, B or View closes.
 */
namespace AcOnScreenKeyboard
{
	struct FOptions
	{
		/** The Done key's word ("Done" when empty). */
		FText DoneLabel;
		/** Start or the Done key, after the keyboard has closed. Unset: it only closes. */
		TFunction<void()> OnDone;
		/** Up from the top row, such as a chat entry's earlier lines; false lets the move wrap to the bottom row. */
		TFunction<bool()> OnPastTop;
		/** The right stick's press, such as a chat entry's channel; unset, it does nothing. */
		FText OptionLabel;
		TFunction<void()> OnOption;
		/** The right stick, such as to read back in the chat over the entry: how many views further down this frame. */
		FText ScrollLabel;
		TFunction<void(float)> OnScroll;
		/** On the screen, what the typing is about, such as the chat's lines: the keyboard stands beside or above it. */
		TOptional<FSlateRect> KeepInSight;
		/** A name: its first letter, and each after a space or a hyphen, starts as a capital. */
		bool bCapitalizeNames = false;
	};

	/** Opens over Viewport for Field, which holds the keyboard focus. Without a viewport it works unseen (tests). */
	void Open(const TSharedRef<SWidget>& Field, UGameViewportClient* Viewport, FOptions Options = FOptions());
	void Close();
	bool IsOpen();
	/** Closes once Field no longer holds the focus. */
	void Tick(FSlateApplication& Slate);
	/** The right stick, up positive, past its dead zone. */
	void Scroll(float Push, float DeltaSeconds);
	/** Enter straight to a single-line field, so its owner takes the text as typed: a chat line goes out. */
	void PressEnter(SWidget& Field);
	void HandlePadKey(FSlateApplication& Slate, const FKeyEvent& Event);
	/**
	 * How far the keyboard stands from the view's foot: low, so what the screen shows stays in sight, and straight above
	 * the field where it would cover it. All in layout units, the field's rectangle from the view's corner.
	 */
	float FindBottomGap(const FVector2D& View, const FVector2D& Panel, const FSlateRect& Field);
	/** Where the keyboard's left side stands to be clear of Kept with its foot low; unset when that is no matter, or no room. */
	TOptional<float> FindLeftBeside(const FVector2D& View, const FVector2D& Panel, const FSlateRect& Kept);
	/** The highlighted key's label (tests and tooling). */
	FString GetHighlighted();
}
