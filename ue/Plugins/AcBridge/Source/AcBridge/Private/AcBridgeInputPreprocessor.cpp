// === AcBridgeInput: Slate input preprocessor ===
// Out-of-line handler bodies for FAcGameInputPreprocessor (raw mouse/key routing
// before the game viewport). Split out of AcBridgeInput.cpp (verbatim bodies).

#include "AcBridgeInputPreprocessor.h"
#include "AcBridgeInput.h"
#include "AcTargetHud.h"
#include "AcUiFocusPolicy.h"
#include "AcWindowsApplication.h"
#include "InputActionValue.h"
#include "InputCoreTypes.h"
#include "InputKeyEventArgs.h"
#include "Framework/Application/SlateApplication.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformTime.h"
#include "Layout/WidgetPath.h"
#include "Slate/SGameLayerManager.h"
#include "UnrealEngine.h"
#include "Widgets/SViewport.h"

static TArray<TWeakPtr<SWidget>> GNumPadKeyboardRoots;

static bool IsInsideKeyboardRoots(const TSharedPtr<SWidget>& Focused,
	const TArray<TWeakPtr<SWidget>>& Roots)
{
	for (TSharedPtr<SWidget> Widget = Focused; Widget.IsValid(); Widget = Widget->GetParentWidget())
	{
		for (const TWeakPtr<SWidget>& Root : Roots)
		{
			if (Root.Pin() == Widget) { return true; }
		}
	}
	return false;
}

FAcGameInputPreprocessor::FAcGameInputPreprocessor(UAcBridgeInput* InOwner) : Owner(InOwner)
{
	const APlayerController* Controller = InOwner ? InOwner->BoundPC.Get() : nullptr;
	const UWorld* World = Controller ? Controller->GetWorld() : nullptr;
	const UGameViewportClient* Viewport = World ? World->GetGameViewport() : nullptr;
	if (Viewport)
	{
		if (const TSharedPtr<SViewport> Widget = Viewport->GetGameViewportWidget())
		{
			AddKeyboardRoot(Widget.ToSharedRef());
		}
		if (const TSharedPtr<IGameLayerManager> Layers = Viewport->GetGameLayerManager())
		{
			AddKeyboardRoot(Layers->AsWidget());
		}
	}
}

FAcGameInputPreprocessor::~FAcGameInputPreprocessor()
{
	for (const TWeakPtr<SWidget>& Root : KeyboardRoots)
	{
		GNumPadKeyboardRoots.RemoveSingle(Root);
	}
}

void FAcGameInputPreprocessor::AddKeyboardRoot(const TSharedRef<SWidget>& Root)
{
	KeyboardRoots.Add(Root);
	GNumPadKeyboardRoots.Add(Root);
}

#if PLATFORM_WINDOWS
#include "Windows/WindowsApplication.h"
#include "Windows/AllowWindowsPlatformTypes.h"
#include <Windows.h>
#include "Windows/HideWindowsPlatformTypes.h"

/** Notes each Enter key message, and whether it was Num Enter (the extended-key bit, lParam bit 24). */
class FAcNumPadEnterWatcher final : public IWindowsMessageHandler
{
public:
	FAcNumPadEnterWatcher(FAcNumPadEnterQueue& InQueue, FAcNumPadNavigationQueue& InNavigationQueue)
		: Queue(InQueue), NavigationQueue(InNavigationQueue) {}

	virtual bool ProcessMessage(HWND, uint32 Message, WPARAM WParam, LPARAM LParam, int32&) override
	{
		const bool bDown = Message == WM_KEYDOWN || Message == WM_SYSKEYDOWN;
		if (bDown || Message == WM_KEYUP || Message == WM_SYSKEYUP)
		{
			NavigationQueue.Note(static_cast<uint32>(WParam), (LParam & 0x1000000) != 0, bDown, GFrameCounter);
		}
		if (WParam == VK_RETURN && (bDown || Message == WM_KEYUP || Message == WM_SYSKEYUP))
		{
			Queue.Note(bDown, (LParam & 0x1000000) != 0, GFrameCounter);
		}
		return false;
	}

private:
	FAcNumPadEnterQueue& Queue;
	FAcNumPadNavigationQueue& NavigationQueue;
};

