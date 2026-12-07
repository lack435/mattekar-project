#include "AcBiomeMesoResolver.h"

#include "AcBiomeDressingArtifact.h" // FAcBiomeDynamicBoundsArtifact and dynamic-bound transform types
#include "AcBridgeLog.h"
#include "AcHoldPacing.h"
#include "Util/AcFrameMath.h" // AcUtil::AcLandblockMeters / AcToUe

#include "Components/HierarchicalInstancedStaticMeshComponent.h"
#include "ProfilingDebugging/CsvProfiler.h"

#include "ac_bridge_protocol.h"

// Meso reconciliation budgets (per tick), moved with the subsystem from AcBiomeDressingDomain.cpp.
static constexpr int32 MaximumDynamicObjectUpdatesPerTick = 128;
static constexpr int32 MaximumMesoVisibilityUpdatesPerTick = 4096;
static constexpr int32 MaximumMesoRegistrationsPerTick = 1;

static constexpr uint32 MaximumUnknownObjectRadiusCm = 2400;
static constexpr int64 MaximumMesoCoordinateMagnitudeCm = 100000000;
static constexpr double MinimumUprightCosine = 0.9999;

static bool AreMesoObjectInputsEqual(
	const FAcBiomeMesoObjectInput& Left, const FAcBiomeMesoObjectInput& Right)
{
	return Left.ObjectId == Right.ObjectId && Left.ObjectEpoch == Right.ObjectEpoch &&
		Left.HomeLandblock == Right.HomeLandblock && Left.Shape == Right.Shape &&
		Left.StartXcm == Right.StartXcm && Left.StartYcm == Right.StartYcm &&
		Left.EndXcm == Right.EndXcm && Left.EndYcm == Right.EndYcm &&
		Left.RadiusCm == Right.RadiusCm && Left.MinimumZcm == Right.MinimumZcm &&
		Left.MaximumZcm == Right.MaximumZcm && Left.bPlayerLocal == Right.bPlayerLocal;
}

static void AddLandblockMooreRing(uint32 Landblock, TSet<uint32>& OutLandblocks)
{
	const int32 CenterX = static_cast<int32>((Landblock >> 8) & 0xFFu);
	const int32 CenterY = static_cast<int32>(Landblock & 0xFFu);
	for (int32 DeltaX = -1; DeltaX <= 1; ++DeltaX)
	{
		for (int32 DeltaY = -1; DeltaY <= 1; ++DeltaY)
		{
			const int32 X = CenterX + DeltaX;
			const int32 Y = CenterY + DeltaY;
			if (X >= 0 && X <= 0xFF && Y >= 0 && Y <= 0xFF)
			{
				OutLandblocks.Add(static_cast<uint32>((X << 8) | Y));
			}
		}
	}
}

void UAcBiomeMesoResolver::ResetMesoState()
{
	MesoCullPlanner.Reset();
	AppliedMesoObjects.Reset();
	ForcedMesoHiddenLandblocks.Reset();
	ActiveMesoSourceEpoch = {};
	ActiveMesoWorldEpoch = 0;
	LastMesoRegistrationAttemptLandblock = 0;
	bMesoObjectSyncPending = false;
}

FAcBiomeMesoCullReadiness UAcBiomeMesoResolver::GetMesoCullReadiness(uint32 Landblock) const
{
	FAcBiomeMesoCullReadiness Result = MesoCullPlanner.GetReadiness(Landblock);
	if (bMesoObjectSyncPending || ForcedMesoHiddenLandblocks.Contains(Landblock))
	{
		Result.Status = EAcBiomeMesoCullReadiness::RevealWithMesoHidden;
	}
	return Result;
}

