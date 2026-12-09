#include "AcDatRoomSurface.h"

#include "AcCore/AcByteReader.h"
#include "AcCore/AcDatContainer.h"
#include "AcCore/AcDatOverlay.h"
#include "AcCore/AcUiArt.h"
#include "AcRuntimeMaterialBinding.h"
#include "AcRuntimeTexture.h"
#include "IImageWrapper.h"
#include "IImageWrapperModule.h"
#include "Math/Color.h"
#include "Modules/ModuleManager.h"

bool AcDatRoom::ReadPortalRecord(const std::filesystem::path& Portal, uint32 Id, std::vector<uint8>& OutBytes)
{
	constexpr size_t MaximumBytes = 16 * 1024 * 1024;
	const AcCore::EDatOverlayRecord Overlay = AcCore::ReadDatOverlayRecord(
		AcCore::EDatOverlayFile::Portal, Id, OutBytes, MaximumBytes);
	return Overlay == AcCore::EDatOverlayRecord::Available ||
		(Overlay == AcCore::EDatOverlayRecord::Absent &&
			AcCore::FDatContainer::ReadInstalledRecord(Portal, Id, OutBytes, MaximumBytes));
}

static bool DecodeIndexed(const std::filesystem::path& Portal, AcCore::FByteReader& Image, const uint8* Pixels,
	uint32 ByteCount, int32 PixelCount, bool bWide, uint32 PaletteId, bool bClipMap, TArray<FColor>& OutPixels)
{
	uint32 DefaultPalette = 0;
	if (ByteCount != static_cast<uint32>(PixelCount * (bWide ? 2 : 1)) ||
		!Image.AlignToFour() || !Image.ReadU32(DefaultPalette) || Image.GetRemaining())
	{
		return false;
	}
	const uint32 Selected = PaletteId ? PaletteId : DefaultPalette;
	std::vector<uint8> Bytes;
	if ((Selected >> 24) != 0x04 || !AcDatRoom::ReadPortalRecord(Portal, Selected, Bytes))
	{
		return false;
	}
	AcCore::FByteReader Palette(Bytes.data(), Bytes.size());
	uint32 Id = 0, Count = 0;
	Palette.ReadU32(Id);
	Palette.ReadU32(Count);
	if (Id != Selected || Count == 0 || Count > 65536 || Palette.GetRemaining() != Count * 4)
	{
		return false;
	}
	TArray<uint32> Colors;
	Colors.SetNumUninitialized(Count);
	for (uint32& Color : Colors)
	{
		Palette.ReadU32(Color);
	}
	OutPixels.Reserve(PixelCount);
	AcCore::FByteReader Indices(Pixels, ByteCount);
	for (int32 Index = 0; Index < PixelCount; ++Index)
	{
		uint16 Wide = 0;
		uint8 Narrow = 0;
		if (bWide)
		{
			Indices.ReadU16(Wide);
		}
		else
		{
			Indices.ReadU8(Narrow);
		}
		const uint16 Entry = bWide ? Wide : Narrow;
		if (Entry >= Count)
		{
			return false;
		}
		FColor Color(ForceInit);
		Color.DWColor() = Colors[Entry];
		if (bClipMap)
		{
			Color.A = Entry < 8 ? 0 : 170;
		}
		OutPixels.Add(Color);
	}
	return true;
}

