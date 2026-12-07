// AcBridgeOverlayInput.cpp -- ADR 0008 B1c/B1d: forward input over the composited Decal
// overlay back to the hidden client as window messages.
//
// The overlay is captured from the client, composited full-screen in UE (B1a/B1b), and the
// client window is hidden -- so its plugin windows (Virindi views etc.) can't be clicked
// directly. This module makes them interactive again: a Slate input preprocessor (ahead of
// the mouse-look one) alpha-hit-tests the composited overlay under the cursor; over an opaque
// pixel it consumes the event and PostMessages it to the client's real window at translated
// client coordinates (cross-arch x64 UE -> x86 client); over a transparent pixel it passes
// through so camera/gameplay still work. A left press on the overlay also transfers keyboard
// ownership to Decal until the player clicks outside, presses Escape, loses app focus, or the
// overlay disappears. Decal has subclassed the client's window proc and hit-tests these messages
// itself (ADR 0008 B0(d), verified 40/40 while hidden/unfocused).
//
// Kept in its own translation unit so windows.h stays out of the overlay-composite cpp
// (these are UAcOverlayComposite methods since the ADR 0010 P3 extraction).

#include "AcOverlayComposite.h"
#include "ac_decal_overlay.h"
#include "AcAppFocus.h"
#include "AcTargetHud.h"
#include "MattekarMapSubsystem.h"
#include "AcBridgeSubsystem.h"
#include "AcBridgeReader.h"
#include "AcDecalOverlayReader.h"
#include "AcDecalPluginInput.h"
#include "AcRetailWindowSurface.h"
#include "AcClientWindowInput.h"
#include "AcUiFocusPolicy.h"
#include "AcUiZBands.h"

#include "Widgets/Images/SImage.h"
#include "Widgets/SOverlay.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Application/IInputProcessor.h"
#include "Layout/WidgetPath.h"
#include "InputCoreTypes.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/App.h"
#include "HAL/PlatformTime.h"
#include "Templates/UnrealTemplate.h"
#include "Engine/GameInstance.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Logging/LogMacros.h"

#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <windows.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

DEFINE_LOG_CATEGORY_STATIC(LogAcOverlayInput, Log, All);

namespace
{
	// Alpha at/above which an overlay pixel counts as "a window" for hit-testing. A small
	// threshold lets very faint anti-aliased edges fall through to the world rather than
	// stealing a click, while any real HUD pixel (incl. translucent backgrounds) is grabbed.
	constexpr uint8 kOverlayHitAlpha = 24;

#if PLATFORM_WINDOWS
	// The client's game window class (same one window_hide.cpp / ac_login.py target).
	const wchar_t* kGameWindowClass = L"Turbine Device Class";
#endif
}

// Slate preprocessor: sees raw input before the game viewport / mouse-look processor. Holds only
// a weak overlay-domain ref, the set of overlay-owned mouse buttons, and the keys forwarded while
// the overlay owns keyboard focus. Tracking the keys lets capture teardown synthesize their key-up
// transitions so Decal can never retain a stuck modifier after an alt-tab or outside click.
class FAcOverlayInputPreprocessor : public IInputProcessor
{
public:
	explicit FAcOverlayInputPreprocessor(UAcOverlayComposite* InOwner) : Owner(InOwner) {}
	virtual ~FAcOverlayInputPreprocessor() override
	{
		ReleaseKeyboardCapture();
		ReleaseMirroredKeys();
	}
	bool HasKeyboardCapture() const { return bKeyboardCaptured; }
	void SetShellModalActive(bool bActive)
	{
#if PLATFORM_WINDOWS
		if (bShellModalActive == bActive)
		{
			return;
		}
		bShellModalActive = bActive;
		if (bActive)
		{
			ReleasePluginInput();
			ReleasePointerCapture();
			ReleaseKeyboardCapture();
			ReleaseMirroredKeys();
			CancelVerdicts();
			// The modal takes the pointer, so moves over it never reach Decal.
			EndDecalHover();
		}
#else
		(void)bActive;
#endif
	}

	/**
	 * #6997: once the pointer is off Decal, one move outside its windows ends its hover, as retail's next move does.
	 * Not while Decal holds a button: that move would drag its window to the leave point.
	 */
	void EndDecalHover()
	{
#if PLATFORM_WINDOWS
		if (HeldButtons != 0 || !DecalHover.TakeLeave())
		{
			return;
		}
		if (UAcOverlayComposite* S = Owner.Get())
		{
			S->ForwardMouseToClient(WM_MOUSEMOVE, 0, AcDecalHoverLeaveCoordinate, AcDecalHoverLeaveCoordinate);
		}
#endif
	}

