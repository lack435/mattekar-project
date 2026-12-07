#include "AcNativeCreatureDeath.h"

#include "AcCore/AcInboundMessages.h"
#include "AcCore/AcRemoteMovement.h"
#include "AcCore/AcShadowState.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector.h"

static constexpr uint32 CorpseDescriptionFlag = 0x2000u;
static constexpr double CorpseArrivalWindow = 3.0;
static constexpr double TerminalFrameGrace = 0.15;
static constexpr float MaximumCorpseOffsetSquared = 1.5f * 1.5f;

static bool IsDeathMotion(const AcCore::FRemoteMovementSnapshot& Motion)
{
	return Motion.Cursor && Motion.Cursor->Command == AcCore::MotionCommand::Dead &&
		!Motion.Cursor->bCyclic && Motion.Cursor->Clip.AnimationId &&
		FMath::IsFinite(Motion.Cursor->Clip.FrameRate) && Motion.Cursor->Clip.FrameRate != 0.0f &&
		FMath::IsFinite(Motion.Cursor->Frame) && Motion.Cursor->Clip.LowFrame >= 0 &&
		Motion.Cursor->Clip.HighFrame >= Motion.Cursor->Clip.LowFrame && Motion.Position.CellId;
}

static double DeathMotionElapsed(const AcCore::FMotionCursor& Cursor)
{
	const AcCore::FDatMotionClip& Clip = Cursor.Clip;
	const double First = Clip.FrameRate > 0.0f ? Clip.LowFrame : Clip.HighFrame + 1.0;
	return FMath::Abs(Cursor.Frame - First) / FMath::Abs(Clip.FrameRate);
}

static bool MatchesCorpse(const AcCore::FCreateObject& Corpse, const AcObject& Body,
	double CorpseTime, double ClipStart)
{
	const AcCore::FObjectPosition& Position = Corpse.Physics.Position;
	return (Body.flags & (AC_OBJ_VISIBLE | AC_OBJ_NODRAW)) == AC_OBJ_VISIBLE &&
		Position.CellId == Body.cell_id && Corpse.Physics.SetupId == Body.setup_id &&
		CorpseTime >= ClipStart - 0.15 &&
		FVector3f::DistSquared(FVector3f(Position.Origin.X, Position.Origin.Y, Position.Origin.Z),
			FVector3f(Body.origin.x, Body.origin.y, Body.origin.z)) <= MaximumCorpseOffsetSquared;
}

static void ApplyRootPose(AcObject& Body, const AcCore::FObjectPosition& Pose)
{
	Body.cell_id = Pose.CellId;
	Body.origin = {Pose.Origin.X, Pose.Origin.Y, Pose.Origin.Z};
	Body.rotation = {Pose.Rotation.W, Pose.Rotation.X, Pose.Rotation.Y, Pose.Rotation.Z};
}

void FAcNativeCreatureDeath::Observe(const AcCore::FShadowState& World, const AcCore::FInboundMessage& Message,
	std::optional<AcCore::FRemoteCreatureDeathSnapshot> DeletedMotion, double Now)
{
	if (std::holds_alternative<AcCore::FPlayerTeleport>(Message.Payload))
	{
		Bodies.Reset();
		Corpses.Reset();
		return;
	}
	if (!Message.DeletedObject && !std::holds_alternative<AcCore::FCreateObject>(Message.Payload))
	{
		return;
	}
	for (auto Body = Bodies.CreateIterator(); Body; ++Body)
	{
		if (Body.Value().EndTime + TerminalFrameGrace < Now)
		{
			Body.RemoveCurrent();
		}
	}
	for (auto Corpse = Corpses.CreateIterator(); Corpse; ++Corpse)
	{
		if (Corpse.Value().Time + CorpseArrivalWindow < Now)
		{
			Corpse.RemoveCurrent();
		}
	}

	const uint32 Id = Message.ObjectId;
	if (!Message.DeletedObject)
	{
		Bodies.Remove(Id);
		const auto Found = World.GetObjects().find(Id);
		if (Found != World.GetObjects().end())
		{
			const AcCore::FCreateObject& Object = Found->second.Description;
			const uint16 Instance = Object.Physics.Timestamps[8];
			// F7DB and duplicate creates refresh the same corpse without making it new.
			if (Message.bCreatedObjectInstance && Message.Type.Opcode == AcCore::CreateObjectMessageType &&
				(Object.Weenie.DescriptionFlags & CorpseDescriptionFlag))
			{
				Corpses.Add(Id, {Instance, Now});
			}
		}
		return;
	}

	Corpses.Remove(Id);
	const AcCore::FCreateObject& Deleted = *Message.DeletedObject;
	if (!DeletedMotion)
	{
		return;
	}
	const AcCore::FRemoteMovementSnapshot& Motion = DeletedMotion->Motion;
	if (Motion.ObjectId != Id || Motion.Instance != Deleted.Physics.Timestamps[8] ||
		!IsDeathMotion(Motion) || Motion.bHookNoDraw)
	{
		return;
	}
	const AcCore::FMotionCursor& Cursor = *Motion.Cursor;
	const double Elapsed = DeathMotionElapsed(Cursor);
	const AcCore::FDatMotionClip& Clip = Cursor.Clip;
	const double Remaining = (Clip.HighFrame + 1.0 - Clip.LowFrame) / FMath::Abs(Clip.FrameRate) - Elapsed;
	const AcObject Row = AcProjectNativeDyingCreature(Deleted, Motion);
	if (Remaining <= 0.0 || (Row.flags & (AC_OBJ_VISIBLE | AC_OBJ_IS_CREATURE | AC_OBJ_NODRAW)) !=
		(AC_OBJ_VISIBLE | AC_OBJ_IS_CREATURE))
	{
		return;
	}
	FBody& Body = Bodies.Add(Id);
	Body.Object = Row;
	Body.Appearance = {Deleted.Appearance.PaletteId, Deleted.Physics.Translucency,
		Deleted.Appearance.Subpalettes, Deleted.Appearance.TextureChanges, Deleted.Appearance.AnimationPartChanges};
	Body.FramePoses = std::move(DeletedMotion->FramePoses);
	Body.StartTime = Now;
	Body.ClipStartTime = Now - Elapsed;
	Body.EndTime = Now + Remaining;
}

