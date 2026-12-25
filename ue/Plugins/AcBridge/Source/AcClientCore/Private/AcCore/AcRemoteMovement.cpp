#include "AcRemoteMovementScene.h"

#include "AcCore/AcPlayerMovement.h"
#include "AcObjectFrame.h"
#include "AcCreatureSeparation.h"

#include <cmath>
#include <utility>

namespace AcCore
{
	static FDatVector ToDat(const FVector3& Value)
	{
		return {Value.X, Value.Y, Value.Z};
	}

	FRemoteMovementScene::FRemoteMovementScene(FPlayerMovement& InPlayer) : Player(InPlayer)
	{
		Player.RemoteScene = this;
	}

	FRemoteMovementScene::~FRemoteMovementScene()
	{
		Player.RemoteScene = nullptr;
	}

	void FRemoteMovementScene::EnableTargetManagers(uint32_t ObserverId, uint32_t TargetId)
	{
		TargetNotifications.Enable(ObserverId);
		TargetNotifications.Enable(TargetId);
	}

	void FRemoteMovementScene::NotifyTargetSubstep(const FShadowState& World, uint32_t Id,
		const FShadowTargetKinematics& Target, double SubstepTime, double FrameTime)
	{
		if (const std::set<uint32_t>* Observers = TargetNotifications.BeginSubstep(Id, SubstepTime))
		{
			// Receiving a sample can finish a move and remove its subscription.
			const std::vector<uint32_t> Recipients(Observers->begin(), Observers->end());
			for (const uint32_t ObserverId : Recipients)
			{
				if (const auto Observer = Actors.find(ObserverId); Observer != Actors.end())
				{
					Observer->second.Predictor->ReceiveTarget(World, Id, Target, FrameTime);
				}
			}
		}
	}

	void FRemoteMovementScene::NotifyTargetTeleport(const FShadowState& World, uint32_t Id, double Time)
	{
		for (const auto& Entry : Actors)
		{
			Entry.second.Predictor->ObserveTargetTeleport(World, Id, Time);
		}
	}

	void FRemoteMovementScene::RemoveTarget(const FShadowState& World, uint32_t Id, double Time)
	{
		for (const uint32_t ObserverId : TargetNotifications.Remove(Id))
		{
			if (const auto Observer = Actors.find(ObserverId); Observer != Actors.end())
			{
				Observer->second.Predictor->ReceiveTarget(World, Id, std::nullopt, Time);
			}
		}
	}

	void FRemoteMovementScene::Reset()
	{
		Dat.ObserveObject(PlayerId, nullptr);
		for (const auto& Entry : Actors)
		{
			Dat.ObserveObject(Entry.first, nullptr);
			Player.UpdateCollisionObject(Entry.first, nullptr);
		}
		Actors.clear();
		TargetNotifications.Reset();
		LastPlayerPose.reset();
		HookSounds.clear();
		HookParticles.clear();
		PlayerId = 0;
	}

	void FRemoteMovementScene::Seed(const FShadowState& World, double Time)
	{
		PlayerId = World.GetPlayerId();
		for (const auto& [Id, State] : World.GetObjects())
		{
			Player.PrepareCollisionObject(State.Description);
			if (Id && Id != PlayerId && !State.VisibilityExpiry)
			{
				FActor Actor = MakeActor(State.Description, Time);
				UpdatePlayback(Actor, false);
				UpdateCollision(State.Description, *Actor.Predictor);
				Actors.emplace(Id, std::move(Actor));
			}
		}
	}

	FRemoteMovementScene::FActor FRemoteMovementScene::MakeActor(const FCreateObject& Object, double Time)
	{
		FActor Actor;
		Actor.Predictor = std::make_unique<FPhysicsShadowRemote>(Dat, Object, Time, *this);
		return Actor;
	}

	void FRemoteMovementScene::PrepareObject(const FCreateObject& Object)
	{
		Dat.PrepareObject(Object);
		Player.PrepareCollisionObject(Object);
	}

	void FRemoteMovementScene::PrepareMotion(uint32_t Id, const FMovementData& Data)
	{
		if (const auto Actor = Actors.find(Id); Actor != Actors.end())
		{
			const FPhysicsShadowRemote& Predictor = *Actor->second.Predictor;
			Dat.PrepareMotion(Predictor.Sequence, *Predictor.Table, Data);
		}
		else if (Id && Id == PlayerId)
		{
			Player.PrepareMotion(Data);
		}
	}

