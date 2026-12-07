// ============================================================================
// Baked sky-coverage world: load and validate the ACCV v3 manifest/blob, read
// one landblock's RGBA coverage plane, and cache it as a runtime texture.
// ============================================================================

#include "AcWorldStreamer.h"
#include "AcBakedTerrainReader.h"
#include "AcWorldStreamerHelpers.h"

#include "Engine/Texture2D.h"

using AcWorldStreamerPrivate::MakeControlTexture;

// Baked sky coverage (ADR 0016 P6A). A complete, hash-matching manifest and ACCV v3 blob are one
// fail-closed contract. Sparse omission means known-open sky only after that whole contract validates.
void UAcWorldStreamer::LoadCoverageWorld()
{
	BakedTerrain->LoadCoverageWorld();
}

// Read one landblock's coverage RGBA plane: lower SDF/Z then upper SDF/Z.
// Uniform records expand to a constant plane; zlib records inflate the payload. Game-thread only.
bool UAcWorldStreamer::ReadCoveragePlane(uint32 Word, TArray<uint8>& Plane)
{
	return BakedTerrain->ReadCoveragePlane(Word, Plane);
}

UTexture2D* UAcWorldStreamer::ResolveCoverageTexture(uint32 Word)
{
	if (UTexture2D** Cached = CoverageTextureCache.Find(Word))
	{
		return *Cached;
	}
	TArray<uint8> Plane;
	UTexture2D* Texture = nullptr;
	if (BakedTerrain->IsCoverageWorldValid() && BakedTerrain->HasCoverageRecord(Word) && ReadCoveragePlane(Word, Plane))
	{
		Texture = MakeControlTexture(BakedTerrain->GetCoverageResolution(), Plane.GetData(), 4, /*bNearest=*/ false);
		if (Texture)
		{
			CoverageTextureRoots.Add(Texture);
		}
	}
	CoverageTextureCache.Add(Word, Texture);
	return Texture;
}

bool UAcWorldStreamer::IsCoverageWorldValid() const
{
	return BakedTerrain->IsCoverageWorldValid();
}
