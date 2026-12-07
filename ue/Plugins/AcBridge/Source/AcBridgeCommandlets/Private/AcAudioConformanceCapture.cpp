#include "AcAudioConformanceCapture.h"

#include "AcFaithfulVoiceRing.h"
#include "AcFaithfulMix.h"
#include "Audio.h"
#include "AudioDevice.h"
#include "AudioDeviceHandle.h"
#include "AudioDeviceManager.h"
#include "AudioMixerDevice.h"
#include "AudioMixerPlatformNonRealtime.h"
#include "AudioThread.h"
#include "Components/AudioComponent.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "EditorFramework/AssetImportData.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "ISubmixBufferListener.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "SoundFileIO/SoundFileIO.h"
#include "Sound/SoundClass.h"
#include "Sound/SoundSubmix.h"
#include "Sound/SoundWave.h"
#include "UObject/GarbageCollection.h"
#include "UObject/StrongObjectPtr.h"

#include <openssl/sha.h>

#include UE_INLINE_GENERATED_CPP_BY_NAME(AcAudioConformanceCapture)

DEFINE_LOG_CATEGORY_STATIC(LogAcAudioConformance, Log, All);

namespace
{
	constexpr int32 kExpectedCases = 24 * 3 * 3 * 3;
	constexpr float kOnsetFloor = 0.00031622777f;
	constexpr const TCHAR* kContractSchema = TEXT("mattekar.audio-conformance.v1");
	constexpr const TCHAR* kCaptureSchema = TEXT("mattekar.audio-conformance-capture.v2");
	constexpr const TCHAR* kPresentationPath = TEXT("shipped-faithful-built-in-panner-model-v2");
	constexpr const TCHAR* kFrozenContractSha256 =
		TEXT("ae01f25426b152fe8c6a794c60cb52627a6bf5d5ec35834f3d27255eaaea1385");
	constexpr const TCHAR* kOriginalViewClassPath =
		TEXT("/Game/Mattekar/Audio/SC_AcOriginalView.SC_AcOriginalView");

	struct FVoiceSpec
	{
		uint32 Did = 0;
		int32 Pan = 0;
		int32 Gain = 0;
		float RingPriority = 0.0f;
		int32 StartFrame = 0;
		int32 Order = 0;
	};

	struct FCaseSpec
	{
		FString Id;
		FString Artifact;
		int32 CaptureFrames = 0;
		TArray<FVoiceSpec> Voices;
	};

	struct FContract
	{
		int32 SampleRate = 0;
		int32 Channels = 0;
		int32 QuantumFrames = 0;
		TMap<uint32, FString> SourceWavSha256;
		TArray<FCaseSpec> Cases;
	};

	struct FSourcePcm
	{
		int32 SampleRate = 0;
		int32 Channels = 0;
		TArray<int16> Samples;
	};

	class FConformanceSubmixListener final : public ISubmixBufferListener
	{
	public:
		virtual void OnNewSubmixBuffer(const USoundSubmix*, float* AudioData,
			int32 NumSamples, int32 NumChannels, const int32 SampleRate, double) override
		{
			FScopeLock Lock(&Mutex);
			if (Channels == 0)
			{
				Channels = NumChannels;
				Rate = SampleRate;
				ChannelPeaks.Init(0.0f, NumChannels);
			}
			else if (Channels != NumChannels || Rate != SampleRate)
			{
				bFormatChanged = true;
			}
			for (int32 Index = 0; Index < NumSamples; ++Index)
			{
				const float Sample = AudioData[Index];
				if (!FMath::IsFinite(Sample))
				{
					++NonFiniteSamples;
				}
				else
				{
					Peak = FMath::Max(Peak, FMath::Abs(Sample));
					if (ChannelPeaks.IsValidIndex(Index % NumChannels))
					{
						ChannelPeaks[Index % NumChannels] = FMath::Max(
							ChannelPeaks[Index % NumChannels], FMath::Abs(Sample));
					}
				}
			}
			Samples.Append(AudioData, NumSamples);
		}

		virtual bool IsRenderingAudio() const override
		{
			return true;
		}

		virtual const FString& GetListenerName() const override
		{
			return Name;
		}

		void Snapshot(TArray<float>& OutSamples, int32& OutChannels, int32& OutRate,
			float& OutPeak, TArray<float>& OutChannelPeaks, uint64& OutNonFinite,
			bool& OutFormatChanged) const
		{
			FScopeLock Lock(&Mutex);
			OutSamples = Samples;
			OutChannels = Channels;
			OutRate = Rate;
			OutPeak = Peak;
			OutChannelPeaks = ChannelPeaks;
			OutNonFinite = NonFiniteSamples;
			OutFormatChanged = bFormatChanged;
		}

		void Reset()
		{
			FScopeLock Lock(&Mutex);
			Samples.Reset();
			Channels = 0;
			Rate = 0;
			Peak = 0.0f;
			ChannelPeaks.Reset();
			NonFiniteSamples = 0;
			bFormatChanged = false;
		}

	private:
		const FString Name = TEXT("AcAudioConformanceCapture");
		mutable FCriticalSection Mutex;
		TArray<float> Samples;
		int32 Channels = 0;
		int32 Rate = 0;
		float Peak = 0.0f;
		TArray<float> ChannelPeaks;
		uint64 NonFiniteSamples = 0;
		bool bFormatChanged = false;
	};

	bool ParseDid(const FString& Text, uint32& OutDid)
	{
		if (Text.Len() != 10 || !Text.StartsWith(TEXT("0x0A")))
		{
			return false;
		}
		for (int32 Index = 2; Index < Text.Len(); ++Index)
		{
			const TCHAR C = Text[Index];
			if (!((C >= '0' && C <= '9') || (C >= 'A' && C <= 'F')))
			{
				return false;
			}
		}
		OutDid = static_cast<uint32>(FCString::Strtoui64(*Text.RightChop(2), nullptr, 16));
		return (OutDid >> 24) == 0x0Au;
	}

	bool IsLowerSha256(const FString& Value)
	{
		if (Value.Len() != 64)
		{
			return false;
		}
		for (const TCHAR Character : Value)
		{
			if (!FChar::IsDigit(Character) && (Character < TEXT('a') || Character > TEXT('f')))
			{
				return false;
			}
		}
		return true;
	}

	bool ReadRequiredInt(const TSharedPtr<FJsonObject>& Object, const TCHAR* Name, int32& Out)
	{
		double Number = 0.0;
		if (!Object.IsValid() || !Object->TryGetNumberField(Name, Number)
			|| !FMath::IsFinite(Number) || Number != FMath::TruncToDouble(Number)
			|| Number < static_cast<double>(MIN_int32) || Number > static_cast<double>(MAX_int32))
		{
			return false;
		}
		Out = static_cast<int32>(Number);
		return true;
	}

	bool ReadRequiredFloat(const TSharedPtr<FJsonObject>& Object, const TCHAR* Name, float& Out)
	{
		double Number = 0.0;
		if (!Object.IsValid() || !Object->TryGetNumberField(Name, Number) || !FMath::IsFinite(Number))
		{
			return false;
		}
		Out = static_cast<float>(Number);
		return FMath::IsFinite(Out);
	}

