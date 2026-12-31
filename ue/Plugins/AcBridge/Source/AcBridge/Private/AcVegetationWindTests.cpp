#include "AcVegetationWindDomain.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcVegetationWind.h"
#include "Algo/AnyOf.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialInterface.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcVegetationWindShelterTest, "Mattekar.Biome.VegetationWind.ShelteredWorldArt",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcVegetationWindShelterTest::RunTest(const FString&)
{
	// #3679: the flowering plant in a Sho Arcanum vase is retail setup 0x020007A2, drawn as this bush.
	UStaticMesh* Bush = LoadObject<UStaticMesh>(nullptr, TEXT(
		"/Game/Mattekar/Rendition/WorldArt/TemperateCorner/temperate-low-bush/StaticMeshes/temperate-low-bush.temperate-low-bush"));
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!TestNotNull(TEXT("World-art bush"), Bush) || !TestNotNull(TEXT("Engine cube"), Cube))
	{
		return false;
	}
	UAcVegetationWindDomain* Wind = NewObject<UAcVegetationWindDomain>(GetTransientPackage());
	const auto Place = [](UStaticMesh* Mesh)
	{
		UStaticMeshComponent* Component = NewObject<UStaticMeshComponent>(GetTransientPackage());
		Component->SetStaticMesh(Mesh);
		return Component;
	};

	UStaticMeshComponent* Indoor = Place(Bush);
	Wind->AddWorldArt(*Indoor, true);
	TestFalse(TEXT("A sheltered copy does not sway"), Indoor->bEvaluateWorldPositionOffset);

	UStaticMeshComponent* Outdoor = Place(Bush);
	Wind->AddWorldArt(*Outdoor, false);
	TestTrue(TEXT("An exposed copy keeps its sway"), Outdoor->bEvaluateWorldPositionOffset);

	UStaticMeshComponent* Enclosed = Place(Bush);
	Wind->AddWorldArt(*Enclosed, true);
	Wind->AddEnclosedWorldArt(*Enclosed);
	TestTrue(TEXT("A copy in an enclosed cell sways in the dungeon breeze"), Enclosed->bEvaluateWorldPositionOffset);
	TestTrue(TEXT("Its small sway keeps its shadow cached"),
		Enclosed->ShadowCacheInvalidationBehavior == EShadowCacheInvalidationBehavior::Rigid);

	UStaticMeshComponent* EnclosedOther = Place(Cube);
	Wind->AddEnclosedWorldArt(*EnclosedOther);
	TestTrue(TEXT("The breeze leaves meshes that are not world art alone"),
		EnclosedOther->ShadowCacheInvalidationBehavior != EShadowCacheInvalidationBehavior::Rigid);

	UStaticMeshComponent* Other = Place(Cube);
	Wind->AddWorldArt(*Other, true);
	TestTrue(TEXT("Shelter leaves meshes that are not world art alone"), Other->bEvaluateWorldPositionOffset);

	UStaticMesh* Banner = LoadObject<UStaticMesh>(nullptr, TEXT(
		"/Game/Mattekar/Rendition/WorldArt/TornHangings/ram-fork/StaticMeshes/ram-fork.ram-fork"));
	if (!TestNotNull(TEXT("The sandstone hall's banner"), Banner))
	{
		return false;
	}
	UStaticMeshComponent* Cloth = Place(Banner);
	const int32 IdleIndex = Cloth->GetCustomPrimitiveDataIndexForScalarParameter(TEXT("ClothIdleCm"));
	if (!TestTrue(TEXT("The drawn material accepts indoor drift"), IdleIndex != INDEX_NONE))
	{
		return false;
	}
	const auto IdleCm = [IdleIndex](const UStaticMeshComponent& Component)
	{
		const TArray<float>& Data = Component.GetCustomPrimitiveData().Data;
		return Data.IsValidIndex(IdleIndex) ? Data[IdleIndex] : 0.0f;
	};
	Wind->AddWorldArt(*Cloth, true);
	TestTrue(TEXT("A sheltered banner drifts close up"), Cloth->bEvaluateWorldPositionOffset && IdleCm(*Cloth) > 0.0f);
	TestEqual(TEXT("The drift stops at 40 m with the current view distance scale"),
		Cloth->WorldPositionOffsetDisableDistance,
		AcVegetationWind::EngineDisableDistance(4000, AcVegetationWind::EngineDistanceScale()));
	Wind->AddEnclosedWorldArt(*Cloth);
	TestTrue(TEXT("Dungeon placement replaces shelter with the breeze"),
		Cloth->bEvaluateWorldPositionOffset && IdleCm(*Cloth) == 0.0f &&
		Cloth->ShadowCacheInvalidationBehavior == EShadowCacheInvalidationBehavior::Rigid);
	UStaticMeshComponent* Exposed = Place(Banner);
	Wind->AddWorldArt(*Exposed, false);
	TestTrue(TEXT("The outdoor copy still sees weather"), Exposed->bEvaluateWorldPositionOffset && IdleCm(*Exposed) == 0.0f);
	return true;
}

