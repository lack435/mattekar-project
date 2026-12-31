// ac.Content.CookedSizes: how large packages will be once cooked for Windows, without cooking them (#10444). The content
// gate (tools/ue_content_gate.py) runs it in the editor it starts for the SurfaceResponse tests, and holds the answers to
// the release's package budget.

#include "AssetCompilingManager.h"
#include "Dom/JsonObject.h"
#include "Engine/StreamableRenderAsset.h"
#include "Engine/Texture.h"
#include "Engine/TextureLODSettings.h"
#include "Engine/Texture2D.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "ImageCore.h"
#include "Interfaces/ITargetPlatform.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/OutputDevice.h"
#include "Misc/Parse.h"
#include "PhysicsEngine/BodySetup.h"
#include "PixelFormat.h"
#include "Serialization/ArchiveSavePackageData.h"
#include "Serialization/ArchiveUObject.h"
#include "Serialization/BulkData.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "TextureResource.h"
#include "UObject/ArchiveCookContext.h"
#include "UObject/ObjectSaveContext.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectHash.h"

namespace
{
	/** Counts what an object writes when it is cooked, payloads included, and keeps none of it. */
	class FAcCookedSizeArchive final : public FArchiveUObject
	{
	public:
		explicit FAcCookedSizeArchive(FArchiveSavePackageData& SaveData)
		{
			SetIsSaving(true);
			SetIsPersistent(true);
			SetFilterEditorOnly(true);
			SetUseUnversionedPropertySerialization(true);
			SetSavePackageData(&SaveData);
		}

		int64 GetBytes() const { return Size + PayloadBytes; }

		FString GetArchiveName() const override { return TEXT("FAcCookedSizeArchive"); }
		int64 Tell() override { return Position; }
		int64 TotalSize() override { return Size; }
		void Seek(int64 InPosition) override { Position = InPosition; }
		void Serialize(void*, int64 Length) override
		{
			Position += Length;
			Size = FMath::Max(Size, Position);
		}

		bool SerializeBulkData(FBulkData& BulkData, const FBulkDataSerializationParams&) override
		{
			PayloadBytes += BulkData.GetBulkDataSize();
			return true;
		}

		using FArchiveUObject::operator<<;
		FArchive& operator<<(FName&) override { return CountReference(); }
		FArchive& operator<<(UObject*&) override { return CountReference(); }
		FArchive& operator<<(FObjectPtr&) override { return CountReference(); }
		FArchive& operator<<(FLazyObjectPtr&) override { return CountReference(); }
		FArchive& operator<<(FSoftObjectPtr&) override { return CountReference(); }
		FArchive& operator<<(FSoftObjectPath&) override { return CountReference(); }
		FArchive& operator<<(FWeakObjectPtr&) override { return CountReference(); }

	private:
		FArchive& CountReference()
		{
			Serialize(nullptr, sizeof(int64));
			return *this;
		}

		int64 Position = 0;
		int64 Size = 0;
		int64 PayloadBytes = 0;
	};
}

/** How a format the Windows cook writes stores its texels: this many bytes for each block of BlockSize x BlockSize. */
struct FAcTextureBlock
{
	int64 Bytes = 0;
	int32 BlockSize = 4;
};

static FAcTextureBlock FindTextureBlock(const UTexture& Texture, const FString& Format)
{
	if (Format.EndsWith(TEXT("AutoDXT")))
	{
		// The build picks by what the source holds.
		FImage Image;
		const bool bAlpha = Texture.CompressionForceAlpha ||
			!const_cast<FTextureSource&>(Texture.Source).GetMipImage(Image, 0) || FImageCore::DetectAlphaChannel(Image);
		return {bAlpha ? 16 : 8, 4};
	}
	struct FFormat
	{
		const TCHAR* Name = nullptr;
		FAcTextureBlock Block;
	};
	static const FFormat Formats[] = {
		{TEXT("DXT1"), {8, 4}}, {TEXT("BC4"), {8, 4}}, {TEXT("DXT5"), {16, 4}}, {TEXT("DXT5n"), {16, 4}}, {TEXT("BC5"), {16, 4}},
		{TEXT("BC6H"), {16, 4}}, {TEXT("BC7"), {16, 4}}, {TEXT("G8"), {1, 1}}, {TEXT("G16"), {2, 1}}, {TEXT("R16F"), {2, 1}},
		{TEXT("R5G6B5"), {2, 1}}, {TEXT("BGRA8"), {4, 1}}, {TEXT("XGXR8"), {4, 1}}, {TEXT("R32F"), {4, 1}},
		{TEXT("RGBA16F"), {8, 1}}, {TEXT("RGBA32F"), {16, 1}}};
	for (const FFormat& Known : Formats)
	{
		if (Format == Known.Name || Format.EndsWith(FString(TEXT("_")) + Known.Name))
		{
			return Known.Block;
		}
	}
	return {};
}