	bool IsSafeArtifactPath(const FString& Path)
	{
		return !Path.IsEmpty() && FPaths::IsRelative(Path) && Path.EndsWith(TEXT(".f32le"))
			&& !Path.Contains(TEXT("..")) && !Path.Contains(TEXT(":"))
			&& !Path.StartsWith(TEXT("/")) && !Path.StartsWith(TEXT("\\"));
	}

	bool IsSafeCaseId(const FString& Id)
	{
		if (Id.IsEmpty())
		{
			return false;
		}
		for (const TCHAR C : Id)
		{
			if (!FChar::IsAlnum(C) && C != '_' && C != '-' && C != '.')
			{
				return false;
			}
		}
		return true;
	}

	bool LoadContract(const FString& Path, FContract& Out, FString& Error)
	{
		TArray<uint8> ContractBytes;
		uint8 ContractDigest[SHA256_DIGEST_LENGTH];
		if (!FFileHelper::LoadFileToArray(ContractBytes, *Path) || ContractBytes.IsEmpty()
			|| SHA256(ContractBytes.GetData(), static_cast<size_t>(ContractBytes.Num()),
				ContractDigest) == nullptr
			|| BytesToHex(ContractDigest, SHA256_DIGEST_LENGTH).ToLower()
				!= kFrozenContractSha256)
		{
			Error = FString::Printf(
				TEXT("formal capture requires frozen contract SHA-256 %s"), kFrozenContractSha256);
			return false;
		}
		ContractBytes.Add(0);
		const FString Text = UTF8_TO_TCHAR(
			reinterpret_cast<const ANSICHAR*>(ContractBytes.GetData()));
		TSharedPtr<FJsonObject> Root;
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Text);
		FString Schema;
		if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid()
			|| !Root->TryGetStringField(TEXT("schema"), Schema) || Schema != kContractSchema)
		{
			Error = TEXT("malformed or unsupported contract schema");
			return false;
		}

		const TSharedPtr<FJsonObject>* ConditionsPtr = nullptr;
		if (!Root->TryGetObjectField(TEXT("conditions"), ConditionsPtr) || ConditionsPtr == nullptr
			|| !ReadRequiredInt(*ConditionsPtr, TEXT("sample_rate"), Out.SampleRate)
			|| !ReadRequiredInt(*ConditionsPtr, TEXT("channels"), Out.Channels)
			|| !ReadRequiredInt(*ConditionsPtr, TEXT("render_quantum_frames"), Out.QuantumFrames))
		{
			Error = TEXT("contract conditions are incomplete");
			return false;
		}
		bool bSystemEffects = true;
		bool bSpatialProcessing = true;
		bool bNormalization = true;
		FString SampleFormat;
		FString ChannelLayout;
		if (!(*ConditionsPtr)->TryGetBoolField(TEXT("system_effects"), bSystemEffects)
			|| !(*ConditionsPtr)->TryGetBoolField(TEXT("spatial_processing"), bSpatialProcessing)
			|| !(*ConditionsPtr)->TryGetBoolField(TEXT("normalization"), bNormalization)
			|| !(*ConditionsPtr)->TryGetStringField(TEXT("sample_format"), SampleFormat)
			|| !(*ConditionsPtr)->TryGetStringField(TEXT("channel_layout"), ChannelLayout)
			|| bSystemEffects || bSpatialProcessing || bNormalization
			|| SampleFormat != TEXT("float32le") || ChannelLayout != TEXT("stereo-fl-fr"))
		{
			Error = TEXT("contract requires dry, unnormalized stereo float32 capture");
			return false;
		}
		const TArray<TSharedPtr<FJsonValue>>* Corpus = nullptr;
		if (!Root->TryGetArrayField(TEXT("corpus"), Corpus) || Corpus == nullptr || Corpus->Num() != 24)
		{
			Error = TEXT("contract corpus must contain exactly 24 DIDs");
			return false;
		}
		TSet<uint32> CorpusDids;
		for (int32 CorpusIndex = 0; CorpusIndex < Corpus->Num(); ++CorpusIndex)
		{
			FString DidText;
			uint32 Did = 0;
			if (!(*Corpus)[CorpusIndex].IsValid() || !(*Corpus)[CorpusIndex]->TryGetString(DidText)
				|| !ParseDid(DidText, Did) || CorpusDids.Contains(Did))
			{
				Error = FString::Printf(TEXT("invalid corpus DID at index %d"), CorpusIndex);
				return false;
			}
			CorpusDids.Add(Did);
		}
		const TSharedPtr<FJsonObject>* SourceHashes = nullptr;
		if (!Root->TryGetObjectField(TEXT("corpus_wav_sha256"), SourceHashes)
			|| SourceHashes == nullptr || (*SourceHashes)->Values.Num() != CorpusDids.Num())
		{
			Error = TEXT("contract corpus_wav_sha256 must contain exactly the corpus DIDs");
			return false;
		}
		for (const uint32 Did : CorpusDids)
		{
			const FString DidText = FString::Printf(TEXT("0x%08X"), Did);
			FString Digest;
			if (!(*SourceHashes)->TryGetStringField(DidText, Digest) || !IsLowerSha256(Digest))
			{
				Error = FString::Printf(TEXT("invalid source WAV SHA-256 for %s"), *DidText);
				return false;
			}
			Out.SourceWavSha256.Add(Did, Digest);
		}
		const TArray<TSharedPtr<FJsonValue>>* Cases = nullptr;
		if (!Root->TryGetArrayField(TEXT("cases"), Cases) || Cases == nullptr || Cases->Num() != kExpectedCases)
		{
			Error = FString::Printf(TEXT("contract must contain exactly %d cases"), kExpectedCases);
			return false;
		}

		TSet<FString> CaseIds;
		TSet<FString> Artifacts;
		TSet<FString> MatrixCells;
		for (int32 CaseIndex = 0; CaseIndex < Cases->Num(); ++CaseIndex)
		{
			const TSharedPtr<FJsonObject> CaseObject = (*Cases)[CaseIndex]->AsObject();
			FCaseSpec Case;
			FString PrimaryDidText;
			uint32 PrimaryDid = 0;
			int32 CasePan = 0;
			int32 CaseGain = 0;
			FString Scenario;
			if (!CaseObject.IsValid() || !CaseObject->TryGetStringField(TEXT("id"), Case.Id)
				|| !CaseObject->TryGetStringField(TEXT("artifact"), Case.Artifact)
				|| !CaseObject->TryGetStringField(TEXT("primary_did"), PrimaryDidText)
				|| !ParseDid(PrimaryDidText, PrimaryDid) || !CorpusDids.Contains(PrimaryDid)
				|| !ReadRequiredInt(CaseObject, TEXT("pan"), CasePan)
				|| !ReadRequiredInt(CaseObject, TEXT("gain"), CaseGain)
				|| !CaseObject->TryGetStringField(TEXT("scenario"), Scenario)
				|| !ReadRequiredInt(CaseObject, TEXT("capture_frames"), Case.CaptureFrames)
				|| !IsSafeCaseId(Case.Id) || !IsSafeArtifactPath(Case.Artifact)
				|| (CasePan != -1500 && CasePan != 0 && CasePan != 1500)
				|| (CaseGain != 0 && CaseGain != -1000 && CaseGain != -4900)
				|| (Scenario != TEXT("alone") && Scenario != TEXT("simultaneous8")
					&& Scenario != TEXT("burst20"))
				|| Case.CaptureFrames <= 0 || Out.QuantumFrames <= 0
				|| (Case.CaptureFrames % Out.QuantumFrames) != 0
				|| CaseIds.Contains(Case.Id) || Artifacts.Contains(Case.Artifact))
			{
				Error = FString::Printf(TEXT("invalid case at index %d"), CaseIndex);
				return false;
			}
			CaseIds.Add(Case.Id);
			Artifacts.Add(Case.Artifact);
			const FString MatrixCell = FString::Printf(
				TEXT("%08X:%d:%d:%s"), PrimaryDid, CasePan, CaseGain, *Scenario);
			if (MatrixCells.Contains(MatrixCell))
			{
				Error = FString::Printf(TEXT("duplicate matrix cell: %s"), *MatrixCell);
				return false;
			}
			MatrixCells.Add(MatrixCell);

			const TArray<TSharedPtr<FJsonValue>>* Voices = nullptr;
			const int32 ExpectedVoices = Scenario == TEXT("alone") ? 1
				: (Scenario == TEXT("simultaneous8") ? 8 : 20);
			if (!CaseObject->TryGetArrayField(TEXT("voices"), Voices) || Voices == nullptr
				|| Voices->Num() != ExpectedVoices)
			{
				Error = FString::Printf(TEXT("case %s must contain %d voices"), *Case.Id, ExpectedVoices);
				return false;
			}
			bool bHasPrimaryVoice = false;
			for (int32 VoiceIndex = 0; VoiceIndex < Voices->Num(); ++VoiceIndex)
			{
				const TSharedPtr<FJsonObject> VoiceObject = (*Voices)[VoiceIndex]->AsObject();
				FVoiceSpec Voice;
				FString DidText;
				Voice.Order = VoiceIndex;
				if (!VoiceObject.IsValid() || !VoiceObject->TryGetStringField(TEXT("did"), DidText)
					|| !ParseDid(DidText, Voice.Did)
					|| !ReadRequiredInt(VoiceObject, TEXT("pan"), Voice.Pan)
					|| !ReadRequiredInt(VoiceObject, TEXT("gain"), Voice.Gain)
					|| !ReadRequiredFloat(VoiceObject, TEXT("ring_priority"), Voice.RingPriority)
					|| !ReadRequiredInt(VoiceObject, TEXT("start_frame"), Voice.StartFrame)
					|| !CorpusDids.Contains(Voice.Did)
					|| Voice.Pan < -1500 || Voice.Pan > 1500 || Voice.Gain < -5000 || Voice.Gain > 0
					|| Voice.RingPriority < 0.0f || Voice.StartFrame < 0
					|| Voice.StartFrame >= Case.CaptureFrames
					|| (Voice.StartFrame % Out.QuantumFrames) != 0)
				{
					Error = FString::Printf(TEXT("case %s has invalid voice %d"), *Case.Id, VoiceIndex);
					return false;
				}
				bHasPrimaryVoice = bHasPrimaryVoice
					|| (Voice.Did == PrimaryDid && Voice.Pan == CasePan && Voice.Gain == CaseGain);
				Case.Voices.Add(Voice);
			}
			if (!bHasPrimaryVoice)
			{
				Error = FString::Printf(TEXT("case %s has no matching primary voice"), *Case.Id);
				return false;
			}
			Case.Voices.StableSort([](const FVoiceSpec& A, const FVoiceSpec& B)
			{
				return A.StartFrame == B.StartFrame ? A.Order < B.Order : A.StartFrame < B.StartFrame;
			});
			Out.Cases.Add(MoveTemp(Case));
		}
		return true;
	}

	bool LoadSource(uint32 Did, TMap<uint32, FSourcePcm>& Cache, FSourcePcm*& Out, FString& Error)
	{
		if (FSourcePcm* Existing = Cache.Find(Did))
		{
			Out = Existing;
			return true;
		}
		const FString DidHex = FString::Printf(TEXT("%08X"), Did);
		const FString AssetPath = FString::Printf(
			TEXT("/Game/AcAssets/Sounds/%s.%s"), *DidHex, *DidHex);
		USoundWave* Wave = LoadObject<USoundWave>(nullptr, *AssetPath);
		if (Wave == nullptr)
		{
			Error = FString::Printf(TEXT("missing imported Wave DID %s"), *DidHex);
			return false;
		}
		TArray<uint8> Raw;
		uint32 SampleRate = 0;
		uint16 Channels = 0;
		if (!Wave->GetImportedSoundWaveData(Raw, SampleRate, Channels)
			|| (Channels != 1 && Channels != 2) || SampleRate == 0
			|| Raw.IsEmpty() || (Raw.Num() % (Channels * static_cast<int32>(sizeof(int16)))) != 0)
		{
			Error = FString::Printf(TEXT("DID %s has no supported imported PCM"), *DidHex);
			return false;
		}
		FSourcePcm Source;
		Source.SampleRate = static_cast<int32>(SampleRate);
		Source.Channels = static_cast<int32>(Channels);
		Source.Samples.SetNumUninitialized(Raw.Num() / static_cast<int32>(sizeof(int16)));
		FMemory::Memcpy(Source.Samples.GetData(), Raw.GetData(), Raw.Num());
		Cache.Add(Did, MoveTemp(Source));
		Out = Cache.Find(Did);
		return Out != nullptr;
	}

	UAcAudioConformanceSoundWave* BuildVoiceWave(
		UObject* Outer, const FSourcePcm& Source, int32 Pan, int32 Gain)
	{
		const int32 Frames = Source.Samples.Num() / Source.Channels;
		TArray<float> Stereo;
		Stereo.SetNumUninitialized(Frames * 2);
		const float GainLinear = AcFaithfulMix::GainToLinear(Gain);
		const FVector2f MonoGains = AcFaithfulMix::BuiltInStereoPannerGains(Pan, false);
		const FAcBuiltInStereoSourceGains StereoGains =
			AcFaithfulMix::BuiltInStereoSourcePannerGains(Pan, false);
		for (int32 Frame = 0; Frame < Frames; ++Frame)
		{
			const float Left = static_cast<float>(Source.Samples[Frame * Source.Channels]) / 32768.0f;
			const float Right = Source.Channels == 2
				? static_cast<float>(Source.Samples[Frame * 2 + 1]) / 32768.0f : 0.0f;
			if (Source.Channels == 1)
			{
				Stereo[Frame * 2] = Left * GainLinear * MonoGains.X;
				Stereo[Frame * 2 + 1] = Left * GainLinear * MonoGains.Y;
			}
			else
			{
				Stereo[Frame * 2] = GainLinear
					* (Left * StereoGains.LeftInput.X + Right * StereoGains.RightInput.X);
				Stereo[Frame * 2 + 1] = GainLinear
					* (Left * StereoGains.LeftInput.Y + Right * StereoGains.RightInput.Y);
			}
		}

		UAcAudioConformanceSoundWave* Wave = NewObject<UAcAudioConformanceSoundWave>(Outer);
		if (Wave == nullptr)
		{
			return nullptr;
		}
		Wave->SetSampleRate(Source.SampleRate);
		Wave->NumChannels = 2;
		Wave->Duration = static_cast<float>(Frames) / static_cast<float>(Source.SampleRate);
		Wave->bLooping = false;
		Wave->QueueAudio(reinterpret_cast<const uint8*>(Stereo.GetData()), Stereo.Num() * sizeof(float));
		return Wave;
	}

	bool RenderFrames(Audio::FMixerDevice& Mixer, Audio::FMixerPlatformNonRealtime& Platform,
		int32 Frames, int32 SampleRate)
	{
		const int32 Quantum = Mixer.GetNumOutputFrames();
		if (Frames < 0 || SampleRate <= 0 || Quantum <= 0 || (Frames % Quantum) != 0)
		{
			return false;
		}
		// The NRT platform advances the audio render clock, but source admission and
		// completion still cross the device update queue. Pump one game-side update
		// per callback quantum (the same cadence Movie Render Queue uses) rather than
		// rendering a multi-second span in one tight call, which leaves a newly
		// admitted source pending and records silence.
		for (int32 Rendered = 0; Rendered < Frames; Rendered += Quantum)
		{
			Mixer.Update(true);
			FAudioCommandFence UpdateFence;
			UpdateFence.BeginFence();
			UpdateFence.Wait(true);
			Platform.RenderAudio(static_cast<double>(Quantum) / static_cast<double>(SampleRate));
		}
		if (Frames == 0)
		{
			Mixer.Update(true);
		}
		return true;
	}

	bool FlushToSilence(Audio::FMixerDevice& Mixer, Audio::FMixerPlatformNonRealtime& Platform,
		USoundSubmix& MainSubmix, int32 SampleRate, FString& Error)
	{
		const int32 Quantum = Mixer.GetNumOutputFrames();
		const int32 MaxQuanta = FMath::DivideAndRoundUp(SampleRate * 2, Quantum);
		constexpr int32 RequiredQuietQuanta = 2;
		int32 QuietQuanta = 0;
		TSharedRef<FConformanceSubmixListener, ESPMode::ThreadSafe> Listener =
			MakeShared<FConformanceSubmixListener, ESPMode::ThreadSafe>();
		Mixer.RegisterSubmixBufferListener(Listener, MainSubmix);
		{
			FAudioCommandFence RegisterFence;
			RegisterFence.BeginFence();
			RegisterFence.Wait(true);
		}

		bool bValid = true;
		for (int32 Index = 0; Index < MaxQuanta && QuietQuanta < RequiredQuietQuanta; ++Index)
		{
			Listener->Reset();
			if (!RenderFrames(Mixer, Platform, Quantum, SampleRate))
			{
				bValid = false;
				Error = TEXT("failed while flushing the mixer between cases");
				break;
			}
			TArray<float> Samples;
			int32 Channels = 0;
			int32 Rate = 0;
			float Peak = 0.0f;
			TArray<float> ChannelPeaks;
			uint64 NonFinite = 0;
			bool bFormatChanged = false;
			Listener->Snapshot(
				Samples, Channels, Rate, Peak, ChannelPeaks, NonFinite, bFormatChanged);
			if (Channels != 2 || Rate != SampleRate || NonFinite != 0 || bFormatChanged)
			{
				bValid = false;
				Error = TEXT("invalid mixer output while flushing between cases");
				break;
			}
			QuietQuanta = Peak < kOnsetFloor ? QuietQuanta + 1 : 0;
		}

		Mixer.UnregisterSubmixBufferListener(Listener, MainSubmix);
		{
			FAudioCommandFence UnregisterFence;
			UnregisterFence.BeginFence();
			UnregisterFence.Wait(true);
		}
		if (bValid && QuietQuanta < RequiredQuietQuanta)
		{
			Error = TEXT("mixer did not become silent within two seconds after a case");
			bValid = false;
		}
		return bValid;
	}

	bool SpawnVoice(UObject* Outer, FAudioDevice* AudioDevice, USoundClass* Bus, const FVoiceSpec& Voice,
		TMap<uint32, FSourcePcm>& Sources, FAcFaithfulVoiceRing& Ring,
		TArray<TStrongObjectPtr<UAudioComponent>>& Components,
		TArray<TStrongObjectPtr<UAcAudioConformanceSoundWave>>& Waves,
		int32& Denied, int32& Evicted, FString& Error)
	{
		// Refresh is implemented in AcBridge's private translation unit and is not a
		// cross-module API. Reproduce its tiny public-state operation here so the
		// commandlet exercises the same ring decision/commit type without widening
		// the runtime module's exported ABI just for an offline harness.
		for (FAcFaithfulVoiceRing::FSlot& Existing : Ring.Slots)
		{
			UAudioComponent* ExistingComponent = Existing.Comp.Get();
			if (Existing.bOccupied && (ExistingComponent == nullptr || !ExistingComponent->IsPlaying()))
			{
				Existing.bOccupied = false;
				Existing.Priority = 0.0f;
				Existing.Comp = nullptr;
			}
		}
		bool bEvicted = false;
		const int32 Slot = Ring.Decide(Voice.RingPriority, bEvicted);
		if (Slot == INDEX_NONE)
		{
			++Denied;
			return true;
		}
		FSourcePcm* Source = nullptr;
		if (!LoadSource(Voice.Did, Sources, Source, Error))
		{
			return false;
		}
		UAcAudioConformanceSoundWave* Wave = BuildVoiceWave(Outer, *Source, Voice.Pan, Voice.Gain);
		if (Wave == nullptr)
		{
			Error = TEXT("failed to allocate procedural capture wave");
			return false;
		}
		// The synthetic commandlet world has no viewport-owned device handle. Bind
		// directly to the deterministic mixer, as the engine AudioMixer commandlet does.
		FAudioDevice::FCreateComponentParams Params(AudioDevice);
		UAudioComponent* Component = FAudioDevice::CreateComponent(Wave, Params);
		if (Component == nullptr)
		{
			Error = TEXT("audio device declined a conformance voice");
			return false;
		}
		Component->SoundClassOverride = Bus;
		Component->bAutoDestroy = false;
		Component->bAllowSpatialization = false;
		Component->bIsUISound = false;
		Component->bStopWhenOwnerDestroyed = false;
		Component->bOverrideAttenuation = true;
		Component->AttenuationOverrides.bAttenuate = false;
		Component->AttenuationOverrides.bSpatialize = false;
		Component->AttenuationOverrides.bEnableReverbSend = false;
		Component->AttenuationOverrides.bEnableOcclusion = false;
		Component->Play();
		if (!Component->IsPlaying())
		{
			Component->DestroyComponent();
			Error = TEXT("audio device did not accept a conformance voice");
			return false;
		}
		if (bEvicted)
		{
			if (UAudioComponent* Old = Ring.Slots[Slot].Comp.Get())
			{
				Old->Stop();
			}
			++Evicted;
		}
		Ring.Commit(Slot, Voice.RingPriority, Component);
		Components.Add(TStrongObjectPtr<UAudioComponent>(Component));
		Waves.Add(TStrongObjectPtr<UAcAudioConformanceSoundWave>(Wave));
		return true;
	}

	void StopCase(const TArray<TStrongObjectPtr<UAudioComponent>>& Components,
		FAcFaithfulVoiceRing& Ring)
	{
		for (const TStrongObjectPtr<UAudioComponent>& StrongComponent : Components)
		{
			UAudioComponent* Component = StrongComponent.Get();
			if (Component != nullptr)
			{
				Component->Stop();
				Component->DestroyComponent();
			}
		}
		Ring.Reset();
	}

	bool SaveCapture(const FString& Path, const TArray<float>& Samples)
	{
		TArray<uint8> Bytes;
		Bytes.SetNumUninitialized(Samples.Num() * static_cast<int32>(sizeof(float)));
		FMemory::Memcpy(Bytes.GetData(), Samples.GetData(), Bytes.Num());
		IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
		return FFileHelper::SaveArrayToFile(Bytes, *Path);
	}

	bool DecodePinnedWav(const TArray<uint8>& WavBytes, TArray<uint8>& OutPcm,
		uint32& OutSampleRate, uint16& OutChannels, FString& Error)
	{
		TArray<uint8> ConvertedWav;
		const TArray<uint8>* PcmWav = &WavBytes;
		FWaveModInfo Info;
		FString ParseError;
		if (!Info.ReadWaveInfo(WavBytes.GetData(), WavBytes.Num(), &ParseError)
			|| Info.pChannels == nullptr || Info.pSamplesPerSec == nullptr
			|| Info.pBitsPerSample == nullptr || Info.SampleDataStart == nullptr
			|| (*Info.pChannels != 1 && *Info.pChannels != 2)
			|| *Info.pSamplesPerSec == 0 || Info.SampleDataSize == 0)
		{
			Error = FString::Printf(TEXT("invalid pinned source WAV: %s"), *ParseError);
			return false;
		}
		OutSampleRate = *Info.pSamplesPerSec;
		OutChannels = *Info.pChannels;
		if (*Info.pBitsPerSample == 8)
		{
			if (!Audio::SoundFileUtils::ConvertAudioToWav(WavBytes, ConvertedWav))
			{
				Error = TEXT("failed to convert pinned 8-bit WAV to UE import PCM");
				return false;
			}
			PcmWav = &ConvertedWav;
			Info = FWaveModInfo();
			if (!Info.ReadWaveInfo(PcmWav->GetData(), PcmWav->Num(), &ParseError)
				|| Info.pChannels == nullptr || Info.pSamplesPerSec == nullptr
				|| Info.pBitsPerSample == nullptr || Info.SampleDataStart == nullptr
				|| *Info.pChannels != OutChannels || *Info.pSamplesPerSec != OutSampleRate)
			{
				Error = FString::Printf(TEXT("invalid converted pinned WAV: %s"), *ParseError);
				return false;
			}
		}
		if (*Info.pBitsPerSample != 16 || (Info.SampleDataSize % sizeof(int16)) != 0)
		{
			Error = FString::Printf(
				TEXT("pinned WAV has unsupported %u-bit imported samples"), *Info.pBitsPerSample);
			return false;
		}
		OutPcm.Append(Info.SampleDataStart, Info.SampleDataSize);
		return true;
	}

	bool VerifySourceWavs(const FString& SoundsDir, const FContract& Contract, FString& Error)
	{
		for (const TPair<uint32, FString>& Pair : Contract.SourceWavSha256)
		{
			const FString DidHex = FString::Printf(TEXT("%08X"), Pair.Key);
			const FString Path = SoundsDir / (DidHex + TEXT(".wav"));
			TArray<uint8> Bytes;
			if (!FFileHelper::LoadFileToArray(Bytes, *Path) || Bytes.IsEmpty())
			{
				Error = FString::Printf(TEXT("cannot read source WAV %s"), *Path);
				return false;
			}
			uint8 Digest[SHA256_DIGEST_LENGTH];
			if (SHA256(Bytes.GetData(), static_cast<size_t>(Bytes.Num()), Digest) == nullptr
				|| BytesToHex(Digest, SHA256_DIGEST_LENGTH).ToLower() != Pair.Value)
			{
				Error = FString::Printf(
					TEXT("source WAV hash differs from the frozen contract for 0x%s"), *DidHex);
				return false;
			}
			const FString AssetPath = FString::Printf(
				TEXT("/Game/AcAssets/Sounds/%s.%s"), *DidHex, *DidHex);
			USoundWave* Wave = LoadObject<USoundWave>(nullptr, *AssetPath);
			const FMD5Hash CurrentMd5 = FMD5Hash::HashFile(*Path);
			if (Wave == nullptr || Wave->AssetImportData == nullptr
				|| Wave->AssetImportData->SourceData.SourceFiles.Num() != 1
				|| !CurrentMd5.IsValid()
				|| Wave->AssetImportData->SourceData.SourceFiles[0].FileHash != CurrentMd5
				|| FPaths::GetCleanFilename(
					Wave->AssetImportData->SourceData.SourceFiles[0].RelativeFilename)
					!= DidHex + TEXT(".wav"))
			{
				Error = FString::Printf(
					TEXT("imported USoundWave provenance differs from pinned source 0x%s"), *DidHex);
				return false;
			}
			TArray<uint8> ExpectedPcm;
			TArray<uint8> ImportedPcm;
			uint32 ExpectedRate = 0;
			uint32 ImportedRate = 0;
			uint16 ExpectedChannels = 0;
			uint16 ImportedChannels = 0;
			if (!DecodePinnedWav(
					Bytes, ExpectedPcm, ExpectedRate, ExpectedChannels, Error)
				|| !Wave->GetImportedSoundWaveData(
					ImportedPcm, ImportedRate, ImportedChannels)
				|| ImportedRate != ExpectedRate || ImportedChannels != ExpectedChannels
				|| ImportedPcm != ExpectedPcm)
			{
				Error = FString::Printf(
					TEXT("imported PCM differs from pinned source 0x%s: %s"),
					*DidHex, *Error);
				return false;
			}
		}
		return true;
	}

	// The parsed + normalized command line (ParseConformanceCaptureArguments).
	struct FConformanceCaptureArguments
	{
		FString ContractPath;
		FString OutputRoot;
		FString SoundsDir;
		FString OnlyCase;
		int32 MaxCases = 0;
	};
}

