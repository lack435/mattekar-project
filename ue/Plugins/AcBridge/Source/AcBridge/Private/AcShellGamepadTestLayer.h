#pragma once

#include "AcShellGamepad.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcGamepad.h"

#include "Framework/Application/SlateApplication.h"
#include "HAL/IConsoleManager.h"

/** What the shells' gamepad tests press through: the switch, and the pad's layer. */
namespace AcShellGamepadTests
{
	class FScopedPad final
	{
	public:
		explicit FScopedPad(bool bOn)
			: Variable(*IConsoleManager::Get().FindConsoleVariable(TEXT("ac.Gamepad")))
			, Previous(Variable.GetInt())
		{
			Variable.SetWithCurrentPriority(bOn ? 1 : 0);
			// Whatever session an earlier test left behind.
			AcGamepad::SetSessionBackend(true);
		}
		~FScopedPad()
		{
			AcGamepad::SetSessionBackend({});
			Variable.SetWithCurrentPriority(Previous);
		}

	private:
		IConsoleVariable& Variable;
		int32 Previous = 0;
	};

	/** Slate asks a widget for its mark in private. */
	class FFocusMark : public SWidget
	{
	public:
		static bool Has(const SWidget& Widget) { return (Widget.*(&FFocusMark::GetFocusBrush))() != nullptr; }
	};

	/** The layer with a device of the test's own, and no game viewport to ask for the keyboard. */
	class FTestLayer final : public FAcShellGamepad
	{
	public:
		FTestLayer() : FAcShellGamepad(nullptr) {}

		EAcInputDevice Device = EAcInputDevice::Gamepad;

		/** A key as Slate delivers it: the layer first, then the focused control. Whether the layer kept it. */
		bool Press(const FKey& Key, bool bRepeat = false)
		{
			FSlateApplication& Slate = FSlateApplication::Get();
			const FKeyEvent Event(Key, FModifierKeysState(), Slate.GetUserIndexForKeyboard(), bRepeat, 0, 0);
			if (HandleKeyDownEvent(Slate, Event))
			{
				HandleKeyUpEvent(Slate, Event);
				return true;
			}
			Slate.ProcessKeyDownEvent(Event);
			Slate.ProcessKeyUpEvent(Event);
			return false;
		}
		void Frame() { Tick(1.0f / 60.0f, FSlateApplication::Get(), FSlateApplication::Get().GetPlatformCursor().ToSharedRef()); }

	private:
		EAcInputDevice GetDevice() const override { return Device; }
		float GetStickDeadZone() const override { return 0.2f; }
		bool MayTakeFocus() const override { return true; }
	};
}

#endif