/** Worked out from the settings, as building an 8192 px texture takes minutes when nothing has cached it. */
static int64 TextureBytes(const UTexture& Texture, const ITargetPlatform& Platform, FString& OutDetail)
{
	int32 Width = 0;
	int32 Height = 0;
	int32 Slices = 0;
	Texture.GetBuiltTextureSize(&Platform, Width, Height, Slices);
	TArray<TArray<FName>> Formats;
	Texture.GetPlatformTextureFormatNamesWithPrefix(&Platform, Formats);
	const FString Format = Formats.Num() && Formats[0].Num() ? Formats[0][0].ToString() : FString();
	TextureMipGenSettings MipSettings = TMGS_NoMipmaps;
	float Sharpen = 0.0f;
	uint32 KernelSize = 0;
	bool bAverage = false;
	bool bSharpenWithoutColorShift = false;
	bool bBorderColorBlack = false;
	Platform.GetTextureLODSettings().GetMipGenSettings(Texture, MipSettings, Sharpen, KernelSize, bAverage,
		bSharpenWithoutColorShift, bBorderColorBlack);
	const FAcTextureBlock Block = FindTextureBlock(Texture, Format);
	OutDetail = FString::Printf(TEXT("%d x %d %s%s"), Width, Height, *Format,
		MipSettings == TMGS_NoMipmaps ? TEXT("") : TEXT(" with mips"));
	int64 Bytes = 0;
	for (int32 MipWidth = Width, MipHeight = Height; Block.Bytes;
		MipWidth = FMath::Max(MipWidth / 2, 1), MipHeight = FMath::Max(MipHeight / 2, 1))
	{
		Bytes += Block.Bytes * FMath::DivideAndRoundUp(MipWidth, Block.BlockSize) *
			FMath::DivideAndRoundUp(MipHeight, Block.BlockSize) * FMath::Max(Slices, 1);
		if (MipSettings == TMGS_NoMipmaps || (MipWidth == 1 && MipHeight == 1))
		{
			break;
		}
	}
	return Bytes;
}

/** A package's meshes and textures; nothing else comes near the budget, and measuring a material would compile it. */
static TSharedRef<FJsonObject> MeasurePackage(const FString& Name, ITargetPlatform& Platform)
{
	const TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
	UPackage* const Package = LoadPackage(nullptr, *Name, LOAD_NoWarn | LOAD_Quiet);
	if (!Package)
	{
		Row->SetStringField(TEXT("error"), TEXT("the package did not load"));
		return Row;
	}
	FAssetCompilingManager::Get().FinishAllCompilation();
	TArray<UObject*> Objects;
	GetObjectsWithPackage(Package, Objects);
	FArchiveCookContext Context(Package, UE::Cook::ECookType::Unknown, UE::Cook::ECookingDLC::No, &Platform, nullptr);
	FObjectSaveContextData SaveContextData(Package, &Platform, TEXT(""), SAVE_None);
	FObjectSavePackageSerializeContext SaveContext(SaveContextData);
	FArchiveSavePackageData SaveData(SaveContext, &Platform, &Context);
	int64 Bytes = 0;
	TArray<FString> Details;
	for (UObject* const Object : Objects)
	{
		if (const UTexture* const Texture = Cast<UTexture>(Object))
		{
			FString Detail;
			const int64 Added = TextureBytes(*Texture, Platform, Detail);
			if (!Added)
			{
				Row->SetStringField(TEXT("error"), FString::Printf(TEXT("cannot size a texture of %s"), *Detail));
				return Row;
			}
			Bytes += Added;
			Details.Add(Detail);
		}
		else if (Object->IsA<UStreamableRenderAsset>() || Object->IsA<UBodySetup>())
		{
			Object->BeginCacheForCookedPlatformData(&Platform);
			while (!Object->IsCachedCookedPlatformDataLoaded(&Platform))
			{
				FAssetCompilingManager::Get().ProcessAsyncTasks(true);
				FPlatformProcess::Sleep(0.002f);
			}
			FAcCookedSizeArchive Archive(SaveData);
			Object->Serialize(Archive);
			Bytes += Archive.GetBytes();
			Details.Add(FString::Printf(TEXT("%s %.1f MiB"), *Object->GetClass()->GetName(), Archive.GetBytes() / 1048576.0));
		}
	}
	Row->SetNumberField(TEXT("bytes"), static_cast<double>(Bytes));
	Row->SetStringField(TEXT("detail"), FString::Join(Details, TEXT(", ")));
	return Row;
}

