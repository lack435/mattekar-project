#pragma once

#include "AcGamepad.h"
#include "AcGamepadRepeat.h"
#include "Framework/Application/IInputProcessor.h"
#include "Input/Events.h"
#include "InputCoreTypes.h"
#include "Internationalization/Text.h"
#include "Templates/Function.h"
#include "UObject/WeakObjectPtrTemplates.h"

class FSlateApplication;
class FWidgetPath;
class SScrollBox;
class SWidget;
class UMattekarSettingsSubsystem;
class UUserWidget;

/** What a pad button does now, for the line along a shell's foot. */
struct FAcGamepadHint
{
	FKey Key;
	FText Label;
	/** The key's other half, where the two make one pair (LB and RB). */
	FKey OtherKey{};
	/** The key is held for it, and a ring about its picture fills meanwhile. */
	bool bHeld = false;
	/** The label is what the player looks for at a glance in a fight, so it is set larger. */
	bool bLarge = false;
};

/**
 * A full-screen shell a gamepad can play (#9506): the server lobby, the pre-world screens, the System Menu and Settings.
 * It keeps answering keys as it does the keyboard's; this is what the pad layer needs beyond them.
 */
class IAcGamepadShell
{
public:
	virtual ~IAcGamepadShell() = default;
	virtual UUserWidget& GetShellWidget() = 0;
	/** False while every press is the shell's to read raw (a binding capture). */
	virtual bool TakesGamepad() const { return true; }
	/** Lies over the other shells while it is open. */
	virtual bool IsOverOtherShells() const { return false; }
	/** The right stick turns a figure here, and scrolls nothing. */
	virtual bool TurnsFigure() const { return false; }
	/** What the right stick scrolls, wherever the focus is; null for the list the focused control is in. */
	virtual TSharedPtr<SScrollBox> FindScrolled() const { return nullptr; }
	/** Put the keyboard on the control the player should be on. */
	virtual void RestoreGamepadFocus() = 0;
	virtual TArray<FAcGamepadHint> GetGamepadHints() const = 0;
	/** The field takes a name, whose words start with a capital. */
	virtual bool TakesName(const SWidget& Field) const { return false; }
	/** The page shown: a focus lost is not given back to a control of another page. */
	virtual int32 GetGamepadPage() const { return 0; }
	/** The pad's first press after a click takes the focused control over from the mouse. */
	virtual void NotePadTakesOver() {}
	/** Start on the on-screen keyboard: the text is typed, go on from it. */
	virtual void FinishGamepadTyping() {}
};

namespace AcShellGamepad
{
	/** A shell answers from its construction to its destruction. */
	void Register(IAcGamepadShell& Shell);
	void Unregister(IAcGamepadShell& Shell);

	/**
	 * The gamepad play switch is on and the pad was used last: a control that holds the keyboard shows it whatever gave
	 * it the keyboard, and what a pad would press is named. Always false with the switch off.
	 */
	bool IsLeading();
	/**
	 * A shell control that is the mouse's alone without a pad takes the focus now: the pad is in use. A mouse click then
	 * leaves the keyboard with the page, as with the switch off (#10651). True from the pad's first press, a frame
	 * before IsLeading.
	 */
	bool MayFocus();
	/**
	 * Widget holds the focus and marks it: the pad leads, or the focus came by navigation. After a click it does not. A
	 * control that asks this draws AcUiKitStyle::MakeShellFocusOutline, and never Slate's own mark (#10350).
	 */
	bool ShowsFocus(const SWidget& Widget);
	/** Mouse's words for a hint, or Pad's while a gamepad is in use. */
	FText ForDevice(const FText& Mouse, const FText& Pad);
	/** Runs Changed, for as long as Listener lives, when IsLeading changes: a hint set once names the other device then. One each. */
	void FollowDevice(UObject& Listener, TFunction<void()> Changed);
	/** The right stick, dead-zoned (X right, Y up), one way at a time; zero at rest and unless the pad leads. */
	FVector2D GetFigureStick();
	/** A pad key in a shell with the switch on, so it means what the pad scheme says. */
	bool IsPadKey(const FKey& Key);

