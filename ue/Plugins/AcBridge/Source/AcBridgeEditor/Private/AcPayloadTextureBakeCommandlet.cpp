#include "AcPayloadTextureBakeCommandlet.h"

#include "DDSFile.h"
#include "Engine/Texture2D.h"
#include "HAL/FileManager.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "HAL/PlatformProcess.h"
#include "Interfaces/ITargetPlatform.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "Templates/UniquePtr.h"
#include "AssetCompilingManager.h"
#include "TextureResource.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

DEFINE_LOG_CATEGORY_STATIC(LogAcPayloadTextureBake, Log, All);

namespace
{
	struct FPayloadMapKind
	{
		const TCHAR* Stem;
		TextureCompressionSettings Compression;
		bool bSRGB;
	};
}

// The material's sampling decides each format (ue/Tools/build_creature_pilot_material.py): colour maps
// are sRGB, the normal and region mask are read as linear RGB(A), roughness and metallic only by .R.
static const FPayloadMapKind GPayloadMaps[] = {
	{TEXT("base-color"), TC_BC7, true},
	{TEXT("emissive"), TC_BC7, true},
	{TEXT("normal"), TC_BC7, false},
	{TEXT("regions-skin-cloth-metal"), TC_BC7, false},
	{TEXT("roughness"), TC_Alpha, false},   // BC4 of the red channel
	{TEXT("metallic"), TC_Alpha, false},
	{TEXT("mail"), TC_Alpha, false},   // the mail mask, read by .R (ADR 0056)
	{TEXT("wet"), TC_Alpha, false},   // the wet ichor coat mask, read by .R (fx-6)
	{TEXT("faces"), TC_BC7, true},   // the retail looks' faces, alpha their coverage (faces.json)
	{TEXT("faces-glow"), TC_BC7, true},   // what glows under each face, laid out as faces.png
	{TEXT("ao"), TC_Alpha, false},   // the baked ambient occlusion, read by .R (#8962)
};

static UE::DDS::EDXGIFormat AcDdsFormat(EPixelFormat Format, bool bSRGB)
{
	using UE::DDS::EDXGIFormat;
	switch (Format)
	{
	case PF_BC7: return bSRGB ? EDXGIFormat::BC7_UNORM_SRGB : EDXGIFormat::BC7_UNORM;
	case PF_BC4: return EDXGIFormat::BC4_UNORM;
	default: return EDXGIFormat::UNKNOWN;
	}
}

