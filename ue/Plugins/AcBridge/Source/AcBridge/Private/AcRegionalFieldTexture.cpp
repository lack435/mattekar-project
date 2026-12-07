#include "AcRuntimeTexture.h"
#include "Engine/Texture2D.h"
#include "ImageUtils.h"
#include "TextureResource.h"

UTexture2D* FAcRuntimeTexture::CreateLinearField(const uint8* Buffer, int32 Size, int32 Side)
{
	const uint8 Dimensions[] = {0, 0, uint8(Side >> 8), uint8(Side), 0, 0, uint8(Side >> 8), uint8(Side)};
	if (Size < 24 || FMemory::Memcmp(Buffer, "\x89PNG\r\n\x1a\n", 8) || FMemory::Memcmp(Buffer + 16, Dimensions, 8))
	{
		return nullptr;
	}
	FImage Image;
	if (!FImageUtils::DecompressImage(Buffer, Size, Image) || Image.Format != ERawImageFormat::BGRA8)
	{
		return nullptr;
	}
	UTexture2D* Texture = UTexture2D::CreateTransient(Side, Side, PF_B8G8R8A8, NAME_None, Image.RawData);
	if (Texture)
	{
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