bool UAcBiomeMesoResolver::BuildMesoObjectObservation(
	const FAcAnimatedObjectPresentationFrameV1& Published, uint32 PlayerGuid,
	uint32 PlayerLandblock, const FAcBiomeDynamicBoundsArtifact* DynamicBounds,
	FObservedMesoObject& OutObservation) const
{
	const AcObject& Object = Published.Object;
	if (Object.object_id == 0 || Object.cell_id == 0 ||
		(Object.flags & AC_OBJ_VISIBLE) == 0)
	{
		return false;
	}
	OutObservation = {};
	OutObservation.ObjectEpoch = Published.ObjectEpoch;
	const uint32 HomeLandblock = (Object.cell_id >> 16) & 0xFFFFu;
	if (Object.object_id == PlayerGuid || (Object.flags & AC_OBJ_IS_PLAYER) != 0)
	{
		return false;
	}
	OutObservation.bPlayerLocal = PlayerLandblock != 0 && HomeLandblock == PlayerLandblock;
	if (HomeLandblock == 0 || !FMath::IsFinite(Object.origin.x) ||
		!FMath::IsFinite(Object.origin.y) || !FMath::IsFinite(Object.origin.z) ||
		!FMath::IsFinite(Object.scale) || Object.scale <= 0.0f)
	{
		OutObservation.ForcedHiddenLandblock = HomeLandblock;
		OutObservation.bForceAllMesoHidden = HomeLandblock == 0;
		return true;
	}
	const double BlockXcm = static_cast<double>((Object.cell_id >> 24) & 0xFFu) *
		AcUtil::AcLandblockMeters * AcUtil::AcToUe;
	const double BlockYcm = static_cast<double>((Object.cell_id >> 16) & 0xFFu) *
		AcUtil::AcLandblockMeters * AcUtil::AcToUe;
	const double WorldXcm = BlockXcm + static_cast<double>(Object.origin.x) * AcUtil::AcToUe;
	const double WorldYcm = BlockYcm + static_cast<double>(Object.origin.y) * AcUtil::AcToUe;
	const double WorldZcm = static_cast<double>(Object.origin.z) * AcUtil::AcToUe;
	if (!FMath::IsFinite(WorldXcm) || !FMath::IsFinite(WorldYcm) ||
		!FMath::IsFinite(WorldZcm) ||
		FMath::Abs(WorldXcm) > MaximumMesoCoordinateMagnitudeCm ||
		FMath::Abs(WorldYcm) > MaximumMesoCoordinateMagnitudeCm ||
		FMath::Abs(WorldZcm) > MaximumMesoCoordinateMagnitudeCm)
	{
		OutObservation.ForcedHiddenLandblock = HomeLandblock;
		return true;
	}
	const int64 RoundedZcm = FMath::RoundToInt64(WorldZcm);
	if (DynamicBounds && Object.setup_id != 0)
	{
		const FString SemanticKey = UAcBiomeDressingDomain::MakeDynamicBoundSemanticKey(Object.setup_id);
		if (const FAcBiomeDynamicBound* Bound =
			DynamicBounds->FindBySemanticKey(SemanticKey))
		{
			FQuat Rotation(Object.rotation.x, Object.rotation.y,
				Object.rotation.z, Object.rotation.w);
			if (!Rotation.ContainsNaN() && Rotation.IsNormalized())
			{
				Rotation.Normalize();
				const FVector Up = Rotation.RotateVector(FVector::UpVector);
				const FVector Forward = Rotation.RotateVector(FVector::ForwardVector);
				FAcBiomeDynamicBoundTransform Transform;
				Transform.WorldXcm = FMath::RoundToInt64(WorldXcm);
				Transform.WorldYcm = FMath::RoundToInt64(WorldYcm);
				Transform.WorldZcm = static_cast<int32>(RoundedZcm);
				Transform.YawRadians = FMath::Atan2(Forward.Y, Forward.X);
				Transform.UniformScale = Object.scale;
				Transform.bUpright = Up.Z >= MinimumUprightCosine;
				FAcBiomeDynamicWorldBound WorldBound;
				FString Error;
				if (Bound->TransformToWorld(Transform,
					MaximumMesoCoordinateMagnitudeCm, WorldBound, Error))
				{
					FAcBiomeMesoObjectInput Input;
					Input.ObjectId = Object.object_id;
					Input.ObjectEpoch = Published.ObjectEpoch;
					Input.HomeLandblock = HomeLandblock;
					Input.Shape = static_cast<EAcBiomeMesoCullShape>(WorldBound.Shape);
					Input.StartXcm = WorldBound.StartXcm;
					Input.StartYcm = WorldBound.StartYcm;
					Input.EndXcm = WorldBound.EndXcm;
					Input.EndYcm = WorldBound.EndYcm;
					Input.RadiusCm = WorldBound.RadiusCm;
					Input.MinimumZcm = WorldBound.MinimumZcm;
					Input.MaximumZcm = WorldBound.MaximumZcm;
					Input.bPlayerLocal = OutObservation.bPlayerLocal;
					OutObservation.PlannerInput = Input;
					return true;
				}
			}
		}
	}
	if (Object.scale > 1.0f ||
		FMath::Abs(WorldXcm) > MaximumMesoCoordinateMagnitudeCm - MaximumUnknownObjectRadiusCm ||
		FMath::Abs(WorldYcm) > MaximumMesoCoordinateMagnitudeCm - MaximumUnknownObjectRadiusCm ||
		RoundedZcm < -MaximumMesoCoordinateMagnitudeCm + MaximumUnknownObjectRadiusCm ||
		RoundedZcm > MaximumMesoCoordinateMagnitudeCm - MaximumUnknownObjectRadiusCm)
	{
		OutObservation.ForcedHiddenLandblock = HomeLandblock;
		return true;
	}
	FAcBiomeMesoObjectInput Input;
	Input.ObjectId = Object.object_id;
	Input.ObjectEpoch = Published.ObjectEpoch;
	Input.HomeLandblock = HomeLandblock;
	Input.Shape = EAcBiomeMesoCullShape::Circle;
	Input.StartXcm = FMath::RoundToInt64(WorldXcm);
	Input.StartYcm = FMath::RoundToInt64(WorldYcm);
	Input.EndXcm = Input.StartXcm;
	Input.EndYcm = Input.StartYcm;
	Input.RadiusCm = MaximumUnknownObjectRadiusCm;
	Input.MinimumZcm = static_cast<int32>(RoundedZcm - MaximumUnknownObjectRadiusCm);
	Input.MaximumZcm = static_cast<int32>(RoundedZcm + MaximumUnknownObjectRadiusCm);
	Input.bPlayerLocal = OutObservation.bPlayerLocal;
	OutObservation.PlannerInput = Input;
	return true;
}

