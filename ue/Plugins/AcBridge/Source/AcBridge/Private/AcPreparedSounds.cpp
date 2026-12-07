#include "AcPreparedSounds.h"

#include "Audio.h" // FWaveModInfo
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

// Defensive bounds, not a budget: each shipped folder is a few MB.
static constexpr int32 MaxPreparedSounds = 32;
static constexpr int64 MaxPreparedSoundBytes = 16ll * 1024 * 1024;
static constexpr int64 MaxPreparedManifestBytes = 64 * 1024;

static bool ReadPreparedWave(const FString& Path, FAcRuntimeSoundData& OutData)
{
	const int64 Size = IFileManager::Get().FileSize(*Path);
	TArray<uint8> Bytes;
	FWaveModInfo Wave{};
	if (Size < 44 || Size > MaxPreparedSoundBytes || !FFileHelper::LoadFileToArray(Bytes, *Path)
		|| !Wave.ReadWaveInfo(Bytes.GetData(), Bytes.Num())
		|| !Wave.pFormatTag || *Wave.pFormatTag != 1
		|| !Wave.pChannels || *Wave.pChannels < 1 || *Wave.pChannels > 2
		|| !Wave.pBitsPerSample || *Wave.pBitsPerSample != 16
		|| !Wave.pSamplesPerSec || *Wave.pSamplesPerSec < 8000 || *Wave.pSamplesPerSec > 96000
		|| !Wave.SampleDataStart || Wave.SampleDataSize < 4
		|| Wave.SampleDataSize % (2 * *Wave.pChannels) != 0
		|| Wave.SampleDataStart < Bytes.GetData()
		|| Wave.SampleDataStart + Wave.SampleDataSize > Bytes.GetData() + Bytes.Num())
	{
		return false;
	}
	OutData.SampleRate = static_cast<int32>(*Wave.pSamplesPerSec);
	OutData.NumChannels = static_cast<int32>(*Wave.pChannels);
	OutData.FrameCount = static_cast<int32>(Wave.SampleDataSize / (2 * *Wave.pChannels));
	OutData.Pcm.SetNumUninitialized(static_cast<int32>(Wave.SampleDataSize / 2));
	for (int32 Index = 0; Index < OutData.Pcm.Num(); ++Index)
	{
		const uint8* Data = Wave.SampleDataStart + Index * 2;
		OutData.Pcm[Index] = static_cast<int16>(static_cast<uint16>(Data[0] | (Data[1] << 8)));
	}
	return true;
}

namespace AcPreparedSounds
{
	FString ShippedDirectory(const TCHAR* Folder)
	{
#if WITH_EDITOR
		return FPaths::ProjectDir() / TEXT("SourceArt/Mattekar/Audio") / Folder;
#else
		return FPaths::ProjectContentDir() / TEXT("Mattekar/Audio") / Folder;
#endif
	}

	bool Load(const FString& Directory, TArray<FSound>& OutSounds, FString& OutError)
	{
		OutSounds.Reset();
		OutError.Reset();
		const FString ManifestPath = Directory / TEXT("manifest.json");
		FString Json;
		TSharedPtr<FJsonObject> Manifest;
		const TArray<TSharedPtr<FJsonValue>>* Entries = nullptr;
		if (IFileManager::Get().FileSize(*ManifestPath) > MaxPreparedManifestBytes
			|| !FFileHelper::LoadFileToString(Json, *ManifestPath)
			|| !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Manifest)
			|| !Manifest || !Manifest->TryGetArrayField(TEXT("sounds"), Entries)
			|| Entries->IsEmpty() || Entries->Num() > MaxPreparedSounds)
		{
			OutError = TEXT("missing or invalid sound manifest");
			return false;
		}
		for (const TSharedPtr<FJsonValue>& Entry : *Entries)
		{
			const TSharedPtr<FJsonObject>* Object = nullptr;
			FString File;
			FSound Sound;
			if (!Entry || !Entry->TryGetObject(Object) || !Object || !Object->IsValid()
				|| !(*Object)->TryGetStringField(TEXT("file"), File)
				|| !(*Object)->TryGetStringField(TEXT("role"), Sound.Role)
				|| File.IsEmpty() || File.Contains(TEXT("..")) || File.Contains(TEXT("/"))
				|| File.Contains(TEXT("\\")) || File.Contains(TEXT(":")) || !File.EndsWith(TEXT(".wav")))
			{
				OutSounds.Reset();
				OutError = TEXT("invalid sound entry; expected a local WAV filename and a role");
				return false;
			}
			if (!ReadPreparedWave(Directory / File, Sound.Data))
			{
				OutSounds.Reset();
				OutError = FString::Printf(TEXT("missing, invalid or oversized PCM16 WAV: %s"), *File);
				return false;
			}
			OutSounds.Add(MoveTemp(Sound));
		}
		return true;
	}
}