static TUniquePtr<FAcNumPadEnterWatcher> GNumPadEnterWatcher;
#endif

static TSharedPtr<FAcNumPadEnterTranslator> GNumPadEnterTranslator;
static int32 GNumPadEnterHolders = 0;

void FAcNumPadNavigationQueue::Note(uint32 VirtualKey, bool bExtended, bool bDown, uint64 Frame)
{
	FKey Key;
	// Windows VK values; these keys share their scan with the numpad, unlike the extended cluster.
	switch (VirtualKey)
	{
	case 0x2D: Key = EKeys::NumPadZero; break;
	case 0x23: Key = EKeys::NumPadOne; break;
	case 0x28: Key = EKeys::NumPadTwo; break;
	case 0x22: Key = EKeys::NumPadThree; break;
	case 0x25: Key = EKeys::NumPadFour; break;
	case 0x0C: Key = EKeys::NumPadFive; break;
	case 0x27: Key = EKeys::NumPadSix; break;
	case 0x24: Key = EKeys::NumPadSeven; break;
	case 0x26: Key = EKeys::NumPadEight; break;
	case 0x21: Key = EKeys::NumPadNine; break;
	case 0x2E: Key = EKeys::Decimal; break;
	default: return;
	}
	if (Entries.Num() == 32)
	{
		Entries.RemoveAt(0);
	}
	Entries.Add({VirtualKey, bDown, bExtended ? EKeys::Invalid : Key, Frame});
}

FKey FAcNumPadNavigationQueue::Take(uint32 VirtualKey, bool bDown, uint64 Frame)
{
	for (int32 Index = 0; Index < Entries.Num();)
	{
		const FEntry Entry = Entries[Index];
		if (Entry.Frame + 1 < Frame)
		{
			Entries.RemoveAt(Index);
		}
		else if (Entry.VirtualKey == VirtualKey && Entry.bDown == bDown)
		{
			Entries.RemoveAt(Index);
			return Entry.Key;
		}
		else
		{
			++Index;
		}
	}
	return EKeys::Invalid;
}

void FAcNumPadEnterQueue::Note(bool bDown, bool bNumPad, uint64 Frame)
{
	// Notes no key event took must not grow without bound; the oldest goes first.
	constexpr int32 MaxEntries = 16;
	if (Entries.Num() == MaxEntries)
	{
		Entries.RemoveAt(0);
	}
	Entries.Add({bDown, bNumPad, Frame});
}

bool FAcNumPadEnterQueue::Take(bool bDown, uint64 Frame)
{
	while (!Entries.IsEmpty())
	{
		const FEntry Entry = Entries[0];
		Entries.RemoveAt(0);
		// A message pumped late in a frame is dispatched early in the next; one older than that never came through.
		if (Entry.bDown == bDown && Entry.Frame + 1 >= Frame)
		{
			return Entry.bNumPad;
		}
	}
	return false;
}

void FAcNumPadEnterTranslator::Acquire()
{
	if (GNumPadEnterHolders++ > 0 || !FSlateApplication::IsInitialized())
	{
		return;
	}
	GNumPadEnterTranslator = MakeShared<FAcNumPadEnterTranslator>();
	FSlateApplication::Get().RegisterInputPreProcessor(GNumPadEnterTranslator, EInputPreProcessorType::PreEngine);
#if PLATFORM_WINDOWS
	if (const TSharedPtr<FWindowsApplication> Windows = AcWindowsApplication::Find())
	{
		GNumPadEnterWatcher = MakeUnique<FAcNumPadEnterWatcher>(GNumPadEnterTranslator->GetQueue(),
			GNumPadEnterTranslator->GetNavigationQueue());
		Windows->AddMessageHandler(*GNumPadEnterWatcher);
	}
#endif
}

