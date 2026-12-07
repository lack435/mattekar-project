#pragma once

#include "AcDomain.h"
#include "Styling/SlateBrush.h"
#include "Templates/SharedPointer.h"
#include "AcLowHealthWarningDomain.generated.h"

class SWidget;
class UAcBridgeSubsystem;
class UAcLegacyViewDomain;
class UAcTeleportGate;
class UAcUiModel;
class UGameViewportClient;
class UTexture2D;
class FSlateWindowElementList;
struct FGeometry;

/**
 * #2400: the low-health warning. While the local player's health (the UI model's vitals) is under the
 * Settings > Interface threshold (50% by default), a red radial vignette (the theme's color.negative) reddens
 * the screen's edges and leaves its centre clear, stronger as health falls, with a slow pulse under 25%
 * health unless Reduce Environmental Motion is on (AcLowHealthWarningModel holds the rules). It eases in and
 * out, so one hit never pops it. Drawn on a hit-test-invisible raw Slate overlay in its own band under the
 * world overlays (AcUiZBands::LowHealthWarning), so nameplates, markers, numbers and the whole HUD stay over it.
 *
 * Gone at once out of world, on bridge loss, in Original View and while the portal tunnel holds the screen;
 * fades out when switched off, dead or healed. Registered last, after everything it reads: the UI model's
 * vitals, the legacy view and the teleport gate.
 */
UCLASS()
class ACBRIDGE_API UAcLowHealthWarningDomain final : public UAcDomain
{
	GENERATED_BODY()

public:
	UAcLowHealthWarningDomain();
	~UAcLowHealthWarningDomain();

	//~ UAcDomain
	virtual void Initialize(UAcBridgeSubsystem& Owner) override;
	virtual void Deinitialize() override;
	virtual void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	virtual void OnBridgeLost() override;

	/** Paint the vignette into the overlay's geometry (the overlay calls it at paint time). */
	int32 PaintVignette(const FGeometry& Geometry, FSlateWindowElementList& OutDrawElements, int32 LayerId,
		float InheritedOpacity) const;

	/** Harness/editor introspection: whether the overlay is in the viewport. */
	bool IsOverlayPresent() const { return Overlay.IsValid(); }
	/** Harness/editor introspection: the vignette's strength this frame, [0, 1]. */
	float GetOpacity() const { return Opacity; }

private:
	void HideNow();
	void EnsureOverlay();
	void TeardownOverlay();
	bool EnsureTexture();
	bool IsPresentationSuppressed() const;

	UPROPERTY(Transient)
	TObjectPtr<UAcBridgeSubsystem> Subsystem = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UAcUiModel> UiModel = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UAcLegacyViewDomain> LegacyView = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UAcTeleportGate> TeleportGate = nullptr;

	/** The radial falloff (white, alpha only), built once at run time; tinted when painted. */
	UPROPERTY(Transient)
	TObjectPtr<UTexture2D> VignetteTexture = nullptr;

	FSlateBrush VignetteBrush;
	TWeakObjectPtr<UGameViewportClient> OverlayViewport;
	TSharedPtr<SWidget> Overlay;

	/** The eased presence and intensity (AcLowHealthWarning::FState, kept flat so this header stays light). */
	float Presence = 0.0f;
	float ShownIntensity = 0.0f;
	/** This frame's strength and intensity, computed on the tick and read at paint time. */
	float Opacity = 0.0f;
	float PaintIntensity = 0.0f;
	/** Seconds since the warning last appeared: the pulse's clock. */
	double ClockSeconds = 0.0;
};