// Named for the content gate (tools/ue_content_gate.py), which runs it before WorldArt is pushed: #8897's Moss
// blooms shipped in a family the wind budget did not know, so they evaluated wind at any distance.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcVegetationWindCoverageTest, "Mattekar.SurfaceResponse.VegetationWindCoverage",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcVegetationWindCoverageTest::RunTest(const FString&)
{
	static const TCHAR* const WorldArtRoot = TEXT("/Game/Mattekar/Rendition/WorldArt/");
	// These families are placed by their own owners, outside the streamed world-art setup budget.
	static const TCHAR* const OwnBudget[] = {
		// Regional streams and their kits.
		TEXT("/Game/Mattekar/Rendition/WorldArt/NorthernDirelands/"),
		TEXT("/Game/Mattekar/Rendition/WorldArt/DesertCoast/"),
		TEXT("/Game/Mattekar/Rendition/WorldArt/Wetland/"),
		TEXT("/Game/Mattekar/Rendition/WorldArt/Tundra/"),
		TEXT("/Game/Mattekar/Rendition/WorldArt/BarrenMountains/"),
		// Authored props and biome or dungeon dressing.
		TEXT("/Game/Mattekar/Rendition/WorldArt/FarmedPines/"),
		TEXT("/Game/Mattekar/Rendition/WorldArt/ForestTallFern/"),
		TEXT("/Game/Mattekar/Rendition/WorldArt/ForestFernClump/"),
		// Winter's bare trees, which UAcVegetationWindDomain swaps onto the components it already tracks.
		TEXT("/Game/Mattekar/Rendition/WorldArt/WinterTrees/"),
		// Exterior cloth attached by the town, fort and gate presenters, not room statics.
		TEXT("/Game/Mattekar/Rendition/WorldArt/Signs/AluvianFrame/SM_TownCloth."),
		TEXT("/Game/Mattekar/Rendition/WorldArt/SharedFortifications/SM_banner_cloth."),
		TEXT("/Game/Mattekar/Rendition/WorldArt/CastleFortifications/SM_banner_cloth."),
		TEXT("/Game/Mattekar/Rendition/WorldArt/Sho/Gates/SM_banner_cloth."),
		TEXT("/Game/Mattekar/Rendition/WorldArt/Sho/Fences/SM_banner_cloth."),
		// The same canvas shader also drives tent shells, awnings and windmill sails.
		TEXT("/Game/Mattekar/Rendition/WorldArt/WeddingPavilion/"),
		TEXT("/Game/Mattekar/Rendition/WorldArt/Gharundim/TentEDC/"),
		TEXT("/Game/Mattekar/Rendition/WorldArt/Gharundim/TentF06/"),
		TEXT("/Game/Mattekar/Rendition/WorldArt/Gharundim/BuildingF38/"),
		TEXT("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Tent/"),
		TEXT("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Windmill/SM_rotor_3."),
	};
	IAssetRegistry& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
	Registry.WaitForCompletion();
	// add_cloth_motion embeds pavilion-wind.hlsl in a custom expression rather than calling
	// MF_AcBiomeMotion. Follow its shared wind include and cloth inputs through material instances too.
	TArray<FName> Pending{FName(TEXT("/Game/Mattekar/RuntimeContent/MF_AcBiomeMotion"))};
#if WITH_EDITOR
	TArray<FName> WeatherUsers;
	Registry.GetReferencers(TEXT("/Game/Mattekar/RuntimeContent/MPC_AcWeather"), WeatherUsers,
		UE::AssetRegistry::EDependencyCategory::Package, UE::AssetRegistry::EDependencyQuery::Hard);
	for (const FName Package : WeatherUsers)
	{
		if (!Package.ToString().StartsWith(WorldArtRoot))
		{
			continue;
		}
		TArray<FAssetData> Assets;
		Registry.GetAssetsByPackageName(Package, Assets);
		for (const FAssetData& Asset : Assets)
		{
			if (Asset.AssetClassPath != UMaterial::StaticClass()->GetClassPathName())
			{
				continue;
			}
			const UMaterial* Material = Cast<UMaterial>(Asset.GetAsset());
			if (!TestNotNull(*Asset.GetObjectPathString(), Material))
			{
				continue;
			}
			for (const TObjectPtr<UMaterialExpression>& Expression : Material->GetExpressions())
			{
				const UMaterialExpressionCustom* Custom = Cast<UMaterialExpressionCustom>(Expression);
				if (Custom && Custom->IncludeFilePaths.Contains(TEXT("/Plugin/AcBridge/Private/AcWindField.ush")) &&
					Custom->Inputs.ContainsByPredicate([](const FCustomInput& Input) { return Input.InputName == TEXT("Tint"); }))
				{
					Pending.Add(Package);
					break;
				}
			}
		}
	}
	TestTrue(TEXT("The wind walk also found cloth masters"), Pending.Num() > 1);
#endif
	TSet<FName> Seen(Pending);
	TArray<FString> Missing;
	int32 Meshes = 0;
	while (!Pending.IsEmpty())
	{
		TArray<FName> Referencers;
		Registry.GetReferencers(Pending.Pop(), Referencers, UE::AssetRegistry::EDependencyCategory::Package,
			UE::AssetRegistry::EDependencyQuery::Hard);
		for (const FName Package : Referencers)
		{
			if (Seen.Contains(Package))
			{
				continue;
			}
			Seen.Add(Package);
			TArray<FAssetData> Assets;
			Registry.GetAssetsByPackageName(Package, Assets);
			for (const FAssetData& Asset : Assets)
			{
				const UClass* Class = Asset.GetClass();
				if (Class && Class->IsChildOf(UMaterialInterface::StaticClass()))
				{
					Pending.Add(Package);
				}
				else if (Class && Class->IsChildOf(UStaticMesh::StaticClass()))
				{
					const FString Path = Asset.GetObjectPathString();
					if (!Path.StartsWith(WorldArtRoot) ||
						Algo::AnyOf(OwnBudget, [&Path](const TCHAR* Root) { return Path.StartsWith(Root); }))
					{
						continue;
					}
					++Meshes;
					if (!AcVegetationWind::IsWindFamily(Path))
					{
						Missing.Add(Path);
					}
				}
			}
		}
	}
	TestTrue(TEXT("the walk finds the authored trees and plants"), Meshes > 50);
	for (const FString& Path : Missing)
	{
		AddError(FString::Printf(TEXT("%s sways in the wind but no wind family budgets it (AcVegetationWind.cpp WindFamilies)"),
			*Path));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcVegetationWindSeasonShadowRefreshTest,
	"Mattekar.Biome.VegetationWind.SeasonShadowRefreshSpreads",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcVegetationWindSeasonShadowRefreshTest::RunTest(const FString&)
{
	// #8049: a settled season refreshes one slice a tick for one sweep, never every caster in one frame.
	AcVegetationWind::FSeasonShadowRefresh Refresh;
	const auto CountRefreshes = [&Refresh](float Weight, int32 Ticks)
	{
		int32 Count = 0;
		for (int32 Tick = 0; Tick < Ticks; ++Tick)
		{
			Count += Refresh.Advance(Weight) ? 1 : 0;
		}
		return Count;
	};
	constexpr int32 Sweep = static_cast<int32>(AcVegetationWind::ShadowRefreshSlices);
	TestEqual(TEXT("a steady season refreshes nothing"), CountRefreshes(0.0f, 100), 0);
	TestFalse(TEXT("a weight that has barely moved waits for a step"), Refresh.Advance(0.01f));
	TestTrue(TEXT("a step's move starts a sweep"), Refresh.Advance(0.25f));
	TestEqual(TEXT("which runs to its end even while the weight holds"), CountRefreshes(0.25f, 100), Sweep - 1);
	TestEqual(TEXT("settling at 1 refreshes for exactly one sweep"), CountRefreshes(1.0f, 100), Sweep);
	TestEqual(TEXT("snapping from Winter to Spring also sweeps once"), CountRefreshes(-1.0f, 100), Sweep);
	TestTrue(TEXT("a step out of Spring starts a sweep"), Refresh.Advance(-0.75f));
	TestEqual(TEXT("a snap back to 0 restarts the sweep, so every caster gets 0"), CountRefreshes(0.0f, 100), Sweep);
	TestTrue(TEXT("a step starts a sweep"), Refresh.Advance(0.1f));
	TestTrue(TEXT("a further step during it does not restart it"), Refresh.Advance(0.3f));
	TestEqual(TEXT("held there, the sweep finishes and a catch-up sweep follows for the casters it passed early"),
		CountRefreshes(0.3f, 200), 2 * Sweep - 2);

	// The schedule's slow ease (#8198): 300 s at 60 ticks a second from Winter through Default to Spring, on the
	// domain's smoothstep halves, refreshes a small share of its ticks instead of every one, and still ends swept.
	constexpr int32 HalfTicks = 150 * 60;
	int32 Refreshed = 0;
	for (int32 Tick = 1; Tick <= 2 * HalfTicks; ++Tick)
	{
		const float Progress = static_cast<float>(Tick <= HalfTicks ? HalfTicks - Tick : Tick - HalfTicks) / HalfTicks;
		const float Weight = Progress * Progress * (3.0f - 2.0f * Progress) * (Tick <= HalfTicks ? 1.0f : -1.0f);
		Refreshed += Refresh.Advance(Weight) ? 1 : 0;
	}
	TestTrue(FString::Printf(TEXT("a slow ease refreshes under a fifth of its ticks (%d of %d)"), Refreshed,
		2 * HalfTicks), Refreshed > 0 && Refreshed < 2 * HalfTicks / 5);
	// The last tick reached -1 and started the settling sweep; its remaining ticks run on.
	TestEqual(TEXT("and its settle at Spring sweeps once more"), CountRefreshes(-1.0f, 100), Sweep - 1);
	return true;
}
#endif
