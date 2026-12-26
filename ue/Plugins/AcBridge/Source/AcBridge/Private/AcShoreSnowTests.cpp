#include "AcSurfaceResponseDomain.h"
#include "AcSurfaceResponseInternal.h"
#include "AcWorldStreamer.h"
#include "Util/AcFrameMath.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcShoreSnowSiteTest,
	"Mattekar.SurfaceResponse.ShoreSnowSite",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// #9285: a pier's pieces over deep water kept the water's zero snow gate while the ones by the bank turned white.
bool FAcShoreSnowSiteTest::RunTest(const FString&)
{
	constexpr uint32 Bank = 0x1010;
	constexpr uint32 Lake = 0x1110;
	constexpr uint32 PierTimber = 0x0100104C;
	constexpr uint32 Cattails = 0x020003D3;
	constexpr int32 VertexDim = 9;
	UAcWorldStreamer* Streamer = NewObject<UAcWorldStreamer>();
	Streamer->SetTerrainWorldForWaterTesting(VertexDim, 24.0f, {0.0f});
	TArray<uint8> Heights;
	Heights.Init(0, VertexDim * VertexDim);
	TArray<uint8> Types;
	Types.Init(0x12, VertexDim * VertexDim);
	Streamer->SetTerrainRecordForWaterTesting(Lake, Heights, Types);
	// Grass over the western 144 m of the bank's landblock, water from there on.
	for (int32 Index = 0; Index < 7 * VertexDim; ++Index) { Types[Index] = 0x01; }
	Streamer->SetTerrainRecordForWaterTesting(Bank, Heights, Types);

	UStaticMeshComponent* Piece = NewObject<UStaticMeshComponent>(Streamer);
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!TestNotNull(TEXT("a one metre cube"), Cube)) { return false; }
	Piece->SetStaticMesh(Cube);
	// AC metres from the bank landblock's corner; the cube reaches half a metre above HeightM.
	const auto Site = [&](double X, double HeightM, uint32 ModelId)
	{
		Piece->SetWorldLocation(FVector((0x10 * AcUtil::AcLandblockMeters + X) * AcUtil::AcToUe,
			-(0x10 * AcUtil::AcLandblockMeters + 50.0) * AcUtil::AcToUe, HeightM * AcUtil::AcToUe));
		return Streamer->FindShoreSnowSite(*Piece, ModelId);
	};
	const TOptional<FAcShoreSnowSite> Far = Site(250.0, 0.0, PierTimber);
	if (TestTrue(TEXT("a post in the next landblock's water finds the bank"), Far.IsSet()))
	{
		TestEqual(TEXT("in the bank's landblock"), Far->LandblockWord, Bank);
		TestEqual(TEXT("at its last grass vertex"), Far->AcLocalOrigin, FVector(144.0, 48.0, 0.0));
	}
	TestTrue(TEXT("and so does one near the shore"), Site(170.0, 0.0, PierTimber).IsSet());
	TestFalse(TEXT("a piece under the water keeps its gate"), Site(250.0, -0.6, PierTimber).IsSet());
	TestFalse(TEXT("so do reeds"), Site(250.0, 0.0, Cattails).IsSet());
	TestFalse(TEXT("a piece over land needs no other site"), Site(50.0, 0.0, PierTimber).IsSet());
	TestFalse(TEXT("open water has no land in reach"), Site(360.0, 0.0, PierTimber).IsSet());

	UAcSurfaceResponseDomain* Domain = NewObject<UAcSurfaceResponseDomain>();
	Domain->Streamer = Streamer;
	Domain->StaticSnowGateTerrainRevision = Streamer->GetTerrainSourceRevision();
	constexpr int32 GateTexels = AcSurfaceResponsePrivate::SnowHistoryTexelsPerBlock * AcSurfaceResponsePrivate::SnowHistoryTexelsPerBlock;
	TArray<uint8> Gate;
	Gate.Init(0, GateTexels);
	Domain->StaticSnowGateCache.Add(Lake, Gate);
	Gate.Init(255, GateTexels);
	Domain->StaticSnowGateCache.Add(Bank, Gate);
	FAcStaticSnowPlacementSample Placement;
	Placement.LandblockWord = Lake;
	TestEqual(TEXT("water takes no snow"), Domain->ResolveStaticSnowGate(Placement), 0.0f);
	Placement.ShoreSite = Far;
	TestEqual(TEXT("a post above it takes the bank's"), Domain->ResolveStaticSnowGate(Placement), 1.0f);
	return true;
}

#endif
