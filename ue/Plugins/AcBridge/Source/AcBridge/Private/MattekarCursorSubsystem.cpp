#include "MattekarCursorSubsystem.h"
#include "MattekarCursorInternal.h"

#include "AcBridgeLog.h"
#include "AcCursorCertJournal.h"
#include "ac_bridge_protocol.h"       // AC_CURSOR_CERT_WIN32_KIND_* / OWNERSHIP flags
#include "ac_cursor_fingerprint.h"    // AcCursorPathDigest_Hash (C1b-3 hit-path digest)
#include "MattekarGameViewportClient.h"
#include "AcExternalContainerWidget.h"
#include "AcInventoryItemWidget.h"
#include "AcItemShortcut.h"
#include "AcStagedItemDragOperation.h"
#include "AcWorldObjectDragOperation.h"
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

namespace
{
#if PLATFORM_WINDOWS
	bool IsOwnedMattekarDrag()
	{
		if (!FSlateApplication::IsInitialized()) return false;
		const TSharedPtr<FDragDropOperation> DragDrop =
			FSlateApplication::Get().GetDragDroppingContent();
		if (!DragDrop.IsValid() || !DragDrop->IsOfType<FUMGDragDropOp>()) return false;
		const TSharedPtr<FUMGDragDropOp> UMGDrag =
			StaticCastSharedPtr<FUMGDragDropOp>(DragDrop);
		UDragDropOperation* Operation = UMGDrag->GetOperation();
		return Cast<UAcInventoryDragOperation>(Operation) != nullptr ||
			Cast<UAcExternalInventoryDragOperation>(Operation) != nullptr ||
			Cast<UAcItemShortcutDragOperation>(Operation) != nullptr ||
			Cast<UAcStagedItemDragOperation>(Operation) != nullptr ||
			Cast<UAcWorldObjectDragOperation>(Operation) != nullptr;
	}

	bool IsExactViewportPointer(HWND ViewportHwnd)
	{
		return MattekarCursorPrivate::IsViewportPointerClaim(ViewportHwnd, true);
	}
#endif

	TAutoConsoleVariable<int32> CVarCursorPresenter(
		TEXT("ac.Cursor.P0Presenter"), 1,
		TEXT("Enable Mattekar's ADR 0023 game-viewport cursor presenter."),
		ECVF_Default);

	TAutoConsoleVariable<int32> CVarCursorStress(
		TEXT("ac.Cursor.P0Stress"), 0,
		TEXT("Run one bounded ADR 0023 cursor-cache stress pass."),
		ECVF_Default);

	// ADR 0024 C1d-A: an on-demand, read-only dump of the cursor subsystem's DescribeState,
	// tagged with a caller nonce so the enabled-vs-disabled A/B controller reads a FRESH state
	// line out of the editor log and correlates it to the query it just issued. Purely
	// diagnostic -- it reads only the already-public DescribeState and changes no cursor
	// decision, so it is a faithful "existing read-only DescribeState diagnostic query"
	// (ADR sec.6) usable with the journal disabled as well as enabled.
	FAutoConsoleCommandWithWorldAndArgs GCursorDumpStateCmd(
		TEXT("ac.Cursor.DumpState"),
		TEXT("ac.Cursor.DumpState <nonce> -- log AC_CURSOR_CERT_DUMP nonce=<nonce> <DescribeState>."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda(
			[](const TArray<FString>& Args, UWorld* World)
			{
				const FString Nonce = Args.Num() > 0 ? Args[0] : TEXT("0");
				// Editor console callers do not reliably supply the PIE world. Resolve it
				// explicitly because this diagnostic is a load-bearing live-cert gate.
				if (GEngine)
				{
					for (const FWorldContext& Context : GEngine->GetWorldContexts())
					{
						if (Context.WorldType == EWorldType::PIE && Context.World())
						{
							World = Context.World();
							break;
						}
					}
				}
				const UGameInstance* GI = World ? World->GetGameInstance() : nullptr;
				const UMattekarCursorSubsystem* Sub =
					GI ? GI->GetSubsystem<UMattekarCursorSubsystem>() : nullptr;
				if (Sub)
				{
					UE_LOG(LogAcCursor, Display, TEXT("AC_CURSOR_CERT_DUMP nonce=%s %s"),
						*Nonce, *Sub->DescribeState());
				}
				else
				{
					UE_LOG(LogAcCursor, Warning,
						TEXT("AC_CURSOR_CERT_DUMP nonce=%s error=no-cursor-subsystem"), *Nonce);
				}
			}));

	bool IsPresenterEnabled()
	{
		return CVarCursorPresenter.GetValueOnGameThread() != 0;
	}

	int32 QuantizeScale(int32 Scale)
	{
		const int32 Buckets[] = {100, 125, 150, 200};
		int32 Best = Buckets[0];
		for (int32 Bucket : Buckets)
		{
			if (FMath::Abs(Bucket - Scale) < FMath::Abs(Best - Scale)) Best = Bucket;
		}
		return Best;
	}

}

namespace MattekarCursorPrivate
{
#if PLATFORM_WINDOWS
	bool IsViewportPointerClaim(HWND ViewportHwnd, bool bRequireExactHwnd)
	{
		if (ViewportHwnd == nullptr || !::IsWindow(ViewportHwnd) ||
			::GetForegroundWindow() != ViewportHwnd)
		{
			return false;
		}
		POINT Point = {};
		if (!::GetCursorPos(&Point)) return false;
		const HWND PointerHwnd = ::WindowFromPoint(Point);
		if (PointerHwnd == nullptr ||
			::GetAncestor(PointerHwnd, GA_ROOT) != ViewportHwnd ||
			(bRequireExactHwnd && PointerHwnd != ViewportHwnd))
		{
			return false;
		}
		DWORD PointerProcessId = 0;
		if (::GetWindowThreadProcessId(PointerHwnd, &PointerProcessId) == 0 ||
			PointerProcessId != ::GetCurrentProcessId())
		{
			return false;
		}
		RECT ClientRect = {};
		POINT TopLeft = {};
		POINT BottomRight = {};
		if (!::GetClientRect(ViewportHwnd, &ClientRect)) return false;
		TopLeft.x = ClientRect.left;
		TopLeft.y = ClientRect.top;
		BottomRight.x = ClientRect.right;
		BottomRight.y = ClientRect.bottom;
		if (!::ClientToScreen(ViewportHwnd, &TopLeft) ||
			!::ClientToScreen(ViewportHwnd, &BottomRight))
		{
			return false;
		}
		return Point.x >= TopLeft.x && Point.x < BottomRight.x &&
			Point.y >= TopLeft.y && Point.y < BottomRight.y;
	}

	bool IsOwnedViewportPointer(HWND ViewportHwnd)
	{
		return IsViewportPointerClaim(ViewportHwnd, false);
	}
#endif
}

void UMattekarCursorSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	// Classic cursor art has one source in every runtime surface: the accepted Local corpus.
	if (!LoadRuntimeCatalog())
	{
		UE_LOG(LogAcCursor, Warning,
			TEXT("Classic cursor corpus unavailable; retaining the platform cursor fallback"));
	}
	RegisterSlatePostTick();
	RegisterWindowsMessageHandler();
	// ADR 0024: join the certification journal if this editor/game process was
	// launched with the run token. A no-op otherwise, and it never influences a
	// presentation decision -- it only records the ones made below.
	AcCursorCertUe_Init();
}

