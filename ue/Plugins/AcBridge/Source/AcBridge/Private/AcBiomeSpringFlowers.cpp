#include "AcBiomeDressingDomain.h"
#include "AcBiomeDressingMaterial.h"
#include "AcInstancedLod.h"
#include "AcPrimitiveDataSlots.h"
#include "AcSeasonAssets.h"
#include "AcSeasonCover.ush"
#include "AcSeasonDomain.h"
#include "AcVegetationWindDomain.h"
#include "AcWorldStreamer.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"

// Select among roots which already survived the quality, wear and floor filters.
static double FlowerRandom(int32 X, int32 Y, uint32 Seed)
{
	uint32 Value = X * 0x9e3779b1u + Y * 0x165667b1u + Seed * 0x27d4eb2du;
	Value = (Value ^ (Value >> 16)) * 0x45d9f3bu;
	Value = (Value ^ (Value >> 16)) * 0x45d9f3bu;
	return (Value ^ (Value >> 16)) / 4294967296.0;
}

static double FlowerNoise(double X, double Y, uint32 Seed)
{
	const auto Corner = [Seed](int32 I, int32 J)
	{
		return ((I * 0x9e3779b1u ^ J * 0x165667b1u ^ Seed) * 0x27d4eb2du) / 4294967296.0;
	};
	const int32 I = FMath::FloorToInt(X);
	const int32 J = FMath::FloorToInt(Y);
	const double U = FMath::SmoothStep(0.0, 1.0, X - I);
	const double V = FMath::SmoothStep(0.0, 1.0, Y - J);
	return FMath::Lerp(FMath::Lerp(Corner(I, J), Corner(I, J + 1), V),
		FMath::Lerp(Corner(I + 1, J), Corner(I + 1, J + 1), V), U);
}