static bool DecodeBlocks(uint32 Format, int32 Width, int32 Height, const uint8* Payload,
	uint32 ByteCount, TArray<FColor>& OutPixels)
{
	constexpr uint32 Bc1 = 0x31545844;
	constexpr uint32 Bc2 = 0x33545844;
	const int32 BlocksWide = (Width + 3) / 4;
	const int32 Blocks = BlocksWide * ((Height + 3) / 4);
	if (ByteCount != static_cast<uint32>(Blocks * (Format == Bc1 ? 8 : 16)))
	{
		return false;
	}
	FAcRuntimeTextureData Encoded;
	Encoded.PixelFormat = Format == Bc1 ? EAcRuntimeTexturePixelFormat::Bc1 : EAcRuntimeTexturePixelFormat::Bc3;
	FAcRuntimeTextureMipData& Mip = Encoded.Mips.AddDefaulted_GetRef();
	Mip.Width = Width;
	Mip.Height = Height;
	Mip.Bytes.Append(Payload, ByteCount);
	if (Format == Bc2)
	{
		// BC2 and BC3 share the same colour block. Decode it through BC3 with opaque alpha,
		// then restore BC2's explicit four-bit alpha values.
		for (int32 Block = 0; Block < Blocks; ++Block)
		{
			FMemory::Memzero(Mip.Bytes.GetData() + Block * 16, 8);
		}
	}
	if (!FAcRuntimeTexture::DecodeTexels(Encoded, OutPixels))
	{
		return false;
	}
	if (Format == Bc2)
	{
		for (int32 Y = 0; Y < Height; ++Y)
		{
			for (int32 X = 0; X < Width; ++X)
			{
				const int32 Block = (Y / 4) * BlocksWide + X / 4;
				const int32 Texel = (Y % 4) * 4 + X % 4;
				const uint8 Pair = Payload[Block * 16 + Texel / 2];
				OutPixels[Y * Width + X].A = ((Pair >> (4 * (Texel % 2))) & 0xF) * 17;
			}
		}
	}
	return true;
}

static bool DecodeRoomTexture(const std::filesystem::path& Portal, uint32 ImageId,
	const FAcRuntimeMaterialBindingData& Binding, FAcRuntimeTextureData& Out)
{
	std::vector<uint8> Bytes;
	if (!AcDatRoom::ReadPortalRecord(Portal, ImageId, Bytes))
	{
		return false;
	}
	AcCore::FByteReader Reader(Bytes.data(), Bytes.size());
	uint32 Id = 0, Category = 0, Format = 0, ByteCount = 0;
	int32 Width = 0, Height = 0;
	Reader.ReadU32(Id);
	Reader.ReadU32(Category);
	Reader.ReadI32(Width);
	Reader.ReadI32(Height);
	Reader.ReadU32(Format);
	Reader.ReadU32(ByteCount);
	const uint8* Payload = nullptr;
	if (Id != ImageId || !Reader.ReadBytes(ByteCount, Payload))
	{
		return false;
	}
	constexpr int32 MaximumSide = 2048;
	TArray<FColor> Pixels;
	if (Format == 500)
	{
		IImageWrapperModule& Images = FModuleManager::LoadModuleChecked<IImageWrapperModule>(TEXT("ImageWrapper"));
		const TSharedPtr<IImageWrapper> Jpeg = Images.CreateImageWrapper(EImageFormat::JPEG);
		if (Reader.GetRemaining() || !Jpeg || !Jpeg->SetCompressed(Payload, ByteCount) ||
			Jpeg->GetWidth() <= 0 || Jpeg->GetHeight() <= 0 ||
			Jpeg->GetWidth() > MaximumSide || Jpeg->GetHeight() > MaximumSide)
		{
			return false;
		}
		Width = static_cast<int32>(Jpeg->GetWidth());
		Height = static_cast<int32>(Jpeg->GetHeight());
		TArray64<uint8> Texels;
		if (!Jpeg->GetRaw(ERGBFormat::BGRA, 8, Texels) || Texels.Num() != Width * Height * static_cast<int64>(sizeof(FColor)))
		{
			return false;
		}
		Pixels.Append(reinterpret_cast<const FColor*>(Texels.GetData()), Width * Height);
	}
	else if (Width <= 0 || Height <= 0 || Width > MaximumSide || Height > MaximumSide)
	{
		return false;
	}
	else if (Format == 41 || Format == 101)
	{
		if (!DecodeIndexed(Portal, Reader, Payload, ByteCount, Width * Height, Format == 101,
			Binding.PaletteId, (Binding.SurfaceType & 4) != 0, Pixels))
		{
			return false;
		}
	}
	else if (Format == 0x31545844 || Format == 0x33545844 || Format == 0x35545844)
	{
		if (Reader.GetRemaining() || !DecodeBlocks(Format, Width, Height, Payload, ByteCount, Pixels))
		{
			return false;
		}
	}
	else if (Format == 23 || Format == 26)
	{
		if (Reader.GetRemaining() || ByteCount != static_cast<uint32>(Width * Height * 2))
		{
			return false;
		}
		AcCore::FByteReader Packed(Payload, ByteCount);
		Pixels.Reserve(Width * Height);
		for (int32 Index = 0; Index < Width * Height; ++Index)
		{
			uint16 Value = 0;
			Packed.ReadU16(Value);
			if (Format == 23)
			{
				Pixels.Emplace((Value >> 11) * 255 / 31, ((Value >> 5) & 63) * 255 / 63, (Value & 31) * 255 / 31, 255);
			}
			else
			{
				Pixels.Emplace(((Value >> 8) & 15) * 17, ((Value >> 4) & 15) * 17, (Value & 15) * 17, (Value >> 12) * 17);
			}
		}
	}
	else
	{
		AcCore::FUiSurface Image;
		if (!AcCore::DecodeUiSurface(Bytes.data(), Bytes.size(), Image))
		{
			return false;
		}
		Pixels.Reserve(Width * Height);
		for (uint32 Color : Image.Pixels)
		{
			FColor Pixel(ForceInit);
			Pixel.DWColor() = Color;
			Pixels.Add(Pixel);
		}
		for (uint8 Alpha : Image.Alpha)
		{
			Pixels.Emplace(255, 255, 255, Alpha);
		}
	}
	if (Pixels.Num() != Width * Height)
	{
		return false;
	}
	if (Binding.TextureFlags != 0)
	{
		for (FColor& Pixel : Pixels)
		{
			Pixel.A = 255 - Pixel.A;
		}
	}
	Out = {};
	Out.Width = Width;
	Out.Height = Height;
	Out.bSrgb = Format != 28;
	Out.bClampAddress = Binding.BlendMode == EAcRuntimeMaterialBlendMode::Masked;
	FAcRuntimeTextureMipData& Mip = Out.Mips.AddDefaulted_GetRef();
	Mip.Width = Width;
	Mip.Height = Height;
	// The runtime material and Original View both sample the bottom-up archive orientation.
	for (int32 Row = Height - 1; Row >= 0; --Row)
	{
		Mip.Bytes.Append(reinterpret_cast<const uint8*>(Pixels.GetData() + Row * Width), Width * sizeof(FColor));
	}
	return true;
}