void UMattekarCursorSubsystem::Deinitialize()
{
	if (SlatePostTickHandle.IsValid() && FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().OnPostTick().Remove(SlatePostTickHandle);
	}
	SlatePostTickHandle.Reset();
	if (ApplicationActivationHandle.IsValid() && FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().OnApplicationActivationStateChanged().Remove(
			ApplicationActivationHandle);
	}
	ApplicationActivationHandle.Reset();
	UnregisterWindowsMessageHandler();
	bPointerInside = false;
	bApplicationActive = false;
	StopQueryAndClearHandle();
	RestoreSoftwareCursorSetting();
	RestoreControllerVisibility();
	AttachedViewport.Reset();
	// Publish the terminal clean state while the journal is still mapped. The writer
	// detaches immediately below, so a teardown row cannot rely on a later Slate tick.
	ObserveOwnership();
	ObserveWin32Cursor(nullptr);
	AcCursorCertUe_Tick();
	DestroyHandles();
	RoleLeases.Reset();
	VisibilityLeases.Reset();
	CatalogVariants.Reset();
	RuntimeCursorArchive.Reset();
	bRuntimeCursorsReady = false;
	bRuntimeCursorProvenanceLocalSet = false;
	AcCursorCertUe_Shutdown();
	Super::Deinitialize();
}

void UMattekarCursorSubsystem::ReloadLocalArt()
{
	StopQueryAndClearHandle();
	DestroyHandles();
	CatalogVariants.Reset();
	RuntimeCursorArchive.Reset();
	bRuntimeCursorsReady = false;
	bRuntimeCursorProvenanceLocalSet = false;
	LoadRuntimeCatalog();
}

void UMattekarCursorSubsystem::UpdateClientCommit(const FAcCursorCommit& Commit)
{
	if (Commit.BridgeEpoch == 0u || (Commit.Flags & AC_CURSOR_FLAG_VALID) == 0u) return;
	if (bHaveClientCommit && Commit.BridgeEpoch == AcceptedBridgeEpoch &&
		static_cast<int32>(Commit.CommitSequence - ClientCommit.CommitSequence) < 0) return;
	constexpr uint32 PresentationFlags = AC_CURSOR_FLAG_VISIBLE |
		AC_CURSOR_FLAG_BUSY | AC_CURSOR_FLAG_VALID;
	const bool bPresentationChanged = !bHaveClientCommit ||
		Commit.BridgeEpoch != AcceptedBridgeEpoch ||
		Commit.SourceDid != ClientCommit.SourceDid ||
		Commit.HotspotX != ClientCommit.HotspotX ||
		Commit.HotspotY != ClientCommit.HotspotY ||
		Commit.Role != ClientCommit.Role ||
		Commit.Mode != ClientCommit.Mode ||
		(Commit.Flags & PresentationFlags) !=
			(ClientCommit.Flags & PresentationFlags) ||
		Commit.Classification != ClientCommit.Classification;
	ClientCommit = Commit;
	AcceptedBridgeEpoch = Commit.BridgeEpoch;
	bHaveClientCommit = true;
	if (bPresentationChanged) InstallResolvedHandle();
}

void UMattekarCursorSubsystem::ClearClientCommit(uint32 BridgeEpoch)
{
	if (BridgeEpoch != 0u && BridgeEpoch != AcceptedBridgeEpoch) return;
	bHaveClientCommit = false;
	AcceptedBridgeEpoch = 0u;
	ClientCommit = FAcCursorCommit();
	InstallResolvedHandle();
}

void UMattekarCursorSubsystem::SetOriginalViewActive(bool bActive, bool bSettled, const TOptional<uint32>& NativeMode)
{
	// Cert-only settled signal (C1c-3): tracks the fully-Original mode, NOT the
	// WaitingForFreshFrame transition. Settling can happen after the ordinary game
	// viewport presenter stops ticking beneath the exclusive overlay, so its edge
	// must also reconcile/reinstall the native-scale resource here.
	const bool bActiveChanged = bOriginalViewActive != bActive;
	const bool bSettledChanged = bOriginalViewSettled != bSettled;
	const TOptional<uint32> NextMode = bActive ? NativeMode : TOptional<uint32>();
	const bool bNativeModeChanged = NativeOriginalMode != NextMode;
	bOriginalViewSettled = bSettled;
	bOriginalViewActive = bActive;
	NativeOriginalMode = NextMode;
	if (!bActiveChanged && !bSettledChanged && !bNativeModeChanged) return;
	if (bSettled && !bPointerInside)
	{
		if (UMattekarGameViewportClient* Viewport = AttachedViewport.Get())
		{
			ReconcilePointerInsideFromSlate(*Viewport);
		}
	}
	InstallResolvedHandle();
}

void UMattekarCursorSubsystem::SetNativeOriginalExaminePending(bool bPending)
{
	if (bNativeOriginalExaminePending != bPending)
	{
		bNativeOriginalExaminePending = bPending;
		if (NativeOriginalMode.IsSet())
		{
			InstallResolvedHandle();
		}
	}
}

void UMattekarCursorSubsystem::SetAccessibilityScalePercent(int32 ScalePercent)
{
	const int32 Quantized = QuantizeScale(ScalePercent);
	if (AccessibilityScalePercent == Quantized) return;
	AccessibilityScalePercent = Quantized;
	InstallResolvedHandle();
}

void UMattekarCursorSubsystem::SetRoleLease(FName Owner, uint32 Role,
	int32 Priority, bool bShell)
{
	SetRoleLease(Owner, Role, Priority,
		bShell ? EMattekarCursorLeaseScope::Shell : EMattekarCursorLeaseScope::Remastered);
}

void UMattekarCursorSubsystem::SetRoleLease(FName Owner, uint32 Role,
	int32 Priority, EMattekarCursorLeaseScope Scope)
{
	if (Owner.IsNone()) return;
	FRoleLease& Lease = RoleLeases.FindOrAdd(Owner);
	Lease.Role = Role;
	Lease.Priority = Priority;
	Lease.Scope = Scope;
	InstallResolvedHandle();
}

void UMattekarCursorSubsystem::ClearRoleLease(FName Owner)
{
	if (RoleLeases.Remove(Owner) > 0) InstallResolvedHandle();
}

bool UMattekarCursorSubsystem::IsLeaseEligible(EMattekarCursorLeaseScope Scope) const
{
	if (Scope == EMattekarCursorLeaseScope::Shell)
	{
		return true;
	}
	if (bOriginalViewActive)
	{
		return NativeOriginalMode.IsSet() && Scope != EMattekarCursorLeaseScope::Remastered;
	}
	return Scope != EMattekarCursorLeaseScope::NativeOriginal;
}

FName UMattekarCursorSubsystem::FindWinningRoleLeaseOwner() const
{
	// The highest priority wins; a tie goes to the lowest owner name, so the winner never
	// depends on map order.
	int32 WinningPriority = 0;
	FName WinningOwner;
	for (const TPair<FName, FRoleLease>& Pair : RoleLeases)
	{
		if (!IsLeaseEligible(Pair.Value.Scope))
		{
			continue;
		}
		if (Pair.Value.Priority > WinningPriority ||
			(Pair.Value.Priority == WinningPriority &&
			 (WinningOwner.IsNone() ||
			  Pair.Key.ToString().Compare(WinningOwner.ToString()) < 0)))
		{
			WinningPriority = Pair.Value.Priority;
			WinningOwner = Pair.Key;
		}
	}
	return WinningOwner;
}

