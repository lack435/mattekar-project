#include "AcSurfaceResponseInternal.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSurfaceResponseQualityPolicyTest,
	"Mattekar.Environment.SurfaceResponse.QualityPolicy",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSurfaceResponseQualityPolicyTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using AcSurfaceResponsePrivate::FQualityPolicy;

	const FQualityPolicy PlayerOff = FQualityPolicy::Resolve(false, true, 3);
	TestFalse(TEXT("player Surface Detail off disables response"), PlayerOff.bEnabled);
	TestEqual(TEXT("player off resolves tier zero"), PlayerOff.Tier, 0);

	const FQualityPolicy DiagnosticOff = FQualityPolicy::Resolve(true, false, 3);
	TestFalse(TEXT("diagnostic gate can force response off"), DiagnosticOff.bEnabled);
	TestEqual(TEXT("diagnostic off resolves shader tier zero"), DiagnosticOff.Tier, 0);

	const FQualityPolicy WeatherOff = FQualityPolicy::Resolve(true, true, 0);
	TestFalse(TEXT("Weather Effects off disables surface response"), WeatherOff.bEnabled);
	TestFalse(TEXT("Weather Off releases Ultra contact demand"),
		WeatherOff.ShouldHoldContactDemand(true));

	const FQualityPolicy Low = FQualityPolicy::Resolve(true, true, 1);
	TestTrue(TEXT("Low keeps basic surface response"), Low.bEnabled);
	TestFalse(TEXT("Low has no rain impacts"), Low.bRainImpacts);
	TestFalse(TEXT("Low has no ground buffer"), Low.bGroundBuffer);
	TestFalse(TEXT("Low has no tracks or displacement"), Low.bTracksAndDisplacement);
	TestEqual(TEXT("Low resolves shader tier one"), Low.Tier, 1);
	TestEqual(TEXT("Low uses the flat history gate without an active buffer"),
		AcSurfaceResponsePrivate::SelectSnowSettlementGate(false, 0.0f, 0.75f), 0.75f);

	const FQualityPolicy High = FQualityPolicy::Resolve(true, true, 2);
	TestTrue(TEXT("High enables rain impacts"), High.bRainImpacts);
	TestTrue(TEXT("High enables the standard ground buffer"), High.bGroundBuffer);
	TestFalse(TEXT("High excludes tracks and displacement"), High.bTracksAndDisplacement);
	TestEqual(TEXT("High resolves shader tier two"), High.Tier, 2);

	const FQualityPolicy Ultra = FQualityPolicy::Resolve(true, true, 3);
	TestTrue(TEXT("Ultra enables rain impacts"), Ultra.bRainImpacts);
	TestTrue(TEXT("Ultra enables the ground buffer"), Ultra.bGroundBuffer);
	TestTrue(TEXT("Ultra enables tracks and displacement"),
		Ultra.bTracksAndDisplacement);
	TestEqual(TEXT("Ultra resolves shader tier three"), Ultra.Tier, 3);
	TestTrue(TEXT("Ultra holds contact demand only with a valid frame context"),
		Ultra.ShouldHoldContactDemand(true));
	TestFalse(TEXT("out-of-world Ultra releases contact demand"),
		Ultra.ShouldHoldContactDemand(false));
	const auto FrameValid = [](bool bPresentationCoherent, bool bWorldCoherent,
		bool bWeatherValid, bool bCoverageValid)
	{
		return AcSurfaceResponsePrivate::IsShaderFrameContextValid(
			true, true, true, bPresentationCoherent, bWorldCoherent,
			true, true, bWeatherValid, bCoverageValid);
	};
	TestTrue(TEXT("coherent weather and coverage admit the selected shader tier"),
		FrameValid(true, true, true, true));
	TestFalse(TEXT("incoherent presentation forces the shader tier dry"),
		FrameValid(false, true, true, true));
	TestFalse(TEXT("incoherent world context forces the shader tier dry"),
		FrameValid(true, false, true, true));
	TestFalse(TEXT("invalid weather forces the shader tier dry"),
		FrameValid(true, true, false, true));
	TestFalse(TEXT("invalid coverage forces the shader tier dry"),
		FrameValid(true, true, true, false));
	TestEqual(TEXT("invalid frame selects Off"),
		AcSurfaceResponsePrivate::SelectShaderTier(Ultra, false), static_cast<uint8>(0));
	TestEqual(TEXT("recovered frame restores Ultra"),
		AcSurfaceResponsePrivate::SelectShaderTier(Ultra, true), static_cast<uint8>(3));
	TestEqual(TEXT("active accumulation buffer remains authoritative"),
		AcSurfaceResponsePrivate::SelectSnowSettlementGate(true, 0.25f, 0.75f), 0.25f);
	TestEqual(TEXT("settlement gate stays at authored one-metre density"),
		AcSurfaceResponsePrivate::SnowSettlementTexelsPerBlock, 192);
	TestEqual(TEXT("durable history upload stays at its native tile density"),
		AcSurfaceResponsePrivate::SnowHistoryTexelsPerBlock, 32);
	int32 OldBlockX = -1;
	int32 OldBlockY = -1;
	TestTrue(TEXT("adjacent window overlap reuses the matching old tile"),
		AcSurfaceResponsePrivate::ResolveSnowGateReuseBlock(
			42, 33, 41, 32, 3, OldBlockX, OldBlockY));
	TestEqual(TEXT("overlap maps the old X tile"), OldBlockX, 1);
	TestEqual(TEXT("overlap maps the old Y tile"), OldBlockY, 1);
	TestFalse(TEXT("incoming strip is not mistaken for overlap"),
		AcSurfaceResponsePrivate::ResolveSnowGateReuseBlock(
			42, 31, 41, 32, 3, OldBlockX, OldBlockY));
	TestTrue(TEXT("cache retains the complete adjacent lookahead window"),
		AcSurfaceResponsePrivate::IsSnowGateCacheResident(42, 33, 40, 35));
	TestFalse(TEXT("cache evicts beyond adjacent lookahead"),
		AcSurfaceResponsePrivate::IsSnowGateCacheResident(42, 33, 39, 35));
	TestEqual(TEXT("south-edge prewarm selects the incoming row"),
		AcSurfaceResponsePrivate::SnowPrewarmStripBlock(42, 33, 2, 1),
		FIntPoint(43, 31));
	const FIntPoint EastMapEdge = AcSurfaceResponsePrivate::SnowPrewarmStripBlock(
		254, 33, 1, -1);
	TestEqual(TEXT("east-edge prewarm maps the incoming column before rejection"),
		EastMapEdge, FIntPoint(256, 32));
	TestFalse(TEXT("map-edge prewarm rejects the out-of-range landblock"),
		AcSurfaceResponsePrivate::IsSnowLandblockCoordinateValid(
			EastMapEdge.X, EastMapEdge.Y));
	return true;
}

#endif
