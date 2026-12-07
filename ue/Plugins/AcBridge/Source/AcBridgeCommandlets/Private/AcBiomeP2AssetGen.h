#pragma once

#include "Commandlets/Commandlet.h"

#include "AcBiomeP2AssetGen.generated.h"

UCLASS()
class UAcBiomeP2AssetGenCommandlet final : public UCommandlet
{
	GENERATED_BODY()

public:
	int32 Main(const FString& Params) override;
};
