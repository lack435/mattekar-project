#include "AcAudioAccessibilityEffect.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcAudioAccessibilityEffectTest,
	"Mattekar.Audio.AccessibilityEffect",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcAudioAccessibilityEffectTest::RunTest(const FString& Parameters)
{
	{
		const float Input[] = {1.5f, -1.25f};
		float Output[] = {0.0f, 0.0f};
		float Envelope = 0.0f;
		AcAudioAccessibility::ProcessInterleavedBuffer(
			Input, Output, 1, 2, 48000.0f, false, false, Envelope);
		TestEqual(TEXT("disabled processing preserves hot left sample"), Output[0], Input[0]);
		TestEqual(TEXT("disabled processing preserves hot right sample"), Output[1], Input[1]);
	}

	{
		const float Input[] = {1.0f, 3.0f};
		float Output[] = {0.0f, 0.0f};
		float Envelope = 0.0f;
		AcAudioAccessibility::ProcessInterleavedBuffer(
			Input, Output, 1, 2, 48000.0f, true, false, Envelope);
		TestEqual(TEXT("stereo mono left is average"), Output[0], 2.0f);
		TestEqual(TEXT("stereo mono right is average"), Output[1], 2.0f);
	}

	{
		// UE surround order reserves channel 3 for LFE. It must neither contribute to the
		// fold nor be replaced by the fold: [1,2,3,LFE=60,4,5] -> non-LFE average 3.
		const float Input[] = {1.0f, 2.0f, 3.0f, 60.0f, 4.0f, 5.0f};
		float Output[] = {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
		float Envelope = 0.0f;
		AcAudioAccessibility::ProcessInterleavedBuffer(
			Input, Output, 1, 6, 48000.0f, true, false, Envelope);
		for (int32 Channel = 0; Channel < 6; ++Channel)
		{
			TestEqual(TEXT("surround mono preserves channel role"), Output[Channel],
				Channel == 3 ? 60.0f : 3.0f);
		}
	}

	{
		const float Input[] = {2.0f, -2.0f};
		float Output[] = {0.0f, 0.0f};
		float Envelope = 0.0f;
		AcAudioAccessibility::ProcessInterleavedBuffer(
			Input, Output, 1, 2, 48000.0f, false, true, Envelope);
		TestTrue(TEXT("reduced dynamics limits positive output"), Output[0] <= 1.0f);
		TestTrue(TEXT("reduced dynamics limits negative output"), Output[1] >= -1.0f);

		const float Silence[] = {0.0f, 0.0f};
		Envelope = 0.0000001f;
		AcAudioAccessibility::ProcessInterleavedBuffer(
			Silence, Output, 1, 2, 48000.0f, false, true, Envelope);
		TestEqual(TEXT("sub-threshold envelope flushes to zero"), Envelope, 0.0f);
	}

	{
		constexpr int32 NumFrames = 1024;
		constexpr int32 NumChannels = 6;
		TArray<float> Input;
		TArray<float> Output;
		Input.SetNumUninitialized(NumFrames * NumChannels);
		Output.SetNumZeroed(NumFrames * NumChannels);
		for (int32 Frame = 0; Frame < NumFrames; ++Frame)
		{
			for (int32 Channel = 0; Channel < NumChannels; ++Channel)
			{
				Input[Frame * NumChannels + Channel] = Channel == 3 ? 1.0f : 0.1f;
			}
		}
		float Envelope = 0.0f;
		AcAudioAccessibility::ProcessInterleavedBuffer(Input.GetData(), Output.GetData(),
			NumFrames, NumChannels, 48000.0f, true, true, Envelope);
		const int32 LastBase = (NumFrames - 1) * NumChannels;
		TestTrue(TEXT("combined mode detector ignores sustained LFE"),
			Output[LastBase] > 0.1f);
		TestEqual(TEXT("combined mode preserves equal full-range channels"),
			Output[LastBase], Output[LastBase + 5]);
	}

	{
		FAcAudioAccessibility Effect;
		Audio::FAlignedFloatBuffer EmptyInput;
		Audio::FAlignedFloatBuffer StaleOutput;
		StaleOutput.Init(0.75f, 2);
		FSoundEffectSubmixInputData InputData;
		InputData.AudioBuffer = &EmptyInput;
		InputData.NumFrames = 1;
		InputData.NumChannels = 2;
		FSoundEffectSubmixOutputData OutputData{&StaleOutput, 2};
		Effect.OnProcessAudio(InputData, OutputData);
		TestEqual(TEXT("empty input clears stale left output"), StaleOutput[0], 0.0f);
		TestEqual(TEXT("empty input clears stale right output"), StaleOutput[1], 0.0f);

		Audio::FAlignedFloatBuffer ShortInput;
		ShortInput.Add(0.25f);
		StaleOutput.Init(0.75f, 4);
		InputData.AudioBuffer = &ShortInput;
		InputData.NumFrames = 2;
		Effect.OnProcessAudio(InputData, OutputData);
		TestEqual(TEXT("short input copies its available sample"), StaleOutput[0], 0.25f);
		for (int32 Index = 1; Index < StaleOutput.Num(); ++Index)
		{
			TestEqual(TEXT("short input clears the stale output tail"),
				StaleOutput[Index], 0.0f);
		}
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
