#include "AcNativeSessionWorker.h"

#include "AcCore/AcCombatGameplay.h"
#include "AcNativeSession.h"
#include "Misc/ScopeLock.h"

static FVector NativeViewerLandblockMeters(uint32 Cell)
{
	constexpr double MetersPerLandblock = 192.0;
	return FVector((Cell >> 24) * MetersPerLandblock, ((Cell >> 16) & 0xffu) * MetersPerLandblock, 0.0);
}

static FVector NativeViewerAbsoluteLocation(uint32 Cell, const FVector& Origin)
{
	constexpr double CentimetersPerMeter = 100.0;
	const FVector Meters = NativeViewerLandblockMeters(Cell) + Origin;
	return FVector(Meters.X, -Meters.Y, Meters.Z) * CentimetersPerMeter;
}

static AcCore::FTransitionPosition NativeViewerCellPosition(uint32 Cell, const FVector& AbsoluteLocation)
{
	constexpr double CentimetersPerMeter = 100.0;
	const FVector Origin = FVector(AbsoluteLocation.X, -AbsoluteLocation.Y, AbsoluteLocation.Z) /
		CentimetersPerMeter - NativeViewerLandblockMeters(Cell);
	return {Cell, {static_cast<float>(Origin.X), static_cast<float>(Origin.Y), static_cast<float>(Origin.Z)}};
}

static FTransform NativeViewerPlayerPose(const AcCore::FObjectPosition& Position)
{
	const AcCore::FQuaternion& Rotation = Position.Rotation;
	return FTransform(FQuat(Rotation.X, -Rotation.Y, Rotation.Z, -Rotation.W),
		NativeViewerAbsoluteLocation(Position.CellId, FVector(Position.Origin.X, Position.Origin.Y, Position.Origin.Z)));
}

static FAcOriginalViewEyeTarget FollowNativePlayer(FAcOriginalViewFollow& Follow,
	const FAcNativeViewerControls& Controls, const AcCore::FPlayerMovementSnapshot& Movement,
	const TOptional<FVector>& CombatTarget, double PhysicsSeconds)
{
	const FTransform PlayerPose = NativeViewerPlayerPose(Movement.Position);
	const float Yaw = PlayerPose.Rotator().Yaw + Controls.HeadingOffset;
	const bool bInHead = Controls.View == EAcCameraView::FirstPerson;
	const bool bTemporary = Controls.View == EAcCameraView::LookDown || Controls.View == EAcCameraView::Map;
	FVector2f Slope = FVector2f::ZeroVector;
	if (!Controls.bAlignToSlope)
	{
		Follow.ResetSlope();
	}
	else if (!bTemporary && !CombatTarget && (bInHead || AcOriginalView::AlignFollowOffsetToSlope(Controls.Offset)))
	{
		TOptional<FVector> Normal;
		if (Movement.bGrounded && Movement.Contact)
		{
			const AcCore::FDatVector& Contact = Movement.Contact->Plane.Normal;
			Normal = FVector(Contact.X, -Contact.Y, Contact.Z);
		}
		Slope = Follow.GetSlopeOffset(FVector(Movement.Velocity.X, -Movement.Velocity.Y, Movement.Velocity.Z),
			Normal, Yaw, PhysicsSeconds);
	}
	const FRotator Aim(Controls.AimPitch + Slope.Y, Yaw + Slope.X, 0.0);
	FAcOriginalViewEyeTarget Target = AcOriginalView::MakeEyeTarget(PlayerPose.GetLocation(), Aim, Controls.Offset,
		Controls.View, CombatTarget);
	Target.Sought = Follow.Update(Target.Sought, PhysicsSeconds, Controls.Stiffness);
	return Target;
}

void FAcNativeSession::SetViewer(uint64 WorldEntrySequence, uint16 TeleportStamp, uint32 ViewGeneration,
	const FAcNativeViewerControls* Controls, uint64 RequestFrame)
{
	if (Worker)
	{
		Worker->SetViewer(WorldEntrySequence, TeleportStamp, ViewGeneration, Controls, RequestFrame);
	}
}

void FAcNativeSessionWorker::SetViewer(uint64 WorldEntrySequence, uint16 TeleportStamp, uint32 ViewGeneration,
	const FAcNativeViewerControls* Controls, uint64 RequestFrame)
{
	FScopeLock Lock(&UpdateMutex);
	if (Update.Phase != EAcNativeSessionPhase::InWorld || Update.WorldEntrySequence != WorldEntrySequence)
	{
		return;
	}
	if (!Controls)
	{
		RequestedViewer.Reset();
	}
	else if (MovementSnapshot.ObjectId && MovementSnapshot.TeleportStamp == TeleportStamp)
	{
		RequestedViewer = FViewerRequest{{WorldEntrySequence, TeleportStamp, ViewGeneration}, *Controls, RequestFrame};
	}
}

