#include "AcNativeMotionCapture.h"

#include "AcCore/AcPlayerMovement.h"
#include "AcCore/AcRemoteMovement.h"
#include "AcCore/AcShadowState.h"
#include "Containers/StringConv.h"
#include "HAL/CriticalSection.h"
#include "HAL/PlatformTime.h"
#include "Math/Quat.h"
#include "Misc/ScopeLock.h"

#include <atomic>
#include <vector>

// About 100 MB of rows: ten creatures for half an hour at the native physics rate.
static constexpr int32 MaxNativeCaptureRows = 600000;

static std::atomic<bool> bNativeCaptureRecording{false};
static std::atomic<bool> bNativeLiveView{false};
static FCriticalSection NativeCaptureLock;
static TArray<FString> NativeCaptureRows;
static TArray<FAcNativeMotionRow> NativeLiveRows;
static double NativeCaptureRadiusMeters = 40.0;
static double NativeLiveRadiusMeters = 40.0;
static bool bNativeCaptureTruncated = false;
// Each Start begins a new recording; a frame read before a Stop or restart never lands in another one.
static uint64 NativeCaptureGeneration = 0;

static FVector ToWorldMeters(const AcCore::FObjectPosition& Position)
{
	return FVector(static_cast<double>(Position.CellId >> 24) * 192.0 + Position.Origin.X,
		static_cast<double>((Position.CellId >> 16) & 0xFFu) * 192.0 + Position.Origin.Y, Position.Origin.Z);
}

/** AC objects face their local +Y; rotate it by the pose's quaternion. */
static FVector FacingOf(const AcCore::FObjectPosition& Position)
{
	const AcCore::FQuaternion& Rotation = Position.Rotation;
	const FQuat Quat(Rotation.X, Rotation.Y, Rotation.Z, Rotation.W);
	return Quat.RotateVector(FVector(0.0, 1.0, 0.0)).GetSafeNormal2D();
}

static void SetMovement(FAcNativeMotionRow& Row, const std::optional<AcCore::FMotionMovement>& Movement)
{
	if (Movement)
	{
		Row.bHasMovement = true;
		Row.Style = Movement->Style;
		Row.Forward = Movement->Forward.Command;
		Row.Turn = Movement->Turn.Command;
		Row.Sidestep = Movement->Sidestep.Command;
	}
}

static FAcNativeMotionRow MakePlayerRow(const AcCore::FPlayerMovementSnapshot& Local)
{
	FAcNativeMotionRow Row;
	Row.ObjectId = Local.ObjectId;
	Row.bPlayer = true;
	Row.Simulated = ToWorldMeters(Local.Position);
	Row.Facing = FacingOf(Local.Position);
	Row.Velocity = FVector(Local.Velocity.X, Local.Velocity.Y, Local.Velocity.Z);
	SetMovement(Row, Local.Movement);
	Row.bMoveToActive = Local.bMoveToActive;
	Row.MoveTargetId = Local.MoveToTarget;
	Row.StickyTargetId = Local.StickyTargetId;
	return Row;
}

