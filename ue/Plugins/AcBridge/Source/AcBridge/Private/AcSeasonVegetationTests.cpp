#include "Util/AcSeasonVegetation.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcBiomeDressingMaterial.h"
#include "AcSandstoneVariation.h"
#include "AcSeasonCover.ush"
#include "Util/AcBareCrownShelter.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"

#include "Misc/AutomationTest.h"

// ADR 0062 / #7915: winter vegetation eligibility -- the terrain cover at a plant's root and which plants respond.

static uint16 TerrainWordOfType(uint8 Type)
{
	return static_cast<uint16>(Type << 2);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSeasonPlantBurialTest,
	"Mattekar.Seasons.Vegetation.PlantBurial",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSeasonPlantBurialTest::RunTest(const FString&)
{
	const EAcBiomeWinterRole Grass = EAcBiomeWinterRole::Grass;
	TestTrue(TEXT("packed path presses grass"), BiomePathWinterLoad(Grass, 1, 0.7f) > BiomePathWinterLoad(Grass, 1, 0.4f));
	TestEqual(TEXT("unworn grass keeps its load"), BiomePathWinterLoad(Grass, 1, 0), 1.0f);
	TestEqual(TEXT("traffic preserves partial cover"), BiomePathWinterLoad(Grass, 0.6f, 1), 0.6f);
	TestEqual(TEXT("wear does not bury herbs"), BiomePathWinterLoad(EAcBiomeWinterRole::Herb, 1, 1), 1.0f);
	const float Marsh = AcSeasonWinterCover(4.0f);
	TestEqual(TEXT("settled snow hides a runner"), AcSeasonPlantBurial(Marsh, 1, 1, 0.2f, 1), 1.0f);
	TestEqual(TEXT("scoured mud beside it keeps the leaves"), AcSeasonPlantBurial(Marsh, 1, 1, 0.8f, 1), 0.0f);
	TestEqual(TEXT("thawed clover emerges"), AcSeasonPlantBurial(0.7f, 0.7f, 1, 0.2f, 0), 0.0f);
	TestEqual(TEXT("deep snow buries even windblown litter"), AcSeasonPlantBurial(1.2f, 1.2f, 1, 1, 1), 1.0f);
	TestEqual(TEXT("no burial outside winter"), AcSeasonPlantBurial(1.2f, 1.2f, 0, 0, 1), 0.0f);
	const FVector SouthBank(0.0, -85.0 * 19200.0, 2000.0);
	const float Scale = AcSeasonSiteScale(85.0f * 192.0f, 20.0f);
	const float BankLoad = AcSeasonVegetation::WetlandLitterLoad(0.2f * Scale, SouthBank);
	TestEqual(TEXT("a water-diluted runner sinks on settled snow"), AcSeasonPlantBurial(BankLoad, Scale, 1, 0.4f, 1), 1.0f);
	TestEqual(TEXT("southern wind scour still reveals the runner"), AcSeasonPlantBurial(BankLoad, Scale, 1, 0.8f, 1), 0.0f);
	TestEqual(TEXT("no load stays dry"), AcSeasonVegetation::WetlandLitterLoad(0.0f, SouthBank), 0.0f);
	TestEqual(TEXT("a heavier load survives"), AcSeasonVegetation::WetlandLitterLoad(Scale, SouthBank), Scale);

	// #8123: the water surface's frost sheet over a freshwater bank (AcShoreIceBand) buries what lies under it.
	constexpr float Fresh = 0.30f;
	TestEqual(TEXT("dry land carries no frost sheet"), AcSeasonVegetation::BankFrostSnow(0.0f, Fresh), 0.0f);
	TestEqual(TEXT("the bank under the sheet is snow"), AcSeasonVegetation::BankFrostSnow(0.25f, Fresh), 1.0f);
	TestEqual(TEXT("the wet silt line at the ice lip is not"), AcSeasonVegetation::BankFrostSnow(0.45f, Fresh), 0.0f);
	TestEqual(TEXT("open water is not"), AcSeasonVegetation::BankFrostSnow(0.8f, Fresh), 0.0f);
	TestEqual(TEXT("a sea bank lays no frost sheet"), AcSeasonVegetation::BankFrostSnow(0.25f, 0.55f), 0.0f);
	const float SheetLoad = AcSeasonVegetation::WetlandLitterLoad(0.2f * Scale, SouthBank, 1.0f);
	TestEqual(TEXT("litter under the sheet sinks even where the wind scours"),
		AcSeasonPlantBurial(SheetLoad, Scale, 1, 1.0f, 1), 1.0f);
	TestEqual(TEXT("an all-water root under the sheet still sinks"),
		AcSeasonPlantBurial(AcSeasonVegetation::WetlandLitterLoad(0.0f, SouthBank, 1.0f), Scale, 1, 1.0f, 1), 1.0f);
	TestEqual(TEXT("the sheet buries nothing outside winter"), AcSeasonPlantBurial(SheetLoad, Scale, 0, 0, 1), 0.0f);
	TestEqual(TEXT("off the sheet the load is unchanged"), AcSeasonVegetation::WetlandLitterLoad(0.2f * Scale, SouthBank, 0.0f),
		BankLoad);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSeasonVegetationRootCoverTest,
	"Mattekar.Seasons.Vegetation.RootCover",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSeasonVegetationRootCoverTest::RunTest(const FString&)
{
	constexpr int32 Dimension = 9;
	constexpr float CellSize = 24.0f;
	// Grassland (full cover) everywhere except column X = 1, which is yellow sand (none).
	TArray<uint16> Words;
	Words.Init(TerrainWordOfType(1), Dimension * Dimension);
	for (int32 Y = 0; Y < Dimension; ++Y)
	{
		Words[1 * Dimension + Y] = TerrainWordOfType(10);
	}
	// A road bit and scene bits do not change the type.
	Words[5 * Dimension + 5] |= 0x3u | (0x1Fu << 11);

	TestEqual(TEXT("on a grassland vertex"), AcSeasonVegetation::RootCover(Words, Dimension, CellSize, 0.0, 0.0),
		1.0f);
	TestEqual(TEXT("on a sand vertex"), AcSeasonVegetation::RootCover(Words, Dimension, CellSize, 24.0, 48.0),
		0.0f);
	TestTrue(TEXT("a quarter of the way from grass to sand"), FMath::IsNearlyEqual(
		AcSeasonVegetation::RootCover(Words, Dimension, CellSize, 6.0, 30.0), 0.75f, 1.0e-4f));
	TestTrue(TEXT("halfway from sand back to grass"), FMath::IsNearlyEqual(
		AcSeasonVegetation::RootCover(Words, Dimension, CellSize, 36.0, 10.0), 0.5f, 1.0e-4f));
	TestEqual(TEXT("road and scene bits keep the type"),
		AcSeasonVegetation::RootCover(Words, Dimension, CellSize, 120.0, 120.0), 1.0f);
	TestEqual(TEXT("the far block edge clamps to its last vertex"),
		AcSeasonVegetation::RootCover(Words, Dimension, CellSize, 192.0, 192.0), 1.0f);
	TestEqual(TEXT("past the block clamps too"),
		AcSeasonVegetation::RootCover(Words, Dimension, CellSize, 400.0, -5.0), 1.0f);

	Words[8 * Dimension + 8] = TerrainWordOfType(15); // existing snow: today's systems own it
	TestEqual(TEXT("existing snow terrain takes no seasonal cover"),
		AcSeasonVegetation::RootCover(Words, Dimension, CellSize, 192.0, 192.0), 0.0f);
	Words[0] = TerrainWordOfType(7); // packed dirt: partial cover
	TestEqual(TEXT("dirt takes partial cover"), AcSeasonVegetation::RootCover(Words, Dimension, CellSize, 0.0, 0.0),
		0.5f);

	TestEqual(TEXT("a malformed grid fails dry"),
		AcSeasonVegetation::RootCover(TArray<uint16>{1, 2, 3}, Dimension, CellSize, 0.0, 0.0), 0.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSeasonVegetationResponseTest,
	"Mattekar.Seasons.Vegetation.Response",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSeasonVegetationResponseTest::RunTest(const FString&)
{
	const FVector UpperLotus(96.396, 86.465, 21.262);
	TestTrue(TEXT("upper lotus pad reaches the water"), FMath::IsNearlyEqual(
		AcSeasonVegetation::GardenLotusLiftCm(0xB36F, 0x40000070, UpperLotus), 9.8, 0.001));
	TestTrue(TEXT("high lower-basin root settles back onto the water"), FMath::IsNearlyEqual(
		AcSeasonVegetation::GardenLotusLiftCm(0xB36F, 0x4000006A, FVector(95.277, 86.324, 20.632)), -6.7, 0.001));
	TestEqual(TEXT("unrelated lotus keeps its authored offset"),
		AcSeasonVegetation::GardenLotusLiftCm(0xB36F, 0x40000080, UpperLotus), 0.0);
	TestEqual(TEXT("placement ids are local to a block"),
		AcSeasonVegetation::GardenLotusLiftCm(0x1234, 0x40000070, UpperLotus), 0.0);
	TestTrue(TEXT("the larger twin also sheds its crown"), AcSeasonVegetation::IsWinterBroadleaf(0x02000325));
	UStaticMeshComponent* Twin = NewObject<UStaticMeshComponent>();
	const FVector Root(350.0, 20.0, 75.0);
	Twin->SetWorldTransform(FTransform(FQuat::Identity, Root, FVector(0.8)));
	Twin->SetStaticMesh(NewObject<UStaticMesh>(Twin));
	AcSeasonVegetation::FitLargeTwinTrunk(*Twin, 0x02000325);
	TestTrue(TEXT("fallback keeps native size"), Twin->GetComponentScale().Equals(FVector(0.8)));
	Twin->SetStaticMesh(NewObject<UStaticMesh>(Twin, TEXT("temperate-twin-trunk-broadleaf")));
	AcSeasonVegetation::FitLargeTwinTrunk(*Twin, 0x02000251);
	TestTrue(TEXT("donor keeps placement scale"), Twin->GetComponentScale().Equals(FVector(0.8)));
	AcSeasonVegetation::FitLargeTwinTrunk(*Twin, 0x02000325);
	TestTrue(TEXT("large twin scales around its root"),
		Twin->GetComponentScale().Equals(FVector(1.2)) && Twin->GetComponentLocation().Equals(Root));

	// A conifer, the wind broadleaf, a leaf-atlas broadleaf, the small twin's alias, a wetland tree, a bush, the
	// large green wetland tree and the Sho apple tree (#7943), the world fern, the shrub-stones brush (#8578).
	for (const uint32 Model : {0x020002DAu, 0x02000246u, 0x02000240u, 0x020002DCu, 0x020012FDu, 0x020007A3u,
		0x020014A5u, 0x020014B1u, 0x020014AAu, 0x020017E8u, 0x01003C0Cu,
		0x020010CCu, 0x020010D0u, 0x020010CBu, 0x0100104Eu,
		0x020010C8u, 0x020010CFu, 0x020010C9u, 0x020010CEu,
		0x020010C5u, 0x020010C7u, 0x020010CDu,
		0x02000E8Fu, 0x020003F9u, 0x0100113Cu,
		0x020013D2u, 0x02000214u, 0x02000C85u, 0x02001964u, 0x02000F76u, 0x010012B1u,
		0x020003EEu, 0x02000322u, 0x02001064u, 0x020007A5u, 0x020007A6u, 0x0200035Fu,
		0x02000A37u, 0x02000B2Eu, 0x02000C65u, 0x02001293u, 0x02001294u, 0x0200129Au, 0x0200129Bu, 0x020012FEu})
	{
		TestTrue(FString::Printf(TEXT("%08X responds to winter"), Model),
			AcSeasonVegetation::IsWinterResponsiveScenery(Model));
		// Scenery float 2 carries either the sandstone seed or the winter cover, never both.
		TestFalse(FString::Printf(TEXT("%08X is not a sandstone model"), Model),
			AcSandstoneVariation::IsSupported(Model));
	}
	TestFalse(TEXT("copperthorn keeps its colliding core"), AcSeasonVegetation::IsGroundFlower(0x02002246));
	for (const uint32 Mound : {0x02001293u, 0x02001294u, 0x02002246u})
	{
		TestTrue(TEXT("flowering mound takes seasonal pigment"), AcSeasonVegetation::IsFloweringMound(Mound));
		TestFalse(TEXT("mound keeps its leaves in winter"), AcSeasonVegetation::IsWinterBroadleaf(Mound));
	}
	for (const uint32 Flower : {0x020007A5u, 0x020007A6u, 0x020027A2u, 0x020027A3u, 0x020027A4u})
	{
		TestTrue(TEXT("ground flowers use the rosette mask"), AcSeasonVegetation::IsGroundFlower(Flower));
		TestFalse(TEXT("flowers cannot release canopy shelter"), AcBareCrownShelter::HasBareWinterCrown(Flower));
	}
	for (const uint32 Lily : {0x020003D1u, 0x020003D2u})
	{
		TestTrue(FString::Printf(TEXT("%08X is a floating water lily"), Lily),
			AcSeasonVegetation::IsWaterLily(Lily));
	}
	TestFalse(TEXT("cattails are not water lilies"), AcSeasonVegetation::IsWaterLily(0x020003D3u));
	for (const uint32 Wetland : {0x020003EDu, 0x020003EEu, 0x020003EFu, 0x02000A38u, 0x020012FCu, 0x020012FDu,
		0x020004BEu, 0x020012FFu})
	{
		TestTrue(FString::Printf(TEXT("%08X swaps to a bare crown"), Wetland),
			AcSeasonVegetation::IsWinterBroadleaf(Wetland));
		TestTrue(FString::Printf(TEXT("%08X still reads winter root cover"), Wetland),
			AcSeasonVegetation::IsWinterResponsiveScenery(Wetland));
	}
	TestFalse(TEXT("a flowering bush keeps its branches"), AcSeasonVegetation::IsGroundFlower(0x020007A4));
	TestFalse(TEXT("Moss blooms retain their stems under snow"), AcSeasonVegetation::IsGroundFlower(0x02000A37));
	TestFalse(TEXT("Spotted fan rosettes retain their paddles"), AcSeasonVegetation::IsGroundFlower(0x020014AF));
	TestFalse(TEXT("Spotted fan giants retain their crowns"), AcSeasonVegetation::IsWinterBroadleaf(0x020014A8));
	for (const uint32 YoungFir : {0x020003A2u, 0x020003A3u})
	{
		TestTrue(TEXT("young firs add local winter load over their permanent snow"),
			AcSeasonVegetation::IsWinterResponsiveScenery(YoungFir) && AcSeasonVegetation::IsDustedConifer(YoungFir));
	}
	TestFalse(TEXT("the snow-laden tiered fir keeps its authored snow"),
		AcSeasonVegetation::IsWinterResponsiveScenery(0x020003A4));
	TestFalse(TEXT("a giant mushroom has no winter look"),
		AcSeasonVegetation::IsWinterResponsiveScenery(0x02000B38));
	TestFalse(TEXT("the fern beside the boulder keeps float 2 for its stone"),
		AcSeasonVegetation::IsWinterResponsiveScenery(0x02001065));

	TestTrue(TEXT("short grass straws"),
		ResolveBiomeWinterRole(TEXT("species/short-grass-dense")) == EAcBiomeWinterRole::Grass);
	TestTrue(TEXT("Holtburg fine grass straws"),
		ResolveBiomeWinterRole(TEXT("species/holtburg-fine-grass")) == EAcBiomeWinterRole::Grass);
	TestTrue(TEXT("white flowers are culled"),
		ResolveBiomeWinterRole(TEXT("species/holtburg-white-flowers")) == EAcBiomeWinterRole::Flower);
	TestTrue(TEXT("ferns die back"),
		ResolveBiomeWinterRole(TEXT("species/forest-tall-fern")) == EAcBiomeWinterRole::Herb);
	TestTrue(TEXT("clover can be buried separately from tall herbs"),
		ResolveBiomeWinterRole(TEXT("species/holtburg-creeping-weed")) == EAcBiomeWinterRole::CreepingHerb);
	TestTrue(TEXT("a deep layer buries fallen needles"),
		ResolveBiomeWinterRole(TEXT("species/tundra-conifer-litter")) == EAcBiomeWinterRole::Litter);
	TestTrue(TEXT("woody scrub stays dormant"),
		ResolveBiomeWinterRole(TEXT("species/desert-scrub")) == EAcBiomeWinterRole::DormantLeaf);
	TestTrue(TEXT("stones keep their look"),
		ResolveBiomeWinterRole(TEXT("species/forest-moss-rock")) == EAcBiomeWinterRole::None);
	return true;
}

#endif
