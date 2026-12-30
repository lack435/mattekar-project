#pragma once

#include "AcDomain.h"
#include "Math/Color.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"
#include "Templates/SharedPointer.h"
#include "AcSelectionIndicatorDomain.generated.h"

class SWidget;
class UAcBridgeSubsystem;
class UAcGamepadUseHintDomain;
class UAcLegacyViewDomain;
class UAcObjectMirror;
class UGameViewportClient;
struct FAcSelectionIndicatorPlacement;

/**
 * Retail selection indicator (VividTargetIndicator, re/offsets/selection-indicator.md): four
 * corner markers around the selected object -- or an arrow riding the screen edge when it is
 * off-screen -- colored like the target's radar pip, a constant size on screen, and drawn over
 * the world (through walls) but under every HUD panel. The bridge publishes the client-authored
 * inputs (protocol v97: display option, eligible target, color, selection sphere); this domain
 * anchors them to the target's mirrored actor and owns a hit-test-invisible Slate overlay that
 * projects at paint time, after the frame's camera has settled.
 *
 * Registered after the object mirror it anchors to and before the gamepad's cursor, which reads it. Gated on
 * Ctx.bInWorld and ac.SelectionIndicator.
 */
UCLASS()
class ACBRIDGE_API UAcSelectionIndicatorDomain final : public UAcDomain
{
	GENERATED_BODY()

public:
	//~ UAcDomain
	virtual void Initialize(UAcBridgeSubsystem& Owner) override;
	virtual void Deinitialize() override;
	virtual void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	virtual void OnBridgeLost() override;
	bool IsWorldPresentationDomain() const override { return true; }

	/** Paint-time placement in the overlay's local space; false when nothing should draw. */
	bool ResolvePlacement(const FVector2f& LocalSize, bool bRetail, FAcSelectionIndicatorPlacement& OutPlacement) const;

	/** The same for the faint marker on what a gamepad's use button would use (#10023): none on the selection, which has its
	 *  own, off the screen, or with retail art. */
	bool ResolveUseMark(const FVector2f& LocalSize, FAcSelectionIndicatorPlacement& OutPlacement) const;

	/** An item waits for its target, and the use button uses it on this one (0: none). While it is the selection it is marked
	 *  (faintly, with the retail option for the selection's own markers off) and ResolveAimMark finds it on the screen. */
	void SetAimedAt(uint32 Iid) { AimedAt = Iid; }
	bool ResolveAimMark(const FVector2f& LocalSize, FAcSelectionIndicatorPlacement& OutPlacement) const;

	/** A gamepad is locked on to the target: its markers close into brackets, and open again when the lock lets go. */
	void SetLockedOn(bool bLocked) { bLockedOn = bLocked; }

	/** Harness/editor introspection: whether the overlay is in the viewport. */
	bool IsOverlayPresent() const { return Overlay.IsValid(); }
	/** Harness/editor introspection: the accepted target currently presented (0 = none). */
	uint32 GetTargetIid() const { return TargetIid; }

private:
#if WITH_DEV_AUTOMATION_TESTS
	friend class FAcOriginalViewNativePresentationTest;
	friend class FAcOriginalViewViewportOwnershipTest;
#endif
	/** What markers are drawn around. */
	struct FMarked
	{
		uint32 Iid = 0;
		/** Selection sphere in the actor's frame, UE centimeters. */
		FVector SphereCenter = FVector::ZeroVector;
		double SphereRadius = 0.0;
	};
	bool ResolveMarked(const FMarked& Marked, const FVector2f& LocalSize, bool bRetail,
		FAcSelectionIndicatorPlacement& OutPlacement) const;
	void UpdateOverlayForView(const UAcLegacyViewDomain* View);
	TSharedRef<SWidget> CreateOverlay(bool bRetail) const;
	void EnsureOverlay(bool bRetail);
	/** Takes the shown overlay out of the viewport and keeps it for the next switch (#6113). */
	void HideOverlay();
	/** Drops both overlays: the bridge or the session is gone. */
	void TeardownOverlay();
	/** Forget the presented target and re-read the channel on the next tick. */
	void ResetTarget();

	UPROPERTY(Transient)
	TObjectPtr<UAcBridgeSubsystem> Subsystem = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UAcObjectMirror> Mirror = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UAcGamepadUseHintDomain> UseHint = nullptr;

	TWeakObjectPtr<UGameViewportClient> OverlayViewport;
	/** The overlay in the viewport, one of the two below. */
	TSharedPtr<SWidget> Overlay;
	bool bOverlayUsesRetailArt = false;
	/** Each view's overlay, built once: the retail one opens the retail art, which a view switch must not repeat. */
	TSharedPtr<SWidget> ModernOverlay;
	TSharedPtr<SWidget> RetailOverlay;

	uint32 LastSeq = 0;
	/** Accepted, displayable target (0 = present nothing). */
	uint32 TargetIid = 0;
	/** The selection in the world, whether or not its markers are displayed. */
	uint32 SelectedIid = 0;
	uint32 AimedAt = 0;
	FLinearColor Color = FLinearColor::White;
	/** Selection sphere in the target actor's frame, UE centimeters. */
	FVector SphereCenter = FVector::ZeroVector;
	double SphereRadius = 0.0;
	bool bLockedOn = false;
	/** FAcSelectionIndicatorPlacement::LockedOn. */
	float LockShown = 0.0f;
};