	void FRemoteMovementScene::Observe(const FShadowState& World, const FInboundMessage& Message,
		double Time, bool bAfterPhysics)
	{
		PlayerId = World.GetPlayerId();
		const FParentEvent* Parent = std::get_if<FParentEvent>(&Message.Payload);
		const uint32_t Id = Parent ? Parent->ChildId : Message.ObjectId;
		if (!Id || Id == PlayerId)
		{
			return;
		}
		const auto Description = World.GetObjects().find(Id);
		if (Description == World.GetObjects().end())
		{
			ForgetObject(World, Id, Time);
			return;
		}
		if (Description->second.VisibilityExpiry)
		{
			return;
		}
		const FCreateObject& Object = Description->second.Description;
		auto Actor = Actors.find(Id);
		const uint16_t Instance = Object.Physics.Timestamps[8];
		const FCreateObject* Create = std::get_if<FCreateObject>(&Message.Payload);
		const bool bRefreshed = Create && Create->Physics.Timestamps[8] == Instance;
		const std::optional<uint16_t> PreviousTeleport = Actor != Actors.end() &&
			Actor->second.Predictor->GetInstance() == Instance
			? std::optional<uint16_t>{Actor->second.Predictor->GetTeleportStamp()} : std::nullopt;
		if (Actor == Actors.end() || Actor->second.Predictor->GetInstance() != Instance || bRefreshed)
		{
			FActor Replacement = MakeActor(Object, Time);
			if (Actor != Actors.end())
			{
				FPhysicsShadowRemote& Previous = *Actor->second.Predictor;
				Previous.ClearMoveToTarget();
				if (Previous.GetInstance() != Instance)
				{
					RemoveTarget(World, Id, Time);
				}
				else
				{
					Replacement.Predictor->bPlacementParked = Previous.bPlacementParked;
					if (Replacement.Predictor->CarryPlaybackFrom(Previous))
					{
						Replacement.Cursor = Actor->second.Cursor;
						Replacement.PlaybackGeneration = Actor->second.PlaybackGeneration;
					}
				}
			}
			Actor = Actors.insert_or_assign(Id, std::move(Replacement)).first;
		}
		else
		{
			Actor->second.Predictor->Observe(Description->second, Message, World, LastPlayerPose, Time, bAfterPhysics);
		}
		if (PreviousTeleport && Actor->second.Predictor->IsTeleportNewerThan(*PreviousTeleport))
		{
			NotifyTargetTeleport(World, Id, Time);
		}
		UpdatePlayback(Actor->second, true);
		UpdateCollision(Object, *Actor->second.Predictor);
	}

	void FRemoteMovementScene::ForgetObject(const FShadowState& World, uint32_t Id, double Time)
	{
		if (const auto Actor = Actors.find(Id); Actor != Actors.end())
		{
			Actor->second.Predictor->ClearMoveToTarget();
			Actors.erase(Actor);
		}
		RemoveTarget(World, Id, Time);
		Dat.ObserveObject(Id, nullptr);
		Player.UpdateCollisionObject(Id, nullptr);
	}

	std::optional<FRemoteMovementSnapshot> FRemoteMovementScene::InitializeCorpsePose(
		const FShadowState& World, const FInboundMessage& Message, double Time)
	{
		constexpr uint32_t CorpseDescriptionFlag = 0x2000u;
		if (!Message.bCreatedObjectInstance || Message.Type.Opcode != CreateObjectMessageType || !LastPlayerPose)
		{
			return {};
		}
		const FCreateObject* Create = std::get_if<FCreateObject>(&Message.Payload);
		if (!Create || !(Create->Weenie.DescriptionFlags & CorpseDescriptionFlag) || !Create->Physics.DecodedMovement)
		{
			return {};
		}
		const FInterpretedMotionState* Motion = std::get_if<FInterpretedMotionState>(&Create->Physics.DecodedMovement->Motion);
		const auto Found = Actors.find(Message.ObjectId);
		if (!Motion || ExpandMotionCommand(Motion->ForwardCommandIndex) != MotionCommand::Dead || Found == Actors.end())
		{
			return {};
		}
		FActor& Actor = Found->second;
		// A create dispatched after physics would otherwise expose the setup pose until the
		// next movement tick. Resolve placement and the create's motion without advancing time.
		Actor.Predictor->Advance(World, *LastPlayerPose, Time, false);
		UpdatePlayback(Actor, false);
		UpdateCollision(World, Message.ObjectId, *Actor.Predictor);
		return Actor.Predictor->GetMovementSnapshot(Actor.PlaybackGeneration, true);
	}