static int32 FlowerSlotAt(const FAcBiomeDressingPlacement& Root, TConstArrayView<uint8> Terrain,
	int32 Side, bool bDry, TConstArrayView<FIntPoint> Banks, const FLinearColor* ScatterAridity = nullptr)
{
	// The wear pass leaves a few very short tufts even on a desire path.
	// They must never turn into full-height plants when we exchange the mesh.
	if (Root.FieldWear > .10f)
	{
		return INDEX_NONE;
	}
	const int32 Column = Root.LocalXcm * Side / 19200;
	const int32 Row = Root.LocalYcm * Side / 19200;
	if (Column < 1 || Column >= Side - 1 || Row < 1 || Row >= Side - 1)
	{
		return INDEX_NONE;
	}
	const int32 Centre = 2 * (Row * Side + Column);
	const uint8 Type = Terrain[Centre];
	if ((Type != 1 && Type != 3 && Type != 9 && Type != 21) || Terrain[Centre + 1] != 0)
	{
		return INDEX_NONE;
	}
	for (int32 J = -1; J <= 1; ++J)
	{
		for (int32 I = -1; I <= 1; ++I)
		{
			if (Terrain[Centre + 2 * (J * Side + I) + 1] >= 128)
			{
				return INDEX_NONE;
			}
		}
	}

	const double Y = (Root.Landblock & 255) * 192.0 + Root.LocalYcm * .01;
	const float Stage = AcSeasonSpringStage(static_cast<float>(Y), Root.LocalZcm * .01f);
	const float Bloom = AcSeasonSpringBloom(AC_SPRING_SPECIES_FLOWERS, Stage);
	if (Bloom <= 0.0f)
	{
		return INDEX_NONE;
	}

	const auto Roll = [&Root](uint32 Salt)
	{
		return FlowerRandom(Root.LocalXcm, Root.LocalYcm, Root.Landblock + Salt);
	};
	const bool bMeadow = !bDry && (Type == 1 || Type == 3);
	if (ScatterAridity)
	{
		// Keep the sparse forest floor (#8450) and patchy grass scatter. On
		// open grass the same roots will follow the pasture colonies below.
		if (bDry)
		{
			return INDEX_NONE;
		}
		const float U = Root.LocalXcm / 19200.0f;
		const float V = Root.LocalYcm / 19200.0f;
		const FLinearColor& Corners = *ScatterAridity;
		const float Arid = FMath::BiLerp(Corners.R, Corners.G, Corners.B, Corners.A, U, V);
		if (Roll(12) < AcSeasonSmoothStep(0.0f, 0.35f, Arid))
		{
			return INDEX_NONE;
		}
		if (!bMeadow)
		{
			if (Roll(11) >= (Type == 21 ? .42 : .075) * Bloom)
			{
				return INDEX_NONE;
			}
			const double Mix = Roll(13);
			return Mix < .42 ? 0 : (Mix < .80 ? 3 : 6);
		}
	}

	const double X = (Root.Landblock >> 8) * 192.0 + Root.LocalXcm * .01;
	// Rotate and warp a loose field of ellipses. The large cell picks the species,
	// while the two smaller scales nibble at the edge independently of the head mix.
	constexpr uint32 Seed = 1558;
	// Wider spacing on open ground gathers more roots per island without
	// increasing the share of the field covered by flowers.
	const double U = (.79 * X + .613 * Y + 1.75 * FlowerNoise(X / 5, Y / 5, 764)) /
		(bMeadow ? 11.6 : 9.6) + FMath::Frac(Seed * .617);
	const double V = (.613 * X - .79 * Y + 1.65 * FlowerNoise(X / 3.6, Y / 3.6, 2291)) /
		(bMeadow ? 9.2 : 6.6) + FMath::Frac(Seed * .521);
	const int32 I = FMath::FloorToInt(U);
	const int32 J = FMath::FloorToInt(V);
	const double A = U - I - .335 - .33 * FlowerRandom(I, J, Seed + 732);
	double ColonyCentre = .315 + .37 * FlowerRandom(I, J, Seed + 44);
	// Three adjacent buttercup colonies can read as one straight band.
	// Stagger the middle one across the row, using only eligible roots.
	if (!bDry && FlowerRandom(I, J, Seed) < .5 &&
		FlowerRandom(I - 1, J, Seed) < .5 && FlowerRandom(I + 1, J, Seed) < .5)
	{
		ColonyCentre = ColonyCentre < .5 ? .25 : .75;
	}
	const double B = V - J - ColonyCentre;
	const double Radius = .202 + .111 * FlowerRandom(I, J, Seed + 99);
	const double Edge = (FlowerNoise(X / 1.27, Y / 1.27, 8733) - .5) * .52 +
		(FlowerNoise(X / .55, Y / .55, 98426) - .5) * .3;
	const double Core = FMath::SmoothStep(0.0, 1.0, (1.17 - FMath::Sqrt(A * A + B * B) / Radius - Edge) * 1.88);
	const double Density = 2.96 * Core + (ScatterAridity ? 0.0 : .025);
	if (Roll(1) >= Bloom * Density)
	{
		return INDEX_NONE;
	}
	int32 Species = 0;
	if (bMeadow)
	{
		// A buttercup heart with stitchwort breaking along one flank. Let
		// the cell choose how much white advances into the yellow.
		const double White = FlowerRandom(I, J, Seed);
		Species = White + 1.35 * A + .34 * (1.0 - Core) > .52 ? 1 : 0;
	}
	else
	{
		const double Colour = FlowerRandom(I, J, Seed + (Roll(2) < .23 * (1.0 - Core) ? 55 : 0));
		Species = Colour < .50 ? 0 : (Colour < .80 ? 1 : 2);
	}
	if (bDry)
	{
		// Planted street margins only. Never scatter over sand or an open desert lawn.
		bool bStreet = false;
		for (int32 Dy = -4; Dy <= 4 && !bStreet; ++Dy)
		{
			for (int32 Dx = -4; Dx <= 4; ++Dx)
			{
				if (Row + Dy >= 0 && Row + Dy < Side && Column + Dx >= 0 && Column + Dx < Side &&
					Terrain[Centre + 2 * (Dy * Side + Dx) + 1] > 0)
				{
					bStreet = true;
					break;
				}
			}
		}
		if (!bStreet)
		{
			return INDEX_NONE;
		}
		if (Roll(3) > .72)
		{
			return 12;
		}
		Species = 3;
	}
	else if (Type == 3 && !Banks.IsEmpty())
	{
		// Favour low blue flowers within two terrain cells of running water.
		// Fade back into the colony mix over the broad grass above the wet bank.
		const double Reach = (48.0 + 36.0 * Roll(8)) * Side / 192.0;
		for (const FIntPoint& Bank : Banks)
		{
			if (FMath::Square(Bank.X - Column) + FMath::Square(Bank.Y - Row) < Reach * Reach)
			{
				Species = 2;
				break;
			}
		}
	}
	// Short grass still uses at most three groups per binding.
	if (ScatterAridity)
	{
		return Species * 3;
	}
	const double Open = FMath::Pow(Core, Species == 0 ? 2.25 : 1.45);
	return Species * 3 + (Roll(4) < Open ? 0 : (Roll(5) < .5 ? 1 : 2));
}