// Phase 1: parse -Contract/-Output/-SoundsDir (+ optional -Case/-MaxCases), normalize the paths, and
// require an empty output directory. Returns 0, or the commandlet exit code (2) on a usage error.
static int32 ParseConformanceCaptureArguments(const FString& Params, FConformanceCaptureArguments& OutArguments)
{
	FString& ContractPath = OutArguments.ContractPath;
	FString& OutputRoot = OutArguments.OutputRoot;
	FString& SoundsDir = OutArguments.SoundsDir;
	FString& OnlyCase = OutArguments.OnlyCase;
	int32& MaxCases = OutArguments.MaxCases;
	if (!FParse::Value(*Params, TEXT("Contract="), ContractPath)
		|| !FParse::Value(*Params, TEXT("Output="), OutputRoot)
		|| !FParse::Value(*Params, TEXT("SoundsDir="), SoundsDir))
	{
		UE_LOG(LogAcAudioConformance, Error,
			TEXT("usage: -AllowCommandletAudio -DeterministicAudio -run=AcBridgeCommandlets.AcAudioConformanceCapture -Contract=<json> -SoundsDir=<dir> -Output=<dir> [-Case=<id>] [-MaxCases=N]"));
		return 2;
	}
	FParse::Value(*Params, TEXT("Case="), OnlyCase);
	FParse::Value(*Params, TEXT("MaxCases="), MaxCases);
	if (MaxCases < 0)
	{
		UE_LOG(LogAcAudioConformance, Error, TEXT("-MaxCases must be non-negative"));
		return 2;
	}
	ContractPath = FPaths::ConvertRelativePathToFull(ContractPath);
	OutputRoot = FPaths::ConvertRelativePathToFull(OutputRoot);
	SoundsDir = FPaths::ConvertRelativePathToFull(SoundsDir);
	bool bOutputEmpty = true;
	if (IFileManager::Get().DirectoryExists(*OutputRoot))
	{
		IFileManager::Get().IterateDirectory(*OutputRoot,
			[&bOutputEmpty](const TCHAR*, bool)
			{
				bOutputEmpty = false;
				return false;
			});
	}
	if (!bOutputEmpty)
	{
		UE_LOG(LogAcAudioConformance, Error,
			TEXT("capture output directory must be empty: %s"), *OutputRoot);
		return 2;
	}
	return 0;
}