void UMattekarCursorSubsystem::SetVisibilityLease(FName Owner, bool bVisible,
	int32 Priority, bool bShell)
{
	SetVisibilityLease(Owner, bVisible, Priority,
		bShell ? EMattekarCursorLeaseScope::Shell : EMattekarCursorLeaseScope::Remastered);
}

void UMattekarCursorSubsystem::SetVisibilityLease(FName Owner, bool bVisible,
	int32 Priority, EMattekarCursorLeaseScope Scope)
{
	if (Owner.IsNone()) return;
	FVisibilityLease& Lease = VisibilityLeases.FindOrAdd(Owner);
	Lease.bVisible = bVisible;
	Lease.Priority = Priority;
	Lease.Scope = Scope;
	InstallResolvedHandle();
}

void UMattekarCursorSubsystem::ClearVisibilityLease(FName Owner)
{
	if (VisibilityLeases.Remove(Owner) > 0) InstallResolvedHandle();
}

void UMattekarCursorSubsystem::AttachViewport(UMattekarGameViewportClient& Viewport)
{
	RegisterSlatePostTick();
	RegisterWindowsMessageHandler();
	if (AttachedViewport.Get() == &Viewport) return;
	if (AttachedViewport.IsValid())
	{
		StopQueryAndClearHandle();
		RestoreSoftwareCursorSetting();
		RestoreControllerVisibility();
	}
	AttachedViewport = &Viewport;
	// A real viewport lifetime change (past the same-viewport early-return above), so
	// the ADR 0024 C1b-3 OWNERSHIP viewport_generation moves only on a genuine respawn,
	// not on every pointer-enter (which also calls AttachViewport).
	++ViewportGeneration;
	bPointerInside = false;
	bApplicationActive = false;
}

void UMattekarCursorSubsystem::DetachViewport(UMattekarGameViewportClient& Viewport)
{
	if (!IsAttached(Viewport)) return;
	bPointerInside = false;
	bApplicationActive = false;
	StopQueryAndClearHandle();
	RestoreSoftwareCursorSetting();
	RestoreControllerVisibility();
	AttachedViewport.Reset();
	ObserveOwnership();
	ObserveWin32Cursor(nullptr);
	AcCursorCertUe_Tick();
	LogStatus(TEXT("detach"));
}

void UMattekarCursorSubsystem::NotifyPointerEnter(UMattekarGameViewportClient& Viewport)
{
	AttachViewport(Viewport);
	bPointerInside = true;
	bApplicationActive = FSlateApplication::IsInitialized() &&
		FSlateApplication::Get().IsActive();
	InstallResolvedHandle();
	LogStatus(TEXT("enter"));
}

void UMattekarCursorSubsystem::NotifyPointerLeave(UMattekarGameViewportClient& Viewport)
{
	if (!IsAttached(Viewport)) return;
#if PLATFORM_WINDOWS
	const TSharedPtr<SWindow> ViewportWindow = Viewport.GetWindow();
	const TSharedPtr<FGenericWindow> NativeWindow = ViewportWindow.IsValid()
		? ViewportWindow->GetNativeWindow() : nullptr;
	const HWND ViewportHwnd = NativeWindow.IsValid()
		? static_cast<HWND>(NativeWindow->GetOSWindowHandle()) : nullptr;
	if (IsOwnedMattekarDrag() &&
		MattekarCursorPrivate::IsOwnedViewportPointer(ViewportHwnd))
	{
		// Slate can emit MouseLeave while a serialized drag crosses its native child
		// or drag overlay. The OS pointer still belongs to the viewport and the explicit
		// drag operation owns the cursor, so clearing here would create a one-frame arrow.
		LogStatus(TEXT("leave_deferred_owned_drag"));
		return;
	}
#endif
	bPointerInside = false;
	StopQueryAndClearHandle();
	RestoreSoftwareCursorSetting();
	RestoreControllerVisibility();
	ObserveOwnership();
	ObserveWin32Cursor(nullptr);
	LogStatus(TEXT("leave"));
}

void UMattekarCursorSubsystem::NotifyFocusReceived(UMattekarGameViewportClient& Viewport)
{
	AttachViewport(Viewport);
	bApplicationActive = FSlateApplication::IsInitialized() &&
		FSlateApplication::Get().IsActive();
	if (bApplicationActive) InstallResolvedHandle();
	LogStatus(TEXT("focus_received"));
}

void UMattekarCursorSubsystem::NotifyFocusLost(UMattekarGameViewportClient& Viewport)
{
	if (!IsAttached(Viewport)) return;
	// Keyboard focus routinely moves from SViewport to Mattekar's own UMG layers
	// (Original View, settings, chat). Cursor ownership follows application activation,
	// not which child widget currently owns keyboard focus.
	bApplicationActive = FSlateApplication::IsInitialized() &&
		FSlateApplication::Get().IsActive();
	if (bApplicationActive)
	{
		InstallResolvedHandle();
		LogStatus(TEXT("viewport_focus_lost_app_active"));
	}
	else
	{
		StopQueryAndClearHandle();
		RestoreSoftwareCursorSetting();
		RestoreControllerVisibility();
		ObserveOwnership();
		ObserveWin32Cursor(nullptr);
		LogStatus(TEXT("focus_lost"));
	}
}

void UMattekarCursorSubsystem::TickPresenter(UMattekarGameViewportClient& Viewport)
{
	AttachViewport(Viewport);
	ReconcilePointerInsideFromSlate(Viewport);
	const bool bSlateApplicationActive = FSlateApplication::IsInitialized() &&
		FSlateApplication::Get().IsActive();
	if (bApplicationActive != bSlateApplicationActive)
	{
		HandleApplicationActivationChanged(bSlateApplicationActive);
	}
	if (bPointerInside && bApplicationActive) InstallResolvedHandle();
	else if (bCustomInstalled || bStandardShapesOverridden ||
		bWindowsClassOverridden || bSoftwareSettingCaptured ||
		bControllerVisibilityCaptured)
	{
		StopQueryAndClearHandle();
		RestoreSoftwareCursorSetting();
		RestoreControllerVisibility();
	}
	const int32 Stress = CVarCursorStress.GetValueOnGameThread();
	if (Stress > 0)
	{
		CVarCursorStress->Set(0, ECVF_SetByConsole);
		RunCacheStress(FMath::Clamp(Stress, 1, 100000));
	}
}