static FAutoConsoleCommandWithArgsAndOutputDevice GAcCookedSizesCommand(
	TEXT("ac.Content.CookedSizes"),
	TEXT("Measure how large packages will be cooked for Windows, meshes and textures only. Reads their names, one a line, ")
	TEXT("from cooked-packages.txt in the folder given by -AcCookedSizes=, and answers in cooked-sizes.json there."),
	FConsoleCommandWithArgsAndOutputDeviceDelegate::CreateStatic([](const TArray<FString>&, FOutputDevice& Output)
	{
		// A switch, not an argument: -ExecCmds cannot carry a path with a space or a comma.
		FString Folder;
		TArray<FString> Names;
		ITargetPlatform* const Platform = GetTargetPlatformManagerRef().FindTargetPlatform(TEXT("Windows"));
		if (!Platform || !FParse::Value(FCommandLine::Get(), TEXT("-AcCookedSizes="), Folder) ||
			!FFileHelper::LoadFileToStringArray(Names, *(Folder / TEXT("cooked-packages.txt"))))
		{
			Output.Log(TEXT("ac.Content.CookedSizes: needs -AcCookedSizes=<folder> with cooked-packages.txt, and the Windows platform"));
			return;
		}
		const double Start = FPlatformTime::Seconds();
		const TSharedRef<FJsonObject> Packages = MakeShared<FJsonObject>();
		int32 Measured = 0;
		for (const FString& Name : Names)
		{
			if (Name.IsEmpty())
			{
				continue;
			}
			Packages->SetObjectField(Name, MeasurePackage(Name, *Platform));
			if (++Measured % 64 == 0)
			{
				CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
			}
		}
		FString Text;
		FJsonSerializer::Serialize(Packages, TJsonWriterFactory<>::Create(&Text));
		const bool bSaved = FFileHelper::SaveStringToFile(Text, *(Folder / TEXT("cooked-sizes.json")));
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
		Output.Logf(TEXT("ac.Content.CookedSizes: %d packages in %.1f s%s"), Measured, FPlatformTime::Seconds() - Start,
			bSaved ? TEXT("") : TEXT("; the answer could not be written"));
	}));

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCookedSizesTextureTest, "Mattekar.Content.CookedSizes.Texture",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

/** The size worked out for a texture is what the texture build makes of it. */
bool FAcCookedSizesTextureTest::RunTest(const FString& Parameters)
{
	ITargetPlatform* const Platform = GetTargetPlatformManagerRef().FindTargetPlatform(TEXT("Windows"));
	if (!TestNotNull(TEXT("the Windows target platform"), Platform))
	{
		return false;
	}
	struct FCase
	{
		const TCHAR* Name = nullptr;
		TextureCompressionSettings Compression = TC_Default;
		TextureMipGenSettings Mips = TMGS_SimpleAverage;
		int32 MaxSize = 0;
		uint8 Alpha = 255;
	};
	const FCase Cases[] = {{TEXT("BC7"), TC_BC7}, {TEXT("BC7 held to 64 px"), TC_BC7, TMGS_SimpleAverage, 64},
		{TEXT("BC7 without mips"), TC_BC7, TMGS_NoMipmaps}, {TEXT("opaque default"), TC_Default},
		{TEXT("default with alpha"), TC_Default, TMGS_SimpleAverage, 0, 128}, {TEXT("normal map"), TC_Normalmap},
		{TEXT("uncompressed"), TC_EditorIcon}};
	for (const FCase& Case : Cases)
	{
		UTexture2D* const Texture = NewObject<UTexture2D>(GetTransientPackage(), NAME_None, RF_Transient);
		TArray<FColor> Pixels;
		Pixels.Init(FColor(90, 120, 200, Case.Alpha), 256 * 128);
		Texture->Source.Init(256, 128, 1, 1, TSF_BGRA8, reinterpret_cast<const uint8*>(Pixels.GetData()));
		Texture->CompressionSettings = Case.Compression;
		Texture->MipGenSettings = Case.Mips;
		Texture->MaxTextureSize = Case.MaxSize;
		Texture->BeginCacheForCookedPlatformData(Platform);
		while (!Texture->IsCachedCookedPlatformDataLoaded(Platform))
		{
			FAssetCompilingManager::Get().ProcessAsyncTasks(true);
			FPlatformProcess::Sleep(0.002f);
		}
		int64 Built = 0;
		for (const TPair<FString, FTexturePlatformData*>& Cooked : *Texture->GetCookedPlatformData())
		{
			for (int32 Mip = 0; Cooked.Value && Mip < Cooked.Value->Mips.Num(); ++Mip)
			{
				Built += GPixelFormats[Cooked.Value->PixelFormat].Get2DImageSizeInBytes(
					Cooked.Value->Mips[Mip].SizeX, Cooked.Value->Mips[Mip].SizeY);
			}
		}
		FString Detail;
		TestEqual(FString::Printf(TEXT("%s"), Case.Name), TextureBytes(*Texture, *Platform, Detail), Built);
		TestTrue(FString::Printf(TEXT("%s was built"), Case.Name), Built > 0);
	}
	return true;
}
#endif
