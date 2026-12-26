#include "AcRuntimeTexture.h"

#include "AcBridgeLog.h"
#include "AcTextureBorderClamp.h"
#include "Engine/Texture2D.h"
#include "Engine/Texture2DArray.h"
#include "HAL/IConsoleManager.h"
#include "Math/Color.h"
#include "PixelFormat.h"
#include "TextureResource.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectIterator.h"

// What the textures built at run time still hold in RAM beside their video memory copy (#4906): a mip whose bulk data
// is still loaded. Textures written again later (snow, the overlay) hold theirs by design; anything else listed here
// missed FAcRuntimeTexture::FreeMipsOnUpload.
static FAutoConsoleCommand GAcTextureRamReport(
	TEXT("ac.TextureRamReport"),
	TEXT("Log the transient textures whose mips are still in RAM after upload, largest first, with the total."),
	FConsoleCommandDelegate::CreateLambda([]()
	{
		// Grouped by size and format: transient textures are mostly unnamed, so the shape says which builder made them.
		struct FGroup
		{
			int32 Count = 0;
			int64 Bytes = 0;
			FString Example;
		};
		TMap<FString, FGroup> Groups;
		int32 Textures = 0;
		int64 Total = 0;
		const auto Visit = [&Groups, &Textures, &Total](const UTexture& Texture, const FTexturePlatformData* PlatformData)
		{
			if (!PlatformData || Texture.GetPackage() != GetTransientPackage())
			{
				return;
			}
			int64 Bytes = 0;
			for (const FTexture2DMipMap& Mip : PlatformData->Mips)
			{
				Bytes += Mip.BulkData.IsBulkDataLoaded() ? Mip.BulkData.GetBulkDataSize() : 0;
			}
			if (Bytes > 0)
			{
				const FString Shape = FString::Printf(TEXT("%s %dx%dx%d %s, %d mips"), *Texture.GetClass()->GetName(),
					PlatformData->SizeX, PlatformData->SizeY, PlatformData->GetNumSlices(),
					GetPixelFormatString(PlatformData->PixelFormat), PlatformData->Mips.Num());
				FGroup& Group = Groups.FindOrAdd(Shape);
				++Group.Count;
				Group.Bytes += Bytes;
				Group.Example = Texture.GetName();
				++Textures;
				Total += Bytes;
			}
		};
		for (TObjectIterator<UTexture2D> It; It; ++It) { Visit(**It, It->GetPlatformData()); }
		for (TObjectIterator<UTexture2DArray> It; It; ++It) { Visit(**It, It->GetPlatformData()); }
		Groups.ValueSort([](const FGroup& A, const FGroup& B) { return A.Bytes > B.Bytes; });
		UE_LOG(LogAcAssets, Display, TEXT("[texture-ram] %d transient textures hold %.2f MB of mips in RAM"),
			Textures, static_cast<double>(Total) / (1024.0 * 1024.0));
		int32 Printed = 0;
		for (const TPair<FString, FGroup>& Group : Groups)
		{
			if (++Printed > 15) { break; }
			UE_LOG(LogAcAssets, Display, TEXT("[texture-ram]   %8.2f MB  %4d x %s (e.g. %s)"),
				static_cast<double>(Group.Value.Bytes) / (1024.0 * 1024.0), Group.Value.Count, *Group.Key,
				*Group.Value.Example);
		}
	}));

static constexpr int32 TextureV1HeaderBytes = 32;
static constexpr int32 TextureV2HeaderBytes = 64;
static constexpr int32 TextureV2MipEntryBytes = 16;
static constexpr int32 MaxTextureDimension = 16384;

static uint16 ReadTextureLittle16(const uint8* Data)
{
	return static_cast<uint16>(Data[0]) |
		(static_cast<uint16>(Data[1]) << 8);
}

static uint32 ReadTextureLittle32(const uint8* Data)
{
	return static_cast<uint32>(Data[0]) |
		(static_cast<uint32>(Data[1]) << 8) |
		(static_cast<uint32>(Data[2]) << 16) |
		(static_cast<uint32>(Data[3]) << 24);
}

static bool FailTexture(FString& OutError, const FString& Message)
{
	OutError = Message;
	return false;
}