void UMattekarCursorSubsystem::ReconcilePointerInsideFromSlate(
	UMattekarGameViewportClient& Viewport)
{
	if (bPointerInside || !FSlateApplication::IsInitialized()) return;
	const TSharedPtr<SWindow> ViewportWindow = Viewport.GetWindow();
	const TSharedPtr<SWidget> ViewportWidget = Viewport.GetGameViewportWidget();
	if (!ViewportWindow.IsValid() || !ViewportWidget.IsValid()) return;
	const TSharedPtr<FGenericWindow> NativeViewportWindow = ViewportWindow->GetNativeWindow();
	if (!NativeViewportWindow.IsValid()) return;
	const HWND ViewportHwnd = static_cast<HWND>(NativeViewportWindow->GetOSWindowHandle());
	const bool bOwnedDrag = IsOwnedMattekarDrag();
	// Settled Original View is an explicit product-owned exclusive overlay, like a
	// serialized drag overlay: WindowFromPoint may name its native render child.
	// Its Slate path must still contain the exact viewport anchor; same-process modal
	// or child windows are not proof that Mattekar owns cursor arbitration.
	// WaitingForFreshFrame is not accepted -- reconciliation starts only after the
	// same settled signal the ownership proof uses.
	const bool bOwnedOverlay = bOwnedDrag || bOriginalViewSettled;
	if (bOwnedOverlay ? !MattekarCursorPrivate::IsOwnedViewportPointer(ViewportHwnd)
		: !IsExactViewportPointer(ViewportHwnd)) return;

	// Modal/teleport transitions can deliver MouseLeave without a later MouseEnter
	// when the physical pointer never moved. The native pointer may be the normal PIE
	// render child, so require root/process/client ownership and then the exact Slate
	// viewport anchor. A deeper cursor arbiter remains a foreign claimant unless the
	// active operation is one of Mattekar's serialized drag families.
	const TArray<TSharedRef<SWindow>> Windows = { ViewportWindow.ToSharedRef() };
	const FWidgetPath HitPath = FSlateApplication::Get().LocateWindowUnderMouse(
		FSlateApplication::Get().GetCursorPos(), Windows,
		/*bIgnoreEnabledStatus*/ false, /*UserIndex*/ 0);
	int32 AnchorIndex = INDEX_NONE;
	int32 ArbiterIndex = INDEX_NONE;
	const FVector2D CursorPosition = FSlateApplication::Get().GetCursorPos();
	const FPointerEvent CursorEvent(
		/*PointerIndex*/ 0, CursorPosition, /*LastPosition*/ CursorPosition,
		FSlateApplication::Get().GetPressedMouseButtons(),
		/*EffectingButton*/ EKeys::Invalid, /*WheelDelta*/ 0.0f,
		FSlateApplication::Get().GetModifierKeys());
	for (int32 Index = 0; Index < HitPath.Widgets.Num(); ++Index)
	{
		const FArrangedWidget& Arranged = HitPath.Widgets[Index];
		if (&Arranged.Widget.Get() == ViewportWidget.Get())
		{
			AnchorIndex = Index;
		}
		if (Arranged.Widget->OnCursorQuery(
			Arranged.Geometry, CursorEvent).IsEventHandled())
		{
			ArbiterIndex = Index;
		}
	}
	if (!bOwnedDrag && AnchorIndex == INDEX_NONE) return;
	if (!bOwnedDrag && ArbiterIndex > AnchorIndex) return;
	bPointerInside = true;
	LogStatus(TEXT("slate_reconcile_enter"));
}

EMouseCursor::Type UMattekarCursorSubsystem::QueryViewportCursor(
	UMattekarGameViewportClient& Viewport)
{
	if (IsAttached(Viewport) && IsPresenterEnabled() && bPointerInside &&
		bApplicationActive && bCustomInstalled && ActiveHandle != nullptr)
	{
		++CustomQueryCount;
		return EMouseCursor::Custom;
	}
	return EMouseCursor::Default;
}

bool UMattekarCursorSubsystem::ResolveResourceKey(
	FMattekarCursorResourceKey& OutKey, bool& bOutVisible) const
{
	const bool bUseClientCommit = bHaveClientCommit && !NativeOriginalMode.IsSet();
	bOutVisible = true;
	if (bUseClientCommit)
	{
		bOutVisible = (ClientCommit.Flags & AC_CURSOR_FLAG_VISIBLE) != 0u &&
			ClientCommit.Role != AC_CURSOR_ROLE_HIDDEN;
	}
	int32 WinningVisibilityPriority = 0;
	FName WinningVisibilityOwner;
	for (const TPair<FName, FVisibilityLease>& Pair : VisibilityLeases)
	{
		if (!IsLeaseEligible(Pair.Value.Scope))
		{
			continue;
		}
		if (Pair.Value.Priority > WinningVisibilityPriority ||
			(Pair.Value.Priority == WinningVisibilityPriority &&
			 (WinningVisibilityOwner.IsNone() ||
			  Pair.Key.ToString().Compare(WinningVisibilityOwner.ToString()) < 0)))
		{
			WinningVisibilityPriority = Pair.Value.Priority;
			WinningVisibilityOwner = Pair.Key;
			bOutVisible = Pair.Value.bVisible;
		}
	}
	if (!bOutVisible) return false;

	OutKey.SourceDid = bUseClientCommit ? ClientCommit.SourceDid : 0x06004D68u;
	OutKey.Role = bUseClientCommit ? ClientCommit.Role : AC_CURSOR_ROLE_ARROW;
	OutKey.Mode = bUseClientCommit ? ClientCommit.Mode : NativeOriginalMode.Get(AC_CURSOR_MODE_DEFAULT);
	const FName WinningRoleOwner = FindWinningRoleLeaseOwner();
	const FRoleLease* WinningRole = RoleLeases.Find(WinningRoleOwner);
	const bool bWinningShell = WinningRole && WinningRole->Scope == EMattekarCursorLeaseScope::Shell;
	if (WinningRole)
	{
		OutKey.Role = WinningRole->Role;
		OutKey.SourceDid = 0u;
	}
	if (bWinningShell)
	{
		OutKey.Mode = AC_CURSOR_MODE_DEFAULT;
	}
	else if (NativeOriginalMode.IsSet() && bNativeOriginalExaminePending)
	{
		OutKey.Mode = AC_CURSOR_MODE_BUSY;
		OutKey.Role = AC_CURSOR_ROLE_ARROW;
		OutKey.SourceDid = 0x06004D74u;
	}
	else if (bUseClientCommit && (ClientCommit.Flags & AC_CURSOR_FLAG_BUSY) != 0u)
	{
		// Busy has highest precedence, even under an active role lease.
		OutKey.Mode = AC_CURSOR_MODE_BUSY;
		if (bOriginalViewActive)
		{
			// Original View mirrors the client's applied cursor (ADR 0023 sec.1
			// provenance): keep the retained DID/role and let the CatalogDidMode
			// retry resolve its own family artwork.
			OutKey.SourceDid = ClientCommit.SourceDid;
			OutKey.Role = ClientCommit.Role;
		}
		else
		{
			// Remastered shows the authoritative hourglass. A client-authored busy
			// transition (ADR 0023 sec.6) retains the pre-busy DID rather than
			// applying the hourglass, so derive the canonical busy DID/role as a
			// valid catalog PAIR: only ACTION maps to the busy-action variant, every
			// other retained role normalizes to the busy-arrow.
			OutKey.Role = ClientCommit.Role == AC_CURSOR_ROLE_ACTION
				? AC_CURSOR_ROLE_ACTION : AC_CURSOR_ROLE_ARROW;
			OutKey.SourceDid = OutKey.Role == AC_CURSOR_ROLE_ACTION
				? 0x06004D75u : 0x06004D74u;
		}
	}
	if ((!bOriginalViewActive || NativeOriginalMode.IsSet()) && WinningRoleOwner.IsNone())
	{
		// Original View can leave the hidden client over retail UI chrome when control
		// returns to Mattekar. Its last action/text/resize commit is then stale because
		// Remastered no longer drives that UI. Preserve the authoritative combat mode,
		// but let Mattekar's own semantic leases own every interactive cursor role.
		OutKey.Role = AC_CURSOR_ROLE_ARROW;
		switch (OutKey.Mode)
		{
		case AC_CURSOR_MODE_COMBAT: OutKey.SourceDid = 0x06004D6Au; break;
		case AC_CURSOR_MODE_SPELL: OutKey.SourceDid = 0x06004D6Cu; break;
		case AC_CURSOR_MODE_BUSY: OutKey.SourceDid = 0x06004D74u; break;
		default:
			OutKey.SourceDid = 0x06004D68u;
			OutKey.Mode = AC_CURSOR_MODE_DEFAULT;
			break;
		}
	}
	OutKey.Dpi = ResolveDpiBucket();
	OutKey.ScalePercent = static_cast<uint16>(
		bOriginalViewActive && !bWinningShell ? 100 : AccessibilityScalePercent);
	if (bUseClientCommit && WinningRoleOwner.IsNone() &&
		ClientCommit.Classification == AC_CURSOR_CLASS_UNKNOWN)
	{
		OutKey.SourceDid = 0u;
		OutKey.Role = AC_CURSOR_ROLE_ARROW;
		OutKey.Mode = AC_CURSOR_MODE_DEFAULT;
	}
	return true;
}

