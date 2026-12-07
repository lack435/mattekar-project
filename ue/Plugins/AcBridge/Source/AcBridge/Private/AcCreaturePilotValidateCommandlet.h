#pragma once

#include "Commandlets/Commandlet.h"
#include "AcCreaturePilotValidateCommandlet.generated.h"

/** Parse an independent deliverable without opening any Local archive or saving assets. */
UCLASS()
class UAcCreaturePilotValidateCommandlet final : public UCommandlet
{
	GENERATED_BODY()
public:
	UAcCreaturePilotValidateCommandlet();
	int32 Main(const FString& Params) override;
};
