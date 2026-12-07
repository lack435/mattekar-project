#include "AcEnvironmentInteractionDomain.h"

#include "AcBridgeSubsystem.h"
#include "AcBridgeLog.h"
#include "AcFrameContext.h"
#include "Util/AcFrameMath.h"
#include "Util/AcSurfaceMath.h"

namespace
{
	constexpr uint32 MaxCreatureMoversV1 = 64;
	constexpr float MaxUnionRadiusCmV1 = 54400.0f;
	constexpr uint64 MaxSourceFrameGapV1 = 4;
	constexpr double MaxObservationAgeSecondsV1 = 0.125;
	constexpr float MaxSweepDistanceCmV1 = 600.0f;
	constexpr uint64 LeaseRefreshHorizonFramesV1 = 2;
	constexpr float CreatureRadiusCmV1 = 57.5f;
	constexpr float PlayerRadiusCmV1 = 35.0f;
	TAutoConsoleVariable<int32> CVarVerifyLegacySnowParity(
		TEXT("ac.environment.VerifyLegacySnowParity"), 0,
		TEXT("Log live ADR 0029 P1 source-pose/contact-frame parity (0=off, 1=on)."));

	bool SameSourceEpoch(const FPresentationSourceEpochV1& A, const FPresentationSourceEpochV1& B)
	{
		return A == B;
	}

	EAcEnvironmentContactConfidenceV1 MapLegacyConfidence(
		ELegacySnowContactConfidenceV1 Confidence)
	{
		switch (Confidence)
		{
		case ELegacySnowContactConfidenceV1::LegacySourceBone:
			return EAcEnvironmentContactConfidenceV1::LegacySourceBone;
		case ELegacySnowContactConfidenceV1::LegacyNominalFoot:
			return EAcEnvironmentContactConfidenceV1::LegacyNominalFoot;
		default:
			return EAcEnvironmentContactConfidenceV1::Invalid;
		}
	}
}

void UAcEnvironmentInteractionDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	CharacterPresentation = Owner.GetDomain<UAcCharacterPresentationDomain>();
}

void UAcEnvironmentInteractionDomain::Deinitialize()
{
	OnBridgeLost();
	CharacterPresentation = nullptr;
	Subsystem = nullptr;
}

void UAcEnvironmentInteractionDomain::OnBridgeLost()
{
	Leases.Reset();
	PreviousMovers.Reset();
	PreviousLeftFoot.Reset();
	PreviousRightFoot.Reset();
	ContactFrame = {};
	ActiveSourceEpoch = {};
	NextContactGeneration = 1;
	SnowParityCheckedFrameCount = 0;
	SnowParityMismatchFrameCount = 0;
	LastSnowParityLogSourceFrame = 0;
}

uint64 UAcEnvironmentInteractionDomain::AdvanceGeneration(
	const FPresentationSourceEpochV1& SourceEpoch)
{
	if (!SameSourceEpoch(ActiveSourceEpoch, SourceEpoch))
	{
		ActiveSourceEpoch = SourceEpoch;
		NextContactGeneration = 1;
		// Demand survives a world/teleport epoch edge so the first frame can seed contacts.
		// Existing tokens still fail closed because their observed generation no longer matches.
		for (TPair<FName, FLeaseState>& Pair : Leases)
		{
			Pair.Value.LastRefreshGeneration = 0;
		}
		PreviousMovers.Reset();
		PreviousLeftFoot.Reset();
		PreviousRightFoot.Reset();
	}
	const uint64 Result = NextContactGeneration++;
	if (NextContactGeneration == 0)
	{
		UE_LOG(LogAcBridge, Fatal, TEXT("environment contact generation exhausted"));
	}
	return Result;
}

FEnvironmentContactDemandLeaseV1 UAcEnvironmentInteractionDomain::AcquireDemand(
	FName OwnerId, const FEnvironmentContactDemandV1& Demand)
{
	if (OwnerId.IsNone()) { return {}; }
	FLeaseState& State = Leases.FindOrAdd(OwnerId);
	State.Serial = NextLeaseSerial++;
	if (NextLeaseSerial == 0)
	{
		UE_LOG(LogAcBridge, Fatal, TEXT("environment contact lease serial exhausted"));
	}
	State.LastRefreshGeneration = ContactFrame.ContactGeneration;
	State.Demand = Demand;
	return {OwnerId, State.Serial, ContactFrame.ContactGeneration};
}

