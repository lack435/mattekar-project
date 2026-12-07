#include "MattekarCursorSubsystem.h"
#include "MattekarCursorInternal.h"

#include "AcBridgeLog.h"
#include "AcCursorCertJournal.h"
#include "AcWindowsApplication.h"
#include "ac_bridge_protocol.h"       // AC_CURSOR_CERT_WIN32_KIND_* / OWNERSHIP flags
#include "ac_cursor_fingerprint.h"    // AcCursorPathDigest_Hash (C1b-3 hit-path digest)
#include "MattekarGameViewportClient.h"
#include "AcCursorLeasedDragOperation.h"
#include "AcExternalContainerWidget.h"
#include "AcInventoryItemWidget.h"
#include "AcItemShortcut.h"
#include "Framework/Application/SlateApplication.h"
#include "GenericPlatform/GenericWindow.h"
#include "GenericPlatform/ICursor.h"
#include "GameFramework/PlayerController.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"           // GetGameInstance()->GetSubsystem<> (C1d-A DumpState)
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformApplicationMisc.h"
#include "Engine/Texture2D.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Widgets/SWindow.h"
#include "Framework/Application/SlateUser.h"  // FSlateUser::GetCursorCaptor (C1b-3)
#include "Layout/WidgetPath.h"                // FWidgetPath (C1b-3 hit path)
#include "Slate/UMGDragDropOp.h"
#include "AcRuntimeContentArchive.h"          // ADR 0033 P3 cursors slice: editorless pixel source
#include "AcRuntimeTexture.h"                 // ACTX decode -> BGRA8 mip0
#include "Util/AcManifest.h"                  // AcManifestPath / AcLooseArtifactPath
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

THIRD_PARTY_INCLUDES_START
#include <openssl/sha.h>                       // provenance: fold-verify the corpus content id
THIRD_PARTY_INCLUDES_END

#if PLATFORM_WINDOWS
#include "Windows/WindowsApplication.h"
#include "Windows/AllowWindowsPlatformTypes.h"
#include <Windows.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

#if PLATFORM_WINDOWS
class FMattekarCursorWindowsMessageHandler final : public IWindowsMessageHandler
{
public:
	explicit FMattekarCursorWindowsMessageHandler(UMattekarCursorSubsystem* InOwner)
		: Owner(InOwner) {}

	virtual bool ProcessMessage(HWND WindowHandle, uint32 Message, WPARAM,
		LPARAM LParam, int32& Result) override
	{
		if (Message == WM_SETCURSOR)
		{
			if (UMattekarCursorSubsystem* Subsystem = Owner.Get())
			{
				if (Subsystem->HandleWindowsSetCursor(
					WindowHandle, static_cast<int32>(LOWORD(LParam))))
				{
					Result = 1;
					return true;
				}
			}
		}
		return false;
	}

private:
	TWeakObjectPtr<UMattekarCursorSubsystem> Owner;
};
#endif

namespace
{
#if PLATFORM_WINDOWS
	const FName SettingsShellOwner(TEXT("settings.shell"));
#endif
}

