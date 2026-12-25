// UAcAssetLibrary terrain-array members: the Classic cookless terrain array built at load, and the
// World Art rendition switch that swaps in the off-thread-loaded Restored array. Moved verbatim
// from AcAssetLibrary.cpp; members of the same class, defined in their own translation unit.
#include "AcAssetLibrary.h"
#include "AcAssetLibraryUtilities.h"  // FRuntimeTerrainArrayHeader, FAcRestoredTerrainArrayLoad, terrain-array helpers
#include "AcAssetManifestLoaders.h"   // LoadTerrainSplatManifest
#include "Util/AcManifest.h"
#include "AcBridgeLog.h"
#include "AcRuntimeTexture.h"

#include "Async/Async.h"
#include "Engine/Texture.h"
#include "Engine/Texture2DArray.h"
#include "HAL/PlatformTime.h"
#include "Misc/FileHelper.h"
#include "ProfilingDebugging/CsvProfiler.h"
#include "TextureResource.h"
#include "UObject/Package.h"

CSV_DEFINE_CATEGORY(AcTerrainArray, true);

// Any thread: the Classic array's texels and the mips built from them, ready to upload. Null with OutError when the
// file cannot be used.
static TUniquePtr<FTexturePlatformData> ReadClassicTerrainArray(const FString& Path, FString& OutError)
{
	TArray<uint8> Bytes;
	if (Path.IsEmpty() || !FFileHelper::LoadFileToArray(Bytes, *Path))
	{
		OutError = TEXT("unavailable");
		return nullptr;
	}
	AcAssetLibraryPrivate::FRuntimeTerrainArrayHeader Header;
	if (!AcAssetLibraryPrivate::ParseRuntimeTerrainArrayHeader(Bytes, Header) ||
		Header.Version != 1)
	{
		OutError = TEXT("malformed");
		return nullptr;
	}
	TUniquePtr<FTexturePlatformData> Data = MakeUnique<FTexturePlatformData>();
	Data->SizeX = static_cast<int32>(Header.Width);
	Data->SizeY = static_cast<int32>(Header.Height);
	Data->SetNumSlices(static_cast<int32>(Header.Slices));
	Data->PixelFormat = PF_B8G8R8A8;
	FTexture2DMipMap* Top = new FTexture2DMipMap(Data->SizeX, Data->SizeY, static_cast<int32>(Header.Slices));
	Data->Mips.Add(Top);
	const uint8* BasePixels = Bytes.GetData() + Header.HeaderBytes;
	Top->BulkData.Lock(LOCK_READ_WRITE);
	FMemory::Memcpy(Top->BulkData.Realloc(static_cast<int64>(Header.PixelBytes)), BasePixels,
		static_cast<SIZE_T>(Header.PixelBytes));
	Top->BulkData.Unlock();

	// The imported array had generated mips. Build the same simple box-filter chain once at
	// startup so a 512px loose slice does not shimmer across the broad terrain view.
	int32 PreviousWidth = static_cast<int32>(Header.Width);
	int32 PreviousHeight = static_cast<int32>(Header.Height);
	const uint8* PreviousPixels = BasePixels;
	TArray<uint8> PreviousOwned;
	TStaticArray<float, 256> SrgbToLinear;
	for (int32 Value = 0; Value < SrgbToLinear.Num(); ++Value)
	{
		const float Encoded = static_cast<float>(Value) / 255.0f;
		SrgbToLinear[Value] = Encoded <= 0.04045f
			? Encoded / 12.92f : FMath::Pow((Encoded + 0.055f) / 1.055f, 2.4f);
	}
	TStaticArray<uint8, 4097> LinearToSrgb;
	for (int32 Value = 0; Value < LinearToSrgb.Num(); ++Value)
	{
		const float Linear = static_cast<float>(Value) / 4096.0f;
		const float Encoded = Linear <= 0.0031308f
			? Linear * 12.92f : 1.055f * FMath::Pow(Linear, 1.0f / 2.4f) - 0.055f;
		LinearToSrgb[Value] = static_cast<uint8>(FMath::Clamp(
			FMath::RoundToInt(Encoded * 255.0f), 0, 255));
	}
	while (PreviousWidth > 1 || PreviousHeight > 1)
	{
		const int32 MipWidth = FMath::Max(1, PreviousWidth / 2);
		const int32 MipHeight = FMath::Max(1, PreviousHeight / 2);
		TArray<uint8> MipPixels;
		MipPixels.SetNumUninitialized(
			static_cast<int64>(MipWidth) * MipHeight * Header.Slices * 4);
		for (uint32 Slice = 0; Slice < Header.Slices; ++Slice)
		{
			for (int32 Y = 0; Y < MipHeight; ++Y)
			{
				for (int32 X = 0; X < MipWidth; ++X)
				{
					for (int32 Channel = 0; Channel < 4; ++Channel)
					{
						uint32 ByteSum = 0;
						float LinearSum = 0.0f;
						for (int32 DY = 0; DY < 2; ++DY)
						{
							for (int32 DX = 0; DX < 2; ++DX)
							{
								const int32 SX = FMath::Min(PreviousWidth - 1, X * 2 + DX);
								const int32 SY = FMath::Min(PreviousHeight - 1, Y * 2 + DY);
								const int64 Source = ((static_cast<int64>(Slice) * PreviousHeight + SY) *
									PreviousWidth + SX) * 4 + Channel;
								const uint8 Sample = PreviousPixels[Source];
								if (Channel < 3) { LinearSum += SrgbToLinear[Sample]; }
								else { ByteSum += Sample; }
							}
						}
						const int64 Target = ((static_cast<int64>(Slice) * MipHeight + Y) *
							MipWidth + X) * 4 + Channel;
						if (Channel < 3)
						{
							const int32 LinearIndex = FMath::Clamp(
								FMath::RoundToInt(LinearSum * 1024.0f), 0, 4096);
							MipPixels[Target] = LinearToSrgb[LinearIndex];
						}
						else
						{
							MipPixels[Target] = static_cast<uint8>((ByteSum + 2) / 4);
						}
					}
				}
			}
		}
		FTexture2DMipMap* Mip = new FTexture2DMipMap(
			MipWidth, MipHeight, static_cast<int32>(Header.Slices));
		Data->Mips.Add(Mip);
		Mip->BulkData.Lock(LOCK_READ_WRITE);
		void* MipDest = Mip->BulkData.Realloc(MipPixels.Num());
		FMemory::Memcpy(MipDest, MipPixels.GetData(), MipPixels.Num());
		Mip->BulkData.Unlock();
		PreviousWidth = MipWidth;
		PreviousHeight = MipHeight;
		PreviousOwned = MoveTemp(MipPixels);
		PreviousPixels = PreviousOwned.GetData();
	}
	FAcRuntimeTexture::FreeMipsOnUpload(*Data);
	return Data;
}

