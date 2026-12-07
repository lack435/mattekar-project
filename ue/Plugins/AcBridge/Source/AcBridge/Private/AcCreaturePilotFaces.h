#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Math/Vector4.h"
#include "Misc/Optional.h"

// Retail clothing often repaints a creature's face by swapping one texture of its face part rather than the part
// itself: the Virindi's Servant, Puppet, Beaten, Broken and Apostate masks are five textures on one face plate. An
// authored replacement draws one face, so the payload may carry the others as tiles of faces.png, each standing for
// the retail texture it repaints, and the pilot draws the tile for the texture its live look draws.

/**
 * Optional payload faces.json (mattekar-authored-creature-faces-1): the retail texture the face draws with when the
 * look's clothing swaps none (Surface), the face's rectangle in the authored UVs (Rect: u0, v0, u1, v1), and the
 * retail texture each tile of faces.png stands for, top to bottom (Tiles; faces.png is that many square tiles tall).
 * A look drawing a texture no tile stands for keeps the authored face. faces-2 adds setup_surfaces: for a setup whose
 * own face part draws another texture than Surface, that texture, read for a look that swaps no part (the
 * Dreamslayer's 0x02001A8B plate draws the Apostate texture; its clothed siblings swap in the plate Surface is on).
 */
struct FAcCreaturePilotFaces
{
	static constexpr int32 MaxTiles = 16;
	uint32 Surface = 0;
	FVector4f Rect{0.0f, 0.0f, 0.0f, 0.0f};
	TArray<uint32> Tiles;
	TMap<uint32, uint32> SetupSurfaces;

	/** The tile standing for DrawnTexture, or INDEX_NONE for the authored face. */
	int32 FindTile(uint32 DrawnTexture) const { return Tiles.IndexOfByKey(DrawnTexture); }
	/** The texture SetupId's own face part draws (for a look swapping no part), before any texture swap. */
	uint32 SurfaceFor(uint32 SetupId) const
	{
		const uint32* Own = SetupSurfaces.Find(SetupId);
		return Own ? *Own : Surface;
	}
};

bool AcReadCreaturePilotFaces(const FString& Json, FAcCreaturePilotFaces& OutFaces, FString& OutError);
/** An absent file is valid and leaves OutFaces unset; a malformed one, or one without faces.png and the PBR trio
 *  beside it, is an error. */
bool AcLoadCreaturePilotFaces(const FString& Directory, TOptional<FAcCreaturePilotFaces>& OutFaces, FString& OutError);
