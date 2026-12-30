#include "AcCreaturePilotMaterial.h"
#include "DDSFile.h"
#include "Engine/Texture2D.h"
#include "HAL/FileManager.h"
#include "ImageCore.h"
#include "ImageCoreUtils.h"
#include "ImageUtils.h"
#include "TextureResource.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Templates/UniquePtr.h"
#include "UObject/Package.h"

THIRD_PARTY_INCLUDES_START
#define BCDEC_STATIC
#define BCDEC_IMPLEMENTATION
#include "third_party/bcdec/bcdec.h"
THIRD_PARTY_INCLUDES_END

bool AcPayloadMapExists(const FString& Directory, const TCHAR* Name)
{
	const FString Path = FPaths::Combine(Directory, Name);
	return FPaths::FileExists(Path) || FPaths::FileExists(FPaths::ChangeExtension(Path, TEXT("dds")));
}

bool AcCreaturePilotMaterialFiles(const FString& Directory, TArray<FString>& Files, FString& Error)
{
	Files = {TEXT("base-color.png")};
	int32 Count = 0;
	for (const TCHAR* Name : {TEXT("normal.png"),TEXT("roughness.png"),TEXT("metallic.png")})
	{
		if (AcPayloadMapExists(Directory,Name)) { Files.Add(Name); ++Count; }
	}
	if (Count != 0 && Count != 3)
	{ Error = TEXT("authored material requires the complete normal/roughness/metallic trio"); Files.Reset(); return false; }
	return true;
}

// Any thread: every pixel of the block decodes to the same value.
static bool AcIsFlatBlock(const uint8* Block, EPixelFormat Format)
{
	if (Format == PF_BC4)
	{
		// The GPU interpolates BC4 finer than 8 bits, so equal 8-bit pixels do not prove one value; equal selectors do.
		// Sixteen of 3 bits follow the two endpoints.
		uint64 Bits = 0;
		FMemory::Memcpy(&Bits, Block, BCDEC_BC4_BLOCK_SIZE);
		const uint64 Selectors = Bits >> 16;
		constexpr uint64 EverySelectorOne = 0x249249249249ull;
		return Selectors == (Selectors & 7) * EverySelectorOne;
	}
	// BC7 decodes to exact 8-bit values.
	FColor Pixels[4 * 4];
	bcdec_bc7(Block, Pixels, 4 * sizeof(FColor));
	return FMemory::Memcmp(Pixels, Pixels + 1, sizeof(Pixels) - sizeof(FColor)) == 0;
}

/**
 * Any thread: a map holding one value throughout, as most items' normal maps do, becomes a single block of it (#9608):
 * every sample reads what it did, from 16 bytes instead of up to several megabytes. Only where one block repeats
 * through every mip; any other map is left alone.
 */
static void AcCollapseFlatMipChain(FAcCreaturePilotMaterialMaps::FMipChain& Chain)
{
	const int64 BlockBytes = Chain.Format == PF_BC4 ? BCDEC_BC4_BLOCK_SIZE : BCDEC_BC7_BLOCK_SIZE;
	const uint8* Bytes = Chain.Bytes.GetData();
	// Equal to itself one block further on: every block is the first one.
	if (Chain.Bytes.Num() <= BlockBytes || FMemory::Memcmp(Bytes, Bytes + BlockBytes, Chain.Bytes.Num() - BlockBytes) != 0 ||
		!AcIsFlatBlock(Bytes, Chain.Format))
	{
		return;
	}
	Chain.Bytes = TArray64<uint8>(Bytes, BlockBytes);
	Chain.Mips = {{4, 4, 0, BlockBytes}};
}

/**
 * A baked map (#4394): block-compressed with its whole mip chain, uploaded as it is. The DDS carries
 * the colour space (BC7 sRGB for colour maps, BC7 linear for data, BC4 for single-channel masks), so a
 * stale or foreign file is refused rather than drawn with the wrong format. A 2D DX10 DDS stores its mips
 * one after another from the largest, so a read from mip First seeks past the larger ones and reads the rest
 * (ADR 0057 Far maps): MaxEdge above 0 starts at the largest mip no edge of which passes it. Any thread.
 */