void UAcBiomeDressingDomain::SplitFlowerSlots(const FBlockPlanInput& Input, TArray<FGroupPlan>& Groups, int32 Limit)
{
	const int32 Side = Input.TerrainSide;
	if (Side <= 0 || Input.FlowerTerrain.Num() != 2 * Side * Side || Groups.Num() >= Limit)
	{
		return;
	}
	int32 Sand = 0;
	TArray<FIntPoint> Banks;
	for (int32 Index = 0; Index < Input.FlowerTerrain.Num(); Index += 2)
	{
		Sand += Input.FlowerTerrain[Index] == 10;
		// Only the water's edge can be the nearest point to a grass root.
		if (Input.FlowerTerrain[Index] == 16)
		{
			const int32 X = (Index / 2) % Side;
			const int32 Y = (Index / 2) / Side;
			if ((X > 0 && Input.FlowerTerrain[Index - 2] != 16) ||
				(X + 1 < Side && Input.FlowerTerrain[Index + 2] != 16) ||
				(Y > 0 && Input.FlowerTerrain[Index - 2 * Side] != 16) ||
				(Y + 1 < Side && Input.FlowerTerrain[Index + 2 * Side] != 16))
			{
				Banks.Emplace(X, Y);
			}
		}
	}

	// Reuse a single draw per variant across wind cells of the same species. The
	// original wind cells keep their identities. When full, leave the tuft alone.
	TArray<FGroupPlan> Extras;
	for (FGroupPlan& Source : Groups)
	{
		const FString& Species = Input.SpeciesBindings[Source.BindingIndex].SpeciesKey;
		const bool bScatter = Species == TEXT("species/short-grass");
		if (Source.ClumpVariant != INDEX_NONE || Source.Layer != EAcBiomeDressingLayer::Micro ||
			(!bScatter && Species != TEXT("species/holtburg-fine-grass") && Species != TEXT("species/holtburg-hill-grass")))
		{
			continue;
		}
		Source.Placements.RemoveAll([&](FAcBiomeDressingPlacement& Root)
		{
			const int32 Slot = FlowerSlotAt(Root, Input.FlowerTerrain, Side, Sand > Side * Side / 10, Banks,
				bScatter ? &Input.FlowerAridity : nullptr);
			if (Slot == INDEX_NONE)
			{
				return false;
			}
			FGroupPlan* Target = Extras.FindByPredicate([&](const FGroupPlan& Other)
			{
				return Other.FlowerSlot == Slot && Other.BindingIndex == Source.BindingIndex && Other.ZoneId == Source.ZoneId &&
					Other.ResponseClass == Source.ResponseClass;
			});
			if (!Target)
			{
				if (Groups.Num() + Extras.Num() >= Limit)
				{
					return false;
				}
				Target = &Extras.AddDefaulted_GetRef();
				Target->FlowerSlot = Slot;
				Target->BindingIndex = Source.BindingIndex;
				Target->ZoneId = Source.ZoneId;
				Target->ResponseClass = Source.ResponseClass;
				Target->WindCell = 16 + Slot; // Response identities after the 4x4 wind cells.
			}
			Target->Placements.Add(MoveTemp(Root));
			return true;
		});
	}
	Groups.RemoveAll([](const FGroupPlan& Group) { return Group.Placements.IsEmpty(); });
	Groups.Append(MoveTemp(Extras));
}

