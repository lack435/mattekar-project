#pragma once

#include "Containers/Array.h"
#include "CoreTypes.h"

class FString;
class UTexture2D;
struct FAcTextureBorderClamp;
struct FColor;
struct FTexturePlatformData;

enum class EAcRuntimeTexturePixelFormat : uint8
{
	Bgra8,
	Bc1,
	Bc3,
};

struct FAcRuntimeTextureMipData
{
	int32 Width = 0;
	int32 Height = 0;
	TArray<uint8> Bytes;
};

struct FAcRuntimeTextureData
{
	int32 Width = 0;
	int32 Height = 0;
	bool bSrgb = false;
	EAcRuntimeTexturePixelFormat PixelFormat = EAcRuntimeTexturePixelFormat::Bgra8;
	// Sampling policy, not payload: the bound-mesh preparer sets it for cut-out cards
	// (ApplyCutoutTextureAddressing). Decode always leaves it false.
	bool bClampAddress = false;
	TArray<FAcRuntimeTextureMipData> Mips;
};

class FAcRuntimeTexture
{
public:
	static UTexture2D* CreateLinearField(const uint8* Buffer, int32 Size, int32 Side);
	static bool Decode(
		const TArray<uint8>& Payload, FAcRuntimeTextureData& Out, FString& OutError);
	/** In-world sampling: wrap addressing (clamp when Data.bClampAddress), bilinear filter, default LOD group. */
	static UTexture2D* CreateTransient(
		const FAcRuntimeTextureData& Data, FString& OutError);
	/** UI sampling: clamp addressing, nearest filter, TEXTUREGROUP_UI -- for UMG/Slate brushes. */
	static UTexture2D* CreateTransientUI(
		const FAcRuntimeTextureData& Data, FString& OutError);
	/** An sRGB BGRA8 texture of one mip holding Pixels, row by row; its upload frees them. */
	static UTexture2D* CreatePixels(int32 Width, int32 Height, TConstArrayView<FColor> Pixels,
		const FAcTextureBorderClamp& BorderClamp);
	/** Mip 0's texels, row by row, as their stored bytes (BC1 and BC3 decoded on the CPU). False, leaving OutTexels
	 *  empty, when the mip is empty or malformed. */
	static bool DecodeTexels(const FAcRuntimeTextureData& Data, TArray<FColor>& OutTexels);
	/** For a texture built in memory, written once and uploaded once: its upload takes each mip and frees it, so the
	 *  pixels cost video memory alone rather than a second copy in RAM while the texture lives (#4906). Call after the
	 *  last write and before UpdateResource. Not for a texture written again later (it would upload nothing). */
	static void FreeMipsOnUpload(FTexturePlatformData& PlatformData);

private:
	static UTexture2D* CreateTransientImpl(
		const FAcRuntimeTextureData& Data, bool bUserInterface, FString& OutError);
};