// Game thread: the texture over what ReadClassicTerrainArray read, uploading it.
static UTexture2DArray* CreateClassicTerrainArray(TUniquePtr<FTexturePlatformData>&& Data)
{
	CSV_SCOPED_TIMING_STAT(AcTerrainArray, CreateClassic);
	const int32 Width = Data->SizeX;
	const int32 Height = Data->SizeY;
	const int32 Slices = Data->GetNumSlices();
	const int32 MipCount = Data->Mips.Num();
	UTexture2DArray* Array = NewObject<UTexture2DArray>(GetTransientPackage(),
		MakeUniqueObjectName(GetTransientPackage(), UTexture2DArray::StaticClass(), TEXT("AcRuntimeTerrainArray")),
		RF_Transient);
	Array->SetPlatformData(Data.Release());
	Array->bNotOfflineProcessed = true;
	Array->SRGB = true;
	Array->NeverStream = true;
	Array->Filter = TF_Default; // Honor the world's anisotropic texture-group sampler.
	Array->UpdateResource();
	UE_LOG(LogAcAssets, Display, TEXT("loaded cookless terrain array: %dx%d x %d, %d mips"),
		Width, Height, Slices, MipCount);
	return Array;
}

static FString FindClassicTerrainArrayPath()
{
	return AcUtil::AcLooseArtifactPath(TEXT("runtime-terrain-array.acta"));
}