static bool IsZero(const uint8* Data, int32 Count)
{
	for (int32 Index = 0; Index < Count; ++Index)
	{
		if (Data[Index] != 0)
		{
			return false;
		}
	}
	return true;
}

static uint64 ExpectedMipBytes(
	EAcRuntimeTexturePixelFormat PixelFormat, uint32 Width, uint32 Height)
{
	if (PixelFormat == EAcRuntimeTexturePixelFormat::Bgra8)
	{
		return static_cast<uint64>(Width) * Height * 4;
	}
	const uint64 BlockBytes = PixelFormat == EAcRuntimeTexturePixelFormat::Bc1 ? 8 : 16;
	return static_cast<uint64>((Width + 3) / 4) * ((Height + 3) / 4) * BlockBytes;
}

static bool DecodeV1(
	const TArray<uint8>& Payload, FAcRuntimeTextureData& Out, FString& OutError)
{
	const uint8* Header = Payload.GetData();
	const uint32 TextureHeaderSize = ReadTextureLittle32(Header + 8);
	const uint32 PixelFormat = ReadTextureLittle32(Header + 12);
	const uint32 Width = ReadTextureLittle32(Header + 16);
	const uint32 Height = ReadTextureLittle32(Header + 20);
	const uint32 Flags = ReadTextureLittle32(Header + 24);
	const uint32 PixelBytes = ReadTextureLittle32(Header + 28);
	if (TextureHeaderSize != TextureV1HeaderBytes || PixelFormat != 1 || Flags > 1)
	{
		return FailTexture(OutError, TEXT("runtime texture structure is unsupported"));
	}
	if (Width == 0 || Height == 0 || Width > MaxTextureDimension ||
		Height > MaxTextureDimension)
	{
		return FailTexture(OutError, TEXT("runtime texture dimensions are outside supported bounds"));
	}
	const uint64 ExpectedPixelBytes = static_cast<uint64>(Width) * Height * 4;
	if (ExpectedPixelBytes > static_cast<uint64>(MAX_int32) ||
		PixelBytes != ExpectedPixelBytes ||
		Payload.Num() != TextureV1HeaderBytes + static_cast<int32>(PixelBytes))
	{
		return FailTexture(OutError, TEXT("runtime texture pixel extent is invalid"));
	}
	Out.Width = static_cast<int32>(Width);
	Out.Height = static_cast<int32>(Height);
	Out.bSrgb = (Flags & 1) != 0;
	FAcRuntimeTextureMipData& Mip = Out.Mips.AddDefaulted_GetRef();
	Mip.Width = Out.Width;
	Mip.Height = Out.Height;
	Mip.Bytes.Append(Payload.GetData() + TextureV1HeaderBytes, PixelBytes);
	return true;
}