static FAcNativeMotionRow MakeRemoteRow(const AcCore::FRemoteMotionProbe& Probe, double Now)
{
	FAcNativeMotionRow Row;
	Row.ObjectId = Probe.ObjectId;
	Row.Simulated = ToWorldMeters(Probe.Simulated);
	Row.Facing = FacingOf(Probe.Simulated);
	Row.Velocity = FVector(Probe.Velocity.X, Probe.Velocity.Y, Probe.Velocity.Z);
	if (Probe.LastServer)
	{
		Row.bHasServer = true;
		Row.Server = ToWorldMeters(*Probe.LastServer);
		Row.ServerAgeSeconds = Now - Probe.LastServerTime;
	}
	Row.ServerCount = Probe.ServerPositions;
	Row.Queued = Probe.QueuedPositions;
	SetMovement(Row, Probe.Movement);
	if (Probe.Presented)
	{
		Row.PresentedForward = Probe.Presented->Forward.Command;
		Row.PresentedSidestep = Probe.Presented->Sidestep.Command;
		Row.PresentedTurn = Probe.Presented->Turn.Command;
		Row.PresentedDrawn = FVector2D(Probe.PresentedDrawn.Forward, Probe.PresentedDrawn.Side);
		Row.PresentedClipSpeed = Probe.PresentedClipSpeed;
	}
	Row.Split = AcCore::GetPresentationSplitName(Probe.Split);
	Row.bMoveToActive = Probe.bMoveToActive;
	Row.MoveTargetId = Probe.MoveTargetId;
	if (Probe.MoveToPoint)
	{
		Row.bHasMoveToPoint = true;
		Row.MoveToPoint = ToWorldMeters(*Probe.MoveToPoint);
	}
	Row.StickyTargetId = Probe.StickyTargetId;
	Row.CollisionPush = FVector(Probe.CollisionPush.X, Probe.CollisionPush.Y, 0.0);
	Row.CollisionObjectId = Probe.CollisionObjectId;
	return Row;
}

static FString FormatRow(double WallSeconds, const FAcNativeMotionRow& Row)
{
	const FString Server = Row.bHasServer ? FString::Printf(TEXT("%.3f,%.3f,%.3f,%.3f"), Row.Server.X, Row.Server.Y,
		Row.Server.Z, Row.ServerAgeSeconds) : FString(TEXT(",,,"));
	const FString Movement = Row.bHasMovement ? FString::Printf(TEXT("%X,%X,%X,%X"), Row.Style, Row.Forward, Row.Turn,
		Row.Sidestep) : FString(TEXT(",,,"));
	const FString MoveTo = Row.bHasMoveToPoint ? FString::Printf(TEXT("%.3f,%.3f"), Row.MoveToPoint.X,
		Row.MoveToPoint.Y) : FString(TEXT(","));
	const FString Counts = Row.bPlayer ? FString(TEXT(",")) : FString::Printf(TEXT("%u,%u"), Row.ServerCount, Row.Queued);
	return FString::Printf(TEXT("%.4f,%X,%d,%.3f,%.3f,%.3f,%s,%s,%s,%d,%X,%s,%X,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%X"),
		WallSeconds, Row.ObjectId, Row.bPlayer ? 1 : 0, Row.Simulated.X, Row.Simulated.Y, Row.Simulated.Z, *Server,
		*Counts, *Movement, Row.bMoveToActive ? 1 : 0, Row.MoveTargetId, *MoveTo, Row.StickyTargetId, Row.Velocity.X,
		Row.Velocity.Y, Row.Facing.X, Row.Facing.Y, Row.CollisionPush.X, Row.CollisionPush.Y, Row.CollisionObjectId);
}

static FString FormatPresented(const FAcNativeMotionRow& Row)
{
	const FString Presented = Row.PresentedForward ? FString::Printf(TEXT(",%X,%X,%X,%.2f,%.2f,%.2f"),
		Row.PresentedForward, Row.PresentedSidestep, Row.PresentedTurn, Row.PresentedDrawn.X, Row.PresentedDrawn.Y,
		Row.PresentedClipSpeed) : FString(TEXT(",,,,,,"));
	return Presented + TEXT(",") + ANSI_TO_TCHAR(Row.Split);
}

// The local player's columns after the shared ones: sample, its physics, then the server packet's stamps (blank on a
// frame row, and on every creature row).
static const TCHAR* const RemoteExtraColumns = TEXT(",,,,,,,,,,,,,,,,,");
// The server message columns after those: blank except on a creature's message row.
static const TCHAR* const NoMessageColumns = TEXT(",,,,,,,,,,,,,,,,,,");

