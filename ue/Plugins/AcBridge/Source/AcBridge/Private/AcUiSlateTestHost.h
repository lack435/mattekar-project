#pragma once

// Automation-test host for kit controls that take the keyboard (text fields, text areas,
// steppers): the content goes in a registered virtual window (no OS window), so Slate can focus
// it and route keys to it as a keyboard does, and the editor's keyboard focus comes back when the
// test ends.

#if WITH_DEV_AUTOMATION_TESTS

#include "CoreMinimal.h"
#include "Framework/Application/SlateApplication.h"
#include "Input/Events.h"
#include "Input/HittestGrid.h"
#include "Rendering/DrawElements.h"
#include "Types/PaintArgs.h"
#include "Widgets/SVirtualWindow.h"

struct FAcUiSlateTestHost
{
	TSharedRef<SVirtualWindow> Window;
	TWeakPtr<SWidget> PreviousFocus;

	explicit FAcUiSlateTestHost(const TSharedRef<SWidget>& Content, FVector2D Size = FVector2D(640.0, 360.0))
		: Window(SNew(SVirtualWindow).Size(Size))
	{
		FSlateApplication& Slate = FSlateApplication::Get();
		PreviousFocus = Slate.GetKeyboardFocusedWidget();
		Slate.ClearKeyboardFocus(EFocusCause::SetDirectly);
		Window->SetContent(Content);
		Slate.RegisterVirtualWindow(Window);
		Prepass();
	}

	~FAcUiSlateTestHost()
	{
		FSlateApplication& Slate = FSlateApplication::Get();
		Slate.UnregisterVirtualWindow(Window);
		if (const TSharedPtr<SWidget> Previous = PreviousFocus.Pin())
		{
			Slate.SetKeyboardFocus(Previous, EFocusCause::SetDirectly);
		}
		else
		{
			Slate.ClearKeyboardFocus(EFocusCause::SetDirectly);
		}
	}

	/** Lay the tree out (and update its bound attributes) again. */
	void Prepass() const
	{
		Window->SlatePrepass(1.0f);
	}

	/** Paint once without a renderer, which places every widget; Seconds pass for what moves, such as an animated scroll. */
	void Paint(const FVector2D& Size, float Seconds = 0.0f) const
	{
		FHittestGrid Grid;
		Grid.SetHittestArea(FVector2f::ZeroVector, FVector2f(Size));
		FSlateWindowElementList Elements(Window);
		Window->Paint(FPaintArgs(nullptr, Grid, FVector2D::ZeroVector, 0.0, Seconds),
			FGeometry::MakeRoot(Size, FSlateLayoutTransform()), FSlateRect(FVector2D::ZeroVector, Size), Elements, 0,
			FWidgetStyle(), true);
	}

	/** Type Text into whatever holds the keyboard, one character event each, as a keyboard does. */
	static void Type(const FString& Text)
	{
		FSlateApplication& Slate = FSlateApplication::Get();
		for (const TCHAR Character : Text)
		{
			Slate.ProcessKeyCharEvent(FCharacterEvent(Character, FModifierKeysState(),
				Slate.GetUserIndexForKeyboard(), false));
		}
	}

	/** Press and release Enter as Windows delivers it: the key down, its character, the key up. */
	static void PressEnter()
	{
		FSlateApplication& Slate = FSlateApplication::Get();
		const uint32 User = Slate.GetUserIndexForKeyboard();
		Slate.ProcessKeyDownEvent(FKeyEvent(EKeys::Enter, FModifierKeysState(), User, false, 0, 0));
		Slate.ProcessKeyCharEvent(FCharacterEvent(TEXT('\r'), FModifierKeysState(), User, false));
		Slate.ProcessKeyUpEvent(FKeyEvent(EKeys::Enter, FModifierKeysState(), User, false, 0, 0));
	}

	/** Press and release BackSpace as Windows delivers it: the key down, its character (8), the key up. */
	static void PressBackSpace()
	{
		FSlateApplication& Slate = FSlateApplication::Get();
		const uint32 User = Slate.GetUserIndexForKeyboard();
		Slate.ProcessKeyDownEvent(FKeyEvent(EKeys::BackSpace, FModifierKeysState(), User, false, 0, 0));
		Slate.ProcessKeyCharEvent(FCharacterEvent(static_cast<TCHAR>(8), FModifierKeysState(), User, false));
		Slate.ProcessKeyUpEvent(FKeyEvent(EKeys::BackSpace, FModifierKeysState(), User, false, 0, 0));
	}

	/** Press and release one key (no character event) with the given modifiers held. */
	static void PressKey(const FKey& Key, const FModifierKeysState& Modifiers = FModifierKeysState())
	{
		FSlateApplication& Slate = FSlateApplication::Get();
		const uint32 User = Slate.GetUserIndexForKeyboard();
		Slate.ProcessKeyDownEvent(FKeyEvent(Key, Modifiers, User, false, 0, 0));
		Slate.ProcessKeyUpEvent(FKeyEvent(Key, Modifiers, User, false, 0, 0));
	}
};

#endif // WITH_DEV_AUTOMATION_TESTS