void UAcBiomeMesoResolver::SynchronizeMesoObjects(
	const FAcCoherentPresentationFrameV1& Presentation,
	const FAcBiomeDynamicBoundsArtifact* DynamicBounds)
{
	CSV_SCOPED_TIMING_STAT_EXCLUSIVE(AcBiome_SynchronizeMesoObjects);
	TMap<uint32, FObservedMesoObject> Desired;
	for (const FAcAnimatedObjectPresentationFrameV1& Published : Presentation.Objects)
	{
		FObservedMesoObject Observation;
		if (BuildMesoObjectObservation(Published, Presentation.PlayerGuid,
			Presentation.bHavePlayerLandblock ? Presentation.PlayerLandblock : 0,
			DynamicBounds, Observation))
		{
			Desired.Add(Published.Object.object_id, MoveTemp(Observation));
		}
	}
	auto AreObservationsEqual = [](const FObservedMesoObject& Left,
		const FObservedMesoObject& Right)
	{
		if (Left.ObjectEpoch != Right.ObjectEpoch ||
			Left.bPlayerLocal != Right.bPlayerLocal ||
			Left.PlannerInput.IsSet() != Right.PlannerInput.IsSet())
		{
			return false;
		}
		if (Left.PlannerInput.IsSet() && !AreMesoObjectInputsEqual(
			Left.PlannerInput.GetValue(), Right.PlannerInput.GetValue()))
		{
			return false;
		}
		return Left.bPlannerRejected || Right.bPlannerRejected ||
			(Left.ForcedHiddenLandblock == Right.ForcedHiddenLandblock &&
				Left.bForceAllMesoHidden == Right.bForceAllMesoHidden);
	};
	TSet<uint32> DirtySet;
	for (const TPair<uint32, FObservedMesoObject>& Pair : Desired)
	{
		const FObservedMesoObject* Existing = AppliedMesoObjects.Find(Pair.Key);
		if (!Existing || !AreObservationsEqual(*Existing, Pair.Value))
		{
			DirtySet.Add(Pair.Key);
		}
	}
	for (const TPair<uint32, FObservedMesoObject>& Pair : AppliedMesoObjects)
	{
		if (!Desired.Contains(Pair.Key))
		{
			DirtySet.Add(Pair.Key);
		}
	}
	TArray<uint32> DirtyIds = DirtySet.Array();
	DirtyIds.Sort([&Desired, this](uint32 Left, uint32 Right)
	{
		const FObservedMesoObject* LeftState = Desired.Find(Left);
		if (!LeftState)
		{
			LeftState = AppliedMesoObjects.Find(Left);
		}
		const FObservedMesoObject* RightState = Desired.Find(Right);
		if (!RightState)
		{
			RightState = AppliedMesoObjects.Find(Right);
		}
		const bool bLeftPlayer = LeftState && LeftState->bPlayerLocal;
		const bool bRightPlayer = RightState && RightState->bPlayerLocal;
		return bLeftPlayer != bRightPlayer ? bLeftPlayer : Left < Right;
	});
	const int32 ProcessCount = FMath::Min(DirtyIds.Num(),
		AcHoldPacing::ScaleCount(MaximumDynamicObjectUpdatesPerTick, BudgetScale));
	for (int32 Index = 0; Index < ProcessCount; ++Index)
	{
		const uint32 ObjectId = DirtyIds[Index];
		const FObservedMesoObject* Existing = AppliedMesoObjects.Find(ObjectId);
		const FObservedMesoObject* Next = Desired.Find(ObjectId);
		if (Next && Next->PlannerInput.IsSet())
		{
			FString Error;
			if (!MesoCullPlanner.UpsertObject(
				ActiveMesoWorldEpoch, Next->PlannerInput.GetValue(), Error))
			{
				UE_LOG(LogAcWorldStream, Warning,
					TEXT("[biome] Meso object 0x%08X is fail-hidden: %s"),
					ObjectId, *Error);
				FObservedMesoObject Rejected = *Next;
				Rejected.ForcedHiddenLandblock = Next->PlannerInput->HomeLandblock;
				Rejected.bPlannerRejected = true;
				AppliedMesoObjects.Add(ObjectId, MoveTemp(Rejected));
				continue;
			}
		}
		else if (Existing && Existing->PlannerInput.IsSet())
		{
			if (!MesoCullPlanner.RemoveObject(
				ActiveMesoWorldEpoch, ObjectId, Existing->ObjectEpoch))
			{
				UE_LOG(LogAcWorldStream, Warning,
					TEXT("[biome] stale Meso object 0x%08X could not be removed"), ObjectId);
			}
		}
		if (Next)
		{
			AppliedMesoObjects.Add(ObjectId, *Next);
		}
		else
		{
			AppliedMesoObjects.Remove(ObjectId);
		}
	}
	bMesoObjectSyncPending = ProcessCount != DirtyIds.Num();
	ForcedMesoHiddenLandblocks.Reset();
	for (const TPair<uint32, FObservedMesoObject>& Pair : AppliedMesoObjects)
	{
		if (Pair.Value.ForcedHiddenLandblock != 0)
		{
			AddLandblockMooreRing(
				Pair.Value.ForcedHiddenLandblock, ForcedMesoHiddenLandblocks);
		}
		bMesoObjectSyncPending |= Pair.Value.bForceAllMesoHidden;
	}
}

