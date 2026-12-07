#pragma once

#include "Kismet/BlueprintFunctionLibrary.h"
#include "AcWeatherNiagaraGeneratorLibrary.generated.h"

/** Editor callable generator for the project-owned ADR 0015 P7 precipitation systems. */
UCLASS()
class ACBRIDGECOMMANDLETS_API UAcWeatherNiagaraGeneratorLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	UFUNCTION(BlueprintCallable, CallInEditor, Category = "Mattekar|Weather")
	static int32 Generate(bool bRainOnly = false);

	/** Regenerate ambient dust/ash and their shared material for live calibration. */
	UFUNCTION(BlueprintCallable, CallInEditor, Category = "Mattekar|Weather")
	static int32 GenerateClimateParticles();

	/** Regenerate snowfall and its sprite material without resaving other fields. */
	UFUNCTION(BlueprintCallable, CallInEditor, Category = "Mattekar|Weather")
	static int32 GenerateSnowParticles();

	/** Generate the ADR 0029 P3C footstep contact-burst systems and their sprite material without
	 *  resaving weather fields. */
	UFUNCTION(BlueprintCallable, CallInEditor, Category = "Mattekar|Environment")
	static int32 GenerateEnvironmentalContacts();
};