void UAcAssetLibrary::LoadTerrainSplatManifest()
{
	AcAssetLibraryPrivate::LoadTerrainSplatManifest(SplatMaterial, ClassicSplatArray, SplatArray, AppliedTerrainRendition, WorldOriginMPC,
		TerrainRepeatCentimeters);
	// The Classic terrain array is always the runtime-built one: the authored splat manifest carries
	// no imported Classic array (DAT-derived Classic world art is runtime-only for every session kind).
	// Read on the game thread: the first ground needs an array, and the Restored one, where it is used, comes later.
	const FString Path = FindClassicTerrainArrayPath();
	FString Error;
	TUniquePtr<FTexturePlatformData> Data = ReadClassicTerrainArray(Path, Error);
	ClassicSplatArray = Data ? CreateClassicTerrainArray(MoveTemp(Data)) : nullptr;
	if (!ClassicSplatArray)
	{
		UE_LOG(LogAcAssets, Error, TEXT("cookless terrain array %s: %s"), *Error, *Path);
	}
	SplatArray = ClassicSplatArray;
}

void UAcAssetLibrary::ApplyWorldArtRenditionToTerrain(
	uint8 WorldArtEffective, uint8 WorldArtRequested)
{
	// The terrain uses the highest array at or below the committed World Art effective (ADR 0028
	// per-target downward fallback): Remastered has no terrain array of its own, so Remastered and
	// Restored both use the Restored array once it is built, else Classic. The first commit that
	// can use it starts the off-thread read; PollRestoredTerrainArray re-applies once it is built.
	CommittedWorldArtEffective = WorldArtEffective;
	const EMattekarRenditionChoiceV1 Effective =
		static_cast<EMattekarRenditionChoiceV1>(WorldArtEffective);
	const bool bWantsRestored = AcAssetLibraryPrivate::SelectTerrainArrayRendition(Effective, true) ==
		EMattekarRenditionChoiceV1::Restored;
	if (bWantsRestored)
	{
		StartRestoredTerrainArrayLoad();
	}
	// The Classic array is let go while the Restored one draws. Back on Classic the ground keeps the Restored array until
	// PollClassicTerrainArray has read the other again.
	const bool bWaitsForClassic = !bWantsRestored && !ClassicSplatArray && RestoredSplatArray;
	if (bWaitsForClassic)
	{
		StartClassicTerrainArrayRead(FindClassicTerrainArrayPath());
	}
	const bool bRestored = bWaitsForClassic || AcAssetLibraryPrivate::SelectTerrainArrayRendition(
		Effective, RestoredSplatArray != nullptr) == EMattekarRenditionChoiceV1::Restored;
	UTexture* Desired = bRestored ? RestoredSplatArray.Get() : ClassicSplatArray.Get();
	const uint8 DesiredRendition = bRestored
		? static_cast<uint8>(EMattekarRenditionChoiceV1::Restored)
		: static_cast<uint8>(EMattekarRenditionChoiceV1::Classic);
	if (SplatArray == Desired && AppliedTerrainRendition == DesiredRendition &&
		RequestedTerrainRendition == WorldArtRequested)
	{
		return; // idempotent: already applied (an unrelated family's transition is a no-op here)
	}
	SplatArray = Desired;
	if (bRestored && bWantsRestored)
	{
		ClassicSplatArray = nullptr;   // 44 MB of video memory nothing draws (#9608)
	}
	AppliedTerrainRendition = DesiredRendition;
	RequestedTerrainRendition = WorldArtRequested;
	// Name all three: the array alone misled a packaged-player investigation (issue #1542) into
	// reading the array as "the request was downgraded". The Remastered ground surfaces (Holtburg
	// turf, road paving, volcanic crust) key off the REQUESTED rendition and draw over whichever
	// array is applied here.
	auto ChoiceName = [](uint8 Choice) -> const TCHAR*
	{
		switch (static_cast<EMattekarRenditionChoiceV1>(Choice))
		{
		case EMattekarRenditionChoiceV1::Restored: return TEXT("Restored");
		case EMattekarRenditionChoiceV1::Remastered: return TEXT("Remastered");
		default: return TEXT("Classic");
		}
	};
	UE_LOG(LogAcAssets, Log,
		TEXT("terrain World Art rendition applied: requested=%s effective=%s array=%s%s"),
		ChoiceName(WorldArtRequested), ChoiceName(WorldArtEffective),
		bRestored ? TEXT("Restored") : TEXT("Classic"),
		bWantsRestored && !bRestored
			? (RestoredTerrainArrayLoad.IsValid()
				? TEXT(" (Restored array loading)") : TEXT(" (Restored array unavailable)"))
			: TEXT(""));
	// The world streamer (subscribed) rebinds TerrainArray on already-resident per-landblock terrain
	// MIDs and the shared region MID; blocks streamed after this read SplatArray at spawn (655).
	CSV_SCOPED_TIMING_STAT(AcTerrainArray, ApplyToGround);
	OnTerrainSplatArrayChanged.Broadcast();
}