#if PLATFORM_WINDOWS
// Feed the shared FNV-1a-32 length-delimited digest (AcCursorPathDigest_Hash) with the
// ASCII bytes of a list of widget type names. Any non-ASCII TCHAR is passed as a >0x7F
// byte so the shared helper yields 0 (matching its "non-ASCII -> untrusted digest" and
// the Python mirror). Widget type names are ASCII identifiers in practice.
static uint32 WidgetPathDigest(const TArray<FString>& Names)
{
	TArray<TArray<char>> Buffers;
	Buffers.Reserve(Names.Num());
	for (const FString& Name : Names)
	{
		TArray<char> Buf;
		Buf.Reserve(Name.Len());
		// Index by Len() (excludes the null terminator) so the byte length matches the
		// Python mirror's contract. A non-ASCII TCHAR is fed as >0x7F so the shared
		// helper yields 0 (its "untrusted digest" rule).
		for (int32 i = 0; i < Name.Len(); ++i)
		{
			const TCHAR Ch = Name[i];
			Buf.Add((Ch > 0x7F || Ch < 0) ? static_cast<char>(0x80) : static_cast<char>(Ch));
		}
		Buffers.Add(MoveTemp(Buf));
	}
	TArray<const char*> Ptrs;
	TArray<uint32> Lens;
	Ptrs.Reserve(Buffers.Num());
	Lens.Reserve(Buffers.Num());
	for (const TArray<char>& Buf : Buffers)
	{
		Ptrs.Add(Buf.Num() > 0 ? Buf.GetData() : nullptr);
		Lens.Add(static_cast<uint32>(Buf.Num()));
	}
	return AcCursorPathDigest_Hash(
		Ptrs.Num() > 0 ? Ptrs.GetData() : nullptr,
		Lens.Num() > 0 ? Lens.GetData() : nullptr,
		static_cast<uint32>(Buffers.Num()));
}
#endif

void UMattekarCursorSubsystem::ObserveWin32Cursor(
	void* OwnerWindow, bool bResolverHidden, uint32 NativeMessage) const
{
#if PLATFORM_WINDOWS
	if (!AcCursorCertUe_Enabled()) return;
	if (bResolverHidden)
	{
		// C1b-3: a RESOLVER-verified NONE frame, keyed on the resolver deciding hidden,
		// NOT on the OS cursor state. No handle, no fingerprint; the journal stamps
		// EVENT_WIN32_RESOLVER_HIDDEN and records GetCursorInfo showing best-effort.
		FAcCursorCertWin32Obs Hidden;
		Hidden.Kind = static_cast<uint32>(AC_CURSOR_CERT_WIN32_KIND_NONE);
		Hidden.Handle = nullptr;
		Hidden.bResolverHidden = true;
		Hidden.OwnerWindow = OwnerWindow;
		Hidden.ScalePercent = ActiveKey.ScalePercent;
		Hidden.Dpi = ActiveKey.Dpi;
		Hidden.ClientBridgeEpoch = bHaveClientCommit ? AcceptedBridgeEpoch : 0u;
		Hidden.ClientCommitSeq = bHaveClientCommit ? ClientCommit.CommitSequence : 0u;
		Hidden.NativeMessage = NativeMessage;
		AcCursorCertUe_ObserveWin32(Hidden);
		return;
	}
	HCURSOR Shown = ::GetCursor();
	if (Shown == nullptr)
	{
		// Null == hidden/none but with no resolver-hidden intent: unverifiable, skip.
		return;
	}
	void* ShownHandle = reinterpret_cast<void*>(Shown);
	FAcCursorCertWin32Obs Obs;
	// Classification by OWNERSHIP, not `== ActiveHandle`: a prior Mattekar handle
	// still shown during a transition is CUSTOM, not a fallback. The journal records
	// the actual handle; the evaluator's terminal-handle correlation enforces that
	// the cursor SETTLED on the resolved handle.
	Obs.Kind = OwnedHandles.Contains(ShownHandle)
		? static_cast<uint32>(AC_CURSOR_CERT_WIN32_KIND_CUSTOM)
		: static_cast<uint32>(AC_CURSOR_CERT_WIN32_KIND_WINDOWS);
	Obs.Handle = ShownHandle;
	Obs.OwnerWindow = OwnerWindow;
	Obs.ScalePercent = ActiveKey.ScalePercent;
	Obs.Dpi = ActiveKey.Dpi;
	Obs.ClientBridgeEpoch = bHaveClientCommit ? AcceptedBridgeEpoch : 0u;
	Obs.ClientCommitSeq = bHaveClientCommit ? ClientCommit.CommitSequence : 0u;
	Obs.NativeMessage = NativeMessage;
	AcCursorCertUe_ObserveWin32(Obs);
#else
	(void)OwnerWindow;
	(void)bResolverHidden;
	(void)NativeMessage;
#endif
}