#if WITH_DEV_AUTOMATION_TESTS
void UMattekarCursorSubsystem::ResolveRuntimeCursorForProof(
	const FMattekarCursorResourceKey& Key, bool& bOutRuntime, bool& bOutPixelsValid,
	bool& bOutHandle)
{
	bOutRuntime = false;
	bOutPixelsValid = false;
	bOutHandle = false;
	const FCatalogVariant* Variant = FindCatalogVariant(Key);
	if (Variant == nullptr) return;
	// Build the pixels exactly as GetOrCreateHandle would and report their source. A runtime variant
	// (Record set + archive mounted) resolves from the ACTX corpus; a cooked variant from LoadObject.
	const bool bRuntimeVariant = Variant->Record != INDEX_NONE && RuntimeCursorArchive.IsValid();
	TArray<FColor> Pixels;
	FVector2D Hotspot;
	if (LoadCatalogPixels(*Variant, Pixels, Hotspot))
	{
		bOutRuntime = bRuntimeVariant;
		bOutPixelsValid = Variant->Width > 0 && Variant->Height > 0 &&
			Pixels.Num() == Variant->Width * Variant->Height;
	}
	// Drive the real hardware-cursor path too. The handle may be null in a non-interactive/headless
	// session (ADR 0024 records RDP as diagnostic), so it is reported but does not gate the proof.
	bOutHandle = GetOrCreateHandle(Key) != nullptr;
}
#endif

void UMattekarCursorSubsystem::JournalResolution(
	const FMattekarCursorResourceKey& Key, void* Handle, bool bVisible,
	uint32 CursorType) const
{
	if (!AcCursorCertUe_Enabled()) return;
	FAcCursorCertResolution Resolution;
	Resolution.SourceDid = Key.SourceDid;
	Resolution.Role = Key.Role;
	Resolution.Mode = Key.Mode;
	Resolution.Dpi = Key.Dpi;
	Resolution.ScalePercent = Key.ScalePercent;
	if (const FCatalogVariant* Variant = FindCatalogVariant(Key))
	{
		Resolution.Classification = Variant->Classification;
		Resolution.HotspotX = static_cast<int32>(Variant->HotspotPixels.X);
		Resolution.HotspotY = static_cast<int32>(Variant->HotspotPixels.Y);
	}
	Resolution.CursorType = CursorType;
	Resolution.HandleId = reinterpret_cast<uint64>(Handle);
	Resolution.bVisible = bVisible;
	// The commit this resolution answers, so the trace proves UE re-resolved AFTER
	// the v59 publication rather than merely agreeing with it.
	Resolution.ClientBridgeEpoch = bHaveClientCommit ? AcceptedBridgeEpoch : 0u;
	Resolution.ClientCommitSeq = bHaveClientCommit ? ClientCommit.CommitSequence : 0u;
	AcCursorCertUe_EmitResolution(Resolution);
}

void UMattekarCursorSubsystem::InstallResolvedHandle()
{
	ApplyResolvedVisibility();
	if (!IsPresenterEnabled() || !bPointerInside || !bApplicationActive ||
		!AttachedViewport.IsValid())
	{
		// Not a resolution: there is no decision to record. An interval that sees no
		// UE evidence at all is exactly this state, and the runner reports it as an
		// unmet fixture (PIE down, editor not foreground, pointer outside the
		// viewport) rather than as a cursor that resolved wrongly.
		return;
	}
	bool bVisible = true;
	FMattekarCursorResourceKey Key;
	if (!ResolveResourceKey(Key, bVisible) || !bVisible)
	{
		// A resolution to HIDDEN is still a resolution, and the mouse-look and
		// visibility-lease rows are about exactly this outcome.
		JournalResolution(Key, nullptr, false,
			static_cast<uint32>(EMouseCursor::None));
		// C1b-3: a resolver-verified WIN32 NONE frame keyed on THIS hidden decision
		// (not on ::GetCursor()). The journal marks it EVENT_WIN32_RESOLVER_HIDDEN.
		ObserveWin32Cursor(CursorWindowHandle, /*bResolverHidden*/ true);
		StopQueryAndClearHandle();
		RestoreSoftwareCursorSetting();
		return;
	}
	void* Handle = GetOrCreateHandle(Key);
	if (Handle == nullptr && Key.ScalePercent != 100)
	{
		Key.ScalePercent = 100;
		Handle = GetOrCreateHandle(Key);
	}
	if (Handle == nullptr) return;
	JournalResolution(Key, Handle, true,
		static_cast<uint32>(EMouseCursor::Custom));
	CaptureSoftwareCursorSetting();
	const TSharedPtr<ICursor> Cursor = FSlateApplication::Get().GetPlatformCursor();
	if (!Cursor.IsValid()) return;
	if (bCustomInstalled && ActiveHandle == Handle && ActiveKey == Key)
	{
		// WM_SETCURSOR and Slate widgets may change the current platform type without
		// invalidating our Custom shape. Reassert ownership even when the handle is
		// unchanged; otherwise click/menu/resize transitions stick until focus cycles.
		if (Cursor->GetType() != EMouseCursor::Custom)
		{
			Cursor->SetType(EMouseCursor::Custom);
		}
		return;
	}
	for (int32 TypeIndex = 0;
		TypeIndex < static_cast<int32>(EMouseCursor::TotalCursorCount); ++TypeIndex)
	{
		const EMouseCursor::Type Type = static_cast<EMouseCursor::Type>(TypeIndex);
		if (Type != EMouseCursor::None) Cursor->SetTypeShape(Type, Handle);
	}
	bStandardShapesOverridden = true;
	Cursor->SetType(EMouseCursor::Custom);
	ActiveKey = Key;
	ActiveHandle = Handle;
	bCustomInstalled = true;
#if PLATFORM_WINDOWS
	if (CursorWindowHandle != nullptr)
	{
		HandleWindowsSetCursor(CursorWindowHandle, HTCLIENT);
	}
#endif
	++ShapeInstallCount;
}