/** A creature's movement message: what it asked the client simulation to do. */
static FString FormatMessageColumns(const TCHAR* Kind, const AcCore::FMovementUpdate* Update)
{
	if (!Update)
	{
		return FString::Printf(TEXT(",%s,,,,,,,,,,,,,,,,,"), Kind);
	}
	const AcCore::FMovementData& Data = Update->Movement;
	if (const AcCore::FMoveToMotion* Move = std::get_if<AcCore::FMoveToMotion>(&Data.Motion))
	{
		const FString Destination = Move->TargetObjectId
			? FString(TEXT(",,,,"))
			: FString::Printf(TEXT("%08X,%.3f,%.3f,%.3f,"), Move->CellId, Move->Origin.X, Move->Origin.Y, Move->Origin.Z);
		return FString::Printf(TEXT(",%s,%s,%X,%X,%.3f,%.3f,%.3f,%.3f,%.3f,,,,%u,%s%.3f"), Kind,
			Move->TargetObjectId ? TEXT("move_to_object") : TEXT("move_to_position"),
			Move->TargetObjectId.value_or(0u), Move->Flags, Move->DistanceToObject, Move->MinimumDistance,
			Move->FailDistance, Move->Speed, Move->RunRate, static_cast<uint32>(Update->MovementTimestamp), *Destination,
			Move->DesiredHeading);
	}
	if (const AcCore::FTurnToMotion* Turn = std::get_if<AcCore::FTurnToMotion>(&Data.Motion))
	{
		return FString::Printf(TEXT(",%s,%s,%X,%X,,,,%.3f,,,,,%u,,,,,%.3f"), Kind,
			Turn->Target ? TEXT("turn_to_object") : TEXT("turn_to_heading"), Turn->Target ? Turn->Target->ObjectId : 0u,
			Turn->Flags, Turn->Speed, static_cast<uint32>(Update->MovementTimestamp),
			Turn->Target ? Turn->Target->FallbackHeading : Turn->DesiredHeading);
	}
	const AcCore::FInterpretedMotionState& State = std::get<AcCore::FInterpretedMotionState>(Data.Motion);
	return FString::Printf(TEXT(",%s,interpreted,,%X,,,,%.3f,,%X,%X,%X,%u,,,,,"), Kind, State.WireFlags, State.ForwardSpeed,
		State.StickyTargetId.value_or(0u), static_cast<uint32>(State.ForwardCommandIndex),
		static_cast<uint32>(State.TurnCommandIndex), static_cast<uint32>(Update->MovementTimestamp));
}

static FString FormatPlayerPhysics(const AcCore::FPlayerMovementSnapshot& Local)
{
	FString Contact = TEXT(",,");
	if (Local.Contact)
	{
		const AcCore::FDatVector& Normal = Local.Contact->Plane.Normal;
		Contact = FString::Printf(TEXT("%.6f,%.6f,%.6f"), Normal.X, Normal.Y, Normal.Z);
	}
	return FString::Printf(TEXT("%.4f,%d,%d,%u,%s,%d,%u,%.4f"), Local.Velocity.Z, Local.bGrounded ? 1 : 0,
		Local.bWalkable ? 1 : 0, Local.ForceCorrections, *Contact, Local.bServerControlled ? 1 : 0, Local.ServerTakeovers,
		Local.LastServerDistance);
}

void AcNativeMotionCapture::Start(double RadiusMeters)
{
	FScopeLock Lock(&NativeCaptureLock);
	NativeCaptureRows.Reset();
	NativeCaptureRadiusMeters = RadiusMeters > 0.0 ? RadiusMeters : 40.0;
	bNativeCaptureTruncated = false;
	++NativeCaptureGeneration;
	bNativeCaptureRecording.store(true);
}

TArray<FString> AcNativeMotionCapture::Stop(bool& bOutTruncated)
{
	FScopeLock Lock(&NativeCaptureLock);
	bNativeCaptureRecording.store(false);
	++NativeCaptureGeneration;
	bOutTruncated = bNativeCaptureTruncated;
	return MoveTemp(NativeCaptureRows);
}

