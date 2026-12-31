#include "AcBiomeDressingArtifact.h"
#include "AcBiomeAuthoredMotion.h"
#include "AcBiomeDressingMaterial.h"
#include "AcPrimitiveDataSlots.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "Components/StaticMeshComponent.h"
#include "UObject/UObjectGlobals.h"
#include "Util/AcAutumnGround.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcAutumnGrassTest,
	"Mattekar.Seasons.Autumn.Woodland",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcAutumnGrassTest::RunTest(const FString&)
{
	using AcAutumnGround::WoodlandAt;
	// Both views use patchy grass. Only the eastern edge carries broadleaf scenery.
	constexpr uint16 Meadow = 9 << 2;
	constexpr uint16 Grove = Meadow | (2 << 11);
	TArray<uint16> Terrain;
	Terrain.Init(Meadow, 81);
	Terrain[8 * 9 + 2] = Grove;
	TestEqual(TEXT("open grass keeps its oat tips"), WoodlandAt(Terrain, FVector2D(0.5, 0.25)), 0.0f);
	TestEqual(TEXT("the canopy reaches into the meadow"), WoodlandAt(Terrain, FVector2D(7.5 / 8, 0.25)), 0.5f);
	const float Edge = WoodlandAt(Terrain, FVector2D(1, 0.25));
	TestEqual(TEXT("broadleaf roots take the full woodland russet"), Edge, 1.0f);
	const FLinearColor East = AcAutumnGround::WoodlandColumns(Terrain, 6);
	TestEqual(TEXT("splat reads the same east edge at row two"),
		static_cast<float>((static_cast<uint32>(East.B) >> 4) & 3u) / 3.0f, Edge);
	Terrain[2] = Grove;
	TestEqual(TEXT("neighbour shares the edge"), WoodlandAt(Terrain, FVector2D(0, 0.25)), Edge);
	Terrain[2] = 3 << 2;
	const float Lush = WoodlandAt(Terrain, FVector2D(0, 0.25));
	// #8577: a treeless lush meadow takes only a little of the woodland tone.
	TestTrue(TEXT("lush ground takes some russet without trees"), Lush > 0.0f && Lush <= Edge / 3.0f);
	TestTrue(TEXT("fern, herb and coarse blades share stands"),
		IsAutumnPasturePlant(TEXT("species/holtburg-hill-fern")) && IsAutumnPasturePlant(TEXT("species/herb-yarrow")) &&
		IsAutumnPasturePlant(TEXT("species/short-grass-dense")));
	TestFalse(TEXT("fine lawn stays out"), IsAutumnPasturePlant(TEXT("species/holtburg-fine-grass")));
	int32 Rust = 0;
	int32 Clear = 0;
	for (int32 Row = 0; Row < 96; ++Row)
	{
		const FVector Root(192, Row, 110);
		const float Weight = AcAutumnGround::RustStand(0xAAB2, Root, 1.0f, 0.0f);
		Rust += Weight > 0.7f;
		Clear += Weight == 0.0f;
		TestEqual(TEXT("stand crosses the block edge"), Weight,
			AcAutumnGround::RustStand(0xABB2, FVector(0, Row, 110), 1.0f, 0.0f));
		TestEqual(TEXT("protected ground stays clear"), AcAutumnGround::RustStand(0xAAB2, Root, 0.0f, 0.0f), 0.0f);
		TestEqual(TEXT("wet ground stays green"), AcAutumnGround::RustStand(0xAAB2, Root, 1.0f, 1.0f), 0.0f);
	}
	TestTrue(TEXT("strong fans separated by unchanged turf"), Rust > 0 && Clear > Rust);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBiomeGrassSurfaceTest,
	"Mattekar.Biome.GrassSurface",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBiomeGrassSurfaceTest::RunTest(const FString&)
{
	UStaticMeshComponent* Grass = NewObject<UStaticMeshComponent>();
	UStaticMeshComponent* Herb = NewObject<UStaticMeshComponent>();
	// Seedhead grass and wormwood share a motion/MID bucket. The surface flag
	// must remain local to each primitive, including when a component is reused.
	ConfigureBiomeGrassSurface(*Grass, TEXT("species/desert-seedhead-grass"));
	ConfigureBiomeGrassSurface(*Herb, TEXT("species/herb-wormwood"));
	TestEqual(TEXT("seedhead grass opts in"), Grass->GetCustomPrimitiveData().Data[AcPrimitiveDataSlots::BiomeGrassSurface], 1.0f);
	TestEqual(TEXT("herb sharing its MID stays unchanged"), Herb->GetCustomPrimitiveData().Data[AcPrimitiveDataSlots::BiomeGrassSurface], 0.0f);
	ConfigureBiomeGrassSurface(*Grass, TEXT("species/short-grass-bent"));
	TestEqual(TEXT("short-grass variants opt in"), Grass->GetCustomPrimitiveData().Data[AcPrimitiveDataSlots::BiomeGrassSurface], 1.0f);
	ConfigureBiomeGrassSurface(*Grass, TEXT("species/holtburg-dry-grass"));
	TestEqual(TEXT("dry grass opts in independently of short-grass shading"), Grass->GetCustomPrimitiveData().Data[AcPrimitiveDataSlots::BiomeGrassSurface], 1.0f);
	ConfigureBiomeGrassSurface(*Grass, TEXT("species/forest-mushrooms"));
	TestEqual(TEXT("non-grass reuse clears the flag"), Grass->GetCustomPrimitiveData().Data[AcPrimitiveDataSlots::BiomeGrassSurface], 0.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBiomeAuthoredMotionTest,
	"Mattekar.Biome.AuthoredMotion",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBiomeAuthoredMotionTest::RunTest(const FString&)
{
	// StartBlock shares MIDs by quantized strength and archetype. Every
	// species in a shared bucket must agree on all parameters written afterwards.
	TMap<uint16, FAcBiomeAuthoredMotion> MotionByCacheClass;
	const auto CheckCacheClass = [this, &MotionByCacheClass](const FAcBiomeAuthoredMotion& Motion)
	{
		const uint16 CacheClass = static_cast<uint16>(FMath::Clamp(
			FMath::RoundToInt(Motion.Strength * 255.0f), 0, 255)) |
			(static_cast<uint16>(FMath::Clamp(FMath::RoundToInt(Motion.Archetype * 255.0f), 0, 255)) << 8);
		if (const FAcBiomeAuthoredMotion* Existing = MotionByCacheClass.Find(CacheClass))
		{
			TestEqual(TEXT("shared MID has one color branch"), Motion.bShortGrass, Existing->bShortGrass);
			TestEqual(TEXT("shared MID has one root mode"), Motion.Strength > 0.0f, Existing->Strength > 0.0f);
			TestEqual(TEXT("shared MID has one root height"), Motion.RootHeightCm, Existing->RootHeightCm);
			TestEqual(TEXT("shared MID has one displacement limit"), Motion.MaximumOffsetCm, Existing->MaximumOffsetCm);
		}
		else
		{
			MotionByCacheClass.Add(CacheClass, Motion);
		}
	};
	for (const TCHAR* Species : {TEXT("species/short-grass"), TEXT("species/short-grass-bent"),
		TEXT("species/short-grass-spreading"), TEXT("species/short-grass-dense")})
	{
		const FAcBiomeAuthoredMotion Motion = FAcBiomeAuthoredMotion::ForSpecies(Species);
		TestEqual(TEXT("grass preserves its sway strength"), Motion.Strength, 0.55f);
		TestEqual(TEXT("grass retains its response timing"), Motion.Archetype, 0.25f);
		TestTrue(TEXT("grass retains its separate color branch"), Motion.bShortGrass);
		CheckCacheClass(Motion);
	}
	for (const TCHAR* Species : {TEXT("species/herb-comfrey"), TEXT("species/herb-ginseng"),
		TEXT("species/herb-mugwort"), TEXT("species/herb-yarrow"),
		TEXT("species/herb-shadowroot"), TEXT("species/herb-soulweed")})
	{
		const FAcBiomeAuthoredMotion Motion = FAcBiomeAuthoredMotion::ForSpecies(Species);
		TestEqual(TEXT("herbs opt into gentle sway"), Motion.Strength, 0.25f);
		TestEqual(TEXT("herbs use stem response"), Motion.Archetype, 0.6f);
		TestFalse(TEXT("herb colors do not enter the grass branch"), Motion.bShortGrass);
		TestTrue(TEXT("combined wind/contact stays inside the smallest herb margin"),
			Motion.MaximumOffsetCm <= (50.0f - 40.01f) * 0.92f);
		CheckCacheClass(Motion);
	}
	const FAcBiomeAuthoredMotion Fern = FAcBiomeAuthoredMotion::ForSpecies(TEXT("species/forest-tall-fern"));
	for (const TCHAR* Species : {TEXT("species/holtburg-dry-grass"), TEXT("species/holtburg-creeping-weed")})
	{
		const FAcBiomeAuthoredMotion Motion = FAcBiomeAuthoredMotion::ForSpecies(Species);
		TestTrue(TEXT("low covers use restrained rooted motion"), Motion.Strength > 0 && Motion.MaximumOffsetCm <= 1.5f);
		TestFalse(TEXT("low covers retain authored colors"), Motion.bShortGrass);
		CheckCacheClass(Motion);
	}
	TestEqual(TEXT("fern uses delayed frond response"), Fern.Archetype, 1.0f);
	for (const TCHAR* Species : {TEXT("species/herb-damiana"), TEXT("species/herb-myrrh"),
		TEXT("species/desert-shrub"), TEXT("species/desert-dead-scrub"), TEXT("species/desert-spreading-grass"),
		TEXT("species/desert-seedhead-grass"), TEXT("species/herb-wormwood")})
	{
		const FAcBiomeAuthoredMotion Motion = FAcBiomeAuthoredMotion::ForSpecies(Species);
		TestTrue(TEXT("desert plants opt into bounded rooted motion"),
			Motion.Strength > 0.0f && Motion.MaximumOffsetCm <= 6.0f);
		TestFalse(TEXT("desert palette stays out of the temperate grass branch"), Motion.bShortGrass);
		CheckCacheClass(Motion);
	}
	for (const TCHAR* Species : {TEXT("species/desert-wind-grass"), TEXT("species/dry-tuft")})
	{
		const FAcBiomeAuthoredMotion Motion = FAcBiomeAuthoredMotion::ForSpecies(Species);
		TestTrue(TEXT("desert blades move within their clearance"),
			Motion.Strength > 0.0f && Motion.MaximumOffsetCm > 0.0f && Motion.MaximumOffsetCm <= 9.0f);
		TestFalse(TEXT("desert blades keep their straw palette"), Motion.bShortGrass);
		CheckCacheClass(Motion);
	}
	CheckCacheClass(Fern);
	for (const TCHAR* Species : {TEXT("species/tundra-wind-grass"), TEXT("species/tundra-seed-sedge"), TEXT("species/tundra-dwarf-willow"),
		TEXT("species/tundra-juniper-mat"), TEXT("species/tundra-frost-reed"),
		TEXT("species/tundra-cushion-grass"), TEXT("species/tundra-willow-thicket")})
	{
		const FAcBiomeAuthoredMotion Motion = FAcBiomeAuthoredMotion::ForSpecies(Species);
		TestTrue(TEXT("tundra plants have bounded rooted motion"), Motion.Strength > 0.0f && Motion.MaximumOffsetCm <= 8.0f);
		TestFalse(TEXT("tundra palette avoids temperate grass tint"), Motion.bShortGrass);
		CheckCacheClass(Motion);
	}
	const FAcBiomeAuthoredMotion Ribbon = FAcBiomeAuthoredMotion::ForSpecies(TEXT("species/tundra-ribbon-grass"));
	CheckCacheClass(Ribbon);
	TestTrue(TEXT("ribbon grass bends within its placement envelope"),
		Ribbon.MaximumOffsetCm > 6.0f && Ribbon.MaximumOffsetCm <= (175.0f - 153.58f) * 0.85f);
	TestTrue(TEXT("ribbon grass catches gusts below its highest tips"),
		Ribbon.Strength > 0.22f && Ribbon.RootHeightCm > 0.0f && Ribbon.RootHeightCm < 50.0f);
	TestFalse(TEXT("ribbon grass retains its straw palette"), Ribbon.bShortGrass);
	TestTrue(TEXT("fern flex mask reaches the fronds below the highest tip"),
		Fern.RootHeightCm > 0.0f && Fern.RootHeightCm < 175.9f);
	TestTrue(TEXT("fern has stronger response than the restrained herbs"), Fern.Strength > 0.25f);
	TestTrue(TEXT("fern movement stays inside its placement margin"),
		Fern.MaximumOffsetCm <= (174.0f - 158.1f) * 0.92f);
	for (const TCHAR* Species : {TEXT("species/desert-saltbush"), TEXT("species/desert-wildflowers"),
		TEXT("species/desert-spear-rosette")})
	{
		const FAcBiomeAuthoredMotion Motion = FAcBiomeAuthoredMotion::ForSpecies(Species);
		TestTrue(TEXT("understory has restrained rooted motion"), Motion.Strength > 0.0f && Motion.MaximumOffsetCm <= 4.0f);
		TestFalse(TEXT("understory keeps its own palette"), Motion.bShortGrass);
		CheckCacheClass(Motion);
	}
	for (const TCHAR* Species : {TEXT("species/desert-curled-leaf-litter"), TEXT("species/desert-root-fragments"),
		TEXT("species/tundra-loose-gravel"), TEXT("species/tundra-conifer-litter"),
		TEXT("species/desert-ironstone-chips"), TEXT("species/forest-moss-rock"), TEXT("species/forest-fallen-twigs"),
		TEXT("species/forest-mushrooms"), TEXT("species/unknown"), TEXT("species/fern-clump"),
		TEXT("species/desert-mineral-fragments"), TEXT("species/desert-palm-frond-litter"),
		TEXT("species/desert-weathered-slab"), TEXT("species/desert-quartz-cluster")})
	{
		TestEqual(TEXT("rigid/unrequested species remain static"),
			FAcBiomeAuthoredMotion::ForSpecies(Species).Strength, 0.0f);
		CheckCacheClass(FAcBiomeAuthoredMotion::ForSpecies(Species));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBiomePlacementContractV2Test,
	"Mattekar.Biome.PlacementContractV2",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBiomePlacementContractV2Test::RunTest(const FString&)
{
	const uint32 FineRemastered = AcBiomePlacementFlags::FineStaticClearance |
		AcBiomePlacementFlags::RemasteredOnly;
	TestTrue(TEXT("fine Remastered Micro flags are valid"),
		AcBiomePlacementContract::FlagsValid(
			FineRemastered, EAcBiomeDressingLayer::Micro));
	TestFalse(TEXT("fine clearance without Remastered-only rejects"),
		AcBiomePlacementContract::FlagsValid(
			AcBiomePlacementFlags::FineStaticClearance,
			EAcBiomeDressingLayer::Micro));
	TestFalse(TEXT("Remastered-only without fine clearance rejects"),
		AcBiomePlacementContract::FlagsValid(
			AcBiomePlacementFlags::RemasteredOnly,
			EAcBiomeDressingLayer::Micro));
	TestFalse(TEXT("fine Meso placement rejects"),
		AcBiomePlacementContract::FlagsValid(
			FineRemastered, EAcBiomeDressingLayer::Meso));
	TestFalse(TEXT("unknown placement flag rejects"),
		AcBiomePlacementContract::FlagsValid(
			FineRemastered | (1u << 31), EAcBiomeDressingLayer::Micro));
	TestTrue(TEXT("fine placement may override only an exact STATIC parent"),
		AcBiomePlacementContract::AllowsExcludedParent(
			FineRemastered, AcBiomeExclusionBits::Static));
	TestFalse(TEXT("fine placement may not override a mixed exclusion parent"),
		AcBiomePlacementContract::AllowsExcludedParent(
			FineRemastered, AcBiomeExclusionBits::Static | (1u << 0)));
	TestFalse(TEXT("Restored effective art skips Remastered-only placements"),
		AcBiomePlacementContract::IsAdmitted(FineRemastered, false));
	TestTrue(TEXT("effective Remastered art admits Remastered-only placements"),
		AcBiomePlacementContract::IsAdmitted(FineRemastered, true));
	return true;
}

#endif