void UMattekarCursorSubsystem::ObserveOwnership() const
{
#if PLATFORM_WINDOWS
	if (!AcCursorCertUe_Enabled() || !FSlateApplication::IsInitialized()) return;

	FAcCursorCertOwnershipObs Obs;
	Obs.ViewportGeneration = ViewportGeneration;
	Obs.bOriginalView = bOriginalViewActive;
	Obs.bOriginalViewSettled = bOriginalViewSettled;
	Obs.ClientBridgeEpoch = bHaveClientCommit ? AcceptedBridgeEpoch : 0u;
	Obs.ClientCommitSeq = bHaveClientCommit ? ClientCommit.CommitSequence : 0u;

	// One cursor read, reused for every Win32 + Slate query so they never observe two
	// different positions. A failed read leaves the sample invalid.
	POINT Pt = {};
	const bool bHavePt = (::GetCursorPos(&Pt) != 0);  // FALSE is undefined after HideWindowsPlatformTypes
	bool bSampleValid = bHavePt;
	// Capture the foreground window and the window under the pointer ONCE, so the stored
	// event fields and the SAMPLE_VALID coherence test below describe the SAME
	// observation. Re-reading GetForegroundWindow()/WindowFromPoint() for the validity
	// check would let a focus/hierarchy change between the two reads set SAMPLE_VALID
	// while the recorded window tuple describes a different frame -- and the evaluator
	// trusts that flag.
	const HWND ForegroundHwnd = ::GetForegroundWindow();
	const HWND PointerHwnd = bHavePt ? ::WindowFromPoint(Pt) : nullptr;
	Obs.OwnerWindow = reinterpret_cast<uint64>(ForegroundHwnd);
	Obs.PointerWindow = reinterpret_cast<uint64>(PointerHwnd);
	Obs.PointerX = bHavePt ? static_cast<int32>(Pt.x) : 0;
	Obs.PointerY = bHavePt ? static_cast<int32>(Pt.y) : 0;

	// Resolve the viewport top-level HWND (the same idiom HandleWindowsSetCursor uses).
	HWND ViewportHwnd = nullptr;
	const UMattekarGameViewportClient* Viewport = AttachedViewport.Get();
	const TSharedPtr<SWindow> ViewportWindow = Viewport != nullptr ? Viewport->GetWindow() : nullptr;
	const TSharedPtr<FGenericWindow> NativeWindow = ViewportWindow.IsValid()
		? ViewportWindow->GetNativeWindow() : nullptr;
	if (NativeWindow.IsValid())
	{
		ViewportHwnd = reinterpret_cast<HWND>(NativeWindow->GetOSWindowHandle());
	}

	// Window rect + non-client via native HWND rectangles (one authoritative algorithm).
	bool bInClientRect = false;
	if (ViewportHwnd != nullptr && ::IsWindow(ViewportHwnd))
	{
		RECT Wr = {};
		RECT Cr = {};
		if (::GetWindowRect(ViewportHwnd, &Wr))
		{
			Obs.RectLeft = static_cast<int32>(Wr.left);
			Obs.RectTop = static_cast<int32>(Wr.top);
			Obs.RectRight = static_cast<int32>(Wr.right);
			Obs.RectBottom = static_cast<int32>(Wr.bottom);
		}
		else { bSampleValid = false; }
		if (bHavePt && ::GetClientRect(ViewportHwnd, &Cr))
		{
			POINT TL = { Cr.left, Cr.top };
			POINT BR = { Cr.right, Cr.bottom };
			if (::ClientToScreen(ViewportHwnd, &TL) && ::ClientToScreen(ViewportHwnd, &BR))
			{
				bInClientRect = (Pt.x >= TL.x && Pt.x < BR.x && Pt.y >= TL.y && Pt.y < BR.y);
				const bool bInWindow = (Pt.x >= Wr.left && Pt.x < Wr.right &&
					Pt.y >= Wr.top && Pt.y < Wr.bottom);
				Obs.bNonClient = (bInWindow && !bInClientRect);
			}
			else { bSampleValid = false; }
		}
		else { bSampleValid = false; }
	}
	else { bSampleValid = false; }

	// Capture owner + is-viewport-captor, and the authoritative hit path (every frame).
	// Capture owner + is-viewport-captor via the PUBLIC FSlateUser API (the
	// FSlateApplication captor/hit-test overrides are protected).
	const TSharedPtr<FSlateUser> User = FSlateApplication::Get().GetCursorUser();
	if (User.IsValid())
	{
		const TSharedPtr<SWidget> Captor = User->GetCursorCaptor();
		if (Captor.IsValid())
		{
			const FString CaptorType = Captor->GetTypeAsString();
			Obs.CaptureOwner = WidgetPathDigest({ CaptorType });
		}
		if (Viewport != nullptr)
		{
			const TSharedPtr<SWidget> ViewportWidget = Viewport->GetGameViewportWidget();
			if (ViewportWidget.IsValid())
			{
				Obs.bCaptured = User->DoesWidgetHaveCursorCapture(ViewportWidget);
			}
		}
	}
	// Authoritative hit path EVERY frame (re-hit-tests now; no cached digest reuse).
	// LocateWindowUnderMouse is the PUBLIC authoritative locate; scoping it to the
	// viewport window yields the deepest widget under the pointer within it.
	bool bAnchorMissingUnderOV = false;
	if (ViewportWindow.IsValid() && bHavePt)
	{
		const TArray<TSharedRef<SWindow>> Windows = { ViewportWindow.ToSharedRef() };
		const FWidgetPath HitPath = FSlateApplication::Get().LocateWindowUnderMouse(
			FVector2D(static_cast<float>(Pt.x), static_cast<float>(Pt.y)),
			Windows, /*bIgnoreEnabledStatus*/ false, /*UserIndex*/ 0);
		if (HitPath.IsValid())
		{
			// One walk: the type-name digest (C1b-3) + the C1c-3 OV hit-path classifier.
			// The coherent OV leaf is the game viewport widget (GetGameViewportWidget); Slate
			// resolves the cursor by taking the DEEPEST widget whose OnCursorQuery is set. A
			// cursor-arbitrating widget DEEPER than the viewport anchor is a hidden Remastered
			// leak beneath the (hit-test-invisible) OV layer (validated by the C1c-3 spike:
			// coherent OV terminates at SPIEViewport==anchor; an interactive SButton leak sits
			// deeper). Passive deeper containers (OnCursorQuery unset) never trigger.
			const SWidget* AnchorW =
				(Viewport != nullptr && Viewport->GetGameViewportWidget().IsValid())
				? static_cast<const SWidget*>(Viewport->GetGameViewportWidget().Get()) : nullptr;
			// Query cursor arbitration with the SAME pointer state Slate resolves the cursor
			// with -- the real cursor position (the one LocateWindowUnderMouse used), the
			// currently pressed mouse buttons, and the modifier keys -- not a default-
			// constructed FPointerEvent at (0,0). An empty event would mis-answer widgets whose
			// OnCursorQuery depends on position or button state (e.g. a widget arbitrating only
			// during a drag), risking a false negative or positive. The dwell is quiescent, so
			// in the ordinary case no buttons are down; the position is the material difference.
			const FVector2D CursorQueryPos(static_cast<float>(Pt.x), static_cast<float>(Pt.y));
			const FPointerEvent CursorQueryEvent(
				/*PointerIndex*/ 0, CursorQueryPos, /*LastPosition*/ CursorQueryPos,
				FSlateApplication::Get().GetPressedMouseButtons(),
				/*EffectingButton*/ EKeys::Invalid, /*WheelDelta*/ 0.0f,
				FSlateApplication::Get().GetModifierKeys());
			int32 AnchorIdx = INDEX_NONE;
			int32 ArbiterIdx = INDEX_NONE;  // deepest cursor-arbitrating widget = the one Slate selects
			TArray<FString> Names;
			for (int32 i = 0; i < HitPath.Widgets.Num(); ++i)
			{
				const FArrangedWidget& AW = HitPath.Widgets[i];
				Names.Add(AW.Widget->GetTypeAsString());
				if (AnchorW != nullptr && static_cast<const SWidget*>(&AW.Widget.Get()) == AnchorW)
				{
					AnchorIdx = i;
				}
				if (AW.Widget->OnCursorQuery(AW.Geometry, CursorQueryEvent).IsEventHandled())
				{
					ArbiterIdx = i;
				}
			}
			Obs.SlateHitPath = WidgetPathDigest(Names);
			if (bOriginalViewSettled)
			{
				if (AnchorW == nullptr || AnchorIdx == INDEX_NONE)
				{
					// No viewport anchor in the hit path under settled OV: an incoherent
					// sample. Fail closed rather than manufacture a hidden-hit verdict.
					bAnchorMissingUnderOV = true;
				}
				else if (ArbiterIdx != INDEX_NONE && ArbiterIdx > AnchorIdx)
				{
					Obs.bHiddenHit = true;
				}
			}
		}
		else if (bOriginalViewSettled)
		{
			bAnchorMissingUnderOV = true;  // no hit path at all under settled OV -> incoherent
		}
	}

	// A COHERENT in-viewport foreground observation: the foreground window IS the
	// viewport top-level, WindowFromPoint belongs to that same root, and the pointer
	// is inside the client rect. Native Slate/PIE children are legitimate here; the
	// presenter reacquisition gate separately rejects an unrelated exact claimant.
	if (bSampleValid && ViewportHwnd != nullptr && bHavePt)
	{
		const HWND PointerRoot = ::GetAncestor(PointerHwnd, GA_ROOT);
		bSampleValid = (ForegroundHwnd == ViewportHwnd) &&
			(PointerRoot == ViewportHwnd) && bInClientRect;
	}
	else
	{
		bSampleValid = false;
	}
	// C1c-3 (B3): under settled OV, a missing viewport anchor / hit path is an INCOHERENT
	// sample -- fail closed so it degrades to status 2 rather than passing with no hidden-hit.
	if (bAnchorMissingUnderOV) { bSampleValid = false; }
	Obs.bSampleValid = bSampleValid;
	const TSharedPtr<FDragDropOperation> DragDrop =
		FSlateApplication::Get().GetDragDroppingContent();
	if (DragDrop.IsValid() && DragDrop->IsOfType<FUMGDragDropOp>())
	{
		const TSharedPtr<FUMGDragDropOp> UMGDrag =
			StaticCastSharedPtr<FUMGDragDropOp>(DragDrop);
		UDragDropOperation* Operation = UMGDrag->GetOperation();
		Obs.bInventoryDragActive = Cast<UAcInventoryDragOperation>(Operation) != nullptr;
		Obs.bExternalDragActive =
			Cast<UAcExternalInventoryDragOperation>(Operation) != nullptr;
		Obs.bShortcutDragActive =
			Cast<UAcItemShortcutDragOperation>(Operation) != nullptr;
		if (const UAcCursorLeasedDragOperation* Leased =
			Cast<UAcCursorLeasedDragOperation>(Operation))
		{
			const FName LeaseOwner = Leased->GetCursorLeaseOwner();
			Obs.bDragCursorLeaseWinning =
				!LeaseOwner.IsNone() && LeaseOwner == FindWinningRoleLeaseOwner();
		}
	}
	Obs.bViewportAttached = AttachedViewport.IsValid();
	Obs.bPointerInside = bPointerInside;
	Obs.bApplicationActive = bApplicationActive;
	Obs.bCustomInstalled = bCustomInstalled;
	Obs.bStandardShapesOverridden = bStandardShapesOverridden;
	Obs.bWindowsClassOverridden = bWindowsClassOverridden;
	Obs.bSoftwareCursorCaptured = bSoftwareSettingCaptured;
	Obs.bControllerVisibilityCaptured = bControllerVisibilityCaptured;
	const FRoleLease* SettingsRole = RoleLeases.Find(SettingsShellOwner);
	const FVisibilityLease* SettingsVisibility = VisibilityLeases.Find(SettingsShellOwner);
	Obs.bSettingsShellActive = SettingsRole != nullptr && SettingsVisibility != nullptr &&
		SettingsRole->Role == AC_CURSOR_ROLE_ARROW && SettingsRole->Scope == EMattekarCursorLeaseScope::Shell &&
		SettingsVisibility->bVisible;

	AcCursorCertUe_ObserveOwnership(Obs);
#endif
}