TOptional<FVector> FAcNativeSessionWorker::FindCombatCameraTargetLocked(
	const std::vector<AcCore::FRemoteMovementSnapshot>& RemoteSnapshot) const
{
	if (!SelectedObjectId || !IsPlayerOptionEnabled(AC_PLAYER_OPTION_KEEP_TARGET_IN_VIEW))
	{
		return {};
	}
	const AcCore::ECombatMode Mode = AcCore::GetPlayerCombatMode(WorldState);
	if (Mode != AcCore::ECombatMode::Melee && Mode != AcCore::ECombatMode::Missile)
	{
		return {};
	}
	const uint32 TargetId = AcCore::ResolveCombatTarget(WorldState, SelectedObjectId);
	const auto& Objects = WorldState.GetObjects();
	const auto Target = Objects.find(TargetId);
	if (Target == Objects.end())
	{
		return {};
	}
	const AcCore::FPhysicsDesc& Physics = Target->second.Description.Physics;
	if (AcGetNativePlacementGate(Physics) != EAcNativeFrameGate::Ready)
	{
		return {};
	}
	const AcCore::FRemoteMovementSnapshot* Predicted =
		AcFindNativeRemotePrediction(&RemoteSnapshot, TargetId, Physics.Timestamps[8]);
	if (Predicted && (Predicted->bPlacementParked || !Predicted->Position.CellId))
	{
		return {};
	}
	const AcCore::FObjectPosition& Position = Predicted ? Predicted->Position : Physics.Position;
	const FVector Origin(Position.Origin.X, Position.Origin.Y, Position.Origin.Z);
	const AcCore::FQuaternion& Rotation = Position.Rotation;
	const FQuat TargetRotation(Rotation.X, -Rotation.Y, Rotation.Z, -Rotation.W);
	constexpr double TargetOffsetCm = 50.0;
	return NativeViewerAbsoluteLocation(Position.CellId, Origin) + TargetRotation.RotateVector(FVector(0.0, 0.0, TargetOffsetCm));
}

TOptional<FAcNativeViewerPose> FAcNativeSessionWorker::ResolveViewer(const AcCore::FPlayerMovementSnapshot& Movement,
	const std::vector<AcCore::FRemoteMovementSnapshot>& RemoteSnapshot, double PhysicsSeconds)
{
	TOptional<FViewerRequest> Request;
	TOptional<FVector> CombatTarget;
	const bool bHavePlayer = Movement.ObjectId && Movement.Position.CellId;
	{
		FScopeLock Lock(&UpdateMutex);
		if (RequestedViewer && Update.WorldEntrySequence == RequestedViewer->Source.WorldEntrySequence &&
			((bHavePlayer && Movement.TeleportStamp == RequestedViewer->Source.TeleportStamp) ||
				(ActiveViewerFollow && ActiveViewerFollow.GetValue() == RequestedViewer->Source)))
		{
			Request = RequestedViewer;
			if (bHavePlayer && Request->Controls.View == EAcCameraView::Follow)
			{
				CombatTarget = FindCombatCameraTargetLocked(RemoteSnapshot);
			}
		}
	}
	if (!Request)
	{
		ViewerFollow.Reset();
		ActiveViewerFollow.Reset();
		return {};
	}
	if (!bHavePlayer)
	{
		return {};
	}

	const bool bCurrentRequest = Request->Source.TeleportStamp == Movement.TeleportStamp;
	const bool bContinuesAfterTeleport = ActiveViewerFollow &&
		ActiveViewerFollow->WorldEntrySequence == Request->Source.WorldEntrySequence &&
		ActiveViewerFollow->TeleportStamp != Movement.TeleportStamp;
	const bool bContinueFollow = ActiveViewerFollow &&
		(ActiveViewerFollow.GetValue() == Request->Source || bContinuesAfterTeleport);
	if (!bContinueFollow)
	{
		ViewerFollow.Reset();
	}
	const bool bResetPosition = bContinueFollow && AppliedViewerResetSequence != Movement.ViewerResetSequence;
	AppliedViewerResetSequence = Movement.ViewerResetSequence;
	if (bCurrentRequest)
	{
		ActiveViewerFollow = Request->Source;
	}
	if (bResetPosition)
	{
		const FTransform Seed = NativeViewerPlayerPose(Movement.ViewerResetPosition);
		ViewerFollow.ResetPosition(Seed);
		// The position message seeds the viewer. The next physics update does the first blend.
		if (bCurrentRequest)
		{
			return FAcNativeViewerPose{Seed, 0, Request->Source.ViewGeneration, Request->RequestFrame,
				Request->Controls.View};
		}
		return {};
	}

	const FAcOriginalViewEyeTarget Target = FollowNativePlayer(ViewerFollow, Request->Controls, Movement,
		CombatTarget, PhysicsSeconds);

	// The transport thread advances the resident DAT world. Use that same step's player pose and
	// last realized eye for the next chase update, then publish the new eye with the player.
	const uint32 Cell = Movement.Position.CellId;
	const std::optional<AcCore::FTransitionPosition> Position = PlayerMovement.ResolveViewer(
		NativeViewerCellPosition(Cell, Target.Pivot), NativeViewerCellPosition(Cell, Target.Sought.GetLocation()));
	FAcNativeViewerPose Result{Target.Sought, 0, Request->Source.ViewGeneration, Request->RequestFrame, Request->Controls.View};
	if (Position && Position->CellId)
	{
		Result.Cell = Position->CellId;
		Result.Realized.SetLocation(NativeViewerAbsoluteLocation(Position->CellId,
			FVector(Position->Origin.X, Position->Origin.Y, Position->Origin.Z)));
		ViewerFollow.SetRealizedPose(Result.Realized);
	}
	else
	{
		// With no viewer cell, retail resets both poses to the player and keeps the update clock.
		Result.Realized = NativeViewerPlayerPose(Movement.Position);
		ViewerFollow.ResetPosition(Result.Realized);
	}
	// Keep advancing with the admitted controls while the renderer learns the
	// destination stamp. Only publish after it requests the current epoch.
	if (!bCurrentRequest)
	{
		return {};
	}
	return Result;
}
