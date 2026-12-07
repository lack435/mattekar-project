#pragma once

#include "AcMusicParameters.h"

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"

class FAcMusicNamedRegionTable;

// Music settlement centres: the canonical catalog's cities, independent of map visibility and
// user markers. Every settlement outside a named region feeds town activity; the regional
// lists select a settlement identity.
struct FAcMusicTownCatalog
{
	TArray<FVector2D> Towns;
	TArray<FVector2D> Sho;
	TArray<FVector2D> Aluvian;
	TArray<FVector2D> Gharundim;
};

// A town's culture by its catalog id without "ac:city:" ("holtburg"): Sho, Aluvian or
// Gharu'ndim, or Biome for a town of none. A meeting hall plays its town's.
EAcMusicRegion GetAcMusicTownCulture(const FString& Town);

// Towns whose landblock lies in a named region are left out: the region's score plays there.
bool LoadAcMusicTownCatalog(FAcMusicTownCatalog& OutCatalog, const FAcMusicNamedRegionTable& Regions, FString& OutError);
float ResolveAcMusicTownActivity(const TArray<FVector2D>& Centers, uint32 Landblock,
	const FVector& LocalOrigin);

EAcMusicRegion ResolveAcMusicRegion(const FAcMusicTownCatalog& Catalog, uint32 Landblock,
	const FVector& LocalOrigin, EAcMusicRegion PreviousRegion);

// Whether the player stands at one of the open-air wedding venues (Music card 94), the Plateau and
// Ithaenc Cathedral weddings: within 60 m of its officiant, or 70 m once there (bWasThere), so
// walking the edge does not flip the score. Such a venue plays the Wedding Hall's score.
bool IsAcMusicAtOpenAirWedding(uint32 Landblock, const FVector& LocalOrigin, bool bWasThere);
