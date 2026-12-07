#include "AcBiomeRestingPress.h"

#include "AcEnvironmentInteractionDomain.h"

void FAcBiomeRestingPressV1::Update(const TArray<FAcRestingFootprintV1>& Footprints,
	const TArray<FCharacterSegment>& Segments, float Dt)
{
	for (TPair<uint64, FEntry>& Pair : Entries)
	{
		Pair.Value.bPresent = false;
	}
	for (const FAcRestingFootprintV1& Footprint : Footprints)
	{
		FEntry& Entry = Entries.FindOrAdd(Footprint.ObjectId);
		Entry.Stamp.Footprint = Footprint;
		Entry.Stamp.Priority = EPriority::Resting;
		Entry.Stamp.bCharacter = false;
		Entry.Stamp.HeadStrength = 1.0f;
		Entry.Stamp.TailStrength = 1.0f;
		Entry.Stamp.HeadAgeSeconds = 0.0f;
		Entry.Stamp.TailAgeSeconds = 0.0f;
		Entry.Stamp.bMoving = false;
		Entry.bPresent = true;
	}
	for (const FCharacterSegment& Segment : Segments)
	{
		FEntry& Entry = Entries.FindOrAdd(Segment.Key);
		Entry.Stamp.Footprint = Segment.Footprint;
		Entry.Stamp.Priority = Segment.Priority;
		Entry.Stamp.bCharacter = true;
		Entry.Stamp.HeadStrength = Segment.HeadStrength;
		Entry.Stamp.TailStrength = Segment.TailStrength;
		Entry.Stamp.HeadAgeSeconds = Segment.HeadAgeSeconds;
		Entry.Stamp.TailAgeSeconds = Segment.TailAgeSeconds;
		Entry.Stamp.bMoving = Segment.bMoving;
		// A segment's strength is its age, so it starts full: a crumb taking over the stretch the live
		// segment covered must not fade in and leave a gap.
		Entry.Stamp.Strength01 = 1.0f;
		Entry.bPresent = true;
	}
	const float Elapsed = FMath::Max(Dt, 0.0f);
	for (auto It = Entries.CreateIterator(); It; ++It)
	{
		FStamp& Stamp = It.Value().Stamp;
		if (!It.Value().bPresent && Stamp.bCharacter)
		{
			Stamp.HeadAgeSeconds += Elapsed;
			Stamp.TailAgeSeconds += Elapsed;
		}
		Stamp.Strength01 = It.Value().bPresent
			? FMath::Min(Stamp.Strength01 + Elapsed / PressSeconds, 1.0f)
			: FMath::Max(Stamp.Strength01 - Elapsed / RiseSeconds, 0.0f);
		// A departed object keeps its last footprint while the grass rises back, then drops out.
		if (!It.Value().bPresent && Stamp.Strength01 <= 0.0f)
		{
			It.RemoveCurrent();
		}
	}
}

void FAcBiomeRestingPressV1::GetShaderStamps(const FVector& ViewAbsoluteCm, TArray<FStamp>& Out) const
{
	Out.Reset();
	for (const TPair<uint64, FEntry>& Pair : Entries)
	{
		const FStamp& Stamp = Pair.Value.Stamp;
		const double Range = Stamp.bCharacter ? CharacterViewRangeCm : RestingViewRangeCm;
		if (Stamp.Strength01 > 0.0f && FMath::Max(Stamp.HeadStrength, Stamp.TailStrength) > 0.0f &&
			FVector::DistSquared2D(Stamp.Footprint.CenterAbsoluteCm, ViewAbsoluteCm) <= Range * Range)
		{
			Out.Add(Stamp);
		}
	}
	Out.Sort([&ViewAbsoluteCm](const FStamp& A, const FStamp& B)
	{
		if (A.Priority != B.Priority)
		{
			return A.Priority < B.Priority;
		}
		const double DistanceA = FVector::DistSquared(A.Footprint.CenterAbsoluteCm, ViewAbsoluteCm);
		const double DistanceB = FVector::DistSquared(B.Footprint.CenterAbsoluteCm, ViewAbsoluteCm);
		return DistanceA == DistanceB ? A.Footprint.ObjectId < B.Footprint.ObjectId : DistanceA < DistanceB;
	});
	if (Out.Num() > MaxShaderStamps)
	{
		Out.SetNum(MaxShaderStamps);
	}
}