static bool AcReadPayloadDds(const FString& Path, int32 MaxEdge, FAcCreaturePilotMaterialMaps::FMipChain& Out, FString& Error)
{
	Out = {};
	const TUniquePtr<FArchive> File(IFileManager::Get().CreateFileReader(*Path));
	if (!File) { Error = TEXT("cannot read"); return false; }
	// The magic, DDS_HEADER and DDS_HEADER_DXT10.
	constexpr int64 HeaderBytes = 4 + 124 + 20;
	uint8 Header[HeaderBytes] = {};
	if (File->TotalSize() < HeaderBytes) { Error = TEXT("not a 2D DDS"); return false; }
	File->Serialize(Header, HeaderBytes);
	const auto Word = [&Header](int32 Offset)
	{
		uint32 Value = 0;
		FMemory::Memcpy(&Value, Header + Offset, sizeof(Value));
		return Value;
	};
	const uint32 Height = Word(12), Width = Word(16), MipCount = FMath::Max(Word(28), 1u);
	const uint32 Dxgi = Word(128), Dimension = Word(132), MiscFlags = Word(136), ArraySize = Word(140);
	// DXGI_FORMAT_BC7_UNORM_SRGB, _BC7_UNORM and _BC4_UNORM; D3D10_RESOURCE_DIMENSION_TEXTURE2D.
	constexpr uint32 Bc7Srgb = 99, Bc7 = 98, Bc4 = 80, Texture2D = 3;
	if (FMemory::Memcmp(Header, "DDS ", 4) != 0 || Word(4) != 124 || FMemory::Memcmp(Header + 84, "DX10", 4) != 0 ||
		Dimension != Texture2D || ArraySize != 1 || MiscFlags != 0 || Width < 1 || Height < 1 || Width > 16384 ||
		Height > 16384 || MipCount > 1u + FMath::FloorLog2(FMath::Max(Width, Height)))
	{
		Error = TEXT("not a 2D DDS"); return false;
	}
	if (Dxgi != Bc7Srgb && Dxgi != Bc7 && Dxgi != Bc4) { Error = FString::Printf(TEXT("unexpected format %u"), Dxgi); return false; }
	Out.Format = Dxgi == Bc4 ? PF_BC4 : PF_BC7;
	Out.bSRGB = Dxgi == Bc7Srgb;
	const int64 BlockBytes = Dxgi == Bc4 ? 8 : 16;
	int64 Skip = 0, Total = 0;
	int32 First = 0;
	for (uint32 Mip = 0; Mip < MipCount; ++Mip)
	{
		const int32 MipWidth = static_cast<int32>(FMath::Max(Width >> Mip, 1u));
		const int32 MipHeight = static_cast<int32>(FMath::Max(Height >> Mip, 1u));
		const int64 Size = int64((MipWidth + 3) / 4) * ((MipHeight + 3) / 4) * BlockBytes;
		const bool bTooLarge = MaxEdge > 0 && FMath::Max(MipWidth, MipHeight) > MaxEdge && Mip + 1 < MipCount;
		if (bTooLarge && Out.Mips.IsEmpty()) { Skip += Size; ++First; }
		else { Out.Mips.Add({MipWidth, MipHeight, Total - Skip, Size}); }
		Total += Size;
	}
	if (HeaderBytes + Total != File->TotalSize()) { Error = TEXT("its size does not match its mips"); return false; }
	Out.Bytes.SetNumUninitialized(Total - Skip);
	File->Seek(HeaderBytes + Skip);
	File->Serialize(Out.Bytes.GetData(), Out.Bytes.Num());
	if (File->IsError()) { Error = TEXT("cannot read"); Out = {}; return false; }
	AcCollapseFlatMipChain(Out);
	return true;
}

