#include "AcEffectsDomain.h"

#include "AcAssetLibrary.h"
#include "AcBridgeLog.h"
#include "AcBridgeReader.h"
#include "AcFrameContext.h"
#include "AcObjectMirror.h"
#include "AcStaticParticles.h"
#include "AcNativePresentationAudit.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/PlatformTime.h"
#include "Util/AcFrameMath.h"

void UAcEffectsDomain::ClearSessionParticlePrograms()
{
	if (SessionParticleSource.IsValid())
	{
		NativeParticleHistory.Reset();
	}
	for (const TPair<uint32, FSessionParticleOwner>& Entry : SessionParticleOwners)
	{
		if (UAcStaticParticleComponent* Program = Entry.Value.Lifetime.Program.Get())
		{
			Program->DestroyComponent();
		}
	}
	SessionParticleOwners.Reset();
	PendingParticleEvents.Reset();
	SessionParticleSource = {};
	SessionParticleSequence = 0;
}

static FTransform SessionParticleObjectTransform(const AcObject& Object, const FIntVector& WorldOrigin)
{
	AcParticleVisualState Pose{};
	Pose.cell_id = Object.cell_id;
	Pose.origin = Object.origin;
	Pose.rotation = Object.rotation;
	Pose.scale = {Object.scale, Object.scale, Object.scale};
	return FAcNativeParticleState::WorldTransform(Pose, WorldOrigin);
}

static void SetSessionParticleWieldPose(UAcStaticParticleComponent& Program, const FTransform& ClientRoot,
	bool bDrawnActorPose)
{
	if (bDrawnActorPose)
	{
		Program.SetRelativeTransform(FTransform::Identity);
	}
	else
	{
		Program.SetWorldTransform(ClientRoot);
	}
}

static bool ReadSessionParticleMounts(const FAcFrameContextV2& Context, const AcObject& Object,
	const FTransform& ClientRoot, FAcParticleSetupProgram& OutSetup)
{
	if (!Context.AnimationParts || Context.AnimationParts->frame_index != Context.Frame->header.frame_index)
	{
		return false;
	}
	const AcAnimationPartFrame& Animation = *Context.AnimationParts;
	const uint32 Count = FMath::Min<uint32>(Animation.object_count, AC_BRIDGE_MAX_OBJECTS);
	for (uint32 Index = 0; Index < Count; ++Index)
	{
		const AcAnimationPartRange& Range = Animation.ranges[Index];
		if (Range.object_id != Object.object_id || Range.setup_id != Object.setup_id || !Range.live_parts ||
			Range.live_parts > AC_ANIMATION_MAX_PARTS)
		{
			continue;
		}
		OutSetup.PartCount = static_cast<int32>(Range.live_parts);
		const uint32 PoseCount = FMath::Min<uint32>(Animation.pose_count, UE_ARRAY_COUNT(Animation.poses));
		if (Range.first_part || !(Range.flags & AC_ANIMATION_PART_COMPLETE) ||
			Range.pose_offset > PoseCount || Range.live_parts > PoseCount - Range.pose_offset)
		{
			return false;
		}
		OutSetup.bFramesPresent = true;
		OutSetup.PartFramesUe.Reset(Range.live_parts);
		for (uint32 Part = 0; Part < Range.live_parts; ++Part)
		{
			const AcAnimationPartPose& Pose = Animation.poses[Range.pose_offset + Part];
			const FVector Position(((Pose.cell_id >> 24) & 255u) * AcUtil::AcLandblockMeters + Pose.origin.x,
				((Pose.cell_id >> 16) & 255u) * AcUtil::AcLandblockMeters + Pose.origin.y, Pose.origin.z);
			const FTransform Frame(FQuat(Pose.rotation.x, -Pose.rotation.y, Pose.rotation.z, -Pose.rotation.w).GetNormalized(),
				AcUtil::AcWorldToUe(Position, Context.World->OriginLocation));
			OutSetup.PartFramesUe.Add(Frame.GetRelativeTransform(ClientRoot));
		}
		return true;
	}
	return false;
}