void FAcNativeCreatureDeath::Publish(const AcCore::FShadowState& World,
	const std::vector<AcCore::FRemoteMovementSnapshot>& Movement, double Now, FAcNativeOriginalViewFrame& Out)
{
	constexpr uint32 CreatureItemType = 0x10u;
	const auto& Objects = World.GetObjects();
	for (auto Entry = Bodies.CreateIterator(); Entry; ++Entry)
	{
		const FBody& Body = Entry.Value();
		const bool bClipEnded = Now >= Body.EndTime;
		if (Objects.count(Entry.Key()) || (bClipEnded && (!Body.bPublished || Body.bPublishedTerminalFrame ||
			Now > Body.EndTime + TerminalFrameGrace)))
		{
			Entry.RemoveCurrent();
			continue;
		}
		AcObject Row = Body.Object;
		const double Cursor = Row.playback_frame + FMath::Max(0.0, Now - Body.StartTime) * Row.playback_framerate;
		Row.playback_frame = static_cast<float>(FMath::Clamp(Cursor,
			static_cast<double>(Row.playback_low_frame), static_cast<double>(Row.playback_high_frame)));
		const size_t Step = static_cast<size_t>(FMath::Abs(
			FMath::FloorToInt(Row.playback_frame) - FMath::FloorToInt(Body.Object.playback_frame)));
		if (Step < Body.FramePoses.size())
		{
			ApplyRootPose(Row, Body.FramePoses[Step]);
		}
		Out.DyingCreatures.Add(Entry.Key(), Row);
	}

	// A corpse can be sent before or after deletion. Consider current and detached death poses
	// together, and require a one-to-one match before hiding any authoritative corpse.
	TMap<uint32, TArray<uint32, TInlineAllocator<2>>> CorpseMatches;
	TMap<uint32, int32> CorpseCountByBody;
	for (const TPair<uint32, FCorpse>& Entry : Corpses)
	{
		const auto Found = Objects.find(Entry.Key);
		if (Entry.Value.Time + CorpseArrivalWindow < Now || Found == Objects.end() ||
			!Out.ObjectInstances.Contains(Entry.Key))
		{
			continue;
		}
		const AcCore::FCreateObject& Corpse = Found->second.Description;
		if (Corpse.Physics.Timestamps[8] != Entry.Value.Instance)
		{
			continue;
		}
		for (const TPair<uint32, AcObject>& Body : Out.DyingCreatures)
		{
			const FBody& State = Bodies.FindChecked(Body.Key);
			AcObject Terminal = Body.Value;
			if (!State.FramePoses.empty())
			{
				ApplyRootPose(Terminal, State.FramePoses.back());
			}
			if (MatchesCorpse(Corpse, Terminal, Entry.Value.Time, State.ClipStartTime))
			{
				CorpseMatches.FindOrAdd(Entry.Key).Add(Body.Key);
				++CorpseCountByBody.FindOrAdd(Body.Key);
			}
		}
		for (const AcCore::FRemoteMovementSnapshot& Motion : Movement)
		{
			if (!IsDeathMotion(Motion) || Motion.bHookNoDraw || !Out.ObjectInstances.Contains(Motion.ObjectId))
			{
				continue;
			}
			const auto Living = Objects.find(Motion.ObjectId);
			if (Living != Objects.end() && (Living->second.Description.Weenie.ItemType & CreatureItemType) &&
				Motion.Instance == Living->second.Description.Physics.Timestamps[8])
			{
				const AcObject Body = AcProjectNativeDyingCreature(Living->second.Description, Motion);
				if (MatchesCorpse(Corpse, Body, Entry.Value.Time, Now - DeathMotionElapsed(*Motion.Cursor)))
				{
					CorpseMatches.FindOrAdd(Entry.Key).Add(Motion.ObjectId);
					++CorpseCountByBody.FindOrAdd(Motion.ObjectId);
				}
			}
		}
	}
	for (const TPair<uint32, TArray<uint32, TInlineAllocator<2>>>& Entry : CorpseMatches)
	{
		if (Entry.Value.Num() == 1 && CorpseCountByBody.FindChecked(Entry.Value[0]) == 1)
		{
			Out.HiddenCorpses.Add(Entry.Key, Entry.Value[0]);
		}
		else
		{
			for (uint32 Id : Entry.Value)
			{
				Out.DyingCreatures.Remove(Id);
				Bodies.Remove(Id);
			}
		}
	}
	for (const TPair<uint32, AcObject>& Body : Out.DyingCreatures)
	{
		FBody& State = Bodies.FindChecked(Body.Key);
		Out.Appearance.Add(Body.Key, State.Appearance);
		State.bPublished = true;
		const AcObject& Row = Body.Value;
		const int32 LastFrame = Row.playback_framerate > 0.0f ? Row.playback_high_frame : Row.playback_low_frame;
		State.bPublishedTerminalFrame = Row.playback_frame == static_cast<float>(LastFrame);
	}
}