void FAcNumPadEnterTranslator::Release()
{
	if (GNumPadEnterHolders == 0 || --GNumPadEnterHolders > 0)
	{
		return;
	}
#if PLATFORM_WINDOWS
	if (GNumPadEnterWatcher.IsValid())
	{
		if (const TSharedPtr<FWindowsApplication> Windows = AcWindowsApplication::Find())
		{
			Windows->RemoveMessageHandler(*GNumPadEnterWatcher);
		}
		GNumPadEnterWatcher.Reset();
	}
#endif
	if (GNumPadEnterTranslator.IsValid() && FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().UnregisterInputPreProcessor(GNumPadEnterTranslator);
	}
	GNumPadEnterTranslator.Reset();
}

bool FAcNumPadEnterTranslator::Route(FSlateApplication& SlateApp, const FKeyEvent& Event, bool bDown)
{
	if (bRoutingTranslatedKey)
	{
		return false;
	}
	const TSharedPtr<SWidget> Focused = SlateApp.GetUserFocusedWidget(Event.GetUserIndex());
	const bool bGameFocus = IsInsideKeyboardRoots(Focused, GNumPadKeyboardRoots) &&
		!AcUiFocusPolicy::IsInsideShellWidget(Focused) &&
		!(Focused.IsValid() && AcUiFocusPolicy::IsInsideKeyboardOwner(SlateApp, *Focused));
	const bool bTextFocus = Focused.IsValid() && AcUiFocusPolicy::IsTextEntryWidget(*Focused);
	const FKey NavigationKey = NavigationQueue.Take(Event.GetKeyCode(), bDown, GFrameCounter);
	// An on-state press needs the same release tracking as a translated off-state press.
	const uint32 VirtualKey = Event.GetKeyCode();
	const bool bNumLockOn = (VirtualKey >= 0x60 && VirtualKey <= 0x69) || VirtualKey == 0x6E;
	const bool bNormalize = bDown && !bTextFocus && (NavigationKey.IsValid() || bNumLockOn) &&
		(bGameFocus || AcUiFocusPolicy::IsInsideBindingCapture(Focused));
	if (bNormalize && bNumLockOn)
	{
		TranslatedKeys.Add(Event.GetKey());
	}
	if (NavigationKey.IsValid())
	{
		if (bDown && !bNormalize)
		{
			if (!Event.IsRepeat()) { TranslatedKeys.Remove(NavigationKey); }
			return false;
		}
		if (!bDown && !TranslatedKeys.Contains(NavigationKey))
		{
			return false;
		}
		if (bDown) { TranslatedKeys.Add(NavigationKey); }
		else { TranslatedKeys.Remove(NavigationKey); }
		const uint32* KeyCode = nullptr;
		const uint32* CharacterCode = nullptr;
		FInputKeyManager::Get().GetCodesFromKey(NavigationKey, KeyCode, CharacterCode);
		const FKeyEvent Translated(NavigationKey, Event.GetModifierKeys(), Event.GetUserIndex(),
			Event.IsRepeat(), Event.GetCharacter(), KeyCode ? *KeyCode : 0u);
		TGuardValue<bool> Routing(bRoutingTranslatedKey, true);
		if (bDown) { SlateApp.ProcessKeyDownEvent(Translated); }
		else { SlateApp.ProcessKeyUpEvent(Translated); }
		return true;
	}
	if (!bDown)
	{
		// NumLock can change between down and up, leaving the release already canonical.
		TranslatedKeys.Remove(Event.GetKey());
	}
	// Every Enter event takes its note, so the notes stay in step with the events.
	if (Event.GetKey() != EKeys::Enter || !Queue.Take(bDown, GFrameCounter))
	{
		return false;
	}
	// A text box keeps Num Enter as its Enter (it commits there, as in retail's chat).
	if (bDown && !bNumPadEnterSent && Focused.IsValid() && AcUiFocusPolicy::IsTextEntryWidget(*Focused))
	{
		return false;
	}
	if (!bDown && !bNumPadEnterSent)
	{
		return false;
	}
	bNumPadEnterSent = bDown;
	const FKeyEvent NumPadEnter(AcInputKeys::NumPadEnter, Event.GetModifierKeys(), Event.GetUserIndex(),
		Event.IsRepeat(), Event.GetCharacter(), Event.GetKeyCode());
	if (bDown)
	{
		SlateApp.ProcessKeyDownEvent(NumPadEnter);
	}
	else
	{
		SlateApp.ProcessKeyUpEvent(NumPadEnter);
	}
	return true;
}

