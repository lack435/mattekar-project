#pragma once

#include "CoreMinimal.h"
#include "GenericPlatform/ICursor.h"
#include "Misc/Optional.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "AcBridgeReaderTypes.h"

#include "MattekarCursorSubsystem.generated.h"

class UMattekarGameViewportClient;
class APlayerController;
class FMattekarCursorWindowsMessageHandler;
class FAcRuntimeContentArchive;

enum class EMattekarCursorLeaseScope : uint8
{
	Remastered,
	NativeOriginal,
	LocalGameplay,
	Shell
};

/** Key for one bounded hardware resource in the ADR 0023 cursor catalog cache. */
struct FMattekarCursorResourceKey
{
	uint32 SourceDid = 0;
	uint32 Role = AC_CURSOR_ROLE_ARROW;
	uint32 Mode = AC_CURSOR_MODE_DEFAULT;
	uint16 Dpi = 96;
	uint16 ScalePercent = 100;

	bool operator==(const FMattekarCursorResourceKey& Other) const
	{
		return SourceDid == Other.SourceDid && Role == Other.Role &&
			Mode == Other.Mode && Dpi == Other.Dpi &&
			ScalePercent == Other.ScalePercent;
	}
};

FORCEINLINE uint32 GetTypeHash(const FMattekarCursorResourceKey& Key)
{
	uint32 Hash = HashCombine(GetTypeHash(Key.SourceDid), GetTypeHash(Key.Role));
	Hash = HashCombine(Hash, GetTypeHash(Key.Mode));
	Hash = HashCombine(Hash, GetTypeHash(Key.Dpi));
	return HashCombine(Hash, GetTypeHash(Key.ScalePercent));
}

/**
 * Product-wide cursor authority (ADR 0023).
 *
 * The bridge adapter supplies complete client commits. Widgets and capture owners
 * supply semantic role/visibility leases. This subsystem resolves those inputs,
 * owns the bounded hardware cache, and maps the resolved handle across Slate's
 * hardware cursor types while the attached game viewport is eligible.
 */
UCLASS()
class ACBRIDGE_API UMattekarCursorSubsystem final : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	void ReloadLocalArt();

	void UpdateClientCommit(const FAcCursorCommit& Commit);
	void ClearClientCommit(uint32 BridgeEpoch);
	void SetOriginalViewActive(bool bActive, bool bSettled = false, const TOptional<uint32>& NativeMode = {});
	void SetNativeOriginalExaminePending(bool bPending);
	void SetAccessibilityScalePercent(int32 ScalePercent);
	int32 GetAccessibilityScalePercent() const { return AccessibilityScalePercent; }

	// The bool overloads retain the ordinary Remastered and shell call sites.
	void SetRoleLease(FName Owner, uint32 Role, int32 Priority, bool bShell = false);
	void SetRoleLease(FName Owner, uint32 Role, int32 Priority, EMattekarCursorLeaseScope Scope);
	void ClearRoleLease(FName Owner);
	void SetVisibilityLease(FName Owner, bool bVisible, int32 Priority, bool bShell = false);
	void SetVisibilityLease(FName Owner, bool bVisible, int32 Priority, EMattekarCursorLeaseScope Scope);
	void ClearVisibilityLease(FName Owner);

	void AttachViewport(UMattekarGameViewportClient& Viewport);
	void DetachViewport(UMattekarGameViewportClient& Viewport);
	void NotifyPointerEnter(UMattekarGameViewportClient& Viewport);
	void NotifyPointerLeave(UMattekarGameViewportClient& Viewport);
	void NotifyFocusReceived(UMattekarGameViewportClient& Viewport);
	void NotifyFocusLost(UMattekarGameViewportClient& Viewport);
	void TickPresenter(UMattekarGameViewportClient& Viewport);
	EMouseCursor::Type QueryViewportCursor(UMattekarGameViewportClient& Viewport);

	void RunCacheStress(int32 Alternations);
	// ADR 0024 classifies this synthetic pass as a COMPONENT test: it drives the
	// resolver/lease/cache seams directly rather than through a production action,
	// so it certifies resolution and presentation in isolation but never proves the
	// live client -> v59 -> UE -> Win32 ordered chain. The production-path cursor
	// conformance certification is the ADR 0024 journal (see docs/adr/0024 and
	// tools/harness/cursor_cert.py), not this method.
	bool RunCertification(UMattekarGameViewportClient& Viewport, FString& OutResult);
	FString DescribeState() const;
	/** Read-only cert gate used before acknowledging a controller-owned DPI move. */
	bool IsInstalledDpiForCertification(uint32 ExpectedDpi) const;

	/** ADR 0033 P3 cursors slice: the runtime cursor corpus mounted and provenance-verified. */
	bool IsRuntimeCursorsReady() const { return bRuntimeCursorsReady; }
	/** Whether the mounted corpus is provenanced by an accepted Local set (Milestone C). */
	bool IsRuntimeCursorProvenanceLocalSet() const { return bRuntimeCursorProvenanceLocalSet; }