void UMattekarCursorSubsystem::RegisterWindowsMessageHandler()
{
#if PLATFORM_WINDOWS
	if (WindowsMessageHandler != nullptr || !FSlateApplication::IsInitialized()) return;
	const TSharedPtr<FWindowsApplication> Windows = AcWindowsApplication::Find();
	if (!Windows.IsValid()) return;
	WindowsMessageHandler = new FMattekarCursorWindowsMessageHandler(this);
	Windows->AddMessageHandler(*WindowsMessageHandler);
#endif
}

void UMattekarCursorSubsystem::UnregisterWindowsMessageHandler()
{
#if PLATFORM_WINDOWS
	RestoreWindowsClassCursor();
	if (WindowsMessageHandler != nullptr && FSlateApplication::IsInitialized())
	{
		const TSharedPtr<FWindowsApplication> Windows = AcWindowsApplication::Find();
		if (Windows.IsValid()) Windows->RemoveMessageHandler(*WindowsMessageHandler);
	}
	delete WindowsMessageHandler;
	WindowsMessageHandler = nullptr;
#endif
}

bool UMattekarCursorSubsystem::HandleWindowsSetCursor(
	void* WindowHandle, int32 HitTest)
{
#if PLATFORM_WINDOWS
	if (HitTest != HTCLIENT || WindowHandle == nullptr || !bPointerInside ||
		!bApplicationActive || !bCustomInstalled || ActiveHandle == nullptr)
	{
		return false;
	}
	const UMattekarGameViewportClient* Viewport = AttachedViewport.Get();
	const TSharedPtr<SWindow> ViewportWindow = Viewport != nullptr
		? Viewport->GetWindow() : nullptr;
	const TSharedPtr<FGenericWindow> ViewportNativeWindow = ViewportWindow.IsValid()
		? ViewportWindow->GetNativeWindow() : nullptr;
	if (!ViewportNativeWindow.IsValid())
	{
		return false;
	}
	HWND NativeWindow = reinterpret_cast<HWND>(WindowHandle);
	HWND ViewportHwnd = reinterpret_cast<HWND>(
		ViewportNativeWindow->GetOSWindowHandle());
	DWORD WindowProcessId = 0;
	if (NativeWindow == nullptr || ::GetAncestor(NativeWindow, GA_ROOT) != ViewportHwnd ||
		::GetWindowThreadProcessId(NativeWindow, &WindowProcessId) == 0 ||
		WindowProcessId != ::GetCurrentProcessId() || !MattekarCursorPrivate::IsOwnedViewportPointer(ViewportHwnd))
	{
		return false;
	}
	if (NativeWindow != ViewportHwnd)
	{
		// A same-process native child (the normal PIE render child) may receive
		// WM_SETCURSOR. Own only the physical cursor; never mutate the child's class.
		// Sample first so this repair cannot hide a Windows fallback after a CUSTOM
		// baseline has already been established for the generation.
		ObserveWin32Cursor(ViewportHwnd, false, WM_SETCURSOR);
		const TSharedPtr<ICursor> PlatformCursor =
			FSlateApplication::IsInitialized()
			? FSlateApplication::Get().GetPlatformCursor() : nullptr;
		if (PlatformCursor.IsValid())
		{
			PlatformCursor->SetType(EMouseCursor::Custom);
		}
		::SetCursor(reinterpret_cast<HCURSOR>(ActiveHandle));
		ObserveWin32Cursor(ViewportHwnd, false, WM_SETCURSOR);
		return true;
	}
	// Observe what is shown BEFORE we re-assert: a non-owned handle here is a genuine
	// fallback (the journal drops it if no CUSTOM exists this generation yet, i.e. a
	// leading baseline). Then re-assert and observe the CUSTOM install we just made.
	ObserveWin32Cursor(NativeWindow, false, WM_SETCURSOR);
	if (CursorWindowHandle != NativeWindow)
	{
		RestoreWindowsClassCursor();
		if (bWindowsClassOverridden) return false;
		CursorWindowHandle = NativeWindow;
		CursorWindowViewportGeneration = ViewportGeneration;
		SavedWindowClassCursor = reinterpret_cast<void*>(
			GetClassLongPtr(NativeWindow, GCLP_HCURSOR));
	}
	SetClassLongPtr(NativeWindow, GCLP_HCURSOR,
		reinterpret_cast<LONG_PTR>(ActiveHandle));
	bWindowsClassOverridden = reinterpret_cast<void*>(
		GetClassLongPtr(NativeWindow, GCLP_HCURSOR)) == ActiveHandle;
	const TSharedPtr<ICursor> PlatformCursor =
		FSlateApplication::IsInitialized()
		? FSlateApplication::Get().GetPlatformCursor() : nullptr;
	if (PlatformCursor.IsValid())
	{
		PlatformCursor->SetType(EMouseCursor::Custom);
	}
	::SetCursor(reinterpret_cast<HCURSOR>(ActiveHandle));
	ObserveWin32Cursor(NativeWindow, false, WM_SETCURSOR);
	return true;
#else
	(void)WindowHandle;
	(void)HitTest;
	return false;
#endif
}