bool UAcBiomeMesoResolver::RegisterCommittedBlock(
	uint32 Landblock, UAcBiomeDressingDomain::FCommittedBlock& Block)
{
	Block.AppliedCullGeneration = 0;
	Block.PendingCullGeneration = 0;
	Block.PendingCullApplyIndex = INDEX_NONE;
	Block.bMesoRegistrationPending = true;
	SetMesoVisible(Block, false);
	if (ActiveMesoWorldEpoch == 0)
	{
		Block.StreamGeneration = 0;
		return false;
	}
	Block.StreamGeneration = NextMesoStreamGeneration++;
	if (Block.StreamGeneration == 0)
	{
		Block.StreamGeneration = NextMesoStreamGeneration++;
	}
	TArray<FAcBiomeMesoPlacementInput> Placements;
	Placements.Reserve(Block.MesoInstances.Num());
	for (const UAcBiomeDressingDomain::FPendingBlock::FMesoInstance& Instance : Block.MesoInstances)
	{
		Placements.Add(Instance.PlannerInput);
	}
	FString Error;
	if (!MesoCullPlanner.RegisterLandblock(
		ActiveMesoWorldEpoch, Landblock, Block.StreamGeneration, Placements, Error))
	{
		UE_LOG(LogAcWorldStream, Warning,
			TEXT("[biome] landblock 0x%04X Meso registration is fail-hidden: %s"),
			Landblock, *Error);
		Block.StreamGeneration = 0;
		return false;
	}
	Block.bMesoRegistrationPending = false;
	return true;
}

