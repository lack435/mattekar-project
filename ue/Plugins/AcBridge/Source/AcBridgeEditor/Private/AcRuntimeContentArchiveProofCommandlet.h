#pragma once

#include "Commandlets/Commandlet.h"

#include "AcRuntimeContentArchiveProofCommandlet.generated.h"

/** DAT-independent commandlet entry point for the editorless archive runtime proof. */
UCLASS()
class UAcRuntimeContentArchiveProofCommandlet final : public UCommandlet
{
	GENERATED_BODY()

public:
	virtual int32 Main(const FString& Params) override;
};