	/**
	 * The control inside Root a step in Direction (X right, Y down) goes to from Held, which is in Root too: straight on
	 * first, then what is least to the side. A row scrolled out of sight is only reached from its own list. Null when
	 * nothing lies that way.
	 */
	TSharedPtr<SWidget> FindBeside(SWidget& Root, const TSharedRef<SWidget>& Held, const FIntPoint& Direction);
	/**
	 * Where a new press up (-1) or down (1) at the end of a short column of buttons goes: its other end. Null when Held
	 * is in no such column, or in a list.
	 */
	TSharedPtr<SWidget> FindRound(SWidget& Root, const TSharedRef<SWidget>& Held, int32 Way);
	/**
	 * Up (-1) or down (1) from Current in a short column of Count entries: a new press goes round its ends, a held
	 * direction stops there.
	 */
	int32 StepInColumn(int32 Current, int32 Count, int32 Way, bool bRepeat);
	/** Gives Widget the keyboard as a pad's step does, with its focus edge, and scrolls it into view. */
	void FocusWidget(const TSharedRef<SWidget>& Widget);
	bool IsUnder(const TSharedPtr<SWidget>& Widget, const SWidget& Root);
	/** A pad key while a dropdown's list is open: up and down mark an option, A chooses it, B shuts the list. */
	void PressInOpenList(FSlateApplication& Slate, const FKey& Key, bool bRepeat);
	/** The D-pad key's direction (X right, Y down); zero for any other key. */
	FIntPoint FindDirection(const FKey& Key);
}

/**
 * The pad's layer over the shells, after the game's own preprocessor (which knows the device used last) and before the
 * System Menu's Start: the left stick moves as the D-pad does, the focus is never lost while the pad leads, and A on a text
 * field opens the on-screen keyboard. Nothing with ac.Gamepad off, and nothing in the world but the keyboard.
 */
class FAcShellGamepad : public IInputProcessor
{
public:
	explicit FAcShellGamepad(UMattekarSettingsSubsystem* InOwner);
	virtual ~FAcShellGamepad() override;

	virtual void Tick(const float DeltaSeconds, FSlateApplication& Slate, TSharedRef<ICursor> Cursor) override;
	virtual bool HandleKeyDownEvent(FSlateApplication& Slate, const FKeyEvent& Event) override;
	virtual bool HandleKeyUpEvent(FSlateApplication& Slate, const FKeyEvent& Event) override;
	virtual bool HandleAnalogInputEvent(FSlateApplication& Slate, const FAnalogInputEvent& Event) override;
	virtual bool HandleMouseButtonDownEvent(FSlateApplication& Slate, const FPointerEvent& Event) override;
	virtual const TCHAR* GetDebugName() const override { return TEXT("MattekarShellGamepad"); }

	void NoteFocusChanging(EFocusCause Cause);

protected:
	virtual EAcInputDevice GetDevice() const;
	virtual float GetStickDeadZone() const;
	/** The keyboard is the game's, or nobody's, so a shell may take it. */
	virtual bool MayTakeFocus() const;
	/** The control of the shell a click on Path landed on, which takes no focus from it: the pad's first press starts there. */
	void RememberClicked(const FWidgetPath& Path);

private:
	struct FStick
	{
		FVector2D Value{FVector2D::ZeroVector};
		float Age = 0.0f;
	};

	/** The keyboard focus is in this session's own viewport. */
	bool HoldsKeyboard(FSlateApplication& Slate) const;
	IAcGamepadShell* FindShell() const;
	void KeepFocus(FSlateApplication& Slate, IAcGamepadShell& Shell, float DeltaSeconds);
	void RememberFocus(const TSharedRef<SWidget>& Widget, int32 Page);
	bool FocusLast(FSlateApplication& Slate, const SWidget& Root, int32 Page);
	/** Gives the focused control its focus again as the pad's, or the shell its focus back; whether that was needed. */
	bool RevealFocus(FSlateApplication& Slate, IAcGamepadShell& Shell);
	void ShowHints(IAcGamepadShell* Shell);
	void Scroll(FSlateApplication& Slate, const IAcGamepadShell& Shell, float DeltaSeconds) const;
	bool TakeKeyDown(FSlateApplication& Slate, const FKeyEvent& Event);

	TWeakObjectPtr<UMattekarSettingsSubsystem> Owner;
	FStick Left;
	FStick Right;
	FAcStickDirection Direction;
	FAcStickAxis FigureAxis;
	FInputDeviceId StickDevice;
	struct FLastFocus
	{
		TWeakPtr<SWidget> Widget;
		int32 Page = 0;
	};
	/** Where the keyboard was in the shell, or what was clicked, the latest last: what is still usable on the page shown takes it back. */
	TArray<FLastFocus> LastFocuses;
	/** Keys whose press was taken here, so their release is too. */
	TSet<FKey> TakenKeys;
	TSharedPtr<class SAcGamepadHintBar> HintBar;
	float SecondsDisabled = 0.0f;
	bool bFocusFromPointer = false;
};
