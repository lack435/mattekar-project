#pragma once

#include "AcItemStudio.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"

/**
 * A loot palette for the item studio (#3208), composed as the game composes it but without the client:
 * tools/items/loot_palette.py takes the item's weenie from the ACE world database and has datpipe overlay its
 * ClothingBase's sub-palettes onto its PaletteBase, and list the texture changes that ClothingBase makes on the
 * item's Setup (#3342). The studio then draws both sides with it as the game does.
 */
struct FAcLootPalette
{
	/** ARGB with A high, as the client holds a palette (2048 colours); empty for a weenie's texture changes alone. */
	TArray<uint32> Colors;
	/** The ClothingBase's texture changes, old SurfaceTexture -> new, by texture as the game's Retarget keys them
	 *  (ApplyStaticItemRecolors): a section drawing the old one draws, and recolours through, the new one. */
	TMap<uint32, uint32> TextureChanges;
	/** Which palette, weenie and shade, for the shot's note. */
	FString Description;
};

/** Whether Options draws a loot palette, or without one a weenie's texture changes (FOptions::Wcid): what
 *  AcFindLootPalette composes. Neither in the regions view, which refuses a palette and ignores a weenie. */
bool AcStudioDrawsWeenie(const AcItemStudio::FOptions& Options);

/** loot_palette.py's JSON as a palette, or (--textures, no colours) a weenie's texture changes alone; false with
 *  OutError when it is neither. */
bool AcParseLootPalette(const FString& Json, FAcLootPalette& OutPalette, FString& OutError);

/** loot_palette.py --list's JSON as the palettes an item offers; false with OutError when it is not one. */
bool AcParseLootPaletteTemplates(const FString& Json, TArray<AcItemStudio::FPaletteChoice>& OutChoices, FString& OutError);

/**
 * The loot palettes SetupId's item offers through weenie Wcid (0: the default weenie), listed once per item and
 * weenie this session. Null with bOutPending while it lists; null with OutError when it cannot (the item has no loot
 * palettes, a shipping build). The array lives until the next list is added: copy it.
 */
const TArray<AcItemStudio::FPaletteChoice>* AcFindLootPaletteTemplates(uint32 SetupId, int32 Wcid, FString& OutError,
	bool& bOutPending);

/**
 * Options' loot palette for SetupId, composed once per item, palette, shade and weenie this session (the editor runs
 * loot_palette.py beside it); without a palette, the weenie's texture changes alone. Null with bOutPending while it
 * composes; null with OutError when it cannot be, which is always so in a shipping build. A failure is not kept, so a
 * fixed setup composes on the next call.
 */
const FAcLootPalette* AcFindLootPalette(uint32 SetupId, const AcItemStudio::FOptions& Options, FString& OutError,
	bool& bOutPending);

/** The texture changes the studio draws Options' item with (old -> new SurfaceTexture): its weenie's when it draws
 *  one and AcFindLootPalette has composed it, else those of the material payload Options.Item names
 *  (AcItemReplacement::FindMaterialTextures, #4293); empty otherwise. An authored side draws the payload of that
 *  texture set (AcStudioDirectory). */
TMap<uint32, uint32> AcStudioTextures(uint32 SetupId, const AcItemStudio::FOptions& Options);
