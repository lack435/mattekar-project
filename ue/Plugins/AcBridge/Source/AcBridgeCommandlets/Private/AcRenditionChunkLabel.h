#pragma once

#include "Commandlets/Commandlet.h"

#include "AcRenditionChunkLabel.generated.h"

/** Writes the exact P4 Local catalog selection as soft references without loading assets. */
UCLASS()
class UAcRenditionChunkLabelCommandlet final : public UCommandlet
{
	GENERATED_BODY()

public:
	virtual int32 Main(const FString& Params) override;
};
