#pragma once

#include "AcDomain.h"
#include "AcFrameRateMeter.h"
#include "Templates/SharedPointer.h"
#include "AcFrameRateDomain.generated.h"

class UAcLegacyViewDomain;
class UGameViewportClient;
class SWidget;
class STextBlock;

/** The session's Shipping-safe Remastered frame-rate readout. Original View keeps stock's empty result. */
UCLASS()
class ACBRIDGE_API UAcFrameRateDomain final : public UAcDomain
{
	GENERATED_BODY()

public:
	void Initialize(UAcBridgeSubsystem& Owner) override;
	void Deinitialize() override;
	void OnBridgeLost() override;
	void TickDomain(const FAcFrameContextV2& Context, float DeltaSeconds) override;
	void Toggle();

private:
	void EnsureOverlay(UGameViewportClient& Viewport);
	void RemoveOverlay();
	UPROPERTY(Transient)
	TObjectPtr<UAcLegacyViewDomain> OriginalView = nullptr;
	TWeakObjectPtr<UGameViewportClient> OverlayViewport;
	TSharedPtr<SWidget> Overlay;
	TSharedPtr<STextBlock> Readout;
	FAcFrameRateMeter Meter;
};
