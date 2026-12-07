#include "AcCreatureDrool.h"
#include "Math/UnrealMathUtility.h"

static constexpr double Gravity = -980.0;
// Velocity kept per second: saliva is light and viscous, so a strand settles after a swing.
static constexpr double Damping = 0.08;
static constexpr int32 ConstraintPasses = 6;
static constexpr double MaxStepSeconds = 1.0 / 60.0;
// Further than this between steps is a teleport or an origin rebase, not motion: start over there.
static constexpr double TeleportCm = 200.0;
static constexpr double DropLifeSeconds = 1.5;
// Mesh centimetres; the creature's drawn scale multiplies every one.
static constexpr double StrandRadius = 0.3;
static constexpr double DropRadiusMin = 0.45;
static constexpr double DropRadiusMax = 0.75;
static constexpr double MaxLengthMin = 4.0;
static constexpr double MaxLengthMax = 13.0;
static constexpr double GrowSpeedMin = 2.0;
static constexpr double GrowSpeedMax = 7.0;
static constexpr double PauseMax = 1.4;

void FAcCreatureDroolSim::Reset(TConstArrayView<FVector> Anchors, double Scale, int32 Seed)
{
	Random.Initialize(Seed);
	Strands.SetNum(Anchors.Num());
	Drops.Reset();
	for (int32 Index = 0; Index < Anchors.Num(); ++Index)
	{
		Restart(Strands[Index],Anchors[Index],Scale);
		// Points on one lip do not all start together.
		Strands[Index].Pause = Random.FRandRange(0.0,PauseMax);
	}
}

void FAcCreatureDroolSim::Restart(FStrand& Strand, const FVector& Anchor, double Scale)
{
	for (int32 Point = 0; Point <= Segments; ++Point) { Strand.Points[Point] = Strand.Previous[Point] = Anchor; }
	Strand.Length = 0.0;
	Strand.MaxLength = Random.FRandRange(MaxLengthMin,MaxLengthMax) * Scale;
	Strand.GrowSpeed = Random.FRandRange(GrowSpeedMin,GrowSpeedMax) * Scale;
	Strand.Pause = Random.FRandRange(0.2,PauseMax);
}

void FAcCreatureDroolSim::Step(TConstArrayView<FVector> Anchors, const FVector& Wind, double Scale, double DeltaSeconds)
{
	if (Anchors.Num() != Strands.Num()) { Reset(Anchors,Scale,Random.GetCurrentSeed()); }
	// A jump is handled before anything else, a zero-length frame included: whatever is drawn next
	// must not sit in the old coordinates.
	TArray<bool, TInlineAllocator<8>> Jumped;
	for (int32 Index = 0; Index < Strands.Num(); ++Index)
	{
		Jumped.Add(FVector::Dist(Strands[Index].Points[0],Anchors[Index]) > TeleportCm);
		if (Jumped.Last())
		{
			// Falling drops were left in the old coordinates too.
			Restart(Strands[Index],Anchors[Index],Scale);
			Drops.Reset();
		}
	}
	if (DeltaSeconds <= 0.0) { return; }
	const FVector Force(Wind.X,Wind.Y,Wind.Z + Gravity);
	for (int32 Index = 0; Index < Strands.Num(); ++Index)
	{
		FStrand& Strand = Strands[Index];
		if (Jumped[Index]) { continue; }
		// Sub-steps keep the chain stable through a long frame.
		const int32 Steps = FMath::Max(1,FMath::CeilToInt32(DeltaSeconds / MaxStepSeconds));
		const FVector From = Strand.Points[0];
		for (int32 Step = 0; Step < Steps; ++Step)
		{
			Advance(FMath::Lerp(From,Anchors[Index],double(Step + 1) / Steps),Strand,Force,Scale,DeltaSeconds / Steps);
		}
	}
	for (int32 Index = Drops.Num() - 1; Index >= 0; --Index)
	{
		FDrop& Drop = Drops[Index];
		Drop.Velocity += Force * DeltaSeconds;
		Drop.Position += Drop.Velocity * DeltaSeconds;
		Drop.Age += DeltaSeconds;
		if (Drop.Age > DropLifeSeconds) { Drops.RemoveAtSwap(Index); }
	}
}

