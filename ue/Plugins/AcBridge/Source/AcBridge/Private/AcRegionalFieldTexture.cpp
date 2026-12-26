#include "AcRuntimeTexture.h"
#include "Engine/Texture2D.h"
#include "ImageUtils.h"
#include "TextureResource.h"

TArray64<uint8> FAcRuntimeTexture::DecodeLinearField(const uint8* Buffer, int32 Size, int32 Side)
{
	const uint8 Dimensions[] = {0, 0, uint8(Side >> 8), uint8(Side), 0, 0, uint8(Side >> 8), uint8(Side)};
	if (Size < 24 || FMemory::Memcmp(Buffer, "\x89PNG\r\n\x1a\n", 8) || FMemory::Memcmp(Buffer + 16, Dimensions, 8))
	{
		return {};
	}
	FImage Image;
	if (!FImageUtils::DecompressImage(Buffer, Size, Image) || Image.Format != ERawImageFormat::BGRA8)
	{
		return {};
	}
	return MoveTemp(Image.RawData);
}

UTexture2D* FAcRuntimeTexture::CreateLinearField(const uint8* Buffer, int32 Size, int32 Side)
{
	return CreateLinearField(DecodeLinearField(Buffer, Size, Side), Side);
}

UTexture2D* FAcRuntimeTexture::CreateLinearField(TConstArrayView64<uint8> Pixels, int32 Side)
{
	if (Side <= 0 || Pixels.Num() != int64(Side) * Side * 4)
	{
		return nullptr;
	}
	// Given the pixels, CreateTransient uploads them at once, and the upload below, with the right sampling, would stop
	// the frame until the render thread had finished that one (#9552).
	UTexture2D* Texture = UTexture2D::CreateTransient(Side, Side, PF_B8G8R8A8);
	if (Texture)
	{
		FTexture2DMipMap& Mip = Texture->GetPlatformData()->Mips[0];
		FMemory::Memcpy(Mip.BulkData.Lock(LOCK_READ_WRITE), Pixels.GetData(), Pixels.Num());
		Mip.BulkData.Unlock();
		Texture->SRGB = false;
		Texture->NeverStream = true;
		Texture->Filter = TF_Bilinear;
		Texture->AddressX = TA_Clamp;
		Texture->AddressY = TA_Clamp;
		FreeMipsOnUpload(*Texture->GetPlatformData());
		Texture->UpdateResource();
	}
	return Texture;
}
