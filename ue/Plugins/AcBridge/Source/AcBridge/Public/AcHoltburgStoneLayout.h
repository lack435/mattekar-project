#pragma once
#include "Engine/DataAsset.h"
#include "AcHoltburgStoneLayout.generated.h"

/** Product-side terrain fitting of the promoted original moss stone. */
UCLASS(BlueprintType)
class ACBRIDGE_API UAcHoltburgStoneLayout final : public UDataAsset
{
    GENERATED_BODY()
public:
    UPROPERTY(EditAnywhere) TArray<FTransform> Instances;
};
