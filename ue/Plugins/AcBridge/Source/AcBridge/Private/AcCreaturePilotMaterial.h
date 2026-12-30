#pragma once

#include "CoreMinimal.h"
#include "Engine/Texture.h"
#include "ImageCore.h"
#include "PixelFormat.h"
#include "Templates/UniquePtr.h"
#include "TextureResource.h"

class UMaterialInstanceDynamic;
class UMaterialInterface;

/** Whether payload map Name (a .png file name) ships, as the PNG or its baked .dds (#4394): a game build
 *  stages only the .dds of a baked map. */
bool AcPayloadMapExists(const FString& Directory, const TCHAR* Name);
/**
 * Payload map Name's pixels for a CPU reader (item recolour): the PNG where it ships, else its baked .dds decoded to
 * BGRA8 (a game build ships only the .dds). Raw stored values either way, in the map's own gamma. With MinEdge, a .dds
 * decodes only its smallest mip whose edges are both at least MinEdge (a PNG decodes whole). OutFullSize: the map's
 * full size, whichever mip decoded.
 */
bool AcLoadPayloadMapPixels(const FString& Directory, const TCHAR* Name, struct FImage& OutImage, int32 MinEdge = 0,
	FIntPoint* OutFullSize = nullptr);
// Optional authored PNG trio; no Local data or asset writes.
bool AcCreaturePilotMaterialFiles(const FString& Directory, TArray<FString>& Files, FString& Error);

/** A payload material's maps as read from disk, ready to become textures: each baked map's parsed .dds, or the decoded
 *  PNG that stands in for an unbaked one. Reading is file IO and decoding only, so it runs on any thread (#4526). */
struct FAcCreaturePilotMaterialMaps
{
	/** A baked map's mips from the first one read (AcReadCreaturePilotMaterialMaps' MaxEdge) to the smallest, in one
	 *  buffer: block-compressed, ready to upload as they are. */
	struct FMipChain
	{
		struct FMip
		{
			int32 Width = 0;
			int32 Height = 0;
			int64 Offset = 0;
			int64 Size = 0;
		};
		EPixelFormat Format = PF_Unknown;
		bool bSRGB = false;
		TArray64<uint8> Bytes;
		TArray<FMip> Mips;
		bool IsSet() const { return !Mips.IsEmpty(); }
	};
	struct FMap
	{
		FName Parameter;
		bool bSRGB = false;
		FMipChain Dds;
		/** Dds as the texture holds it, once AcPrepareCreaturePilotMaterialMaps has run; Dds is then empty. */
		TUniquePtr<FTexturePlatformData> Texture;
		FImage Png;
	};
	TArray<FMap> Maps;
	/** The four PBR maps are present (M_CreaturePilotPbr), else the base colour alone (M_RuntimeContentOpaque). */
	bool bPbr = false;
};

/** Any thread: read Directory's payload maps (AcCreaturePilotMaterialFiles' and the optional masks). False, naming the
 *  map in Error, when one is missing, malformed or of an unexpected format. MaxEdge above 0 reads each baked map from
 *  its largest mip no edge of which passes it, and none of the larger ones (ADR 0057 Far maps); an unbaked PNG reads
 *  whole. */
bool AcReadCreaturePilotMaterialMaps(const FString& Directory, FAcCreaturePilotMaterialMaps& OutMaps, FString& Error,
	int32 MaxEdge = 0);
/** Any thread: puts each baked map in the form its texture uploads from, so the game thread copies no pixels. Frees the
 *  bytes read as it goes; a map already prepared is left alone. False with Error when one cannot be a texture. */
bool AcPrepareCreaturePilotMaterialMaps(FAcCreaturePilotMaterialMaps& Maps, FString& Error);
/** Game thread: the material over maps AcReadCreaturePilotMaterialMaps read; null with Error when a texture fails.
 *  Takes the baked maps (preparing any that are not yet), so Maps makes one material.
 *  A Translucency above 0 (fx.json fx-3) draws the PBR body see-through on M_CreaturePilotPbrTranslucent; it needs the
 *  PBR trio. */
UMaterialInstanceDynamic* AcCreateCreaturePilotMaterial(FAcCreaturePilotMaterialMaps& Maps, FString& Error,
	float Translucency = 0.0f);
/** Both, on the game thread. */
UMaterialInstanceDynamic* AcLoadCreaturePilotMaterial(const FString& Directory, FString& Error, float Translucency = 0.0f);
/** Clone Source onto a fresh dynamic instance for one pilot without parenting a MID to another MID. */
UMaterialInstanceDynamic* AcCloneCreaturePilotMaterialInstance(UMaterialInterface* Source, UObject* Outer);