	/**
	 * #6686: the native sidecar returned a key UE forwarded while Decal held the keyboard, because no Decal sink
	 * ate it. Retail Decal passes such a key on to the game window, so the game gets the press UE held back.
	 * Message, VirtualKey and LParam are the posted-key ring's fields (AcDecal::ReturnedKeyboardBase envelope).
	 */
	/** #7045: a plugin's posted pointer message, or its key while bRetailUi and a retail box has the keyboard, goes
	 *  through Slate as the player's would, untouched by this preprocessor. Returns whether a key press went there. */
	bool ReplayPluginInput(uint32 Message, uint32 WParam, uint32 LParam, bool bRetailUi)
	{
#if PLATFORM_WINDOWS
		const UAcOverlayComposite* S = Owner.Get();
		if (!S || bShellModalActive || !FSlateApplication::IsInitialized())
		{
			return false;
		}
		FSlateApplication& SlateApp = FSlateApplication::Get();
		TGuardValue<bool> ReplayGuard(bReplaying, true);
		if (AcDecal::IsPostedMouse(Message))
		{
			if (bRetailUi && S->OverlayImage.IsValid())
			{
				AcReplayPluginPointer(SlateApp, S->OverlayImage->GetTickSpaceGeometry(), Message, WParam, LParam, PluginInput);
			}
			return false;
		}
		return AcReplayPluginKey(SlateApp, Message, WParam, LParam, PluginInput,
			bRetailUi && UAcRetailWindowSurface::IsFocusedKeyboardEdit());
#else
		(void)Message;
		(void)WParam;
		(void)LParam;
		(void)bRetailUi;
		return false;
#endif
	}
	/** Lets go of whatever a plugin's replayed input holds in Slate (the ring reset, or the world went away). */
	void ReleasePluginInput()
	{
#if PLATFORM_WINDOWS
		if (FSlateApplication::IsInitialized())
		{
			TGuardValue<bool> ReplayGuard(bReplaying, true);
			AcReleasePluginInput(FSlateApplication::Get(), PluginInput);
		}
#endif
	}
	void ReplayDeclinedKey(uint32 Message, uint32 VirtualKey, uint32 LParam)
	{
#if PLATFORM_WINDOWS
		const uint32 Kind = Message - AcDecal::ReturnedKeyboardBase + AcDecal::KeyboardFirst;
		const bool bDown = Kind == WM_KEYDOWN || Kind == WM_SYSKEYDOWN;
		const bool bRepeat = (LParam & (1u << 30)) != 0u;
		const uint32 Sequence = AcDecal::VerdictSequence(VirtualKey);
		FAwaitedKey* Awaited = AwaitingVerdict.Find(Sequence);
		if (!Awaited)
		{
			return;
		}
		if (!FSlateApplication::IsInitialized())
		{
			AwaitingVerdict.Remove(Sequence);
			return;
		}
		if (!bDown)
		{
			// A press's own release returns after its press, so an unanswered press here was one Decal ate.
			if (!Awaited->bAccepted)
			{
				AwaitingVerdict.Remove(Sequence);
			}
			return;
		}
		const FKeyEvent& Down = Awaited->Event;
		TGuardValue<bool> ReplayGuard(bReplaying, true);
		FSlateApplication& SlateApp = FSlateApplication::Get();
		if (bRepeat)
		{
			// A held key Decal declined repeats for the game too, while UE still holds its repeats back.
			if (Awaited->bAccepted && !Awaited->bReleased && bKeyboardCaptured)
			{
				SlateApp.ProcessKeyDownEvent(FKeyEvent(Down.GetKey(), Down.GetModifierKeys(), Down.GetUserIndex(), true,
					Down.GetCharacter(), Down.GetKeyCode()));
			}
			return;
		}
		if (Awaited->bAccepted)
		{
			return;
		}
		const FKeyEvent Replay = Down;
		const bool bReleased = Awaited->bReleased;
		if (bReleased)
		{
			AwaitingVerdict.Remove(Sequence);
		}
		else
		{
			// The physical release will pass through to gameplay and end the entry.
			Awaited->bAccepted = true;
		}
		SlateApp.ProcessKeyDownEvent(Replay);
		if (bReleased)
		{
			SlateApp.ProcessKeyUpEvent(FKeyEvent(Replay.GetKey(), Replay.GetModifierKeys(), Replay.GetUserIndex(), false,
				Replay.GetCharacter(), Replay.GetKeyCode()));
		}
#else
		(void)Message;
		(void)VirtualKey;
		(void)LParam;
#endif
	}

	virtual void Tick(const float, FSlateApplication&, TSharedRef<ICursor>) override
	{
#if PLATFORM_WINDOWS
		// Drop drag-capture if we lose focus mid-drag (the button-up may never reach us on
		// alt-tab) -- else every later move would keep being consumed + forwarded.
		if (!AcAppFocus::HasInputFocus())
		{
			NotifyNativePointerCancellation();
			ForgetCutDrag();
			// Later moves may never reach UE, so Decal's hover ends now (#6997).
			EndDecalHover();
			ReleaseKeyboardCapture();
			ReleaseMirroredKeys();
			// A release made while UE lacks focus never reaches it, so a late verdict could leave a key held.
			CancelVerdicts();
			return;
		}
		if (bKeyboardCaptured)
		{
			UAcOverlayComposite* S = Owner.Get();
			if (S == nullptr || !S->IsOverlayPresent())
			{
				ReleaseKeyboardCapture();
			}
		}
		// A press Decal ate never comes back, nor, when Decal eats it too, its release.
		const double Now = FPlatformTime::Seconds();
		for (auto It = AwaitingVerdict.CreateIterator(); It; ++It)
		{
			if (!It.Value().bAccepted && Now - It.Value().ForwardedSeconds > VerdictLifetimeSeconds)
			{
				It.RemoveCurrent();
			}
		}
#endif
	}

	virtual bool HandleKeyDownEvent(FSlateApplication& SlateApp, const FKeyEvent& E) override
	{
#if PLATFORM_WINDOWS
		if (bShellModalActive || bReplaying) { return false; }
		const FModifierKeysState& Mods = E.GetModifierKeys();
		if ((E.GetKey() == EKeys::Escape || E.GetKey() == EKeys::Tilde) &&
			Mods.IsShiftDown() && !Mods.IsControlDown() && !Mods.IsAltDown() &&
			!Mods.IsCommandDown())
		{
			ReservedChordKeys.Add(E.GetKey());
			return false;
		}
		if (!bKeyboardCaptured)
		{
			MirrorKeyDown(SlateApp, E);
			return false;
		}
		UAcOverlayComposite* S = Owner.Get();
		if (S == nullptr || !S->IsOverlayPresent())
		{
			ReleaseKeyboardCapture();
			return false;
		}
		const uint32 Vk = AcMapKeyboardVirtualKey(E);
		if (Vk == 0) { return true; }
		const bool bAlt = E.GetModifierKeys().IsAltDown() || Vk == VK_MENU || Vk == VK_LMENU || Vk == VK_RMENU;
		const bool bExtendedTwin = AcIsExtendedTwinKey(E.GetKey());
		// The native sidecar answers each tagged press, so a press Decal declines reaches the game (#6686).
		uint32 Sequence = 0;
		if (S->CanMirrorKeysToDecal())
		{
			const uint32 Key = VerdictKey(Vk, bExtendedTwin);
			if (!E.IsRepeat())
			{
				Sequence = TakeVerdictSequence();
				AwaitingVerdict.Add(Sequence, {E, FPlatformTime::Seconds()});
				HeldVerdicts.Add(Key, Sequence);
			}
			else if (const uint32* Held = HeldVerdicts.Find(Key))
			{
				Sequence = *Held;
			}
		}
		S->ForwardKeyToClient(Vk, true, E.IsRepeat(), bAlt, bExtendedTwin, Sequence);
		ForwardedKeys.Add(bExtendedTwin ? Vk | ExtendedTwinFlag : Vk);
		if (Vk == VK_ESCAPE)
		{
			bReleaseOnEscapeUp = true;
		}
		// A new press made while Decal owns keyboard input does not start UE gameplay yet: Decal sees it
		// first, and the native sidecar returns it when no Decal sink ate it (ReplayDeclinedKey, #6686).
		// The verdict also pairs this press with its key-up. Keys already held before capture
		// still release in gameplay, as do the keys Decal returns to UE.
		return true;
#else
		return false;
#endif
	}

