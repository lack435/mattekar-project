#pragma once

#include "CoreMinimal.h"
#include "Sound/SoundGenerator.h"
#include "Sound/SoundWaveProcedural.h"

#include "AcRuntimeSound.generated.h"

/** Decoded ACWV runtime-sound record: interleaved signed-16-bit PCM plus its format. */
struct FAcRuntimeSoundData
{
	int32 SampleRate = 0;
	int32 NumChannels = 0;
	int32 FrameCount = 0;
	uint32 WaveId = 0;
	TArray<int16> Pcm; // interleaved, length == FrameCount * NumChannels
};

/** Whether a runtime wave plays once or repeats its whole buffer until stopped. */
enum class EAcRuntimeSoundPlayback : uint8
{
	OneShot,
	Loop,
};

/** Strict decoder for the ACWV payload (kind 6) inside an ACARCH01 archive. */
class FAcRuntimeSound
{
public:
	static bool Decode(const TArray<uint8>& Payload, FAcRuntimeSoundData& Out, FString& OutError);
};

/**
 * A per-playback sound generator that reads one shared, immutable int16 PCM buffer through its own
 * cursor, converting to float on demand. Each active voice owns an independent generator, so the
 * same wave can be triggered by many concurrent emitters -- the property the base USoundWaveProcedural
 * QueueAudio FIFO cannot provide, because that queue is consumed as it plays.
 */
class FAcRuntimeSoundGenerator : public ISoundGenerator
{
public:
	FAcRuntimeSoundGenerator(
		TSharedRef<const TArray<int16>, ESPMode::ThreadSafe> InPcm, int32 InNumChannels,
		EAcRuntimeSoundPlayback InPlayback = EAcRuntimeSoundPlayback::OneShot)
		: Pcm(MoveTemp(InPcm)), NumChannels(InNumChannels), Playback(InPlayback)
	{
	}

	virtual int32 OnGenerateAudio(float* OutAudio, int32 NumSamples) override
	{
		const TArray<int16>& Buffer = *Pcm;
		int32 Written = 0;
		while (Written < NumSamples)
		{
			if (Cursor >= Buffer.Num())
			{
				// A loop's buffer is authored to join end to start, so wrapping is seamless.
				if (Playback != EAcRuntimeSoundPlayback::Loop || Buffer.IsEmpty())
				{
					break;
				}
				Cursor = 0;
			}
			OutAudio[Written++] = static_cast<float>(Buffer[Cursor++]) / 32768.0f;
		}
		return Written; // fewer than NumSamples at a one-shot's tail; 0 once drained -> the source finishes
	}

	virtual int32 GetNumChannels() const override { return NumChannels; }
	virtual bool IsFinished() const override
	{
		return Playback != EAcRuntimeSoundPlayback::Loop && Cursor >= Pcm->Num();
	}

private:
	TSharedRef<const TArray<int16>, ESPMode::ThreadSafe> Pcm;
	int32 NumChannels = 0;
	int32 Cursor = 0;
	EAcRuntimeSoundPlayback Playback = EAcRuntimeSoundPlayback::OneShot;
};

/**
 * A runtime USoundWave built from an ACWV record with no cooked asset. It owns the full decoded PCM
 * once and hands each playback instance an independent FAcRuntimeSoundGenerator cursor over that
 * shared buffer, so it is re-triggerable by concurrent voices. bProcedural is inherited true from
 * USoundWaveProcedural, so the audio mixer routes playback through CreateSoundGenerator (it prefers a
 * non-null generator over the legacy GeneratePCMData/QueueAudio path); the base FIFO is never used.
 */
UCLASS()
class UAcRuntimeSoundWave final : public USoundWaveProcedural
{
	GENERATED_BODY()

public:
	void InitializeFromRuntimeData(const FAcRuntimeSoundData& Data,
		EAcRuntimeSoundPlayback InPlayback = EAcRuntimeSoundPlayback::OneShot);
	virtual ISoundGeneratorPtr CreateSoundGenerator(
		const FSoundGeneratorInitParams& InParams) override;

	int32 GetRuntimeChannels() const { return NumChannels; }
	int32 GetRuntimeFrameCount() const
	{
		return Pcm.IsValid() && NumChannels > 0 ? Pcm->Num() / NumChannels : 0;
	}
	TSharedPtr<const TArray<int16>, ESPMode::ThreadSafe> GetRuntimePcm() const { return Pcm; }

private:
	TSharedPtr<const TArray<int16>, ESPMode::ThreadSafe> Pcm;
	EAcRuntimeSoundPlayback Playback = EAcRuntimeSoundPlayback::OneShot;
};
