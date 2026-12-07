#include "AcBiomeLawnClumps.h"
#include "AcBiomeGroundFields.h"
#include "AcTownDecorationAssets.h"
#include "Engine/StaticMesh.h"

namespace AcBiomeLawnClumps
{
static const TCHAR* const ClumpKits[] = {TEXT("kit/temperate-meadow"), TEXT("kit/temperate-lawn")};

FString ShareChannel(const FString& KitKey)
{
	for (const TCHAR* Kit : ClumpKits)
	{
		if (KitKey == Kit)
		{
			return KitKey + TEXT(".clump_share");
		}
	}
	return FString();
}

bool DeclaresAnyShare(const FAcBiomeGroundFields& Fields)
{
	for (const TCHAR* Kit : ClumpKits)
	{
		if (Fields.FindChannel(ShareChannel(Kit)) != INDEX_NONE)
		{
			return true;
		}
	}
	return false;
}

bool IsClumpSpecies(const FString& SpeciesKey)
{
	return SpeciesKey == TEXT("species/holtburg-fine-grass") || SpeciesKey == TEXT("species/holtburg-hill-grass");
}

int32 Choose(const FAcBiomeDigest& PlacementKey, double Share)
{
	// Key bytes 4-6 already shape short grass and drive wear; 7 and 8 are this choice's own.
	if (Share <= 0.0 || static_cast<double>(PlacementKey.Bytes[7]) / 256.0 >= Share)
	{
		return INDEX_NONE;
	}
	return PlacementKey.Bytes[8] % Variants;
}

FSoftObjectPath MeshPath(int32 Variant)
{
	static const TCHAR* const Names[Variants] = {
		TEXT("SM_HoltburgLawnClumpA"), TEXT("SM_HoltburgLawnClumpB"), TEXT("SM_HoltburgLawnClumpC")};
	if (Variant < 0 || Variant >= Variants)
	{
		return FSoftObjectPath();
	}
	return AcTownDecorationAssets::ObjectPath(FString(TEXT("/Game/Mattekar/Rendition/Biome/P2/")) + Names[Variant]);
}

UStaticMesh* Mesh(int32 Variant)
{
	const FSoftObjectPath Path = MeshPath(Variant);
	return Path.IsValid() ? Cast<UStaticMesh>(Path.ResolveObject()) : nullptr;
}
}