	bool FRemoteMovementScene::Prepare(const FShadowState& World)
	{
		PlayerId = World.GetPlayerId();
		const FPlayerMovementSnapshot Snapshot = Player.GetSnapshot();
		if (!Snapshot.ObjectId)
		{
			LastPlayerPose.reset();
			Dat.ObserveObject(PlayerId, nullptr);
			return false;
		}
		LastPlayerPose = FTransitionPosition{Snapshot.Position.CellId, ToDat(Snapshot.Position.Origin)};
		if (!Dat.PrepareCell(Snapshot.Position.CellId))
		{
			return false;
		}
		const auto PlayerObject = World.GetObjects().find(Snapshot.ObjectId);
		const FCreateObject* CollisionObject = PlayerObject == World.GetObjects().end()
			? nullptr : &PlayerObject->second.Description;
		Dat.ObserveObject(Snapshot.ObjectId, CollisionObject, &Snapshot.Position);
		Dat.FlushCollisionRows(Snapshot.Position.CellId);
		return true;
	}

	void FRemoteMovementScene::AdvanceActors(const FShadowState& World, double Time,
		bool bAdvancePhysics, bool bFlushCollisionEach)
	{
		UpdateSeparationVelocities();
		for (auto& [Id, Actor] : Actors)
		{
			if (bFlushCollisionEach)
			{
				Dat.FlushCollisionRows(LastPlayerPose->CellId);
			}
			Actor.Predictor->Advance(World, *LastPlayerPose, Time, bAdvancePhysics);
			const auto Drawn = DrawnMotions.find(Id);
			Actor.Predictor->UpdatePresentation(Drawn == DrawnMotions.end()
				? std::nullopt : std::optional<FPresentationDrawnMotion>{Drawn->second}, Time, PresentationTuning);
			UpdatePlayback(Actor, false);
			UpdateCollision(World, Id, *Actor.Predictor);
		}
	}

	void FRemoteMovementScene::UpdateSeparationVelocities()
	{
		SeparationVelocities.clear();
		if (CreatureSeparation != ERemoteCreatureSeparation::Soft &&
			CreatureSeparation != ERemoteCreatureSeparation::SoftServerGuided)
		{
			return;
		}
		std::vector<FSeparationBody> Bodies;
		for (const auto& Entry : Actors)
		{
			if (const std::optional<FSeparationBody> Body = Entry.second.Predictor->GetSeparationBody())
			{
				Bodies.push_back(*Body);
			}
		}
		SeparationVelocities = ComputeSeparationVelocities(Bodies, SeparationTuning);
	}

	void FRemoteMovementScene::AdvanceRecordedActor(const FShadowState& World, uint32_t Id, double Time,
		double PreviousUpdateTime, bool bStaticAnimation)
	{
		const auto Actor = Actors.find(Id);
		if (LastPlayerPose && Actor != Actors.end())
		{
			Dat.FlushCollisionRows(LastPlayerPose->CellId);
			Actor->second.Predictor->Advance(World, *LastPlayerPose, Time, true, PreviousUpdateTime, bStaticAnimation);
			UpdatePlayback(Actor->second, false);
			UpdateCollision(World, Id, *Actor->second.Predictor);
		}
	}

	void FRemoteMovementScene::ObserveActivation(const FShadowState& World, uint32_t Id, double Time,
		const std::optional<FMotionCursor>& Cursor)
	{
		const auto Actor = Actors.find(Id);
		if (Actor != Actors.end())
		{
			Actor->second.Predictor->ObserveActivation(Time, Cursor);
			if (LastPlayerPose)
			{
				Actor->second.Predictor->Advance(World, *LastPlayerPose, Time, false);
				UpdateCollision(World, Id, *Actor->second.Predictor);
			}
			UpdatePlayback(Actor->second, true);
		}
	}

	void FRemoteMovementScene::SeedStartupAnimation(uint32_t Id, double Time,
		const std::optional<FMotionCursor>& Cursor, const std::optional<FPhysicsShadowPose>& Pose)
	{
		if (const auto Actor = Actors.find(Id); Actor != Actors.end())
		{
			Actor->second.Predictor->SeedStartupAnimation(Time, Cursor, Pose);
			UpdatePlayback(Actor->second, true);
		}
	}