void UMattekarCursorSubsystem::RestoreWindowsClassCursor()
{
#if PLATFORM_WINDOWS
	HWND NativeWindow = reinterpret_cast<HWND>(CursorWindowHandle);
	if (bWindowsClassOverridden)
	{
		const UMattekarGameViewportClient* Viewport = AttachedViewport.Get();
		const TSharedPtr<SWindow> ViewportWindow = Viewport != nullptr
			? Viewport->GetWindow() : nullptr;
		const TSharedPtr<FGenericWindow> ViewportNativeWindow = ViewportWindow.IsValid()
			? ViewportWindow->GetNativeWindow() : nullptr;
		DWORD WindowProcessId = 0;
		if (NativeWindow == nullptr || !::IsWindow(NativeWindow) ||
			!ViewportNativeWindow.IsValid() ||
			ViewportNativeWindow->GetOSWindowHandle() != NativeWindow ||
			CursorWindowViewportGeneration != ViewportGeneration ||
			::GetWindowThreadProcessId(NativeWindow, &WindowProcessId) == 0 ||
			WindowProcessId != ::GetCurrentProcessId())
		{
			// The cached HWND no longer proves identity. Never write a class cursor to a
			// recycled/foreign window; retain the dirty state and owned HCURSORs.
			return;
		}
		SetClassLongPtr(NativeWindow, GCLP_HCURSOR,
			reinterpret_cast<LONG_PTR>(SavedWindowClassCursor));
		if (reinterpret_cast<void*>(GetClassLongPtr(NativeWindow, GCLP_HCURSOR)) !=
			SavedWindowClassCursor)
		{
			return;
		}
	}
#endif
	bWindowsClassOverridden = false;
	CursorWindowHandle = nullptr;
	CursorWindowViewportGeneration = 0u;
	SavedWindowClassCursor = nullptr;
}
