#include "AcWaterInteractionField.h"

void FAcWaterInteractionFieldV1::AdvanceEpoch()
{
	checkf(FieldEpoch != MAX_uint64, TEXT("water interaction field epoch exhausted"));
	++FieldEpoch;
	Stamps.Reset();
}

void FAcWaterInteractionFieldV1::Reset()
{
	ActiveSourceEpoch = {};
	ActiveWorldEpoch = 0;
	bReduced = false;
	bWasCoherent = false;
	AdvanceEpoch();
}

void FAcWaterInteractionFieldV1::Update(
	const FAcWaterFieldGateV1& Gate,
	TConstArrayView<FAcWaterWakeInputV1> Wakes,
	TConstArrayView<FAcWaterRainInputV1> Rains, float Dt)
{
	const bool bEpochEdge = ActiveWorldEpoch != Gate.WorldEpoch ||
		(ActiveSourceEpoch.IsValid() && Gate.SourceEpoch.IsValid() &&
			!(ActiveSourceEpoch == Gate.SourceEpoch));
	if (bEpochEdge || bWasCoherent != Gate.bCoherent || bReduced != Gate.bReducedMotion)
	{
		AdvanceEpoch();
	}
	ActiveWorldEpoch = Gate.WorldEpoch;
	ActiveSourceEpoch = Gate.SourceEpoch;
	bReduced = Gate.bReducedMotion;
	bWasCoherent = Gate.bCoherent;

	for (FAcWaterFieldStampV1& Stamp : Stamps)
	{
		Stamp.RemainingSeconds -= FMath::Max(Dt, 0.0f);
		Stamp.Strength01 = FMath::Clamp(
			Stamp.RemainingSeconds / StampLifetimeSeconds, 0.0f, 1.0f);
	}
	Stamps.RemoveAllSwap([](const FAcWaterFieldStampV1& Stamp)
	{
		return Stamp.RemainingSeconds <= 0.0f;
	});
	if (!Gate.bCoherent)
	{
		return;
	}

	auto UpsertWake = [this](const FAcWaterFieldStampV1& Stamp)
	{
		const int32 Existing = Stamps.IndexOfByPredicate(
			[&Stamp](const FAcWaterFieldStampV1& Candidate)
		{
			return Candidate.Kind == EAcWaterFieldStampKindV1::Wake &&
				Candidate.SourceObjectId == Stamp.SourceObjectId &&
				Candidate.ObjectEpoch == Stamp.ObjectEpoch;
		});
		if (Existing != INDEX_NONE) { Stamps[Existing] = Stamp; }
		else { Stamps.Add(Stamp); }
	};

	// Wakes: player first, then creatures, each under its cap. Reduced motion suppresses wakes.
	// Sort a copy deterministically (player-first, then object id) so the retained set under the
	// caps does not depend on caller input order.
	TArray<FAcWaterWakeInputV1> OrderedWakes(Wakes.GetData(), Wakes.Num());
	OrderedWakes.Sort([](const FAcWaterWakeInputV1& A, const FAcWaterWakeInputV1& B)
	{
		if (A.bPlayer != B.bPlayer) { return A.bPlayer; }
		return A.SourceObjectId < B.SourceObjectId;
	});
	if (!bReduced)
	{
		for (int32 Pass = 0; Pass < 2; ++Pass)
		{
			const bool bPlayerPass = Pass == 0;
			uint32 Count = 0;
			const uint32 Cap = bPlayerPass ? MaxWakePlayerPerFrame : MaxWakeCreaturePerFrame;
			for (const FAcWaterWakeInputV1& Wake : OrderedWakes)
			{
				if (Wake.bPlayer != bPlayerPass) { continue; }
				if (Count >= Cap) { break; }
				++Count;
				FAcWaterFieldStampV1 Stamp;
				Stamp.Kind = EAcWaterFieldStampKindV1::Wake;
				Stamp.BodyId = Wake.BodyId;
				Stamp.CenterAbsoluteCm = Wake.EndAbsoluteCm;
				Stamp.Direction =
					(Wake.EndAbsoluteCm - Wake.StartAbsoluteCm).GetSafeNormal();
				Stamp.RadiusCm = FMath::Clamp(
					Wake.RadiusCm * 1.35f, MinWakeRadiusCm, MaxWakeRadiusCm);
				Stamp.Strength01 = 1.0f;
				Stamp.RemainingSeconds = StampLifetimeSeconds;
				Stamp.bPlayer = Wake.bPlayer;
				Stamp.SourceObjectId = Wake.SourceObjectId;
				Stamp.ObjectEpoch = Wake.ObjectEpoch;
				UpsertWake(Stamp);
			}
		}
	}

	// Rain rings: UAcWaterDomain already applied the exactly-once drain and the frame budget.
	for (const FAcWaterRainInputV1& Rain : Rains)
	{
		const int32 Existing = Stamps.IndexOfByPredicate(
			[&Rain](const FAcWaterFieldStampV1& Candidate)
		{
			return Candidate.Kind == EAcWaterFieldStampKindV1::RainRing &&
				Candidate.ImpactEpoch == Rain.ImpactEpoch &&
				Candidate.ImpactId == Rain.ImpactId;
		});
		if (Existing != INDEX_NONE) { continue; }
		FAcWaterFieldStampV1 Stamp;
		Stamp.Kind = EAcWaterFieldStampKindV1::RainRing;
		Stamp.BodyId = Rain.BodyId;
		Stamp.CenterAbsoluteCm = Rain.CenterAbsoluteCm;
		Stamp.RadiusCm = RainRingRadiusCm;
		Stamp.Strength01 = 1.0f;
		Stamp.RemainingSeconds = StampLifetimeSeconds;
		Stamp.ImpactEpoch = Rain.ImpactEpoch;
		Stamp.ImpactId = Rain.ImpactId;
		Stamps.Add(Stamp);
	}

	// Retain the strongest stamps (player wakes first) within the bound.
	Stamps.Sort([](const FAcWaterFieldStampV1& A, const FAcWaterFieldStampV1& B)
	{
		if (A.bPlayer != B.bPlayer) { return A.bPlayer; }
		if (!FMath::IsNearlyEqual(A.Strength01, B.Strength01))
		{
			return A.Strength01 > B.Strength01;
		}
		return A.SourceObjectId < B.SourceObjectId;
	});
	if (Stamps.Num() > static_cast<int32>(MaxRetainedStamps))
	{
		Stamps.SetNum(MaxRetainedStamps, EAllowShrinking::No);
	}
}

void FAcWaterInteractionFieldV1::GetShaderStamps(TArray<FAcWaterFieldStampV1>& Out) const
{
	Out = Stamps;
	if (Out.Num() > static_cast<int32>(MaxShaderStamps))
	{
		Out.SetNum(MaxShaderStamps, EAllowShrinking::No);
	}
}