	virtual bool HandleKeyUpEvent(FSlateApplication&, const FKeyEvent& E) override
	{
#if PLATFORM_WINDOWS
		if (bShellModalActive || bReplaying) { return false; }
		if (ReservedChordKeys.Remove(E.GetKey()) > 0)
		{
			return false;
		}
		const uint32 Vk = AcMapKeyboardVirtualKey(E);
		const bool bExtendedTwin = AcIsExtendedTwinKey(E.GetKey());
		// A replayed press releases immediately. If its verdict is pending, hold the release for replay.
		uint32 Sequence = 0;
		bool bPassToGameplay = true;
		if (HeldVerdicts.RemoveAndCopyValue(VerdictKey(Vk, bExtendedTwin), Sequence))
		{
			bPassToGameplay = false;
			if (FAwaitedKey* Awaited = AwaitingVerdict.Find(Sequence))
			{
				if (Awaited->bAccepted)
				{
					bPassToGameplay = true;
					AwaitingVerdict.Remove(Sequence);
				}
				else
				{
					Awaited->bReleased = true;
				}
			}
		}
		if (!bKeyboardCaptured && !(bReleaseOnEscapeUp && Vk == VK_ESCAPE))
		{
			MirrorKeyUp(E);
			return !bPassToGameplay;
		}
		if (UAcOverlayComposite* S = Owner.Get())
		{
			const bool bAlt = E.GetModifierKeys().IsAltDown() || Vk == VK_MENU || Vk == VK_LMENU || Vk == VK_RMENU;
			S->ForwardKeyToClient(Vk, false, false, bAlt, bExtendedTwin, Sequence);
		}
		ForwardedKeys.Remove(bExtendedTwin ? Vk | ExtendedTwinFlag : Vk);
		if (bReleaseOnEscapeUp && Vk == VK_ESCAPE)
		{
			bReleaseOnEscapeUp = false;
			ReleaseKeyboardCapture();
		}
		return !bPassToGameplay;
#else
		return false;
#endif
	}

	virtual bool HandleMouseMoveEvent(FSlateApplication&, const FPointerEvent& E) override
	{
#if PLATFORM_WINDOWS
		if (bShellModalActive || bReplaying) { return false; }
		const bool bMapOwnsGesture = MapOwnsPointerGesture();
		if (bMapOwnsGesture && HeldButtons == 0)
		{
			EndDecalHover();
			return false;
		}
		UAcOverlayComposite* S = Owner.Get();
		if (S == nullptr) { return false; }
		// During a drag keep feeding moves (even off the overlay) so a dragged window follows;
		// otherwise hover follows the same z-order and alpha test as a press.
		int32 X = 0, Y = 0;
		if (HeldButtons != 0)
		{
			bool bInside = false;
			if (S->OverlayScreenToClient(E.GetScreenSpacePosition(), X, Y, bInside))
			{
				LastClientX = X;
				LastClientY = Y;
				DecalHover.NoteOnDecal();
				S->ForwardMouseToClient(WM_MOUSEMOVE, MkWord(E), X, Y);
				return !bMapOwnsGesture;
			}
			// The overlay vanished mid-drag (not-present / widget gone): release capture rather
			// than keep consuming every move, which would freeze camera/gameplay until button-up.
			NotifyNativePointerCancellation();
			ForgetCutDrag();
			return false;
		}
		if (FindPointerTarget(*S, E.GetScreenSpacePosition(), E.GetUserIndex(), X, Y) == EPointerTarget::Decal)
		{
			LastClientX = X;
			LastClientY = Y;
			DecalHover.NoteOnDecal();
			S->ForwardMouseToClient(WM_MOUSEMOVE, MkWord(E), X, Y);
			return true;
		}
		// Off Decal the move stays the game's or the HUD's; Decal only learns that its hover ended.
		EndDecalHover();
		return false;
#else
		return false;
#endif
	}

	virtual bool HandleMouseButtonDownEvent(FSlateApplication& SlateApp, const FPointerEvent& E) override
	{
#if PLATFORM_WINDOWS
		if (bShellModalActive || bReplaying) { return false; }
		return ButtonDown(SlateApp, E, /*bDouble=*/false);
#else
		return false;
#endif
	}

	virtual bool HandleMouseButtonDoubleClickEvent(FSlateApplication& SlateApp, const FPointerEvent& E) override
	{
#if PLATFORM_WINDOWS
		if (bShellModalActive || bReplaying) { return false; }
		return ButtonDown(SlateApp, E, /*bDouble=*/true);
#else
		return false;
#endif
	}

	virtual bool HandleMouseButtonUpEvent(FSlateApplication&, const FPointerEvent& E) override
	{
#if PLATFORM_WINDOWS
		if (bShellModalActive || bReplaying) { return false; }
		UAcOverlayComposite* S = Owner.Get();
		if (S == nullptr) { return false; }
		FAcClientMouseButton Button;
		if (!AcMapMouseButton(E.GetEffectingButton(), Button)) { return false; }
		const uint32 Mk = Button.Mask;
		if ((HeldButtons & Mk) == 0) { return false; } // its press wasn't on the overlay -> not ours
		int32 X = 0, Y = 0; bool bInside = false;
		const bool bOnGeo = S->OverlayScreenToClient(E.GetScreenSpacePosition(), X, Y, bInside);
		if (!bOnGeo)
		{
			NotifyNativePointerCancellation();
			// Decal never sees this release, so the cut drag owes it no leave move (#6997).
			DecalHover.TakeLeave();
		}
		HeldButtons &= ~static_cast<uint32>(Mk); // clear before building the wParam (Win32: excludes the released button)
		if (bOnGeo)
		{
			LastClientX = X;
			LastClientY = Y;
			// Decal saw where this release landed, so a later move off it owes Decal a leave.
			DecalHover.NoteOnDecal();
			S->ForwardMouseToClient(Button.Up, MkWord(E), X, Y);
		}
		return true;
#else
		return false;
#endif
	}

	virtual bool HandleMouseWheelOrGestureEvent(FSlateApplication&, const FPointerEvent& E, const FPointerEvent*) override
	{
#if PLATFORM_WINDOWS
		if (bShellModalActive || bReplaying) { return false; }
		const bool bMapOwnsGesture = MapOwnsPointerGesture();
		if (bMapOwnsGesture && HeldButtons == 0) { return false; }
		UAcOverlayComposite* S = Owner.Get();
		if (S == nullptr) { return false; }
		int32 X = 0, Y = 0; bool bInside = false;
		// During a drag the wheel follows the captured client window (Win32 capture semantics),
		// consistent with the move handler; otherwise use the uncaptured pointer rule.
		const bool bRoute = HeldButtons != 0 ? S->OverlayScreenToClient(E.GetScreenSpacePosition(), X, Y, bInside)
			: FindPointerTarget(*S, E.GetScreenSpacePosition(), E.GetUserIndex(), X, Y) == EPointerTarget::Decal;
		if (!bRoute)
		{
			return false; // over the world (and not mid-drag) -> let the camera zoom
		}
		const int16 Delta = static_cast<int16>(FMath::RoundToInt(E.GetWheelDelta() * WHEEL_DELTA));
		DecalHover.NoteOnDecal();
		S->ForwardMouseToClient(WM_MOUSEWHEEL, MkWord(E), X, Y, Delta);
		return !bMapOwnsGesture;
#else
		return false;
#endif
	}

private:
#if PLATFORM_WINDOWS
	enum class EPointerTarget { Other, Mattekar, Decal };