	std::optional<FPhysicsShadowPose> FRemoteMovementScene::FindPose(uint32_t Id) const
	{
		const auto Actor = Actors.find(Id);
		return Actor == Actors.end() ? std::nullopt : Actor->second.Predictor->GetPose();
	}

	std::vector<FMotionCursor> FRemoteMovementScene::CopyQueuedClips(uint32_t ObjectId) const
	{
		const auto Actor = Actors.find(ObjectId);
		return Actor != Actors.end() ? Actor->second.Predictor->Sequence.CopyQueuedClips() : std::vector<FMotionCursor>{};
	}

	void FRemoteMovementScene::CollectSnapshots(std::vector<FRemoteMovementSnapshot>& Out) const
	{
		const FPlayerMovementSnapshot Local = Player.GetSnapshot();
		const bool bHasResidentPlayerCell = Local.ObjectId && LastPlayerPose &&
			Local.Position.CellId == LastPlayerPose->CellId && Dat.HasResidentCell(Local.Position.CellId);
		Out.reserve(Actors.size());
		for (const auto& Entry : Actors)
		{
			const FActor& Actor = Entry.second;
			if (std::optional<FRemoteMovementSnapshot> Snapshot =
				Actor.Predictor->GetMovementSnapshot(Actor.PlaybackGeneration, bHasResidentPlayerCell))
			{
				Out.push_back(std::move(*Snapshot));
			}
		}
	}

	std::optional<FRemoteCreatureDeathSnapshot> FRemoteMovementScene::FindDyingCreature(uint32_t Id, uint16_t Instance) const
	{
		const auto Found = Actors.find(Id);
		if (Found == Actors.end())
		{
			return {};
		}
		const FActor& Actor = Found->second;
		const FPhysicsShadowRemote& Predictor = *Actor.Predictor;
		if (Predictor.GetInstance() != Instance || !Predictor.bIsCreature || Predictor.bPlacementParked ||
			!Actor.Cursor || Actor.Cursor->Command != MotionCommand::Dead || Actor.Cursor->bCyclic ||
			!std::isfinite(Actor.Cursor->Clip.FrameRate) || Actor.Cursor->Clip.FrameRate == 0.0f)
		{
			return {};
		}
		std::optional<FRemoteMovementSnapshot> Motion = Predictor.GetMovementSnapshot(Actor.PlaybackGeneration, true);
		if (!Motion || !Motion->Cursor || !std::isfinite(Motion->Cursor->Frame))
		{
			return {};
		}
		FRemoteCreatureDeathSnapshot Death{std::move(*Motion), {}};
		const FMotionCursor& Cursor = *Death.Motion.Cursor;
		const int32_t Direction = Cursor.Clip.FrameRate > 0.0f ? 1 : -1;
		const int32_t First = static_cast<int32_t>(std::floor(Cursor.Frame));
		const int32_t Last = Direction > 0 ? Cursor.Clip.HighFrame : Cursor.Clip.LowFrame;
		if (First < Cursor.Clip.LowFrame || First > Cursor.Clip.HighFrame)
		{
			return {};
		}
		Death.FramePoses.push_back(Death.Motion.Position);
		// A copy of the playback sequence supplies only authored movement here. Its hooks,
		// contact, collision, target and parent state do not run after the accepted delete.
		FMotionSequence Sequence = Predictor.Sequence;
		FDatFrame Pose = Predictor.Object.Frame;
		double Previous = Cursor.Frame;
		for (int32_t Frame = First; Frame != Last; Frame += Direction)
		{
			const double Next = Direction > 0 ? Frame + 1.001 : Frame - 0.001;
			FDatFrame Delta = ObjectFrame::Identity;
			Sequence.Advance((Next - Previous) / Cursor.Clip.FrameRate, Predictor.FindAnimation, &Delta);
			const float Scale = Predictor.Body.Scale;
			Delta.Origin = {Delta.Origin.X * Scale, Delta.Origin.Y * Scale, Delta.Origin.Z * Scale};
			Pose = ObjectFrame::Combine(Pose, Delta);
			Death.FramePoses.push_back({Death.Motion.Position.CellId, {Pose.Origin.X, Pose.Origin.Y, Pose.Origin.Z},
				{Pose.W, Pose.X, Pose.Y, Pose.Z}});
			Previous = Next;
		}
		return Death;
	}

