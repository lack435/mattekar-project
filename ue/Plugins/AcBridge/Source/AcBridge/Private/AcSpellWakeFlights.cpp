#include "AcSpellWakeFlights.h"

#include "Math/UnrealMathUtility.h"

// A projectile has moved when it went further than this between frames, cm.
static constexpr double AcWakeStillCm = 1.0;
// Slower than this is not a flight (a spent missile settling, its drawn place drifting), cm/s: a spell's bolt flies at
// over ten metres a second.
static constexpr double AcWakeFlyingCmPerSecond = 300.0;
// Further than this between two frames is a jump (a rebase the origin did not explain, a reused id), not a flight: the
// wake starts again where it landed, cm.
static constexpr double AcWakeJumpCm = 2000.0;
// A stretch at least this long that the flight leaves by more than AcWakeTurnCosine ends there and a new one begins.
static constexpr double AcWakeTurnLengthCm = 50.0;
// About 8 degrees.
static constexpr double AcWakeTurnCosine = 0.99;

void FAcSpellWakeFlights::Finish(const FStretch& Stretch)
{
	if (FVector::DistSquared(Stretch.Start, Stretch.End) > AcWakeStillCm * AcWakeStillCm)
	{
		Finished.Add(Stretch);
	}
}

void FAcSpellWakeFlights::Observe(uint32 ObjectId, const FVector& AbsoluteCm, double Now, const FAcSpellWake& Wake)
{
	if (AbsoluteCm.ContainsNaN() || !(Wake.Strength > 0.0f))
	{
		return;
	}
	FFlight* Flight = Flights.Find(ObjectId);
	if (!Flight)
	{
		FFlight& Started = Flights.Add(ObjectId);
		Started.Current = FStretch{AbsoluteCm, AbsoluteCm, Now, Now, Wake};
		Started.bSeen = true;
		return;
	}
	Flight->bSeen = true;
	FStretch& Current = Flight->Current;
	const FVector Step = AbsoluteCm - Current.End;
	const double StepCm = Step.Size();
	const double Seconds = Now - Current.EndSeconds;
	if (StepCm < AcWakeStillCm || (Seconds > 0.0 && StepCm < AcWakeFlyingCmPerSecond * Seconds))
	{
		// Holding still, or settling slower than anything flies (spent where it struck): its stretch's end ages, and
		// the wake behind it rings down.
		return;
	}
	if (StepCm > AcWakeJumpCm)
	{
		Finish(Current);
		Current = FStretch{AbsoluteCm, AbsoluteCm, Now, Now, Wake};
		return;
	}
	const FVector Laid = Current.End - Current.Start;
	const double LaidCm = Laid.Size();
	if (LaidCm >= AcWakeTurnLengthCm && FVector::DotProduct(Laid / LaidCm, Step / StepCm) < AcWakeTurnCosine)
	{
		Finish(Current);
		Current = FStretch{Current.End, AbsoluteCm, Current.EndSeconds, Now, Wake};
		return;
	}
	Current.End = AbsoluteCm;
	Current.EndSeconds = Now;
	Current.Wake = Wake;
}

void FAcSpellWakeFlights::Burst(const FVector& AbsoluteCm, double Now, const FAcSpellWake& Wake)
{
	if (!AbsoluteCm.ContainsNaN() && Wake.Strength > 0.0f && Wake.ReachCm > 0.0f)
	{
		// Kept as laid down: a flight's stretch needs a length (Finish), a burst is a point.
		Finished.Add(FStretch{AbsoluteCm, AbsoluteCm, Now, Now, Wake});
	}
}

