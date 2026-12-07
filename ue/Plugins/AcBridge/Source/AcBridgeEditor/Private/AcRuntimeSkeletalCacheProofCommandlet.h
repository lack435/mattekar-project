#pragma once

#include "Commandlets/Commandlet.h"

#include "AcRuntimeSkeletalCacheProofCommandlet.generated.h"

/** Executed lifecycle, budget, eviction, and cancellation proof for the editorless skeletal cache. */
UCLASS()
class UAcRuntimeSkeletalCacheProofCommandlet final : public UCommandlet
{
	GENERATED_BODY()

public:
	virtual int32 Main(const FString& Params) override;
};
