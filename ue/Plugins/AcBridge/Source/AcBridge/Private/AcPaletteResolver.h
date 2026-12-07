#pragma once

#include "UObject/Object.h"
#include "AcPaletteResolver.generated.h"

class UMaterialInterface;
class UMaterialInstanceDynamic;
class UTexture2D;
class UAcAssetLibrary;
struct AcPalette;

// Composed-palette material service (ADR 0012). AC paletted 0x06 index-map textures + 0x04
// palettes: this loads palette_assets.json (the LUT masters plus the index-map, default-palette,
// and 0x05->0x06 surface-texture maps) and builds the per-(index-map, composed-palette) MID that
// recolors a slot through a 2048x1 LUT. It also answers the palette-manifest lookups the
// object-mirror composition/effects paths need, so those raw maps are no longer public members on
// UAcAssetLibrary. The library owns one instance and delegates to it.
UCLASS()
class UAcPaletteResolver : public UObject
{
	GENERATED_BODY()

public:
	// Load palette_assets.json into the manifest maps + masters, and record the owning library --
	// its cold-stream profiler (TimedLoad) wraps the on-demand index-texture load. Called from
	// UAcAssetLibrary::Initialize.
	void Load(UAcAssetLibrary& InOwner);

	// One MID per (index-map texture, composed palette): M_AcPaletteLUT with IndexTex + LUT bound.
	// Null (and cached as null, so a missing index map is not retried) when the index map or the
	// master is absent.
	UMaterialInstanceDynamic* ResolvePalMID(uint32 TexId, const AcPalette& Pal, uint32 ContentHash);

	// Palette-manifest lookups used by the composition/effects paths (0 / null when absent).
	uint32 GetSurfaceTexRemap(uint32 SurfaceTex) const { return SurfTexToTex.FindRef(SurfaceTex); }
	uint32 GetDefaultPalette(uint32 Tex) const { return TexDefaultPal.FindRef(Tex); }
	UMaterialInterface* GetMaster() const { return PaletteLutMaster; }
	UMaterialInterface* GetDissolveMaster() const { return PaletteLutDissolveMaster; }

private:
	// Build (or fetch) the 2048x1 LUT texture for one published composed palette.
	UTexture2D* ResolveLutTexture(const AcPalette& Pal, uint32 ContentHash);

	// The owning library, whose TimedLoad wraps the blocking index-texture load in the cold-stream
	// profiler. Always valid while a resolve runs (the library owns this resolver).
	TWeakObjectPtr<UAcAssetLibrary> Owner;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInterface> PaletteLutMaster = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInterface> PaletteLutDissolveMaster = nullptr;

	TMap<uint32, FString> PalIndexTexPaths;
	TMap<uint32, uint32> TexDefaultPal;
	TMap<uint32, uint32> SurfTexToTex;

	UPROPERTY(Transient)
	TMap<uint32, TObjectPtr<UTexture2D>> LutCache;
	UPROPERTY(Transient)
	TMap<uint64, TObjectPtr<UMaterialInstanceDynamic>> PalMIDCache;
	UPROPERTY(Transient)
	TMap<FString, TObjectPtr<UTexture2D>> PalIndexTexCache;
};