void UAcAssetLibrary::StartClassicTerrainArrayRead(const FString& Path)
{
	if (ClassicTerrainArrayLoad.IsValid() || bClassicTerrainArrayFailed)
	{
		return;
	}
	ClassicTerrainArrayLoad = MakeShared<FAcClassicTerrainArrayLoad>();
	ClassicTerrainArrayLoad->Path = Path;
	ClassicTerrainArrayLoad->Result = Async(EAsyncExecution::ThreadPool, [Path]()
	{
		FAcClassicTerrainArrayLoad::FPayload Payload;
		Payload.Data = ReadClassicTerrainArray(Path, Payload.Error);
		return Payload;
	});
}

void UAcAssetLibrary::PollClassicTerrainArray()
{
	// While hibernated the result waits: uploading it would take back the memory hibernation freed.
	if (bWorldPresentationHibernated || !ClassicTerrainArrayLoad.IsValid() || !ClassicTerrainArrayLoad->Result.IsReady())
	{
		return;
	}
	const FString Path = ClassicTerrainArrayLoad->Path;
	FAcClassicTerrainArrayLoad::FPayload Payload = ClassicTerrainArrayLoad->Result.Consume();
	ClassicTerrainArrayLoad.Reset();
	if (!Payload.Data)
	{
		bClassicTerrainArrayFailed = true;
		UE_LOG(LogAcAssets, Error, TEXT("Classic terrain array %s: %s; the ground keeps the Restored one"),
			*Payload.Error, *Path);
		return;
	}
	if (static_cast<EMattekarRenditionChoiceV1>(CommittedWorldArtEffective) != EMattekarRenditionChoiceV1::Classic)
	{
		return;   // switched back meanwhile
	}
	ClassicSplatArray = CreateClassicTerrainArray(MoveTemp(Payload.Data));
	ApplyWorldArtRenditionToTerrain(CommittedWorldArtEffective, RequestedTerrainRendition);
}