	static EPointerTarget FindPointerTarget(const UAcOverlayComposite& Composite, const FVector2D& ScreenPosition,
		int32 UserIndex, int32& OutClientX, int32& OutClientY)
	{
		const bool bOverHud = UAcHudPanel::IsPointerOverHud(ScreenPosition);
		if (bOverHud && !Composite.IsRaisedOverMattekar())
		{
			return EPointerTarget::Mattekar;
		}
		bool bInside = false;
		const bool bOpaque = Composite.OverlayScreenToClient(ScreenPosition, OutClientX, OutClientY, bInside)
			&& bInside && Composite.IsOverlayOpaqueAt(OutClientX, OutClientY);
		if ((bOverHud || bOpaque) && Composite.IsHigherViewportLayerAt(ScreenPosition, UserIndex))
		{
			// A higher control can cover an ordinary HUD blocker even through a transparent Decal pixel.
			return EPointerTarget::Other;
		}
		if (bOpaque)
		{
			return EPointerTarget::Decal;
		}
		return bOverHud ? EPointerTarget::Mattekar : EPointerTarget::Other;
	}

	bool MapOwnsPointerGesture() const
	{
		const UAcOverlayComposite* Composite = Owner.Get();
		const UWorld* World = Composite != nullptr ? Composite->GetWorld() : nullptr;
		const UGameInstance* GameInstance = World != nullptr ? World->GetGameInstance() : nullptr;
		const UMattekarMapSubsystem* Map = GameInstance != nullptr
			? GameInstance->GetSubsystem<UMattekarMapSubsystem>() : nullptr;
		return Map != nullptr && Map->IsMapPointerGestureActive();
	}

public:
	/** A press here lands on an opaque Decal pixel above the competing UI. */
	bool TakesPressAt(const FVector2D& ScreenPosition, int32 UserIndex) const
	{
		const UAcOverlayComposite* S = Owner.Get();
		int32 ClientX = 0, ClientY = 0;
		return !bShellModalActive && S != nullptr && !MapOwnsPointerGesture()
			&& FindPointerTarget(*S, ScreenPosition, UserIndex, ClientX, ClientY) == EPointerTarget::Decal;
	}

private:
	bool ButtonDown(FSlateApplication& SlateApp, const FPointerEvent& E, bool bDouble)
	{
		UAcOverlayComposite* S = Owner.Get();
		if (S == nullptr || MapOwnsPointerGesture()) { return false; }
		FAcClientMouseButton Button;
		int32 X = 0, Y = 0;
		const EPointerTarget Target = FindPointerTarget(*S, E.GetScreenSpacePosition(), E.GetUserIndex(), X, Y);
		if (Target == EPointerTarget::Mattekar)
		{
			S->NotePointerPress(false);
		}
		if (Target != EPointerTarget::Decal || !AcMapMouseButton(E.GetEffectingButton(), Button))
		{
			// A left press on the world or a native HUD ends Decal's keyboard capture; the HUD or
			// camera/gameplay handle the press.
			if (E.GetEffectingButton() == EKeys::LeftMouseButton)
			{
				ReleaseKeyboardCapture();
			}
			return false;
		}
		S->NotePointerPress(true);
		DecalHover.NoteOnDecal();
		const uint32 Mk = Button.Mask;
		if (E.GetEffectingButton() == EKeys::LeftMouseButton)
		{
			bKeyboardCaptured = true;
			// Keys already mirrored down are Decal's now: capture releases them with its own keys.
			ForwardedKeys.Append(MirroredKeys);
			MirroredKeys.Reset();
			SeedHeldModifiers(*S, E.GetModifierKeys());
			// Preserve game-viewport focus so held locomotion survives the Decal click. A focused
			// Slate text editor is different: character events bypass IInputProcessor and route
			// directly along the focus path, so clear only that focus to prevent typing into both
			// Decal and Mattekar chat. ClearKeyboardFocus also ends active IME composition.
			const TSharedPtr<SWidget> Focused = SlateApp.GetKeyboardFocusedWidget();
			if (Focused.IsValid() && Focused->GetTypeAsString().Contains(TEXT("EditableText")))
			{
				SlateApp.ClearKeyboardFocus(EFocusCause::Mouse);
			}
		}
		HeldButtons |= static_cast<uint32>(Mk); // own this button until its up (drag capture)
		LastClientX = X;
		LastClientY = Y;
		S->ForwardMouseToClient(bDouble ? Button.DoubleClick : Button.Down,
			MkWord(E), X, Y);
		return true;
	}

	/** A drag ended without Decal seeing its release: a later leave move would carry the window to the leave
	 *  point, so the cut drag owes Decal no leave. */
	void ForgetCutDrag()
	{
		if (HeldButtons != 0)
		{
			DecalHover.TakeLeave();
		}
		HeldButtons = 0;
	}

	void NotifyNativePointerCancellation()
	{
		if (UAcOverlayComposite* Overlay = Owner.Get(); HeldButtons != 0 && Overlay && Overlay->bNativeSource)
		{
			Overlay->ForwardMouseToClient(WM_CANCELMODE, 0, 0, 0);
		}
	}

	void ReleasePointerCapture()
	{
		NotifyNativePointerCancellation();
		UAcOverlayComposite* S = Owner.Get();
		if (S != nullptr)
		{
			const struct FRelease
			{
				uint32 Mask;
				uint32 Message;
			} Releases[] = {
				{MK_LBUTTON, WM_LBUTTONUP},
				{MK_RBUTTON, WM_RBUTTONUP},
				{MK_MBUTTON, WM_MBUTTONUP},
			};
			for (const FRelease& Release : Releases)
			{
				if ((HeldButtons & Release.Mask) != 0)
				{
					HeldButtons &= ~Release.Mask;
					S->ForwardMouseToClient(
						Release.Message, HeldButtons, LastClientX, LastClientY);
				}
			}
		}
		HeldButtons = 0;
	}

	void ReleaseKeyboardCapture()
	{
		ReleaseKeys(ForwardedKeys);
		if (bKeyboardCaptured)
		{
			if (UAcOverlayComposite* Overlay = Owner.Get(); Overlay && Overlay->bNativeSource)
			{
				if (HWND Window = static_cast<HWND>(Overlay->ResolveClientHwnd()))
				{
					PostMessageW(Window, WM_KILLFOCUS, 0, 0);
				}
			}
		}
		bKeyboardCaptured = false;
		bReleaseOnEscapeUp = false;
	}

