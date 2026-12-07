#pragma once

#include "Sound/SoundWaveProcedural.h"

#include "AcAudioConformanceSoundWave.generated.h"

/** Float procedural source used only by the deterministic ADR 0025 capture commandlet. */
UCLASS()
class UAcAudioConformanceSoundWave final : public USoundWaveProcedural
{
	GENERATED_BODY()

public:
	virtual Audio::EAudioMixerStreamDataFormat::Type GetGeneratedPCMDataFormat() const override
	{
		return Audio::EAudioMixerStreamDataFormat::Float;
	}
};