/** A path point's parting strength by its age: full through the trail's hold, then easing to none. */
static float CharacterPassStrength(const FAcBiomeCharacterPassV1::FTrail& Trail, double AgeSeconds)
{
	const float Fading = static_cast<float>(AgeSeconds) - Trail.HoldSeconds;
	const float Fresh = FMath::Clamp(1.0f - Fading / Trail.FadeSeconds, 0.0f, 1.0f);
	return Fresh * Fresh * (3.0f - 2.0f * Fresh);
}

void FAcBiomeCharacterPassV1::Update(const TArray<FAcEnvironmentMoverContactV1>& Movers, float Dt,
	FLocate Locate, TArray<FAcBiomeRestingPressV1::FCharacterSegment>& Out)
{
	// A jump this far in one frame is a teleport or a respawn, not walking.
	constexpr double MaxStepCm = 500.0;
	// Segment keys sit above the object id: a crumb segment's is its crumb's serial + 1, the live
	// segment's its track incarnation's serial + 1. Serials never repeat, so a returning or teleported
	// character's segments never take over the keys of its old ones while those still fade.
	Out.Reset();
	ClockSeconds += FMath::Max(Dt, 0.0f);
	TMap<uint32, FTrack> Seen;
	for (const FAcEnvironmentMoverContactV1& Mover : Movers)
	{
		if (Mover.Confidence == EAcEnvironmentContactConfidenceV1::Invalid || Mover.RadiusCm <= 0.0f)
		{
			continue;
		}
		// ACE gives player characters ids 0x50000000 to 0x5FFFFFFF; the local player arrives as the
		// player body.
		using EPriority = FAcBiomeRestingPressV1::EPriority;
		const EPriority Priority = Mover.MoverClass == EAcEnvironmentMoverClassV1::PlayerBody ? EPriority::LocalPlayer
			: (Mover.SourceObjectId & 0xF0000000u) == 0x50000000u ? EPriority::RemotePlayer : EPriority::Creature;
		const FTrail& Trail = Priority == EPriority::LocalPlayer ? LocalTrail : OtherTrail;
		FTrack* const Existing = Tracks.Find(Mover.SourceObjectId);
		FTrack Track = Existing ? MoveTemp(*Existing) : FTrack{};
		if (!Existing)
		{
			Track.LiveSerial = NextSerial++;
		}
		FVector Drawn{FVector::ZeroVector};
		FVector2f Body{FVector2f::ZeroVector};
		if (!Locate(Mover.SourceObjectId, Drawn, Body))
		{
			Drawn = Mover.EndAbsoluteCm;
		}
		// A creature's body, held at its widest reach and shrinking slowly, so a swinging gait does not
		// twitch the box's edges; the local player keeps its contact radius.
		const float Elapsed = static_cast<float>(FMath::Max(Dt, 0.0f));
		if (Priority != EPriority::LocalPlayer)
		{
			const float Shrink = Elapsed * BodyShrinkCmPerSecond;
			Track.HalfBodyCm = FVector2f(FMath::Max(Body.X, Track.HalfBodyCm.X - Shrink),
				FMath::Max(Body.Y, Track.HalfBodyCm.Y - Shrink));
		}
		const FVector2f HalfBody(FMath::Max(Mover.RadiusCm, Track.HalfBodyCm.X),
			FMath::Max(Mover.RadiusCm, Track.HalfBodyCm.Y));
		if (!Track.Crumbs.IsEmpty() && FVector::Dist2D(Track.LastAbsoluteCm, Drawn) > MaxStepCm)
		{
			Track.Crumbs.Reset();
			Track.LiveSerial = NextSerial++;
		}
		Track.LastAbsoluteCm = Drawn;
		if (Track.Crumbs.IsEmpty() || ClockSeconds - Track.Crumbs.Last().Seconds >= CrumbSeconds)
		{
			Track.Crumbs.Add({ClockSeconds, Drawn, NextSerial++});
		}
		// A segment whose newer end has aged out parts nothing.
		while (Track.Crumbs.Num() > 1 && ClockSeconds - Track.Crumbs[1].Seconds >= Trail.Seconds())
		{
			Track.Crumbs.RemoveAt(0, 1, EAllowShrinking::No);
		}

		const auto AddSegment = [&Track, &Mover, &Out, Priority, HalfBody](uint64 Serial, const FVector& Tail, const FVector& Head,
			float TailStrength, float HeadStrength, float TailAgeSeconds, float HeadAgeSeconds)
		{
			const FVector2D Along(Head.X - Tail.X, Head.Y - Tail.Y);
			const double Length = Along.Size();
			if (Length > StandingCm)
			{
				Track.YawRadians = FMath::Atan2(static_cast<float>(Along.Y), static_cast<float>(Along.X));
			}
			FAcBiomeRestingPressV1::FCharacterSegment& Segment = Out.AddDefaulted_GetRef();
			Segment.Key = (Serial << 32) | Mover.SourceObjectId;
			Segment.Priority = Priority;
			Segment.Footprint.ObjectId = Mover.SourceObjectId;
			Segment.Footprint.CenterAbsoluteCm = (Tail + Head) * 0.5;
			Segment.Footprint.YawRadians = Track.YawRadians;
			// Each end reaches half a body past its point, so the chain has no gaps at its bends.
			Segment.Footprint.HalfExtentCm = FVector2f(static_cast<float>(0.5 * Length) + HalfBody.X, HalfBody.Y);
			Segment.TailStrength = TailStrength;
			Segment.HeadStrength = HeadStrength;
			Segment.TailAgeSeconds = TailAgeSeconds;
			Segment.HeadAgeSeconds = HeadAgeSeconds;
			Segment.bMoving = Length > StandingCm;
		};
		for (int32 Index = 0; Index + 1 < Track.Crumbs.Num(); ++Index)
		{
			const FCrumb& Tail = Track.Crumbs[Index];
			const FCrumb& Head = Track.Crumbs[Index + 1];
			// Crumbs dropped while standing pile up on one spot; the segments on either side, which
			// reach a body radius past their ends, already cover it, so it spends no slot.
			if (FVector::Dist2D(Tail.AbsoluteCm, Head.AbsoluteCm) >= StandingCm)
			{
				AddSegment(static_cast<uint64>(Tail.Serial) + 1, Tail.AbsoluteCm, Head.AbsoluteCm,
					CharacterPassStrength(Trail, ClockSeconds - Tail.Seconds),
					CharacterPassStrength(Trail, ClockSeconds - Head.Seconds),
					static_cast<float>(ClockSeconds - Tail.Seconds),
					static_cast<float>(ClockSeconds - Head.Seconds));
			}
		}
		// The live segment's tail fades with its crumb's age as it lengthens, and is full when it is no
		// longer than the body, so a standing character's patch does not pulse as new crumbs drop.
		const FCrumb& Newest = Track.Crumbs.Last();
		const float LiveReach = FMath::Clamp(
			static_cast<float>(FVector::Dist2D(Newest.AbsoluteCm, Drawn)) / HalfBody.X, 0.0f, 1.0f);
		AddSegment(static_cast<uint64>(Track.LiveSerial) + 1, Newest.AbsoluteCm, Drawn,
			FMath::Lerp(1.0f, CharacterPassStrength(Trail, ClockSeconds - Newest.Seconds), LiveReach), 1.0f,
			static_cast<float>(ClockSeconds - Newest.Seconds), 0.0f);
		Seen.Add(Mover.SourceObjectId, MoveTemp(Track));
	}
	Tracks = MoveTemp(Seen);
}
