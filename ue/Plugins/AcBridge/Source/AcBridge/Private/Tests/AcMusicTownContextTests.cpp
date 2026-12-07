#if WITH_DEV_AUTOMATION_TESTS
#include "AcMusicTownContext.h"
#include "AcMapCoordinates.h"
#include "AcMusicNamedRegionTable.h"
#include "Misc/AutomationTest.h"

#include <limits>

// A landblock and its local meters for a signed map coordinate (north is positive, east is
// positive), the inverse of AcMapCoordinates::FromLandblockLocal.
static void MakeAcMusicTownTestPosition(double NorthSouth, double EastWest, uint32& OutLandblock, FVector& OutLocal)
{
	constexpr double LandblockMeters = 192.0;
	constexpr double MetersPerCoordinate = 256.0 * LandblockMeters / AcMapCoordinates::SignedWorldSpan;
	const double East = (EastWest + AcMapCoordinates::CoordinateOrigin) * MetersPerCoordinate;
	const double North = (NorthSouth + AcMapCoordinates::CoordinateOrigin) * MetersPerCoordinate;
	const uint32 EastIndex = static_cast<uint32>(East / LandblockMeters);
	const uint32 NorthIndex = static_cast<uint32>(North / LandblockMeters);
	OutLandblock = (EastIndex << 8) | NorthIndex;
	OutLocal = FVector(East - EastIndex * LandblockMeters, North - NorthIndex * LandblockMeters, 0.0);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicTownContextTest,
	"Mattekar.Audio.Music.TownProximityTapersIntoWilderness",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicTownContextTest::RunTest(const FString&)
{
	FVector2D Center = FVector2D::ZeroVector;
	double EastWest = 0.0;
	double NorthSouth = 0.0;
	AcMapCoordinates::FromLandblockLocal(0x8080, 96.0, 96.0, Center, EastWest, NorthSouth);
	const TArray<FVector2D> Centers{Center};
	TestEqual(TEXT("A town center is fully active"),
		ResolveAcMusicTownActivity(Centers, 0x8080, FVector(96.0, 96.0, 0.0)), 1.0f);
	const float Outskirts = ResolveAcMusicTownActivity(Centers, 0x8180, FVector(96.0, 96.0, 0.0));
	const float Farther = ResolveAcMusicTownActivity(Centers, 0x8280, FVector(96.0, 96.0, 0.0));
	TestTrue(TEXT("Town activity decreases across landblock boundaries"), Outskirts > Farther && Outskirts < 1.0f && Farther > 0.0f);
	TestEqual(TEXT("The wilderness is outside town influence"),
		ResolveAcMusicTownActivity(Centers, 0x8380, FVector(96.0, 96.0, 0.0)), 0.0f);
	TestEqual(TEXT("A missing catalog is wilderness"),
		ResolveAcMusicTownActivity({}, 0x8080, FVector(96.0, 96.0, 0.0)), 0.0f);
	TestEqual(TEXT("Invalid player coordinates cannot create town activity"),
		ResolveAcMusicTownActivity(Centers, 0x8080, FVector(std::numeric_limits<double>::quiet_NaN(), 0.0, 0.0)), 0.0f);
	FString Error;
	FAcMusicNamedRegionTable Regions;
	TestTrue(TEXT("The shipped named regions load"), Regions.LoadShipped(Error));
	FAcMusicTownCatalog Shipped{};
	TestTrue(TEXT("The shipped city catalog loads for automatic music"), LoadAcMusicTownCatalog(Shipped, Regions, Error));
	TestTrue(TEXT("The catalog supplies every regional identity"),
		!Shipped.Sho.IsEmpty() && !Shipped.Aluvian.IsEmpty() && !Shipped.Gharundim.IsEmpty());
	uint32 Landblock = 0;
	FVector Local{FVector::ZeroVector};
	MakeAcMusicTownTestPosition(-14.9, 5.5, Landblock, Local);
	TestEqual(TEXT("Tufa, a small Gharu'ndim town, is Gharu'ndim"),
		ResolveAcMusicRegion(Shipped, Landblock, Local, EAcMusicRegion::Biome), EAcMusicRegion::Gharundim);
	MakeAcMusicTownTestPosition(-47.5, 25.1, Landblock, Local);
	TestEqual(TEXT("Khayyaban is Gharu'ndim"),
		ResolveAcMusicRegion(Shipped, Landblock, Local, EAcMusicRegion::Biome), EAcMusicRegion::Gharundim);
	MakeAcMusicTownTestPosition(-7.9, 73.0, Landblock, Local);
	TestNotEqual(TEXT("Dryreach, whose people are Aluvian, is not Gharu'ndim"),
		ResolveAcMusicRegion(Shipped, Landblock, Local, EAcMusicRegion::Biome), EAcMusicRegion::Gharundim);
	MakeAcMusicTownTestPosition(7.3, 4.9, Landblock, Local);
	TestTrue(TEXT("Al-Jalima's centre has town activity"),
		ResolveAcMusicTownActivity(Shipped.Towns, Landblock, Local) > 0.0f);
	TestEqual(TEXT("Al-Jalima is Gharu'ndim"),
		ResolveAcMusicRegion(Shipped, Landblock, Local, EAcMusicRegion::Biome), EAcMusicRegion::Gharundim);
	MakeAcMusicTownTestPosition(-13.1, 42.3, Landblock, Local);
	TestEqual(TEXT("Yanshi is Sho"), ResolveAcMusicRegion(Shipped, Landblock, Local, EAcMusicRegion::Biome), EAcMusicRegion::Sho);
	TestTrue(TEXT("with town activity"), ResolveAcMusicTownActivity(Shipped.Towns, Landblock, Local) > 0.0f);
	MakeAcMusicTownTestPosition(18.5, 63.0, Landblock, Local);
	TestEqual(TEXT("Eastham is Aluvian"),
		ResolveAcMusicRegion(Shipped, Landblock, Local, EAcMusicRegion::Biome), EAcMusicRegion::Aluvian);
	// Kryst lies in the Vesayen Isles: the region's score plays there, not a town's.
	MakeAcMusicTownTestPosition(-73.8, 82.9, Landblock, Local);
	TestEqual(TEXT("Kryst, in a named region, adds no town activity"),
		ResolveAcMusicTownActivity(Shipped.Towns, Landblock, Local), 0.0f);
	TestEqual(TEXT("and no culture"), ResolveAcMusicRegion(Shipped, Landblock, Local, EAcMusicRegion::Biome), EAcMusicRegion::Biome);
	// The Shadows destroyed Tou-Tou: the map still marks it, but it is no town and no Sho.
	MakeAcMusicTownTestPosition(-28.1, 95.3, Landblock, Local);
	TestEqual(TEXT("Tou-Tou, destroyed, adds no town activity"),
		ResolveAcMusicTownActivity(Shipped.Towns, Landblock, Local), 0.0f);
	TestEqual(TEXT("and no culture"), ResolveAcMusicRegion(Shipped, Landblock, Local, EAcMusicRegion::Biome), EAcMusicRegion::Biome);
	// Any town inside a named region defers: Yanshi, were its landblock (B46F) in one.
	FAcMusicNamedRegionTable AroundYanshi;
	TestTrue(TEXT("A region around Yanshi loads"), AroundYanshi.LoadFromString(
		TEXT(R"({"schema": "mattekar.music.named-regions.v1", "regions": {"aerlinthe": ["B46F"]}})"), Error));
	FAcMusicTownCatalog Deferred{};
	TestTrue(TEXT("The catalog loads around it"), LoadAcMusicTownCatalog(Deferred, AroundYanshi, Error));
	MakeAcMusicTownTestPosition(-13.1, 42.3, Landblock, Local);
	TestEqual(TEXT("A town in a named region adds no town activity"),
		ResolveAcMusicTownActivity(Deferred.Towns, Landblock, Local), 0.0f);
	TestEqual(TEXT("and no culture"), ResolveAcMusicRegion(Deferred, Landblock, Local, EAcMusicRegion::Biome), EAcMusicRegion::Biome);
	FAcMusicTownCatalog Everywhere{};
	LoadAcMusicTownCatalog(Everywhere, FAcMusicNamedRegionTable{}, Error);
	TestEqual(TEXT("while the other towns keep theirs"), Deferred.Towns.Num(), Everywhere.Towns.Num() - 1);
	FAcMusicTownCatalog Sho{};
	Sho.Sho = Centers;
	TestEqual(TEXT("Regional identity extends beyond the town activity radius"),
		ResolveAcMusicRegion(Sho, 0x8380, FVector(96.0, 96.0, 0.0), EAcMusicRegion::Biome), EAcMusicRegion::Sho);
	TestEqual(TEXT("A new region does not enter outside one kilometer"),
		ResolveAcMusicRegion(Sho, 0x8580, FVector(156.0, 96.0, 0.0), EAcMusicRegion::Biome), EAcMusicRegion::Biome);
	TestEqual(TEXT("The previous region holds across its entry boundary"),
		ResolveAcMusicRegion(Sho, 0x8580, FVector(156.0, 96.0, 0.0), EAcMusicRegion::Sho), EAcMusicRegion::Sho);
	TestEqual(TEXT("The region releases beyond its outer boundary"),
		ResolveAcMusicRegion(Sho, 0x8780, FVector(96.0, 96.0, 0.0), EAcMusicRegion::Sho), EAcMusicRegion::Biome);
	TestEqual(TEXT("Unknown locations clear regional identity"),
		ResolveAcMusicRegion(Sho, 0x8080, FVector(std::numeric_limits<double>::quiet_NaN(), 0.0, 0.0), EAcMusicRegion::Sho), EAcMusicRegion::Biome);
	TestEqual(TEXT("An empty catalog cannot create a region"),
		ResolveAcMusicRegion(FAcMusicTownCatalog{}, 0x8080, FVector(96.0, 96.0, 0.0), EAcMusicRegion::Sho), EAcMusicRegion::Biome);
	FAcMusicTownCatalog Gharundim{};
	Gharundim.Gharundim = Centers;
	TestEqual(TEXT("Gharu'ndim cities select their own region"),
		ResolveAcMusicRegion(Gharundim, 0x8080, FVector(96.0, 96.0, 0.0), EAcMusicRegion::Biome), EAcMusicRegion::Gharundim);
	TestEqual(TEXT("Gharu'ndim identity holds across the entry boundary"),
		ResolveAcMusicRegion(Gharundim, 0x8580, FVector(156.0, 96.0, 0.0), EAcMusicRegion::Gharundim), EAcMusicRegion::Gharundim);
	FAcMusicTownCatalog Neighbors{};
	Neighbors.Aluvian = Centers;
	AcMapCoordinates::FromLandblockLocal(0x8480, 96.0, 96.0, Center, EastWest, NorthSouth);
	Neighbors.Gharundim.Add(Center);
	TestEqual(TEXT("The nearer region wins between two neighbors"),
		ResolveAcMusicRegion(Neighbors, 0x8380, FVector(96.0, 96.0, 0.0), EAcMusicRegion::Biome), EAcMusicRegion::Gharundim);
	TestEqual(TEXT("A held region is not displaced by a nearer neighbor inside its outer boundary"),
		ResolveAcMusicRegion(Neighbors, 0x8380, FVector(96.0, 96.0, 0.0), EAcMusicRegion::Aluvian), EAcMusicRegion::Aluvian);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicOpenAirWeddingTest,
	"Mattekar.Audio.Music.OpenAirWeddingsHoldTheirEdge",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicOpenAirWeddingTest::RunTest(const FString&)
{
	// The Plateau wedding's officiant stands at 0x49B8 (55.5, 96.0); the listener measured the
	// venue live from beside him, at (62.0, 95.3).
	TestTrue(TEXT("The Plateau altar is the wedding"), IsAcMusicAtOpenAirWedding(0x49B8, FVector(62.0, 95.3, 240.0), false));
	TestTrue(TEXT("and so is its reception tent, 59 m away"), IsAcMusicAtOpenAirWedding(0x49B8, FVector(114.5, 96.0, 240.0), false));
	TestFalse(TEXT("65 m away is not, walking in"), IsAcMusicAtOpenAirWedding(0x49B8, FVector(120.5, 96.0, 240.0), false));
	TestTrue(TEXT("but holds, walking out"), IsAcMusicAtOpenAirWedding(0x49B8, FVector(120.5, 96.0, 240.0), true));
	TestFalse(TEXT("until 70 m"), IsAcMusicAtOpenAirWedding(0x49B8, FVector(130.5, 96.0, 240.0), true));
	// The cutoffs themselves, 0.1 m either side (along the officiant's own row, 96.0124).
	TestTrue(TEXT("59.9 m is in, walking in"), IsAcMusicAtOpenAirWedding(0x49B8, FVector(55.5021 + 59.9, 96.0124, 240.0), false));
	TestFalse(TEXT("60.1 m is out, walking in"), IsAcMusicAtOpenAirWedding(0x49B8, FVector(55.5021 + 60.1, 96.0124, 240.0), false));
	TestTrue(TEXT("69.9 m holds, walking out"), IsAcMusicAtOpenAirWedding(0x49B8, FVector(55.5021 + 69.9, 96.0124, 240.0), true));
	TestFalse(TEXT("70.1 m releases, walking out"), IsAcMusicAtOpenAirWedding(0x49B8, FVector(55.5021 + 70.1, 96.0124, 240.0), true));
	// The Ithaenc Cathedral's officiant stands at 0xF518 (172.3, 179.7), near the landblock's
	// north edge: 50 m north of him lies in the next landblock.
	TestTrue(TEXT("The cathedral's benches are the wedding"), IsAcMusicAtOpenAirWedding(0xF518, FVector(184.5, 178.2, 180.0), false));
	TestTrue(TEXT("across the landblock boundary too"), IsAcMusicAtOpenAirWedding(0xF519, FVector(172.3, 37.7, 180.0), false));
	TestFalse(TEXT("Plateau Village below is not"), IsAcMusicAtOpenAirWedding(0x49B6, FVector(96.0, 96.0, 0.0), false));
	TestFalse(TEXT("nor is an unknown position"),
		IsAcMusicAtOpenAirWedding(0x49B8, FVector(std::numeric_limits<double>::quiet_NaN(), 96.0, 0.0), true));
	return true;
}
#endif
