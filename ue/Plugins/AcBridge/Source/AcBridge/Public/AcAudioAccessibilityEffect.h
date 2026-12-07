#pragma once

#include "CoreMinimal.h"
#include "Sound/SoundEffectSubmix.h"
#include "AcAudioAccessibilityEffect.generated.h"

/** Master-route processing shared by every Mattekar audio bus. */
USTRUCT(BlueprintType)
struct ACBRIDGE_API FAcAudioAccessibilitySettings
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mattekar|Audio")
	bool bMonoDownmix = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mattekar|Audio")
	bool bReducedDynamics = false;
};

namespace AcAudioAccessibility
{
	/** Pure interleaved-buffer processor shared by the realtime effect and automation tests. */
	ACBRIDGE_API void ProcessInterleavedBuffer(
		const float* Input,
		float* Output,
		int32 NumFrames,
		int32 NumChannels,
		float SampleRate,
		bool bMonoDownmix,
		bool bReducedDynamics,
		float& Envelope);
}

class FAcAudioAccessibility final : public FSoundEffectSubmix
{
public:
	virtual void Init(const FSoundEffectSubmixInitData& InInitData) override;
	virtual void OnPresetChanged() override;
	virtual void OnProcessAudio(
		const FSoundEffectSubmixInputData& InData,
		FSoundEffectSubmixOutputData& OutData) override;

private:
	float SampleRate = 48000.0f;
	float Envelope = 0.0f;
	bool bMonoDownmix = false;
	bool bReducedDynamics = false;
};

UCLASS()
class ACBRIDGE_API UAcAudioAccessibilityPreset final : public USoundEffectSubmixPreset
{
	GENERATED_BODY()

public:
	EFFECT_PRESET_METHODS(AcAudioAccessibility)

	UFUNCTION(BlueprintCallable, Category = "Mattekar|Audio")
	void SetSettings(const FAcAudioAccessibilitySettings& InSettings);

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mattekar|Audio",
		meta = (ShowOnlyInnerProperties))
	FAcAudioAccessibilitySettings Settings;
};