void UMattekarCursorSubsystem::StopQueryAndClearHandle()
{
	if (!bCustomInstalled && !bStandardShapesOverridden &&
		!bWindowsClassOverridden) return;
	bCustomInstalled = false;
	RestoreWindowsClassCursor();
	ActiveHandle = nullptr;
	if (FSlateApplication::IsInitialized())
	{
		const TSharedPtr<ICursor> Cursor = FSlateApplication::Get().GetPlatformCursor();
		if (Cursor.IsValid())
		{
			if (Cursor->GetType() == EMouseCursor::Custom)
			{
				Cursor->SetType(EMouseCursor::Default);
			}
			for (int32 TypeIndex = 0;
				TypeIndex < static_cast<int32>(EMouseCursor::TotalCursorCount); ++TypeIndex)
			{
				const EMouseCursor::Type Type =
					static_cast<EMouseCursor::Type>(TypeIndex);
				if (Type != EMouseCursor::None) Cursor->SetTypeShape(Type, nullptr);
			}
			bStandardShapesOverridden = false;
		}
	}
	++ClearCount;
}

void UMattekarCursorSubsystem::CaptureSoftwareCursorSetting()
{
	UMattekarGameViewportClient* Viewport = AttachedViewport.Get();
	if (Viewport != nullptr && !bSoftwareSettingCaptured)
	{
		bSavedSoftwareCursorSetting = Viewport->GetIsUsingSoftwareCursorWidgets();
		bSoftwareSettingCaptured = true;
		Viewport->SetUseSoftwareCursorWidgets(false);
	}
}

void UMattekarCursorSubsystem::RestoreSoftwareCursorSetting()
{
	UMattekarGameViewportClient* Viewport = AttachedViewport.Get();
	if (Viewport != nullptr && bSoftwareSettingCaptured)
	{
		Viewport->SetUseSoftwareCursorWidgets(bSavedSoftwareCursorSetting);
	}
	bSoftwareSettingCaptured = false;
}

void UMattekarCursorSubsystem::ApplyResolvedVisibility()
{
	UMattekarGameViewportClient* Viewport = AttachedViewport.Get();
	APlayerController* Controller = Viewport != nullptr && Viewport->GetWorld() != nullptr
		? Viewport->GetWorld()->GetFirstPlayerController() : nullptr;
	if (VisibilityController.Get() != Controller)
	{
		RestoreControllerVisibility();
		if (Controller != nullptr)
		{
			VisibilityController = Controller;
			bSavedShowMouseCursor = Controller->ShouldShowMouseCursor();
			bControllerVisibilityCaptured = true;
		}
	}
	if (Controller == nullptr) return;
	FMattekarCursorResourceKey Key;
	bool bVisible = true;
	ResolveResourceKey(Key, bVisible);
	Controller->SetShowMouseCursor(bVisible);
}

void UMattekarCursorSubsystem::RestoreControllerVisibility()
{
	if (bControllerVisibilityCaptured)
	{
		if (APlayerController* Controller = VisibilityController.Get())
		{
			Controller->SetShowMouseCursor(bSavedShowMouseCursor);
		}
	}
	bControllerVisibilityCaptured = false;
	VisibilityController.Reset();
}

void UMattekarCursorSubsystem::RegisterSlatePostTick()
{
	if (!FSlateApplication::IsInitialized()) return;
	if (!SlatePostTickHandle.IsValid())
	{
		SlatePostTickHandle = FSlateApplication::Get().OnPostTick().AddUObject(
			this, &UMattekarCursorSubsystem::HandleSlatePostTick);
	}
	if (!ApplicationActivationHandle.IsValid())
	{
		ApplicationActivationHandle = FSlateApplication::Get()
			.OnApplicationActivationStateChanged().AddUObject(
				this, &UMattekarCursorSubsystem::HandleApplicationActivationChanged);
	}
}

void UMattekarCursorSubsystem::HandleSlatePostTick(float)
{
	// Before the eligibility gate: a coalesced run whose window has closed must be
	// published even in a frame where nothing is resolved, or the terminal
	// observation of an assertion interval could stay invisible.
	AcCursorCertUe_Tick();
	AcCursorCertUe_PollPackageControl(GetWorld());
	// Lifecycle cleanup rows must prove the restored Windows cursor remains installed
	// through DWELL even though the presenter is intentionally ineligible. Sample only
	// after every temporary override is clear; mouse-look remains excluded because its
	// controller-visibility capture is intentionally active.
	if (!bCustomInstalled && !bStandardShapesOverridden &&
		!bWindowsClassOverridden && !bSoftwareSettingCaptured &&
		!bControllerVisibilityCaptured)
	{
		ObserveWin32Cursor(nullptr);
	}
	if (IsPresenterEnabled() && bPointerInside && bApplicationActive &&
		bCustomInstalled && ActiveHandle != nullptr)
	{
		const TSharedPtr<ICursor> Cursor = FSlateApplication::Get().GetPlatformCursor();
		if (Cursor.IsValid() && Cursor->GetType() != EMouseCursor::Custom)
		{
			// Slate resolves Default/TextEditBeam/resize after the game viewport tick. This
			// post-query seam is the final platform-cursor owner while Mattekar is active.
			Cursor->SetType(EMouseCursor::Custom);
		}
#if PLATFORM_WINDOWS
		const UMattekarGameViewportClient* Viewport = AttachedViewport.Get();
		const TSharedPtr<SWindow> ViewportWindow = Viewport != nullptr
			? Viewport->GetWindow() : nullptr;
		const TSharedPtr<FGenericWindow> NativeWindow = ViewportWindow.IsValid()
			? ViewportWindow->GetNativeWindow() : nullptr;
		HWND ViewportHwnd = NativeWindow.IsValid()
			? reinterpret_cast<HWND>(NativeWindow->GetOSWindowHandle()) : nullptr;
		if (MattekarCursorPrivate::IsOwnedViewportPointer(ViewportHwnd))
		{
			::SetCursor(reinterpret_cast<HCURSOR>(ActiveHandle));
		}
#endif
		// WIN32 record-tier sample, AFTER the final re-assert above so we never catch a
		// pre-repair Slate/default cursor as a WINDOWS fallback. Reached only when
		// bCustomInstalled, so a hidden state emits nothing.
		ObserveWin32Cursor(CursorWindowHandle);
	}
	// Publish the WIN32 observation before OWNERSHIP. On an ACTION phase edge this
	// makes the pre-stimulus Windows/custom baseline precede the acknowledged
	// ownership control sample; after that sample, any wrong-kind WIN32 event is a
	// real lifecycle fallback. OWNERSHIP still runs unconditionally every frame.
	ObserveOwnership();
}

void UMattekarCursorSubsystem::HandleApplicationActivationChanged(bool bActive)
{
	bApplicationActive = bActive;
	if (bActive)
	{
		if (bPointerInside) InstallResolvedHandle();
	}
	else
	{
		StopQueryAndClearHandle();
		RestoreSoftwareCursorSetting();
		RestoreControllerVisibility();
		ObserveOwnership();
		ObserveWin32Cursor(nullptr);
	}
}

void UMattekarCursorSubsystem::DestroyHandles()
{
#if PLATFORM_WINDOWS
	if (bWindowsClassOverridden)
	{
		// Never destroy an HCURSOR that a still-live window class may reference.
		// The lifecycle state remains dirty/fail-closed; leaking until process exit is
		// safer than leaving a dangling class cursor behind.
		UE_LOG(LogAcCursor, Warning,
			TEXT("cursor class restoration failed; retaining owned cursor handles"));
		return;
	}
	for (const TPair<FMattekarCursorResourceKey, void*>& Pair : HandleCache)
	{
		if (Pair.Value != nullptr) ::DestroyIcon(reinterpret_cast<HICON>(Pair.Value));
	}
#endif
	HandleCache.Reset();
	OwnedHandles.Reset();
}

