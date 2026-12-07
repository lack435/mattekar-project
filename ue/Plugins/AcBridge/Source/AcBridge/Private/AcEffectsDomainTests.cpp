#include "AcEffectsDomain.h"
#include "AcAssetLibrary.h"
#include "AcEnvironmentInteractionDomain.h"
#include "AcEnvironmentPresentationState.h"
#include "AcEnvironmentSpatialService.h"
#include "AcSurfaceWeatherManifestLoader.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "Util/AcParticleWind.h"
#include "UObject/StrongObjectPtr.h"

// ADR 0029 P3 read-only effects seam intake foundation. Mirrors
// Mattekar.Environment.P3A.WaterSeamIntake: the Effects domain consumes the shared
// environmental-presentation seam (env state + contact frame) with the same coherence gate, is
// counter-idempotent by generation, and fails closed on every reject rung -- without acquiring a
// contact-demand lease, creating a field, or mutating any effect.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcEffectsEnvironmentSeamIntakeTest,
	"Mattekar.Environment.P3B.EffectsSeamIntake",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcEffectsEnvironmentSeamIntakeTest::RunTest(const FString&)
{
	TStrongObjectPtr<UAcEffectsDomain> Domain(NewObject<UAcEffectsDomain>());
	FAcEnvironmentPresentationState Environment;
	Environment.BridgeEpoch = 4;
	Environment.WorldEpoch = 9;
	Environment.TeleportSequence = 2;
	Environment.SourceFrameSerial = 77;
	Environment.EnvironmentStateGeneration = 5;
	Environment.bValid = true;
	Environment.bWeatherValid = true;

	FAcEnvironmentContactFrame Contacts;
	Contacts.SourceEpoch.BridgeEpoch = Environment.BridgeEpoch;
	Contacts.SourceEpoch.WorldEpoch = Environment.WorldEpoch;
	Contacts.SourceEpoch.LastAcceptedTeleportSequence = Environment.TeleportSequence;
	Contacts.SourceFrameIndex = Environment.SourceFrameSerial;
	Contacts.ContactGeneration = 11;
	Contacts.bValid = true;
	FAcEnvironmentMoverContactV1 Mover;
	Mover.SourceObjectId = 0x50000001;
	Mover.Confidence = EAcEnvironmentContactConfidenceV1::BodySweep;
	Mover.bHasSweep = true;
	Contacts.Movers.Add(Mover);

	// Coherent same-frame intake.
	Domain->ConsumeEnvironmentSeamsForTesting(Environment, Contacts);
	FAcEffectsEnvironmentSeamStatsV1 Stats = Domain->GetEnvironmentSeamStatsForTesting();
	TestTrue(TEXT("same-frame environment and contacts are coherent"), Stats.bCoherent);
	TestEqual(TEXT("coherent observation records its contact frame"),
		Stats.SourceFrameIndex, uint64{77});
	TestEqual(TEXT("read-only intake observes bounded movers without requesting demand"),
		Stats.ObservedMoverCount, uint32{1});
	TestEqual(TEXT("first coherent observation increments once"),
		Stats.CoherentFrameCount, uint64{1});

	// The PUBLIC getter revalidates against the live owners (unlike the ForTesting hook, which
	// returns the raw stored stats). This bare domain has no owners wired, so the getter must fail
	// closed to Unavailable -- proving the revalidation actually runs rather than echoing the stored
	// coherent verdict.
	const FAcEffectsEnvironmentSeamStatsV1 PublicStats = Domain->GetEnvironmentSeamStats();
	TestEqual(TEXT("public getter without live owners revalidates to Unavailable"),
		PublicStats.State, EAcEffectsEnvironmentSeamStateV1::Unavailable);
	TestFalse(TEXT("public getter without live owners is not coherent"), PublicStats.bCoherent);

	// Re-reading one immutable publication is counter-idempotent.
	Domain->ConsumeEnvironmentSeamsForTesting(Environment, Contacts);
	Stats = Domain->GetEnvironmentSeamStatsForTesting();
	TestEqual(TEXT("re-reading one immutable publication does not churn counters"),
		Stats.CoherentFrameCount, uint64{1});

	// Source-frame mismatch fails closed.
	++Contacts.ContactGeneration;
	++Contacts.SourceFrameIndex;
	Domain->ConsumeEnvironmentSeamsForTesting(Environment, Contacts);
	Stats = Domain->GetEnvironmentSeamStatsForTesting();
	TestFalse(TEXT("source-frame mismatch fails the child seam closed"), Stats.bCoherent);
	TestEqual(TEXT("source-frame mismatch has an explicit state"),
		Stats.State, EAcEffectsEnvironmentSeamStateV1::SourceMismatch);
	TestEqual(TEXT("source-frame mismatch is counted once"),
		Stats.SourceMismatchFrameCount, uint64{1});
	TestEqual(TEXT("rejected input exposes no mover observations"),
		Stats.ObservedMoverCount, uint32{0});

	// Recovery without resetting diagnostic history.
	Environment.SourceFrameSerial = Contacts.SourceFrameIndex;
	++Contacts.ContactGeneration;
	Domain->ConsumeEnvironmentSeamsForTesting(Environment, Contacts);
	Stats = Domain->GetEnvironmentSeamStatsForTesting();
	TestTrue(TEXT("next same-frame publication recovers without resetting diagnostics"),
		Stats.bCoherent);
	TestEqual(TEXT("coherent recovery advances only the accepted counter"),
		Stats.CoherentFrameCount, uint64{2});
	TestEqual(TEXT("coherent recovery retains mismatch history"),
		Stats.SourceMismatchFrameCount, uint64{1});

	// Invalid environment wins before contact interpretation (both invalid at once).
	Environment.bValid = false;
	Contacts.bValid = false;
	++Environment.EnvironmentStateGeneration;
	++Contacts.ContactGeneration;
	Domain->ConsumeEnvironmentSeamsForTesting(Environment, Contacts);
	Stats = Domain->GetEnvironmentSeamStatsForTesting();
	TestEqual(TEXT("invalid environment wins before child contact interpretation"),
		Stats.State, EAcEffectsEnvironmentSeamStateV1::InvalidEnvironment);
	TestEqual(TEXT("invalid environment is counted"),
		Stats.InvalidEnvironmentFrameCount, uint64{1});

	// Invalid contacts, with the environment valid, reaches the contacts rung.
	Environment.bValid = true;
	++Environment.EnvironmentStateGeneration;
	++Contacts.ContactGeneration;
	Domain->ConsumeEnvironmentSeamsForTesting(Environment, Contacts);
	Stats = Domain->GetEnvironmentSeamStatsForTesting();
	TestEqual(TEXT("invalid contacts fail closed with an explicit state"),
		Stats.State, EAcEffectsEnvironmentSeamStateV1::InvalidContacts);
	TestEqual(TEXT("invalid contacts are counted"),
		Stats.InvalidContactFrameCount, uint64{1});

	// Discontinuity rung (env + contacts valid, discontinuity flagged).
	Contacts.bValid = true;
	Contacts.bDiscontinuity = true;
	++Contacts.ContactGeneration;
	Domain->ConsumeEnvironmentSeamsForTesting(Environment, Contacts);
	Stats = Domain->GetEnvironmentSeamStatsForTesting();
	TestEqual(TEXT("discontinuity fails closed with an explicit state"),
		Stats.State, EAcEffectsEnvironmentSeamStateV1::Discontinuity);
	TestEqual(TEXT("discontinuity is counted"),
		Stats.DiscontinuityFrameCount, uint64{1});

	// Incomplete rung (discontinuity cleared, incomplete flagged).
	Contacts.bDiscontinuity = false;
	Contacts.bIncomplete = true;
	++Contacts.ContactGeneration;
	Domain->ConsumeEnvironmentSeamsForTesting(Environment, Contacts);
	Stats = Domain->GetEnvironmentSeamStatsForTesting();
	TestEqual(TEXT("incomplete fails closed with an explicit state"),
		Stats.State, EAcEffectsEnvironmentSeamStateV1::Incomplete);
	TestEqual(TEXT("incomplete is counted"),
		Stats.IncompleteFrameCount, uint64{1});

	// Lifecycle reset (bridge loss / world reset path) returns to Unavailable.
	Domain->InvalidateEnvironmentSeamsForTesting();
	Stats = Domain->GetEnvironmentSeamStatsForTesting();
	TestEqual(TEXT("invalidation returns the seam to Unavailable"),
		Stats.State, EAcEffectsEnvironmentSeamStateV1::Unavailable);
	TestFalse(TEXT("invalidated seam is not coherent"), Stats.bCoherent);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcEffectsEnvironmentalContactParticlesTest,
	"Mattekar.Environment.P3C.ContactParticlePolicy",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcEffectsEnvironmentalContactParticlesTest::RunTest(const FString&)
{
	FAcEnvironmentPresentationState Environment;
	Environment.BridgeEpoch = 4;
	Environment.WorldEpoch = 9;
	Environment.TeleportSequence = 2;
	Environment.SourceFrameSerial = 77;
	Environment.EnvironmentStateGeneration = 5;
	Environment.bValid = true;
	Environment.bWeatherValid = true;
	Environment.bSpatialServicesValid = true;
	Environment.bWetnessValid = true;
	Environment.Quality.SurfaceDetail = EAcSurfaceDetailV1::On;
	Environment.Quality.WeatherEffects = EAcWeatherEffectsQualityV1::High;

	using EClass = EAcEnvironmentalContactParticleClassV1;
	using EFooting = EAcTerrainFootingV1;
	FAcEnvironmentSpatialSampleV1 Spatial;
	Spatial.EnvironmentStateGeneration = Environment.EnvironmentStateGeneration;
	Spatial.SkyExposure = 1.0f;
	Spatial.TerrainHeightAbsoluteCm = 1000.0f;
	Spatial.bTerrainHeightValid = true;
	Spatial.bValid = true;
	constexpr float OnGround = 1008.0f;
	auto ClassifyAt = [&](EFooting Footing, float ContactZ)
	{
		return UAcEffectsDomain::ClassifyEnvironmentalContactForTesting(
			Environment, Spatial, Footing, ContactZ).Class;
	};
	auto Classify = [&](EFooting Footing) { return ClassifyAt(Footing, OnGround); };

	TestEqual(TEXT("dry grass flicks turf"), Classify(EFooting::Grass), EClass::Grass);
	TestEqual(TEXT("dry forest floor kicks leaves"), Classify(EFooting::Forest), EClass::Leaves);
	TestEqual(TEXT("dry sand kicks dust"), Classify(EFooting::YellowSand), EClass::Dust);
	TestEqual(TEXT("dry rock throws nothing"), Classify(EFooting::Rock), EClass::None);
	TestEqual(TEXT("marsh is always mud"), Classify(EFooting::Marsh), EClass::Mud);
	TestEqual(TEXT("water terrain wades"), Classify(EFooting::Water), EClass::Water);
	TestEqual(TEXT("volcanic ground kicks ash"), Classify(EFooting::Volcanic), EClass::Ash);
	const FLinearColor YellowSand = UAcEffectsDomain::ClassifyEnvironmentalContactForTesting(
		Environment, Spatial, EFooting::YellowSand, OnGround).Tint;
	const FLinearColor GreySand = UAcEffectsDomain::ClassifyEnvironmentalContactForTesting(
		Environment, Spatial, EFooting::GreySand, OnGround).Tint;
	TestFalse(TEXT("dust takes the ground's color"), YellowSand.Equals(GreySand));

	Spatial.RoadWeight = 0.7f;
	TestEqual(TEXT("a dry road kicks dust over grass"), Classify(EFooting::Grass), EClass::Dust);
	Spatial.RoadWeight = 0.0f;

	Spatial.TerrainSnowDepthM = 0.05f;
	TestEqual(TEXT("deposited snow puffs over any ground"), Classify(EFooting::Grass), EClass::Snow);
	Spatial.TerrainSnowDepthM = 0.0f;

	Environment.Wetness = 0.8f;
	TestEqual(TEXT("rain on rock splashes"), Classify(EFooting::Rock), EClass::Wet);
	TestEqual(TEXT("rain on dirt makes mud"), Classify(EFooting::Dirt), EClass::Mud);
	TestEqual(TEXT("wet sand drains and throws nothing"), Classify(EFooting::YellowSand), EClass::None);
	TestEqual(TEXT("soaked grass sprays"), Classify(EFooting::Grass), EClass::Wet);
	TestEqual(TEXT("a wet structure above the terrain splashes"),
		ClassifyAt(EFooting::Dirt, OnGround + 120.0f), EClass::Wet);

	// The indoor defect: raining outside must not splash on a floor.
	Environment.bIndoors = true;
	TestEqual(TEXT("indoors nothing splashes even in the rain"), Classify(EFooting::Rock), EClass::None);
	Environment.bIndoors = false;
	Spatial.SkyExposure = 0.2f;
	TestEqual(TEXT("under a roof nothing splashes"), Classify(EFooting::Rock), EClass::None);
	Spatial.SkyExposure = 1.0f;
	TestEqual(TEXT("a cellar below the heightfield is not terrain"),
		ClassifyAt(EFooting::Rock, OnGround - 300.0f), EClass::None);
	Environment.Wetness = 0.0f;
	TestEqual(TEXT("a dry structure above the terrain throws nothing"),
		ClassifyAt(EFooting::Dirt, OnGround + 120.0f), EClass::None);

	Spatial.EnvironmentStateGeneration = Environment.EnvironmentStateGeneration + 1;
	TestEqual(TEXT("stale spatial semantics fail inert"), Classify(EFooting::Forest), EClass::None);

	TestEqual(TEXT("forest floor name"), AcAssetLibraryPrivate::ClassifyTerrainFooting(
		TEXT("forestfloor")), EFooting::Forest);
	TestEqual(TEXT("rock-strewn sand is rock"), AcAssetLibraryPrivate::ClassifyTerrainFooting(
		TEXT("sand-rockStrewn")), EFooting::Rock);
	TestEqual(TEXT("mud-rich dirt is mud"), AcAssetLibraryPrivate::ClassifyTerrainFooting(
		TEXT("MudRichDirt")), EFooting::Mud);
	TestEqual(TEXT("faux running water is water"), AcAssetLibraryPrivate::ClassifyTerrainFooting(
		TEXT("FauxWaterRunning")), EFooting::Water);
	TestEqual(TEXT("blue ice is ice"), AcAssetLibraryPrivate::ClassifyTerrainFooting(
		TEXT("BlueIce")), EFooting::Ice);

	TestEqual(TEXT("Low bounds one-frame emission work"),
		UAcEffectsDomain::MaxEnvironmentalContactEmissionsForTesting(
			EAcWeatherEffectsQualityV1::Low, false), 2);
	TestEqual(TEXT("High expands the bounded batch"),
		UAcEffectsDomain::MaxEnvironmentalContactEmissionsForTesting(
			EAcWeatherEffectsQualityV1::High, false), 8);
	TestEqual(TEXT("Ultra remains bounded"),
		UAcEffectsDomain::MaxEnvironmentalContactEmissionsForTesting(
			EAcWeatherEffectsQualityV1::Ultra, false), 16);
	TestEqual(TEXT("Reduced Environmental Motion keeps one primary emission"),
		UAcEffectsDomain::MaxEnvironmentalContactEmissionsForTesting(
			EAcWeatherEffectsQualityV1::Ultra, true), 1);
	const FEnvironmentContactDemandV1 HighDemand =
		UAcEffectsDomain::MakeEnvironmentalContactDemandForTesting(
			EAcWeatherEffectsQualityV1::High, false);
	TestTrue(TEXT("active contact particles request precise player contacts"),
		HighDemand.bPrecisePlayerFeetKnees && HighDemand.bPlayerBodySweep);
	TestTrue(TEXT("High admits a bounded creature demand"),
		HighDemand.bCreatureBodySweeps && HighDemand.CreatureCount == 12u);
	const FEnvironmentContactDemandV1 ReducedDemand =
		UAcEffectsDomain::MakeEnvironmentalContactDemandForTesting(
			EAcWeatherEffectsQualityV1::Ultra, true);
	TestFalse(TEXT("Reduced Motion disables creature demand"),
		ReducedDemand.bCreatureBodySweeps);
	TestEqual(TEXT("Reduced Motion requests no creature slots"),
		ReducedDemand.CreatureCount, 0u);

	FAcEnvironmentFootContactV1 Foot;
	Foot.SourceObjectId = 0x50000001;
	Foot.ObjectEpoch = 3;
	Foot.SweepStartAbsoluteCm = FVector::ZeroVector;
	Foot.FootAbsoluteCm = FVector(12.0, 0.0, 0.0);
	Foot.bHasSweep = true;
	Foot.Confidence = EAcEnvironmentContactConfidenceV1::LegacySourceBone;
	float SweepCm = 0.0f;
	TestTrue(TEXT("a bounded source-foot sweep is accepted"),
		UAcEffectsDomain::IsAcceptedEnvironmentalFootContactForTesting(Foot, SweepCm));
	TestEqual(TEXT("the accepted foot sweep retains its distance"), SweepCm, 12.0f);
	Foot.Confidence = EAcEnvironmentContactConfidenceV1::Invalid;
	TestFalse(TEXT("an invalid foot confidence is rejected"),
		UAcEffectsDomain::IsAcceptedEnvironmentalFootContactForTesting(Foot, SweepCm));
	Foot.Confidence = EAcEnvironmentContactConfidenceV1::LegacyNominalFoot;
	Foot.FootAbsoluteCm = Foot.SweepStartAbsoluteCm;
	TestTrue(TEXT("tiny per-frame motion reaches the frame-rate-neutral cadence accumulator"),
		UAcEffectsDomain::IsAcceptedEnvironmentalFootContactForTesting(Foot, SweepCm));

	FAcEnvironmentMoverContactV1 Body;
	Body.StartAbsoluteCm = FVector::ZeroVector;
	Body.EndAbsoluteCm = FVector(80.0, 0.0, 0.0);
	Body.bHasSweep = true;
	Body.bSourceMoving = true;
	Body.Confidence = EAcEnvironmentContactConfidenceV1::BodySweep;
	TestTrue(TEXT("a bounded moving body sweep is accepted"),
		UAcEffectsDomain::IsAcceptedEnvironmentalMoverContactForTesting(Body, SweepCm));
	Body.EndAbsoluteCm = FVector(700.0, 0.0, 0.0);
	TestFalse(TEXT("a discontinuous body sweep is rejected"),
		UAcEffectsDomain::IsAcceptedEnvironmentalMoverContactForTesting(Body, SweepCm));

	TestFalse(TEXT("player contact distance alone cannot create a frame-rate burst"),
		UAcEffectsDomain::MeetsEnvironmentalContactCadenceForTesting(60.0f, 0.1f, false));
	TestFalse(TEXT("player contact time alone cannot emit without travel"),
		UAcEffectsDomain::MeetsEnvironmentalContactCadenceForTesting(20.0f, 1.0f, false));
	TestTrue(TEXT("player contact emits after bounded travel and time"),
		UAcEffectsDomain::MeetsEnvironmentalContactCadenceForTesting(110.0f, 0.32f, false));
	TestFalse(TEXT("creature cadence is intentionally slower than player cadence"),
		UAcEffectsDomain::MeetsEnvironmentalContactCadenceForTesting(200.0f, 0.7f, true));
	TestTrue(TEXT("creature contact emits at its bounded cadence"),
		UAcEffectsDomain::MeetsEnvironmentalContactCadenceForTesting(240.0f, 0.8f, true));

	// A run cycle sampled at 60 Hz: the foot swings up ~22 cm and lands every 0.6 s; the
	// first frame is mid-stance, so five strides land four times.
	FAcFootPlantDetectorV1 Detector;
	int32 Plants = 0;
	for (int32 Frame = 0; Frame < 180; ++Frame)
	{
		const double T = Frame / 60.0;
		const double Phase = FMath::Fmod(T, 0.6) / 0.6;
		const float Height = Phase < 0.45 ? 0.0f
			: static_cast<float>(22.0 * FMath::Sin((Phase - 0.45) / 0.55 * PI));
		Plants += Detector.Advance(10.0f + Height, T) ? 1 : 0;
	}
	TestEqual(TEXT("one plant per landing across five strides"), Plants, 4);
	FAcFootPlantDetectorV1 Gliding;
	int32 GlidePlants = 0;
	for (int32 Frame = 0; Frame < 120; ++Frame)
	{
		GlidePlants += Gliding.Advance(10.0f, Frame / 60.0) ? 1 : 0;
	}
	TestEqual(TEXT("a foot that never lifts never plants"), GlidePlants, 0);
	FAcFootPlantDetectorV1 Stalled;
	int32 StalledPlants = 0;
	for (int32 Frame = 0; Frame < 60; ++Frame)
	{
		const double T = Frame / 60.0;
		const double Phase = FMath::Fmod(T, 0.6) / 0.6;
		const float Height = Phase < 0.45 ? 0.0f
			: static_cast<float>(22.0 * FMath::Sin((Phase - 0.45) / 0.55 * PI));
		StalledPlants += Stalled.Advance(10.0f + Height, T, false) ? 1 : 0;
	}
	TestEqual(TEXT("a descent that ends while this is not the lower foot is not a landing"),
		StalledPlants, 0);
	const FVector StanceFoot(0.0, 0.0, 0.0);
	const FVector FlatRun(500.0, 0.0, 0.0);
	TestFalse(TEXT("a foot stalled 25 cm up on flat ground is not landing"),
		FAcFootPlantDetectorV1::IsLandingFoot(FVector(60.0, 0.0, 25.0), &StanceFoot, FlatRun, true));
	TestTrue(TEXT("a flat landing level with the stance foot lands"),
		FAcFootPlantDetectorV1::IsLandingFoot(FVector(60.0, 0.0, 2.0), &StanceFoot, FlatRun, true));
	// 30 degrees uphill: 60 cm ahead of the stance foot the ground is ~35 cm higher.
	const FVector UphillRun(433.0, 0.0, 250.0);
	TestTrue(TEXT("an uphill landing above the stance foot lands"),
		FAcFootPlantDetectorV1::IsLandingFoot(FVector(60.0, 0.0, 34.0), &StanceFoot, UphillRun, true));
	// A jump or fall carries vertical speed that is not a grade (review f5).
	TestFalse(TEXT("an airborne stalled foot does not borrow a slope allowance"),
		FAcFootPlantDetectorV1::IsLandingFoot(FVector(60.0, 0.0, 25.0), &StanceFoot,
			FVector(500.0, 0.0, 200.0), false));
	TestTrue(TEXT("steady vertical speed on a grade follows the ground"),
		FAcFootPlantDetectorV1::IsGroundFollowing(250.0f, 252.0f, 1.0f / 60.0f));
	TestFalse(TEXT("a ballistic arc does not follow the ground"),
		FAcFootPlantDetectorV1::IsGroundFollowing(200.0f, 200.0f - 980.0f / 60.0f, 1.0f / 60.0f));
	TestTrue(TEXT("a lone foot has nothing to be compared against"),
		FAcFootPlantDetectorV1::IsLandingFoot(FVector(0.0, 0.0, 40.0), nullptr, FlatRun, true));

	// Ripples tilt to the heightfield only where the contact is on it.
	{
		FAcEnvironmentPresentationState Outdoors;
		FAcEnvironmentSpatialSampleV1 Slope;
		Slope.bTerrainHeightValid = true;
		Slope.TerrainHeightAbsoluteCm = 100.0f;
		Slope.SkyExposure = 1.0f;
		Slope.TerrainNormal = FVector3f(0.5f, 0.0f, 0.866f);
		const FVector OnSlope(0.0, 0.0, 102.0);
		TestTrue(TEXT("a contact on sloped open ground takes the terrain normal"),
			UAcEffectsDomain::ResolveEnvironmentalContactGroundNormalForTesting(Outdoors, Slope, OnSlope)
				.Equals(FVector(Slope.TerrainNormal), 1.0e-4));
		TestTrue(TEXT("a contact on a structure above the slope stays level"),
			UAcEffectsDomain::ResolveEnvironmentalContactGroundNormalForTesting(
				Outdoors, Slope, FVector(0.0, 0.0, 200.0)).Equals(FVector::UpVector));
		FAcEnvironmentPresentationState Inside;
		Inside.bIndoors = true;
		TestTrue(TEXT("an indoor contact stays level"),
			UAcEffectsDomain::ResolveEnvironmentalContactGroundNormalForTesting(Inside, Slope, OnSlope)
				.Equals(FVector::UpVector));
	}

	TStrongObjectPtr<UAcEffectsDomain> Domain(NewObject<UAcEffectsDomain>());
	FAcEnvironmentContactFrame Contacts;
	Contacts.SourceEpoch.BridgeEpoch = Environment.BridgeEpoch;
	Contacts.SourceEpoch.WorldEpoch = Environment.WorldEpoch;
	Contacts.SourceEpoch.LastAcceptedTeleportSequence = Environment.TeleportSequence;
	Contacts.SourceFrameIndex = Environment.SourceFrameSerial;
	Contacts.ContactGeneration = 11;
	TestTrue(TEXT("a new coherent publication is consumable once"),
		Domain->BeginEnvironmentalContactGenerationForTesting(Contacts));
	TestFalse(TEXT("the same contact generation cannot replay on another Effects tick"),
		Domain->BeginEnvironmentalContactGenerationForTesting(Contacts));
	TestEqual(TEXT("duplicate generations are observable"),
		Domain->GetEnvironmentalContactParticleStats().DuplicateGenerationCount, uint64{1});
	++Contacts.ContactGeneration;
	++Contacts.SourceFrameIndex;
	TestTrue(TEXT("the next contact generation is admitted"),
		Domain->BeginEnvironmentalContactGenerationForTesting(Contacts));

	// Issue #1581 wading: depth is the sampled water surface above the (client-sunken) feet.
	float DepthCm = -1.0f;
	TestFalse(TEXT("without a water surface there is no wading depth"),
		UAcEffectsDomain::ResolveWadingDepthCmForTesting(Spatial, OnGround, DepthCm));
	Spatial.bWaterSurfaceValid = true;
	Spatial.WaterSurfaceAbsoluteCm = OnGround + 60.0f;
	TestTrue(TEXT("a water surface above the feet is a wading depth"),
		UAcEffectsDomain::ResolveWadingDepthCmForTesting(Spatial, OnGround, DepthCm));
	TestEqual(TEXT("the depth is the surface minus the foot"), DepthCm, 60.0f);
	TestTrue(TEXT("a footfall under the waterline gives way to the wake"),
		UAcEffectsDomain::WadingOwnsFootfallForTesting(EClass::Water, 60.0f));
	TestFalse(TEXT("a shallow wade keeps its footfall splash"),
		UAcEffectsDomain::WadingOwnsFootfallForTesting(EClass::Water, 20.0f));
	TestFalse(TEXT("a rain splash on a jetty is not a wade"),
		UAcEffectsDomain::WadingOwnsFootfallForTesting(EClass::Wet, 60.0f));
	// A footfall below the surface splashes at the waterline; one on a jetty above it stays put;
	// indoors the terrain water is outside and must not lift a floor contact.
	const FVector Submerged(0.0, 0.0, OnGround);
	TestTrue(TEXT("a submerged footfall splashes at the water surface"),
		FMath::IsNearlyEqual(Domain->ResolveEnvironmentalContactSpawnPointForTesting(
			Environment, Spatial, Submerged).Z, OnGround + 60.0 + 1.0, 0.01));
	TestTrue(TEXT("a footfall on a structure above the water stays on the structure"),
		FMath::IsNearlyEqual(Domain->ResolveEnvironmentalContactSpawnPointForTesting(
			Environment, Spatial, FVector(0.0, 0.0, OnGround + 120.0)).Z, OnGround + 121.0, 0.01));
	Environment.bIndoors = true;
	TestTrue(TEXT("indoors the outside water does not lift a floor contact"),
		FMath::IsNearlyEqual(Domain->ResolveEnvironmentalContactSpawnPointForTesting(
			Environment, Spatial, Submerged).Z, OnGround + 1.0, 0.01));
	Environment.bIndoors = false;
	Spatial.bWaterSurfaceValid = false;
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcEffectsEnvironmentalParticleWindTest,
	"Mattekar.Environment.P3D.EnvironmentalParticleWind",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcEffectsEnvironmentalParticleWindTest::RunTest(const FString&)
{
	FAcEnvironmentPresentationState Environment;
	Environment.bValid = true;
	Environment.bWeatherValid = true;
	Environment.Quality.WeatherEffects = EAcWeatherEffectsQualityV1::Ultra;
	Environment.ExteriorExposure = 1.0f;
	Environment.SurfaceWind = FVector2D(0.3f, -0.4f);

	const FVector Exposed =
		UAcEffectsDomain::ResolveEnvironmentalParticleWindVelocityForTesting(
			Environment, false);
	TestTrue(TEXT("exposed wind produces bounded horizontal drift"),
		!Exposed.IsNearlyZero() && FMath::IsNearlyZero(Exposed.Z));
	TestTrue(TEXT("drift preserves the shared wind direction"),
		FVector2D(Exposed.X, Exposed.Y).GetSafeNormal().Equals(
			Environment.SurfaceWind.GetSafeNormal(), KINDA_SMALL_NUMBER));

	Environment.Quality.WeatherEffects = EAcWeatherEffectsQualityV1::High;
	const FVector High =
		UAcEffectsDomain::ResolveEnvironmentalParticleWindVelocityForTesting(
			Environment, false);
	TestTrue(TEXT("High quality scales environmental drift"),
		FMath::IsNearlyEqual(High.Size(), Exposed.Size() * 0.75f, 0.01f));
	Environment.Quality.WeatherEffects = EAcWeatherEffectsQualityV1::Low;
	const FVector Low =
		UAcEffectsDomain::ResolveEnvironmentalParticleWindVelocityForTesting(
			Environment, false);
	TestTrue(TEXT("Low quality scales environmental drift"),
		FMath::IsNearlyEqual(Low.Size(), Exposed.Size() * 0.45f, 0.01f));
	Environment.Quality.WeatherEffects = EAcWeatherEffectsQualityV1::Off;
	TestTrue(TEXT("weather-effects Off is neutral"),
		UAcEffectsDomain::ResolveEnvironmentalParticleWindVelocityForTesting(
			Environment, false).IsNearlyZero());
	Environment.Quality.WeatherEffects = EAcWeatherEffectsQualityV1::Ultra;

	Environment.SurfaceWind = FVector2D::ZeroVector;
	TestTrue(TEXT("calm weather is neutral"),
		UAcEffectsDomain::ResolveEnvironmentalParticleWindVelocityForTesting(
			Environment, false).IsNearlyZero());

	Environment.SurfaceWind = FVector2D(0.3f, -0.4f);
	Environment.ShelterAmount = 1.0f;
	Environment.ExteriorExposure = 0.0f;
	TestTrue(TEXT("fully sheltered particles receive no wind drift"),
		UAcEffectsDomain::ResolveEnvironmentalParticleWindVelocityForTesting(
			Environment, false).IsNearlyZero());

	Environment.ShelterAmount = 0.0f;
	Environment.ExteriorExposure = 1.0f;
	Environment.bIndoors = true;
	TestTrue(TEXT("indoors is neutral"),
		UAcEffectsDomain::ResolveEnvironmentalParticleWindVelocityForTesting(
			Environment, false).IsNearlyZero());
	Environment.bIndoors = false;
	const FVector Reduced =
		UAcEffectsDomain::ResolveEnvironmentalParticleWindVelocityForTesting(
			Environment, true);
	TestTrue(TEXT("Reduced Environmental Motion keeps direction but reduces secondary drift"),
		Reduced.Size() > 0.0 && Reduced.Size() < Exposed.Size());

	Environment.bValid = false;
	TestTrue(TEXT("invalid environment fails neutral without synthesized motion"),
		UAcEffectsDomain::ResolveEnvironmentalParticleWindVelocityForTesting(
			Environment, false).IsNearlyZero());
	Environment.bValid = true;
	Environment.bWeatherValid = false;
	TestTrue(TEXT("invalid weather also fails neutral"),
		UAcEffectsDomain::ResolveEnvironmentalParticleWindVelocityForTesting(
			Environment, false).IsNearlyZero());
	FAcEmitterSpec Mist{};
	Mist.ParticleType = static_cast<int32>(EAcParticleType::GlobalVelocity);
	Mist.MaxOffset = 0.5f;
	TestTrue(TEXT("detached rising mist takes the wind"), AcUtil::IsAirborneEmitter(Mist));
	TestTrue(TEXT("the outdoor land cell bordering a doorway can take wind"),
		AcUtil::IsOutdoorParticleCell(0x3f310040u));
	TestFalse(TEXT("wind stops at the first interior cell of the same landblock"),
		AcUtil::IsOutdoorParticleCell(0x3f310100u));
	TestTrue(TEXT("the whole birth shell stays anchored"),
		AcUtil::ParticleWindOffset(Exposed, 50.0, Mist).IsZero());
	const FVector Drift = AcUtil::ParticleWindOffset(Exposed, 250.0, Mist);
	TestTrue(TEXT("airborne drift grows downwind and reverses with the air"),
		Drift.Size() > AcUtil::ParticleWindOffset(Exposed, 100.0, Mist).Size() &&
		Drift.GetSafeNormal().Equals(Exposed.GetSafeNormal()) &&
		AcUtil::ParticleWindOffset(-Exposed, 250.0, Mist).Equals(-Drift));
	Mist.bParentLocal = true;
	TestFalse(TEXT("attached emitters stay on the parent"), AcUtil::IsAirborneEmitter(Mist));
	Mist.bParentLocal = false;
	Mist.ParticleType = static_cast<int32>(EAcParticleType::Still);
	TestFalse(TEXT("a stationary card stays fixed"), AcUtil::IsAirborneEmitter(Mist));
	return true;
}

#endif