void UAcBiomeDressingDomain::UpdateFlowers(uint32 Landblock, FCommittedBlock& Block)
{
	const bool bSpring = Season && Season->GetEffectiveSeason() == EAcSeason::Spring;
	if (Block.bFlowering == bSpring || !Streamer)
	{
		return;
	}
	Block.bFlowering = bSpring;
	for (FCommittedBlock::FFlowerGroup& Group : Block.Flowers)
	{
		UInstancedStaticMeshComponent* Component = Group.Component.Get();
		if (!Component || (!bSpring && Group.GrassScales.IsEmpty()))
		{
			continue;
		}
		const FAcBiomeSpeciesBinding& Grass = SpeciesBindings[Group.BindingIndex];
		UStaticMesh* Mesh = Grass.Mesh.Get();
		if (bSpring)
		{
			if (!FlowerMeshes.Contains(Group.Slot))
			{
				const FString Path = AcSeasonAssets::SpringFlowerMeshPath(Group.Slot);
				FlowerMeshes.Add(Group.Slot, Path.IsEmpty() ? nullptr : LoadObject<UStaticMesh>(nullptr, *Path));
			}
			Mesh = FlowerMeshes[Group.Slot];
			if (!Mesh || !Mesh->GetMaterial(0))
			{
				continue;
			}
		}
		// Reconcile any queued Winter transform bake in memory before reading GrassScales or
		// writing Spring transforms: no extra HISM update, no budget bypass, and no delayed
		// Winter restore can overwrite the swapped transforms (#8514).
		TArray<FQuat> PreWinterRotations;
		TArray<FVector> PreWinterScales;
		const bool bHadWinterBake = VegetationWind &&
			VegetationWind->ConsumeBakedGroundCover(*Component, PreWinterRotations, PreWinterScales);
		// Same instance indices, slope, yaw, height sample and contact history both ways.
		TArray<FTransform> Transforms;
		Transforms.Reserve(Component->GetInstanceCount());
		// The open sprays replace a much broader short-grass tuft. Fill
		// more of that footprint and clear the surrounding blades.
		const bool bBroadSpray = Group.Slot < 6 && Grass.SpeciesKey == TEXT("species/short-grass");
		for (int32 Index = 0; Index < Component->GetInstanceCount(); ++Index)
		{
			FTransform& Transform = Transforms.Add_GetRef(FTransform::Identity);
			Component->GetInstanceTransform(Index, Transform);
			if (bHadWinterBake && PreWinterRotations.IsValidIndex(Index))
			{
				Transform.SetRotation(PreWinterRotations[Index]);
			}
			if (bSpring)
			{
				Group.GrassScales.Add(bHadWinterBake && PreWinterScales.IsValidIndex(Index)
					? PreWinterScales[Index] : Transform.GetScale3D());
				const int32 X = FMath::RoundToInt(Transform.GetLocation().X);
				const int32 Y = FMath::RoundToInt(-Transform.GetLocation().Y);
				const bool bCore = Group.Slot < 12 && Group.Slot % 3 == 0;
				const double Width = (.84 + .44 * FlowerRandom(X, Y, Landblock + 6)) * 1.16 * (bCore ? 1.22 : .92);
				const double Height = FMath::Min(1.32, Width * (.79 + .44 * FlowerRandom(X, Y, Landblock + 7)));
				const double Spread = bBroadSpray ? Width * 1.50 : Width;
				Transform.SetScale3D(FVector(Spread, Spread, bBroadSpray ? Height * 1.24 : Height));
			}
			else
			{
				Transform.SetScale3D(Group.GrassScales[Index]);
			}
		}
		if (!bSpring)
		{
			Group.GrassScales.Empty();
		}
		Component->SetStaticMesh(Mesh);
		Component->BatchUpdateInstancesTransforms(0, Transforms, false, true, true);
		Component->SetMaterial(0, bSpring ? Mesh->GetMaterial(0) : Grass.Material.Get());
		Component->SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::BiomeGrassSurface, bSpring ? 0.0f : 1.0f);
		const FAcBiomeAuthoredMotion Motion = bSpring ? FAcBiomeAuthoredMotion{.42f, 26.f, 2.6f, false} :
			FAcBiomeAuthoredMotion::ForSpecies(Grass.SpeciesKey);
		Streamer->ApplySurfaceWeatherMaterials(Component, Landblock, .95f, 1, 0, 0, 0, 0,
			Motion.Strength, Motion.Archetype);
		if (UMaterialInstanceDynamic* Material = Cast<UMaterialInstanceDynamic>(Component->GetMaterial(0)))
		{
			ApplyBiomeDressingMaterial(*Material, Motion, bSpring ? FString(TEXT("species/spring-flowers")) : Grass.SpeciesKey);
			if (!bSpring)
			{
				RegisterNightGrassMaterial(*Material);
			}
		}
		AcInstancedLod::MatchComponentSwaps(*Component);
		AcInstancedLod::BuildTree(*Component);
	}
}

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSpringFlowerSitesTest, "Mattekar.Seasons.FlowerSites",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSpringFlowerSitesTest::RunTest(const FString&)
{
	constexpr int32 Side = 128;
	TArray<uint8> Terrain;
	Terrain.SetNumZeroed(2 * Side * Side);
	for (int32 Index = 0; Index < Terrain.Num(); Index += 2)
	{
		Terrain[Index] = 3;
	}
	FAcBiomeDressingPlacement Root;
	Root.Landblock = 0xa9b4;
	Root.LocalZcm = 6600;
	int32 Flowers = 0;
	int32 Cores = 0;
	int32 Poppies = 0;
	int32 Sage = 0;
	for (int32 Index = 0; Index < 1600; ++Index)
	{
		Root.LocalXcm = 7600 + (Index % 40) * 50;
		Root.LocalYcm = 15200 + (Index / 40) * 50;
		// A dry verge has its own colony centres, independent of the buttercup stagger.
		const int32 Centre = 2 * (Root.LocalYcm / 150 * Side + Root.LocalXcm / 150);
		TestEqual(TEXT("A dry lawn without a street stays bare"), FlowerSlotAt(Root, Terrain, Side, true, {}), INDEX_NONE);
		Terrain[Centre + 3] = 24;
		const int32 DrySlot = FlowerSlotAt(Root, Terrain, Side, true, {});
		if (DrySlot != INDEX_NONE)
		{
			TestTrue(TEXT("Only dry species along desert streets"), DrySlot >= 9 && DrySlot <= 12);
			Poppies += DrySlot < 12;
			Sage += DrySlot == 12;
			Root.FieldWear = .35f;
			TestEqual(TEXT("No heads on surviving trampled roots"), FlowerSlotAt(Root, Terrain, Side, true, {}), INDEX_NONE);
			Root.FieldWear = 0.f;
			Terrain[Centre] = 10;
			TestEqual(TEXT("Sand excludes all flowers"), FlowerSlotAt(Root, Terrain, Side, true, {}), INDEX_NONE);
			Terrain[Centre] = 3;
		}
		Terrain[Centre + 3] = 0;
		const int32 Slot = FlowerSlotAt(Root, Terrain, Side, false, {});
		if (Slot == INDEX_NONE)
		{
			continue;
		}
		++Flowers;
		Cores += Slot % 3 == 0;
		TestTrue(TEXT("Temperate species"), Slot >= 0 && Slot < 9);
		const FIntPoint NearBank[] = { FIntPoint(60, 100) };
		const FIntPoint FarBank[] = { FIntPoint(1, 1) };
		TestTrue(TEXT("The lush river margin uses low blue heads"), FlowerSlotAt(Root, Terrain, Side, false, NearBank) >= 6);
		TestEqual(TEXT("Distant water leaves pasture alone"), FlowerSlotAt(Root, Terrain, Side, false, FarBank), Slot);
		Terrain[Centre + 3] = 128;
		TestEqual(TEXT("Keep space along the road"), FlowerSlotAt(Root, Terrain, Side, false, {}), INDEX_NONE);
		Terrain[Centre + 3] = 0;
		TestEqual(TEXT("Revisiting the site restores the same mix"), FlowerSlotAt(Root, Terrain, Side, false, {}), Slot);
	}
	TestTrue(TEXT("Cores, scattered edges and plenty of plain grass"), Cores > 0 && Cores < Flowers && Flowers < 800);
	TestTrue(TEXT("The dry street verge has poppies and sage"), Poppies > 0 && Sage > 0);

	// Ordinary grass at the southern conifer meadow. Sample the same roots
	// with different soils so a density change cannot be a different seed.
	const FLinearColor Temperate = FLinearColor::Transparent;
	const FLinearColor Desert = FLinearColor::White;
	int32 Lush = 0;
	int32 Buttercups = 0;
	int32 Stitchwort = 0;
	int32 Neighbours = 0;
	bool bPreviousFlower = false;
	int32 Patchy = 0;
	int32 ForestScatter = 0;
	int32 ForestColony = 0;
	Root.Landblock = 0x2846;
	Root.LocalZcm = 0;
	for (int32 Index = 0; Index < 1600; ++Index)
	{
		Root.LocalXcm = 14200 + (Index % 40) * 100;
		Root.LocalYcm = 5100 + (Index / 40) * 100;
		const int32 Centre = 2 * (Root.LocalYcm / 150 * Side + Root.LocalXcm / 150);
		Terrain[Centre] = 21;
		ForestScatter += FlowerSlotAt(Root, Terrain, Side, false, {}, &Temperate) != INDEX_NONE;
		Terrain[Centre] = 9;
		Patchy += FlowerSlotAt(Root, Terrain, Side, false, {}, &Temperate) != INDEX_NONE;
		Terrain[Centre] = 1;
		const int32 MeadowSlot = FlowerSlotAt(Root, Terrain, Side, false, {}, &Temperate);
		Buttercups += MeadowSlot == 0;
		Stitchwort += MeadowSlot == 3;
		Neighbours += Index % 40 != 0 && bPreviousFlower && MeadowSlot != INDEX_NONE;
		bPreviousFlower = MeadowSlot != INDEX_NONE;
		Terrain[Centre] = 3;
		if (FlowerSlotAt(Root, Terrain, Side, false, {}, &Temperate) == INDEX_NONE)
		{
			continue;
		}
		++Lush;
		const FIntPoint Bank[] = { FIntPoint(110, 45) };
		TestEqual(TEXT("Lush short grass on the bank blooms blue"),
			FlowerSlotAt(Root, Terrain, Side, false, Bank, &Temperate), 6);
		TestEqual(TEXT("No meadow scatter in desert grass"), FlowerSlotAt(Root, Terrain, Side, false, {}, &Desert), INDEX_NONE);
		Root.FieldWear = .4f;
		TestEqual(TEXT("Keep trodden tufts short"), FlowerSlotAt(Root, Terrain, Side, false, {}, &Temperate), INDEX_NONE);
		Root.FieldWear = 0.0f;
	}
	// Across the grid most roots stay green, but within a colony a root
	// one metre from a flower is much more likely to bloom too.
	const int32 MeadowFlowers = Buttercups + Stitchwort;
	TestTrue(TEXT("Separated yellow and white drifts in open short grass"),
		Buttercups > 0 && Stitchwort > 0 && MeadowFlowers < 400 && 2 * Neighbours > MeadowFlowers);
	TestTrue(TEXT("Sparse meadow heads on patchy turf, stronger swap rate on sparse forest floor"),
		Patchy > 0 && Patchy < Lush && Lush < 400 && ForestScatter > Lush && ForestScatter < 900);
	// #8450: woodland clearings (ForestFloor 21) admit spring colonies while keeping non-meadow
	// temperate types (5, 14, 28, 29) bare.
	Root.Landblock = 0xa9b4;
	Root.LocalZcm = 6600;
	bool bCheckedExcluded = false;
	for (int32 Index = 0; Index < 1600; ++Index)
	{
		Root.LocalXcm = 7600 + (Index % 40) * 50;
		Root.LocalYcm = 15200 + (Index / 40) * 50;
		const int32 Centre = 2 * (Root.LocalYcm / 150 * Side + Root.LocalXcm / 150);
		Terrain[Centre] = 21;
		const int32 ForestSlot = FlowerSlotAt(Root, Terrain, Side, false, {});
		if (ForestSlot != INDEX_NONE)
		{
			++ForestColony;
			if (!bCheckedExcluded)
			{
				bCheckedExcluded = true;
				for (const uint8 Excluded : {static_cast<uint8>(5), static_cast<uint8>(14),
					static_cast<uint8>(28), static_cast<uint8>(29)})
				{
					Terrain[Centre] = Excluded;
					TestEqual(TEXT("Excluded temperate type keeps no colonies"),
						FlowerSlotAt(Root, Terrain, Side, false, {}), INDEX_NONE);
					TestEqual(TEXT("Excluded temperate type keeps no scatter"),
						FlowerSlotAt(Root, Terrain, Side, false, {}, &Temperate), INDEX_NONE);
				}
			}
		}
		Terrain[Centre] = 3;
	}
	TestTrue(TEXT("Forest floor admits spring colonies with grass between"), ForestColony > 0 && ForestColony < 800);
	TestTrue(TEXT("Verified excluded temperate types on a flowering root"), bCheckedExcluded);

	// Reproduce a busy pasture with just one spare component. Unserved
	// variants must remain grass and no slot may appear twice.
	UAcBiomeDressingDomain::FBlockPlanInput Input;
	Input.TerrainSide = Side;
	Input.FlowerTerrain = MoveTemp(Terrain);
	Input.SpeciesBindings.AddDefaulted_GetRef().SpeciesKey = TEXT("species/holtburg-fine-grass");
	TArray<UAcBiomeDressingDomain::FGroupPlan> Groups;
	UAcBiomeDressingDomain::FGroupPlan& Grass = Groups.AddDefaulted_GetRef();
	Grass.BindingIndex = 0;
	for (int32 Index = 0; Index < 1600; ++Index)
	{
		Root.LocalXcm = 7600 + (Index % 40) * 50;
		Root.LocalYcm = 15200 + (Index / 40) * 50;
		Grass.Placements.Add(Root);
	}
	UAcBiomeDressingDomain::SplitFlowerSlots(Input, Groups, 1);
	TestEqual(TEXT("A full block leaves grass alone"), Groups[0].Placements.Num(), 1600);
	UAcBiomeDressingDomain::SplitFlowerSlots(Input, Groups, 2);
	TestEqual(TEXT("One extra group fits"), Groups.Num(), 2);
	TSet<FIntPoint> Sites;
	int32 Count = 0;
	for (const UAcBiomeDressingDomain::FGroupPlan& Group : Groups)
	{
		for (const FAcBiomeDressingPlacement& Placement : Group.Placements)
		{
			Sites.Add(FIntPoint(Placement.LocalXcm, Placement.LocalYcm));
			++Count;
		}
	}
	TestEqual(TEXT("No added placements"), Count, 1600);
	TestEqual(TEXT("No lost or repeated roots"), Sites.Num(), 1600);
	return true;
}
#endif