bool UAcEnvironmentInteractionDomain::RefreshDemand(
	const FEnvironmentContactDemandLeaseV1& Lease,
	const FEnvironmentContactDemandV1& Demand,
	FEnvironmentContactDemandLeaseV1& OutRefreshedLease)
{
	FLeaseState* State = Leases.Find(Lease.OwnerId);
	if (State == nullptr || State->Serial != Lease.LeaseSerial ||
		State->LastRefreshGeneration != Lease.ContactGeneration ||
		Lease.ContactGeneration > ContactFrame.ContactGeneration ||
		ContactFrame.ContactGeneration - Lease.ContactGeneration > LeaseRefreshHorizonFramesV1)
	{
		return false;
	}
	State->LastRefreshGeneration = ContactFrame.ContactGeneration;
	State->Demand = Demand;
	OutRefreshedLease = {Lease.OwnerId, Lease.LeaseSerial, ContactFrame.ContactGeneration};
	return true;
}

bool UAcEnvironmentInteractionDomain::ReleaseDemand(
	const FEnvironmentContactDemandLeaseV1& Lease)
{
	FLeaseState* State = Leases.Find(Lease.OwnerId);
	if (State == nullptr) { return true; }
	if (State->Serial != Lease.LeaseSerial ||
		State->LastRefreshGeneration != Lease.ContactGeneration)
	{
		return false;
	}
	Leases.Remove(Lease.OwnerId);
	return true;
}

FVector UAcEnvironmentInteractionDomain::ObjectAbsoluteCm(const AcObject& Object)
{
	const float WorldX = static_cast<float>((Object.cell_id >> 24) & 0xffu) *
		AcUtil::AcLandblockMeters + Object.origin.x;
	const float WorldY = static_cast<float>((Object.cell_id >> 16) & 0xffu) *
		AcUtil::AcLandblockMeters + Object.origin.y;
	return FVector(WorldX * AcUtil::AcToUe, -WorldY * AcUtil::AcToUe,
		Object.origin.z * AcUtil::AcToUe);
}

void UAcEnvironmentInteractionDomain::PublishInvalid(
	const FAcCoherentPresentationFrameV1& Presentation, bool bIncomplete)
{
	FAcEnvironmentContactFrame Next;
	Next.SourceEpoch = Presentation.SourceEpoch;
	Next.SourceFrameIndex = Presentation.SourceFrameIndex;
	const FPresentationSourceEpochV1 GenerationEpoch = Presentation.SourceEpoch.IsValid()
		? Presentation.SourceEpoch : ActiveSourceEpoch;
	Next.ContactGeneration = AdvanceGeneration(GenerationEpoch);
	Next.bDiscontinuity = true;
	Next.bIncomplete = bIncomplete;
	Next.CapDropCount = CapDropCount;
	Next.ExpiredLeaseCount = ExpiredLeaseCount;
	ContactFrame = MoveTemp(Next);
	PreviousMovers.Reset();
	PreviousLeftFoot.Reset();
	PreviousRightFoot.Reset();
}