// Any thread: the pixels of a map AcReadPayloadDds read, as a texture holds them.
static TUniquePtr<FTexturePlatformData> AcMakePayloadTextureData(const FAcCreaturePilotMaterialMaps::FMipChain& Chain)
{
	const FAcCreaturePilotMaterialMaps::FMipChain::FMip& Top = Chain.Mips[0];
	const FPixelFormatInfo& Format = GPixelFormats[Chain.Format];
	// A block-compressed texture is a whole number of blocks.
	if (Top.Width % Format.BlockSizeX != 0 || Top.Height % Format.BlockSizeY != 0) { return nullptr; }
	TUniquePtr<FTexturePlatformData> Data = MakeUnique<FTexturePlatformData>();
	Data->SizeX = Top.Width;
	Data->SizeY = Top.Height;
	Data->SetNumSlices(1);
	Data->PixelFormat = Chain.Format;
	for (const FAcCreaturePilotMaterialMaps::FMipChain::FMip& Source : Chain.Mips)
	{
		FTexture2DMipMap* Target = new FTexture2DMipMap(Source.Width, Source.Height);
		Data->Mips.Add(Target);
		Target->BulkData.Lock(LOCK_READ_WRITE);
		FMemory::Memcpy(Target->BulkData.Realloc(Source.Size), Chain.Bytes.GetData() + Source.Offset, Source.Size);
		Target->BulkData.Unlock();
		// The upload is the only reader: single use lets the resource's creation take the mip and free it, so a map
		// costs video memory alone rather than a second copy in RAM for as long as its creature is loaded (#4776).
		// Nothing rebuilds these resources: AcCreateCreaturePilotMaterial updates each once, and a sampler refresh
		// (anisotropy, mip bias) keeps the texture.
		Target->BulkData.SetBulkDataFlags(BULKDATA_SingleUse);
	}
	return Data;
}

bool AcPrepareCreaturePilotMaterialMaps(FAcCreaturePilotMaterialMaps& Maps, FString& Error)
{
	for (FAcCreaturePilotMaterialMaps::FMap& Map : Maps.Maps)
	{
		if (Map.Texture || !Map.Dds.IsSet()) { continue; }
		Map.Texture = AcMakePayloadTextureData(Map.Dds);
		if (!Map.Texture) { Error = TEXT("cannot create the texture"); return false; }
		Map.bSRGB = Map.Dds.bSRGB;
		Map.Dds = {};
	}
	return true;
}

// Game thread: a transient texture over a map AcPrepareCreaturePilotMaterialMaps prepared, not yet uploaded.
static UTexture2D* AcCreatePayloadTexture(TUniquePtr<FTexturePlatformData>&& Data, bool bSRGB)
{
	UTexture2D* Texture = NewObject<UTexture2D>(GetTransientPackage(), NAME_None, RF_Transient);
	Texture->SetPlatformData(Data.Release());
	Texture->bNotOfflineProcessed = true;
	Texture->SRGB = bSRGB;
	Texture->NeverStream = true;
	return Texture;
}

// Game thread: a transient texture over a PNG map, not yet uploaded. FImageUtils::CreateTexture2DFromImage uploads
// before the caller can set sRGB, so a second upload would follow; this fills the mip as it does, then leaves the one
// upload to the caller. As the DDS maps, that upload is the only reader, so the pixels need not stay in RAM beside the
// video memory copy: garments and item replacements without a baked DDS (auditions) are up to 4096 square
// uncompressed, 64 MB each (#4807).
static UTexture2D* AcCreatePngTexture(const FImage& Png, bool bSRGB)
{
	ERawImageFormat::Type RawFormat = ERawImageFormat::BGRA8;
	const EPixelFormat PixelFormat = FImageCoreUtils::GetPixelFormatForRawImageFormat(Png.Format, &RawFormat);
	UTexture2D* Texture = UTexture2D::CreateTransient(Png.SizeX, Png.SizeY, PixelFormat);
	if (!Texture) { return nullptr; }
	Texture->bNotOfflineProcessed = true;
	FTexture2DMipMap& Mip = Texture->GetPlatformData()->Mips[0];
	FImageView Destination(Mip.BulkData.Lock(LOCK_READ_WRITE), Png.SizeX, Png.SizeY, 1, RawFormat, Png.GammaSpace);
	FImageCore::CopyImage(Png, Destination);
	Mip.BulkData.Unlock();
	Mip.BulkData.SetBulkDataFlags(BULKDATA_SingleUse);
	Texture->SRGB = bSRGB;
	return Texture;
}

