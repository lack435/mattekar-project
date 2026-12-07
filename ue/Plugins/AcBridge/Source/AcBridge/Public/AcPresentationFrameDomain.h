#pragma once

#include "CoreMinimal.h"
#include "AcDomain.h"
#include "AcPresentationFrame.h"
#include "AcPresentationFrameDomain.generated.h"

/** First world-presentation publisher and sole bridge/world epoch source. */
UCLASS()
class ACBRIDGE_API UAcPresentationFrameDomain final : public UAcDomain,
	public IAcPresentationFrameProvider
{
	GENERATED_BODY()

public:
	void Initialize(UAcBridgeSubsystem& Owner) override;
	void Deinitialize() override;
	void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	void OnBridgeLost() override;

	TSharedPtr<const FAcCoherentPresentationFrameV1, ESPMode::ThreadSafe>
		GetPresentationFrame() const override { return CurrentFrame; }
	TSharedPtr<const FWorldPresentationContextV1, ESPMode::ThreadSafe>
		GetWorldPresentationContext() const override { return CurrentWorldContext; }

	void PublishWorldPresentationContext(const FWorldPresentationContextV1& Context);

private:
	struct FLifetimeState
	{
		uint32 SetupId = 0;
		uint32 IdentityFlags = 0;
		uint64 ObjectEpoch = 0;
		bool bPresent = false;
	};

	void PublishIncoherent(const FAcFrameContextV2& Ctx);
	void ResetEpochState();

	UPROPERTY(Transient)
	TObjectPtr<UAcBridgeSubsystem> Subsystem;
	TSharedPtr<const FAcCoherentPresentationFrameV1, ESPMode::ThreadSafe> CurrentFrame;
	TSharedPtr<const FWorldPresentationContextV1, ESPMode::ThreadSafe> CurrentWorldContext;
	TMap<uint32, FLifetimeState> Lifetimes;
	uint32 ObservedBridgeEpoch = 0;
	uint64 WorldEpoch = 0;
	uint32 LastAcceptedTeleportSequence = 0;
	bool bLastCompleteInWorld = false;
	FPresentationSourceEpochV1 ObservationSourceEpoch;
	uint64 ObservationSourceFrameIndex = 0;
	double SourceObservationTimeSeconds = 0.0;
};
