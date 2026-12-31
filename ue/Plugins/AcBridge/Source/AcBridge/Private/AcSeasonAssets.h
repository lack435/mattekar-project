#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "UObject/SoftObjectPath.h"

/**
 * Fixed seasonal assets. UAcSeasonDomain preloads the shared Winter and Autumn set asynchronously while seasons can be
 * shown (#8076), and streams Spring's meshes while Spring is targeted or active (#8198), so a cold entry snap or a
 * handoff finds them resident instead of loading late or flushing synchronous loads in one frame.
 */
namespace AcSeasonAssets
{
	inline const TCHAR* const AutumnLeaves =
		TEXT("/Game/Mattekar/RuntimeContent/Seasons/M_AutumnLeaves.M_AutumnLeaves");
	inline const TCHAR* const DarkMossLooseLeafMesh =
		TEXT("/Game/Mattekar/Rendition/WorldArt/TemperateCorner/darkmoss-loose-leaf/StaticMeshes/darkmoss-loose-leaf.darkmoss-loose-leaf");
	inline const TCHAR* const DarkMossLooseLeafMaterial =
		TEXT("/Game/Mattekar/Rendition/WorldArt/TemperateCorner/M_DarkMossLooseLeaf.M_DarkMossLooseLeaf");
	inline const TCHAR* const AppleBlossomMesh =
		TEXT("/Game/Mattekar/Rendition/Biome/P2/Spring/SM_AppleBlossom.SM_AppleBlossom");
	inline const TCHAR* const SpringFestivePosy =
		TEXT("/Game/Mattekar/Rendition/Holtburg/Fixtures/SM_SpringPosy.SM_SpringPosy");
	inline const TCHAR* const WinterBreathMaterial =
		TEXT("/Game/Mattekar/RuntimeContent/Effects/Winter/M_AcWinterBreath.M_AcWinterBreath");
	inline const TCHAR* const WinterBreathPuffMesh = TEXT("/Engine/BasicShapes/Sphere.Sphere");
	inline const TCHAR* const WeatherCollection = TEXT("/Game/Mattekar/RuntimeContent/MPC_AcWeather.MPC_AcWeather");
	inline const TCHAR* const WinterDriftMaterial =
		TEXT("/Game/Mattekar/RuntimeContent/Seasons/M_WinterDrift.M_WinterDrift");
	inline const TCHAR* const WinterFootprintsMaterial =
		TEXT("/Game/Mattekar/RuntimeContent/Seasons/M_WinterFootprints.M_WinterFootprints");
	// Built by ue/Tools/winter_melt_ring_material.py and winter_frost_bloom_material.py (#8207).
	inline const TCHAR* const WinterMeltRingMaterial =
		TEXT("/Game/Mattekar/RuntimeContent/Seasons/M_WinterMeltRing.M_WinterMeltRing");
	inline const TCHAR* const WinterFrostBloomMaterial =
		TEXT("/Game/Mattekar/RuntimeContent/Seasons/M_WinterFrostBloom.M_WinterFrostBloom");
	inline const TCHAR* const WinterRoofSnowMaterial =
		TEXT("/Game/Mattekar/RuntimeContent/Seasons/M_WinterRoofSnow.M_WinterRoofSnow");
	inline const TCHAR* const WinterSpindriftSystem =
		TEXT("/Game/Mattekar/Weather/NS_AcSpindrift.NS_AcSpindrift");
	inline const TCHAR* const WinterWindowGlowMaterial =
		TEXT("/Game/Mattekar/RuntimeContent/M_WinterWindowGlow.M_WinterWindowGlow");
	inline const TCHAR* const WinterScreenGlowMaterial =
		TEXT("/Game/Mattekar/RuntimeContent/M_WinterScreenGlow.M_WinterScreenGlow");
	inline const TCHAR* const WinterGradeMaterial = TEXT("/Game/Mattekar/Rendition/Sky/M_AcWinterGrade.M_AcWinterGrade");
	inline const TCHAR* const UngradedEffectsMaterial =
		TEXT("/Game/Mattekar/Rendition/Sky/M_AcUngradedEffects.M_AcUngradedEffects");