static bool AcBakePayloadMap(const FString& PngPath, const FPayloadMapKind& Kind, FString& OutError)
{
	TArray64<uint8> PngBytes;
	FImage Source;
	if (!FFileHelper::LoadFileToArray(PngBytes, *PngPath) ||
		!FImageUtils::DecompressImage(PngBytes.GetData(), PngBytes.Num(), Source))
	{
		OutError = TEXT("cannot decode");
		return false;
	}
	// A data map's stored values are what the material samples (and the PNG upload drew): keep them as they
	// are. An 8-bit PNG decodes tagged sRGB, so asking for Linear here would convert them (128 -> 55).
	Source.ChangeFormat(ERawImageFormat::BGRA8, Kind.bSRGB ? EGammaSpace::sRGB : Source.GammaSpace);
	UTexture2D* Texture = NewObject<UTexture2D>(GetTransientPackage(), NAME_None, RF_Transient);
	Texture->PreEditChange(nullptr);
	Texture->Source.Init(Source.SizeX, Source.SizeY, 1, 1, TSF_BGRA8, Source.RawData.GetData());
	Texture->SRGB = Kind.bSRGB;
	Texture->CompressionSettings = Kind.Compression;
	Texture->MipGenSettings = TMGS_FromTextureGroup;
	Texture->LODGroup = TEXTUREGROUP_World;
	// The project's cooked textures give up some quality for size (DefaultEngine.ini); creatures and items do not (#10448).
	Texture->LossyCompressionAmount = TLCA_None;
	// Every mip inline in the platform data, none left to stream from the derived data cache.
	Texture->NeverStream = true;
	Texture->PostEditChange();
	// A commandlet cannot render, so the running platform's data is never built; build Windows' cooked
	// data instead, as a cook would. That is what a packaged Windows build of a texture asset ships.
	ITargetPlatform* Platform = GetTargetPlatformManagerRef().FindTargetPlatform(TEXT("Windows"));
	if (!Platform)
	{
		OutError = TEXT("no Windows target platform");
		return false;
	}
	Texture->BeginCacheForCookedPlatformData(Platform);
	while (!Texture->IsCachedCookedPlatformDataLoaded(Platform))
	{
		FAssetCompilingManager::Get().ProcessAsyncTasks(true);
		FPlatformProcess::Sleep(0.01f);
	}
	FTexturePlatformData* Data = nullptr;
	for (const TPair<FString, FTexturePlatformData*>& Cooked : *Texture->GetCookedPlatformData())
	{
		Data = Cooked.Value;
	}
	const UE::DDS::EDXGIFormat Format = Data ? AcDdsFormat(Data->PixelFormat, Kind.bSRGB) : UE::DDS::EDXGIFormat::UNKNOWN;
	if (Format == UE::DDS::EDXGIFormat::UNKNOWN || Data->Mips.IsEmpty())
	{
		OutError = FString::Printf(TEXT("the texture build gave %s, not BC7/BC4"),
			Data ? GetPixelFormatString(Data->PixelFormat) : TEXT("nothing"));
		return false;
	}
	const int32 MipCount = Data->Mips.Num();
	UE::DDS::EDDSError DdsError = UE::DDS::EDDSError::OK;
	TUniquePtr<UE::DDS::FDDSFile> Dds(UE::DDS::FDDSFile::CreateEmpty2D(Data->Mips[0].SizeX, Data->Mips[0].SizeY, MipCount,
		Format, UE::DDS::FDDSFile::CREATE_FLAG_NONE, &DdsError));
	if (!Dds || DdsError != UE::DDS::EDDSError::OK)
	{
		OutError = TEXT("cannot create the DDS");
		return false;
	}
	for (int32 Mip = 0; Mip < MipCount; ++Mip)
	{
		// NeverStream keeps every built mip inline in the platform data.
		FByteBulkData& Bulk = Data->Mips[Mip].BulkData;
		const int64 Size = Bulk.GetBulkDataSize();
		const void* Bytes = Size > 0 ? Bulk.LockReadOnly() : nullptr;
		ON_SCOPE_EXIT { if (Bytes) { Bulk.Unlock(); } };
		if (!Bytes || Size != Dds->Mips[Mip].DataSize)
		{
			OutError = FString::Printf(TEXT("mip %d is %lld bytes, the DDS expects %lld"), Mip, Size, Dds->Mips[Mip].DataSize);
			return false;
		}
		FMemory::Memcpy(Dds->Mips[Mip].Data, Bytes, Size);
	}
	TArray64<uint8> Bytes;
	if (Dds->WriteDDS(Bytes, UE::DDS::EDDSFormatVersion::D3D10) != UE::DDS::EDDSError::OK)
	{
		OutError = TEXT("cannot write the DDS");
		return false;
	}
	const FString DdsPath = FPaths::ChangeExtension(PngPath, TEXT("dds"));
	if (!FFileHelper::SaveArrayToFile(Bytes, *DdsPath))
	{
		OutError = FString::Printf(TEXT("cannot save %s"), *DdsPath);
		return false;
	}
	UE_LOG(LogAcPayloadTextureBake, Display, TEXT("AC_PAYLOAD_TEXTURE %s -> %s %dx%d %d mips %lld bytes"), *FPaths::GetCleanFilename(PngPath),
		UE::DDS::DXGIFormatGetName(Format), Data->Mips[0].SizeX, Data->Mips[0].SizeY, MipCount, Bytes.Num());
	return true;
}

/** Bake every map of one payload directory; false (logged) on the first map that fails or when it has none. */
static bool AcBakePayloadDirectory(const FString& Directory)
{
	int32 Baked = 0;
	for (const FPayloadMapKind& Kind : GPayloadMaps)
	{
		const FString Png = FPaths::Combine(Directory, FString(Kind.Stem) + TEXT(".png"));
		if (!IFileManager::Get().FileExists(*Png))
		{
			continue;
		}
		FString Error;
		if (!AcBakePayloadMap(Png, Kind, Error))
		{
			UE_LOG(LogAcPayloadTextureBake, Error, TEXT("AC_PAYLOAD_TEXTURE %s: %s"), *Png, *Error);
			return false;
		}
		++Baked;
	}
	UE_LOG(LogAcPayloadTextureBake, Display, TEXT("AC_PAYLOAD_TEXTURE baked %d maps in %s"), Baked, *Directory);
	return Baked > 0;
}

int32 UAcPayloadTextureBakeCommandlet::Main(const FString& Params)
{
	// One directory, or a list file of them (one per line) so a batch of payloads pays for one editor start.
	TArray<FString> Directories;
	FString Directory;
	FString ListFile;
	if (FParse::Value(*Params, TEXT("Directory="), Directory))
	{
		Directories.Add(Directory);
	}
	else if (FParse::Value(*Params, TEXT("DirectoryList="), ListFile))
	{
		FFileHelper::LoadFileToStringArray(Directories, *ListFile);
	}
	Directories.RemoveAll([](const FString& Line) { return Line.TrimStartAndEnd().IsEmpty(); });
	if (Directories.IsEmpty())
	{
		UE_LOG(LogAcPayloadTextureBake, Error,
			TEXT("Usage: -run=AcBridgeEditor.AcPayloadTextureBake -Directory=<payload directory> | -DirectoryList=<file>"));
		return 1;
	}
	for (const FString& Line : Directories)
	{
		const FString Target = Line.TrimStartAndEnd();
		if (!IFileManager::Get().DirectoryExists(*Target))
		{
			UE_LOG(LogAcPayloadTextureBake, Error, TEXT("AC_PAYLOAD_TEXTURE %s: no such directory"), *Target);
			return 1;
		}
		if (!AcBakePayloadDirectory(Target))
		{
			return 1;
		}
		// Each map's source and built data is a transient texture; let a long batch release them as it goes.
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	}
	return 0;
}