bool AcLoadPayloadMapPixels(const FString& Directory, const TCHAR* Name, FImage& OutImage, int32 MinEdge,
	FIntPoint* OutFullSize)
{
	const FString Png = FPaths::Combine(Directory, Name);
	if (FPaths::FileExists(Png))
	{
		if (!FImageUtils::LoadImage(*Png, OutImage))
		{
			return false;
		}
		if (OutFullSize)
		{
			*OutFullSize = FIntPoint(static_cast<int32>(OutImage.SizeX), static_cast<int32>(OutImage.SizeY));
		}
		return true;
	}
	const FString Baked = FPaths::ChangeExtension(Png, TEXT("dds"));
	TArray64<uint8> Bytes;
	if (!FPaths::FileExists(Baked) || !FFileHelper::LoadFileToArray(Bytes, *Baked)) { return false; }
	const TUniquePtr<UE::DDS::FDDSFile> Dds(UE::DDS::FDDSFile::CreateFromDDSInMemory(Bytes.GetData(), Bytes.Num()));
	if (!Dds || !Dds->IsValidTexture2D() || Dds->MipCount == 0) { return false; }
	const bool bBC7 = Dds->DXGIFormat == UE::DDS::EDXGIFormat::BC7_UNORM_SRGB || Dds->DXGIFormat == UE::DDS::EDXGIFormat::BC7_UNORM;
	if (!bBC7 && Dds->DXGIFormat != UE::DDS::EDXGIFormat::BC4_UNORM) { return false; }
	// The smallest mip with both edges at least MinEdge (the full map when none is smaller).
	int32 MipIndex = 0;
	while (MinEdge > 0 && MipIndex + 1 < static_cast<int32>(Dds->MipCount) &&
		FMath::Min(Dds->Mips[MipIndex + 1].Width, Dds->Mips[MipIndex + 1].Height) >= static_cast<uint32>(MinEdge))
	{
		++MipIndex;
	}
	if (OutFullSize)
	{
		*OutFullSize = FIntPoint(static_cast<int32>(Dds->Mips[0].Width), static_cast<int32>(Dds->Mips[0].Height));
	}
	const UE::DDS::FDDSMip& Top = Dds->Mips[MipIndex];
	const int32 Width = Top.Width, Height = Top.Height;
	const int32 BlocksX = (Width + 3) / 4, BlocksY = (Height + 3) / 4;
	const int64 BlockBytes = bBC7 ? BCDEC_BC7_BLOCK_SIZE : BCDEC_BC4_BLOCK_SIZE;
	if (Top.DataSize < BlocksX * BlocksY * BlockBytes) { return false; }
	OutImage.Init(Width, Height, ERawImageFormat::BGRA8,
		Dds->DXGIFormat == UE::DDS::EDXGIFormat::BC7_UNORM_SRGB ? EGammaSpace::sRGB : EGammaSpace::Linear);
	FColor* Pixels = reinterpret_cast<FColor*>(OutImage.RawData.GetData());
	for (int32 BlockY = 0; BlockY < BlocksY; ++BlockY)
	{
		for (int32 BlockX = 0; BlockX < BlocksX; ++BlockX)
		{
			const uint8* Block = Top.Data + (static_cast<int64>(BlockY) * BlocksX + BlockX) * BlockBytes;
			uint8 Decoded[4 * 4 * 4];
			if (bBC7) { bcdec_bc7(Block, Decoded, 4 * 4); } else { bcdec_bc4(Block, Decoded, 4); }
			for (int32 Y = 0; Y < 4 && BlockY * 4 + Y < Height; ++Y)
			{
				for (int32 X = 0; X < 4 && BlockX * 4 + X < Width; ++X)
				{
					FColor& Pixel = Pixels[static_cast<int64>(BlockY * 4 + Y) * Width + BlockX * 4 + X];
					if (bBC7)
					{
						const uint8* RGBA = Decoded + (Y * 4 + X) * 4;
						Pixel = FColor(RGBA[0], RGBA[1], RGBA[2], RGBA[3]);
					}
					else
					{
						// A single-channel map as a PNG stores grey: the value in every channel.
						const uint8 Value = Decoded[Y * 4 + X];
						Pixel = FColor(Value, Value, Value, 255);
					}
				}
			}
		}
	}
	return true;
}

