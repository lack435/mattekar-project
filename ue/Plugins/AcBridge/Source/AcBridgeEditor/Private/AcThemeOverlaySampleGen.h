#pragma once

#include "CoreMinimal.h"
#include "Commandlets/Commandlet.h"
#include "AcThemeOverlaySampleGen.generated.h"

/**
 * Generate the sample mod's theme overlay (ADR 0046 P3-12): /AcSampleUiMod/UI/DA_AcSampleThemeOverlay,
 * a verdigris accent over the shipped theme. It is an authoring reference, not listed in shipped
 * config. Run: -run=AcThemeOverlaySampleGen.
 */
UCLASS()
class UAcThemeOverlaySampleGenCommandlet : public UCommandlet
{
	GENERATED_BODY()

public:
	virtual int32 Main(const FString& Params) override;
};