	// Sends Decal the key-up of every key in Keys and forgets them, so it never keeps a stuck key.
	void ReleaseKeys(TSet<uint32>& Keys)
	{
		if (UAcOverlayComposite* S = Owner.Get())
		{
			const bool bAltHeld = Keys.Contains(VK_MENU) || Keys.Contains(VK_LMENU) || Keys.Contains(VK_RMENU);
			// Release dependent keys before modifiers. TSet iteration order is unspecified; releasing
			// Alt first could turn an Alt chord's remaining key-up into an ordinary WM_KEYUP.
			for (const uint32 Forwarded : Keys)
			{
				const uint32 Vk = Forwarded & ~ExtendedTwinFlag;
				if (!IsModifierKey(Vk))
				{
					S->ForwardKeyToClient(Vk, false, false, bAltHeld, (Forwarded & ExtendedTwinFlag) != 0u);
				}
			}
			const uint32 Modifiers[] = {
				VK_LSHIFT, VK_RSHIFT, VK_SHIFT, VK_LCONTROL, VK_RCONTROL, VK_CONTROL,
				VK_LMENU, VK_RMENU, VK_MENU,
			};
			for (const uint32 Vk : Modifiers)
			{
				if (Keys.Contains(Vk))
				{
					S->ForwardKeyToClient(Vk, false, false, bAltHeld || IsAltKey(Vk));
				}
			}
		}
		Keys.Reset();
	}

	void ReleaseMirroredKeys() { ReleaseKeys(MirroredKeys); }

	// Retail Decal sees every key the game window gets, so its plugins' hotkeys (Virindi Hotkey System,
	// DHS) fire during play. While no plugin window holds the keyboard, the native sidecar's Decal gets a
	// copy of each key and UE still acts on it (#5589). Typed text stays out: it is not a hotkey.
	void MirrorKeyDown(FSlateApplication& SlateApp, const FKeyEvent& E)
	{
		UAcOverlayComposite* S = Owner.Get();
		const uint32 Vk = AcMapKeyboardVirtualKey(E);
		if (S == nullptr || Vk == 0 || !S->CanMirrorKeysToDecal())
		{
			return;
		}
		const TSharedPtr<SWidget> Focused = SlateApp.GetKeyboardFocusedWidget();
		if (Focused && (AcUiFocusPolicy::IsTextEntryWidget(*Focused) ||
			AcUiFocusPolicy::IsInsideKeyboardOwner(SlateApp, *Focused)))
		{
			return;
		}
		const bool bExtendedTwin = AcIsExtendedTwinKey(E.GetKey());
		const bool bAlt = E.GetModifierKeys().IsAltDown() || IsAltKey(Vk);
		S->ForwardKeyToClient(Vk, true, E.IsRepeat(), bAlt, bExtendedTwin);
		MirroredKeys.Add(bExtendedTwin ? Vk | ExtendedTwinFlag : Vk);
	}

	void MirrorKeyUp(const FKeyEvent& E)
	{
		const uint32 Vk = AcMapKeyboardVirtualKey(E);
		const bool bExtendedTwin = AcIsExtendedTwinKey(E.GetKey());
		UAcOverlayComposite* S = Owner.Get();
		if (MirroredKeys.Remove(bExtendedTwin ? Vk | ExtendedTwinFlag : Vk) > 0 && S != nullptr)
		{
			S->ForwardKeyToClient(Vk, false, false, E.GetModifierKeys().IsAltDown() || IsAltKey(Vk), bExtendedTwin);
		}
	}

	void SeedHeldModifiers(UAcOverlayComposite& S, const FModifierKeysState& M)
	{
		auto Seed = [this, &S](uint32 Vk, bool bDown)
		{
			if (bDown && !ForwardedKeys.Contains(Vk))
			{
				const bool bAltAlreadyForwarded = ForwardedKeys.Contains(VK_MENU) ||
					ForwardedKeys.Contains(VK_LMENU) || ForwardedKeys.Contains(VK_RMENU);
				S.ForwardKeyToClient(Vk, true, false, bAltAlreadyForwarded || IsAltKey(Vk));
				ForwardedKeys.Add(Vk);
			}
		};
		Seed(VK_LSHIFT, M.IsLeftShiftDown());
		Seed(VK_RSHIFT, M.IsRightShiftDown());
		Seed(VK_LCONTROL, M.IsLeftControlDown());
		Seed(VK_RCONTROL, M.IsRightControlDown());
		Seed(VK_LMENU, M.IsLeftAltDown());
		Seed(VK_RMENU, M.IsRightAltDown());
	}

	/** The next sequence no outstanding press still uses; a held press keeps its tag after its record expires. */
	uint32 TakeVerdictSequence()
	{
		for (;;)
		{
			NextVerdictSequence = NextVerdictSequence % 0xFFFFu + 1u;
			bool bInUse = AwaitingVerdict.Contains(NextVerdictSequence);
			for (const TPair<uint32, uint32>& Held : HeldVerdicts)
			{
				bInUse |= Held.Value == NextVerdictSequence;
			}
			if (!bInUse)
			{
				return NextVerdictSequence;
			}
		}
	}

	void CancelVerdicts()
	{
		AwaitingVerdict.Reset();
		HeldVerdicts.Reset();
	}

	/** The physical key a forwarded message names, computed from what ForwardKeyToClient posts. */
	static uint32 VerdictKey(uint32 Vk, bool bExtendedTwin)
	{
		const FAcClientKeyMessage Packed = AcPackVirtualKeyMessage(Vk, true, false, false, bExtendedTwin);
		return AcDecal::NormalizePostedVirtualKey(Packed.VirtualKey, Packed.LParam);
	}

	static bool IsAltKey(uint32 Vk)
	{
		return Vk == VK_MENU || Vk == VK_LMENU || Vk == VK_RMENU;
	}

	static bool IsModifierKey(uint32 Vk)
	{
		return Vk == VK_SHIFT || Vk == VK_LSHIFT || Vk == VK_RSHIFT ||
			Vk == VK_CONTROL || Vk == VK_LCONTROL || Vk == VK_RCONTROL || IsAltKey(Vk);
	}

	// The MK_* wParam word: buttons we currently own + live modifier keys (shift/ctrl).
	WPARAM MkWord(const FPointerEvent& E) const
	{
		WPARAM Mk = HeldButtons;
		const FModifierKeysState& M = E.GetModifierKeys();
		if (M.IsShiftDown())   { Mk |= MK_SHIFT; }
		if (M.IsControlDown()) { Mk |= MK_CONTROL; }
		return Mk;
	}