// Phase 2: load the frozen contract, verify the pinned source WAVs, and require the deterministic
// commandlet audio switches. Returns 0, or the commandlet exit code (3 or 4).
static int32 ValidateConformanceCaptureInputs(const FString& ContractPath, const FString& SoundsDir,
	FContract& OutContract, FString& Error)
{
	if (!LoadContract(ContractPath, OutContract, Error))
	{
		UE_LOG(LogAcAudioConformance, Error, TEXT("%s"), *Error);
		return 3;
	}
	if (!VerifySourceWavs(SoundsDir, OutContract, Error))
	{
		UE_LOG(LogAcAudioConformance, Error, TEXT("%s"), *Error);
		return 3;
	}
	if (!FParse::Param(FCommandLine::Get(), TEXT("DeterministicAudio")))
	{
		UE_LOG(LogAcAudioConformance, Error, TEXT("-DeterministicAudio is required"));
		return 4;
	}
	if (!IsAllowCommandletAudio())
	{
		UE_LOG(LogAcAudioConformance, Error, TEXT("-AllowCommandletAudio is required"));
		return 4;
	}
	return 0;
}

// Phase 3: bind the capture world to the process's non-realtime mixer, begin play, and check the
// mixer matches the contract format. Returns the running result (0, or exit code 6/8/9). The mixer
// and its non-realtime platform are written even on failure; every later step gates on the result.
static int32 SetUpConformanceCaptureAudio(UWorld* World, FWorldContext& WorldContext,
	const FAudioDeviceHandle& AudioDevice, const FContract& Contract,
	Audio::FMixerDevice*& OutMixer, Audio::FMixerPlatformNonRealtime*& OutPlatform)
{
	int32 Result = 0;
	if (!AudioDevice.IsValid())
	{
		UE_LOG(LogAcAudioConformance, Error, TEXT("commandlet non-realtime audio device is unavailable"));
		Result = 6;
	}
	else
	{
		if (FAudioDeviceManager* DeviceManager = FAudioDeviceManager::Get())
		{
			DeviceManager->SetAudioDevice(*World, AudioDevice.GetDeviceID());
			WorldContext.AudioDeviceID = AudioDevice.GetDeviceID();
			if (!World->GetAudioDevice().IsValid()
				|| World->GetAudioDevice().GetDeviceID() != AudioDevice.GetDeviceID())
			{
				UE_LOG(LogAcAudioConformance, Error,
					TEXT("failed to bind the capture world to the non-realtime audio device"));
				Result = 6;
			}
		}
		else
		{
			UE_LOG(LogAcAudioConformance, Error, TEXT("audio device manager is unavailable"));
			Result = 6;
		}
	}
	if (Result == 0)
	{
		FURL Url;
		World->InitializeActorsForPlay(Url);
		World->BeginPlay();
	}

	Audio::FMixerDevice* Mixer = Result == 0
		? static_cast<Audio::FMixerDevice*>(AudioDevice.GetAudioDevice()) : nullptr;
	Audio::FMixerPlatformNonRealtime* Platform = nullptr;
	if (Mixer != nullptr && Mixer->GetAudioMixerPlatform() != nullptr
		&& Mixer->GetAudioMixerPlatform()->IsNonRealtime())
	{
		Platform = static_cast<Audio::FMixerPlatformNonRealtime*>(Mixer->GetAudioMixerPlatform());
	}
	if (Result == 0 && Platform == nullptr)
	{
		UE_LOG(LogAcAudioConformance, Error, TEXT("active mixer is not the non-realtime renderer"));
		Result = 8;
	}
	if (Result == 0 && (Mixer->GetSampleRate() != Contract.SampleRate
		|| Mixer->GetNumDeviceChannels() != Contract.Channels
		|| Mixer->GetNumOutputFrames() != Contract.QuantumFrames))
	{
		UE_LOG(LogAcAudioConformance, Error,
			TEXT("contract format mismatch: contract=%dHz/%dch/q%d mixer=%.0fHz/%dch/q%d"),
			Contract.SampleRate, Contract.Channels, Contract.QuantumFrames,
			Mixer->GetSampleRate(), Mixer->GetNumDeviceChannels(), Mixer->GetNumOutputFrames());
		Result = 9;
	}
	if (Result == 0)
	{
		// Commandlet devices begin muted. Make the process-local fixture device's
		// transient primary gain and listener explicit before any source update.
		Mixer->SetTransientPrimaryVolume(1.0f);
		Mixer->SetListener(World, 0, FTransform::Identity, 0.0f);
		FAudioCommandFence VolumeFence;
		VolumeFence.BeginFence();
		VolumeFence.Wait(true);
	}
	OutMixer = Mixer;
	OutPlatform = Platform;
	return Result;
}

