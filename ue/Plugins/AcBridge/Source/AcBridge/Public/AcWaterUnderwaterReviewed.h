#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "AcWaterUnderwaterReviewed.generated.h"

/**
 * One reviewed water body approved for the ADR 0031 P4A underwater base-boundary pass. A body is
 * eligible only after an art review confirms it is bridge/building-free (section 8). The body id
 * is the 64-hex-character `FMattekarWaterBodyId` digest; the reviewer/reason/revision fields are
 * the required review provenance.
 */
USTRUCT(BlueprintType)
struct FAcWaterUnderwaterReviewedBody
{
	GENERATED_BODY()

	/** 64-character lowercase hex of the 32-byte body id digest. */
	UPROPERTY(EditAnywhere, Category = "Water|Underwater")
	FString BodyIdHex;

	UPROPERTY(EditAnywhere, Category = "Water|Underwater")
	FString Reviewer;

	UPROPERTY(EditAnywhere, Category = "Water|Underwater")
	FString Reason;

	UPROPERTY(EditAnywhere, Category = "Water|Underwater")
	FString Revision;
};

/**
 * Fail-closed allowlist of reviewed bridge/building-free bodies for the ADR 0031 P4A underwater
 * pass. An absent/empty asset means the pass never enables. Broad per-region bridge certification
 * is a P5 mechanism; P4A seeds only the reviewed reference bodies.
 */
UCLASS(BlueprintType)
class ACBRIDGE_API UAcWaterUnderwaterReviewed final : public UDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category = "Water|Underwater")
	TArray<FAcWaterUnderwaterReviewedBody> ReviewedBodies;
};