	uint32 HeldButtons = 0; // MK_* bits for buttons whose press landed on the overlay
	FAcDecalHoverTracker DecalHover;
	int32 LastClientX = 0;
	int32 LastClientY = 0;
	/** Forwarded keys: the virtual key, plus ExtendedTwinFlag for Num Enter, so it and Enter are held apart (#3728). */
	static constexpr uint32 ExtendedTwinFlag = 0x100u;
	TSet<uint32> ForwardedKeys;
	/** Keys copied to Decal during play while it does not own the keyboard (#5589), same encoding. */
	TSet<uint32> MirroredKeys;
	TSet<FKey> ReservedChordKeys;
	/** A press forwarded while Decal held the keyboard, until the sidecar returns it or not (#6686). */
	struct FAwaitedKey
	{
		FKeyEvent Event;
		double ForwardedSeconds = 0.0;
		/** The physical release arrived before the press verdict. Replay it if the press is returned. */
		bool bReleased = false;
		/** Decal declined the press and the game has it; its repeats follow until the release. */
		bool bAccepted = false;
	};
	/** Keyed by the press's verdict sequence, which its forwarded messages carry. A press Decal ate never
	 *  returns, so its entry expires. Focus loss and a shell modal cancel them all. */
	TMap<uint32, FAwaitedKey> AwaitingVerdict;
	/** The press each held key belongs to, by VerdictKey: its repeats and release carry that sequence. */
	TMap<uint32, uint32> HeldVerdicts;
	/** The last sequence handed out; 1 to 0xFFFF, as it rides in WParam's high word. */
	uint32 NextVerdictSequence = 0;
	static constexpr double VerdictLifetimeSeconds = 1.0;
	/** A returned press is going through Slate again; this preprocessor lets it pass untouched. */
	bool bReplaying = false;
	FAcPluginInputState PluginInput;
	bool bKeyboardCaptured = false;
	bool bReleaseOnEscapeUp = false;
	bool bShellModalActive = false;
#endif
	TWeakObjectPtr<UAcOverlayComposite> Owner;
};

// --- UAcOverlayComposite overlay-input members ---

bool UAcOverlayComposite::CanMirrorKeysToDecal() const
{
	return bNativeSource && DecalOverlay != nullptr && !bShellModalActive;
}

bool UAcOverlayComposite::IsHigherViewportLayerAt(const FVector2D& ScreenPosition, int32 UserIndex) const
{
	if (!bNativeSource || bLegacyViewActive || !OverlayWidget || !FSlateApplication::IsInitialized())
	{
		return false;
	}
	FSlateApplication& Slate = FSlateApplication::Get();
	const FWidgetPath Path = Slate.LocateWindowUnderMouse(ScreenPosition, Slate.GetInteractiveTopLevelWindows(),
		true, UserIndex);
	return Path.IsValid() && IsHitAboveOverlay(Path);
}

bool UAcOverlayComposite::IsHitAboveOverlay(const FWidgetPath& Path) const
{
	const TSharedPtr<SWidget> ViewportOverlay = OverlayWidget->GetParentWidget();
	if (!ViewportOverlay || ViewportOverlay->GetType() != FName(TEXT("SOverlay")))
	{
		return false;
	}
	for (int32 Index = 0; Index + 1 < Path.Widgets.Num(); ++Index)
	{
		if (&Path.Widgets[Index].Widget.Get() != ViewportOverlay.Get())
		{
			continue;
		}
		// The Decal image is hit-test invisible, so this is the real Slate target beneath
		// or above that image. Read its hosted z, including in-place window restacks.
		const SWidget& Hit = Path.Widgets[Index + 1].Widget.Get();
		const FChildren* Slots = ViewportOverlay->GetChildren();
		for (int32 SlotIndex = 0; SlotIndex < Slots->Num(); ++SlotIndex)
		{
			if (&Slots->GetChildAt(SlotIndex).Get() == &Hit)
			{
				return static_cast<const SOverlay::FOverlaySlot&>(Slots->GetSlotAt(SlotIndex)).GetZOrder()
					> OverlayZOrder;
			}
		}
		return false;
	}
	// A separate Slate popup window can cover the viewport without being its child.
	const TSharedPtr<SWindow> OverlayWindow = FSlateApplication::Get().FindWidgetWindow(OverlayWidget.ToSharedRef());
	return OverlayWindow && &Path.GetWindow().Get() != OverlayWindow.Get();
}

bool UAcOverlayComposite::TakesPointerPressAt(const FVector2D& ScreenPosition, const FKey& Button,
	int32 UserIndex) const
{
#if PLATFORM_WINDOWS
	// A button Decal has no message for (the thumb buttons) stays with the game, as the overlay declines it.
	FAcClientMouseButton Mapped;
	return OverlayInputPre.IsValid() && AcMapMouseButton(Button, Mapped)
		&& OverlayInputPre->TakesPressAt(ScreenPosition, UserIndex);
#else
	(void)ScreenPosition;
	(void)Button;
	(void)UserIndex;
	return false;
#endif
}

void UAcOverlayComposite::ReleasePluginInput()
{
	if (OverlayInputPre.IsValid())
	{
		OverlayInputPre->ReleasePluginInput();
	}
}

bool UAcOverlayComposite::ReplayPluginInput(uint32 Message, uint32 WParam, uint32 LParam, bool bRetailUi)
{
	return OverlayInputPre.IsValid() && OverlayInputPre->ReplayPluginInput(Message, WParam, LParam, bRetailUi);
}

void UAcOverlayComposite::ReplayDeclinedKey(uint32 Message, uint32 VirtualKey, uint32 LParam)
{
	if (OverlayInputPre.IsValid())
	{
		OverlayInputPre->ReplayDeclinedKey(Message, VirtualKey, LParam);
	}
}

bool UAcOverlayComposite::HasKeyboardCapture() const
{
	return OverlayInputPre.IsValid() &&
		OverlayInputPre->HasKeyboardCapture();
}

void UAcOverlayComposite::EndDecalHover()
{
	if (OverlayInputPre.IsValid())
	{
		OverlayInputPre->EndDecalHover();
	}
}

void UAcOverlayComposite::SetShellModalActive(bool bActive)
{
	bShellModalActive = bActive;
	if (OverlayInputPre.IsValid())
	{
		OverlayInputPre->SetShellModalActive(bActive);
	}
}

void UAcOverlayComposite::RegisterOverlayInput()
{
	if (OverlayInputPre.IsValid() || !FSlateApplication::IsInitialized())
	{
		return;
	}
	OverlayInputPre = MakeShared<FAcOverlayInputPreprocessor>(this);
	OverlayInputPre->SetShellModalActive(bShellModalActive);
	// Index 0: ahead of the mouse-look preprocessor, so consuming a click over an overlay
	// window stops it from starting camera-look / hiding the cursor.
	FSlateApplication::Get().RegisterInputPreProcessor(OverlayInputPre, 0);
}

