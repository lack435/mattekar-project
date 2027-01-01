#pragma once

#include "AcShellGamepad.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcGamepad.h"
#include "AcUiPresentation.h"
#include "Kit/AcUiKitStyle.h"

#include "Framework/Application/SlateApplication.h"
#include "HAL/IConsoleManager.h"
#include "Input/HittestGrid.h"
#include "Layout/WidgetPath.h"
#include "Rendering/DrawElements.h"
#include "Types/PaintArgs.h"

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

		/** Whether Widget, painted by itself, draws the kit's focus edge. */
		static bool DrawsEdge(const SWidget& Widget, const TSharedRef<SWindow>& Window)
		{
			const FVector2D Size(320.0, 48.0);
			FHittestGrid Grid;
			Grid.SetHittestArea(FVector2f::ZeroVector, FVector2f(Size));
			FSlateWindowElementList Elements(Window);
			Widget.Paint(FPaintArgs(nullptr, Grid, FVector2D::ZeroVector, 0.0, 0.0f),
				FGeometry::MakeRoot(Size, FSlateLayoutTransform()), FSlateRect(FVector2D::ZeroVector, Size), Elements, 0,
				FWidgetStyle(), true);
			const FLinearColor Edge = AcUiKitStyle::ShellFocusEdge(AcUiPresentation::IsHighContrast());
			for (const FSlateRoundedBoxElement& Box :
				Elements.GetUncachedDrawElements().Get<static_cast<uint8>(EElementType::ET_RoundedBox)>())
			{
				const FLinearColor Drawn = Box.GetOutlineColor();
				if (Box.GetOutlineWeight() > 1.0f && Drawn.A > 0.5f && Drawn.CopyWithNewOpacity(1.0f).Equals(Edge.CopyWithNewOpacity(1.0f), 0.01f))
				{
					return true;
				}
			}
			return false;
		}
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
		/** A press right after the mouse chose the focused control. */
		void NoteClick()
		{
			Device = EAcInputDevice::MouseKeyboard;
			Frame();
			NoteFocusChanging(EFocusCause::Mouse);
		}
		/** A left click on Widget as Slate routes one: whoever takes the focus from it, and the click itself. */
		bool Click(const TSharedRef<SWidget>& Widget)
		{
			FSlateApplication& Slate = FSlateApplication::Get();
			Device = EAcInputDevice::MouseKeyboard;
			Frame();
			FWidgetPath Found;
			if (!Slate.GeneratePathToWidgetUnchecked(Widget, Found))
			{
				return false;
			}
			// Slate asks a path under the mouse where the pointer lies on each widget.
			TArray<FWidgetAndPointer> Under;
			for (int32 Index = 0; Index < Found.Widgets.Num(); ++Index)
			{
				Under.Emplace(Found.Widgets[Index], TOptional<FVirtualPointerPosition>());
			}
			const FWidgetPath Path(Under);
			const FGeometry& Place = Path.Widgets.Last().Geometry;
			const FVector2D Position = Place.LocalToAbsolute(Place.GetLocalSize() * 0.5);
			const auto Send = [&](bool bDown)
			{
				const FPointerEvent Event(Slate.GetUserIndexForMouse(), FSlateApplication::CursorPointerIndex, Position, Position,
					bDown ? TSet<FKey>({EKeys::LeftMouseButton}) : TSet<FKey>(), EKeys::LeftMouseButton, 0.0f, FModifierKeysState());
				if (bDown)
				{
					HandleMouseButtonDownEvent(Slate, Event);
					// The test's window is none the mouse could be found over.
					RememberClicked(Path);
					Slate.RoutePointerDownEvent(Path, Event);
				}
				else
				{
					Slate.RoutePointerUpEvent(Path, Event);
				}
			};
			Send(true);
			NoteFocusChanging(EFocusCause::Mouse);
			Send(false);
			Slate.DismissAllMenus();
			return true;
		}
		/** The left stick held over; Frame makes the presses of it. */
		void PushStick(const FVector2D& Value) { PushAxes(EKeys::Gamepad_LeftX, EKeys::Gamepad_LeftY, Value); }
		void PushRightStick(const FVector2D& Value) { PushAxes(EKeys::Gamepad_RightX, EKeys::Gamepad_RightY, Value); }
		void Frame() { Tick(1.0f / 60.0f, FSlateApplication::Get(), FSlateApplication::Get().GetPlatformCursor().ToSharedRef()); }

	private:
		void PushAxes(const FKey& X, const FKey& Y, const FVector2D& Value)
		{
			FSlateApplication& Slate = FSlateApplication::Get();
			for (const TPair<FKey, double>& Axis : {TPair<FKey, double>(X, Value.X), TPair<FKey, double>(Y, Value.Y)})
			{
				HandleAnalogInputEvent(Slate, FAnalogInputEvent(Axis.Key, FModifierKeysState(), Slate.GetUserIndexForKeyboard(),
					false, 0, 0, static_cast<float>(Axis.Value)));
			}
		}

		EAcInputDevice GetDevice() const override { return Device; }
		float GetStickDeadZone() const override { return 0.2f; }
		bool MayTakeFocus() const override { return true; }
	};
}

#endif