void UAcAssetLibrary::StartRestoredTerrainArrayLoad()
{
	if (RestoredSplatArray != nullptr || RestoredTerrainArrayLoad.IsValid() || bRestoredTerrainArrayFailed)
	{
		return;
	}
	const FString Path = AcUtil::AcLooseArtifactPath(TEXT("runtime-terrain-array-restored.acta"));
	if (Path.IsEmpty())
	{
		bRestoredTerrainArrayFailed = true;
		// An accepted Local set without the artifact is a supported configuration (Remastered with
		// no Restored array draws Classic); one that lists it but cannot open it is a corrupt install.
		if (FMattekarContentBootstrap::GetSnapshot().FindLooseArtifact(
				TEXT("AcAssets/runtime-terrain-array-restored.acta")) != nullptr)
		{
			UE_LOG(LogAcAssets, Error,
				TEXT("the accepted Local set lists the Restored terrain array but it cannot be opened; ")
				TEXT("World Art terrain stays Classic"));
		}
		else
		{
			UE_LOG(LogAcAssets, Warning,
				TEXT("the accepted Local set has no Restored terrain array; World Art terrain stays Classic"));
		}
		return;
	}
	StartRestoredTerrainArrayRead(Path);
}

void UAcAssetLibrary::StartRestoredTerrainArrayRead(const FString& Path)
{
	RestoredTerrainArrayLoad = MakeShared<FAcRestoredTerrainArrayLoad>();
	RestoredTerrainArrayLoad->Path = Path;
	RestoredTerrainArrayLoad->Result = Async(EAsyncExecution::ThreadPool, [Path]()
	{
		FAcRestoredTerrainArrayLoad::FPayload Payload;
		const double Started = FPlatformTime::Seconds();
		if (!FFileHelper::LoadFileToArray(Payload.Bytes, *Path))
		{
			Payload.Error = TEXT("unreadable");
		}
		else if (!AcAssetLibraryPrivate::ParseRuntimeTerrainArrayHeader(Payload.Bytes, Payload.Header) ||
			Payload.Header.Version != 2)
		{
			Payload.Error = TEXT("malformed");
		}
		Payload.ReadSeconds = FPlatformTime::Seconds() - Started;
		return Payload;
	});
}

void UAcAssetLibrary::PollRestoredTerrainArray()
{
	if (!RestoredTerrainArrayLoad.IsValid() || !RestoredTerrainArrayLoad->Result.IsReady())
	{
		return;
	}
	const FString Path = RestoredTerrainArrayLoad->Path;
	FAcRestoredTerrainArrayLoad::FPayload Payload = RestoredTerrainArrayLoad->Result.Consume();
	RestoredTerrainArrayLoad.Reset();
	const double Started = FPlatformTime::Seconds();
	UTexture2DArray* Array = Payload.Error.IsEmpty()
		? AcAssetLibraryPrivate::CreateBc1RuntimeTerrainArray(Payload.Bytes, Payload.Header,
			MakeUniqueObjectName(GetTransientPackage(), UTexture2DArray::StaticClass(),
				TEXT("AcRuntimeTerrainArrayRestored")))
		: nullptr;
	if (Array == nullptr)
	{
		bRestoredTerrainArrayFailed = true;
		UE_LOG(LogAcAssets, Error, TEXT("Restored terrain array %s: %s; World Art terrain stays Classic"),
			Payload.Error.IsEmpty() ? TEXT("could not be built") : *Payload.Error, *Path);
		return;
	}
	RestoredSplatArray = Array;
	UE_LOG(LogAcAssets, Display,
		TEXT("loaded Restored terrain array: %ux%u x %u, BC1, %u mips (read %.1f ms off the game thread, "
			 "built %.1f ms)"),
		Payload.Header.Width, Payload.Header.Height, Payload.Header.Slices, Payload.Header.MipCount,
		Payload.ReadSeconds * 1000.0, (FPlatformTime::Seconds() - Started) * 1000.0);
	if (AcAssetLibraryPrivate::SelectTerrainArrayRendition(
			static_cast<EMattekarRenditionChoiceV1>(CommittedWorldArtEffective), true) ==
		EMattekarRenditionChoiceV1::Restored)
	{
		ApplyWorldArtRenditionToTerrain(CommittedWorldArtEffective, RequestedTerrainRendition);
	}
}