#if WITH_DEV_AUTOMATION_TESTS
	// Game-target route gate (MATTEKAR_RUNTIME_CURSOR_ROUTE_PACKAGE): build the pixels for one
	// resource key exactly as GetOrCreateHandle would, and report whether they came from the runtime
	// archive, whether they are dimensionally valid, and whether a hardware handle was created. The
	// gate proves the editorless pixel source with has_editor_data=0, not on-screen appearance.
	void ResolveRuntimeCursorForProof(
		const FMattekarCursorResourceKey& Key, bool& bOutRuntime, bool& bOutPixelsValid,
		bool& bOutHandle);
#endif

private:
	friend class FMattekarCursorWindowsMessageHandler;
	friend class FMattekarCursorOriginalViewTest;
	friend class FMattekarCursorUnownedVisibilityTest;
	friend class FMattekarCursorHotspotTest;
	friend struct FAcTargetedUseTestAccess;
	struct FCatalogVariant
	{
		// Cooked path: the soft-object path of the imported UTexture2D whose mip0 pixels feed the
		// hardware cursor. Runtime path (ADR 0033 P3): TexturePath is empty and Record is the ACTX
		// ordinal in RuntimeCursorArchive that carries the same pre-scaled BGRA8 pixels.
		FString TexturePath;
		int32 Record = INDEX_NONE;
		FVector2D HotspotPixels = FVector2D::ZeroVector;
		int32 Width = 0;
		int32 Height = 0;
		uint32 Classification = AC_CURSOR_CLASS_UNKNOWN;
	};
	struct FRoleLease
	{
		uint32 Role = AC_CURSOR_ROLE_ARROW;
		int32 Priority = 0;
		EMattekarCursorLeaseScope Scope = EMattekarCursorLeaseScope::Remastered;
	};
	struct FVisibilityLease
	{
		bool bVisible = true;
		int32 Priority = 0;
		EMattekarCursorLeaseScope Scope = EMattekarCursorLeaseScope::Remastered;
	};

	bool ResolveResourceKey(FMattekarCursorResourceKey& OutKey, bool& bOutVisible) const;
	bool IsLeaseEligible(EMattekarCursorLeaseScope Scope) const;
	/** The owner of the role lease that wins arbitration (none when no role lease is held). */
	FName FindWinningRoleLeaseOwner() const;
	bool LoadCatalog();
	// ADR 0033 P3 cursors slice: prefer the editorless runtime cursor corpus. Mounts and provenance-
	// verifies runtime-cursors.accontent against runtime-cursors.json and populates CatalogVariants
	// with archive record ordinals. Returns true only when the whole corpus adopted; otherwise the
	// caller falls back to the cooked LoadCatalog. The cooked path is both the transient and the
	// retained fallback.
	bool LoadRuntimeCatalog();
	static bool ParseCatalogVariantCommon(
		const TSharedPtr<class FJsonObject>& Object,
		FMattekarCursorResourceKey& OutKey, FCatalogVariant& OutVariant);
	const FCatalogVariant* FindCatalogVariant(
		const FMattekarCursorResourceKey& Key) const;
	bool LoadCatalogPixels(const FCatalogVariant& Variant,
		TArray<FColor>& OutPixels, FVector2D& OutHotspot) const;
	// Decode a runtime cursor variant's ACTX record (uncompressed BGRA8 mip0) into cursor pixels.
	bool LoadRuntimeCursorPixels(const FCatalogVariant& Variant,
		TArray<FColor>& OutPixels, FVector2D& OutHotspot) const;
	void* GetOrCreateHandle(const FMattekarCursorResourceKey& Key);
	void ReconcilePointerInsideFromSlate(UMattekarGameViewportClient& Viewport);
	void InstallResolvedHandle();
	void StopQueryAndClearHandle();
	void CaptureSoftwareCursorSetting();
	void RestoreSoftwareCursorSetting();
	void ApplyResolvedVisibility();
	void RestoreControllerVisibility();
	void RegisterSlatePostTick();
	void HandleSlatePostTick(float DeltaTime);
	void HandleApplicationActivationChanged(bool bActive);
	void RegisterWindowsMessageHandler();
	void UnregisterWindowsMessageHandler();
	bool HandleWindowsSetCursor(void* WindowHandle, int32 HitTest);
	void RestoreWindowsClassCursor();
	void DestroyHandles();
	// ADR 0024 UE boundary: record one resolver decision in the certification
	// journal. Diagnostic only -- const because it changes nothing here.
	void JournalResolution(const FMattekarCursorResourceKey& Key, void* Handle,
		bool bVisible, uint32 CursorType) const;
	// ADR 0024 C1b-2 WIN32 boundary: observe the actually-installed cursor at the
	// Windows seam and record it (kind by handle OWNERSHIP, fingerprint via the
	// journal module). Diagnostic-only; const. `OwnerWindow` is the GCLP_HCURSOR
	// owning window for the event's owner_window field. `bResolverHidden` (C1b-3):
	// emit a resolver-verified WIN32 NONE frame -- keyed on the resolver's hidden
	// decision, not on ::GetCursor() -- instead of classifying the shown cursor.
	void ObserveWin32Cursor(void* OwnerWindow, bool bResolverHidden = false,
		uint32 NativeMessage = 0) const;
	// ADR 0024 C1b-3 OWNERSHIP boundary: sample focus / capture / Slate hit path /
	// window rect on the game thread and record it (non-OV producer path). Const.
	void ObserveOwnership() const;
	uint16 ResolveDpiBucket() const;
	void LogStatus(const TCHAR* Event) const;
	bool IsAttached(const UMattekarGameViewportClient& Viewport) const;

	TWeakObjectPtr<UMattekarGameViewportClient> AttachedViewport;
	TWeakObjectPtr<APlayerController> VisibilityController;
	FDelegateHandle SlatePostTickHandle;
	FDelegateHandle ApplicationActivationHandle;
	FMattekarCursorWindowsMessageHandler* WindowsMessageHandler = nullptr;
	void* CursorWindowHandle = nullptr;
	uint32 CursorWindowViewportGeneration = 0;
	void* SavedWindowClassCursor = nullptr;
	TMap<FMattekarCursorResourceKey, void*> HandleCache;
	// The set of live Mattekar-created cursor handles, mirroring HandleCache's values
	// for O(1) ownership tests. The WIN32 observer classifies any owned handle as
	// CUSTOM (not just the current ActiveHandle), so a prior owned handle still shown
	// mid-transition is not mistaken for a Windows fallback.
	TSet<void*> OwnedHandles;
	TMap<FMattekarCursorResourceKey, FCatalogVariant> CatalogVariants;
	// Each family DID's canonical semantic mode, so a client-authored commit whose
	// retained DID lags its mode (ADR 0023 sec.1) can still resolve the DID's own
	// artwork (Original View mirrors the applied cursor regardless of the mode).
	TMap<uint32, uint32> CatalogDidMode;
	TMap<FName, FRoleLease> RoleLeases;
	TMap<FName, FVisibilityLease> VisibilityLeases;
	FAcCursorCommit ClientCommit;
	FMattekarCursorResourceKey ActiveKey;
	void* ActiveHandle = nullptr;
	uint32 AcceptedBridgeEpoch = 0;
	int32 AccessibilityScalePercent = 100;
	bool bHaveClientCommit = false;
	bool bOriginalViewActive = false;
	TOptional<uint32> NativeOriginalMode;
	bool bNativeOriginalExaminePending = false;
	// C1c-3 cert-only: OV settled to fully-Original (excludes the WaitingForFreshFrame
	// transition). Feeds the OWNERSHIP ORIGINAL_VIEW_SETTLED flag + the hidden-hit classifier;
	// deliberately NOT used by ResolveResourceKey (that keys on bOriginalViewActive).
	bool bOriginalViewSettled = false;
	bool bPointerInside = false;
	bool bApplicationActive = false;
	bool bCustomInstalled = false;
	bool bStandardShapesOverridden = false;
	bool bWindowsClassOverridden = false;
	bool bSoftwareSettingCaptured = false;
	bool bSavedSoftwareCursorSetting = true;
	bool bControllerVisibilityCaptured = false;
	bool bSavedShowMouseCursor = true;
	uint64 HandleCreationCount = 0;
	uint64 ShapeInstallCount = 0;
	uint64 CustomQueryCount = 0;
	uint64 ClearCount = 0;
	uint64 UnknownFallbackCount = 0;
	// ADR 0024 C1b-3: a real viewport lifetime counter (the mirror respawns), stamped
	// on OWNERSHIP events. Incremented in AttachViewport past the same-viewport early
	// return, so it moves only on a genuine viewport change, not on every pointer-enter.
	uint32 ViewportGeneration = 0;
	bool bCatalogLoadAttempted = false;
	bool bCatalogValid = false;
	// ADR 0033 P3 cursors slice: the mounted runtime corpus (null when on the cooked path).
	TSharedPtr<FAcRuntimeContentArchive, ESPMode::ThreadSafe> RuntimeCursorArchive;
	bool bRuntimeCursorsReady = false;
	bool bRuntimeCursorProvenanceLocalSet = false;
};