bool UAcEffectsDomain::FSessionParticleOwner::HasSameMount(const FAcObjectAttachmentV1* Attachment,
	uint32 Placement) const
{
	if (!Attachment)
	{
		return WielderId == 0;
	}
	return WielderId == Attachment->ParentId && HoldingLocation == Attachment->LocationId &&
		WieldPlacement == Placement;
}

UAcEffectsDomain::FSessionParticleOwner* UAcEffectsDomain::StartSessionParticleProgram(
	const FAcFrameContextV2& Context, const FAcAnimatedObjectPresentationFrameV1& Entry,
	const FAcObjectAttachmentV1* Attachment, bool bDrawnActorPose, double Now)
{
	const AcObject& Object = Entry.Object;
	AActor* Actor = FindMirroredActor(Object.object_id);
	const uint64 Host = Actor ? Mirror->GetActorHostGeneration(Object.object_id) : 0;
	const USkeletalMeshComponent* Rig = Actor ? Actor->FindComponentByClass<USkeletalMeshComponent>() : nullptr;
	const TSharedPtr<const FAcParticleProgramLibrary>& Programs = Assets->GetParticlePrograms();
	if (!Actor || !Actor->GetRootComponent() || !Host || !Programs || (Rig && !Rig->GetSkeletalMeshAsset()))
	{
		return nullptr;
	}
	FPlacedParticleOwner Placed;
	UAcStaticParticleComponent* Program = PlacedParticleOwners.RemoveAndCopyValue(Object.object_id, Placed)
		? Placed.Program.Get() : nullptr;
	if (Attachment && Program)
	{
		DestroyPlacedParticleProgram(*Program);
		Program = nullptr;
	}
	if (!Program)
	{
		FAcParticleSetupProgram PosedSetup;
		const FAcParticleSetupProgram* Setup = Programs->Setups.Find(Object.setup_id);
		// Retail plays the Setup default when any object is created, so a new session program starts it whatever brought
		// it here (#7120): a wielded item; a mobile creature, player or missile, which only a session program serves; or
		// a placed object an event reached before UpdatePlacedParticlePrograms gave it its program (the same frame it
		// appears, or while its actor or cell was not ready), whose placed path now stands aside. A placed program
		// taken over above keeps its running default instead.
		const bool bStartDefault = Setup && Setup->DefaultScript;
		const bool bStartWieldedDefault = Attachment && bStartDefault;
		const FTransform ClientRoot = Attachment ? SessionParticleObjectTransform(Object, Context.World->OriginLocation) :
			Actor->GetActorTransform();
		if (Attachment || !Setup)
		{
			if (Setup)
			{
				PosedSetup = *Setup;
			}
			const bool bHaveMounts = ReadSessionParticleMounts(Context, Object, ClientRoot, PosedSetup);
			// A wielded default must start at the named part, even when its canonical resting frame is available.
			if ((bStartWieldedDefault && Setup->PartCount > 0 && !bHaveMounts) || (!Setup && !PosedSetup.PartCount))
			{
				return nullptr;
			}
			Setup = &PosedSetup;
		}
		Program = NewObject<UAcStaticParticleComponent>(Actor);
		Program->NativeObjectId = Object.object_id;
		Program->NativeHistoryGeneration = NativeParticleHistory.GetGeneration();
		Program->SetupAttachment(Actor->GetRootComponent());
		Program->bPlacedDrawPrimitives = false;
		Program->SetSessionDriven();
		Program->RegisterComponent();
		if (Attachment)
		{
			SetSessionParticleWieldPose(*Program, ClientRoot, bDrawnActorPose);
			Program->SetPlacedState(Object.cell_id, (Object.flags & AC_OBJ_NODRAW) == 0, false, false);
		}
		if (!Program->InitializeProgram(Programs, Object.setup_id, Assets, this, Object.cell_id,
			false, false, true, bStartDefault, Setup))
		{
			Program->DestroyComponent();
			return nullptr;
		}
	}
	Program->SetSessionDriven();
	return &SessionParticleOwners.Add(Object.object_id, {{Program, Entry.ObjectEpoch, Host},
		++NextSessionParticleOwner, Now, Attachment ? Attachment->ParentId : 0u,
		Attachment ? Attachment->LocationId : 0u, Attachment ? Object.placement_id : 0u});
}