// Phase 4: render every selected contract case through the authored Original View route, write each
// case's capture artifact, and collect its capture.json entry. Returns 0, or the exit code of the
// first failing case (11-15, 17).
static int32 CaptureConformanceCases(UObject* Outer, Audio::FMixerDevice* Mixer,
	Audio::FMixerPlatformNonRealtime* Platform, USoundClass* OriginalViewBus, USoundSubmix* MainSubmix,
	const FContract& Contract, const FString& OutputRoot, const FString& OnlyCase, int32 MaxCases,
	TMap<uint32, FSourcePcm>& Sources, FString& Error, TArray<TSharedPtr<FJsonValue>>& OutCaptureEntries,
	int32& OutCasesRendered)
{
	int32 Result = 0;
	int32 CasesRendered = 0;
	for (const FCaseSpec& Case : Contract.Cases)
	{
		if (MaxCases > 0 && CasesRendered >= MaxCases)
		{
			break;
		}
		if (!OnlyCase.IsEmpty() && Case.Id != OnlyCase)
		{
			continue;
		}
		TArray<TStrongObjectPtr<UAudioComponent>> Components;
		TArray<TStrongObjectPtr<UAcAudioConformanceSoundWave>> Waves;
		FAcFaithfulVoiceRing Ring;
		int32 Denied = 0;
		int32 Evicted = 0;
		int32 CursorFrame = 0;
		TSharedRef<FConformanceSubmixListener, ESPMode::ThreadSafe> Listener =
			MakeShared<FConformanceSubmixListener, ESPMode::ThreadSafe>();
		Mixer->RegisterSubmixBufferListener(Listener, *MainSubmix);
		{
			FAudioCommandFence RegisterFence;
			RegisterFence.BeginFence();
			RegisterFence.Wait(true);
		}

		int32 VoiceIndex = 0;
		while (VoiceIndex < Case.Voices.Num() && Result == 0)
		{
			const int32 StartFrame = Case.Voices[VoiceIndex].StartFrame;
			if (!RenderFrames(*Mixer, *Platform, StartFrame - CursorFrame, Contract.SampleRate))
			{
				Error = FString::Printf(TEXT("case %s failed before frame %d"), *Case.Id, StartFrame);
				Result = 11;
				break;
			}
			CursorFrame = StartFrame;
			while (VoiceIndex < Case.Voices.Num()
				&& Case.Voices[VoiceIndex].StartFrame == StartFrame)
			{
				if (!SpawnVoice(Outer, Mixer, OriginalViewBus, Case.Voices[VoiceIndex], Sources,
					Ring, Components, Waves, Denied, Evicted, Error))
				{
					Result = 12;
					break;
				}
				++VoiceIndex;
			}
			if (Result == 0)
			{
				// Play() crosses the game/audio-thread boundary. The NRT renderer
				// must not advance this case's timeline until every same-frame
				// admission has reached the fixture device.
				FAudioCommandFence VoiceFence;
				VoiceFence.BeginFence();
				VoiceFence.Wait(true);
			}
		}
		if (Result == 0)
		{
			RenderFrames(*Mixer, *Platform, Case.CaptureFrames - CursorFrame, Contract.SampleRate);
		}
		Mixer->UnregisterSubmixBufferListener(Listener, *MainSubmix);
		{
			FAudioCommandFence UnregisterFence;
			UnregisterFence.BeginFence();
			UnregisterFence.Wait(true);
		}
		TArray<float> Captured;
		int32 CapturedChannels = 0;
		int32 CapturedSampleRate = 0;
		float CapturedPeak = 0.0f;
		TArray<float> CapturedChannelPeaks;
		uint64 NonFiniteSamples = 0;
		bool bFormatChanged = false;
		Listener->Snapshot(Captured, CapturedChannels, CapturedSampleRate,
			CapturedPeak, CapturedChannelPeaks, NonFiniteSamples, bFormatChanged);
		const int32 CapturedFrames = CapturedChannels > 0 ? Captured.Num() / CapturedChannels : 0;
		if (Result == 0 && (bFormatChanged || NonFiniteSamples != 0
			|| CapturedChannels != Contract.Channels
			|| CapturedSampleRate != Contract.SampleRate
			|| CapturedFrames != Case.CaptureFrames))
		{
			Error = FString::Printf(
				TEXT("case %s capture mismatch: %dHz/%dch/%d frames/nonfinite=%llu/changed=%s, expected %dHz/%dch/%d"),
				*Case.Id, CapturedSampleRate, CapturedChannels, CapturedFrames,
				NonFiniteSamples, bFormatChanged ? TEXT("true") : TEXT("false"),
				Contract.SampleRate, Contract.Channels, Case.CaptureFrames);
			Result = 13;
		}
		if (Result == 0 && CapturedPeak < kOnsetFloor)
		{
			Error = FString::Printf(TEXT("case %s is silent: peak=%.9f floor=%.9f"),
				*Case.Id, CapturedPeak, kOnsetFloor);
			Result = 13;
		}
		if (Result == 0 && (CapturedChannelPeaks.Num() != Contract.Channels
			|| CapturedChannelPeaks.ContainsByPredicate([](float Peak)
			{
				return Peak <= 0.0f;
			})))
		{
			Error = FString::Printf(TEXT("case %s has an all-zero output channel"), *Case.Id);
			Result = 13;
		}
		const FString ArtifactPath = FPaths::ConvertRelativePathToFull(
			FPaths::Combine(OutputRoot, Case.Artifact));
		FString RelativeCheck = ArtifactPath;
		FPaths::MakePathRelativeTo(RelativeCheck, *(OutputRoot / TEXT("")));
		if (Result == 0 && (RelativeCheck.StartsWith(TEXT("..")) || !SaveCapture(ArtifactPath, Captured)))
		{
			Error = FString::Printf(TEXT("failed to write case %s to %s"), *Case.Id, *ArtifactPath);
			Result = 14;
		}

		TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
		Entry->SetStringField(TEXT("id"), Case.Id);
		Entry->SetStringField(TEXT("artifact"), Case.Artifact);
		Entry->SetNumberField(TEXT("frames"), CapturedFrames);
		Entry->SetNumberField(TEXT("voices"), Case.Voices.Num());
		Entry->SetNumberField(TEXT("denied"), Denied);
		Entry->SetNumberField(TEXT("evicted"), Evicted);
		Entry->SetNumberField(TEXT("peak"), CapturedPeak);
		TArray<TSharedPtr<FJsonValue>> ChannelPeakValues;
		for (const float ChannelPeak : CapturedChannelPeaks)
		{
			ChannelPeakValues.Add(MakeShared<FJsonValueNumber>(ChannelPeak));
		}
		Entry->SetArrayField(TEXT("channel_peaks"), ChannelPeakValues);
		OutCaptureEntries.Add(MakeShared<FJsonValueObject>(Entry));
		StopCase(Components, Ring);
		{
			FAudioCommandFence StopFence;
			StopFence.BeginFence();
			StopFence.Wait(true);
		}
		if (Result == 0 && !FlushToSilence(
			*Mixer, *Platform, *MainSubmix, Contract.SampleRate, Error))
		{
			Result = 17;
		}
		Components.Reset();
		Waves.Reset();
		CollectGarbage(RF_NoFlags);
		if (Result != 0)
		{
			UE_LOG(LogAcAudioConformance, Error, TEXT("%s"), *Error);
			break;
		}
		++CasesRendered;
		UE_LOG(LogAcAudioConformance, Display,
			TEXT("AUDIO_CONFORMANCE case=%s frames=%d voices=%d denied=%d evicted=%d peak=%.6f"),
			*Case.Id, CapturedFrames, Case.Voices.Num(), Denied, Evicted, CapturedPeak);
	}
	if (Result == 0 && !OnlyCase.IsEmpty() && CasesRendered != 1)
	{
		UE_LOG(LogAcAudioConformance, Error, TEXT("requested case not found: %s"), *OnlyCase);
		Result = 15;
	}
	OutCasesRendered = CasesRendered;
	return Result;
}