// Any thread: map Name of Directory as Parameter reads it, its baked .dds when present, else the PNG, decoded (one
// uncompressed mip).
static bool AcReadPayloadMap(const FString& Directory, const TCHAR* Name, FName Parameter, bool bSRGB, int32 MaxEdge,
	FAcCreaturePilotMaterialMaps& OutMaps, FString& Error)
{
	FAcCreaturePilotMaterialMaps::FMap& Map = OutMaps.Maps.AddDefaulted_GetRef();
	Map.Parameter = Parameter;
	Map.bSRGB = bSRGB;
	const FString Png = FPaths::Combine(Directory, Name);
	const FString Dds = FPaths::ChangeExtension(Png, TEXT("dds"));
	if (FPaths::FileExists(Dds))
	{
		FString DdsError;
		if (!AcReadPayloadDds(Dds, MaxEdge, Map.Dds, DdsError))
		{
			Error = FString::Printf(TEXT("cannot load %s: %s"), *FPaths::GetCleanFilename(Dds), *DdsError);
			return false;
		}
		return true;
	}
	if (!FImageUtils::LoadImage(*Png, Map.Png))
	{
		Error = FString::Printf(TEXT("cannot decode %s"), Name);
		return false;
	}
	return true;
}

bool AcReadCreaturePilotMaterialMaps(const FString& Directory, FAcCreaturePilotMaterialMaps& OutMaps, FString& Error,
	int32 MaxEdge)
{
	OutMaps = FAcCreaturePilotMaterialMaps();
	TArray<FString> Files;
	if (!AcCreaturePilotMaterialFiles(Directory,Files,Error)) { return false; }
	OutMaps.bPbr = Files.Num() == 4;
	const FName Parameters[] = {TEXT("BaseColor"),TEXT("NormalMap"),TEXT("RoughnessMap"),TEXT("MetallicMap")};
	for (int32 Index = 0; Index < Files.Num(); ++Index)
	{
		// Data maps are sampled as raw linear RGB. The material converts the
		// unchanged OpenGL normal to the exporter's V-inverted tangent basis.
		if (!AcReadPayloadMap(Directory,*Files[Index],Parameters[Index],Index == 0,MaxEdge,OutMaps,Error)) { return false; }
	}
	// Optional maps of the PBR master: the region mask gates a variant tint (#3192), emissive.png is
	// what glows in its own light (a creature's eyes, in colour, held at a fixed on-screen brightness),
	// mail.png is where the shared mail rings draw (armour, ADR 0056), wet.png is where the wet ichor
	// coat draws (fx-6), faces.png holds the retail looks' faces (faces.json) and faces-glow.png what
	// glows under each of them. ao.png is the occlusion baked from the payload's mesh (#8962); without it
	// the master's white default occludes nothing.
	struct FOptionalMap { const TCHAR* File; const TCHAR* Parameter; bool bSRGB; };
	for (const FOptionalMap& Map : {FOptionalMap{TEXT("regions-skin-cloth-metal.png"),TEXT("RegionMask"),false},
		FOptionalMap{TEXT("emissive.png"),TEXT("EmissiveMap"),true}, FOptionalMap{TEXT("mail.png"),TEXT("MailMask"),false},
		FOptionalMap{TEXT("wet.png"),TEXT("WetMask"),false}, FOptionalMap{TEXT("ao.png"),TEXT("AoMap"),false},
		FOptionalMap{TEXT("faces.png"),TEXT("FaceMap"),true}, FOptionalMap{TEXT("faces-glow.png"),TEXT("FaceGlowMap"),true}})
	{
		if (!AcPayloadMapExists(Directory,Map.File)) { continue; }
		// The glow, the mail rings, the wet coat and the faces live in the PBR master; promotion refuses those
		// maps without the trio, and so does a load.
		if (!OutMaps.bPbr && (Map.bSRGB || FCString::Strcmp(Map.File, TEXT("mail.png")) == 0 ||
			FCString::Strcmp(Map.File, TEXT("wet.png")) == 0))
		{
			Error = FString::Printf(TEXT("%s needs the normal/roughness/metallic trio"), Map.File);
			return false;
		}
		if (!OutMaps.bPbr) { continue; }
		if (!AcReadPayloadMap(Directory,Map.File,Map.Parameter,Map.bSRGB,MaxEdge,OutMaps,Error)) { return false; }
	}
	return true;
}