bool FAcNumPadEnterTranslator::HandleKeyDownEvent(FSlateApplication& SlateApp, const FKeyEvent& Event)
{
	return Route(SlateApp, Event, true);
}

bool FAcNumPadEnterTranslator::HandleKeyUpEvent(FSlateApplication& SlateApp, const FKeyEvent& Event)
{
	return Route(SlateApp, Event, false);
}

bool FAcGameInputPreprocessor::HandleKeyDownEvent(FSlateApplication& SlateApp, const FKeyEvent& Event)
{
	UAcBridgeInput* In = Owner.Get();
	if (In == nullptr)
	{
		return false;
	}
	In->DeviceTracker.NoteKey(Event.GetKey());
	if (!Event.GetKey().IsGamepadKey())
	{
		In->GamepadPointer.Return();
	}
	In->LastPress.Note(Event.GetKey(), Event.IsRepeat(), false, FPlatformTime::Seconds());
	In->NotifyModifierKeysChanged(Event.GetModifierKeys());
	In->NotifyPhysicalKeyPressed(Event.GetKey(), Event.IsRepeat());
	if (In->HandGamepadOver(Event.GetKey(), Event.IsRepeat()))
	{
		return true;
	}
	if (In->TryHandleShellChord(Event))
	{
		return true;
	}
	if (In->HandleGamepadWheelPress(Event) || In->HandleGamepadPlacePress(Event))
	{
		return true;
	}
	if (AcGamepad::IsEnabled() && In->HandleGamepadCrossPress(Event.GetKey(), Event.IsRepeat(),
		IsInsideKeyboardRoots(SlateApp.GetUserFocusedWidget(Event.GetUserIndex()), KeyboardRoots)))
	{
		return true;
	}
	if (In->HandleGamepadAimPress(Event.GetKey(), Event.IsRepeat()))
	{
		return true;
	}
	if (In->HandleGamepadCastPress(Event.GetKey(), Event.IsRepeat()))
	{
		return true;
	}
	if (In->HandleGamepadPlayerPress(Event))
	{
		return true;
	}
	if (In->HandleGamepadSpellPress(Event))
	{
		return true;
	}
	if (In->HandleGamepadAttackHeightPress(Event.GetKey(), Event.IsRepeat()) ||
		In->HandleGamepadAttackPowerPress(Event.GetKey(), Event.IsRepeat()))
	{
		return true;
	}
	if (AcGamepad::IsEnabled() && In->HandleGamepadCursorPress(Event.GetKey(), Event.IsRepeat()))
	{
		return true;
	}
	if (!In->IsNumPadKey(Event.GetKey()))
	{
		return false;
	}
	const TSharedPtr<SWidget> Focused = SlateApp.GetUserFocusedWidget(Event.GetUserIndex());
	return IsInsideKeyboardRoots(Focused, KeyboardRoots) && !AcUiFocusPolicy::IsInsideShellWidget(Focused) &&
		!(Focused.IsValid() && AcUiFocusPolicy::IsInsideKeyboardOwner(SlateApp, *Focused)) &&
		!(Focused.IsValid() && AcUiFocusPolicy::IsTextEntryWidget(*Focused)) && In->HandleNumPadKeyDown(Event);
}

