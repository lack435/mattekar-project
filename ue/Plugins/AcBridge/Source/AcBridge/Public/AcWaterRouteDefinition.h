#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "AcWaterRouteDefinition.generated.h"

/** Minimal authored identity for an ADR 0031 dedicated-water route. Geometry and ownership
 * remain in ACWT/ACWM; this asset intentionally carries no gameplay or collision authority. */
UCLASS(BlueprintType)
class ACBRIDGE_API UAcWaterRouteDefinition final : public UDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Water")
	FName RouteId = TEXT("managed-exterior-type-10");

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Water")
	uint8 Rendition = 1;
};
