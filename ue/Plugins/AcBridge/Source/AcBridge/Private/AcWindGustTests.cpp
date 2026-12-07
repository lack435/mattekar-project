#include "Util/AcWindGust.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include <limits>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWindGustAirTest, "AcBridge.Weather.WindGustAir",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWindGustAirTest::RunTest(const FString& Parameters)
{
	const FVector2D Spot(3255745.0, -3457516.0);
	AcWindGust::FState Calm;
	TestTrue(TEXT("Calm air is still"), AcWindGust::AirVelocity(Calm, Spot, 12.0f).IsZero());
	AcWindGust::FState Invalid;
	Invalid.Wind = FVector2D(std::numeric_limits<double>::quiet_NaN(), 0.0);
	TestTrue(TEXT("Invalid wind is still"), AcWindGust::AirVelocity(Invalid, Spot, 12.0f).IsZero());

	// A storm on the authored 35 degree heading, sampled at one spot as the fronts pass over three periods.
	AcWindGust::FState Storm;
	Storm.Wind = FVector2D(0.819152, 0.573576);
	const FVector Downwind(0.819152, 0.573576, 0.0);
	float Slowest = TNumericLimits<float>::Max();
	float Fastest = 0.0f;
	bool bAlwaysDownwind = true;
	for (int32 Step = 0; Step < 180; ++Step)
	{
		const FVector Air = AcWindGust::AirVelocity(Storm, Spot, 100.0f + Step * 0.05f);
		bAlwaysDownwind &= Air.Z == 0.0 && FVector::DotProduct(Air.GetSafeNormal(), Downwind) > 0.9999;
		Slowest = FMath::Min(Slowest, static_cast<float>(Air.Size()));
		Fastest = FMath::Max(Fastest, static_cast<float>(Air.Size()));
	}
	TestTrue(TEXT("Air moves along the heading, never up or upwind"), bAlwaysDownwind);
	TestTrue(TEXT("Between fronts the storm keeps its steady speed"),
		FMath::IsNearlyEqual(Slowest, AcWindGust::SteadyAirCmPerSecond, 25.0f));
	TestTrue(TEXT("A passing front gusts well above it"), Fastest > AcWindGust::SteadyAirCmPerSecond + 150.0f);
	TestTrue(TEXT("Gusts stay bounded"),
		Fastest < AcWindGust::SteadyAirCmPerSecond + 1.5f * AcWindGust::GustAirCmPerSecond);

	// A light breeze is the same field, scaled down: slower air, the same direction.
	AcWindGust::FState Breeze;
	Breeze.Wind = Storm.Wind * 0.35;
	const FVector Light = AcWindGust::AirVelocity(Breeze, Spot, 100.0f);
	TestTrue(TEXT("A breeze blows downwind"), FVector::DotProduct(Light.GetSafeNormal(), Downwind) > 0.9999);
	TestTrue(TEXT("A breeze is slower than a storm's steady air"), Light.Size() < AcWindGust::SteadyAirCmPerSecond);

	// The field is fixed to the ground and travels with the wind: a spot a front's spacing downwind sees the same
	// front three seconds later (below storm strength, which warps the fronts as they go).
	AcWindGust::FState Windy;
	Windy.Wind = Storm.Wind * 0.8;
	const FVector Now = AcWindGust::AirVelocity(Windy, Spot, 101.3f);
	const FVector Later = AcWindGust::AirVelocity(Windy, Spot + FVector2D(Downwind.X, Downwind.Y) * 3600.0, 104.3f);
	TestTrue(TEXT("A front travels 36 m in three seconds"), Now.Equals(Later, 1.0));
	return true;
}

#endif