void UAcBiomeMesoResolver::SetMesoVisible(UAcBiomeDressingDomain::FCommittedBlock& Block, bool bVisible)
{
	if (Block.bMesoVisible == bVisible)
	{
		return;
	}
	for (const TWeakObjectPtr<UInstancedStaticMeshComponent>& WeakComponent :
		Block.MesoComponents)
	{
		if (UInstancedStaticMeshComponent* Component = WeakComponent.Get())
		{
			Component->SetVisibility(bVisible, true);
		}
	}
	Block.bMesoVisible = bVisible;
}

void UAcBiomeMesoResolver::UpdateMesoVisibility(
	uint32 PlayerLandblock, TMap<uint32, UAcBiomeDressingDomain::FCommittedBlock>& Blocks)
{
	TArray<uint32> Landblocks;
	Blocks.GetKeys(Landblocks);
	Landblocks.Sort([PlayerLandblock](uint32 Left, uint32 Right)
	{
		const bool bLeftPlayer = Left == PlayerLandblock;
		const bool bRightPlayer = Right == PlayerLandblock;
		return bLeftPlayer != bRightPlayer ? bLeftPlayer : Left < Right;
	});
	int32 Remaining = AcHoldPacing::ScaleCount(MaximumMesoVisibilityUpdatesPerTick, BudgetScale);
	int32 RegistrationsRemaining = AcHoldPacing::ScaleCount(MaximumMesoRegistrationsPerTick, BudgetScale);
	if (RegistrationsRemaining > 0 && !Landblocks.IsEmpty())
	{
		int32 StartIndex = 0;
		const int32 PreviousIndex = Landblocks.Find(LastMesoRegistrationAttemptLandblock);
		if (PreviousIndex != INDEX_NONE)
		{
			StartIndex = (PreviousIndex + 1) % Landblocks.Num();
		}
		for (int32 Offset = 0; Offset < Landblocks.Num(); ++Offset)
		{
			const uint32 Candidate = Landblocks[(StartIndex + Offset) % Landblocks.Num()];
			UAcBiomeDressingDomain::FCommittedBlock& CandidateBlock = Blocks.FindChecked(Candidate);
			if (CandidateBlock.bMesoRegistrationPending)
			{
				LastMesoRegistrationAttemptLandblock = Candidate;
				RegisterCommittedBlock(Candidate, CandidateBlock);
				if (--RegistrationsRemaining <= 0)
				{
					break;
				}
			}
		}
	}
	for (uint32 Landblock : Landblocks)
	{
		UAcBiomeDressingDomain::FCommittedBlock& Block = Blocks.FindChecked(Landblock);
		const FAcBiomeMesoCullReadiness Readiness = GetMesoCullReadiness(Landblock);
		if (Readiness.Status != EAcBiomeMesoCullReadiness::Ready)
		{
			SetMesoVisible(Block, false);
			Block.PendingCullGeneration = 0;
			Block.PendingCullApplyIndex = INDEX_NONE;
			continue;
		}
		if (Block.AppliedCullGeneration == Readiness.CullGeneration)
		{
			SetMesoVisible(Block, true);
			continue;
		}
		if (Block.PendingCullGeneration != Readiness.CullGeneration)
		{
			Block.PendingCullGeneration = Readiness.CullGeneration;
			Block.PendingCullApplyIndex = 0;
			SetMesoVisible(Block, false);
		}
		TSet<UInstancedStaticMeshComponent*> DirtyComponents;
		while (Remaining > 0 &&
			Block.PendingCullApplyIndex < Block.MesoInstances.Num())
		{
			const UAcBiomeDressingDomain::FPendingBlock::FMesoInstance& Instance =
				Block.MesoInstances[Block.PendingCullApplyIndex++];
			if (UInstancedStaticMeshComponent* Component = Instance.Component.Get())
			{
				FTransform Transform = Instance.VisibleTransform;
				if (MesoCullPlanner.IsPlacementCulled(Landblock, Instance.PlannerInput.PlacementKey))
				{
					Transform.SetScale3D(FVector(KINDA_SMALL_NUMBER));
				}
				Component->UpdateInstanceTransform(Instance.InstanceIndex, Transform,
					/*bWorldSpace*/ false, /*bMarkRenderStateDirty*/ false,
					/*bTeleport*/ true);
				DirtyComponents.Add(Component);
			}
			--Remaining;
		}
		for (UInstancedStaticMeshComponent* Component : DirtyComponents)
		{
			Component->MarkRenderStateDirty();
		}
		if (Block.PendingCullApplyIndex == Block.MesoInstances.Num())
		{
			Block.AppliedCullGeneration = Readiness.CullGeneration;
			Block.PendingCullGeneration = 0;
			Block.PendingCullApplyIndex = INDEX_NONE;
			SetMesoVisible(Block, true);
		}
	}
}