void UAcEnvironmentInteractionDomain::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	ObservationClockSeconds += static_cast<double>(FMath::Max(Dt, 0.0f));
	const FAcCoherentPresentationFrameV1& Presentation = Ctx.PresentationFrame();
	if (!Ctx.bInWorld || !Presentation.bCoherent || !Presentation.bObjectTableComplete ||
		!Presentation.SourceEpoch.IsValid())
	{
		PublishInvalid(Presentation,
			Ctx.Frame != nullptr && !Presentation.bObjectTableComplete);
		return;
	}

	FAcEnvironmentContactFrame Next;
	Next.SourceEpoch = Presentation.SourceEpoch;
	Next.SourceFrameIndex = Presentation.SourceFrameIndex;
	Next.ContactGeneration = AdvanceGeneration(Presentation.SourceEpoch);
	Next.bValid = true;

	for (auto It = Leases.CreateIterator(); It; ++It)
	{
		if (Next.ContactGeneration - It.Value().LastRefreshGeneration >
			LeaseRefreshHorizonFramesV1)
		{
			It.RemoveCurrent();
			++ExpiredLeaseCount;
		}
	}

	bool bNeedFeet = false;
	bool bNeedPlayerBody = false;
	bool bNeedCreatures = false;
	float CreatureRadiusCm = 0.0f;
	uint32 CreatureCount = 0;
	for (const TPair<FName, FLeaseState>& Pair : Leases)
	{
		const FEnvironmentContactDemandV1& Demand = Pair.Value.Demand;
		bNeedFeet |= Demand.bPrecisePlayerFeetKnees;
		bNeedPlayerBody |= Demand.bPlayerBodySweep;
		bNeedCreatures |= Demand.bCreatureBodySweeps;
		if (Demand.bCreatureBodySweeps)
		{
			CreatureRadiusCm = FMath::Max(CreatureRadiusCm, Demand.CreatureRadiusCm);
			CreatureCount = FMath::Max(CreatureCount, Demand.CreatureCount);
		}
	}
	CreatureRadiusCm = FMath::Clamp(CreatureRadiusCm, 0.0f, MaxUnionRadiusCmV1);
	CreatureCount = FMath::Min(CreatureCount, MaxCreatureMoversV1);
	Next.RequestedCreatureCount = CreatureCount;

	auto CanSweep = [&Next, this](const FPreviousMover& Previous, uint64 ObjectEpoch,
		const FVector& Current)
	{
		return Previous.ObjectEpoch == ObjectEpoch &&
			Previous.ContactGeneration + 1 == Next.ContactGeneration &&
			Next.SourceFrameIndex > Previous.SourceFrameIndex &&
			Next.SourceFrameIndex - Previous.SourceFrameIndex <= MaxSourceFrameGapV1 &&
			ObservationClockSeconds >= Previous.ObservationSeconds &&
			ObservationClockSeconds - Previous.ObservationSeconds <= MaxObservationAgeSecondsV1 &&
			FVector::Dist(Previous.AbsoluteCm, Current) <= MaxSweepDistanceCmV1;
	};
	auto NewPrevious = [&Next, this](uint64 ObjectEpoch, const FVector& Current)
	{
		FPreviousMover Value;
		Value.ObjectEpoch = ObjectEpoch;
		Value.SourceFrameIndex = Next.SourceFrameIndex;
		Value.ContactGeneration = Next.ContactGeneration;
		Value.ObservationSeconds = ObservationClockSeconds;
		Value.AbsoluteCm = Current;
		return Value;
	};

	const FLegacySnowBoneContactFrameV1* BoneFrame = CharacterPresentation
		? &CharacterPresentation->GetLegacySnowBoneContactFrame() : nullptr;
	if (bNeedFeet && BoneFrame != nullptr && BoneFrame->bValid &&
		SameSourceEpoch(BoneFrame->SourceEpoch, Presentation.SourceEpoch) &&
		BoneFrame->SourceFrameIndex == Presentation.SourceFrameIndex &&
		BoneFrame->ObjectId == Presentation.PlayerGuid)
	{
		auto AddFoot = [&](bool bRight, const FVector& Foot, const FVector& Knee,
			TOptional<FPreviousMover>& Previous)
		{
			FAcEnvironmentFootContactV1 Contact;
			Contact.SourceObjectId = BoneFrame->ObjectId;
			Contact.ObjectEpoch = BoneFrame->ObjectEpoch;
			Contact.FootAbsoluteCm = Foot;
			Contact.KneeAbsoluteCm = Knee;
			Contact.SweepStartAbsoluteCm = Foot;
			Contact.bRight = bRight;
			Contact.Confidence = MapLegacyConfidence(BoneFrame->Confidence);
			if (Previous.IsSet() && CanSweep(Previous.GetValue(), BoneFrame->ObjectEpoch, Foot))
			{
				Contact.SweepStartAbsoluteCm = Previous->AbsoluteCm;
				Contact.bHasSweep = true;
			}
			else if (Previous.IsSet())
			{
				Next.bDiscontinuity = true;
			}
			Previous = NewPrevious(BoneFrame->ObjectEpoch, Foot);
			Next.PlayerFeet.Add(Contact);
		};
		AddFoot(false, BoneFrame->LeftFootAbsoluteCm, BoneFrame->LeftKneeAbsoluteCm,
			PreviousLeftFoot);
		AddFoot(true, BoneFrame->RightFootAbsoluteCm, BoneFrame->RightKneeAbsoluteCm,
			PreviousRightFoot);
	}
	else
	{
		Next.bDiscontinuity |= PreviousLeftFoot.IsSet() || PreviousRightFoot.IsSet();
		PreviousLeftFoot.Reset();
		PreviousRightFoot.Reset();
	}

	TMap<uint32, FPreviousMover> NextPreviousMovers;
	const FAcAnimatedObjectPresentationFrameV1* Player =
		Presentation.FindObject(Presentation.PlayerGuid);
	if ((bNeedFeet || bNeedPlayerBody || bNeedCreatures) && Player != nullptr &&
		Player->Object.cell_id != 0)
	{
		const FVector Position = ObjectAbsoluteCm(Player->Object);
		FAcEnvironmentMoverContactV1 Contact;
		Contact.SourceObjectId = Presentation.PlayerGuid;
		Contact.ObjectEpoch = Player->ObjectEpoch;
		Contact.MoverClass = EAcEnvironmentMoverClassV1::PlayerBody;
		Contact.StartAbsoluteCm = Position;
		Contact.EndAbsoluteCm = Position;
		Contact.RadiusCm = PlayerRadiusCmV1;
		Contact.Confidence = EAcEnvironmentContactConfidenceV1::BodySweep;
		Contact.bSourceMoving = AcSurfaceMath::IsMovingMotionState(
			Player->Object.anim_state, Player->Object.aux_cmds);
		if (const FPreviousMover* Previous = PreviousMovers.Find(Contact.SourceObjectId);
			Previous != nullptr && CanSweep(*Previous, Contact.ObjectEpoch, Position))
		{
			Contact.StartAbsoluteCm = Previous->AbsoluteCm;
			Contact.bHasSweep = true;
			if (Dt > SMALL_NUMBER)
			{
				Contact.VelocityCmPerSecond = (Position - Previous->AbsoluteCm) / Dt;
			}
		}
		else if (PreviousMovers.Contains(Contact.SourceObjectId))
		{
			Next.bDiscontinuity = true;
		}
		Next.Movers.Add(Contact);
		NextPreviousMovers.Add(Contact.SourceObjectId,
			NewPrevious(Contact.ObjectEpoch, Position));
	}

	if (bNeedCreatures && Player != nullptr && CreatureCount > 0)
	{
		const FVector PlayerPosition = ObjectAbsoluteCm(Player->Object);
		struct FCandidate
		{
			const FAcAnimatedObjectPresentationFrameV1* Published = nullptr;
			FVector Position = FVector::ZeroVector;
			double DistanceSquared = 0.0;
		};
		TArray<FCandidate> Candidates;
		for (const FAcAnimatedObjectPresentationFrameV1& Published : Presentation.Objects)
		{
			const AcObject& Object = Published.Object;
			if (Object.object_id == Presentation.PlayerGuid || Object.cell_id == 0 ||
				(Object.flags & AC_OBJ_IS_CREATURE) == 0)
			{
				continue;
			}
			const FVector Position = ObjectAbsoluteCm(Object);
			const double DistanceSquared = FVector::DistSquared2D(PlayerPosition, Position);
			if (DistanceSquared <= FMath::Square(static_cast<double>(CreatureRadiusCm)))
			{
				Candidates.Add({&Published, Position, DistanceSquared});
			}
		}
		Candidates.Sort([](const FCandidate& A, const FCandidate& B)
		{
			if (!FMath::IsNearlyEqual(A.DistanceSquared, B.DistanceSquared))
			{
				return A.DistanceSquared < B.DistanceSquared;
			}
			return A.Published->Object.object_id < B.Published->Object.object_id;
		});
		if (Candidates.Num() > static_cast<int32>(CreatureCount))
		{
			CapDropCount += static_cast<uint64>(Candidates.Num()) - CreatureCount;
			Candidates.SetNum(static_cast<int32>(CreatureCount), EAllowShrinking::No);
		}
		for (const FCandidate& Candidate : Candidates)
		{
			const AcObject& Object = Candidate.Published->Object;
			FAcEnvironmentMoverContactV1 Contact;
			Contact.SourceObjectId = Object.object_id;
			Contact.ObjectEpoch = Candidate.Published->ObjectEpoch;
			Contact.MoverClass = EAcEnvironmentMoverClassV1::CreatureBody;
			Contact.StartAbsoluteCm = Candidate.Position;
			Contact.EndAbsoluteCm = Candidate.Position;
			Contact.RadiusCm = CreatureRadiusCmV1 * FMath::Clamp(Object.scale, 0.5f, 3.0f);
			Contact.Confidence = EAcEnvironmentContactConfidenceV1::BodySweep;
			Contact.bSourceMoving = AcSurfaceMath::IsMovingMotionState(
				Object.anim_state, Object.aux_cmds);
			if (const FPreviousMover* Previous = PreviousMovers.Find(Object.object_id);
				Previous != nullptr && CanSweep(*Previous, Contact.ObjectEpoch, Candidate.Position))
			{
				Contact.StartAbsoluteCm = Previous->AbsoluteCm;
				Contact.bHasSweep = true;
				if (Dt > SMALL_NUMBER)
				{
					Contact.VelocityCmPerSecond =
						(Candidate.Position - Previous->AbsoluteCm) / Dt;
				}
			}
			else if (PreviousMovers.Contains(Object.object_id))
			{
				Next.bDiscontinuity = true;
			}
			Next.Movers.Add(Contact);
			NextPreviousMovers.Add(Object.object_id,
				NewPrevious(Contact.ObjectEpoch, Candidate.Position));
		}
		Next.GrantedCreatureCount = static_cast<uint32>(Candidates.Num());
	}

	for (const TPair<uint32, FPreviousMover>& Pair : PreviousMovers)
	{
		if (!NextPreviousMovers.Contains(Pair.Key))
		{
			if (Pair.Key == Presentation.PlayerGuid)
			{
				Next.bDiscontinuity = true;
			}
			else
			{
				++Next.DroppedMoverCount;
			}
		}
	}
	PreviousMovers = MoveTemp(NextPreviousMovers);
	Next.CapDropCount = CapDropCount;
	Next.ExpiredLeaseCount = ExpiredLeaseCount;
	if (CVarVerifyLegacySnowParity.GetValueOnGameThread() != 0 && bNeedFeet)
	{
		const bool bExpectedFeet = BoneFrame != nullptr && BoneFrame->bValid &&
			SameSourceEpoch(BoneFrame->SourceEpoch, Presentation.SourceEpoch) &&
			BoneFrame->SourceFrameIndex == Presentation.SourceFrameIndex &&
			BoneFrame->ObjectId == Presentation.PlayerGuid;
		bool bMatches = !bExpectedFeet && Next.PlayerFeet.IsEmpty();
		if (bExpectedFeet && Next.PlayerFeet.Num() == 2)
		{
			bMatches = true;
			bool bSawLeft = false;
			bool bSawRight = false;
			for (const FAcEnvironmentFootContactV1& Contact : Next.PlayerFeet)
			{
				bSawRight |= Contact.bRight;
				bSawLeft |= !Contact.bRight;
				const FVector& ExpectedFoot = Contact.bRight
					? BoneFrame->RightFootAbsoluteCm : BoneFrame->LeftFootAbsoluteCm;
				const FVector& ExpectedKnee = Contact.bRight
					? BoneFrame->RightKneeAbsoluteCm : BoneFrame->LeftKneeAbsoluteCm;
				bMatches &= Contact.SourceObjectId == BoneFrame->ObjectId &&
					Contact.ObjectEpoch == BoneFrame->ObjectEpoch &&
					Contact.Confidence == MapLegacyConfidence(BoneFrame->Confidence) &&
					Contact.FootAbsoluteCm.Equals(ExpectedFoot, 0.01) &&
					Contact.KneeAbsoluteCm.Equals(ExpectedKnee, 0.01);
			}
			bMatches &= bSawLeft && bSawRight;
		}
		++SnowParityCheckedFrameCount;
		if (!bMatches)
		{
			++SnowParityMismatchFrameCount;
			UE_LOG(LogAcBridge, Error,
				TEXT("AC_ENVIRONMENT_P1_SNOW_PARITY FAIL source_frame=%llu checked=%llu mismatches=%llu source_valid=%d contacts=%d"),
				Presentation.SourceFrameIndex, SnowParityCheckedFrameCount,
				SnowParityMismatchFrameCount, bExpectedFeet ? 1 : 0, Next.PlayerFeet.Num());
		}
		else if (SnowParityCheckedFrameCount == 1 ||
			Presentation.SourceFrameIndex >= LastSnowParityLogSourceFrame + 60)
		{
			int32 SweepCount = 0;
			for (const FAcEnvironmentFootContactV1& Contact : Next.PlayerFeet)
			{
				SweepCount += Contact.bHasSweep ? 1 : 0;
			}
			LastSnowParityLogSourceFrame = Presentation.SourceFrameIndex;
			UE_LOG(LogAcBridge, Log,
				TEXT("AC_ENVIRONMENT_P1_SNOW_PARITY PASS source_frame=%llu checked=%llu mismatches=%llu source_valid=%d contacts=%d sweeps=%d confidence=%d"),
				Presentation.SourceFrameIndex, SnowParityCheckedFrameCount,
				SnowParityMismatchFrameCount, bExpectedFeet ? 1 : 0,
				Next.PlayerFeet.Num(), SweepCount,
				bExpectedFeet ? static_cast<int32>(BoneFrame->Confidence) :
					static_cast<int32>(ELegacySnowContactConfidenceV1::Invalid));
		}
	}
	ContactFrame = MoveTemp(Next);
}
