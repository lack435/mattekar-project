#include "AcSpellGroundDomain.h"

#include "AcEnvironmentSpatialService.h"
#include "AcSpellWakeFlights.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/DecalComponent.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSpellGroundMarkTest, "Mattekar.Seasons.SpellGround.Mark",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSpellGroundMarkTest::RunTest(const FString& Parameters)
{
	FAcEnvironmentSpatialSampleV1 Snow;
	Snow.bTerrainHeightValid = true;
	Snow.TerrainHeightAbsoluteCm = 1000.0f;
	Snow.SkyExposure = 1.0f;
	Snow.VisibleSnowCover = 0.9f;
	AcSpellGround::FMark Mark;
	TestTrue(TEXT("a strike on open snow marks it"), AcSpellGround::FindMark(Snow, 1000.0, Mark));
	TestEqual(TEXT("at the ground"), Mark.GroundZ, 1000.0f);
	TestEqual(TEXT("with its cover"), Mark.Cover, 0.9f);
	TestTrue(TEXT("a strike on a creature's chest reaches the snow below"), AcSpellGround::FindMark(Snow, 1120.0, Mark));
	TestFalse(TEXT("an airburst does not"), AcSpellGround::FindMark(Snow, 1000.0 + AcSpellGround::MaxStrikeHeightCm + 1.0, Mark));
	TestFalse(TEXT("nor a strike in a cellar below"), AcSpellGround::FindMark(Snow, 800.0, Mark));
	FAcEnvironmentSpatialSampleV1 Roofed = Snow;
	Roofed.SkyExposure = 0.2f;
	TestFalse(TEXT("nor one under a roof"), AcSpellGround::FindMark(Roofed, 1000.0, Mark));
	FAcEnvironmentSpatialSampleV1 Bare = Snow;
	Bare.VisibleSnowCover = 0.1f;
	TestFalse(TEXT("nor bare ground (a road, a protected desert)"), AcSpellGround::FindMark(Bare, 1000.0, Mark));
	FAcEnvironmentSpatialSampleV1 Unloaded = Snow;
	Unloaded.bTerrainHeightValid = false;
	TestFalse(TEXT("nor ground not streamed in"), AcSpellGround::FindMark(Unloaded, 1000.0, Mark));

	// Spring and Autumn open-ground tests: respect sky exposure, height bounds and season protections.
	float GroundZ = 0.0f;
	TestTrue(TEXT("Spring canopy strike reaches open ground"),
		AcSpellGround::FindOpenGround(Bare, 1450.0, AcSpellGround::MaxSpringStrikeHeightCm, false, GroundZ));
	TestEqual(TEXT("returns traced ground height"), GroundZ, 1000.0f);
	TestFalse(TEXT("season-protected landblocks stay quiet"),
		AcSpellGround::FindOpenGround(Bare, 1100.0, AcSpellGround::MaxStrikeHeightCm, true, GroundZ));
	TestFalse(TEXT("indoor roofed strikes stay quiet"),
		AcSpellGround::FindOpenGround(Roofed, 1100.0, AcSpellGround::MaxStrikeHeightCm, false, GroundZ));
	TestFalse(TEXT("cellar strikes stay quiet"),
		AcSpellGround::FindOpenGround(Bare, 800.0, AcSpellGround::MaxStrikeHeightCm, false, GroundZ));
	TestTrue(TEXT("blunt and slash count as force/wind spells"),
		AcSpellGround::IsForceOrWindElement(TEXT("blunt")) && AcSpellGround::IsForceOrWindElement(TEXT("slash")) &&
		AcSpellGround::IsForceOrWindElement(TEXT("force")) && AcSpellGround::IsForceOrWindElement(TEXT("wind")));
	TestFalse(TEXT("fire and frost are not force/wind spells"),
		AcSpellGround::IsForceOrWindElement(TEXT("fire")) || AcSpellGround::IsForceOrWindElement(TEXT("frost")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSpellGroundPressTest, "Mattekar.Seasons.SpellGround.Press",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSpellGroundPressTest::RunTest(const FString& Parameters)
{
	// Impact press envelope: snappy crush starting on frame 0, brief hold, smooth spring-back, zero outside lifetime.
	TestEqual(TEXT("negative age is inert"), AcSpellGround::PressEnvelope(-0.1), 0.0f);
	TestTrue(TEXT("impact frame starts pressing immediately"), AcSpellGround::PressEnvelope(0.0) > 0.3f);
	TestTrue(TEXT("mid-crush is rising"), AcSpellGround::PressEnvelope(0.04) > 0.6f &&
		AcSpellGround::PressEnvelope(0.04) < 0.8f);
	TestEqual(TEXT("hold is full"), AcSpellGround::PressEnvelope(0.5), 1.0f);
	TestTrue(TEXT("recovery eases smoothly"), AcSpellGround::PressEnvelope(2.5) > 0.2f &&
		AcSpellGround::PressEnvelope(2.5) < 0.8f);
	TestEqual(TEXT("expired press is inert"), AcSpellGround::PressEnvelope(AcSpellGround::PressLifeSeconds), 0.0f);

	UAcSpellGroundDomain* Domain = NewObject<UAcSpellGroundDomain>();
	// Same-frame refresh right after PressGrass must keep the new stamp alive (regression check).
	Domain->PressGrass(FVector(50.0, 0.0, 0.0), FVector::ForwardVector, 1.0f, 9.0);
	Domain->RefreshGrassPresses(FVector::ZeroVector, 9.0, 1.0f, true);
	TestEqual(TEXT("same-frame refresh retains new press"), Domain->GrassStamps.Num(), 1);
	Domain->RefreshGrassPresses(FVector::ZeroVector, 9.2, 1.0f, true);
	TestEqual(TEXT("press reaches full strength after crush ramp"), Domain->GrassStamps[0].Strength01, 1.0f);

	for (int32 Index = 0; Index < UAcSpellGroundDomain::PressCount + 4; ++Index)
	{
		Domain->PressGrass(FVector(Index * 100.0, 0.0, 0.0), FVector::ForwardVector, 1.0f, 10.0 + Index * 0.05);
	}
	Domain->RefreshGrassPresses(FVector::ZeroVector, 11.0, 1.0f, true);
	TestEqual(TEXT("press pool stays capped"), Domain->GrassStamps.Num(), UAcSpellGroundDomain::PressCount);

	// Spare slots only: live contacts and dropped objects keep their slots.
	TArray<FAcBiomeRestingPressV1::FStamp> Stamps;
	Stamps.SetNum(FAcBiomeRestingPressV1::MaxShaderStamps - 2);
	Stamps.Last().bCharacter = true;
	const int32 LastLive = Stamps.Num() - 1;
	Domain->AddGrassPresses(Stamps);
	TestEqual(TEXT("fills only spare slots"), Stamps.Num(), FAcBiomeRestingPressV1::MaxShaderStamps);
	TestTrue(TEXT("preserves existing live contact"), Stamps[LastLive].bCharacter);

	// Reduced environmental motion clears active tuft presses immediately.
	Domain->RefreshGrassPresses(FVector::ZeroVector, 11.1, 1.0f, false);
	TestTrue(TEXT("reduced motion clears tuft presses"), Domain->GrassStamps.IsEmpty());

	// Decal pool reuses the oldest slot in a crowded volley, having faded it out ahead of time (#8622).
	constexpr double FrostLife = 25.0;
	for (int32 Index = 0; Index < UAcSpellGroundDomain::FrostCount + 3; ++Index)
	{
		UAcSpellGroundDomain::StampDecal(Domain->Frosts, FVector(Index * 300.0, 0.0, 0.0), 1.0f, 115.0f,
			20.0 + Index * 0.2, FrostLife);
	}
	double Oldest = 1e9;
	int32 Fading = 0;
	for (const UAcSpellGroundDomain::FRing& Frost : Domain->Frosts)
	{
		Oldest = FMath::Min(Oldest, Frost.StartSeconds);
		Fading += Frost.FadeStartSeconds >= 0.0 ? 1 : 0;
	}
	TestTrue(TEXT("oldest frost bloom was evicted first"), Oldest >= 20.6 - 1e-4);
	TestEqual(TEXT("and the next oldest are fading out to make room"), Fading, UAcSpellGroundDomain::FrostCount / 4);
	for (const UAcSpellGroundDomain::FRing& Frost : Domain->Frosts)
	{
		if (Frost.FadeStartSeconds >= 0.0)
		{
			TestTrue(TEXT("a fading bloom carries on from where it was"),
				FMath::IsNearlyEqual(UAcSpellGroundDomain::DecalAge(Frost, Frost.FadeStartSeconds, FrostLife),
					(Frost.FadeStartSeconds - Frost.StartSeconds) / FrostLife, 1e-4));
			TestTrue(TEXT("and has ended once its fade is over"), UAcSpellGroundDomain::DecalAge(Frost,
				Frost.FadeStartSeconds + AcSpellGround::RetireFadeSeconds, FrostLife) >= 1.0);
		}
	}

	// A strike on a live mark strikes it afresh instead of stacking a second mark.
	UAcSpellGroundDomain::FRing Pair[2];
	UAcSpellGroundDomain::StampDecal(Pair, FVector(0.0, 0.0, 0.0), 0.5f, 115.0f, 30.0, FrostLife);
	UAcSpellGroundDomain::StampDecal(Pair, FVector(20.0, 0.0, 0.0), 0.9f, 115.0f, 31.0, FrostLife);
	TestTrue(TEXT("a strike on a live mark refreshes it"), Pair[0].StartSeconds == 31.0 && Pair[0].Cover == 0.9f &&
		Pair[1].StartSeconds < 0.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSpellGroundScourTest, "Mattekar.Seasons.SpellGround.Scour",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSpellGroundScourTest::RunTest(const FString& Parameters)
{
	// Even chest-height paths respond to a slope under the caster.
	const float ChestHeight = AcSpellGround::TravelHeightFactor(150.0);
	const float MidHeight = AcSpellGround::TravelHeightFactor(245.0);
	TestTrue(TEXT("chest height clears less than a skimming bolt"), ChestHeight > 0.75f &&
		ChestHeight < AcSpellGround::TravelHeightFactor(45.0));
	TestTrue(TEXT("mid-height bolt fades partway"), MidHeight > 0.25f && MidHeight < 0.75f);
	TestEqual(TEXT("above max travel height bolt leaves snow alone"), AcSpellGround::TravelHeightFactor(335.0), 0.0f);
	TestEqual(TEXT("cellar height leaves snow alone"), AcSpellGround::TravelHeightFactor(-100.0), 0.0f);

	// Wake-table scaling: force/wind (blunt) clears wider and stronger than a war bolt (fire), wider than lightning.
	const AcSpellGround::FScourMetrics LightTrack = AcSpellGround::ComputeTrackMetrics(1.2f, 180.0f, 0.3f, 1.0f);
	const AcSpellGround::FScourMetrics FireTrack = AcSpellGround::ComputeTrackMetrics(1.6f, 220.0f, 0.4f, 1.0f);
	const AcSpellGround::FScourMetrics ForceTrack = AcSpellGround::ComputeTrackMetrics(3.0f, 400.0f, 0.7f, 1.0f);
	TestTrue(TEXT("fire track wider and stronger than lightning"),
		FireTrack.RadiusCm > LightTrack.RadiusCm && FireTrack.Strength > LightTrack.Strength);
	TestTrue(TEXT("force/wind track clears the most"),
		ForceTrack.RadiusCm > FireTrack.RadiusCm && ForceTrack.Strength >= FireTrack.Strength);

	const AcSpellGround::FScourMetrics FireCrater = AcSpellGround::ComputeCraterMetrics(1.6f, 220.0f, 0.4f);
	const AcSpellGround::FScourMetrics ForceCrater = AcSpellGround::ComputeCraterMetrics(3.0f, 400.0f, 0.7f);
	TestTrue(TEXT("crater wider than its bolt track"), FireCrater.RadiusCm > FireTrack.RadiusCm);
	TestTrue(TEXT("force/blast crater wider than war bolt"), ForceCrater.RadiusCm > FireCrater.RadiusCm);

	// Buff/heal cast windup and aura scour are scaled weaker than war magic launch surges.
	const AcSpellGround::FScourMetrics BuffWindup = AcSpellGround::ComputeCastRingMetrics(0.6f, 1.1f, 450.0f);
	const AcSpellGround::FScourMetrics WarSurge = AcSpellGround::ComputeWarCastRingMetrics(1.6f, 220.0f);
	const AcSpellGround::FScourMetrics HealAura = AcSpellGround::ComputeAuraScourMetrics(0.75f, false);
	TestTrue(TEXT("buff/heal cast ring is weaker and narrower than war launch surge"),
		BuffWindup.RadiusCm > 100.0f && BuffWindup.RadiusCm < WarSurge.RadiusCm &&
		BuffWindup.Strength < WarSurge.Strength);
	TestTrue(TEXT("heal aura clears gently but weaker than war"),
		HealAura.RadiusCm > 100.0f && HealAura.RadiusCm < WarSurge.RadiusCm &&
		HealAura.Strength < WarSurge.Strength);

	// Multi-projectile launch cluster classification: Ring (360-deg outward) vs Blast/Wall (forward fan/line).
	const FVector Origin(100000.0, -50000.0, 0.0);
	TArray<AcSpellGround::FLaunchClusterSample> RingSamples;
	for (int32 I = 0; I < 8; ++I)
	{
		const float Angle = I * (UE_TWO_PI / 8.0f);
		RingSamples.Add({Origin + FVector(FMath::Cos(Angle) * 60.0, FMath::Sin(Angle) * 60.0, 100.0),
			FVector2D(FMath::Cos(Angle), FMath::Sin(Angle))});
	}
	const AcSpellGround::FLaunchClusterResult RingResult = AcSpellGround::ClassifyLaunchCluster(RingSamples);
	TestTrue(TEXT("radial launches classify as a Ring"),
		RingResult.Shape == AcSpellGround::ELaunchClusterShape::Ring && RingResult.Count == 8);

	TArray<AcSpellGround::FLaunchClusterSample> WallSamples;
	for (int32 I = -2; I <= 2; ++I)
	{
		WallSamples.Add({Origin + FVector(0.0, I * 80.0, 100.0), FVector2D(1.0, 0.0)});
	}
	const AcSpellGround::FLaunchClusterResult WallResult = AcSpellGround::ClassifyLaunchCluster(WallSamples);
	TestTrue(TEXT("parallel forward launches classify as BlastOrWall with lateral span"),
		WallResult.Shape == AcSpellGround::ELaunchClusterShape::BlastOrWall &&
		FVector::Dist2D(WallResult.SpanStartAbsoluteCm, WallResult.SpanEndAbsoluteCm) > 250.0);

	// Blast ease-out curve starts fast (cubic ease-out) and reaches 1 at ExpandSeconds.
	TestEqual(TEXT("blast starts at 0"), AcSpellScour::BlastEaseOut(0.0, 0.25), 0.0f);
	TestTrue(TEXT("blast ease-out reaches over 80% by halfway"),
		AcSpellScour::BlastEaseOut(0.125, 0.25) > 0.80f && AcSpellScour::BlastEaseOut(0.125, 0.25) < 0.95f);
	TestEqual(TEXT("blast reaches 1 at end"), AcSpellScour::BlastEaseOut(0.25, 0.25), 1.0f);

	// Rim packing round-trips RingInnerRatio and RimStrength cleanly through SlotB.w.
	const float PackedW = AcSpellScourPackW(0.30f, 0.85f);
	TestTrue(TEXT("unpacked ring inner ratio matches"), FMath::IsNearlyEqual(AcSpellScourUnpackInner(PackedW), 0.30f, 0.01f));
	TestTrue(TEXT("unpacked rim strength matches"), FMath::IsNearlyEqual(AcSpellScourUnpackRim(PackedW), 0.85f, 0.01f));

	// Refill envelope holds strongly at first and heals to 0 by end of life.
	TestEqual(TEXT("fresh scour is full"), AcSpellScour::RefillEnvelope(0.0, 40.0), 1.0f);
	TestEqual(TEXT("holds during initial quarter"), AcSpellScour::RefillEnvelope(8.0, 40.0), 1.0f);
	const float HalfHealed = AcSpellScour::RefillEnvelope(25.0, 40.0);
	TestTrue(TEXT("refills smoothly mid-life"), HalfHealed > 0.25f && HalfHealed < 0.75f);
	TestEqual(TEXT("fully refilled at expiry"), AcSpellScour::RefillEnvelope(40.0, 40.0), 0.0f);

	UAcSpellGroundDomain* Domain = NewObject<UAcSpellGroundDomain>();

	// Coalescing: 3 stages of one caster's windup reuse 1 ring slot and expand smoothly over time.
	Domain->StampCastRingScour(42ull, Origin + FVector(0.0, 0.0, 100.0), 160.0f, 0.60f, 10.0);
	Domain->PublishScour(nullptr, Origin, 10.02, 0.02f, 1.0f);
	const float EarlyRadius = Domain->PublishedScour.Slots.Num() == 1 ? Domain->PublishedScour.Slots[0].RadiusCm : 0.0f;
	Domain->StampCastRingScour(42ull, Origin + FVector(10.0, 0.0, 100.0), 220.0f, 0.80f, 10.15);
	Domain->StampCastRingScour(42ull, Origin + FVector(15.0, 0.0, 100.0), 290.0f, 0.96f, 10.30);
	for (int32 Step = 1; Step <= 20; ++Step)
	{
		Domain->PublishScour(nullptr, Origin, 10.30 + Step * 0.03, 0.03f, 1.0f);
	}
	TestEqual(TEXT("cast windup stages coalesce into one slot"), Domain->PublishedScour.Slots.Num(), 1);
	TestTrue(TEXT("cast ring expands continuously from narrow start"),
		EarlyRadius > 0.0f && EarlyRadius < 120.0f && Domain->PublishedScour.Slots[0].RadiusCm > 260.0f);
	// Sample around the ring instead of assuming a fixed point lands in a streak.
	float RingMid = 0.0f;
	float OuterRim = 0.0f;
	const FVector Center(15.0, 0.0, 100.0);
	for (int32 Index = 0; Index < 24; ++Index)
	{
		const double Angle = UE_TWO_PI * Index / 24.0;
		const FVector Axis(FMath::Cos(Angle), FMath::Sin(Angle), 0.0);
		RingMid += AcSpellScour::Evaluate(Domain->PublishedScour, Center + Axis * 115.0, Origin) / 24.0f;
		float Scour = 0.0f;
		float Rim = 0.0f;
		AcSpellScour::EvaluateWithRim(Domain->PublishedScour, Center + Axis * 245.0, Origin, Scour, Rim);
		if (Scour < 0.25f)
		{
			OuterRim = FMath::Max(OuterRim, Rim);
		}
	}
	const float RingCenter = AcSpellScour::Evaluate(Domain->PublishedScour, FVector(15.0, 0.0, 100.0), Origin);
	const float RingHigh = AcSpellScour::Evaluate(Domain->PublishedScour, FVector(140.0, 0.0, 600.0), Origin);
	TestTrue(TEXT("cast clears most of the ring around the caster"), RingMid > 0.5f);
	TestTrue(TEXT("cast ring keeps a lighter eye under the caster"), RingCenter < RingMid);
	TestTrue(TEXT("cast ring builds a displaced snow rim outside its clearing edge"), OuterRim > 0.05f);
	TestEqual(TEXT("cast ring does not scour a roof 5 m above"), RingHigh, 0.0f);

	// Straight flight steps within one segment coalesce into one capsule slot; a sharp turn starts another.
	Domain->Clear(nullptr);
	Domain->StampTrackScour(77u, Origin + FVector(0.0, 0.0, 100.0), Origin + FVector(140.0, 0.0, 100.0), 110.0f, 0.90f, 20.0);
	Domain->StampTrackScour(77u, Origin + FVector(140.0, 0.0, 100.0), Origin + FVector(280.0, 0.0, 100.0), 110.0f, 0.90f, 20.08);
	Domain->StampTrackScour(77u, Origin + FVector(280.0, 0.0, 100.0), Origin + FVector(280.0, 220.0, 100.0), 110.0f, 0.90f, 20.16);
	Domain->PublishScour(nullptr, Origin, 20.40, 0.0f, 1.0f);
	TestEqual(TEXT("straight steps coalesce and a turn starts a second capsule"), Domain->PublishedScour.Slots.Num(), 2);
	TestTrue(TEXT("along the track is strongly scoured"),
		AcSpellScour::Evaluate(Domain->PublishedScour, FVector(160.0, 0.0, 100.0), Origin) > 0.75f);
	TestEqual(TEXT("far beside the track is untouched"),
		AcSpellScour::Evaluate(Domain->PublishedScour, FVector(160.0, 400.0, 100.0), Origin), 0.0f);

	// The same distance off the line crosses both exposed ground and pockets of cover.
	float Least = 1.0f;
	float Most = 0.0f;
	for (int32 X = 0; X <= 280; X += 5)
	{
		for (const double Side : {-60.0, 60.0})
		{
			const float Clearing = AcSpellScour::Evaluate(Domain->PublishedScour, FVector(X, Side, 100.0), Origin);
			Least = FMath::Min(Least, Clearing);
			Most = FMath::Max(Most, Clearing);
		}
	}
	TestTrue(TEXT("a straight low track retains irregular clumps inside the edge"), Least < 0.25f && Most > 0.8f);

	// A climbing projectile should not leave a full-strength stripe up to the next slot boundary.
	Domain->Clear(nullptr);
	Domain->StampTrackScour(78u, Origin, Origin + FVector(80.0, 0.0, 0.0), 110.0f, 0.9f, 22.0);
	Domain->StampTrackScour(78u, Origin + FVector(80.0, 0.0, 0.0), Origin + FVector(400.0, 0.0, 0.0),
		90.0f, 0.12f, 22.1);
	Domain->PublishScour(nullptr, Origin, 22.5, 0.0f, 1.0f);
	const float Low = AcSpellScour::Evaluate(Domain->PublishedScour, FVector::ZeroVector, Origin);
	const float High = AcSpellScour::Evaluate(Domain->PublishedScour, FVector(400.0, 0.0, 0.0), Origin);
	TestTrue(TEXT("a climb weakens the core within one capsule"), Low > 0.9f && High < 0.3f);

	// Pool hard cap under a crowded volley (32 craters -> capped at MaxSlots on High, LowTierScourCount on Low).
	Domain->Clear(nullptr);
	for (int32 Index = 0; Index < AcSpellScour::MaxSlots + 16; ++Index)
	{
		Domain->StampCraterScour(Origin + FVector(Index * 180.0, 0.0, 100.0), 170.0f, 0.95f, 30.0 + Index * 0.1);
	}
	Domain->PublishScour(nullptr, Origin, 34.0, 0.03f, 1.0f, UAcSpellGroundDomain::ScourCount);
	TestTrue(TEXT("crowded volley stays hard-capped at MaxSlots on High"),
		Domain->PublishedScour.Slots.Num() > 0 && Domain->PublishedScour.Slots.Num() <= AcSpellScour::MaxSlots);
	Domain->PublishScour(nullptr, Origin, 34.0, 0.03f, 1.0f, UAcSpellGroundDomain::LowTierScourCount);
	TestTrue(TEXT("Low tier caps active scour slots at LowTierScourCount"),
		Domain->PublishedScour.Slots.Num() > 0 &&
		Domain->PublishedScour.Slots.Num() <= UAcSpellGroundDomain::LowTierScourCount);

	// Refill heals all stamps completely once their lifetime passes; Default (SeasonWeight 0) clears immediately.
	Domain->PublishScour(nullptr, Origin, 34.0, 0.03f, 0.0f);
	TestEqual(TEXT("Default/Original View publishes zero scour"), Domain->PublishedScour.Slots.Num(), 0);
	Domain->PublishScour(nullptr, Origin, 34.0 + AcSpellGround::CraterLifeSeconds + 5.0, 0.03f, 1.0f);
	TestEqual(TEXT("all craters refill completely after lifetime"), Domain->PublishedScour.Slots.Num(), 0);

	// Active flight step emission from FAcSpellWakeFlights::Observe.
	FAcSpellWakeFlights Flights;
	FAcSpellWakeFlights::FStep Step;
	const FAcSpellWake Fire{1.6f, 220.0f, 0.4f, TEXT("fire")};
	TestFalse(TEXT("first observation is not a flight step"),
		Flights.Observe(99u, Origin + FVector(0.0, 0.0, 100.0), 1.0, Fire, &Step));
	TestFalse(TEXT("stationary missile emits no step"),
		Flights.Observe(99u, Origin + FVector(0.2, 0.0, 100.0), 1.1, Fire, &Step));
	TestTrue(TEXT("moving bolt emits a flight step"),
		Flights.Observe(99u, Origin + FVector(200.0, 0.0, 100.0), 1.2, Fire, &Step));
	TestTrue(TEXT("step captures start, end and unit direction"),
		Step.StartAbsoluteCm.Equals(Origin + FVector(0.0, 0.0, 100.0), 0.1) &&
		Step.EndAbsoluteCm.Equals(Origin + FVector(200.0, 0.0, 100.0), 0.1) &&
		Step.Direction.Equals(FVector(1.0, 0.0, 0.0), 0.001));

	// Ring area blasts coalesce into one wide clearing and war launch surges upgrade an active cast ring.
	Domain->Clear(nullptr);
	Domain->StampCastRingScour(101ull, Origin + FVector(0.0, 0.0, 100.0), 150.0f, 0.55f, 40.0);
	Domain->SurgeCastRingForLaunch(Origin + FVector(40.0, 0.0, 100.0), 1.6f, 220.0f, 1.0f, 40.2,
		UAcSpellGroundDomain::ScourCount, true, false, FVector::ForwardVector);
	for (int32 StepIdx = 1; StepIdx <= 20; ++StepIdx)
	{
		Domain->PublishScour(nullptr, Origin, 40.2 + StepIdx * 0.03, 0.03f, 1.0f);
	}
	TestEqual(TEXT("war launch surge upgrades existing cast ring in place"), Domain->PublishedScour.Slots.Num(), 1);
	TestTrue(TEXT("war launch surge expands cast ring past gentle buff radius"),
		Domain->PublishedScour.Slots[0].RadiusCm > 250.0f);

	TestTrue(TEXT("first ring blast allocates an AreaBlast slot"),
		Domain->StampAreaBlastScour(Origin, Origin, 460.0f, 0.95f, 41.0, UAcSpellGroundDomain::ScourCount));
	TestFalse(TEXT("subsequent bolts in the same ring coalesce into the same AreaBlast"),
		Domain->StampAreaBlastScour(Origin + FVector(20.0, 0.0, 0.0), Origin + FVector(20.0, 0.0, 0.0),
			460.0f, 0.95f, 41.05, UAcSpellGroundDomain::ScourCount));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSpellGroundBurstTest, "Mattekar.Seasons.SpellGround.Burst",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSpellGroundBurstTest::RunTest(const FString& Parameters)
{
	// #8622: a ring spell (nine bolts striking 4 m out, as Cassius' Ring of Fire does) asks for more clearings than
	// the scour pool holds, and a bolt fired past it afterwards must keep its track. No clearing may be cut off in a
	// frame: snow comes back only by refilling or fading out. Stamps take absolute cm; Evaluate takes rebased cm.
	UAcSpellGroundDomain* Domain = NewObject<UAcSpellGroundDomain>();
	const FVector Origin(100000.0, -50000.0, 0.0);
	const FVector Caster = Origin + FVector(0.0, 0.0, 100.0);
	constexpr double FrameSeconds = 1.0 / 60.0;
	constexpr int32 Bolts = 9;
	constexpr double StepCm = 27.0;
	auto Heading = [](double Degrees)
	{
		const double Radians = FMath::DegreesToRadians(Degrees);
		return FVector(FMath::Cos(Radians), FMath::Sin(Radians), 0.0);
	};
	const FVector BoltHeading = Heading(20.0);

	TArray<FVector> Samples;
	for (int32 Bolt = 0; Bolt < Bolts; ++Bolt)
	{
		for (const double Reach : {120.0, 260.0, 400.0})
		{
			Samples.Add(Caster + Heading(Bolt * 40.0) * Reach);
		}
	}
	for (double Reach = 600.0; Reach <= 2000.0; Reach += 100.0)
	{
		Samples.Add(Caster + BoltHeading * Reach);
	}
	TArray<float> Previous;
	Previous.Init(0.0f, Samples.Num());
	float WorstDrop = 0.0f;
	FVector WorstAt{FVector::ZeroVector};
	double Now = 50.0;
	auto Publish = [&](int32 Frames)
	{
		for (int32 Frame = 0; Frame < Frames; ++Frame)
		{
			Domain->PublishScour(nullptr, Origin, Now, static_cast<float>(FrameSeconds), 1.0f);
			for (int32 Index = 0; Index < Samples.Num(); ++Index)
			{
				const float Clearing = AcSpellScour::Evaluate(Domain->PublishedScour, Samples[Index] - Origin, Origin);
				if (Previous[Index] - Clearing > WorstDrop)
				{
					WorstDrop = Previous[Index] - Clearing;
					WorstAt = Samples[Index] - Origin;
				}
				Previous[Index] = Clearing;
			}
			Now += FrameSeconds;
		}
	};
	auto MostClear = [&](const FVector& From, const FVector& Along, double FirstCm, double LastCm)
	{
		float Most = 0.0f;
		for (double Reach = FirstCm; Reach <= LastCm; Reach += 20.0)
		{
			Most = FMath::Max(Most, AcSpellScour::Evaluate(Domain->PublishedScour, From + Along * Reach - Origin, Origin));
		}
		return Most;
	};

	const AcSpellGround::FScourMetrics Track = AcSpellGround::ComputeTrackMetrics(1.6f, 220.0f, 0.4f, 1.0f);
	const AcSpellGround::FScourMetrics Crater = AcSpellGround::ComputeCraterMetrics(1.6f, 220.0f, 0.4f);
	Domain->StampCastRingScour(7ull, Caster, 160.0f, 0.6f, Now);
	Publish(20);
	Domain->SurgeCastRingForLaunch(Caster, 1.6f, 220.0f, 1.0f, Now, UAcSpellGroundDomain::ScourCount, false, false,
		FVector::ForwardVector);
	Domain->StampAreaBlastScour(Caster, Caster, 480.0f, 0.96f, Now, UAcSpellGroundDomain::ScourCount);
	for (int32 Step = 1; Step * StepCm <= 405.0; ++Step)
	{
		for (int32 Bolt = 0; Bolt < Bolts; ++Bolt)
		{
			const FVector Out = Heading(Bolt * 40.0);
			Domain->StampTrackScour(1000u + Bolt, Caster + Out * ((Step - 1) * StepCm), Caster + Out * (Step * StepCm),
				Track.RadiusCm, Track.Strength, Now, UAcSpellGroundDomain::ScourCount, Step == 1);
		}
		Publish(1);
	}
	for (int32 Bolt = 0; Bolt < Bolts; ++Bolt)
	{
		Domain->StampCraterScour(Caster + Heading(Bolt * 40.0) * 405.0, Crater.RadiusCm, Crater.Strength, Now,
			UAcSpellGroundDomain::ScourCount, Heading(Bolt * 40.0));
	}
	Publish(30);

	// Then a bolt at chest height at a target 20 m out, between two of the ring's tracks. Its track is weaker than
	// the ring's clearings: before #8622 each new segment evicted the bolt's own last one.
	const AcSpellGround::FScourMetrics ChestTrack = AcSpellGround::ComputeTrackMetrics(1.6f, 220.0f, 0.4f,
		AcSpellGround::TravelHeightFactor(123.0));
	for (int32 Step = 1; Step * StepCm <= 2000.0; ++Step)
	{
		Domain->StampTrackScour(2000u, Caster + BoltHeading * ((Step - 1) * StepCm), Caster + BoltHeading * (Step * StepCm),
			ChestTrack.RadiusCm, ChestTrack.Strength, Now, UAcSpellGroundDomain::ScourCount, Step == 1);
		Publish(1);
	}
	Domain->StampCraterScour(Caster + BoltHeading * 2000.0, Crater.RadiusCm, Crater.Strength, Now,
		UAcSpellGroundDomain::ScourCount, BoltHeading);
	Publish(300);

	AddInfo(FString::Printf(TEXT("worst one-frame refill %.2f at %s"), WorstDrop, *WorstAt.ToCompactString()));
	TestTrue(TEXT("no clearing is cut off in a frame"), WorstDrop < 0.3f);
	TestTrue(TEXT("five seconds on, the bolt's track is still clear"),
		MostClear(Caster, BoltHeading, 1000.0, 1400.0) > 0.5f);
	TestTrue(TEXT("and so is its crater"), MostClear(Caster, BoltHeading, 1900.0, 2000.0) > 0.5f);
	TestTrue(TEXT("and the ring's clearing around the caster"), MostClear(Caster, Heading(80.0), 150.0, 350.0) > 0.5f);
	TestTrue(TEXT("and out along its bolts"), MostClear(Caster, Heading(160.0), 300.0, 420.0) > 0.5f);

	// In a busy town another caster 25 m off keeps casting rings. Their strikes give way before the clearings around
	// the player, which last their normal time.
	UAcSpellGroundDomain* Town = NewObject<UAcSpellGroundDomain>();
	Town->ScourFocusAbsCm = Caster;
	Town->bHaveScourFocus = true;
	Now = 200.0;
	const double RingSeconds = Now;
	Town->StampCastRingScour(8ull, Caster, 300.0f, 0.9f, Now);
	Town->StampAreaBlastScour(Caster, Caster, 480.0f, 0.96f, Now, UAcSpellGroundDomain::ScourCount);
	for (int32 Bolt = 0; Bolt < Bolts; ++Bolt)
	{
		Town->StampCraterScour(Caster + Heading(Bolt * 40.0) * 405.0, Crater.RadiusCm, Crater.Strength, Now,
			UAcSpellGroundDomain::ScourCount, Heading(Bolt * 40.0));
	}
	const FVector Neighbour = Caster + FVector(2500.0, 0.0, 0.0);
	for (int32 Volley = 0; Volley < 5; ++Volley)
	{
		for (int32 Frame = 0; Frame < 120; ++Frame)
		{
			Town->PublishScour(nullptr, Origin, Now, static_cast<float>(FrameSeconds), 1.0f);
			Now += FrameSeconds;
		}
		for (int32 Bolt = 0; Bolt < Bolts; ++Bolt)
		{
			Town->StampCraterScour(Neighbour + Heading(Bolt * 40.0 + Volley * 7.0) * 405.0, Crater.RadiusCm,
				Crater.Strength, Now, UAcSpellGroundDomain::ScourCount, Heading(Bolt * 40.0));
		}
	}
	Town->PublishScour(nullptr, Origin, Now, static_cast<float>(FrameSeconds), 1.0f);
	auto TownClear = [&](double Degrees, double FirstCm, double LastCm)
	{
		float Most = 0.0f;
		for (double Reach = FirstCm; Reach <= LastCm; Reach += 20.0)
		{
			Most = FMath::Max(Most,
				AcSpellScour::Evaluate(Town->PublishedScour, Caster + Heading(Degrees) * Reach - Origin, Origin));
		}
		return Most;
	};
	AddInfo(FString::Printf(TEXT("busy town: %.1f s after the ring, clearing %.2f around and %.2f along its bolts"),
		Now - RingSeconds, TownClear(80.0, 150.0, 350.0), TownClear(160.0, 300.0, 420.0)));
	TestTrue(TEXT("a neighbour's rings leave the player's clearing"), TownClear(80.0, 150.0, 350.0) > 0.5f);
	TestTrue(TEXT("and the craters of its bolts"), TownClear(160.0, 300.0, 420.0) > 0.5f);

	// When the neighbour's ring lands in the same frame as the player's, first in the list, the player's strikes are
	// the ones looked at; one past the camera's reach never is.
	TArray<FVector> Strikes;
	for (int32 Bolt = 0; Bolt < Bolts; ++Bolt)
	{
		Strikes.Add(Neighbour + Heading(Bolt * 40.0) * 400.0);
	}
	for (int32 Bolt = 0; Bolt < Bolts; ++Bolt)
	{
		Strikes.Add(Caster + Heading(Bolt * 40.0) * 400.0);
	}
	Strikes.Add(Caster + FVector(9000.0, 0.0, 0.0));
	TArray<int32> Selected;
	AcSpellGround::SelectNearestEvents(Strikes, Caster, 4500.0, 12, Selected);
	int32 Own = 0;
	bool bInOrder = true;
	for (int32 Index = 0; Index < Selected.Num(); ++Index)
	{
		Own += (Selected[Index] >= Bolts && Selected[Index] < 2 * Bolts) ? 1 : 0;
		bInOrder &= Index == 0 || Selected[Index - 1] < Selected[Index];
	}
	TestEqual(TEXT("a full frame takes twelve strikes"), Selected.Num(), 12);
	TestEqual(TEXT("all nine of the player's"), Own, Bolts);
	TestTrue(TEXT("in the order they landed"), bInOrder);
	AcSpellGround::SelectNearestEvents(Strikes, Caster, 4500.0, 32, Selected);
	TestEqual(TEXT("a quiet frame takes every strike in reach"), Selected.Num(), 2 * Bolts);

	// A full pool of fresh clearings, far apart so nothing merges, then one more strike: it waits for a clearing to
	// fade out rather than overwrite one still showing, and shows once one has.
	UAcSpellGroundDomain* Full = NewObject<UAcSpellGroundDomain>();
	Now = 300.0;
	TArray<FVector> Centers;
	for (int32 Index = 0; Index <= UAcSpellGroundDomain::ScourCount; ++Index)
	{
		Centers.Add(Caster + Heading(Index * 360.0 / (UAcSpellGroundDomain::ScourCount + 1)) * 3000.0);
	}
	for (int32 Index = 0; Index < UAcSpellGroundDomain::ScourCount; ++Index)
	{
		Full->StampCraterScour(Centers[Index], Crater.RadiusCm, Crater.Strength, Now, UAcSpellGroundDomain::ScourCount);
	}
	TArray<float> Shown;
	Shown.Init(0.0f, Centers.Num());
	float WorstFullDrop = 0.0f;
	int32 WorstFullIndex = INDEX_NONE;
	int32 WorstFullFrame = INDEX_NONE;
	for (int32 Frame = 0; Frame < 150; ++Frame)
	{
		if (Frame == 30)
		{
			Full->StampCraterScour(Centers.Last(), Crater.RadiusCm, Crater.Strength, Now,
				UAcSpellGroundDomain::ScourCount);
		}
		Full->PublishScour(nullptr, Origin, Now, static_cast<float>(FrameSeconds), 1.0f);
		for (int32 Index = 0; Index < Centers.Num(); ++Index)
		{
			const float Clearing = AcSpellScour::Evaluate(Full->PublishedScour, Centers[Index] - Origin, Origin);
			if (Shown[Index] - Clearing > WorstFullDrop)
			{
				WorstFullDrop = Shown[Index] - Clearing;
				WorstFullIndex = Index;
				WorstFullFrame = Frame;
			}
			Shown[Index] = Clearing;
		}
		Now += FrameSeconds;
	}
	AddInfo(FString::Printf(TEXT("full pool: worst one-frame refill %.2f (clearing %d, frame %d), the waiting strike %.2f clear"),
		WorstFullDrop, WorstFullIndex, WorstFullFrame, Shown.Last()));
	TestTrue(TEXT("a strike into a full pool cuts no clearing off"), WorstFullDrop < 0.3f);
	TestTrue(TEXT("and shows once a clearing has faded"), Shown.Last() > 0.5f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSpellGroundDecalReadinessTest, "Mattekar.Seasons.SpellGround.DecalReadiness",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSpellGroundDecalReadinessTest::RunTest(const FString& Parameters)
{
	// A mark waits, hidden but aging, while its decal material compiles: drawn then, the engine shows a fallback
	// square in its place (#8532).
	UMaterialInterface* const Parent = UMaterial::GetDefaultMaterial(MD_DeferredDecal);
	TArray<TObjectPtr<UMaterialInstanceDynamic>> Materials;
	Materials.Add(UMaterialInstanceDynamic::Create(Parent, GetTransientPackage()));
	TArray<TObjectPtr<UDecalComponent>> Decals;
	Decals.Add(NewObject<UDecalComponent>(GetTransientPackage()));
	UDecalComponent& Decal = *Decals[0];
	Decal.SetVisibility(false);
	const FVector Ground(1000.0, 2000.0, 300.0);
	const double LifeSeconds = 40.0;
	UAcSpellGroundDomain::FRing Pool[1];
	UAcSpellGroundDomain::StampDecal(Pool, Ground, 0.8f, 120.0f, 10.0, 40.0);
	auto Draw = [&](double Now, bool bMaterialReady)
	{
		UAcSpellGroundDomain::DrawDecalPool(FVector::ZeroVector, Now, bMaterialReady, Pool, Decals, Materials,
			LifeSeconds, 150.0f, TEXT("MeltCenter"), TEXT("MeltAge"), TEXT("MeltCover"));
	};

	Draw(10.1, false);
	TestFalse(TEXT("a mark whose material still compiles is not drawn"), Decal.IsVisible());
	TestEqual(TEXT("but keeps its place and its clock"), Pool[0].StartSeconds, 10.0);
	Draw(12.0, true);
	TestTrue(TEXT("it shows once the material is ready"), Decal.IsVisible());
	TestTrue(TEXT("where it struck"), Decal.GetComponentLocation().Equals(Ground));
	Draw(13.0, false);
	TestFalse(TEXT("a material recompiling in the editor hides it again"), Decal.IsVisible());
	Draw(10.0 + LifeSeconds, true);
	TestFalse(TEXT("it ends at the end of its life"), Decal.IsVisible());
	TestTrue(TEXT("and frees its slot"), Pool[0].StartSeconds < 0.0);

	TestFalse(TEXT("no material is never ready"), UAcSpellGroundDomain::IsDecalMaterialReady(nullptr));
	TestTrue(TEXT("the engine's own decal material is"), UAcSpellGroundDomain::IsDecalMaterialReady(Materials[0]));
	return true;
}
#endif