// Phase 5: write capture.json (schema, contract identity, format, source hashes, per-case entries).
// Returns 0, or exit code 16 when the metadata cannot be written.
static int32 WriteConformanceCaptureMetadata(const FString& ContractPath, const FString& OutputRoot,
	const FContract& Contract, const TArray<TSharedPtr<FJsonValue>>& CaptureEntries)
{
	int32 Result = 0;
	TSharedPtr<FJsonObject> Capture = MakeShared<FJsonObject>();
	Capture->SetStringField(TEXT("schema"), kCaptureSchema);
	Capture->SetStringField(TEXT("presentation_path"), kPresentationPath);
	Capture->SetStringField(TEXT("contract_sha256"), kFrozenContractSha256);
	Capture->SetStringField(TEXT("contract_file"), FPaths::GetCleanFilename(ContractPath));
	Capture->SetNumberField(TEXT("sample_rate"), Contract.SampleRate);
	Capture->SetNumberField(TEXT("channels"), Contract.Channels);
	Capture->SetNumberField(TEXT("render_quantum_frames"), Contract.QuantumFrames);
	TSharedPtr<FJsonObject> SourceHashes = MakeShared<FJsonObject>();
	TArray<uint32> SourceDids;
	Contract.SourceWavSha256.GetKeys(SourceDids);
	SourceDids.Sort();
	for (const uint32 Did : SourceDids)
	{
		SourceHashes->SetStringField(
			FString::Printf(TEXT("0x%08X"), Did), Contract.SourceWavSha256[Did]);
	}
	Capture->SetObjectField(TEXT("source_wav_sha256"), SourceHashes);
	Capture->SetArrayField(TEXT("cases"), CaptureEntries);
	FString CaptureJson;
	const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&CaptureJson);
	FJsonSerializer::Serialize(Capture.ToSharedRef(), Writer);
	IFileManager::Get().MakeDirectory(*OutputRoot, true);
	if (!FFileHelper::SaveStringToFile(CaptureJson + TEXT("\n"),
		*(OutputRoot / TEXT("capture.json")), FFileHelper::EEncodingOptions::ForceAnsi))
	{
		UE_LOG(LogAcAudioConformance, Error, TEXT("failed to write capture metadata"));
		Result = 16;
	}
	return Result;
}

