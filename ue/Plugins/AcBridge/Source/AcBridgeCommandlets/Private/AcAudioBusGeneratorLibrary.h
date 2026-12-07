#pragma once

#include "Kismet/BlueprintFunctionLibrary.h"
#include "AcAudioBusGeneratorLibrary.generated.h"

/**
 * Editor-callable generator for the ADR 0025 P3 Mattekar audio graph:
 *   - the bus USoundClass hierarchy (Mattekar Effects, the Master Volume, -> every bus) + a
 *     USoundSubmix graph (Music and OriginalView their own roots), saved under /Game/Mattekar/Audio;
 *   - the DID -> USoundWave registry (UAcSoundRegistry) populated from the P1 sound_assets.json.
 *
 * Authored assets are committed and cooked via a DirectoriesToAlwaysCook rule. Run in a LIVE editor
 * with `py ue/Tools/create_audio_buses.py` (the pythonscript commandlet is unreliable), mirroring
 * the ADR 0015 weather-Niagara generator. Idempotent: it reloads + rewrites existing assets.
 */
UCLASS()
class ACBRIDGECOMMANDLETS_API UAcAudioBusGeneratorLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()
public:
	/** Returns 0 on success, nonzero on failure. */
	UFUNCTION(BlueprintCallable, CallInEditor, Category = "Mattekar|Audio")
	static int32 Generate();
};
