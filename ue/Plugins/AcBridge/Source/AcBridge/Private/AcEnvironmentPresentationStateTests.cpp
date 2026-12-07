#include "AcEnvironmentPresentationState.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

static FAcEnvironmentPresentationInputsV1 ValidInputs()
{
	FAcEnvironmentPresentationInputsV1 Inputs;
	Inputs.BridgeEpoch = 7;
	Inputs.WorldEpoch = 11;
	Inputs.TeleportSequence = 3;
	Inputs.SourceFrameSerial = 101;
	Inputs.WorldOrigin = FIntVector(1200, -800, 0);
	Inputs.PresentationGeneration = 5;
	Inputs.WeatherClockSeconds = 42.5;
	Inputs.Precipitation = EAcEnvironmentPrecipitationFamilyV1::Rain;
	Inputs.RainIntensity = 0.75f;
	Inputs.SnowfallRate = 0.25f;
	Inputs.Wetness = 0.6f;
	Inputs.SnowCoverDepth = 0.2f;
	Inputs.SurfaceWind = FVector2D(4.0f, -2.0f);
	Inputs.ShelterAmount = 0.3f;
	Inputs.ExteriorExposure = 0.7f;
	Inputs.WeatherEffectsQuality = EAcWeatherEffectsQualityV1::Ultra;
	Inputs.bFrameValid = true;
	Inputs.bWeatherValid = true;
	Inputs.bSurfaceDetailEnabled = true;
	Inputs.bCoverageValid = true;
	Inputs.bSnowBufferValid = true;
	Inputs.bSpatialServicesValid = true;
	return Inputs;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcEnvironmentSnapshotGenerationTest,
	"Mattekar.Environment.P2A.SnapshotGeneration",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcEnvironmentSnapshotGenerationTest::RunTest(const FString& Parameters)
{
	FAcEnvironmentPresentationPublisherV1 Publisher;
	Publisher.Initialize();
	const uint64 InitializedGeneration = Publisher.GetState().EnvironmentStateGeneration;
	TestFalse(TEXT("initialize publishes invalid-neutral"), Publisher.GetState().bValid);

	FAcEnvironmentPresentationInputsV1 Inputs = ValidInputs();
	Publisher.Publish(Inputs);
	const uint64 ActiveGeneration = Publisher.GetState().EnvironmentStateGeneration;
	TestTrue(TEXT("first active frame advances generation"),
		ActiveGeneration > InitializedGeneration);
	Inputs.SourceFrameSerial++;
	Inputs.WeatherClockSeconds += 0.5;
	Inputs.RainIntensity = 0.5f;
	Inputs.Wetness = 0.7f;
	Publisher.Publish(Inputs);
	TestEqual(TEXT("ordinary value evolution preserves generation"),
		Publisher.GetState().EnvironmentStateGeneration, ActiveGeneration);
	TestEqual(TEXT("ordinary frame republishes the new serial"),
		Publisher.GetState().SourceFrameSerial, Inputs.SourceFrameSerial);

	TestFalse(TEXT("the breeze is off until the owner reports an enclosed cell"), Publisher.GetState().bDungeonBreeze);
	Inputs.bDungeonBreeze = true;
	Publisher.Publish(Inputs);
	TestTrue(TEXT("an enclosed cell publishes its breeze"), Publisher.GetState().bDungeonBreeze);
	TestEqual(TEXT("entering a dungeon reconstructs no bindings"),
		Publisher.GetState().EnvironmentStateGeneration, ActiveGeneration);
	Inputs.bDungeonBreeze = false;
	Publisher.Publish(Inputs);

	Inputs.WorldOrigin.X += 1000;
	Publisher.Publish(Inputs);
	const uint64 RebaseGeneration = Publisher.GetState().EnvironmentStateGeneration;
	TestTrue(TEXT("origin rebase advances generation"), RebaseGeneration > ActiveGeneration);
	Inputs.PresentationGeneration++;
	Publisher.Publish(Inputs);
	TestTrue(TEXT("presentation reconstruction advances generation"),
		Publisher.GetState().EnvironmentStateGeneration > RebaseGeneration);

	const uint64 BeforeLoss = Publisher.GetState().EnvironmentStateGeneration;
	Publisher.Invalidate();
	const FAcEnvironmentPresentationState& Lost = Publisher.GetState();
	TestTrue(TEXT("bridge loss advances generation"),
		Lost.EnvironmentStateGeneration > BeforeLoss);
	TestFalse(TEXT("bridge loss publishes invalid-neutral"), Lost.bValid);
	TestEqual(TEXT("bridge loss clears source serial"), Lost.SourceFrameSerial, uint64{0});
	TestEqual(TEXT("bridge loss clears wind"), Lost.SurfaceWind, FVector2D::ZeroVector);
	const uint64 LostGeneration = Lost.EnvironmentStateGeneration;
	Publisher.Invalidate();
	TestEqual(TEXT("repeated unsettled invalidation does not churn generation"),
		Publisher.GetState().EnvironmentStateGeneration, LostGeneration);
	Publisher.Invalidate(true);
	const uint64 ForcedLossGeneration = Publisher.GetState().EnvironmentStateGeneration;
	TestTrue(TEXT("bridge-loss invalidation advances an already-neutral generation"),
		ForcedLossGeneration > LostGeneration);
	TestFalse(TEXT("forced bridge-loss invalidation remains neutral"),
		Publisher.GetState().bValid);
	Inputs.bFrameValid = false;
	Publisher.Publish(Inputs);
	TestEqual(TEXT("continued invalid state does not advance generation"),
		Publisher.GetState().EnvironmentStateGeneration, ForcedLossGeneration);
	TestEqual(TEXT("all invalid-neutral paths clear quality"),
		Publisher.GetState().Quality.SurfaceDetail, EAcSurfaceDetailV1::Off);
	Inputs = ValidInputs();
	Inputs.SourceFrameSerial = 303;
	Publisher.Publish(Inputs);
	TestTrue(TEXT("coherent recovery republishes a valid snapshot"),
		Publisher.GetState().bValid);
	TestTrue(TEXT("coherent recovery advances generation once"),
		Publisher.GetState().EnvironmentStateGeneration > ForcedLossGeneration);
	TestEqual(TEXT("coherent recovery publishes the recovered source serial"),
		Publisher.GetState().SourceFrameSerial, uint64{303});
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcEnvironmentSnapshotValidityTest,
	"Mattekar.Environment.P2A.FieldValidity",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcEnvironmentSnapshotValidityTest::RunTest(const FString& Parameters)
{
	FAcEnvironmentPresentationPublisherV1 Publisher;
	FAcEnvironmentPresentationInputsV1 Inputs = ValidInputs();
	Publisher.Publish(Inputs);
	const FAcEnvironmentPresentationState& Active = Publisher.GetState();
	TestTrue(TEXT("healthy frame is valid"), Active.bValid && Active.bWeatherValid);
	TestTrue(TEXT("surface fields are available"),
		Active.bWetnessValid && Active.bSnowCoverValid && Active.bSnowBufferValid);
	TestTrue(TEXT("healthy P2B frame publishes spatial services"), Active.bSpatialServicesValid);

	const uint64 ActiveGeneration = Active.EnvironmentStateGeneration;
	Inputs.bSpatialServicesValid = false;
	Publisher.Publish(Inputs);
	TestFalse(TEXT("spatial-service loss is explicit"),
		Publisher.GetState().bSpatialServicesValid);
	TestTrue(TEXT("spatial-service validity change advances generation"),
		Publisher.GetState().EnvironmentStateGeneration > ActiveGeneration);
	const uint64 LostSpatialGeneration =
		Publisher.GetState().EnvironmentStateGeneration;
	Inputs.bSpatialServicesValid = true;
	Publisher.Publish(Inputs);
	const uint64 RestoredSpatialGeneration =
		Publisher.GetState().EnvironmentStateGeneration;
	TestTrue(TEXT("spatial-service recovery advances generation again"),
		RestoredSpatialGeneration > LostSpatialGeneration);
	Inputs.bSurfaceDetailEnabled = false;
	Publisher.Publish(Inputs);
	const FAcEnvironmentPresentationState& Off = Publisher.GetState();
	TestTrue(TEXT("Surface Detail off keeps weather valid"), Off.bValid && Off.bWeatherValid);
	TestEqual(TEXT("Surface Detail off keeps precipitation"), Off.Precipitation,
		EAcEnvironmentPrecipitationFamilyV1::Rain);
	TestFalse(TEXT("Surface Detail off marks durable surface fields unavailable"),
		Off.bWetnessValid || Off.bSnowCoverValid || Off.bSnowBufferValid);
	TestFalse(TEXT("Surface Detail off makes spatial services unavailable"),
		Off.bSpatialServicesValid);
	TestEqual(TEXT("Surface Detail off publishes neutral wetness"), Off.Wetness, 0.0f);
	TestTrue(TEXT("Surface Detail transition advances generation"),
		Off.EnvironmentStateGeneration > RestoredSpatialGeneration);

	const uint64 OffGeneration = Off.EnvironmentStateGeneration;
	Inputs.bSurfaceDetailEnabled = true;
	Inputs.bCoverageValid = false;
	Publisher.Publish(Inputs);
	const FAcEnvironmentPresentationState& MissingCoverage = Publisher.GetState();
	TestTrue(TEXT("missing coverage preserves weather publication"),
		MissingCoverage.bValid && MissingCoverage.bWeatherValid);
	TestFalse(TEXT("missing coverage is explicit"), MissingCoverage.bCoverageValid);
	TestFalse(TEXT("coverage-dependent values are unavailable"),
		MissingCoverage.bWetnessValid || MissingCoverage.bSnowCoverValid);
	TestFalse(TEXT("missing coverage makes spatial services unavailable"),
		MissingCoverage.bSpatialServicesValid);
	TestTrue(TEXT("coverage validity change advances generation"),
		MissingCoverage.EnvironmentStateGeneration > OffGeneration);
	return true;
}
#endif