int32 UAcAudioConformanceCaptureCommandlet::Main(const FString& Params)
{
	FConformanceCaptureArguments Arguments;
	if (const int32 ArgumentsResult = ParseConformanceCaptureArguments(Params, Arguments); ArgumentsResult != 0)
	{
		return ArgumentsResult;
	}
	const FString& ContractPath = Arguments.ContractPath;
	const FString& OutputRoot = Arguments.OutputRoot;

	FContract Contract;
	FString Error;
	if (const int32 InputsResult = ValidateConformanceCaptureInputs(ContractPath, Arguments.SoundsDir, Contract, Error);
		InputsResult != 0)
	{
		return InputsResult;
	}

	UWorld* World = UWorld::CreateWorld(EWorldType::Game, true);
	if (World == nullptr || GEngine == nullptr)
	{
		UE_LOG(LogAcAudioConformance, Error, TEXT("failed to create capture world"));
		return 5;
	}
	FWorldContext& WorldContext = GEngine->CreateNewWorldContext(EWorldType::Game);
	WorldContext.SetCurrentWorld(World);

	// -DeterministicAudio constructs the commandlet process's main device on the
	// non-realtime backend before Main(). Reuse that fresh process-local mixer:
	// the authored submix graph is registered during its startup.
	FAudioDeviceHandle AudioDevice = GEngine->GetMainAudioDevice();

	Audio::FMixerDevice* Mixer = nullptr;
	Audio::FMixerPlatformNonRealtime* Platform = nullptr;
	int32 Result = SetUpConformanceCaptureAudio(World, WorldContext, AudioDevice, Contract, Mixer, Platform);

	USoundClass* OriginalViewBus = Result == 0
		? LoadObject<USoundClass>(nullptr, kOriginalViewClassPath) : nullptr;
	USoundSubmix* MainSubmix = Result == 0 ? &Mixer->GetMainSubmixObject() : nullptr;
	USoundSubmix* OriginalViewSubmix = OriginalViewBus != nullptr
		? OriginalViewBus->Properties.DefaultSubmix : nullptr;
	if (Result == 0 && (OriginalViewBus == nullptr || OriginalViewSubmix == nullptr || MainSubmix == nullptr))
	{
		UE_LOG(LogAcAudioConformance, Error,
			TEXT("authored OriginalView route or master mixer submix is missing"));
		Result = 10;
	}
	TStrongObjectPtr<USoundClass> OriginalViewBusGuard(OriginalViewBus);
	TStrongObjectPtr<USoundSubmix> MainSubmixGuard(MainSubmix);
	if (Result == 0)
	{
		// P5A makes Remastered the process default, which leaves this dedicated root at
		// zero. The fixture renders only Original View, so pin that root to its committed
		// endpoint before the unobserved priming callback.
		OriginalViewSubmix->SetSubmixOutputVolume(World, 1.0f);
		// Prime one unobserved callback so the primary-volume command and authored
		// graph state are applied before the first measured sample.
		if (!RenderFrames(*Mixer, *Platform, Contract.QuantumFrames, Contract.SampleRate))
		{
			UE_LOG(LogAcAudioConformance, Error, TEXT("failed to prime the authored submix graph"));
			Result = 10;
		}
	}

	IConsoleVariable* RenderEveryTick = IConsoleManager::Get().FindConsoleVariable(TEXT("au.nrt.RenderEveryTick"));
	const int32 PreviousRenderEveryTick = RenderEveryTick != nullptr ? RenderEveryTick->GetInt() : 0;
	if (RenderEveryTick != nullptr)
	{
		RenderEveryTick->Set(0, ECVF_SetByCommandline);
	}
	const float PreviousUnfocusedVolume = FApp::GetUnfocusedVolumeMultiplier();
	const float PreviousVolume = FApp::GetVolumeMultiplier();
	FApp::SetUnfocusedVolumeMultiplier(1.0f);
	FApp::SetVolumeMultiplier(1.0f);

	TMap<uint32, FSourcePcm> Sources;
	TArray<TSharedPtr<FJsonValue>> CaptureEntries;
	int32 CasesRendered = 0;
	if (Result == 0)
	{
		Result = CaptureConformanceCases(this, Mixer, Platform, OriginalViewBus, MainSubmix, Contract, OutputRoot,
			Arguments.OnlyCase, Arguments.MaxCases, Sources, Error, CaptureEntries, CasesRendered);
	}

	if (Result == 0)
	{
		Result = WriteConformanceCaptureMetadata(ContractPath, OutputRoot, Contract, CaptureEntries);
	}

	FApp::SetUnfocusedVolumeMultiplier(PreviousUnfocusedVolume);
	FApp::SetVolumeMultiplier(PreviousVolume);
	if (RenderEveryTick != nullptr)
	{
		RenderEveryTick->Set(PreviousRenderEveryTick, ECVF_SetByCommandline);
	}
	if (AudioDevice.IsValid())
	{
		AudioDevice.Reset();
	}
	GEngine->DestroyWorldContext(World);
	World->DestroyWorld(true);
	UE_LOG(LogAcAudioConformance, Display,
		TEXT("AUDIO_CONFORMANCE result=%s cases=%d output=%s"),
		Result == 0 ? TEXT("PASS") : TEXT("FAIL"), CasesRendered, *OutputRoot);
	return Result;
}
