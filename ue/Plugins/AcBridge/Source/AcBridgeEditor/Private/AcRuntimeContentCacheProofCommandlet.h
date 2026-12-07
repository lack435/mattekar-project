#pragma once

#include "Commandlets/Commandlet.h"

#include "AcRuntimeContentCacheProofCommandlet.generated.h"

/** Executed lifecycle, budget, eviction, and cancellation proof for the editorless cache. */
UCLASS()
class UAcRuntimeContentCacheProofCommandlet final : public UCommandlet
{
	GENERATED_BODY()

public:
	virtual int32 Main(const FString& Params) override;
};