const TCHAR* AcNativeMotionCapture::GetHeader()
{
	return TEXT("wall_s,object_id,is_player,sim_x,sim_y,sim_z,server_x,server_y,server_z,server_age_s,server_count,")
		TEXT("queued,style,forward,turn,sidestep,moveto_active,move_target,moveto_x,moveto_y,sticky_target,vel_x,vel_y,")
		TEXT("facing_x,facing_y,collide_push_x,collide_push_y,collide_object,sample,vel_z,grounded,walkable,forces,")
		TEXT("normal_x,normal_y,normal_z,server_controlled,takeovers,server_distance,server_cell,position_stamp,")
		TEXT("teleport_stamp,force_stamp,server_contact,autonomous,msg_kind,msg_move_type,msg_target,msg_flags,")
		TEXT("msg_distance,msg_min_distance,msg_fail_distance,msg_speed,msg_run_rate,msg_sticky,msg_forward,msg_turn,")
		TEXT("msg_movement_stamp,msg_cell,msg_origin_x,msg_origin_y,msg_origin_z,msg_heading,presented_forward,")
		TEXT("presented_sidestep,presented_turn,presented_drawn_forward,presented_drawn_side,presented_clip_speed,split");
}

void AcNativeMotionCapture::SetLiveView(bool bEnabled, double RadiusMeters)
{
	FScopeLock Lock(&NativeCaptureLock);
	NativeLiveRadiusMeters = RadiusMeters > 0.0 ? RadiusMeters : 40.0;
	NativeLiveRows.Reset();
	bNativeLiveView.store(bEnabled);
}

TArray<FAcNativeMotionRow> AcNativeMotionCapture::CopyLiveView()
{
	FScopeLock Lock(&NativeCaptureLock);
	return NativeLiveRows;
}

void AcNativeMotionCapture::CaptureFrame(const AcCore::FPlayerMovement& Player, const AcCore::FRemoteMovement& Remote,
	double Now)
{
	const bool bRecording = bNativeCaptureRecording.load(std::memory_order_relaxed);
	const bool bLive = bNativeLiveView.load(std::memory_order_relaxed);
	if (!bRecording && !bLive)
	{
		return;
	}
	uint64 Generation = 0;
	double RadiusMeters = 0.0;
	{
		FScopeLock Lock(&NativeCaptureLock);
		Generation = NativeCaptureGeneration;
		RadiusMeters = FMath::Max(bRecording ? NativeCaptureRadiusMeters : 0.0, bLive ? NativeLiveRadiusMeters : 0.0);
	}
	const double WallSeconds = FPlatformTime::Seconds();
	const AcCore::FPlayerMovementSnapshot Local = Player.GetSnapshot();
	std::vector<AcCore::FRemoteMotionProbe> Probes;
	Remote.CollectMotionProbes(Probes);
	const FString PlayerExtraColumns = bRecording
		? FString::Printf(TEXT(",frame,%s,,,,,,"), *FormatPlayerPhysics(Local)) : FString();

	TArray<FAcNativeMotionRow> Rows;
	Rows.Reserve(static_cast<int32>(Probes.size()) + 1);
	Rows.Add(MakePlayerRow(Local));
	for (const AcCore::FRemoteMotionProbe& Probe : Probes)
	{
		if (!Probe.bCreature || Probe.ObjectId == Local.ObjectId)
		{
			continue;
		}
		FAcNativeMotionRow Row = MakeRemoteRow(Probe, Now);
		if (FVector::DistSquared(Row.Simulated, Rows[0].Simulated) <= RadiusMeters * RadiusMeters)
		{
			Rows.Add(MoveTemp(Row));
		}
	}

	FScopeLock Lock(&NativeCaptureLock);
	if (bNativeLiveView.load())
	{
		// Rows were gathered out to the larger of the two radii; the view keeps its own.
		const double LiveRadiusSquared = NativeLiveRadiusMeters * NativeLiveRadiusMeters;
		NativeLiveRows.Reset(Rows.Num());
		for (const FAcNativeMotionRow& Row : Rows)
		{
			if (Row.bPlayer || FVector::DistSquared(Row.Simulated, Rows[0].Simulated) <= LiveRadiusSquared)
			{
				NativeLiveRows.Add(Row);
			}
		}
	}
	if (!bNativeCaptureRecording.load() || Generation != NativeCaptureGeneration)
	{
		return; // not recording, or stopped or restarted while this frame was read
	}
	const double CaptureRadiusSquared = NativeCaptureRadiusMeters * NativeCaptureRadiusMeters;
	for (const FAcNativeMotionRow& Row : Rows)
	{
		if (NativeCaptureRows.Num() >= MaxNativeCaptureRows)
		{
			bNativeCaptureTruncated = true;
			return;
		}
		if (Row.bPlayer || FVector::DistSquared(Row.Simulated, Rows[0].Simulated) <= CaptureRadiusSquared)
		{
			NativeCaptureRows.Add(FormatRow(WallSeconds, Row) + (Row.bPlayer ? *PlayerExtraColumns : RemoteExtraColumns) +
				NoMessageColumns + FormatPresented(Row));
		}
	}
}

