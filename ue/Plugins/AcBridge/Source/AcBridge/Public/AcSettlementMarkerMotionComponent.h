#pragma once

#include "Components/ActorComponent.h"
#include "AcPresentationFrame.h"
#include "AcSettlementMarkerMotionComponent.generated.h"

class UMeshComponent;
class UStaticMeshComponent;

/** The authored marker figure follows the client's default-loop cursor; its footing stays static. */
UCLASS(Transient)
class ACBRIDGE_API UAcSettlementMarkerMotionComponent final : public UActorComponent
{
	GENERATED_BODY()

public:
	UAcSettlementMarkerMotionComponent();
	static UAcSettlementMarkerMotionComponent* Attach(UMeshComponent& Source,
		UStaticMeshComponent& Figure, float AuthoredFootHeightCentimeters);
	void TickComponent(float DeltaTime, ELevelTick TickType,
		FActorComponentTickFunction* ThisTickFunction) override;

private:
	bool LoadMotion(float AuthoredFootHeightCentimeters);
	bool SampleMotion(const AcObject& Object, FTransform& OutMotion) const;
	const FAcAnimatedObjectPresentationFrameV1* ResolveSource(const FAcCoherentPresentationFrameV1& Frame,
		const FVector& SourceLocation, const FIntVector& WorldOrigin);
	void UpdateFigure();
	TWeakObjectPtr<UMeshComponent> Source;
	TWeakObjectPtr<UStaticMeshComponent> Figure;
	TArray<FTransform> MotionFrames;
	FPresentationSourceEpochV1 SourceEpoch;
	uint32 ObjectId = 0;
	uint64 ObjectEpoch = 0;
	FTransform LastTransform = FTransform::Identity;
	bool bHasTransform = false;
	friend class FAcSettlementMarkerMotionTest;
};