static bool DecodeV2(
	const TArray<uint8>& Payload, FAcRuntimeTextureData& Out, FString& OutError)
{
	if (Payload.Num() < TextureV2HeaderBytes)
	{
		return FailTexture(OutError, TEXT("runtime texture v2 header is truncated"));
	}
	const uint8* Header = Payload.GetData();
	const uint32 TextureHeaderSize = ReadTextureLittle32(Header + 8);
	const uint32 EncodedPixelFormat = ReadTextureLittle32(Header + 12);
	const uint32 Width = ReadTextureLittle32(Header + 16);
	const uint32 Height = ReadTextureLittle32(Header + 20);
	const uint32 Flags = ReadTextureLittle32(Header + 24);
	const uint32 MipCount = ReadTextureLittle32(Header + 28);
	const uint32 MipEntryBytes = ReadTextureLittle32(Header + 32);
	const uint32 MipTableOffset = ReadTextureLittle32(Header + 36);
	const uint32 DataOffset = ReadTextureLittle32(Header + 40);
	const uint32 DataBytes = ReadTextureLittle32(Header + 44);
	if (TextureHeaderSize != TextureV2HeaderBytes || EncodedPixelFormat < 1 ||
		EncodedPixelFormat > 3 || Flags > 1 || MipEntryBytes != TextureV2MipEntryBytes ||
		MipTableOffset != TextureV2HeaderBytes || !IsZero(Header + 48, 16))
	{
		return FailTexture(OutError, TEXT("runtime texture v2 structure is unsupported"));
	}
	if (Width == 0 || Height == 0 || Width > MaxTextureDimension ||
		Height > MaxTextureDimension)
	{
		return FailTexture(OutError, TEXT("runtime texture v2 dimensions are outside supported bounds"));
	}
	const EAcRuntimeTexturePixelFormat PixelFormat =
		static_cast<EAcRuntimeTexturePixelFormat>(EncodedPixelFormat - 1);
	if (PixelFormat != EAcRuntimeTexturePixelFormat::Bgra8 &&
		(Width < 4 || Height < 4 || Width % 4 != 0 || Height % 4 != 0))
	{
		return FailTexture(OutError, TEXT("runtime texture v2 block dimensions are invalid"));
	}

	uint32 ExpectedMipCount = 1;
	for (uint32 MipWidth = Width, MipHeight = Height;
		MipWidth > 1 || MipHeight > 1;
		MipWidth = FMath::Max(1u, MipWidth / 2), MipHeight = FMath::Max(1u, MipHeight / 2))
	{
		++ExpectedMipCount;
	}
	const uint64 ExpectedDataOffset = static_cast<uint64>(TextureV2HeaderBytes) +
		static_cast<uint64>(ExpectedMipCount) * TextureV2MipEntryBytes;
	if (MipCount != ExpectedMipCount || DataOffset != ExpectedDataOffset ||
		static_cast<uint64>(Payload.Num()) != ExpectedDataOffset + DataBytes)
	{
		return FailTexture(OutError, TEXT("runtime texture v2 extents are non-canonical"));
	}

	uint32 MipWidth = Width;
	uint32 MipHeight = Height;
	uint64 Cursor = DataOffset;
	for (uint32 MipIndex = 0; MipIndex < MipCount; ++MipIndex)
	{
		const uint8* Entry = Header + TextureV2HeaderBytes + MipIndex * TextureV2MipEntryBytes;
		const uint32 EntryWidth = ReadTextureLittle32(Entry);
		const uint32 EntryHeight = ReadTextureLittle32(Entry + 4);
		const uint32 EntryOffset = ReadTextureLittle32(Entry + 8);
		const uint32 MipBytes = ReadTextureLittle32(Entry + 12);
		const uint64 RequiredBytes = ExpectedMipBytes(PixelFormat, MipWidth, MipHeight);
		if (RequiredBytes > static_cast<uint64>(MAX_int32) || EntryWidth != MipWidth ||
			EntryHeight != MipHeight || EntryOffset != Cursor || MipBytes != RequiredBytes)
		{
			return FailTexture(OutError, TEXT("runtime texture v2 mip table is non-canonical"));
		}
		FAcRuntimeTextureMipData& Mip = Out.Mips.AddDefaulted_GetRef();
		Mip.Width = static_cast<int32>(MipWidth);
		Mip.Height = static_cast<int32>(MipHeight);
		Mip.Bytes.Append(Header + EntryOffset, MipBytes);
		Cursor += MipBytes;
		MipWidth = FMath::Max(1u, MipWidth / 2);
		MipHeight = FMath::Max(1u, MipHeight / 2);
	}
	if (Cursor != static_cast<uint64>(Payload.Num()))
	{
		return FailTexture(OutError, TEXT("runtime texture v2 data extent is invalid"));
	}
	Out.Width = static_cast<int32>(Width);
	Out.Height = static_cast<int32>(Height);
	Out.bSrgb = (Flags & 1) != 0;
	Out.PixelFormat = PixelFormat;
	return true;
}

bool FAcRuntimeTexture::Decode(
	const TArray<uint8>& Payload, FAcRuntimeTextureData& Out, FString& OutError)
{
	Out = {};
	OutError.Reset();
	if (Payload.Num() < TextureV1HeaderBytes ||
		FMemory::Memcmp(Payload.GetData(), "ACTX", 4) != 0)
	{
		return FailTexture(OutError, TEXT("runtime texture header is missing or invalid"));
	}
	const uint16 Major = ReadTextureLittle16(Payload.GetData() + 4);
	const uint16 Minor = ReadTextureLittle16(Payload.GetData() + 6);
	if (Minor != 0)
	{
		return FailTexture(OutError, TEXT("runtime texture version is unsupported"));
	}
	if (Major == 1)
	{
		return DecodeV1(Payload, Out, OutError);
	}
	if (Major == 2)
	{
		return DecodeV2(Payload, Out, OutError);
	}
	return FailTexture(OutError, TEXT("runtime texture version is unsupported"));
}