bool FAcGameInputPreprocessor::HandleKeyUpEvent(FSlateApplication& SlateApp, const FKeyEvent& Event)
{
	if (UAcBridgeInput* In = Owner.Get())
	{
		const bool bNumPadHeld = In->HeldNumPadKeys.Contains(Event.GetKey());
		In->NotifyModifierKeysChanged(Event.GetModifierKeys());
		In->NotifyPhysicalKeyReleased(Event.GetKey());
		if (!In->GamepadWheel.IsSending() && In->GamepadWheel.Release(Event.GetKey()))
		{
			return true;
		}
		if (In->ReleaseGamepadPlayer(Event.GetKey()) || In->GamepadTabWheel.Release(Event.GetKey()) || In->GamepadSpellWalk.Release(Event.GetKey()) ||
			In->GamepadPowerWalk.Release(Event.GetKey()) || In->GamepadSpellPlacer.Release(Event.GetKey()))
		{
			return true;
		}
		In->ReleaseGamepadCast(Event.GetKey());
		const bool bCrossHeld = In->GamepadCrosses.Release(Event.GetKey());
		const bool bFocusHeld = In->GamepadFocus.Release(Event.GetKey());
		return In->GamepadCursor.Release(Event.GetKey()) || bFocusHeld || bCrossHeld || bNumPadHeld;
	}
	return false;
}

bool FAcGameInputPreprocessor::HandleAnalogInputEvent(FSlateApplication& SlateApp, const FAnalogInputEvent& Event)
{
	if (UAcBridgeInput* In = Owner.Get())
	{
		In->DeviceTracker.NoteAnalog(Event.GetKey(), Event.GetAnalogValue(), In->GamepadSettings.StickDeadZone);
		In->GamepadWheel.NoteStick(Event.GetKey(), Event.GetAnalogValue());
		In->GamepadTabWheel.NoteStick(Event.GetKey(), Event.GetAnalogValue());
		In->GamepadPlayerWheel.NoteStick(Event.GetKey(), Event.GetAnalogValue());
		const float PushForAll = In->DoGamepadWheelsHoldSticks() ? 0.0f : Event.GetAnalogValue();
		const float Push = In->GamepadSpellPlacer.HoldsSticks() ? 0.0f : PushForAll;
		In->GamepadSpellPlacer.NoteStick(Event.GetKey(), PushForAll);
		In->GamepadCursor.NoteStick(Event.GetKey(), Push);
		In->GamepadFocus.NoteStick(Event.GetKey(), Push);
		In->NotifyAnalogInput(Event.GetKey(), Event.GetAnalogValue());
	}
	return false;
}

void FAcGameInputPreprocessor::ResetForwardedMouseButtons()
{
	ForwardedMouseButtons.Reset();
}

bool FAcGameInputPreprocessor::TryForwardAuxiliaryMousePress(FSlateApplication& SlateApp, const FPointerEvent& Event)
{
	UAcBridgeInput* Input = Owner.Get();
	const FKey Button = Event.GetEffectingButton();
	if (!Input || !AcInputActionCatalog::IsAuxiliaryMouseButton(Button) || Input->IsGameTextEntryFocused())
	{
		return false;
	}
	const FWidgetPath Hit = SlateApp.LocateWindowUnderMouse(Event.GetScreenSpacePosition(),
		SlateApp.GetInteractiveTopLevelWindows(), false, Event.GetUserIndex());
	if (!Hit.IsValid() || !IsInsideKeyboardRoots(Hit.GetLastWidget(), KeyboardRoots))
	{
		return false;
	}
	Input->NotifyModifierKeysChanged(Event.GetModifierKeys());
	for (int32 Index = 0; Index < Input->RuntimeBindings.Num(); ++Index)
	{
		const UAcBridgeInput::FRuntimeBinding& Binding = Input->RuntimeBindings[Index];
		if (Binding.Chord.Key == Button &&
			(Input->RuntimeBindingModifiersMatch(Index) || Input->ShouldDeferStanceBinding(Binding)))
		{
			if (!ForwardedMouseButtons.Contains(Button))
			{
				ForwardedMouseButtons.Add(Button);
				Input->NotifyPhysicalKeyPressed(Button, false);
				ForwardMouseButton(Event, true);
			}
			return true;
		}
	}
	return false;
}