	// Shared wood LODs built by build_winter_trees.py, for every broadleaf family with connected bare wood,
	// the wetland trees included since their wood was rebuilt whole (#8584). No synchronous loads
	// from streaming or the wind tick, including on a cold Winter login.
	inline const TMap<FName, FSoftObjectPath>& BareTrees()
	{
		static const TMap<FName, FSoftObjectPath> Trees = []
		{
			TMap<FName, FSoftObjectPath> Result;
			const TCHAR* Names[] = {
				TEXT("academy-upright-broadleaf-tree"),
				TEXT("forked-water-tree"),
				TEXT("forked-water-tree-v1"),
				TEXT("high-fan-water-tree"),
				TEXT("red-bole-fork-tree"),
				TEXT("split-fan-water-tree"),
				TEXT("temperate-compact-yellow-wetland"),
				TEXT("temperate-compact-yellow-wetland-v1"),
				TEXT("temperate-low-green-wetland"),
				TEXT("temperate-short-green-wetland"),
				TEXT("temperate-swamp-large-green-tree"),
				TEXT("temperate-swamp-large-green-tree-v1"),
				TEXT("temperate-swamp-yellow-tree"),
				TEXT("temperate-autumn-birch"),
				TEXT("temperate-autumn-birch-east"),
				TEXT("temperate-columnar-broadleaf-tree"),
				TEXT("temperate-forked-weeping-tree"),
				TEXT("temperate-forked-weeping-tree-v1"),
				TEXT("temperate-green-birch"),
				TEXT("temperate-green-birch-east"),
				TEXT("temperate-marae-broadleaf"),
				TEXT("temperate-marae-broadleaf-west"),
				TEXT("temperate-open-broadleaf-tree"),
				TEXT("temperate-round-broadleaf-tree"),
				TEXT("temperate-small-twin-broadleaf"),
				TEXT("temperate-small-twin-broadleaf-east"),
				TEXT("temperate-twin-trunk-broadleaf"),
				TEXT("temperate-twin-trunk-broadleaf-east"),
				TEXT("temperate-wide-broadleaf-tree"),
				TEXT("temperate-wind-broadleaf"),
				TEXT("temperate-wind-broadleaf-west"),
				TEXT("temperate-woodland-broadleaf-tree"),
				TEXT("temperate-woodland-broadleaf-tree-east"),
				TEXT("yaraq-apple-tree"),
			};
			for (const TCHAR* Name : Names)
			{
				Result.Add(FName(Name), FSoftObjectPath(FString::Printf(
					TEXT("/Game/Mattekar/Rendition/WorldArt/WinterTrees/SM_Bare_%s.SM_Bare_%s"), Name, Name)));
			}
			return Result;
		}();
		return Trees;
	}

	inline TArray<FSoftObjectPath> PreloadPaths()
	{
		TArray<FSoftObjectPath> Paths = {
			FSoftObjectPath(AutumnLeaves),
			FSoftObjectPath(WinterBreathMaterial), FSoftObjectPath(WinterBreathPuffMesh),
			FSoftObjectPath(WeatherCollection), FSoftObjectPath(WinterDriftMaterial),
			FSoftObjectPath(WinterFootprintsMaterial), FSoftObjectPath(WinterMeltRingMaterial),
			FSoftObjectPath(WinterFrostBloomMaterial), FSoftObjectPath(WinterRoofSnowMaterial), FSoftObjectPath(WinterWindowGlowMaterial),
			FSoftObjectPath(WinterSpindriftSystem),
			FSoftObjectPath(WinterScreenGlowMaterial), FSoftObjectPath(WinterGradeMaterial),
			FSoftObjectPath(UngradedEffectsMaterial),
		};
		for (const TPair<FName, FSoftObjectPath>& Pair : BareTrees())
		{
			Paths.Add(Pair.Value);
		}
		return Paths;
	}

	// Each row is one Spring ground-cover flower species, from open heads through edge mixes to closed buds.
	inline TConstArrayView<const TCHAR*> SpringFlowerNames()
	{
		static constexpr const TCHAR* Names[] = {
			TEXT("ButtercupCore"), TEXT("ButtercupEdge"), TEXT("ButtercupBud"),
			TEXT("StitchwortCore"), TEXT("StitchwortEdge"), TEXT("StitchwortBud"),
			TEXT("RiverBlueCore"), TEXT("RiverBlueEdge"), TEXT("RiverBlueBud"),
			TEXT("PoppyCore"), TEXT("PoppyEdge"), TEXT("PoppyBud"), TEXT("Sage"),
		};
		return MakeArrayView(Names, UE_ARRAY_COUNT(Names));
	}

	inline FString SpringFlowerMeshPath(int32 Slot)
	{
		const TConstArrayView<const TCHAR*> Names = SpringFlowerNames();
		if (!Names.IsValidIndex(Slot))
		{
			return FString();
		}
		return FString::Printf(TEXT("/Game/Mattekar/Rendition/Biome/P2/Spring/SM_%s.SM_%s"),
			Names[Slot], Names[Slot]);
	}

	inline TArray<FSoftObjectPath> SpringPreloadPaths()
	{
		const TConstArrayView<const TCHAR*> Names = SpringFlowerNames();
		TArray<FSoftObjectPath> Paths;
		Paths.Reserve(Names.Num() + 2);
		for (int32 Slot = 0; Slot < Names.Num(); ++Slot)
		{
			Paths.Add(FSoftObjectPath(SpringFlowerMeshPath(Slot)));
		}
		Paths.Add(FSoftObjectPath(AppleBlossomMesh));
		Paths.Add(FSoftObjectPath(SpringFestivePosy));
		return Paths;
	}
}