UMaterialInstanceDynamic* AcCreateCreaturePilotMaterial(FAcCreaturePilotMaterialMaps& Maps, FString& Error,
	float Translucency)
{
	const bool bTranslucent = Translucency > 0.0f;
	if (bTranslucent && !Maps.bPbr) { Error = TEXT("a translucent body needs the normal/roughness/metallic trio"); return nullptr; }
	if (!AcPrepareCreaturePilotMaterialMaps(Maps, Error)) { return nullptr; }
	UMaterialInterface* Master = LoadObject<UMaterialInterface>(nullptr, bTranslucent
		? TEXT("/Game/Mattekar/RuntimeContent/M_CreaturePilotPbrTranslucent.M_CreaturePilotPbrTranslucent")
		: Maps.bPbr ? TEXT("/Game/Mattekar/RuntimeContent/M_CreaturePilotPbr.M_CreaturePilotPbr")
		: TEXT("/Game/Mattekar/RuntimeContent/M_RuntimeContentOpaque.M_RuntimeContentOpaque"));
	if (!Master) { Error = TEXT("missing creature material master"); return nullptr; }
	UMaterialInstanceDynamic* Material = UMaterialInstanceDynamic::Create(Master,GetTransientPackage());
	Material->SetFlags(RF_Transient);
	if (bTranslucent)
	{
		Material->SetScalarParameterValue(TEXT("Translucency"), Translucency);
	}
	for (FAcCreaturePilotMaterialMaps::FMap& Map : Maps.Maps)
	{
		UTexture2D* Texture = nullptr;
		if (Map.Texture)
		{
			Texture = AcCreatePayloadTexture(MoveTemp(Map.Texture), Map.bSRGB);
		}
		else
		{
			Texture = AcCreatePngTexture(Map.Png, Map.bSRGB);
			if (!Texture) { Error = FString::Printf(TEXT("cannot create the %s texture"), *Map.Parameter.ToString()); return nullptr; }
		}
		Texture->SetFlags(RF_Transient);
		Texture->UpdateResource();
		Material->SetTextureParameterValue(Map.Parameter,Texture);
	}
	if (!Maps.bPbr)
	{
		Material->SetScalarParameterValue(TEXT("HasTexture"),1);
		Material->SetScalarParameterValue(TEXT("VFlip"),0);
		Material->SetScalarParameterValue(TEXT("DiffuseScale"),1);
		Material->SetVectorParameterValue(TEXT("BaseColorFactor"),FLinearColor::White);
	}
	return Material;
}

UMaterialInstanceDynamic* AcLoadCreaturePilotMaterial(const FString& Directory, FString& Error, float Translucency)
{
	FAcCreaturePilotMaterialMaps Maps;
	return AcReadCreaturePilotMaterialMaps(Directory, Maps, Error) ? AcCreateCreaturePilotMaterial(Maps, Error, Translucency)
		: nullptr;
}

UMaterialInstanceDynamic* AcCloneCreaturePilotMaterialInstance(UMaterialInterface* Source, UObject* Outer)
{
	if (!Source)
	{
		return nullptr;
	}
	// A dynamic instance cannot parent another: walk to the nearest non-dynamic parent and copy overrides.
	UMaterialInterface* Parent = Source;
	while (UMaterialInstanceDynamic* Dynamic = Cast<UMaterialInstanceDynamic>(Parent))
	{
		if (!Dynamic->Parent)
		{
			return nullptr;
		}
		Parent = Dynamic->Parent;
	}
	UMaterialInstanceDynamic* Clone = UMaterialInstanceDynamic::Create(Parent, Outer);
	if (!Clone)
	{
		return nullptr;
	}
	if (Parent != Source)
	{
		if (UMaterialInstance* Instance = Cast<UMaterialInstance>(Source))
		{
			Clone->CopyParameterOverrides(Instance);
		}
	}
	return Clone;
}