void FAcGameInputPreprocessor::ForwardMouseButton(const FPointerEvent& Event, bool bPressed)
{
	const UAcBridgeInput* Input = Owner.Get();
	const APlayerController* Controller = Input ? Input->BoundPC.Get() : nullptr;
	const UWorld* World = Controller ? Controller->GetWorld() : nullptr;
	UGameViewportClient* Viewport = World ? World->GetGameViewport() : nullptr;
	if (Viewport && Viewport->Viewport)
	{
		// The scene viewport skips these presses when it has no capture. Use its
		// normal game input entry point without requesting mouse capture.
		const FScopedConditionalWorldSwitcher WorldSwitcher(Viewport);
		Viewport->InputKey(FInputKeyEventArgs(Viewport->Viewport, Event.GetInputDeviceId(), Event.GetEffectingButton(),
			bPressed ? IE_Pressed : IE_Released, 1.0f, false, Event.GetEventTimestamp()));
	}
}

bool FAcGameInputPreprocessor::IsPressKeptFromWorld(const FPointerEvent& Event) const
{
	UAcBridgeInput* In = Owner.Get();
	if (In != nullptr && In->IsGameplayInputSuppressed())
	{
		In->NoteLeftPressRefused(Event,
			FString::Printf(TEXT("input held back by %s"), *In->DescribeGameplayInputSuppression()));
		return true;
	}
	// A button down through a transition acts again only after its release.
	if (In != nullptr && In->IsKeyAwaitingRelease(Event.GetEffectingButton()))
	{
		In->NoteLeftPressRefused(Event,
			FString::Printf(TEXT("input held back by %s"), *In->DescribeGameplayInputSuppression()));
		return true;
	}
	// A registered HUD blocker keeps the press out of the world. The overlay separately
	// decides whether the hit goes to that HUD or to a raised Decal window.
	if (UAcHudPanel::IsPointerOverHud(Event.GetScreenSpacePosition()))
	{
		if (In != nullptr && Event.GetEffectingButton() == EKeys::LeftMouseButton)
		{
			// #8422: name the panel, so a panel that keeps taking world clicks shows in a player's log.
			In->NoteLeftPressRefused(Event, FString::Printf(TEXT("pressed on a HUD panel (%s)"),
				*UAcHudPanel::DescribePointerBlockersAt(Event.GetScreenSpacePosition())));
		}
		return true;
	}
	// #6683: nor over a Decal window; the overlay's preprocessor takes that press whether it runs before this one or after.
	if (In != nullptr && In->IsPressOverDecalWindow(Event))
	{
		In->NoteLeftPressRefused(Event, TEXT("pressed on a Decal window"));
		return true;
	}
	// #8491: nor over a RynthLink plugin window under the current viewport order.
	if (In != nullptr && In->IsPressOverRynthWindow(Event))
	{
		In->NoteLeftPressRefused(Event, TEXT("pressed on a RynthLink window"));
		return true;
	}
	return false;
}

bool FAcGameInputPreprocessor::IsGamepadCursorSending() const
{
	const UAcBridgeInput* In = Owner.Get();
	return In && In->GamepadCursor.IsSending();
}

bool FAcGameInputPreprocessor::BringPointerBack()
{
	UAcBridgeInput* In = Owner.Get();
	return In && In->GamepadPointer.Return(In->GamepadCursor.GiveWay());
}

void FAcGameInputPreprocessor::Tick(const float, FSlateApplication&, TSharedRef<ICursor>)
{
	if (UAcBridgeInput* In = Owner.Get())
	{
		In->TickGamepadPointer();
	}
}

