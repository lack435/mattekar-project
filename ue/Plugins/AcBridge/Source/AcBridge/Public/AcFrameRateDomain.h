#pragma once

#include "AcDomain.h"
#include "AcFrameRateMeter.h"
#include "Internationalization/Text.h"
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
	/** The readout's text: the frames shown and the frames rendered while a generator adds some, else the one rate. */
	static FText ReadoutText(const FAcFrameRateReading& Reading);

private:
	void EnsureOverlay(UGameViewportClient& Viewport);
	void RemoveOverlay();
	/** Logs when the shown rate rises above the rendered one and when it falls back, with what DLSS-G reported. */
	void LogGeneratedFramesChange(const FAcFrameRateReading& Reading, float ReportedRate, int32 ReportedFrames);
	UPROPERTY(Transient)
	TObjectPtr<UAcLegacyViewDomain> OriginalView = nullptr;
	TWeakObjectPtr<UGameViewportClient> OverlayViewport;
	TSharedPtr<SWidget> Overlay;
	TSharedPtr<STextBlock> Readout;
	FAcFrameRateMeter Meter;
	bool bShowsGeneratedFrames = false;
};