// A BC colour endpoint (RGB565) widened to eight bits a channel.
static FColor AcBlockEndpoint(uint16 Packed)
{
	const uint32 Red = (Packed >> 11) & 31;
	const uint32 Green = (Packed >> 5) & 63;
	const uint32 Blue = Packed & 31;
	return FColor(static_cast<uint8>((Red << 3) | (Red >> 2)), static_cast<uint8>((Green << 2) | (Green >> 4)),
		static_cast<uint8>((Blue << 3) | (Blue >> 2)), 255);
}

// One channel Parts / Of of the way from From to To: a BC block's interpolated colours and alphas.
static uint8 AcBlockBlend(uint8 From, uint8 To, int32 Parts, int32 Of)
{
	return static_cast<uint8>((From * (Of - Parts) + To * Parts) / Of);
}

bool FAcRuntimeTexture::DecodeTexels(const FAcRuntimeTextureData& Data, TArray<FColor>& OutTexels)
{
	OutTexels.Reset();
	if (Data.Mips.IsEmpty())
	{
		return false;
	}
	const FAcRuntimeTextureMipData& Mip = Data.Mips[0];
	if (Mip.Width <= 0 || Mip.Height <= 0 ||
		Mip.Bytes.Num() != ExpectedMipBytes(Data.PixelFormat, static_cast<uint32>(Mip.Width), static_cast<uint32>(Mip.Height)))
	{
		return false;
	}
	OutTexels.SetNumZeroed(Mip.Width * Mip.Height);
	const uint8* Bytes = Mip.Bytes.GetData();
	if (Data.PixelFormat == EAcRuntimeTexturePixelFormat::Bgra8)
	{
		for (int32 Pixel = 0; Pixel < Mip.Width * Mip.Height; ++Pixel)
		{
			const uint8* Texel = Bytes + Pixel * 4;
			OutTexels[Pixel] = FColor(Texel[2], Texel[1], Texel[0], Texel[3]);
		}
	}
	else
	{
		const bool bBc3 = Data.PixelFormat == EAcRuntimeTexturePixelFormat::Bc3;
		const int32 BlockBytes = bBc3 ? 16 : 8;
		const int32 BlocksWide = (Mip.Width + 3) / 4;
		const int32 BlocksHigh = (Mip.Height + 3) / 4;
		for (int32 Block = 0; Block < BlocksWide * BlocksHigh; ++Block)
		{
			const uint8* Encoded = Bytes + Block * BlockBytes;
			// BC3's alpha block: two endpoints and sixteen 3-bit indices into their ramp.
			uint8 Alphas[8] = {255, 255, 255, 255, 255, 255, 255, 255};
			uint64 AlphaIndices = 0;
			if (bBc3)
			{
				Alphas[0] = Encoded[0];
				Alphas[1] = Encoded[1];
				const bool bEightStep = Alphas[0] > Alphas[1];
				for (int32 Step = 1; Step < (bEightStep ? 7 : 5); ++Step)
				{
					Alphas[1 + Step] = AcBlockBlend(Alphas[0], Alphas[1], Step, bEightStep ? 7 : 5);
				}
				if (!bEightStep)
				{
					Alphas[6] = 0;
					Alphas[7] = 255;
				}
				for (int32 Byte = 0; Byte < 6; ++Byte)
				{
					AlphaIndices |= static_cast<uint64>(Encoded[2 + Byte]) << (8 * Byte);
				}
				Encoded += 8;
			}
			// The colour block: two RGB565 endpoints and sixteen 2-bit indices. BC1 with the first endpoint not above
			// the second has three colours and transparent black; BC3 always has four.
			const uint16 First = ReadTextureLittle16(Encoded);
			const uint16 Second = ReadTextureLittle16(Encoded + 2);
			const uint32 Indices = ReadTextureLittle32(Encoded + 4);
			const FColor A = AcBlockEndpoint(First);
			const FColor B = AcBlockEndpoint(Second);
			FColor Colors[4] = {A, B, FColor::Black, FColor::Black};
			if (bBc3 || First > Second)
			{
				Colors[2] = FColor(AcBlockBlend(A.R, B.R, 1, 3), AcBlockBlend(A.G, B.G, 1, 3), AcBlockBlend(A.B, B.B, 1, 3), 255);
				Colors[3] = FColor(AcBlockBlend(A.R, B.R, 2, 3), AcBlockBlend(A.G, B.G, 2, 3), AcBlockBlend(A.B, B.B, 2, 3), 255);
			}
			else
			{
				Colors[2] = FColor(AcBlockBlend(A.R, B.R, 1, 2), AcBlockBlend(A.G, B.G, 1, 2), AcBlockBlend(A.B, B.B, 1, 2), 255);
				Colors[3] = FColor(0, 0, 0, 0);
			}
			const int32 BlockX = (Block % BlocksWide) * 4;
			const int32 BlockY = (Block / BlocksWide) * 4;
			for (int32 Texel = 0; Texel < 16; ++Texel)
			{
				if (BlockX + Texel % 4 >= Mip.Width || BlockY + Texel / 4 >= Mip.Height)
				{
					continue;
				}
				FColor& Color = OutTexels[(BlockY + Texel / 4) * Mip.Width + BlockX + Texel % 4];
				Color = Colors[(Indices >> (2 * Texel)) & 3];
				if (bBc3)
				{
					Color.A = Alphas[(AlphaIndices >> (3 * Texel)) & 7];
				}
			}
		}
	}
	return true;
}