void UAcOverlayComposite::UnregisterOverlayInput()
{
	if (OverlayInputPre.IsValid())
	{
		if (FSlateApplication::IsInitialized())
		{
			FSlateApplication::Get().UnregisterInputPreProcessor(OverlayInputPre);
		}
		OverlayInputPre.Reset();
	}
}

bool UAcOverlayComposite::OverlayScreenToClient(FVector2D ScreenPos, int32& OutX, int32& OutY, bool& bInside) const
{
	bInside = false;
	if (!OverlayImage.IsValid() || OverlayScratch == nullptr)
	{
		return false;
	}
	const uint32 W = OverlayScratch->Width, H = OverlayScratch->Height;
	if (W == 0 || H == 0)
	{
		return false;
	}
	// The SImage's local space is the unscaled client rect (0..W, 0..H): the ScaleBox layout
	// scale + letterbox translation are in the accumulated transform, which AbsoluteToLocal
	// divides out -- so no manual scale math and the mapping is DPI-correct by construction.
	const FGeometry& Geo = OverlayImage->GetTickSpaceGeometry();
	const FVector2D Local = Geo.AbsoluteToLocal(ScreenPos);
	OutX = FMath::FloorToInt(Local.X);
	OutY = FMath::FloorToInt(Local.Y);
	bInside = (OutX >= 0 && OutY >= 0 && (uint32)OutX < W && (uint32)OutY < H);
	return true;
}

bool UAcOverlayComposite::IsOverlayOpaqueAt(int32 ClientX, int32 ClientY) const
{
	if (OverlayScratch == nullptr)
	{
		return false;
	}
	const uint32 W = OverlayScratch->Width, H = OverlayScratch->Height, Pitch = OverlayScratch->Pitch;
	if (ClientX < 0 || ClientY < 0 || (uint32)ClientX >= W || (uint32)ClientY >= H)
	{
		return false;
	}
	if ((uint32)OverlayScratch->Pixels.Num() < Pitch * H)
	{
		return false;
	}
	const uint8* P = OverlayScratch->Pixels.GetData() + (uint32)ClientY * Pitch + (uint32)ClientX * 4;
	const bool bPremul = (OverlayScratch->Flags & AC_OVERLAY_PREMULTIPLIED) != 0;
	return AcOverlayCoverageAlpha(P[0], P[1], P[2], P[3], bPremul) >= kOverlayHitAlpha;
}

void* UAcOverlayComposite::ResolveClientHwnd()
{
#if PLATFORM_WINDOWS
	// The native backend's Decal views live in the sidecar: its published input window, checked
	// against the live producer's process because Windows reuses window handles.
	if (bNativeSource)
	{
		if (DecalOverlay == nullptr)
		{
			return nullptr;
		}
		HWND Window = reinterpret_cast<HWND>(static_cast<UPTRINT>(DecalOverlay->GetInputWindow()));
		const uint32 Producer = DecalOverlay->GetProducerProcessId();
		DWORD Owner = 0;
		return Window && Producer && IsWindow(Window) && GetWindowThreadProcessId(Window, &Owner) != 0
			&& Owner == static_cast<DWORD>(Producer) ? Window : nullptr;
	}
	FAcBridgeReader* Reader = Subsystem ? Subsystem->GetReader() : nullptr;
	uint32 Pid = 0;
	if (Reader == nullptr || !Reader->GetWriterPid(Pid) || Pid == 0)
	{
		return nullptr;
	}
	// Validate the cache against the CURRENT writer pid, not just IsWindow: a client restart
	// changes the pid and Windows recycles HWND values, so IsWindow alone could hand back an
	// unrelated (possibly other-process) window and mis-route every message.
	if (CachedClientHwnd != nullptr)
	{
		HWND Cached = static_cast<HWND>(CachedClientHwnd);
		DWORD Wp = 0;
		if (IsWindow(Cached) && GetWindowThreadProcessId(Cached, &Wp) != 0 && Wp == static_cast<DWORD>(Pid))
		{
			return CachedClientHwnd;
		}
		CachedClientHwnd = nullptr; // stale (client restarted / window recreated) -> re-resolve
	}
	struct FCtx { DWORD Pid; HWND Hwnd; } Ctx{ static_cast<DWORD>(Pid), nullptr };
	EnumWindows([](HWND H, LPARAM L) -> BOOL
	{
		FCtx* C = reinterpret_cast<FCtx*>(L);
		DWORD Wp = 0;
		GetWindowThreadProcessId(H, &Wp);
		if (Wp == C->Pid)
		{
			wchar_t Cls[64];
			if (GetClassNameW(H, Cls, 64) && wcscmp(Cls, kGameWindowClass) == 0)
			{
				C->Hwnd = H;
				return BOOL(0); // found ours -> stop enumerating (TRUE/FALSE macros are hidden by UE)
			}
		}
		return BOOL(1); // keep enumerating
	}, reinterpret_cast<LPARAM>(&Ctx));
	CachedClientHwnd = Ctx.Hwnd;
	// Log the not-found -> found transition once each way (avoids per-event spam): a persistent
	// warning during bring-up means the client window class/pid lookup is failing.
	static bool bWarnedNoWindow = false;
	if (CachedClientHwnd == nullptr)
	{
		if (!bWarnedNoWindow)
		{
			bWarnedNoWindow = true;
			UE_LOG(LogAcOverlayInput, Warning,
				TEXT("client window (class '%s', pid %u) not found -- overlay input not forwarded"),
				kGameWindowClass, Pid);
		}
	}
	else
	{
		bWarnedNoWindow = false;
	}
	return CachedClientHwnd;
#else
	return nullptr;
#endif
}

void UAcOverlayComposite::ForwardMouseToClient(uint32 Msg, uint32 MkButtons, int32 ClientX, int32 ClientY, int16 Wheel)
{
#if PLATFORM_WINDOWS
	HWND H = static_cast<HWND>(ResolveClientHwnd());
	if (H == nullptr)
	{
		return;
	}
	// Mouse-message coords are signed 16-bit in lParam (GET_X_LPARAM sign-extends). Clamp so an
	// off-window drag past +/-32767 (large / multi-monitor desktop) can't WRAP to the opposite
	// side; the client window is ~1Kx1K so clamping loses nothing real.
	auto Clamp16 = [](int32 V) -> int32 { return V < -32768 ? -32768 : (V > 32767 ? 32767 : V); };
	if (Msg == WM_MOUSEWHEEL)
	{
		// WM_MOUSEWHEEL's lParam is SCREEN coords (unlike the button/move messages).
		POINT Pt{ ClientX, ClientY };
		ClientToScreen(H, &Pt);
		PostMessageW(H, bNativeSource ? AcDecal::ForwardMouse(Msg) : Msg, MAKEWPARAM(static_cast<WORD>(MkButtons), static_cast<WORD>(Wheel)),
			MAKELPARAM(Clamp16(Pt.x), Clamp16(Pt.y)));
	}
	else
	{
		// #7045: the native sidecar tells the player's pointer from a plugin's own posts by this envelope.
		PostMessageW(H, bNativeSource ? AcDecal::ForwardMouse(Msg) : Msg, static_cast<WPARAM>(MkButtons),
			MAKELPARAM(Clamp16(ClientX), Clamp16(ClientY)));
	}
#endif
}