	void FRemoteMovementScene::UpdatePlayback(FActor& Actor, bool bDispatch)
	{
		const std::optional<FMotionCursor> Cursor = Actor.Predictor->GetPresentedCursor();
		if (Cursor && (!Actor.Cursor || Actor.Cursor->Clip.AnimationId != Cursor->Clip.AnimationId ||
			Actor.Cursor->Clip.LowFrame != Cursor->Clip.LowFrame || Actor.Cursor->Clip.HighFrame != Cursor->Clip.HighFrame ||
			Actor.Cursor->Clip.FrameRate != Cursor->Clip.FrameRate || Actor.Cursor->bCyclic != Cursor->bCyclic ||
			(bDispatch && Actor.Cursor->Frame != Cursor->Frame)))
		{
			Actor.PlaybackGeneration = ++PlaybackGeneration;
		}
		Actor.Cursor = Cursor;
	}

	void FRemoteMovementScene::UpdateCollision(const FShadowState& World, uint32_t Id, const FPhysicsShadowRemote& Actor)
	{
		const auto Description = World.GetObjects().find(Id);
		if (Description != World.GetObjects().end())
		{
			UpdateCollision(Description->second.Description, Actor);
		}
	}

	void FRemoteMovementScene::UpdateCollision(const FCreateObject& Object, const FPhysicsShadowRemote& Actor)
	{
		// A position packet can queue interpolation without moving the collider yet.
		const std::optional<FObjectPosition> Position = Actor.GetCollisionPose();
		const FObjectPosition* Pose = Position ? &*Position : nullptr;
		const std::optional<FMotionCursor> Cursor = Actor.GetPlaybackCursor();
		// An Ethereal animation hook (a door opening or closing) changes the state the description carries; only
		// such an object pays for the copy.
		const uint32_t State = Actor.ApplyHookState(Object.Physics.State);
		std::optional<FCreateObject> HookedObject;
		if (State != Object.Physics.State)
		{
			HookedObject.emplace(Object);
			HookedObject->Physics.State = State;
		}
		const FCreateObject& Collider = HookedObject ? *HookedObject : Object;
		Dat.ObserveObject(Collider.ObjectId, &Collider, Pose, Cursor ? &*Cursor : nullptr);
		Player.UpdateCollisionObject(Collider.ObjectId, &Collider, Pose, Cursor ? &*Cursor : nullptr);
	}

	std::optional<FShadowTargetKinematics> FRemoteMovementScene::FindTargetKinematics(uint32_t Id) const
	{
		if (Id == PlayerId)
		{
			const FPlayerMovementSnapshot Snapshot = Player.GetSnapshot();
			if (Snapshot.ObjectId == Id)
			{
				return FShadowTargetKinematics{{Snapshot.Position.CellId, ToDat(Snapshot.Position.Origin)}, ToDat(Snapshot.Velocity)};
			}
			return {};
		}
		const auto Actor = Actors.find(Id);
		return Actor == Actors.end() ? std::nullopt : Actor->second.Predictor->GetTargetKinematics();
	}

	FRemoteMovement::FRemoteMovement() = default;
	FRemoteMovement::~FRemoteMovement() = default;

	bool FRemoteMovement::Open(const std::filesystem::path& Directory, FPlayerMovement& Player,
		const FShadowState& World, double Time)
	{
		Reset();
		Scene = std::make_unique<FRemoteMovementScene>(Player);
		if (!Scene->Open(Directory))
		{
			Scene.reset();
			return false;
		}
		Scene->SetServerStallHold(bServerStallHold);
		Scene->SetCreatureSeparation(CreatureSeparation);
		Scene->SetPresentationTuning(PresentationTuning);
		Scene->SetSeparationTuning(SeparationTuning);
		Scene->Seed(World, Time);
		return true;
	}

	void FRemoteMovement::Reset()
	{
		if (Scene)
		{
			Scene->Reset();
			Scene.reset();
		}
	}

	void FRemoteMovement::PrepareObject(const FCreateObject& Object)
	{
		if (Scene)
		{
			Scene->PrepareObject(Object);
		}
	}

	void FRemoteMovement::PrepareScript(uint32_t ScriptId)
	{
		if (Scene)
		{
			Scene->PrepareScript(ScriptId);
		}
	}

	void FRemoteMovement::PrepareMotion(const uint8_t* Message, size_t Size)
	{
		if (!Scene)
		{
			return;
		}
		if (FUpdateMotion Motion; DecodeUpdateMotion(Message, Size, Motion))
		{
			Scene->PrepareMotion(Motion.ObjectId, Motion.Update.Movement);
		}
		else if (FUpdatePositionAndMovement Combined; DecodeUpdatePositionAndMovement(Message, Size, Combined))
		{
			Scene->PrepareMotion(Combined.ObjectId, Combined.Update.Movement);
		}
	}