UTexture2D* FAcRuntimeTexture::CreateTransient(
	const FAcRuntimeTextureData& Data, FString& OutError)
{
	return CreateTransientImpl(Data, /*bUserInterface*/ false, OutError);
}

UTexture2D* FAcRuntimeTexture::CreateTransientUI(
	const FAcRuntimeTextureData& Data, FString& OutError)
{
	return CreateTransientImpl(Data, /*bUserInterface*/ true, OutError);
}

FAcRuntimeTextureUpload::FAcRuntimeTextureUpload() = default;
FAcRuntimeTextureUpload::~FAcRuntimeTextureUpload() = default;
FAcRuntimeTextureUpload::FAcRuntimeTextureUpload(FAcRuntimeTextureUpload&& Other) = default;
FAcRuntimeTextureUpload& FAcRuntimeTextureUpload::operator=(FAcRuntimeTextureUpload&& Other) = default;

UTexture2D* FAcRuntimeTexture::CreateTransientImpl(
	const FAcRuntimeTextureData& Data, bool bUserInterface, FString& OutError)
{
	FAcRuntimeTextureUpload Upload;
	return PrepareUpload(Data, bUserInterface, Upload, OutError) ? Create(MoveTemp(Upload), OutError) : nullptr;
}

void FAcRuntimeTexture::PrepareUploads(TArray<FAcRuntimeTextureData>& Textures, bool bUserInterface,
	TArray<FAcRuntimeTextureUpload>& OutUploads, FString& OutError)
{
	OutUploads.Reset(Textures.Num());
	for (FAcRuntimeTextureData& Texture : Textures)
	{
		FString Error;
		if (!PrepareUpload(Texture, bUserInterface, OutUploads.AddDefaulted_GetRef(), Error))
		{
			OutError = Error;
		}
		Texture.Mips.Empty();
	}
}