void UAcBiomeMesoResolver::BeginWorldIfSourceChanged(
	const FPresentationSourceEpochV1& SourceEpoch,
	TMap<uint32, UAcBiomeDressingDomain::FCommittedBlock>& Blocks)
{
	if (ActiveMesoSourceEpoch == SourceEpoch)
	{
		return;
	}
	ActiveMesoSourceEpoch = SourceEpoch;
	ActiveMesoWorldEpoch = NextMesoWorldEpoch++;
	if (ActiveMesoWorldEpoch == 0)
	{
		ActiveMesoWorldEpoch = NextMesoWorldEpoch++;
	}
	MesoCullPlanner.BeginWorld(ActiveMesoWorldEpoch);
	AppliedMesoObjects.Reset();
	ForcedMesoHiddenLandblocks.Reset();
	bMesoObjectSyncPending = true;
	for (TPair<uint32, UAcBiomeDressingDomain::FCommittedBlock>& Pair : Blocks)
	{
		RegisterCommittedBlock(Pair.Key, Pair.Value);
	}
}

void UAcBiomeMesoResolver::UpdatePresentation(
	bool bPresentationValid,
	const FAcCoherentPresentationFrameV1* Presentation,
	const FAcBiomeDynamicBoundsArtifact* DynamicBounds,
	TMap<uint32, UAcBiomeDressingDomain::FCommittedBlock>& Blocks,
	double InBudgetScale)
{
	BudgetScale = InBudgetScale;
	if (bPresentationValid && Presentation)
	{
		SynchronizeMesoObjects(*Presentation, DynamicBounds);
		MesoCullPlanner.Tick();
		UpdateMesoVisibility(Presentation->bHavePlayerLandblock ?
			Presentation->PlayerLandblock : 0, Blocks);
	}
	else
	{
		bMesoObjectSyncPending = true;
		UpdateMesoVisibility(0, Blocks);
	}
}

void UAcBiomeMesoResolver::StreamOutLandblock(uint32 Landblock, uint64 StreamGeneration)
{
	MesoCullPlanner.StreamOutLandblock(ActiveMesoWorldEpoch, Landblock, StreamGeneration);
}