	void FRemoteMovement::Observe(const FShadowState& World, const FInboundMessage& Message, double Time, bool bAfterPhysics)
	{
		if (Scene)
		{
			Scene->Observe(World, Message, Time, bAfterPhysics);
		}
	}

	void FRemoteMovement::ForgetObject(const FShadowState& World, uint32_t Id, double Time)
	{
		if (Scene)
		{
			Scene->ForgetObject(World, Id, Time);
		}
	}

	std::optional<FRemoteMovementSnapshot> FRemoteMovement::InitializeCorpsePose(
		const FShadowState& World, const FInboundMessage& Message, double Time)
	{
		return Scene ? Scene->InitializeCorpsePose(World, Message, Time) : std::nullopt;
	}

	void FRemoteMovement::Advance(const FShadowState& World, double Time)
	{
		if (Scene && Scene->Prepare(World))
		{
			Scene->AdvanceActors(World, Time, true, true);
		}
	}

	std::vector<FHookSound> FRemoteMovement::TakeHookSounds()
	{
		return Scene ? Scene->TakeHookSounds() : std::vector<FHookSound>{};
	}

	std::vector<FHookParticle> FRemoteMovement::TakeHookParticles()
	{
		return Scene ? Scene->TakeHookParticles() : std::vector<FHookParticle>{};
	}

	void FRemoteMovement::CollectSnapshots(std::vector<FRemoteMovementSnapshot>& Out) const
	{
		Out.clear();
		if (Scene)
		{
			Scene->CollectSnapshots(Out);
		}
	}

	void FRemoteMovementScene::CollectMotionProbes(std::vector<FRemoteMotionProbe>& Out) const
	{
		for (const auto& Entry : Actors)
		{
			if (std::optional<FRemoteMotionProbe> Probe = Entry.second.Predictor->GetMotionProbe())
			{
				Out.push_back(std::move(*Probe));
			}
		}
	}

	void FRemoteMovement::SetServerStallHold(bool bEnabled)
	{
		bServerStallHold = bEnabled;
		if (Scene)
		{
			Scene->SetServerStallHold(bEnabled);
		}
	}

	void FRemoteMovement::SetDrawnMotions(std::map<uint32_t, FPresentationDrawnMotion> Motions)
	{
		if (Scene)
		{
			Scene->SetDrawnMotions(std::move(Motions));
		}
	}

	void FRemoteMovement::SetPresentationTuning(const FPresentationTuning& Tuning)
	{
		PresentationTuning = Tuning;
		if (Scene)
		{
			Scene->SetPresentationTuning(Tuning);
		}
	}

	void FRemoteMovement::SetSeparationTuning(const FCreatureSeparationTuning& Tuning)
	{
		SeparationTuning = Tuning;
		if (Scene)
		{
			Scene->SetSeparationTuning(Tuning);
		}
	}

	void FRemoteMovement::SetCreatureSeparation(ERemoteCreatureSeparation Mode)
	{
		CreatureSeparation = Mode;
		if (Scene)
		{
			Scene->SetCreatureSeparation(Mode);
		}
	}

	void FRemoteMovement::CollectMotionProbes(std::vector<FRemoteMotionProbe>& Out) const
	{
		Out.clear();
		if (Scene)
		{
			Scene->CollectMotionProbes(Out);
		}
	}

	std::vector<FMotionCursor> FRemoteMovement::CopyQueuedClips(uint32_t ObjectId) const
	{
		return Scene ? Scene->CopyQueuedClips(ObjectId) : std::vector<FMotionCursor>{};
	}

	void FRemoteMovement::CollectAttachments(const FShadowState& World, std::vector<FRemoteObjectAttachment>& Out)
	{
		Out.clear();
		if (Scene)
		{
			Scene->CollectAttachments(World, Out);
		}
	}

	std::optional<FRemoteCreatureDeathSnapshot> FRemoteMovement::FindDyingCreature(uint32_t Id, uint16_t Instance) const
	{
		return Scene ? Scene->FindDyingCreature(Id, Instance) : std::nullopt;
	}

	FObjectShadowCells FRemoteMovement::FindObjectShadowCells(uint32_t ObjectId) const
	{
		return Scene ? Scene->FindObjectShadowCells(ObjectId) : FObjectShadowCells{};
	}
}