uint16 UMattekarCursorSubsystem::ResolveDpiBucket() const
{
	float DpiScale = 1.0f;
	if (FSlateApplication::IsInitialized())
	{
		const TSharedPtr<ICursor> Cursor = FSlateApplication::Get().GetPlatformCursor();
		if (Cursor.IsValid())
		{
			const FVector2D Position = Cursor->GetPosition();
			DpiScale = FPlatformApplicationMisc::GetDPIScaleFactorAtPoint(
				Position.X, Position.Y);
		}
	}
	const int32 RawDpi = FMath::RoundToInt(96.0f * DpiScale);
	const int32 Buckets[] = {96, 120, 144, 192};
	int32 Best = Buckets[0];
	for (int32 Bucket : Buckets)
	{
		if (FMath::Abs(Bucket - RawDpi) < FMath::Abs(Best - RawDpi)) Best = Bucket;
	}
	return static_cast<uint16>(Best);
}

void UMattekarCursorSubsystem::RunCacheStress(int32 Alternations)
{
	FMattekarCursorResourceKey First;
	bool bVisible = true;
	if (!ResolveResourceKey(First, bVisible) || !bVisible) return;
	FMattekarCursorResourceKey Second = First;
	Second.Role = First.Role == AC_CURSOR_ROLE_ACTION ?
		AC_CURSOR_ROLE_ARROW : AC_CURSOR_ROLE_ACTION;
	GetOrCreateHandle(First);
	GetOrCreateHandle(Second);
	const uint64 CreationBaseline = HandleCreationCount;
	for (int32 Index = 0; Index < Alternations; ++Index)
	{
		GetOrCreateHandle((Index & 1) == 0 ? First : Second);
	}
	const bool bPassed = CreationBaseline == HandleCreationCount;
	UE_LOG(LogAcCursor, Display,
		TEXT("AC_CURSOR_P0 stress=%s alternations=%d creations_before=%llu creations_after=%llu cache=%d"),
		bPassed ? TEXT("PASS") : TEXT("FAIL"), Alternations,
		CreationBaseline, HandleCreationCount, HandleCache.Num());
}

bool UMattekarCursorSubsystem::RunCertification(
	UMattekarGameViewportClient& Viewport, FString& OutResult)
{
	const int32 SavedScale = AccessibilityScalePercent;
	const bool bSavedOriginalView = bOriginalViewActive;
	const bool bSavedOriginalViewSettled = bOriginalViewSettled;
	const TOptional<uint32> SavedNativeMode = NativeOriginalMode;
	const bool bSavedInside = bPointerInside;
	const bool bSavedApplicationActive = bApplicationActive;
	TMap<FName, FRoleLease> SavedRoleLeases = MoveTemp(RoleLeases);
	TMap<FName, FVisibilityLease> SavedVisibilityLeases = MoveTemp(VisibilityLeases);
	const uint64 FallbackBaseline = UnknownFallbackCount;
	AttachViewport(Viewport);
	bPointerInside = true;
	bApplicationActive = false;
	HandleApplicationActivationChanged(true);
	const bool bInWindowFocusPass = bApplicationActive && bCustomInstalled;

	bool bSizesPass = bCatalogValid && CatalogVariants.Num() == 272;
	const int32 Scales[] = {100, 125, 150, 200};
	for (int32 Scale : Scales)
	{
		SetOriginalViewActive(false);
		SetAccessibilityScalePercent(Scale);
		InstallResolvedHandle();
		bSizesPass = bSizesPass && bCustomInstalled && ActiveHandle != nullptr &&
			ActiveKey.ScalePercent == Scale &&
			UnknownFallbackCount == FallbackBaseline;
	}
	const FName TextOwner(TEXT("cursor.cert.text"));
	SetRoleLease(TextOwner, AC_CURSOR_ROLE_TEXT, 600);
	InstallResolvedHandle();
	const bool bTextPass = bCustomInstalled && ActiveHandle != nullptr &&
		ActiveKey.SourceDid == 0u && ActiveKey.Role == AC_CURSOR_ROLE_TEXT &&
		ActiveKey.ScalePercent == 200 &&
		UnknownFallbackCount == FallbackBaseline;
	ClearRoleLease(TextOwner);
	const FName ActionOwner(TEXT("cursor.cert.action"));
	SetRoleLease(ActionOwner, AC_CURSOR_ROLE_ACTION, 600);
	InstallResolvedHandle();
	const bool bActionPass = bCustomInstalled && ActiveHandle != nullptr &&
		ActiveKey.SourceDid == 0u && ActiveKey.Role == AC_CURSOR_ROLE_ACTION &&
		ActiveKey.ScalePercent == 200 &&
		UnknownFallbackCount == FallbackBaseline;
	ClearRoleLease(ActionOwner);
	const FName PriorityWorldOwner(TEXT("cursor.cert.priority.world"));
	const FName PriorityUiOwner(TEXT("cursor.cert.priority.ui"));
	SetRoleLease(PriorityWorldOwner, AC_CURSOR_ROLE_ACTION, 400);
	SetRoleLease(PriorityUiOwner, AC_CURSOR_ROLE_TEXT, 500);
	InstallResolvedHandle();
	bool bLeasePriorityPass = bCustomInstalled && ActiveHandle != nullptr &&
		ActiveKey.Role == AC_CURSOR_ROLE_TEXT;
	ClearRoleLease(PriorityUiOwner);
	InstallResolvedHandle();
	bLeasePriorityPass = bLeasePriorityPass &&
		bCustomInstalled && ActiveHandle != nullptr &&
		ActiveKey.Role == AC_CURSOR_ROLE_ACTION;
	ClearRoleLease(PriorityWorldOwner);
	const FAcCursorCommit SavedClientCommit = ClientCommit;
	const uint32 SavedAcceptedBridgeEpoch = AcceptedBridgeEpoch;
	const bool bSavedHaveClientCommit = bHaveClientCommit;
	ClientCommit = FAcCursorCommit();
	ClientCommit.SourceDid = 0x06005E66u;
	ClientCommit.Role = AC_CURSOR_ROLE_RESIZE_VERTICAL;
	ClientCommit.Mode = AC_CURSOR_MODE_SPELL;
	ClientCommit.Flags = AC_CURSOR_FLAG_VALID | AC_CURSOR_FLAG_VISIBLE;
	ClientCommit.Classification = AC_CURSOR_CLASS_KNOWN;
	bHaveClientCommit = true;
	bOriginalViewActive = true;
	FMattekarCursorResourceKey SeamKey;
	bool bSeamVisible = false;
	bool bRemasteredSeamPass = ResolveResourceKey(SeamKey, bSeamVisible) &&
		bSeamVisible && SeamKey.Role == AC_CURSOR_ROLE_RESIZE_VERTICAL;
	bOriginalViewActive = false;
	bRemasteredSeamPass = bRemasteredSeamPass &&
		ResolveResourceKey(SeamKey, bSeamVisible) && bSeamVisible &&
		SeamKey.SourceDid == 0x06004D6Cu &&
		SeamKey.Role == AC_CURSOR_ROLE_ARROW &&
		SeamKey.Mode == AC_CURSOR_MODE_SPELL;
	ClientCommit = SavedClientCommit;
	AcceptedBridgeEpoch = SavedAcceptedBridgeEpoch;
	bHaveClientCommit = bSavedHaveClientCommit;

	const TSharedPtr<ICursor> CertificationCursor =
		FSlateApplication::Get().GetPlatformCursor();
	bool bTypeReassertPass = false;
	if (CertificationCursor.IsValid())
	{
		CertificationCursor->SetType(EMouseCursor::Default);
#if PLATFORM_WINDOWS
		const bool bMappedTypesPass =
			::GetCursor() == reinterpret_cast<HCURSOR>(ActiveHandle);
#else
		const bool bMappedTypesPass = true;
#endif
		HandleSlatePostTick(0.0f);
		bTypeReassertPass =
			bMappedTypesPass &&
			CertificationCursor->GetType() == EMouseCursor::Custom;
	}

	SetOriginalViewActive(true);
	InstallResolvedHandle();
	const bool bOriginalViewPass = bCustomInstalled && ActiveHandle != nullptr &&
		ActiveKey.ScalePercent == 100 &&
		UnknownFallbackCount == FallbackBaseline;

	const FName ShellOwner(TEXT("cursor.cert.shell"));
	SetRoleLease(ShellOwner, AC_CURSOR_ROLE_ARROW, 2000000, true);
	InstallResolvedHandle();
	const bool bShellPass = bCustomInstalled && ActiveHandle != nullptr &&
		ActiveKey.ScalePercent == 200 && ActiveKey.SourceDid == 0u &&
		ActiveKey.Mode == AC_CURSOR_MODE_DEFAULT &&
		UnknownFallbackCount == FallbackBaseline;
	ClearRoleLease(ShellOwner);

	RunCacheStress(1000);
	const uint64 CreationBaseline = HandleCreationCount;
	RunCacheStress(1000);
	const bool bCachePass = CreationBaseline == HandleCreationCount &&
		HandleCache.Num() <= 512 && UnknownFallbackCount == FallbackBaseline;
	const int32 CertifiedCacheSize = HandleCache.Num();
	const bool bCatalogPixelsPass = FallbackBaseline == 0u &&
		UnknownFallbackCount == FallbackBaseline;

	RoleLeases = MoveTemp(SavedRoleLeases);
	VisibilityLeases = MoveTemp(SavedVisibilityLeases);
	SetOriginalViewActive(bSavedOriginalView, bSavedOriginalViewSettled, SavedNativeMode);
	SetAccessibilityScalePercent(SavedScale);
	bPointerInside = bSavedInside;
	bApplicationActive = bSavedApplicationActive;
	if (bPointerInside && bApplicationActive) InstallResolvedHandle();
	else
	{
		StopQueryAndClearHandle();
		RestoreSoftwareCursorSetting();
	}

	const bool bPass = bInWindowFocusPass && bSizesPass && bTextPass && bActionPass && bLeasePriorityPass &&
		bRemasteredSeamPass && bTypeReassertPass && bOriginalViewPass && bShellPass &&
		bCachePass && bCatalogPixelsPass;
	OutResult = FString::Printf(
		TEXT("AC_CURSOR_CERT %s catalog=%d variants=%d catalog_pixels=%d fallbacks_before=%llu fallbacks_after=%llu in_window_focus=%d sizes=%d semantic_text=%d semantic_action=%d lease_priority=%d remastered_seam=%d type_reassert=%d original_view_native=%d shell_scaled=%d cache=%d bounded=%d restored_scale=%d"),
		bPass ? TEXT("PASS") : TEXT("FAIL"), bCatalogValid ? 1 : 0,
		CatalogVariants.Num(), bCatalogPixelsPass ? 1 : 0,
		FallbackBaseline, UnknownFallbackCount, bInWindowFocusPass ? 1 : 0,
		bSizesPass ? 1 : 0,
		bTextPass ? 1 : 0, bActionPass ? 1 : 0, bLeasePriorityPass ? 1 : 0,
		bRemasteredSeamPass ? 1 : 0, bTypeReassertPass ? 1 : 0,
		bOriginalViewPass ? 1 : 0, bShellPass ? 1 : 0,
		CertifiedCacheSize, bCachePass ? 1 : 0, AccessibilityScalePercent);
	if (bPass)
	{
		UE_LOG(LogAcCursor, Display, TEXT("%s"), *OutResult);
	}
	else
	{
		UE_LOG(LogAcCursor, Error, TEXT("%s"), *OutResult);
	}
	return bPass;
}