bool UAcEffectsDomain::TickSessionParticlePrograms(const FAcFrameContextV2& Context, bool bDrawnActorPose)
{
	const FAcCoherentPresentationFrameV1& Presentation = Context.PresentationFrame();
	if (SessionParticleSource.BridgeEpoch != Presentation.SourceEpoch.BridgeEpoch ||
		SessionParticleSource.WorldEpoch != Presentation.SourceEpoch.WorldEpoch)
	{
		const bool bSameSession = SessionParticleSource.IsValid() &&
			SessionParticleSource.BridgeEpoch == Presentation.SourceEpoch.BridgeEpoch;
		ClearSessionParticlePrograms();
		NativeParticles.Reset();
		SessionParticleSource = Presentation.SourceEpoch;
		// The session's events span every teleport since login. A teleport's new world replays its own (the portal
		// swirl that began before the world changed), never an earlier teleport's, which played twice (#7244).
		if (bSameSession)
		{
			SessionParticleSequence = Context.Reader->GetNativeTeleportParticleSequence();
		}
	}
	SessionParticleSource = Presentation.SourceEpoch;
	if (!Presentation.bCoherent || !Presentation.bObjectTableComplete)
	{
		return false;
	}
	const double Now = Context.World->GetTimeSeconds();
	TMap<uint32, const FAcObjectAttachmentV1*> Attachments;
	for (const FAcObjectAttachmentV1& Attachment : Presentation.Attachments)
	{
		Attachments.Add(Attachment.ObjectId, &Attachment);
	}
	for (auto It = SessionParticleOwners.CreateIterator(); It; ++It)
	{
		UAcStaticParticleComponent* Program = It.Value().Lifetime.Program.Get();
		const FAcAnimatedObjectPresentationFrameV1* Entry = Presentation.FindObject(It.Key());
		const FAcObjectAttachmentV1* Attachment = Attachments.FindRef(It.Key());
		if (!Program || !Entry || Program->GetSetupId() != Entry->Object.setup_id ||
			It.Value().Lifetime.ObjectEpoch != Entry->ObjectEpoch ||
			It.Value().Lifetime.ActorHostGeneration != Mirror->GetActorHostGeneration(It.Key()) ||
			(Presentation.bAttachmentsComplete && !It.Value().HasSameMount(Attachment, Entry->Object.placement_id)))
		{
			if (Program)
			{
				Program->DestroyComponent();
			}
			It.RemoveCurrent();
			continue;
		}
		// The domain advances once before sampling; these programs must not also tick as actor components.
		// A missile's NoDraw hides its body after impact, not the exploding particle child.
		const bool bVisible = !(Entry->Object.flags & AC_OBJ_NODRAW) || (Entry->Object.flags & AC_OBJ_IS_MISSILE);
		if (It.Value().WielderId)
		{
			SetSessionParticleWieldPose(*Program, SessionParticleObjectTransform(Entry->Object, Context.World->OriginLocation),
				bDrawnActorPose);
		}
		Program->SetPlacedState(Entry->Object.cell_id, bVisible, false, false);
		Program->AdvanceProgram(static_cast<float>(FMath::Max(0.0, Now - It.Value().Updated)));
		It.Value().Updated = Now;
	}
	const TSharedPtr<const FAcParticleProgramLibrary>& Programs = Assets->GetParticlePrograms();
	if (Programs && Presentation.bAttachmentsComplete)
	{
		for (const FAcObjectAttachmentV1& Attachment : Presentation.Attachments)
		{
			const FAcAnimatedObjectPresentationFrameV1* Entry = Presentation.FindObject(Attachment.ObjectId);
			const FAcParticleSetupProgram* Setup = Entry ? Programs->Setups.Find(Entry->Object.setup_id) : nullptr;
			if (Setup && Setup->DefaultScript && !SessionParticleOwners.Contains(Attachment.ObjectId))
			{
				StartSessionParticleProgram(Context, *Entry, &Attachment, bDrawnActorPose, Now);
			}
		}
		// A mobile creature, player or missile with a Setup default gets its program when it appears, not only when a
		// server script reaches it. A placed program serves the rest, so the same emitters never run twice.
		for (const FAcAnimatedObjectPresentationFrameV1& Entry : Presentation.Objects)
		{
			if (!SessionParticleOwners.Contains(Entry.Object.object_id) && !Attachments.Contains(Entry.Object.object_id) &&
				HasSessionDefaultProgram(Entry.Object))
			{
				StartSessionParticleProgram(Context, Entry, nullptr, bDrawnActorPose, Now);
			}
		}
	}

	TArray<FAcNativeParticleEvent> Events;
	uint32 Dropped = 0;
	Context.Reader->ReadNativeParticleEvents(SessionParticleSequence, Events, Dropped);
	DroppedSessionParticleEvents += Dropped;
	if (Dropped)
	{
		UE_LOG(LogAcObjectMirror, Warning, TEXT("native particles: dropped %u session events"), Dropped);
	}
	for (const FAcNativeParticleEvent& Event : Events)
	{
		if (PendingParticleEvents.Num() == 512)
		{
			PendingParticleEvents.RemoveAt(0);
			++DroppedSessionParticleEvents;
		}
		PendingParticleEvents.Add({Event, Now});
	}
	for (auto It = PendingParticleEvents.CreateIterator(); It; ++It)
	{
		const FAcNativeParticleEvent& Event = It->Event;
		const FAcAnimatedObjectPresentationFrameV1* Entry = Presentation.FindObject(Event.ObjectId);
		if (Now - It->Received > 2.0 || (Entry && (Entry->Object.setup_id != Event.SetupId ||
			!Context.Reader->IsNativeParticleInstance(Event.ObjectId, Event.Instance))))
		{
			++DroppedSessionParticleEvents;
			It.RemoveCurrent();
			continue;
		}
		if (!Entry || (!Presentation.bAttachmentsComplete && Mirror->IsHeld(Event.ObjectId)))
		{
			continue;
		}
		FSessionParticleOwner* Owner = SessionParticleOwners.Find(Event.ObjectId);
		if (!Owner)
		{
			// An explicit script on a placed fixture keeps its default program and emitter IDs.
			Owner = StartSessionParticleProgram(Context, *Entry, Attachments.FindRef(Event.ObjectId), bDrawnActorPose, Now);
		}
		UAcStaticParticleComponent* Program = Owner ? Owner->Lifetime.Program.Get() : nullptr;
		if (!Program)
		{
			continue;
		}
		const bool bApplied = Program->ApplySessionEvent(Event, Context.Reader->GetNativePresentationAudit(),
			FPlatformTime::Seconds());
		if (!bApplied)
		{
			++DroppedSessionParticleEvents;
			UE_LOG(LogAcObjectMirror, Verbose, TEXT("native particles: unsupported object=%08X script=%08X hook=%u"),
				Event.ObjectId, Event.ScriptId, static_cast<uint32>(Event.Hook.Type));
		}
		It.RemoveCurrent();
	}
	TMap<uint32, FAcNativeParticleOwner> Owners;
	for (const TPair<uint32, FSessionParticleOwner>& Entry : SessionParticleOwners)
	{
		UAcStaticParticleComponent* Program = Entry.Value.Lifetime.Program.Get();
		const FAcAnimatedObjectPresentationFrameV1* Object = Presentation.FindObject(Entry.Key);
		if (Program && Object)
		{
			// The drawn body's glow stays on the turning part; Original View keeps retail's birth heading.
			Program->SetHooksTurnWithParts(bDrawnActorPose);
			Program->SampleNativeOwner(Object->Object, Entry.Value.Serial, Owners.Add(Entry.Key));
		}
	}
	NativeParticles.ConsumeSimulated(Context.Frame->header.frame_index, Context.BridgeEpoch, MoveTemp(Owners));
	return true;
}