static bool LoadRoomTexture(const std::filesystem::path& Portal, const FAcRuntimeMaterialBindingData& Binding,
	FAcRuntimeTextureData& OutTexture)
{
	const uint32 TextureId = Binding.TextureSourceId;
	if (TextureId >> 24 == 0x06)
	{
		return DecodeRoomTexture(Portal, TextureId, Binding, OutTexture);
	}
	std::vector<uint8> Bytes;
	if (!AcDatRoom::ReadPortalRecord(Portal, TextureId, Bytes))
	{
		return false;
	}
	AcCore::FByteReader Reader(Bytes.data(), Bytes.size());
	uint32 Id = 0, Category = 0, Count = 0;
	uint8 Type = 0;
	Reader.ReadU32(Id);
	Reader.ReadU32(Category);
	Reader.ReadU8(Type);
	Reader.ReadU32(Count);
	if (Id != TextureId || Reader.GetRemaining() != static_cast<uint64>(Count) * 4)
	{
		return false;
	}
	// ImgTex lists the highest detail first. That RenderSurface can live in an optional DAT.
	for (uint32 Index = 0; Index < Count; ++Index)
	{
		uint32 ImageId = 0;
		Reader.ReadU32(ImageId);
		if ((ImageId >> 24) == 0x06 && DecodeRoomTexture(Portal, ImageId, Binding, OutTexture))
		{
			return true;
		}
	}
	return false;
}

bool AcDatRoom::LoadSurface(const std::filesystem::path& Portal, uint32 Id, FAcRuntimeMaterialBindingData& OutBinding,
	FAcRuntimeTextureData& OutTexture)
{
	std::vector<uint8> Bytes;
	if ((Id >> 24) != 0x08 || !ReadPortalRecord(Portal, Id, Bytes) ||
		!FAcRuntimeMaterialBinding::DecodeDatSurface(Id, MakeArrayView(Bytes.data(), static_cast<int32>(Bytes.size())), OutBinding))
	{
		return false;
	}
	return OutBinding.TextureSourceId == 0 || LoadRoomTexture(Portal, OutBinding, OutTexture);
}