FString UMattekarCursorSubsystem::DescribeState() const
{
	// Every held role lease, so a cert can prove an operation's lease cleared even when the
	// role it held matches the one that follows it.
	TArray<FString> RoleLeaseOwners;
	for (const TPair<FName, FRoleLease>& Pair : RoleLeases)
	{
		RoleLeaseOwners.Add(Pair.Key.ToString());
	}
	RoleLeaseOwners.Sort();
	const FString CorpusIdentity = RuntimeCursorArchive.IsValid()
		? BytesToHex(RuntimeCursorArchive->GetSourceIdentity().GetData(), 32).ToLower()
		: TEXT("none");
	return FString::Printf(
		TEXT("enabled=%d inside=%d app_active=%d installed=%d original=%d settled=%d role=%u mode=%u did=0x%08X creations=%llu installs=%llu queries=%llu clears=%llu cache=%d scale=%d resolved_scale=%u dpi=%u commit=%u fence=%u unknown=%llu software_captured=%d software_saved=%d role_leases=%s"),
		IsPresenterEnabled() ? 1 : 0, bPointerInside ? 1 : 0,
		bApplicationActive ? 1 : 0, bCustomInstalled ? 1 : 0,
		bOriginalViewActive ? 1 : 0, bOriginalViewSettled ? 1 : 0,
		ActiveKey.Role, ActiveKey.Mode, ActiveKey.SourceDid,
		HandleCreationCount, ShapeInstallCount, CustomQueryCount, ClearCount,
		HandleCache.Num(), AccessibilityScalePercent, ActiveKey.ScalePercent, ActiveKey.Dpi,
		ClientCommit.CommitSequence, ClientCommit.InputFence, UnknownFallbackCount,
		bSoftwareSettingCaptured ? 1 : 0, bSavedSoftwareCursorSetting ? 1 : 0,
		RoleLeaseOwners.IsEmpty() ? TEXT("none") : *FString::Join(RoleLeaseOwners, TEXT(","))) +
		FString::Printf(TEXT(" corpus_identity=%s"), *CorpusIdentity);
}

bool UMattekarCursorSubsystem::IsInstalledDpiForCertification(uint32 ExpectedDpi) const
{
	return bCustomInstalled && ActiveKey.Dpi == ExpectedDpi;
}

void UMattekarCursorSubsystem::LogStatus(const TCHAR* Event) const
{
	// Full cursor-state telemetry dumped on every focus/enter/leave/reconcile
	// transition; useful when debugging cursor issues, noise otherwise. Verbose.
	UE_LOG(LogAcCursor, Verbose, TEXT("AC_CURSOR_P0 event=%s %s"),
		Event, *DescribeState());
}

bool UMattekarCursorSubsystem::IsAttached(
	const UMattekarGameViewportClient& Viewport) const
{
	return AttachedViewport.Get() == &Viewport;
}