bool FAcRuntimeTexture::PrepareUpload(
	const FAcRuntimeTextureData& Data, bool bUserInterface, FAcRuntimeTextureUpload& Out, FString& OutError)
{
	Out = FAcRuntimeTextureUpload();
	OutError.Reset();
	if (Data.Width <= 0 || Data.Height <= 0 || Data.Mips.IsEmpty() ||
		Data.Mips[0].Width != Data.Width || Data.Mips[0].Height != Data.Height)
	{
		FailTexture(OutError, TEXT("runtime texture data is inconsistent"));
		return false;
	}
	if (Data.PixelFormat != EAcRuntimeTexturePixelFormat::Bgra8 &&
		Data.PixelFormat != EAcRuntimeTexturePixelFormat::Bc1 &&
		Data.PixelFormat != EAcRuntimeTexturePixelFormat::Bc3)
	{
		FailTexture(OutError, TEXT("runtime texture pixel format is unsupported"));
		return false;
	}
	int32 ExpectedMipCount = 1;
	for (int32 MipWidth = Data.Width, MipHeight = Data.Height;
		MipWidth > 1 || MipHeight > 1;
		MipWidth = FMath::Max(1, MipWidth / 2), MipHeight = FMath::Max(1, MipHeight / 2))
	{
		++ExpectedMipCount;
	}
	if (Data.Mips.Num() > 1 && Data.Mips.Num() != ExpectedMipCount)
	{
		FailTexture(OutError, TEXT("runtime texture mip chain is incomplete"));
		return false;
	}
	int32 ExpectedWidth = Data.Width;
	int32 ExpectedHeight = Data.Height;
	for (const FAcRuntimeTextureMipData& Mip : Data.Mips)
	{
		const uint64 RequiredBytes = ExpectedMipBytes(
			Data.PixelFormat, static_cast<uint32>(ExpectedWidth), static_cast<uint32>(ExpectedHeight));
		if (Mip.Width != ExpectedWidth || Mip.Height != ExpectedHeight ||
			RequiredBytes > static_cast<uint64>(MAX_int32) || Mip.Bytes.Num() != RequiredBytes)
		{
			FailTexture(OutError, TEXT("runtime texture mip data is inconsistent"));
			return false;
		}
		ExpectedWidth = FMath::Max(1, ExpectedWidth / 2);
		ExpectedHeight = FMath::Max(1, ExpectedHeight / 2);
	}
	EPixelFormat PixelFormat = PF_B8G8R8A8;
	if (Data.PixelFormat == EAcRuntimeTexturePixelFormat::Bc1)
	{
		PixelFormat = PF_DXT1;
	}
	else if (Data.PixelFormat == EAcRuntimeTexturePixelFormat::Bc3)
	{
		PixelFormat = PF_DXT5;
	}
	const FPixelFormatInfo& Format = GPixelFormats[PixelFormat];
	if (Data.Width % Format.BlockSizeX != 0 || Data.Height % Format.BlockSizeY != 0)
	{
		FailTexture(OutError, TEXT("runtime texture size does not fit its pixel format"));
		return false;
	}
	TUniquePtr<FTexturePlatformData> PlatformData = MakeUnique<FTexturePlatformData>();
	PlatformData->SizeX = Data.Width;
	PlatformData->SizeY = Data.Height;
	PlatformData->SetNumSlices(1);
	PlatformData->PixelFormat = PixelFormat;
	// UI textures upload only mip 0, matching the cooked spell-icon import policy (no_mip=True):
	// a scaled UI brush must not select a lower mip, and TF_Nearest alone would not prevent that.
	// In-world textures keep the full ACTX mip chain.
	const int32 MipUploadCount = bUserInterface
		? FMath::Min(1, Data.Mips.Num()) : Data.Mips.Num();
	for (int32 MipIndex = 0; MipIndex < MipUploadCount; ++MipIndex)
	{
		const FAcRuntimeTextureMipData& SourceMip = Data.Mips[MipIndex];
		PlatformData->Mips.Add(new FTexture2DMipMap(SourceMip.Width, SourceMip.Height, 1));
		FTexture2DMipMap& DestinationMip = PlatformData->Mips[MipIndex];
		DestinationMip.BulkData.Lock(LOCK_READ_WRITE);
		void* Destination = DestinationMip.BulkData.Realloc(SourceMip.Bytes.Num());
		if (!Destination)
		{
			DestinationMip.BulkData.Unlock();
			FailTexture(OutError, TEXT("runtime texture mip allocation failed"));
			return false;
		}
		FMemory::Memcpy(Destination, SourceMip.Bytes.GetData(), SourceMip.Bytes.Num());
		DestinationMip.BulkData.Unlock();
		// The upload is the only reader: single use lets the resource's creation take the mip and free it. A transient
		// texture cannot reload from disk, so without it every world texture kept a second copy in RAM: 2,440 of them,
		// 82 MB, at the Shoushi pose, growing as the cache does (#4807; the creature payloads did the same, #4776). Nothing rebuilds these
		// resources, and a sampler refresh (anisotropy, mip bias) keeps the texture.
		DestinationMip.BulkData.SetBulkDataFlags(BULKDATA_SingleUse);
	}
	Out.PlatformData = MoveTemp(PlatformData);
	Out.FirstMipBytes = static_cast<uint64>(Data.Mips[0].Bytes.GetAllocatedSize());
	Out.bSrgb = Data.bSrgb;
	Out.bClampAddress = Data.bClampAddress;
	Out.bUserInterface = bUserInterface;
	return true;
}