void UAcOverlayComposite::ForwardKeyToClient(uint32 VirtualKey, bool bDown, bool bRepeat, bool bAltDown,
	bool bExtendedTwin, uint32 VerdictSequence)
{
#if PLATFORM_WINDOWS
	HWND H = static_cast<HWND>(ResolveClientHwnd());
	if (H == nullptr || VirtualKey == 0)
	{
		return;
	}

	const FAcClientKeyMessage Packed = AcPackVirtualKeyMessage(
		VirtualKey, bDown, bRepeat, bAltDown, bExtendedTwin);
	const uint32 Message = bNativeSource
		? AcDecal::ForwardedKeyboardBase + Packed.Message - AcDecal::KeyboardFirst : Packed.Message;
	const uint32 Tag = bNativeSource ? VerdictSequence << AcDecal::VerdictSequenceShift : 0u;
	PostMessageW(H, Message, static_cast<WPARAM>(Packed.VirtualKey | Tag),
		static_cast<LPARAM>(Packed.LParam));
#endif
}

#if PLATFORM_WINDOWS && !UE_BUILD_SHIPPING
// Development: a left click at a Decal overlay pixel through the composite's own forwarding,
// for checking either backend's input path without a physical mouse.
static FAutoConsoleCommandWithWorldAndArgs GAcDecalOverlayClickCommand(
	TEXT("ac.DecalOverlay.Click"),
	TEXT("Development: left-click the Decal overlay at frame pixel X Y through the composite's input forwarding."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateStatic([](const TArray<FString>& Args, UWorld* World)
	{
		auto FromWorld = [](UWorld* Candidate) -> UAcOverlayComposite*
		{
			UAcBridgeSubsystem* Bridge = Candidate ? Candidate->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
			return Bridge ? Bridge->GetDomain<UAcOverlayComposite>() : nullptr;
		};
		UAcOverlayComposite* Composite = FromWorld(World);
		if (!Composite && GEngine)
		{
			for (const FWorldContext& Context : GEngine->GetWorldContexts())
			{
				if (Context.WorldType == EWorldType::PIE || Context.WorldType == EWorldType::Game)
				{
					if ((Composite = FromWorld(Context.World())) != nullptr)
					{
						break;
					}
				}
			}
		}
		int32 X = 0;
		int32 Y = 0;
		if (!Composite || !Composite->IsOverlayPresent() || Args.Num() != 2
			|| !LexTryParseString(X, *Args[0]) || !LexTryParseString(Y, *Args[1]))
		{
			UE_LOG(LogAcOverlayInput, Warning, TEXT("ac.DecalOverlay.Click: needs X Y and a present Decal overlay"));
			return;
		}
		Composite->ForwardMouseToClient(WM_MOUSEMOVE, 0, X, Y);
		Composite->ForwardMouseToClient(WM_LBUTTONDOWN, MK_LBUTTON, X, Y);
		Composite->ForwardMouseToClient(WM_LBUTTONUP, 0, X, Y);
		UE_LOG(LogAcOverlayInput, Log, TEXT("ac.DecalOverlay.Click %d %d forwarded"), X, Y);
	}));

// Development: a key chord as the OS delivers it to Slate (modifiers down, the key down and up,
// modifiers up), so a plugin hotkey can be checked through the input preprocessors without a keyboard.
static FAutoConsoleCommand GAcDecalOverlayChordCommand(
	TEXT("ac.DecalOverlay.Chord"),
	TEXT("Development: press a key chord through Slate's key path: ac.DecalOverlay.Chord <letter or digit> [ctrl] [shift] [alt]."),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
	{
		if (Args.IsEmpty() || Args[0].Len() != 1 || !FChar::IsAlnum(Args[0][0]) || !FSlateApplication::IsInitialized())
		{
			UE_LOG(LogAcOverlayInput, Warning, TEXT("ac.DecalOverlay.Chord: needs one letter or digit"));
			return;
		}
		const bool bControl = Args.Contains(TEXT("ctrl"));
		const bool bShift = Args.Contains(TEXT("shift"));
		const bool bAlt = Args.Contains(TEXT("alt"));
		const uint32 VirtualKey = FChar::ToUpper(Args[0][0]);
		const FKey Key = FInputKeyManager::Get().GetKeyFromCodes(VirtualKey, VirtualKey);
		const FModifierKeysState Modifiers(bShift, false, bControl, false, bAlt, false, false, false, false);
		const FModifierKeysState None(false, false, false, false, false, false, false, false, false);
		FSlateApplication& Slate = FSlateApplication::Get();
		const struct FModifier
		{
			bool bHeld;
			FKey Key;
			uint32 VirtualKey;
		} Held[] = {{bControl, EKeys::LeftControl, VK_LCONTROL}, {bShift, EKeys::LeftShift, VK_LSHIFT},
			{bAlt, EKeys::LeftAlt, VK_LMENU}};
		for (const FModifier& Modifier : Held)
		{
			if (Modifier.bHeld)
			{
				Slate.ProcessKeyDownEvent(FKeyEvent(Modifier.Key, Modifiers, 0, false, 0, Modifier.VirtualKey));
			}
		}
		Slate.ProcessKeyDownEvent(FKeyEvent(Key, Modifiers, 0, false, VirtualKey, VirtualKey));
		Slate.ProcessKeyUpEvent(FKeyEvent(Key, Modifiers, 0, false, VirtualKey, VirtualKey));
		for (const FModifier& Modifier : Held)
		{
			if (Modifier.bHeld)
			{
				Slate.ProcessKeyUpEvent(FKeyEvent(Modifier.Key, None, 0, false, 0, Modifier.VirtualKey));
			}
		}
		UE_LOG(LogAcOverlayInput, Log, TEXT("ac.DecalOverlay.Chord %s ctrl %d shift %d alt %d"), *Key.ToString(),
			bControl ? 1 : 0, bShift ? 1 : 0, bAlt ? 1 : 0);
	}));
#endif