void FAcSpellWakeFlights::Build(double Now, const FVector& OriginCm, float Scale, AcWindWake::FState& OutState)
{
	for (auto It = Flights.CreateIterator(); It; ++It)
	{
		if (!It.Value().bSeen)
		{
			Finish(It.Value().Current);
			It.RemoveCurrent();
			continue;
		}
		It.Value().bSeen = false;
	}
	Finished.RemoveAll([Now](const FStretch& Stretch) { return Now - Stretch.EndSeconds >= LifetimeSeconds; });

	TArray<const FStretch*, TInlineAllocator<32>> Stretches;
	for (const FStretch& Stretch : Finished)
	{
		Stretches.Add(&Stretch);
	}
	for (const TPair<uint32, FFlight>& Flight : Flights)
	{
		if (FVector::DistSquared(Flight.Value.Current.Start, Flight.Value.Current.End) > AcWakeStillCm * AcWakeStillCm)
		{
			Stretches.Add(&Flight.Value.Current);
		}
	}
	// The newest first: an older stretch has mostly rung down already.
	Stretches.Sort([](const FStretch& A, const FStretch& B) { return A.EndSeconds > B.EndSeconds; });

	OutState.Slots.Reset();
	const float Gain = FMath::IsFinite(Scale) ? FMath::Max(Scale, 0.0f) : 0.0f;
	for (const FStretch* Stretch : Stretches)
	{
		if (OutState.Slots.Num() >= AcWindWake::MaxSlots || Gain <= 0.0f)
		{
			break;
		}
		const double EndAge = Now - Stretch->EndSeconds;
		const float Fade = 1.0f - FMath::SmoothStep(static_cast<float>(LifetimeSeconds - FadeSeconds),
			static_cast<float>(LifetimeSeconds), static_cast<float>(EndAge));
		if (Fade <= 0.0f)
		{
			continue;
		}
		AcWindWake::FSlot& Slot = OutState.Slots.AddDefaulted_GetRef();
		Slot.Start = Stretch->Start - OriginCm;
		Slot.End = Stretch->End - OriginCm;
		Slot.StartAge = static_cast<float>(Now - Stretch->StartSeconds);
		Slot.EndAge = static_cast<float>(EndAge);
		Slot.Strength = Stretch->Wake.Strength * Gain * Fade;
		Slot.ReachCm = Stretch->Wake.ReachCm;
		Slot.Spread = Stretch->Wake.Spread;
	}
	AcWindWake::UpdateBounds(OutState);
}

void FAcSpellWakeFlights::Reset()
{
	Flights.Reset();
	Finished.Reset();
}

// Stages a tenth apart: closer than this is the same stage.
static constexpr float AcWindupSameStage = 0.01f;

bool FAcSpellWindupBursts::Observe(uint64 CasterKey, TConstArrayView<FStageEmitter> Emitters, bool bWindupAnimation,
	double Now, float& OutStage)
{
	FCaster* Caster = Casters.Find(CasterKey);
	if (Emitters.IsEmpty())
	{
		// Present with no windup: whatever comes next is a new one.
		if (Caster)
		{
			Caster->bIdle = true;
			Caster->SeenSeconds = Now;
		}
		return false;
	}
	const bool bNewCaster = !Caster;
	if (!Caster)
	{
		Caster = &Casters.Add(CasterKey);
	}
	Caster->SeenSeconds = Now;
	// The stage the emitters newer than the last seen ones add.
	bool bNewer = false;
	float Stage = 0.0f;
	uint32 Newest = Caster->NewestInstance;
	for (const FStageEmitter& Emitter : Emitters)
	{
		if (bNewCaster || Emitter.Instance > Caster->NewestInstance)
		{
			Stage = bNewer ? FMath::Max(Stage, Emitter.Stage) : Emitter.Stage;
			bNewer = true;
			Newest = FMath::Max(Newest, Emitter.Instance);
		}
	}
	if (!bNewer)
	{
		// Out of the windup animation (the cast gesture, its recovery) with nothing new: that windup is over, though its
		// emitters linger. A late emitter of the windup that arrives as the animation moves on is still its own.
		Caster->bIdle |= !bWindupAnimation;
		return false;
	}
	// A higher stage; or a new windup: after the last was over, or starting lower while its emitters still linger.
	const bool bNewStage = bNewCaster || Caster->bIdle || Stage > Caster->Stage + AcWindupSameStage ||
		Stage < Caster->Stage - AcWindupSameStage;
	Caster->NewestInstance = Newest;
	Caster->Stage = Stage;
	Caster->bIdle = false;
	OutStage = Stage;
	return bNewStage;
}

void FAcSpellWindupBursts::Forget(double Now)
{
	for (auto It = Casters.CreateIterator(); It; ++It)
	{
		if (Now - It.Value().SeenSeconds >= ForgetSeconds)
		{
			It.RemoveCurrent();
		}
	}
}