bool FAcGameInputPreprocessor::HandleMouseButtonDownEvent(FSlateApplication& SlateApp, const FPointerEvent& Event)
{
	if (IsGamepadCursorSending())
	{
		return false;
	}
	if (BringPointerBack())
	{
		SlateApp.ProcessMouseButtonDownEvent(nullptr, FAcGamepadPointer::MoveToPointer(Event));
		return true;
	}
	if (UAcBridgeInput* In = Owner.Get())
	{
		In->DeviceTracker.NoteKey(Event.GetEffectingButton());
		In->LastPress.Note(Event.GetEffectingButton(), false, false, FPlatformTime::Seconds());
	}
	const FKey Button = Event.GetEffectingButton();
	UAcBridgeInput* LookInput = Owner.Get();
	if (IsPressKeptFromWorld(Event))
	{
		return false;
	}
	if (TryForwardAuxiliaryMousePress(SlateApp, Event))
	{
		return true;
	}
	if (Button == EKeys::RightMouseButton && LookInput != nullptr && LookInput->IsMouseLookButton(Button))
	{
		// #3699: a look held on another button owns the gesture and its capture; the viewport's own right-button
		// capture would end that capture on the right button's release, so neither the press nor its release
		// reaches the viewport.
		bRightPressSwallowed = !LookInput->HeldLookButtons.IsEmpty() || LookInput->bOriginalViewAlternateLook;
		if (bRightPressSwallowed)
		{
			return true;
		}
		if (LookInput->IsMouseOverGameViewport()) // RMB on editor/UI chrome stays a normal click
		{
			// End LMB's explicit capture BEFORE the viewport acquires RMB capture.
			// The later Enhanced Input OnLookPressed must not release that new capture.
			const FVector2D LookPress = LookInput->FindLookPress(Event);
			LookInput->CancelCameraOrbitGesture();
			LookInput->SetLookCursorHidden(true);
			LookInput->HoldLookCursor(LookPress);
			if (LookInput->UsesOriginalViewMouseSamples())
			{
				LookInput->OnLookPressed(FInputActionValue());
			}
		}
	}
	// #3699: mouse-look on another button (Classic's middle button) starts here, and takes the viewport's capture
	// itself; a right click then only examines.
	else if (LookInput != nullptr && LookInput->IsMouseLookButton(Button))
	{
		LookInput->BeginButtonLook(Event);
	}
	else if (Button == EKeys::RightMouseButton && LookInput != nullptr)
	{
		LookInput->BeginExamineClick();
	}
	// LMB click/drag arbitration lives HERE, not on an Enhanced Input
	// action: the viewport's capture mode is CaptureDuringRightMouseDown, and
	// FSceneViewport only forwards mouse-button events to game input for buttons
	// the capture covers -- an LMB action never fires. The preprocessor sees
	// every click regardless of capture. Selection waits for a non-drag release.
	else if (Button == EKeys::LeftMouseButton)
	{
		if (UAcBridgeInput* In = Owner.Get())
		{
			return In->NotifyViewportPointerDown(Event);
		}
	}
	return false;
}

bool FAcGameInputPreprocessor::HandleMouseButtonDoubleClickEvent(FSlateApplication& SlateApp, const FPointerEvent& Event)
{
	if (IsGamepadCursorSending())
	{
		return false;
	}
	if (BringPointerBack())
	{
		SlateApp.ProcessMouseButtonDoubleClickEvent(nullptr, FAcGamepadPointer::MoveToPointer(Event));
		return true;
	}
	if (UAcBridgeInput* In = Owner.Get())
	{
		In->DeviceTracker.NoteKey(Event.GetEffectingButton());
	}
	const FKey Button = Event.GetEffectingButton();
	if (AcInputActionCatalog::IsAuxiliaryMouseButton(Button))
	{
		return HandleMouseButtonDownEvent(SlateApp, Event);
	}
	if (UAcBridgeInput* In = Owner.Get())
	{
		In->LastPress.Note(Button, false, true, FPlatformTime::Seconds());
	}
	if (IsPressKeptFromWorld(Event))
	{
		return false;
	}
	// The OS folds the second press of a fast pair into WM_LBUTTONDBLCLK, which
	// Slate surfaces as THIS event instead of a second button-down -- so a real
	// double-click never reaches button-down. Start the same pending gesture:
	// dragging the second press must not fire use before its release.
	if (Button == EKeys::LeftMouseButton)
	{
		if (UAcBridgeInput* In = Owner.Get())
		{
			return In->NotifyViewportPointerDown(Event);
		}
	}
	return false;
}

