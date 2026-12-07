#include "AcPaletteResolver.h"
#include "AcRuntimeTexture.h"

#include "AcAssetLibrary.h" // UAcAssetLibrary::TimedLoad (cold-stream profiler)
#include "AcBridgeLog.h"
#include "Util/AcManifest.h" // AcUtil::AcManifestPath
#include "ac_bridge_protocol.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Engine/Texture2D.h"
#include "TextureResource.h"
#include "Misc/FileHelper.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Dom/JsonObject.h"

using AcUtil::AcManifestPath;

void UAcPaletteResolver::Load(UAcAssetLibrary& InOwner)
{
	Owner = &InOwner;
	UE_LOG(LogAcAssets, Display,
		TEXT("Classic runtime-only: imported palette textures disabled; runtime compose owns recolor"));
}

// Build (or fetch) the 2048x1 LUT texture for one published composed palette. The
// published colors are 0xAARRGGBB words; little-endian memory order is B,G,R,A --
// exactly PF_B8G8R8A8 -- so the color block copies straight into the mip.
UTexture2D* UAcPaletteResolver::ResolveLutTexture(const AcPalette& Pal, uint32 ContentHash)
{
	if (const TObjectPtr<UTexture2D>* Cached = LutCache.Find(ContentHash))
	{
		return *Cached;
	}
	const uint32 N = FMath::Clamp<uint32>(Pal.num_colors, 1, AC_PALETTE_MAX_COLORS);
	UTexture2D* Lut = UTexture2D::CreateTransient(AC_PALETTE_MAX_COLORS, 1, PF_B8G8R8A8);
	if (Lut == nullptr)
	{
		return nullptr;
	}
	Lut->SRGB = true;          // palette colors are sRGB, same as the colorized exports
	Lut->Filter = TF_Nearest;  // discrete color entries; never blend neighbors
	void* Mip = Lut->GetPlatformData()->Mips[0].BulkData.Lock(LOCK_READ_WRITE);
	FMemory::Memcpy(Mip, Pal.colors, N * sizeof(uint32));
	if (N < AC_PALETTE_MAX_COLORS)
	{
		// Pad short palettes with the last color (out-of-range indices degrade gracefully).
		uint32* Px = static_cast<uint32*>(Mip);
		for (uint32 i = N; i < AC_PALETTE_MAX_COLORS; ++i) { Px[i] = Pal.colors[N - 1]; }
	}
	Lut->GetPlatformData()->Mips[0].BulkData.Unlock();
	FAcRuntimeTexture::FreeMipsOnUpload(*Lut->GetPlatformData());
	Lut->UpdateResource();
	LutCache.Add(ContentHash, Lut);
	return Lut;
}

// One MID per (index-map texture, composed palette): M_AcPaletteLUT with IndexTex + LUT bound.
UMaterialInstanceDynamic* UAcPaletteResolver::ResolvePalMID(uint32 TexId, const AcPalette& Pal, uint32 ContentHash)
{
	const uint64 Key = (static_cast<uint64>(TexId) << 32) ^ ContentHash;
	if (const TObjectPtr<UMaterialInstanceDynamic>* Cached = PalMIDCache.Find(Key))
	{
		return *Cached;
	}
	UMaterialInstanceDynamic* MID = nullptr;
	const FString* IndexPath = PalIndexTexPaths.Find(TexId);
	if (PaletteLutMaster && IndexPath)
	{
		UTexture2D* IndexTex = nullptr;
		if (const TObjectPtr<UTexture2D>* CachedTex = PalIndexTexCache.Find(*IndexPath))
		{
			IndexTex = *CachedTex;
		}
		else if (UAcAssetLibrary* Lib = Owner.Get())
		{
			IndexTex = Lib->TimedLoad<UTexture2D>(**IndexPath);
			PalIndexTexCache.Add(*IndexPath, IndexTex); // cache even null
		}
		UTexture2D* Lut = ResolveLutTexture(Pal, ContentHash);
		if (IndexTex && Lut)
		{
			MID = UMaterialInstanceDynamic::Create(PaletteLutMaster, this);
			MID->SetTextureParameterValue(TEXT("IndexTex"), IndexTex);
			MID->SetTextureParameterValue(TEXT("LUT"), Lut);
		}
	}
	PalMIDCache.Add(Key, MID); // cache even null (don't retry a missing index map)
	return MID;
}