UTexture2D* FAcRuntimeTexture::Create(FAcRuntimeTextureUpload&& Upload, FString& OutError)
{
	OutError.Reset();
	if (!Upload.PlatformData)
	{
		FailTexture(OutError, TEXT("runtime texture has nothing to upload"));
		return nullptr;
	}
	UTexture2D* Texture = NewObject<UTexture2D>(GetTransientPackage(),
		MakeUniqueObjectName(GetTransientPackage(), UTexture2D::StaticClass(), TEXT("AcRuntimeTexture")), RF_Transient);
	Texture->SetPlatformData(Upload.PlatformData.Release());
	Texture->bNotOfflineProcessed = true;
	Texture->SRGB = Upload.bSrgb;
	Texture->NeverStream = true;
	if (Upload.bUserInterface)
	{
		// UMG/Slate brush sampling: clamp (icons must not bleed across their edges), nearest
		// filtering for pixel-exact retail art, and the UI LOD group. Mirrors the cooked UI
		// import path (import_assets.py import_texture for icons: nearest, TEXTUREGROUP_UI).
		Texture->Filter = TF_Nearest;
		Texture->AddressX = TA_Clamp;
		Texture->AddressY = TA_Clamp;
		Texture->LODGroup = TEXTUREGROUP_UI;
	}
	else
	{
		// Use the world texture group's anisotropic sampler for oblique surfaces. Wrap unless the
		// preparer proved every use stays inside the unit square (a cut-out card).
		Texture->Filter = TF_Default;
		Texture->AddressX = Upload.bClampAddress ? TA_Clamp : TA_Wrap;
		Texture->AddressY = Upload.bClampAddress ? TA_Clamp : TA_Wrap;
	}
	Texture->UpdateResource();
	return Texture;
}

UTexture2D* FAcRuntimeTexture::CreatePixels(int32 Width, int32 Height, TConstArrayView<FColor> Pixels,
	const FAcTextureBorderClamp& BorderClamp)
{
	if (Pixels.Num() != static_cast<int64>(Width) * Height)
	{
		return nullptr;
	}
	UTexture2D* Texture = UTexture2D::CreateTransient(Width, Height, PF_B8G8R8A8);
	if (!Texture)
	{
		return nullptr;
	}
	Texture->SRGB = true;
	BorderClamp.ApplyTo(*Texture);
	FTexture2DMipMap& Mip = Texture->GetPlatformData()->Mips[0];
	FMemory::Memcpy(Mip.BulkData.Lock(LOCK_READ_WRITE), Pixels.GetData(), Pixels.NumBytes());
	Mip.BulkData.Unlock();
	FreeMipsOnUpload(*Texture->GetPlatformData());
	Texture->UpdateResource();
	return Texture;
}

void FAcRuntimeTexture::FreeMipsOnUpload(FTexturePlatformData& PlatformData)
{
	// A transient texture cannot reload from disk, so the engine keeps a mip's bulk data unless it is single use, which
	// lets the resource's creation (TryLoadMipsWithSizes) take the copy and free it. Nothing rebuilds these resources,
	// and a sampler refresh (anisotropy, mip bias) keeps the texture.
	for (FTexture2DMipMap& Mip : PlatformData.Mips)
	{
		Mip.BulkData.SetBulkDataFlags(BULKDATA_SingleUse);
	}
}