bool FAcGameInputPreprocessor::HandleMouseMoveEvent(FSlateApplication& SlateApp, const FPointerEvent& Event)
{
	if (IsGamepadCursorSending())
	{
		return false;
	}
	if (UAcBridgeInput* In = Owner.Get())
	{
		In->DeviceTracker.NoteMouseMove(Event.GetCursorDelta(), FPlatformTime::Seconds());
		if (In->GetLastInputDevice() != EAcInputDevice::Gamepad)
		{
			In->GamepadPointer.Return();
		}
		else if (In->GamepadPointer.IsParked() || In->GamepadCursor.IsOn())
		{
			// A bump of the desk: a pointer that is not shown lights up nothing.
			return true;
		}
		In->NotifyExamineClickMove(Event);
		return In->NotifyViewportPointerMove(Event);
	}
	return false;
}

bool FAcGameInputPreprocessor::HandleMouseWheelOrGestureEvent(FSlateApplication& SlateApp,
	const FPointerEvent& WheelEvent, const FPointerEvent* GestureEvent)
{
	if (UAcBridgeInput* In = Owner.Get())
	{
		if (!IsGamepadCursorSending())
		{
			if (!GestureEvent && BringPointerBack())
			{
				SlateApp.ProcessMouseWheelOrGestureEvent(FAcGamepadPointer::MoveToPointer(WheelEvent), nullptr);
				return true;
			}
			In->DeviceTracker.NoteKey(EKeys::MouseWheelAxis);
		}
		In->NotifyWheelPointer(WheelEvent);
	}
	return false;
}

bool FAcGameInputPreprocessor::HandleMouseButtonUpEvent(FSlateApplication& SlateApp, const FPointerEvent& Event)
{
	if (IsGamepadCursorSending())
	{
		return false;
	}
	if (ForwardedMouseButtons.Remove(Event.GetEffectingButton()) > 0)
	{
		if (UAcBridgeInput* Input = Owner.Get())
		{
			Input->NotifyModifierKeysChanged(Event.GetModifierKeys());
			Input->NotifyPhysicalKeyReleased(Event.GetEffectingButton());
		}
		ForwardMouseButton(Event, false);
		return true;
	}
	// Only while that look still holds its capture: input reset on focus loss ends the look, and a stale latch must
	// not swallow a later right click's release.
	if (Event.GetEffectingButton() == EKeys::RightMouseButton && bRightPressSwallowed)
	{
		bRightPressSwallowed = false;
		UAcBridgeInput* In = Owner.Get();
		if (In && (!In->HeldLookButtons.IsEmpty() || In->bOriginalViewAlternateLook))
		{
			In->NotifyPhysicalKeyReleased(EKeys::RightMouseButton);
			return true;
		}
	}
	if (UAcBridgeInput* In = Owner.Get())
	{
		In->NotifyPhysicalKeyReleased(Event.GetEffectingButton());
		if (Event.GetEffectingButton() == EKeys::LeftMouseButton)
		{
			return In->NotifyViewportPointerUp(Event);
		}
		// #3699: the end of a button look, or of a right click that examines; neither is gated on suppression,
		// so a look or a click never outlives its button.
		In->EndButtonLook(Event.GetEffectingButton());
		if (Event.GetEffectingButton() == EKeys::RightMouseButton)
		{
			if (In->UsesOriginalViewMouseSamples() && In->bMouseLook)
			{
				In->OnLookReleased(FInputActionValue());
			}
			In->EndExamineClick();
		}
	}
	if (UAcBridgeInput* In = Owner.Get(); In != nullptr && In->IsGameplayInputSuppressed())
	{
		return false;
	}
	if (Event.GetEffectingButton() == EKeys::RightMouseButton)
	{
		if (UAcBridgeInput* In = Owner.Get())
		{
			// Never leave the cursor stuck hidden, but a look held on another button keeps it hidden (#3699).
			if (In->HeldLookButtons.IsEmpty() && !In->bOriginalViewAlternateLook)
			{
				In->SetLookCursorHidden(false);
			}
		}
	}
	return false;
}
