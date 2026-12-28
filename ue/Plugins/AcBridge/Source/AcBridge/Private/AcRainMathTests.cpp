#include "Util/AcRainMath.h"
#include "Util/AcRainOcclusionMath.h"
#include "Util/AcRainGustMath.h"
#include "Util/AcWeatherMath.h"
#include "Util/AcSkyCharacter.h"
#include "AcEnvironmentPresentationTypes.h"
#include "AcWeatherDomain.h"
#include "HAL/IConsoleManager.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include <limits>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRainTrajectoryTest, "AcBridge.Weather.RainTrajectory",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRainTrajectoryTest::RunTest(const FString& Parameters)
{
	TestEqual(TEXT("Still wind falls vertically"), AcRainMath::DriftSpeed(0.0f), 0.0f);
	TestEqual(TEXT("Reverse heading reverses drift"), AcRainMath::DriftSpeed(-0.35f),
		-AcRainMath::DriftSpeed(0.35f));
	TestEqual(TEXT("Invalid wind has no lateral motion"),
		AcRainMath::DriftSpeed(std::numeric_limits<float>::quiet_NaN()), 0.0f);
	TestEqual(TEXT("Infinite wind has no lateral motion"),
		AcRainMath::DriftSpeed(std::numeric_limits<float>::infinity()), 0.0f);
	TestEqual(TEXT("Wind is bounded"), AcRainMath::DriftSpeed(2.0f), AcRainMath::MaxDriftSpeed);
	const float Flight = AcRainMath::FallSeconds(1400.0f, 200.0f);
	TestEqual(TEXT("Landing time follows vertical distance, not slanted path length"), Flight, 0.5f);
	TestEqual(TEXT("Storm landing is displaced downwind"), AcRainMath::DriftSpeed(1.0f) * Flight, 600.0f);
	TestEqual(TEXT("Rebased heights preserve flight time"),
		AcRainMath::FallSeconds(-8600.0f, -9800.0f), Flight);
	TestEqual(TEXT("No upward flight"), AcRainMath::FallSeconds(100.0f, 200.0f), 0.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRainOcclusionTest, "AcBridge.Weather.RainOcclusion",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRainOcclusionTest::RunTest(const FString& Parameters)
{
	const FVector Center(4000, -2000, 300);
	for (const FVector Velocity : {FVector(0, 0, -2400), FVector(1200, 0, -2400), FVector(-1200, 0, -2400)})
	{
		const auto View = AcRainOcclusionMath::MakeProjection(Center, Velocity, 20000);
		const FVector Roof = Center + FVector(0, 0, 600);
		const FVector Behind = Roof + Velocity * 0.25;
		const FVector RoofPixel = View.Project(Roof, 12000);
		const FVector BehindPixel = View.Project(Behind, 12000);
		TestTrue(TEXT("Downwind shadow shares the blocker pixel"),
			FVector2D(RoofPixel).Equals(FVector2D(BehindPixel), 0.00001));
		TestTrue(TEXT("Drop behind roof has greater view depth"), BehindPixel.Z > RoofPixel.Z + 5);
		const FVector BeforePixel = View.Project(Roof - Velocity * 0.25, 12000);
		TestTrue(TEXT("Exposed drop in front of roof survives"), BeforePixel.Z < RoofPixel.Z);
		const FVector Shift(100000, -200000, 50000);
		const auto Rebased = AcRainOcclusionMath::MakeProjection(Center - Shift, Velocity, 20000);
		TestTrue(TEXT("Rebase preserves depth and UV"), Rebased.Project(Behind - Shift, 12000).Equals(BehindPixel, 0.00001));
	}
	const auto Vertical = AcRainOcclusionMath::MakeProjection(Center, FVector::ZeroVector, 20000);
	TestTrue(TEXT("Invalid direction falls back to overhead"), Vertical.Forward.Equals(FVector(0, 0, -1)));
	TestTrue(TEXT("Vertical capture maps U to +X and V to +Y"),
		Vertical.Right.Equals(FVector::XAxisVector) && Vertical.Down.Equals(FVector::YAxisVector));
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRainGustTest, "AcBridge.Weather.RainGust",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRainGustTest::RunTest(const FString& Parameters)
{
	TestEqual(TEXT("Base gust travels 36 m in three seconds"),
		AcWindPhase(3600, 3), AcWindPhase(0, 0));
	const FVector Absolute(3255745, -3457516, 9000);
	const FVector Origin(3250000, -3450000, 0);
	const FVector2D Wind(0.819152, 0.573576);
	TestTrue(TEXT("Absolute gust survives rebase"),
		AcRainGustMath::Velocity(Wind, Absolute, 25).Equals(
			AcRainGustMath::Velocity(Wind, (Absolute - Origin) + Origin, 25), 0.001));
	TestTrue(TEXT("Zero wind remains vertical"), AcRainGustMath::Velocity(
		FVector2D::ZeroVector, Absolute, 25).Equals(FVector(0, 0, -2400)));
	// Regression: rotating absolute coordinates at Dereth-scale positions swept
	// dozens of gust cycles per degree, making vegetation shake during a turn.
	const FVector2D Previous = Wind.GetSafeNormal();
	for (const double Degrees : {36.0, 125.0, 215.0, 305.0})
	{
		const double Radians = FMath::DegreesToRadians(Degrees);
		const FVector2D Direction(FMath::Cos(Radians), FMath::Sin(Radians));
		const FVector2D Offset(
			AcWeatherMath::WindPhaseCorrection(Absolute.X, Absolute.Y,
				Previous.X, Previous.Y, Direction.X, Direction.Y),
			AcWeatherMath::WindPhaseCorrection(Absolute.X, Absolute.Y,
				-Previous.Y, Previous.X, -Direction.Y, Direction.X));
		TestTrue(TEXT("Turn preserves gust amplitude at its anchor"),
			FMath::IsNearlyEqual(AcRainGustMath::Velocity(Previous, Absolute, 25).Size2D(),
				AcRainGustMath::Velocity(Direction, Absolute, 25, Offset).Size2D(), 0.01));
		TestTrue(TEXT("Transported field survives an origin rebase"),
			AcRainGustMath::Velocity(Direction, Absolute, 25, Offset).Equals(
				AcRainGustMath::Velocity(Direction, (Absolute - Origin) + Origin, 25, Offset), 0.001));
	}
	TestEqual(TEXT("Moving the anchor in steady wind does not move the field"),
		AcWeatherMath::WindPhaseCorrection(Absolute.X + 50000, Absolute.Y - 70000,
			Previous.X, Previous.Y, Previous.X, Previous.Y), 0.0);
	float Minimum = 2.0f;
	float Maximum = 0.0f;
	for (int32 Index = 0; Index < 200; ++Index)
	{
		const float Time = Index * 0.05f;
		const float Scale = AcWindRainScale(1200, -500, Time, 1);
		Minimum = FMath::Min(Minimum, Scale);
		Maximum = FMath::Max(Maximum, Scale);
		const FVector Velocity = AcRainGustMath::Velocity(Wind, Absolute, Time);
		TestEqual(TEXT("Gust leaves terminal fall unchanged"), Velocity.Z, -2400.0);
	}
	TestTrue(TEXT("Gust varies but stays bounded"), Minimum >= 0.8f && Maximum <= 1.22f && Maximum - Minimum > 0.2f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSkyCharacterTest, "AcBridge.Weather.SkyCharacter",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSkyCharacterTest::RunTest(const FString& Parameters)
{
	// Bounded, varied, and slow: sample one in-game day at one-minute steps.
	float DriftMin = 1.0f, DriftMax = -1.0f, CharMin = 1.0f, CharMax = 0.0f, MaxStep = 0.0f;
	int32 MinutesClear = 0, MinutesOvercast = 0;
	float PrevDrift = AcSkyCharacter::Drift(0.0);
	for (int32 Minute = 0; Minute <= 24 * 60; ++Minute)
	{
		const double T = Minute * 60.0;
		const float D = AcSkyCharacter::Drift(T);
		const float C = AcSkyCharacter::Character(T);
		DriftMin = FMath::Min(DriftMin, D); DriftMax = FMath::Max(DriftMax, D);
		CharMin = FMath::Min(CharMin, C); CharMax = FMath::Max(CharMax, C);
		MaxStep = FMath::Max(MaxStep, FMath::Abs(D - PrevDrift));
		MinutesClear += D <= -0.99f ? 1 : 0;
		MinutesOvercast += D >= 0.99f ? 1 : 0;
		PrevDrift = D;
	}
	TestTrue(TEXT("Drift stays within [-1, 1]"), DriftMin >= -1.0f && DriftMax <= 1.0f);
	TestTrue(TEXT("Drift actually swings through the day"), DriftMax - DriftMin > 1.0f);
	TestTrue(TEXT("Drift never steps (per-minute change is small)"), MaxStep < 0.35f);
	// Saturation: a day holds real clear spells and real overcast spells, not just brushes past them.
	TestTrue(TEXT("At least an hour a day fully clear"), MinutesClear >= 60);
	TestTrue(TEXT("At least an hour a day fully overcast"), MinutesOvercast >= 60);
	TestTrue(TEXT("Character stays within [0, 1]"), CharMin >= 0.0f && CharMax <= 1.0f);
	TestTrue(TEXT("Character covers both cloud types"), CharMin < 0.25f && CharMax > 0.75f);
	// Determinism and the invalid-clock fallback.
	TestEqual(TEXT("Same game time, same drift"), AcSkyCharacter::Drift(12345.0), AcSkyCharacter::Drift(12345.0));
	TestEqual(TEXT("Invalid clock is neutral drift"), AcSkyCharacter::Drift(std::numeric_limits<double>::quiet_NaN()), 0.0f);
	TestEqual(TEXT("Invalid clock is the stock type"), AcSkyCharacter::Character(std::numeric_limits<double>::quiet_NaN()), 0.5f);
	TestEqual(TEXT("The domain's -1 'no clock' sentinel is neutral drift"), AcSkyCharacter::Drift(-1.0), 0.0f);
	TestEqual(TEXT("The domain's -1 'no clock' sentinel is the stock type"), AcSkyCharacter::Character(-1.0), 0.5f);
	// Amount 0 is exactly the stock look, whatever the clock says.
	const AcSkyCharacter::FSkyLook Stock = AcSkyCharacter::Resolve(777.0, 0.35f, 0.0f, 0.0f);
	TestEqual(TEXT("No drift at amplitude 0"), Stock.Coverage, 0.35f);
	TestEqual(TEXT("Stock density at type 0"), Stock.Density, AcSkyCharacter::StockDensity);
	TestEqual(TEXT("Stock erosion at type 0"), Stock.Erosion, AcSkyCharacter::StockErosion);
	TestEqual(TEXT("Stock layer bottom at type 0"), Stock.LayerBottomKm, AcSkyCharacter::StockLayerBottomKm);
	TestEqual(TEXT("Stock layer height at type 0"), Stock.LayerHeightKm, AcSkyCharacter::StockLayerHeightKm);
	// Full type stays inside the moon-sprite cloud-top budget and the amplitude scales the drift.
	for (int32 Hour = 0; Hour < 24; ++Hour)
	{
		const AcSkyCharacter::FSkyLook Look = AcSkyCharacter::Resolve(Hour * 3600.0, 0.7f, 0.5f, 1.0f);
		TestTrue(TEXT("Cloud top stays below 15 km"), Look.LayerBottomKm + Look.LayerHeightKm <= 15.0f);
		TestTrue(TEXT("Coverage stays within the clear floor and authored + amplitude"),
			Look.Coverage >= AcSkyCharacter::ClearCoverage - 1e-4f && Look.Coverage <= 0.7f + 0.5f + 1e-4f);
		TestTrue(TEXT("Density stays positive"), Look.Density > 0.0f);
	}
	// The test-only forces replace the clock signals; the clearing side reaches the clear sky
	// from every authored coverage (a dry Rainy group included), the clouding side adds the amplitude.
	const float ForceLow = 0.0f, ForceHigh = 1.0f, ForceDriftFull = 1.0f, ForceDriftClear = -1.0f;
	const AcSkyCharacter::FSkyLook Cumulus = AcSkyCharacter::Resolve(777.0, 0.7f, 0.5f, 1.0f, &ForceLow, &ForceDriftFull);
	const AcSkyCharacter::FSkyLook Sheet = AcSkyCharacter::Resolve(777.0, 0.7f, 0.5f, 1.0f, &ForceHigh, nullptr);
	TestTrue(TEXT("Forced cumulus is the low dense end"), Cumulus.LayerBottomKm < Sheet.LayerBottomKm && Cumulus.Density > Sheet.Density);
	TestEqual(TEXT("Full clouding drift adds the amplitude"), Cumulus.Coverage, 1.2f);
	for (const float Authored : { 0.2f, 0.35f, 0.7f, 0.9f })
	{
		const AcSkyCharacter::FSkyLook Clear = AcSkyCharacter::Resolve(777.0, Authored, 0.5f, 1.0f, nullptr, &ForceDriftClear);
		TestEqual(TEXT("Full clearing drift reaches the clear sky from any group"), Clear.Coverage, AcSkyCharacter::ClearCoverage);
	}
	const AcSkyCharacter::FSkyLook Half = AcSkyCharacter::Resolve(777.0, 0.9f, 0.25f, 1.0f, nullptr, &ForceDriftClear);
	TestEqual(TEXT("A smaller amplitude clears only part way"), Half.Coverage, 0.9f + (AcSkyCharacter::ClearCoverage - 0.9f) * 0.5f);
	// #7947: Winter makes temperate land snow climate, which resolves the snow family at zero
	// intensity under a clear sky. That must drift like the same sky with Winter off.
	using EFamily = EAcEnvironmentPrecipitationFamilyV1;
	TestTrue(TEXT("A clear sky drifts"), AcSkyCharacter::IsDriftAllowed(true, EFamily::None, 0.0f));
	TestTrue(TEXT("Snow land under a clear sky drifts like it"), AcSkyCharacter::IsDriftAllowed(true, EFamily::Snow, 0.0f));
	TestFalse(TEXT("Falling snow keeps the authored sky"), AcSkyCharacter::IsDriftAllowed(true, EFamily::Snow, 0.3f));
	TestFalse(TEXT("Rain keeps the authored sky"), AcSkyCharacter::IsDriftAllowed(true, EFamily::Rain, 0.5f));
	TestFalse(TEXT("Dust keeps the authored sky even when calm"), AcSkyCharacter::IsDriftAllowed(true, EFamily::Dust, 0.0f));
	TestFalse(TEXT("Ash keeps the authored sky even when calm"), AcSkyCharacter::IsDriftAllowed(true, EFamily::Ash, 0.0f));
	TestFalse(TEXT("A raining profile never drifts"), AcSkyCharacter::IsDriftAllowed(false, EFamily::Snow, 0.0f));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCloudPhaseProfileTest, "AcBridge.Weather.CloudPhaseProfiles",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCloudPhaseProfileTest::RunTest(const FString& Parameters)
{
	using namespace AcSkyCharacter;
	const float NeutralChar = 0.5f;
	const float LowChar = 0.0f;
	const float HighChar = 1.0f;
	const float ClearDrift = -1.0f;
	const float CloudDrift = 1.0f;

	// Sunny clear vs Cloudy dry stay visually distinct even at full clearing drift.
	FCloudPhaseInput SunnyIn;
	SunnyIn.AuthoredCoverage = 0.2f;
	SunnyIn.ForceCharacter = &HighChar;
	SunnyIn.ForceDrift = &ClearDrift;
	const FCloudVisualProfile SunnyClear = ResolveCloudProfile(SunnyIn);

	FCloudPhaseInput CloudyIn;
	CloudyIn.AuthoredCoverage = 0.7f;
	CloudyIn.bCloudyKind = true;
	CloudyIn.ForceCharacter = &NeutralChar;
	CloudyIn.ForceDrift = &ClearDrift;
	const FCloudVisualProfile CloudyCleared = ResolveCloudProfile(CloudyIn);

	TestEqual(TEXT("Sunny clears to an empty lower deck at full negative drift"), SunnyClear.Coverage, 0.0f);
	TestTrue(TEXT("Sunny carries high wispy cirrus when character favors upper veil"), SunnyClear.CirrusAmount > 0.5f);
	TestTrue(TEXT("Pure Cloudy retains a moody cloud floor instead of clearing empty"), CloudyCleared.Coverage >= 0.35f);
	TestTrue(TEXT("Cloudy undersides are cooler/darker than Sunny"),
		CloudyCleared.BaseAlbedo.R < SunnyClear.BaseAlbedo.R && CloudyCleared.UndersideAO < SunnyClear.UndersideAO);

	// Ordinary rain vs thunderstorm: rain is low broad stratus; storm is taller, denser, darker with anvil.
	FCloudPhaseInput RainIn;
	RainIn.AuthoredCoverage = 0.82f;
	RainIn.bDriftAllowed = false;
	RainIn.RainIntensity = 0.72f;
	const FCloudVisualProfile Rain = ResolveCloudProfile(RainIn);

	FCloudPhaseInput StormIn;
	StormIn.AuthoredCoverage = 1.0f;
	StormIn.bDriftAllowed = false;
	StormIn.bStormCapable = true;
	StormIn.RainIntensity = 1.0f;
	const FCloudVisualProfile Storm = ResolveCloudProfile(StormIn);

	TestTrue(TEXT("Rain is broken nimbostratus with distant sky breaks and no cirrus"),
		Rain.Coverage >= 0.52f && Rain.Coverage <= 0.72f && Rain.CirrusAmount == 0.0f);
	TestTrue(TEXT("Rain is more stratiform than Storm"), Rain.CloudType > Storm.CloudType);
	TestTrue(TEXT("Storm towers higher and denser with an anvil"),
		Storm.LayerHeightKm > Rain.LayerHeightKm && Storm.Density > Rain.Density && Storm.AnvilStrength > 0.55f);
	TestTrue(TEXT("Storm undersides are darker and more occluded than ordinary rain"),
		Storm.BaseAlbedo.R < Rain.BaseAlbedo.R && Storm.UndersideAO < Rain.UndersideAO);
	TestTrue(TEXT("Storm keeps dramatic thunderhead cover while leaving sculpted breaks"),
		Storm.Coverage >= 0.52f && Storm.Coverage <= 0.68f);

	// Blizzard vs Storm: both heavy, but blizzard is low bright diffuse snow squalls, not dark thunderhead.
	FCloudPhaseInput BlizzardIn;
	BlizzardIn.AuthoredCoverage = 1.0f;
	BlizzardIn.bDriftAllowed = false;
	BlizzardIn.SnowIntensity = 1.0f;
	BlizzardIn.BlizzardBlend = 1.0f;
	const FCloudVisualProfile Blizzard = ResolveCloudProfile(BlizzardIn);

	TestTrue(TEXT("Blizzard drops lower than rain while keeping horizon breaks"),
		Blizzard.Coverage >= 0.75f && Blizzard.Coverage < 0.90f && Blizzard.LayerBottomKm < Rain.LayerBottomKm);
	TestTrue(TEXT("Blizzard is bright diffuse multi-scattering vs dark storm"),
		Blizzard.BaseAlbedo.R > Storm.BaseAlbedo.R + 0.25f &&
		Blizzard.MultiScatterContribution > Storm.MultiScatterContribution + 0.10f);

	// The places behind character select keep their open sky in any weather (#9988).
	const FCloudVisualProfile SceneInStorm = ResolveCloudProfile(MakeSceneSky(StormIn));
	const FCloudVisualProfile SceneInBlizzard = ResolveCloudProfile(MakeSceneSky(BlizzardIn));
	TestEqual(TEXT("A storm leaves a scene's sky open"), SceneInStorm.Coverage, SceneCloudCover);
	TestEqual(TEXT("so does a blizzard"), SceneInBlizzard.Coverage, SceneCloudCover);
	TestEqual(TEXT("with the same clouds"), SceneInBlizzard.Density, SceneInStorm.Density);

	// Desert dust warms albedo; volcanic ash darkens and adds plume anvil.
	FCloudPhaseInput DustIn;
	DustIn.AuthoredCoverage = 0.35f;
	DustIn.bDriftAllowed = false;
	DustIn.DustActivity = 1.0f;
	const FCloudVisualProfile Dust = ResolveCloudProfile(DustIn);
	TestTrue(TEXT("Desert dust warms cloud undersides (R > B)"), Dust.BaseAlbedo.R > Dust.BaseAlbedo.B + 0.15f);

	FCloudPhaseInput AshIn;
	AshIn.AuthoredCoverage = 0.35f;
	AshIn.bDriftAllowed = false;
	AshIn.AshActivity = 1.0f;
	const FCloudVisualProfile Ash = ResolveCloudProfile(AshIn);
	TestTrue(TEXT("Volcanic ash darkens cloud tops and adds plume spread"),
		Ash.TopAlbedo.R < SunnyClear.TopAlbedo.R - 0.25f && Ash.AnvilStrength > 0.3f);

	// Moon-sprite altitude budget (< 15 km) holds across every phase and game clock hour.
	const FCloudVisualProfile Phases[] = { SunnyClear, CloudyCleared, Rain, Storm, Blizzard, Dust, Ash };
	for (const FCloudVisualProfile& P : Phases)
	{
		TestTrue(TEXT("Phase cloud top stays within 15 km moon budget"), P.LayerBottomKm + P.LayerHeightKm <= 15.0f);
		TestTrue(TEXT("Phase coverage stays in [0, 1]"), P.Coverage >= 0.0f && P.Coverage <= 1.0f);
		TestTrue(TEXT("Phase density stays positive"), P.Density > 0.0f);
	}
	for (int32 Hour = 0; Hour < 24; ++Hour)
	{
		FCloudPhaseInput ClockIn;
		ClockIn.GameSeconds = Hour * 3600.0;
		ClockIn.AuthoredCoverage = 0.35f;
		const FCloudVisualProfile P = ResolveCloudProfile(ClockIn);
		TestTrue(TEXT("Clock cloud top stays within 15 km"), P.LayerBottomKm + P.LayerHeightKm <= 15.0f);
	}
	// Character sweep shifts cumulus vs cirrus cleanly.
	FCloudPhaseInput SweepLow;
	SweepLow.AuthoredCoverage = 0.35f;
	SweepLow.ForceCharacter = &LowChar;
	SweepLow.ForceDrift = &CloudDrift;
	FCloudPhaseInput SweepHigh = SweepLow;
	SweepHigh.ForceCharacter = &HighChar;
	const FCloudVisualProfile Cumulus = ResolveCloudProfile(SweepLow);
	const FCloudVisualProfile CirrusHeavy = ResolveCloudProfile(SweepHigh);
	TestTrue(TEXT("Character sweep moves from low dense cumulus to higher wispy cirrus"),
		Cumulus.Density > CirrusHeavy.Density && Cumulus.LayerBottomKm < CirrusHeavy.LayerBottomKm &&
		CirrusHeavy.CirrusAmount > Cumulus.CirrusAmount + 0.4f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCloudFastPathTest, "AcBridge.Weather.CloudFastPath",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCloudFastPathTest::RunTest(const FString& Parameters)
{
	IConsoleVariable* FastPathCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.weather.CloudFastPath"));
	TestNotNull(TEXT("ac.weather.CloudFastPath CVar is registered"), FastPathCVar);
	if (!FastPathCVar)
	{
		return false;
	}
	const int32 Prior = FastPathCVar->GetInt();
	const EConsoleVariableFlags PriorFlags = FastPathCVar->GetFlags();

	FastPathCVar->Set(1, ECVF_SetByConsole);
	TestTrue(TEXT("Fast path enabled when CVar is 1"), UAcWeatherDomain::IsCloudFastPathEnabled());
	const float FastDistKm = UAcWeatherDomain::ResolveCloudTracingStartMaxDistanceKm(true);
	const float LegacyDistKm = UAcWeatherDomain::ResolveCloudTracingStartMaxDistanceKm(false);
	// Horizon cutoff in AcCloudField.ush is 165 km horizontal; bound up to 25 km vertical cloud top.
	TestTrue(TEXT("Fast TracingStartMaxDistance strictly bounds 165 km horizontal + 25 km top"),
		FastDistKm > FMath::Sqrt(165.0f * 165.0f + 25.0f * 25.0f) && FastDistKm < 170.0f);
	TestEqual(TEXT("Legacy TracingStartMaxDistance matches stock 350 km"), LegacyDistKm, 350.0f);

	FastPathCVar->Set(0, ECVF_SetByConsole);
	TestFalse(TEXT("Fast path disabled when CVar is 0"), UAcWeatherDomain::IsCloudFastPathEnabled());

	FastPathCVar->Set(Prior, static_cast<EConsoleVariableFlags>(PriorFlags & ECVF_SetByMask));
	return true;
}
#endif