void AcNativeMotionCapture::CaptureLocalPosition(const AcCore::FPlayerMovement& Player,
	const AcCore::FInboundMessage& Message, uint32 PlayerId, bool bBefore)
{
	if (!bNativeCaptureRecording.load(std::memory_order_relaxed) || !PlayerId || Message.ObjectId != PlayerId)
	{
		return;
	}
	const AcCore::FPositionPack* Packet = nullptr;
	const AcCore::FMovementUpdate* Motion = nullptr;
	if (const AcCore::FUpdatePosition* Position = std::get_if<AcCore::FUpdatePosition>(&Message.Payload))
	{
		Packet = &Position->Position;
	}
	else if (const AcCore::FUpdatePositionAndMovement* Combined =
		std::get_if<AcCore::FUpdatePositionAndMovement>(&Message.Payload))
	{
		Packet = &Combined->Position;
		Motion = &Combined->Update;
	}
	else if (const AcCore::FUpdateMotion* MotionOnly = std::get_if<AcCore::FUpdateMotion>(&Message.Payload))
	{
		Motion = &MotionOnly->Update;
	}
	if (!Packet && !Motion)
	{
		return;
	}
	uint64 Generation = 0;
	{
		FScopeLock Lock(&NativeCaptureLock);
		Generation = NativeCaptureGeneration;
	}
	const double WallSeconds = FPlatformTime::Seconds();
	const AcCore::FPlayerMovementSnapshot Local = Player.GetSnapshot();
	FAcNativeMotionRow Row = MakePlayerRow(Local);
	// A motion-only row has no server position; its position_stamp column holds the movement stamp.
	FString StampColumns = Motion ? FString::Printf(TEXT(",%u,,,"), static_cast<uint32>(Motion->MovementTimestamp)) : FString(TEXT(",,,,"));
	if (Packet)
	{
		Row.bHasServer = true;
		Row.Server = ToWorldMeters({Packet->CellId, Packet->Origin, Packet->Rotation});
		StampColumns = FString::Printf(TEXT("%X,%u,%u,%u,%d"), Packet->CellId,
			static_cast<uint32>(Packet->PositionTimestamp), static_cast<uint32>(Packet->TeleportTimestamp),
			static_cast<uint32>(Packet->ForcePositionTimestamp), Packet->bHasContact ? 1 : 0);
	}
	const TCHAR* Sample = Packet ? (bBefore ? TEXT("before") : TEXT("after"))
		: (bBefore ? TEXT("motion_before") : TEXT("motion_after"));
	const FString Autonomous = Motion ? FString::Printf(TEXT("%u"), static_cast<uint32>(Motion->AutonomousMovement)) : FString();
	const FString Line = FormatRow(WallSeconds, Row) + FString::Printf(TEXT(",%s,%s,%s,%s"), Sample,
		*FormatPlayerPhysics(Local), *StampColumns, *Autonomous) +
		(Motion ? FormatMessageColumns(Packet ? TEXT("position_and_motion") : TEXT("motion"), Motion) : FString(NoMessageColumns)) +
		FormatPresented(Row);
	FScopeLock Lock(&NativeCaptureLock);
	if (!bNativeCaptureRecording.load() || Generation != NativeCaptureGeneration)
	{
		return; // stopped or restarted while this packet was read
	}
	if (NativeCaptureRows.Num() >= MaxNativeCaptureRows)
	{
		bNativeCaptureTruncated = true;
		return;
	}
	NativeCaptureRows.Add(Line);
}

