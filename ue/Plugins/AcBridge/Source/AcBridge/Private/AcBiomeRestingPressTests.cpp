#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "AcBiomeRestingPress.h"
#include "AcEnvironmentInteractionDomain.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBiomeRestingPressTest,
	"Mattekar.WorldArt.BiomeRestingPress",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

static FAcRestingFootprintV1 MakeFootprint(uint32 ObjectId, double X)
{
	FAcRestingFootprintV1 Footprint;
	Footprint.ObjectId = ObjectId;
	Footprint.CenterAbsoluteCm = FVector(X, 0.0, 0.0);
	Footprint.HalfExtentCm = FVector2f(40.0f, 10.0f);
	return Footprint;
}

bool FAcBiomeRestingPressTest::RunTest(const FString& Parameters)
{
	FAcBiomeRestingPressV1 Press;
	TArray<FAcBiomeRestingPressV1::FStamp> Stamps;
	const TArray<FAcRestingFootprintV1> Dropped = {MakeFootprint(7, 100.0)};
	const float HalfPress = FAcBiomeRestingPressV1::PressSeconds * .5f;
	const float HalfRise = FAcBiomeRestingPressV1::RiseSeconds * .5f;

	// A dropped item folds the grass down over a short ease rather than in one frame.
	Press.Update(Dropped, {}, HalfPress);
	Press.GetShaderStamps(FVector::ZeroVector, Stamps);
	TestTrue(TEXT("A new footprint starts part-way pressed"),
		Stamps.Num() == 1 && FMath::IsNearlyEqual(Stamps[0].Strength01, .5f, 1e-4f));
	Press.Update(Dropped, {}, HalfPress * 4.0f);
	Press.GetShaderStamps(FVector::ZeroVector, Stamps);
	TestTrue(TEXT("A resting footprint settles fully pressed"),
		Stamps.Num() == 1 && Stamps[0].Strength01 == 1.0f && Stamps[0].Footprint.HalfExtentCm.X == 40.0f);

	// Picked up: the grass rises back more slowly than it fell, keeping the last footprint, then the
	// entry drops.
	Press.Update({}, {}, HalfPress);
	Press.GetShaderStamps(FVector::ZeroVector, Stamps);
	TestTrue(TEXT("The grass rises more slowly than it folds"),
		Stamps.Num() == 1 && Stamps[0].Strength01 > .5f);
	Press.Update({}, {}, HalfRise - HalfPress);
	Press.GetShaderStamps(FVector::ZeroVector, Stamps);
	TestTrue(TEXT("A departed footprint eases out where it lay"),
		Stamps.Num() == 1 && FMath::IsNearlyEqual(Stamps[0].Strength01, .5f, 1e-4f) &&
		Stamps[0].Footprint.CenterAbsoluteCm.X == 100.0);
	Press.Update({}, {}, HalfRise * 4.0f);
	Press.GetShaderStamps(FVector::ZeroVector, Stamps);
	TestTrue(TEXT("A risen footprint leaves no stamp or entry"), Stamps.IsEmpty() && Press.GetFootprintCount() == 0);

	// More resting objects than slots: the ones nearest the view take them.
	TArray<FAcRestingFootprintV1> Crowd;
	for (int32 Index = 0; Index < FAcBiomeRestingPressV1::MaxShaderStamps + 4; ++Index)
	{
		Crowd.Add(MakeFootprint(100 + Index, 100.0 * Index));
	}
	Press.Update(Crowd, {}, FAcBiomeRestingPressV1::PressSeconds);
	Press.GetShaderStamps(FVector(100.0 * (Crowd.Num() - 1), 0.0, 0.0), Stamps);
	TestEqual(TEXT("Slots are bounded"), Stamps.Num(), FAcBiomeRestingPressV1::MaxShaderStamps);
	TestTrue(TEXT("The nearest footprint fills the first slot"), Stamps[0].Footprint.ObjectId == 100u + Crowd.Num() - 1);
	TestTrue(TEXT("The farthest footprints are left out"),
		!Stamps.ContainsByPredicate([](const FAcBiomeRestingPressV1::FStamp& Stamp) { return Stamp.Footprint.ObjectId == 100u; }));
	Press.Reset();
	Press.GetShaderStamps(FVector::ZeroVector, Stamps);
	TestTrue(TEXT("Reset clears every press"), Stamps.IsEmpty());

	// Crowded slots fill by priority before distance: a far item, then the local player's path, then
	// creatures, then other players, even with creatures and players crowding the view.
	using EPriority = FAcBiomeRestingPressV1::EPriority;
	TArray<FAcBiomeRestingPressV1::FCharacterSegment> Segments;
	const auto AddSegments = [&Segments](EPriority Priority, uint32 FirstId, int32 Count, double X)
	{
		for (int32 Index = 0; Index < Count; ++Index)
		{
			FAcBiomeRestingPressV1::FCharacterSegment& Segment = Segments.AddDefaulted_GetRef();
			Segment.Key = (static_cast<uint64>(Index + 2) << 32) | FirstId;
			Segment.Priority = Priority;
			Segment.Footprint = MakeFootprint(FirstId, X);
		}
	};
	const int32 Slots = FAcBiomeRestingPressV1::MaxShaderStamps;
	AddSegments(EPriority::LocalPlayer, 1, 8, 2000.0);
	AddSegments(EPriority::RemotePlayer, 2, Slots, 0.0);
	AddSegments(EPriority::Creature, 3, Slots - 12, 100.0);
	Press.Update({MakeFootprint(9, 3500.0)}, Segments, FAcBiomeRestingPressV1::PressSeconds);
	Press.GetShaderStamps(FVector::ZeroVector, Stamps);
	const auto Count = [&Stamps](EPriority Priority)
	{
		return Stamps.FilterByPredicate([Priority](const FAcBiomeRestingPressV1::FStamp& Stamp)
			{
				return Stamp.Priority == Priority;
			}).Num();
	};
	TestTrue(TEXT("A far item still takes a slot first"), Stamps.Num() == Slots && Stamps[0].Priority == EPriority::Resting);
	TestEqual(TEXT("The local player's path comes next"), Count(EPriority::LocalPlayer), 8);
	TestEqual(TEXT("Creatures before other players"), Count(EPriority::Creature), Slots - 12);
	TestEqual(TEXT("Other players take what is left"), Count(EPriority::RemotePlayer), 3);

	// Out of view range a press takes no slot: a character's parting past 25 m, an item past 40 m.
	Press.Reset();
	Segments.Reset();
	AddSegments(EPriority::LocalPlayer, 1, 1, 3000.0);
	Press.Update({MakeFootprint(9, 4500.0)}, Segments, FAcBiomeRestingPressV1::PressSeconds);
	Press.GetShaderStamps(FVector::ZeroVector, Stamps);
	TestTrue(TEXT("Presses beyond view range take no slot"), Stamps.IsEmpty());

	// Contact springs use elapsed crossing time, independently of the grass's hold/fade.
	Press.Reset();
	FAcBiomeRestingPressV1::FCharacterSegment Brushed;
	Brushed.Key = 123;
	Brushed.Footprint = MakeFootprint(1, 0.0);
	Brushed.HeadAgeSeconds = 0.4f;
	Brushed.TailAgeSeconds = 0.65f;
	Brushed.bMoving = true;
	Press.Update({}, {Brushed}, HalfPress);
	Press.GetShaderStamps(FVector::ZeroVector, Stamps);
	TestTrue(TEXT("A moving segment carries its actual crossing ages"),
		Stamps.Num() == 1 && Stamps[0].bMoving &&
		Stamps[0].HeadAgeSeconds == 0.4f && Stamps[0].TailAgeSeconds == 0.65f);
	Press.Update({}, {}, 0.2f);
	Press.GetShaderStamps(FVector::ZeroVector, Stamps);
	TestTrue(TEXT("A departed body keeps ringing with an advancing clock"),
		Stamps.Num() == 1 && FMath::IsNearlyEqual(Stamps[0].HeadAgeSeconds, 0.6f, 1e-4f) &&
		FMath::IsNearlyEqual(Stamps[0].TailAgeSeconds, 0.85f, 1e-4f));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBiomeCharacterPassTest,
	"Mattekar.WorldArt.BiomeCharacterPass",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

static FAcEnvironmentMoverContactV1 MakeCharacterPassMover(uint32 ObjectId, const FVector& At)
{
	FAcEnvironmentMoverContactV1 Mover;
	Mover.SourceObjectId = ObjectId;
	Mover.MoverClass = EAcEnvironmentMoverClassV1::PlayerBody;
	Mover.EndAbsoluteCm = At;
	Mover.RadiusCm = 35.0f;
	Mover.Confidence = EAcEnvironmentContactConfidenceV1::BodySweep;
	return Mover;
}

/** A character segment's two path points: its box reaches a body radius past each. */
static void CharacterPassSegmentEnds(const FAcBiomeRestingPressV1::FCharacterSegment& Segment, float Radius,
	FVector& OutTail, FVector& OutHead)
{
	const FVector Along(FMath::Cos(Segment.Footprint.YawRadians), FMath::Sin(Segment.Footprint.YawRadians), 0.0);
	const double Reach = Segment.Footprint.HalfExtentCm.X - Radius;
	OutTail = Segment.Footprint.CenterAbsoluteCm - Along * Reach;
	OutHead = Segment.Footprint.CenterAbsoluteCm + Along * Reach;
}

bool FAcBiomeCharacterPassTest::RunTest(const FString& Parameters)
{
	using FSegment = FAcBiomeRestingPressV1::FCharacterSegment;
	FAcBiomeCharacterPassV1 Pass;
	FAcBiomeRestingPressV1 Press;
	TArray<FSegment> Segments;
	TArray<FAcBiomeRestingPressV1::FStamp> Stamps;
	constexpr float Frame = 1.0f / 60.0f;
	constexpr float Radius = 35.0f;
	// The body is drawn here; the contact sample stays behind at the origin, as a stepped sample can.
	FVector Drawn{FVector::ZeroVector};
	const auto Locate = [&Drawn](uint32, FVector& OutAbsoluteCm, FVector2f&) { OutAbsoluteCm = Drawn; return true; };
	const TArray<FAcEnvironmentMoverContactV1> Movers = {MakeCharacterPassMover(5, FVector(-9000.0, 0.0, 0.0))};

	// A second north, then half a second east, at 300 cm/s. Every segment lies on the path walked: its
	// ends are points the body passed, and none is longer than a quarter second of walking, so a turn
	// bends the chain instead of sweeping it across grass the body never reached.
	for (int32 Tick = 0; Tick < 90; ++Tick)
	{
		Drawn += Tick < 60 ? FVector(0.0, 5.0, 0.0) : FVector(5.0, 0.0, 0.0);
		Pass.Update(Movers, Frame, Locate, Segments);
	}
	TestTrue(TEXT("A walking character lays several segments"), Segments.Num() >= 4);
	bool bOnPath = true;
	bool bShort = true;
	for (const FSegment& Segment : Segments)
	{
		FVector Tail, Head;
		CharacterPassSegmentEnds(Segment, Radius, Tail, Head);
		for (const FVector& End : {Tail, Head})
		{
			const bool bNorthLeg = FMath::Abs(End.X) < 1.0 && End.Y > -1.0 && End.Y < 301.0;
			const bool bEastLeg = FMath::Abs(End.Y - 300.0) < 1.0 && End.X > -1.0 && End.X < 151.0;
			bOnPath &= bNorthLeg || bEastLeg;
		}
		bShort &= FVector::Dist2D(Tail, Head) <= 80.0;
	}
	TestTrue(TEXT("Every segment's ends lie on the walked path"), bOnPath);
	TestTrue(TEXT("No segment spans more than a crumb's walk"), bShort);
	const FSegment& Live = Segments.Last();
	TestTrue(TEXT("The live segment reaches the body at full strength"),
		Live.HeadStrength == 1.0f && FVector::Dist2D(Live.Footprint.CenterAbsoluteCm, Drawn) < 80.0);
	TestTrue(TEXT("The local player's segments take its priority"),
		Live.Priority == FAcBiomeRestingPressV1::EPriority::LocalPlayer);
	bool bJoined = true;
	for (int32 Index = 0; Index + 1 < Segments.Num(); ++Index)
	{
		bJoined &= Segments[Index].HeadStrength >= Segments[Index].TailStrength &&
			FMath::IsNearlyEqual(Segments[Index].HeadStrength, Segments[Index + 1].TailStrength, 1e-4f) &&
			Segments[Index].TailAgeSeconds >= Segments[Index].HeadAgeSeconds &&
			FMath::IsNearlyEqual(Segments[Index].HeadAgeSeconds, Segments[Index + 1].TailAgeSeconds, 1e-4f);
	}
	TestTrue(TEXT("The parting fades continuously back along the chain"), bJoined);
	const int32 Holding = Segments.FilterByPredicate([](const FSegment& Segment) { return Segment.TailStrength == 1.0f; }).Num();
	TestTrue(TEXT("Grass the body just passed stays fully parted for the hold"),
		Holding >= static_cast<int32>(FAcBiomeCharacterPassV1::LocalTrail.HoldSeconds / FAcBiomeCharacterPassV1::CrumbSeconds) - 1);

	// The press takes segments at once: a crumb taking over from the live segment must not fade in.
	Press.Update({}, Segments, Frame);
	Press.GetShaderStamps(Drawn, Stamps);
	TestTrue(TEXT("Character segments press at full strength from the first frame"),
		!Stamps.IsEmpty() && Stamps.ContainsByPredicate([](const FAcBiomeRestingPressV1::FStamp& Stamp)
		{
			return Stamp.bCharacter && Stamp.Strength01 == 1.0f;
		}));

	// Standing: the older segments age out and a single full patch stays at the feet.
	for (float Clock = 0.0f; Clock < FAcBiomeCharacterPassV1::LocalTrail.Seconds() + 0.2f; Clock += Frame)
	{
		Pass.Update(Movers, Frame, Locate, Segments);
	}
	TestTrue(TEXT("A standing character keeps one full patch at its feet"),
		Segments.Num() == 1 && Segments[0].HeadStrength == 1.0f && Segments[0].TailStrength == 1.0f &&
		!Segments[0].bMoving &&
		Segments[0].Footprint.CenterAbsoluteCm.Equals(Drawn, 1.0) &&
		FMath::IsNearlyEqual(Segments[0].Footprint.HalfExtentCm.X, Radius, 0.01f));

	// Out of range: no segments, and the press eases the grass back up where it last was.
	Press.Update({}, Segments, Frame);
	Pass.Update({}, Frame, Locate, Segments);
	TestTrue(TEXT("A departed character lays no segments"), Segments.IsEmpty());
	Press.Update({}, Segments, FAcBiomeRestingPressV1::RiseSeconds * 0.5f);
	Press.GetShaderStamps(Drawn, Stamps);
	TestTrue(TEXT("Its parting eases out"), !Stamps.IsEmpty() && Stamps[0].Strength01 < 1.0f);

	// Walking side by side for two seconds, a creature lays a shorter trail than the local player.
	FAcBiomeCharacterPassV1 Pair;
	FAcEnvironmentMoverContactV1 Creature = MakeCharacterPassMover(0x80001234u, FVector::ZeroVector);
	Creature.MoverClass = EAcEnvironmentMoverClassV1::CreatureBody;
	// The creature reports a large body (2 m long, 1.6 m wide); the local player's report is ignored.
	const auto Walk = [&Drawn](uint32 ObjectId, FVector& OutAbsoluteCm, FVector2f& OutHalfBodyCm)
	{
		OutAbsoluteCm = Drawn + (ObjectId == 5u ? FVector::ZeroVector : FVector(300.0, 0.0, 0.0));
		OutHalfBodyCm = FVector2f(100.0f, 80.0f);
		return true;
	};
	for (int32 Tick = 0; Tick < 120; ++Tick)
	{
		Drawn += FVector(0.0, 5.0, 0.0);
		Pair.Update({Movers[0], Creature}, Frame, Walk, Segments);
	}
	const int32 PlayerSegments = Segments.FilterByPredicate([](const FSegment& Segment)
		{
			return Segment.Priority == FAcBiomeRestingPressV1::EPriority::LocalPlayer;
		}).Num();
	const int32 CreatureSegments = Segments.FilterByPredicate([](const FSegment& Segment)
		{
			return Segment.Priority == FAcBiomeRestingPressV1::EPriority::Creature;
		}).Num();
	TestTrue(FString::Printf(TEXT("A creature's trail is shorter (%d segments against the player's %d)"),
		CreatureSegments, PlayerSegments), CreatureSegments >= 2 && CreatureSegments <= 5 && PlayerSegments >= 7);
	// A mover's live segment comes after its crumb segments.
	const FSegment* CreatureLive = nullptr;
	for (const FSegment& Segment : Segments)
	{
		if (Segment.Priority == FAcBiomeRestingPressV1::EPriority::Creature)
		{
			CreatureLive = &Segment;
		}
	}
	TestTrue(TEXT("A large creature parts a lane its own width"),
		CreatureLive && FMath::IsNearlyEqual(CreatureLive->Footprint.HalfExtentCm.Y, 80.0f, 0.01f) &&
		CreatureLive->Footprint.HalfExtentCm.X >= 100.0f);
	TestFalse(TEXT("The local player keeps its contact radius"),
		Segments.ContainsByPredicate([](const FSegment& Segment)
		{
			return Segment.Priority == FAcBiomeRestingPressV1::EPriority::LocalPlayer &&
				!FMath::IsNearlyEqual(Segment.Footprint.HalfExtentCm.Y, 35.0f, 0.01f);
		}));

	// Lost for a frame and back elsewhere: its new segments take keys none of its fading ones hold, so
	// the old presses rise where they were laid instead of jumping to the new spot.
	TSet<uint64> Before;
	for (const FSegment& Segment : Segments)
	{
		Before.Add(Segment.Key);
	}
	Pair.Update({}, Frame, Walk, Segments);
	Drawn += FVector(0.0, 200.0, 0.0);
	Pair.Update({Movers[0], Creature}, Frame, Walk, Segments);
	TestFalse(TEXT("A returning character's segments never reuse a fading one's key"),
		Segments.ContainsByPredicate([&Before](const FSegment& Segment) { return Before.Contains(Segment.Key); }));
	return true;
}
#endif
