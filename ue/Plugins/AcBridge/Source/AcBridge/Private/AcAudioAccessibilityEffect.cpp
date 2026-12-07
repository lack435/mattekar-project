#include "AcAudioAccessibilityEffect.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AcAudioAccessibilityEffect)

void AcAudioAccessibility::ProcessInterleavedBuffer(
	const float* Input,
	float* Output,
	int32 NumFrames,
	int32 NumChannels,
	float SampleRate,
	bool bMonoDownmix,
	bool bReducedDynamics,
	float& Envelope)
{
	const int32 NumSamples = NumFrames * NumChannels;
	if (Input == nullptr || Output == nullptr || NumSamples <= 0)
	{
		return;
	}
	if (!bMonoDownmix && !bReducedDynamics)
	{
		FMemory::Memcpy(Output, Input, NumSamples * sizeof(float));
		return;
	}

	SampleRate = FMath::Max(SampleRate, 1.0f);
	const float Attack = FMath::Exp(-1.0f / (0.010f * SampleRate));
	const float Release = FMath::Exp(-1.0f / (0.150f * SampleRate));
	constexpr float ThresholdDb = -24.0f;
	constexpr float Ratio = 4.0f;
	constexpr float MakeupDb = 4.0f;
	constexpr float MinimumLevel = 0.000001f;
	constexpr int32 LfeChannelIndex = 3;
	const bool bHasLfe = NumChannels >= 6;

	for (int32 Frame = 0; Frame < NumFrames; ++Frame)
	{
		const int32 Base = Frame * NumChannels;
		float Mono = 0.0f;
		if (bMonoDownmix)
		{
			int32 ContributingChannels = 0;
			for (int32 Channel = 0; Channel < NumChannels; ++Channel)
			{
				if (!bHasLfe || Channel != LfeChannelIndex)
				{
					Mono += Input[Base + Channel];
					++ContributingChannels;
				}
			}
			Mono /= static_cast<float>(FMath::Max(ContributingChannels, 1));
		}

		float Peak = 0.0f;
		for (int32 Channel = 0; Channel < NumChannels; ++Channel)
		{
			const bool bLfe = bHasLfe && Channel == LfeChannelIndex;
			if (bLfe)
			{
				continue;
			}
			const float Sample = bMonoDownmix && !bLfe ? Mono : Input[Base + Channel];
			Peak = FMath::Max(Peak, FMath::Abs(Sample));
		}

		float Gain = 1.0f;
		if (bReducedDynamics)
		{
			const float Coefficient = Peak > Envelope ? Attack : Release;
			Envelope = Coefficient * Envelope + (1.0f - Coefficient) * Peak;
			if (Envelope < MinimumLevel)
			{
				Envelope = 0.0f;
			}
			else
			{
				const float InputDb = 20.0f * FMath::LogX(10.0f, Envelope);
				const float CompressedDb = InputDb > ThresholdDb
					? ThresholdDb + (InputDb - ThresholdDb) / Ratio
					: InputDb;
				Gain = FMath::Pow(10.0f,
					(CompressedDb - InputDb + MakeupDb) / 20.0f);
			}
		}

		for (int32 Channel = 0; Channel < NumChannels; ++Channel)
		{
			const bool bLfe = bHasLfe && Channel == LfeChannelIndex;
			const float Sample = bMonoDownmix && !bLfe ? Mono : Input[Base + Channel];
			const float Processed = Sample * Gain;
			Output[Base + Channel] = bReducedDynamics
				? FMath::Clamp(Processed, -1.0f, 1.0f)
				: Processed;
		}
	}
}

void FAcAudioAccessibility::Init(const FSoundEffectSubmixInitData& InInitData)
{
	SampleRate = FMath::Max(InInitData.SampleRate, 1.0f);
	Envelope = 0.0f;
}

void FAcAudioAccessibility::OnPresetChanged()
{
	GET_EFFECT_SETTINGS(AcAudioAccessibility);
	bMonoDownmix = Settings.bMonoDownmix;
	bReducedDynamics = Settings.bReducedDynamics;
	if (!bReducedDynamics)
	{
		Envelope = 0.0f;
	}
}

void FAcAudioAccessibility::OnProcessAudio(
	const FSoundEffectSubmixInputData& InData,
	FSoundEffectSubmixOutputData& OutData)
{
	const Audio::FAlignedFloatBuffer& Input = *InData.AudioBuffer;
	Audio::FAlignedFloatBuffer& Output = *OutData.AudioBuffer;
	const int32 NumChannels = InData.NumChannels;
	if (Input.IsEmpty())
	{
		if (!Output.IsEmpty())
		{
			FMemory::Memzero(Output.GetData(), Output.Num() * sizeof(float));
		}
		return;
	}
	const int32 RequiredSamples = InData.NumFrames * NumChannels;
	if (NumChannels <= 0 || InData.NumFrames <= 0 || RequiredSamples > Input.Num() ||
		RequiredSamples > Output.Num())
	{
		const int32 CopySamples = FMath::Min(Input.Num(), Output.Num());
		if (CopySamples > 0)
		{
			FMemory::Memcpy(Output.GetData(), Input.GetData(), CopySamples * sizeof(float));
		}
		if (Output.Num() > CopySamples)
		{
			FMemory::Memzero(Output.GetData() + CopySamples,
				(Output.Num() - CopySamples) * sizeof(float));
		}
		return;
	}
	AcAudioAccessibility::ProcessInterleavedBuffer(Input.GetData(), Output.GetData(),
		InData.NumFrames, NumChannels, SampleRate, bMonoDownmix, bReducedDynamics, Envelope);
}

void UAcAudioAccessibilityPreset::SetSettings(
	const FAcAudioAccessibilitySettings& InSettings)
{
	Settings = InSettings;
	UpdateSettings(InSettings);
}