void AcNativeMotionCapture::CaptureRemoteMessage(const AcCore::FPlayerMovement& Player,
	const AcCore::FRemoteMovement& Remote, const AcCore::FInboundMessage& Message, uint32 PlayerId, bool bBefore, double Now,
	uint64& InOutGeneration)
{
	if (bBefore)
	{
		InOutGeneration = 0;
	}
	if (!bNativeCaptureRecording.load(std::memory_order_relaxed) || Message.ObjectId == PlayerId)
	{
		return;
	}
	const TCHAR* Kind = nullptr;
	const AcCore::FMovementUpdate* Update = nullptr;
	if (std::holds_alternative<AcCore::FUpdatePosition>(Message.Payload))
	{
		Kind = TEXT("position");
	}
	else if (const AcCore::FUpdatePositionAndMovement* Combined =
		std::get_if<AcCore::FUpdatePositionAndMovement>(&Message.Payload))
	{
		Kind = TEXT("position_and_motion");
		Update = &Combined->Update;
	}
	else if (const AcCore::FUpdateMotion* MotionOnly = std::get_if<AcCore::FUpdateMotion>(&Message.Payload))
	{
		Kind = TEXT("motion");
		Update = &MotionOnly->Update;
	}
	if (!Kind)
	{
		return;
	}
	double RadiusMeters = 0.0;
	{
		FScopeLock Lock(&NativeCaptureLock);
		if (bBefore)
		{
			InOutGeneration = NativeCaptureGeneration; // the after row joins only the capture that took the before row
		}
		RadiusMeters = NativeCaptureRadiusMeters;
	}
	const uint64 Generation = InOutGeneration;
	if (!Generation)
	{
		return;
	}
	std::vector<AcCore::FRemoteMotionProbe> Probes;
	Remote.CollectMotionProbes(Probes);
	const AcCore::FRemoteMotionProbe* Probe = nullptr;
	for (const AcCore::FRemoteMotionProbe& Candidate : Probes)
	{
		if (Candidate.ObjectId == Message.ObjectId)
		{
			Probe = &Candidate;
			break;
		}
	}
	if (!Probe || !Probe->bCreature)
	{
		return;
	}
	const double WallSeconds = FPlatformTime::Seconds();
	const FAcNativeMotionRow Row = MakeRemoteRow(*Probe, Now);
	if (FVector::DistSquared(Row.Simulated, ToWorldMeters(Player.GetSnapshot().Position)) > RadiusMeters * RadiusMeters)
	{
		return;
	}
	const FString Line = FormatRow(WallSeconds, Row) + FString::Printf(TEXT(",%s,,,,,,,,,,,,,,,,"),
		bBefore ? TEXT("remote_before") : TEXT("remote_after")) + FormatMessageColumns(Kind, Update) +
		FormatPresented(Row);
	FScopeLock Lock(&NativeCaptureLock);
	if (!bNativeCaptureRecording.load() || Generation != NativeCaptureGeneration)
	{
		return; // stopped or restarted while this message was read
	}
	if (NativeCaptureRows.Num() >= MaxNativeCaptureRows)
	{
		bNativeCaptureTruncated = true;
		return;
	}
	NativeCaptureRows.Add(Line);
}