void FAcCreatureDroolSim::Advance(const FVector& Anchor, FStrand& Strand, const FVector& Force, double Scale, double DeltaSeconds)
{
	Strand.Points[0] = Strand.Previous[0] = Anchor;
	if (Strand.Pause > 0.0)
	{
		Strand.Pause -= DeltaSeconds;
		for (int32 Point = 1; Point <= Segments; ++Point) { Strand.Points[Point] = Strand.Previous[Point] = Anchor; }
		return;
	}
	Strand.Length = FMath::Min(Strand.Length + Strand.GrowSpeed * DeltaSeconds,Strand.MaxLength);
	const double Keep = FMath::Pow(Damping,DeltaSeconds);
	for (int32 Point = 1; Point <= Segments; ++Point)
	{
		const FVector Velocity = (Strand.Points[Point] - Strand.Previous[Point]) * Keep;
		Strand.Previous[Point] = Strand.Points[Point];
		Strand.Points[Point] += Velocity + Force * (DeltaSeconds * DeltaSeconds);
	}
	const double Segment = Strand.Length / Segments;
	for (int32 Pass = 0; Pass < ConstraintPasses; ++Pass)
	{
		for (int32 Point = 0; Point < Segments; ++Point)
		{
			const FVector Delta = Strand.Points[Point + 1] - Strand.Points[Point];
			const double Distance = Delta.Size();
			if (Distance <= UE_KINDA_SMALL_NUMBER) { continue; }
			const FVector Correction = Delta * ((Distance - Segment) / Distance);
			// The first point is pinned to the lip; the rest share each correction.
			if (Point == 0) { Strand.Points[1] -= Correction; }
			else { Strand.Points[Point] += Correction * 0.5; Strand.Points[Point + 1] -= Correction * 0.5; }
		}
	}
	if (Strand.Length >= Strand.MaxLength)
	{
		// The tip lets go and falls on its own; the strand pulls back and gathers again.
		if (Drops.Num() >= MaxDrops) { Drops.RemoveAtSwap(0); }
		FDrop& Drop = Drops.AddDefaulted_GetRef();
		Drop.Position = Strand.Points[Segments];
		Drop.Velocity = (Strand.Points[Segments] - Strand.Previous[Segments]) / DeltaSeconds;
		Drop.Radius = Random.FRandRange(DropRadiusMin,DropRadiusMax) * Scale;
		Restart(Strand,Anchor,Scale);
	}
}

void FAcCreatureDroolSim::GetBlobs(double Scale, TArray<FBlob>& OutBlobs) const
{
	OutBlobs.Reset();
	const double Radius = StrandRadius * Scale;
	for (const FStrand& Strand : Strands)
	{
		if (Strand.Pause > 0.0 || Strand.Length < Radius) { continue; }
		for (int32 Point = 0; Point < Segments; ++Point)
		{
			const FVector Delta = Strand.Points[Point + 1] - Strand.Points[Point];
			FBlob& Blob = OutBlobs.AddDefaulted_GetRef();
			Blob.Center = (Strand.Points[Point] + Strand.Points[Point + 1]) * 0.5;
			Blob.Axis = Delta.GetSafeNormal(UE_SMALL_NUMBER,FVector::DownVector);
			// Overlapping beads read as one thread, thinning as it stretches away from the lip.
			Blob.Length = Delta.Size() * 1.7 + Radius;
			Blob.Radius = Radius * FMath::Lerp(1.0,0.55,double(Point) / Segments);
		}
		// The drop gathering at the tip swells as the strand nears letting go.
		FBlob& Bead = OutBlobs.AddDefaulted_GetRef();
		Bead.Center = Strand.Points[Segments];
		Bead.Radius = Radius * (0.9 + 1.1 * Strand.Length / FMath::Max(Strand.MaxLength,UE_SMALL_NUMBER));
		Bead.Length = Bead.Radius * 2.4;
	}
	for (const FDrop& Drop : Drops)
	{
		FBlob& Blob = OutBlobs.AddDefaulted_GetRef();
		Blob.Center = Drop.Position;
		Blob.Axis = Drop.Velocity.GetSafeNormal(UE_SMALL_NUMBER,FVector::DownVector);
		Blob.Radius = Drop.Radius;
		// Stretched a little along its fall, as a drop reads in motion.
		Blob.Length = Drop.Radius * 2.0 + FMath::Min(Drop.Velocity.Size() * 0.004,Drop.Radius * 3.0);
	}
}
