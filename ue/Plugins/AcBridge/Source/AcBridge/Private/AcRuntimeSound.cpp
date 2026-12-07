#include "AcRuntimeSound.h"

namespace
{
	constexpr uint32 AcwvHeaderBytes = 64;
	constexpr uint32 AcwvMaxSampleRate = 384000;
	constexpr uint32 AcwvMaxFrameCount = 200000000; // matches datpipe/tools; a defensive symmetry bound

	bool AcwvIsZero(const uint8* Data, uint32 Bytes)
	{
		for (uint32 Index = 0; Index < Bytes; ++Index)
		{
			if (Data[Index] != 0) return false;
		}
		return true;
	}

	uint16 AcwvLittle16(const uint8* Data)
	{
		return static_cast<uint16>(Data[0]) | (static_cast<uint16>(Data[1]) << 8);
	}

	uint32 AcwvLittle32(const uint8* Data)
	{
		return static_cast<uint32>(Data[0]) |
			(static_cast<uint32>(Data[1]) << 8) |
			(static_cast<uint32>(Data[2]) << 16) |
			(static_cast<uint32>(Data[3]) << 24);
	}

	bool AcwvFail(FString& OutError, const FString& Message)
	{
		OutError = Message;
		return false;
	}
}

bool FAcRuntimeSound::Decode(
	const TArray<uint8>& Payload, FAcRuntimeSoundData& Out, FString& OutError)
{
	Out = {};
	OutError.Reset();
	if (Payload.Num() < static_cast<int32>(AcwvHeaderBytes) ||
		FMemory::Memcmp(Payload.GetData(), "ACWV", 4) != 0)
	{
		return AcwvFail(OutError, TEXT("runtime sound header is invalid"));
	}
	const uint8* Header = Payload.GetData();
	const uint32 SampleRate = AcwvLittle32(Header + 12);
	const uint32 Channels = AcwvLittle16(Header + 16);
	const uint32 BitsPerSample = AcwvLittle16(Header + 18);
	const uint32 FrameCount = AcwvLittle32(Header + 20);
	const uint32 WaveId = AcwvLittle32(Header + 24);
	const uint32 DataOffset = AcwvLittle32(Header + 28);
	const uint32 DataBytes = AcwvLittle32(Header + 32);
	if (AcwvLittle16(Header + 4) != 1 || AcwvLittle16(Header + 6) != 0 ||
		AcwvLittle32(Header + 8) != AcwvHeaderBytes || BitsPerSample != 16 ||
		!AcwvIsZero(Header + 36, 28))
	{
		return AcwvFail(OutError, TEXT("runtime sound structure is unsupported"));
	}
	if (Channels < 1 || Channels > 2 || SampleRate < 1 || SampleRate > AcwvMaxSampleRate ||
		FrameCount < 1 || FrameCount > AcwvMaxFrameCount)
	{
		return AcwvFail(OutError, TEXT("runtime sound format is outside supported bounds"));
	}
	const uint64 ExpectedDataBytes = static_cast<uint64>(FrameCount) * Channels * sizeof(int16);
	if (DataOffset != AcwvHeaderBytes || DataBytes != ExpectedDataBytes ||
		AcwvHeaderBytes + ExpectedDataBytes != static_cast<uint64>(Payload.Num()))
	{
		return AcwvFail(OutError, TEXT("runtime sound extents are invalid"));
	}

	Out.SampleRate = static_cast<int32>(SampleRate);
	Out.NumChannels = static_cast<int32>(Channels);
	Out.FrameCount = static_cast<int32>(FrameCount);
	Out.WaveId = WaveId;
	const int32 SampleTotal = static_cast<int32>(FrameCount * Channels);
	Out.Pcm.SetNumUninitialized(SampleTotal);
	// The payload stores little-endian int16 and this build targets little-endian platforms, so the
	// interleaved PCM block copies directly. (Match AcsmFloat's little-endian assumption.)
	FMemory::Memcpy(Out.Pcm.GetData(), Header + AcwvHeaderBytes, static_cast<SIZE_T>(DataBytes));
	return true;
}

void UAcRuntimeSoundWave::InitializeFromRuntimeData(const FAcRuntimeSoundData& Data,
	EAcRuntimeSoundPlayback InPlayback)
{
	Pcm = MakeShared<TArray<int16>, ESPMode::ThreadSafe>(Data.Pcm);
	Playback = InPlayback;
	SetSampleRate(Data.SampleRate);
	NumChannels = Data.NumChannels;
	// A looping wave never finishes on its own, the same contract USynthComponent's procedural wave uses.
	bLooping = Playback == EAcRuntimeSoundPlayback::Loop;
	Duration = bLooping ? INDEFINITELY_LOOPING_DURATION
		: Data.SampleRate > 0 ? static_cast<float>(Data.FrameCount) / static_cast<float>(Data.SampleRate)
		: 0.0f;
	SoundGroup = SOUNDGROUP_Default;
}

ISoundGeneratorPtr UAcRuntimeSoundWave::CreateSoundGenerator(
	const FSoundGeneratorInitParams& InParams)
{
	if (!Pcm.IsValid())
	{
		return nullptr;
	}
	return MakeShared<FAcRuntimeSoundGenerator, ESPMode::ThreadSafe>(
		Pcm.ToSharedRef(), NumChannels, Playback);
}
