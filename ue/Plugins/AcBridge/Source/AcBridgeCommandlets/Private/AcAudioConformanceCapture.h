#pragma once

#include "Commandlets/Commandlet.h"
#include "Sound/SoundWaveProcedural.h"

#include "AcAudioConformanceSoundWave.h"

#include "AcAudioConformanceCapture.generated.h"

/** Render a frozen ADR 0025 section-7 fixture through UE's non-realtime mixer. */
UCLASS()
class UAcAudioConformanceCaptureCommandlet final : public UCommandlet
{
	GENERATED_BODY()

public:
	virtual int32 Main(const FString& Params) override;
};
