#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "CoreTypes.h"
#include "Templates/UniquePtr.h"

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

/** A texture's mips copied into the engine's own form, so that creating the texture copies nothing. Built on a worker
 *  (FAcRuntimeTexture::PrepareUpload), used up on the game thread (FAcRuntimeTexture::Create). */
class FAcRuntimeTextureUpload final
{
public:
	FAcRuntimeTextureUpload();
	~FAcRuntimeTextureUpload();
	FAcRuntimeTextureUpload(FAcRuntimeTextureUpload&& Other);
	FAcRuntimeTextureUpload& operator=(FAcRuntimeTextureUpload&& Other);
	/** The first mip's size in memory as it was decoded. */
	uint64 GetFirstMipBytes() const { return FirstMipBytes; }

private:
	friend class FAcRuntimeTexture;
	TUniquePtr<FTexturePlatformData> PlatformData;
	uint64 FirstMipBytes = 0;
	bool bSrgb = false;
	bool bClampAddress = false;
	bool bUserInterface = false;
};

class FAcRuntimeTexture
{
public:
	/** A biome page's data texture from its PNG, linear and clamped: both halves below in one call. */
	static UTexture2D* CreateLinearField(const uint8* Buffer, int32 Size, int32 Side);
	/** The unpacking half, on any thread: the BGRA8 texels of a Side x Side PNG. Empty when it is not one. */
	static TArray64<uint8> DecodeLinearField(const uint8* Buffer, int32 Size, int32 Side);
	/** The texture of unpacked texels, on the game thread; null unless they fill Side x Side. */
	static UTexture2D* CreateLinearField(TConstArrayView64<uint8> Pixels, int32 Side);
	static bool Decode(
		const TArray<uint8>& Payload, FAcRuntimeTextureData& Out, FString& OutError);
	/** In-world sampling: wrap addressing (clamp when Data.bClampAddress), bilinear filter, default LOD group. */
	static UTexture2D* CreateTransient(
		const FAcRuntimeTextureData& Data, FString& OutError);
	/** UI sampling: clamp addressing, nearest filter, TEXTUREGROUP_UI -- for UMG/Slate brushes. */
	static UTexture2D* CreateTransientUI(
		const FAcRuntimeTextureData& Data, FString& OutError);
	/** The copying half of CreateTransient (CreateTransientUI when bUserInterface); any thread. False, leaving Out empty,
	 *  when Data is malformed. */
	static bool PrepareUpload(const FAcRuntimeTextureData& Data, bool bUserInterface, FAcRuntimeTextureUpload& Out,
		FString& OutError);
	/** PrepareUpload for every texture of Textures, freeing each one's own bytes once copied. A texture that fails leaves an
	 *  empty upload at its index and its reason in OutError. */
	static void PrepareUploads(TArray<FAcRuntimeTextureData>& Textures, bool bUserInterface,
		TArray<FAcRuntimeTextureUpload>& OutUploads, FString& OutError);
	/** The texture of a prepared upload, on the game thread; null when the upload is empty. */
	static UTexture2D* Create(FAcRuntimeTextureUpload&& Upload, FString& OutError);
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
